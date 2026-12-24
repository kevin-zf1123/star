#include "filter_editor.hpp"
#include "../../tools/layer_actions.hpp"
#include "../../canvas/effect_render.hpp"
#include "../../canvas/stroke_projection.hpp"
#include "../../canvas/parallel.hpp"
#include "../../document/layer_groups.hpp"
#include "retas/layer_plane.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace retas::studio {
namespace {
using ui::Picture;
using ui::Image;
using Editor = App::FilterEditor;
using namespace std::chrono_literals;
void invalidate_picture(App& app) {
    auto& scene = app.scene();
    if (!scene.contains(Canvas))
        return;
    const auto viewport = scene.bounds(Canvas);
    if (app.paper.empty()) {
        scene.invalidate(Canvas);
        return;
    }
    auto changed = app.paper_transform.bounds(app.paper).inset(-2);
    changed.x -= viewport.x;
    changed.y -= viewport.y;
    scene.invalidate(Canvas, changed);
}
PreviewOptions filter_options(bool smooth, std::stop_token stop) {
    PreviewOptions out;
    out.edit_stop = out.reference_stop = stop;
    out.drawing_plane_inks = true;
    out.drawing_vector_antialias = smooth;
    return out;
}
PreviewImage render(const DocumentData& d, const PreviewOptions& o) {
    return PreviewScene(d, nullptr, {}, o).render_layers({0, 0, d.base.width(), d.base.height()});
}
Picture pixels(const DocumentData& d, const PreviewOptions& o) {
    auto image = render(d, o);
    auto p = std::make_shared<Image>(d.base.width(), d.base.height());
    p->color_space = 1;
    std::vector<fx::Word> rgba(image.pixels().size());
    canvas::effect_input(image, rgba, o.edit_stop);
    std::memcpy(p->rgba.data(), rgba.data(), p->rgba.size());
    return p;
}
Picture layer_mask(const Layer& layer, int w, int h, std::stop_token stop) {
    auto& style = layer.appearance;
    if (!style.mask || !style.mask_enabled)
        return {};
    auto mask = std::make_shared<Image>(w, h);
    std::atomic_bool covers = true;
    canvas::parallel_tiles(h, w * h >= 65536, stop, [&](auto y) {
        auto* dst = mask->rgba.data() + std::size_t(y) * w * 4;
        bool all = true;
        for (int x = 0; x < w; ++x) {
            const auto a = style.coverage(x - layer.common.x, int(y) - layer.common.y);
            dst[4 * x + 3] = std::uint8_t(a);
            all &= a == 255;
        }
        if (!all)
            covers.store(false, std::memory_order_relaxed);
    });
    return covers.load() ? Picture{} : mask;
}
bool separable(const DocumentData& d, std::size_t i, bool create) {
    const auto& l = d.layers[i];
    const auto& a = l.appearance;
    if (!create && (a.clipped || a.blend || a.tone.enabled || a.monochrome))
        return false;
    for (auto g = a.group; g;) {
        auto at = std::ranges::find(d.groups, g, &LayerGroup::id);
        if (at == d.groups.end() || at->effects.active() || at->opacity != 100 || !at->visible || at->mask ||
            at->clipped ||
            (at->blend != LayerAppearance::pass_through && (at->blend || a.effects.adjustment || create)))
            return false;
        g = at->parent;
    }
    // Clipping across a split and a correction acting on the result need
    // the complete compositor. They cannot be pre-flattened as an overlay.
    for (std::size_t k = i + 1; k < d.layers.size(); ++k)
        if (d.layers[k].common.flags[1]) {
            auto& other = d.layers[k].appearance;
            if (other.clipped || other.blend || other.effects.adjustment ||
                (other.group_blend != LayerAppearance::pass_through && other.group_blend))
                return false;
        }
    return true;
}
std::shared_ptr<effects::Layers> prepare(const DocumentData& d, std::size_t i, bool create, const PreviewOptions& o,
                                         std::optional<PreviewPixel> paper) {
    if (!separable(d, i, create))
        return {};
    auto result = std::make_shared<effects::Layers>();
    result->dpi = d.base.dpi;
    auto& l = d.layers.at(i);
    const bool adjustment = create || l.appearance.effects.adjustment;
    const int w = d.base.width(), h = d.base.height();
    if (w > 16384 || h > 16384 || std::uint64_t(w) * h > 32 * 1024 * 1024)
        return {};
    auto range = [&](std::size_t begin, std::size_t end, bool force = false) -> Picture {
        DocumentData page = d;
        bool visible = false;
        for (std::size_t j = 0; j < page.layers.size(); ++j) {
            if (j < begin || j >= end)
                page.layers[j].common.flags[1] = 0;
            visible |= page.layers[j].common.flags[1] != 0;
        }
        if (!visible && !force)
            return {};
        return pixels(page, o);
    };
    if (adjustment) {
        result->source = range(0, i + std::size_t(create), true);
        result->opacity = create ? 1.f : std::clamp(l.common.opacity * .01f, 0.f, 1.f);
    } else {
        auto isolated = DocumentData{};
        isolated.dga = d.dga;
        isolated.base = d.base;
        isolated.layers.push_back(l);
        auto& editable = isolated.layers.front();
        // Opacity and native plane coverage already belong to this source.
        // The editable graph runs before any mask and folder compositing.
        editable.appearance = {};
        result->source = pixels(isolated, o);
        result->below = range(0, i);
    }
    result->above = range(i + 1, d.layers.size());
    if (!create)
        result->mask = layer_mask(l, w, h, o.edit_stop);
    auto bg = paper.value_or(PreviewPixel{255, 255, 255, 255});
    result->paper = ui::Color{bg.r / 255.f, bg.g / 255.f, bg.b / 255.f, bg.a / 255.f};
    result->statistics = std::make_shared<fx::Statistics>(fx::analyze(result->source->rgba));
    return result;
}
Layer adjustment(const DocumentData& d, std::size_t i, const fx::Stack& stack, Bytes name = {}) {
    LayerCreateOptions options;
    options.name = std::move(name);
    auto next = make_layer(d.base, options);
    next.appearance.group = d.layers.at(i).appearance.group;
    next.appearance.effects = stack;
    return next;
}
std::shared_ptr<effects::Layers> prepare_group(const DocumentData& d, std::uint64_t id, const PreviewOptions& opts,
                                               std::optional<PreviewPixel> paper) {
    const auto selected = std::ranges::find(d.groups, id, &LayerGroup::id);
    if (selected == d.groups.end() || selected->clipped || selected->mask ||
        (selected->blend != LayerAppearance::pass_through && selected->blend))
        return {};
    const folders::Tree hierarchy(d);
    std::size_t first = d.layers.size(), end = 0;
    for (std::size_t i = 0; i < d.layers.size(); ++i)
        if (hierarchy.contains(id, d.layers[i].appearance.group)) {
            first = std::min(first, i);
            end = i + 1;
        }
    if (first >= end)
        return {};
    for (auto parent = selected->parent; parent; parent = hierarchy.at(parent).value.parent) {
        const auto& g = hierarchy.at(parent).value;
        if (g.mask || g.opacity != 100 || g.clipped || g.effects.active() ||
            (g.blend && g.blend != LayerAppearance::pass_through))
            return {};
    }
    for (std::size_t i = end; i < d.layers.size(); ++i) {
        auto& a = d.layers[i].appearance;
        if (a.clipped || a.blend || a.effects.adjustment)
            return {};
    }
    auto slice = [&](std::size_t from, std::size_t to, bool isolate = false) -> ui::Picture {
        if (from == to)
            return {};
        DocumentData page = d;
        for (std::size_t j = 0; j < page.layers.size(); ++j)
            if (j < from || j >= to)
                page.layers[j].common.flags[1] = 0;
        if (isolate) {
            auto& g = page.groups[std::size_t(selected - d.groups.begin())];
            g.effects = {};
            g.opacity = 100;
            g.blend = 0;
            folders::rebuild_effects(page);
        }
        return pixels(page, opts);
    };
    auto result = std::make_shared<effects::Layers>();
    result->source = slice(first, end, true);
    result->below = slice(0, first);
    result->above = slice(end, d.layers.size());
    result->opacity = selected->opacity * .01f;
    result->dpi = d.base.dpi;
    auto bg = paper.value_or(PreviewPixel{255, 255, 255, 255});
    result->paper = ui::Color{bg.r / 255.f, bg.g / 255.f, bg.b / 255.f, bg.a / 255.f};
    result->statistics = std::make_shared<fx::Statistics>(fx::analyze(result->source->rgba));
    return result;
}
PreviewImage changed_image(const DocumentData& input, std::size_t i, std::uint64_t group, bool create,
                           const fx::Stack& stack, const PreviewOptions& opt) {
    auto d = input;
    if (group)
        std::ranges::find(d.groups, group, &LayerGroup::id)->effects = stack;
    else if (create) {
        d.layers.insert(d.layers.begin() + i + 1, adjustment(d, i, stack));
        folders::rebuild_effects(d);
    } else
        d.layers.at(i).appearance.effects = stack;
    return render(d, opt);
}
}  // namespace
std::uint64_t App::filter_group() const {
    if (!project.active_id())
        return 0;
    const auto& d = project.active().document->data;
    for (auto& [id, panel] : panels.layout.panels)
        if (panel.kind == Panel::Layers && panel.editing_group && panels.shown(id) &&
            std::ranges::find(d.groups, panel.editing_group, &LayerGroup::id) != d.groups.end())
            return panel.editing_group;
    return 0;
}
bool App::can_filter(std::size_t index, std::uint64_t group) const {
    if (!project.editable() || !project.active_id() || project.blank() || home.visible || gesture || helper_drag ||
        opening.valid() || motion || playing || xview.open || file_view.open || free_transform || canvas_size)
        return false;
    const auto& doc = *project.active().document;
    if ((!group && index >= doc.data.layers.size()) || doc.has_floating_selection() || doc.has_floating_transform() ||
        doc.has_frame_move() || doc.has_vanishing_point_move() || doc.has_text_preview())
        return false;
    if (group) {
        for (auto id = group; id;) {
            auto it = std::ranges::find(doc.data.groups, id, &LayerGroup::id);
            if (it == doc.data.groups.end() || !it->visible || it->locked)
                return false;
            id = it->parent;
        }
        return true;
    }
    const auto& l = doc.data.layers[index];
    return !l.opaque && l.common.flags[1] && !l.common.flags[0] && l.appearance.visible() && !l.appearance.group_locked;
}
bool Editor::current(const App& app) const {
    auto& p = app.project;
    if (serial != app.project_serial || !p.active_id() || p.active_id() != key.id || !p.current(key) || p.blank())
        return false;
    const auto& d = p.active().document->data;
    if (group)
        return std::ranges::find(d.groups, group, &LayerGroup::id) != d.groups.end();
    return layer < d.layers.size() && d.layers[layer].common.runtime_identity == uid;
}
void App::open_filters(std::size_t index, ui::Rect anchor, ui::Id surface, std::optional<fx::Op> op, bool create,
                       std::uint64_t group) {
    if (!can_filter(index, group)) {
        message(tr("fx.unavailable"));
        return;
    }
    close_filters(false);
    if (mask_effect) {
        mask_target = 0;
        mask_effect = {};
    }
    close_popup_panel();
    const auto& d = project.active().document->data;
    auto f = std::make_shared<FilterEditor>();
    f->serial = project_serial;
    f->key = project.key(project.active_id());
    f->group = group;
    f->uid = group ? group : d.layers[index].common.runtime_identity;
    f->layer = index;
    f->anchor = anchor;
    f->surface = surface;
    f->create = create;
    f->initial = group    ? std::ranges::find(d.groups, group, &LayerGroup::id)->effects
                 : create ? fx::Stack{{}, true}
                          : d.layers[index].appearance.effects;
    f->draft = f->initial;
    if (!f->draft.nodes.empty())
        f->expanded = 0;
    f->original = std::make_shared<const DocumentData>(d);
    filter_editor = f;
    if (op)
        f->insert(*this, *op);
    else
        update_filter_preview(true);
    rebuild = true;
}
void Editor::changed(App& app, bool opacity_only) {
    ++version;
    failed = false;
    pending = true;
    if (job && !job->prepare)
        job->stop.request_stop();
    if (!show) {
        invalidate_picture(app);
        return;
    }
    if (prepared) {
        auto weak = std::weak_ptr(app.filter_editor);
        auto fallback = [weak, clean = prepared->source](std::span<std::uint8_t> out) {
            // Preserve the source while the UI schedules a complete CPU image.
            // Only immutable data and the failure flag cross this boundary.
            std::ranges::copy(clean->rgba, out.begin());
            if (auto p = weak.lock())
                p->device_failed.store(true);
        };
        if (auto next =
                effects::preview(prefix, expanded.value_or(0), *prepared, draft, std::move(fallback), opacity_only)) {
            picture = std::move(next);
            pending = false;
            invalidate_picture(app);
            return;
        }
    }
    launch(app);
}
void Editor::launch(App& app) {
    if (!show || !pending || app.filter_task.valid() || job || published || failed)
        return;
    pending = false;
    auto j = std::make_shared<Job>();
    job = j;
    j->version = version;
    j->prepare = !cpu && !prepared && effects::available() && app.references().empty() && !app.media_underlay();
    auto bg = paper_background(app.project);
    if (auto at = app.cache.find(key.id); at != app.cache.end())
        bg = at->second.background;
    auto opts = filter_options(app.preferences_.canvas_antialias, j->stop.get_token());
    app.filter_task = std::async(std::launch::async, [j, bg, opts, wake = app.window->waker(), original = original,
                                                      layer = layer, create = create, group = group, stack = draft] {
        try {
            if (j->prepare)
                j->prepared =
                    group ? prepare_group(*original, group, opts, bg) : prepare(*original, layer, create, opts, bg);
            if (j->prepared && !effects::bind_masks(*j->prepared, stack, opts.edit_stop))
                j->prepared.reset();
            if (!j->prepared && !j->stop.stop_requested())
                j->image = changed_image(*original, layer, group, create, stack, opts);
        } catch (const std::exception&) {
            j->failed = true;
        }
        if (wake)
            wake();
    });
}
void Editor::finish(App& app) {
    if (!job)
        return;
    auto j = std::exchange(job, {});
    if (j->stop.stop_requested())
        return;
    if (j->failed) {
        if (j->prepare) {
            cpu = true;
            pending = true;
        } else if (j->version == version) {
            failed = true;
            app.rebuild = true;
        }
        return;
    }
    if (j->prepared) {
        prepared = std::move(j->prepared);
        changed(app);
        app.rebuild |= !app.scene().captured();
        return;
    }
    if (j->prepare)
        cpu = true;
    if (j->image && j->version == version) {
        auto region = j->image->bounds();
        auto pixels = j->image->writable_pixels();
        layer_references(pixels, region, app.references());
        app.apply_media(pixels, region);
        auto found = app.cache.find(key.id);
        auto bg = found == app.cache.end() ? paper_background(app.project) : found->second.background;
        picture = studio::picture(pixels, region.width, region.height, bg);
        invalidate_picture(app);
    }
}
void App::update_filter_preview(bool) {
    if (filter_editor)
        filter_editor->changed(*this);
}
void App::poll_filters() {
    auto f = filter_editor;
    if (filter_task.valid() && filter_task.wait_for(0ms) == std::future_status::ready) {
        filter_task.get();
        if (f && f->current(*this) && !f->published)
            f->finish(*this);
    }
    if (!f)
        return;
    if (!f->current(*this) || home.visible || motion || file_view.open || xview.open) {
        close_filters(false);
        return;
    }
    if (f->published) {
        auto it = cache.find(f->key.id);
        if (it != cache.end() && it->second.key == f->key && it->second.picture)
            filter_editor.reset();
        return;
    }
    if (f->device_failed.exchange(false)) {
        f->cpu = true;
        f->prepared.reset();
        f->prefix = {};
        f->picture.reset();
        f->changed(*this);
    }
    f->launch(*this);
}
ui::Picture App::filter_picture(DrawingId id) const {
    auto& f = filter_editor;
    return f && f->key.id == id && f->show && f->current(*this) ? f->picture : ui::Picture{};
}
void App::edit_filter_mask(bool link) {
    auto f = filter_editor;
    if (!f || !f->expanded || !f->current(*this) || f->failed || !can_filter(f->layer, f->group))
        return;
    auto index = *f->expanded;
    auto& n = f->draft.nodes.at(index);
    auto& doc = *project.active().document;
    const bool empty = !n.mask;
    if (!link) {
        if (empty)
            create_filter_mask(n, doc);
        n.mask_enabled = true;
        n.mask_source.reset();
        f->picture.reset();
    }
    close_filters(true);
    if (f->group == 0 && f->layer != std::size_t(doc.data.current_layer)) {
        auto& l = doc.data.layers.at(f->layer);
        if (l.current_plane < 0)
            return;
        project.select_plane(f->layer, l.current_plane, false);
    }
    if (doc.data.current_layer < 0)
        return;
    fx::Target address{f->group, unsigned(index + 1)};
    auto* item = effect_at(doc.data, doc.data.current_layer, address);
    if (!item)
        return;
    mask_target = 0;
    mask_effect = {};
    if (link) {
        choose_mask(address);
        return;
    }
    mask_effect = address;
    mask_target = doc.data.layers.at(doc.data.current_layer).common.runtime_identity;
    if (empty && item->mask_inverted)
        select_tool(Tool::Eraser);
    else if (!painting_mask(options.tool))
        select_tool(drawing_tool());
    resolve_tool();
    refresh();
    message(tr("fx.paintingMask") + " · " + tr("fx.op." + std::string(fx::describe(item->op).key)));
}
void App::close_filters(bool accept) {
    auto f = std::exchange(filter_editor, {});
    if (!f)
        return;
    if (f->job)
        f->job->stop.request_stop();
    rebuild = true;
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    if (!accept || f->published || !f->current(*this) || !can_filter(f->layer, f->group) || f->initial == f->draft ||
        f->failed)
        return;
    fx::validate(f->draft);
    auto& doc = *project.active().document;
    if (f->group) {
        doc.transact(tr("fx.edit"), [&](DocumentData& d) {
            auto it = std::ranges::find(d.groups, f->group, &LayerGroup::id);
            if (it == d.groups.end())
                throw std::invalid_argument("fx.invalid");
            it->effects = f->draft;
        });
    } else if (f->create) {
        if (f->draft.nodes.empty())
            return;
        auto title = tr("fx.op." + std::string(fx::describe(f->draft.nodes.front().op).key));
        Bytes name;
        try {
            name = encode_native_preference_text(title, project.encoding());
        } catch (const std::exception&) {
            name = ascii("Adjustment");
        }
        doc.insert_layer(f->layer + 1, adjustment(doc.data, f->layer, f->draft, std::move(name)), tr("fx.newLayer"));
        ++f->layer;
        f->uid = doc.data.layers.at(f->layer).common.runtime_identity;
        resolve_tool();
    } else
        doc.transact(tr("fx.edit"), [&](DocumentData& d) { d.layers.at(f->layer).appearance.effects = f->draft; });
    // Keep the current preview until the exact worker revision has arrived.
    if (f->picture && f->show && !f->job && !f->pending) {
        f->published = true;
        f->key = project.key(project.active_id());
        f->original.reset();
        filter_editor = std::move(f);
    }
    refresh();
}
}  // namespace retas::studio
