#include "../src/document/modal_document_guard.hpp"
#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/vector_fill_menu.hpp"
#include "retas/fill.hpp"
#include "retas/gradation_tool.hpp"
#include "retas/shape_tool.hpp"
#include "retas/polyline_tool.hpp"
#include "../src/vector/vector_tool_output_admission.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/vector/vector_polyline_paint.hpp"
#include <iostream>
#include <filesystem>
#include <cstdlib>
#include <new>
// Read-only research oracle. No command/mutation kernel creates these expected
// fields. Not a native-runtime golden; parent validates once new APIs exist.
#include "vector_document_geometry_fixture.hpp"

namespace paint_edit_research {
using namespace retas;
using retas_test::typed_equal;
using namespace retas_test;
enum class Layout { FourRectangles, EmptyExterior, FourOutlinedRectangles };
constexpr std::uint64_t incoming = 0x4567abcd23451234ull;
constexpr std::array<Rect, 4> rectangles{{{2, 2, 4, 4}, {10, 2, 4, 4}, {2, 10, 4, 4}, {10, 10, 4, 4}}};
inline Bytes common(int width, int height, int depth, double dpi, bool marker) {
    Writer w;
    w.i32(width);
    w.i32(height);
    w.i32(depth);
    w.f64(dpi);
    w.string("edit literal");
    for (int n : {0, 1, 1, marker ? 1 : 0, 0})
        w.i32(n);
    w.u64(0);
    w.i32(0);
    w.i32(0);
    for (int n = 0; n < 2; ++n) {
        w.f64(0);
        w.i32(-1);
        w.f64(0);
    }
    w.i32(100);
    w.i32(1);
    w.i32(1);
    w.u8(0x91);
    return w.data;
}
inline Bytes file(int depth, std::uint32_t family, const Bytes& owner, const Bytes& plane) {
    Writer b;
    const auto length = [&](double n) {
        b.f64(n);
        b.i32(0);
        b.f64(144);
    };
    length(16);
    length(16);
    b.i32(0);
    for (int n = 2; n < 14; ++n)
        length(n);
    b.f64(100);
    length(16);
    length(16);
    b.f64(144);
    b.f64(144);
    b.i32(0);
    b.u8(0x92);
    Writer child;
    child.section(common(0, 0, 0, 2304, true));
    child.section(plane);
    child.u8(0x93);
    Writer planes;
    planes.i32(1);
    planes.i32(0);
    planes.u32(0x22100001);
    planes.section(child.data);
    planes.u8(0x94);
    Writer layer;
    layer.section(common(16, 16, depth, 144, true));
    layer.section(owner);
    layer.section(planes.data);
    layer.u8(0x95);
    Writer layers;
    layers.i32(1);
    layers.i32(0);
    layers.u32(family);
    layers.section(layer.data);
    layers.u8(0x96);
    Writer out;
    out.raw(ascii("CCEL"));
    out.u16(0x100);
    out.section(Bytes{0xca, 0xfe});
    out.section(b.data);
    out.section(layers.data);
    out.u8(0x97);
    return out.data;
}
inline Bytes gradient() {
    Writer w;
    w.u32(0x55aa0001);
    vector_refs(w, {0, 1});
    vector_refs(w, {1, 2});
    for (int n : {0, 0, 256, 0})
        w.i32(n);
    w.u32(0x7fc12345);
    w.u8(0xe3);
    return w.data;
}
inline Bytes texture(int depth) {
    // Independent embedded-image wire helper, then only its fixture backlink
    // is framed anew; no command under investigation is invoked.
    auto t = decode_vector_texture(vector_texture_leaf(depth));
    t.faces = {3};
    return encode_vector_texture(t);
}
inline Bytes source(int depth = 64, std::uint32_t family = 0x21200000, Layout layout = Layout::FourRectangles,
                    bool marked = true) {
    const bool empty = layout == Layout::EmptyExterior;
    VectorWirePools base, face;
    const auto loop = [&](int model, int selector, int region, VectorBounds box, bool populated) {
        Writer w;
        w.i32(populated ? 1 : 0);
        if (populated) {
            w.i32(model);
            w.i32(selector);
        }
        w.i32(region);
        for (int n : {box.left, box.top, box.right, box.bottom})
            w.i32(n);
        w.u8(0xa4);
        return w.data;
    };
    if (!empty)
        for (int i = 0; i < 4; ++i) {
            const auto r = rectangles[std::size_t(i)];
            const int x = r.x * 16, y = r.y * 16, z = (r.x + r.width) * 16, b = (r.y + r.height) * 16;
            const std::array<std::array<int, 2>, 4> points{{{x, y}, {z, y}, {z, b}, {x, b}}};
            for (int j = 0; j < 4; ++j) {
                const int id = 4 * i + j, prev = 4 * i + (j + 3) % 4, next = 4 * i + (j + 1) % 4;
                Writer v;
                v.i32(points[j][0]);
                v.i32(points[j][1]);
                vector_refs(v, {id, prev});
                v.u8(0xa1);
                base[0].push_back({id, v.data});
                Writer s;
                s.i32(id);
                s.i32(next);
                s.i32((points[j][0] + points[(j + 1) % 4][0]) / 2);
                s.i32((points[j][1] + points[(j + 1) % 4][1]) / 2);
                s.i32(i);
                vector_refs(s, {});
                s.u8(0xa2);
                base[2].push_back({id, s.data});
            }
            const VectorBounds box{x, y, z + 1, b + 1};
            Writer m;
            m.i32(4);
            for (int j = 0; j < 4; ++j)
                m.i32(4 * i + j);
            m.u32(layout == Layout::FourOutlinedRectangles ? 0x43u : 3u);
            m.i32(-1);
            m.i32(0);
            m.i32(i);
            m.i32(1);
            m.i32(i);
            for (int n : {x, y, z + 1, b + 1, 0, 0, 0, 0})
                m.i32(n);
            m.i32(-1);
            m.i32(-1);
            m.u8(0xa3);
            base[3].push_back({i, m.data});
            face[0].push_back({i, loop(i, 0, 4, box, true)});
            Writer region;
            region.section(loop(i, 1, i, box, true));
            vector_refs(region, {});
            region.i32(1);
            region.i32(i);
            region.u8(0xa5);
            face[1].push_back({i, region.data});
        }
    Writer exterior;
    exterior.section(loop(0, 0, empty ? 0 : 4, {}, false));
    if (empty)
        vector_refs(exterior, {});
    else
        vector_refs(exterior, {0, 1, 2, 3});
    if (empty)
        vector_refs(exterior, {0, 1, 2, 3});
    else
        vector_refs(exterior, {});
    exterior.u8(0xa5);
    face[1].push_back({empty ? 0 : 4, exterior.data});
    const std::array<std::uint32_t, 4> kinds{1, 2, 2, 4};
    for (int i = 0; i < 4; ++i) {
        Writer f;
        f.i32(empty ? 0 : i);
        const bool flag = marked && (!empty || i < 2);
        f.u32((0xa0000000u + std::uint32_t(i) * 0x10000000u) | (flag ? 0x10000u : 0u) | kinds[i]);
        if (i == 0)
            f.u64(0x1234333322221111ull);
        else
            f.i32(0);
        f.u8(0xa6);
        face[2].push_back({i, f.data});
    }
    const auto nodes = vector_material_nodes();
    for (int i = 0; i < 2; ++i)
        face[3].push_back({i, nodes[std::size_t(i)]});
    face[4].push_back({0, gradient()});
    face[5].push_back({0, texture(depth)});
    Writer bh, fh;
    for (int n : empty ? std::array<int, 6>{-1, -1, -1, -1, -1, -1} : std::array<int, 6>{15, -1, 15, 3, -1, -1})
        bh.i32(n);
    for (int n : empty ? std::array<int, 6>{-1, 0, 3, 1, 0, 0} : std::array<int, 6>{3, 4, 3, 1, 0, 0})
        fh.i32(n);
    bh.u8(0xa7);
    fh.u8(0xa8);
    Writer core;
    core.section(bh.data);
    core.section(fh.data);
    core.section(vector_pools(base));
    core.section(vector_pools(face));
    core.u8(0xa9);
    Writer top, bs, border;
    top.i32(empty ? 0 : 16);
    if (!empty)
        for (int i = 0; i < 16; ++i)
            top.i32(i);
    top.i32(empty ? 0 : 4);
    if (!empty)
        for (int i = 0; i < 4; ++i)
            top.i32(i);
    top.u8(0xba);
    bs.section(top.data);
    bs.i32(empty ? 1 : 5);
    for (int i = 0; i < (empty ? 1 : 5); ++i)
        bs.i32(i);
    bs.u8(0xbb);
    border.section(common(0, 0, 0, 2304, false));
    border.section(bs.data);
    border.u8(0xbc);
    Writer owner;
    owner.section(core.data);
    owner.section(border.data);
    owner.u8(0xbd);
    Writer ps;
    vector_refs(ps, {0, 1, 2, 3});
    vector_refs(ps, {0});
    vector_refs(ps, {0});
    ps.u8(0xbe);
    return file(depth, family, owner.data, ps.data);
}
inline DocumentData expected_color(const Bytes& input, bool change_gray, std::uint64_t color = incoming) {
    auto d = decode_cel(input);
    auto a = decode_vector_paint_archive(d.layers[0]);
    const auto forced = color | 0xffff000000000000ull;
    // Input to these positive cases has every Face marked, or caller force1.
    for (auto& r : a.faces) {
        const auto old = r.value;
        const auto value = change_gray && ((old.flags & 15) == 1)
                               ? ((forced & 0x0000ffffffffffffull) | (old.color & 0xffff000000000000ull))
                           : change_gray ? forced
                                         : color;
        r.value.flags = (old.flags & 0xfffffff1u) | 1;
        r.value.color = value;
        r.value.material = -1;
    }
    a.gradnodes.clear();
    a.gradations.clear();
    a.textures.clear();
    a.face_high_water[3] = 1;
    a.face_high_water[4] = a.face_high_water[5] = -1;
    d.layers[0].runtime_vector_high_water[9] = 1;
    d.layers[0].runtime_vector_high_water[10] = -1;
    d.layers[0].runtime_vector_high_water[11] = -1;
    Writer ps;
    vector_refs(ps, {0, 1, 2, 3});
    vector_refs(ps, {});
    vector_refs(ps, {});
    ps.u8(0xbe);
    d.layers[0].planes[0].specific = ps.data;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
inline DocumentData expected_clear(const Bytes& input) {
    auto d = decode_cel(input);
    auto a = decode_vector_paint_archive(d.layers[0]);
    // Valid for EmptyExterior or FourOutlinedRectangles:5BE4F0 performs no
    // boundary dissolve. Faces release0,1,2,3 in native Region order. Native
    // cursor drops to0 on first release, leaving H3 after all records retire.
    a.faces.clear();
    a.gradnodes.clear();
    a.gradations.clear();
    a.textures.clear();
    for (auto& r : a.regions)
        r.value.faces.clear();
    a.face_high_water[2] = 3;
    a.face_high_water[3] = 1;
    a.face_high_water[4] = a.face_high_water[5] = -1;
    d.layers[0].runtime_vector_high_water[8] = 3;
    d.layers[0].runtime_vector_high_water[9] = 1;
    d.layers[0].runtime_vector_high_water[10] = -1;
    d.layers[0].runtime_vector_high_water[11] = -1;
    Writer ps;
    for (int i = 0; i < 3; ++i)
        ps.i32(0);
    ps.u8(0xbe);
    d.layers[0].planes[0].specific = ps.data;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
inline std::vector<Pixel> expected_rgba(int depth, bool change_gray, bool clear = false,
                                        std::uint64_t color = incoming) {
    std::vector<Pixel> out(16 * 16);
    if (clear)
        return out;
    for (std::size_t i = 0; i < rectangles.size(); ++i) {
        auto p = Pixel{std::uint16_t(color), std::uint16_t(color >> 16), std::uint16_t(color >> 32),
                       std::uint16_t(color >> 48)};
        if (change_gray)
            p.a = i == 0 ? 0x1234 : 0xffff;
        if (depth == 32)
            p = Pixel::rgba8(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8);
        const auto r = rectangles[i];
        for (int y = r.y; y < r.y + r.height; ++y)
            for (int x = r.x; x < r.x + r.width; ++x)
                out[std::size_t(y) * 16 + x] = p;
    }
    return out;
}
}  // namespace paint_edit_research

namespace {
using namespace retas;
using namespace paint_edit_research;
int checks{};
std::size_t forbidden{}, watched{}, copies{}, stop_on_copy{};
bool observed{};
std::stop_source* allocation_stop{};
Document* allocation_stale{};
bool count_finish_allocations{};
std::size_t finish_allocations{}, finish_stop_at{};
std::stop_source* finish_stop{};
constexpr std::size_t owner_hook_bytes = 2 * 1024 * 1024;
Document* owner_hook_document{};
std::size_t owner_hook_at{}, owner_hook_count{};
bool owner_hook_fired{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
VectorFillMenuRequest request(bool gray = false) {
    return {gray ? VectorFillMenuOperation::ChangeGray : VectorFillMenuOperation::Fill, incoming, 0, true};
}
void rgba(const DocumentData& d, bool gray) {
    const auto depth = d.layers[0].common.depth;
    const auto want = expected_rgba(depth, gray);
    const auto raster = d.composite(depth);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            if (raster.pixel(x, y) != want[std::size_t(y) * 16 + x])
                std::cerr << "pixel mismatch " << x << "," << y << " depth" << depth << "\n";
            check(raster.pixel(x, y) == want[std::size_t(y) * 16 + x],
                  "whole256RGBA matches independent WORD literals");
        }
}

DocumentData bound_source(DocumentData d) {
    for (auto& l : d.layers)
        if (l.family == 0x21200000u) {
            auto a = decode_vector_paint_archive(l);
            for (const auto& p : l.planes)
                if (p.family == 0x22100001u || p.family == 0x22100002u) {
                    Reader lists(p.specific);
                    for (int k = 0; k < 3; ++k) {
                        const int n = lists.i32();
                        for (int j = 0; j < n; ++j) {
                            const int id = lists.i32();
                            if (id < 0)
                                continue;
                            if (!k) {
                                auto at = std::ranges::find(a.faces, id, &VectorPoolRecord<VectorArchiveFace>::index);
                                if (at != a.faces.end())
                                    at->value.flags &= ~0x10000000u;
                            } else {
                                auto& pool = k == 1 ? a.gradations : a.textures;
                                auto at = std::ranges::find(pool, id, &VectorPoolRecord<Bytes>::index);
                                if (at == pool.end())
                                    continue;
                                if (k == 1) {
                                    auto g = decode_vector_gradation(at->value);
                                    g.flags &= ~0x10000000u;
                                    at->value = encode_vector_gradation(g);
                                } else {
                                    auto t = decode_vector_texture(at->value);
                                    t.flags &= ~0x10000000u;
                                    at->value = encode_vector_texture(t);
                                }
                            }
                        }
                    }
                }
            l.specific = encode_vector_paint_archive(a);
        }
    return d;
}

void ordinary() {
    for (int depth : {32, 64})
        for (bool gray : {false, true})
            for (unsigned family : {0x21200000u, 0x20800000u}) {
                const auto raw = source(depth, family);
                auto d = decode_cel(raw);
                const auto before = encode_cel(d);
                const auto wanted = encode_cel(expected_color(raw, gray));
                auto r = apply_vector_fill_menu(d, request(gray));
                if (!r.error.empty())
                    std::cerr << r.error << '\n';
                check(r.accepted && r.performed && r.storage_changed && !r.history_recorded,
                      "real direct Fill/Gray material producer");
                check(encode_cel(d) == wanted, "complete12pool CEL matches independent replacement and sparseH oracle");
                rgba(d, gray);
                check(encode_cel(decode_cel(wanted)) == retas_test::load_expectation::file(wanted),
                      "full CEL reopen exact");
                rgba(decode_cel(wanted), gray);
                Document doc(decode_cel(raw));
                auto selection = cleared_selection({}, {16, 16});
                doc.set_region_selection(selection);
                VectorFillMenuSession session(doc, request(gray));
                r = session.finish();
                check(r.history_recorded &&
                          encode_cel(doc.data) == encode_cel(bound_source(expected_color(raw, gray))) &&
                          doc.region_selection == selection,
                      "public session owns VecPaint history");
                doc.undo();
                check(typed_equal(doc.data, decode_cel(before)) && doc.can_redo(), "wholeUndo originalmaterial graph");
                doc.redo();
                check(typed_equal(doc.data, decode_cel(wanted)), "wholeRedo full material graph");
            }
}
DocumentData blank(int depth) {
    auto d = make_document(4, 4, depth);
    auto& l = d.layers[0];
    l.family = 0x21200000;
    l.current_plane = 0;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = l.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xc1}}};
    a.border.regions = {0};
    a.face_high_water[1] = 0;
    l.specific = encode_vector_paint_archive(a);
    Plane p;
    p.family = 0x22100001;
    p.common = a.border.common;
    Writer w;
    for (int i = 0; i < 3; ++i)
        w.i32(0);
    w.u8(0xc4);
    p.specific = w.data;
    l.planes = {p};
    return d;
}
DocumentData selected_expected(DocumentData d, int side, bool gray) {
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    const int n = side * 16;
    const std::array<std::array<int, 2>, 4> v{{{0, 0}, {n, 0}, {n, n}, {0, n}}};
    for (int i = 0; i < 4; ++i) {
        const int next = (i + 1) % 4;
        const std::vector<int> incident = i ? std::vector<int>{i - 1, i} : std::vector<int>{0, 3};
        a.base.vertices.push_back({i, {v[i][0], v[i][1], incident}, {}});
        a.base.subcurves.push_back({i, {i, next, (v[i][0] + v[next][0]) / 2, (v[i][1] + v[next][1]) / 2, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {0, 2};
        m.crosspoints = {-1, -1};
        m.scalars = {std::min(v[i][0], v[next][0]),
                     std::min(v[i][1], v[next][1]),
                     std::max(v[i][0], v[next][0]) + 1,
                     std::max(v[i][1], v[next][1]) + 1,
                     0,
                     0,
                     0,
                     0};
        a.base.models.push_back({i, m, {}});
    }
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 2, gray ? -1 : 0, -1, -1, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 2};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2,
                         {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 2, {0, 0, n + 1, n + 1}, {}},
                          {},
                          gray ? std::vector<int>{} : std::vector<int>{0}},
                         {}});
    a.loops = {{0, {{{3, 0}, {2, 0}, {1, 0}, {0, 0}}, 0, {0, 0, n + 1, n + 1}, {}}, {}}};
    if (!gray)
        a.faces = {{0, {2, 1, incoming, -1}, {}}};
    Writer w;
    w.i32(gray ? 0 : 1);
    if (!gray)
        w.i32(0);
    w.i32(0);
    w.i32(0);
    w.u8(0xc4);
    l.planes[0].specific = w.data;
    // whole1 on blank ink compares equal empty Face lists across every MC.
    // 5BE4F0 therefore dissolves the rectangle into exterior0. Ascending
    // V/SC/MC releases retain H3; Loop0 drops H to-1, Region2 leaves H2
    // because exterior1 already lowered its free cursor to1.
    if (gray) {
        a.base.vertices.clear();
        a.base.subcurves.clear();
        a.base.models.clear();
        a.loops.clear();
        a.regions.resize(1);
        a.regions[0].value.holes.clear();
        a.border.vertices.clear();
        a.border.models.clear();
        a.border.regions = {0};
        a.face_high_water[0] = -1;
    }
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void selected_pixels(const DocumentData& d, int side, bool gray) {
    auto r = d.composite(d.layers[0].common.depth);
    auto p = Pixel{0x1234, 0x2345, 0xabcd, 0x4567};
    if (d.layers[0].common.depth == 32)
        p = Pixel::rgba8(0x12, 0x23, 0xab, 0x45);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            check(r.pixel(x, y) == (!gray && x < side && y < side ? p : Pixel{}),
                  "selection producer wholeRGBA independent color footprint");
}
void selections() {
    for (int depth : {32, 64})
        for (bool gray : {false, true})
            for (bool full : {false, true}) {
                auto input = blank(depth);
                auto selected = full ? full_selection(2, 2, {}, {4, 4}) : rectangle_selection({0, 0, 2, 2}, {}, {4, 4});
                const int side = full ? 4 : 2;
                auto req = request(gray);
                req.app_flags = 1;
                Document doc(input);
                doc.set_region_selection(selected);
                auto r = execute_vector_fill_menu(doc, req);
                if (!r.error.empty())
                    std::cerr << r.error << '\n';
                check(r.accepted && r.storage_changed && r.history_recorded && r.performed != gray,
                      "whole0 Fill copies ink;whole1 Gray converter-only records positive context");
                check(encode_cel(doc.data) == encode_cel(selected_expected(input, side, gray)),
                      "selection wholeCEL matches independent V/SC/MC/Loop/Region2/Face/H fields");
                selected_pixels(doc.data, side, gray);
                check(r.changed_bounds == (gray ? VectorBounds{} : VectorBounds{0, 0, 32, 32}),
                      "state1 physicalcarrier geometry keeps ORIGINALwork display bounds");
                const auto after = encode_cel(doc.data);
                doc.undo();
                check(typed_equal(doc.data, input), "selected converter historyUndo restores blank fullCEL");
                doc.redo();
                check(typed_equal(doc.data, decode_cel(after)), "selected converterRedo exact");
            }
    for (int depth : {32, 64}) {
        auto input = blank(depth);
        auto sel = rectangle_selection({0, 0, 2, 2}, {}, {4, 4});
        auto mask = std::make_shared<BinaryMask>(4, 4);
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
                mask->set(x, y, true);
        sel.state = SelectionLayerState::Mask;
        sel.mask = mask;
        Document doc(input);
        doc.set_region_selection(sel);
        auto req = request();
        req.app_flags = 1;
        auto r = execute_vector_fill_menu(doc, req);
        if (!r.error.empty())
            std::cerr << r.error << '\n';
        check(r.accepted && !r.performed && !r.storage_changed && !r.history_recorded &&
                  encode_cel(doc.data) == encode_cel(input),
              "tiny32/200mask contour getterNULL preserves wholeCEL and history");
        sel.bounds = {0, 0, 8, 8};
        sel.carrier_size = {8, 8};
        mask = std::make_shared<BinaryMask>(8, 8);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                mask->set(x, y, true);
        sel.mask = mask;
        Document sampled(input);
        sampled.set_region_selection(sel);
        r = execute_vector_fill_menu(sampled, req);
        if (!r.error.empty())
            std::cerr << r.error << '\n';
        check(r.performed && r.history_recorded, "real state3 mask32/200 sampler publishes mapped ink");
        const auto rendered = sampled.data.composite(depth);
        check(rendered.pixel(2, 2) ==
                  (depth == 64 ? Pixel{0x1234, 0x2345, 0xabcd, 0x4567} : Pixel::rgba8(0x12, 0x23, 0xab, 0x45)),
              "mask contour interior WORD pixel is independent fullcolor");
        const auto sampled_after = encode_cel(sampled.data);
        check(encode_cel(decode_cel(sampled_after)) == retas_test::load_expectation::file(sampled_after) &&
                  !sampled.data.has_unrendered_content(),
              "real maskgraph completeCEL reopen and productionconsumer admit");
        sampled.undo();
        check(typed_equal(sampled.data, input), "mask graph Undo fulloriginal");
        sampled.redo();
        check(typed_equal(sampled.data, decode_cel(sampled_after)), "mask graph Redo fulloutput");
        sel.bounds = {0, 0, 2, 2};
        sel.carrier_size = {4, 4};
        sel.state = SelectionLayerState::VectorIndicated;
        sel.mask.reset();
        auto cache = selected_expected(input, 2, false).layers[0];
        cache.family = 0x20800000;
        cache.common.depth = 1;
        auto a = decode_vector_paint_archive(cache);
        a.faces[0].value.color = 0xffff000000000000ull;
        cache.specific = encode_vector_paint_archive(a);
        auto packet = freeze_cached_vector_tool_selection(cache, {}, sel);
        Document frozen(input);
        frozen.set_region_selection(sel);
        r = execute_vector_fill_menu(frozen, req, packet);
        check(r.performed && r.history_recorded &&
                  encode_cel(frozen.data) == encode_cel(selected_expected(input, 2, false)),
              "actualstate4cache reaches exact typed whole0 producer");
        selected_pixels(frozen.data, 2, false);
        a.faces.clear();
        a.regions.back().value.faces.clear();
        Writer w;
        for (int i = 0; i < 3; ++i)
            w.i32(0);
        w.u8(0xc4);
        cache.planes[0].specific = w.data;
        cache.specific = encode_vector_paint_archive(a);
        auto empty_packet = freeze_cached_vector_tool_selection(cache, {}, sel);
        Document empty(input);
        empty.set_region_selection(sel);
        empty.transact("oldRedo", [](DocumentData& d) { d.trailing = {123}; }, HistorySelection::PreserveCurrent);
        empty.undo();
        const auto before = encode_cel(empty.data);
        r = execute_vector_fill_menu(empty, req, empty_packet);
        check(r.accepted && !r.performed && !r.storage_changed && !r.history_recorded && empty.can_redo() &&
                  encode_cel(empty.data) == before,
              "nonnull cache with zeroFacehead is no-copy nohistory and retainsRedo");
        Document missing(input);
        missing.set_region_selection(sel);
        r = execute_vector_fill_menu(missing, req);
        check(!r.accepted && !r.error.empty() && !missing.can_undo() && encode_cel(missing.data) == encode_cel(input),
              "state4missingactualcache atomicreject");
    }
}

