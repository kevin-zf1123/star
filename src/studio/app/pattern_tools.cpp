#include "app.hpp"
#include "../../canvas/stroke_projection.hpp"
#include "../../tools/layer_actions.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
using P = ui::Point;
using Id = ui::Id;
int delta(float from, float to) {
    const auto d = std::round(double(to) - from);
    if (!std::isfinite(d) || d < INT32_MIN || d > INT32_MAX)
        throw std::invalid_argument("drawing_tools.coordinates_outside_the_native_range");
    return int(d);
}
ScreenTone shifted(ScreenTone t, P origin, P at) {
    auto add = [](int value, int move) {
        return int(std::clamp<std::int64_t>(std::int64_t(value) + move, INT32_MIN, INT32_MAX));
    };
    t.offset[0] = add(t.offset[0], delta(origin.x, at.x));
    t.offset[1] = add(t.offset[1], delta(origin.y, at.y));
    return t;
}
bool change_grid(Document& doc, int dx, int dy) {
    if (!dx && !dy)
        return false;
    auto next = doc.grid;
    move_grid(next, dx, dy);
    doc.commit_grid_move(doc.grid.origin, tr("pattern.grid"));
    doc.grid = next;
    return true;
}
}  // namespace

// A preview sees the parameters and drawing from pen-down. Moving again can
// only replace the pending request, never mutate a scene being rendered.
struct App::TonePreview {
    struct Request {
        ScreenTone style;
        Rect area;
    };
    DrawingKey owner;
    std::uint64_t serial{}, identity{};
    std::size_t layer{};
    bool aa{}, busy{};
    std::optional<Request> pending;
    std::stop_source cancel;
    // Only accessed by the UI before launch and after future.get().
    std::optional<DocumentData> input;
    std::optional<PreviewScene> source;
    std::optional<PreviewImage> image;
    void render(Request request) {
        if (!source) {
            PreviewOptions opts;
            opts.edit_stop = cancel.get_token();
            opts.drawing_vector_antialias = aa;
            source.emplace(*input, nullptr, nullptr, opts);
            input.reset();
        }
        image = StrokeProjection::tone(*source, layer, request.style).render_layers(request.area);
    }
};
void App::preview_tone(P origin, P at) {
    auto& doc = *project.active().document;
    auto& d = doc.data;
    auto& l = d.layers.at(d.current_layer);
    if (!l.appearance.tone.enabled || !can_edit_layer(doc, LayerAction::Monochrome))
        return;
    if (!tone_preview) {
        auto& x = *(tone_preview = std::make_shared<TonePreview>());
        x.owner = project.key(project.active_id());
        x.serial = project_serial;
        x.layer = d.current_layer;
        x.identity = l.common.runtime_identity;
        x.aa = options.live_antialias;
        x.input = d;
    }
    // Keep the moving detail within a bounded paper-space tile. The regular
    // compositor publishes the full drawing after a single undoable release.
    const auto width = d.base.width(), height = d.base.height();
    int w = std::min(640, width), h = std::min(640, height);
    int left = std::clamp(std::clamp(delta(0, at.x), 0, width) - w / 2, 0, width - w);
    int top = std::clamp(std::clamp(delta(0, at.y), 0, height) - h / 2, 0, height - h);
    tone_preview->pending = TonePreview::Request{shifted(l.appearance.tone, origin, at), {left, top, w, h}};
    poll_tone();
}
void App::discard_tone() {
    if (tone_preview)
        tone_preview->cancel.request_stop();
    tone_preview.reset();
    tone_patch.reset();
}
void App::poll_tone() {
    using namespace std::chrono_literals;
    if (tone_job.valid()) {
        if (tone_job.wait_for(0ms) != std::future_status::ready)
            return;
        try {
            tone_job.get();
        } catch (const std::exception&) {
            if (tone_preview && tone_preview->busy) {
                discard_tone();
                message(tr("pattern.previewError"));
            }
        }
    }
    if (!tone_preview)
        return;
    auto& t = *tone_preview;
    if (!helper_drag || !helper_owner || project_serial != t.serial || !project.active_id() ||
        project.active_id() != t.owner.id || !project.current(t.owner) || project.blank()) {
        discard_tone();
        return;
    }
    auto& d = project.active().document->data;
    if (std::size_t(d.current_layer) != t.layer || d.layers[t.layer].common.runtime_identity != t.identity) {
        discard_tone();
        return;
    }
    if (t.busy) {
        t.busy = false;
        if (t.image) {
            auto pixels = t.image->pixels();
            auto rect = t.image->bounds();
            t.image.reset();
            auto refs = references();
            layer_references(pixels, rect, refs);
            apply_media(pixels, rect);
            auto it = cache.find(t.owner.id);
            auto bg = it == cache.end() ? t.source->background() : it->second.background;
            tone_patch = RenderedArea{rect, picture(pixels, rect.width, rect.height, bg)};
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
        }
    }
    if (t.pending) {
        auto next = *t.pending;
        t.pending.reset();
        t.busy = true;
        tone_job = std::async(std::launch::async, [task = tone_preview, next, wake = window->waker()] {
            task->render(next);
            if (wake)
                wake();
        });
    }
}
void App::move_pattern(Document& doc, P a, P b) {
    if (view_config.output == Output::GridMove) {
        change_grid(doc, delta(a.x, b.x), delta(a.y, b.y));
        return;
    }
    auto& t = doc.data.layers.at(doc.data.current_layer).appearance.tone;
    if (!t.enabled)
        throw std::invalid_argument("pattern.enableFirst");
    set_layer_tone(doc, shifted(t, a, b));
}
void App::draw_grid(ui::Painter& p, Document& doc, double scale) {
    auto grid = doc.grid;
    try {
        if (helper_drag && effective_tool == Tool::Move && view_config.output == Output::GridMove && !helper.empty()) {
            move_grid(grid, delta(helper.front().x, helper.back().x), delta(helper.front().y, helper.back().y));
        }
        const int w = doc.data.base.width(), h = doc.data.base.height();
        auto screen = [&](double x, double y) {
            return paper_transform.map({float(paper.x + scale * x), float(paper.y + scale * y)});
        };
        for (int axis = 0; axis < 2; ++axis) {
            for (auto line : grid_lines(grid, axis, axis ? h : w, scale)) {
                const auto n = line.coordinate;
                bool origin = grid.origin[axis] == n;
                const auto color =
                    origin ? ui::Color::rgb(0x4382da, .86f) : ui::Color::rgb(0x4591aa, line.major ? .56f : .24f);
                if (!axis)
                    p.line(screen(n, 0), screen(n, h), color, origin ? 1.5f : 1.f);
                else
                    p.line(screen(0, n), screen(w, n), color, origin ? 1.5f : 1.f);
            }
        }
    } catch (const std::invalid_argument&) {
        // Do not let a rejected move hide the underlying drawing.
    }
}
void App::pattern_options(Output action, float w, float& y) {
    if (!project.active_id() || project.blank())
        return;
    const auto& doc = *project.active().document;
    const auto owner = project.key(project.active_id());
    const auto serial = project_serial;
    const auto layer = doc.data.layers.at(doc.data.current_layer).common.runtime_identity;
    auto current = [this, owner, serial, layer]() -> Document* {
        if (serial != project_serial || !project.editable() || !project.active_id() ||
            project.active_id() != owner.id || !project.current(owner) || project.blank() || gesture || helper_drag ||
            motion || opening.valid())
            return nullptr;
        auto& doc = *project.active().document;
        return doc.data.layers.at(doc.data.current_layer).common.runtime_identity == layer ? &doc : nullptr;
    };
    auto value = [&](Id id, const char* key, double initial, int low, int high, std::string unit, auto change) {
        auto prefix = tr(key) + "   ";
        label(id, PropertyBody, {13, y, w - 3, 24}, prefix + std::to_string(int(std::round(initial))) + unit, 12);
        ui::Widget slider{id + 1, PropertyBody, ui::Kind::Slider, {12, y + 24, w, 25}};
        slider.minimum = low;
        slider.maximum = high;
        slider.value = initial;
        slider.accessible_name = tr(key);
        slider.on_event = [this, id, prefix, unit, change](auto& ui, Id who, const auto& event) {
            auto n = int(std::lround(ui.get(who).value));
            if (event.type == ui::Input::Change)
                sync_text(id, prefix + std::to_string(n) + unit);
            if (event.type == ui::Input::Up || (event.type == ui::Input::Change && !ui.captured()))
                change(n);
        };
        put(std::move(slider));
        y += 53;
    };
    auto pair = [&](Id id, std::array<int, 2> offset, auto reset) {
        auto pos = tr("pattern.origin") + "  " + std::to_string(offset[0]) + ", " + std::to_string(offset[1]);
        label(id, PropertyBody, {12, y, w - 69, 33}, std::move(pos), 12);
        button(id + 1, PropertyBody, {12 + w - 66, y, 66, 32}, tr("pattern.reset"), reset, false,
               offset != std::array<int, 2>{});
        y += 37;
    };
    if (action == Output::GridMove) {
        const auto& grid = doc.grid;
        button(
            25920, PropertyBody, {12, y, w, 32}, tr("pattern.visible"),
            [this, current] {
                if (auto* doc = current()) {
                    doc->grid.enabled = !doc->grid.enabled;
                    rebuild = true;
                }
            },
            grid.enabled);
        y += 37;
        auto settings = [this, current](auto fn) {
            if (auto* doc = current()) {
                auto before = doc->grid;
                auto cfg = grid_settings(before);
                fn(cfg, before.dpi);
                set_grid_settings(doc->grid, cfg, false);
                doc->commit_grid_settings(before, tr("pattern.grid"));
                rebuild = true;
            }
        };
        value(25921, "pattern.spacing", grid_spacing_cm(grid) * 10, 1, 100, " mm",
              [settings](int n) { settings([n](auto& v, double dpi) { v.spacing = {double(n), 2, dpi}; }); });
        value(25923, "pattern.parts", grid.subdivisions, 1, 16, "",
              [settings](int n) { settings([n](auto& v, double) { v.subdivisions = n; }); });
        pair(25925, grid.origin, [this, current] {
            if (auto* doc = current()) {
                auto prev = doc->grid.origin;
                auto next = doc->grid;
                move_grid_to(next, {0, 0});
                doc->commit_grid_move(prev, tr("pattern.grid"));
                doc->grid = next;
                rebuild = true;
            }
        });
        label(25927, PropertyBody, {12, y, w, 35}, tr("pattern.gridNote"), 12);
        y += 40;
        return;
    }
    auto update = [this, current](auto fn) {
        if (auto* doc = current()) {
            auto t = doc->data.layers.at(doc->data.current_layer).appearance.tone;
            fn(t);
            if (set_layer_tone(*doc, t))
                refresh();
        }
    };
    auto& t = doc.data.layers.at(doc.data.current_layer).appearance.tone;
    button(
        25930, PropertyBody, {12, y, w, 32}, tr("pattern.tone"),
        [update] { update([](auto& t) { t.enabled = !t.enabled; }); }, t.enabled,
        can_edit_layer(doc, LayerAction::Monochrome));
    y += 37;
    if (!t.enabled) {
        label(25931, PropertyBody, {12, y, w, 36}, tr("pattern.enableFirst"), 12);
        y += 41;
        return;
    }
    dropdown(
        25932, PropertyBody, {12, y, w, 31},
        {tr("pattern.dots"), tr("pattern.stripes"), tr("pattern.diamonds"), tr("pattern.cross")}, std::size_t(t.shape),
        [update](auto i) { update([i](auto& t) { t.shape = ScreenTone::Shape(i); }); }, true);
    y += 36;
    dropdown(
        25933, PropertyBody, {12, y, w, 31}, {tr("pattern.fixed"), tr("pattern.luma"), tr("pattern.alpha")},
        std::size_t(t.source), [update](auto i) { update([i](auto& t) { t.source = ScreenTone::Source(i); }); }, true);
    y += 36;
    value(25934, "pattern.frequency", t.frequency, 1, 240, " lpi",
          [update](int n) { update([n](auto& t) { t.frequency = n; }); });
    if (t.source == ScreenTone::Source::Fixed)
        value(25936, "pattern.density", t.density, 0, 100, "%",
              [update](int n) { update([n](auto& t) { t.density = n; }); });
    value(25938, "pattern.angle", t.degrees, 0, 179, "°", [update](int n) { update([n](auto& t) { t.degrees = n; }); });
    pair(25940, t.offset, [update] { update([](auto& t) { t.offset = {}; }); });
    label(25942, PropertyBody, {12, y, w, 40}, tr("pattern.moveHint"), 12);
    y += 44;
}
}  // namespace retas::studio
