#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/paper_setting.hpp"
#include "retas/layer_plane.hpp"
#include "retas/adjust_plane.hpp"
#include "retas/mn6_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include "../src/canvas/raster/native_storage.hpp"
#include "../src/document/paper_setting_internal.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <new>
namespace {
long fail_after = -1;
std::size_t allocations{}, forbidden{}, hook_size{};
bool counting{}, forbidden_attempted{};
void (*hook)(){};
retas::PaperSettingBackup* mutable_options{};
}  // namespace
[[gnu::noinline]] void* operator new(std::size_t n) {
    if (auto f = hook; f && (!hook_size || n == hook_size)) {
        hook = nullptr;
        f();
    }
    if (counting)
        ++allocations;
    if (forbidden && n == forbidden) {
        forbidden_attempted = true;
        throw std::bad_alloc();
    }
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
[[gnu::noinline]] void operator delete(void* p) noexcept {
    std::free(p);
}
[[gnu::noinline]] void* operator new[](std::size_t n) {
    return ::operator new(n);
}
[[gnu::noinline]] void operator delete[](void* p) noexcept {
    ::operator delete(p);
}
namespace {
using namespace retas;
namespace fs = std::filesystem;
int checks{};
Document* reentrant{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
DocumentData source(int depth = 32) {
    auto data = make_document(12, 10, depth);
    auto& b = data.base;
    b.frame_mode = 1;
    b.scale = 75;
    b.dialog_dpi = 96;
    b.lengths[2] = {6, 0, 144};
    b.lengths[3] = {5, 0, 144};
    b.lengths[4] = {4, 0, 144};
    b.lengths[5] = {2, 0, 144};
    for (int i = 0; i < 4; ++i)
        b.lengths[6 + i] = {double(i == 0 ? 1 : i == 2 ? 3 : 2), 0, 144};
    Layer frame;
    frame.family = 0x40001000;
    frame.common.width = 12;
    frame.common.height = 10;
    frame.common.resolution = 144;
    frame.common.x = 3;
    frame.common.y = -2;
    frame.common.flags[1] = 0;
    Plane p;
    p.family = 0x40001008;
    p.common.resolution = 144;
    p.specific = encode_frame_parameters({{999, 777}, 200, 90}, Bytes{0xab});
    frame.planes.push_back(p);
    data.layers.push_back(frame);
    data.layers[0].common.flags[2] = data.layers[0].planes[0].common.flags[2] = 1;
    return data;
}
PaperSettingRequest request() {
    return {1, 1, 9, 75, 1, false};
}
void history(Document& d) {
    d.transact("one", [](auto& v) { v.layers[0].common.field_14 = 17; });
    d.transact("two", [](auto& v) { v.layers[0].common.field_14 = 19; });
    d.undo();
}
struct State {
    Bytes bytes;
    RegionSelection selection;
    fs::path path;
    std::uint64_t generation;
    bool dirty, undo, redo, float_active, indication;
};
State state(const Document& d) {
    return {encode_cel(d.data),
            d.region_selection,
            d.path,
            d.state_generation(),
            d.modified(),
            d.can_undo(),
            d.can_redo(),
            d.has_floating_selection(),
            d.vector_indication_active};
}
bool same(const State& a, const State& b) {
    return a.bytes == b.bytes && a.selection == b.selection && a.path == b.path && a.generation == b.generation &&
           a.dirty == b.dirty && a.undo == b.undo && a.redo == b.redo && a.float_active == b.float_active &&
           a.indication == b.indication;
}
void settings() {
    auto d = source();
    const auto defaults = paper_setting_defaults(d);
    check(defaults.ratio_x == 2 && defaults.ratio_y == 3 && defaults.scale_percent == 75 &&
              defaults.canvas_anchor == 9 && defaults.frame_position == 1 && !defaults.backup,
          "defaults derive actual inner paper ratios and old percent");
    check(can_change_paper_setting(d), "hidden Frame enables query");
    d.layers.back().planes.clear();
    check(can_change_paper_setting(d), "query ignores child availability");
    d.layers.pop_back();
    check(!can_change_paper_setting(d), "missing Frame disables query");
    Document missing(d);
    const auto before = state(missing);
    check(!missing.change_paper_setting(request()).accepted && same(before, state(missing)),
          "forced missing Frame returns without state changes");
    for (int position = 1; position <= 5; ++position) {
        Document doc(source());
        history(doc);
        doc.set_region_selection(rectangle_selection({1, 1, 2, 2}));
        const auto source_bytes = doc.data.layers[1].planes[0].specific;
        auto p = paper_setting_defaults(doc.data);
        p.frame_position = position;
        p.backup = true;
        const auto r = doc.change_paper_setting(p);
        const std::array<std::array<int, 2>, 5> expected{{{3, 3}, {7, 3}, {7, 7}, {3, 7}, {5, 5}}};
        check(r.accepted && !r.canvas_changed && !r.resolution_applied && r.frame_position_applied &&
                  r.backup_path.empty(),
              "placement alone accepts and never attempts a requested backup");
        check(doc.data.base.lengths[2] == Length{double(expected[position - 1][0]), 0, 144} &&
                  doc.data.base.lengths[3] == Length{double(expected[position - 1][1]), 0, 144},
              "five literal placements ignore child scale angle and Frame root offset");
        check(doc.modified() && !doc.can_undo() && !doc.can_redo() && !doc.region_selection.active() &&
                  doc.data.layers[1].planes[0].specific == source_bytes,
              "placement-only success clears selection/history once and preserves raw Frame parameters");
    }
    auto data = source();
    data.layers[1].planes.clear();
    data.layers.push_back(source().layers[1]);
    Document no_origin(data);
    const auto old = data.base.lengths[2];
    const auto result = no_origin.change_paper_setting(paper_setting_defaults(data));
    check(result.accepted && !result.frame_position_applied && no_origin.modified() &&
              no_origin.data.base.lengths[2] == old,
          "missing first Frame Origin skips placement but still succeeds and never scans second Frame");
    data = source();
    data.base.frame_mode = 0;
    Document mode0(data);
    auto p = paper_setting_defaults(data);
    p.frame_position = 4;
    mode0.change_paper_setting(p);
    check(mode0.data.base.lengths[2] == Length{6, 0, 144} && mode0.data.base.lengths[3] == Length{5, 0, 144},
          "mode0 ignores requested placement and centers page");
    Document invalid(source());
    history(invalid);
    const auto saved = state(invalid);
    for (int i = 0; i < 8; ++i) {
        auto p = request();
        if (i == 0)
            p.ratio_x = .9;
        if (i == 1)
            p.ratio_y = 10.1;
        if (i == 2)
            p.scale_percent = 9;
        if (i == 3)
            p.scale_percent = 101;
        if (i == 4)
            p.canvas_anchor = 0;
        if (i == 5)
            p.frame_position = 6;
        if (i == 6)
            p.ratio_x = std::numeric_limits<double>::quiet_NaN();
        if (i == 7)
            p.scale_percent = std::numeric_limits<double>::infinity();
        rejects([&] { invalid.change_paper_setting(p); }, "invalid accepted parameter domain rejects");
        check(same(saved, state(invalid)), "invalid packet leaves state intact");
    }
    check(!invalid.change_paper_setting(request(), false).accepted && same(saved, state(invalid)),
          "declined Paper leaves history and content intact");
}
void canvas() {
    const std::array<std::array<int, 2>, 9> points{
        {{0, 0}, {2, 0}, {4, 0}, {4, 2}, {4, 4}, {2, 4}, {0, 4}, {0, 2}, {2, 2}}};
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (int anchor = 1; anchor <= 9; ++anchor) {
            auto data = source(depth);
            auto& raster = *data.layers[0].planes[0].raster;
            for (int y = 0; y < 10; ++y)
                for (int x = 0; x < 12; ++x) {
                    const auto i = unsigned(y * 12 + x);
                    const std::uint64_t raw = depth == 1    ? i % 2
                                              : depth == 2  ? (i % 2 ? 3 : 2)
                                              : depth == 8  ? 20 + i
                                              : depth == 16 ? 0xff00 + i
                                              : depth == 24 ? 0x123400 + i
                                              : depth == 32 ? 0xff123400 + i
                                                            : 0xffff123456780001ull + i;
                    selection_detail::store_raw_pixel(raster, x, y, raw);
                }
            const auto original = raster;
            const auto old = data.base;
            Document d(data);
            auto p = request();
            p.canvas_anchor = anchor;
            const auto r = d.change_paper_setting(p);
            check(r.accepted && r.canvas_changed && !r.resolution_applied &&
                      r.canvas_target == Rect{points[anchor - 1][0], points[anchor - 1][1], 8, 6},
                  "all nine anchors route sub64 canvas in one Paper candidate");
            const auto& out = *d.data.layers[0].planes[0].raster;
            for (int y = 0; y < 6; ++y)
                for (int x = 0; x < 8; ++x)
                    check(
                        selection_detail::raw_pixel(out, x, y) ==
                            selection_detail::raw_pixel(original, x + points[anchor - 1][0], y + points[anchor - 1][1]),
                        "canvas crop preserves exact native raw samples");
            check(d.data.base.lengths[14] == old.lengths[14] && d.data.base.lengths[15] == old.lengths[15] &&
                      d.data.base.dialog_dpi == old.dialog_dpi && d.data.base.lengths[4] == old.lengths[4] &&
                      d.data.base.scale == 75,
                  "canvas-only metadata preserves round-trip lengths DPI and current Frame in mode1");
        }
    auto data = source();
    data.base.lengths[4] = {3, 0, 144};
    data.base.lengths[5] = {3, 0, 144};
    Document fractional(data);
    auto p = request();
    p.ratio_x = 1.5;
    p.ratio_y = 1.5;
    fractional.change_paper_setting(p);
    check(fractional.data.base.width() == 8 && fractional.data.base.height() == 8,
          "native exact-half ties truncate before adding integer sides");
    Document above(data);
    p.ratio_x = p.ratio_y = 1.5004;
    above.change_paper_setting(p);
    check(above.data.base.width() == 9 && above.data.base.height() == 9,
          "native quantized fraction above half increments before margins");
}
void resolution_and_families() {
    for (int mode : {0, 1}) {
        Document d(source());
        d.data.base.frame_mode = mode;
        auto p = request();
        p.scale_percent = 37.5;
        const auto r = d.change_paper_setting(p);
        check(r.canvas_changed && r.resolution_applied && d.data.base.width() == 16 && d.data.base.height() == 12 &&
                  d.data.base.dpi == 288 && d.data.base.dialog_dpi == 288 && d.data.base.scale == 37.5,
              "composed phases use postcanvas dimensions and old/new percent");
        check(d.data.base.lengths[14] == Length{16, 0, 288} && d.data.base.lengths[15] == Length{12, 0, 288},
              "resolution stores matching round-trip worker Lengths");
        check(d.data.base.lengths[4] == (mode ? Length{4, 0, 144} : Length{16, 0, 288}) &&
                  d.data.base.frame_mode == mode,
              "only mode0 replaces current Frame dimensions");
        check(d.data.base.lengths[2] == Length{mode ? 6. : 8., 0, 288} &&
                  d.data.base.lengths[3] == Length{mode ? 6. : 6., 0, 288},
              "placement reads currentDPI after both phases");
        const auto loaded = decode_cel(encode_cel(d.data));
        check(loaded.base.lengths == d.data.base.lengths && loaded.base.scale == 37.5 && loaded.base.dpi == 288,
              "canonical save/reopen retains Paper metadata");
    }
    {
        auto data = source();
        data.base.dpi = 100;
        data.base.scale = 12;
        for (auto& l : data.base.lengths)
            l.reference = 100;
        for (auto& l : data.layers) {
            l.common.resolution = 100;
            for (auto& p : l.planes) {
                p.common.resolution = 100;
                if (p.raster)
                    p.raster->resolution = 100;
            }
        }
        data.layers[1].planes.clear();
        data.layers[0].common.x = 5;
        data.layers[0].common.y = -2;
        data.layers[0].planes[0].raster->set_pixel(2, 3, Pixel::rgba8(17, 23, 31));
        const auto original = *data.layers[0].planes[0].raster;
        Document d(data);
        auto p = paper_setting_defaults(data);
        p.scale_percent = std::nextafter(12., 0.);
        p.backup = true;
        const auto r = d.change_paper_setting(p);
        check(!r.canvas_changed && r.resolution_applied && r.backup_path.empty() && d.data.base.dpi == 100 &&
                  d.data.base.width() == 12 && d.data.base.height() == 10,
              "distinct percent can round to unchanged binary64 DPI and pixel dimensions");
        check(d.data.layers[0].common.x == 5 && d.data.layers[0].common.y == -2 &&
                  d.data.layers[0].planes[0].raster->same_pixels(original) && d.data.layers[1].common.x == 3 &&
                  d.data.base.lengths[2] == data.base.lengths[2],
              "metadata-only resolution skips every geometry worker and preserves root origins");
        check(d.data.base.dialog_dpi == 100 && d.data.base.scale == p.scale_percent,
              "metadata-only resolution still stores accepted percentage and dialog fields");
    }
    for (auto family : {0x22100000u, 0x24400000u, 0x20000200u, 0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u}) {
        const bool paint = family == 0x21200000 || family == 0x20800000, ruler = family == 0x40004000,
                   shape = family == 0x40002000;
        auto data = source();
        auto owner = decode_cel(paint              ? retas_test::vector_paint_fixture(32, family)
                                : (shape || ruler) ? retas_test::vector_extension_fixture(shape)
                                                   : retas_test::vector_line_fixture(32, family))
                         .layers[0];
        owner.common.x = 3;
        owner.common.y = -2;
        const auto graph = shape   ? decode_vector_shape_archive(owner).paint.base
                           : ruler ? decode_vector_ruler_archive(owner).base
                           : paint ? decode_vector_paint_archive(owner).base
                                   : decode_vector_line_archive(owner);
        data.layers.push_back(owner);
        Document d(data);
        d.change_paper_setting(request());
        const auto& out = d.data.layers.back();
        const auto after = shape   ? decode_vector_shape_archive(out).paint.base
                           : ruler ? decode_vector_ruler_archive(out).base
                           : paint ? decode_vector_paint_archive(out).base
                                   : decode_vector_line_archive(out);
        check(after.vertices[0].value.x == graph.vertices[0].value.x + 16 &&
                  after.vertices[0].value.y == graph.vertices[0].value.y - 64,
              "Paper canvas uses target minus rootXY for every typed vector family");
    }
    auto data = source();
    LayerCreateOptions options;
    options.family = 0x40000200;
    auto adjust = make_layer(data.base, options);
    AdjustParameters parameters;
    parameters.settings = ContrastSettings{0, 10};
    adjust.planes[0].specific = encode_adjust_parameters(parameters);
    adjust.planes[0].common.resolution = 1;
    const auto payload = adjust.planes[0].specific;
    data.layers.push_back(adjust);
    Document d(data);
    auto p = request();
    p.scale_percent = 37.5;
    d.change_paper_setting(p);
    check(d.data.layers.back().planes[0].common.width == 0 && d.data.layers.back().planes[0].common.height == 0 &&
              d.data.layers.back().planes[0].common.resolution == 2 &&
              d.data.layers.back().planes[0].specific == payload,
          "Adjust metadata-only child accepts zero extent and retains filter payload through both phases");
    Document fit(data);
    fit.fit_camera_frame();
    check(fit.data.layers.back().planes[0].specific == payload, "shared native geometry also admits Adjust under Fit");
}
void failures() {
    auto data = source();
    data.layers[0].planes[0].raster->set_pixel(2, 2, Pixel::rgba8(7, 9, 11));
    Document base(data);
    history(base);
    auto p = request();
    p.scale_percent = 37.5;
    // Snapshotting or an earlier attempt may have materialized a shared
    // raster. Sweep the allocations that actually occur until publication.
    auto reference = base;
    reference.change_paper_setting(p);
    const auto expected = state(reference);
    bool completed = false;
    for (long index = 0; index < 1000; ++index) {
        auto trial = base;
        const auto initial = state(trial);
        try {
            fail_after = index;
            trial.change_paper_setting(p);
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            check(same(initial, state(trial)), "allocation failure preserves the complete transaction");
            continue;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        const bool reached_end = fail_after >= 0;
        fail_after = -1;
        check(index > 0 && reached_end && same(expected, state(trial)),
              "complete transaction commits after allocation sweep");
        completed = true;
        break;
    }
    check(completed, "allocation sweep reaches successful publication");
    auto bad = base;
    auto impossible = p;
    impossible.scale_percent = 10;
    bad.data.base.scale = 1e100;
    const auto before = state(bad);
    rejects([&] { bad.change_paper_setting(impossible); }, "resolution numeric overflow after canvas rejects");
    check(same(before, state(bad)), "late phase failure rolls back canvas metadata and history");
    auto stopped = base;
    std::stop_source stop;
    stop.request_stop();
    const auto old = state(stopped);
    rejects([&] { stopped.change_paper_setting(p, true, stop.get_token()); }, "pre-cancel rejects");
    check(same(old, state(stopped)), "cancel leaves state intact");
    auto floated = Document(data);
    floated.set_region_selection(rectangle_selection({1, 1, 4, 4}));
    floated.begin_floating_selection_move("capture");
    check(floated.has_floating_selection(), "real floating payload fixture");
    const auto outcome = floated.change_paper_setting(p);
    check(outcome.floating_settled && !floated.has_floating_selection() && !floated.can_undo(),
          "Paper settles floating once before clearing history");
}
void backup_tests(const fs::path& root) {
    fs::create_directories(root / "a" / "b" / "c");
    const auto input = root / "a" / "b" / "c" / "original.cel";
    auto data = source();
    write_file_atomic(input, encode_cel(data));
    PaperSettingBackup options;
    options.timestamp = std::chrono::system_clock::from_time_t(1700000000);
    auto p = request();
    p.backup = true;
    Document first(data);
    first.path = input;
    first.data.layers[0].planes[0].raster->set_pixel(2, 2, Pixel::rgba8(255, 0, 0));
    const auto path = first.path;
    const auto r = first.change_paper_setting(p, options);
    check(!r.backup_path.empty() && r.backup_path.parent_path() == input.parent_path() / "Backup" &&
              first.path == path && first.modified(),
          "named backup uses source folder without rebinding live path or dirty state");
    const auto backup = decode_cel(read_file(r.backup_path));
    check(backup.base.width() == 12 && backup.layers[0].planes[0].raster->pixel(2, 2) == Pixel::rgba8(255, 0, 0) &&
              decode_cel(read_file(input)).layers[0].planes[0].raster->pixel(2, 2).a == 0,
          "backup encodes unsaved live pregeometry data rather than copying old file");
    Document second(data);
    second.path = input;
    const auto again = second.change_paper_setting(p, options);
    check(again.backup_path != r.backup_path && read_file(r.backup_path) == encode_cel(backup),
          "same-second backups never replace prior bytes");
    write_file_atomic(root / "a" / "b" / "near.mng", Bytes{1});
    write_file_atomic(root / "a" / "far.mng", Bytes{2});
    Document project(data);
    project.path = input;
    const auto near = project.change_paper_setting(p, options);
    check(near.backup_path.parent_path() == root / "a" / "b" / "Backup",
          "nearest project marker within three directories selects Backup folder");
    fs::remove(root / "a" / "b" / "near.mng");
    Document third(data);
    third.path = input;
    check(third.change_paper_setting(p, options).backup_path.parent_path() == root / "a" / "Backup",
          "third searched directory is accepted");
    fs::remove(root / "a" / "far.mng");
    write_file_atomic(root / "outside.mng", Bytes{1});
    Document fourth(data);
    fourth.path = input;
    check(fourth.change_paper_setting(p, options).backup_path.parent_path() == input.parent_path() / "Backup",
          "fourth directory is outside marker walk");
    Mn6Archive mn6;
    mn6.info.kind = 2;
    write_file_atomic(root / "a" / "b" / "root.mn6", encode_mn6_archive(mn6));
    Document native(data);
    native.path = input;
    check(native.change_paper_setting(p, options).backup_path.parent_path() == root / "a" / "b" / "Backup",
          "MN6 kind2 is read without loading a project workspace");
    fs::remove(root / "a" / "b" / "root.mn6");
    Document unnamed(data);
    const auto before = state(unnamed);
    rejects([&] { unnamed.change_paper_setting(p, options); }, "unnamed numeric backup needs explicit destination");
    check(same(before, state(unnamed)), "missing backup destination does not publish geometry");
    options.unnamed_destination = root / "unnamed.dga";
    const auto named = unnamed.change_paper_setting(p, options);
    check(named.backup_path == options.unnamed_destination && decode_cel(read_file(named.backup_path)).dga &&
              unnamed.path.empty(),
          "explicit unnamed destination writes correct envelope without adopting path");
    Document occupied(data);
    rejects([&] { occupied.change_paper_setting(p, options); },
            "explicit unnamed destination never overwrites existing file");
    check(occupied.data.base.width() == 12, "backup collision rolls back candidate");
    const auto png = root / "live.png";
    write_file_atomic(png, Bytes{1});
    Document incomplete(data);
    incomplete.path = png;
    const auto incomplete_before = state(incomplete);
    auto no_writers = options;
    no_writers.codecs = std::make_shared<BatchImageCodecs>();
    rejects([&] { incomplete.change_paper_setting(p, no_writers); },
            "an unavailable image encoder rejects a requested backup");
    check(same(incomplete_before, state(incomplete)) && read_file(png) == Bytes{1},
          "missing encoder leaves input and paper geometry intact");
    Document image(data);
    image.path = png;
    const auto image_backup = image.change_paper_setting(p, options);
    const auto codecs = default_batch_image_codecs();
    const auto* codec = codecs.find("png");
    check(codec && codec->decode, "PNG test decoder available");
    const auto reopened = codec->decode("png", read_file(image_backup.backup_path), {});
    check(reopened.data.base.width() == 12 && reopened.context.resources.has_value() && read_file(png) == Bytes{1},
          "PNG backup of a drawing with a hidden frame retains the original dimensions and RETAS resources");
    auto custom = std::make_shared<BatchImageCodecs>();
    BatchImageCodec adapter;
    adapter.extensions = {"cel"};
    adapter.encode = [&](std::string_view, const DocumentData& d, const BatchImageContext&, std::stop_token) {
        reentrant->begin_text_preview(77);
        return encode_cel(d);
    };
    custom->formats.push_back(adapter);
    options.codecs = custom;
    Document stale(data);
    stale.path = input;
    reentrant = &stale;
    const auto old = state(stale);
    rejects([&] { stale.change_paper_setting(p, options); },
            "encoder reentry acquiring modal ownership invalidates publication");
    check(stale.has_text_preview() && same(old, state(stale)),
          "rejected candidate retains new modal owner and old content");
    stale.end_text_preview(77);
    options.codecs.reset();
    const auto big = root / "a" / "b" / "large.mn6";
    write_file_atomic(big, Bytes{0});
    fs::resize_file(big, 64ull * 1024 * 1024 + 1);
    Document oversized(data);
    oversized.path = input;
    forbidden = 64ull * 1024 * 1024 + 1;
    forbidden_attempted = false;
    rejects([&] { oversized.change_paper_setting(p, options); }, "failed MN6 input allocation rejects the backup");
    forbidden = 0;
    check(forbidden_attempted && oversized.data.base.width() == 12,
          "failed marker allocation leaves the prior paper geometry intact");
    fs::remove(big);
    const auto obstruct = root / "obstruct";
    fs::create_directory(obstruct);
    const auto target = obstruct / "input.cel";
    write_file_atomic(target, encode_cel(data));
    write_file_atomic(obstruct / "here.mng", Bytes{1});
    write_file_atomic(obstruct / "Backup", Bytes{9});
    Document blocked(data);
    blocked.path = target;
    const auto saved = state(blocked);
    rejects([&] { blocked.change_paper_setting(p, options); }, "backup directory conflict rejects");
    check(same(saved, state(blocked)) && read_file(obstruct / "Backup") == Bytes{9},
          "backup failure preserves geometry and obstructing file");
    {
        auto registry = std::make_shared<BatchImageCodecs>();
        bool encoded{};
        for (int i = 0; i < 17; ++i) {
            BatchImageCodec c;
            c.extensions = {i ? "zz" + std::to_string(i) : "cel"};
            c.encode = [&](std::string_view, const DocumentData& d, const BatchImageContext&, std::stop_token) {
                encoded = true;
                return encode_cel(d);
            };
            registry->formats.push_back(c);
        }
        options.codecs = registry;
        registry.reset();
        mutable_options = &options;
        hook_size = 17 * sizeof(BatchImageCodec);
        hook = []() { mutable_options->codecs.reset(); };
        std::uint64_t storage{}, work{};
        const auto prepared = paper_setting_detail::prepare_backup(data, input, options, storage, work, {});
        hook = nullptr;
        hook_size = 0;
        check(!options.codecs && encoded && !prepared.bytes.empty(),
              "retained unique codec owner survives external reset during registry copy");
    }
    {
        const auto marker = root / "a" / "b" / "budget.mn6";
        Mn6Archive archive;
        archive.info.kind = 1;
        const auto bytes = encode_mn6_archive(archive);
        write_file_atomic(marker, bytes);
        std::uint64_t storage = std::uint64_t(PTRDIFF_MAX) - 1024, work{};
        forbidden = bytes.size();
        forbidden_attempted = false;
        rejects([&] { paper_setting_detail::prepare_backup(data, input, options, storage, work, {}); },
                "marker decoder participates in remaining Paper storage budget");
        forbidden = 0;
        check(!forbidden_attempted, "marker staging budget rejects before source payload allocation");
        fs::remove(marker);
    }
    {
        PaperSettingBackup late;
        late.unnamed_destination = root / "failure-before-publish.cel";
        Document count(data);
        allocations = 0;
        counting = true;
        count.change_paper_setting(p, late);
        counting = false;
        const auto total = allocations;
        fs::remove(late.unnamed_destination);
        Document failed(data);
        const auto old = state(failed);
        bool rejected{};
        try {
            fail_after = long(total - 1);
            failed.change_paper_setting(p, late);
        } catch (const std::bad_alloc&) {
            rejected = true;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        fail_after = -1;
        check(rejected && same(old, state(failed)),
              "late backup publication allocation failure keeps live geometry unchanged");
        check(!fs::exists(late.unnamed_destination),
              "final preparation allocation failure publishes no incomplete recovery file");
    }
}
void publication(const fs::path& root) {
    fs::create_directory(root);
    const Bytes bytes{1, 2, 3}, other{9, 8, 7};
    const auto output = root / "out";
    storage_detail::write_new_checked(output, bytes, {});
    rejects([&] { storage_detail::write_new_checked(output, other, {}); },
            "exclusive publication rejects existing target");
    check(read_file(output) == bytes, "existing bytes survive no-replace publication");
    const auto stage_dir = root / "stages";
    fs::create_directory(stage_dir);
    rejects(
        [&] {
            storage_detail::write_new_checked(stage_dir / "target", bytes, [&] {
                for (const auto& e : fs::directory_iterator(stage_dir))
                    if (e.path().filename().string().starts_with(".paintman-backup-"))
                        write_file_atomic(e.path(), other);
            });
        },
        "replaced stage inode rejects publication");
    check(!fs::exists(stage_dir / "target"), "guard cannot substitute published backup bytes");
    const auto renamed = root / "renamed", moved = root / "moved";
    fs::create_directory(renamed);
    rejects(
        [&] {
            storage_detail::write_new_checked(renamed / "target", bytes, [&] {
                fs::rename(renamed, moved);
                fs::create_directory(renamed);
            });
        },
        "renamed backup directory rejects publication");
    check(!fs::exists(renamed / "target") && !fs::exists(moved / "target"),
          "held directory identity prevents publication into replacement directory");
}
nlohmann::json run(const std::string& exe, const test_cli::Arguments& args, bool success = true) {
    const auto p = test_cli::invoke(exe, args);
    if ((p.code == 0) != success)
        throw std::runtime_error(p.error);
    check(true, "Paper CLI expected status");
    if (!success)
        return {};
    const auto j = nlohmann::json::parse(p.out);
    check(j.is_object(), "Paper CLI emits JSON");
    return j;
}
void cli(const std::string& exe, const fs::path& root) {
    const auto input = root / "cli.cel", output = root / "cli.dga";
    const auto q = [](const fs::path& p) { return std::string(p.string()); };
    const auto bytes = encode_cel(source());
    write_file_atomic(input, bytes);
    for (const std::string name : {"paper-setting", "CEL_PAPERSETTING"}) {
        const auto result = run(exe, {q(input), q(output), name, "--paper-ratio", "1", "1", "--paper-scale", "37.5",
                                      "--paper-anchor", "9", "--paper-frame-position", "3", "--paper-backup", "1"});
        const auto saved = decode_cel(read_file(output));
        check(result["accepted"].get<bool>() && result["canvas_changed"].get<bool>() &&
                  result["resolution_applied"].get<bool>() && saved.dga && saved.base.width() == 16 &&
                  saved.base.height() == 12 && read_file(input) == bytes &&
                  fs::exists(result["backup_path"].get<std::string>()),
              "both actual CLI aliases execute phases backup and native DGA save");
    }
    check(!run(exe, {q(input), q(output), "paper-setting", "--geometry-confirm", "0"})["accepted"].get<bool>() &&
              decode_cel(read_file(output)).base.width() == 12,
          "CLI declined confirmation saves unchanged data");
    const Bytes sentinel{4, 5, 6};
    for (const test_cli::Arguments bad : std::vector<test_cli::Arguments>{
             {"--paper-ratio", ".5", "1"}, {"--paper-scale", "9"}, {"--paper-frame-position", "6"}, {"--layer", "0"}}) {
        write_file_atomic(output, sentinel);
        run(exe, test_cli::Arguments{q(input), q(output), "paper-setting"} + bad, false);
        check(read_file(output) == sentinel && read_file(input) == bytes,
              "invalid CLI packets preserve source and destination");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "receive production process");
        settings();
        canvas();
        resolution_and_families();
        failures();
        test_cli::TemporaryDirectory dir;
        const fs::path root = dir.path();
        backup_tests(root);
        publication(root / "publication");
        cli(test_cli::executable(argv[1]), root);
        std::cout << checks << " Paper Setting checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Paper Setting after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