void native_fill_alias_boundary() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (int mode : {1, 4})
                for (int state = 0; state <= 4; ++state) {
                    auto input = blank(depth);
                    input.layers[0].family = family;
                    input.active_plane()->common.flags[3] = 1;
                    input.active_plane()->common.opacity_mode = mode;
                    input.preview.resize(2 * 1024 * 1024, 0x71);
                    RegionSelection selected;
                    selected.state = SelectionLayerState(state);
                    selected.bounds = {0, 0, 2, 2};
                    selected.carrier_size = {4, 4};
                    if (state == 3) {
                        auto mask = std::make_shared<BinaryMask>(4, 4);
                        mask->set(0, 0);
                        selected.mask = mask;
                    }
                    auto req = request();
                    req.app_flags = state ? 1 : 0;
                    check(can_apply_vector_fill_menu(input, req, selected),
                          "exact22100001 remains the native Fill query positive control across owner/mode/scope");
                    input.active_plane()->family = 0x22100002;
                    std::optional<FrozenVectorToolSelection> packet;
                    if (state == 4) {
                        auto cache = blank(depth).layers[0];
                        cache.family = 0x20800000;
                        cache.common.depth = 1;
                        packet = freeze_cached_vector_tool_selection(cache, {}, selected);
                    }
                    Document doc(input);
                    doc.set_region_selection(selected);
                    doc.transact(
                        "oldRedo", [](DocumentData& d) { d.trailing.push_back(0xe7); },
                        HistorySelection::PreserveCurrent);
                    doc.undo();
                    const auto before = encode_cel(doc.data);
                    const auto high = doc.data.layers[0].runtime_vector_high_water;
                    const auto generation = doc.state_generation(),
                               selection_generation = doc.region_selection_generation();
                    auto direct = doc.data;
                    forbidden = input.preview.size();
                    observed = false;
                    const bool admitted = can_apply_vector_fill_menu(doc.data, req, selected);
                    const auto applied = apply_vector_fill_menu(direct, req, selected, packet);
                    bool constructor_rejected{};
                    try {
                        VectorFillMenuSession session(doc, req);
                    } catch (const std::invalid_argument&) {
                        constructor_rejected = true;
                    }
                    bool packet_rejected = true;
                    if (packet)
                        try {
                            VectorFillMenuSession session(doc, req, *packet);
                            packet_rejected = false;
                        } catch (const std::invalid_argument&) {
                        }
                    const auto executed =
                        packet ? execute_vector_fill_menu(doc, req, *packet) : execute_vector_fill_menu(doc, req);
                    forbidden = 0;
                    check(
                        !admitted && !applied.accepted && !applied.performed && !applied.storage_changed &&
                            !applied.history_recorded && !applied.error.empty(),
                        "native Fill exact-tag rejection precedes direct material/scope work for secondPaintalias including mode4");
                    check(
                        constructor_rejected && packet_rejected && !executed.accepted && !executed.history_recorded &&
                            !executed.storage_changed && !executed.error.empty() && !observed,
                        "secondPaintalias rejects both Session constructors and execute before owning a2MiB source snapshot");
                    check(encode_cel(direct) == before && encode_cel(doc.data) == before &&
                              doc.data.layers[0].runtime_vector_high_water == high &&
                              doc.region_selection == selected && doc.state_generation() == generation &&
                              doc.region_selection_generation() == selection_generation && doc.can_redo() &&
                              !doc.can_undo(),
                          "excluded Fill alias preserves full CEL/H/selection/generations and retained oldRedo");
                    doc.redo();
                    check(doc.data.trailing.back() == 0xe7,
                          "native alias query rejection leaves actual oldRedo executable");
                }
}
void gates_and_atomic() {
    auto input = decode_cel(source());
    auto req = request();
    auto busy = input;
    busy.layers[0].common.flags[0] = busy.active_plane()->common.flags[0] = 1;
    busy.layers[0].common.flags[2] = busy.active_plane()->common.flags[2] = 0;
    check(can_apply_vector_fill_menu(busy, req) && apply_vector_fill_menu(busy, req).performed,
          "native Fill visible/enabled query omits busy and selected-element gates");
    for (int gate = 0; gate < 6; ++gate) {
        auto bad = input;
        auto r = req;
        if (gate == 0)
            r.owner_enabled = false;
        if (gate == 1)
            bad.layers[0].common.flags[1] = 0;
        if (gate == 2)
            bad.active_plane()->common.flags[1] = 0;
        if (gate == 3)
            bad.active_plane()->family = 0x22100002;
        if (gate == 4)
            bad.active_plane()->common.flags[3] = 0;
        if (gate == 5)
            r.app_flags = 1;
        const auto before = encode_cel(bad);
        check(!can_apply_vector_fill_menu(bad, r) && !apply_vector_fill_menu(bad, r).accepted &&
                  encode_cel(bad) == before,
              "native Fill query rejects precise unavailable scope atomically");
    }
    auto gray = request(true);
    auto alias = input;
    alias.active_plane()->family = 0x22100002;
    check(can_apply_vector_fill_menu(alias, gray) && apply_vector_fill_menu(alias, gray).performed,
          "Gray admits secondPaintalias without Fill exactkind restriction");
    auto mode4 = input;
    mode4.active_plane()->common.opacity_mode = 4;
    const auto mode4_before = encode_cel(mode4);
    check(can_apply_vector_fill_menu(mode4, req) && !can_apply_vector_fill_menu(mode4, gray),
          "native mode4 Fill luma query vsGray query rejection");
    auto mr = apply_vector_fill_menu(mode4, req);
    check(mr.accepted && mr.performed && mode4.active_plane()->common.opacity_mode == 4 &&
              encode_cel(mode4) != mode4_before,
          "exactmode4Fill now publishes withoutretagging savedchildmode");
    check(vector_fill_menu_color(0x123400000000ffffull, 4, VectorFillMenuOperation::Fill) == 0xffff4c834c834c83ull,
          "425E70 WORD red luma literal uses4897/16384 fullopaquealpha");
    Document equal(input);
    check(execute_vector_fill_menu(equal, req).history_recorded, "firstFill history admits");
    auto before = encode_cel(equal.data);
    auto er = execute_vector_fill_menu(equal, req);
    check(er.performed && !er.storage_changed && er.history_recorded && encode_cel(equal.data) == before,
          "equalnativeFacewrites keepbounds andhistory without inventingstoragechange");
    auto unmarked = decode_cel(source(64, 0x21200000, Layout::FourRectangles, false));
    Document zero(unmarked);
    zero.transact("oldRedo", [](DocumentData& d) { d.trailing = {123}; }, HistorySelection::PreserveCurrent);
    zero.undo();
    before = encode_cel(zero.data);
    auto zr = execute_vector_fill_menu(zero, req);
    check(zr.accepted && !zr.performed && !zr.storage_changed && !zr.history_recorded && zero.can_redo() &&
              encode_cel(zero.data) == before,
          "markedplane with no markedFace keeps fulloldmaterials andRedo");
    auto negative = input;
    negative.layers[0].common.x = -20;
    negative.layers[0].common.y = -30;
    Document origin(negative);
    auto nr = execute_vector_fill_menu(origin, req);
    check(nr.performed && nr.dirty == Rect{0, 0, 16, 16} && nr.document_damage == Rect{-20, -30, 16, 16},
          "markedvector bypassesmiss and signedrawdisplay maps negativeownerorigin");
    auto spatial_req = req;
    spatial_req.app_flags = 1;
    Document miss(blank(64));
    miss.set_region_selection(rectangle_selection({20, 20, 2, 2}, {}, {4, 4}));
    before = encode_cel(miss.data);
    auto rr = execute_vector_fill_menu(miss, spatial_req);
    check(rr.accepted && !rr.performed && !rr.storage_changed && !rr.history_recorded &&
              encode_cel(miss.data) == before,
          "spatialwork preflight miss returns before actualgetter/copy");
    for (int mode = 0; mode < 9; ++mode) {
        Document d(input);
        d.transact("oldRedo", [](DocumentData& x) { x.trailing = {123}; }, HistorySelection::PreserveCurrent);
        d.undo();
        VectorFillMenuSession pending(d, req);
        std::stop_source stop;
        if (mode == 0)
            stop.request_stop();
        if (mode == 1)
            d.data.layers[0].specific.push_back(7);
        if (mode == 2)
            d.data.layers[0].runtime_vector_high_water[10] = 7;
        if (mode == 3)
            d.data.active_plane()->specific.push_back(7);
        if (mode == 4)
            d.set_region_selection(rectangle_selection({0, 0, 1, 1}));
        if (mode == 5)
            d.data.layers[0].common.position[1].value = -0.0;
        const auto before_state = modal_detail::frozen(d.data, {});
        const auto before = encode_cel(d.data);
        const auto high = d.data.layers[0].runtime_vector_high_water;
        if (mode == 6) {
            observed = false;
            forbidden = d.data.layers[0].specific.size();
        }
        if (mode >= 7) {
            watched = d.data.layers[0].specific.size();
            copies = 0;
            stop_on_copy = 3;
            if (mode == 7)
                allocation_stop = &stop;
            else
                allocation_stale = &d;
        }
        const auto r = pending.finish(stop.get_token());
        forbidden = watched = stop_on_copy = 0;
        allocation_stop = nullptr;
        allocation_stale = nullptr;
        check(!r.performed && !r.storage_changed && !r.history_recorded &&
                  (r.cancelled || r.stale || !r.error.empty()) && !d.can_undo() && d.can_redo(),
              "cancel/stale/failedallocation/latepublication retains oldRedo and nohistory");
        if (mode != 8)
            check(encode_cel(d.data) == before && d.data.layers[0].runtime_vector_high_water == high,
                  "rejectedstage preserves every sourcebyte and sparseH");
        else {
            auto intentional = before_state;
            intentional.layers[0].runtime_vector_high_water[10] = 999;
            check(r.stale && modal_detail::data_same(d.data, intentional),
                  "latecurrent check preserves exactly the newer liveH identity change without consuming redo");
        }
        if (mode == 6)
            check(observed, "allocation fault actually occurs in owningstage");
        if (mode == 7)
            check(stop.stop_requested() && copies >= 3 && r.cancelled,
                  "latecancel fires during rollback snapshot allocation");
        if (mode == 8)
            check(copies >= 3 && d.data.layers[0].runtime_vector_high_water[10] == 999,
                  "lateidentity mutation actuallyfires during rollback snapshot allocation");
    }
    Document older(input);
    older.data.trailing = Bytes(512 * 1024 + 73, 0x82);
    older.transact(
        "oldlargeUndo", [&](DocumentData& d) { d.trailing = input.trailing; }, HistorySelection::PreserveCurrent);
    VectorFillMenuSession old(older, req);
    forbidden = 512 * 1024 + 73;
    observed = false;
    auto hr = old.finish();
    forbidden = 0;
    check(hr.performed && hr.history_recorded && !observed, "session neverclones retained oldUndo metadata");
    older.undo();
    older.undo();
    check(older.data.trailing.size() == 512 * 1024 + 73, "oldUndo remains executable");
    auto huge = input;
    huge.layers[0].specific.resize(8 * 1024 * 1024 + 1, 0);
    Document bounded(huge);
    before = encode_cel(bounded.data);
    forbidden = huge.layers[0].specific.size();
    observed = false;
    auto br = execute_vector_fill_menu(bounded, req);
    forbidden = 0;
    check(!br.accepted && !br.error.empty() && observed && encode_cel(bounded.data) == before,
          "a failed large graph copy leaves the original wire intact");
    auto combined = blank(64);
    auto archive = decode_vector_paint_archive(combined.layers[0]);
    for (int i = 0; i < 4080; ++i)
        archive.gradnodes.push_back({i, encode_vector_gradnode({0xffff000000000000ull, 0, {}}), {}});
    archive.face_high_water[3] = 4079;
    combined.layers[0].specific = encode_vector_paint_archive(archive);
    Document aggregate(combined);
    aggregate.set_region_selection(rectangle_selection({0, 0, 2, 2}, {}, {4, 4}));
    aggregate.transact("oldRedo", [](DocumentData& d) { d.trailing = {123}; }, HistorySelection::PreserveCurrent);
    aggregate.undo();
    before = encode_cel(aggregate.data);
    auto ar = execute_vector_fill_menu(aggregate, spatial_req);
    if (!ar.error.empty())
        throw std::runtime_error(ar.error);
    check(ar.accepted && ar.storage_changed && ar.history_recorded && !aggregate.can_redo() &&
              encode_cel(aggregate.data) != before,
          "a large existing pool can accept the copied selection");
    aggregate.undo();
    check(aggregate.can_redo() &&
              decode_vector_paint_archive(aggregate.data.layers[0]).gradnodes.size() == archive.gradnodes.size(),
          "selection undo retains pre-existing nodes");
    Document saved(input);
    check(execute_vector_fill_menu(saved, gray).history_recorded, "savecase actualGray producer");
    auto path = std::filesystem::temp_directory_path() / "retas-vector-fill-menu-contract.cel";
    saved.save(path, SavePolicy::LegacyCanonical);
    auto reopened = decode_cel(read_file(path));
    std::filesystem::remove(path);
    rgba(reopened, true);
}

