#include "vector_raw_fixture.hpp"
#include "vector_load_expectations.hpp"
#include "retas/joint_line.hpp"
#include "vector_joint_line_fixture.hpp"
#include "vector_joint_connect_fixture.hpp"
#include "../src/vector/edit/vector_graph_edit.hpp"
#include "../src/vector/geometry/vector_curve_query.hpp"
#include "../src/vector/edit/vector_joint_connect.hpp"
#include "../src/vector/edit/vector_joint_line.hpp"
#include <iostream>
namespace {
using namespace retas;
int checks{};
void check(bool value, const std::string& name) {
    ++checks;
    if (!value)
        throw std::runtime_error(name);
}
DocumentData drawing_at_dpi(const joint_oracle::Graph& graph, double dpi) {
    auto data = decode_cel(joint_oracle::fixture(graph, 32));
    data.dga = true;
    data.base.dpi = dpi;
    data.layers.front().common.resolution = dpi;
    for (auto& plane : data.layers.front().planes)
        plane.common.resolution = 16 * dpi;
    return data;
}
void metric_gap_boundary() {
    for (int separation : {55, 56, 57}) {
        const int x = 250 + separation;
        joint_oracle::Graph g;
        g.vertices = {{0, 32, 256, {0}, {}}, {1, 250, 256, {0}, {}}, {2, x, 128, {1}, {}}, {3, x, 384, {1}, {}}};
        g.subs = {{0, 0, 1, 141, 256, 0, {}, {}}, {1, 2, 3, x, 256, 1, {}, {}}};
        g.models = {{0, {0}, 0, 3, {32, 256, 251, 257}, {24, 248, 259, 265}, {}},
                    {1, {1}, 1, 3, {x, 128, x + 1, 385}, {x - 8, 120, x + 9, 393}, {}}};
        g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {24, 248, 259, 265}, {}},
                   {1, {{1, 1}}, 0x41000000, 0xffff000000000000ull, {x - 8, 120, x + 9, 393}, {}}};
        g.planes = {{{0, 1, 2, 3}, {0, 1}, {0, 1}}};
        g.high_water = {3, -1, 1, 1, -1, 1};
        for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
            Document doc(drawing_at_dpi(g, 127));
            JointLineSettings settings;
            settings.gap_mm = .7;
            const auto result = execute_stylos_joint_line(doc, settings, true, {0, 0, 32, 32}, nullptr, {}, profile);
            const bool hit = separation <= (profile == StylosInputPlatform::MacI386 ? 56 : 55);
            check(result.handled && result.error.empty() && result.performed == hit && doc.can_undo() == hit,
                  "0.7 mm gap at 127 dpi uses the host's integer search radius");
            const auto graph = decode_vector_line_archive(doc.data.layers.front());
            check(graph.vertices.size() == (hit ? 5u : 4u) && graph.vertices[1].value.x == (hit ? x : 250),
                  "the boundary hit splits the vertical peer and moves the source endpoint");
        }
    }
}
void platform_overlap_join() {
    joint_oracle::Graph g;
    g.vertices = {{0, 512, 130, {0}, {}}, {1, 512, 322, {0}, {}}, {2, 512, 160, {1}, {}}, {3, 512, 384, {1}, {}}};
    g.subs = {{0, 0, 1, 512, 228, 0, {}, {}}, {1, 2, 3, 512, 272, 1, {}, {}}};
    g.models = {{0, {0}, 0, 2, {512, 130, 513, 323}, {504, 122, 521, 331}, {}},
                {1, {1}, 1, 3, {512, 160, 513, 385}, {504, 152, 521, 393}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {504, 122, 521, 331}, {}},
               {1, {{1, 1}}, 0x41000000, 0xffff000000000000ull, {504, 152, 521, 393}, {}}};
    g.planes = {{{0, 1, 2, 3}, {0, 1}, {0, 1}}};
    g.high_water = {3, -1, 1, 1, -1, 1};
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto d = decode_cel(joint_oracle::fixture(g, 32));
        d.dga = true;
        Document doc(std::move(d));
        JointLineSettings settings;
        settings.gap_px = 1;
        const auto result = execute_stylos_joint_line(doc, settings, false, {32, 8, 1, 2}, nullptr, {}, profile);
        const bool win = profile == StylosInputPlatform::Win32;
        check(result.handled && result.error.empty() && result.performed == win &&
                  result.connectors == std::size_t(win) && doc.can_undo() == win,
              "the first overlap sample enters the one-pixel selection only on Win32");
        const auto saved = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        check(saved.lines.size() == (win ? 1 : 2), "overlap admission controls persistent LC membership");
    }
}
void platform_directed_join() {
    joint_oracle::Graph g;
    g.vertices = {{0, 32, 256, {0}, {}}, {1, 250, 256, {0}, {}}, {2, 258, 128, {1}, {}}, {3, 260, 320, {1}, {}}};
    g.subs = {{0, 0, 1, 141, 256, 0, {}, {}}, {1, 2, 3, 256, 224, 1, {}, {}}};
    g.models = {{0, {0}, 0, 3, {32, 256, 251, 257}, {24, 248, 259, 265}, {}},
                {1, {1}, 1, 2, {256, 128, 261, 321}, {248, 120, 269, 329}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {24, 248, 259, 265}, {}},
               {1, {{1, 1}}, 0x41000000, 0xffff000000000000ull, {248, 120, 269, 329}, {}}};
    g.planes = {{{0, 1, 2, 3}, {0, 1}, {0, 1}}};
    g.high_water = {3, -1, 1, 1, -1, 1};
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto data = decode_cel(joint_oracle::fixture(g, 32));
        data.dga = true;
        Document doc(std::move(data));
        JointLineSettings settings;
        settings.gather_vector_edge = 1;
        settings.gap_px = 1;
        const auto result = execute_stylos_joint_line(doc, settings, false, {15, 16, 2, 1}, nullptr, {}, profile);
        check(result.performed && result.history_recorded, "directed Join hits the curved peer");
        const auto a = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        const bool mac = profile == StylosInputPlatform::MacI386;
        std::vector<std::array<int, 2>> controls;
        for (const auto& sc : a.subcurves)
            if (sc.value.model == 1)
                controls.push_back({sc.value.control_x, sc.value.control_y});
        std::ranges::sort(controls);
        check(std::ranges::count_if(a.vertices, [](const auto& n) { return n.value.x == 258 && n.value.y == 256; }) ==
                      2 &&
                  controls == std::vector<std::array<int, 2>>{{256, mac ? 191 : 192}, {258, mac ? 287 : 288}},
              "directed intersection retains native target parameters on both sides of the split");

        for (bool on_source : {false, true}) {
            auto fixture = g;
            if (on_source) {
                fixture.vertices = {
                    {0, 256, 32, {0}, {}}, {1, 256, 250, {0}, {}}, {2, 128, 258, {1}, {}}, {3, 320, 258, {1}, {}}};
                fixture.subs = {{0, 0, 1, 256, 32, 0, {}, {}}, {1, 2, 3, 224, 258, 1, {}, {}}};
                fixture.models = {{0, {0}, 0, 2, {256, 32, 257, 251}, {248, 24, 265, 259}, {}},
                                  {1, {1}, 1, 3, {128, 258, 321, 259}, {120, 250, 329, 267}, {}}};
                fixture.lines[0].bounds = fixture.models[0].stroke;
                fixture.lines[1].bounds = fixture.models[1].stroke;
            } else {
                fixture.subs[1].x = 258;
                fixture.subs[1].y = 128;
            }
            auto source = decode_cel(joint_oracle::fixture(fixture, 32));
            source.dga = true;
            auto& owner = source.layers.front();
            auto marked = decode_vector_line_archive(owner);
            auto& changed = marked.models[on_source ? 0 : 1].value;
            changed.flags |= 0x10;
            changed.crosspoints[0] = 0;
            const unsigned x = on_source ? 256 : 258, y = on_source ? 32 : 128;
            VectorCrosspoint cap;
            cap.words = {3, 3, 0, 0, x - 8, y, 0, 0, 0, 0, 0, 0, x + 8, y};
            marked.crosspoints.push_back({0, cap, {}});
            marked.high_water[4] = 0;
            owner.specific = encode_vector_line_archive(marked);
            Document retained(source);
            check(!retained.data.has_unrendered_content(), "source with retained cap is drawable");
            retained.transact(
                "existing redo", [](DocumentData& d) { d.trailing.push_back(0xf3); },
                HistorySelection::PreserveCurrent);
            retained.undo();
            const auto generation = retained.state_generation();
            const Rect scope = on_source ? Rect{16, 15, 1, 2} : Rect{15, 16, 2, 1};
            const auto refreshed = execute_stylos_joint_line(retained, settings, false, scope, nullptr, {}, profile);
            if (mac) {
                check(!refreshed.performed && !refreshed.error.empty() && retained.can_redo() && !retained.can_undo() &&
                          retained.state_generation() == generation &&
                          retained.data.layers.front().specific == owner.specific,
                      "Join preserves the live graph and old redo when the refreshed cap exceeds display bounds");
                retained.redo();
                check(retained.data.trailing.back() == 0xf3, "prior redo remains executable");
            } else
                check(refreshed.performed && refreshed.history_recorded && !retained.data.has_unrendered_content(),
                      "Win32 publishes the refreshed finite anchor");
        }
    }
}
void platform_quadratic_join() {
    joint_oracle::Graph g;
    g.vertices = {{0, 32, 114, {0}, {}}, {1, 281, 114, {0}, {}}, {2, 128, 128, {1}, {}}, {3, 356, 128, {1}, {}}};
    g.subs = {{0, 0, 1, 156, 114, 0, {}, {}}, {1, 2, 3, 242, 119, 1, {}, {}}};
    g.models = {{0, {0}, 0, 3, {32, 114, 282, 115}, {24, 106, 290, 123}, {}},
                {1, {1}, 1, 2, {128, 119, 357, 129}, {120, 111, 365, 137}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {24, 106, 290, 123}, {}},
               {1, {{1, 1}}, 0x41000000, 0xffff000000000000ull, {120, 111, 365, 137}, {}}};
    g.planes = {{{0, 1, 2, 3}, {0, 1}, {0, 1}}};
    g.high_water = {3, -1, 1, 1, -1, 1};
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto input = decode_cel(joint_oracle::fixture(g, 32));
        input.dga = true;
        Document doc(std::move(input));
        JointLineSettings settings;
        settings.gather_vector_edge = 1;
        settings.gap_px = 1;
        const auto result = execute_stylos_joint_line(doc, settings, false, {17, 7, 1, 1}, nullptr, {}, profile);
        check(result.performed && result.history_recorded, "one loose endpoint joins inside the neighboring quadratic");
        const auto archive = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        const bool mac = profile == StylosInputPlatform::MacI386;
        int at_join = 0;
        for (const auto& v : archive.vertices)
            if (v.value.x == 280 && v.value.y == (mac ? 123 : 124))
                ++at_join;
        if (at_join != 2 || archive.subcurves.size() != 3) {
            std::cerr << "join " << (mac ? "Mac" : "Win32") << " SC=" << archive.subcurves.size() << " vertices";
            for (const auto& v : archive.vertices)
                std::cerr << " " << v.index << "=(" << v.value.x << "," << v.value.y << ")";
            std::cerr << "\n";
        }
        check(at_join == 2 && archive.subcurves.size() == 3,
              "native nearest chord sets the saved source endpoint and peer seam");
        auto boundary = g;
        boundary.vertices[0].y = boundary.vertices[1].y = boundary.subs[0].y = 108;
        boundary.models[0].center = {32, 108, 282, 109};
        boundary.lines[0].bounds = boundary.models[0].stroke = {24, 100, 290, 117};
        auto ordinary = decode_cel(joint_oracle::fixture(boundary, 32));
        ordinary.dga = true;
        Document second(std::move(ordinary));
        settings.gather_vector_edge = 0;
        const auto near = execute_stylos_joint_line(second, settings, false, {17, 6, 1, 2}, nullptr, {}, profile);
        const auto stored = decode_vector_line_archive(decode_cel(encode_cel(second.data)).layers.front());
        check(near.handled && near.error.empty() && near.performed == mac && stored.subcurves.size() == (mac ? 3 : 2),
              "ordinary Join tests the native nearest point against the squared one-pixel gap");
    }
}
void mixed_dpi_drawing_join() {
    auto data = decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source, 32));
    data.dga = true;
    data.base.dpi = 72;
    auto& layer = data.layers.at(0);
    layer.common.x = 8;
    layer.common.y = 4;
    for (auto& plane : layer.planes)
        plane.common.flags[2] = 1;
    const Rect box{8, 6, 3, 1};
    BinaryMask mask(64, 64);
    for (int x = 8; x <= 10; ++x)
        mask.set(x, 6);
    JointLineSettings settings;
    settings.gather_vector_edge = 1;
    settings.gap_px = 5;
    const auto run = [&](const BinaryMask* gesture, bool selected) {
        Document doc(data);
        if (selected) {
            auto selection = rectangle_selection(box, {8, 4}, {64, 64});
            selection.carrier_dpi = 144;
            doc.set_region_selection(std::move(selection));
        }
        auto r = execute_stylos_joint_line(doc, settings, false, box, gesture);
        check(r.handled && !r.cancelled, "mixed-DPI JINT release is valid: " + r.error);
        if (r.performed)
            check(decode_vector_line_archive(doc.data.layers[0]).lines.size() == 1,
                  "the two hit endpoints merge into one line");
        return r.history_recorded;
    };
    check(run(&mask, false) && !run(nullptr, false), "only the translated high-DPI bitmap reaches both endpoints");
    check(!run(&mask, true) && run(nullptr, true), "selected axis and brush use distinct selection transfer rules");
}
void drawing_join_windows() {
    auto g = joint_oracle::cases.front().source;
    g.vertices = {{0, 0, 80, {0}, {}}, {1, 60, 80, {0}, {}}, {2, 64, 0, {1}, {}}, {3, 64, 160, {1}, {}}};
    g.subs[0].x = 30;
    g.subs[0].y = 80;
    g.subs[1].x = 64;
    g.subs[1].y = 80;
    g.models[0].center = {0, 80, 61, 81};
    g.models[0].stroke = g.lines[0].bounds = {-16, 64, 77, 97};
    g.models[1].center = {64, 0, 65, 161};
    g.models[1].stroke = g.lines[1].bounds = {48, -16, 81, 177};
    g.planes = {{{0, 1}, {0}, {0}}, {{2, 3}, {1}, {1}}};
    auto data = decode_cel(joint_oracle::fixture(g, 32));
    data.dga = true;
    auto& owner = data.layers.front();
    owner.planes[0].common.flags[2] = 1;
    owner.planes[1].common.flags[2] = 0;
    JointLineSettings settings;
    settings.gap_px = 1;
    vector_joint_detail::ToolHistory history;
    const auto result = vector_joint_detail::apply(data, settings, false, Rect{3, 4, 2, 3}, nullptr, {}, {},
                                                   LineEditCaller::Tool, {}, nullptr, 0, nullptr, 0, &history);
    check(result.performed && history.planes == std::set<std::size_t>{0, 1},
          "an interior peer split registers both drawing children");
    check(history.raw.top < history.display.top && history.raw.bottom > history.display.bottom,
          "Join history includes the split peer while display damage follows the moved source");
    g.vertices = {{0, 0, 0, {0}, {}}, {1, 64, 100, {0, 1}, {}}, {2, 80, 32, {1, 2}, {}}, {3, 48, 0, {2}, {}}};
    g.subs = {{0, 0, 1, 32, 50, 0, {}, {}}, {1, 1, 2, 72, 66, 0, {}, {}}, {2, 2, 3, 64, 16, 0, {}, {}}};
    g.models.resize(1);
    g.models[0].subs = {0, 1, 2};
    g.models[0].center = {0, 0, 81, 101};
    g.lines.resize(1);
    g.models[0].stroke = g.lines[0].bounds = {-16, -16, 97, 117};
    g.planes = {{{0, 1, 2, 3}, {0}, {0}}};
    g.high_water = {3, -1, 2, 0, -1, 0};
    data = decode_cel(joint_oracle::fixture(g, 32));
    data.dga = true;
    data.layers[0].planes[0].common.flags[2] = 1;
    vector_joint_detail::ToolHistory closed;
    settings.gap_px = 4;
    const auto closure = vector_joint_detail::apply(data, settings, false, Rect{-1, -1, 10, 10}, nullptr, {}, {},
                                                    LineEditCaller::Tool, {}, nullptr, 0, nullptr, 0, &closed);
    check(closure.performed && closed.raw.left > -16 && closed.raw.left == closed.display.left,
          "self-closure collects the rebuilt line bounds after moving both endpoints");
}
void ordinary_literals() {
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (const auto& c : ordinary_oracle::cases) {
                Document d(decode_cel(joint_oracle::fixture(c.source, depth, family)));
                const auto before = encode_cel(d.data),
                           expected = encode_cel(retas_test::raw_vector_fixture::live_document(
                               joint_oracle::fixture(c.expected, depth, family)));
                JointLineSettings settings;
                settings.gap_px = c.gap_px;
                const auto r = execute_joint_line(d, settings, false, c.roi);
                if (!r.handled)
                    std::cerr << c.name << ": " << r.error << '\n';
                check(r.handled && r.performed && r.history_recorded && r.dirty == c.dirty,
                      std::string(c.name) + " ordinary Join owns actual history and conservative damage");
                check(encode_cel(d.data) == expected,
                      std::string(c.name) + " full independent sparse CEL graph and material");
                check(encode_cel(decode_cel(expected)) == retas_test::load_expectation::file(expected),
                      std::string(c.name) + " exact reopened topology");
                d.undo();
                check(encode_cel(d.data) == before, std::string(c.name) + " Undo restores full input");
                d.redo();
                check(encode_cel(d.data) == expected, std::string(c.name) + " Redo restores full joined graph");
            }
}
void mixed_width_plateau() {
    const auto source = joint_oracle::fixture(joint_oracle::cases.front().source, 32);
    for (bool start : {true, false}) {
        auto data = decode_cel(source);
        auto& owner = data.layers.front();
        VectorLineArchive graph;
        for (int i = 0; i < 4; ++i)
            graph.vertices.push_back({i, {80 * i, 0, {}}, {}});
        VectorLine line;
        for (int i = 0; i < 3; ++i) {
            VectorModelCurve model;
            model.flags = i == 1 ? 3 : 1;
            model.line = 0;
            model.subcurves = {i};
            graph.models.push_back({i, model, {}});
            VectorSubcurve sub{i, i + 1, 80 * i + 40, 0, i, {}};
            if (i != 1) {
                for (int j = 0; j < 2; ++j) {
                    const int id = int(graph.scales.size());
                    graph.scales.push_back(
                        {id, {std::bit_cast<unsigned>(float(id + 1)), std::bit_cast<unsigned>(float(j))}, {}});
                    sub.scales.push_back(id);
                }
            }
            graph.subcurves.push_back({i, sub, {}});
            line.members.push_back({i, 1});
        }
        graph.lines.push_back({0, line, {}});
        std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
        vector_graph_detail::Editor edit(graph, nullptr, owner, 0, wire, nodes, refs, storage, work, {});
        vector_joint_detail::smooth_width(edit, 0, start, 160);
        for (const auto& record : graph.scales)
            check(record.value.scale_bits == std::bit_cast<unsigned>(start ? 4.f : 1.f),
                  "mixed profile selects knot beyond fixed member");
        check(graph.subcurves[1].value.scales.empty(), "plateau preserves the fixed-width member");
    }
}
void width_plateau() {
    auto source = joint_oracle::cases.front().source, expected = joint_oracle::cases.front().expected;
    for (auto& m : source.models)
        m.flags = 1;
    for (auto& m : expected.models)
        m.flags = 1;
    for (int i = 0; i < 2; ++i) {
        source.subs[std::size_t(i)].scales = {3 * i, 3 * i + 1, 3 * i + 2};
        expected.subs[std::size_t(i)].scales = source.subs[std::size_t(i)].scales;
        for (int j = 0; j < 3; ++j) {
            const unsigned t = j == 0   ? 0
                               : j == 1 ? 0x3f000000
                                        : 0x3f800000,
                           w = j == 0   ? 0x3f800000
                               : j == 1 ? 0x40000000
                                        : 0x40400000;
            source.scales.push_back({3 * i + j, t, w, {}});
            expected.scales.push_back({3 * i + j, t, i == 0 ? 0x3f800000u : 0x40400000u, {}});
        }
    }
    source.high_water[1] = expected.high_water[1] = 5;
    source.models[0].stroke = source.lines[0].bounds = {-48, 80, 177, 177};
    source.models[1].stroke = source.lines[1].bounds = {144, 80, 369, 177};
    expected.models[1].stroke = {112, 80, 369, 177};
    expected.lines[0].bounds = {-16, 80, 369, 177};
    for (int depth : {32, 64}) {
        Document d(decode_cel(joint_oracle::fixture(source, depth)));
        JointLineSettings s;
        s.gather_vector_edge = 1;
        s.smooth_vector_width = 1;
        s.smooth_dist_px = 4;
        const auto r = execute_joint_line(d, s, false, Rect{7, 7, 6, 2});
        check(r.handled && r.performed && r.history_recorded && r.dirty == Rect{-3, 5, 27, 7},
              "Gather width plateau consumes native first-span infinite ratio and dirty old bounds");
        check(encode_cel(d.data) ==
                  encode_cel(retas_test::raw_vector_fixture::live_document(joint_oracle::fixture(expected, depth))),
              "Gather native logical end selects head, start selects tail, preserves all node IDs and parameters");
    }
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        Document doc(drawing_at_dpi(source, 7.9375));
        JointLineSettings s;
        s.gather_vector_edge = 1;
        s.smooth_vector_width = 1;
        s.smooth_dist_mm = .1;
        const auto r = execute_stylos_joint_line(doc, s, true, {7, 7, 6, 2}, nullptr, {}, profile);
        const auto graph = decode_vector_line_archive(doc.data.layers.front());
        const std::array<float, 6> widths = profile == StylosInputPlatform::MacI386
                                                ? std::array<float, 6>{1, 1, 1, 3, 3, 3}
                                                : std::array<float, 6>{1, 2, 3, 1, 2, 3};
        check(r.performed && doc.can_undo() && graph.scales.size() == widths.size(),
              "metric width plateau joins both lines");
        for (std::size_t i = 0; i < widths.size(); ++i)
            check(graph.scales[i].value.scale_bits == std::bit_cast<unsigned>(widths[i]),
                  "half a raw unit enables endpoint width smoothing on Mac");
    }
}
void closure_gates() {
    using namespace vector_graph_detail;
    auto source = joint_oracle::cases.front().source;
    source.vertices = {{0, 0, 128, {0}, {}}, {1, 160, 128, {0, 1}, {}}, {2, 64, 128, {1}, {}}};
    source.subs = {{0, 0, 1, 80, 128, 0, {}, {}}, {1, 1, 2, 112, 128, 0, {}, {}}};
    source.models = {{0, {0, 1}, 0, 3, {0, 128, 161, 129}, {-16, 112, 177, 145}, {}}};
    source.lines.resize(1);
    source.lines[0].members = {{0, 1}};
    source.lines[0].bounds = {-16, 112, 177, 145};
    source.planes = {{{0, 1, 2}, {0}, {0}}};
    source.high_water = {2, -1, 1, 0, -1, 0};
    for (int mode = 0; mode < 6; ++mode) {
        auto data = decode_cel(joint_oracle::fixture(source, 32));
        auto a = decode_vector_line_archive(data.layers[0]);
        std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
        Editor e(a, nullptr, data.layers[0], 0, wire, nodes, refs, storage, work, {});
        const int variant = mode % 3;
        if (mode >= 3)
            e.line(0).members.front().selector = 0;
        if (variant == 2) {
            e.vertex(1).x = 161;
            e.sub(0).control_x = 80;
            e.sub(1).control_x = 112;
        }
        const auto before = encode_vector_line_archive(a);
        VectorBounds dirty{};
        const auto scope = vector_probe_detail::Scope::rectangle({-128, 0, 1024, 1024});
        const bool closed = vector_joint_detail::close_loop(e, 0, scope, variant == 0 ? 64 : 80, {{0, 0}}, dirty);
        check(closed == (variant == 2),
              "B excludes D==gap squared and chord==4sqrt(D), accepts only strict inequalities");
        if (variant < 2)
            check(encode_vector_line_archive(a) == before && dirty == VectorBounds{},
                  "B failed strict gates preserve the complete source graph and damage");
        else
            check(e.vertex(0).x == 32 && e.vertex(2).x == 32,
                  "B writes the signed midpoint to both original endpoint identities");
    }
    source.vertices[1].x = 161;
    Document d(decode_cel(joint_oracle::fixture(source, 32)));
    const auto before = encode_cel(d.data);
    JointLineSettings settings;
    settings.smooth_line = 1;
    const auto r = execute_joint_line(d, settings, false);
    check(r.handled && r.performed && r.history_recorded,
          "actual ordinary B/C pipeline ignores unconsumed contour-smoothing flag and owns history");
    auto a = decode_vector_line_archive(d.data.layers[0]);
    check(record(a.vertices, 0).value.x == 32 && record(a.vertices, 2).value.x == 32,
          "public B midpoint persists before C observes already-coincident endpoints");
    d.undo();
    check(encode_cel(d.data) == before, "public B closure and native normalizer are one reversible candidate");
}
void ordinary_boundaries() {
    const auto& c = ordinary_oracle::cases.front();
    for (int depth : {32, 64}) {
        auto source = c.source, expected = c.expected;
        for (auto& l : source.lines) {
            l.width = 0;
            const auto id = l.members.front()[0];
            l.bounds = source.models[std::size_t(id)].center;
        }
        for (auto& m : source.models)
            m.stroke = m.center;
        for (auto& l : expected.lines) {
            l.width = 0;
            l.bounds = {0, 128, 513, 129};
        }
        for (auto& m : expected.models)
            m.stroke = m.center;
        Document d(decode_cel(joint_oracle::fixture(source, depth)));
        JointLineSettings s;
        const auto r = execute_joint_line(d, s, false, c.roi);
        check(r.handled && r.performed && r.history_recorded && r.dirty == Rect{0, 8, 33, 1},
              "zero fixed base widths retain native no-division shortcut and geometry history");
        check(encode_cel(d.data) ==
                  encode_cel(retas_test::raw_vector_fixture::live_document(joint_oracle::fixture(expected, depth))),
              "zero-width ordinary Join still performs sparse topology and source material transfer");
        d = Document(decode_cel(joint_oracle::fixture(c.source, depth)));
        auto a = decode_vector_line_archive(d.data.layers[0]);
        a.vertices.back().value.x = INT32_MAX;
        a.models[1].value.scalars[2] = INT32_MAX;
        a.lines[1].value.archived_bounds.right = INT32_MAX;
        d.data.layers[0].specific = encode_vector_line_archive(a);
        const auto payload = d.data.layers[0].specific, plane = d.data.layers[0].planes[0].specific;
        const auto high = d.data.layers[0].runtime_vector_high_water;
        const auto failed = execute_joint_line(d, s, false, c.roi);
        check(!failed.handled && !failed.performed && !failed.history_recorded && !d.can_undo(),
              "INT_MAX peer bbox edge is checked before signed +1 or graph publication");
        check(d.data.layers[0].specific == payload && d.data.layers[0].planes[0].specific == plane &&
                  d.data.layers[0].runtime_vector_high_water == high,
              "invalid consumed peer leaves topology, owner list, runtime pools and history unchanged");
    }
}
void ordinary_width_plateau() {
    const auto& c = *std::ranges::find(ordinary_oracle::cases, std::string_view("unequal_base"),
                                       [](const auto& c) { return std::string_view(c.name); });
    auto expected = c.expected;
    expected.high_water[1] = 7;
    expected.scales = {{0, 0, 0x3f800000, {}},
                       {1, 0x3f800000, 0x3f800000, {}},
                       {6, 0, 0x3f800000, {}},
                       {7, 0x3f800000, 0x3f800000, {}}};
    expected.subs[0].scales = {0, 1};
    expected.subs[1].scales = {6, 7};
    for (int depth : {32, 64})
        for (auto caller : {LineEditCaller::Tool, LineEditCaller::Menu}) {
            Document d(decode_cel(joint_oracle::fixture(c.source, depth)));
            JointLineSettings s;
            s.smooth_vector_width = 1;
            s.smooth_dist_px = 4;
            const auto before = encode_cel(d.data);
            const auto r = execute_joint_line(d, s, false, c.roi, nullptr, {}, {}, caller);
            check(r.handled && r.performed && r.history_recorded && r.dirty == c.dirty,
                  "ordinary width plateau uses original source match points and result logical corridor");
            check(
                encode_cel(d.data) ==
                    encode_cel(retas_test::raw_vector_fixture::live_document(joint_oracle::fixture(expected, depth))),
                "native inverted partial ratio and first-span infinite ratio write inclusive constant plateau with exact Scale H7");
            d.undo();
            check(encode_cel(d.data) == before,
                  "ordinary width smoothing and overlap merge publish one reversible transaction");
        }
}
void literals() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u})
            for (const auto& c : joint_oracle::cases) {
                Document d(decode_cel(joint_oracle::fixture(c.source, depth, owner)));
                const auto before = encode_cel(d.data);
                const auto wanted = encode_cel(decode_cel(joint_oracle::fixture(c.expected, depth, owner)));
                JointLineSettings settings;
                settings.gather_vector_edge = 1;
                if (std::string_view(c.name) == "normalizer_cross" && owner == 0x22100000u) {
                    const auto r = execute_joint_line(d, settings, false, c.roi);
                    check(r.handled && !r.performed && !r.history_recorded && !d.can_undo() &&
                              encode_cel(d.data) == before,
                          "221 continuation evidence excludes both already-coincident normalizer fixture endpoints");
                    continue;
                }
                if (c.public_candidate) {
                    const auto r = execute_joint_line(d, settings, false, c.roi);
                    if (!r.handled)
                        std::cerr << c.name << ": " << r.error << '\n';
                    check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.dirty == c.dirty,
                          std::string(c.name) + " public Gather result/damage/history");
                } else {
                    auto a = decode_vector_line_archive(d.data.layers[0]);
                    std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
                    vector_graph_detail::Editor e(a, nullptr, d.data.layers[0], 0, wire, nodes, refs, storage, work,
                                                  {});
                    vector_graph_detail::normalize(e, 0, {{0, 0}});
                    e.owner.publish(d.data.layers[0].planes[0], nullptr);
                    d.data.layers[0].specific = encode_vector_line_archive(a);
                }
                const auto after = encode_cel(d.data);
                if (after != wanted) {
                    auto a = decode_vector_line_archive(d.data.layers[0]);
                    std::cerr << c.name << " output MC" << a.models.size() << " SC" << a.subcurves.size() << " CP"
                              << a.crosspoints.size() << '\n';
                }
                check(after == wanted, std::string(c.name) + " full independent CEL literal");
                check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
                      std::string(c.name) + " reopen reciprocal topology");
                if (c.public_candidate) {
                    d.undo();
                    check(encode_cel(d.data) == before, std::string(c.name) + " complete Undo");
                    d.redo();
                    check(encode_cel(d.data) == wanted, std::string(c.name) + " complete Redo");
                }
            }
}
void ranges() {
    const auto& c = joint_oracle::cases.front();
    JointLineSettings s;
    s.gather_vector_edge = 1;
    Document d(decode_cel(joint_oracle::fixture(c.source, 32)));
    const auto old = encode_cel(d.data);
    const auto miss = execute_joint_line(d, s, false, Rect{40, 40, 1, 1});
    check(miss.handled && !miss.performed && !miss.history_recorded && encode_cel(d.data) == old,
          "scope miss is an atomic no-op");
    const auto both = execute_joint_line(d, s, false);
    check(both.handled && !both.performed && encode_cel(d.data) == old,
          "Gather excludes an LC when both endpoints pass");
    BinaryMask mask(64, 64);
    mask.set(8, 8);
    mask.set(12, 8);
    const auto hit = execute_joint_line(d, s, false, {}, &mask);
    check(hit.performed && hit.history_recorded &&
              encode_cel(d.data) == encode_cel(decode_cel(joint_oracle::fixture(c.expected, 32))),
          "nonconvex mask independently admits exactly one endpoint of each LC");
    check(mask.test(8, 8) && mask.test(12, 8) && !mask.test(10, 8), "Gather borrows immutable endpoint mask");
    d = Document(decode_cel(joint_oracle::fixture(c.source, 32)));
    std::stop_source stop;
    stop.request_stop();
    const auto cancelled = execute_joint_line(d, s, false, c.roi, nullptr, {}, stop.get_token());
    check(cancelled.cancelled && !cancelled.performed && !d.can_undo() && encode_cel(d.data) == old,
          "pre-requested stop preserves source/history");
    const auto direct = apply_joint_line(d.data, s, false, c.roi, nullptr, {}, stop.get_token());
    check(direct.cancelled && direct.handled && !direct.performed && encode_cel(d.data) == old,
          "direct vector cancellation is normalized and leaves source untouched");
    d.data.layers[0].planes[0].family = 0x21220001;
    const auto alias = execute_joint_line(d, s, false, c.roi);
    check(alias.performed && alias.history_recorded, "VertLine21220001 alias shares actual Join RTTI");
}
void queries() {
    using namespace vector_probe_detail;
    using namespace vector_query_detail;
    std::uint64_t work{};
    Budget budget{work, {}};
    const auto a = cross({{0, 0}, {4, 8}, {8, 0}, false}, {{4, -4}, {}, {4, 12}, true}, budget);
    check(a.size() == 2, "quad CROSS retains duplicated seam hits");
    for (auto h : a)
        check(h.point == VectorFaceVertex{4, 4} && std::bit_cast<unsigned>(h.target_parameter) == 0x3f000000 &&
                  std::bit_cast<unsigned>(h.probe_parameter) == 0x3f000000,
              "duplicated seam CROSS exact F32 parameters");
    const auto b = cross({{0, 0}, {16, 32}, {32, 0}, false}, {{-4, 8}, {}, {36, 8}, true}, budget);
    check(b.size() == 2 && b[0].point == VectorFaceVertex{26, 8} && b[1].point == VectorFaceVertex{5, 8},
          "adaptive curve CROSS visits target suffix before prefix");
    check(std::bit_cast<unsigned>(b[0].target_parameter) == 0x3f555555 &&
              std::bit_cast<unsigned>(b[0].probe_parameter) == 0x3f444444 &&
              std::bit_cast<unsigned>(b[1].target_parameter) == 0x3e2aaaab &&
              std::bit_cast<unsigned>(b[1].probe_parameter) == 0x3e6eeeee,
          "adaptive CROSS parameters match independent RN53/RN24 literals");
    const auto fractional = cross({{0, 0}, {}, {3, -2}, true}, {{1, -4}, {}, {1, 1}, true}, budget);
    check(fractional.size() == 1 && fractional[0].point == VectorFaceVertex{1, -1} &&
              std::bit_cast<unsigned>(fractional[0].target_parameter) == 0x3eaaaaab &&
              std::bit_cast<unsigned>(fractional[0].probe_parameter) == 0x3f2aaaaa,
          "microgrid parameter uses double crossing before integer point floor");
    const auto ordered = cross({{0, 0}, {4, 2}, {8, 4}, false}, {{0, 2}, {}, {8, 5}, true}, budget);
    check(ordered.size() == 1 && ordered[0].point == VectorFaceVertex{0, 0} && ordered[0].target_parameter == 0 &&
              ordered[0].probe_parameter == 0,
          "flat quad approximation keeps first distance<=4 endpoint instead of globally nearer later endpoint");
    const auto n = nearest({{0, 0}, {4, 8}, {8, 0}, false}, {4, 0}, budget);
    check(n.point == VectorFaceVertex{2, 2} && std::bit_cast<unsigned>(n.parameter) == 0x3e800000,
          "quad nearest keeps first internal equal-distance integer polyline point");
    check(cross({{-60000, 0}, {}, {60000, 0}, true}, {{0, -1}, {}, {0, 1}, true}, budget).empty(),
          "native second vertical coarse gate preserves DWORD multiply overflow");
    const auto reverse = cross({{0, -1}, {}, {0, 1}, true}, {{-60000, 0}, {}, {60000, 0}, true}, budget);
    check(reverse.size() == 1 && reverse[0].point == VectorFaceVertex{0, 0} && reverse[0].target_parameter == .5f &&
              reverse[0].probe_parameter == .5f,
          "native first vertical coarse gate consumes signed64 product");
}
void singleton_and_owner_gates() {
    const auto& c = *std::ranges::find(joint_oracle::cases, std::string_view("g1"),
                                       [](const auto& x) { return std::string_view(x.name); });
    JointLineSettings settings;
    settings.gather_vector_edge = 1;
    settings.smooth_line = -9;
    settings.line_width_px = -100;
    settings.line_width_mm = std::numeric_limits<double>::quiet_NaN();
    for (int depth : {32, 64}) {
        Document d(decode_cel(joint_oracle::fixture(c.source, depth)));
        auto a = decode_vector_line_archive(d.data.layers[0]);
        a.models[0].value.flags |= 0x20;
        a.models[0].value.crosspoints[1] = 0;
        a.crosspoints.push_back({0, {}, {}});
        a.high_water[4] = 0;
        d.data.layers[0].specific = encode_vector_line_archive(a);
        const auto before = encode_cel(d.data);
        const auto r = execute_joint_line(d, settings, false, c.roi);
        check(r.performed && r.history_recorded &&
                  encode_cel(d.data) == encode_cel(decode_cel(joint_oracle::fixture(c.expected, depth))),
              "singleton releases retained physical CP, ignores SmoothLine and unconsumed raster width fields");
        d.undo();
        check(encode_cel(d.data) == before, "singleton retained CP release and native H are one reversible candidate");
        d = Document(decode_cel(joint_oracle::fixture(c.source, depth)));
        const auto original = encode_cel(d.data);
        BinaryMask mask(64, 64);
        mask.set(8, 8);
        const auto rejected = execute_joint_line(d, settings, false, {}, &mask);
        check(rejected.handled && !rejected.performed && !d.can_undo() && encode_cel(d.data) == original,
              "singleton hit outside endpoint mask rejects continuation and fallback without mutation");
        auto source = c.source, wanted = c.expected;
        source.planes = {{{0, 1}, {0}, {0}}, {{2, 3}, {1}, {1}}};
        wanted.planes = {{{0, 1}, {0}, {0}}, {{2, 3, 4}, {1}, {1}}};
        d = Document(decode_cel(joint_oracle::fixture(source, depth)));
        d.data.layers[0].planes[1].common.flags[0] = 1;
        d.data.layers[0].planes[1].common.flags[2] = 0;
        auto expected = decode_cel(joint_oracle::fixture(wanted, depth));
        expected.layers[0].planes[1].common.flags[0] = 1;
        expected.layers[0].planes[1].common.flags[2] = 0;
        const auto joined = execute_joint_line(d, settings, false, c.roi);
        check(joined.performed && encode_cel(d.data) == encode_cel(expected),
              "singleton searches visible busy/unmarked sibling and publishes split into the peer topology owner");
    }
    for (unsigned family : {0x22100000u, 0x24400000u})
        for (int indication : {0, 0x02000000}) {
            auto source = c.source;
            source.vertices[2].x = source.vertices[3].x = 128;
            source.vertices[2].y = 64;
            source.vertices[3].y = 192;
            source.subs[1].x = 128;
            source.subs[1].y = 128;
            source.models[1].center = {128, 64, 129, 193};
            source.models[1].stroke = {112, 48, 145, 209};
            source.lines[1].bounds = {112, 48, 145, 209};
            Document d(decode_cel(joint_oracle::fixture(source, 32, family)));
            d.data.layers[0].common.flags[3] = indication;
            const auto before = encode_cel(d.data);
            const auto r = execute_joint_line(d, settings, false, Rect{8, 7, 1, 2});
            check(
                r.handled && r.performed == (family == 0x24400000) && r.history_recorded == (family == 0x24400000),
                "native Layer.family selects continuation evidence for221 and adjacency for244 independently of common indication");
            if (family == 0x22100000)
                check(encode_cel(d.data) == before && !d.can_undo(),
                      "221 attached endpoint probeT0 produces complete no-op");
            else
                check(decode_vector_line_archive(d.data.layers[0]).subcurves.size() == 3,
                      "244 unshared endpoint creates true singleton peer interior split");
        }
    {
        Document d(decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source, 32)));
        auto a = decode_vector_line_archive(d.data.layers[0]);
        a.models[0].value.crosspoints[0] = a.models[1].value.crosspoints[0] = 0;
        a.crosspoints.push_back({0, {}, {}});
        a.high_water[4] = 0;
        a.vertices[0].value.subcurves.insert(a.vertices[0].value.subcurves.end(), 8181, -1);
        d.data.layers[0].specific = encode_vector_line_archive(a);
        const auto before = encode_cel(d.data);
        const auto r = execute_joint_line(d, settings, false, Rect{40, 40, 1, 1});
        check(r.handled && !r.cancelled && !r.performed && r.error.empty() && !d.can_undo() &&
                  encode_cel(d.data) == before,
              "an empty probe on a vertex with many vacant references must preserve the exact archive");
    }
}

