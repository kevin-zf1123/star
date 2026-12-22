#include "retas/capacity.hpp"
#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/vector_eraser_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/tools/vector/vector_eraser_tool.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "vector_joint_line_fixture.hpp"
#include <iostream>
#include <cstdlib>
#include <new>

namespace allocation_probe {
bool watched{};
std::size_t large{}, cancel_at{};
std::stop_source* cancel_source{};
}  // namespace allocation_probe
void* operator new(std::size_t n) {
    if (allocation_probe::watched && n >= 1024 * 1024) {
        ++allocation_probe::large;
        if (allocation_probe::cancel_source && allocation_probe::large == allocation_probe::cancel_at)
            allocation_probe::cancel_source->request_stop();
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
using retas_test::typed_equal;
using namespace retas_test;
int checks{};
void check(bool hit, const char* reason) {
    ++checks;
    if (!hit)
        throw std::runtime_error(reason);
}
EraserSettings whole() {
    EraserSettings s;
    s.vector_eraser_type = 1;
    s.pattern_raw = 0;
    return s;
}
VectorEraserPacket rectangle() {
    return {{8, 7, 1, 3}, nullptr, 1};
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
DocumentData expected_empty_line(const DocumentData& source) {
    // Independent native destructor and retained envelope bytes. Release
    // Vertex0 lowers the cursor before Vertex1, leaving V H1 despite empty.
    auto wanted = source;
    Writer header, body, owner, top, lines, plane;
    for (int h : {1, -1, -1, -1, -1, -1})
        header.i32(h);
    header.u8(0xb4);
    for (int i = 0; i < 6; ++i)
        body.section({});
    body.u8(0xb5);
    owner.section(header.data);
    owner.section(body.data);
    owner.u8(0xb6);
    wanted.layers[0].specific = owner.data;
    top.i32(0);
    top.i32(0);
    top.u8(0xa1);
    lines.i32(0);
    lines.u8(0xb2);
    plane.section(top.data);
    plane.section(lines.data);
    plane.u8(0xc3);
    wanted.layers[0].planes[0].specific = plane.data;
    return wanted;
}
DocumentData paint_line(int depth = 32, unsigned root = 0x21200000, unsigned alias = 0x21110001, bool equal = false) {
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
    auto& m = a.base.models[0].value;
    m.line = 0;
    m.scalars = {128, 128, 385, 385, 111, 111, 402, 402};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41800000;
    line.color = 0xffffffff00000000ull;
    line.archived_bounds = {111, 111, 402, 402};
    a.base.lines = {{0, line, {0xe8}}};
    a.base.high_water[5] = 0;
    if (equal) {
        a.faces.push_back({1, {1, a.faces[0].value.flags, a.faces[0].value.color, -1}, {0xe9}});
        a.regions[1].value.faces = {1};
        a.face_high_water[2] = 1;
        Writer p;
        refs(p, {0, 1});
        refs(p, {});
        refs(p, {});
        p.u8(0xbe);
        owner.planes[0].specific = p.data;
    }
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
DocumentData expected_soft(const DocumentData& source) {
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
void platform_mask_edge() {
    joint_oracle::Graph g;
    g.vertices = {{0, 16, 8, {0}, {}}, {1, 16, 64, {0}, {}}};
    g.subs = {{0, 0, 1, 16, 36, 0, {}, {}}};
    g.models = {{0, {0}, 0, 2, {16, 8, 17, 65}, {8, 0, 25, 73}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {8, 0, 25, 73}, {}}};
    g.planes = {{{0, 1}, {0}, {0}}};
    g.high_water = {1, -1, 0, 0, -1, 0};
    BinaryMask mask(64, 64);
    mask.set(1, 2);
    for (int mode : {1, 2})
        for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
            auto base = decode_cel(joint_oracle::fixture(g, 32));
            base.dga = true;
            Document doc(base);
            const std::array<std::size_t, 1> planes{0};
            VectorEraserPacket data{{1, 2, 1, 1}, &mask, 1, 144, platform};
            auto settings = whole();
            settings.pattern_raw = 1;
            settings.vector_eraser_type = mode;
            const auto result = vector_eraser_detail::execute_stylos_line_release(doc, doc.data, settings, data, {},
                                                                                  planes, {}, [] { return true; }, {});
            const bool removed = platform == StylosInputPlatform::Win32;
            check(result.handled && result.error.empty() && result.performed == removed && doc.can_undo() == removed,
                  "Whole and Trim hit the isolated quadratic on the boundary only on Win32");
            auto saved = decode_cel(encode_cel(doc.data));
            check(vector_line_plane_references(*saved.active_plane()).empty() == removed,
                  "the drawing child retains the native mask outcome after save");
        }
}
void direct() {
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u})
            for (unsigned alias : {0x21210001u, 0x21220001u}) {
                const auto source = decode_cel(vector_line_fixture(depth, root, alias, -5, 3));
                const auto before = encode_cel(source);
                const auto wanted = expected_empty_line(source);
                Document document(source);
                document.region_selection.state = SelectionLayerState::Rectangle;
                const auto image = source.composite(depth);
                check(image.pixel(13, 11).a != 0, "actual initial Vert-Line is drawn before Whole release");
                const auto result = execute_vector_eraser(document, whole(), rectangle());
                check(result.handled && result.performed && result.storage_changed && result.history_recorded &&
                          result.mode_bits == 0x22 && result.erased_lines == 1,
                      "public Whole mode consumes native0x22 and records exactly one erased LC");
                check(
                    encode_cel(document.data) == encode_cel(wanted) && encode_cel(source) == before,
                    "public deep release matches complete independent CEL graph/H/owner/suffix bytes and immutable source");
                check(result.immediate_dirty == VectorBounds{112, 112, 401, 145} &&
                          result.context_dirty == result.immediate_dirty && result.dirty == Rect{7, 7, 19, 3} &&
                          result.document_damage == Rect{2, 10, 19, 3},
                      "Whole source LC saved box owns immediate/context and explicit pixel/document damage");
                const auto output = encode_cel(document.data);
                const auto reopened = decode_cel(output);
                check(encode_cel(reopened) == retas_test::load_expectation::file(output) &&
                          reopened.composite(depth).pixel(13, 11).a == 0,
                      "real deep release CEL reopens and its complete rendered line disappears");
                check(document.region_selection.state == SelectionLayerState::Rectangle &&
                          document.data.layers[0].runtime_vector_high_water[0] == 1 &&
                          document.data.layers[0].runtime_vector_high_water[2] == -1 &&
                          document.data.layers[0].runtime_vector_high_water[3] == -1 &&
                          document.data.layers[0].runtime_vector_high_water[5] == -1,
                      "actual cursor lowering preserves native H and current selection");
                document.undo();
                check(typed_equal(document.data, decode_cel(before)) && !document.can_undo() &&
                          document.region_selection.state == SelectionLayerState::Rectangle,
                      "one public Undo restores native pre-stroke fields and selection");
                document.redo();
                check(typed_equal(document.data, decode_cel(output)) && !document.can_redo(),
                      "one public Redo restores full Whole release");
            }
}
void soft() {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u}) {
                const auto source = paint_line(depth, root, alias);
                const auto before = encode_cel(source),
                           wanted = encode_cel(retas_test::bound_fields(expected_soft(source)));
                Document document(source);
                const auto result = execute_vector_eraser(document, whole(), {{7, 7, 19, 19}, nullptr, 1});
                check(result.handled && result.performed && result.history_recorded && result.erased_lines == 1,
                      "Paint Whole uses real pure-Line soft release and pending Region materializer");
                check(
                    encode_cel(document.data) == wanted && encode_cel(source) == before,
                    "unequal side materials preserve live MC/SC/Loops/Faces while only LC and backlink release match complete CEL literal");
                const auto reopened = decode_cel(encode_cel(document.data));
                const auto graph = decode_vector_paint_archive(reopened.layers[0]);
                check(graph.base.models.size() == 1 && graph.base.subcurves.size() == 4 && graph.loops.size() == 1 &&
                          graph.regions.size() == 2 && graph.faces.size() == 1 && graph.base.models[0].value.line == -1,
                      "side material comparison retains real unoutlined boundary graph and its Face");
                check(reopened.composite(depth).pixel(12, 12) == Pixel::rgba8(255, 0, 0) &&
                          reopened.composite(depth).pixel(7, 12).a == 0,
                      "actual Paint RGBA retains red interior Face and removes blue exterior outline");
                document.undo();
                check(typed_equal(document.data, decode_cel(before)),
                      "Paint Whole Undo restores outline ownership and side graph");
                document.redo();
                check(typed_equal(document.data, decode_cel(wanted)),
                      "Paint Whole Redo restores exact soft release graph");
            }
}
DocumentData seam(int depth, unsigned root, unsigned alias) {
    auto d = make_document(9, 5, depth);
    auto& owner = d.layers[0];
    owner.family = root;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = owner.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    const std::array<VectorFaceVertex, 6> p{{{0, 0}, {64, 0}, {64, 64}, {0, 64}, {128, 0}, {128, 64}}};
    const std::array<std::array<int, 2>, 7> ends{{{0, 1}, {1, 2}, {2, 3}, {3, 0}, {1, 4}, {4, 5}, {5, 2}}};
    for (int i = 0; i < 6; ++i) {
        a.base.vertices.push_back({i, {p[i].x, p[i].y, {}}, {}});
        a.border.vertices.push_back(i);
    }
    for (int i = 0; i < 7; ++i) {
        const auto [first, last] = ends[i];
        a.base.vertices[first].value.subcurves.push_back(i);
        a.base.vertices[last].value.subcurves.push_back(i);
        a.base.subcurves.push_back(
            {i, {first, last, (p[first].x + p[last].x) / 2, (p[first].y + p[last].y) / 2, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = i == 1 ? 0 : -1;
        m.crosspoints = {-1, -1};
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {0, i < 4 ? 0 : 1};
        if (i == 1) {
            m.target_kinds = {1, 1};
            m.targets = {1, 0};
        }
        m.scalars = {std::min(p[first].x, p[last].x),
                     std::min(p[first].y, p[last].y),
                     std::max(p[first].x, p[last].x) + 1,
                     std::max(p[first].y, p[last].y) + 1,
                     0,
                     0,
                     0,
                     0};
        if (i == 1)
            m.scalars = {64, 0, 65, 65, 47, -17, 82, 82};
        a.base.models.push_back({i, m, {}});
        a.border.models.push_back(i);
    }
    a.regions = {{0, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 0, {0, 0, 65, 65}, {}}, {}, {0}}, {}},
                 {1, {{{{4, 1}, {5, 1}, {6, 1}, {1, 0}}, 1, {64, 0, 129, 65}, {}}, {}, {1}}, {}},
                 {2, {{{}, 2, {}, {}}, {0}, {}}, {}}};
    a.loops = {{0, {{{3, 0}, {2, 0}, {6, 0}, {5, 0}, {4, 0}, {0, 0}}, 2, {0, 0, 129, 65}, {}}, {}}};
    a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}, {1, {1, 1, 0xffff00000000ffffull, -1}, {}}};
    a.border.regions = {0, 1, 2};
    a.base.lines = {{0, {{{1, 1}}, 0x41800000, 0xffffffff00000000ull, {47, -17, 82, 82}}, {}}};
    a.base.high_water = {5, -1, 6, 6, -1, 0};
    a.face_high_water = {0, 2, 1, -1, -1, -1};
    Plane paint, line;
    paint.family = 0x22100001;
    line.family = alias;
    paint.common = line.common = a.border.common;
    Writer f, l;
    refs(f, {0, 1});
    refs(f, {});
    refs(f, {});
    refs(l, {0});
    paint.specific = f.data;
    line.specific = l.data;
    owner.planes = {paint, line};
    owner.current_plane = 1;
    owner.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData expected_seam(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_paint_archive(source.layers[0]);
    a.base.vertices[1].value.subcurves = {0, 4};
    a.base.vertices[2].value.subcurves = {2, 6};
    a.base.subcurves.erase(a.base.subcurves.begin() + 1);
    a.base.subcurves[3].value.model = 0;
    a.base.subcurves[5].value.model = 2;
    a.base.models[0].value.subcurves = {0, 4};
    a.base.models[0].value.scalars = {0, 0, 129, 1, 0, 0, 0, 0};
    a.base.models[2].value.subcurves = {6, 2};
    a.base.models[2].value.scalars = {0, 64, 129, 65, 0, 0, 0, 0};
    for (int id : {0, 2, 3, 5})
        a.base.models[id].value.targets[1] = 3;
    std::erase_if(a.base.models, [](const auto& m) { return m.index == 1 || m.index == 4 || m.index == 6; });
    a.border.models = {0, 2, 3, 5};
    a.base.lines.clear();
    a.base.high_water[5] = -1;
    a.loops[0].value.members = {{3, 0}, {2, 0}, {5, 0}, {0, 0}};
    a.regions.erase(a.regions.begin(), a.regions.begin() + 2);
    a.regions.push_back({3, {{{{0, 1}, {5, 1}, {2, 1}, {3, 1}}, 3, {0, 0, 129, 65}, {}}, {}, {2}}, {}});
    a.border.regions = {2, 3};
    a.faces = {{2, {3, 1, 0xffff00000000ffffull, -1}, {}}};
    a.face_high_water[1] = 3;
    a.face_high_water[2] = 2;
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer f, l;
    refs(f, {2});
    refs(f, {});
    refs(f, {});
    refs(l, {});
    d.layers[0].planes[0].specific = f.data;
    d.layers[0].planes[1].specific = l.data;
    return d;
}
void dissolution() {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u}) {
                const auto source = seam(depth, root, alias);
                const auto before = encode_cel(source), wanted = encode_cel(expected_seam(source));
                Document d(source);
                const auto r = execute_vector_eraser(d, whole(), {{4, 0, 1, 4}, nullptr, 1});
                check(r.handled && r.performed && r.history_recorded && r.erased_lines == 1,
                      "public Whole removes actual colored seam before pending equivalent-material dissolution");
                check(
                    encode_cel(d.data) == wanted && encode_cel(source) == before,
                    "actual pending Regions rebuild contour/Face ownership and deeply release old seam with complete independent sparse-H CEL literal");
                check(r.immediate_dirty == VectorBounds{47, -17, 82, 82} &&
                          r.context_dirty == VectorBounds{0, -17, 129, 82},
                      "Whole caller LC damage stays separate from materializer expanded context");
                const auto reopened = decode_cel(wanted);
                check(encode_cel(decode_cel(encode_cel(d.data))) == retas_test::load_expectation::file(wanted) &&
                          reopened.composite(depth).pixel(2, 2) == Pixel::rgba8(255, 0, 0) &&
                          reopened.composite(depth).pixel(4, 2) == Pixel::rgba8(255, 0, 0) &&
                          reopened.composite(depth).pixel(6, 2) == Pixel::rgba8(255, 0, 0),
                      "real reopened RGBA has continuous red panels after blue seam and its topology disappear");
                d.undo();
                check(typed_equal(d.data, decode_cel(before)),
                      "dissolving Whole Undo restores old MC/LC/Loop/Region/Face graph");
                d.redo();
                auto replayed = expected_seam(source);
                {
                    auto a = decode_vector_paint_archive(replayed.layers[0]);
                    if (root == 0x21200000u)
                        a.border.vertices = {0, 1, 4, 5, 2, 3};
                    replayed.layers[0].specific = encode_vector_paint_archive(a);
                }
                check(typed_equal(d.data, replayed), "dissolving Whole Redo restores native merged material graph");
            }
}
void predicates() {
    auto settings = whole();
    const auto source = decode_cel(vector_line_fixture());
    const auto before = encode_cel(source);
    {
        auto data = source;
        const auto r = apply_vector_eraser(data, settings, {{1, 1, 2, 2}, nullptr, 1});
        check(r.handled && !r.performed && r.mode_bits == 0x22 && encode_cel(data) == before,
              "saved LC scope miss is a handled immutable no-op");
    }
    {
        auto data = source;
        const auto r = apply_vector_eraser(data, settings, {{8, 8, 0, 2}, nullptr, 1});
        check(r.handled && !r.performed && encode_cel(data) == before, "empty half-open work rectangle accepts no LC");
    }
    for (int scale : {1, 4}) {
        BinaryMask mask(32 * scale, 24 * scale);
        mask.set(12 * scale, 8 * scale);
        auto data = source;
        settings.pattern_raw = 1;
        const auto r = apply_vector_eraser(data, settings, {{10, 7, 5, 3}, &mask, scale});
        check(r.handled && r.performed && r.erased_lines == 1 &&
                  encode_cel(data) == encode_cel(expected_empty_line(source)),
              "actual circle/pressure producer mask uses recovered1x/4x density and whole-LC any predicate");
    }
    for (int width : {13, 47}) {
        BinaryMask mask(width, 10);
        mask.set(12, 8);
        auto data = source;
        const auto r = apply_vector_eraser(data, whole(), {{10, 7, 5, 3}, &mask, 1});
        check(r.handled && r.performed && encode_cel(data) == encode_cel(expected_empty_line(source)),
              "cropped and expanded actual carriers retain native scope hits");
    }
    {
        BinaryMask mask(25, 17);
        mask.set(24, 16);
        auto data = source;
        const auto r = apply_vector_eraser(data, whole(), {{0, 0, 25, 17}, &mask, 1, source.base.dpi * 2});
        check(r.handled && r.performed && encode_cel(data) == encode_cel(expected_empty_line(source)),
              "stale twofold mask DPI uses document-to-actual-mask scale independent of bounds scale");
    }
    {
        BinaryMask mask(25, 17);
        mask.set(24, 16);
        auto data = source;
        const auto r = apply_vector_eraser(data, whole(), {{0, 0, 25, 17}, &mask, 1, source.base.dpi});
        check(r.handled && !r.performed && encode_cel(data) == before,
              "same physical mask with ordinary DPI misses the center curve");
    }
    {
        BinaryMask mask(32, 24);
        mask.set(12, 9);
        auto data = source;
        const auto r = apply_vector_eraser(data, settings, {{10, 7, 5, 3}, &mask, 1});
        check(r.handled && !r.performed && encode_cel(data) == before,
              "LC stroke-box overlap alone cannot replace original center-curve mask predicate");
    }
    for (int fault = 0; fault < 9; ++fault) {
        auto data = source;
        auto options = whole();
        auto packet = rectangle();
        if (fault == 0)
            options.vector_eraser_type = -1;
        if (fault == 1)
            options.vector_eraser_type = 3;
        if (fault == 2)
            options.pattern_raw = 1;
        if (fault == 3)
            packet.mask_scale = 2;
        if (fault == 4)
            packet.bounds.width = -1;
        if (fault == 5)
            data.layers[0].common.flags[0] = 1;
        if (fault == 6)
            data.layers[0].planes[0].common.flags[1] = 0;
        if (fault == 7)
            data.layers[0].planes[0].common.resolution = 144;
        if (fault == 8)
            data.layers[0].planes[0].family = 0x21110001;
        const auto raw = encode_cel(data);
        const auto r = apply_vector_eraser(data, options, packet);
        check(!r.handled && !r.cancelled && !r.error.empty() && encode_cel(data) == raw,
              "unsupported mode/density/prelude/target rejects atomically with concrete error");
    }
    {
        BinaryMask wrong(32, 25);
        auto data = source;
        const auto r = apply_vector_eraser(data, whole(), {{0, 0, 32, 24}, &wrong, 1});
        check(r.handled && !r.performed && encode_cel(data) == before,
              "independently sized empty carrier produces a handled no-hit");
    }
    {
        auto data = paint_line();
        auto a = decode_vector_paint_archive(data.layers[0]);
        a.loops[0].value.region = -1;
        a.regions[1].value.holes.clear();
        data.layers[0].specific = encode_vector_paint_archive(a);
        const auto raw = encode_cel(data);
        const auto r = apply_vector_eraser(data, whole(), {{7, 7, 19, 19}, nullptr, 1});
        check(!r.handled && encode_cel(data) == raw,
              "unrecovered pending NULL Region prelude rejects without publishing partial soft release");
    }
    {
        std::stop_source stopped;
        stopped.request_stop();
        Document document(source);
        const auto r = execute_vector_eraser(document, whole(), rectangle(), stopped.get_token());
        check(r.cancelled && r.handled && !r.history_recorded && !document.can_undo() &&
                  encode_cel(document.data) == before,
              "pre-cancelled public release preserves CEL and history");
    }
    {
        Document document(source);
        const auto r = execute_vector_eraser(document, whole(), {{0, 0, 1, 1}, nullptr, 1});
        check(r.handled && !r.history_recorded && !document.can_undo(), "no-hit release creates no Undo item");
    }
}
void limits() {
    for (int fault : {0, 1, 2}) {
        auto source = decode_cel(vector_line_fixture());
        if (fault == 0)
            source.layers[0].specific.resize(2);
        if (fault == 1)
            source.layers[0].current_plane = -1;
        if (fault == 2)
            source.layers[0].common.width = capacity::extent + 1;
        const auto before = source.layers[0].specific;
        const auto r = apply_vector_eraser(source, whole(), rectangle());
        check(!r.handled && !r.error.empty() && source.layers[0].specific == before,
              "invalid vector framing, child selection and dimensions refuse atomically");
    }
    {
        auto source = decode_cel(vector_line_fixture());
        auto graph = decode_vector_line_archive(source.layers[0]);
        for (int id = 2; id <= 4096; ++id)
            graph.vertices.push_back({id, {0, 0, {}}, {}});
        graph.high_water[0] = 4096;
        source.layers[0].specific = encode_vector_line_archive(graph);
        auto r = apply_vector_eraser(source, whole(), rectangle());
        check(r.handled && r.performed && decode_vector_line_archive(source.layers[0]).lines.empty(),
              "representable extra vertices preserve eraser operation");
    }
    {
        auto data = decode_cel(vector_line_fixture());
        const auto before = encode_cel(data);
        auto layer = data.layers[0];
        auto graph = decode_vector_line_archive(layer);
        std::uint64_t wire = layer.specific.size(),
                      nodes = graph.vertices.size() + graph.subcurves.size() + graph.models.size() + graph.lines.size(),
                      references = 7, storage{}, work = vector_material_detail::max_work;
        vector_graph_detail::Editor e(graph, nullptr, layer, 0, wire, nodes, references, storage, work, {});
        bool rejected{};
        try {
            vector_eraser_detail::erase_whole(e, nullptr, 0, {0},
                                              vector_probe_detail::Scope::rectangle({128, 112, 144, 160}));
        } catch (const std::length_error&) {
            rejected = true;
        }
        check(rejected && encode_cel(data) == before,
              "real private Whole consumer honors aggregate work limit before graph deletion");
    }
}
void lifecycle() {
    for (int depth : {32, 64}) {
        auto source = decode_cel(vector_line_fixture(depth));
        auto a = decode_vector_line_archive(source.layers[0]);
        a.models[0].value.flags = 0x31;
        a.models[0].value.crosspoints = {64, 66};
        a.subcurves[0].value.scales = {5, 7};
        a.scales = {{5, {0x3f000000, 0x7fc12345}, {0xe1}}, {7, {0x3f800000, 0xffc12345}, {0xe2}}};
        VectorCrosspoint cp;
        cp.words = {2, 4, 0x7fc12345, 0xffc12345, 112, 128, 112, 112, 128, 128, 0, 0, 144, 128};
        a.crosspoints = {{64, cp, {0xe3}}, {66, cp, {0xe4}}};
        a.high_water[1] = 7;
        a.high_water[4] = 66;
        source.layers[0].specific = encode_vector_line_archive(a);
        const auto before = encode_cel(source);
        auto wanted = expected_empty_line(source);
        Writer header, body, owner;
        for (int h : {1, 7, -1, -1, 66, -1})
            header.i32(h);
        header.u8(0xb4);
        for (int i = 0; i < 6; ++i)
            body.section({});
        body.u8(0xb5);
        owner.section(header.data);
        owner.section(body.data);
        owner.u8(0xb6);
        wanted.layers[0].specific = owner.data;
        Document document(source);
        const auto result = execute_vector_eraser(document, whole(), rectangle());
        check(
            result.handled && result.performed && encode_cel(document.data) == encode_cel(wanted),
            "deep Whole releases actual retained CP and raw variable-width nodes with independent sparse pool-H CEL literal");
        check(document.data.layers[0].runtime_vector_high_water[1] == 7 &&
                  document.data.layers[0].runtime_vector_high_water[4] == 66,
              "sparse CP/profile pools retain native H without materializing high-water holes");
        document.undo();
        check(typed_equal(document.data, source),
              "CP/width Undo restores live raw fields without applying CEL load-time endpoint normalization");
        document.redo();
        check(typed_equal(document.data, wanted), "CP/width sparse releases Redo native copied fields");
        for (int fault : {0, 1}) {
            auto malformed = source;
            auto graph = decode_vector_line_archive(malformed.layers[0]);
            if (fault == 0)
                graph.models[0].value.crosspoints = {64, 64};
            else
                graph.lines[0].value.members.push_back({0, 0});
            malformed.layers[0].specific = encode_vector_line_archive(graph);
            const auto raw = encode_cel(malformed);
            Document rejected(malformed);
            const auto answer = execute_vector_eraser(rejected, whole(), rectangle());
            check(!answer.handled && !answer.history_recorded && !rejected.can_undo() &&
                      encode_cel(rejected.data) == raw &&
                      rejected.data.layers[0].runtime_vector_high_water ==
                          malformed.layers[0].runtime_vector_high_water,
                  "codec-valid shared CP/repeated MC rejects atomically despite staged native release work");
        }
    }
}
void admission_order() {
    for (int fault = 0; fault < 4; ++fault) {
        auto data = decode_cel(vector_line_fixture());
        auto settings = whole();
        data.preview.resize(2 * 1024 * 1024);
        if (fault == 0)
            settings.vector_eraser_type = 3;
        if (fault == 1)
            settings.pattern_raw = 1;
        if (fault == 2)
            data.layers[0].opaque = true;
        if (fault == 3)
            data.layers[0].planes[0].opaque = true;
        Document document(std::move(data));
        const auto before = document.data.layers[0].specific;
        allocation_probe::large = 0;
        allocation_probe::watched = true;
        auto result = execute_vector_eraser(document, settings, rectangle());
        allocation_probe::watched = false;
        check(!result.handled && !result.error.empty() && allocation_probe::large == 0,
              "unsupported targets and settings refuse before cloning preview storage");
        check(!document.can_undo() && document.data.layers[0].specific == before &&
                  document.data.preview.size() == 2 * 1024 * 1024,
              "early refusal preserves source and history");
    }
    {
        Document document(decode_cel(vector_line_fixture()));
        document.data.preview.resize(4 * 1024 * 1024);
        document.transact("large old history", [](DocumentData& d) { d.preview.clear(); });
        allocation_probe::large = 0;
        allocation_probe::watched = true;
        const auto r = execute_vector_eraser(document, whole(), rectangle());
        allocation_probe::watched = false;
        check(r.handled && r.history_recorded && allocation_probe::large == 0,
              "public release never duplicates existing Revision metadata while adding a new history item");
        document.undo();
        check(!decode_vector_line_archive(document.data.layers[0]).lines.empty() && document.can_undo(),
              "new Eraser history stacks above existing large metadata history without consuming it");
        document.undo();
        check(document.data.preview.size() == 4 * 1024 * 1024,
              "older immutable history remains valid after Eraser publication and undo");
    }
    {
        Document document(decode_cel(vector_line_fixture()));
        const auto original = encode_cel(document.data);
        document.transact("existing history", [](DocumentData& d) { d.layers[0].common.name = {0x61}; });
        document.data.preview.resize(2 * 1024 * 1024, 0x7a);
        document.region_selection.state = SelectionLayerState::Rectangle;
        const auto before = encode_cel(document.data);
        const auto high_water = document.data.layers[0].runtime_vector_high_water;
        std::stop_source stop;
        // Candidate preview is allocation1. Allocation2 is the transaction's
        // rollback preview: cancellation arrives before its callback publishes.
        allocation_probe::large = 0;
        allocation_probe::cancel_at = 2;
        allocation_probe::cancel_source = &stop;
        allocation_probe::watched = true;
        const auto r = execute_vector_eraser(document, whole(), rectangle(), stop.get_token());
        allocation_probe::watched = false;
        allocation_probe::cancel_source = nullptr;
        check(stop.stop_requested() && allocation_probe::large == 2 && r.handled && r.cancelled && !r.performed &&
                  !r.storage_changed && !r.history_recorded,
              "cancellation during transaction rollback snapshot is observed before prepared graph publication");
        check(encode_cel(document.data) == before && document.data.layers[0].runtime_vector_high_water == high_water &&
                  document.region_selection.state == SelectionLayerState::Rectangle && document.can_undo() &&
                  !document.can_redo(),
              "post-entry cancellation preserves complete CEL/H/selection and existing history");
        document.undo();
        check(encode_cel(document.data) == original && !document.can_undo(),
              "cancelled publication adds no history above the original transaction");
    }
}
}  // namespace
int main() {
    try {
        platform_mask_edge();
        direct();
        soft();
        dissolution();
        predicates();
        limits();
        lifecycle();
        admission_order();
        std::cout << checks << " vector Eraser checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
