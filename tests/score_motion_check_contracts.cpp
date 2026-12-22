#include "retas/score_motion_check.hpp"
#include "retas/preview.hpp"
#include <atomic>
#include <chrono>
#include <iostream>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
struct Temp {
    std::filesystem::path path;
    Temp() {
        static std::atomic<unsigned> n{};
        for (unsigned i = 0; i < 100; ++i) {
            path = std::filesystem::temp_directory_path() /
                   ("score-motion-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                    "-" + std::to_string(n++));
            if (std::filesystem::create_directory(path))
                return;
        }
        throw std::runtime_error("No temporary folder");
    }
    ~Temp() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};
CutFolderNewSettings root_settings(std::string name, int kind = 1, int w = 4, int h = 4) {
    CutFolderNewSettings s;
    s.name = std::move(name);
    s.kind = std::uint16_t(kind);
    s.layout.layer_count = 2;
    for (int i = 0; i < 9; ++i)
        s.category_names[std::size_t(i)] = ascii("Category" + std::to_string(i));
    for (int i : {0, 4})
        s.metadata.paper.lengths[std::size_t(i)] = {std::bit_cast<std::uint64_t>(double(w)), 0,
                                                    std::bit_cast<std::uint64_t>(144.0)};
    for (int i : {1, 5})
        s.metadata.paper.lengths[std::size_t(i)] = {std::bit_cast<std::uint64_t>(double(h)), 0,
                                                    std::bit_cast<std::uint64_t>(144.0)};
    return s;
}
ScoreDocument score(int frames = 4, int layers = 1) {
    ScoreGeneral g;
    g.frame_count = std::max(4, frames);
    g.layer_count = layers;
    g.fps = 24;
    g.settings.resize(6);
    g.visibility.resize(7);
    auto d = ScoreDocument::create(g);
    if (frames >= 4)
        return d;
    auto data = d.data();
    data.general.frame_count = frames;
    for (auto* bank : {&data.primary_layers, &data.derived_layers})
        for (auto& layer : *bank)
            layer.cells.resize(std::size_t(frames));
    data.voice.resize(std::size_t(frames));
    return ScoreDocument(std::move(data));
}
DocumentData image(int w, int h, Pixel value) {
    auto d = make_document(w, h);
    d.base.lengths[2] = {double(w / 2), 0, 144};
    d.base.lengths[3] = {double(h / 2), 0, 144};
    d.base.lengths[4] = {double(w), 0, 144};
    d.base.lengths[5] = {double(h), 0, 144};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            d.active_plane()->raster->set_pixel(x, y, value);
    return d;
}
void source(const std::filesystem::path& folder, std::string file, std::string number, const DocumentData& data) {
    write_file_atomic(folder / file, encode_cel(data));
    CelFolderIndex index;
    if (std::filesystem::exists(folder / "cfinfo.cf6"))
        index = load_native_cel_folder_index(read_file(folder / "cfinfo.cf6"));
    index.entries.push_back({std::move(file), std::move(number), int(index.entries.size())});
    write_file_atomic(folder / "cfinfo.cf6", save_native_cel_folder_index(index));
}
MotionCheckSettings primary() {
    MotionCheckSettings s;
    s.show_score_layer = 1;
    return s;
}
void expose(ScoreDocument& d, ScoreBank b, int layer, int frame, std::string text) {
    d.set_exposure(b, std::size_t(layer), std::size_t(frame), 1, ascii(text));
}
ScoreMotionEvent command(ScoreMotionCheckSession& s, std::int64_t t, int c) {
    return s.tick(t, std::span(&c, 1));
}
void pixels_and_matching(const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, root_settings("Pixels"));
    const auto a = root->directory() / "Key Animation/A", b = root->directory() / "Key Animation/B";
    source(a, "wrong999.cel", "1", image(4, 4, Pixel::rgba8(20, 40, 60)));
    source(a, "second888.cel", "2", image(4, 4, Pixel::rgba8(200, 100, 50)));
    source(b, "b777.cel", "1", image(4, 4, Pixel::rgba8(0, 255, 0)));
    root->expand_children();
    auto d = score();
    expose(d, ScoreBank::Primary, 0, 0, "1");
    expose(d, ScoreBank::Primary, 0, 2, "2");
    const auto baseline = encode_score(d.data());
    const auto generation = d.state_generation();
    ScoreMotionCheckSession player(d, *root, primary());
    auto e = player.tick(0);
    check(e.frame->pixel(0, 0) == Pixel::rgba8(20, 40, 60), "CF06 stored number selects file despite filename999");
    const auto cached = e.frame;
    check(player.tick(41).frame == cached && player.cached_frames() == 1, "held exposure reuses immutable cache");
    check(player.tick(82).frame->pixel(0, 0) == Pixel::rgba8(200, 100, 50) && player.cached_frames() == 2,
          "changed exposure renders another cache");
    check(encode_score(d.data()) == baseline && d.state_generation() == generation,
          "playback leaves Score bytes/history generation unchanged");
    auto two = score(4, 2);
    expose(two, ScoreBank::Primary, 0, 0, "1");
    expose(two, ScoreBank::Primary, 1, 0, "1");
    ScoreMotionCheckSession stacked(two, *root, primary());
    check(stacked.tick(0).frame->pixel(0, 0) == Pixel::rgba8(0, 255, 0),
          "reverse column order puts last opaque column first");
    auto data = d.data();
    data.primary_layers[0].cells[1].marker = 8;
    data.primary_layers[0].cells[3].marker = 2;
    ScoreDocument marked(data);
    ScoreMotionCheckSession marks(marked, *root, primary());
    check(marks.tick(0).frame->pixel(0, 0) == Pixel::rgba8(20, 40, 60), "flag1 sets exposure");
    check(marks.tick(41).frame->pixel(0, 0) == Pixel::rgba8(255, 255, 255), "flag8 clears exposure");
    marks.tick(82);
    check(marks.tick(123).frame->pixel(0, 0) == Pixel::rgba8(200, 100, 50), "other markers hold prior exposure");
    auto partial_root = CutFolderRoot::create(parent, root_settings("Partial"));
    source(partial_root->directory() / "Key Animation/A", "p1.cel", "1", image(4, 4, Pixel::rgba8(40, 100, 200, 128)));
    partial_root->expand_children();
    auto part = score();
    expose(part, ScoreBank::Primary, 0, 0, "1");
    ScoreMotionCheckSession normal(part, *partial_root, primary());
    check(normal.tick(0).frame->pixel(0, 0) == Pixel::rgba8(202, 217, 242),
          "native white-complement CEL then Score integer ordinary blend literal");
    auto dark = primary();
    dark.darken = 1;
    ScoreMotionCheckSession darkened(part, *partial_root, dark);
    check(darkened.tick(0).frame->pixel(0, 0) == Pixel::rgba8(148, 178, 228),
          "Darken min/max does not attenuate source alpha again");
    dark.background = 0x111111;
    ScoreMotionCheckSession background(part, *partial_root, dark);
    check(background.tick(0).frame->pixel(0, 0) == Pixel::rgba8(29, 59, 109),
          "BG terminal uses(256-alpha) shift8, independent of /255 blend");
    root->close();
    partial_root->close();
}
void groups_and_numeric(const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, root_settings("Groups"));
    source(root->directory() / "Layout", "lo1.cel", "1", image(4, 4, Pixel::rgba8(255, 0, 0)));
    source(root->directory() / "BG", "bg1.cel", "1", image(4, 4, Pixel::rgba8(0, 0, 255)));
    source(root->directory() / "Inbetween/A", "in9.cel", "001a", image(4, 4, Pixel::rgba8(30, 60, 90)));
    root->expand_children();
    auto d = score();
    d.rename_layer(0, ascii("Layout"));
    expose(d, ScoreBank::Primary, 0, 0, "1");
    ScoreMotionCheckSession no_layout(d, *root, primary());
    check(no_layout.tick(0).frame->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "native Score group search excludes Layout");
    d.rename_layer(0, ascii("bG"));
    ScoreMotionCheckSession common(d, *root, primary());
    check(common.tick(0).frame->pixel(0, 0) == Pixel::rgba8(0, 0, 255),
          "BG common matches layer name case-insensitively");
    d.rename_layer(0, ascii("A"));
    expose(d, ScoreBank::Derived, 0, 0, "1A");
    MotionCheckSettings second;
    ScoreMotionCheckSession numeric(d, *root, second);
    check(numeric.tick(0).frame->pixel(0, 0) == Pixel::rgba8(30, 60, 90),
          "SECOND parses CF06 number with leading zeros and uppercase suffix");
    auto kind2 = CutFolderRoot::create(parent, root_settings("Kind2", 2));
    source(kind2->directory() / "A", "a1.cel", "1", image(4, 4, Pixel::rgba8(20, 80, 120)));
    source(kind2->directory() / "-BG", "bg1.cel", "1", image(4, 4, Pixel::rgba8(120, 80, 20)));
    kind2->expand_children();
    auto k = score();
    expose(k, ScoreBank::Primary, 0, 0, "1");
    expose(k, ScoreBank::Derived, 0, 0, "1");
    ScoreMotionCheckSession key(k, *kind2, primary());
    ScoreMotionCheckSession inbetween(k, *kind2, second);
    check(key.tick(0).frame->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "kind2 ignores child mask but has no FIRST groups");
    check(inbetween.tick(0).frame->pixel(0, 0) == Pixel::rgba8(20, 80, 120),
          "kind2 SECOND consumes its Inbetween collection");
    k.rename_layer(0, ascii("-BG"));
    ScoreMotionCheckSession bg_first(k, *kind2, primary());
    check(bg_first.tick(0).frame->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "kind2 BG name flag does not create a common group");
    root->close();
    kind2->close();
}
void geometry_and_sources(const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, root_settings("Geometry", 1, 2, 2));
    auto data = image(4, 3, Pixel::rgba8(0, 0, 0));
    data.base.lengths[2] = {0, 0, 144};
    data.base.lengths[3] = {0, 0, 144};
    data.base.lengths[4] = {4, 0, 144};
    data.base.lengths[5] = {3, 0, 144};
    source(root->directory() / "Key Animation/A", "crop1.cel", "1", data);
    root->expand_children();
    auto d = score();
    expose(d, ScoreBank::Primary, 0, 0, "1");
    ScoreMotionCheckSession crop(d, *root, primary());
    auto e = crop.tick(0);
    check(e.frame->width == 2 && e.frame->height == 2 && e.frame->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "negative Frame origin retains destination padding");
    auto all = primary();
    all.show_all = 1;
    all.scale = 200;
    ScoreMotionCheckSession whole(d, *root, all);
    e = whole.tick(0);
    check(e.frame->width == 4 && e.frame->height == 3 && e.frame->pixel(0, 0) == Pixel::rgba8(0, 0, 0),
          "ShowAll takes maximum source page, scale200 changes presentation only");
    all.scale = 50;
    ScoreMotionCheckSession half(d, *root, all);
    e = half.tick(0);
    check(e.frame->width == 2 && e.frame->height == 1, "scale reduction keeps native half-tie toward zero");
    root->close();
    for (int depth : {1, 8, 16, 24, 32, 64}) {
        auto r = CutFolderRoot::create(parent, root_settings("Depth" + std::to_string(depth), 1, 2, 1));
        auto source_data = make_document(2, 1, depth);
        source_data.base.lengths[2] = {1, 0, 144};
        source_data.base.lengths[3] = {0, 0, 144};
        source_data.base.lengths[4] = {2, 0, 144};
        source_data.base.lengths[5] = {1, 0, 144};
        auto& raster = *source_data.active_plane()->raster;
        auto bytes = std::make_shared<Bytes>(raster.tile_bytes(), 0);
        if (depth == 1)
            (*bytes)[0] = 0x80;
        else if (depth <= 16)
            std::fill_n(bytes->begin(), depth / 8, 255);
        else if (depth == 24) {
            (*bytes)[0] = 255;
        } else
            raster.set_pixel(0, 0, Pixel::rgba8(0, 0, 0));
        if (depth <= 24)
            raster.tiles[{0, 0}] = bytes;
        source(r->directory() / "Key Animation/A", "depth1.cel", "1", source_data);
        r->expand_children();
        ScoreMotionCheckSession low(d, *r, primary());
        e = low.tick(0);
        check(e.frame && e.frame->depth == 32, "legal low/high-depth source reaches actual Motion renderer");
        r->close();
    }
    auto missing = CutFolderRoot::create(parent, root_settings("Missing", 1, 4, 4));
    missing->expand_children();
    ScoreMotionCheckSession absent(d, *missing, primary());
    e = absent.tick(0);
    check(e.frame->pixel(0, 0) == Pixel::rgba8(0, 0, 255) && e.frame->pixel(3, 0) == Pixel::rgba8(255, 255, 255),
          "missing entry uses native two-segment inclusive polygon diagnostic");
    missing->close();
}
void clock_and_audio(const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, root_settings("Clock"));
    root->expand_children();
    auto d = score();
    d.transact("fixture", [](auto& data) {
        for (auto* bank : {&data.primary_layers, &data.derived_layers}) {
            auto& row = (*bank)[0];
            for (int f = 0; f < 4; ++f) {
                row.cells[std::size_t(f)].marker = 1;
                row.cells[std::size_t(f)].label[0] = std::uint8_t("1121"[f]);
            }
        }
        data.voice[0] = Bytes{'A', 0, 0, 0, 0, 0};
        data.voice[2] = Bytes{'B', 0, 0, 0, 0, 0};
    });
    auto settings = primary();
    settings.fps_index = 99;
    settings.show_voice = 1;
    settings.selected_area = 1;
    settings.show_light_table = 1;
    ScoreMotionCheckSession session(d, *root, settings);
    auto e = command(session, 0, 6);
    check(e.frame_index == 0 && e.fps == 24 && e.hud && e.warming,
          "Score FPS ignores FPSIndex, warm ignores navigation, HUD starts on");
    check(e.voice == ascii("A"), "voice starts at last nonempty text");
    e = session.tick(41);
    check(e.frame_index == 1 && e.voice == ascii("A"), "empty voice row holds prior text");
    e = session.tick(82);
    check(e.frame_index == 2 && e.voice == ascii("B"), "voice changes independently from cached image");
    session.tick(123);
    e = session.tick(164);
    check(!e.warming && e.frame_index == 0 && session.cached_frames() == 2,
          "warm completes after whole closed range and deduplicates nonadjacent exposures");
    e = command(session, 165, 2);
    check(e.frame_index == 0 && !e.playing, "navigation during play first pauses without changing frame");
    e = command(session, 166, 2);
    check(e.frame_index == 2 && !e.playing, "paused next distinct cache skips repeated frame1");
    e = command(session, 167, 4);
    check(e.frame_index == 3, "next frame includes repeated cache");
    e = command(session, 168, 1);
    check(e.frame_index == 2, "previous distinct cache");
    command(session, 169, 5);
    e = command(session, 1000, 7);
    check(e.frame_index == 1 && e.playing && e.deadline_ms == 205,
          "resume displays exactly next frame while retaining native epoch");
    e = session.tick(1000);
    check(e.frame_index == 2 && e.deadline_ms == 1041, "next tick can immediately use old epoch without catch-up");
    e = command(session, 1001, 16);
    check(e.fps == 8 && e.deadline_ms == 1125, "temporary FPS preserves frame epoch");
    e = command(session, 1002, 17);
    check(e.fps == 24 && session.settings().fps_index == 99,
          "command17 restores Score FPS without preference mutation");
    check(!command(session, 1003, 9).hud, "HUD toggles after warm");
    check(command(session, 1004, 27).exited, "Escape stops playback");
    check(session.close().empty(), "close after Escape is idempotent");
    auto one = score();
    MotionCheckSettings blank;
    blank.pause = 1;
    blank.pause_time = 2;
    ScoreMotionCheckSession single(one, *root, blank, {1, 1});
    single.tick(0);
    e = single.tick(41);
    check(e.blank && e.warming && e.deadline_ms == 2041,
          "single-frame inclusive range supports first-cycle blank pause");
    check(command(single, 500, 6).blank, "blank ignores navigation");
    e = single.tick(2041);
    check(!e.blank && !e.warming && e.frame_index == 1, "blank expiry wraps to same cached frame");
    check(single.cached_frames() == 1, "single-frame cache is reused");
    single.close();
    const Bytes wave{'R', 'I', 'F', 'F', 40,  0,   0,   0,   'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
                     16,  0,   0,   0,   1,   0,   1,   0,   88,  2,   0,   0,   88,  2,   0,   0,
                     1,   0,   8,   0,   'd', 'a', 't', 'a', 4,   0,   0,   0,   0,   64,  128, 255};
    const auto path = root->directory() / "score.sxf", sound = root->directory() / "tone.wav";
    write_file_atomic(sound, wave);
    d.save(path);
    d.bind_sound(sound, ScoreSoundBindMode::Reference);
    settings.play_sound = 1;
    std::vector<ScoreMotionAudioAction> requests;
    ScoreMotionAudio sink{[&](const auto& action) { requests.push_back(action); }};
    ScoreMotionCheckSession audio(d, *root, settings, {}, default_batch_image_codecs(), sink);
    e = audio.tick(0);
    check(e.audio.empty(), "warming bypasses audio Play");
    audio.tick(41);
    audio.tick(82);
    audio.tick(123);
    e = audio.tick(164);
    check(e.audio == std::vector<ScoreMotionAudioAction>{{ScoreMotionAudioAction::Kind::Play, 1, 0, 75, false}},
          "first completed warm wrap starts Play on Score600tick timebase");
    e = command(audio, 165, 8);
    check(e.audio.size() == 2 && e.audio[0].kind == ScoreMotionAudioAction::Kind::Play &&
              e.audio[1].kind == ScoreMotionAudioAction::Kind::Stop && e.audio[1].only_if_playing,
          "playing first-frame pause requests Play then StopIfPlaying");
    e = command(audio, 166, 9);
    check(!e.playing && e.audio.size() == 1 && e.audio[0].kind == ScoreMotionAudioAction::Kind::Stop,
          "paused HUD redisplay still checks global sound Stop");
    e = command(audio, 167, 7);
    check(e.frame_index == 1 && e.audio[0].start_ticks == 25, "resume requests sound from newly displayed frame");
    command(audio, 168, 16);
    e = command(audio, 169, 27);
    check(e.audio.size() == 1 && e.audio[0].kind == ScoreMotionAudioAction::Kind::Stop && e.audio[0].only_if_playing,
          "exit requests global StopIfPlaying");
    check(!requests.empty() && requests.back().kind == ScoreMotionAudioAction::Kind::Stop,
          "audio sink receives requests without a physical device");
    ScoreMotionCheckSession stopped(d, *root, settings, {}, default_batch_image_codecs(), sink);
    stopped.tick(10);
    rejects([&] { stopped.tick(9); }, "backward clock fails");
    check(requests.back().kind == ScoreMotionAudioAction::Kind::Stop && requests.back().only_if_playing,
          "exception dispatches global StopIfPlaying");
    root->close();
}
void settings_and_failures(const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, root_settings("Failures"));
    source(root->directory() / "Key Animation/A", "one1.cel", "1", image(4, 4, Pixel::rgba8(5, 10, 15)));
    root->expand_children();
    auto d = score();
    expose(d, ScoreBank::Primary, 0, 0, "1");
    PrefArchive old{{ascii("Unknown"), Bytes{7}}};
    auto accepted = primary();
    accepted.fps_index = -88;
    const auto cancel = accept_score_motion_settings(2, true, accepted, old);
    check(!cancel.save && !cancel.play && cancel.preferences == old, "settings cancel preserves exact preferences");
    const auto save = accept_score_motion_settings(1, true, accepted, old);
    check(save.save && !save.play && load_motion_check_preferences(save.preferences) == accepted,
          "accepted settings persist uninterpreted FPSIndex");
    check(accept_score_motion_settings(1219, true, accepted, old).play &&
              !accept_score_motion_settings(1219, false, accepted, old).play,
          "settings1219 playback follows pre-dialog Whole availability");
    rejects([&] { ScoreMotionCheckSession bad(d, *root, {}, {-1, 3}); }, "negative range rejects");
    rejects([&] { ScoreMotionCheckSession bad(d, *root, {}, {3, 4}); }, "range past end rejects");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { ScoreMotionCheckSession bad(d, *root, {}, {}, default_batch_image_codecs(), {}, stop.get_token()); },
            "pre-cancelled preparation rejects");
    auto codecs = default_batch_image_codecs();
    ScoreMotionCheckSession* active{};
    codecs.formats[0].decode = [&](auto, auto, auto) -> BatchDecodedImage {
        active->tick(1);
        return {};
    };
    ScoreMotionCheckSession reentrant(d, *root, primary(), {}, codecs);
    active = &reentrant;
    rejects([&] { reentrant.tick(0); }, "recursive loader rejects");
    rejects([&] { reentrant.tick(1); }, "failed session stays closed");
    codecs = default_batch_image_codecs();
    codecs.formats[0].decode = [](auto, auto, auto) {
        auto result = BatchDecodedImage{image(4, 4, Pixel::rgba8(0, 0, 0)), {}};
        result.data.active_plane()->raster->tiles[{0, 0}] = {};
        return result;
    };
    ScoreMotionCheckSession invalid(d, *root, primary(), {}, codecs);
    rejects([&] { invalid.tick(0); }, "untrusted codec null tile rejected before raster access");
    auto source_data = image(4, 4, Pixel::rgba8(0, 0, 0));
    PreviewOptions resources;
    resources.motion_check = true;
    resources.resources = {0, 128ull * 1024 * 1024 - 16};
    std::array<std::uint64_t, 2> admission;
    const auto rendered = PreviewScene(source_data, nullptr, {}, resources).render_layers({0, 0, 4, 4}, admission);
    check(rendered.pixel(0, 0).a == 255 && admission[1] == 128ull * 1024 * 1024,
          "column returns complete cumulative preparation/render admission");
    resources.resources = admission;
    const auto second = PreviewScene(source_data, nullptr, {}, resources).render_layers({0, 0, 4, 4}, admission);
    check(second.pixel(0, 0).a == 255 && admission[1] == resources.resources[1] + 16,
          "another column continues cumulative accounting");
    resources.resources[1] = UINT64_MAX;
    rejects([&] { PreviewScene(source_data, nullptr, {}, resources).render_layers({0, 0, 4, 4}, admission); },
            "column visit counter cannot wrap");
    ScoreMotionCheckSession frozen(d, *root, primary());
    d.rename_layer(0, ascii("other"));
    root->clear_children();
    check(frozen.tick(0).frame->pixel(0, 0) == Pixel::rgba8(5, 10, 15),
          "prepared playback owns descriptors across later document and root changes");
    root->close();
}
void stylos_ink(const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, root_settings("StylosInk", 1, 65, 1));
    auto page = image(65, 1, Pixel::rgba8(0, 0, 0));
    page.dga = true;
    auto& layer = page.layers.front();
    layer.family = 0x12000200;
    auto& pen = layer.planes.front();
    pen.family = 0x11210001;
    pen.common.flags[1] = pen.common.flags[4] = 1;
    pen.common.color = 0xffff000000000000ULL;
    pen.common.opacity_mode = 1;
    pen.common.depth = 1;
    pen.common.resolution = 1152;
    pen.common.width = 520;
    pen.common.height = 8;
    pen.raster = Raster(520, 8, 1, 1152);
    for (int n = 0; n <= 64; ++n)
        for (int bit = 0; bit < n; ++bit) {
            int x = 8 * n + bit % 8, y = bit / 8;
            auto& tile = pen.raster->tiles[{x / 256, 0}];
            if (!tile)
                tile = std::make_shared<Bytes>(8192, 0);
            (*tile)[size_t(y) * 32 + (x % 256) / 8] |= std::uint8_t(0x80 >> (x % 8));
        }
    source(root->directory() / "Inbetween/A", "A0001.dga", "1", page);
    root->expand_children();
    auto d = score();
    expose(d, ScoreBank::Derived, 0, 0, "1");
    ScoreMotionCheckSession job(d, *root, {}, {}, default_batch_image_codecs(), {}, {}, ScoreMotionRenderer::Stylos260);
    auto frame = job.render_frame(0);
    // Taken from the complete 0..64 coverage ramp in native Stylos 2.6 output.
    const int expected[] = {255, 253, 249, 246, 241, 238, 234, 230, 225, 222, 218, 214, 210, 206, 202, 198, 193,
                            190, 186, 182, 178, 174, 170, 166, 162, 158, 154, 150, 146, 142, 138, 134, 129, 126,
                            122, 118, 114, 110, 106, 102, 98,  94,  90,  86,  82,  78,  74,  70,  66,  62,  58,
                            54,  50,  46,  42,  38,  34,  30,  26,  22,  18,  14,  10,  6,   0};
    for (int i = 0; i < 65; ++i) {
        const int g = expected[i];
        check(frame.pixel(i, 0) == Pixel::rgba8(g, g, g), "Stylos eight-times ink coverage");
    }
    check(job.representative(1) == 0 && job.unique_frames().size() == 1, "background worker shares held exposure");
    check(load_stylos_motion_preferences({}).show_score_layer == 2, "Stylos default inbetween bank");
    PrefArchive preferences{{ascii("ShowScoreLayer"), Bytes{0, 1}}};
    check(load_stylos_motion_preferences(preferences).show_score_layer == 1,
          "native big-endian Stylos bank preference");
}

}  // namespace
int main() {
    try {
        Temp t;
        stylos_ink(t.path);
        pixels_and_matching(t.path);
        groups_and_numeric(t.path);
        geometry_and_sources(t.path);
        clock_and_audio(t.path);
        settings_and_failures(t.path);
        std::cout << checks << " Score MotionCheck checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