void partial_shared() {
    for (int depth : {32, 64}) {
        auto d = decode_cel(source(depth));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        a.faces[2].value.flags &= ~0x10000u;
        a.faces[3].value.flags &= ~0x10000u;
        l.specific = encode_vector_paint_archive(a);
        auto wanted = d;
        auto w = decode_vector_paint_archive(wanted.layers[0]);
        for (int i : {0, 1}) {
            w.faces[i].value.flags = (w.faces[i].value.flags & 0xfffffff1u) | 1;
            w.faces[i].value.color = incoming;
            w.faces[i].value.material = -1;
        }
        auto g = decode_vector_gradation(w.gradations[0].value);
        g.faces = {2};
        w.gradations[0].value = encode_vector_gradation(g);
        wanted.layers[0].specific = encode_vector_paint_archive(w);
        auto r = apply_vector_fill_menu(d, request());
        check(r.performed && encode_cel(d) == encode_cel(wanted),
              "public markedFill partialoldsharedgradient preservesparent/stops/unselectedconsumer completeCEL");
        a = decode_vector_paint_archive(d.layers[0]);
        a.faces[0].value.flags &= ~0x10000u;
        a.faces[1].value.flags &= ~0x10000u;
        a.faces[2].value.flags |= 0x10000u;
        a.faces[3].value.flags |= 0x10000u;
        d.layers[0].specific = encode_vector_paint_archive(a);
        const auto raw = encode_cel(d);
        r = apply_vector_fill_menu(d, request());
        check(r.performed && encode_cel(d) == encode_cel(expected_color(raw, false)),
              "lastGradient/Texture owners release completeStopforwardlist and poolH residue withoutnewallocation");
        rgba(d, false);
        auto original = decode_cel(source(depth));
        {
            auto a = decode_vector_paint_archive(original.layers[0]);
            for (auto& f : a.faces)
                f.value.flags &= ~0x10000000u;
            original.layers[0].specific = encode_vector_paint_archive(a);
        }
        Document spatial_doc(original);
        spatial_doc.set_region_selection(rectangle_selection({2, 2, 4, 4}, {}, {16, 16}));
        auto req = request(true);
        req.app_flags = 1;
        r = execute_vector_fill_menu(spatial_doc, req);
        if (!r.error.empty())
            std::cerr << r.error << '\n';
        check(r.performed && r.history_recorded, "spatialGray whole1 modifies existingtargetFace aftergeometrycopy");
        auto rendered = spatial_doc.data.composite(depth);
        check(rendered.pixel(3, 3) ==
                  (depth == 64 ? Pixel{0x1234, 0x2345, 0xabcd, 0x1234} : Pixel::rgba8(0x12, 0x23, 0xab, 0x12)),
              "spatialGray preserves oldsolidfractionalalpha withopaqueincomingRGB");
        const auto after = encode_cel(spatial_doc.data);
        check(
            encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after) &&
                !spatial_doc.data.has_unrendered_content(),
            "spatialGray completeconvertedCEL consumeradmits");  // Partial history removes matching intrusive members, then appends restored
        // members after the untouched prefix. Keep those native order changes explicit.
        spatial_doc.undo();
        auto restored = original;
        {
            auto a = decode_vector_paint_archive(restored.layers[0]);
            std::rotate(a.border.vertices.begin(), a.border.vertices.begin() + 4, a.border.vertices.end());
            std::rotate(a.border.models.begin(), a.border.models.begin() + 1, a.border.models.end());
            std::rotate(a.border.regions.begin(), a.border.regions.begin() + 1, a.border.regions.end() - 1);
            restored.layers[0].specific = encode_vector_paint_archive(a);
            Writer list;
            vector_refs(list, {1, 2, 3, 0});
            vector_refs(list, {0});
            vector_refs(list, {0});
            list.u8(0xbe);
            restored.layers[0].planes[0].specific = list.data;
        }
        check(typed_equal(spatial_doc.data, restored), "spatialGray wholeUndo originalgeometry/materials");
        spatial_doc.redo();
        auto replayed = decode_cel(after);
        {
            auto a = decode_vector_paint_archive(replayed.layers[0]);
            std::rotate(a.border.vertices.begin(), a.border.vertices.begin() + 4, a.border.vertices.begin() + 16);
            replayed.layers[0].specific = encode_vector_paint_archive(a);
        }
        check(typed_equal(spatial_doc.data, replayed), "spatialGray wholeRedo exactconvertedstorage");
    }
}

