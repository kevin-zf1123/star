#include "../diagnostics.hpp"
#include "app.hpp"
#include "../media/preview_image.hpp"
#include "../render/ipc.hpp"
#include <algorithm>
#include <cstdio>
#include <utility>

namespace retas::studio {
namespace {
std::string memory(std::uint64_t bytes) {
    char text[96];
    std::snprintf(text, sizeof(text), "%.2f MiB  ·  %llu B", double(bytes) / (1024 * 1024),
                  static_cast<unsigned long long>(bytes));
    return text;
}
std::string activity(const App& app, PreviewUsage usage) {
    return tr("previews.cut") + std::to_string(app.project.drawings().size()) + tr("previews.drawings_pending") +
           std::to_string(app.requested.size()) + tr("previews.failed") + std::to_string(usage.errors) +
           tr("previews.drawings");
}
std::string volume(std::size_t n, std::uint64_t bytes) {
    return std::to_string(n) + tr("previews.drawings_2") + memory(bytes);
}
}  // namespace
void App::configure_cache() {
    composition.clear();
    paint_history.reset();
    auto policy = preferences_.cache_policy;
    // Test/portable settings use their own cache, separate from daily work.
    if (policy.directory.empty() && !opts.settings.empty() && opts.settings != Preferences::default_path())
        policy.directory = fs::absolute(opts.settings.parent_path()) / "Cache";
    if (frames && motion)
        clear_exposures();
    auto next = std::make_shared<FrameStore>(policy, window->waker());
    next->register_project(project);
    for (auto& [_, session] : parked)
        next->register_project(session.project);
    next->working_set(project, preferences_.keep_all_previews);
    renderer.cache(opts.cache_bytes ? nullptr : next);
    frames = std::move(next);
    if (!motion)
        clear_exposures();
    prepared.clear();
    preloaded_at.reset();
    rebuild = true;
}
PreviewUsage App::preview_usage() const {
    PreviewUsage result;
    result.full_bytes = paint_history_bytes();
    for (const auto& [id, c] : cache) {
        result.full += bool(c.picture);
        result.full_bytes += c.bytes();
        result.thumbnails += bool(c.thumb);
        result.thumbnail_bytes += c.thumbnail_bytes();
        result.errors += !c.error.empty();
    }
    if (frames)
        result.sparse_bytes = frames->stats().films;
    return result;
}
std::string App::preview_progress() const {
    const auto usage = preview_usage();
    return tr("previews.full") + std::to_string(usage.full) + "    " +
           (usage.errors ? tr("previews.failed_2") + std::to_string(usage.errors)
                         : tr("previews.thumbs") + std::to_string(usage.thumbnails) + "/" +
                               std::to_string(project.drawings().size()));
}

namespace {
ui::Picture from_thumb(Thumbnail& thumb) {
    if (thumb.rgba.empty())
        return {};
    auto image = std::make_shared<ui::Image>(thumb.width, thumb.height);
    image->color_space = 1;
    std::ranges::copy(thumb.rgba, image->rgba.begin());
    return image;
}
}  // namespace
std::shared_ptr<const Thumbnail> ProjectSession::spider_thumbnail() const {
    if (!project.active_id())
        return {};
    auto where = cache.find(project.active_id());
    if (where == cache.end())
        return {};
    const auto& cached = where->second;
    const auto& image = cached.thumb;
    if (!image || cached.key != project.key(project.active_id()) || !cached.updates.empty() || image->width > 2048 ||
        image->height > 2048 || image->compute)
        return {};
    auto thumbnail = std::make_shared<Thumbnail>();
    thumbnail->width = int(image->width);
    thumbnail->height = int(image->height);
    thumbnail->rgba.assign(image->rgba.begin(), image->rgba.end());
    return thumbnail;
}
void Cached::set_thumbnail(Thumbnail& value) {
    sizes.clear();
    thumb = from_thumb(value);
    detail = value.detail ? from_thumb(*value.detail) : nullptr;
}
std::size_t Cached::thumbnail_bytes() const {
    std::size_t n = 0;
    for (auto& img : {thumb, detail, hint})
        if (img)
            n += img->rgba.size();
    for (auto& [_, img] : sizes)
        if (img)
            n += img->rgba.size();
    return n;
}
ui::Picture App::preview_hint(DrawingId id, bool content, unsigned edge) {
    auto& c = cache[id];
    c.thumb_used = ++last_use;
    const auto key = project.key(id);
    if (c.thumb && c.key == key) {
        auto& src = content && c.detail ? c.detail : c.thumb;
        if (!edge || std::max(src->width, src->height) <= edge * 1.3f)
            return src;
        // Keep a short, bounded pyramid, so tiny cells never skip fine lines
        // when a high-resolution thumbnail reaches the GPU.
        edge = std::max(12u, (edge + 7) / 8 * 8);
        const auto variant = std::pair{content, edge};
        if (auto i = c.sizes.find(variant); i != c.sizes.end())
            return i->second;
        if (c.sizes.size() >= 6)
            c.sizes.clear();
        return c.sizes[variant] = media::fit_image(src, edge);
    }
    if (c.hint_key == key)
        return c.hint;
    c.hint_key = key;
    c.hint.reset();
    const auto& doc = *project.drawing(id).document;
    if (doc.modified() || doc.state_generation())
        return {};
    auto thumb = film_thumbnail(doc.data);
    if (thumb.rgba.empty())
        return {};
    auto image = std::make_shared<ui::Image>(thumb.width, thumb.height);
    image->color_space = 1;
    std::ranges::copy(thumb.rgba, image->rgba.begin());
    return c.hint = std::move(image);
}
void App::request(DrawingId id, bool urgent, bool thumbnail_only) {
    request(*this, id, urgent, thumbnail_only);
}
void App::request(ProjectSession& source, DrawingId id, bool urgent, bool thumbnail_only) {
    auto& project = source.project;
    auto& recording = source.recording;
    auto& requested = source.requested;
    auto& prepared = source.prepared;
    auto& cache = source.cache;
    const auto k = project.key(id);
    if (&source == this && !in_panel_context && id == project.active_id() && !thumbnail_only)
        edits.observe(project_serial, project.active());
    if (recording && !thumbnail_only)
        recording->observe(project.drawing(id), id == project.active_id());
    auto& entry = cache[id];
    if (frames && entry.key != k)
        frames->observe(k);
    if (urgent)
        entry.used = ++last_use;
    if (entry.key == k && (entry.picture || (!urgent && !entry.error.empty()) || (thumbnail_only && entry.thumb))) {
        if (recording && !thumbnail_only)
            recording->complete(k, entry.picture);
        prepared.insert(id);
        return;
    }
    auto pending = requested.find(id);
    if (pending != requested.end() && pending->second.drawing == k &&
        (thumbnail_only || !pending->second.thumbnail || !pending->second.thumbnail->only)) {
        if (urgent)
            renderer.prioritize(pending->second);
        return;
    }
    auto& doc = *project.drawing(id).document;
    const Rect region{0, 0, doc.data.base.width(), doc.data.base.height()};
    const RenderKey render{k, region, false, preferences_.canvas_antialias,
                           ThumbnailRequest{400, 320, thumbnail_only, false, false, false, true}};
    if (!thumbnail_only && frames && !opts.cache_bytes && entry.key == k) {
        Result restored;
        restored.key = render;
        if (frames->resident(restored)) {
            entry.pixels = std::move(restored.pixels);
            entry.layer_paper = restored.background;
            entry.picture =
                picture(entry.pixels, region.width, region.height, paper_background(project, entry.layer_paper));
            if (recording)
                recording->complete(k, entry.picture);
            entry.used = ++last_use;
            prepared.insert(id);
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
            return;
        }
    }
    renderer.submit(render, doc, urgent);
    requested[id] = render;
}
void App::set_canvas_antialias(bool smooth) {
    if (preferences_.canvas_antialias == smooth)
        return;
    paint_history.reset();
    preferences_.canvas_antialias = smooth;
    options.live_antialias = smooth && preferences_.live_antialias;
    strokes.discard_prepared();
    // DrawingKey tracks ink only. A different display recipe must retire
    // queued thumbnails and resident pictures even if no drawing was edited.
    auto invalidate = [](ProjectSession& project) {
        project.requested.clear();
        project.prepared.clear();
        project.preloaded_at.reset();
        for (auto& [id, entry] : project.cache) {
            entry.key = {};
            entry.updates.clear();
            entry.updated_key = {};
            entry.thumb.reset();
            entry.detail.reset();
            entry.sizes.clear();
            entry.hint.reset();
        }
    };
    invalidate(*this);
    for (auto& [_, other] : parked)
        invalidate(other);
    composition.clear();
    if (project.active_id())
        request(project.active_id(), true);
    scene().invalidate();
    rebuild = true;
}
void App::keep_previews(bool all) {
    preferences_.keep_all_previews = all;
    if (frames)
        frames->working_set(project, all);
    rebuild = true;
    if (all && !opts.cache_bytes)
        for (const auto& [id, c] : cache)
            if (!c.picture && c.error.empty())
                prepared.erase(id);
}
void App::trim_thumbnails() {
    if (!frames || opts.cache_bytes)
        return;
    std::uint64_t used = 0;
    auto space = [](auto& c) { return c.thumbnail_bytes(); };
    std::vector<Cached*> items;
    auto collect = [&](ProjectSession& session) {
        for (auto& [id, c] : session.cache) {
            const auto bytes = space(c);
            used += bytes;
            if (bytes && id != project.active_id())
                items.push_back(&c);
        }
    };
    collect(*this);
    for (auto& [_, session] : parked)
        collect(session);
    const auto budget = frames->limits().thumbnails;
    if (used <= budget)
        return;
    std::ranges::sort(items, {}, &Cached::thumb_used);
    for (auto* c : items) {
        if (used <= budget)
            break;
        used -= space(*c);
        c->thumb.reset();
        c->detail.reset();
        c->sizes.clear();
        c->hint.reset();
        c->hint_key.reset();
    }
}
void App::prefetch_drawings() {
    if (!frames || opts.cache_bytes || !project.active_id() || !project.sheet() || !preferences_.film_cache ||
        background_paused || motion || gesture)
        return;
    auto signature = std::tuple{project.sheet()->content_revision(), project.mapping_revision(), bank, track, frame};
    if (signature == preloaded_at)
        return;
    preloaded_at = signature;
    const auto n = preferences_.cache_policy.lookahead;
    std::vector<FrameToken> keys;
    const auto& cells = layers(project.sheet()->data(), bank).at(track).cells;
    std::set<DrawingId> seen{project.active_id()};
    auto i = frame;
    for (std::size_t step = 0; step < cells.size() && keys.size() < n; ++step) {
        if (preload_direction < 0) {
            if (!i)
                break;
            --i;
        } else if (++i >= cells.size())
            break;
        if (!(cells.at(i).marker & 1))
            continue;
        auto id = project.displayed(bank, track, i);
        if (!id || !seen.insert(*id).second)
            continue;
        auto& base = project.drawing(*id).document->data.base;
        keys.push_back(frames->token(
            {project.key(*id), {0, 0, base.width(), base.height()}, false, preferences_.canvas_antialias}));
    }
    frames->prefetch_film(keys);
}
void App::update_previews() {
    // The active cut has its own LRU. A parked cut only lends full images
    // to visible subviews and document windows, including unsaved cels.
    std::erase_if(browser_images.borrowed, [&](const auto& key) {
        const auto [serial, id] = key;
        auto other = parked.find(serial);
        if (other == parked.end())
            return true;
        for (const auto& [_, item] : browser_images.detail)
            if (item.serial == serial && item.drawing == id)
                return false;
        for (const auto& [_, pos] : documents)
            if (pos.serial == serial && !pos.sheet && !pos.hidden && pos.drawing == id)
                return false;
        auto& source = other->second;
        if (auto it = source.cache.find(id); it != source.cache.end()) {
            auto& c = it->second;
            if (source.recording && source.recording->pending(c.key))
                return false;
            c.picture.reset();
            c.updates.clear();
            std::vector<PreviewPixel>{}.swap(c.pixels);
        }
        return true;
    });
    prefetch_drawings();
    // A prepared cel can have only a thumbnail. A seek, a visibility change
    // or a bank switch can make it necessary at full resolution again, even
    // after the layout pass has consumed the UI rebuild flag.
    const bool refresh_visible = std::exchange(visible_previews_dirty, false);
    if (!refresh_visible && !rebuild && parked.empty() && requested.empty() &&
        prepared.size() == project.drawings().size())
        return;
    // A blank exposure hides the artwork but does not unpin a manually
    // selected light table. Residency is independent of onion-skin visibility.
    const auto plate = background_plate();
    auto visible = project.references();
    if (plate)
        visible.push_back({*plate, 100});
    for (const auto& ref : other_exposures())
        if (std::ranges::find(visible, ref.id, &Reference::id) == visible.end())
            visible.push_back(ref);
    // A working-cel override uses the individual projected sources. The
    // playback selection can include tracks outside the ordinary underlays.
    if (canvas_exposure && canvas_exposure->frame == frame && !light_hidden && !project.blank() &&
        project_to_canvas()) {
        const auto working = project.working_sheet();
        if (!working.visible || working.opacity != 100 || working.half)
            for (auto id : canvas_exposure->layers.drawings)
                if (id != project.active_id() && std::ranges::find(visible, id, &Reference::id) == visible.end())
                    visible.push_back({id, 100});
    }
    if (onion || in_light_page())
        for (auto ref : reference_targets())
            if (std::ranges::find(visible, ref.id, &Reference::id) == visible.end())
                visible.push_back(ref);
    for (int direction : {-1, 1}) {
        if (auto id = adjacent(direction); id && std::ranges::find(visible, *id, &Reference::id) == visible.end())
            visible.push_back({*id, 0, false});
    }
    for (const auto& [view, item] : browser_images.detail)
        if (item.drawing && (!item.serial || item.serial == project_serial) &&
            std::ranges::find(visible, item.drawing, &Reference::id) == visible.end())
            visible.push_back({item.drawing, 0, false});
    if (subview && std::ranges::find(visible, *subview, &Reference::id) == visible.end())
        visible.push_back({*subview, 0, false});
    if (stage_editor)
        for (auto id : stage_editor->sources)
            if (std::ranges::find(visible, id, &Reference::id) == visible.end())
                visible.push_back({id, 0, false});
    if (alignment && alignment->four && !alignment->choosing)
        for (auto row : alignment->refs)
            if (std::ranges::find(visible, row.drawing, &Reference::id) == visible.end())
                visible.push_back({row.drawing, 0, false});
    for (auto& [view, pos] : documents)
        if (view != active_view && pos.serial == project_serial && pos.drawing && !pos.sheet &&
            std::ranges::find(visible, pos.drawing, &Reference::id) == visible.end() &&
            std::ranges::find(project.drawings(), pos.drawing, &Drawing::id) != project.drawings().end())
            visible.push_back({pos.drawing, 0, false});
    auto pinned = [&](DrawingId id) {
        return id == project.active_id() || std::ranges::find(visible, id, &Reference::id) != visible.end();
    };
    const bool whole = preferences_.keep_all_previews && !opts.cache_bytes;
    const auto target = opts.cache_bytes.value_or(0);
    auto retained = target;
    if (whole && frames) {
        const auto bytes = frames->stats().films;
        retained = frames->limits().film > bytes ? frames->limits().film - bytes : 0;
    }
    bool changed = false;
    while (auto reply = renderer.poll()) {
        const auto key = reply->key.drawing;
        auto queued = requested.find(key.id);
        // A thumbnail may have been upgraded to a full request while the
        // renderer was already working. Only the exact request may publish.
        if (queued == requested.end() || queued->second != reply->key) {
            receive_parked(*reply);
            continue;
        }
        requested.erase(queued);
        if (!project.current(key))
            continue;
        auto& c = cache[key.id];
        c.updates.clear();
        c.key = key;
        if (!diagnostic_image && key.id == project.active_id()) {
            diagnostic_image = reply->error.empty();
            diagnostics::note(diagnostic_image ? "drawing.ready" : "drawing.failed");
        }
        c.error = reply->error;
        c.picture.reset();
        std::vector<PreviewPixel>{}.swap(c.pixels);
        c.hint.reset();
        c.hint_key.reset();
        c.thumb.reset();
        c.detail.reset();
        c.sizes.clear();
        c.layer_paper.reset();
        if (!c.error.empty()) {
            if (key.id == project.active_id())
                message(tr(c.error));
        } else {
            c.set_thumbnail(reply->thumbnail);
            c.thumb_used = ++last_use;
            if (key.id == project.active_id() && !home.recent.empty() &&
                home.recent.front().path == project.source_path() && !home.recent.front().image) {
                home.recent.front().image = c.thumb;
                home.dirty = true;
            }
            c.layer_paper = reply->background;
            if (!reply->pixels.empty() &&
                (pinned(key.id) || whole || target || (recording && recording->pending(key)))) {
                const auto r = reply->key.region;
                c.pixels = std::move(reply->pixels);
                c.picture = picture(c.pixels, r.width, r.height, paper_background(project, c.layer_paper));
                c.used = ++last_use;
            }
        }
        if (recording && (!reply->key.thumbnail || !reply->key.thumbnail->only))
            recording->complete(key, c.picture);
        if (!whole || c.picture || !c.error.empty())
            prepared.insert(key.id);
        else
            prepared.erase(key.id);
        if (pinned(key.id) && scene().contains(Canvas))
            scene().invalidate(Canvas);
        if (candidate == key.id && scene().contains(563))
            scene().invalidate(563);
        if (revisions.assignment && (revisions.assignment->owner == key.id || revisions.assignment->image == key.id) &&
            scene().contains(Dlg))
            scene().invalidate(Dlg);
        for (auto& [host, view] : passive_documents)
            if (scene().contains(host) && documents.contains(view) && documents.at(view).drawing == key.id)
                scene().invalidate(host);
        redraw(TimeStart);
        redraw(Film);
        redraw(BrowserGrid);
        redraw(SubviewImage);
        redraw(NavigatorImage);
        if (stage_editor && scene().contains(StageGate))
            scene().invalidate(StageGate);
        if (alignment && scene().contains(15810))
            scene().invalidate(15810);
        if (modal_settings && settings_page == 7 && scene().contains(3780))
            scene().invalidate(3780);
        if (modal_references && scene().contains(Dlg))
            scene().invalidate(Dlg);
        changed = true;
    }
    for (const auto& ref : visible)
        request(ref.id, false);
    if (((!background_paused && preferences_.film_cache) || !opts.capture.empty()) && requested.empty() &&
        prepared.size() < project.drawings().size()) {
        auto remaining = [&](const Drawing& d) { return !prepared.contains(d.id); };
        const auto list = project.drawings();
        auto candidate = list.end();
        if (project.active_id()) {
            const auto& current = project.active();
            const auto n = std::size_t(&current - list.data());
            for (std::size_t distance = 1; distance <= list.size() && candidate == list.end(); ++distance) {
                for (auto direction : {preload_direction, -preload_direction}) {
                    if ((direction > 0 && n + distance >= list.size()) || (direction < 0 && n < distance))
                        continue;
                    const auto i = direction > 0 ? n + distance : n - distance;
                    if (list[i].bank == current.bank && list[i].track == current.track && remaining(list[i])) {
                        candidate = list.begin() + i;
                        break;
                    }
                }
            }
        }
        if (candidate == list.end() && (preferences_.cache_policy.all_tracks || !opts.capture.empty()))
            candidate = std::ranges::find_if(list, remaining);
        if (candidate != list.end())
            request(candidate->id, false, !pinned(candidate->id) && !whole && !target);
    }
    {
        auto used = preview_usage().full_bytes;
        if (used > retained) {
            std::vector<Cached*> victims;
            for (auto& [id, c] : cache)
                if (c.picture && !pinned(id) && id != composition.retain)
                    victims.push_back(&c);
            std::ranges::sort(victims, {}, &Cached::used);
            for (auto* c : victims) {
                if (used <= retained)
                    break;
                used -= c->bytes();
                c->updates.clear();
                c->picture.reset();
                std::vector<PreviewPixel>{}.swap(c->pixels);
                changed = true;
            }
        }
    }
    if (changed || rebuild)
        trim_thumbnails();
    if (changed && scene().contains(Progress))
        scene().set_text(Progress, preview_progress());
    if (modal_previews && scene().contains(732)) {
        const auto usage = preview_usage();
        scene().set_text(732, activity(*this, usage));
        scene().set_text(743, tr("previews.scrub") + memory(usage.sparse_bytes));
        scene().set_text(733, volume(usage.full, usage.full_bytes));
        scene().set_text(734, volume(usage.thumbnails, usage.thumbnail_bytes));
    }
}
void App::preview_panel(ui::Rect v) {
    begin_environment();
    const auto w = std::min(576.f, v.w - 24), h = std::min(364.f, v.h - 24);
    const auto close = [this] { exit_environment([this] { modal_previews = false; }); };
    ui::Widget panel{Dlg, 0, ui::Kind::Modal, {(v.w - w) / 2, (v.h - h) / 2, w, h}, 22};
    panel.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(panel), SettingsClose, close);
    auto usage = preview_usage();
    label(730, Dlg, {22, 14, w - 44, 32}, tr("previews.preview_cache"), 19);
    label(732, Dlg, {22, 52, w - 44, 24}, activity(*this, usage));
    label(735, Dlg, {22, 89, 114, 25}, tr("previews.full_size"));
    label(733, Dlg, {142, 89, w - 164, 25}, volume(usage.full, usage.full_bytes));
    label(736, Dlg, {22, 120, 114, 25}, tr("previews.thumbnails"));
    label(734, Dlg, {142, 120, w - 164, 25}, volume(usage.thumbnails, usage.thumbnail_bytes));
    label(737, Dlg, {22, 160, 114, 31}, tr("previews.keep_in_memory"));
    if (opts.cache_bytes)
        label(738, Dlg, {142, 160, w - 164, 31}, tr("previews.requested_target") + memory(*opts.cache_bytes), 12);
    else
        dropdown(738, Dlg, {142, 160, w - 164, 31},
                 {tr("dialogs.current_light_table_neighbors"), tr("dialogs.entire_cut")},
                 preferences_.keep_all_previews, [this](auto i) { keep_previews(i != 0); });
    label(743, Dlg, {22, 206, w - 44, 21}, tr("previews.scrub") + memory(usage.sparse_bytes), 12);
    label(740, Dlg, {22, 229, w - 44, 21}, tr("previews.excludes_project_data_undo_shared_memory_composites_and"), 12);
    label(741, Dlg, {22, 252, w - 44, 21},
          opts.cache_bytes ? tr("previews.pinned_images_may_exceed_the_target_thumbnails_are")
                           : tr("previews.applies_now_save_in_settings_artwork_and_undo"),
          12);
    button(742, Dlg, {w - 108, h - 49, 86, 32}, tr("dialogs.done"), close, true);
}
}  // namespace retas::studio

