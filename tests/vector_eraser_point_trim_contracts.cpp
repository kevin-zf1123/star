#include "../src/tools/vector/vector_eraser_tool.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/vector_eraser_tool.hpp"
#include "vector_joint_line_fixture.hpp"
#include "retas/vector_face_archive.hpp"
#include "vector_line_color_cut_fixture.hpp"
#include "../src/vector/geometry/vector_boundary_intersections.hpp"
#include "../src/tools/vector/vector_eraser_point_trim.hpp"
#include <iostream>
#include <cstdlib>
#include <new>

namespace allocation_probe {
bool watched{};
std::size_t large{};
std::stop_source* stop{};
}  // namespace allocation_probe
void* operator new(std::size_t n) {
    if (allocation_probe::watched && n >= 1024 * 1024) {
        ++allocation_probe::large;
        if (allocation_probe::stop && allocation_probe::large == 2)
            allocation_probe::stop->request_stop();
    }
    if (void* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}

namespace {
using namespace retas;
using namespace retas_test;
int checks{};
void check(bool hit, const char* reason) {
    ++checks;
    if (!hit)
        throw std::runtime_error(reason);
}
EraserSettings mode(int n) {
    EraserSettings s;
    s.vector_eraser_type = n;
    s.pattern_raw = 0;
    return s;
}
void discard_zero_length_tail() {
    joint_oracle::Graph g;
    g.vertices = {{0, 128, 128, {0}, {}}, {1, 164, 128, {0, 1}, {}}, {2, 164, 128, {1}, {}}};
    g.subs = {{0, 0, 1, 164, 128, 0, {}, {}}, {1, 1, 2, 164, 128, 0, {}, {}}};
    g.models = {{0, {0, 1}, 0, 2, {128, 128, 165, 129}, {120, 120, 173, 137}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {120, 120, 173, 137}, {}}};
    g.planes = {{{0, 1, 2}, {0}, {0}}};
    g.high_water = {2, -1, 1, 0, -1, 0};
    BinaryMask mask(64, 64);
    mask.set(10, 8);
    const std::array<std::size_t, 1> planes{0};
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto data = decode_cel(joint_oracle::fixture(g, 32));
        data.dga = true;
        Document doc(data);
        EraserSettings point;
        point.pattern_raw = 1;
        point.vector_eraser_type = 0;
        VectorEraserPacket packet{{10, 8, 1, 1}, &mask, 1, 144, profile};
        const auto edit = vector_eraser_detail::execute_stylos_line_release(doc, doc.data, point, packet, {}, planes,
                                                                            {}, [] { return true; }, {});
        if (!edit.performed)
            throw std::runtime_error("point with retired collapsed tail: " + edit.error);
        const auto saved = decode_cel(encode_cel(doc.data));
        const auto archive = decode_vector_line_archive(saved.layers.front());
        check(!saved.has_unrendered_content() && edit.history_recorded && archive.models.size() == 1 &&
                  archive.subcurves.size() == 1,
              "a discarded zero-length tail does not contribute endpoints to the published drawing");
        doc.undo();
        check(decode_vector_line_archive(doc.data.layers.front()).subcurves.size() == 2,
              "Undo restores the stored zero-length tail");
        doc.redo();
        check(decode_vector_line_archive(doc.data.layers.front()).subcurves.size() == 1,
              "Redo retires that tail again");
    }
}
void singular_point_ends() {
    // The single mask transition leaves the surviving head's control
    // exactly on its cut end. Both hints come from the same mask cell.
    joint_oracle::Graph g;
    g.vertices = {{0, 16, 0, {0}, {}}, {1, 16, 41, {0}, {}}};
    g.subs = {{0, 0, 1, 16, 68, 0, {}, {}}};
    g.models = {{0, {0}, 0, 2, {16, 0, 17, 69}, {8, -8, 25, 77}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {8, -8, 25, 77}, {}}};
    g.planes = {{{0, 1}, {0}, {0}}};
    g.high_water = {1, -1, 0, 0, -1, 0};
    BinaryMask mask(64, 64);
    mask.set(0, 3);
    mask.set(1, 3);
    const std::array<std::size_t, 1> planes{0};
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto src = decode_cel(joint_oracle::fixture(g, 32));
        src.dga = true;
        Document doc(src);
        EraserSettings point;
        point.pattern_raw = 1;
        point.vector_eraser_type = 0;
        VectorEraserPacket packet{{0, 3, 2, 1}, &mask, 1, 144, platform};
        const auto result = vector_eraser_detail::execute_stylos_line_release(doc, doc.data, point, packet, {}, planes,
                                                                              {}, [] { return true; }, {});
        if (!result.performed)
            throw std::runtime_error("singular Point release: " + result.error);
        check(result.history_recorded, "singular Point release records one edit");
        const auto archive = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        check(archive.models.size() == 1 && archive.subcurves.size() == 1,
              "the remaining head is saved as one subcurve");
        auto cp = std::ranges::find(archive.crosspoints, archive.models.front().value.crosspoints[1],
                                    &VectorPoolRecord<VectorCrosspoint>::index);
        check(cp != archive.crosspoints.end(), "the surviving end carries its crosspoint");
        const std::array<std::uint32_t, 14> win{3, 3, 0, 0, 16, 48, 0, 0, 0, 0, 0, 0, 16, 48};
        const std::array<std::uint32_t, 14> mac{1, 1, 0x3f800000u, 0x3f800000u, 22, 48, 0, 0, 15, 48, 0, 0, 7, 47};
        const auto& expected = platform == StylosInputPlatform::Win32 ? win : mac;
        if (cp->value.words != expected) {
            std::cerr << "singular CP";
            for (auto v : cp->value.words)
                std::cerr << " " << std::hex << v;
            std::cerr << std::dec << "\n";
        }
        check(cp->value.words == expected, "the cut end preserves the native finite crosspoint words");
        doc.undo();
        check(doc.can_redo(), "the singular cut can be undone");
        doc.redo();
        const auto replay = decode_vector_line_archive(doc.data.layers.front());
        check(std::ranges::any_of(replay.crosspoints, [&](const auto& r) { return r.value.words == expected; }),
              "redo restores the same crosspoint words");

        auto other = g;
        other.vertices = {{0, 11, 0, {0}, {}}, {1, 16, 40, {0}, {}}};
        other.subs[0].x = 17;
        other.subs[0].y = 69;
        other.models[0].center = {11, 0, 18, 70};
        other.lines[0].bounds = other.models[0].stroke = {3, -8, 26, 78};
        auto other_data = decode_cel(joint_oracle::fixture(other, 32));
        other_data.dga = true;
        Document second(other_data);
        const auto erased = vector_eraser_detail::execute_stylos_line_release(second, second.data, point, packet, {},
                                                                              planes, {}, [] { return true; }, {});
        check(erased.performed && erased.history_recorded,
              "a singular tangent on the discarded tail does not suppress the edit");
        const auto kept = decode_vector_line_archive(decode_cel(encode_cel(second.data)).layers.front());
        check(kept.subcurves.size() == 1 &&
                  kept.subcurves.front().value.control_x == (platform == StylosInputPlatform::Win32 ? 15 : 14) &&
                  kept.subcurves.front().value.control_y == 49,
              "the unaffected head retains its corrected control");
    }
}
void platform_trim_peer() {
    joint_oracle::Graph g;
    g.vertices = {{0, 19, 127, {0}, {}}, {1, 319, 134, {0}, {}}, {2, 108, 80, {1}, {}}, {3, 108, 360, {1}, {}}};
    g.subs = {{0, 0, 1, 169, 393, 0, {}, {}}, {1, 2, 3, 108, 220, 1, {}, {}}};
    g.models = {{0, {0}, 0, 2, {19, 127, 320, 394}, {11, 119, 328, 402}, {}},
                {1, {1}, 1, 3, {108, 80, 109, 361}, {100, 72, 117, 369}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {11, 119, 328, 402}, {}},
               {1, {{1, 1}}, 0x41000000, 0xffff000000000000ull, {100, 72, 117, 369}, {}}};
    g.planes = {{{0, 1, 2, 3}, {0, 1}, {0, 1}}};
    g.high_water = {3, -1, 1, 1, -1, 1};
    BinaryMask mask(64, 64);
    mask.set(16, 13);
    const std::array<std::size_t, 1> planes{0};
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto source = decode_cel(joint_oracle::fixture(g, 32));
        source.dga = true;
        Document doc(source);
        EraserSettings settings;
        settings.vector_eraser_type = 2;
        settings.pattern_raw = 1;
        VectorEraserPacket packet{{16, 13, 1, 1}, &mask, 1, 144, platform};
        const auto result = vector_eraser_detail::execute_stylos_line_release(doc, doc.data, settings, packet, {},
                                                                              planes, {}, [] { return true; }, {});
        check(result.performed && result.history_recorded, "Trim erases the touched side of the crossing");
        const auto saved = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        const auto retained =
            std::ranges::find_if(saved.subcurves, [](const auto& n) { return n.value.control_y == 206; });
        const bool mac = platform == StylosInputPlatform::MacI386;
        check(saved.subcurves.size() == 2 && retained != saved.subcurves.end() &&
                  retained->value.control_x == (mac ? 64 : 63),
              "the leaving subcurve retains the control at the correct peer intersection");
        const auto seam =
            std::ranges::find(saved.vertices, retained->value.vertex_b, &VectorPoolRecord<VectorVertex>::index);
        check(seam != saved.vertices.end() && seam->value.x == (mac ? 109 : 108) && seam->value.y == 239,
              "Trim projects the physical source parameter onto its platform-specific endpoint");
    }
}
void platform_point_cuts() {
    joint_oracle::Graph g;
    g.vertices = {{0, 14, 4, {0}, {}}, {1, 15, 128, {0}, {}}};
    g.subs = {{0, 0, 1, 14, 36, 0, {}, {}}};
    g.models = {{0, {0}, 0, 2, {14, 4, 16, 129}, {6, -4, 24, 137}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {6, -4, 24, 137}, {}}};
    g.planes = {{{0, 1}, {0}, {0}}};
    g.high_water = {1, -1, 0, 0, -1, 0};
    BinaryMask mask(64, 64);
    mask.set(0, 2);
    const std::array<std::size_t, 1> planes{0};
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto base = decode_cel(joint_oracle::fixture(g, 32));
        base.dga = true;
        Document doc(base);
        EraserSettings point;
        point.vector_eraser_type = 0;
        point.pattern_raw = 1;
        VectorEraserPacket packet{{0, 2, 1, 1}, &mask, 1, 144, profile};
        const auto result = vector_eraser_detail::execute_stylos_line_release(doc, doc.data, point, packet, {}, planes,
                                                                              {}, [] { return true; }, {});
        check(result.performed && result.history_recorded, "native Point eraser cuts out the mask crossing");
        const auto graph = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        std::vector<int> ys;
        for (const auto& v : graph.vertices)
            ys.push_back(v.value.y);
        std::ranges::sort(ys);
        const bool mac = profile == StylosInputPlatform::MacI386;
        if (ys != std::vector<int>{4, mac ? 39 : 32, mac ? 72 : 63, 128}) {
            std::cerr << (mac ? "Mac" : "Win32") << " Point retained";
            for (int y : ys)
                std::cerr << " " << y;
            std::cerr << "\n";
        }
        check(graph.lines.size() == 2 && ys == std::vector<int>{4, mac ? 39 : 32, mac ? 72 : 63, 128},
              "Point saves both remaining runs with the platform's two split positions");
        std::vector<int> controls;
        for (const auto& sc : graph.subcurves)
            controls.push_back(sc.value.control_y);
        std::ranges::sort(controls);
        check(controls == std::vector<int>{mac ? 16 : 14, mac ? 96 : 90},
              "Point retains the control positions of the two surviving subcurves");

        auto compensated = g;
        compensated.vertices = {{0, 11, 17, {0}, {}}, {1, 16, 55, {0}, {}}};
        compensated.subs[0].x = 17;
        compensated.subs[0].y = 85;
        compensated.models[0].center = {11, 17, 18, 86};
        compensated.lines[0].bounds = compensated.models[0].stroke = {3, 9, 26, 94};
        auto input = decode_cel(joint_oracle::fixture(compensated, 32));
        input.dga = true;
        Document other(input);
        BinaryMask edge(64, 64);
        edge.set(0, 4);
        edge.set(1, 4);
        VectorEraserPacket boundary{{0, 4, 2, 1}, &edge, 1, 144, profile};
        const auto cut = vector_eraser_detail::execute_stylos_line_release(other, other.data, point, boundary, {},
                                                                           planes, {}, [] { return true; }, {});
        check(cut.performed, "Point cuts the curved turn at the shared transition parameter");
        const auto retained = decode_vector_line_archive(decode_cel(encode_cel(other.data)).layers.front());
        check(retained.subcurves.size() == 1 && retained.subcurves.front().value.control_x == (mac ? 14 : 15) &&
                  retained.subcurves.front().value.control_y == 65,
              "the retained control follows the actual cut vertex");
    }
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
DocumentData point_expected(const DocumentData& source, int forward) {
    // Independent5D74F0/5D0D30 directed-copy literal. The two original
    // splits createMC1/0/3, then kept MCs clone to2/4 before source retirement.
    auto d = source;
    auto a = decode_vector_line_archive(source.layers[0]);
    const int first_x = forward ? 0 : 512, last_x = forward ? 128 : 256, next_x = forward ? 256 : 128,
              end_x = forward ? 512 : 0;
    a.vertices = {{4, {first_x, 128, {2}}, {}},
                  {5, {last_x, 128, {2}}, {}},
                  {6, {next_x, 128, {4}}, {}},
                  {7, {end_x, 128, {4}}, {}}};
    a.scales = {{4, {forward ? 0x3f800000u : 0x40000000u, 0}, {}},
                {5, {forward ? 0x3fa00000u : 0x3fc00000u, 0x3f800000}, {}},
                {8, {forward ? 0x3fc00000u : 0x3fa00000u, 0}, {}},
                {9, {forward ? 0x40000000u : 0x3f800000u, 0x3f800000}, {}}};
    a.subcurves = {{2, {4, 5, forward ? 64 : 384, 128, 2, {4, 5}}, {}},
                   {4, {6, 7, forward ? 384 : 64, 128, 4, {8, 9}}, {}}};
    // Fresh59B840(1) unions the cloned CP anchor at y126.
    // It does not retain the pre-cut-metadata prefix cache top127.
    VectorModelCurve first, last;
    first.targets = last.targets = {-1, -1};
    first.flags = 0x21;
    last.flags = 0x11;
    first.line = 1;
    last.line = 2;
    first.subcurves = {2};
    last.subcurves = {4};
    first.crosspoints = {-1, 4};
    last.crosspoints = {5, -1};
    first.scalars = forward ? std::array<int, 8>{0, 128, 129, 129, -1, 126, 130, 130}
                            : std::array<int, 8>{256, 128, 513, 129, 254, 126, 515, 131};
    last.scalars = forward ? std::array<int, 8>{256, 128, 513, 129, 254, 126, 515, 131}
                           : std::array<int, 8>{0, 128, 129, 129, -1, 126, 130, 130};
    a.models = {{2, first, {}}, {4, last, {}}};
    VectorCrosspoint left, right;
    left.words = {1,
                  1,
                  0x3f800000,
                  0x3f800000,
                  forward ? 128u : 256u,
                  forward ? 126u : 129u,
                  0,
                  0,
                  forward ? 128u : 256u,
                  128,
                  0,
                  0,
                  forward ? 128u : 256u,
                  forward ? 129u : 126u};
    right.words = {1,
                   1,
                   0,
                   0,
                   forward ? 256u : 128u,
                   forward ? 129u : 126u,
                   0,
                   0,
                   forward ? 256u : 128u,
                   128,
                   0,
                   0,
                   forward ? 256u : 128u,
                   forward ? 126u : 129u};
    a.crosspoints = {{4, left, {}}, {5, right, {}}};
    VectorLine l, r;
    l.members = {{2, 1}};
    r.members = {{4, 1}};
    l.half_width_bits = r.half_width_bits = 0x3f800000;
    l.color = r.color = lcol_oracle::old_color;
    l.archived_bounds = {first.scalars[4], first.scalars[5], first.scalars[6], first.scalars[7]};
    r.archived_bounds = {last.scalars[4], last.scalars[5], last.scalars[6], last.scalars[7]};
    a.lines = {{1, l, {}}, {2, r, {}}};
    a.high_water = {7, 9, 4, 4, 5, 2};
    d.layers[0].specific = encode_vector_line_archive(a);
    Writer top, list, plane;
    refs(top, {4, 5, 6, 7});
    refs(top, {2, 4});
    top.u8(0xa1);
    refs(list, {1, 2});
    list.u8(0xb2);
    plane.section(top.data);
    plane.section(list.data);
    plane.u8(0xc3);
    d.layers[0].planes[0].specific = plane.data;
    return d;
}
void point_vertex() {
    for (int depth : {32, 64})
        for (int forward : {0, 1})
            for (unsigned root : {0x22100000u, 0x24400000u})
                for (unsigned alias : {0x21210001u, 0x21220001u}) {
                    auto source = decode_cel(lcol_oracle::fixture(depth, forward, false));
                    source.layers[0].family = root;
                    source.layers[0].planes[0].family = alias;
                    const auto before = encode_cel(source), wanted = encode_cel(point_expected(source, forward));
                    Document document(source);
                    document.region_selection.state = SelectionLayerState::Rectangle;
                    const auto result = execute_vector_eraser(document, mode(0), {{8, 7, 8, 3}, nullptr, 1});
                    check(result.handled && result.performed && result.mode_bits == 1 && result.history_recorded &&
                              result.erased_lines == 1,
                          "public Point consumes seed1 and directed retained span producer");
                    check(encode_cel(document.data) == wanted && encode_cel(source) == before,
                          "Point clone/release matches independent full SC/profile/CP/LC/owner/sparse-H CEL literal");
                    const auto actual = decode_cel(encode_cel(document.data));
                    check(encode_cel(actual) == wanted && actual.composite(depth).pixel(4, 8).a != 0 &&
                              actual.composite(depth).pixel(12, 8).a == 0 &&
                              actual.composite(depth).pixel(24, 8).a != 0,
                          "actual saved Point retains both outer line runs and erases center RGBA");
                    check(document.region_selection.state == SelectionLayerState::Rectangle,
                          "Point retains current region selection");
                    document.undo();
                    check(retas_test::native_history_equal(document.data, decode_cel(before)) && !document.can_undo(),
                          "one Point Undo restores complete original graph");
                    document.redo();
                    check(retas_test::native_history_equal(document.data, decode_cel(wanted)) && !document.can_redo(),
                          "one Point Redo restores directed retained spans");
                }
}
DocumentData empty_expected(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_line_archive(source.layers[0]);
    a.vertices.clear();
    a.scales.clear();
    a.subcurves.clear();
    a.models.clear();
    a.crosspoints.clear();
    a.lines.clear();
    a.high_water = {1, 1, -1, -1, -1, -1};
    d.layers[0].specific = encode_vector_line_archive(a);
    Writer top, list, plane;
    refs(top, {});
    refs(top, {});
    top.u8(0xa1);
    refs(list, {});
    list.u8(0xb2);
    plane.section(top.data);
    plane.section(list.data);
    plane.u8(0xc3);
    d.layers[0].planes[0].specific = plane.data;
    return d;
}
void trim_unpaired() {
    for (int depth : {32, 64})
        for (int forward : {0, 1})
            for (unsigned root : {0x22100000u, 0x24400000u})
                for (unsigned alias : {0x21210001u, 0x21220001u}) {
                    auto source = decode_cel(lcol_oracle::fixture(depth, forward, false));
                    source.layers[0].family = root;
                    source.layers[0].planes[0].family = alias;
                    const auto before = encode_cel(source), wanted = encode_cel(empty_expected(source));
                    Document document(source);
                    const auto r = execute_vector_eraser(document, mode(2), {{14, 7, 2, 3}, nullptr, 1});
                    check(r.handled && r.performed && r.mode_bits == 0x12 && r.history_recorded,
                          "public Trim consumes native0x12 replay seed");
                    check(
                        encode_cel(document.data) == wanted && encode_cel(source) == before,
                        "no-peer Trim expands interior brush interval to LC endpoints and deeply retires full graph with exact H");
                    check(decode_cel(encode_cel(document.data)).composite(depth).pixel(4, 8).a == 0 &&
                              document.data.composite(depth).pixel(26, 8).a == 0,
                          "real no-peer Trim removes both source endpoints beyond the brush footprint");
                    document.undo();
                    check(retas_test::native_history_equal(document.data, decode_cel(before)) && !document.can_undo(),
                          "Trim Undo restores full source including raw profile suffixes");
                    document.redo();
                    check(retas_test::native_history_equal(document.data, decode_cel(wanted)) && !document.can_redo(),
                          "Trim Redo restores expanded deletion and sparse H");
                }
}
DocumentData trim_peer_source(int depth, int forward, unsigned root, unsigned alias) {
    auto d = decode_cel(lcol_oracle::fixture(depth, forward, false));
    auto& owner = d.layers[0];
    owner.family = root;
    owner.planes[0].family = alias;
    auto a = decode_vector_line_archive(owner);
    for (int i : {0, 1}) {
        const int x = i ? 384 : 128, model = i + 1, first = 2 + 2 * i, last = 3 + 2 * i;
        a.vertices.push_back({first, {x, 64, {model}}, {}});
        a.vertices.push_back({last, {x, 192, {model}}, {}});
        a.subcurves.push_back({model, {first, last, x, 128, model, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = model;
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.subcurves = {model};
        m.scalars = {x, 64, x + 1, 193, x - 1, 63, x + 2, 194};
        a.models.push_back({model, m, {}});
        VectorLine l;
        l.members = {{model, 1}};
        l.half_width_bits = 0x3f800000;
        l.color = 0xffff0000ffff0000ull;
        l.archived_bounds = {x - 1, 63, x + 2, 194};
        a.lines.push_back({model, l, {}});
    }
    a.high_water = {5, 1, 2, 2, -1, 2};
    owner.specific = encode_vector_line_archive(a);
    Writer top, list, plane;
    refs(top, {0, 1, 2, 3, 4, 5});
    refs(top, {0, 1, 2});
    top.u8(0xa1);
    refs(list, {0, 1, 2});
    list.u8(0xb2);
    plane.section(top.data);
    plane.section(list.data);
    plane.u8(0xc3);
    owner.planes[0].specific = plane.data;
    return d;
}
DocumentData trim_peer_expected(const DocumentData& source, int forward) {
    auto d = source;
    auto a = decode_vector_line_archive(source.layers[0]);
    std::erase_if(a.vertices, [](const auto& v) { return v.index < 2; });
    const int x0 = forward ? 0 : 512, x1 = forward ? 128 : 384, x2 = forward ? 384 : 128, x3 = forward ? 512 : 0;
    for (auto v : std::vector<VectorPoolRecord<VectorVertex>>{
             {8, {x0, 128, {4}}, {}}, {9, {x1, 128, {4}}, {}}, {10, {x2, 128, {6}}, {}}, {11, {x3, 128, {6}}, {}}})
        a.vertices.push_back(v);
    a.scales = {{4, {forward ? 0x3f800000u : 0x40000000u, 0}, {}},
                {5, {forward ? 0x3fa00000u : 0x3fe00000u, 0x3f800000}, {}},
                {8, {forward ? 0x3fe00000u : 0x3fa00000u, 0}, {}},
                {9, {forward ? 0x40000000u : 0x3f800000u, 0x3f800000}, {}}};
    a.subcurves.erase(a.subcurves.begin());
    a.subcurves.push_back({4, {8, 9, forward ? 64 : 448, 128, 4, {4, 5}}, {}});
    a.subcurves.push_back({6, {10, 11, forward ? 448 : 64, 128, 6, {8, 9}}, {}});
    a.models.erase(a.models.begin());
    VectorModelCurve first, last;
    first.targets = last.targets = {-1, -1};
    first.flags = 0x21;
    last.flags = 0x11;
    first.line = 3;
    last.line = 4;
    first.subcurves = {4};
    last.subcurves = {6};
    first.crosspoints = {-1, 4};
    last.crosspoints = {5, -1};
    first.scalars = forward ? std::array<int, 8>{0, 128, 129, 129, -1, 126, 130, 130}
                            : std::array<int, 8>{384, 128, 513, 129, 382, 126, 515, 131};
    last.scalars = forward ? std::array<int, 8>{384, 128, 513, 129, 382, 126, 515, 131}
                           : std::array<int, 8>{0, 128, 129, 129, -1, 126, 130, 130};
    a.models.push_back({4, first, {}});
    a.models.push_back({6, last, {}});
    VectorCrosspoint p, q;
    p.words = {1,
               1,
               0x3f800000,
               0x3f800000,
               forward ? 128u : 384u,
               forward ? 126u : 129u,
               0,
               0,
               forward ? 128u : 384u,
               128,
               0,
               0,
               forward ? 128u : 384u,
               forward ? 129u : 126u};
    q.words = {1,
               1,
               0,
               0,
               forward ? 384u : 128u,
               forward ? 129u : 126u,
               0,
               0,
               forward ? 384u : 128u,
               128,
               0,
               0,
               forward ? 384u : 128u,
               forward ? 126u : 129u};
    a.crosspoints = {{4, p, {}}, {5, q, {}}};
    a.lines.erase(a.lines.begin());
    VectorLine l, r;
    l.members = {{4, 1}};
    r.members = {{6, 1}};
    l.half_width_bits = r.half_width_bits = 0x3f800000;
    l.color = r.color = lcol_oracle::old_color;
    l.archived_bounds = {first.scalars[4], first.scalars[5], first.scalars[6], first.scalars[7]};
    r.archived_bounds = {last.scalars[4], last.scalars[5], last.scalars[6], last.scalars[7]};
    a.lines.push_back({3, l, {}});
    a.lines.push_back({4, r, {}});
    a.high_water = {11, 9, 6, 6, 5, 4};
    d.layers[0].specific = encode_vector_line_archive(a);
    Writer top, list, plane;
    refs(top, {2, 3, 4, 5, 8, 9, 10, 11});
    refs(top, {1, 2, 4, 6});
    top.u8(0xa1);
    refs(list, {1, 2, 3, 4});
    list.u8(0xb2);
    plane.section(top.data);
    plane.section(list.data);
    plane.u8(0xc3);
    d.layers[0].planes[0].specific = plane.data;
    return d;
}
void trim_peers() {
    for (int depth : {32, 64})
        for (int forward : {0, 1})
            for (unsigned root : {0x22100000u, 0x24400000u})
                for (unsigned alias : {0x21210001u, 0x21220001u}) {
                    const auto source = trim_peer_source(depth, forward, root, alias);
                    const auto before = encode_cel(source), wanted = encode_cel(trim_peer_expected(source, forward));
                    Document document(source);
                    const auto r = execute_vector_eraser(document, mode(2), {{14, 7, 2, 3}, nullptr, 1});
                    check(r.handled && r.performed && r.erased_lines == 1 && r.history_recorded,
                          "public Trim projects actual peer LC intersections before ordered replay");
                    check(encode_cel(document.data) == wanted && encode_cel(source) == before,
                          "peer Trim expands to x128/x384 with complete directed MC/SC/profile/CP/LC/H/owner literal");
                    const auto reopened = decode_cel(encode_cel(document.data));
                    check(
                        encode_cel(reopened) == wanted && reopened.composite(depth).pixel(10, 8).a == 0 &&
                            reopened.composite(depth).pixel(20, 8).a == 0 &&
                            reopened.composite(depth).pixel(4, 8).a != 0 &&
                            reopened.composite(depth).pixel(28, 8).a != 0 &&
                            reopened.composite(depth).pixel(8, 5).a != 0,
                        "actual reopened Trim removes span beyond brush but preserves outer runs and both peer strokes");
                    auto undo_expected = decode_cel(before);
                    vector_graph_detail::OwnerLists restored(undo_expected.layers[0].planes[0], nullptr);
                    // Partial replay retains peer MC1/2 and appends restored MC0/endpoints.
                    restored.vertices = {2, 3, 4, 5, 0, 1};
                    restored.models = {1, 2, 0};
                    restored.lines = {1, 2, 0};
                    restored.publish(undo_expected.layers[0].planes[0], nullptr);
                    document.undo();
                    check(retas_test::native_history_equal(document.data, undo_expected) && !document.can_undo(),
                          "peer Trim Undo restores entire LC source/peers graph");
                    document.redo();
                    check(retas_test::native_history_equal(document.data, decode_cel(wanted)) && !document.can_redo(),
                          "peer Trim Redo restores exact crossing expansion");
                }
}
DocumentData paint_source(int depth, unsigned root, unsigned alias) {
    auto d = decode_cel(vector_paint_fixture(depth, root));
    auto& owner = d.layers[0];
    auto a = decode_vector_paint_archive(owner);
    a.gradnodes.clear();
    a.face_high_water[3] = -1;
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0};
    a.border.regions = {0, 1};
    a.loops[0].value.region = 1;
    a.regions.push_back({1, {{{}, 1, {}, {}}, {0}, {}}, {0xea}});
    a.face_high_water[1] = 1;
    a.base.models[0].value.line = 0;
    a.base.models[0].value.scalars = {128, 128, 385, 385, 111, 111, 402, 402};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41800000;
    line.color = 0xffffffff00000000ull;
    line.archived_bounds = {111, 111, 402, 402};
    a.base.lines = {{0, line, {0xe8}}};
    a.base.high_water[5] = 0;
    Plane p;
    p.family = alias;
    p.common = owner.planes[0].common;
    Writer links;
    refs(links, {0});
    links.u8(0xc7);
    p.specific = links.data;
    owner.planes.push_back(p);
    owner.current_plane = 1;
    owner.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData paint_soft_expected(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_paint_archive(source.layers[0]);
    a.base.models[0].value.line = -1;
    a.base.lines.clear();
    a.base.high_water[5] = -1;
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer links;
    refs(links, {});
    links.u8(0xc7);
    d.layers[0].planes[1].specific = links.data;
    return d;
}
void paint_soft() {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (int mode_number : {0, 2}) {
                    const auto source = paint_source(depth, root, alias);
                    const auto before = encode_cel(source),
                               wanted = encode_cel(retas_test::bound_fields(paint_soft_expected(source)));
                    Document document(source);
                    const auto r = execute_vector_eraser(document, mode(mode_number), {{7, 7, 19, 19}, nullptr, 1});
                    check(r.handled && r.performed && r.history_recorded && r.mode_bits == (mode_number ? 0x12u : 1u),
                          "Paint Point/Trim use actual direct-backed pending Region route");
                    check(
                        encode_cel(document.data) == wanted && encode_cel(source) == before,
                        "unequal Face materials keep unoutlined MC/SC/Loop/Region while released LC/H match full CEL literal");
                    const auto output = decode_cel(encode_cel(document.data));
                    check(encode_cel(output) == wanted &&
                              output.composite(depth).pixel(12, 12) == Pixel::rgba8(255, 0, 0) &&
                              output.composite(depth).pixel(7, 12).a == 0,
                          "Paint Point/Trim actual RGBA retains Face and clears source outline");
                    document.undo();
                    check(retas_test::native_history_equal(document.data, decode_cel(before)) && !document.can_undo(),
                          "Paint Point/Trim Undo restores all sides and LC");
                    document.redo();
                    check(retas_test::native_history_equal(document.data, decode_cel(wanted)) && !document.can_redo(),
                          "Paint Point/Trim Redo restores exact release graph");
                }
}
DocumentData paint_partial_expected(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_paint_archive(source.layers[0]);
    a.base.vertices[0].value.subcurves = {3, 4};
    a.base.vertices[1].value.subcurves = {1, 6};
    a.base.vertices.push_back({4, {160, 128, {4, 0}}, {}});
    a.base.vertices.push_back({5, {224, 128, {0, 6}}, {}});
    a.border.vertices = {0, 1, 2, 3, 4, 5};
    a.base.subcurves.erase(a.base.subcurves.begin());
    for (auto& sc : a.base.subcurves)
        sc.value.model = 3;
    a.base.subcurves.push_back({0, {4, 5, 192, 128, 0, {}}, {}});
    a.base.subcurves.push_back({4, {0, 4, 144, 128, 1, {}}, {}});
    a.base.subcurves.push_back({6, {5, 1, 304, 128, 3, {}}, {}});
    std::ranges::sort(a.base.subcurves, {}, &VectorPoolRecord<VectorSubcurve>::index);
    auto middle = a.base.models[0].value, prefix = middle, suffix = middle;
    middle.flags = 0x33;
    prefix.flags = 0x23;
    suffix.flags = 0x13;
    middle.line = -1;
    prefix.line = 0;
    suffix.line = 1;
    middle.subcurves = {0};
    prefix.subcurves = {4};
    suffix.subcurves = {6, 1, 2, 3};
    middle.crosspoints = {1, 2};
    prefix.crosspoints = {-1, 0};
    suffix.crosspoints = {3, -1};
    middle.scalars = {160, 128, 225, 129, 144, 112, 241, 145};
    prefix.scalars = {128, 128, 161, 129, 112, 112, 177, 145};
    suffix.scalars = {128, 128, 385, 385, 112, 112, 401, 401};
    a.base.models = {{0, middle, {}}, {1, prefix, {}}, {3, suffix, {}}};
    a.border.models = {1, 0, 3};
    a.base.crosspoints.clear();
    for (int id = 0; id < 4; ++id) {
        const unsigned x = id < 2 ? 160 : 224;
        const bool first = id % 2;
        VectorCrosspoint cp;
        cp.words = {1, 1, first ? 0u : 0x3f800000u, first ? 0u : 0x3f800000u, x, first ? 144u : 112u, 0, 0, x, 128, 0,
                    0, x, first ? 112u : 144u};
        a.base.crosspoints.push_back({id, cp, {}});
    }
    auto suffix_line = a.base.lines[0].value;
    a.base.lines[0].value.members = {{1, 1}};
    a.base.lines[0].value.archived_bounds = {112, 112, 177, 145};
    suffix_line.members = {{3, 1}};
    suffix_line.archived_bounds = {112, 112, 401, 401};
    a.base.lines.push_back({1, suffix_line, {}});
    a.base.high_water = {5, -1, 6, 3, 3, 1};
    a.loops[0].value.members = {{3, 0}, {0, 0}, {1, 0}};
    a.regions[0].value.outer.members = {{1, 1}, {0, 1}, {3, 1}};
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer links;
    refs(links, {1, 0});
    links.u8(0xc7);
    d.layers[0].planes[1].specific = links.data;
    return d;
}
DocumentData paint_mixed_source(int depth, unsigned root, unsigned alias) {
    auto d = paint_source(depth, root, alias);
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.base.models.clear();
    a.border.models = {0, 1, 2, 3};
    a.base.lines[0].value.members = {{0, 1}, {1, 0}, {2, 1}, {3, 0}};
    a.regions[0].value.outer.members = a.base.lines[0].value.members;
    a.loops[0].value.members = {{3, 1}, {2, 0}, {1, 1}, {0, 0}};
    for (int id = 0; id < 4; ++id) {
        auto& sc = a.base.subcurves[id].value;
        if (id % 2)
            std::swap(sc.vertex_a, sc.vertex_b);
        sc.model = id;
        VectorModelCurve m;
        m.flags = 3;
        m.line = 0;
        m.targets = {0, 0};
        m.target_kinds = id % 2 ? std::array<int, 2>{1, 0} : std::array<int, 2>{0, 1};
        m.crosspoints = {-1, -1};
        m.subcurves = {id};
        m.scalars = id == 0   ? std::array<int, 8>{128, 128, 385, 129, 112, 112, 401, 145}
                    : id == 1 ? std::array<int, 8>{384, 128, 385, 385, 368, 112, 401, 401}
                    : id == 2 ? std::array<int, 8>{128, 384, 385, 385, 112, 368, 401, 401}
                              : std::array<int, 8>{128, 128, 129, 385, 112, 112, 145, 401};
        a.base.models.push_back({id, m, {}});
    }
    a.base.high_water[3] = 3;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData paint_mixed_expected(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_paint_archive(source.layers[0]);
    a.base.models[0].value.line = 1;
    a.base.models[1].value.line = -1;
    a.base.models[1].value.flags = 0x23;
    a.base.models[1].value.crosspoints = {-1, 0};
    a.base.models[1].value.scalars = {384, 128, 385, 385, 367, 111, 402, 402};
    a.base.models[2].value.line = 2;
    a.base.models[2].value.flags = 0x13;
    a.base.models[2].value.crosspoints = {1, -1};
    a.base.models[2].value.scalars = {128, 384, 385, 385, 111, 367, 402, 402};
    a.base.models[3].value.line = 2;
    VectorCrosspoint end, start;
    end.words = {1, 1, 0x3f800000, 0x3f800000, 368, 128, 0, 0, 384, 128, 0, 0, 400, 128};
    start.words = {1, 1, 0x80000000, 0x80000000, 384, 368, 0, 0, 384, 384, 0, 0, 384, 400};
    a.base.crosspoints = {{0, end, {}}, {1, start, {}}};
    auto l = a.base.lines[0].value, r = l;
    l.members = {{0, 1}};
    l.archived_bounds = {112, 112, 401, 145};
    r.members = {{2, 1}, {3, 0}};
    r.archived_bounds = {111, 112, 402, 402};
    a.base.lines = {{1, l, {}}, {2, r, {}}};
    a.base.high_water[4] = 1;
    a.base.high_water[5] = 2;
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer links;
    refs(links, {2, 1});
    links.u8(0xc7);
    d.layers[0].planes[1].specific = links.data;
    return d;
}
void paint_partial() {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (int branch : {0, 1}) {
                    const auto source =
                        branch ? paint_mixed_source(depth, root, alias) : paint_source(depth, root, alias);
                    const auto before = encode_cel(source),
                               wanted = encode_cel(retas_test::bound_fields(branch ? paint_mixed_expected(source)
                                                                                   : paint_partial_expected(source)));
                    Document document(source);
                    const auto r = execute_vector_eraser(document, mode(branch ? 2 : 0),
                                                         {branch ? Rect{23, 12, 3, 2} : Rect{10, 7, 4, 3}, nullptr, 1});
                    check(r.handled && r.performed && r.history_recorded,
                          "public Paint partial Point / mixed-selector Trim executes exact direct lane");
                    check(
                        encode_cel(document.data) == wanted && encode_cel(source) == before,
                        "Paint split or MC partition keeps complete side loops/materials, native LC owner-before order, exact CP/cache/H literal");
                    const auto reopened = decode_cel(encode_cel(document.data));
                    check(encode_cel(reopened) == wanted &&
                              reopened.composite(depth).pixel(12, 12) == Pixel::rgba8(255, 0, 0) &&
                              reopened.composite(depth).pixel(branch ? 24 : 12, branch ? 14 : 7).a == 0 &&
                              reopened.composite(depth).pixel(8, 7).a != 0,
                          "actual partial Paint removes requested outline while keeping Face and retained outline");
                    document.undo();
                    check(retas_test::native_history_equal(document.data, decode_cel(before)) && !document.can_undo(),
                          "partial Paint Undo restores all topology and mixed selectors");
                    document.redo();
                    check(retas_test::native_history_equal(document.data,
                                                           retas_test::replay_vertex_discovery(decode_cel(wanted))) &&
                              !document.can_redo(),
                          "partial Paint Redo restores full independent persistent graph");
                }
}
void location_query() {
    for (int kind : {0, 1, 2}) {
        auto data = decode_cel(vector_line_fixture());
        auto& owner = data.layers[0];
        auto a = decode_vector_line_archive(owner);
        a.vertices.clear();
        a.models.clear();
        a.subcurves.clear();
        a.lines.clear();
        a.scales.clear();
        a.crosspoints.clear();
        const std::vector<std::array<int, 2>> points =
            kind == 0   ? std::vector<std::array<int, 2>>{{0, 0}, {64, 64}, {0, 64}, {64, 0}}
            : kind == 1 ? std::vector<std::array<int, 2>>{{0, 0}, {64, 64}, {64, 64}, {0, 0}}
                        : std::vector<std::array<int, 2>>{{0, 0}, {64, 0}, {-1, -1}, {1, 1}};
        for (std::size_t i = 0; i < points.size(); ++i)
            a.vertices.push_back({int(i), {points[i][0], points[i][1], {}}, {}});
        const std::vector<std::array<int, 3>> edges =
            kind == 0 ? std::vector<std::array<int, 3>>{{0, 1, 0}, {1, 2, 0}, {2, 3, 0}}
                      : std::vector<std::array<int, 3>>{{0, 1, 0}, {2, 3, 1}};
        for (std::size_t i = 0; i < edges.size(); ++i) {
            const auto [first, last, model] = edges[i];
            a.vertices[first].value.subcurves.push_back(int(i));
            a.vertices[last].value.subcurves.push_back(int(i));
            a.subcurves.push_back({int(i),
                                   {first,
                                    last,
                                    (points[first][0] + points[last][0]) / 2,
                                    (points[first][1] + points[last][1]) / 2,
                                    model,
                                    {}},
                                   {}});
        }
        for (int id = 0; id < (kind == 0 ? 1 : 2); ++id) {
            VectorModelCurve m;
            m.flags = 3;
            m.line = id;
            m.targets = {-1, -1};
            m.crosspoints = {-1, -1};
            m.subcurves = kind == 0 ? std::vector<int>{0, 1, 2} : std::vector<int>{id};
            m.scalars = {-1, -1, 65, 65, -2, -2, 66, 66};
            a.models.push_back({id, m, {}});
            VectorLine line;
            line.members = {{id, 1}};
            line.half_width_bits = 0x3f800000;
            line.color = 0xffff00000000ffffull;
            line.archived_bounds = {-2, -2, 66, 66};
            a.lines.push_back({id, line, {}});
        }
        a.high_water = {3, -1, kind == 0 ? 2 : 1, kind == 0 ? 0 : 1, -1, kind == 0 ? 0 : 1};
        owner.specific = encode_vector_line_archive(a);
        Writer top, list, plane;
        refs(top, {0, 1, 2, 3});
        refs(top, kind == 0 ? std::vector<int>{0} : std::vector<int>{0, 1});
        refs(list, kind == 0 ? std::vector<int>{0} : std::vector<int>{0, 1});
        plane.section(top.data);
        plane.section(list.data);
        owner.planes[0].specific = plane.data;
        const auto before = encode_cel(data);
        std::uint64_t wire = owner.specific.size(),
                      nodes = a.vertices.size() + a.models.size() + a.subcurves.size() + a.lines.size(),
                      references = 32, storage{}, work{};
        vector_graph_detail::Editor e(a, nullptr, owner, 0, wire, nodes, references, storage, work, {});
        const auto result = vector_boundary_detail::collect_model_locations(e, 0, kind == 0 ? 0 : 1);
        const std::vector<vector_boundary_detail::ModelLocationPair> expected =
            kind == 0   ? std::vector<vector_boundary_detail::ModelLocationPair>{{0, 2, .5f, .5f}, {2, 0, .5f, .5f}}
            : kind == 1 ? std::vector<vector_boundary_detail::ModelLocationPair>{{0, 1, 0, 1}, {0, 1, 1, 0}}
                        : std::vector<vector_boundary_detail::ModelLocationPair>{
                              {0, 1, 0, .5f}, {0, 1, 0, .5f}, {0, 1, 0, 0}, {0, 1, .015625f, 1}};
        check(
            result == expected,
            "mode0 LOCATION keeps physical self reciprocity, equal-geometry endpoints and augmentation duplicates in native order");
        check(encode_vector_line_archive(a) == owner.specific && encode_cel(data) == before &&
                  std::ranges::all_of(e.slots, [](const auto& slot) { return !slot; }),
              "raw LOCATION collector never resolves/welds/allocates/splits or changes graph/H/owner");
    }
}
void masks_and_guards() {
    for (int selected_mode : {0, 2})
        for (int density : {1, 4}) {
            const auto source = decode_cel(lcol_oracle::fixture(32, 1, false));
            const auto before = encode_cel(source), wanted = encode_cel(empty_expected(source));
            auto settings = mode(selected_mode);
            settings.pattern_raw = 1;
            for (bool hit : {false, true}) {
                BinaryMask mask(64 * density, 32 * density);
                const int row = 8 * density + (hit ? 0 : 1);
                for (int x = 0; x < 64 * density; ++x)
                    mask.set(x, row);
                Document document(source);
                const auto r = execute_vector_eraser(document, settings, {{0, 0, 64, 32}, &mask, density});
                // 1x miss uses row9;4x miss is the immediately adjacent quarter row.
                check(
                    r.handled && r.performed == hit && r.history_recorded == hit &&
                        encode_cel(document.data) == (hit ? wanted : before),
                    "actual frozen1x/4x mask samples original raw center curve and quarter-row misses without bbox substitution");
                if (hit) {
                    document.undo();
                    check(retas_test::native_history_equal(document.data, decode_cel(before)) && !document.can_undo(),
                          "masked Point/Trim single Undo restores source graph");
                    document.redo();
                    check(retas_test::native_history_equal(document.data, decode_cel(wanted)),
                          "masked Point/Trim single Redo restores exact deep release");
                } else
                    check(!document.can_undo(), "actual mask miss records no history");
            }
            check(encode_cel(source) == before, "immutable mask/source borrowing survives Point/Trim release");
        }
    for (int selected_mode : {0, 2}) {
        auto source = decode_cel(lcol_oracle::fixture(32, 1, false));
        const auto before = encode_cel(source);
        std::stop_source stopped;
        stopped.request_stop();
        Document document(source);
        const auto cancelled =
            execute_vector_eraser(document, mode(selected_mode), {{14, 7, 2, 3}, nullptr, 1}, stopped.get_token());
        check(cancelled.handled && cancelled.cancelled && !cancelled.performed && !document.can_undo() &&
                  encode_cel(document.data) == before,
              "pre-cancelled Point/Trim never publishes a source edit");
        auto repeated = source;
        auto repeated_graph = decode_vector_line_archive(repeated.layers[0]);
        repeated_graph.lines[0].value.members.push_back({0, 0});
        repeated.layers[0].specific = encode_vector_line_archive(repeated_graph);
        const auto repeated_bytes = encode_cel(repeated);
        Document duplicate(repeated);
        duplicate.region_selection.state = SelectionLayerState::Rectangle;
        const auto duplicate_h = duplicate.data.layers[0].runtime_vector_high_water;
        const auto duplicate_result =
            execute_vector_eraser(duplicate, mode(selected_mode), {{14, 7, 2, 3}, nullptr, 1});
        check(!duplicate_result.handled && !duplicate_result.performed && !duplicate.can_undo() &&
                  encode_cel(duplicate.data) == repeated_bytes &&
                  duplicate.data.layers[0].runtime_vector_high_water == duplicate_h &&
                  duplicate.region_selection.state == SelectionLayerState::Rectangle,
              "codec-valid repeated LC members reject Point/Trim atomically with complete graph/H/selection preserved");
        auto padded = decode_vector_line_archive(source.layers[0]);
        padded.layer_suffix.resize(8 * 1024 * 1024 + 1, 0x39);
        source.layers[0].specific = encode_vector_line_archive(padded);
        Document large(std::move(source));
        const auto edited = execute_vector_eraser(large, mode(selected_mode), {{14, 7, 2, 3}, nullptr, 1});
        check(edited.handled && edited.performed && large.can_undo() &&
                  decode_vector_line_archive(large.data.layers[0]).layer_suffix == padded.layer_suffix,
              "Point/Trim preserves a large opaque owner suffix");
        large.undo();
        const auto restored = decode_vector_line_archive(large.data.layers[0]);
        check(restored.layer_suffix == padded.layer_suffix && restored.lines.size() == padded.lines.size() &&
                  large.can_redo(),
              "undo recovers source lines without discarding an opaque suffix");
        Document in_flight(decode_cel(lcol_oracle::fixture(32, 1, false)));
        in_flight.data.preview.resize(2 * 1024 * 1024, 0x5b);
        in_flight.region_selection.state = SelectionLayerState::Rectangle;
        const auto frozen = encode_cel(in_flight.data);
        const auto high_water = in_flight.data.layers[0].runtime_vector_high_water;
        std::stop_source mid;
        allocation_probe::large = 0;
        allocation_probe::stop = &mid;
        allocation_probe::watched = true;
        const auto result =
            execute_vector_eraser(in_flight, mode(selected_mode), {{14, 7, 2, 3}, nullptr, 1}, mid.get_token());
        allocation_probe::watched = false;
        allocation_probe::stop = nullptr;
        check(
            mid.stop_requested() && allocation_probe::large == 2 && result.cancelled && !result.performed &&
                !result.history_recorded && !in_flight.can_undo() && encode_cel(in_flight.data) == frozen &&
                in_flight.data.layers[0].runtime_vector_high_water == high_water &&
                in_flight.region_selection.state == SelectionLayerState::Rectangle,
            "Point/Trim cancellation in transaction rollback allocation is observed before full graph publication/history");
    }
}
DocumentData empty_paired_target(const DocumentData& input) {
    auto d = input;
    auto a = decode_vector_line_archive(d.layers[0]);
    a.vertices.clear();
    a.scales.clear();
    a.subcurves.clear();
    a.models.clear();
    a.crosspoints.clear();
    a.lines.clear();
    a.high_water.fill(-1);
    d.layers[0].specific = encode_vector_line_archive(a);
    Writer t, l, p;
    refs(t, {});
    refs(t, {});
    t.u8(0xa1);
    refs(l, {});
    l.u8(0xb2);
    p.section(t.data);
    p.section(l.data);
    p.u8(0xc3);
    d.layers[0].planes[0].specific = p.data;
    return d;
}
DocumentData paired_target_expected(const DocumentData& target, bool forward) {
    auto d = target;
    auto a = decode_vector_line_archive(target.layers[0]);
    a.high_water = {1, 1, 0, 0, 1, 0};
    a.vertices = {{0, {forward ? 128 : 256, 128, {0}}, {}}, {1, {forward ? 256 : 128, 128, {0}}, {}}};
    a.scales = {{0, {forward ? 0x3fa00000u : 0x3fc00000u, 0}, {}},
                {1, {forward ? 0x3fc00000u : 0x3fa00000u, 0x3f800000}, {}}};
    a.subcurves = {{0, {0, 1, 192, 128, 0, {0, 1}}, {}}};
    VectorModelCurve m;
    m.flags = 0x31;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {0, 1};
    m.subcurves = {0};
    m.scalars = {128, 128, 257, 129, 127, 126, 258, 130};
    a.models = {{0, m, {}}};
    VectorCrosspoint start, end;
    start.words = {1,
                   1,
                   0,
                   0,
                   forward ? 128u : 256u,
                   forward ? 129u : 126u,
                   0,
                   0,
                   forward ? 128u : 256u,
                   128,
                   0,
                   0,
                   forward ? 128u : 256u,
                   forward ? 126u : 129u};
    end.words = {1,
                 1,
                 0x3f800000,
                 0x3f800000,
                 forward ? 256u : 128u,
                 forward ? 126u : 129u,
                 0,
                 0,
                 forward ? 256u : 128u,
                 128,
                 0,
                 0,
                 forward ? 256u : 128u,
                 forward ? 129u : 126u};
    a.crosspoints = {{0, start, {}}, {1, end, {}}};
    a.lines = {{0, {{{0, 1}}, 0x3f800000, lcol_oracle::old_color, {127, 126, 258, 130}}, {}}};
    d.layers[0].specific = encode_vector_line_archive(a);
    Writer t, l, p;
    refs(t, {0, 1});
    refs(t, {0});
    t.u8(0xa1);
    refs(l, {0});
    l.u8(0xb2);
    p.section(t.data);
    p.section(l.data);
    p.u8(0xc3);
    d.layers[0].planes[0].specific = p.data;
    return d;
}
void paired_vertex() {
    using vector_graph_detail::Editor;
    for (int depth : {32, 64})
        for (int forward : {0, 1})
            for (unsigned root : {0x22100000u, 0x24400000u})
                for (unsigned alias : {0x21210001u, 0x21220001u}) {
                    auto source = decode_cel(lcol_oracle::fixture(depth, forward, false));
                    source.layers[0].family = root;
                    source.layers[0].planes[0].family = alias;
                    auto target = empty_paired_target(source);
                    const auto old_source = encode_cel(source), old_target = encode_cel(target),
                               source_expected = encode_cel(point_expected(source, forward)),
                               target_expected = encode_cel(paired_target_expected(target, forward));
                    auto a = decode_vector_line_archive(source.layers[0]),
                         b = decode_vector_line_archive(target.layers[0]);
                    std::uint64_t sw = source.layers[0].specific.size(), sn = 7, sr = 16,
                                  dw = target.layers[0].specific.size(), dn{}, dr{}, storage{}, work{};
                    Editor se(a, nullptr, source.layers[0], 0, sw, sn, sr, storage, work, {}),
                        de(b, nullptr, target.layers[0], 0, dw, dn, dr, storage, work, {});
                    const auto result = vector_eraser_detail::replace_point_pair(
                        se, 0, 0, de, 0, vector_probe_detail::Scope::rectangle({128, 112, 256, 160}));
                    source.layers[0].specific = encode_vector_line_archive(a);
                    target.layers[0].specific = encode_vector_line_archive(b);
                    check(
                        result.source_lines == std::vector<int>{1, 2} &&
                            result.destination_lines == std::vector<int>{0},
                        "nativepaired Point appends outside sourceLCs and selected destinationLC using one common split replay");
                    check(
                        encode_cel(source) == source_expected && encode_cel(target) == target_expected,
                        "paired5D74F0 exact source and destination graph/cache/profile/CP/selector/owner/suffix CEL match two independent complete literals");
                    check(
                        result.immediate_dirty == VectorBounds{-2, 126, 515, 131} &&
                            result.context_dirty == VectorBounds{-2, 126, 515, 131} &&
                            result.replacement_dirty == VectorBounds{-1, 126, 515, 131},
                        "paired optional outputdirty unions both source and destination replacement runs after full LC caches");
                    const auto output = encode_cel(target);
                    check(
                        encode_cel(decode_cel(output)) == target_expected &&
                            target.composite(depth).pixel(12, 8).a != 0 && source.composite(depth).pixel(12, 8).a == 0,
                        "selected directed span actually reopens and draws only in destination while source keeps outside fragments");
                    check(
                        old_source != encode_cel(source) && old_target != output &&
                            source.layers[0].runtime_vector_high_water[0] == 7 &&
                            target.layers[0].runtime_vector_high_water[4] == 1,
                        "paired copy/deep release has independent native pool cursors under shared work/storage ledger");
                }
}
void extracted_vertex() {
    using vector_graph_detail::Editor;
    for (int depth : {32, 64})
        for (int forward : {0, 1})
            for (unsigned alias : {0x21210001u, 0x21220001u}) {
                auto source = decode_cel(lcol_oracle::fixture(depth, forward, false));
                source.layers[0].planes[0].family = alias;
                auto expected = decode_cel(lcol_oracle::fixture(depth, forward, true));
                expected.layers[0].planes[0].family = alias;
                auto wanted = decode_vector_line_archive(expected.layers[0]);
                wanted.lines[1].value.color = lcol_oracle::old_color;
                expected.layers[0].specific = encode_vector_line_archive(wanted);
                const auto literal = encode_cel(expected);
                auto a = decode_vector_line_archive(source.layers[0]);
                std::uint64_t wire = source.layers[0].specific.size(), nodes = 7, references = 16, storage{}, work{};
                Editor e(a, nullptr, source.layers[0], 0, wire, nodes, references, storage, work, {});
                const auto r = vector_eraser_detail::extract_point_selection(
                    e, 0, 0, vector_probe_detail::Scope::rectangle({128, 112, 256, 160}));
                source.layers[0].specific = encode_vector_line_archive(a);
                check(
                    r.selected_lines == std::vector<int>{1} && r.source_lines == std::vector<int>{0, 2} &&
                        e.owner.lines == std::vector<int>{2, 0, 1},
                    "create1 returns selected LC occurrence order separately from real prefix/suffix intrusive owner ordering");
                check(
                    encode_cel(source) == literal,
                    "create1 transfers actual split MCs and original selectors without directed clone; complete independent cut/CP/profile/LC/cache/H/suffix CEL literal matches");
                check(
                    a.models[0].value.line == 1 && a.lines[1].value.members.size() == 1 &&
                        a.lines[1].value.members[0].model == 0 && a.lines[1].value.members[0].selector == forward &&
                        a.vertices.size() == 4 && a.models.size() == 3,
                    "selected MC retains its native identity and geometry rather than allocating a second clone engine");
                const auto reopened = decode_cel(literal);
                check(
                    encode_cel(decode_cel(encode_cel(source))) == literal &&
                        reopened.composite(depth).pixel(12, 8).a != 0 &&
                        r.immediate_dirty == VectorBounds{-2, 126, 515, 131},
                    "actual create1 source CEL reopens with selected geometry live for later converter and native initial dirty");
            }
}
}  // namespace
int main() {
    try {
        discard_zero_length_tail();
        singular_point_ends();
        platform_trim_peer();
        platform_point_cuts();
        point_vertex();
        trim_unpaired();
        trim_peers();
        paint_soft();
        paint_partial();
        location_query();
        masks_and_guards();
        paired_vertex();
        extracted_vertex();
        std::cout << checks << " vector Point/Trim checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