void borrowed_graph_gates() {
    for (bool references : {false, true})
        for (int path = 0; path < 3; ++path) {
            auto data = blank(64);
            auto a = decode_vector_paint_archive(data.layers[0]);
            if (references) {
                a.base.vertices = {{0, {0, 0, std::vector<int>(8192, -1)}, {}}};
                a.base.high_water[0] = 0;
            } else {
                for (int i = 0; i < 4096; ++i)
                    a.gradnodes.push_back({i, Bytes{0x91}, {}});
                a.face_high_water[3] = 4095;
            }
            data.layers[0].specific = encode_vector_paint_archive(a);
            data.active_plane()->common.flags[3] = 1;
            Document doc(data);
            doc.transact("oldRedo", [](DocumentData& d) { d.trailing = {123}; }, HistorySelection::PreserveCurrent);
            doc.undo();
            const auto before = encode_cel(doc.data);
            const auto high = doc.data.layers[0].runtime_vector_high_water;
            const auto generation = doc.state_generation();
            observed = false;
            forbidden = doc.data.layers[0].specific.size();
            bool rejected{};
            if (path == 0)
                rejected = !apply_vector_fill_menu(doc.data, request()).accepted;
            else if (path == 1)
                rejected = !execute_vector_fill_menu(doc, request()).accepted;
            else
                try {
                    VectorFillMenuSession session(doc, request());
                } catch (const std::exception&) {
                    rejected = true;
                }
            forbidden = 0;
            check(rejected && observed,
                  "large borrowed graphs reach the owner copy and fail atomically on allocation failure");
            check(encode_cel(doc.data) == before && doc.data.layers[0].runtime_vector_high_water == high &&
                      doc.state_generation() == generation && doc.can_redo() && !doc.can_undo(),
                  "preclonegraphbound preserves source/H/generation/previousRedo");
        }
}

bool same_high_water(const DocumentData& a, const DocumentData& b) {
    if (a.layers.size() != b.layers.size())
        return false;
    for (std::size_t i = 0; i < a.layers.size(); ++i)
        if (a.layers[i].runtime_vector_high_water != b.layers[i].runtime_vector_high_water)
            return false;
    return true;
}
void late_owner_publication() {
    for (int depth : {32, 64})
        for (bool gray : {false, true})
            for (bool mode4 : {false, true})
                for (std::size_t at : {1u, 2u}) {
                    if (gray && mode4)
                        continue;
                    auto input = decode_cel(source(depth, 0x21200000, Layout::FourOutlinedRectangles));
                    input.layers.push_back(make_document(16, 16, depth, 144).layers[0]);
                    input.current_layer = 0;
                    input.preview = Bytes(owner_hook_bytes, 0x6d);
                    if (mode4)
                        input.active_plane()->common.opacity_mode = 4;
                    Document doc(input);
                    doc.transact(
                        "actual previous Redo", [](DocumentData& data) { data.trailing.push_back(0xe7); },
                        HistorySelection::PreserveCurrent);
                    auto old_redo = doc.data;
                    doc.undo();
                    check(doc.can_redo() && !doc.can_undo() && doc.data.current_layer == 0,
                          "lateowner fixture has actual retainedRedo and noUndo");
                    auto expected = doc.data;
                    expected.current_layer = 1;
                    expected.layers[0].runtime_vector_high_water[9] = 777;
                    expected.layers[1].runtime_vector_high_water[0] = 888;
                    expected.preview[0] = 0x8e;
                    const auto wanted = encode_cel(expected);
                    const auto generation = doc.state_generation(),
                               selection_generation = doc.region_selection_generation();
                    const auto selection = doc.region_selection;
                    VectorFillMenuSession session(doc, request(gray));
                    owner_hook_count = 0;
                    owner_hook_at = at;
                    owner_hook_fired = false;
                    owner_hook_document = &doc;
                    const auto result = session.finish();
                    owner_hook_document = nullptr;
                    owner_hook_at = 0;
                    check(owner_hook_fired && owner_hook_count >= at,
                          "actual preview allocation changes live owner beforepublication");
                    check(result.stale && !result.accepted && !result.performed && !result.storage_changed &&
                              !result.history_recorded && !result.cancelled && session.finished(),
                          "lateowner currentguard rejects and session becomes terminal");
                    check(doc.data.current_layer == 1 && encode_cel(doc.data) == wanted &&
                              same_high_water(doc.data, expected),
                          "rejection preserves completeexternallyupdatedCEL/newcurrent/targetandunrelatedH");
                    check(doc.data.original == expected.original &&
                              doc.data.original_content == expected.original_content &&
                              doc.data.unrestored_external_content == expected.unrestored_external_content,
                          "rejection also retains nonsaved originalcontent ownership");
                    check(doc.state_generation() == generation &&
                              doc.region_selection_generation() == selection_generation &&
                              doc.region_selection == selection,
                          "lateowner rejection keepsdocument/selection generations and source selection");
                    check(doc.can_redo() && !doc.can_undo(),
                          "lateowner rejection never appendsUndo or consumesoldRedo");
                    // PreserveCurrent history keeps the actual live selection ordinal; every
                    // other stored byte and allocator H must come from the real old Redo payload.
                    old_redo.current_layer = 1;
                    const auto redo_wanted = encode_cel(old_redo);
                    doc.redo();
                    check(encode_cel(doc.data) == redo_wanted && same_high_water(doc.data, old_redo) &&
                              doc.can_undo() && !doc.can_redo(),
                          "actualoldRedo replay restores completeoriginalpayload/H afterlate rejection");
                }
}

