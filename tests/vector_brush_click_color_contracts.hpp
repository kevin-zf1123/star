#include "native_live_fixture.hpp"
#pragma once
#include "vector_brush_click_color_fixture.hpp"
#include "vector_brush_click_color_reference.hpp"
#include "../src/vector/geometry/vector_boundary_integrate.hpp"
#include "../src/vector/edit/vector_fill_boundary.hpp"
#include <fstream>
#include <iterator>
namespace brsh_click_tests {
using namespace retas;
inline int checks{};
inline void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
inline Bytes cell(int index, const char* phase) {
    char name[80];
    snprintf(name, sizeof name, "branch%02d.%s.cel", index, phase);
    std::ifstream f(std::filesystem::path(__FILE__).parent_path() / "fixtures/vector_brush_click_color" / name,
                    std::ios::binary);
    if (!f)
        throw std::runtime_error(name);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}
// Two nested independent rectangles trigger actual5C2410 containment. This
// policy fixture has no materializer pass or public planar-certification claim.
inline void rectangles(VectorPaintArchive& a) {
    a.base.high_water = {7, -1, 7, 1, -1, -1};
    a.base.vertices.clear();
    a.base.subcurves.clear();
    a.base.models.clear();
    a.border.vertices.clear();
    a.border.models = {0, 1};
    for (int r = 0; r < 2; ++r) {
        const int lo = r ? 64 : 0, hi = r ? 192 : 256;
        const std::array<VectorFaceVertex, 4> vertices{{{lo, lo}, {hi, lo}, {hi, hi}, {lo, hi}}};
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.crosspoints = {-1, -1};
        m.targets = {-1, r};
        m.target_kinds = {0, 1};
        m.scalars = {lo, lo, hi + 1, hi + 1, 0, 0, 0, 0};
        for (int k = 0; k < 4; ++k) {
            const int id = r * 4 + k, next = r * 4 + (k + 1) % 4;
            const auto v = vertices[std::size_t(k)], z = vertices[std::size_t((k + 1) % 4)];
            a.base.vertices.push_back({id, {v.x, v.y, {r * 4 + (k + 3) % 4, id}}, {}});
            a.base.subcurves.push_back({id, {id, next, (v.x + z.x) / 2, (v.y + z.y) / 2, r, {}}, {}});
            m.subcurves.push_back(id);
            a.border.vertices.push_back(id);
        }
        a.base.models.push_back({r, m, {}});
        a.regions[std::size_t(r)].value.outer = {{{r, 1}}, r, {lo, lo, hi + 1, hi + 1}, {}};
    }
}
inline void policy_paths() {
    for (int n = 0; n < 19; ++n) {
        const auto policy = brsh_click_reference::policies[std::size_t(n)];
        auto d = decode_cel(cell(n, "before")), wanted = retas_test::live_vector_literal(cell(n, "after"));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l), w = decode_vector_paint_archive(wanted.layers[0]);
        rectangles(a);
        rectangles(w);
        l.specific = encode_vector_paint_archive(a);
        wanted.layers[0].specific = encode_vector_paint_archive(w);
        std::uint64_t wire{}, nodes = 64, refs = 128, memory{}, work{};
        vector_graph_detail::Editor e(a.base, &a, l, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs, memory,
                                      work, {});
        vector_boundary_detail::Integrator integration(e);
        vector_boundary_detail::RepairState repair;
        const auto bounds = integration.commit_regions(
            repair, policy.overwrite ? std::vector<int>{0} : std::vector<int>{1},
            policy.overwrite ? std::vector<int>{1} : std::vector<int>{0}, false, nullptr, nullptr, policy.color);
        check(bounds == VectorBounds{policy.overwrite ? 0 : 64, policy.overwrite ? 0 : 64, policy.overwrite ? 257 : 193,
                                     policy.overwrite ? 257 : 193},
              "actual masked containment retains exact geometry dirty");
        check(encode_vector_paint_archive(a) == wanted.layers[0].specific,
              "all masked containment pools/H/Face IDs/material backlinks equal independent19 handwire outputs");
        for (std::size_t i = 0; i < l.planes.size(); ++i)
            check(l.planes[i].specific == wanted.layers[0].planes[i].specific,
                  "physical Plane Face/material list equals independent literal");
    }
}
inline void crossing_paths() {
    for (const std::uint64_t frozen : {brsh_click_oracle::blue, brsh_click_oracle::black, std::uint64_t(0)}) {
        auto a = brsh_click_oracle::crossing();
        auto l = brsh_click_oracle::crossing_owner(a);
        std::uint64_t wire{8192}, nodes{100}, refs{200}, storage{}, work{};
        vector_graph_detail::Editor e(a.base, &a, l, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs, storage,
                                      work, {});
        vector_boundary_detail::Integrator c(e);
        std::vector<int> affected{2, 3}, output;
        auto repair = vector_boundary_detail::run(e, {0}, {1}, affected, {}, c.face_planes());
        check(repair.events_found && !repair.region_pairs.empty(),
              "actual crossing repair reaches fresh old-first masked intersection branch");
        c.commit_regions(repair, {0, 1}, affected, false, nullptr, &output, frozen);
        check(a.border.regions.size() == 4,
              "masked crossing retains the three independently specified bounded cells and exterior");
        const auto at = [&](VectorFaceVertex point, std::uint64_t expected, unsigned flags) {
            int found{};
            for (int id : a.border.regions) {
                const auto r = std::ranges::find(a.regions, id, &VectorPoolRecord<VectorArchiveRegion>::index);
                if (r == a.regions.end() || r->value.outer.members.empty() ||
                    !vector_fill_detail::region_contains(a, id, point, {work, {}}))
                    continue;
                ++found;
                if (!expected)
                    check(r->value.faces.empty(),
                          "opaque ClickColor removes fresh source-only Face when old destination is blank");
                else {
                    check(r->value.faces.size() == 1, "fresh intersection has exactly one same-plane material");
                    const auto f =
                        std::ranges::find(a.faces, r->value.faces[0], &VectorPoolRecord<VectorArchiveFace>::index);
                    check(
                        f != a.faces.end() && f->value.color == expected && f->value.flags == flags,
                        "fresh crossing old-first policy preserves conditional full source flags and exact64 material");
                }
            }
            check(found == 1, "independent sample points lie in exactly one repaired crossing cell");
        };
        at({-8, 32}, frozen == 0 ? brsh_oracle::red : 0, 0x80001);
        at({16, 32}, frozen == brsh_click_oracle::blue ? brsh_oracle::red : brsh_click_oracle::blue,
           frozen == brsh_click_oracle::blue ? 0x80001 : 0x10001);
        at({48, 32}, brsh_click_oracle::blue, 0x10001);
        at({16, 8}, brsh_click_oracle::blue, 0x10001);
        l.specific = encode_vector_paint_archive(a);
        check(encode_vector_paint_archive(decode_vector_paint_archive(l)) == l.specific,
              "all fresh crossed material geometry/allocator fields survive save and reopen");
    }
}
inline void click_capture() {
    auto d = decode_cel(cell(17, "before"));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    rectangles(a);
    std::uint64_t work{};
    check(!vector_brush_detail::click_color(a, l, {128, 128}, {work, {}}),
          "physical first containing Grad disables mask with later Solid present");
    Reader p(l.planes[0].specific);
    (void)p.i32();
    Writer reordered;
    reordered.i32(2);
    reordered.i32(1);
    reordered.i32(0);
    reordered.raw(p.take(p.remaining()).subspan(8));
    l.planes[0].specific = reordered.data;
    check(vector_brush_detail::click_color(a, l, {128, 128}, {work, {}}) == brsh_click_oracle::black,
          "physical Solid first returns full64 instead of later Grad");
    check(vector_brush_detail::click_color(a, l, {-1, -1}, {work, {}}) == 0,
          "no containing Face returns enabled transparent0");
    for (const auto& c : brsh_click_reference::points) {
        auto owner = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001).layers[0];
        owner.common.x = c.owner_origin;
        VectorBrushStrokeView view;
        view.mapper.zoom_units = c.zoom;
        const auto point = vector_brush_detail::click_point(owner, {c.client, 0}, view);
        check(point.x == c.click_raw, "ClickColor signed truncation/zoom/origin equals independent84 references");
    }
    for (unsigned kind : {1u, 2u, 4u})
        for (std::uint64_t color : {brsh_click_oracle::black, brsh_click_oracle::black | 1, 0x1234ull}) {
            auto source = brsh_click_oracle::exterior(kind, color);
            auto graph = decode_vector_paint_archive(source.layers[0]);
            const auto hit = vector_brush_detail::click_color(graph, source.layers[0], {0, 0}, {work, {}});
            check(kind == 1 ? hit == color : !hit,
                  "first containing material returns full64 or disables; no brush color substitution");
        }
}
inline void public_exterior() {
    const std::array<VectorBrushStrokeSample, 6> input{
        {{{8, 8}, 1}, {{8.1875, 8}, 1}, {{8.25, 8}, 1}, {{8.25, 8}, 1}, {{8.25, 8}, 1}, {{8.25, 8}, 1}}};
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u})
                for (unsigned kind : {1u, 2u, 4u})
                    for (int pattern : {0, 1})
                        for (bool pressure : {false, true}) {
                            auto source =
                                brsh_click_oracle::exterior(kind, 0x0000000000001234ull, depth, family, child);
                            Document d(source);
                            auto s = brsh_oracle::settings(pattern);
                            s.sampling_on = true;
                            s.pressure_on = pressure;
                            s.mask_mode_raw = 1;
                            const auto before = encode_cel(source);
                            const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, input);
                            if (!r.accepted)
                                std::cerr << "Click exterior kind=" << kind << ": " << r.error << '\n';
                            check(
                                r.accepted && r.performed && r.history_recorded && r.storage_changed,
                                "actual nonempty Solid/Grad/Texture initial target performs masked or disabled release");
                            const auto wanted = brsh_click_oracle::exterior_expected(
                                source, brsh_sampling_oracle::cel(pressure, 15, pattern, depth, family, child), kind);
                            check(
                                encode_cel(d.data) == encode_cel(wanted),
                                "complete nonempty material public CEL and preview equals independent G geometry plus literal original Face/material");
                            const auto a = decode_vector_paint_archive(d.data.layers[0]);
                            check(a.faces.size() == 2 && a.faces[0].index == 0 && a.faces[1].index == 1 &&
                                      a.faces[1].value.color == brsh_oracle::red,
                                  "original material retained and requested Brush color creates distinct final Face");
                            for (int precision : {32, 64}) {
                                const auto image = d.data.composite(precision);
                                const auto raw = brsh_sampling_oracle::bytes(
                                    pressure, 15, pattern, ".rgba" + std::to_string(precision) + ".bin");
                                for (int y = 0; y < 32; ++y)
                                    for (int x = 0; x < 32; ++x)
                                        check(image.pixel(x, y) == brsh_sampling_oracle::pixel(raw, x, y, precision),
                                              "all actual nonempty material RGBA equals independent AA2");
                            }
                            const auto after = encode_cel(d.data);
                            const auto loaded_save = encode_cel(decode_cel(after));
                            check(encode_cel(decode_cel(loaded_save)) == loaded_save,
                                  "masked material CEL stabilizes after native loaded H reconstruction");
                            auto direct = source;
                            const auto apply = apply_vector_brush_stroke(direct, s, brsh_oracle::red, input);
                            check(apply.accepted && encode_cel(direct) == after &&
                                      direct.layers[0].runtime_vector_high_water ==
                                          d.data.layers[0].runtime_vector_high_water,
                                  "actual direct apply matches complete masked material output/H");
                            d.undo();
                            check(retas_test::typed_equal(d.data, decode_cel(before)),
                                  "masked material actual Undo restores native copied source fields");
                            d.redo();
                            check(retas_test::typed_equal(d.data, decode_cel(after)),
                                  "masked material actual Redo restores native copied output fields");
                        }
}
inline void opaque_empty() {
    for (int depth : {32, 64})
        for (int pattern : {0, 1}) {
            auto source = brsh_click_oracle::tiny(depth);
            Document d(source);
            auto s = brsh_oracle::settings(pattern);
            s.mask_mode_raw = 1;
            const auto before = encode_cel(source);
            auto wanted = source;
            auto a = decode_vector_paint_archive(wanted.layers[0]);
            const int spans = pattern ? 7 : 6;
            a.base.high_water[0] = a.base.high_water[2] = 3 + spans;
            a.face_high_water[1] = 3;
            wanted.layers[0].specific = encode_vector_paint_archive(a);
            for (auto [slot, h] :
                 std::array<std::pair<int, int>, 6>{{{0, 3 + spans}, {2, 3 + spans}, {3, 3}, {6, 0}, {7, 3}, {8, 0}}})
                wanted.layers[0].runtime_vector_high_water[std::size_t(slot)] = h;
            const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture);
            check(r.accepted && r.performed && r.storage_changed && r.history_recorded,
                  "opaque frozen color rejects empty destination material without suppressing native copy/H/history");
            check(r.source_dirty == VectorBounds{127, 31, 258, 98},
                  "opaque material rejection retains independently derived original Temp bounds");
            const auto after = encode_cel(d.data);
            check(after == encode_cel(wanted) &&
                      d.data.layers[0].runtime_vector_high_water == wanted.layers[0].runtime_vector_high_water,
                  "opaque empty rejection preserves exact old graph with independent6/7 contour allocation H residue");
            for (int precision : {32, 64}) {
                const auto image = d.data.composite(precision);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(
                            image.pixel(x, y) == (x == 5 && y == 4 ? (precision == 32 ? Pixel::rgba8(0, 0, 0, 255)
                                                                                      : Pixel{0, 0, 0, 65535})
                                                                   : (precision == 32 ? Pixel::rgba8(255, 255, 255, 0)
                                                                                      : Pixel{65535, 65535, 65535, 0})),
                            "opaque empty rejects all new paint, preserving exact independent original one-pixel image");
            }
            const auto loaded_save = encode_cel(decode_cel(after));
            check(encode_cel(decode_cel(loaded_save)) == loaded_save,
                  "opaque rejection live H residue is rebuilt on file load before canonical stabilization");
            d.undo();
            check(retas_test::typed_equal(d.data, decode_cel(before)),
                  "opaque rejection records exact functional Undo");
            d.redo();
            check(retas_test::typed_equal(d.data, decode_cel(after)), "opaque rejection records exact functional Redo");
            auto direct = source;
            const auto applied =
                apply_vector_brush_stroke(direct, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture);
            check(applied.accepted && encode_cel(direct) == after &&
                      direct.layers[0].runtime_vector_high_water == wanted.layers[0].runtime_vector_high_water,
                  "direct opaque rejection publishes same complete graph/H");
        }
}
inline DocumentData ordered_source() {
    auto source = brsh_click_oracle::tiny();
    auto& l = source.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.faces.push_back({1, {0, 2, 0, 0}, {}});
    a.regions[0].value.faces = {1};
    a.face_high_water[2] = 1;
    brsh_click_oracle::material(a, 2, 1);
    l.specific = encode_vector_paint_archive(a);
    brsh_click_oracle::paint_list(l.planes[0], {1, 0}, 2);
    return source;
}
inline Document* live{};
inline std::size_t byte_offset{};
inline int mutation{};
inline bool aba{}, fired{};
inline void alter(DocumentData& d) {
    auto& l = d.layers[0];
    if (mutation == 2) {
        std::swap_ranges(l.planes[0].specific.begin() + 4, l.planes[0].specific.begin() + 8,
                         l.planes[0].specific.begin() + 8);
    } else
        l.specific[byte_offset] ^= mutation == 1 ? 3 : 1;
}
inline void callback() {
    fired = true;
    alter(live->data);
    if (aba)
        alter(live->data);
}
inline std::size_t offset(const Layer& l, int field) {
    Reader outer(l.specific);
    auto core = outer.section();
    (void)core.section();
    (void)core.section();
    (void)core.section();
    auto body = core.section();
    (void)body.section();
    (void)body.section();
    auto faces = body.section();
    if (field == 0) {
        (void)faces.i32();
        auto f = faces.section();
        (void)f.i32();
        (void)f.u32();
        return std::size_t(f.take(8).data() - l.specific.data()) + 7;
    }
    (void)body.section();
    auto grad = body.section();
    (void)grad.i32();
    auto record = grad.section();
    return std::size_t(record.take(4).data() - l.specific.data()) + 3;
}
inline void currency() {
    for (int entry : {0, 1})
        for (int change : {0, 1, 2})
            for (bool restored : {false, true}) {
                auto source = change == 0   ? brsh_click_oracle::tiny()
                              : change == 1 ? brsh_click_oracle::exterior(2, 0)
                                            : ordered_source();
                source.layers[0].specific.resize(2 * 1024 * 1024, 0x63);
                Document d(source);
                d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
                d.undo();
                auto s = brsh_oracle::settings();
                s.mask_mode_raw = 1;
                auto baseline = source;
                const auto complete =
                    apply_vector_brush_stroke(baseline, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture);
                check(complete.accepted, "currency reference completes unmodified public masked release");
                auto latest = d.data;
                byte_offset = offset(d.data.layers[0], change == 1 ? 1 : 0);
                mutation = change;
                aba = restored;
                if (!restored)
                    alter(latest);
                live = &d;
                fired = false;
                watch::on = true;
                watch::large = watch::largest = 0;
                watch::at = 1;
                watch::callback = callback;
                const auto r =
                    entry ? execute_vector_brush_stroke(d, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture)
                          : apply_vector_brush_stroke(d.data, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture);
                watch::on = false;
                watch::callback = nullptr;
                live = nullptr;
                check(fired, "actual first owning2MiB Body clone delivers bounded scalar/physical-order callback");
                if (restored) {
                    check(
                        r.accepted && modal_detail::data_same(d.data, baseline),
                        "restored scalar/order ABA has identical final value and safe exact baseline output; no ABA history detection claim");
                } else {
                    check(
                        r.stale && !r.accepted && !r.history_recorded && modal_detail::data_same(d.data, latest) &&
                            d.can_redo() && !d.can_undo(),
                        "early exact Face64/active-materialflags/physicalFaceorder witnesses reject first clone absorption and retain actual latest source/oldRedo");
                    d.redo();
                    check(d.data.preview.back() == 7, "stale first-body source retains real old Redo replay");
                }
            }
}
inline void rejection_and_stop() {
    for (int mode : {-1, 2})
        for (int entry : {0, 1}) {
            auto source = brsh_click_oracle::tiny();
            source.layers[0].specific.resize(2 * 1024 * 1024, 0x63);
            Document d(source);
            d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
            d.undo();
            const auto before = d.data;
            auto s = brsh_oracle::settings();
            s.mask_mode_raw = mode;
            watch::on = true;
            watch::large = watch::largest = 0;
            const auto r = entry ? execute_vector_brush_stroke(d, s, 0, brsh_click_oracle::rejected_gesture)
                                 : apply_vector_brush_stroke(d.data, s, 0, brsh_click_oracle::rejected_gesture);
            watch::on = false;
            check(!r.accepted && watch::large == 0 && modal_detail::data_same(d.data, before) && d.can_redo(),
                  "MaskMode outside0/1 rejects before owning capture and retains exact oldRedo");
        }
    for (int entry : {0, 1})
        for (int at : {0, 1, 2, 3, 4})
            for (bool fail : {false, true}) {
                if (!entry && at == 4)
                    continue;
                auto source = brsh_click_oracle::tiny();
                source.layers[0].specific.resize(2 * 1024 * 1024, 0x63);
                Document d(source);
                d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
                d.undo();
                const auto before = d.data;
                const auto generation = d.state_generation();
                const bool modified = d.modified();
                auto s = brsh_oracle::settings();
                s.mask_mode_raw = 1;
                std::stop_source stop;
                if (at == 0)
                    stop.request_stop();
                watch::on = true;
                watch::large = watch::largest = 0;
                watch::at = std::size_t(at);
                watch::stop = fail ? nullptr : &stop;
                watch::fail = fail;
                const auto r =
                    entry ? execute_vector_brush_stroke(d, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture, {},
                                                        stop.get_token())
                          : apply_vector_brush_stroke(d.data, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture,
                                                      {}, {}, stop.get_token());
                watch::on = watch::fail = false;
                watch::stop = nullptr;
                check(
                    !r.accepted && !r.history_recorded && (fail && at ? r.error.size() > 0 : r.cancelled) &&
                        modal_detail::data_same(d.data, before) && d.state_generation() == generation &&
                        d.modified() == modified && d.can_redo() && !d.can_undo(),
                    "MaskMode pre/capture/candidate/rollback stop or allocation failure preserves complete source/H/generation/history");
                if (at == 0)
                    check(watch::large == 0, "prestop owns no wire/material witness clone");
                d.redo();
                check(d.data.preview.back() == 7, "masked failed command retains actual oldRedo");
            }
}
inline void oversized_prefix() {
    for (int kind : {0, 1, 2})
        for (int entry : {0, 1}) {
            Document d(brsh_click_oracle::tiny());
            d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
            d.undo();
            auto& source = d.data;
            if (kind == 0) {
                auto a = decode_vector_paint_archive(source.layers[0]);
                for (int id = 1; id <= 4096; ++id) {
                    a.faces.push_back({id, {1, 1, brsh_click_oracle::black, -1}, {}});
                    a.regions[1].value.faces.push_back(id);
                }
                a.face_high_water[2] = 4096;
                source.layers[0].specific = encode_vector_paint_archive(a);
            } else if (kind == 1) {
                Writer w;
                w.i32(8193);
                for (int i = 0; i < 8193; ++i)
                    w.i32(0);
                w.i32(0);
                w.i32(0);
                source.layers[0].planes[0].specific = w.data;
            } else
                source.original = std::make_shared<const Bytes>(2ull * 1024 * 1024, 0);
            source.layers[0].specific.resize(2 * 1024 * 1024, 0x63);
            const auto before = d.data;
            auto s = brsh_oracle::settings();
            s.mask_mode_raw = 1;
            watch::on = watch::fail = true;
            watch::at = 1;
            watch::large = watch::largest = 0;
            const auto r =
                entry ? execute_vector_brush_stroke(d, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture)
                      : apply_vector_brush_stroke(d.data, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture);
            watch::on = watch::fail = false;
            check(!r.accepted && !r.error.empty() && watch::large >= 1 && modal_detail::data_same(d.data, before) &&
                      d.can_redo(),
                  "large inline witness overflow and allocation failure preserve the complete masked source");
            d.redo();
            check(d.data.preview.back() == 7, "oversized masked source preserves actual oldRedo");
        }
}
inline void late_history_stop() {
    for (bool redo : {false, true}) {
        const auto setup = [&] {
            Document d(brsh_click_oracle::tiny());
            if (redo) {
                d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
                d.undo();
            }
            return d;
        };
        auto baseline = setup();
        auto s = brsh_oracle::settings();
        s.mask_mode_raw = 1;
        watch::all = true;
        watch::seen = watch::stop_at = 0;
        const auto complete =
            execute_vector_brush_stroke(baseline, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture);
        watch::all = false;
        const auto allocations = watch::seen;
        check(complete.accepted && complete.history_recorded && allocations >= 5,
              "real opaque empty material MaskON copy/H/history completes while counting every owning allocation");
        for (std::size_t tail = 0; tail < 5; ++tail) {
            auto d = setup();
            const auto before = d.data;
            const auto generation = d.state_generation();
            const bool dirty = d.modified();
            std::stop_source stop;
            watch::seen = 0;
            watch::stop_at = allocations - tail;
            watch::stop = &stop;
            watch::all = true;
            const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, brsh_click_oracle::rejected_gesture, {},
                                                       stop.get_token());
            watch::all = false;
            watch::stop = nullptr;
            check(
                stop.stop_requested() && r.cancelled && !r.accepted && !r.history_recorded &&
                    modal_detail::data_same(d.data, before) && d.state_generation() == generation &&
                    d.modified() == dirty && !d.can_undo() && d.can_redo() == redo,
                "last five actual MaskON history allocations poll stop before any source/H/generation/history publication");
            if (redo) {
                d.redo();
                check(d.data.preview.back() == 7, "last allocation cancellation retains real oldRedo replay");
            }
        }
    }
}
inline int run() {
    policy_paths();
    crossing_paths();
    click_capture();
    public_exterior();
    opaque_empty();
    currency();
    rejection_and_stop();
    oversized_prefix();
    late_history_stop();
    return checks;
}
}  // namespace brsh_click_tests
