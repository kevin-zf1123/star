#include "../../src/studio/media/clip_output.hpp"
#include "../../src/studio/project/cut_presets.hpp"
#include "../../src/document/layer_groups.hpp"
#include "../../src/studio/render/stage_window.hpp"
#include "../../src/studio/media/clip_source.hpp"
#include "../../src/studio/media/clip_timing.hpp"
#include "../../src/studio/media/projected_image.hpp"
#include "retas/operations.hpp"
#include "retas/layer_plane.hpp"
#include "../../src/document/selection/selection_raster.hpp"
#include "retas/studio/session.hpp"
#include "retas/studio/motion.hpp"
#include "retas/studio/gesture.hpp"
#include "retas/vector_color_metadata.hpp"
#include "support.hpp"
#include <iostream>
#include <cmath>
#include <utility>
#include <numeric>
#include <memory>
#if defined(_WIN32) && defined(_MSC_VER)
#include <winsqlite/winsqlite3.h>
#else
#include <sqlite3.h>
#endif

namespace retas::studio {
namespace {
// Simulate an external author changing native CLIP records.
void external_edit(const fs::path& sample, const fs::path& target, const char* change) {
    auto bytes = read_file(sample);
    Reader file(bytes);
    file.take(48);
    const auto offset = file.u64();
    file.take(offset - file.offset());
    require(file.bytes(8) == ascii("CHNKSQLi"), "CLIP table address");
    const auto size = file.u64();
    require(size <= file.remaining(), "CLIP database length");
    sqlite3* raw{};
    const auto result = sqlite3_open(":memory:", &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    require(result == SQLITE_OK, "create test database");
    // An external editor may grow the schema when adding columns and
    // triggers. Retain all external resources and replace only the SQL chunk.
    auto* copy = static_cast<unsigned char*>(sqlite3_malloc64(size));
    require(copy != nullptr, "allocate test database");
    std::copy_n(bytes.data() + file.offset(), size, copy);
    require(sqlite3_deserialize(raw, "main", copy, size, size,
                                SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE) == SQLITE_OK,
            "attach CLIP tables");
    if (sqlite3_exec(raw, change, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error("apply external CLIP edit on " + utf8(target.filename()) + " – " +
                                 sqlite3_errmsg(raw));
    sqlite3_int64 length{};
    std::unique_ptr<unsigned char, decltype(&sqlite3_free)> saved(sqlite3_serialize(raw, "main", &length, 0),
                                                                  sqlite3_free);
    require(saved && length > 0, "serialize externally edited database");
    Writer next;
    next.raw(std::span(bytes).first(8));
    next.u64(bytes.size() - size + std::size_t(length));
    next.raw(std::span(bytes).subspan(16, file.offset() - 24));
    next.u64(length);
    next.raw({saved.get(), std::size_t(length)});
    next.raw(std::span(bytes).subspan(file.offset() + size));
    write_file_atomic(target, next.data);
}

DocumentData artwork(bool red) {
    auto data = make_document(513, 277, 32, 144.);
    data.layers.front().common.name = ascii(red ? "Red" : "Blue");
    auto& raster = *data.active_plane()->raster;
    for (int y = 80; y < 190; ++y)
        for (int x = 120; x < 380; ++x)
            if (y < 100 || y >= 170 || x < 140 || x >= 360)
                raster.set_pixel(x, y, red ? Pixel::rgba8(239, 56, 40) : Pixel::rgba8(20, 80, 213));
    raster.set_pixel(512, 276, Pixel::rgba8(20, 124, 60, 160));
    return data;
}
ImportedAnimation book() {
    ImportedAnimation movie;
    movie.name = "Test";
    ImportedTrack track;
    track.name = "A";
    track.films.push_back({"1", artwork(true), true});
    track.films.push_back({"2", artwork(false)});
    movie.tracks.push_back(std::move(track));
    movie.timelines.push_back({"Main", 24, 0, 0, 0, {{"1", "1", "2", "2", "", "", "1", "1", "1", "2", "2", "2"}}});
    movie.timelines.push_back({"替换", 30, 0, 2, 0, {{"2", "2", "1", "1", "1", "1", "2", "2"}}});
    return movie;
}
void named_track_folders(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    const auto file = root / "named-tracks.clip";
    auto movie = book();
    auto& tree = movie.timelines.front().stage;
    StageNode lane;
    lane.title = "A";
    auto id = tree.add(lane);
    tree.group(std::array{id}, "LO");
    StageNode folder;
    folder.kind = StageKind::Folder;
    folder.title = "作监";
    tree.add(folder);
    movie.timelines.back().stage = tree;
    write_file_atomic(file, media::encode_clip(movie, {65001}));
    auto p = Project::open(file);
    const auto previous = p.resolve(bank, 0, 0);
    const auto parent = p.stage().track(bank, 0)->parent;
    const auto title = std::string("背景 42");
    require(previous && parent && p.rename_track(bank, 0, title) && p.resolve(bank, 0, 0) == previous,
            "editing a CLIP track title broke its exposure");
    require(p.replay_timing(false) && p.track_title(bank, 0) == "A" && p.replay_timing(true) &&
                p.track_title(bank, 0) == title,
            "CLIP folder rename lost its history");
    auto row = p.add_track(bank, "影指定", parent);
    require(row == 1 && p.stage().track(bank, row)->parent == parent && !p.resolve(bank, row, 0),
            "new CLIP track landed outside its group");
    p.select_timeline(1);
    require(p.timeline_tracks() == 2 && p.track_title(bank, row) == "影指定" && !p.resolve(bank, row, 0) &&
                p.track_title(bank, 0) == title && p.resolve(bank, 0, 0),
            "switching timelines detached a shared CLIP animation folder");
    require(p.replay_timing(false) && p.timeline_tracks() == 1 && p.replay_timing(true) && p.timeline_tracks() == 2,
            "undoing the shared CLIP track from another page split the timelines");
    const auto other = std::ranges::find(p.stage().nodes, "作监", &StageNode::title);
    require(other != p.stage().nodes.end(), "second CLIP group missing");
    const auto group_id = other->id;
    refused([&] { p.add_track(bank, "影指定", parent); }, "duplicate name accepted in the same CLIP group");
    auto duplicate = p.add_track(bank, "影指定", group_id);
    require(p.track_title(bank, duplicate) == "影指定" && p.film_track(bank, duplicate) != p.film_track(bank, row),
            "two CLIP groups shared an internal film binding");
    p.finish_cut(p.publish_clip(file, bank, true).get());
    auto reopened = Project::open(file);
    auto track = [&](const Project& project, std::string_view name) -> std::size_t {
        for (const auto& item : project.stage().nodes)
            if (item.kind == StageKind::Artwork && item.title == name && item.parent &&
                project.stage().find(item.parent)->title == "LO")
                return item.row;
        throw std::runtime_error("CLIP lost the animation folder " + std::string(name));
    };
    auto old = track(reopened, title);
    auto fresh = track(reopened, "影指定");
    require(std::ranges::count(reopened.stage().nodes, "影指定", &StageNode::title) == 2,
            "a CLIP folder title was replaced with an internal alias");
    require(old != fresh && reopened.resolve(bank, old, 0) && !reopened.resolve(bank, fresh, 0),
            "native CLIP round trip changed the original exposure or populated a new track");
    reopened.add_drawing(bank, fresh, 0, "1", true);
    reopened.finish_cut(reopened.publish_clip(file, bank, true).get());
    auto written = Project::open(file);
    require(written.resolve(bank, track(written, "影指定"), 0).has_value() && written.timeline_count() == 2,
            "adding the first cel to a named CLIP track lost the folder or the other timeline");
}
void cropped_camera_samples() {
    constexpr int w = 543, h = 260, ow = 177, oh = 105;
    std::vector<PreviewPixel> source(w * h);
    const Rect region{189, 41, 271, 170};
    std::vector<PreviewPixel> pixels(region.width * region.height);
    for (int y = 0; y < region.height; ++y)
        for (int x = 0; x < region.width; ++x) {
            const auto a = std::uint8_t((x * 7 + y * 13) % 256);
            auto ink = preview_behind({}, {std::uint8_t(x), std::uint8_t(y), 130, a});
            pixels[y * region.width + x] = source[(y + region.y) * w + x + region.x] = ink;
        }
    for (auto sample :
         {StageSample{{1, 0, 186, 0, 1, 39}}, StageSample{{.875, .203, 193.071, -.021, 1.7, 42.002}, .6, {5, 7}},
          StageSample{{-.997, .243, 455.89, .2, 1.4, 31.018}, .94, {6, 0}}}) {
        std::vector<PreviewPixel> full(ow * oh), window(ow * oh);
        resample_exposure(source, w, h, full, ow, oh, sample);
        resample_exposure_window(pixels, region.width, region.height, region.x, region.y, window, ow, oh, sample);
        require(window == full, "camera viewport changed cubic phases, opacity or border pixels");
    }
}
void add_native_timelines(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    ImportedAnimation still;
    still.still = artwork(true);
    auto overlay = artwork(false);
    overlay.active_plane()->raster->set_pixel(3, 5, Pixel::rgba8(80, 40, 170));
    overlay.layers.front().appearance.clipped = true;
    still.still->layers.push_back(std::move(overlay.layers.front()));
    const auto sample = root / "clipped-still.clip";
    write_file_atomic(sample, media::encode_clip(still, {65001}));
    auto verify = [&](const auto& file) {
        auto p = Project::open(file);
        require(p.clip_file() && p.can_add_timeline() && !p.sheet() && p.drawings().size() == 1, "no first timeline");
        auto& source = p.active().document->data;
        require(source.layers.size() == 2 && source.layers[1].appearance.clipped, "lost native clipping");
        auto frame = PreviewScene(source).render_layers({0, 0, 513, 277});
        require(!frame.pixel(3, 5).a && frame.pixel(260, 83).b == 213, "clip group painted outside its base");
        p.add_timeline("First", 24, 24, false, bank);
        require(p.resolve(bank, 0, 0) == p.active_id(), "new page did not expose the still");
        p.finish_cut(p.publish_clip(file, bank, true).get());
        auto loaded = Project::open(file);
        require(loaded.clip_file() && loaded.timeline_count() == 1 && loaded.resolve(bank, 0, 0),
                "first page lost on save");
        loaded.add_timeline("Copy", 18, 30, true, bank);
        loaded.finish_cut(loaded.publish_clip(file, bank, true).get());
        auto both = Project::open(file);
        require(both.timeline_count() == 2 && both.timeline_frames(0) == 24 && both.timeline_frames(1) == 18 &&
                    both.active().document->data.layers[1].appearance.clipped && both.resolve(bank, 0, 0),
                "lost a timeline, clipping or shared film");
        auto result = media::read_clip_image(file).native;
        require(result && result->rgba[4 * (513 * 5 + 3) + 3] == 0, "native preview lost coverage on round trip");
    };
    auto older = root / "older-timeline.clip";
    external_edit(sample, older,
                  "ALTER TABLE TimeLine DROP COLUMN SmallestStartFrame;"
                  "ALTER TABLE TimeLine DROP COLUMN BiggestEndFrame;");
    auto minimal = root / "minimal-still.clip";
    external_edit(sample, minimal,
                  "DROP TABLE AnimationCutBank; DROP TABLE TimeLine; DROP TABLE Track;"
                  "DELETE FROM ElemScheme WHERE TableName IN ('AnimationCutBank','TimeLine','Track');"
                  "DELETE FROM ExternalTableAndColumnName WHERE TableName='Track';");
    verify(sample);
    verify(older);
    verify(minimal);
}
void encode(const fs::path& root) {
    auto movie = book();
    for (const auto& page : movie.timelines)
        for (bool legacy : {false, true}) {
            auto action = media::clip_detail::encode_mixer(page, 0, movie.tracks.front(), legacy);
            auto labels =
                media::cel_sequence(action.bytes, page.fps, page.first, static_cast<int>(page.columns[0].size()));
            require(labels == page.columns[0], "CSP timing lost a hold, a gap or a repeated film");
        }
    auto clip = root / "STAR-output.clip";
    write_file_atomic(clip, media::encode_clip(movie, {65001}));
    auto animation = media::read_clip_animation(clip, {65001});
    require(animation && animation->tracks.size() == 1 && animation->tracks[0].films.size() == 2 &&
                animation->tracks[0].sequence == movie.timelines[0].columns[0],
            "shared animation folders");
    auto& first = animation->tracks[0].films[0].drawing;
    require(first.active_plane()->raster->pixel(260, 83) == Pixel::rgba8(239, 56, 40), "red on second tile");
    require(first.active_plane()->raster->pixel(512, 276).a == 160 * 257, "last tile transparency");
    ImportedAnimation still;
    still.still = artwork(false);
    auto single = root / "STAR-still.clip";
    write_file_atomic(single, media::encode_clip(still, {65001}));
    require(!media::read_clip_animation(single, {65001}), "still image turned into a sequence");
    auto image = media::read_clip_image(single);
    require(image.native && image.native->width == 513 && image.native->height == 277, "static canvas size");
    auto imported = Project::open(clip);
    require(imported.clip_file() && !imported.modified() && imported.timeline_count() == 2 &&
                imported.drawings().size() == 2 && imported.timeline_info(1).name == "替换",
            "direct CSP opening");
    constexpr auto bank = ScoreBank::Derived;
    const auto red = imported.resolve(bank, 0, 0);
    require(red && !imported.resolve(bank, 0, 4), "first timeline gap");
    imported.select_timeline(1);
    require(imported.resolve(bank, 0, 0) != red && imported.resolve(bank, 0, 2) == red &&
                imported.sheet()->data().general.fps == 30,
            "second timeline shared cel");
    auto one = Project::open(single);
    require(!one.sheet() && one.clip_file() && one.editable() && !one.modified(), "editable still without a score");
    // The selected layer remains red even while the other page exposes blue.
    movie.selected = 1;
    movie.timelines[1].current = 0;
    const auto active = root / "active.clip";
    write_file_atomic(active, media::encode_clip(movie, {65001}));
    auto visible = media::read_clip_image(active).native;
    require(visible && visible->rgba[4 * (83 * 513 + 260) + 2] == 213, "layer selection overrode exposure");
    movie.selected = 0;
    movie.timelines[0].current = 4;
    write_file_atomic(active, media::encode_clip(movie, {65001}));
    visible = media::read_clip_image(active).native;
    require(visible && !visible->rgba[4 * (83 * 513 + 260) + 3], "a gap resurrected the active layer");
    auto& offset = movie.timelines[0];
    offset.first = -17;
    offset.fps = 23.976;
    offset.scene = 72;
    offset.cut = 109;
    offset.guide = 4;
    for (bool legacy : {false, true}) {
        auto mixer = media::clip_detail::encode_mixer(offset, 0, movie.tracks[0], legacy);
        require(media::cel_sequence(mixer.bytes, offset.fps, offset.first,
                                    static_cast<int>(offset.columns.front().size())) == offset.columns.front(),
                "negative start or fractional frame rate shifted a key");
    }
    movie.timelines[1].columns[0] = {"2", "1"};
    write_file_atomic(active, media::encode_clip(movie, {65001}));
    auto short_clip = Project::open(active);
    require(short_clip.frame_rate() == 23.976 && short_clip.timeline_frames(1) == 2,
            "fractional playback rate or short play range");
    auto saved = short_clip.publish_clip(root / "short.clip", bank, false).get();
    auto read = media::read_clip_document(saved.project_file, {65001});
    require(read && read->timelines[0].scene == 72 && read->timelines[0].cut == 109 && read->timelines[0].guide == 4,
            "scene and cut metadata");
    require(read && read->timelines[0].first == -17 && read->timelines[0].fps == offset.fps &&
                read->timelines[1].columns[0].size() == 2,
            "SXF padding or rounded FPS leaked into CSP output");
}
void layered_artwork(const fs::path& root) {
    auto coverage = [](std::uint8_t inside) {
        auto mask = std::make_shared<Raster>(513, 277, 8, 144);
        for (auto [x, y] : {std::pair{128, 88}, std::pair{512, 276}}) {
            auto block = std::make_shared<Bytes>(mask->tile_bytes(), 0);
            (*block)[(y % 256) * 256 + x % 256] = inside;
            mask->tiles[{x / 256, y / 256}] = std::move(block);
        }
        return mask;
    };
    auto make = [&] {
        auto d = artwork(false);
        auto red = artwork(true);
        d.layers.push_back(red.layers.front());
        d.current_layer = 1;
        auto& style = d.layers.back().appearance;
        style.mask = coverage(87);
        style.mask_enabled = false;
        style.label = 0x123abc;
        style.group = 12;
        d.layers.front().appearance.group = 11;
        d.groups = {{11, 0, 0, "Character", 0, 21, true},
                    {12, 11, 1, "Lineart", 0, 100, true},
                    {13, 11, 2, "Empty", 0, 100, false}};
        d.groups[0].label = 0xff5a5a;
        d.groups[0].mask = coverage(184);
        d.groups[1].label = 0x53d8ec;
        d.groups[1].collapsed = true;
        folders::rebuild_effects(d);
        return d;
    };
    const auto path = root / "art-folders.clip";
    ImportedAnimation picture;
    picture.name = "Layers";
    picture.paper = ClipPaper{};
    picture.still = make();
    auto& source = *picture.still;
    write_file_atomic(path, media::encode_clip(picture, {65001}));
    auto p = Project::open(path);
    auto& doc = *p.active().document;
    const auto& d = doc.data;
    auto verify = [&](const DocumentData& fresh) {
        require(fresh.groups.size() == 3 && fresh.layers.size() == 2 && fresh.current_layer == 1,
                "missing active layer or empty group");
        auto& parent = fresh.groups[0];
        auto& child = fresh.groups[1];
        auto& style = fresh.layers[1].appearance;
        require(child.parent == parent.id && child.label == 0x53d8ec && child.collapsed && parent.label == 0xff5a5a &&
                    parent.opacity == 21 && fresh.groups[2].parent == parent.id && !fresh.groups[2].visible &&
                    style.label == 0x123abc && style.group == child.id && fresh.layers[0].common.opacity == 100 &&
                    fresh.layers[1].common.opacity == 100,
                "group style, depth or local opacity changed");
        require(parent.mask && parent.mask->pixel(128, 88).a == 184 * 257 && style.mask && !style.mask_enabled &&
                    style.mask->pixel(512, 276).a == 87 * 257 && !style.mask->pixel(0, 0).a &&
                    fresh.layers[1].planes[0].raster->pixel(512, 276) == Pixel::rgba8(20, 124, 60, 160),
                "disabled mask, folder mask or hidden RGB changed");
        auto shown = PreviewScene(fresh).render_layers({120, 80, 40, 20});
        require(shown.pixel(128, 88).a > 35 && shown.pixel(128, 88).a < 42 && !shown.pixel(129, 88).a,
                "folder mask or opacity applied to the wrong coverage");
    };
    verify(d);
    auto layout = cut_presets::from_clip(path, {65001});
    require(layout.spec.structure && layout.spec.structure->stage.nodes.size() == 4 &&
                layout.spec.structure->fixed.empty() && layout.spec.structure->paper && layout.spec.width == 513 &&
                layout.spec.height == 277,
            "a still template kept painted content or lost its folders and paper");
    auto empty = Project::create_cut(layout.spec);
    require(empty.drawings().size() == 1 && empty.frame_count() == 24 && empty.active().document->data.dga,
            "a still template did not get a fresh animation track");
    const auto before = d.groups.front().id;
    doc.transact("Change mask and folder", [&](DocumentData& live) {
        auto& a = live.layers.back().appearance;
        a.mask_enabled = true;
        a.mask = coverage(151);
        a.label = 0x00face;
        live.groups[1].name = "Red line";
        live.groups[1].collapsed = false;
        live.groups[1].label.reset();
        live.groups[0].mask_enabled = false;
        live.groups[0].opacity = 75;
        auto new_parent = live.groups[2].id;
        live.groups[1].parent = new_parent;
        live.groups[2].visible = true;
        folders::rebuild_effects(live);
    });
    for (int n = 0; n < 2; ++n)
        p.finish_cut(p.publish_clip(path, ScoreBank::Derived, true).get());
    auto reopened = Project::open(path);
    const auto& result = reopened.active().document->data;
    const auto& style = result.layers.back().appearance;
    require(result.groups.size() == 3 && result.groups[0].id == before && result.groups[1].name == "Empty" &&
                result.groups[2].name == "Red line" && result.groups[2].parent == result.groups[1].id &&
                !result.groups[2].collapsed && !result.groups[2].label && !result.groups[0].mask_enabled &&
                result.groups[0].opacity == 75 && style.label == 0x00face && style.mask_enabled &&
                style.coverage(128, 88) == 151 && style.coverage(512, 276) == 151 && style.coverage(129, 88) == 0 &&
                result.layers.back().planes.front().raster->same_pixels(*source.layers.back().planes.front().raster),
            "repeated in-place saves lost the new hierarchy or baked a mask into the pixels");
    auto& edited = *reopened.active().document;
    edited.transact("Release group", [](DocumentData& live) {
        folders::Tree tree(live);
        tree.ungroup(live.groups.back().id);
        tree.publish(live);
        live.layers.back().appearance.mask.reset();
    });
    reopened.finish_cut(reopened.publish_clip(path, ScoreBank::Derived, true).get());
    auto plain = Project::open(path);
    const auto& ungrouped = plain.active().document->data;
    require(ungrouped.groups.size() == 2 && !ungrouped.layers.back().appearance.mask &&
                ungrouped.layers.back().appearance.group == ungrouped.groups.back().id,
            "ungrouping or removing a native mask left stale content");
    auto fill = root / "fill-source.clip";
    write_file_atomic(fill, media::encode_clip(picture, {65001}));
    external_edit(fill, fill,
                  "UPDATE Layer SET LayerType=2,GradationFillInfo=x'12340506',DrawToRenderOffscreenType=60,"
                  "LayerOffsetX=-44,LayerRenderOffscrOffsetX=44,LayerMaskOffscrOffsetX=44 WHERE LayerName='Red'");
    auto painted = Project::open(fill);
    painted.active().document->transact("Tint label",
                                        [](auto& data) { data.layers.back().appearance.label = 0x51a0b1; });
    painted.finish_cut(painted.publish_clip(fill, ScoreBank::Derived, true).get());
    auto copy = root / "fill-export.clip";
    (void)painted.publish_clip(copy, ScoreBank::Derived, false).get();
    auto check_fill = [](const fs::path& file, bool native) {
        using namespace media::clip_detail;
        Chunks chunks(file);
        auto db = database(chunks);
        Query row(db.get(), "SELECT * FROM Layer WHERE LayerName='Red'");
        require(row.step() && row.integer("LayerType") == (native ? 2 : 3) && row.integer("LayerLayerMaskMipmap") &&
                    row.data("GradationFillInfo") == (native ? Bytes{0x12, 0x34, 5, 6} : Bytes{}) &&
                    row.integer("DrawToRenderOffscreenType") == (native ? 60 : 0) && row.integer("LayerOffsetX") == -44,
                "native fill lost its recipe, mask or original placement");
    };
    check_fill(copy, true);
    painted.active().document->transact("Paint inside fill", [](auto& data) {
        auto& plane = data.layers.back().planes.front();
        plane.raster->set_pixel(6, 8, Pixel::rgba8(10, 20, 30));
        plane.pixels_changed = true;
    });
    painted.finish_cut(painted.publish_clip(fill, ScoreBank::Derived, true).get());
    check_fill(fill, false);
    auto animation = book();
    animation.tracks[0].films[0].drawing = make();
    const auto cel_file = root / "cel-art-folders.clip";
    write_file_atomic(cel_file, media::encode_clip(animation, {65001}));
    auto shot = Project::open(cel_file);
    verify(shot.active().document->data);
    require(shot.timeline_count() == 2 && shot.sheet()->data().derived_layers.size() == 1,
            "drawing folders were added to the timeline");
}
void cut_templates(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    auto source = book();
    source.timelines.resize(1);
    auto& page = source.timelines.front();
    auto& stage = page.stage;
    source.paper = ClipPaper{"Warm", {0xff00ff00u, 0xeef0eef0u, 0xab00ab00u}, 219, true};
    for (std::size_t row = 0; row < 3; ++row) {
        if (row) {
            auto& track = source.tracks.emplace_back();
            track.name = "A";
            // Ordinary drawings held for the whole original cut must be discarded.
            track.films.push_back({"14", artwork(false)});
            page.columns.emplace_back(12, "14");
        }
        StageNode node;
        node.title = "A";
        node.row = row;
        auto id = stage.add(node);
        stage.group(std::array{id}, row == 0 ? "Key" : row == 1 ? "Corrections" : "Other");
    }
    auto& hold = source.tracks.emplace_back();
    hold.name = "Frame";
    hold.stationary = true;
    hold.films.push_back({"1", artwork(true)});
    page.columns.emplace_back(12, "1");
    StageNode guide;
    guide.row = 3;
    guide.title = hold.name;
    stage.add(guide);
    auto& tint = source.tracks.emplace_back();
    tint.name = "Paper tint";
    auto raster = make_document(513, 277, 32, 144.);
    auto& plane = *raster.active_plane()->raster;
    for (int y = 0; y < plane.height; ++y)
        for (int x = 0; x < plane.width; ++x)
            plane.set_pixel(x, y, Pixel::rgba8(255, 237, 70, 97));
    tint.films.push_back({"1", std::move(raster)});
    page.columns.emplace_back(12, "1");
    guide.row = 4;
    guide.title = tint.name;
    guide.parent = stage.track(bank, 1)->parent;
    stage.add(guide);
    const auto file = root / "sample-layout.clip";
    auto original = media::encode_clip(source, {65001});
    write_file_atomic(file, original);
    auto preset = cut_presets::from_clip(file, {65001});
    auto& spec = preset.spec;
    require(spec.structure && spec.structure->fixed.size() == 2 && spec.tracks == 5 && spec.structure->paper &&
                spec.structure->paper->name == "Warm",
            "template guessed that a full-length drawing was stationery");
    auto structure = std::make_shared<CutStructure>(*spec.structure);
    for (auto& n : structure->stage.nodes)
        if (n.kind == StageKind::Artwork && n.title == "A" && structure->stage.path(n.id) == "Key")
            structure->drawing = n.id;
    spec.structure = structure;
    spec.vector = false;
    spec.frames = 37;
    spec.hold = 3;
    spec.drawings = 4;
    spec.fps = 25;
    preset.title = "Test layout";
    auto destination = cut_presets::location(root / "preferences.json", preset.title);
    fs::create_directories(destination.parent_path());
    cut_presets::write(destination, preset);
    auto bytes = read_file(destination);
    bytes.pop_back();
    refused([&] { (void)cut_presets::decode(bytes); }, "truncated stationary page accepted");
    refused([&] { (void)cut_presets::location(root / "preferences.json", "../escape"); }, "cut preset path traversal");
    auto restored = cut_presets::read(destination);
    require(restored.title == preset.title && restored.spec.structure->stage == structure->stage &&
                restored.spec.structure->fixed.size() == 2 && restored.spec.structure->paper == structure->paper &&
                restored.format == 3 && restored.spec.structure->drawing == structure->drawing,
            "preset lost its structure");
    require(read_file(file) == original, "reading a template rewrote its source");
    auto unfilled = restored;
    unfilled.spec.drawings = 0;
    auto fixed_only = Project::create_cut(cut_presets::decode(cut_presets::encode(unfilled)).spec);
    require(fixed_only.drawings().size() == structure->fixed.size(),
            "zero new cels should retain only the fixed template artwork");
    for (const auto& node : structure->stage.nodes)
        if (node.kind == StageKind::Artwork)
            for (int f = 0; f < spec.frames; ++f)
                require(fixed_only.resolve(bank, node.row, f).has_value() == structure->fixed.contains(node.id),
                        "zero initial cels inserted a designation or removed a fixed frame");
    auto next = Project::create_cut(restored.spec);
    auto inspect = [&](const Project& p, std::size_t added) {
        require(p.timeline_count() == 1 && p.timeline_frames(0) == 37 && p.drawings().size() == 6 + added &&
                    p.stage().nodes.size() == 8 && p.clip_paper() && p.clip_paper()->opacity == 219 &&
                    p.sheet()->data().general.fps == 25,
                "template lost paper, timing or groups");
        unsigned fixed = 0, rows = 0;
        for (const auto& node : p.stage().nodes) {
            if (node.group())
                continue;
            if (node.title == "Frame" || node.title == "Paper tint") {
                ++fixed;
                auto id = p.resolve(bank, node.row, 0);
                require(id && id == p.resolve(bank, node.row, 36) && p.drawing(*id).stationary,
                        "fixed paper left the cut");
                const auto& image = p.drawing(*id).document->data;
                require(image.layers.size() == 1 && image.layers[0].planes[0].raster &&
                            image.layers[0].planes[0].raster->pixel(135, 84).r > 220,
                        "missing fixed template pixels");
                continue;
            }
            require(node.title == "A", "duplicate native track name was replaced by a filesystem alias");
            ++rows;
            auto path = p.stage().path(node.id);
            for (unsigned frame = 0; frame < 37; ++frame) {
                auto id = p.resolve(bank, node.row, frame);
                if (path == "Key") {
                    require(id && p.drawing(*id).number == std::to_string(1 + std::min(3u, frame / 3)) &&
                                !p.drawing(*id).document->data.layers[0].planes[0].raster->pixel(135, 84).a,
                            "original art or exposure survived template instantiation");
                } else
                    require(!id && (path == "Corrections" || path == "Other"), "empty sibling gained an exposure");
            }
        }
        require(fixed == 2 && rows == 3, "template track count");
    };
    inspect(next, 0);
    auto path = root / "cut-from-template.clip";
    next.finish_cut(next.publish_clip(path, bank, true).get());
    auto p = Project::open(path);
    inspect(p, 0);
    p.finish_cut(p.publish_clip(path, bank, true).get());
    auto q = Project::open(path);
    inspect(q, 0);
    auto row = std::ranges::find_if(
        q.stage().nodes, [&](const StageNode& a) { return a.title == "A" && q.stage().path(a.id) == "Corrections"; });
    require(row != q.stage().nodes.end(), "missing correction target");
    q.add_unexposed(q.film_track(bank, row->row), {{"Imported", artwork(false)}});
    q.finish_cut(q.publish_clip(path, bank, true).get());
    auto check = Project::open(path);
    inspect(check, 1);
    auto file_track = std::ranges::find_if(check.stage().nodes, [&](const StageNode& a) {
        return a.title == "A" && check.stage().path(a.id) == "Corrections";
    });
    require(file_track != check.stage().nodes.end() &&
                std::ranges::any_of(check.drawings(),
                                    [&](const Drawing& d) {
                                        return d.track == check.film_track(bank, file_track->row).name &&
                                               (d.clip_name == "Imported" || d.number == "Imported");
                                    }),
            "image was registered on a different same-named track");
    // A standalone STAR package stores the composition alongside the native score.
    auto custom = cut_presets::standard(2);
    require(custom.paper && custom.paper->visible, "customizing tracks dropped the default paper");
    auto camera = custom.stage.group(std::array{custom.drawing}, "Camera", 96, 80);
    custom.stage.group(std::array{camera}, "Scene");
    CutSpec basic;
    basic.tracks = 2;
    basic.width = 160;
    basic.height = 100;
    basic.bank = ScoreBank::Primary;
    basic.structure = std::make_shared<CutStructure>(std::move(custom));
    auto zip = root / "grouped-cut.zip";
    auto pjt = Project::create_cut(basic);
    pjt.finish_cut(pjt.publish_cut(zip, basic.bank, true).get());
    auto reopen = Project::open(zip);
    auto* target = reopen.stage().track(basic.bank, 0);
    require(target && reopen.stage().path(target->id) == "Scene / Camera" && reopen.stage().camera() &&
                reopen.sheet()->data().primary_layers.size() == 2 && reopen.resolve(basic.bank, 0, 0),
            "package failed to retain template camera or authored bank");
    basic.drawings = 0;
    auto empty = Project::create_cut(basic);
    const auto blank_clip = root / "empty-custom.clip";
    empty.finish_cut(empty.publish_clip(blank_clip, basic.bank, true).get());
    auto no_cels = Project::open(blank_clip);
    const auto* first = no_cels.stage().track(ScoreBank::Derived, 0);
    require(first && no_cels.stage().path(first->id) == "Scene / Camera" && no_cels.drawings().empty() &&
                no_cels.drawing_base() && no_cels.drawing_base()->width() == 160 &&
                no_cels.drawing_base()->height() == 100 && no_cels.timeline_tracks() == 2,
            "CLIP did not retain the empty camera hierarchy and canvas");
}
void dropped_cels(const fs::path& root) {
    const auto file = root / "unexposed.clip";
    auto source = book();
    for (auto& page : source.timelines) {
        StageNode a;
        a.title = "A";
        auto id = page.stage.add(a);
        page.stage.group(std::array{id}, "Scene");
    }
    write_file_atomic(file, media::encode_clip(source, {65001}));
    auto p = Project::open(file);
    const auto lane = p.film_track(ScoreBank::Derived, 0);
    const auto group = p.stage().track(ScoreBank::Derived, 0)->parent;
    const auto old = encode_score(p.sheet()->data());
    const auto first = p.active_id();
    const auto original_stage = p.stage();
    const auto ids = p.add_unexposed(lane, {{"1", artwork(true)}, {"1", artwork(false)}});
    const auto others = p.add_unexposed({}, {{"Original", artwork(false)}});
    const auto extra = p.add_unexposed({}, {{"Location", artwork(true)}}, group);
    require(ids.size() == 2 && others.size() == 1 && extra.size() == 1 && p.active_id() == first &&
                p.drawings().size() == 6 && p.stage() == original_stage && encode_score(p.sheet()->data()) == old &&
                p.modified(),
            "dropping cels changed the active sheet, stage or cel");
    const auto count = p.drawings().size();
    refused([&] { p.add_unexposed(lane, {{"valid", artwork(true)}, {"invalid", make_document(50, 50)}}); },
            "invalid batch was accepted");
    require(p.drawings().size() == count && p.active_id() == first, "invalid batch partially registered cels");
    auto inspect = [&](const fs::path& path) {
        auto q = Project::open(path);
        require(q.drawings().size() == 6 && q.timeline_count() == 2, "lost unexposed CLIP films");
        const auto parent = q.stage().track(ScoreBank::Derived, 0)->parent;
        require(
            std::ranges::count_if(q.drawings(), [](const Drawing& d) { return d.loose_parent == StageId(0); }) == 1 &&
                std::ranges::count_if(q.drawings(), [parent](const Drawing& d) { return d.loose_parent == parent; }) ==
                    1,
            "unassigned cels did not keep their folder");
        for (std::size_t i = 0; i < 2; ++i) {
            q.select_timeline(i);
            const auto& columns = q.sheet()->data().derived_layers;
            require(columns.size() == 1 && q.stage().nodes.size() == 2, "unassigned cels appeared as timeline rows");
            const auto& expected = source.timelines[i].columns.front();
            for (std::size_t f = 0; f < expected.size(); ++f) {
                auto selected = q.resolve(ScoreBank::Derived, 0, f);
                require((selected ? q.drawing(*selected).number : std::string{}) == expected[f],
                        "a dropped cel replaced an exposure");
            }
        }
    };
    p.finish_cut(p.publish_clip(file, ScoreBank::Derived, true).get());
    inspect(file);
    auto repeated = Project::open(file);
    repeated.finish_cut(repeated.publish_clip(file, ScoreBank::Derived, true).get());
    inspect(file);
    auto copy = root / "unexposed-copy.clip";
    (void)repeated.publish_clip(copy, ScoreBank::Derived, false).get();
    inspect(copy);

    ImportedAnimation drawing;
    drawing.name = "Single";
    drawing.still = artwork(true);
    const auto still = root / "unassigned-still.clip";
    write_file_atomic(still, media::encode_clip(drawing, {65001}));
    auto one = Project::open(still);
    one.add_unexposed({}, {{"Loose", artwork(false)}});
    one.finish_cut(one.publish_clip(still, ScoreBank::Derived, true).get());
    auto opened = Project::open(still);
    require(!opened.sheet() && opened.drawings().size() == 2 && opened.drawings().back().loose_parent == StageId(0) &&
                opened.active().document->data.layers.size() == 1,
            "dropping into a still created a track or painted the base");
}
void track_appearance(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    const auto file = root / "track-appearance.clip";
    const auto external = root / "external-appearance.clip";
    auto source = book();
    for (auto& page : source.timelines) {
        StageNode node;
        node.title = "A";
        page.stage.add(node);
    }
    source.paper = ClipPaper{};
    source.paper->opacity = 107;
    source.paper->visible = false;
    write_file_atomic(file, media::encode_clip(source, {65001}));
    auto p = Project::open(file);
    auto tree = p.stage();
    auto& look = tree.nodes.front().look;
    look.visible = false;
    look.opacity = 37;
    look.tint = 0x267bbe;
    look.mode = PreviewReferenceMode::Monotone;
    look.set_range(1, 3, true);
    const auto expected = look;
    const auto key = tree.nodes.front().source;
    const auto sheet = encode_score(p.sheet()->data());
    p.set_stage(std::move(tree));
    require(encode_score(p.sheet()->data()) == sheet, "applied track look rewrote the score");
    auto verify = [&](const fs::path& path) {
        using namespace media::clip_detail;
        Chunks parts(path);
        auto db = database(parts);
        Query row(db.get(), "SELECT LayerOpacity,LayerVisibility FROM Layer WHERE AnimationFolder=1");
        require(row.step() && row.integer("LayerOpacity") == 95 && !(row.integer("LayerVisibility") & 1) && !row.step(),
                "CLIP native appearance missing or compounded on save");
        auto q = Project::open(path);
        const auto* track = q.stage().track(bank, 0);
        require(track && track->look == expected && q.clip_paper() == source.paper,
                "CLIP lost per-hold eyes, opacity, tint or hidden paper");
        auto drawing = q.resolve(bank, 0, 0);
        require(drawing && q.drawing(*drawing).document->data.layers.front().common.opacity == 100,
                "CLIP track multiplier was baked into the drawing");
        auto tracks = MotionSelection{}.resolve(q.sheet()->data(), bank, 0, &q.stage());
        require(tracks.size() == 1, "a visible hold was dropped with its hidden track");
        const auto clip = MotionPlan::capture(q, tracks, 0, 3, false).result;
        auto at = [&](std::size_t f) -> const MotionExposure& { return clip.unique.at(clip.frames.at(f)); };
        require(at(0).drawings.empty() && at(1).drawings.size() == 1 && at(2).drawings.size() == 1 &&
                    at(1).drawings != at(2).drawings && at(3).drawings.empty() && at(2).styles.front().opacity == 37 &&
                    at(1).styles.front().tint == 0x267bbe,
                "authored frames lost their timed appearance");
        q.select_timeline(1);
        const auto& other = q.stage().track(bank, 0)->look;
        require(other.changes.empty() && other.opacity == 37 && other.mode == expected.mode && other.visible == false,
                "shared track style or per-page eye isolation lost");
    };
    p.finish_cut(p.publish_clip(file, bank, true).get());
    verify(file);
    auto again = Project::open(file);
    again.finish_cut(again.publish_clip(file, bank, true).get());
    verify(file);
    const auto standalone = root / "appearance-copy.clip";
    (void)again.publish_clip(standalone, bank, false).get();
    verify(standalone);
    auto sql = "UPDATE Layer SET LayerOpacity=128, LayerVisibility=1 WHERE MainId=" + std::to_string(key);
    external_edit(file, external, sql.c_str());
    auto altered = Project::open(external);
    const auto& actual = altered.stage().track(bank, 0)->look;
    require(actual.visible == true && actual.opacity == 100 && actual.tint == expected.tint &&
                altered.drawing(*altered.resolve(bank, 0, 0)).document->data.layers.front().common.opacity == 50,
            "stale display settings overrode an external native edit");
    auto reset = again.stage();
    reset.nodes.front().look = {};
    again.set_stage(std::move(reset));
    again.finish_cut(again.publish_clip(file, bank, true).get());
    auto plain = Project::open(file);
    require(plain.stage().track(bank, 0)->look == StageLook{} &&
                plain.drawing(*plain.resolve(bank, 0, 0)).document->data.layers.front().common.opacity == 100,
            "clearing the multiplier retained stale native opacity");
}
void camera_animation(const fs::path& root) {
    using enum StageAxis;
    constexpr auto bank = ScoreBank::Derived;
    auto movie = book();
    movie.timelines.front().first = -4;
    auto& scene = movie.timelines.front().stage;
    StageNode art;
    art.title = "A";
    const auto a = scene.add(art);
    auto folder = scene.group(std::array{a}, "作監");
    const auto camera = scene.group(std::array{folder}, "カメラ 1", 320, 180);
    auto& cam = *scene.find(camera);
    cam.motion[PositionX].base = 252;
    cam.motion[PositionY].base = 146;
    cam.motion[PositionX].set({0, 241, Interpolation::Bezier, 0, 1.25});
    cam.motion[PositionX].set({10, 269, Interpolation::Linear, -.25});
    cam.motion[Scale].set({1, 80, Interpolation::Hold});
    cam.motion[Scale].set({6, 115});
    cam.motion[Angle].base = -17;
    scene.find(a)->value(Opacity, 2, 35, true);
    scene.find(a)->value(Opacity, 11, 100, true);
    auto file = root / "frame-group.clip";
    write_file_atomic(file, media::encode_clip(movie, {65001}));
    auto p = Project::open(file);
    const auto index = media::clip_catalog(file, true);
    require(index.playback && index.playback->pages.size() == 2, "CLIP preview missed a second sheet");
    auto& playback = *index.playback;
    auto& page = playback.pages.front();
    auto picture = playback.render(page, 0, page.visible);
    auto on = [&](const auto& picture) {
        std::size_t solid{};
        for (std::size_t i = 3; i < picture->rgba.size(); i += 4)
            solid += picture->rgba[i] > 0;
        return solid;
    };
    require(page.first == -4 && page.frames == 12 && page.tree.camera() && picture->width == 320 &&
                picture->height == 180 && on(picture),
            "scrub an actual camera exposure");
    auto original = playback.render(page, 0, page.visible, false);
    require(original->width == 513 && original->height == 277 && on(original) &&
                playback.render(page, 0, page.visible)->rgba == picture->rgba,
            "bypassing the camera changed subsequent exposure or cropped the source");
    require(!on(playback.render(page, 0, {})) && !on(playback.render(page, 5, page.visible)) &&
                on(playback.render(page, 2, page.visible)),
            "clear filter, scrub gap and return to exposed art");
    auto restored = p.stage();
    const auto* lens = restored.camera();
    require(lens && lens->title == "カメラ 1" && lens->width == 320 && lens->height == 180, "CLIP 2D camera gate");
    const auto* lane = restored.track(bank, 0);
    require(lane && lane->role == StageRole::Supervisor && restored.path(lane->id) == "カメラ 1 / 作監",
            "CLIP nested folder paths and roles");
    require(lens->motion[PositionX].keys.size() == 2 && lens->motion[PositionX].at(4) == cam.motion[PositionX].at(4) &&
                lens->motion[Scale].at(5) == 80 && lens->motion[Scale].at(6) == 115 &&
                lane->motion[Opacity].at(2) == 35,
            "CLIP camera and cel curve interpolation");
    auto id = lens->id;
    auto layer = lane->id;
    auto group = lane->parent;
    restored.find(id)->value(Angle, 8, 45, true);
    restored.find(layer)->value(Opacity, 5, 80, true);
    restored.find(group)->title = "総作監";
    p.set_stage(restored);
    require(p.stage().track(bank, 0)->role == StageRole::Chief, "folder rename did not update the track filter");
    p.select_timeline(1);
    require(p.stage().find(group) && p.stage().find(group)->title == "総作監" &&
                !p.stage().find(id)->motion[Angle].find(8),
            "shared native folders retain independent curves");
    p.select_timeline(0);
    p.finish_cut(p.publish_clip(file, bank, true).get());
    auto check = Project::open(file);
    auto moved = check.stage();
    require(moved.camera() && moved.camera()->motion[Angle].at(8) == 45 &&
                moved.track(bank, 0)->motion[Opacity].at(5) == 80 && moved.track(bank, 0)->role == StageRole::Chief,
            "native in-place camera update");
    auto paused = moved;
    paused.find(id)->enabled = false;
    paused.find(layer)->enabled = false;
    check.set_stage(paused);
    check.finish_cut(check.publish_clip(file, bank, true).get());
    auto disabled = Project::open(file);
    const auto& suspended = disabled.stage();
    require(!suspended.camera() && suspended.find(id) && !suspended.find(id)->enabled &&
                !suspended.find(layer)->enabled && suspended.find(id)->motion[Angle].at(8) == 45 &&
                suspended.find(layer)->motion[Opacity].at(5) == 80,
            "turning off keyframes erased their values");
    disabled.set_stage(moved);
    disabled.finish_cut(disabled.publish_clip(file, bank, true).get());
    p = Project::open(file);
    require(p.stage().camera() && p.stage().find(layer)->enabled && p.stage().find(layer)->motion[Opacity].at(5) == 80,
            "re-enabled camera did not resume its curves");
    restored.dissolve(id);
    restored.dissolve(group);
    auto next = restored.group(std::array{layer}, "演出");
    p.set_stage(restored);
    p.finish_cut(p.publish_clip(file, bank, true).get());
    restored.find(next)->value(PositionY, 3, 18, true);
    p.set_stage(restored);
    p.finish_cut(p.publish_clip(file, bank, true).get());
    check = Project::open(file);
    auto again = check.stage();
    require(!again.camera() && again.nodes.size() == 2 && again.track(bank, 0) &&
                again.find(again.track(bank, 0)->parent)->motion[PositionY].at(3) == 18 &&
                again.path(again.track(bank, 0)->id) == "演出" && check.drawings().size() == 2 &&
                check.resolve(bank, 0, 0) && !check.resolve(bank, 0, 4) && check.timeline_count() == 2,
            "native regroup, repeat save, animation gaps and drawing identity");
}
void transparent_ink(const fs::path& root) {
    ImportedAnimation source;
    source.still = artwork(true);
    auto& layer = source.still->layers.front();
    layer.common.opacity = 50;
    const auto edge = Pixel::rgba8(255, 27, 0, 10);
    layer.planes[0].raster->set_pixel(256, 39, edge);
    const auto file = root / "transparent-ink.clip";
    write_file_atomic(file, media::encode_clip(source, {65001}));
    auto verify = [&](const Project& p) {
        const auto& drawing = p.active().document->data;
        const auto& pixels = *drawing.active_plane()->raster;
        require(drawing.layers.front().common.opacity == 50 && pixels.pixel(256, 39) == edge &&
                    pixels.pixel(512, 276) == Pixel::rgba8(20, 124, 60, 160),
                "CLIP baked the layer opacity or rounded a translucent ink colour");
        const auto pic = media::read_clip_image(p.source_path()).native;
        const auto at = 4 * (39 * 513 + 256);
        require(pic && pic->rgba[at] == 255 && pic->rgba[at + 1] == 27 && pic->rgba[at + 3] == 5,
                "CLIP preview applied opacity twice");
    };
    auto p = Project::open(file);
    verify(p);
    p.active().document->transact("Edit a different tile", [](auto& d) {
        auto& plane = *d.active_plane();
        plane.raster->set_pixel(12, 23, Pixel::rgba8(61, 47, 90, 77));
        plane.pixels_changed = true;
    });
    p.finish_cut(p.publish_clip(file, ScoreBank::Derived, true).get());
    auto saved = Project::open(file);
    verify(saved);
    require(saved.active().document->data.active_plane()->raster->pixel(12, 23) == Pixel::rgba8(61, 47, 90, 77),
            "saving an edited CLIP changed a semi-transparent pixel");
}
void legacy_resources(const fs::path& root) {
    using namespace media::clip_detail;
    const auto base = root / "native-timing.clip";
    const auto file = root / "tracked-timing.clip";
    write_file_atomic(base, media::encode_clip(book(), {65001}));
    constexpr auto trigger =
        "CREATE TRIGGER ExternalUpdateOfTrackActionMixerOnTrack UPDATE OF TrackActionMixer ON Track "
        "BEGIN INSERT INTO RemovedExternal(ExternalID) VALUES(OLD.TrackActionMixer); END";
    external_edit(base, file, trigger);
    auto p = Project::open(file);
    const auto bank = ScoreBank::Derived;
    require(p.resolve(bank, 0, 2).has_value(), "missing source exposure");
    p.mark_blank(bank, 0, 2);
    p.finish_cut(p.publish_clip(file, bank, true).get());
    require(!Project::open(file).resolve(bank, 0, 2), "old CSP layer tracking blocked a native timeline save");
    Chunks chunks(file);
    sqlite3* raw{};
    require(sqlite3_open(":memory:", &raw) == SQLITE_OK, "inspect saved resource records");
    Db db(raw, sqlite3_close);
    require(sqlite3_deserialize(raw, "main", chunks.sql.data(), chunks.sql.size(), chunks.sql.size(),
                                SQLITE_DESERIALIZE_READONLY) == SQLITE_OK,
            "inspect native resource tracking");
    Query result(raw, "SELECT sql,(SELECT count(*) FROM RemovedExternal) AS pending FROM sqlite_master "
                      "WHERE type='trigger'");
    require(result.step() && result.text("sql") == trigger && !result.integer("pending") && !result.step(),
            "CSP resource tracking was executed or lost while saving");
    const auto other = root / "unknown-tracking.clip";
    external_edit(base, other,
                  "CREATE TRIGGER ExternalUpdateOfTrackActionMixerOnTrack UPDATE OF TrackActionMixer ON Track "
                  "BEGIN INSERT INTO RemovedExternal(ExternalID) VALUES(NEW.TrackActionMixer); END");
    const auto original = read_file(other);
    auto unsupported = Project::open(other);
    unsupported.mark_blank(bank, 0, 2);
    refused([&] { (void)unsupported.publish_clip(other, bank, true).get(); }, "wrote an unrecognized resource trigger");
    require(read_file(other) == original, "failed write changed the original CLIP");
    const auto fresh = root / "new-timing.clip";
    (void)unsupported.publish_clip(fresh, bank, true).get();
    require(!Project::open(fresh).resolve(bank, 0, 2), "Save As could not preserve a timeline edit");
}
void paper(const fs::path& root) {
    auto movie = book();
    movie.paper = ClipPaper{"用紙", {0x23232323, 0x77777777, 0xc3c3c3c3}, 256, true};
    auto file = root / "color-paper.clip";
    write_file_atomic(file, media::encode_clip(movie, {65001}));
    auto check = [&](const fs::path& path, const ClipPaper& expected) {
        auto source = media::read_clip_document(path, {65001});
        require(source && source->paper == expected && source->tracks.size() == 1, "native paper became a cel");
        auto image = media::read_clip_image(path).native;
        require(image && image->rgba[3] == (expected.visible ? 255 : 0), "paper visibility changed");
        if (expected.visible)
            require(image->rgba[0] == 35 && image->rgba[1] == 119 && image->rgba[2] == 195,
                    "canvas used white instead of paper color");
        require(image->rgba[4 * (83 * 513 + 260)] == 239, "paper covered the cels");
    };
    check(file, *movie.paper);
    auto p = Project::open(file);
    auto copy = root / "paper-copy.clip";
    p.finish_cut(p.publish_clip(copy, ScoreBank::Derived, true).get());
    check(copy, *movie.paper);
    auto restored = Project::open(copy);
    require(restored.clip_paper() == movie.paper, "working copy forgot paper");
    auto exported = root / "paper-export.clip";
    (void)restored.publish_clip(exported, ScoreBank::Derived, false).get();
    check(exported, *movie.paper);
    require(restored.set_paper_color(0xeda174) && !restored.set_paper_color(0xeda174) && restored.modified(),
            "missing dirty state for native paper edit");
    restored.finish_cut(restored.publish_clip(copy, ScoreBank::Derived, true).get());
    auto colored = Project::open(copy);
    auto clean = media::read_clip_image(copy).native;
    require(!restored.modified() && colored.paper_color() == 0xeda174 &&
                colored.clip_paper()->name == movie.paper->name && clean && clean->rgba[0] == 0xed &&
                clean->rgba[1] == 0xa1 && clean->rgba[2] == 0x74 && clean->rgba[3] == 255,
            "in-place native paper color did not reach CLIP");
    movie.paper->visible = false;
    write_file_atomic(file, media::encode_clip(movie, {65001}));
    check(file, *movie.paper);
    auto catalog = media::clip_catalog(file, true);
    require(bool(catalog.playback), "CLIP playback available");
    auto& page = catalog.playback->pages.front();
    auto paper_only = catalog.playback->render(page, 1, {});
    auto on_blue = catalog.playback->render(page, 2, page.visible);
    require(paper_only->rgba[0] == 35 && paper_only->rgba[3] == 255 && paper_only->rgba[4 * (83 * 513 + 260)] == 35 &&
                on_blue->rgba[4 * (83 * 513 + 260) + 2] == 213 && page.exposure(3, page.visible) == 2 &&
                page.exposure(5, page.visible) == 4,
            "paper remains through hidden layers, filtered tracks and gaps");
    ImportedAnimation still;
    still.still = artwork(true);
    still.paper = movie.paper;
    auto still_path = root / "hidden-paper-still.clip";
    write_file_atomic(still_path, media::encode_clip(still, {65001}));
    auto shot = media::read_clip_image(still_path, media::ClipView::Subview).native;
    require(shot && shot->rgba[0] == 35 && shot->rgba[3] == 255 &&
                media::read_clip_image(still_path).native->rgba[3] == 0,
            "sub view should keep paper visible without flattening a still image import");
    movie.paper.reset();
    write_file_atomic(file, media::encode_clip(movie, {65001}));
    auto transparent = Project::open(file);
    auto edit = root / "without-paper.clip";
    (void)transparent.publish_clip(edit, ScoreBank::Derived, true).get();
    auto native = media::read_clip_document(edit, {65001});
    require(native && !native->paper, "intentionally transparent source gained a paper layer");
    require(transparent.set_paper_color(0x5a4b12), "missing paper not configurable");
    transparent.finish_cut(transparent.publish_clip(file, ScoreBank::Derived, true).get());
    auto filled = Project::open(file);
    const auto shot2 = media::read_clip_image(file).native;
    require(filled.paper_color() == 0x5a4b12 && filled.timeline_count() == transparent.timeline_count() &&
                filled.drawings().size() == transparent.drawings().size() && shot2 && shot2->rgba[0] == 0x5a &&
                shot2->rgba[1] == 0x4b && shot2->rgba[2] == 0x12 && shot2->rgba[4 * (83 * 513 + 260)] == 239,
            "creating the bottom paper displaced or obscured a drawing");
}
void animation_frames(const fs::path& root) {
    using namespace media::clip_detail;
    auto movie = book();
    AnimationPaper page;
    page.width = 320;
    page.height = 180;
    page.drawing_width = 400;
    page.drawing_height = 222;
    page.margins = {47, 45, 66, 10};
    page.anchor = 8;
    page.offset_x = 12.5;
    page.offset_y = -9;
    page.action = true;
    page.safe = {10, 7, 23, 13};
    movie.frames_on_paper = page;
    const auto path = root / "animation-margins.clip";
    write_file_atomic(path, media::encode_clip(movie, {65001}));
    {
        Chunks source(path);
        sqlite3* raw{};
        require(sqlite3_open(":memory:", &raw) == SQLITE_OK, "open native parameter tables");
        Db db(raw, sqlite3_close);
        require(sqlite3_deserialize(raw, "main", source.sql.data(), source.sql.size(), source.sql.size(),
                                    SQLITE_DESERIALIZE_READONLY) == SQLITE_OK,
                "inspect animation paper metadata");
        Query row(db.get(), "SELECT * FROM Canvas WHERE MainId=1");
        require(row.step() && row.integer("CropFrameOptionFlag") == 0x13002 && row.real("CropFrameWidth") == 400 &&
                    row.real("CropFrameInnerWidth") == 320 && row.real("CropFrameCropOffsetX") == -9.5 &&
                    row.real("CropFrameCropOffsetY") == 17.5 && row.real("CropFrameInnerOffsetX") == 12.5 &&
                    row.integer("CropFrameInnerOffsetBasePosition") == 8 && row.real("CropFrameSafeMarginLeft") == 10 &&
                    row.real("CropFrameSafeMarginTop") == 7 && row.real("CropFrameSafeMarginRight") == 23 &&
                    row.real("CropFrameSafeMarginBottom") == 13 && row.integer("SafeFrameShow") == 1,
                "native action and drawing frame coordinates");
        Query scheme(db.get(), "SELECT count(*) AS n FROM ParamScheme WHERE TableName='Canvas' AND DataType=1 AND "
                               "(LabelName LIKE 'CropFrameSafeMargin%' OR LabelName LIKE 'CropFrameCropOffset%')");
        require(scheme.step() && scheme.integer("n") == 6, "CSP crop parameter descriptors");
    }
    auto p = Project::open(path);
    require(p.animation_paper() == page && page.action_box().width == 287 && page.action_box().height == 160 &&
                page.base_box().x == 139.5 && page.base_box().y == 78,
            "animation guide geometry");
    page.safe = {5, 3, 9, 7};
    page.margins = {48, 32, 65, 23};
    p.animation_paper(page);
    p.finish_cut(p.publish_clip(path, ScoreBank::Derived, true).get());
    auto q = Project::open(path);
    require(q.animation_paper() == page && q.drawings().size() == 2 && q.timeline_count() == 2,
            "in-place paper change altered the timelines or artwork");
    q.animation_paper({});
    q.finish_cut(q.publish_clip(path, ScoreBank::Derived, true).get());
    require(!Project::open(path).animation_paper(), "disabled animation guides reappeared");
}
Bytes pcm() {
    Writer w(Endian::Little);
    w.raw(ascii("RIFF"));
    w.u32(36 + 16000);
    w.raw(ascii("WAVEfmt "));
    w.u32(16);
    w.u16(1);
    w.u16(1);
    w.u32(8000);
    w.u32(16000);
    w.u16(2);
    w.u16(16);
    w.raw(ascii("data"));
    w.u32(16000);
    for (int i = 0; i < 8000; ++i)
        w.u16(i);
    return std::move(w.data);
}
void keyed_video_position(const fs::path& root) {
    using enum StageAxis;
    auto movie = book();
    movie.timelines.resize(1);
    auto& page = movie.timelines.front();
    page.first = -5;
    MediaClip clip;
    clip.id = 1;
    clip.name = "Underlay";
    clip.info = {12., 320, 180, false};
    clip.file = fs::absolute(root / "underlay.mp4");
    clip.timeline = 0;
    clip.start = 2;
    clip.trim = 6;
    clip.opacity = 90. / 256;
    clip.x = 30;
    clip.y = 40;
    clip.width = 320;
    clip.height = 180;
    clip.locked = true;
    movie.media.push_back(clip);
    auto& tree = page.stage;
    StageNode video;
    video.kind = StageKind::Video;
    video.media = clip.id;
    video.title = clip.name;
    video.key_movie(clip, 513, 277);
    video.value(PositionY, 2, 139, true);
    video.value(PositionY, 8, 169, true);
    auto id = tree.add(video);
    auto lens = tree.group(std::array{id}, "Lens", 320, 180);
    auto file = root / "translated-film.clip";
    write_file_atomic(file, media::encode_clip(movie, {65001}));
    auto p = Project::open(file);
    auto check = [&](Project& p, int frame, double y) {
        require(p.media().tracks().size() == 1 && p.media().tracks().front().locked, "lost reference lock");
        auto& item = p.media().tracks().front();
        auto stage = p.stage();
        auto n = stage.video(item.id);
        require(n && n->movie_pixels() && n->motion[PositionY].keys.size() >= 2, "movie keys were not restored");
        auto sample = stage.video_sample(item, frame, 513, 277);
        auto pos = sample.placement.map({0, 0});
        require(std::abs(pos.x - 30) < 1e-6 && std::abs(pos.y - y) < 1e-6 &&
                    std::abs(sample.opacity - clip.opacity) < 1e-6,
                "movie placement or opacity was applied twice");
    };
    check(p, 2, 49);
    check(p, 5, 64);
    check(p, 8, 79);
    auto revised = p.stage();
    auto item = p.media().tracks().front();
    auto* lane = revised.video(item.id);
    revised.find(lane->id)->value(PositionY, 5, 205, true);
    p.set_stage(revised);
    p.finish_cut(p.publish_clip(file, ScoreBank::Derived, true).get());
    auto next = Project::open(file);
    check(next, 5, 115);
    auto unlocked = next.media().tracks().front();
    unlocked.locked = false;
    require(next.media().update(unlocked), "unlock reference");
    auto muted = next.stage();
    muted.find(muted.video(item.id)->id)->enabled = false;
    next.set_stage(muted);
    next.finish_cut(next.publish_clip(file, ScoreBank::Derived, true).get());
    auto disabled = Project::open(file);
    require(!disabled.media().tracks().front().locked, "native save lost the reference unlock");
    auto n = disabled.stage().video(item.id);
    require(n && !n->enabled && n->motion[PositionY].at(5) == 205, "suspended movie curve lost on save");
    auto pose = disabled.stage().video_sample(disabled.media().tracks().front(), 5, 513, 277);
    require(std::abs(pose.placement.map({0, 0}).y - 40) < 1.e-6, "disabled movie still animated");
}
void media_tracks(const fs::path& root) {
    auto movie = book();
    movie.timelines[0].current = 4;
    movie.timelines[1].first = -12;
    const auto bytes = pcm();
    const auto sound_file = fs::absolute(root / fs::path(u8"節奏 01.wav"));
    write_file_atomic(sound_file, bytes);
    MediaClip video;
    video.timeline = 0;
    video.name = "Reference";
    video.file = fs::absolute(root / fs::path(u8"絵コンテ 01.mp4"));
    video.info = {188, 320, 180, false};
    video.opacity = .375;
    video.x = 20;
    video.y = 30;
    video.width = 256;
    video.height = 144;
    video.start = -387;
    MediaClip sound;
    sound.timeline = 0;
    sound.name = "Sound";
    sound.info = {1., 0, 0, true};
    sound.file = sound_file;
    sound.embedded = true;
    sound.gain = .61;
    sound.start = 1;
    sound.trim = 3;
    sound.trim_fraction = .25;
    sound.duration = .125;
    auto other = sound;
    other.timeline = 1;
    other.embedded = false;
    other.start = 3;
    other.muted = true;
    movie.media = {video, sound, other};
    for (const bool legacy : {false, true}) {
        auto action = media::clip_detail::encode_media_mixer(movie.timelines[0], sound, "voice", legacy);
        const auto spans = media::media_spans(action.bytes);
        require(spans.size() == 1 && std::abs(spans.front().first - 1. / 24) < 1e-8 &&
                    std::abs(spans.front().source - 3.25 / 24) < 1e-8 && spans.front().object == "voice" &&
                    spans.front().gain == .61,
                "audio player, timing or gain");
    }
    const auto path = root / "media.clip";
    write_file_atomic(path, media::encode_clip(movie, {65001}));
    auto passive = media::read_clip_animation(path, {65001});
    require(passive && passive->media.empty() && passive->tracks.size() == 1, "drawing import activated footage");
    auto project = Project::open(path);
    require(project.blank() && project.drawings().size() == 2 && !project.requires_clip_copy() && !project.modified(),
            "an unexposed cel or movie poster became the active drawing");
    auto& tracks = project.media();
    require(!tracks.incomplete() && tracks.tracks().size() == 2 && tracks.all_tracks().size() == 3,
            "media tracks did not follow CSP timelines");
    const auto linked = tracks.tracks().at(0);
    require(linked.file == video.file && linked.info.video() && !linked.info.audio && !linked.embedded &&
                linked.at(0, 24) == 16.125 && linked.at(3, 24) == 16.25 && linked.opacity == video.opacity &&
                linked.x == video.x && linked.y == video.y && linked.width == 256 && linked.height == 144,
            "missing movie lost its link, crop or source offset");
    const auto& audio = tracks.tracks().at(1);
    require(audio.embedded && read_file(audio.file) == bytes && audio.gain == .61 && !audio.at(0, 24, true) &&
                std::abs(*audio.at(1, 24, true) - 3.25 / 24) < 1e-8 && audio.at(3, 24, true) && !audio.at(4, 24, true),
            "embedded audio lost the clip interval or fractional trim");
    const auto first_revision = tracks.revision();
    const auto audio_id = audio.id;
    project.select_timeline(1);
    require(!tracks.modified() && first_revision != tracks.revision() && tracks.tracks().size() == 1 &&
                !tracks.find(audio_id) && !tracks.tracks().front().embedded &&
                tracks.tracks().front().file == sound_file && tracks.tracks().front().muted &&
                !tracks.tracks().front().at(3, 30, true) && tracks.tracks().front().position(3, 30, true),
            "page selection leaked audio or lost an external sound");
    project.select_timeline(0);
    auto change = linked;
    change.view = MediaView::Subview;
    tracks.update(change);
    const auto working = root / "media-working.clip";
    project.finish_cut(project.publish_clip(working, ScoreBank::Derived, true).get());
    require(!project.modified() && project.media().tracks().front().view == MediaView::Subview,
            "media save changed the active workspace or did not acknowledge its revision");
    auto reopened = Project::open(working);
    require(reopened.blank() && !reopened.modified() && reopened.media().all_tracks().size() == 3 &&
                reopened.media().tracks().front().file == video.file &&
                read_file(reopened.media().tracks().at(1).file) == bytes,
            "working CLIP lost its media");
    auto native = media::read_clip_document(working, {65001});
    require(native && native->media.size() == 3 && native->media[0].file == video.file &&
                read_file(native->media[1].file) == bytes && native->media[2].muted,
            "CSP media must survive without STAR editing data");
    MediaClip second = video;
    second.start = 2;
    second.info.audio = true;
    second.sound_start = 5;
    second.gain = .34;
    second.opacity = .39;
    second.x = second.y = second.width = second.height = 0;
    const auto pair_path = root / "paired-movies.clip";
    fs::copy_file(working, pair_path);
    auto multi = Project::open(pair_path);
    auto paired_id = multi.media().add(second);
    multi.finish_cut(multi.publish_clip(pair_path, ScoreBank::Derived, true).get());
    auto pair = Project::open(pair_path);
    const auto* paired = multi.media().find(paired_id);
    require(paired && paired->info.audio && paired->info.video() && paired->gain == second.gain &&
                paired->opacity == second.opacity && paired->width == 0 && paired->sound_start == second.sound_start &&
                paired->at(2, 24) == 0 && !paired->at(2, 24, true) && paired->at(5, 24, true) == 0,
            "multiple videos lost independent source timing, auto-fit or linked audio");
    auto split = media::read_clip_document(pair_path, {65001});
    require(split && split->media.size() == 5 && split->media[2].info.video() && !split->media[2].info.audio &&
                split->media[2].height == 277 && std::abs(split->media[2].width - 277. * 320 / 180) < .001 &&
                split->media[3].info.audio && split->media[3].start == 5,
            "native movie and audio records did not fit the canvas or preserve their separate starts");
    // In the live STAR document a movie can own sound. On the native CSP
    // timeline these are two editable objects, each with its own identity.
    require(pair.media().tracks().size() == 4 && pair.media().all_tracks().size() == 5, "native media count");
    auto adjust = pair.media().tracks().at(2);
    auto audio_part = pair.media().tracks().at(3);
    require(adjust.info.video() && !adjust.info.audio && audio_part.info.audio && !audio_part.info.video() &&
                adjust.at(2, 24) == 0 && !audio_part.at(2, 24, true) && audio_part.at(5, 24, true) == 0 &&
                std::abs(audio_part.gain - second.gain) < 1e-6 && std::abs(adjust.opacity - second.opacity) <= .5 / 256,
            "reopening CSP changed timing, gain or opacity");
    audio_part.start = 7;
    audio_part.gain = .52;
    adjust.transform = Homography::translate(4, -11) * Homography::rotate(.25, {108, 180});
    require(pair.media().update(adjust) && pair.media().update(audio_part), "configure movie and separate audio");
    pair.finish_cut(pair.publish_clip(pair_path, ScoreBank::Derived, true).get());
    auto moved = media::read_clip_document(pair_path, {65001});
    require(moved && moved->media.size() == 5 && moved->media[3].start == 7 &&
                std::abs(moved->media[3].gain - .52) < 1.e-6 && read_file(moved->media[1].file) == bytes,
            "same-file movie update shifted unrelated audio");
    auto point = moved->media[2].placement(513, 277).map({1, 1});
    auto target = adjust.placement(513, 277).map({1, 1});
    require(std::hypot(point.x - target.x, point.y - target.y) < .0001, "movie transform only changed in the editor");
    require(pair.media().remove(adjust.id) && pair.media().remove(audio_part.id), "remove paired movie");
    pair.finish_cut(pair.publish_clip(pair_path, ScoreBank::Derived, true).get());
    auto remaining = media::read_clip_document(pair_path, {65001});
    require(remaining && !remaining->incomplete_media && remaining->media.size() == 3 &&
                remaining->media[0].file == video.file && read_file(remaining->media[1].file) == bytes &&
                remaining->media[2].muted,
            "removing one movie affected shared audio or another timeline");
    const auto exported = root / "art-only.clip";
    (void)project.publish_clip(exported, ScoreBank::Derived, false).get();
    require(Project::open(exported).media().all_tracks().empty(), "transfer copy leaked local movie paths");
    project.mark_blank(ScoreBank::Derived, 0, 2);
    const auto checkpoint = root / "media-recovery.msgpack";
    require(SessionArchive::save(project, {}, checkpoint, false).get().published, "media session save");
    auto recovered = SessionArchive::read(checkpoint);
    require(recovered.project.media().tracks().size() == 2 &&
                read_file(recovered.project.media().tracks()[1].file) == bytes && !recovered.project.media().modified(),
            "drawing-only recovery dropped or dirtied sound");
    const auto star = root / "media.star";
    project.finish_cut(project.publish_cut(star, ScoreBank::Derived, true).get());
    auto packaged = Project::open(star);
    require(packaged.media().all_tracks().size() == 3 && read_file(packaged.media().tracks().at(1).file) == bytes,
            "STAR package lost audio on import");
    packaged.select_timeline(1);
    require(packaged.media().tracks().size() == 1 && packaged.media().tracks().front().file == sound_file,
            "STAR package merged the media timelines");
    const auto unsafe = root / "unsupported-link.clip";
    external_edit(
        path, unsafe,
        "UPDATE CanvasItem SET ItemExternalFilePath='https://example.invalid/clip.mp4' WHERE ItemType='Movie'");
    auto partial = Project::open(unsafe);
    require(partial.media().incomplete() && partial.media().tracks().size() == 1 && partial.drawings().size() == 2,
            "unsupported link prevented opening independent tracks");
}
void light_table(const fs::path& root) {
    auto movie = book();
    movie.timelines[0].current = 2;
    for (const auto* name : {"BG", "light table"}) {
        auto& folder = movie.tracks.emplace_back();
        folder.name = name;
        folder.stationary = true;
        folder.visible = folder.name != "BG";
        folder.films.push_back({"1", artwork(true)});
        for (auto& sheet : movie.timelines)
            sheet.columns.emplace_back(sheet.columns.front().size(), "1");
    }
    auto file = root / "light-table-source.clip";
    write_file_atomic(file, media::encode_clip(movie, {65001}));
    auto input = root / "light-table.clip";
    external_edit(file, input,
                  "UPDATE Layer SET LayerType=10016 WHERE LayerName='light table';"
                  "UPDATE Canvas SET CanvasCurrentLayer=CanvasRootFolder;");
    auto project = Project::open(input);
    require(project.drawings().size() == 3 && project.active().number == "2" &&
                !project.sheet()->data().derived_layers.at(1).field,
            "light table cache or hidden BG became visible");
    require(!project.seek(ScoreBank::Derived, 0, 4) && project.blank(), "gap still displayed the selected cel");
    require(project.seek(ScoreBank::Derived, 0, 6) && project.active().number == "1", "authored repeat was suppressed");
    const auto bank = ScoreBank::Derived;
    const auto session = root / "external-clip.session";
    auto& drawing = *project.active().document;
    auto changed = Pixel::rgba8(20, 120, 250);
    drawing.transact("stroke", [&](DocumentData& d) {
        d.active_plane()->raster->set_pixel(32, 47, changed);
        d.active_plane()->pixels_changed = true;
    });
    project.mark_blank(bank, 0, 8);
    project.remember_timeline(bank, 0, 6);
    auto checkpoint = SessionArchive::save(project, {}, session, false).get();
    require(checkpoint.published && checkpoint.recovered, "CLIP recovery snapshot");
    auto recovered = SessionArchive::read(session);
    auto& edit = recovered.project;
    require(!edit.requires_clip_copy() && edit.modified(), "CLIP recovery lost edit destination");
    edit.finish_cut(edit.publish_clip(input, bank, true).get());
    auto native = media::read_clip_document(input, {65001});
    require(native && native->timelines.front().columns.at(0).at(8).empty() &&
                native->tracks[0].films[0].drawing.active_plane()->raster->pixel(32, 47) == changed,
            "recovered CLIP stroke or exposure only appeared in STAR");
    {
        media::clip_detail::Chunks source(input);
        auto db = media::clip_detail::database(source);
        media::clip_detail::Query q(db.get(), "SELECT * FROM Layer WHERE LayerType=10016");
        require(q.step() && q.text("LayerName") == "light table" && !q.step(), "write-back dropped CSP light table");
    }
    auto stale = Project::open(input);
    write_file_atomic(input, read_file(file));
    refused([&] { (void)stale.publish_clip(input, bank, true).get(); }, "native save ignored external edit");
    require(read_file(input) == read_file(file), "overwrote external CLIP changes");
}
void pressure_vectors(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    CutSpec spec;
    spec.width = 320;
    spec.height = 140;
    auto project = Project::create_single(spec);
    auto brush = std::make_shared<retas::brush::Style>();
    brush->size = 18;
    brush->opacity = .75;
    brush->rotation_source = 32;
    brush->adjust_velocity = true;
    auto& size = brush->control(retas::brush::Channel::Size);
    size.flags = 16 | 32 | 64;
    size.minimum = .12;
    size.pressure.points = {{0., 0.}, {.75, .3}, {1., 1.}};
    size.tilt_min = .2;
    size.tilt_max = .9;
    size.tilt.points = {{0., 0.}, {1., 1.}};
    size.speed_min = .8;
    size.speed.points = {{0., 1.}, {1., 0.}};
    auto mask = std::make_shared<retas::brush::Mask>();
    mask->width = 257;
    mask->height = 5;
    mask->pixels.resize(257 * 5, 32);
    mask->pixels.back() = 218;
    brush->paper = mask;
    brush->texture_each = true;
    brush->texture_strength = .3;
    StrokeOptions opts;
    opts.tool = Tool::Ink;
    opts.ink_style = brush;
    opts.ink_title = "Pressure";
    opts.tablet = true;
    auto draw = [&](Project& p, double y) {
        Gesture stroke(p, opts, {{30, y}, .2}, {35, 0, 355, 10'000'000});
        stroke.feed({{90, y + 4}, .4}, {25, 0, 5, 25'000'000});
        stroke.feed({{155, y}, .9}, {20, 0, 30, 45'000'000});
        require(stroke.finish({{250, y}, .1}, nullptr, {50, 0, 75, 70'000'000}), "pressure stroke");
    };
    draw(project, 40);
    const auto& original = project.active().document->data.active_plane()->ink->strokes.front()->path->keys;
    auto verify = [&](const fs::path& path, int expected) {
        using namespace media::clip_detail;
        Chunks chunks(path);
        auto db = database(chunks);
        Query list(db.get(), "SELECT VectorData FROM VectorObjectList");
        require(list.step(), "material became a raster layer");
        auto bytes = chunks.read(chunks.items.at(list.text("VectorData")));
        Reader r(bytes);
        for (int i = 0; i < expected; ++i) {
            const auto length = r.u32();
            const auto style_at = r.u32();
            const auto stride = r.u32();
            r.u32();
            const auto points = r.u32();
            require(r.u32() == 0x21 && stride == 104 && points == original.size(), "quadratic point count");
            r.take(style_at - 24);
            Query style(db.get(), "SELECT SizeEffector,RotationEffector,TexturePattern FROM BrushStyle WHERE MainId=?");
            style.bind(1, r.u32());
            require(style.step() && style.integer("TexturePattern") && (style.integer("RotationEffector") & 32),
                    "native brush lost the paper or pen rotation");
            const auto effect = style.data("SizeEffector");
            require((Reader(effect).u32() & 0x70) == 0x70, "pressure, tilt or velocity graph disabled");
            r.take(length - style_at - 4);
            for (unsigned k = 0; k < points; ++k) {
                Reader point(r.take(stride));
                point.take(32);
                require(!(point.u32() & 0x1000) && std::abs(point.f32() - original[k].pressure) < 1.e-6,
                        "CSP would ignore the saved pressure");
                point.take(8);
                require(std::abs(std::remainder(point.f32() + original[k].rotation, 360.)) < .0001,
                        "native barrel angle does not use the CSP direction");
            }
        }
        require(!r.remaining(), "extra vector records");
        auto reopened = Project::open(path);
        auto ink = reopened.active().document->data.active_plane()->ink;
        require(ink && ink->strokes.size() == std::size_t(expected), "editable vector count");
        const auto& s = *ink->strokes.front();
        require(s.style->paper && s.style->paper->pixels == mask->pixels && s.style->opacity == .75 &&
                    s.path->keys.size() == original.size(),
                "pattern blocks or stroke transparency changed");
        for (std::size_t k = 0; k < original.size(); ++k) {
            auto& a = original[k];
            auto& b = s.path->keys[k];
            require(std::abs(a.width - b.width) < 1.e-5 && std::abs(a.pressure - b.pressure) < 1.e-6 &&
                        std::abs(std::remainder(a.rotation - b.rotation, 360.)) < 1.e-5 &&
                        std::abs(std::max(a.velocity, 0.) - b.velocity) < 1.e-5,
                    "width or pen axes changed on CLIP reopen");
        }
        return reopened;
    };
    const auto edit = root / "pressure-working.clip", exported = root / "pressure-export.clip";
    project.finish_cut(project.publish_clip(edit, bank, true).get());
    auto again = verify(edit, 1);
    draw(again, 92);
    again.finish_cut(again.publish_clip(edit, bank, true).get());
    verify(edit, 2);
    (void)project.publish_clip(exported, bank, false).get();
    verify(exported, 1);
    // Same texture and radius as the existing strokes, with a different
    // angle driver and pressure response. These need distinct CSP styles.
    auto directional = std::make_shared<retas::brush::Style>(*brush);
    directional->rotation_source = 16;
    directional->control(retas::brush::Channel::Size).minimum = .42;
    opts.ink_style = directional;
    Gesture azimuth(again, opts, {{20, 18}, .3}, {20, -20, 0, 10'000'000});
    azimuth.feed({{90, 19}, .7}, {20, -20, 0, 20'000'000});
    require(azimuth.finish({{230, 18}, .6}, nullptr, {20, -20, 0, 30'000'000}), "tilted stroke");
    again.finish_cut(again.publish_clip(edit, bank, true).get());
    auto saved = Project::open(edit);
    const auto& strokes = saved.active().document->data.active_plane()->ink->strokes;
    const auto& last = *strokes.back();
    require(strokes.size() == 3 && (last.style->rotation_source & 16) &&
                std::abs(last.style->control(retas::brush::Channel::Size).minimum - .42) < .00001,
            "a different brush borrowed the first pressure response");
    const auto& start = last.path->keys.front();
    require(std::abs(start.tilt_x - 20) < .01 && std::abs(start.tilt_y + 20) < .01,
            "CSP azimuth was decoded as barrel rotation");
}
void update_vectors(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    const auto path = root / "editable-native.clip";
    CutSpec s;
    s.width = 480;
    s.height = 300;
    auto p = Project::create_single(s);
    auto draw = [](Project& project, double y) {
        const VectorBrushStrokeSample line[]{{{32, y}, .8}, {{180, y + 10}, 1.}, {{300, y}, .5}};
        require(project.stroke(project.key(project.active_id()), {}, 0xffff000000000000ull, line), "vector edit");
    };
    draw(p, 50);
    (void)p.publish_clip(path, bank, false).get();
    auto strokes = [&] {
        media::clip_detail::Chunks chunks(path);
        auto db = media::clip_detail::database(chunks);
        media::clip_detail::Query q(db.get(), "SELECT VectorData FROM VectorObjectList ORDER BY MainId");
        require(q.step(), "no native vector data");
        return chunks.read(chunks.items.at(q.text("VectorData")));
    };
    const auto before = strokes();
    auto change = Project::open(path);
    require(!change.requires_clip_copy(), "ordinary native vectors require Save As");
    for (int i = 0; i < 2; ++i) {
        draw(change, 140. + i * 62);
        change.finish_cut(change.publish_clip(path, bank, true).get());
        auto current = strokes();
        require(current.size() > before.size() && std::equal(before.begin(), before.end(), current.begin()),
                "appending a new line rewrote previous CSP strokes");
        auto native = media::read_clip_document(path, {65001});
        require(native && native->paper && native->still &&
                    vector_line_plane_references(*native->still->active_plane()).size() == std::size_t(i + 2),
                "editable vector or paper not written to native CSP layer");
        change = Project::open(path);
        require(!change.modified() && change.clip_paper().has_value(), "working CLIP failed to rebind");
    }
    change.add_timeline("Main", 24, 24, false, bank);
    auto another = change.add_drawing(bank, 0, 4, "2", true);
    require(change.seek(bank, 0, 4) && change.active_id() == another, "new native cel");
    draw(change, 200);
    change.add_timeline("Other", 30, 30, true, bank);
    change.mark_blank(bank, 0, 6);
    change.finish_cut(change.publish_clip(path, bank, true).get());
    auto read = media::read_clip_document(path, {65001});
    require(read && read->paper && read->timelines.size() == 2 && read->tracks.size() == 1 &&
                read->tracks.front().films.size() == 2 && read->timelines[0].columns[0][6] == "2" &&
                read->timelines[1].columns[0][4] == "2" && read->timelines[1].columns[0][6].empty(),
            "converting a native still lost the first cel or mixed pages");
    auto edited = Project::open(path);
    require(edited.seek(bank, 0, 4) && edited.active().number == "2", "select second cel");
    auto& doc = *edited.active().document;
    const auto n = doc.data.layers.size();
    auto layer = make_layer(doc.data.base, LayerCreateOptions{});
    layer.common.name = ascii("New Ink");
    layer.planes.front().raster->set_pixel(34, 57, Pixel::rgba8(240, 80, 36));
    layer.planes.front().pixels_changed = true;
    doc.insert_layer(n, std::move(layer), "New layer");
    edited.finish_cut(edited.publish_clip(path, bank, true).get());
    auto added = media::read_clip_document(path, {65001});
    require(added && added->tracks.front().films.back().drawing.layers.back().common.name == ascii("New Ink"),
            "appended layer missing from native cel");
    doc.undo();
    edited.finish_cut(edited.publish_clip(path, bank, true).get());
    auto erased = media::read_clip_document(path, {65001});
    require(erased && erased->tracks.front().films.back().drawing.layers.size() == n &&
                erased->tracks.front().films.front().drawing.layers.size() ==
                    read->tracks.front().films.front().drawing.layers.size(),
            "undo of layer insertion changed another cel");
}
void check_placement(const Homography& actual, const Homography& expected) {
    for (const auto p : Quadrilateral{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}) {
        const auto a = actual.map(p), b = expected.map(p);
        require(std::hypot(a.x - b.x, a.y - b.y) < .0001, "reference corners changed");
    }
}
void placed_images(const fs::path& root) {
    auto source = std::make_shared<Raster>(5, 3, 32, 144.);
    source->set_pixel(0, 0, Pixel::rgba8(240, 8, 19));
    source->set_pixel(4, 2, Pixel::rgba8(8, 19, 211));
    const Homography matrix{{0, -3, 11, 5, 0, 4, 0, 0, 1}};
    const auto texture = media::material_texture(*source);
    auto rendered = media::place_material(*texture, matrix, Raster(32, 18));
    require(rendered.pixel(10, 4).r >> 8 == 240 && rendered.pixel(8, 8).b >> 8 == 211,
            "image rotation lost pixel centers");
    ImportedAnimation book;
    book.still = make_document(32, 18, 32, 144.);
    auto& layer = book.still->layers.front();
    layer.planes.front().raster = rendered;
    layer.planes.front().pixels_changed = true;
    layer.appearance.material = std::make_shared<ImageMaterial>(ImageMaterial{source, rendered, matrix.m});
    const auto file = root / "image-material.clip";
    write_file_atomic(file, media::encode_clip(book, {65001}));
    auto verify = [&](const Project& p) {
        const auto* image = p.active().document->data.layers.front().image_material();
        require(image && image->source->same_pixels(*source) && image->rendered.same_pixels(rendered),
                "CLIP image material lost its source or display image");
        check_placement({image->from_unit}, matrix);
    };
    auto original = Project::open(file);
    verify(original);
    for (bool working : {true, false}) {
        const auto copy = root / (working ? "image-material-working.clip" : "image-material-copy.clip");
        (void)original.publish_clip(copy, ScoreBank::Derived, working).get();
        verify(Project::open(copy));
    }
    original.active().document->transact("Ink", [](auto& artwork) {
        artwork.active_plane()->raster->set_pixel(3, 6, Pixel::rgba8(15, 240, 45));
        artwork.active_plane()->pixels_changed = true;
    });
    require(!original.active().document->data.layers.front().image_material(), "stale source replaced painted pixels");
    const auto painted = root / "material-painted.clip";
    (void)original.publish_clip(painted, ScoreBank::Derived, true).get();
    auto copy = Project::open(painted);
    require(copy.active().document->data.active_plane()->raster->pixel(3, 6).g >> 8 == 240 &&
                !copy.active().document->data.layers.front().image_material(),
            "raster edits lost on material save");
}
void transformed_movie(const fs::path& root) {
    auto source = book();
    MediaClip clip;
    clip.name = "angle";
    clip.file = fs::absolute(root / "rotated.mov");
    clip.info = {24., 320, 180, false};
    clip.timeline = 0;
    clip.transform = Homography::translate(37, -15) * Homography::rotate(.45, {120, 150}) * Homography::scale(.6, .6);
    source.media.push_back(clip);
    const auto file = root / "rotated-movie.clip";
    write_file_atomic(file, media::encode_clip(source, {65001}));
    auto movie = Project::open(file);
    const auto expected = clip.placement(513, 277);
    auto verify = [&](const Project& p) {
        require(p.media().tracks().size() == 1 && !p.media().incomplete(), "missing rotated movie");
        check_placement(p.media().tracks().front().placement(513, 277), expected);
    };
    verify(movie);
    auto output = root / "rotated-movie-working.clip";
    (void)movie.publish_clip(output, ScoreBank::Derived, true).get();
    verify(Project::open(output));
    auto independent = media::read_clip_document(output, {65001});
    require(independent && independent->media.size() == 1, "missing native movie placement");
    check_placement(independent->media.front().placement(513, 277), expected);
    auto star = root / "rotated-movie.star";
    (void)movie.publish_cut(star, ScoreBank::Derived, true).get();
    verify(Project::open(star));
}
void trace_order(const fs::path& root) {
    auto p = Project::create(160, 90, 144, 1);
    auto& doc = *p.active().document;
    const auto layer = std::size_t(doc.data.current_layer);
    auto& planes = doc.data.layers.at(layer).planes;
    std::vector<std::size_t> idx;
    for (std::size_t i = 0; i < planes.size(); ++i)
        if (planes[i].family == 0x21220001)
            idx.push_back(i);
    require(idx.size() >= 2, "expected at least two color planes");
    const auto bottom = idx[0], top = idx[1];
    planes[bottom].common.color = 0xffff00000000ffffull;
    planes[top].common.color = 0xffffffff00000000ull;
    StylosPenSettings pen;
    pen.sampling = false;
    pen.width_px = 8;
    for (auto track : {bottom, top}) {
        p.select_plane(layer, track);
        const auto line = [&](double t) -> VectorBrushStrokeSample {
            if (track == bottom)
                return {{t + 35, 45}, 1.};
            return {{80, t}, 1.};
        };
        std::vector<VectorBrushStrokeSample> stroke;
        for (int pos = 4; pos <= 86; pos += 2)
            stroke.push_back(line(pos));
        require(p.stroke(p.key(p.active_id()), pen, doc.data.active_plane()->common.color, stroke),
                "trace drawing failed");
    }
    auto check = [&](const auto& data, bool blue) {
        PreviewOptions opts;
        opts.drawing_plane_inks = true;
        auto out = PreviewScene(data, nullptr, nullptr, opts).render_layers({0, 0, 160, 90});
        const auto cross = out.pixel(80, 45);
        require(out.pixel(54, 45).r == 255 && out.pixel(80, 24).b == 255 && cross.a == 255 &&
                    (blue ? (cross.b == 255 && cross.r == 0) : (cross.r == 255 && cross.b == 0)),
                "vector trace stack disagrees with the top plane");
    };
    check(doc.data, true);
    check(decode_cel(encode_cel(doc.data)), true);
    auto file = root / "crossing.clip";
    (void)p.publish_clip(file, ScoreBank::Derived, false).get();
    auto native = media::read_clip_image(file).native;
    auto pixel = (45 * 160 + 80) * 4;
    require(native && native->width == 160 && native->rgba[pixel] == 0 && native->rgba[pixel + 2] == 255 &&
                native->rgba[pixel + 3] == 255,
            "CLIP composite reversed the vector trace order");
    std::vector<std::size_t> order(doc.data.layers.at(layer).planes.size());
    std::iota(order.begin(), order.end(), 0);
    std::swap(order[bottom], order[top]);
    doc.order_planes(layer, order, "Swap");
    check(doc.data, false);
    doc.undo();
    check(doc.data, true);
}
void drawing_plane_layers(const fs::path& root) {
    CutSpec spec;
    spec.width = 264;
    spec.height = 124;
    auto seed = Project::create_single(spec);
    auto path = root / "multi-plane.clip";
    (void)seed.publish_clip(path, ScoreBank::Derived, false).get();
    auto p = Project::open(path);
    auto& doc = *p.active().document;
    const auto initial = doc.data.layers.size();
    auto vector = seed.active().document->data.layers.front();
    vector.common.name = ascii("Ink");
    vector.planes.clear();
    vector.current_plane = 1;
    vector.planes.push_back(make_plane(vector, 0x21220001, ascii("Red"), 0xffff00000000ffffULL));
    vector.planes.push_back(make_plane(vector, 0x21210001, ascii("Main"), 0xffff000000000000ULL));
    for (auto& plane : vector.planes)
        plane.common.flags[4] = 1;
    doc.insert_layer(initial, std::move(vector), "Vector planes");
    for (unsigned i = 0; i < 2; ++i) {
        p.select_plane(initial, i);
        double y = 24 + i * 50;
        const VectorBrushStrokeSample line[]{{{12, y}, .8}, {{114, y + 5}, .7}, {{218, y}, 1.}};
        require(p.stroke(p.key(p.active_id()), {}, doc.data.active_plane()->common.color, line), "draw on multi plane");
    }
    auto ink = make_layer(doc.data.base, {});
    ink.family = 0x14002000;
    ink.common.name = ascii("Raster");
    ink.planes.clear();
    ink.common.depth = 1;
    ink.planes.push_back(make_plane(ink, 0x11220001, ascii("Green"), 0xffff0000ffff0000ULL));
    ink.planes.push_back(make_plane(ink, 0x11210001, ascii("Main")));
    for (int x = 30 * 8; x < 112 * 8; ++x)
        for (unsigned i = 0; i < 2; ++i)
            for (int y = 0; y < 8; ++y)
                selection_detail::store_raw_pixel(*ink.planes[i].raster, x, (10 + 20 * i) * 8 + y, 1);
    doc.insert_layer(initial + 1, std::move(ink), "Raster planes");
    const auto verify = [&](const fs::path& saved, bool hidden) {
        auto book = media::read_clip_document(saved, {65001});
        require(book && book->still && book->still->layers.size() == initial + 4,
                "CLIP should have a layer per drawing plane");
        const auto& stack = book->still->layers;
        for (unsigned i = 0; i < 2; ++i) {
            const auto& v = stack[initial + i];
            require(v.planes.size() == 1 && vector_line_plane_references(v.planes[0]).size() == 1 &&
                        v.planes[0].common.color == doc.data.layers[initial].planes[i].common.color,
                    "plane vector/color isolation");
            const auto& r = stack[initial + 2 + i];
            require(r.planes.size() == 1 && r.planes[0].raster && r.planes[0].raster->pixel(42, 10 + 20 * i).a &&
                        !r.planes[0].raster->pixel(42, 30 - 20 * i).a,
                    "raster planes were mixed");
        }
        require(bool(stack[initial + 2].common.flags[1]) != hidden, "raster plane visibility");
    };
    auto plain = root / "planes-transfer.clip";
    (void)p.publish_clip(plain, ScoreBank::Derived, false).get();
    verify(plain, false);
    p.finish_cut(p.publish_clip(path, ScoreBank::Derived, true).get());
    verify(path, false);
    doc.transact("Hide raster", [&](auto& d) { d.layers[initial + 1].planes[0].common.flags[1] = 0; });
    p.finish_cut(p.publish_clip(path, ScoreBank::Derived, true).get());
    verify(path, true);
    doc.transact("Show raster", [&](auto& d) { d.layers[initial + 1].planes[0].common.flags[1] = 1; });
    const auto session = root / "planes.session";
    auto result = SessionArchive::save(p, {}, session, false).get();
    require(result.published && result.recovered, "planes session");
    auto recovered = SessionArchive::read(session);
    auto& q = recovered.project;
    require(!q.requires_clip_copy(), "multi plane session lost binding");
    q.finish_cut(q.publish_clip(path, ScoreBank::Derived, true).get());
    verify(path, false);
}
void independent_layers(const fs::path& root) {
    CutSpec spec;
    spec.width = 128;
    spec.height = 72;
    auto make = [&] { return Project::create_single(spec).active().document->data.layers.front(); };
    ImportedAnimation movie;
    movie.still = make_document(spec.width, spec.height, 32, 144.);
    auto& data = *movie.still;
    data.layers.clear();
    data.dga = true;
    constexpr std::array titles{"Purple", "Blue", "Green", "Red", "Black"};
    constexpr std::array<std::uint64_t, 5> colors{0xffffffff0000ffffULL, 0xffffffff00000000ULL, 0xffff0000ffff0000ULL,
                                                  0xffff00000000ffffULL, 0xffff000000000000ULL};
    for (std::size_t i = 0; i < titles.size(); ++i) {
        auto& owner = data.layers.emplace_back(make());
        owner.common.name = ascii(titles[i]);
        owner.common.flags[1] = i != 1;
        owner.common.flags[2] = i == 3;
        owner.common.opacity = i == 2 ? 50 : 100;
        owner.planes.clear();
        owner.current_plane = 0;
        owner.planes.push_back(make_plane(owner, i == 4 ? 0x21210001 : 0x21220001, owner.common.name, colors[i]));
        owner.planes.front().common.flags[1] = owner.planes.front().common.flags[2] = 1;
    }
    data.current_layer = 3;
    const auto file = root / "separate-colors.clip";
    write_file_atomic(file, media::encode_clip(movie, {65001}));
    auto verify = [&](const Project& p) {
        const auto& film = p.active().document->data;
        require(film.layers.size() == 5 && film.current_layer == 3, "CSP layer order or active layer");
        for (std::size_t i = 0; i < titles.size(); ++i) {
            const auto& layer = film.layers.at(i);
            require(layer.common.name == ascii(titles[i]) && layer.planes.size() == 1 &&
                        layer.planes.front().common.color == colors[i] && bool(layer.common.flags[1]) == (i != 1) &&
                        layer.common.opacity == (i == 2 ? 50 : 100),
                    "independent vector layers lost names, ink, opacity or visibility");
        }
    };
    auto p = Project::open(file);
    verify(p);
    for (bool working : {false, true}) {
        const auto path = root / (working ? "separate-working.clip" : "separate-transfer.clip");
        (void)p.publish_clip(path, ScoreBank::Derived, working).get();
        verify(Project::open(path));
    }
}
void working_file(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    CutSpec spec;
    spec.width = 300;
    spec.height = 141;
    auto project = Project::create_single(spec);
    spec.name = "standalone.cel";
    spec.vector = false;
    auto raster = Project::create_single(spec);
    require(raster.active().name == spec.name, "duplicated native extension");
    const auto cel = root / spec.name;
    raster.save(raster.active_id(), cel);
    auto independent = Project::open(cel);
    require(!independent.sheet() && independent.editable(), "a loose CEL acquired a synthetic timeline");
    independent.add_timeline("Single", 10, 24);
    require(independent.resolve(bank, 0, 0) == independent.active_id() && independent.root().empty() &&
                independent.source_path().empty() && !Project::open(cel).sheet(),
            "adding timing changed the loose CEL");
    require(!project.sheet() && project.drawings().size() == 1, "single drawing created an exposure sheet");
    auto session = root / "single.session";
    require(SessionArchive::save(project, {}, session, false).get().published, "checkpoint single drawing");
    require(!SessionArchive::read(session).project.sheet(), "restoring a single created a timeline");
    auto id = project.active_id();
    const VectorBrushStrokeSample line[]{{{22, 60}, .5}, {{108, 92}, 1}, {{281, 30}, .35}};
    require(project.stroke(project.key(id), {}, 0xffff000000000000ull, line), "ink for CLIP save");
    auto first = root / "STAR-edit.clip";
    project.finish_cut(project.publish_clip(first, bank, true).get());
    require(project.clip_file() && !project.modified() && project.source_path() == first, "clip first save");
    auto reopened = Project::open(first);
    require(!reopened.sheet() && reopened.active().document->data.dga &&
                !vector_line_plane_references(*reopened.active().document->data.active_plane()).empty(),
            "working CLIP lost editable ink");
    project.add_timeline("Exposures", 18, 24);
    require(project.resolve(bank, 0, 0) == id && project.resolve(bank, 0, 17) == id, "first exposure");
    auto other = project.add_drawing(bank, 0, 4, "2", true);
    project.remember_timeline(bank, 0, 4);
    project.add_timeline("Alt", 12, 30, true);
    require(project.resolve(bank, 0, 4) == other, "timeline copy");
    project.mark_blank(bank, 0, 6);
    project.select_timeline(0);
    require(project.resolve(bank, 0, 6) == other && project.sheet()->data().general.current_frame == 4,
            "inactive timeline or cursor changed");
    project.select_timeline(1);
    require(!project.resolve(bank, 0, 6), "changed hold on second timeline");
    auto file = root / "STAR-working.clip";
    auto job = project.publish_clip(file, bank, true);
    project.select_timeline(0);
    project.mark_blank(bank, 0, 9);
    project.finish_cut(job.get());
    require(project.modified(), "a save accepted a later change");
    auto copy = Project::open(file);
    require(copy.current_timeline() == 1 && copy.timeline_count() == 2 && !copy.resolve(bank, 0, 6) &&
                !copy.modified() && copy.drawings().size() == 2,
            "working CLIP page selection");
    const auto reordered = root / "reordered.clip";
    external_edit(file, reordered,
                  "UPDATE AnimationCutBank SET FirstTimeLine=2,CurrentIndex=0;"
                  "UPDATE TimeLine SET NextTimeLine=CASE MainId WHEN 1 THEN 0 ELSE 1 END;"
                  "UPDATE TimeLine SET TimeLineName='CSP',CurrentFrame=8 WHERE MainId=2;"
                  "UPDATE Track SET TrackActionMixer2=NULL;");
    auto external_page = Project::open(reordered);
    require(external_page.current_timeline() == 0 && external_page.timeline_info(0).name == "CSP" &&
                external_page.timeline_info(1).name == "Exposures" &&
                external_page.sheet()->data().general.current_frame == 8 && !external_page.resolve(bank, 0, 6) &&
                external_page.resolve(bank, 0, 5),
            "an old snapshot or ID order hid the externally edited legacy track");
    const auto cyclic = root / "cycle.clip";
    external_edit(file, cyclic, "UPDATE TimeLine SET NextTimeLine=1 WHERE MainId=2;");
    refused([&] { (void)Project::open(cyclic); }, "cyclic CLIP timeline list");
    copy.select_timeline(0);
    require(copy.resolve(bank, 0, 9).has_value(), "saved file includes newer on-screen edit");
    const auto exported = root / "STAR-detached.clip";
    auto delivery = project.publish_clip(exported, bank, false).get();
    require(!delivery.working && project.source_path() == file && project.modified() && delivery.clip_bytes &&
                !delivery.clip_bytes->empty(),
            "export rebound working file");
    auto roundtrip = Project::open(exported);
    require(roundtrip.timeline_count() == 2 && !roundtrip.resolve(bank, 0, 9), "detached cels or timing");
    auto line_id = roundtrip.resolve(bank, 0, 0);
    require(line_id && roundtrip.drawing(*line_id).document->data.dga, "plain CLIP rasterized a line drawing");
    const auto& restored_ink = roundtrip.drawing(*line_id).document->data;
    require(!vector_line_plane_references(*restored_ink.active_plane()).empty(), "missing CSP vector geometry");
    project.finish_cut(project.publish_clip(file, bank, true).get());
    require(!project.modified() && !Project::open(file).resolve(bank, 0, 9), "save to current CLIP");
    auto stale = root / "conflict.clip";
    fs::copy_file(file, stale);
    auto conflict = Project::open(stale);
    const auto external = read_file(first);
    write_file_atomic(stale, external);
    refused([&] { (void)conflict.publish_clip(stale, bank, true).get(); }, "external CLIP modification overwritten");
    require(read_file(stale) == external, "file conflict mutated the newer document");
    conflict.add_work_time(22'685'087);
    conflict.finish_cut(conflict.replace_container(bank, {}, {}).get());
    auto replaced = Project::open(stale);
    require(replaced.timeline_count() == conflict.timeline_count() && replaced.work_time_ms() == 22'685'087,
            "confirmed replacement did not retain the edited timeline and work time");
    replaced.add_work_time(1'234);
    auto timed = root / "timed-copy.clip";
    auto receipt = replaced.publish_clip(timed, bank, true).get();
    require(Project::open(timed).work_time_ms() == 22'686'321, "working copy lost accumulated drawing time");
    auto exported_time = root / "timed-export.clip";
    (void)replaced.publish_clip(exported_time, bank, false).get();
    require(Project::open(exported_time).work_time_ms() == 22'686'321, "CLIP transfer lost drawing time");
    refused([&] { (void)replaced.publish_clip(file, bank, true, {}, false, true).get(); },
            "confirmed overwrite escaped its original destination");
    auto package = root / "animation.star";
    project.finish_cut(project.publish_cut(package, bank, true).get());
    auto packed = Project::open(package);
    require(packed.timeline_count() == 2 && packed.current_timeline() == 0 && packed.timeline_info(1).name == "Alt",
            "native package lost an inactive timeline");
    packed.select_timeline(1);
    require(!packed.resolve(bank, 0, 6) && packed.resolve(bank, 0, 5), "inactive native page timing");
}
void unexposed(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    CutSpec spec;
    spec.width = 83;
    spec.height = 64;
    spec.frames = 16;
    spec.drawings = 3;
    spec.vector = false;
    auto p = Project::create_cut(spec);
    p.add_timeline("Reverse", 8, 25);
    p.place_exposure(bank, 0, 0, p.drawings()[2].id);
    p.place_exposure(bank, 0, 4, p.drawings()[0].id);
    p.select_timeline(0);
    p.mark_blank(bank, 0, 1);
    p.mark_blank(bank, 0, 0);
    p.mark_blank(bank, 0, 2);
    auto snapshot = p.publish_clip(root / "reverse.clip", bank, false).get();
    auto q = Project::open(snapshot.project_file);
    require(q.timeline_count() == 2 && q.drawings().size() == 3 && !q.resolve(bank, 0, 0), "missing unexposed cel");
    q.select_timeline(1);
    require(q.drawings()[0].number == "1" && q.drawings()[1].number == "2" && q.drawings()[2].number == "3" &&
                q.resolve(bank, 0, 0) == q.drawings()[2].id && q.resolve(bank, 0, 4) == q.drawings()[0].id,
            "exposure order replaced folder order");
}
void recovery(const fs::path& root) {
    constexpr auto bank = ScoreBank::Derived;
    CutSpec spec;
    spec.width = 82;
    spec.height = 66;
    spec.vector = false;
    spec.drawings = 2;
    spec.hold = 3;
    auto p = Project::create_cut(spec);
    const auto file = root / "recovery.clip", session = root / "edit.session";
    p.finish_cut(p.publish_clip(file, bank, true).get());
    p.active().document->transact(
        "Blue", [](auto& data) { data.active_plane()->raster->set_pixel(23, 35, Pixel::rgba8(21, 50, 213)); });
    auto local = SessionArchive::save(p, {}, session, false).get();
    require(local.published && local.recovered, "missing clip checkpoint");
    auto copy = SessionArchive::read(session);
    require(copy.project.clip_file() && copy.project.drawings().size() == 2 &&
                copy.project.sheet()->data().general.frame_count == spec.frames &&
                copy.project.resolve(bank, 0, 0) != copy.project.resolve(bank, 0, 3) && copy.project.modified(),
            "a drawing-only checkpoint lost a timeline or duplicated the films");
    require(copy.project.active().document->data.active_plane()->raster->pixel(23, 35) == Pixel::rgba8(21, 50, 213),
            "local checkpoint lost drawing edit");
    p.add_timeline("Second", 19, 12);
    p.place_exposure(bank, 0, 1, p.active_id());
    auto lane = p.add_draft("Test lane");
    require(p.set_draft(lane, 4, p.active_id()), "add a draft exposure");
    p.lock_track(bank, 0, true);
    p.select_timeline(0);
    require(p.draft_tracks().empty() && !p.track_locked(bank, 0), "draft lanes or locks shared across pages");
    auto checkpoint = SessionArchive::save(p, {}, session, true).get();
    require(checkpoint.published && checkpoint.package && SessionArchive::finish(p, checkpoint), "CLIP write-back");
    auto restored = SessionArchive::read(session);
    auto& document = restored.project;
    // The draft lane is a separate CSP animation folder with its own cel.
    require(document.clip_file() && document.drawings().size() == 3 && document.timeline_count() == 2 &&
                !document.modified(),
            "clean CLIP recovery");
    document.select_timeline(1);
    require(document.draft_tracks().size() == 1 && document.track_locked(bank, 0) &&
                document.draft_tracks().front().at(4) == document.resolve(bank, 0, 1),
            "inactive locks and drafts");
    document.select_timeline(0);
    auto outside = root / "loose.cel";
    document.mark_blank(bank, 0, 5);
    document.save(document.active_id(), outside);
    document.save_sheet(root / "loose.sxf");
    require(document.modified(), "a sheet export acknowledged all CLIP edits");
    require(document.sheet_path().empty() && document.active().document->path.empty(),
            "a single-member export bound a disk path");
    require(fs::equivalent(document.source_path(), file), "a single-member export redirected the open container");
}
void inspect(const fs::path& file) {
    auto imported = Project::open(file);
    require(imported.clip_file() && imported.editable() && !imported.modified(), "not an editable CLIP");
    Temporary scratch;
    auto check = [&](bool working) {
        const auto name = scratch.path / (working ? "edit.clip" : "transfer.clip");
        auto receipt = imported.publish_clip(name, ScoreBank::Derived, working).get();
        auto reopened = Project::open(name);
        require(reopened.clip_file() && reopened.timeline_count() == imported.timeline_count() &&
                    reopened.current_timeline() == imported.current_timeline(),
                "timeline count or choice changed");
        if (working) {
            require(reopened.drawings().size() == imported.drawings().size(), "working copy changed film count");
            for (std::size_t i = 0; i < imported.drawings().size(); ++i) {
                const auto& src = imported.drawings()[i].document->data;
                const auto& dst = reopened.drawings()[i].document->data;
                require(src.layers.size() == dst.layers.size() && src.current_layer == dst.current_layer,
                        "working CLIP changed layer count or selection");
                for (std::size_t layer = 0; layer < src.layers.size(); ++layer) {
                    const auto& a = src.layers.at(layer);
                    const auto& b = dst.layers.at(layer);
                    require(a.common.name == b.common.name && a.common.flags[1] == b.common.flags[1] &&
                                a.planes.size() == b.planes.size() && a.common.opacity == b.common.opacity,
                            "layer order or appearance changed");
                    for (std::size_t j = 0; j < a.planes.size(); ++j)
                        require(a.planes[j].common.color == b.planes[j].common.color, "plane ink changed");
                    if (const auto* material = a.image_material()) {
                        const auto* copy = b.image_material();
                        require(copy && material->from_unit == copy->from_unit &&
                                    material->source->same_pixels(*copy->source),
                                "material source changed");
                    }
                }
            }
            const auto& sources = imported.media().all_tracks();
            const auto& saved = reopened.media().all_tracks();
            require(saved.size() == sources.size() && !reopened.media().incomplete(),
                    "working copy changed media count");
            for (std::size_t i = 0; i < saved.size(); ++i) {
                const auto& a = sources[i];
                const auto& b = saved[i];
                require(a.timeline == b.timeline && a.info == b.info && a.start == b.start && a.trim == b.trim &&
                            std::abs(a.duration - b.duration) < 1e-7 &&
                            std::abs(a.trim_fraction - b.trim_fraction) < 1e-7 && a.visible == b.visible &&
                            a.muted == b.muted && a.opacity == b.opacity && a.gain == b.gain && a.x == b.x &&
                            a.y == b.y && a.width == b.width && a.height == b.height,
                        "source time or placement changed on save");
                require(a.embedded == b.embedded &&
                            (a.embedded ? read_file(a.file) == read_file(b.file) : a.file == b.file),
                        "media contents or linked path changed");
            }
        }
        for (std::size_t i = 0; i < imported.timeline_count(); ++i) {
            const auto& g = imported.timeline_sheet(i).data().general;
            const auto& other = reopened.timeline_sheet(i).data().general;
            require(g.frame_count == other.frame_count && g.fps == other.fps &&
                        imported.timeline_info(i).first == reopened.timeline_info(i).first &&
                        imported.timeline_info(i).name == reopened.timeline_info(i).name,
                    "timing changed on transfer");
            const auto& from = imported.timeline_sheet(i).data().derived_layers;
            const auto& to = reopened.timeline_sheet(i).data().derived_layers;
            require(from.size() == to.size(), "CLIP transfer changed track count");
            for (std::size_t t = 0; t < from.size(); ++t) {
                require(from[t].field == to[t].field, "changed track visibility");
                for (std::size_t f = 0; f < from[t].cells.size(); ++f) {
                    const auto& a = from[t].cells[f];
                    const auto& b = to[t].cells[f];
                    require(a.marker == b.marker && a.label == b.label, "changed exposure or name");
                }
            }
        }
    };
    check(false);
    check(true);
    std::cout << "sheets=" << imported.timeline_count() << " current=" << imported.current_timeline()
              << " cels=" << imported.drawings().size() << " native and working copies OK\n";
}
void light_state(const fs::path& root) {
    constexpr auto local = ReferenceScope::Drawing, common = ReferenceScope::Shared;
    constexpr auto bank = ScoreBank::Derived;
    auto p = Project::create(160, 90, 144, 4);
    auto path = root / "registration.clip";
    auto a = p.drawings()[0].id, b = p.drawings()[1].id, c = p.drawings()[2].id, d = p.drawings()[3].id;
    p.activate(a);
    p.reference(std::array{b, c}, local);
    p.reference(std::array{d}, common);
    auto before = p.references(local);
    auto first = before.front();
    first.multiply = false;
    first.opacity = 37;
    first.mode = PreviewReferenceMode::Monotone;
    first.flip_y = true;
    first.pose = {0, 1.25, 19.25, 7.5};
    first.tint = 0x4422ee;
    first.warp = Homography::translate(1, 2);
    require(p.configure_reference(first), "cannot set light-table pose");
    require(p.set_reference_visible(d, false, common), "cannot hide common cel");
    WorkingSheet self{1, 72, true, true};
    p.set_working_sheet(a, self);
    p.table_opacity(43);
    p.light_display().hidden = false;
    p.light_display().show_all = true;
    p.light_display().steps = {-3, 1, 5};
    const auto display = p.light_display();
    auto other = p.drawing(first.id).number;
    p.finish_cut(p.publish_clip(path, bank, true).get());
    require(!p.light_modified(), "published reference state is still dirty");
    auto q = Project::open(path);
    auto owner = q.drawings().front().id;
    q.activate(owner);
    auto rows = q.references(local);
    require(rows.size() == 2 && q.drawing(rows[0].id).number == other && q.working_sheet() == self &&
                !q.light_modified(),
            "native light-table owner, order, or working sheet lost");
    auto row = rows[0];
    require(row.multiply == false && row.mode == first.mode && row.opacity == 37 && row.flip_y &&
                std::abs(row.pose.b - 1.25) < 1e-7 && std::abs(row.pose.x - 19.25) < 1e-7 &&
                std::abs(row.pose.y - 7.5) < 1e-7 && row.tint == first.tint && row.warp == first.warp &&
                q.light_display() == display && q.table_opacity() == 43 && q.references(common).size() == 1 &&
                !q.references(common).front().visible,
            "light-table style or transform changed on reopen");
    q.activate(rows[0].id);
    require(q.references(local).empty() && q.working_sheet() == WorkingSheet{} && q.references(common).size() == 1,
            "local and shared lamps intermingled");
    q.activate(owner);
    q.set_reference_opacity(row.id, 54, local);
    auto job = q.publish_clip(path, bank, true);
    q.set_reference_opacity(row.id, 91, local);
    q.finish_cut(job.get());
    require(q.light_modified(), "async save swallowed a newer light-table edit");
    auto check = Project::open(path);
    check.activate(check.drawings().front().id);
    require(check.references(local).front().opacity == 54, "ordinary save did not update native light table");
    // One live film can have multiple placements in each list. Editing
    // or deleting one must not affect the order or state of its siblings.
    const auto duplicate = q.reference(std::array{row.id}, local).front();
    auto changed = duplicate;
    changed.pose = {1, 0, -11, 17};
    changed.opacity = 32;
    changed.multiply = true;
    q.configure_reference(changed);
    q.reference(std::array{row.id, row.id}, common);
    require(q.references_for(owner).size() == 5, "manual placements were deduplicated on the canvas");
    q.finish_cut(q.publish_clip(path, bank, true).get());
    auto repeated = Project::open(path);
    repeated.activate(repeated.drawings().front().id);
    auto staged = repeated.references(local);
    const auto others = repeated.references(common);
    require(staged.size() == 3 && staged[0].id == staged[2].id && staged[0].registration != staged[2].registration &&
                staged[0].opacity == 91 && staged[0].flip_y && staged[2].opacity == 32 && staged[2].multiply == true &&
                staged[2].pose == changed.pose && others.size() == 3 && others[1].id == others[2].id &&
                others[1].id == staged[0].id && repeated.working_sheet() == self && repeated.drawings().size() == 4,
            "CLIP lost independent repeated film placements");
    repeated.move_reference(staged[2].key(), local, local, 0, true);
    repeated.unreference(staged[0].key(), local);
    repeated.unreference(others[1].key(), common);
    repeated.finish_cut(repeated.publish_clip(path, bank, true).get());
    auto reduced = Project::open(path);
    reduced.activate(reduced.drawings().front().id);
    auto remaining = reduced.references(local);
    require(remaining.size() == 2 && remaining[0].opacity == 32 && remaining[0].pose == changed.pose &&
                reduced.working_sheet() == self && reduced.references(common).size() == 2,
            "CLIP retained a removed placement or deleted all copies");
    q = std::move(reduced);
    require(q.clear_all_references(), "nothing to clear");
    q.finish_cut(q.publish_clip(path, bank, true).get());
    auto empty = Project::open(path);
    require(!empty.has_light_tables() && empty.drawings().size() == 4, "cleared references reappeared as artwork");
    CutSpec dimensions;
    dimensions.width = 160;
    dimensions.height = 90;
    auto still = Project::create_single(dimensions);
    auto pin = make_document(51, 37);
    pin.active_plane()->raster->set_pixel(5, 6, Pixel::rgba8(0xec, 0x40, 0x33));
    pin.active_plane()->pixels_changed = true;
    Version v{"external/gallery/item", 1, std::make_shared<const Bytes>(encode_cel(pin))};
    const auto first_pin = still.insert_reference(v, pin, "Imported", still.active_id(), local, 0, 87, true);
    const auto next_pin = still.insert_reference(v, std::move(pin), "Imported", still.active_id(), local, 1, 24);
    require(first_pin == next_pin && still.references(local).size() == 2, "pin data was duplicated or row replaced");
    const auto art = root / "pinned.clip";
    still.finish_cut(still.publish_clip(art, bank, true).get());
    still.table_opacity(88);
    still.finish_cut(still.publish_clip(art, bank, true).get());
    {
        media::clip_detail::Chunks source(art);
        auto db = media::clip_detail::database(source);
        media::clip_detail::Query proxies(db.get(), "SELECT MainId FROM Layer WHERE LayerType=10016");
        require(proxies.step() && !proxies.step(), "opacity edit duplicated the registered reference");
    }
    auto reopened = Project::open(art);
    auto pinned = reopened.references(local);
    require(pinned.size() == 2 && pinned.front().opacity == 87 && pinned.back().opacity == 24 &&
                pinned[0].id == pinned[1].id && pinned[0].key() != pinned[1].key() && reopened.working_sheet().above == 1 &&
                reopened.drawing(pinned[0].id).pinned &&
                reopened.drawing(pinned[0].id).document->data.active_plane()->raster->pixel(5, 6).r == 0xecec,
            "embedded pin snapshot or placement lost in still CLIP");
}
void native_lights(const fs::path& input, const fs::path& root) {
    auto sample = root / "registered.clip";
    fs::copy_file(input, sample);
    auto lists = [&] {
        std::map<std::int64_t, Bytes> raw;
        media::clip_detail::Chunks source(sample);
        auto db = media::clip_detail::database(source);
        media::clip_detail::Query query(db.get(), "SELECT MainId, LightTableInfo FROM Layer");
        while (query.step())
            if (auto data = query.data("LightTableInfo"); data.size() > 15)
                raw.emplace(query.integer("MainId"), std::move(data));
        return raw;
    };
    auto original = lists();
    auto p = Project::open(sample);
    const auto count = p.drawings().size();
    const auto shared = p.references(ReferenceScope::Shared).size();
    std::size_t total = 0;
    for (const auto& d : p.drawings())
        if (!d.pinned) {
            p.activate(d.id);
            total += p.references(ReferenceScope::Drawing).size();
        }
    std::cout << "native local=" << total << " common=" << shared << " opacity=" << p.table_opacity()
              << " drawings=" << count << std::endl;
    require(total + shared > 0, "native CLIP references not discovered");
    p.table_opacity(42);
    p.finish_cut(p.publish_clip(sample, ScoreBank::Derived, true).get());
    auto q = Project::open(sample);
    const auto written = lists();
    for (const auto& [key, blob] : original)
        if (!written.contains(key) || blob != written.at(key))
            std::cerr << "modified native registration owner=" << key << " size=" << blob.size() << "\n";
    require(original == written, "global opacity changed untouched native light-table records");
    std::cout << "unchanged registration blobs=" << original.size() << std::endl;
    std::size_t after = 0;
    for (const auto& d : q.drawings())
        if (!d.pinned) {
            q.activate(d.id);
            after += q.references(ReferenceScope::Drawing).size();
        }
    require(after == total && q.table_opacity() == 42 && q.references(ReferenceScope::Shared).size() == shared &&
                q.drawings().size() == count && q.timeline_count() == p.timeline_count() &&
                q.work_time_ms() == p.work_time_ms() && q.media().all_tracks().size() == p.media().all_tracks().size(),
            "light-table edit changed native document");
    std::cout << "re-open preserved light tables, media, drawings, time, timelines" << std::endl;
}
void append_page(const fs::path& input, const fs::path& root) {
    auto dest = root / "append-page.clip";
    fs::copy_file(input, dest);
    auto catalog = media::clip_catalog(dest, true);
    std::cout << "Preview " << (catalog.playback ? catalog.playback->pages.size() : 0) << " pages " << catalog.frames
              << " frames " << catalog.tracks << " lanes" << std::endl;
    auto p = Project::open(dest);
    std::cout << "Document clip=" << p.clip_file() << " pages=" << p.timeline_count()
              << " films=" << p.drawings().size() << " editable=" << p.editable() << " add=" << p.can_add_timeline()
              << " copy=" << p.requires_clip_copy() << std::endl;
    const auto count = p.timeline_count(), films = p.drawings().size();
    require(p.clip_file() && p.can_add_timeline(), "CLIP is not editable");
    require(!catalog.playback || catalog.playback->pages.size() == count, "lost a timeline on open");
    const auto old_frames = count ? p.timeline_frames(0) : 0;
    constexpr auto bank = ScoreBank::Derived;
    p.add_timeline("New timeline", 24, 24, count != 0, bank);
    require(p.timeline_count() == count + 1 && p.current_timeline() == count, "new timeline missing");
    auto output = p.requires_clip_copy() ? root / "append-working.clip" : dest;
    std::cout << "Adding " << p.timeline_count() << " pages before save" << std::endl;
    p.finish_cut(p.publish_clip(output, bank, true).get());
    auto reopened = Project::open(output);
    std::cout << "Reopen " << reopened.timeline_count() << " pages " << reopened.drawings().size() << " drawings"
              << std::endl;
    require(reopened.clip_file() && reopened.timeline_count() == count + 1 && reopened.timeline_frames(count) == 24 &&
                reopened.timeline_info(count).name == "New timeline" && reopened.drawings().size() == films &&
                (!count || reopened.timeline_frames(0) == old_frames),
            "added timeline or artwork changed on save");
}
}  // namespace
}  // namespace retas::studio

int main(int argc, char** argv) {
    try {
        Temporary tmp;
        if (argc == 3 && std::string_view(argv[1]) == "--native-lights") {
            retas::studio::native_lights(fs::path(argv[2]), tmp.path);
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--append-page") {
            retas::studio::append_page(fs::path(argv[2]), tmp.path);
            return 0;
        }
        const auto root = argc > 1 ? fs::path(argv[1]) : tmp.path;
        retas::studio::encode(root);
        retas::studio::add_native_timelines(root);
        retas::studio::named_track_folders(root);
        retas::studio::cropped_camera_samples();
        retas::studio::camera_animation(root);
        retas::studio::layered_artwork(root);
        retas::studio::dropped_cels(root);
        retas::studio::cut_templates(root);
        retas::studio::track_appearance(root);
        retas::studio::transparent_ink(root);
        retas::studio::legacy_resources(root);
        retas::studio::paper(root);
        retas::studio::animation_frames(root);
        retas::studio::keyed_video_position(root);
        retas::studio::media_tracks(root);
        retas::studio::light_table(root);
        retas::studio::light_state(root);
        retas::studio::pressure_vectors(root);
        retas::studio::update_vectors(root);
        retas::studio::independent_layers(root);
        retas::studio::trace_order(root);
        retas::studio::drawing_plane_layers(root);
        retas::studio::placed_images(root);
        retas::studio::transformed_movie(root);
        retas::studio::working_file(root);
        retas::studio::unexposed(root);
        retas::studio::recovery(root);
        for (int i = 2; i < argc; ++i)
            retas::studio::inspect(fs::path(argv[i]));
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