struct WholeHook {
    Document* document{};
    Bytes* original{};
    DocumentData* nested{};
    Bytes* tile{};
    BinaryMask* mask{};
    std::size_t bytes{owner_hook_bytes}, at{}, count{};
    int kind{};
    bool fired{}, fail{};
    std::stop_source* stop{};
} whole_hook;
void mutate_live() {
    auto& d = whole_hook.document->data;
    switch (whole_hook.kind) {
    case 0:
        d.layers[1].common.name[0] = 0xa1;
        d.layers[1].runtime_vector_high_water[0] = 777;
        d.preview[0] = 0xa2;
        break;
    case 1:
        (*whole_hook.original)[0] = 0xa3;
        break;
    case 2:
        whole_hook.nested->trailing[0] = 0xa4;
        break;
    case 3:
        (*whole_hook.tile)[0] = 0xa5;
        break;
    case 4:
        whole_hook.mask->set(0, 0, true);
        break;
    case 5:
        whole_hook.mask->materialize_block(1, 1);
        break;
    }
    whole_hook.fired = true;
    if (whole_hook.stop)
        whole_hook.stop->request_stop();
}
DocumentData changed_literal(DocumentData data, int kind) {
    switch (kind) {
    case 0:
        data.layers[1].common.name[0] = 0xa1;
        data.layers[1].runtime_vector_high_water[0] = 777;
        data.preview[0] = 0xa2;
        break;
    case 1: {
        auto bytes = std::make_shared<Bytes>(*data.original);
        (*bytes)[0] = 0xa3;
        data.original = bytes;
        break;
    }
    case 2: {
        auto nested = std::make_shared<DocumentData>(*data.original_content);
        nested->trailing[0] = 0xa4;
        data.original_content = nested;
        break;
    }
    case 3: {
        auto& tile = data.layers[1].planes[0].raster->tiles.begin()->second;
        auto bytes = std::make_shared<Bytes>(*tile);
        (*bytes)[0] = 0xa5;
        tile = bytes;
        break;
    }
    }
    return data;
}
struct MutableFixture {
    DocumentData data;
    std::shared_ptr<Bytes> original;
    std::shared_ptr<DocumentData> nested;
    std::shared_ptr<Bytes> tile;
    explicit MutableFixture(int depth)
        : data(decode_cel(source(depth, 0x21200000, Layout::FourOutlinedRectangles))),
          original(std::make_shared<Bytes>(17, 0x63)),
          nested(std::make_shared<DocumentData>(make_document(4, 4, depth, 144))) {
        auto sibling = make_document(16, 16, depth, 144).layers[0];
        sibling.common.name = {0x61};
        sibling.planes[0].raster->set_pixel(0, 0, Pixel{0x1111, 0x2222, 0x3333, 0x4444});
        tile = sibling.planes[0].raster->tiles.begin()->second;
        data.layers.push_back(std::move(sibling));
        data.preview = Bytes(owner_hook_bytes, 0x62);
        nested->trailing = {0x64};
        nested->original = std::make_shared<const Bytes>(19, 0x65);
        data.original = original;
        data.original_content = nested;
    }
    void arm(Document& doc, int kind, std::size_t at, std::size_t bytes = owner_hook_bytes,
             std::stop_source* stop = nullptr, bool fail = false) {
        whole_hook = {&doc, original.get(), nested.get(), tile.get(), nullptr, bytes, at, 0, kind, false, fail, stop};
    }
};
void complete_live_currency() {
    for (int depth : {32, 64})
        for (bool gray : {false, true})
            for (int kind = 0; kind < 4; ++kind)
                for (std::size_t at : {1u, 2u})
                    for (int ending = 0; ending < 3; ++ending) {
                        MutableFixture fixture(depth);
                        if (!gray)
                            fixture.data.active_plane()->common.opacity_mode = 4;
                        Document doc(fixture.data);
                        doc.transact(
                            "retained unrelated Redo", [](DocumentData& d) { d.trailing.push_back(0xe7); },
                            HistorySelection::PreserveCurrent);
                        auto old_redo = doc.data;
                        doc.undo();
                        const auto expected = changed_literal(modal_detail::frozen(doc.data, {}), kind);
                        const auto wanted = encode_cel(expected);
                        const auto generation = doc.state_generation(),
                                   selection_generation = doc.region_selection_generation();
                        const auto selection = doc.region_selection;
                        VectorFillMenuSession session(doc, request(gray));
                        std::stop_source stop;
                        fixture.arm(doc, kind, at, owner_hook_bytes, ending == 1 ? &stop : nullptr, ending == 2);
                        const auto result = session.finish(stop.get_token());
                        const auto fired = whole_hook.fired;
                        whole_hook = {};
                        check(
                            fired,
                            "unrelated/original/nested/tile live mutation really fires at candidate or rollback allocation");
                        check(!result.accepted && !result.performed && !result.storage_changed &&
                                  !result.history_recorded && session.finished() &&
                                  (result.stale || result.cancelled || !result.error.empty()),
                              "complete witness refuses stale/cancel/failure without history");
                        check(encode_cel(doc.data) == wanted && modal_detail::data_same(doc.data, expected) &&
                                  same_high_water(doc.data, expected),
                              "entire literal current CEL/nonwire/H survives rejection");
                        check(doc.state_generation() == generation &&
                                  doc.region_selection_generation() == selection_generation &&
                                  doc.region_selection == selection && doc.can_redo() && !doc.can_undo(),
                              "complete live rejection preserves epochs/selection/oldRedo");
                        // Runtime PreserveCurrent deliberately keeps the actual current layer name;
                        // shared original/nested/tile aliases also belong to the retained Redo.
                        if (kind == 0)
                            old_redo.layers[1].common.name[0] = 0xa1;
                        doc.redo();
                        check(encode_cel(doc.data) == encode_cel(old_redo) &&
                                  modal_detail::data_same(doc.data, old_redo) && same_high_water(doc.data, old_redo) &&
                                  doc.can_undo() && !doc.can_redo(),
                              "actual previous Redo replays its full retained payload and runtime H");
                    }
}
void capture_currency() {
    for (int depth : {32, 64})
        for (int kind = 0; kind < 4; ++kind)
            for (bool fail : {false, true}) {
                MutableFixture fixture(depth);
                fixture.data.layers[0].common.name = Bytes(60 * 1024, 0x66);
                Document doc(fixture.data);
                doc.set_region_selection(rectangle_selection({2, 2, 4, 4}, {}, {16, 16}));
                doc.transact(
                    "capture oldRedo", [](DocumentData& d) { d.trailing.push_back(0xe7); },
                    HistorySelection::PreserveCurrent);
                auto old_redo = doc.data;
                doc.undo();
                auto expected = changed_literal(modal_detail::frozen(doc.data, {}), kind);
                const auto generation = doc.state_generation(),
                           selection_generation = doc.region_selection_generation();
                auto req = request();
                req.app_flags = 1;
                // Common allocation2 is after full document freezing, inside the actual
                // 616950 producer. Source aliases already have immutable owned witnesses.
                fixture.arm(doc, kind, 2, 60 * 1024, nullptr, fail);
                bool rejected{};
                try {
                    VectorFillMenuSession session(doc, req);
                } catch (const std::exception&) {
                    rejected = true;
                }
                const auto fired = whole_hook.fired;
                whole_hook = {};
                check(fired && rejected, "source changes during actual selection producer reject capture");
                check(modal_detail::data_same(doc.data, expected) && encode_cel(doc.data) == encode_cel(expected) &&
                          doc.state_generation() == generation &&
                          doc.region_selection_generation() == selection_generation && doc.can_redo() &&
                          !doc.can_undo(),
                      "failed preparation preserves complete literal live state and epochs");
                if (kind == 0)
                    old_redo.layers[1].common.name[0] = 0xa1;
                doc.redo();
                check(modal_detail::data_same(doc.data, old_redo) && encode_cel(doc.data) == encode_cel(old_redo),
                      "capture rejection leaves actual oldRedo executable");
            }
}
void immutable_selection_currency() {
    for (int depth : {32, 64})
        for (bool blocks : {false, true})
            for (int phase = 0; phase < 3; ++phase) {
                MutableFixture fixture(depth);
                Document doc(fixture.data);
                RegionSelection selected;
                selected.state = SelectionLayerState::VectorIndicated;
                selected.bounds = {0, 0, 2, 2};
                selected.carrier_size = {512, 512};
                auto mask = std::make_shared<BinaryMask>(512, 512);
                selected.mask = mask;
                doc.set_region_selection(selected);
                auto cache = selected_expected(blank(depth), 2, false).layers[0];
                cache.family = 0x20800000;
                cache.common.depth = 1;
                auto archive = decode_vector_paint_archive(cache);
                archive.faces[0].value.color = 0xffff000000000000ull;
                cache.specific = encode_vector_paint_archive(archive);
                auto packet = freeze_cached_vector_tool_selection(cache, {}, selected);
                doc.transact(
                    "maskoldRedo", [](DocumentData& d) { d.trailing.push_back(0xe7); },
                    HistorySelection::PreserveCurrent);
                const auto old_redo = doc.data;
                doc.undo();
                const auto expected = modal_detail::frozen(doc.data, {});
                const auto generation = doc.state_generation(),
                           selection_generation = doc.region_selection_generation();
                auto req = request();
                req.app_flags = 1;
                bool rejected{};
                if (phase == 0) {
                    VectorFillMenuSession session(doc, req, packet);
                    if (blocks)
                        mask->materialize_block(1, 1);
                    else
                        mask->set(0, 0, true);
                    auto r = session.finish();
                    rejected = r.stale && !r.accepted;
                } else {
                    if (phase == 1) {
                        fixture.arm(doc, blocks ? 5 : 4, 1);
                        whole_hook.mask = mask.get();
                        try {
                            VectorFillMenuSession session(doc, req, packet);
                        } catch (const std::exception&) {
                            rejected = true;
                        }
                    } else {
                        VectorFillMenuSession session(doc, req, packet);
                        fixture.arm(doc, blocks ? 5 : 4, 1);
                        whole_hook.mask = mask.get();
                        auto r = session.finish();
                        rejected = r.stale && !r.accepted;
                    }
                    const auto fired = whole_hook.fired;
                    whole_hook = {};
                    check(fired, "selection callback changes bit or allocated-zero block");
                }
                check(rejected && !mask->test(1, 1) && (blocks ? mask->block_present(1, 1) : mask->test(0, 0)),
                      "immutable packet compares logical bits and allocated-zero blocks");
                check(modal_detail::data_same(doc.data, expected) && encode_cel(doc.data) == encode_cel(expected) &&
                          doc.state_generation() == generation &&
                          doc.region_selection_generation() == selection_generation &&
                          doc.region_selection == selected && doc.can_redo() && !doc.can_undo(),
                      "selection stale refusal preserves full document/current selection/epochs/oldRedo");
                doc.redo();
                check(modal_detail::data_same(doc.data, old_redo),
                      "selection stale refusal preserves real Redo payload");
            }
}
void known_capture_costs() {
    for (bool supplied : {false, true}) {
        MutableFixture fixture(64);
        fixture.original->resize((supplied ? 16u : 18u) * 1024 * 1024, 0x75);
        if (!supplied) {
            fixture.data.layers[0].common.name = Bytes(60 * 1024, 0x66);
            fixture.data.layers[0].common.suffix = Bytes(512 * 1024, 0x67);
        }
        Document doc(fixture.data);
        RegionSelection selected = rectangle_selection({2, 2, 4, 4}, {}, {16, 16});
        std::optional<FrozenVectorToolSelection> packet;
        if (supplied) {
            selected.state = SelectionLayerState::VectorIndicated;
            auto cache = selected_expected(blank(64), 2, false).layers[0];
            cache.family = 0x20800000;
            cache.common.depth = 1;
            cache.suffix = Bytes(1024 * 1024, 0x74);
            auto archive = decode_vector_paint_archive(cache);
            archive.faces[0].value.color = 0xffff000000000000ull;
            cache.specific = encode_vector_paint_archive(archive);
            packet = freeze_cached_vector_tool_selection(cache, {}, selected);
        }
        doc.set_region_selection(selected);
        doc.transact(
            "known-cost oldRedo", [](DocumentData& d) { d.trailing.push_back(0xe7); },
            HistorySelection::PreserveCurrent);
        auto old_redo = doc.data;
        doc.undo();
        const auto current = doc.data;
        auto req = request();
        req.app_flags = 1;
        forbidden = owner_hook_bytes;
        observed = false;
        bool rejected{};
        try {
            if (packet) {
                VectorFillMenuSession session(doc, req, *packet);
            } else {
                VectorFillMenuSession session(doc, req);
            }
        } catch (const std::bad_alloc&) {
            rejected = true;
        }
        forbidden = 0;
        check(rejected && observed, "a failed preview clone preserves supplied and automatic selections");
        check(modal_detail::data_same(doc.data, current) && doc.can_redo() && !doc.can_undo(),
              "known-cost preflight retains complete current/oldRedo");
        doc.redo();
        check(modal_detail::data_same(doc.data, old_redo), "known-cost rejection leaves real Redo executable");
    }
}
void complete_budget_admission() {
    DocumentData empty;
    empty.original = std::make_shared<const Bytes>(513, 0x71);
    constexpr std::uint64_t total = std::uint64_t(PTRDIFF_MAX);
    const auto payload = 4 * (sizeof(DocumentData) + empty.original->size());
    auto storage = total - payload;
    vector_polyline_detail::reserve_document_snapshots(empty, storage);
    check(storage == total, "live, captured, candidate and rollback data share one storage total");
    storage = total - payload + 1;
    bool rejected{};
    try {
        vector_polyline_detail::reserve_document_snapshots(empty, storage);
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected && storage == total - payload + 1, "one-byte overflow preserves the caller's prior storage");
    for (int kind = 0; kind < 3; ++kind) {
        auto input = decode_cel(source());
        const auto bytes = kind == 2 ? 256 * 256 * 8 : 2 * 1024 * 1024 + kind;
        auto payload = std::make_shared<Bytes>(bytes, 0x72);
        if (kind == 0)
            input.original = payload;
        if (kind == 1) {
            auto nested = std::make_shared<DocumentData>();
            nested->original = payload;
            input.original_content = nested;
        }
        if (kind == 2) {
            auto sibling = make_document(16, 16, 64, 144).layers[0];
            sibling.planes[0].raster->tiles[{0, 0}] = payload;
            input.layers.push_back(std::move(sibling));
        }
        Document doc(input);
        doc.transact(
            "old Redo", [](DocumentData& d) { d.trailing.push_back(0xe7); }, HistorySelection::PreserveCurrent);
        const auto redo = doc.data;
        doc.undo();
        const auto current = doc.data;
        const auto gen = doc.state_generation(), sel = doc.region_selection_generation();
        forbidden = bytes;
        observed = false;
        const auto result = execute_vector_fill_menu(doc, request());
        forbidden = 0;
        check(!result.accepted && !result.history_recorded && !result.error.empty() && observed,
              "a failed source, nested source or tile copy stops publication");
        check(modal_detail::data_same(doc.data, current) && same_high_water(doc.data, current) &&
                  doc.state_generation() == gen && doc.region_selection_generation() == sel && doc.can_redo() &&
                  !doc.can_undo(),
              "failed snapshot leaves selection, allocator state and history unchanged");
        doc.redo();
        check(modal_detail::data_same(doc.data, redo), "prior Redo remains executable");
    }
    auto input = decode_cel(source());
    auto chain = std::make_shared<DocumentData>();
    input.original_content = chain;
    for (int i = 0; i < 9; ++i) {
        auto next = std::make_shared<DocumentData>();
        chain->original_content = next;
        chain = next;
    }
    Document nested(input);
    const auto result = execute_vector_fill_menu(nested, request());
    check(result.accepted && result.history_recorded, "finite nested originals support fill and undo");
    nested.undo();
    check(nested.can_redo(), "nested source remains available to Redo");
    auto sibling = make_document(4, 4, 32, 144).layers[0];
    sibling.planes[0].raster->tiles[{0, 0}] = {};
    input.layers.push_back(std::move(sibling));
    Document invalid(input);
    const auto bad = execute_vector_fill_menu(invalid, request());
    check(!bad.accepted && !bad.error.empty() && !invalid.can_undo(),
          "a null tile still rejects the source before publication");
}