void pure_peer_interior_boundary() {
    const auto& c = *std::ranges::find(joint_oracle::cases, std::string_view("g1"),
                                       [](const auto& x) { return std::string_view(x.name); });
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (auto caller : {LineEditCaller::Tool, LineEditCaller::Menu})
                for (int gather : {0, 1}) {
                    auto source = c.source;
                    source.planes = {{{0, 1}, {0}, {0}}, {{2, 3}, {1}, {1}}};
                    Document d(decode_cel(joint_oracle::fixture(source, depth, family)));
                    auto& peer = d.data.layers[0].planes[1];
                    peer.family = depth == 32 ? 0x21110001 : 0x21120001;
                    peer.common.flags[2] = 0;
                    Writer refs;
                    refs.i32(1);
                    refs.i32(1);
                    peer.specific = refs.data;
                    d.commit(d.data, "old redo", HistorySelection::PreserveCurrent);
                    d.undo();
                    const auto before = encode_cel(d.data);
                    const auto high = d.data.layers[0].runtime_vector_high_water;
                    JointLineSettings settings;
                    settings.gather_vector_edge = gather;
                    auto copy = d.data;
                    const auto direct = apply_joint_line(copy, settings, false, c.roi, nullptr, {}, {}, caller);
                    check(
                        !direct.handled && direct.error.find("native VertLine topology owner") != std::string::npos &&
                            !direct.storage_changed && encode_cel(copy) == before,
                        "pure211 interior hit reaches the native unsafe RTTI boundary and rejects the complete private graph");
                    const auto r = execute_joint_line(d, settings, false, c.roi, nullptr, {}, {}, caller);
                    check(
                        !r.handled && !r.history_recorded && !r.storage_changed && !d.can_undo() && d.can_redo() &&
                            encode_cel(d.data) == before && d.data.layers[0].runtime_vector_high_water == high,
                        "pure211 unsafe native split preserves full CEL, allocator H and existing Redo on both owners and callers");
                }
}

