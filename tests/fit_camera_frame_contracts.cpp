#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document_geometry.hpp"
#include "retas/floating.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
namespace {
long fail_after = -1;
void (*allocation_hook)(){};
}  // namespace
[[gnu::noinline]] void* operator new(std::size_t n) {
    if (auto f = allocation_hook) {
        allocation_hook = nullptr;
        f();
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
int checks{};
Document* reentrant{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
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
Layer frame(int x = 0, int y = 0, bool origin = false) {
    Layer l;
    l.family = 0x40001000;
    l.common.width = 8;
    l.common.height = 6;
    l.common.depth = 0;
    l.common.resolution = 144;
    l.common.x = x;
    l.common.y = y;
    l.common.flags = {9, 0, 0, 5, 7};
    Plane p;
    p.family = origin ? 0x40001008 : 0x40002008;
    p.common.depth = 0;
    p.common.resolution = 144;
    p.common.flags = {3, 0, 0, 5, 7};
    p.specific = encode_frame_parameters({{4, 3}, 100, 0}, Bytes{0xab, 0xcd});
    p.suffix = {0xe1};
    l.planes.push_back(p);
    return l;
}
DocumentData source(int depth = 32) {
    auto d = make_document(8, 6, depth);
    d.base.lengths[4] = {4, 0, 144};
    d.base.lengths[5] = {2, 0, 144};
    for (int i = 0; i < 4; ++i)
        d.base.lengths[6 + i] = {double(i == 2 ? 2 : 1), 0, 144};
    d.base.lengths[2] = {4, 0, 144};
    d.base.lengths[3] = {3, 0, 144};
    d.base.dialog_dpi = 96;
    d.base.scale = 75;
    d.layers.push_back(frame());
    return d;
}
void history(Document& d) {
    d.transact("first", [](auto& x) { x.layers[0].common.field_14 = 17; });
    d.transact("second", [](auto& x) { x.layers[0].common.field_14 = 19; });
    d.undo();
}
struct Snapshot {
    Bytes bytes;
    RegionSelection selection;
    std::uint64_t generation, selectgen, floatgen, attachedgen;
    bool undo, redo, dirty, floating;
};
Snapshot snapshot(const Document& d) {
    return {encode_cel(d.data),
            d.region_selection,
            d.state_generation(),
            d.region_selection_generation(),
            d.floating_selection_generation(),
            d.attached_temporary_generation(),
            d.can_undo(),
            d.can_redo(),
            d.modified(),
            d.has_floating_selection()};
}
bool same(const Snapshot& a, const Snapshot& b) {
    return a.bytes == b.bytes && a.selection == b.selection && a.generation == b.generation &&
           a.selectgen == b.selectgen && a.floatgen == b.floatgen && a.attachedgen == b.attachedgen &&
           a.undo == b.undo && a.redo == b.redo && a.dirty == b.dirty && a.floating == b.floating;
}
void query() {
    auto d = source();
    check(can_fit_camera_frame(d) && fit_camera_frame_target(d) == Rect{1, 1, 7, 4},
          "hidden first Frame camera union plus four sides");
    d.layers.push_back(frame(100, 200));
    check(fit_camera_frame_target(d) == Rect{1, 1, 7, 4}, "first Frame root wins over later world bounds");
    d.layers[1].planes.clear();
    check(can_fit_camera_frame(d) && fit_camera_frame_target(d) == Rect{-1, -1, 3, 2},
          "empty first Frame has zero union and margins only");
    d.layers[1].common.x = 8;
    d.layers[1].common.y = -4;
    check(fit_camera_frame_target(d) == Rect{7, -5, 3, 2}, "empty union receives first Frame outer offset");
    d.layers[1].opaque = true;
    check(can_fit_camera_frame(d), "query is family-only even when execution cannot decode owner");
    rejects([&] { fit_camera_frame_target(d); }, "opaque first root rejects without falling through");
    d = source();
    d.layers[1].planes.push_back(d.layers[1].planes[0]);
    d.layers[1].planes[1].specific = encode_frame_parameters({{10, 3}, 100, 0});
    check(fit_camera_frame_target(d) == Rect{1, 1, 13, 4}, "all qualifying hidden cameras form union");
    d.layers[1].planes[1].specific = encode_frame_parameters({{100, 100}, 0, 0});
    check(fit_camera_frame_target(d) == Rect{1, 1, 7, 4}, "zero-area camera does not enlarge native UnionRect");
    d = source();
    d.layers[1] = frame(3, -2, true);
    check(fit_camera_frame_target(d) == Rect{1, 1, 7, 4},
          "Origin reads page Lengths then subtracts ownerXY before local bounds");
    d.layers[1].planes[0].specific = encode_frame_parameters({{777, 999}, 50, 0});
    check(fit_camera_frame_target(d) == Rect{2, 1, 5, 3},
          "Origin halfscale truncates local fractional corners before owner offset and ignores serialized point");
    d = source();
    d.layers[1].planes[0].specific = encode_frame_parameters({{0, 0}, 100, 45});
    check(fit_camera_frame_target(d) == Rect{-3, -3, 7, 6},
          "45-degree camera uses truncated corner AABB before four margins");
    d = make_document(8, 6);
    check(!can_fit_camera_frame(d) && !fit_camera_frame_target(d), "no Frame disables query and has no candidate");
    Document none(d);
    const auto before = snapshot(none);
    check(!none.fit_camera_frame().geometry_changed && same(before, snapshot(none)), "forced missing Frame is no-op");
}
void noops() {
    Document d(source());
    history(d);
    d.set_region_selection(rectangle_selection({0, 0, 2, 2}));
    const auto before = snapshot(d);
    check(!d.fit_camera_frame(false).geometry_changed && same(before, snapshot(d)),
          "declined confirmation preserves complete state");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { d.fit_camera_frame(true, stop.get_token()); }, "pre-cancel rejects");
    check(same(before, snapshot(d)), "pre-cancel preserves document");
    auto data = source();
    data.base.lengths[0] = {7, 0, 144};
    data.base.lengths[1] = {4, 0, 144};
    Document equal(data);
    history(equal);
    const auto saved = snapshot(equal);
    check(!equal.fit_camera_frame().geometry_changed && same(saved, snapshot(equal)),
          "dimension-only no-op ignores shifted target and preserves history");
    Document modal(source());
    modal.begin_text_preview(77);
    rejects([&] { modal.fit_camera_frame(); }, "exclusive Text preview rejects geometry");
    modal.end_text_preview(77);
}
void pixels_and_metadata() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto data = source(depth);
        auto& r = *data.layers[0].planes[0].raster;
        std::array<std::uint64_t, 48> samples{};
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 8; ++x) {
                const int i = y * 8 + x;
                const auto n = depth == 1    ? std::uint64_t(i % 2)
                               : depth == 2  ? std::uint64_t(i % 2 ? 3 : 2)
                               : depth == 8  ? 20ull + i
                               : depth == 16 ? 0xff00ull + i
                               : depth == 24 ? 0x123400ull + i
                               : depth == 32 ? 0xff123400ull + i
                                             : 0xffff123456780001ull + i;
                samples[i] = n;
                selection_detail::store_raw_pixel(r, x, y, n);
            }
        data.layers[0].common.flags = {9, 0, 0, 1, 7};
        data.layers[0].planes[0].common.flags = {9, 0, 0, 1, 7};
        const auto flags = data.layers[0].common.flags, childflags = data.layers[0].planes[0].common.flags;
        const auto base = data.base;
        const auto specific = data.layers[1].planes[0].specific;
        Document d(data);
        history(d);
        d.set_region_selection(rectangle_selection({0, 0, 3, 3}));
        auto attached = std::make_shared<AttachedTemporaryLayers>();
        attached->raster = data.layers[0];
        d.publish_attached_temporary_layers(attached);
        const auto outcome = d.fit_camera_frame();
        check(outcome.geometry_changed && outcome.metadata_changed && !outcome.floating_settled &&
                  outcome.target == Rect{1, 1, 7, 4},
              "Fit accepts sub64 page using its own target");
        check(d.data.base.width() == 7 && d.data.base.height() == 4 && d.modified() && !d.can_undo() && !d.can_redo() &&
                  !d.region_selection.active() && !d.has_floating_selection() && !d.attached_temporary_layers(),
              "successful Fit clears history selection and temporary carriers while dirtying page");
        check(d.data.base.lengths[2] == Length{3, 0, 144} && d.data.base.lengths[3] == Length{2, 0, 144} &&
                  d.data.base.lengths[14] == Length{7, 0, 144} && d.data.base.lengths[15] == Length{4, 0, 144},
              "Fit writes shifted origin and canonical page/dialog size");
        for (int i : {4, 5, 6, 7, 8, 9, 10, 11, 12, 13})
            check(d.data.base.lengths[i] == base.lengths[i],
                  "Fit preserves current Frame and side/inset Lengths even in mode0");
        check(d.data.base.frame_mode == base.frame_mode && d.data.base.dpi == base.dpi &&
                  d.data.base.dialog_dpi == base.dialog_dpi && d.data.base.scale == base.scale,
              "Fit preserves mode scale and both DPI fields");
        const auto& owner = d.data.layers[0];
        const auto& output = *owner.planes[0].raster;
        check(owner.common.flags == flags && owner.planes[0].common.flags == childflags && owner.common.x == 0 &&
                  owner.common.y == 0 && output.width == 7 && output.height == 4,
              "hidden inhibited roots participate and keep flags");
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 7; ++x)
                check(selection_detail::raw_pixel(output, x, y) == samples[(y + 1) * 8 + x + 1],
                      "old-page move/expansion then crop preserves literal raw samples at every native depth");
        check(d.data.layers[1].common.x == -1 && d.data.layers[1].common.y == -1 &&
                  d.data.layers[1].planes[0].specific == specific,
              "Frame keeps moved outer point and raw child payload");
        const auto reopened = decode_cel(encode_cel(d.data));
        check(reopened.base.width() == 7 && reopened.base.lengths[2] == Length{3, 0, 144} &&
                  reopened.layers[1].common.x == -1,
              "canonical CEL preserves Fit page and Frame metadata");
    }
}
void families() {
    auto data = source();
    data.layers.push_back(frame(3, -2));
    auto text = frame(2, 3);
    text.family = 0x40000800;
    text.common.width = text.common.height = 0;
    text.planes[0].family = 0x40000004;
    text.planes[0].specific = Bytes{0, 0, 0, 0, 7, 9};
    text.planes[0].common.resolution = 1;
    const auto payload = text.planes[0].specific;
    data.layers.push_back(text);
    data.layers[1].planes[0].common.resolution = 1;
    Document d(data);
    d.fit_camera_frame();
    check(d.data.base.lengths[2] == Length{0, 0, 144} && d.data.base.lengths[3] == Length{4, 0, 144},
          "all Frame SetPoint callbacks contribute before final delta once");
    check(d.data.layers[2].common.x == 2 && d.data.layers[2].common.y == -3,
          "later Frame moves even though it does not determine target");
    check(d.data.layers[3].common.x == 1 && d.data.layers[3].common.y == 2 &&
              d.data.layers[3].planes[0].specific == payload && d.data.layers[3].planes[0].common.width == 0 &&
              d.data.layers[1].planes[0].common.width == 0,
          "Text/Frame zero-DPI-truncated child extents remain valid with raw payload and moved root");
    data = source();
    auto& plane = data.layers[0].planes[0];
    plane.common.resolution = 72;
    plane.common.width = 4;
    plane.common.height = 3;
    plane.raster = Raster(4, 3, 32, 72);
    plane.raster->set_pixel(0, 0, Pixel::rgba8(7, 11, 13));
    Document mixed(data);
    mixed.fit_camera_frame();
    check(mixed.data.layers[0].planes[0].common.width == 4 && mixed.data.layers[0].planes[0].common.height == 2 &&
              mixed.data.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(7, 11, 13),
          "mixed plane DPI truncates local crop edges independently");
    for (bool cache : {false, true}) {
        data = source();
        auto vector = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001, 5, 7)).layers[0];
        vector.runtime_vector_cache_present = cache;
        const auto original = decode_vector_line_archive(vector);
        data.layers.push_back(vector);
        Document v(data);
        v.fit_camera_frame();
        const auto after = decode_vector_line_archive(v.data.layers.back());
        check(after.vertices[0].value.x == original.vertices[0].value.x + 64 &&
                  after.vertices[0].value.y == original.vertices[0].value.y + 96,
              "vector pools use normalized rectangle minus postmove root including expansion correction");
        check(v.data.layers.back().common.x == 0 && v.data.layers.back().common.y == 0,
              "vector root crop resets cached offset");
    }
}
void vector_families() {
    for (int depth : {32, 64})
        for (auto family :
             {0x22100000u, 0x24400000u, 0x20000200u, 0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u}) {
            auto data = source();
            const bool paint = family == 0x21200000 || family == 0x20800000, shape = family == 0x40002000,
                       ruler = family == 0x40004000;
            auto owner = decode_cel(paint              ? retas_test::vector_paint_fixture(depth, family, 0, 0, 2,
                                                                                          retas_test::vector_gradient_leaf(),
                                                                                          retas_test::vector_material_nodes())
                                    : (shape || ruler) ? retas_test::vector_extension_fixture(shape, depth)
                                                       : retas_test::vector_line_fixture(depth, family))
                             .layers[0];
            owner.common.x = 5;
            owner.common.y = 7;
            const auto before = shape   ? decode_vector_shape_archive(owner).paint.base
                                : ruler ? decode_vector_ruler_archive(owner).base
                                : paint ? decode_vector_paint_archive(owner).base
                                        : decode_vector_line_archive(owner);
            data.layers.push_back(owner);
            Document d(data);
            d.fit_camera_frame();
            const auto& output = d.data.layers.back();
            const auto after = shape   ? decode_vector_shape_archive(output).paint.base
                               : ruler ? decode_vector_ruler_archive(output).base
                               : paint ? decode_vector_paint_archive(output).base
                                       : decode_vector_line_archive(output);
            check(after.vertices[0].value.x == before.vertices[0].value.x + 64 &&
                      after.vertices[0].value.y == before.vertices[0].value.y + 96 && output.common.width == 7 &&
                      output.common.height == 4,
                  "Fit reaches every typed vector family at both depths through root-local crop");
            if (paint) {
                const auto a = decode_vector_paint_archive(output), b = decode_vector_paint_archive(owner);
                const auto g = decode_vector_gradation(a.gradations[0].value),
                           old = decode_vector_gradation(b.gradations[0].value);
                check(g.start_x == old.start_x + 64 && g.start_y == old.start_y + 96 && g.end_x == old.end_x + 64 &&
                          g.end_y == old.end_y + 96 && a.border.common.width == 112 && a.border.common.height == 64,
                      "Fit translates Paint materials and resizes separate Border");
            }
            if (shape) {
                const auto a = decode_vector_shape_archive(output), b = decode_vector_shape_archive(owner);
                check(a.shapes[0].value.x == b.shapes[0].value.x + 64 &&
                          a.shapes[0].value.y == b.shapes[0].value.y + 96,
                      "Fit translates Shape extension with pool");
            }
            if (ruler) {
                const auto a = decode_vector_ruler_archive(output), b = decode_vector_ruler_archive(owner);
                check(a.rulers[0].value.x == b.rulers[0].value.x + 64 &&
                          a.rulers[0].value.y == b.rulers[0].value.y + 96,
                      "Fit translates Ruler extension with pool");
            }
        }
}
void failures() {
    auto data = source();
    data.layers[0].planes[0].raster->set_pixel(2, 2, Pixel::rgba8(3, 5, 7));
    Document base(data);
    history(base);
    base.set_region_selection(rectangle_selection({1, 1, 2, 2}));
    // Snapshotting or an earlier attempt may have materialized a shared
    // raster. Sweep the allocations that actually occur until publication.
    auto reference = base;
    reference.fit_camera_frame();
    const auto expected = snapshot(reference);
    bool completed = false;
    for (long index = 0; index < 1000; ++index) {
        auto trial = base;
        const auto initial = snapshot(trial);
        try {
            fail_after = index;
            trial.fit_camera_frame();
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            check(same(initial, snapshot(trial)), "allocation failure preserves the complete transaction");
            continue;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        const bool reached_end = fail_after >= 0;
        fail_after = -1;
        check(index > 0 && reached_end && same(expected, snapshot(trial)),
              "complete transaction commits after allocation sweep");
        completed = true;
        break;
    }
    check(completed, "allocation sweep reaches successful publication");
    auto bad = base;
    bad.data.layers.push_back(Layer{});
    bad.data.layers.back().family = 0xdead0000;
    bad.data.layers.back().opaque = true;
    bad.data.layers.back().opaque_record = Bytes{1, 2, 3};
    const auto before = snapshot(bad);
    rejects([&] { bad.fit_camera_frame(); }, "unsupported later root rejects entire Fit");
    check(same(before, snapshot(bad)), "late root rejection does not publish earlier moves");
    auto d = base;
    reentrant = &d;
    allocation_hook = []() { reentrant->publish_attached_temporary_layers({}); };
    rejects([&] { d.fit_camera_frame(); }, "temporary carrier publication during preparation invalidates Fit");
    check(d.attached_temporary_generation() == 1 && encode_cel(d.data) == encode_cel(base.data) && d.can_redo(),
          "stale Fit preserves newer temporary generation and old pixels/history");
    auto floated = Document(data);
    floated.data.layers[0].common.flags[2] = floated.data.layers[0].planes[0].common.flags[2] = 1;
    floated.set_region_selection(rectangle_selection({1, 1, 3, 3}));
    floated.begin_floating_selection_move("capture");
    check(floated.has_floating_selection(), "prepare real floating pixels");
    const auto retained = snapshot(floated);
    check(!floated.fit_camera_frame(false).floating_settled && same(retained, snapshot(floated)),
          "declined Fit does not settle floating");
    const auto result = floated.fit_camera_frame();
    check(result.floating_settled && !floated.has_floating_selection() && !floated.can_undo(),
          "accepted Fit settles floating then clears geometry history");
}
void indications_and_limits() {
    auto data = source();
    auto vector = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001)).layers[0];
    auto archive = decode_vector_line_archive(vector);
    archive.models[0].value.flags |= 0x10000u;
    vector.specific = encode_vector_line_archive(archive);
    vector.common.flags[3] = vector.planes[0].common.flags[3] = 1;
    data.layers.push_back(vector);
    Document d(data);
    d.vector_indication_active = true;
    d.fit_camera_frame();
    check(!d.vector_indication_active && d.data.layers.back().common.flags[3] == 0 &&
              d.data.layers.back().planes[0].common.flags[3] == 0 &&
              (decode_vector_line_archive(d.data.layers.back()).models[0].value.flags & 0x10000u) == 0,
          "Fit clears typed indication marks and latch even with no floating payload");
    Document stale(data);
    stale.vector_indication_active = true;
    reentrant = &stale;
    allocation_hook = []() { reentrant->vector_indication_active = false; };
    rejects([&] { stale.fit_camera_frame(); }, "indication latch changed during preparation invalidates Fit");
    check(!stale.vector_indication_active && stale.data.base.width() == 8 &&
              stale.data.layers.back().common.flags[3] == 1,
          "stale candidate preserves newer latch and unpublished source marks");
    data = source();
    data.base.lengths[4] = {20001, 0, 144};
    data.base.lengths[5] = {1, 0, 144};
    for (int i = 6; i < 10; ++i)
        data.base.lengths[i] = {0, 0, 144};
    data.layers[1].planes[0].specific = encode_frame_parameters({{10000, 0}, 100, 0});
    Document large(data);
    check(large.fit_camera_frame().geometry_changed && large.data.base.width() == 20001 &&
              large.data.base.height() == 1,
          "Fit bypasses ImageSize upper20000 and lower64 dialog gates");
    data.base.lengths[4] = {2147483647, 0, 144};
    Document excessive(data);
    const auto before = snapshot(excessive);
    rejects([&] { excessive.fit_camera_frame(); }, "Fit rejects an unrepresentable canvas extent");
    check(same(before, snapshot(excessive)), "oversize request does not mutate page");
}
nlohmann::json run(const std::string& exe, const test_cli::Arguments& args, bool success = true) {
    const auto p = test_cli::invoke(exe, args);
    if ((p.code == 0) != success)
        throw std::runtime_error(p.error);
    check(true, "Fit CLI expected exit status");
    if (!success)
        return {};
    const auto j = nlohmann::json::parse(p.out);
    check(j.is_object(), "Fit CLI JSON result");
    return j;
}
void cli(const std::string& exe) {
    test_cli::TemporaryDirectory dir;
    const auto input = dir.file(std::string("元 ; $(literal).cel")), output = dir.file("result.dga");
    const auto path = [](const std::string& p) { return test_cli::path(p); };
    const auto bytes = encode_cel(source());
    write_file_atomic(path(input), bytes);
    for (const std::string name : {"fit-camera-frame", "CEL_FITCAMERAFRAME"}) {
        const auto report = run(exe, {input, output, name});
        const auto saved = decode_cel(read_file(path(output)));
        check(report["geometry_changed"].get<bool>() && report["metadata_changed"].get<bool>() &&
                  !report["can_undo"].get<bool>() && saved.dga && saved.base.width() == 7 && saved.base.height() == 4 &&
                  read_file(path(input)) == bytes,
              "both aliases execute full Fit and save DGA while protecting source");
    }
    const auto declined = run(exe, {input, output, "fit-camera-frame", "--geometry-confirm", "0"});
    check(!declined["geometry_changed"].get<bool>() && decode_cel(read_file(path(output))).base.width() == 8,
          "CLI confirmation false saves unchanged page");
    const Bytes sentinel{1, 3, 9};
    for (const test_cli::Arguments flags : std::vector<test_cli::Arguments>{
             {"--layer", "0"}, {"--geometry-confirm", "2"}, {"--image-width", "8", "0", "144"}}) {
        write_file_atomic(path(output), sentinel);
        run(exe, test_cli::Arguments{input, output, "fit-camera-frame"} + flags, false);
        check(read_file(path(output)) == sentinel && read_file(path(input)) == bytes,
              "invalid Fit arguments preserve complete files");
    }
    auto bad = source();
    bad.layers.back().planes[0].specific = {1};
    write_file_atomic(path(input), encode_cel(bad));
    write_file_atomic(path(output), sentinel);
    run(exe, {input, output, "CEL_FITCAMERAFRAME"}, false);
    check(read_file(path(output)) == sentinel, "invalid frame payload preserves output");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "receive actual CLI");
        query();
        noops();
        pixels_and_metadata();
        families();
        vector_families();
        failures();
        indications_and_limits();
        cli(test_cli::executable(argv[1]));
        std::cout << checks << " Fit Camera Frame checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Fit Camera Frame failed after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