constexpr std::uint64_t mode4_gray = 0xffff2dcd2dcd2dcdull;
void mode4_pixels(const DocumentData& data, bool projected) {
    for (int target : {32, 64}) {
        const auto raster = data.composite(target);
        const auto expected = expected_rgba(target, false, false, projected ? mode4_gray : incoming);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const auto at = std::size_t(y) * 16 + x;
                check(raster.pixel(x, y) == expected[at],
                      "all256mode4 pixels match independentColor64/byte/transparentwhite literals");
                if (target == 32)
                    check(data.composite_pixel(x, y) == expected[at],
                          "singlepixel mode4consumer agrees with independentbyte literal");
            }
    }
}
void mode4_original_materials(const DocumentData& data) {
    for (int target : {32, 64}) {
        const auto raster = data.composite(target);
        std::array<Pixel, 4> pigment{Pixel{0x1111, 0x2222, 0x3333, 0x1234}, Pixel{0, 0, 0xffff, 0xffff},
                                     Pixel{0, 0, 0xffff, 0xffff}, Pixel{0, 0, 0xffff, 0xffff}};
        if (target == 32)
            pigment[0] = Pixel::rgba8(0x11, 0x22, 0x33, 0x12);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                Pixel expected;
                for (std::size_t i = 0; i < rectangles.size(); ++i) {
                    const auto rect = rectangles[i];
                    if (x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height)
                        expected = pigment[i];
                }
                check(raster.pixel(x, y) == expected,
                      "mode4 existingpartialsolid/sharedBluegradient/BlueTexture all256pixels neverreproject RGB");
            }
    }
}
void mode4_delivery() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (int owner_mode : {1, 4})
                for (int child_mode : {1, 4}) {
                    auto input = decode_cel(source(depth, family));
                    input.layers[0].common.opacity_mode = owner_mode;
                    input.active_plane()->common.opacity_mode = child_mode;
                    const auto color = child_mode == 4 ? mode4_gray : incoming;
                    const auto before = encode_cel(input);
                    auto wanted = expected_color(before, false, color);
                    const auto wanted_cel = encode_cel(wanted);
                    mode4_original_materials(input);
                    check(encode_cel(input) == before, "existingmode4material rendering preserves fullinputCEL");
                    check(vector_fill_menu_color(incoming, child_mode, VectorFillMenuOperation::Fill) == color,
                          "4897R+9611G+1876B integer luma192106095>>14 equals literal2DCD");
                    auto non_gray = expected_color(before, false, incoming);
                    check(!non_gray.has_unrendered_content(),
                          "mode4generalconsumer admits preexisting nonGraymaterial");
                    mode4_pixels(non_gray, false);
                    check(encode_cel(non_gray) == encode_cel(expected_color(before, false, incoming)),
                          "generalrender neverchanges savedmode4 orarchivecolors");
                    auto direct = input;
                    auto r = apply_vector_fill_menu(direct, request());
                    check(r.accepted && r.performed && r.storage_changed && !r.history_recorded,
                          "directmode4Fill executes real producer");
                    check(encode_cel(direct) == wanted_cel && same_high_water(direct, wanted) &&
                              direct.active_plane()->common.opacity_mode == child_mode &&
                              direct.layers[0].common.opacity_mode == owner_mode,
                          "fullmode4CEL/lists/materialcleanup/H exactly match independentopaquegray literal");
                    check(!direct.has_unrendered_content(), "completemode4output consumeradmits");
                    mode4_pixels(direct, child_mode == 4);
                    auto reopened = decode_cel(wanted_cel);
                    check(encode_cel(reopened) == retas_test::load_expectation::file(wanted_cel) &&
                              reopened.active_plane()->common.opacity_mode == child_mode &&
                              reopened.layers[0].common.opacity_mode == owner_mode,
                          "fullmode4CEL reopenswithoutretag");
                    mode4_pixels(reopened, child_mode == 4);
                    Document doc(input);
                    auto selection = cleared_selection({}, {16, 16});
                    doc.set_region_selection(selection);
                    VectorFillMenuSession session(doc, request());
                    r = session.finish();
                    check(r.history_recorded && encode_cel(doc.data) == encode_cel(bound_source(wanted)) &&
                              same_high_water(doc.data, wanted) && doc.region_selection == selection,
                          "real mode4 Session records one typed VecPaint item");
                    doc.undo();
                    check(typed_equal(doc.data, input) && doc.can_redo(),
                          "mode4 Undo restores native copied material/child fields");
                    doc.redo();
                    check(typed_equal(doc.data, wanted), "mode4 Redo restores native opaque gray material graph");
                    auto repeated_input = bound_source(wanted);
                    auto marked = decode_vector_paint_archive(repeated_input.layers[0]);
                    for (auto& face : marked.faces)
                        face.value.flags |= 0x10000u;
                    repeated_input.layers[0].specific = encode_vector_paint_archive(marked);
                    Document repeated(repeated_input);
                    repeated.set_region_selection(selection);
                    r = execute_vector_fill_menu(repeated, request());
                    check(r.performed && !r.storage_changed && r.history_recorded && typed_equal(repeated.data, wanted),
                          "samecolor mode4Fill retains nativepositivehistory withoutstoragechange");
                    auto path = std::filesystem::temp_directory_path() /
                                ("retas-mode4-fill-" + std::to_string(depth) + "-" + std::to_string(family) + ".cel");
                    const auto serialized = encode_cel(doc.data);
                    doc.save(path, SavePolicy::LegacyCanonical);
                    auto saved = decode_cel(read_file(path));
                    std::filesystem::remove(path);
                    check(saved.active_plane()->common.opacity_mode == child_mode &&
                              saved.layers[0].common.opacity_mode == owner_mode &&
                              encode_cel(saved) == retas_test::load_expectation::file(serialized) &&
                              typed_equal(saved, wanted),
                          "actualcanonicalmode4 save/reopen preserves completeCEL fields");
                    mode4_pixels(saved, child_mode == 4);
                }
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (int owner_mode : {1, 4})
                for (int child_mode : {1, 4})
                    for (bool full : {false, true}) {
                        auto input = blank(depth);
                        input.layers[0].family = family;
                        input.layers[0].common.opacity_mode = owner_mode;
                        input.active_plane()->common.opacity_mode = child_mode;
                        const auto color = child_mode == 4 ? mode4_gray : incoming;
                        auto selection =
                            full ? full_selection(2, 2, {}, {4, 4}) : rectangle_selection({0, 0, 2, 2}, {}, {4, 4});
                        const int side = full ? 4 : 2;
                        auto wanted = selected_expected(input, side, false);
                        auto a = decode_vector_paint_archive(wanted.layers[0]);
                        a.faces[0].value.color = color;
                        wanted.layers[0].specific = encode_vector_paint_archive(a);
                        Document doc(input);
                        doc.set_region_selection(selection);
                        auto req = request();
                        req.app_flags = 1;
                        auto r = execute_vector_fill_menu(doc, req);
                        check(r.performed && r.history_recorded && encode_cel(doc.data) == encode_cel(wanted),
                              "spatialstate1/2mode4 exactgeometry/colorCEL via optin captureandfinish");
                        const auto raster = doc.data.composite(depth);
                        for (int y = 0; y < 4; ++y)
                            for (int x = 0; x < 4; ++x)
                                check(
                                    raster.pixel(x, y) ==
                                        (x < side && y < side
                                             ? (child_mode == 4 ? (depth == 64 ? Pixel{0x2dcd, 0x2dcd, 0x2dcd, 0xffff}
                                                                               : Pixel::rgba8(0x2d, 0x2d, 0x2d))
                                                                : (depth == 64 ? Pixel{0x1234, 0x2345, 0xabcd, 0x4567}
                                                                               : Pixel::rgba8(0x12, 0x23, 0xab, 0x45)))
                                             : Pixel{}),
                                    "spatialmode4 full16pixels independent footprint");
                        doc.undo();
                        check(typed_equal(doc.data, input), "spatialmode4Undo completechild4source");
                    }
}
void mode4_cached_and_mask() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (int owner_mode : {1, 4})
                for (int child_mode : {1, 4}) {
                    auto input = blank(depth);
                    input.layers[0].family = family;
                    input.layers[0].common.opacity_mode = owner_mode;
                    input.active_plane()->common.opacity_mode = child_mode;
                    const auto color = child_mode == 4 ? mode4_gray : incoming;
                    auto req = request();
                    req.app_flags = 1;
                    RegionSelection selected;
                    selected.state = SelectionLayerState::VectorIndicated;
                    selected.bounds = {0, 0, 2, 2};
                    selected.carrier_size = {4, 4};
                    auto cache = selected_expected(blank(depth), 2, false).layers[0];
                    cache.family = 0x20800000;
                    cache.common.depth = 1;
                    auto a = decode_vector_paint_archive(cache);
                    a.faces[0].value.color = 0xffff000000000000ull;
                    cache.specific = encode_vector_paint_archive(a);
                    auto packet = freeze_cached_vector_tool_selection(cache, {}, selected);
                    auto wanted = selected_expected(input, 2, false);
                    auto w = decode_vector_paint_archive(wanted.layers[0]);
                    w.faces[0].value.color = color;
                    wanted.layers[0].specific = encode_vector_paint_archive(w);
                    Document cached(input);
                    cached.set_region_selection(selected);
                    auto r = execute_vector_fill_menu(cached, req, packet);
                    check(
                        r.performed && r.history_recorded && encode_cel(cached.data) == encode_cel(wanted),
                        "mode4actualcache4 produces independent completeRectangleCEL withoutmode/colortag substitution");
                    const auto rgba = cached.data.composite(depth);
                    for (int y = 0; y < 4; ++y)
                        for (int x = 0; x < 4; ++x)
                            check(rgba.pixel(x, y) ==
                                      (x < 2 && y < 2
                                           ? (child_mode == 4 ? (depth == 64 ? Pixel{0x2dcd, 0x2dcd, 0x2dcd, 0xffff}
                                                                             : Pixel::rgba8(0x2d, 0x2d, 0x2d))
                                                              : (depth == 64 ? Pixel{0x1234, 0x2345, 0xabcd, 0x4567}
                                                                             : Pixel::rgba8(0x12, 0x23, 0xab, 0x45)))
                                           : Pixel{}),
                                  "mode4cache4 full16pixelgray footprintliteral");
                    cached.undo();
                    check(typed_equal(cached.data, input), "mode4 cache Undo retains native copied child fields");
                    selected.state = SelectionLayerState::Mask;
                    selected.bounds = {0, 0, 8, 8};
                    selected.carrier_size = {8, 8};
                    auto mask = std::make_shared<BinaryMask>(8, 8);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x)
                            mask->set(x, y, true);
                    selected.mask = mask;
                    Document sampled(input);
                    sampled.set_region_selection(selected);
                    r = execute_vector_fill_menu(sampled, req);
                    check(r.performed && r.history_recorded && !sampled.data.has_unrendered_content() &&
                              sampled.data.active_plane()->common.opacity_mode == child_mode &&
                              sampled.data.layers[0].common.opacity_mode == owner_mode,
                          "mode4realmask3 sampler persists renderable graymaterial");
                    const auto render = sampled.data.composite(depth);
                    check(render.pixel(2, 2) == (child_mode == 4
                                                     ? (depth == 64 ? Pixel{0x2dcd, 0x2dcd, 0x2dcd, 0xffff}
                                                                    : Pixel::rgba8(0x2d, 0x2d, 0x2d))
                                                     : (depth == 64 ? Pixel{0x1234, 0x2345, 0xabcd, 0x4567}
                                                                    : Pixel::rgba8(0x12, 0x23, 0xab, 0x45))),
                          "mode4realmask interior grayWORDliteral");
                    const auto after = encode_cel(sampled.data);
                    check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
                          "mode4mask fullCEL reopens exact");
                    sampled.undo();
                    check(typed_equal(sampled.data, input), "mode4maskUndo completeoriginal");
                    sampled.redo();
                    check(typed_equal(sampled.data, decode_cel(after)),
                          "mode4 mask Redo restores native gray geometry");
                }
}
std::size_t late_finish_stop_case(int depth, bool gray, bool execute, bool copied, std::size_t stop_at) {
    auto input = decode_cel(source(depth));
    input.preview = {0x66, 0x67};
    input.original = std::make_shared<const Bytes>(Bytes{0x63, 0x64, 0x65});
    auto nested = make_document(4, 4, depth, 144);
    nested.trailing = {0x6a};
    input.original_content = std::make_shared<const DocumentData>(std::move(nested));
    auto sibling = make_document(16, 16, depth, 144).layers[0];
    sibling.common.name = {0x61};
    sibling.planes[0].raster->set_pixel(0, 0, Pixel{0x1111, 0x2222, 0x3333, 0x4444});
    input.layers.push_back(std::move(sibling));
    Document seed(input);
    RegionSelection selected;
    selected.state = SelectionLayerState::Mask;
    selected.bounds = {2, 2, 4, 4};
    selected.carrier_size = {16, 16};
    auto mask = std::make_shared<BinaryMask>(16, 16);
    mask->set(3, 3);
    selected.mask = mask;
    seed.set_region_selection(selected);
    seed.transact(
        "real old Redo payload", [](DocumentData& d) { d.trailing.push_back(0xe7); },
        HistorySelection::PreserveCurrent);
    const auto old_redo = modal_detail::frozen(seed.data, {});
    seed.undo();
    // Copying an empty Undo vector drops its unused capacity. The next success
    // must therefore allocate a real history slot as well as the rollback data.
    auto doc = copied ? std::make_unique<Document>(seed) : std::make_unique<Document>(std::move(seed));
    const auto before = modal_detail::frozen(doc->data, {});
    const auto before_cel = encode_cel(doc->data);
    const auto generation = doc->state_generation(), selection_generation = doc->region_selection_generation(),
               floating_generation = doc->floating_selection_generation(), grid_generation = doc->grid_generation(),
               guide_generation = doc->guide_generation();
    const auto modified = doc->modified();
    auto immutable_selection = doc->region_selection;
    immutable_selection.mask = std::make_shared<const BinaryMask>(*doc->region_selection.mask);
    auto expected = before;
    expected.layers[0] = expected_color(source(depth), gray).layers[0];
    expected = bound_source(std::move(expected));
    std::unique_ptr<VectorFillMenuSession> session;
    if (!execute)
        session = std::make_unique<VectorFillMenuSession>(*doc, request(gray));
    std::stop_source stop;
    finish_allocations = 0;
    finish_stop_at = stop_at;
    finish_stop = &stop;
    count_finish_allocations = true;
    const auto result =
        execute ? execute_vector_fill_menu(*doc, request(gray), stop.get_token()) : session->finish(stop.get_token());
    count_finish_allocations = false;
    finish_stop = nullptr;
    finish_stop_at = 0;
    const auto count = finish_allocations;
    check(doc->region_selection == selected && modal_detail::selection_same(doc->region_selection, immutable_selection),
          "late Fill stop preserves actual selection identity and complete mask");
    if (session)
        check(session->finished(), "late-stop Fill session is terminal");
    if (!stop_at) {
        check(result.accepted && result.performed && result.storage_changed && result.history_recorded &&
                  !result.cancelled && !result.stale && result.error.empty(),
              "late-stop baseline performs real Fill/Gray");
        check(modal_detail::data_same(doc->data, expected) && encode_cel(doc->data) == encode_cel(expected) &&
                  doc->can_undo() && !doc->can_redo() && doc->state_generation() == generation + 1,
              "baseline full CEL/H/data and new history match independent material expectation");
        doc->undo();
        check(typed_equal(doc->data, before), "baseline Undo restores complete payload");
        doc->redo();
        check(typed_equal(doc->data, expected), "baseline Redo replays complete expected payload");
    } else {
        check(stop.stop_requested() && count >= stop_at, "actual final Fill allocation requests stop");
        check(result.cancelled && !result.accepted && !result.performed && !result.storage_changed &&
                  !result.history_recorded && !result.stale,
              "stop in a final Fill allocation rejects publication");
        check(modal_detail::data_same(doc->data, before) && encode_cel(doc->data) == before_cel && !doc->can_undo() &&
                  doc->can_redo() && doc->modified() == modified,
              "final allocation stop retains full CEL/H/nonwire and old history");
        check(doc->state_generation() == generation && doc->region_selection_generation() == selection_generation &&
                  doc->floating_selection_generation() == floating_generation &&
                  doc->grid_generation() == grid_generation && doc->guide_generation() == guide_generation,
              "final Fill allocation stop preserves all generations");
        doc->redo();
        check(modal_detail::data_same(doc->data, old_redo) && encode_cel(doc->data) == encode_cel(old_redo),
              "final Fill allocation stop keeps actual old Redo executable");
    }
    return count;
}
void final_allocation_cancellation() {
    for (int depth : {32, 64})
        for (bool gray : {false, true})
            for (bool execute : {false, true})
                for (bool copied : {false, true}) {
                    const auto count = late_finish_stop_case(depth, gray, execute, copied, 0);
                    check(count >= 5, "late Fill baseline includes enough actual allocations");
                    for (std::size_t offset = 0; offset < 5; ++offset)
                        late_finish_stop_case(depth, gray, execute, copied, count - offset);
                }
}
void mode4_boundaries() {
    auto input = decode_cel(source());
    input.active_plane()->common.opacity_mode = 4;
    // Editing and image output have separate certificates. 62FC10 -> 646E20
    // reads Paint material colors, not child mode/density; owner5 has a native
    // image route. Hidden Line4 and translated Paint still fail normal-cache
    // admission. Keep every edit rejection and compare rendering independently.
    constexpr std::array<bool, 8> unrendered{false, false, false, false, true, false, true, false};
    for (int invalid = 0; invalid < 8; ++invalid) {
        auto bad = input;
        if (invalid == 0)
            bad.layers[0].common.opacity_mode = 5;
        if (invalid == 1)
            bad.active_plane()->family = 0x22100002;
        if (invalid == 2)
            bad.active_plane()->common.opacity = 99;
        if (invalid >= 3) {
            Plane sibling = bad.layers[0].planes[0];
            sibling.common.flags[1] = 0;
            Writer refs;
            for (int i = 0; i < 3; ++i)
                refs.i32(0);
            sibling.specific = refs.data;
            if (invalid == 3)
                sibling.family = 0x22100002;
            if (invalid == 4) {
                sibling.family = 0x21110001;
                sibling.specific = Bytes(4);
            }
            if (invalid == 5)
                sibling.common.opacity_mode = 5;
            if (invalid == 6)
                sibling.common.x = 1;
            if (invalid == 7)
                sibling.common.opacity = 99;
            bad.layers[0].planes.push_back(sibling);
        }
        Document doc(bad);
        doc.transact("oldRedo", [](DocumentData& d) { d.trailing = {123}; }, HistorySelection::PreserveCurrent);
        doc.undo();
        const auto before = encode_cel(doc.data);
        const auto h = doc.data.layers[0].runtime_vector_high_water;
        auto r = execute_vector_fill_menu(doc, request());
        check(!r.accepted && !r.error.empty() && encode_cel(doc.data) == before &&
                  doc.data.layers[0].runtime_vector_high_water == h && doc.can_redo() && !doc.can_undo(),
              "owner5/alias0024/Line4/hiddeninvalidmetadata atomicreject preservesoldRedo");
        check(bad.has_unrendered_content() == unrendered[invalid],
              "independent image admission for each rejected Fill profile");
        if (!unrendered[invalid])
            mode4_original_materials(bad);
        doc.redo();
        auto old_redo = bad;
        old_redo.trailing = {123};
        check(modal_detail::data_same(doc.data, old_redo), "rejected Fill preserves executable complete old Redo");
    }
    auto gray = input;
    const auto before = encode_cel(gray);
    check(!can_apply_vector_fill_menu(gray, request(true)) && !apply_vector_fill_menu(gray, request(true)).accepted &&
              encode_cel(gray) == before,
          "Gray4 remainsunsupported despiteconsumerextension");
    auto mixed = input;
    Plane hidden = input.layers[0].planes[0];
    hidden.common.flags[1] = 0;
    Writer empty;
    for (int i = 0; i < 3; ++i)
        empty.i32(0);
    hidden.specific = empty.data;
    mixed.layers[0].planes.push_back(hidden);
    check(!mixed.has_unrendered_content() && apply_vector_fill_menu(mixed, request()).performed,
          "validhidden exact001mode4sibling admitted and retained");
    mode4_pixels(mixed, true);
    for (int owner_mode : {1, 4})
        for (int child_mode : {1, 4})
            for (bool output : {false, true})
                for (bool opt : {false, true}) {
                    auto layer = input.layers[0];
                    layer.common.opacity_mode = owner_mode;
                    layer.planes[0].common.opacity_mode = child_mode;
                    std::uint64_t storage{}, work{};
                    auto a = decode_vector_paint_archive(layer);
                    bool success{};
                    try {
                        if (output) {
                            if (opt)
                                vector_tool_output_detail::admit_output(layer, &a, storage, work, {}, true);
                            else
                                vector_tool_output_detail::admit_output(layer, &a, storage, work);
                        } else {
                            if (opt)
                                vector_tool_output_detail::admit_metadata(layer, true);
                            else
                                vector_tool_output_detail::admit_metadata(layer);
                        }
                        success = true;
                    } catch (const std::invalid_argument&) {
                    }
                    check(success == (opt || (owner_mode == 1 && child_mode == 1)),
                          "oldprivate signatures forwardfalse; explicitoutputoptin owns itsmetadata guard");
                }
    for (int profile : {0, 1, 2})
        for (int producer = 0; producer < 3; ++producer) {
            auto data = input;
            if (profile) {
                data.layers[0].common.opacity_mode = 4;
                if (profile == 1)
                    data.active_plane()->common.opacity_mode = 1;
            }
            const auto wire = encode_cel(data);
            bool accepted{};
            if (producer == 0) {
                GradationToolSettings settings;
                settings.stops = {{0xffff00000000ffffull, 0}, {0xffffffff00000000ull, 1}};
                accepted = apply_gradation(data, settings, {0, 0, 32, 0, 1}).accepted;
            } else if (producer == 1) {
                ShapeToolSettings settings;
                settings.create_line = 0;
                settings.create_fill = 1;
                accepted = apply_shape(data, settings, {128, 128, 32, 32, 0}, false).accepted;
            } else {
                PolylineToolSettings settings;
                settings.create_line = 0;
                settings.create_fill = 1;
                const std::array<PolylineRawPoint, 3> points{{{16, 16}, {64, 16}, {16, 64}}};
                accepted = apply_polyline(data, settings, points, false).accepted;
            }
            check(!accepted && encode_cel(data) == wire,
                  "GRAD/SHAP/PLLN private defaultfalse doesnotwidenmode4producers");
        }
    for (int owner_mode : {1, 4})
        for (int kind = 0; kind < 6; ++kind) {
            auto seed = input;
            seed.layers[0].common.opacity_mode = owner_mode;
            Document doc(seed);
            doc.transact("oldRedo", [](DocumentData& d) { d.trailing = {123}; }, HistorySelection::PreserveCurrent);
            auto old_redo = doc.data;
            const auto old_high = doc.data.layers[0].runtime_vector_high_water;
            doc.undo();
            VectorFillMenuSession session(doc, request());
            std::stop_source stop;
            if (kind == 0)
                stop.request_stop();
            if (kind == 1)
                doc.data.active_plane()->common.opacity_mode = 1;
            if (kind == 2)
                doc.data.layers[0].runtime_vector_high_water[9] = 42;
            if (kind == 5) {
                doc.data.layers[0].common.opacity_mode = owner_mode == 4 ? 1 : 4;
                old_redo.layers[0].common.opacity_mode = owner_mode == 4 ? 1 : 4;
            }
            const auto before = encode_cel(doc.data);
            const auto h = doc.data.layers[0].runtime_vector_high_water;
            if (kind == 3) {
                forbidden = doc.data.layers[0].specific.size();
                observed = false;
            }
            if (kind == 4) {
                watched = doc.data.layers[0].specific.size();
                copies = 0;
                stop_on_copy = 3;
                allocation_stop = &stop;
            }
            auto r = session.finish(stop.get_token());
            forbidden = watched = stop_on_copy = 0;
            allocation_stop = nullptr;
            check(!r.performed && !r.storage_changed && !r.history_recorded &&
                      (r.stale || r.cancelled || !r.error.empty()) && encode_cel(doc.data) == before &&
                      doc.data.layers[0].runtime_vector_high_water == h && !doc.can_undo() && doc.can_redo(),
                  "mode4stale/cancel/allocation/latecancel retain fullsource/H/oldRedo");
            if (kind == 3)
                check(observed, "mode4allocation failure hookactuallyfires");
            if (kind == 4)
                check(stop.stop_requested() && r.cancelled, "mode4latecancel hookactuallyfires");
            doc.redo();
            check(
                encode_cel(doc.data) == encode_cel(old_redo) &&
                    doc.data.layers[0].runtime_vector_high_water == old_high,
                "owner1/4 stale/cancel/allocation failures replay actual old Redo content/H while preserving the current owner mode");
        }
    auto combined = blank(64);
    combined.active_plane()->common.opacity_mode = 4;
    auto ca = decode_vector_paint_archive(combined.layers[0]);
    for (int i = 0; i < 4080; ++i)
        ca.gradnodes.push_back({i, encode_vector_gradnode({0xffff000000000000ull, 0, {}}), {}});
    ca.face_high_water[3] = 4079;
    combined.layers[0].specific = encode_vector_paint_archive(ca);
    Document aggregate(combined);
    aggregate.set_region_selection(rectangle_selection({0, 0, 2, 2}, {}, {4, 4}));
    aggregate.transact("oldRedo", [](DocumentData& d) { d.trailing = {123}; }, HistorySelection::PreserveCurrent);
    aggregate.undo();
    const auto combined_before = encode_cel(aggregate.data);
    auto spatial = request();
    spatial.app_flags = 1;
    const auto filled = execute_vector_fill_menu(aggregate, spatial);
    if (!filled.error.empty())
        throw std::runtime_error(filled.error);
    check(filled.accepted && filled.history_recorded && encode_cel(aggregate.data) != combined_before &&
              !aggregate.can_redo() && aggregate.can_undo(),
          "mode4 admits large existing pools and records the selection");
    aggregate.undo();
    check(decode_vector_paint_archive(aggregate.data.layers[0]).gradnodes.size() == ca.gradnodes.size(),
          "mode4 undo keeps the existing nodes");
    auto huge = input;
    huge.layers[0].specific.resize(8 * 1024 * 1024 + 1, 0);
    Document budget(huge);
    const auto wire = encode_cel(budget.data);
    forbidden = huge.layers[0].specific.size();
    observed = false;
    const auto r = execute_vector_fill_menu(budget, request());
    forbidden = 0;
    check(!r.accepted && observed && encode_cel(budget.data) == wire,
          "mode4 preserves the source on a failed graph copy");
}

}  // namespace
void* operator new(std::size_t n) {
    if (count_finish_allocations && ++finish_allocations == finish_stop_at && finish_stop)
        finish_stop->request_stop();
    if (whole_hook.document && n == whole_hook.bytes && ++whole_hook.count == whole_hook.at) {
        mutate_live();
        if (whole_hook.fail)
            throw std::bad_alloc();
    }
    if (owner_hook_document && n == owner_hook_bytes) {
        ++owner_hook_count;
        if (owner_hook_count == owner_hook_at) {
            owner_hook_fired = true;
            auto& data = owner_hook_document->data;
            data.current_layer = 1;
            data.layers[0].runtime_vector_high_water[9] = 777;
            data.layers[1].runtime_vector_high_water[0] = 888;
            data.preview[0] = 0x8e;
        }
    }
    if (forbidden && n == forbidden) {
        observed = true;
        throw std::bad_alloc();
    }
    if (watched && n == watched) {
        ++copies;
        if (copies == stop_on_copy) {
            if (allocation_stop)
                allocation_stop->request_stop();
            if (allocation_stale)
                allocation_stale->data.layers[0].runtime_vector_high_water[10] = 999;
        }
    }
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        ordinary();
        selections();
        native_fill_alias_boundary();
        gates_and_atomic();
        partial_shared();
        borrowed_graph_gates();
        late_owner_publication();
        complete_live_currency();
        capture_currency();
        immutable_selection_currency();
        known_capture_costs();
        complete_budget_admission();
        mode4_delivery();
        mode4_cached_and_mask();
        mode4_boundaries();
        final_allocation_cancellation();
        std::cout << "vector Fill menu checks:" << checks << "\n";
        return 0;
    } catch (const std::exception& e) {
        count_finish_allocations = false;
        std::cerr << e.what() << " checks=" << checks << '\n';
        return 1;
    }
}