namespace retas::studio {
ui::Picture App::layer_tile(std::size_t i) {
    if (!project.active_id() || project.blank())
        return {};
    auto& state = layer_tiles;
    auto key = project.key(project.active_id());
    if (state.serial != project_serial || state.drawing != key || state.crop != appearance.crop_layers) {
        state.ready.clear();
        state.wanted.clear();
        state.serial = project_serial;
        state.drawing = key;
        state.crop = appearance.crop_layers;
    }
    if (auto it = state.ready.find(i); it != state.ready.end())
        return it->second;
    state.wanted.insert(i);
    return {};
}
void App::poll_layer_tiles() {
    using namespace std::chrono_literals;
    auto& tiles = layer_tiles;
    if (tiles.pending.valid()) {
        if (tiles.pending.wait_for(0ms) != std::future_status::ready)
            return;
        auto result = tiles.pending.get();
        if (result.serial == project_serial && result.drawing == tiles.drawing && tiles.crop == result.crop &&
            result.serial == tiles.serial && project.current(result.drawing)) {
            tiles.ready[result.layer] = std::move(result.image);
            tiles.wanted.erase(result.layer);
            redraw(27201);
        }
    }
    if (tiles.wanted.empty() || project_serial != tiles.serial || !project.active_id() || gesture || playing ||
        motion || project.key(project.active_id()) != tiles.drawing || opening.valid() || dragging)
        return;
    const auto i = *tiles.wanted.begin();
    tiles.wanted.erase(i);
    const auto& data = project.active().document->data;
    if (i >= data.layers.size())
        return;
    auto& layer = data.layers.at(i);
    if (layer.opaque || !layer.common.width || !layer.common.height || layer.family == 0x40001000) {
        tiles.ready.emplace(i, nullptr);
        return;
    }
    DocumentData isolated;
    isolated.base = data.base;
    isolated.dga = data.dga;
    isolated.layers.push_back(layer);
    auto& single = isolated.layers.front();
    single.common.flags[1] = single.common.flags[2] = 1;
    single.common.opacity = 100;
    single.appearance.group = 0;
    single.appearance.blend = 0;
    auto reply = LayerTiles::Tile{tiles.serial, tiles.drawing, i, tiles.crop, {}};
    tiles.pending = std::async(
        std::launch::async, [reply = std::move(reply), data = std::move(isolated), wake = window->waker()]() mutable {
            try {
                const int w = data.base.width(), h = data.base.height();
                PreviewOptions opts;
                opts.drawing_plane_inks = opts.drawing_vector_antialias = true;
                PreviewScene scene(data, nullptr, {}, opts);
                // Limit memory for large sheets by reducing strips of the isolated layer.
                const int stride = std::max(1, std::max(w, h) / 512);
                const int tw = (w + stride - 1) / stride, th = (h + stride - 1) / stride;
                auto view = std::make_shared<ui::Image>(tw, th);
                view->color_space = 1;
                for (int y = 0; y < th;) {
                    int n = std::min(th - y, std::max(1, 256 / stride));
                    int rows = std::min(h - y * stride, n * stride);
                    auto part = scene.render_layers({0, y * stride, w, rows});
                    const auto& pixels = part.pixels();
                    for (int j = 0; j < n; ++j)
                        for (int x = 0; x < tw; ++x) {
                            const auto end = std::min(w, (x + 1) * stride);
                            std::uint64_t sums[3]{}, count = 0;
                            for (int v = j * stride; v < std::min(rows, (j + 1) * stride); ++v)
                                for (int u = x * stride; u < end; ++u) {
                                    const auto& px = pixels[std::size_t(v) * w + u];
                                    sums[0] += px.a ? px.r : 255;
                                    sums[1] += px.a ? px.g : 255;
                                    sums[2] += px.a ? px.b : 255;
                                    ++count;
                                }
                            auto p = view->rgba.data() + 4 * (std::size_t(y + j) * tw + x);
                            for (int k = 0; k < 3; ++k)
                                p[k] = std::uint8_t(sums[k] / std::max<std::uint64_t>(1, count));
                            p[3] = 255;
                        }
                    y += n;
                }
                reply.image = media::fit_image(view, 160, reply.crop);
            } catch (const std::exception&) {
            }
            if (wake)
                wake();
            return reply;
        });
}
}  // namespace retas::studio
