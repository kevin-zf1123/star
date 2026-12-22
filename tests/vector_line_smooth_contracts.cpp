#include "vector_raw_fixture.hpp"
#include "vector_load_expectations.hpp"
#include "retas/vector_line_smooth.hpp"
#include "retas/joint_line.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_joint_line_fixture.hpp"
#include "vector_joint_connect_fixture.hpp"
#include "../src/vector/edit/vector_line_smooth.hpp"
#include "../src/vector/edit/vector_line_smooth_command_kernel.hpp"
#include "../src/vector/geometry/vector_curve_math.hpp"
#include <iostream>
namespace {
using namespace retas;
using namespace vector_graph_detail;
int checks{};
void check(bool b, const char* msg) {
    ++checks;
    if (!b)
        throw std::runtime_error(msg);
}
DocumentData activated(const joint_oracle::Graph& g, int depth, unsigned family) {
    auto d = decode_cel(joint_oracle::fixture(g, depth, family));
    return d;
}
DocumentData expected_activated(const joint_oracle::Graph& g, int depth, unsigned family) {
    return retas_test::raw_vector_fixture::live_document(joint_oracle::fixture(g, depth, family));
}
joint_oracle::Graph variable_source() {
    return {{{0, 0, 0, {0}, {}}, {1, 64, 0, {0, 1}, {}}, {2, 256, 0, {1}, {}}},
            {{0, 0, 0x40000000, {}},
             {1, 0x3f000000, 0x40800000, {}},
             {2, 0x3f800000, 0x40c00000, {}},
             {3, 0, 0x41200000, {}},
             {4, 0x3f000000, 0x41400000, {}},
             {5, 0x3f800000, 0x41600000, {}}},
            {{0, 0, 1, 32, 0, 0, {0, 1, 2}, {}}, {1, 1, 2, 160, 0, 0, {3, 4, 5}, {}}},
            {{0, {0, 1}, 0, 0, {0, 0, 257, 1}, {-160, -224, 481, 225}, {}}},
            {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {-160, -224, 481, 225}, {}}},
            {2, 5, 1, 0, -1, 0},
            {{{0, 1, 2}, {0}, {0}}}};
}
joint_oracle::Graph variable_expected() {
    return {{{0, 0, 0, {1}, {}}, {2, 256, 0, {1}, {}}},
            {{3, 0, 0x40000000, {}},
             {5, 0x3e800000, 0x40c00000, {}},
             {6, 0x3f200000, 0x41400000, {}},
             {7, 0x3f800000, 0x41600000, {}}},
            {{1, 0, 2, 64, 0, 0, {3, 5, 6, 7}, {}}},
            {{0, {1}, 0, 0, {0, 0, 257, 1}, {-224, -224, 481, 225}, {}}},
            {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {-224, -224, 481, 225}, {}}},
            {2, 7, 1, 0, -1, 0},
            {{{0, 2}, {0}, {0}}}};
}
void joint_scope() {
    const auto& c = joint_oracle::cases.front();
    auto wanted = c.expected;
    wanted.vertices = {{0, 0, 128, {1}, {160}}, {3, 320, 128, {1}, {163}}};
    wanted.subs = {{1, 0, 3, 160, 128, 0, {}, {177}}};
    wanted.models = {{0, {1}, 0, 2, {0, 128, 321, 129}, {-16, 112, 337, 145}, {192}}};
    wanted.lines[0].members = {{0, 1}};
    wanted.planes = {{{0, 3}, {0}, {0}}};
    wanted.high_water[3] = 0;
    auto masked = c.expected;
    for (auto& m : masked.models)
        m.flags = 2;
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (bool sparse : {false, true}) {
                Document d(decode_cel(joint_oracle::fixture(c.source, depth, family)));
                const auto before = encode_cel(d.data),
                           expected = encode_cel(retas_test::raw_vector_fixture::live_document(
                               joint_oracle::fixture(sparse ? masked : wanted, depth, family)));
                JointLineSettings s;
                s.gather_vector_edge = 1;
                s.smooth_line = 1;
                BinaryMask mask(64, 64);
                mask.set(8, 8);
                mask.set(12, 8);
                const auto r = execute_joint_line(d, s, false, c.roi, sparse ? &mask : nullptr);
                if (!r.handled)
                    std::cerr << r.error << '\n';
                check(r.handled && r.performed && r.history_recorded && r.dirty == Rect{-1, 7, 23, 3},
                      "Joint Gather+Smooth uses actual owned history and old/new scope damage");
                check(encode_cel(d.data) == expected,
                      "J1/J2 exact independent sparse full CEL topology flags materials and H");
                check(encode_cel(decode_cel(expected)) == retas_test::load_expectation::file(expected),
                      "J1/J2 CEL reopen preserves reciprocal native ownership");
                d.undo();
                check(encode_cel(d.data) == before, "Joint smoothing Undo restores all six pools and owner lists");
                d.redo();
                check(encode_cel(d.data) == expected, "Joint smoothing Redo restores complete smoothed graph");
            }
}
void ordinary_joint() {
    const auto& c = ordinary_oracle::cases.front();
    auto expected = c.expected;
    expected.vertices = {{0, 0, 128, {3}, {160}}, {3, 512, 128, {3}, {163}}};
    expected.subs = {{3, 0, 3, 256, 128, 0, {}, {}}};
    expected.models = {{0, {3}, 2, 2, {0, 128, 513, 129}, {-16, 112, 529, 145}, {192}}};
    expected.lines[0].members = {{0, 1}};
    expected.planes = {{{0, 3}, {0}, {2}}};
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u}) {
            Document d(decode_cel(joint_oracle::fixture(c.source, depth, family)));
            const auto before = encode_cel(d.data), wanted = encode_cel(retas_test::raw_vector_fixture::live_document(
                                                        joint_oracle::fixture(expected, depth, family)));
            JointLineSettings settings;
            settings.smooth_line = 1;
            const auto r = execute_joint_line(d, settings, false, c.roi);
            if (!r.handled)
                std::cerr << r.error << '\n';
            check(r.handled && r.performed && r.history_recorded && r.dirty == c.dirty,
                  "ordinary A actually consumes scoped contour Smooth and owns the shared transaction");
            check(encode_cel(d.data) == wanted,
                  "ordinary A+Smooth retains right sparse SC3 left MC0 and original source material with native H3");
            d.undo();
            check(encode_cel(d.data) == before, "ordinary Join and contour smoothing share one Undo boundary");
            d.redo();
            check(encode_cel(d.data) == wanted, "ordinary Join and contour smoothing share one Redo boundary");
        }
}
void standalone() {
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (int selector : {0, 2}) {
                Document d(activated(variable_source(), depth, family));
                const auto before = encode_cel(d.data),
                           expected = encode_cel(expected_activated(variable_expected(), depth, family));
                VectorLineSmoothSettings s{1, selector, true, false};
                const auto r = execute_vector_line_smooth(d, s);
                if (!r.handled)
                    std::cerr << r.error << '\n';
                check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.processed_lines == 1 &&
                          r.dirty == Rect{-15, -15, 47, 31},
                      "S1 actual standalone writer/pruner and processed history");
                check(encode_cel(d.data) == expected,
                      "S1 independent widths retained right SC identities sparse H7 caches and material");
                check(encode_cel(decode_cel(expected)) == retas_test::load_expectation::file(expected),
                      "S1 reciprocal width ownership reopens");
                d.undo();
                check(encode_cel(d.data) == before, "S1 Undo restores raw width knots and Vertex identity");
                d.redo();
                check(encode_cel(d.data) == expected, "S1 Redo restores complete fixed literal graph");
            }
}
void reverse_leaf() {
    auto g = variable_source();
    g.models[0].subs = {0};
    g.models[0].flags = 3 | 4 | 0x20;
    g.lines[0].members = {{0, 0}};
    g.subs.resize(1);
    g.subs[0].b = 2;
    g.subs[0].x = 128;
    g.subs[0].scales = {0, 1, 2};
    g.scales = {{0, 0, 0x40000000, {}}, {1, 0x3e800000, 0x40400000, {}}, {2, 0x3f800000, 0x40a00000, {}}};
    g.vertices = {{0, 0, 0, {0}, {}}, {2, 256, 0, {0}, {}}};
    g.planes = {{{0, 2}, {0}, {0}}};
    g.high_water[1] = 2;
    g.high_water[2] = 0;
    auto d = activated(g, 32, 0x22100000);
    auto a = decode_vector_line_archive(d.layers[0]);
    a.models[0].value.crosspoints = {0, 1};
    a.crosspoints = {{0, {}, {}}, {1, {}, {}}};
    a.high_water[4] = 1;
    a.crosspoints[0].value.words = {1, 0, 0x3e800000, 0x7fc01234, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19};
    a.crosspoints[1].value.words = {1, 1, 0x3f000000, 0x3f400000, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29};
    const auto old = a.crosspoints;
    std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
    Editor e(a, nullptr, d.layers[0], 0, wire, nodes, refs, storage, work, {});
    check(!vector_smooth_detail::corner(e, 0, 1, false, Scope::rectangle({999, 999, 1000, 1000})),
          "single-MC corner returns false despite persisted representation writes");
    check(e.model(0).flags == (2 | 8 | 0x10) && e.line(0).members[0].selector == 1 &&
              e.model(0).crosspoints == std::array<int, 2>{1, 0},
          "physical reversal clears linear first and swaps side flags and CP pointers");
    check(e.sub(0).vertex_a == 2 && e.sub(0).vertex_b == 0 && e.sub(0).control_x == 128 &&
              e.sub(0).scales == std::vector<int>{0, 1, 2},
          "reverse keeps SC and ordered Scale node identity and stored control");
    check(e.value(a.scales, 0).scale_bits == 0x40a00000 && e.value(a.scales, 1).parameter_bits == 0x3f400000 &&
              e.value(a.scales, 2).scale_bits == 0x40000000,
          "reverse mirrors raw width values and complements t without relinking nodes");
    check(e.value(a.crosspoints, 0).words[2] == 0x3f400000 && e.value(a.crosspoints, 0).words[3] == 0x7fc01234 &&
              e.value(a.crosspoints, 1).words[2] == 0x3f000000 && e.value(a.crosspoints, 1).words[3] == 0x3e800000,
          "reverse complements only active kind1 trims, preserves inactive NaN word");
    for (int cp = 0; cp < 2; ++cp)
        for (int i = 4; i < 14; ++i)
            check(e.value(a.crosspoints, cp).words[i] == old[std::size_t(cp)].value.words[i],
                  "reverse keeps stored CP point words unchanged");
    check(e.vertex(0).subcurves == std::vector<int>{0} && e.vertex(2).subcurves == std::vector<int>{0},
          "reverse preserves incidence order");
    e.line(0).members[0].selector = 2;
    const auto unchanged = encode_vector_line_archive(a);
    check(!vector_smooth_detail::corner(e, 0, 1, true, {}) && e.line(0).members[0].selector == 2 &&
              encode_vector_line_archive(a) == unchanged,
          "nonzero raw member selector2 is preserved without physical reversal");
}
void no_delta_and_gates() {
    auto g = joint_oracle::cases[5].source;
    g.subs[0].y = 0;
    g.models[0].flags = 3;
    g.models[0].center = {0, 0, 257, 1};
    g.models[0].stroke = g.lines[0].bounds = {-16, -16, 273, 17};
    for (unsigned family : {0x22100000u, 0x24400000u}) {
        Document d(activated(g, 32, family));
        const auto before = encode_cel(d.data);
        VectorLineSmoothSettings s{1, 0, false, false};
        const auto r = execute_vector_line_smooth(d, s);
        check(r.handled && r.performed && !r.storage_changed && r.history_recorded && encode_cel(d.data) == before,
              "eligible linear fixed single SC owns Smooth history without geometric delta");
        d.undo();
        check(encode_cel(d.data) == before, "no-delta processing still has reversible history");
        d = Document(activated(g, 32, family));
        const auto miss = execute_vector_line_smooth(d, {1, 1, true, false}, Rect{40, 40, 1, 1});
        check(miss.handled && !miss.performed && !d.can_undo() && encode_cel(d.data) == before,
              "WholeLine does not bypass outer saved LC scope gate");
        d = Document(activated(g, 32, family));
        const auto marked = execute_vector_line_smooth(d, {1, 0, true, true});
        check(marked.handled && !marked.performed && !d.can_undo(),
              "marked outer policy excludes unmarked LC independent of WholeLine");
        auto a = decode_vector_line_archive(d.data.layers[0]);
        a.models[0].value.flags |= 0x10000;
        d.data.layers[0].specific = encode_vector_line_archive(a);
        const auto admitted = execute_vector_line_smooth(d, {1, 0, false, true}, Rect{40, 40, 1, 1});
        check(admitted.performed && admitted.history_recorded,
              "marked outer admits bit10000 independently of geometric scope");
    }
    Document d(activated(variable_source(), 32, 0x22100000));
    const auto before = encode_cel(d.data);
    std::stop_source stop;
    stop.request_stop();
    const auto cancelled = execute_vector_line_smooth(d, {1, 0, true, false}, {}, nullptr, stop.get_token());
    check(cancelled.cancelled && !cancelled.performed && !d.can_undo() && encode_cel(d.data) == before,
          "Smooth cancellation leaves all source pools and history atomic");
    const auto level = execute_vector_line_smooth(d, {725, 0, true, false});
    check(!level.handled && !level.performed && !d.can_undo() && encode_cel(d.data) == before,
          "overflowing raw level thresholds reject atomically");
    auto a = decode_vector_line_archive(d.data.layers[0]);
    a.subcurves[0].value.scales.clear();
    d.data.layers[0].specific = encode_vector_line_archive(a);
    const auto bad_before = encode_cel(d.data);
    const auto bad = execute_vector_line_smooth(d, {0, 0, true, false});
    check(!bad.handled && !bad.performed && !d.can_undo() && encode_cel(d.data) == bad_before,
          "unsafe activated empty prune width list rejects without partial publication");
}
void platform_smooth_geometry() {
    auto g = variable_source();
    g.vertices = {{0, 128, 128, {0}, {}}, {1, 152, 131, {0, 1}, {}}, {2, 176, 128, {1}, {}}};
    g.subs = {{0, 0, 1, 152, 152, 0, {}, {}}, {1, 1, 2, 152, 152, 0, {}, {}}};
    g.models = {{0, {0, 1}, 0, 2, {128, 128, 177, 153}, {112, 112, 193, 169}, {}}};
    g.lines[0].bounds = {112, 112, 193, 169};
    g.scales.clear();
    g.planes = {{{0, 1, 2}, {0}, {0}}};
    g.high_water[1] = -1;
    g.high_water[2] = 1;
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto d = activated(g, 32, 0x22100000);
        d.dga = true;
        Document doc(std::move(d));
        LineSmoothToolSettings tool;
        tool.smooth_level = 2;
        tool.whole_line = 1;
        const auto result = execute_stylos_line_smooth(doc, tool, {0, 0, 16, 16}, nullptr, {}, {}, platform);
        check(result.performed && result.history_recorded, "right-angle tangent gesture must publish");
        const auto graph = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        const bool mac = platform == StylosInputPlatform::MacI386;
        check(graph.models.size() == 1 && graph.subcurves.size() == (mac ? 1 : 4),
              "native heading changes fitted curve subdivision");
        const std::vector<std::array<int, 2>> expected =
            mac ? std::vector<std::array<int, 2>>{{152, 131}}
                : std::vector<std::array<int, 2>>{{134, 134}, {146, 140}, {158, 140}, {170, 134}};
        std::vector<std::array<int, 2>> controls;
        for (int id : graph.models.front().value.subcurves) {
            const auto i = std::ranges::find(graph.subcurves, id, &VectorPoolRecord<VectorSubcurve>::index);
            controls.push_back({i->value.control_x, i->value.control_y});
        }
        check(controls == expected, "stored smooth-curve control points differ from native values");
    }
}
void platform_merged_width() {
    auto g = variable_source();
    g.vertices = {{0, 128, 128, {0}, {}}, {1, 192, 128, {0, 1}, {}}, {2, 320, 128, {1}, {}}};
    g.subs = {{0, 0, 1, 160, 128, 0, {0, 1}, {}}, {1, 1, 2, 256, 128, 0, {2, 3, 4}, {}}};
    g.models = {{0, {0, 1}, 0, 0, {128, 128, 321, 129}, {112, 112, 337, 145}, {}}};
    g.lines[0].bounds = {112, 112, 337, 145};
    g.scales = {{0, 0, 0x3f000000, {}},
                {1, 0x3f800000, 0x3f4ccccd, {}},
                {2, 0, 0x3f4ccccd, {}},
                {3, std::bit_cast<unsigned>(.49f), std::bit_cast<unsigned>(.65f), {}},
                {4, 0x3f800000, std::bit_cast<unsigned>(.9f), {}}};
    g.planes = {{{0, 1, 2}, {0}, {0}}};
    g.high_water[1] = 4;
    g.high_water[2] = 1;
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto data = activated(g, 32, 0x22100000);
        data.dga = true;
        Document doc(std::move(data));
        LineSmoothToolSettings tool;
        tool.smooth_level = 1;
        tool.whole_line = 1;
        auto edit = execute_stylos_line_smooth(doc, tool, {0, 0, 32, 16}, nullptr, {}, {}, profile);
        check(edit.performed, "Smooth must merge the two varying-width subcurves");
        const auto merged = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        const unsigned expected = profile == StylosInputPlatform::Win32 ? 0x3f28f5c3 : 0x3f28f5c2;
        check(merged.subcurves.size() == 1 && std::ranges::any_of(merged.scales,
                                                                  [&](const auto& node) {
                                                                      return node.value.parameter_bits == expected &&
                                                                             node.value.scale_bits ==
                                                                                 std::bit_cast<unsigned>(.65f);
                                                                  }),
              "native precision moves the original width key onto the merged curve");
    }
}
void platform_prune() {
    auto g = variable_source();
    g.vertices = {{0, 16, 128, {0}, {}}, {2, 86, 128, {0}, {}}};
    g.subs = {{0, 0, 2, 51, 128, 0, {0, 1, 2, 3}, {}}};
    g.models = {{0, {0}, 0, 0, {16, 128, 87, 129}, {0, 112, 103, 145}, {}}};
    g.lines[0].bounds = {0, 112, 103, 145};
    g.scales = {{0, 0, 0x3f800000, {}},
                {1, 0x3d4ccccd, 0x3f000000, {}},
                {2, 0x3f6a0ea1, 0x3f400000, {}},
                {3, 0x3f800000, 0x3f800000, {}}};
    g.planes = {{{0, 2}, {0}, {0}}};
    g.high_water[1] = 3;
    g.high_water[2] = 0;
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto d = activated(g, 32, 0x22100000);
        d.dga = true;
        Document doc(std::move(d));
        LineSmoothToolSettings tool;
        tool.smooth_level = 1;
        tool.whole_line = 1;
        const auto result = execute_stylos_line_smooth(doc, tool, {0, 0, 16, 16}, nullptr, {}, {}, profile);
        check(result.performed && result.history_recorded, "drawing Smooth binds the width-pruning gesture");
        auto archive = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        const auto expected =
            profile == StylosInputPlatform::MacI386 ? std::vector<int>{0, 2, 3} : std::vector<int>{0, 1, 2, 3};
        check(record(archive.subcurves, 0).value.scales == expected,
              "native squared-distance threshold keeps the correct width nodes");
    }
}
void prune_boundaries() {
    for (int length : {127, 128}) {
        auto g = variable_source();
        g.vertices = {{0, 0, 0, {0}, {}}, {2, length, 0, {0}, {}}};
        g.subs = {{0, 0, 2, 64, 0, 0, {0, 1, 2, 3}, {}}};
        g.models = {{0, {0}, 0, 1, {0, 0, length + 1, 1}, {-16, -16, length + 17, 17}, {}}};
        g.lines[0].bounds = {-16, -16, length + 17, 17};
        g.scales = {{0, 0, 0x3f800000, {}},
                    {1, 0x3e800000, 0x3f800000, {}},
                    {2, 0x3f000000, 0x3f800000, {}},
                    {3, 0x3f800000, 0x3f800000, {}}};
        g.planes = {{{0, 2}, {0}, {0}}};
        g.high_water[1] = 3;
        g.high_water[2] = 0;
        Document d(activated(g, 32, 0x22100000));
        const auto r = execute_vector_line_smooth(d, {1, 0, true, false});
        check(r.handled && r.performed,
              "single linear variable width chain runs pruner without iterative curve fitting");
        auto a = decode_vector_line_archive(d.data.layers[0]);
        check(
            record(a.subcurves, 0).value.scales ==
                (length == 127 ? std::vector<int>{0, 2, 3} : std::vector<int>{0, 1, 2, 3}),
            "pruner retains exact squared4096 equality and removes only strictly shorter predecessor-successor middle");
        check(a.high_water[1] == 3, "pruner releases interior pool slot without silently recomputing native H");
    }
    auto g = joint_oracle::cases.front().expected;
    g.models[0].flags = 1;
    g.models[1].flags = 3;
    g.subs[0].scales = {0, 1};
    g.subs[1].scales = {2, 3, 4};
    g.scales = {{0, 0, 0x3f800000, {}},
                {1, 0x3f800000, 0x3f800000, {}},
                {2, 0, 0x40000000, {}},
                {3, 0x3f000000, 0x40400000, {}},
                {4, 0x3f800000, 0x40800000, {}}};
    g.high_water[1] = 4;
    Document d(activated(g, 32, 0x22100000));
    const auto r = execute_vector_line_smooth(d, {4, 0, true, false});
    check(r.handled && r.performed,
          "first variable MC activates LC-wide prune including later fixed MC dormant widths");
    auto a = decode_vector_line_archive(d.data.layers[0]);
    check(record(a.subcurves, 1).value.scales == std::vector<int>{2, 4} &&
              record(a.scales, 2).value.scale_bits == 0x40000000 && record(a.scales, 4).value.scale_bits == 0x40800000,
          "native first-MC-only prune gate removes dormant middle but preserves endpoint raw values");
    g.models[0].flags = 3;
    d = Document(activated(g, 32, 0x22100000));
    const auto skipped = execute_vector_line_smooth(d, {4, 0, true, false});
    a = decode_vector_line_archive(d.data.layers[0]);
    check(skipped.performed && record(a.subcurves, 1).value.scales == std::vector<int>{2, 3, 4},
          "first fixed MC skips pruning the entire LC");
}
void corner_fixed_mismatch() {
    auto g = joint_oracle::cases.front().expected;
    g.models[0].flags = 2;
    g.models[1].flags = 0;
    auto d = activated(g, 32, 0x22100000);
    auto a = decode_vector_line_archive(d.layers[0]);
    a.models[0].value.crosspoints = {0, 1};
    a.models[1].value.crosspoints = {2, 3};
    for (int i = 0; i < 4; ++i)
        a.crosspoints.push_back({i, {}, {}});
    a.high_water[4] = 3;
    std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
    Editor e(a, nullptr, d.layers[0], 0, wire, nodes, refs, storage, work, {});
    check(vector_smooth_detail::corner(e, 0, 1, true, {}),
          "accepted corner physically coalesces adjacent MCs before unconditional span write");
    check(e.model(0).flags == 2 && e.model(0).subcurves == std::vector<int>{1} &&
              e.sub(1).scales == std::vector<int>{2, 3},
          "fixed-mode mismatch sets fixed bit and activates both empty SCs before left writer release");
    check(a.scales.size() == 2 && a.high_water[1] == 3 && e.value(a.scales, 2).parameter_bits == 0 &&
              e.value(a.scales, 3).parameter_bits == 0x3f800000,
          "fixed writer skips remap and preserves newly activated right node IDs and native H3");
    check(e.model(0).crosspoints == std::array<int, 2>{0, 3} && a.crosspoints.size() == 2 &&
              a.crosspoints[0].index == 0 && a.crosspoints[1].index == 3 && a.high_water[4] == 3,
          "coalescer releases old left end CP and right start CP while transferring original right end identity");
    check(e.sub(1).vertex_a == 0 && e.sub(1).vertex_b == 3 && e.sub(1).control_x == 160 &&
              e.owner.vertices == std::vector<int>{0, 3},
          "right SC survives and native span writer releases both joint incidences without welding outer identities");
}
void shared_cp_rollback() {
    auto g = joint_oracle::cases.front().expected;
    g.models[0].flags = 2;
    g.models[1].flags = 0;
    auto original = activated(g, 32, 0x22100000);
    auto a = decode_vector_line_archive(original.layers[0]);
    a.models[0].value.crosspoints = {0, 1};
    a.models[1].value.crosspoints = {0, 3};
    for (int i : {0, 1, 3})
        a.crosspoints.push_back({i, {}, {}});
    a.high_water[4] = 3;
    original.layers[0].specific = encode_vector_line_archive(a);
    const auto before = encode_cel(original);
    const auto high = original.layers[0].runtime_vector_high_water;
    Document d(original);
    const auto r = execute_vector_line_smooth(d, {0, 1, true, false});
    check(!r.handled && !r.performed && !r.history_recorded && !d.can_undo() &&
              r.error.find("shared CP") != std::string::npos,
          "released right MC CP shared with survivor rejects before candidate publication");
    check(encode_cel(d.data) == before && d.data.layers[0].runtime_vector_high_water == high,
          "shared CP rejection restores owner lists all pools runtime H and history");
    const auto direct = apply_vector_line_smooth(original, {0, 1, true, false});
    check(!direct.handled && !direct.performed && encode_cel(original) == before &&
              original.layers[0].runtime_vector_high_water == high,
          "direct Smooth also atomically rejects erased-owner shared CP rather than reusing survivor identity");
    std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
    Editor e(a, nullptr, d.data.layers[0], 0, wire, nodes, refs, storage, work, {});
    bool rejected{};
    try {
        vector_smooth_detail::corner(e, 0, 1, true, {});
    } catch (const std::invalid_argument& ex) {
        rejected = std::string_view(ex.what()).find("shared CP") != std::string_view::npos;
    }
    check(rejected && e.model(0).crosspoints[0] == 0 &&
              std::ranges::find(a.crosspoints, 0, &VectorPoolRecord<VectorCrosspoint>::index) != a.crosspoints.end(),
          "internal corner rejects and retains foreign survivor CP instead of returning dangling ownership");
}
void closed_corner() {
    const joint_oracle::Graph source{
        {{0, 0, 0, {0, 1, 2}, {}}, {1, 128, 0, {0, 1}, {}}, {2, 256, 0, {2}, {}}},
        {},
        {{0, 0, 1, 64, 0, 0, {}, {}}, {1, 1, 0, 64, 0, 0, {}, {}}, {2, 0, 2, 128, 0, 1, {}, {}}},
        {{0, {0, 1}, 0, 3, {0, 0, 129, 1}, {-16, -16, 145, 17}, {}},
         {1, {2}, 0, 3, {0, 0, 257, 1}, {-16, -16, 273, 17}, {}}},
        {{0, {{0, 1}, {1, 1}}, 0x41800000, 0x123400000000ffffull, {-16, -16, 273, 17}, {}}},
        {2, -1, 2, 1, -1, 0},
        {{{0, 1, 2}, {0, 1}, {0}}}};
    const joint_oracle::Graph expected{
        {{0, 0, 0, {0, 4}, {}}, {1, 128, 0, {0, 1}, {}}, {2, 32, 0, {1, 2}, {}}, {3, 8, 0, {2, 4}, {}}},
        {},
        {{0, 0, 1, 64, 0, 2, {}, {}},
         {1, 1, 2, 64, 0, 1, {}, {}},
         {2, 2, 3, 16, 0, 1, {}, {}},
         {4, 3, 0, 4, 0, 1, {}, {}}},
        {{1, {1, 2, 4}, 0, 2, {0, 0, 129, 1}, {-16, -16, 145, 17}, {}},
         {2, {0}, 0, 2, {0, 0, 129, 1}, {-16, -16, 145, 17}, {}}},
        {{0, {{1, 1}, {2, 1}}, 0x41800000, 0x123400000000ffffull, {-16, -16, 145, 17}, {}}},
        {3, -1, 4, 2, -1, 0},
        {{{0, 1, 2, 3}, {1, 2}, {0}}}};
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u}) {
            Document d(activated(source, depth, family));
            const auto before = encode_cel(d.data), wanted = encode_cel(expected_activated(expected, depth, family));
            const auto r = execute_vector_line_smooth(d, {0, 1, true, false});
            if (!r.handled)
                std::cerr << r.error << '\n';
            check(r.handled && r.performed && r.history_recorded && r.dirty == Rect{-2, -2, 21, 5},
                  "closed left MC corner accepts pre-captured nonadjacent pair after native double reversal");
            check(
                encode_cel(d.data) == wanted,
                "closed corner exact sparse normalizer subdivision acute MC partition incidence order material and H");
            check(encode_cel(decode_cel(wanted)) == retas_test::load_expectation::file(wanted),
                  "closed corner post-normalizer graph reopens with reciprocal ownership");
            d.undo();
            check(encode_cel(d.data) == before, "closed Smooth Undo restores original closed MC and peer");
            d.redo();
            check(encode_cel(d.data) == wanted, "closed Smooth Redo restores independent fixed literal");
        }
}
void distant_tangent_candidate() {
    const joint_oracle::Graph source{
        {{0, -50000000, 0, {0}, {}}, {1, 0, 0, {0, 1}, {}}, {2, 50000000, 0, {1}, {}}},
        {},
        {{0, 0, 1, -49999999, 1, 0, {}, {}}, {1, 1, 2, 49999990, -11, 1, {}, {}}},
        {{0, {0}, 0, 3, {-50000000, 0, 1, 1}, {-50000016, -16, 17, 17}, {}},
         {1, {1}, 0, 3, {0, 0, 50000001, 1}, {-16, -16, 50000017, 17}, {}}},
        {{0, {{0, 1}, {1, 1}}, 0x41800000, 0x123400000000ffffull, {-50000016, -16, 50000017, 17}, {}}},
        {2, -1, 1, 1, -1, 0},
        {{{0, 1, 2}, {0, 1}, {0}}}};
    const joint_oracle::Graph expected{
        {{0, -50000000, 0, {1}, {}}, {2, 50000000, 0, {1}, {}}},
        {},
        {{1, 0, 2, 0, 0, 0, {}, {}}},
        {{0, {1}, 0, 2, {-50000000, 0, 50000001, 1}, {-50000016, -16, 50000017, 17}, {}}},
        {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {-50000016, -16, 50000017, 17}, {}}},
        {2, -1, 1, 0, -1, 0},
        {{{0, 2}, {0}, {0}}}};
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u}) {
            Document d(activated(source, depth, family));
            const auto before = d.data.layers[0].specific, before_plane = d.data.layers[0].planes[0].specific;
            const auto wanted = expected_activated(expected, depth, family);
            const auto r = execute_vector_line_smooth(d, {0, 1, true, false});
            if (!r.handled)
                std::cerr << r.error << '\n';
            check(
                r.handled && r.performed && r.history_recorded && r.dirty == Rect{-3125002, -2, 6250005, 5},
                "native signed32 tangent candidate beyond fresh Curve raw limit is rejected by solver distance instead of aborting");
            check(
                d.data.layers[0].specific == wanted.layers[0].specific &&
                    d.data.layers[0].planes[0].specific == wanted.layers[0].planes[0].specific,
                "out-of-persistent-domain temporary candidate preserves bounded stored J and exact native pool/material graph");
            d.undo();
            check(d.data.layers[0].specific == before && d.data.layers[0].planes[0].specific == before_plane,
                  "temporary tangent candidate discard participates in one atomic Undo");
            d.redo();
            check(d.data.layers[0].specific == wanted.layers[0].specific &&
                      d.data.layers[0].planes[0].specific == wanted.layers[0].planes[0].specific,
                  "temporary tangent candidate discard Redo preserves stored control");
        }
}
void zero_saved_damage_history() {
    const joint_oracle::Graph source{{{0, 0, 0, {0}, {}}, {1, 1, 0, {0}, {}}},
                                     {},
                                     {{0, 0, 1, 0, 0, 0, {}, {}}},
                                     {{0, {0}, 0, 3, {0, 0, 2, 1}, {-16, -16, 18, 17}, {}}},
                                     {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {0, 0, 0, 0}, {}}},
                                     {1, -1, 0, 0, -1, 0},
                                     {{{0, 1}, {0}, {0}}}};
    const joint_oracle::Graph expected{{}, {}, {}, {}, {}, {1, -1, -1, -1, -1, -1}, {{{}, {}, {}}}};
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u}) {
            Document d(activated(source, depth, family));
            const auto before = encode_cel(d.data), wanted = encode_cel(expected_activated(expected, depth, family));
            const auto r = execute_vector_line_smooth(d, {0, 0, true, false});
            check(r.handled && r.performed && r.storage_changed && r.history_recorded && d.can_undo() &&
                      r.dirty == Rect{-1, -1, 3, 3},
                  "native VecDraw inflates even empty raw damage before processed deletion history");
            check(
                encode_cel(d.data) == wanted,
                "degenerate Smooth deletion preserves native dead-high Vertex H1 and releases SC MC LC pools and owner lists");
            d.undo();
            check(encode_cel(d.data) == before, "zero-damage degenerate deletion Undo restores complete source graph");
            d.redo();
            check(encode_cel(d.data) == wanted,
                  "zero-damage degenerate deletion Redo restores exact empty sparse graph");
        }
}
void negative_fractional_damage() {
    auto source = joint_oracle::Graph{{{0, 0, 0, {0}, {}}, {1, 1, 0, {0}, {}}},
                                      {},
                                      {{0, 0, 1, 0, 0, 0, {}, {}}},
                                      {{0, {0}, 0, 3, {0, 0, 2, 1}, {-16, -16, 18, 17}, {}}},
                                      {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {-17, -17, 17, 17}, {}}},
                                      {1, -1, 0, 0, -1, 0},
                                      {{{0, 1}, {0}, {0}}}};
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u}) {
            Document d(activated(source, depth, family));
            const auto before = encode_cel(d.data);
            const auto r = execute_vector_line_smooth(d, {0, 0, true, false});
            check(
                r.handled && r.performed && r.history_recorded && r.dirty == Rect{-2, -2, 5, 5},
                "VecDraw raw[-17,-17,17,17] expands to[-33,-33,33,33] then truncates negative fractional edges toward zero");
            check(decode_vector_line_archive(d.data.layers[0]).lines.empty(),
                  "fractional old saved damage survives the complete native degenerate graph deletion");
            d.undo();
            check(encode_cel(d.data) == before, "truncated public damage does not alter raw source restoration");
        }
}
void activation_gates() {
    for (unsigned alias : {0x21210001u, 0x21220001u})
        for (int raw : {0, 1, -9, INT32_MIN}) {
            Document d(activated(variable_source(), 32, 0x22100000));
            auto& p = d.data.layers[0].planes[0];
            p.family = alias;
            p.common.flags[0] = 1;
            p.common.flags[3] = raw;
            p.common.opacity_mode = 4;
            d.data.layers[0].common.flags[0] = 1;
            d.data.layers[0].common.opacity_mode = 4;
            const auto r = execute_vector_line_smooth(d, {1, 0, true, false});
            check(
                r.handled && r.performed && r.history_recorded,
                "local native activation consumes visible/marked plane fields independently of busy flags3 and opacity");
        }
    for (int gate : {1, 2}) {
        Document d(activated(variable_source(), 32, 0x22100000));
        d.data.layers[0].planes[0].common.flags[std::size_t(gate)] = 0;
        const auto before = encode_cel(d.data);
        const auto r = execute_vector_line_smooth(d, {1, 0, true, false});
        check(r.handled && !r.performed && !d.can_undo() && encode_cel(d.data) == before,
              "either native visible or marked target field clear yields atomic no processing");
    }
    Document d(activated(variable_source(), 32, 0x22100000));
    d.data.layers[0].planes[0].family = 0x21110001;
    Writer pure_owner;
    joint_oracle::refs(pure_owner, {0});
    d.data.layers[0].planes[0].specific = pure_owner.data;
    const auto before = encode_cel(d.data);
    const auto pure = execute_vector_line_smooth(d, {1, 0, true, false});
    check(pure.handled && !pure.performed && !d.can_undo() && encode_cel(d.data) == before,
          "generic pure Line geometry peer is outside actual VertLine Smooth RTTI");
}
void captured_scope() {
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
        auto d = activated(variable_source(), 32, 0x22100000), expected = d;
        RegionSelection selection;
        selection.state = state;
        selection.bounds = {INT32_MIN, INT32_MAX, -1, -1};
        selection.origin = {INT32_MIN, INT32_MAX};
        selection.carrier_size = {-1, -1};
        const VectorLineSmoothSettings settings{1, 0, true, false};
        const auto reference = apply_vector_line_smooth(expected, settings);
        const auto r = vector_smooth_detail::apply_command_scope(d, settings, selection);
        check(r.handled && r.performed && !r.history_recorded && r.dirty == reference.dirty &&
                  encode_cel(d) == encode_cel(expected),
              "captured states0/1 reset Scope without reading stale bounds origin mask or carrier metadata");
    }
    {
        auto d = activated(variable_source(), 32, 0x22100000);
        d.layers[0].common.x = 100;
        d.layers[0].common.y = 50;
        auto expected = d;
        RegionSelection selection;
        selection.state = SelectionLayerState::Rectangle;
        selection.bounds = {-5, -3, 32, 6};
        selection.origin = {105, 53};
        const VectorLineSmoothSettings settings{1, 0, true, false};
        const auto reference = apply_vector_line_smooth(expected, settings, Rect{0, 0, 32, 6});
        const auto r = vector_smooth_detail::apply_command_scope(d, settings, selection);
        check(r.handled && r.performed && r.dirty == reference.dirty && encode_cel(d) == encode_cel(expected),
              "captured rectangle edges use selection origin minus current owner origin in exact raw16 coordinates");
    }
    for (auto state : {SelectionLayerState::Mask, SelectionLayerState::VectorIndicated}) {
        auto source = joint_oracle::cases.front().expected, expected = source;
        for (auto& m : expected.models)
            m.flags = 2;
        auto d = activated(source, 32, 0x22100000), wanted = expected_activated(expected, 32, 0x22100000);
        d.layers[0].common.x = wanted.layers[0].common.x = 100;
        d.layers[0].common.y = wanted.layers[0].common.y = 50;
        auto mask = std::make_shared<BinaryMask>(16, 16);
        mask->set(7, 7);
        mask->set(11, 7);
        RegionSelection selection;
        selection.state = state;
        selection.bounds = {0, 0, 16, 16};
        selection.origin = {101, 51};
        selection.mask = mask;
        selection.carrier_size = {16, 16};
        const auto r = vector_smooth_detail::apply_command_scope(d, {0, 1, false, false}, selection);
        check(r.handled && r.performed && !r.history_recorded && r.dirty == Rect{-2, 6, 25, 5},
              "captured small physical carrier maps into owner coordinates without owner-sized mask restriction");
        check(encode_cel(d) == encode_cel(wanted),
              "actual immutable mask holes reject shared corner while allowing pre-pass representation changes");
        check(mask->width() == 16 && mask->height() == 16 && mask->test(7, 7) && mask->test(11, 7) && !mask->test(9, 7),
              "captured mask carrier dimensions and original sparse bits remain unchanged");
        selection.mask.reset();
        const auto before = encode_cel(d);
        const auto bad = vector_smooth_detail::apply_command_scope(d, {0, 1, false, false}, selection);
        check(!bad.handled && !bad.performed && encode_cel(d) == before,
              "missing active captured mask rejects without partial graph publication");
    }
    {
        auto d = activated(variable_source(), 32, 0x22100000);
        auto graph = decode_vector_line_archive(d.layers[0]);
        graph.models[0].value.flags |= 0x10000;
        d.layers[0].specific = encode_vector_line_archive(graph);
        auto expected = d;
        RegionSelection selection;
        selection.state = SelectionLayerState::Mask;
        selection.bounds = {INT32_MIN, INT32_MAX, -1, -1};
        selection.origin = {INT32_MIN, INT32_MAX};
        selection.carrier_size = {-1, -1};
        const VectorLineSmoothSettings settings{1, 0, false, true};
        const auto reference = apply_vector_line_smooth(expected, settings);
        const auto r = vector_smooth_detail::apply_command_scope(d, settings, selection);
        check(r.handled && r.performed && r.dirty == reference.dirty && encode_cel(d) == encode_cel(expected),
              "marked outer caller leaves Scope unconfigured without consuming missing masked payload");
    }
}
void mixed_selection_gesture() {
    const auto run = [](bool axis, double selection_dpi, SelectionLayerState state, int x, int y,
                        bool outside = false) {
        auto fixture = variable_source();
        for (std::size_t i = 0; i < fixture.vertices.size(); ++i) {
            fixture.vertices[i].x = x + int(2 * i);
            fixture.vertices[i].y = y;
        }
        for (std::size_t i = 0; i < fixture.subs.size(); ++i) {
            fixture.subs[i].x = x + 1 + int(2 * i);
            fixture.subs[i].y = y;
        }
        fixture.models[0].center = {x, y, x + 5, y + 1};
        fixture.models[0].stroke = fixture.lines[0].bounds = {x - 1, y - 1, x + 6, y + 2};
        auto data = activated(fixture, 32, 0x22100000);
        data.base.dpi = 144;
        auto& owner = data.layers.front();
        owner.common.resolution = 72;
        owner.common.x = 10;
        owner.common.y = 10;
        for (auto& p : owner.planes)
            p.common.resolution = 1152;
        Document doc(std::move(data));
        auto bits = std::make_shared<BinaryMask>(8, 8);
        bits->set(outside ? 3 : 1, 1);
        RegionSelection sel;
        sel.state = state;
        sel.mask = bits;
        sel.bounds = {outside ? 3 : 1, 1, 1, 1};
        sel.origin = {outside ? 16 : 11, 10};
        sel.carrier_size = {8, 8};
        sel.carrier_dpi = selection_dpi;
        doc.set_region_selection(sel);
        BinaryMask mask(16, 16);
        for (int yy = 1; yy < 7; ++yy)
            for (int xx = 1; xx < 8; ++xx)
                mask.set(xx, yy);
        const auto bounds = outside ? Rect{9, 1, 1, 1} : Rect{1, 1, 7, 6};
        if (outside)
            mask.set(9, 1);
        LineSmoothToolSettings tool;
        tool.smooth_level = 1;
        tool.whole_line = 1;
        const auto r = execute_stylos_line_smooth(doc, tool, bounds, axis ? nullptr : &mask);
        check(r.handled && r.error.empty(), "completed smooth mask with mixed-DPI selection must be bounded and valid");
        return r.processed_lines;
    };
    for (auto state :
         {SelectionLayerState::Rectangle, SelectionLayerState::Mask, SelectionLayerState::VectorIndicated}) {
        check(run(false, 72, state, 72, 8, true) == 0,
              "positive bounds overlap alone does not admit an empty scaled pullback");
        check(run(false, 72, state, 32, 16) == 1 && run(false, 72, state, 48, 16) == 0,
              "scaled selection expands one set bit to 2x2");
        check(run(false, 72, state, 16, 8) == 1, "unvisited mask bits outside the scaled selection cleanup survive");
        check(run(false, 288, state, 16, 8) == 0 && run(true, 288, state, 16, 8) == 1,
              "axis range copies 1:1 even when freehand cleanup cannot downsample selection");
        check(run(false, 96, state, 16, 8) == 1 && run(false, 96, state, 32, 16) == 0,
              "nonintegral selection density uses a truncated integer ratio");
    }
}
void stylos_gesture() {
    Document doc(activated(variable_source(), 32, 0x22100000));
    auto& owner = doc.data.layers.front();
    owner.planes.front().common.flags[0] = 1;
    owner.planes.front().common.flags[1] = 0;
    auto empty = owner.planes.front();
    empty.common.runtime_identity = next_element_identity();
    empty.common.flags = {0, 1, 0, 0, 0};
    empty.specific = joint_oracle::plane({});
    owner.planes.push_back(empty);
    owner.current_plane = 1;
    LineSmoothToolSettings tool;
    tool.smooth_level = 1;
    tool.whole_line = 1;
    const auto miss = execute_stylos_line_smooth(doc, tool, {50, 50, 5, 5});
    check(miss.handled && !miss.performed && !doc.can_undo(), "WholeLine still needs a gesture hit");
    const auto hit = execute_stylos_line_smooth(doc, tool, {0, 0, 17, 1});
    check(hit.handled && hit.processed_lines == 1 && hit.history_recorded,
          "LSMT reaches a marked hidden busy child while another plane is active");
    check(decode_vector_line_archive(doc.data.layers[0]).subcurves.size() == 1,
          "LSMT reduced the original two-span line");
    doc.undo();
    check(decode_vector_line_archive(doc.data.layers[0]).subcurves.size() == 2 && !doc.can_undo(),
          "single undo restores marked child's spans");
    doc.redo();
    check(decode_vector_line_archive(doc.data.layers[0]).subcurves.size() == 1 &&
              doc.data.layers[0].planes[1].specific == empty.specific,
          "redo preserves active unmarked plane");
}
void solver_boundaries() {
    auto d = activated(variable_source(), 32, 0x22100000);
    auto a = decode_vector_line_archive(d.layers[0]);
    std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
    Editor e(a, nullptr, d.layers[0], 0, wire, nodes, refs, storage, work, {});
    P p{99, 99};
    check(vector_smooth_detail::propose(e, 0, 1, true, 1, 0, p) && p == P{64, 0},
          "short-side exact4096 equality admits native stored joint proposal");
    e.vertex(1).x = 65;
    p = {99, 99};
    check(!vector_smooth_detail::propose(e, 0, 1, true, 1, 0, p) && p == P{99, 99},
          "both short-side distances above threshold reject before output write");
    check(vector_smooth_detail::propose(e, 0, 1, false, 0, 1, p) && p == P{65, 0},
          "corner nonvalidation ignores short budget and writes stored shared joint");
    e.vertex(1).x = 64;
    e.vertex(2).x = 128;
    e.sub(0).control_x = 32;
    e.sub(0).control_y = 32;
    e.sub(1).control_x = 96;
    e.sub(1).control_y = -32;
    check(vector_smooth_detail::propose(e, 0, 1, true, 1, 0, p) && p == P{64, 0},
          "sampled fit squared256 equality passes both original quadratics");
    check(!vector_smooth_detail::propose(e, 0, 1, true, 1, 2, p) && p == P{64, 0},
          "selector2 enables accumulated length-weighted error budget independently of maximum fit error");
    e.sub(0).control_y = 34;
    check(!vector_smooth_detail::propose(e, 0, 1, true, 1, 0, p) && p == P{64, 0},
          "fit squared289 rejects after storing proposal output");
    const auto hit = vector_curve_detail::first_infinite_intersection({0, 0}, {4, 4}, {10, 0}, {10, 4});
    check(hit && *hit == VectorPoint{10, 10}, "native infinite tangent intersection bypasses finite chord bounds");
    const auto collinear = vector_curve_detail::first_infinite_intersection({0, 0}, {10, 0}, {2, 0}, {8, 0});
    check(collinear && *collinear == VectorPoint{2, 0},
          "native collinear infinite helper chooses first endpoint enumeration");
}
}  // namespace
int main() {
    try {
        platform_merged_width();
        platform_smooth_geometry();
        platform_prune();
        mixed_selection_gesture();
        stylos_gesture();
        joint_scope();
        ordinary_joint();
        standalone();
        reverse_leaf();
        no_delta_and_gates();
        prune_boundaries();
        corner_fixed_mismatch();
        shared_cp_rollback();
        closed_corner();
        distant_tangent_candidate();
        zero_saved_damage_history();
        negative_fractional_damage();
        activation_gates();
        captured_scope();
        solver_boundaries();
        std::cout << "PASS " << checks << " vector SmoothLine contracts\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "after " << checks << ": " << ex.what() << '\n';
        return 1;
    }
}
