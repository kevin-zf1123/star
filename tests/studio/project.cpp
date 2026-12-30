#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include "retas/vector_geometry.hpp"
#include "support.hpp"
#include "thumbnail.hpp"
#include "retas/studio/render.hpp"
#include "retas/studio/color.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/batch_image_codec.hpp"
#include "../../src/io/cel/render_input.hpp"
#include "../../src/studio/process/memory.hpp"
#include "retas/studio/motion.hpp"
#include "retas/cel_folder.hpp"
#include "retas/layer_plane.hpp"
#include "retas/operations.hpp"
#include <iostream>
using namespace retas;
using namespace retas::studio;

namespace {
auto lines(const Document& d) {
    return vector_line_plane_references(*d.data.active_plane());
}
auto draw(Project& project, double y) {
    StylosPenSettings pen;
    pen.sampling = false;
    pen.width_px = 3;
    const std::array<VectorBrushStrokeSample, 5> samples{
        {{{4, y}, 1}, {{4, y}, 1}, {{12, y}, 1}, {{20, y}, 1}, {{24, y}, 1}}};
    auto key = project.key(project.active_id());
    require(project.stroke(key, pen, 0xffff000000000000ull, samples), "pen did not publish");
    return key;
}
auto rendered(RenderService& worker, Project& project, DrawingId id, Rect region) {
    RenderKey key{project.key(id), region};
    const auto& doc = *project.drawing(id).document;
    worker.submit(key, doc, true);
    auto result = worker.wait();
    if (!result.error.empty())
        throw std::runtime_error(result.error);
    require(result.key == key && project.current(result.key.drawing), "result identity");
    const auto reference = PreviewScene(doc.data).render_layers(region);
    require(reference.pixels() == result.pixels, "serial and worker preview differ");
    return result.pixels;
}
void closing_during_render(const fs::path& worker) {
    struct PausedCache : RenderCache {
        std::promise<void> entered, resume;
        DrawingId blocked{};
        bool read(Result& result) override {
            if (result.key.drawing.id == blocked) {
                entered.set_value();
                resume.get_future().wait();
            }
            result.pixels.resize(64);
            return true;
        }
        void retain(Result&) override {}
    };
    auto first = Project::create(8, 8, 144, 2);
    auto other = Project::create(8, 8, 144, 1);
    auto cache = std::make_shared<PausedCache>();
    RenderService renderer(worker, 1);
    cache->blocked = first.active_id();
    renderer.cache(cache);
    auto request = [&](const Project& p, const Drawing& d) {
        renderer.submit({p.key(d.id), {0, 0, 8, 8}}, *d.document, false);
    };
    request(first, first.active());
    cache->entered.get_future().get();
    request(first, first.drawings().back());
    request(other, other.active());
    renderer.discard_pending(first);
    cache->resume.set_value();
    auto result = renderer.wait();
    require(result.key.drawing.id == other.active_id() && result.error.empty() && !renderer.poll(),
            "closing a project delivered its running or queued render, or lost the other project's job");
}
void release_renderer(const fs::path& worker) {
    auto before = process_memory().worker_count;
    auto first = Project::create(32, 32, 144, 1);
    auto other = Project::create(32, 32, 144, 1);
    RenderService renderer(worker, 1);
    rendered(renderer, first, first.active_id(), {0, 0, 32, 32});
    if (process_memory().worker_count == before)
        return;  // In-process rendering has no child to reclaim.
    renderer.discard_pending(first);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (process_memory().worker_count > before && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    require(process_memory().worker_count == before, "closed cut retained the idle rendering process");
    rendered(renderer, other, other.active_id(), {0, 0, 32, 32});
}
void drawing_sheet_dpi() {
    auto doc = make_document(79, 55, 32, 150.);
    doc.dga = true;
    auto& image = *doc.active_plane()->raster;
    image.set_pixel(37, 12, Pixel::rgba8(149, 25, 60));
    auto encoded = encode_cel(doc);
    // Edit only the recorded backing DPI of the drawing plane.
    Reader in(encoded);
    (void)in.u32();
    (void)in.u16();
    (void)in.section();
    (void)in.section();
    auto layers = in.section();
    (void)layers.i32();
    (void)layers.i32();
    (void)layers.u32();
    auto layer = layers.section();
    (void)layer.section();
    (void)layer.section();
    auto planes = layer.section();
    (void)planes.i32();
    (void)planes.i32();
    (void)planes.u32();
    auto plane = planes.section();
    (void)plane.section();
    auto h = plane.section().section().section();
    (void)h.u16();
    auto dimensions = h.offset();
    (void)h.u32();
    (void)h.u32();
    (void)h.u32();
    const auto dpi = h.offset();
    require(h.f64() == 150., "source DPI");
    Writer field;
    field.f64(144.);
    std::copy(field.data.begin(), field.data.end(), encoded.begin() + dpi);
    auto result = decode_cel(encoded);
    require(result.active_plane()->raster->same_pixels(image) && result.active_plane()->raster->resolution == 150.,
            "imported DGA scanned paper scale or pixels changed");
    require(encode_cel(result, SavePolicy::ExactRaw, true) == encoded, "unchanged DGA lost original bytes");
    auto copy = decode_cel(encode_cel(result));
    require(copy.active_plane()->raster->same_pixels(image) && copy.active_plane()->common.resolution == 150.,
            "DGA did not reopen after canonical save");
    auto invalid = encoded;
    invalid.at(dimensions + 3) = 80;
    refused([&] { decode_cel(invalid); }, "different backing width accepted");
    Temporary tmp;
    auto folder = tmp.path / "Inbetween" / "ts";
    fs::create_directories(folder);
    for (auto name : {"ct.dga", "ts10.dga", "ts2.dga"})
        write_file_atomic(folder / name, encoded);
    auto project = Project::open(tmp.path);
    auto pages = project.sheet_images();
    require(pages.size() == 3 && pages[0].file.filename() == "ts2.dga" && pages[1].file.filename() == "ts10.dga" &&
                pages.back().slip,
            "DGA timing images or cut slip not discovered");
}
void repeated_light_placements() {
    const auto local = ReferenceScope::Drawing, shared = ReferenceScope::Shared;
    auto p = Project::create(72, 62, 144, 3, false);
    const auto owner = p.active_id(), source = p.drawings()[1].id, next = p.drawings()[2].id;
    auto r = p.reference(std::array{source, source}, local);
    require(r.size() == 2 && r[0].registration && r[1].registration && r[0].key() != r[1].key(),
            "same cel did not get two independent placements");
    r[0].pose.x = 10;
    r[0].multiply = true;
    r[1].pose.x = 25;
    r[1].multiply = false;
    require(p.configure_references(r) && p.set_reference_opacity(r[1].key(), 18, local), "edit duplicate placements");
    require(p.set_reference_visible(r[0].key(), false, local) && p.references().size() == 1 &&
                p.references()[0].opacity == 18 && !*p.references()[0].multiply, "eye affected the other copy");
    p.set_reference_visible(r[0].key(), true, local);
    require(p.move_reference(r[1].key(), local, local, 0, true) && p.working_sheet().above == 1 &&
                p.light_rows(local)[0].key() == r[1].key(), "second placement cannot be moved above the current page");
    p.light_display().show_all = true;
    p.activate(source);
    auto back = p.paging_references(owner, 40, r[1].registration);
    require(p.paging_transform(owner, r[1].registration).map({2, 4}).x == 27 &&
                p.paging_transform(owner, r[0].registration).map({2, 4}).x == 12 &&
                back.size() == 2 && back[0].key() == r[0].key() && back[0].matrix().map({0, 0}).x == -15,
            "paging used the pose of another placement");
    p.activate(owner);
    require(p.move_reference(r[1].key(), local, shared, 0) && !p.working_sheet().above &&
                p.references().size() == 2 && p.references(local).front().pose.x == 10, "move across scopes");
    auto other = p.reference(std::array{next}, shared).front();
    require(p.replace_reference(other.key(), source, shared), "replacement with an already registered source");
    p.unreference(r[1].key(), shared);
    require(p.references().size() == 2 && p.references(shared).front().registration == other.registration &&
                !p.set_reference_opacity(r[1].key(), 67, shared), "stale reference addressed a sibling");
    require(p.clear_all_references() && p.restore_cleared_references() && p.references().size() == 2,
            "restore lost a repeated light placement");
}
void cut_paper_size(const fs::path& worker) {
    auto project = Project::create(64, 48, 144, 4, false);
    const auto wide = project.drawings()[2].id;
    const auto high = project.drawings()[3].id;
    auto& page = project.drawing(wide).document->data;
    page = make_document(82, 36, 32, 144);
    page.active_plane()->raster->set_pixel(9, 0, Pixel::rgba8(255, 0, 0));
    page.active_plane()->raster->set_pixel(8, 0, Pixel::rgba8(0, 0, 255));
    project.drawing(high).document->data = make_document(43, 75, 32, 144);
    project.activate(high);
    const std::array tracks{MotionTrack{ScoreBank::Derived, 0}};
    auto plan = MotionPlan::capture(project, tracks, 2, 2, true, MotionSource::Display);
    const auto& result = plan.result;
    require(result.paper && result.width == 64 && result.height == 48 && result.paper->gate == Rect{0, 0, 64, 48},
            "different-sized cels enlarged the card to a synthetic width and height");
    const auto sample = result.unique.front().samples.front();
    const auto origin = sample.placement().map({9, 0});
    require(origin.x == 0 && origin.y == 6, "oversized drawing lost its center registration");
    std::atomic_size_t ready{};
    const auto movie = std::move(plan).render(worker, 1, {64, 48, true}, {}, ready);
    const auto& picture = movie.images.at(movie.frames.front());
    require(picture.width == 64 && picture.height == 48 && picture.rgba[6 * 64 * 4] == 255 &&
                !picture.rgba[6 * 64 * 4 + 2],
            "motion preview did not crop at the fixed card edge");
    project.activate(wide);
    require(ExposurePaper::workspace(project, project.stage()) == movie.paper, "selecting a cel changed the card");
    AnimationPaper sheet;
    sheet.width = sheet.drawing_width = 40;
    sheet.height = sheet.drawing_height = 30;
    project.animation_paper(sheet);
    require(ExposurePaper::resolve(project, project.stage()).gate == Rect{0, 0, 40, 30},
            "declared paper lost priority over drawing sizes");
}
void mixed_size_alignment(const fs::path& worker) {
    auto project = Project::create(64, 48, 144, 2, false);
    const auto small = project.drawings().back().id;
    auto& second = project.drawing(small).document->data;
    second = make_document(45, 31, 32, 144);
    second.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
    second.active_plane()->pixels_changed = true;
    const auto generation = project.sheet()->state_generation();
    const std::array input{MotionTrack{ScoreBank::Derived, 0}};
    for (unsigned i = 0; i < 9; ++i) {
        PaperAlignment prefs;
        prefs.light = prefs.track = PaperAnchor(i);
        project.set_paper_alignment(prefs);
        const auto x = int(i % 3) * 19 / 2, y = int(i / 3) * 17 / 2;
        project.reference(std::array{small});
        auto ref = project.reference_info(small);
        require(ref && ref->pose == ReferencePose{1, 0, double(x), double(y)}, "new table registration misaligned");
        ref->pose.x = 5.5;
        ref->flip_x = true;
        project.configure_reference(*ref);
        auto repeat = project.reference(std::array{small}).front();
        require(project.reference_info(small) == ref && repeat.key() != ref->key() && !repeat.flip_x &&
                    repeat.pose.x == x && repeat.pose.y == y, "new placement inherited another row's transform");
        project.unreference(repeat.key());
        require(project.reference_info(small) == ref, "removing the second placement changed the first");
        project.unreference(small);
        auto plan = MotionPlan::capture(project, input, 0, 1, true, MotionSource::Display);
        std::atomic_size_t ready{};
        auto movie = std::move(plan).render(worker, 1, {64, 48, true}, {}, ready);
        const auto& image = movie.images.at(movie.frames.at(1));
        const auto at = (y * 64 + x) * 4;
        require(ready == 2 && image.width == 64 && image.height == 48 && image.rgba[at] == 255 &&
                    image.rgba[at + 1] == 0 && image.rgba[at + 2] == 0,
                "playback did not preserve the registered pixel");
    }
    require(project.sheet()->state_generation() == generation, "changing alignment edited the sheet");
    // The active paper is narrower than one track and taller than another.
    // The same source pixel must land on the same row in a full or partial repaint.
    const PreviewPixel red{255, 0, 0, 255};
    std::array<PreviewPixel, 18> source{};
    source[1] = red;
    ReferenceView view{6, 3, source};
    view.track = ExposureStyle{ScoreBank::Primary};
    view.offset_x = -1;
    view.offset_y = 2;
    std::array<PreviewPixel, 24> all{};
    std::array<PreviewPixel, 6> tile{};
    layer_references(all, {0, 0, 4, 6}, std::span(&view, 1));
    layer_references(tile, {0, 1, 2, 3}, std::span(&view, 1));
    require(all[8] == red && tile[2] == red && std::ranges::count(all, red) == 1 && std::ranges::count(tile, red) == 1,
            "live patch misaligned a clipped track");
}
void motion_planes(const fs::path& worker) {
    CutSpec spec;
    spec.frames = 4;
    spec.hold = spec.drawings = 1;
    spec.width = spec.height = 64;
    auto p = Project::create_cut(spec);
    auto& doc = *p.active().document;
    auto& data = doc.data;
    auto normal = make_layer(data.base, {});
    normal.planes.front().raster->set_pixel(12, 9, Pixel::rgba8(0, 0, 255));
    auto shadow = make_layer(data.base, {});
    shadow.family = 0x10040000;
    shadow.planes = {make_plane(shadow, 0x12400001), make_plane(shadow, 0x11410001)};
    for (auto& plane : shadow.planes)
        plane.common.opacity_mode = 5;
    shadow.planes[0].raster->set_pixel(10, 9, Pixel::rgba8(255, 0, 0));
    shadow.planes[1].raster->set_pixel(11, 9, Pixel::rgba8(0, 255, 0));
    auto correction = make_layer(data.base, {});
    correction.family = 0x14002000;
    correction.common.depth = 1;
    correction.planes = {make_plane(correction, 0x11210001)};
    auto& bits = *correction.planes.front().raster;
    auto& tile = bits.tiles[{0, 0}];
    tile = std::make_shared<Bytes>(bits.tile_bytes(), 0);
    for (int y = 9 * 8; y < 10 * 8; ++y)
        (*tile)[y * 32 + 13] = 255;
    data.layers = {shadow, normal, correction};
    data.current_layer = 0;
    auto render = [&](bool show) {
        auto plan = MotionPlan::capture(p, std::array{MotionTrack{ScoreBank::Derived, 0}}, 0, 0);
        std::atomic_size_t ready{};
        plan.accelerate = false;
        auto clip = std::move(plan).render(worker, 2, {64, 64, true, false, false, show}, {}, ready);
        return clip.images.at(0).rgba;
    };
    auto pixel = [](const Bytes& rgba, int x) {
        auto q = rgba.data() + 4 * (64 * 9 + x);
        return Pixel::rgba8(q[0], q[1], q[2], q[3]);
    };
    const auto off = render(false), on = render(true);
    const auto paper = Pixel::rgba8(255, 255, 255);
    require(pixel(off, 10) == paper && pixel(off, 11) == paper && pixel(on, 10) == Pixel::rgba8(255, 0, 0) &&
                pixel(on, 11) == Pixel::rgba8(0, 255, 0),
            "motion shadow fill and boundary did not follow the switch");
    require(pixel(off, 12) == Pixel::rgba8(0, 0, 255) && pixel(off, 12) == pixel(on, 12) &&
                pixel(off, 13) == Pixel::rgba8(0, 0, 0) && pixel(off, 13) == pixel(on, 13),
            "ordinary raster or 8x correction misclassified as back-paint");
    data.layers[0].common.opacity = 50;
    data.layers[0].planes[1].common.flags[1] = 0;
    auto half = render(true);
    require(pixel(half, 10).g > 0 && pixel(half, 10).g < 65535 && pixel(half, 11) == paper,
            "motion replaced the saved opacity or a hidden boundary");
    data.layers[0].common.flags[1] = 0;
    require(render(true) == off, "motion forced a hidden back-paint layer into view");
}
void motion_plane_inks(const fs::path& worker) {
    CutSpec spec;
    spec.width = spec.height = 64;
    spec.frames = 4;
    spec.drawings = spec.hold = 1;
    spec.vector = true;
    auto project = Project::create_cut(spec);
    auto& data = project.active().document->data;
    auto current = std::size_t(data.current_layer);
    draw(project, 12);
    const auto main = std::size_t(data.layers[current].current_plane);
    auto& planes = data.layers[current].planes;
    auto trace = std::size_t(std::ranges::find(planes, 0x21220001u, &Plane::family) - planes.begin());
    require(trace < planes.size() && trace != main, "missing trace plane");
    project.select_plane(current, trace);
    draw(project, 28);
    auto& owner = data.layers[current];
    // The archived stroke and the plane that now owns it disagree on both lines.
    set_vector_layer_line_colors(owner, vector_line_plane_references(owner.planes[main]), pack_ink(0xff0000));
    set_vector_layer_line_colors(owner, vector_line_plane_references(owner.planes[trace]), pack_ink(0));
    owner.planes[main].common.color = pack_ink(0);
    owner.planes[trace].common.color = pack_ink(0x0000ff);
    const auto wire = owner.specific;
    const auto page = PreviewScene(data).render_layers({0, 0, 64, 64});
    auto plan = MotionPlan::capture(project, std::array{MotionTrack{ScoreBank::Derived, 0}}, 0, 0);
    plan.accelerate = false;
    std::atomic_size_t ready{};
    auto result = std::move(plan).render(worker, 2, {64, 64, true}, {}, ready);
    auto& rgba = result.images.at(0).rgba;
    Temporary tmp;
    auto file = tmp.path / "plane.png";
    project.export_png(project.active_id(), file).get();
    auto png = default_batch_image_codecs().find("png")->decode("png", read_file(file), {});
    for (int y : {12, 28}) {
        auto at = 4 * (64 * y + 12);
        auto blue = std::uint8_t(y == 12 ? 0 : 255);
        require(page.pixel(12, y) == PreviewPixel{0, 0, blue, 255}, "wrong canvas reference ink");
        require(!rgba[at] && !rgba[at + 1] && rgba[at + 2] == blue && rgba[at + 3] == 255,
                "motion used a stroke's old ink instead of its current plane");
        require(png.data.active_plane()->raster->pixel(12, y) == Pixel::rgba8(0, 0, blue),
                "drawing export used a stroke's old ink");
    }
    require(owner.specific == wire, "render changed archived line colors");
    auto save = tmp.path / "preview.dga";
    project.save(project.active_id(), save);
    auto reopened = decode_cel(read_file(save));
    require(reopened.layers[current].specific == wire, "embedding a preview recolored the saved line records");
    auto match = match_dga_preview(reopened);
    require(match && match->drawing_plane_inks, "embedded preview did not use the drawing plane inks");
    auto thumbnail = film_thumbnail(reopened);
    bool has_blue = false;
    for (std::size_t i = 0; i < thumbnail.rgba.size(); i += 4) {
        auto* pixel = thumbnail.rgba.data() + i;
        require(pixel[0] <= pixel[2], "embedded preview contains stale red strokes");
        has_blue |= pixel[2] > pixel[0] + 32;
    }
    require(has_blue, "embedded thumbnail lost the blue trace");

    // Mixed drawing owners retain vector inks and their 8x detail plane.
    auto& mixed = project.active().document->data.layers[current];
    auto detail = make_plane(mixed, 0x11240001, ascii("Detail"), pack_ink(0x00ff00));
    auto& bits = *detail.raster;
    auto& block = bits.tiles[{0, 1}];
    block = std::make_shared<Bytes>(bits.tile_bytes(), 0);
    for (int y = 0; y < 8; ++y)
        (*block)[y * 32 + 5] = 255;
    mixed.planes.push_back(std::move(detail));
    auto mixed_plan = MotionPlan::capture(project, std::array{MotionTrack{ScoreBank::Derived, 0}}, 0, 0);
    mixed_plan.accelerate = false;
    auto clip = std::move(mixed_plan).render(worker, 2, {64, 64, true}, {}, ready);
    auto& output = clip.images.at(0).rgba;
    require(output.at(4 * (64 * 28 + 12)) == 0 && output.at(4 * (64 * 28 + 12) + 2) == 255 &&
                output.at(4 * (64 * 32 + 5)) == 0 && output.at(4 * (64 * 32 + 5) + 1) == 255,
            "mixed drawing lost vector or bitmap line ink during playback");
}
void recurring_motion_sources(const fs::path& worker) {
    struct EvictingCache final : RenderCache {
        std::map<DrawingId, unsigned> requests;
        bool read(Result& image) override {
            ++requests[image.key.drawing.id];
            return false;
        }
        void retain(Result&) override {}
    };
    CutSpec spec;
    spec.frames = 6;
    spec.drawings = 3;
    spec.hold = 1;
    spec.width = spec.height = 64;
    auto p = Project::create_cut(spec);
    std::array<DrawingId, 3> inputs;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        inputs[i] = p.resolve(ScoreBank::Derived, 0, i).value();
        p.activate(inputs[i]);
        draw(p, 10. + 11 * i);
    }
    const auto [a, b, c] = inputs;
    auto plan = [&] {
        auto job = MotionPlan::capture(p, std::array{MotionTrack{ScoreBank::Derived, 0}}, 0, 2);
        job.result.unique = {{{a, b}}, {{b}}, {{a, c}}, {{b, c}}, {{a}}};
        job.result.frames = {0, 1, 2, 3, 4};
        return job;
    };
    std::atomic_size_t ready = 0;
    auto full = plan().render(worker, 1, {64, 64, true}, {}, ready);
    auto cache = std::make_shared<EvictingCache>();
    ready = 0;
    auto replay = plan().render(worker, 1, {64, 64, true}, {}, ready, cache);
    require(ready == 5 && full.images.size() == replay.images.size(), "missing motion mixtures");
    for (std::size_t i = 0; i < replay.images.size(); ++i)
        require(full.images[i].rgba == replay.images[i].rgba, "a returning drawing lost its image after eviction");
    require(cache->requests.at(a) == 3 && cache->requests.at(b) == 2 && cache->requests.at(c) == 1,
            "overlay runs held idle decoded images or reread adjacent cels");
}
void pipeline(const fs::path& worker_path) {
    Temporary temp;
    auto p = Project::create(64, 64, 144, 3);
    auto a = p.active_id();
    auto b = p.drawings()[1].id;
    auto& first = *p.active().document;
    auto& second = *p.drawing(b).document;
    const auto initial = lines(first);
    auto old = draw(p, 7);
    require(lines(first).size() == initial.size() + 1 && first.can_undo() && !second.can_undo(), "per-drawing undo");
    refused([&] { p.stroke(old, {}, 0, {}); }, "stale stroke target admitted");
    RenderService renderer(worker_path, 3);
    auto before = rendered(renderer, p, a, {0, 0, 64, 64});
    require(std::ranges::any_of(before, [](auto pixel) { return pixel.a != 0 && pixel.r != 255; }), "blank pen result");
    rendered(renderer, p, a, {5, 3, 31, 15});
    test::check_thumbnail(renderer, p.active(), {5, 3, 31, 15}, 9, 9, 9, 4);
    test::check_thumbnail(renderer, p.active(), {6, 0, 1, 63}, 5, 3, 1, 3);
    test::check_thumbnail(renderer, p.active(), {3, 4, 7, 9}, 16, 16, 7, 9);
    refused([&] { renderer.submit({p.key(a), {0, 0, 8, 8}, false, true, ThumbnailRequest{0, 1, true}}, first, false); },
            "invalid thumbnail request");
    draw(p, 18);
    renderer.submit({p.key(a), {0, 0, 64, 64}}, first, true);
    p.step(1);
    draw(p, 38);
    require(p.active_id() == b && first.modified() && second.can_undo(), "switch preserved both drawings");
    p.step(-1);
    first.undo();
    auto late = renderer.wait();
    require(late.error.empty() && !p.current(late.key.drawing), "late result cannot replace undo");
    require(rendered(renderer, p, a, {0, 0, 64, 64}) == before && second.can_undo(), "undo after switch");
    const auto after_undo = lines(first);
    p.save(a, temp.path / "A1.dga");
    p.save(b, temp.path / "A2.dga");
    require(!first.modified() && !second.modified() && first.can_redo(), "save preserves undo and redo");
    auto saved_preview = decode_cel(read_file(temp.path / "A1.dga"));
    auto hint = film_thumbnail(saved_preview);
    require(hint.width == 96 && hint.height == 96 && !hint.rgba.empty(), "read embedded square film thumbnail");
    saved_preview.preview.resize(6);
    require(film_thumbnail(saved_preview).rgba.empty(), "invalid film thumbnail should not block source rendering");
    auto reopened = Project::open(temp.path);
    require(reopened.drawings().size() == 2 && lines(*reopened.active().document) == after_undo,
            "DGA line IDs after reopening");
    require(rendered(renderer, reopened, reopened.active_id(), {0, 0, 64, 64}) == before, "DGA pixels after reopening");
    require(rendered(renderer, reopened, reopened.drawings()[1].id, {0, 0, 64, 64}) != before,
            "second drawing is distinct");
    auto* sheet = p.sheet();
    set_exposure(*sheet, ScoreBank::Derived, 0, 1, {}, p.encoding());
    require(p.seek(ScoreBank::Derived, 0, 1) && p.active_id() == a && sheet->can_undo(), "held frame resolves to A1");
    first.redo();
    require(sheet->can_undo() && lines(first).size() == initial.size() + 2, "sheet and cel histories isolated");
    sheet->undo();
    require(p.seek(ScoreBank::Derived, 0, 1) && p.active_id() == b, "sheet undo changes only exposure");
    auto file = temp.path / "A1.dga";
    const Bytes external = ascii("external edit");
    write_file_atomic(file, external);
    refused([&] { p.save(a, file); }, "external edit overwritten");
    require(read_file(file) == external, "conflict altered destination");
    auto cel = Project::create(32, 32, 144, 1, false);
    auto& target = *cel.active().document;
    target.transact(
        "Ink", [](DocumentData& data) { data.active_plane()->raster->set_pixel(4, 7, Pixel::rgba8(45, 23, 255, 83)); });
    rendered(renderer, cel, cel.active_id(), {0, 0, 32, 32});
    renderer.submit({cel.key(cel.active_id()), {0, 0, 33, 32}}, target, true);
    require(!renderer.wait().error.empty(), "bad region was accepted");
    rendered(renderer, cel, cel.active_id(), {2, 2, 7, 7});
    {
        auto one = std::make_unique<RenderService>(worker_path, 1);
        RenderService two(worker_path, 2);
        auto hidden = Project::create(17, 16, 144, 1, false);
        auto& data = hidden.active().document->data;
        data.layers[0].common.opacity_mode = 2;
        data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 0));
        const auto page = Rect{0, 0, 17, 16};
        const auto actual = rendered(*one, hidden, hidden.active_id(), page);
        require(actual.front().r == 255 && actual.front().g == 0, "opaque mode must keep RGB hidden by zero alpha");
        require(actual == rendered(two, hidden, hidden.active_id(), page), "independent renderers");
        one.reset();
        require(actual == rendered(two, hidden, hidden.active_id(), page), "renderer peers close independently");
    }
    {
        auto bg = Project::create(8, 8, 144, 1, false);
        auto& d = *bg.active().document;
        d.data.layers[0].family = 0x14002000;
        d.data.layers[0].common.flags[4] = 1;
        d.data.layers[0].common.color = 0xffffffff00000000ull;
        renderer.submit({bg.key(bg.active_id()), {0, 0, 8, 8}}, d, true);
        auto output = renderer.wait();
        require(output.error.empty() && output.background.has_value(), "renderer exports the native background");
        std::vector<std::uint8_t> rgba(output.pixels.size() * 4);
        display_rgba(output.pixels, rgba, output.background);
        require(rgba[0] == 0 && rgba[1] == 0 && rgba[2] == 255 && rgba[3] == 255, "opaque blue background preserved");
        test::check_thumbnail(renderer, bg.active(), {0, 0, 8, 8}, 3, 4, 3, 3);
    }
    RenderService missing(temp.path / "no-worker");
    missing.submit({p.key(a), {0, 0, 64, 64}}, first, true);
    require(!missing.wait().error.empty() && first.can_undo(), "renderer failure must not damage history");
}
void alignment() {
    using P = ContinuousViewPoint;
    std::array<P, 4> points{{{2, 3}, {5, 7}, {14, 11}, {17, 15}}};
    auto current = inbetween_poses({0, 4, 10, 16}, {0, 1, 6, 10}, .5);
    require(current[0].a == 2 && current[1].a == .5 && current[0].b == 0 && current[0].x == 2 && current[1].x == -1 &&
                std::abs(current[0].y + 4. / 3) < 1e-12,
            "current light table registration evaluated in end-reference coordinates");
    auto pose = align_references(points, .5);
    require(pose[0] == ReferencePose{1, 0, 6, 4} && pose[1] == ReferencePose{1, 0, -6, -4}, "halfway translation");
    points = {{{0, 0}, {10, 0}, {0, 0}, {0, 20}}};
    pose = align_references(points, .5);
    auto a = pose[0].map(points[1]), b = pose[1].map(points[3]);
    require(std::lround(a.x * 16) == 160 && std::lround(a.y * 16) == 160 && std::lround(b.x * 16) == 160 &&
                std::lround(b.y * 16) == 160,
            "half-angle, geometric mean scale");
    require(align_references(points, 0)[0] == ReferencePose{} && align_references(points, 1)[1] == ReferencePose{},
            "reference endpoints");
    refused([&] { (void)align_references({}, .5); }, "degenerate landmarks");
    std::vector<PreviewPixel> image(8 * 4);
    image[11] = {0, 0, 255, 255};
    std::vector<PreviewPixel> translated(8 * 5), transformed(8 * 5);
    ReferenceView ref{8, 4, image, {}, {}, 2, 1};
    layer_references(translated, {0, 0, 8, 5}, std::span(&ref, 1));
    ref.offset_x = ref.offset_y = 0;
    ref.pose = {1, 0, 2, 1};
    layer_references(transformed, {0, 0, 8, 5}, std::span(&ref, 1));
    require(translated == transformed && transformed[21].a > 0, "integer placement agrees with the fast path");
    std::vector<PreviewPixel> patch(4);
    layer_references(patch, {5, 2, 2, 2}, std::span(&ref, 1));
    ref.flip_x = ref.flip_y = true;
    for (bool high : {false, true}) {
        ref.high_quality = high;
        std::vector<PreviewPixel> result(8 * 5);
        layer_references(result, {0, 0, 8, 5}, std::span(&ref, 1));
        require(result[30].a == 255 && result[21].a == 0, "mirrored translated pixel");
    }
    ref.pose = {};
    std::vector<PreviewPixel> flipped(8 * 5);
    layer_references(flipped, {0, 0, 8, 5}, std::span(&ref, 1));
    require(flipped[20].a == 255 && flipped[11].a == 0, "untransformed mirror path");
    require(patch[0] == transformed[21] && patch[1] == transformed[22], "transformed partial redraw");
}
void reference_cut(const fs::path& worker_path, const fs::path& folder) {
    Temporary output;
    auto p = Project::open(folder);
    const auto found = std::ranges::find(p.drawings(), std::string("A0005.dga"), &Drawing::name);
    require(found != p.drawings().end(), "Select the CELSYS lesson 4 cut");
    p.activate(found->id);
    auto& doc = *found->document;
    const auto li = std::ranges::find(doc.data.layers, 0x22100000u, &Layer::family);
    require(li != doc.data.layers.end(), "drawing layer in A0005");
    doc.data.current_layer = int(li - doc.data.layers.begin());
    const auto count = lines(doc).size();
    const Rect page{0, 0, doc.data.base.width(), doc.data.base.height()};
    RenderService renderer(worker_path, 3);
    const auto base = rendered(renderer, p, found->id, page);
    draw(p, 13);
    const auto ids = lines(doc);
    require(ids.size() == count + 1, "A0005 new persistent line");
    const auto first = rendered(renderer, p, found->id, page);
    require(first != base, "A0005 visible ink");
    draw(p, 32);
    p.step(1);
    p.step(-1);
    require(p.active_id() == found->id, "same drawing on return");
    doc.undo();
    require(lines(doc) == ids && rendered(renderer, p, found->id, page) == first, "A0005 pixel and identity undo");
    const auto file = output.path / "A0005.dga";
    p.save(found->id, file);
    auto q = Project::open(file);
    require(lines(*q.active().document) == ids && rendered(renderer, q, q.active_id(), page) == first,
            "A0005 save and reopen");
    std::cout << p.drawings().size() << " resident drawings, " << count << " -> " << ids.size() << " lines, "
              << page.width << "x" << page.height << " unchanged after reopen\n";
}
void loose_sequence() {
    Temporary temp;
    auto one = Project::create(32, 32, 144, 1);
    auto data = encode_cel(one.active().document->data);
    for (auto name : {"A1.dga", "A10.dga", "A2.dga"})
        write_file_atomic(temp.path / name, data);
    auto ordered = Project::open(temp.path);
    require(ordered.drawings()[0].number == "1" && ordered.drawings()[1].number == "2" &&
                ordered.drawings()[2].number == "10",
            "loose drawings follow numeric order");
    CelFolderIndex catalog;
    catalog.entries = {{"A10.dga", "1", 7}, {"A1.dga", "3", 2}};
    write_file_atomic(temp.path / "cfinfo.cf6", save_native_cel_folder_index(catalog));
    auto indexed = Project::open(temp.path);
    require(indexed.drawings()[0].number == "3" && indexed.drawings()[1].number == "1" &&
                indexed.drawings()[2].number == "2",
            "respect CF06 positions and discover new bank entries once");
}
void mappings() {
    auto p = Project::create(48, 48, 144, 5);
    auto& sheet = *p.sheet();
    auto bank = ScoreBank::Derived;
    const auto enc = p.encoding();
    set_exposure(sheet, bank, 0, 1, {Mark::Drawing, "51"}, enc);
    set_exposure(sheet, bank, 0, 2, {}, enc);
    set_exposure(sheet, bank, 0, 3, {Mark::Drawing, "51"}, enc);
    require(sheet.insert_layer(-1, ascii("A")), "insert a second native track named A");
    set_exposure(sheet, bank, 1, 1, {Mark::Drawing, "51"}, enc);
    const auto original = sheet.data();
    require(!p.seek(bank, 0, 2) && p.blank() && p.candidates(bank, 0, 2).size() == 5,
            "unmapped candidates across holds");
    auto id = p.drawings()[4].id;
    p.map_exposure(bank, 0, 2, id);
    require(p.resolve(bank, 0, 1) == id && p.resolve(bank, 0, 3) == id && p.resolve(ScoreBank::Primary, 0, 3) != id,
            "manual mapping must apply to one bank and all uses");
    require(!p.resolve(bank, 1, 1) && !p.manual_mapping(bank, 1, 1), "same track name must not share a mapping");
    require(p.seek(bank, 0, 0) && p.adjacent_exposure(bank, 0, 0, 1) == id,
            "adjacent preview follows the mapping, not file order");
    p.clear_mapping(bank, 0, 1);
    require(!p.resolve(bank, 0, 1) && !p.resolve(bank, 0, 3) && sheet.data() == original,
            "manual mapping leaves native exposure data intact");
    set_exposure(sheet, bank, 0, 1, {Mark::Blank, {}}, enc);
    require(p.candidates(bank, 0, 1).empty(), "blank should have no candidates");
    refused([&] { p.map_exposure(bank, 0, 1, id); }, "mapped a blank exposure");
    refused([&] { p.map_exposure(bank, 0, 0, id); }, "overrode an existing registered drawing");
}
void preview_fidelity() {
    Temporary out;
    auto p = Project::create(200, 120, 144, 1);
    draw(p, 20);
    const auto id = p.active_id();
    auto& d = *p.active().document;
    auto& layer = d.data.layers.at(d.data.current_layer);
    auto graph = decode_vector_line_archive(layer);
    require(!graph.lines.empty(), "preview needs a visible stroke");
    for (auto& l : graph.lines)
        l.value.half_width_bits = std::bit_cast<std::uint32_t>(2.f);
    layer.specific = encode_vector_line_archive(graph);
    const auto source = out.path / "original.dga";
    auto encoded = encode_cel(d.data, SavePolicy::LegacyCanonical, false, 6, NativePreviewOptions{true, true});
    write_file_atomic(source, encoded);
    auto q = Project::open(source);
    const auto match = match_dga_preview(q.active().document->data);
    require(match && match->minimum_line_width && match->v5_compatible, "source needs native minimum-width option");
    draw(q, 65);
    auto copy = out.path / "copy.dga";
    q.save(q.active_id(), copy);
    const auto detected = q.active().saved_preview;
    require(detected && detected->minimum_line_width && detected->v5_compatible,
            "save should match the unedited source");
    auto reopened = decode_cel(read_file(copy));
    const auto saved = match_dga_preview(reopened);
    require(saved && saved->minimum_line_width && saved->v5_compatible,
            "edited file must contain regenerated previews");
    auto manual = out.path / "manual.dga";
    require(q.finish_save(q.save_async(q.active_id(), manual, false).get()), "explicit preview setting");
    auto override = match_dga_preview(decode_cel(read_file(manual)));
    require(override && !override->minimum_line_width && override->v5_compatible,
            "manual override keeps the full-page tag");
    require(read_file(source) == encoded && p.active_id() == id, "source must stay unchanged");
}
void asynchronous_save() {
    Temporary output;
    const auto file = output.path / "older.dga";
    auto p = Project::create(64, 64, 144, 2);
    auto id = p.active_id();
    draw(p, 9);
    const auto original = lines(*p.active().document);
    auto pending = p.save_async(id, file);
    draw(p, 25);
    p.step(1);
    auto newer = p.key(id);
    require(!p.finish_save(pending.get()), "old save marked the current artwork clean");
    require(p.current(newer), "earlier save invalidated current preview");
    auto& doc = *p.drawing(id).document;
    require(doc.modified() && lines(doc).size() == 2 && doc.can_undo(), "edited document lost a newer line");
    require(lines(*Project::open(file).active().document) == original, "older file snapshot not isolated");
    p.save(id, file);
    require(p.current(newer), "save invalidated current picture and stroke buffers");
    require(!doc.modified() && lines(*Project::open(file).active().document) == lines(doc), "latest save");
    p.step(-1);
    doc.undo();
    require(doc.modified() && lines(doc) == original, "save did not preserve undo stack");
    auto sheet = output.path / "work.sxf";
    p.save_sheet(sheet);
    write_file_atomic(sheet, ascii("foreign"));
    refused([&] { p.save_sheet(sheet); }, "concurrent score overwrite");
    require(read_file(sheet) == ascii("foreign"), "foreign score replaced");
}
void project_tile_transfer(const fs::path& worker) {
    Temporary dir;
    const auto file = dir.path / "cold.cel";
    auto source = make_document(516, 267, 32);
    auto& pixels = *source.active_plane()->raster;
    const auto off_page = Pixel::rgba8(109, 134, 188, 191);
    pixels.set_pixel(15, 18, Pixel::rgba8(10, 70, 156, 97));
    pixels.set_pixel(18, 19, Pixel::rgba8(11, 23, 45, 0));
    pixels.set_pixel(358, 10, Pixel::rgba8(77, 8, 11));
    pixels.set_pixel(512, 256, off_page);
    // Keep bytes outside the logical paper in a non-empty edge tile.
    auto& pad = *pixels.tiles.at({2, 1});
    pad.back() = 113;
    auto bytes = encode_cel(source);
    write_file_atomic(file, bytes);
    auto p = Project::open(file);
    auto& doc = p.active().document->data;
    auto& live = *doc.active_plane()->raster;
    auto cold = [](const Raster& r) {
        return std::ranges::all_of(r.tiles, [](const auto& t) {
            return !t.second.encoded().empty() && t.second.byte_size() == 256 * 256 * 4;
        });
    };
    require(live.tiles.size() == 3 && cold(live), "project reader expanded clean compressed pixels");
    auto transfer = [&] {
        auto worker_data = decode_render_input(encode_render_input(doc));
        return *worker_data.active_plane()->raster;
    };
    auto first = transfer();
    require(first.same_pixels(pixels) && *first.tiles.at({2, 1}) == pad && cold(live),
            "live transfer changed hidden bytes or pinned the source");
    RenderService renderer(worker, 2);
    const Rect region{0, 0, 516, 267};
    renderer.submit({p.key(p.active_id()), region}, *p.active().document, true);
    auto result = renderer.wait();
    require(result.error.empty() && result.pixels == PreviewScene(source).render_layers(region).pixels() && cold(live),
            "worker prefetch expanded the editing snapshot or changed pixels");
    auto pristine = live;
    const auto olive = Pixel::rgba8(147, 138, 8);
    live.set_pixel(16, 18, olive);
    require(cold(pristine) && live.tiles.at({0, 0}).encoded().empty() && !live.tiles.at({1, 0}).encoded().empty() &&
                live.tiles.at({2, 1}) == pristine.tiles.at({2, 1}),
            "editing a single tile unpacked clean neighbours or the undo snapshot");
    auto edited = transfer();
    require(edited.pixel(16, 18) == olive && edited.pixel(18, 19) == Pixel::rgba8(11, 23, 45, 0) &&
                edited.pixel(512, 256) == off_page && *edited.tiles.at({2, 1}) == pad,
            "mixed raw and compressed transfer lost live ink, alpha or padding");
    // Corruption must fail at open, before any pixel is requested.
    const auto stream = pristine.tiles.at({1, 0}).encoded();
    const auto match = std::find_end(bytes.begin(), bytes.end(), stream.begin(), stream.end());
    require(match != bytes.end() && !stream.empty(), "sample tile is not in the native stream");
    match[stream.size() - 1] ^= 1;
    auto damaged = dir.path / "damaged.cel";
    write_file_atomic(damaged, bytes);
    refused([&] { (void)Project::open(damaged); }, "invalid deflate data deferred until first read");
    std::promise<void> start;
    auto go = start.get_future().share();
    std::vector<std::future<std::shared_ptr<Bytes>>> readers;
    for (int i = 0; i < 8; ++i)
        readers.push_back(std::async(std::launch::async, [go, copy = pristine]() -> std::shared_ptr<Bytes> {
            go.wait();
            require(copy.pixel(358, 10) == Pixel::rgba8(77, 8, 11), "concurrent initial tile read failed");
            return copy.tiles.at({1, 0});
        }));
    start.set_value();
    auto exposed = readers.front().get();
    for (std::size_t i = 1; i < readers.size(); ++i)
        require(readers[i].get() == exposed, "concurrent readers did not share the published tile");
    const auto offset = (10 * 256 + 358 - 256) * 4;
    (*exposed)[offset] = 175;
    require(transfer().pixel(358, 10) == Pixel::rgba8(77, 8, 175),
            "stale compressed pixels won over a mutable pointer");
    // The external shared pointer also participates in copy-on-write.
    auto aliased = std::move(pristine.tiles.at({1, 0}));
    pristine.tiles.clear();
    Raster separate(516, 267);
    separate.tiles.emplace(TileCoord{1, 0}, std::move(aliased));
    live.tiles.erase({1, 0});
    p = Project{};
    separate.set_pixel(358, 10, olive);
    require((*exposed)[offset] == 175 && separate.pixel(358, 10) == olive,
            "the last map owner overwrote an external alias");
}
void retained_native_tiles() {
    Temporary work;
    auto source = make_document(513, 257, 32);
    source.active_plane()->raster->set_pixel(512, 256, Pixel::rgba8(89, 131, 3));
    source.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
    const auto path = work.path / "A1.cel";
    write_file_atomic(path, encode_cel(source));
    const auto before = byte_storage_usage();
    auto read = std::async(std::launch::async, [path] { return Project::open(path); });
    {
        auto project = read.get();
        auto& raster = *project.active().document->data.active_plane()->raster;
        // The reader is gone, then the document, then the last retained tile
        // on a third thread. A copy-on-write edit must leave that tile intact.
        Raster snapshot = raster;
        raster.set_pixel(512, 256, Pixel::rgba8(18, 40, 222));
        require(snapshot.pixel(512, 256) == Pixel::rgba8(89, 131, 3), "snapshot lost native backing");
        project = Project{};
        std::async(std::launch::async, [saved = std::move(snapshot)] {
            require(saved.pixel(0, 0) == Pixel::rgba8(1, 2, 3), "native tiles expired with the project");
        }).get();
    }
    const auto after = byte_storage_usage();
    require(before.resident == after.resident && before.backed == after.backed &&
                before.allocations == after.allocations,
            "last owner retained native drawing buffers");
}
void compressed_reference(const fs::path& worker) {
    Temporary work;
    const auto file = work.path / "A1.png";
    Raster expected(301, 173);
    expected.set_pixel(5, 5, Pixel::rgba8(255, 30, 90));
    expected.set_pixel(299, 110, Pixel::rgba8(40, 53, 26, 176));
    const auto bytes = encode_png(expected);
    auto codecs = default_batch_image_codecs();
    auto* png = codecs.find("png");
    if (!png || !png->decode)
        return;
    auto original = png->decode("png", bytes, {}).data;
    write_file_atomic(file, bytes);
    auto opened = Project::open(file);
    require(opened.editable() && !opened.sheet() && !opened.active().document->data.encoded_reference &&
                opened.active().document->path.empty() && opened.import_origin() == fs::canonical(file) &&
                opened.active().document->data.active_plane()->raster->pixel(299, 110) == expected.pixel(299, 110),
            "a directly opened PNG should be a detached editable drawing");
    auto p = Project::open(work.path);
    auto id = p.active_id();
    require(!p.editable() && p.active().source_image, "a cut-folder reference became writable");
    // Every client must still see the opened revision after the file changes.
    write_file_atomic(file, encode_png(Raster(44, 17)));
    RenderService renderer(worker, 2);
    constexpr Rect page{0, 0, 301, 173};
    auto pixels = rendered(renderer, p, id, page);
    require(pixels == PreviewScene(original).render_layers(page).pixels(), "compressed reference changed display");
    require(p.active().document->data.composite_pixel(299, 110) == original.composite_pixel(299, 110),
            "reference sampling");
    test::check_thumbnail(renderer, p.active(), page, 90, 90, 90, 51);
    std::atomic_size_t ready{};
    auto plan = MotionPlan::capture(p, std::array{MotionTrack{ScoreBank::Derived, 0}}, 0, 0);
    auto frames = std::move(plan).render(worker, 2, {301, 173, true}, {}, ready);
    require(ready == 1 && frames.images.size() == 1 && frames.images[0].rgba[4 * (5 * 301 + 5) + 1] == 30,
            "motion lost an encoded reference");
    auto export_file = work.path / "export.png";
    p.export_png(id, export_file).get();
    auto restored = png->decode("png", read_file(export_file), {}).data;
    require(restored.composite().same_pixels(original.composite()), "export lost compressed data");
}
void conversion() {
    std::vector<PreviewPixel> cache;
    for (unsigned a = 0; a <= 255; ++a)
        cache.push_back({std::uint8_t(a ^ 0x5a), std::uint8_t(255 - a), std::uint8_t(a), std::uint8_t(a)});
    cache.push_back({11, 12, 13, 0});
    std::vector<std::uint8_t> bytes(cache.size() * 4);
    display_rgba(cache, bytes);
    for (std::size_t n = 0; n < cache.size(); ++n) {
        auto p = preview_display(cache[n]);
        require(bytes[n * 4] == p.r >> 8 && bytes[n * 4 + 1] == p.g >> 8 && bytes[n * 4 + 2] == p.b >> 8 &&
                    bytes[n * 4 + 3] == 255,
                "SIMD pixel mismatch");
    }
}
void tracking() {
    Temporary temp;
    auto p = Project::create(64, 64, 144, 3);
    for (const auto& bank : {"Key Animation", "Inbetween"}) {
        auto dir = temp.path / bank / "A";
        fs::create_directories(dir);
        CelFolderIndex index;
        for (int n = 1; n <= 3; ++n) {
            std::string file = "different" + std::to_string(n + 100) + ".dga";
            write_file_atomic(dir / file, encode_cel(p.drawings()[n - 1].document->data));
            index.entries.push_back({file, std::to_string(n), n});
        }
        if (std::string_view(bank) == "Key Animation") {
            const auto copy = dir / "A1-duplicate.dga";
            write_file_atomic(copy, read_file(dir / "different101.dga"));
            index.entries.push_back({"A1-duplicate.dga", "1", 4});
        }
        write_file_atomic(dir / "cfinfo.cf6", save_native_cel_folder_index(index));
    }
    p.save_sheet(temp.path / "cut.sxf");
    auto q = Project::open(temp.path);
    auto k1 = q.resolve(ScoreBank::Primary, 0, 0).value(), k2 = q.resolve(ScoreBank::Primary, 0, 1).value(),
         k3 = q.resolve(ScoreBank::Primary, 0, 2).value();
    require(q.drawing(k1).name == "different101.dga", "first CF06 registration wins over lexical ordering");
    require(q.neighbor(k1, 1) == k2 && q.neighbor(k2, 1) == k3, "CF06 navigation order");
    require(q.exposure_report().missing.empty(), "all registered drawing IDs resolve");
    require(q.seek(ScoreBank::Derived, 0, 0) && q.active_id() != k1, "track resolves through CF06");
    q.follow_original(true);
    q.reference(std::array{k3, k2});
    auto r = q.references();
    require(r.size() == 3 && r[0].id == k3 && r[0].opacity == 50 && r[1].opacity == 30 && r[2].id == k1,
            "reference order and opacity");
    q.seek(ScoreBank::Derived, 0, 1);
    r = q.references();
    require(r.size() == 2 && r[1].id == k2, "tracking removes stale light and deduplicates a manual reference");
    q.seek(ScoreBank::Derived, 0, 0);
    require(q.references().size() == 3, "tracked original is visible");
    set_exposure(*q.sheet(), ScoreBank::Primary, 0, 0, {Mark::Blank, {}}, q.encoding());
    require(q.seek(ScoreBank::Derived, 0, 0) && q.references().size() == 2,
            "blank original must clear the previous tracked drawing");
    set_exposure(*q.sheet(), ScoreBank::Derived, 0, 1, {Mark::Blank, {}}, q.encoding());
    require(!q.seek(ScoreBank::Derived, 0, 1) && !q.editable(), "blank exposure has no editable drawing");
    refused([&] { draw(q, 8); }, "stroke modified previous drawing during a blank exposure");
    auto other = q.drawing(k1).document;
    q.activate(k1);
    q.select_plane(0, 0);
    const auto& current = other->data.layers[0];
    require(current.current_plane == 0 && current.planes.front().common.flags[2] &&
                std::ranges::count_if(current.planes, [](const auto& plane) { return plane.common.flags[2] != 0; }) ==
                    1,
            "plane activation synchronizes eraser target");
    require(!q.set_reference_opacity(k1, 43) && q.set_reference_opacity(k2, 43), "reference opacity update");
    auto changed = q.references();
    auto row = std::ranges::find(changed, k2, &Reference::id);
    require(row != changed.end() && row->opacity == 43, "display reference opacity");
    refused([&] { q.set_reference_opacity(k1, 101); }, "invalid reference opacity");
    q.follow_original(false);
    require(q.references().size() == 2, "manual references survive tracking");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        require(argc == 2 || argc == 3, "renderer required");
        if (argc == 3)
            reference_cut(argv[1], argv[2]);
        pipeline(fs::absolute(argv[1]));
        drawing_sheet_dpi();
        repeated_light_placements();
        mixed_size_alignment(fs::absolute(argv[1]));
        cut_paper_size(fs::absolute(argv[1]));
        motion_planes(fs::absolute(argv[1]));
        motion_plane_inks(fs::absolute(argv[1]));
        recurring_motion_sources(fs::absolute(argv[1]));
        closing_during_render(fs::absolute(argv[1]));
        release_renderer(fs::absolute(argv[1]));
        project_tile_transfer(fs::absolute(argv[1]));
        retained_native_tiles();
        compressed_reference(fs::absolute(argv[1]));
        preview_fidelity();
        alignment();
        conversion();
        tracking();
        asynchronous_save();
        loose_sequence();
        mappings();
        std::cout << "Pen, switch, undo, DGA reopen, parallel preview, generation, conflict, exposure and "
                     "reference checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