void weld_caches() {
    using namespace vector_graph_detail;
    auto d = decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source, 32));
    auto a = decode_vector_line_archive(d.layers[0]);
    a.vertices[0].value.x = 0;
    a.vertices[0].value.y = 0;
    a.vertices[2].value.x = 4;
    a.vertices[2].value.y = 0;
    a.lines[1].value.archived_bounds = {3, 0, 321, 129};
    const auto saved = a.lines[1].value.archived_bounds;
    std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
    Editor e(a, nullptr, d.layers[0], 0, wire, nodes, refs, storage, work, {});
    weld(e, 0, 2);
    check(e.line(1).archived_bounds == saved && e.model(1).scalars[0] <= 0,
          "reattach incrementally refreshes peer MC while preserving unrelated LC saved gate");
    d = decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source, 32));
    a = decode_vector_line_archive(d.layers[0]);
    a.models[1].value.line = -1;
    const auto old = a.models[1].value.scalars;
    a.vertices[0].value.x = -32;
    work = storage = 0;
    Editor e2(a, nullptr, d.layers[0], 0, wire, nodes, refs, storage, work, {});
    weld(e2, 0, 2);
    const auto updated = e2.model(1).scalars;
    check(updated[0] == -32 && std::equal(old.begin() + 4, old.end(), updated.begin() + 4),
          "unlinked MC reattach updates only center and retains raw stroke fields");
    d = decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source, 32));
    a = decode_vector_line_archive(d.layers[0]);
    a.lines[0].value.members = {{0, 1}};
    a.lines[1].value.members.clear();
    a.models[1].value.line = 0;
    a.models[0].value.subcurves = {0, 1};
    a.models.erase(a.models.begin() + 1);
    a.subcurves[1].value.model = 0;
    a.vertices[0].value = {0, 0, {0}};
    a.vertices[1].value = {4, 0, {0}};
    a.vertices[2].value = {100, 0, {1}};
    a.vertices[3].value = {200, 0, {1}};
    a.subcurves[0].value.control_x = 2;
    a.subcurves[0].value.control_y = 0;
    a.subcurves[1].value.control_x = 150;
    a.subcurves[1].value.control_y = 0;
    work = storage = 0;
    Editor e3(a, nullptr, d.layers[0], 0, wire, nodes, refs, storage, work, {});
    e3.owner.models = {0};
    normalize(e3, 0, {{0, 0}, {1, 0}});
    check(a.vertices.size() == 2 && a.vertices[0].index == 2 && a.vertices[1].index == 3 &&
              e3.model(0).subcurves == std::vector<int>{1},
          "degenerate subcurve deletion releases orphan Vertex slots and owner links");
}

}  // namespace
int main() {
    try {
        metric_gap_boundary();
        platform_overlap_join();
        platform_directed_join();
        platform_quadratic_join();
        drawing_join_windows();
        mixed_dpi_drawing_join();
        mixed_width_plateau();
        literals();
        ordinary_literals();
        width_plateau();
        closure_gates();
        ordinary_boundaries();
        ordinary_width_plateau();
        ranges();
        queries();
        weld_caches();
        singleton_and_owner_gates();
        pure_peer_interior_boundary();
        std::cout << "PASS " << checks << " vector JointLine contracts\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
