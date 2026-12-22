#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/vector_clear_menu.hpp"
#include "../src/vector/edit/vector_grouped_face_delete.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
// Read-only research oracle. No command/mutation kernel creates these expected
// fields. Actual public tests below validate it; no native-runtime golden.
#include "vector_document_geometry_fixture.hpp"

namespace paint_edit_research {
using namespace retas;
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
std::size_t forbidden{}, watched{}, copies{}, stop_on_copy{}, fail_on_copy{};
bool observed{};
std::stop_source* allocation_stop{};
Document* owner_hook_document{};
std::size_t owner_hook_at{};
bool owner_hook_triggered{};
int owner_hook_mode{}, owner_hook_before{-1}, owner_hook_after{-1};
std::uint64_t owner_hook_generation_before{}, owner_hook_generation_after{};
BinaryMask* packet_hook_mask{};
bool packet_hook_bit{};
Bytes* original_hook_bytes{};
DocumentData* original_hook_content{};
Bytes* raster_hook_bytes{};
void check(bool b, const char* message) {
    ++checks;
    if (!b)
        throw std::runtime_error(message);
}
void pixels(const DocumentData& d, int bits) {
    const auto image = d.composite(bits);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            check(image.pixel(x, y) == Pixel{}, "every cleared canvas RGBA equals independent transparent literal");
            check(d.composite_pixel(x, y) == Pixel{}, "stored full/sample cleared pixel agree");
        }
}
DocumentData replay_literal(DocumentData data, bool fresh = true) {
    auto a = decode_vector_paint_archive(data.layers[0]);
    for (auto& m : a.base.models)
        m.value.flags &= 0xffffu;
    for (auto& f : a.faces) {
        f.value.flags &= 0xffffu;
        if (fresh)
            f.suffix.clear();
    }
    for (auto& raw : a.gradnodes) {
        auto n = decode_vector_gradnode(raw.value);
        if (fresh)
            n.suffix.clear();
        raw.value = encode_vector_gradnode(n);
    }
    for (auto& raw : a.gradations) {
        auto g = decode_vector_gradation(raw.value);
        g.flags &= 0xffffu;
        if (fresh)
            g.suffix.clear();
        raw.value = encode_vector_gradation(g);
    }
    for (auto& raw : a.textures) {
        auto t = decode_vector_texture(raw.value);
        t.flags &= 0xffffu;
        t.metadata.clear();
        if (fresh)
            t.suffix.clear();
        Reader r(t.offscreen);
        auto image = decode_offscreen(r);
        t.offscreen = encode_offscreen(image);
        raw.value = encode_vector_texture(t);
    }
    data.layers[0].specific = encode_vector_paint_archive(a);
    return data;
}

// Native typed replay copies known fields, not archive receiver suffixes or
// RCString metadata. Compare the complete typed graph after removing only
// these noncopied fields; direct-command wire assertions remain byte-exact.
using retas_test::typed_equal;
void complete_literals() {
    for (int bits : {32, 64})
        for (auto layout : {Layout::FourOutlinedRectangles, Layout::EmptyExterior}) {
            const auto wire = source(bits, 0x21200000, layout);
            const auto input = decode_cel(wire);
            const auto expected = expected_clear(wire);
            auto direct = input;
            const auto a = apply_vector_clear_menu(direct);
            check(a.handled && a.performed && a.storage_changed && a.history_required && !a.history_recorded &&
                      a.erased_faces == 4,
                  "public direct Clear deletes all four kinds and requires independent history");
            check(encode_cel(direct) == encode_cel(expected),
                  "direct whole CEL equals independently authored all-pool/membership/suffix literal");
            check(direct.layers[0].runtime_vector_high_water == expected.layers[0].runtime_vector_high_water,
                  "direct native sparse H matches independent release-order literal");
            pixels(direct, bits);
            Document doc(input);
            const auto selection = doc.region_selection;
            const auto result = execute_vector_clear_menu(doc);
            check(result.handled && result.history_required && result.history_recorded && result.erased_faces == 4 &&
                      doc.can_undo(),
                  "public Clear publishes one actual VecPaint history item");
            check(encode_cel(doc.data) == encode_cel(expected) && doc.region_selection == selection,
                  "execute complete CEL and retained selection match independent literal");
            const auto first_generation = doc.state_generation();
            const auto again = execute_vector_clear_menu(doc);
            check(again.handled && !again.performed && !again.storage_changed && again.history_required &&
                      again.history_recorded && doc.state_generation() > first_generation &&
                      encode_cel(doc.data) == encode_cel(expected),
                  "repeated Clear on identical empty storage still appends one native history item");
            doc.undo();
            check(doc.can_undo() && doc.can_redo() && encode_cel(doc.data) == encode_cel(expected),
                  "first Undo replays the identical second Clear snapshot");
            doc.undo();
            check(!doc.can_undo() && doc.can_redo() && encode_cel(doc.data) == encode_cel(replay_literal(input)),
                  "second Undo restores all original Faces and materials");
            doc.redo();
            doc.redo();
            check(encode_cel(doc.data) == encode_cel(expected) && !doc.can_redo(),
                  "two Redos restore exact independently authored clear state");
            const auto path = std::filesystem::temp_directory_path() / ("retas-vector-clear-" + std::to_string(bits) +
                                                                        "-" + std::to_string(int(layout)) + ".cel");
            doc.save(path, SavePolicy::LegacyCanonical);
            const auto reopened = decode_cel(read_file(path));
            std::filesystem::remove(path);
            check(encode_cel(reopened) == retas_test::load_expectation::file(encode_cel(expected)),
                  "actual filesystem CEL save/load preserves full independent clear literal");
            pixels(reopened, bits);
        }
}
void scope_and_noops() {
    for (int bits : {32, 64}) {
        for (int state : {0, 2, 3, 4}) {
            Document doc(decode_cel(source(bits, 0x21200000, Layout::EmptyExterior)));
            RegionSelection selection;
            selection.state = SelectionLayerState(state);
            selection.bounds = {100, 100, 1, 1};
            selection.carrier_size = {16, 16};
            if (state >= 3) {
                auto mask = std::make_shared<BinaryMask>(16, 16);
                mask->set(15, 15);
                selection.mask = mask;
            }
            doc.set_region_selection(selection);
            const auto result = execute_vector_clear_menu(doc);
            check(
                result.handled && result.erased_faces == 4 && result.history_recorded &&
                    doc.region_selection == selection,
                "marked Region Clear ignores unrelated actual selection masks/state4 spatial data without fabricating cached geometry");
        }
        for (int mode = 0; mode < 3; ++mode) {
            auto input = decode_cel(source(bits, 0x21200000, Layout::FourOutlinedRectangles));
            {
                auto graph = decode_vector_paint_archive(input.layers[0]);
                for (auto& f : graph.faces)
                    f.value.flags &= ~0x10000000u;
                for (auto& r : graph.gradations) {
                    auto g = decode_vector_gradation(r.value);
                    g.flags &= ~0x10000000u;
                    r.value = encode_vector_gradation(g);
                }
                for (auto& r : graph.textures) {
                    auto t = decode_vector_texture(r.value);
                    t.flags &= ~0x10000000u;
                    r.value = encode_vector_texture(t);
                }
                input.layers[0].specific = encode_vector_paint_archive(graph);
            }
            if (mode == 0) {
                auto a = decode_vector_paint_archive(input.layers[0]);
                for (auto& face : a.faces)
                    face.value.flags &= ~0x10000u;
                input.layers[0].specific = encode_vector_paint_archive(a);
            }
            if (mode == 1)
                input.layers[0].planes[0].common.flags[2] = 0;
            if (mode == 2)
                input.layers[0].planes[0].common.flags[0] = 1;
            Document doc(input);
            const auto result = execute_vector_clear_menu(doc);
            check(result.handled && !result.performed && !result.storage_changed && result.history_required &&
                      result.history_recorded && encode_cel(doc.data) == encode_cel(input) && doc.can_undo(),
                  "no marked Region/no selected child/busy child still owns unconditional Paint-prelude history");
            doc.undo();
            check(!doc.can_undo() && doc.can_redo() && typed_equal(doc.data, input),
                  "identical no-op Clear history Undo is real and exact");
        }
        auto input = decode_cel(source(bits, 0x21200000, Layout::EmptyExterior));
        auto a = decode_vector_paint_archive(input.layers[0]);
        a.faces.clear();
        a.gradnodes.clear();
        a.gradations.clear();
        a.textures.clear();
        a.regions.clear();
        a.border.regions.clear();
        a.face_high_water.fill(-1);
        input.layers[0].specific = encode_vector_paint_archive(a);
        Writer plane;
        for (int k = 0; k < 3; ++k)
            plane.i32(0);
        plane.u8(0xbe);
        input.layers[0].planes[0].specific = plane.data;
        Document doc(input);
        const auto result = execute_vector_clear_menu(doc);
        check(result.handled && !result.performed && result.history_recorded &&
                  encode_cel(doc.data) == encode_cel(input),
              "no physical Region at all still publishes one Paint-prelude item");
    }
}
void selective_hidden() {
    for (int bits : {32, 64})
        for (bool full : {false, true}) {
            auto input = decode_cel(source(bits, 0x21200000, Layout::EmptyExterior));
            auto& l = input.layers[0];
            auto a = decode_vector_paint_archive(l);
            a.faces.push_back({4, {0, 1, 0x9876333322221111ull, -1}, {0xcb}});
            a.regions[0].value.faces.insert(a.regions[0].value.faces.begin(), 4);
            a.face_high_water[2] = 4;
            if (full)
                for (auto& f : a.faces)
                    f.value.flags &= ~0x10000u;
            l.specific = encode_vector_paint_archive(a);
            l.planes[0].common.flags[1] = 0;
            auto visible = l.planes[0];
            visible.common.flags[1] = 1;
            visible.common.flags[2] = 1;
            if (full)
                visible.common.flags[3] = 0;
            Writer list;
            vector_refs(list, {4});
            vector_refs(list, {});
            vector_refs(list, {});
            list.u8(0xce);
            visible.specific = list.data;
            l.planes.push_back(visible);
            l.current_plane = 1;
            auto expected = input;
            auto e = a;
            e.faces.pop_back();
            e.regions[0].value.faces.erase(e.regions[0].value.faces.begin());
            e.face_high_water[2] = 3;
            expected.layers[0].runtime_vector_high_water[8] = 3;
            Writer empty;
            for (int k = 0; k < 3; ++k)
                empty.i32(0);
            empty.u8(0xce);
            expected.layers[0].planes[1].specific = empty.data;
            if (full)
                expected.layers[0].planes[1].common.flags[3] = 1;
            expected.layers[0].specific = encode_vector_paint_archive(e);
            Document doc(input);
            if (full)
                doc.set_region_selection(full_selection(16, 16, {}, {16, 16}));
            const auto r = execute_vector_clear_menu(doc);
            check(
                r.handled && r.erased_faces == 1 && r.history_recorded &&
                    encode_cel(doc.data) == encode_cel(full ? expected : retas_test::bound_fields(expected)),
                "ANY marked hidden-plane Face selects exterior Region and deletes unmarked selected-plane Face only; allSelected counts every hidden owner child");
            check(doc.data.layers[0].planes[0].specific == input.layers[0].planes[0].specific,
                  "hidden sibling material membership remains byte-exact");
            const auto actual = decode_vector_paint_archive(doc.data.layers[0]);
            check(actual.gradnodes.size() == 2 && actual.gradations.size() == 1 && actual.textures.size() == 1 &&
                      actual.faces.size() == 4,
                  "selective grouped Clear preserves unrelated shared gradient and embedded texture consumers");
            pixels(doc.data, bits);
            doc.undo();
            check(typed_equal(doc.data, input),
                  "selective actual Undo restores both plane lists and first physical Face occurrence");
            doc.redo();
            check(typed_equal(doc.data, expected), "selective Redo restores complete independent CEL and sparse H");
            doc = Document(decode_cel(source(bits, 0x21200000, Layout::FourOutlinedRectangles)));
            doc.data.layers[0].planes[0].common.flags[0] = 2;
            const auto exact = execute_vector_clear_menu(doc);
            check(exact.handled && exact.erased_faces == 4 && exact.history_recorded,
                  "63BC20 rejects busy value exactly1; raw value2 remains eligible");
        }
}
void grouped_budget() {
    auto d = decode_cel(source(64, 0x21200000, Layout::EmptyExterior));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    const auto before = encode_vector_paint_archive(a);
    const auto planes = l.planes[0].specific;
    std::uint64_t wire = 8192, nodes = 100, refs = 200, storage{}, work{};
    vector_graph_detail::Editor edit(a.base, &a, l, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs, storage,
                                     work, {});
    vector_boundary_detail::Integrator context(edit);
    const std::vector<int> regions{0};
    const std::vector<std::size_t> selected{0};
    storage = std::uint64_t(PTRDIFF_MAX) - 36;
    forbidden = 16;
    observed = false;
    bool rejected{};
    try {
        (void)vector_grouped_face_detail::delete_region_faces(context, regions, selected);
    } catch (const std::length_error&) {
        rejected = true;
    }
    forbidden = 0;
    check(rejected && !observed,
          "insufficient shared storage rejects before allocating physical Region Face occurrence copy");
    check(encode_vector_paint_archive(a) == before && l.planes[0].specific == planes,
          "group input budget rejection precedes every Face/material ownership mutation");
}
void solid_alpha_matrix() {
    for (int bits : {32, 64})
        for (bool preserve : {false, true})
            for (std::uint64_t old_alpha : {0x1234ull, 0xffffull})
                for (std::uint64_t incoming_alpha : {0x2345ull, 0xffffull}) {
                    auto d = decode_cel(source(bits, 0x21200000, Layout::EmptyExterior));
                    auto& l = d.layers[0];
                    auto a = decode_vector_paint_archive(l);
                    const auto old = (old_alpha << 48) | 0x111122223333ull,
                               incoming = (incoming_alpha << 48) | 0x444455556666ull;
                    a.faces[0].value.flags = 0x80010001;
                    a.faces[0].value.color = old;
                    std::uint64_t wire = 8192, nodes = 100, refs = 200, storage{}, work{};
                    vector_graph_detail::Editor edit(a.base, &a, l, vector_graph_detail::BorderOwnerTag{}, wire, nodes,
                                                     refs, storage, work, {});
                    vector_boundary_detail::Integrator context(edit);
                    const auto expected = preserve && old_alpha < 0xffff
                                              ? ((old_alpha << 48) | (incoming & 0x0000ffffffffffffull))
                                              : incoming;
                    check(context.replace_face_solid(0, incoming, preserve),
                          "native solid alpha branch reports actual color storage change");
                    check(
                        a.faces[0].value.color == expected && a.faces[0].value.flags == 0x80010001 &&
                            a.faces[0].value.material == -1,
                        "partial old solid alpha preserves only belowFFFF; opaque old alpha uses whole incoming Color64");
                    check(!context.replace_face_solid(0, expected, false),
                          "equal exact solid and flags reports no persistent change");
                    context.publish();
                }
}
void materializer_only() {
    for (int bits : {32, 64}) {
        auto d = decode_cel(source(bits, 0x21200000, Layout::FourRectangles));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        a.gradnodes.clear();
        a.gradations.clear();
        a.textures.clear();
        a.face_high_water[3] = a.face_high_water[4] = a.face_high_water[5] = -1;
        for (auto& f : a.faces) {
            f.value.flags = 0x10001;
            f.value.color = 0xffff00000000ffffull;
            f.value.material = -1;
        }
        a.faces.push_back({4, {4, 0x10001, 0xffff00000000ffffull, -1}, {0xe4}});
        a.regions.back().value.faces = {4};
        a.face_high_water[2] = 4;
        Writer ps;
        vector_refs(ps, {0, 1, 2, 3, 4});
        vector_refs(ps, {});
        vector_refs(ps, {});
        l.planes[0].specific = ps.data;
        l.planes[0].common.flags[2] = 0;
        l.specific = encode_vector_paint_archive(a);
        Document doc(d);
        const auto before = encode_cel(d);
        const auto r = execute_vector_clear_menu(doc);
        const auto after = encode_cel(doc.data);
        const auto out = decode_vector_paint_archive(doc.data.layers[0]);
        check(
            r.handled && !r.performed && r.storage_changed && !r.erased_faces && r.history_required &&
                r.history_recorded,
            "materializer-only change does not become native delete BOOL, while storage and unconditional history remain true");
        check(out.regions.size() == 1 && out.base.models.empty() && out.base.vertices.empty() &&
                  out.faces.size() == 1 && after != before,
              "original marked Regions are still materialized with no selected Paint planes");
        doc.undo();
        check(typed_equal(doc.data, d) && doc.can_redo(),
              "materializer-only actual Undo restores all source geometry and materials");
        doc.redo();
        check(typed_equal(doc.data, decode_cel(after)), "materializer-only Redo restores complete stored output");
    }
}
void metadata_limits() {
    for (int kind = 0; kind < 3; ++kind) {
        Document doc(decode_cel(source(32, 0x21200000, Layout::FourOutlinedRectangles)));
        doc.commit(doc.data, "old redo", HistorySelection::PreserveCurrent);
        doc.undo();
        const auto source_bytes = doc.data.layers[0].specific;
        Bytes* field = kind == 0   ? &doc.data.layers[0].common.name
                       : kind == 1 ? &doc.data.layers[0].planes[0].common.suffix
                                   : &doc.data.trailing;
        const auto bytes = 2ull * 1024 * 1024 + kind;
        field->resize(bytes, 0xdc);
        const auto pointer = field->data();
        forbidden = bytes;
        observed = false;
        const auto r = execute_vector_clear_menu(doc);
        forbidden = 0;
        check(!r.handled && !r.history_recorded && observed && field->data() == pointer &&
                  doc.data.layers[0].specific == source_bytes && !doc.can_undo() && doc.can_redo(),
              "metadata allocation failure leaves the current owner and its prior Redo intact");
    }
    auto d = decode_cel(source(32, 0x21200000, Layout::FourOutlinedRectangles));
    d.layers[0].specific.resize(8ull * 1024 * 1024 + 1);
    Document doc(d);
    forbidden = d.layers[0].specific.size();
    observed = false;
    bool rejected{};
    try {
        VectorClearMenuSession session(doc);
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    forbidden = 0;
    check(rejected && observed && !doc.can_undo(),
          "failed allocation of a large graph leaves no partial session or history");
}

void rejection_and_stale() {
    for (int mode = 0; mode < 11; ++mode) {
        Document doc(decode_cel(source(64, 0x21200000, Layout::FourOutlinedRectangles)));
        VectorClearMenuSession session(doc);
        if (mode == 0)
            doc.data.layers[0].runtime_vector_high_water[8] = 8;
        if (mode == 1)
            doc.data.layers[0].common.position[0].value = -0.0;
        if (mode == 2)
            doc.data.layers[0].planes[0].common.flags[2] = 0;
        if (mode == 3)
            doc.data.layers[0].specific.back() ^= 1;
        if (mode == 4)
            doc.data.layers[0].opaque_record = {1};
        if (mode == 5)
            doc.data.layers[0].planes[0].opaque_record = {2};
        if (mode == 6)
            doc.data.layers[0].common.flags[3] = 0;
        if (mode == 7)
            doc.data.layers[0].common.x = 1;
        if (mode == 8)
            doc.set_region_selection(rectangle_selection({0, 0, 1, 1}));
        if (mode == 9) {
            auto previous = doc.region_selection;
            doc.set_region_selection(rectangle_selection({0, 0, 1, 1}));
            doc.set_region_selection(previous);
        }
        if (mode == 10)
            doc.data.layers[0].planes[0].specific.push_back(9);
        const auto before = encode_cel(doc.data);
        const auto result = session.finish();
        check(!result.handled && result.stale && !result.history_recorded && encode_cel(doc.data) == before &&
                  !doc.can_undo(),
              "changed source/marks/H/IEEE/envelope/selection epoch is rejected atomically");
    }
    for (int mode = 0; mode < 8; ++mode) {
        Document doc(decode_cel(source(64, 0x21200000, Layout::FourOutlinedRectangles)));
        VectorClearMenuOptions options;
        if (mode == 0)
            options.application_flags |= 1;
        if (mode == 1)
            options.application_flags = 0;
        if (mode == 2)
            options.runtime_enabled = false;
        if (mode == 3)
            doc.data.layers[0].family = 0x28000000;
        if (mode == 4)
            doc.data.layers[0].common.flags[2] = 0;
        if (mode == 5)
            doc.data.layers[0].common.flags[1] = 0;
        if (mode == 6)
            doc.data.layers[0].planes[0].common.opacity_mode = 4;
        if (mode == 7)
            doc.data.layers[0].family = 0x20000100;
        const auto before = encode_cel(doc.data);
        const auto result = execute_vector_clear_menu(doc, options);
        check(
            !result.handled && !result.history_recorded && encode_cel(doc.data) == before && !doc.can_undo(),
            "invalid empty-spatial/operation/runtime/owner/visibility/maskmode requests fail without history or storage");
    }
    Document doc(decode_cel(source(32, 0x21200000, Layout::EmptyExterior)));
    auto mask = std::make_shared<BinaryMask>(16, 16);
    mask->set(0, 0);
    RegionSelection sel;
    sel.state = SelectionLayerState::Mask;
    sel.bounds = {0, 0, 1, 1};
    sel.mask = mask;
    sel.carrier_size = {16, 16};
    doc.set_region_selection(sel);
    VectorClearMenuSession session(doc);
    mask->set(0, 0, false);
    const auto before = encode_cel(doc.data);
    const auto r = session.finish();
    check(
        !r.handled && r.stale && !doc.can_undo() && encode_cel(doc.data) == before,
        "mutable mask alias cannot change captured Clear witness unnoticed even though native mark route does not query it");
}
void terminal_sessions() {
    Document doc(decode_cel(source(32, 0x21200000, Layout::EmptyExterior)));
    const auto before = encode_cel(doc.data);
    VectorClearMenuSession cancelled(doc);
    cancelled.cancel();
    const auto c = cancelled.finish();
    check(!c.handled && !c.history_recorded && !doc.can_undo() && encode_cel(doc.data) == before,
          "explicit Session cancel is terminal without source or history changes");
    VectorClearMenuSession finished(doc);
    check(finished.finish().history_recorded, "live captured Session publishes its single unconditional history item");
    const auto generation = doc.state_generation();
    check(!finished.finish().handled && doc.state_generation() == generation,
          "second finish does not repeat accepted prelude history");
}
bool same_high(const DocumentData& a, const DocumentData& b) {
    if (a.layers.size() != b.layers.size())
        return false;
    for (std::size_t i = 0; i < a.layers.size(); ++i)
        if (a.layers[i].runtime_vector_high_water != b.layers[i].runtime_vector_high_water)
            return false;
    return true;
}
bool same_nonwire(const DocumentData& a, const DocumentData& b) {
    return a.version == b.version && a.dga == b.dga && a.unrestored_external_content == b.unrestored_external_content &&
           a.original == b.original && a.original_content == b.original_content;
}
void borrowed_graph_limits() {
    for (int bits : {32, 64})
        for (int kind = 0; kind < 4; ++kind)
            for (int path = 0; path < 3; ++path) {
                auto input = decode_cel(source(bits, 0x21200000, Layout::EmptyExterior));
                auto a = decode_vector_paint_archive(input.layers[0]);
                a.outer_suffix.assign(256 * 1024, 0xdc);
                // Independent just-over aggregate prefixes: original9 records plus4088
                // Scale records=4097. Original11 geometry/Border/Paint refs plus8182
                // nullable Vertex adjacency occurrences=8193; individual list stays<=8192.
                if (kind == 0) {
                    for (int i = 0; i < 4088; ++i)
                        a.base.scales.push_back({i, {0x3f800000, 0}, {}});
                    a.base.high_water[1] = 4087;
                }
                if (kind == 1) {
                    a.base.vertices.push_back({0, {0, 0, std::vector<int>(8182, -1)}, {}});
                    a.base.high_water[0] = 0;
                }
                input.layers[0].specific = encode_vector_paint_archive(a);
                if (kind == 2)
                    for (int i = 0; i < 4; ++i)
                        input.layers[0].specific[std::size_t(i)] = 0xff;
                if (kind == 3) {
                    Writer malformed;
                    malformed.i32(-1);
                    malformed.i32(0);
                    malformed.i32(0);
                    input.layers[0].planes[0].specific = malformed.data;
                }
                Document doc(input);
                doc.transact(
                    "existing graph-limit Redo", [](DocumentData& d) { d.trailing.push_back(0xe9); },
                    HistorySelection::PreserveCurrent);
                const auto redo = doc.data;
                const auto redo_wire = encode_cel(redo);
                doc.undo();
                const auto before = doc.data;
                const auto before_wire = encode_cel(before);
                const auto generation = doc.state_generation(),
                           selection_generation = doc.region_selection_generation();
                const auto selection = doc.region_selection;
                forbidden = doc.data.layers[0].specific.size();
                observed = false;
                bool rejected{};
                if (path == 0) {
                    const auto r = apply_vector_clear_menu(doc.data);
                    rejected = !r.handled && !r.history_required && !r.history_recorded && !r.storage_changed;
                } else if (path == 1) {
                    const auto r = execute_vector_clear_menu(doc);
                    rejected = !r.handled && !r.history_required && !r.history_recorded && !r.storage_changed;
                } else
                    try {
                        VectorClearMenuSession session(doc);
                    } catch (const std::exception&) {
                        rejected = true;
                    }
                forbidden = 0;
                check(rejected && observed == (kind < 2),
                      "valid large counts reach the clone while malformed framing fails before allocation");
                check(encode_cel(doc.data) == before_wire && same_high(doc.data, before) &&
                          same_nonwire(doc.data, before) && doc.data.current_layer == before.current_layer,
                      "preclone graph rejection preserves complete original CEL/H/nonwire/current");
                check(doc.state_generation() == generation &&
                          doc.region_selection_generation() == selection_generation &&
                          doc.region_selection == selection && !doc.can_undo() && doc.can_redo(),
                      "preclone graph rejection preserves generations/selection/oldRedo without adding Undo");
                if (path < 2) {
                    std::stop_source stop;
                    stop.request_stop();
                    forbidden = doc.data.layers[0].specific.size();
                    observed = false;
                    const auto r = path == 0 ? apply_vector_clear_menu(doc.data, {}, {}, stop.get_token())
                                             : execute_vector_clear_menu(doc, {}, stop.get_token());
                    forbidden = 0;
                    check(r.cancelled && !r.history_required && !r.history_recorded && !observed,
                          "cancelled invalid graph entry rejects without source snapshot allocation or history");
                    check(encode_cel(doc.data) == before_wire && same_high(doc.data, before) &&
                              doc.data.current_layer == before.current_layer && doc.state_generation() == generation &&
                              !doc.can_undo() && doc.can_redo(),
                          "cancelled preclone graph entry preserves complete current CEL/H and oldRedo");
                }
                doc.redo();
                check(encode_cel(doc.data) == redo_wire && same_high(doc.data, redo) && doc.can_undo() &&
                          !doc.can_redo(),
                      "old graph-limit Redo remains executable with complete original payload/H");
            }
}
void late_owner_publication() {
    for (int bits : {32, 64})
        for (std::size_t phase : {1u, 2u})
            for (bool wrapper : {false, true}) {
                auto input = decode_cel(source(bits, 0x21200000, Layout::FourOutlinedRectangles));
                auto unrelated = make_document(16, 16, bits, 144).layers[0];
                unrelated.common.name = ascii("unrelated late current owner");
                input.layers.push_back(std::move(unrelated));
                input.current_layer = 0;
                input.preview = Bytes(2 * 1024 * 1024, 0x6d);
                Document control(input);
                const auto unhooked = execute_vector_clear_menu(control);
                check(unhooked.handled && unhooked.history_recorded,
                      "unhooked literal reaches unconditional Clear history publication");
                Document doc(input);
                doc.transact(
                    "existing Redo", [](DocumentData& d) { d.trailing.push_back(0xe7); },
                    HistorySelection::PreserveCurrent);
                auto expected_redo = doc.data;
                expected_redo.current_layer = 1;
                doc.undo();
                check(doc.data.current_layer == 0 && !doc.can_undo() && doc.can_redo(),
                      "two-owner fixture has original0 and executable old Redo before capture");
                auto expected_live = doc.data;
                expected_live.current_layer = 1;
                const auto expected_wire = encode_cel(expected_live), redo_wire = encode_cel(expected_redo);
                const auto generation = doc.state_generation(),
                           selection_generation = doc.region_selection_generation();
                const auto selection = doc.region_selection;
                const auto arm = [&] {
                    watched = 2 * 1024 * 1024;
                    copies = 0;
                    owner_hook_document = &doc;
                    owner_hook_at = phase + (wrapper ? 1u : 0u);
                    owner_hook_triggered = false;
                };
                VectorClearMenuResult result;
                if (wrapper) {
                    arm();
                    result = execute_vector_clear_menu(doc);
                } else {
                    VectorClearMenuSession session(doc);
                    arm();
                    result = session.finish();
                }
                watched = owner_hook_at = 0;
                owner_hook_document = nullptr;
                check(owner_hook_triggered && copies >= phase + (wrapper ? 1u : 0u),
                      "prepared history allocation delivers the live owner change before publication");
                check(owner_hook_before == 0 && owner_hook_after == 1 && owner_hook_generation_before == generation &&
                          owner_hook_generation_after == generation,
                      "hook switches current_layer alone without advancing document epoch");
                check(!result.handled && result.stale && !result.cancelled && !result.history_recorded &&
                          !result.storage_changed && !result.performed,
                      "late ownership change rejects Clear and records stale without publication");
                check(!result.error.empty(),
                      "prepared content and history source checks report a concrete stale error");
                check(doc.data.current_layer == 1,
                      "external current_layer1 survives Clear rejection without normalization");
                check(encode_cel(doc.data) == expected_wire && same_high(doc.data, expected_live) &&
                          same_nonwire(doc.data, expected_live),
                      "complete independent live CEL/H/nonwire data retains actual external owner update");
                check(doc.state_generation() == generation &&
                          doc.region_selection_generation() == selection_generation &&
                          doc.region_selection == selection,
                      "late stale exit preserves document and selection generations and witness");
                check(!doc.can_undo() && doc.can_redo(), "late stale Clear adds no Undo and retains old Redo");
                doc.redo();
                check(doc.data.current_layer == 1 && encode_cel(doc.data) == redo_wire &&
                          same_high(doc.data, expected_redo) && same_nonwire(doc.data, expected_redo) &&
                          doc.can_undo() && !doc.can_redo(),
                      "actual old Redo replays full independent payload/H while retaining new current owner1");
            }
}
void atomic_publication() {
    auto input = decode_cel(source(64, 0x21200000, Layout::FourOutlinedRectangles));
    Document history(input);
    history.data.trailing = Bytes(512 * 1024 + 73, 0xc7);
    history.transact("old", [&](DocumentData& d) { d.trailing = input.trailing; }, HistorySelection::PreserveCurrent);
    VectorClearMenuSession pending(history);
    forbidden = 512 * 1024 + 73;
    observed = false;
    const auto done = pending.finish();
    forbidden = 0;
    check(done.history_recorded && !observed, "Clear never clones unrelated retained old Undo metadata");
    history.undo();
    history.undo();
    check(history.data.trailing.size() == 512 * 1024 + 73, "older unrelated Undo remains reachable");
    for (bool fail : {false, true}) {
        Document doc(input);
        doc.commit(doc.data, "old redo", HistorySelection::PreserveCurrent);
        doc.undo();
        VectorClearMenuSession pending(doc);
        const auto before = encode_cel(doc.data);
        const auto h = doc.data.layers[0].runtime_vector_high_water;
        std::stop_source stop;
        watched = doc.data.layers[0].specific.size();
        copies = 0;
        if (fail)
            fail_on_copy = 3;
        else {
            stop_on_copy = 3;
            allocation_stop = &stop;
        }
        const auto r = pending.finish(stop.get_token());
        watched = stop_on_copy = fail_on_copy = 0;
        allocation_stop = nullptr;
        check(copies == 3 && (fail ? !r.handled : r.cancelled) && !r.history_recorded &&
                  encode_cel(doc.data) == before && doc.data.layers[0].runtime_vector_high_water == h &&
                  !doc.can_undo() && doc.can_redo(),
              "rollback snapshot allocation stop/failure preserves original source/H and old Redo");
    }
    Document stopped(input);
    std::stop_source stop;
    stop.request_stop();
    const auto r = execute_vector_clear_menu(stopped, {}, stop.get_token());
    check(r.cancelled && !r.history_recorded && !stopped.can_undo() && encode_cel(stopped.data) == encode_cel(input),
          "pre-cancelled Clear appends no unconditional item");
}
void full_plane_literals() {
    for (int bits : {32, 64})
        for (unsigned flags : {0x200u, 0x201u}) {
            auto input = decode_cel(source(bits, 0x21200000, Layout::FourOutlinedRectangles, false));
            auto a = decode_vector_paint_archive(input.layers[0]);
            for (auto& f : a.faces)
                f.value.flags &= ~0x10000u;
            input.layers[0].specific = encode_vector_paint_archive(a);
            input.layers[0].planes[0].common.flags[3] = 0;
            if (flags & 1)
                input.layers[0].common.flags[3] = 0;
            auto expected = expected_clear(encode_cel(input));
            expected.layers[0].planes[0].common.flags[3] = 1;
            const auto selection = full_selection(16, 16, {}, {16, 16});
            VectorClearMenuOptions options;
            options.application_flags = flags;
            auto direct = input;
            check(can_clear_vector_menu(direct, options, selection),
                  "FullPlane query accepts both native200 and201 Face routes with correct owner scope gate");
            const auto result = apply_vector_clear_menu(direct, options, selection);
            check(result.handled && result.performed && result.erased_faces == 4 && result.storage_changed &&
                      result.history_required && !result.history_recorded,
                  "FullPlane marks and clears all unmarked solid/shared gradient/texture Faces");
            check(encode_cel(direct) == encode_cel(expected) && same_high(direct, expected),
                  "FullPlane complete independent CEL/H includes persisted selected-plane scope marker");
            check(result.immediate_dirty == VectorBounds{32, 32, 225, 225} && result.context_dirty == VectorBounds{} &&
                      result.document_damage == Rect{2, 2, 13, 13},
                  "FullPlane retains existing deletion/context split and unions damage for the document");
            pixels(direct, bits);
            Document doc(input);
            doc.set_region_selection(selection);
            VectorClearMenuSession session(doc, options);
            check(encode_cel(doc.data) == encode_cel(input) && !doc.can_undo(),
                  "FullPlane capture does not eagerly mark persisted source");
            const auto published = session.finish();
            check(published.history_recorded && encode_cel(doc.data) == encode_cel(expected) &&
                      doc.region_selection == selection,
                  "FullPlane Session publishes one actual snapshot while preserving modern selection state");
            doc.undo();
            check(typed_equal(doc.data, input) && doc.region_selection == selection,
                  "FullPlane Undo restores native copied geometry/materials and selection");
            doc.redo();
            check(typed_equal(doc.data, expected), "FullPlane Redo restores native copied geometry/materials");
            const auto path = std::filesystem::temp_directory_path() /
                              ("retas-clear-full-" + std::to_string(bits) + "-" + std::to_string(flags) + ".cel");
            const auto serialized = encode_cel(doc.data);
            doc.save(path, SavePolicy::LegacyCanonical);
            const auto reopened = decode_cel(read_file(path));
            std::filesystem::remove(path);
            check(encode_cel(reopened) == retas_test::load_expectation::file(serialized) &&
                      typed_equal(reopened, expected),
                  "FullPlane filesystem save/reopen preserves all persistent CEL bytes");
            pixels(reopened, bits);
        }
}
void full_plane_marker_and_scope() {
    for (int bits : {32, 64}) {
        auto input = expected_clear(source(bits, 0x21200000, Layout::FourOutlinedRectangles));
        input.layers[0].planes[0].common.flags[3] = 0;
        auto expected = input;
        expected.layers[0].planes[0].common.flags[3] = 1;
        Document doc(input);
        doc.set_region_selection(full_selection(16, 16, {}, {16, 16}));
        const auto r = execute_vector_clear_menu(doc);
        check(r.handled && !r.performed && r.storage_changed && r.erased_faces == 0 && r.history_recorded &&
                  encode_cel(doc.data) == encode_cel(expected),
              "empty FullPlane still persists plane scope marker as storage-only history");
        doc.undo();
        check(typed_equal(doc.data, input) && doc.data.layers[0].planes[0].common.flags[3] == 1,
              "FullPlane Undo regenerates scope marks from current selection");
        doc.redo();
        check(typed_equal(doc.data, expected), "marker-only Redo restores actual metadata payload");
        auto no_selected = input;
        no_selected.layers[0].planes[0].common.flags[2] = 0;
        Document hidden(no_selected);
        hidden.set_region_selection(doc.region_selection);
        const auto noop = execute_vector_clear_menu(hidden);
        check(noop.handled && !noop.performed && !noop.storage_changed && noop.history_recorded &&
                  encode_cel(hidden.data) == encode_cel(no_selected),
              "FullPlane with no selected planes still publishes unconditional history without fabricating marker");
        auto unscoped = input;
        unscoped.layers[0].common.flags[3] = 0;
        Document rejected(unscoped);
        rejected.set_region_selection(doc.region_selection);
        check(!execute_vector_clear_menu(rejected).handled && !rejected.can_undo(),
              "FullPlane200 retains native owner scope gate");
        VectorClearMenuOptions spatial_options;
        spatial_options.application_flags = 0x201;
        check(execute_vector_clear_menu(rejected, spatial_options).history_recorded,
              "FullPlane201 admits owner without scope mark");
    }
}
DocumentData spatial_exterior(int bits, bool colored) {
    auto d = decode_cel(source(bits, 0x21200000, Layout::EmptyExterior, false));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.faces.clear();
    a.gradnodes.clear();
    a.gradations.clear();
    a.textures.clear();
    a.regions[0].value.faces.clear();
    a.face_high_water.fill(-1);
    a.face_high_water[1] = 0;
    l.runtime_vector_high_water.fill({});
    if (colored) {
        a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {0xa6}}};
        a.regions[0].value.faces = {0};
        a.face_high_water[2] = 0;
    }
    Writer p;
    vector_refs(p, colored ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    vector_refs(p, {});
    vector_refs(p, {});
    p.u8(0xbe);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
Layer outlined_cache(int bits) {
    auto d = decode_cel(source(bits, 0x20800000, Layout::FourOutlinedRectangles, false));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices.resize(4);
    a.base.subcurves.resize(4);
    a.base.models.resize(1);
    a.base.high_water = {3, -1, 3, 0, -1, -1};
    a.loops.resize(1);
    a.loops[0].value.region = 4;
    a.regions = {a.regions[0], a.regions.back()};
    a.regions[1].value.holes = {0};
    a.faces = {{0, {0, 1, 0xffff000000000000ull, -1}, {0xa6}}};
    a.gradnodes.clear();
    a.gradations.clear();
    a.textures.clear();
    a.face_high_water = {0, 4, 0, -1, -1, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0};
    a.border.regions = {0, 4};
    l.common.depth = 1;
    Writer p;
    vector_refs(p, {0});
    vector_refs(p, {});
    vector_refs(p, {});
    p.u8(0xbe);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return l;
}
DocumentData blank_rectangle_clear_literal(DocumentData d) {
    // One copied rectangular selection allocates MC/V/SC0..3, Loop0,
    // Regions1/2. Retire exterior1 first (cursor1,H2), then seed2 and Loop0.
    // First geometric release lowers each cursor without lowering H3. No
    // Face allocation occurs with EMPTY PlaneMap and a completely empty target.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water[1] = 2;
    for (int pool : {0, 2, 3})
        l.runtime_vector_high_water[std::size_t(pool)] = 3;
    l.runtime_vector_high_water[6] = -1;
    l.runtime_vector_high_water[7] = 2;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData outlined_spatial_literal(DocumentData d, std::array<int, 2> delta) {
    // Independent target fields for a one-MC four-SC cached rectangle. The
    // EMPTY PlaneMap never clones its black Face. Existing exterior Face0 is
    // inherited by bounded Region1 and then deleted as Face1; exterior Face0
    // survives with a transparent hole. Source suffixes are fresh on copies.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    const int x = 32 + delta[0], y = 32 + delta[1], z = 96 + delta[0], b = 96 + delta[1];
    const std::array<std::array<int, 2>, 4> points{{{x, y}, {z, y}, {z, b}, {x, b}}};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices.push_back(
            {i, {points[i][0], points[i][1], i == 0 ? std::vector<int>{0, 3} : std::vector<int>{i - 1, i}}, {}});
        a.base.subcurves.push_back({i,
                                    {i,
                                     (i + 1) % 4,
                                     (points[i][0] + points[(i + 1) % 4][0]) / 2,
                                     (points[i][1] + points[(i + 1) % 4][1]) / 2,
                                     0,
                                     {}},
                                    {}});
    }
    VectorModelCurve m;
    m.subcurves = {0, 1, 2, 3};
    m.flags = 0x43;
    m.line = -1;
    m.target_kinds = {0, 1};
    m.targets = {0, 1};
    m.scalars = {x, y, z + 1, b + 1, 0, 0, 0, 0};
    m.crosspoints = {-1, -1};
    a.base.models = {{0, m, {}}};
    a.base.high_water = {3, -1, 3, 0, -1, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0};
    a.border.regions = {0, 1};
    a.regions[0].value.holes = {0};
    a.regions.push_back({1, {{{{0, 1}}, 1, {x, y, z + 1, b + 1}, {}}, {}, {}}, {}});
    a.loops = {{0, {{{0, 0}}, 0, {x, y, z + 1, b + 1}, {}}, {}}};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    l.runtime_vector_high_water[0] = 3;
    l.runtime_vector_high_water[2] = 3;
    l.runtime_vector_high_water[3] = 0;
    l.runtime_vector_high_water[6] = 0;
    l.runtime_vector_high_water[7] = 1;
    l.runtime_vector_high_water[8] = 0;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void spatial_blank_literals() {
    for (int bits : {32, 64})
        for (int mode = 0; mode < 5; ++mode) {
            const auto input = spatial_exterior(bits, false);
            RegionSelection selection = rectangle_selection({2, 2, 4, 4});
            std::optional<FrozenVectorToolSelection> packet;
            if (mode) {
                const int scale = mode == 1 || mode == 3 ? 1 : 4, size = mode == 3 ? 8 : mode == 4 ? 32 : 16;
                auto mask = std::make_shared<BinaryMask>(size * scale, size * scale);
                const int start = mode >= 3 ? 0 : 2, end = mode >= 3 ? size : 6;
                for (int y = start * scale; y < end * scale; ++y)
                    for (int x = start * scale; x < end * scale; ++x)
                        mask->set(x, y);
                selection.state = SelectionLayerState::Mask;
                selection.bounds = mode >= 3 ? Rect{0, 0, size, size} : Rect{2, 2, 4, 4};
                selection.mask = mask;
                selection.carrier_size = {size * scale, size * scale};
                if (mode != 3)
                    packet = prepare_vector_tool_selection(selection, input.layers[0].common, 144 * scale);
            }
            // Native32/200 sampling gives these complete positive mask carriers one
            // closed MC with four SC/V, unlike the rectangle's four MC. Its only MC0
            // release lowers H to-1; V/SC first release leaves sparse H3. The4x32
            // logical carrier intentionally exceeds the target page and stays unclipped.
            const bool available = mode == 0 || mode >= 3;
            auto expected = available ? blank_rectangle_clear_literal(input) : input;
            if (mode >= 3) {
                auto a = decode_vector_paint_archive(expected.layers[0]);
                a.base.high_water[3] = -1;
                expected.layers[0].runtime_vector_high_water[3] = -1;
                expected.layers[0].specific = encode_vector_paint_archive(a);
            }
            if (packet)
                check(packet->available() == available,
                      "actual native1x/4x availability agrees with independently declared sampler carrier");
            VectorClearMenuOptions o;
            o.application_flags = 0x201;
            auto direct = input;
            const auto r = packet ? apply_vector_clear_menu(direct, o, selection, *packet)
                                  : apply_vector_clear_menu(direct, o, selection);
            if (!r.handled)
                std::cerr << "blank spatial mode" << mode << ": " << r.error << '\n';
            check(
                r.handled && !r.performed && r.storage_changed == available && r.history_required &&
                    r.erased_faces == 0,
                "actual rectangle materialization and native NULL1x/4x conversion keep deletion/storage/history channels distinct");
            check(
                encode_cel(direct) == encode_cel(expected) && same_high(direct, expected),
                "blank spatial Clear complete twelve-pool CEL and sparse release H match independently authored lifecycle");
            pixels(direct, bits);
            Document doc(input);
            doc.set_region_selection(selection);
            const auto result = packet ? execute_vector_clear_menu(doc, o, *packet) : execute_vector_clear_menu(doc, o);
            check(result.history_recorded && encode_cel(doc.data) == encode_cel(expected) &&
                      same_high(doc.data, expected) && doc.region_selection == selection,
                  "actual selected execute publishes context-only history and retains original mask identity/state");
            doc.undo();
            check(typed_equal(doc.data, input), "selected context-only Undo restores native copied source fields");
            doc.redo();
            check(typed_equal(doc.data, expected), "selected context-only Redo restores native copied output fields");
        }
}
void actual_cached_spatial_literal() {
    for (int bits : {32, 64})
        for (bool translated : {false, true}) {
            auto input = spatial_exterior(bits, true);
            RegionSelection selection;
            selection.state = SelectionLayerState::VectorIndicated;
            selection.bounds = {0, 0, 1, 1};
            selection.carrier_size = {16, 16};
            if (translated) {
                input.layers[0].common.x = 7;
                input.layers[0].common.y = -3;
                selection.origin = {9, -4};
                selection.bounds = {-2, 1, 1, 1};
            }
            const auto cached = outlined_cache(bits);
            const auto packet = freeze_cached_vector_tool_selection(cached, selection.origin, selection);
            const std::array<int, 2> delta = translated ? std::array<int, 2>{32, -16} : std::array<int, 2>{};
            const auto expected = outlined_spatial_literal(input, delta);
            VectorClearMenuOptions o;
            o.application_flags = 0x201;
            auto direct = input;
            const auto r = apply_vector_clear_menu(direct, o, selection, packet);
            check(
                r.handled && r.performed && r.erased_faces == 1 && r.history_required && r.storage_changed,
                "actual cached208 converts selection and deletes inherited bounded Face despite misleading logical bounds");
            check(
                encode_cel(direct) == encode_cel(expected) && same_high(direct, expected),
                "state4 complete target CEL/H matches independent one-MC four-SC hole literal with raw32,-16 translation");
            check(
                r.immediate_dirty == VectorBounds{32 + delta[0], 32 + delta[1], 97 + delta[0], 97 + delta[1]} &&
                    r.context_dirty == r.immediate_dirty &&
                    r.document_damage == Rect{2 + delta[0] / 16 + input.layers[0].common.x,
                                              2 + delta[1] / 16 + input.layers[0].common.y, 5, 5},
                "spatial converter and deletion retain distinct raw dirty channels with unioned origin-correct document damage");
            check(encode_vector_paint_archive(decode_vector_paint_archive(cached)) == cached.specific,
                  "immutable source cache graph remains complete and unchanged");
            // Stored exterior Face0 is a material donor, not a bounded display Face.
            // Deleting the inherited bounded Face therefore makes the complete canvas
            // transparent; the independently declared hole/outline remains in CEL.
            pixels(direct, bits);
            Document doc(input);
            doc.set_region_selection(selection);
            VectorClearMenuSession session(doc, o, packet);
            const auto done = session.finish();
            check(done.history_recorded && encode_cel(doc.data) == encode_cel(expected) &&
                      doc.region_selection == selection,
                  "state4 actual Session publishes one snapshot without promoting or replacing selection");
            doc.undo();
            check(typed_equal(doc.data, input), "cached selection Undo restores native copied material/geometry");
            doc.redo();
            check(typed_equal(doc.data, expected),
                  "cached selection Redo restores native copied geometry/material fields");
            const auto path = std::filesystem::temp_directory_path() / ("retas-clear-cached-" + std::to_string(bits) +
                                                                        "-" + std::to_string(translated) + ".cel");
            const auto serialized = encode_cel(doc.data);
            doc.save(path, SavePolicy::LegacyCanonical);
            const auto reopened = decode_cel(read_file(path));
            std::filesystem::remove(path);
            check(encode_cel(reopened) == retas_test::load_expectation::file(serialized) &&
                      typed_equal(reopened, expected),
                  "cached spatial Clear actual save/reopen retains complete target CEL");
        }
}
void selected_null_empty_and_coarse() {
    for (int bits : {32, 64}) {
        VectorClearMenuOptions o;
        o.application_flags = 0x201;
        const auto input = spatial_exterior(bits, true);
        for (int kind = 0; kind < 3; ++kind) {
            Document doc(input);
            RegionSelection s = rectangle_selection(kind == 0 ? Rect{2, 2, 0, 4} : Rect{2, 2, 4, 0});
            if (kind == 2) {
                s.state = SelectionLayerState::Mask;
                s.bounds = {2, 2, 4, 4};
                s.carrier_size = {16, 16};
                s.mask = std::make_shared<BinaryMask>(16, 16);
            }
            doc.set_region_selection(s);
            const auto r = execute_vector_clear_menu(doc, o);
            check(
                r.handled && !r.performed && !r.storage_changed && r.history_required && r.history_recorded &&
                    encode_cel(doc.data) == encode_cel(input) && same_high(doc.data, input),
                "interior zero-area/empty actual mask passes strict coarse gate then native NULL conversion owns identical history");
            doc.undo();
            check(doc.can_redo() && !doc.can_undo() && typed_equal(doc.data, input),
                  "NULL selection history has real exact Undo despite no damage");
            doc.redo();
            check(typed_equal(doc.data, input), "NULL selection Redo replays full identical payload");
        }
        auto cache = spatial_exterior(bits, false).layers[0];
        cache.family = 0x20800000;
        cache.common.depth = 1;
        RegionSelection indicated;
        indicated.state = SelectionLayerState::VectorIndicated;
        indicated.bounds = {0, 0, 1, 1};
        const auto packet = freeze_cached_vector_tool_selection(cache, {}, indicated);
        check(packet.available(), "real empty cached208 remains nonNULL available");
        auto expected = input;
        expected.layers[0].runtime_vector_high_water[7] = 0;
        Document doc(input);
        doc.set_region_selection(indicated);
        const auto empty = execute_vector_clear_menu(doc, o, packet);
        check(empty.handled && !empty.performed && empty.storage_changed && empty.history_recorded &&
                  encode_cel(doc.data) == encode_cel(expected) && same_high(doc.data, expected),
              "actual nonNULL empty cache still copies/merges exterior and publishes H-only unconditional history");
        doc.undo();
        check(typed_equal(doc.data, input), "empty cache Undo restores native copied source fields");
        doc.redo();
        check(typed_equal(doc.data, expected), "empty cache Redo retains native copied output fields");
        for (Rect box : {Rect{16, 0, 1, 1}, Rect{-1, 0, 1, 1}, Rect{0, 16, 1, 1}, Rect{0, -1, 1, 1}}) {
            Document miss(input);
            RegionSelection s;
            s.state = SelectionLayerState::VectorIndicated;
            s.bounds = box;
            miss.set_region_selection(s);
            miss.transact(
                "old coarse Redo", [](DocumentData& d) { d.trailing.push_back(0xec); },
                HistorySelection::PreserveCurrent);
            const auto redo = miss.data;
            miss.undo();
            const auto before = encode_cel(miss.data);
            const auto gen = miss.state_generation();
            const auto r = execute_vector_clear_menu(miss, o);
            check(r.handled && !r.history_required && !r.history_recorded && !r.storage_changed &&
                      encode_cel(miss.data) == before && miss.state_generation() > gen && !miss.can_undo() &&
                      miss.can_redo(),
                  "coarse-touch misses skip transfer/cache/history, run the indication tail and retain old Redo");
            miss.redo();
            check(encode_cel(miss.data) == encode_cel(redo) && same_high(miss.data, redo),
                  "coarse-miss old Redo remains executable and complete");
        }
    }
}
void selected_packet_ownership() {
    for (int bits : {32, 64}) {
        VectorClearMenuOptions o;
        o.application_flags = 0x201;
        const auto input = spatial_exterior(bits, false);
        auto mutable_mask = std::make_shared<BinaryMask>(16, 16);
        RegionSelection s;
        s.state = SelectionLayerState::Mask;
        s.bounds = {0, 0, 8, 8};
        s.mask = mutable_mask;
        s.carrier_size = {16, 16};
        const auto packet = prepare_vector_tool_selection(s, input.layers[0].common, 144);
        Document doc(input);
        doc.set_region_selection(s);
        VectorClearMenuSession session(doc, o, packet);
        mutable_mask->materialize_block(0, 0);
        const auto r = session.finish();
        check(!r.handled && r.stale && !r.history_recorded && !doc.can_undo() &&
                  encode_cel(doc.data) == encode_cel(input),
              "allocated-zero block mutation with unchanged mask identity/bits invalidates frozen Session");
        const auto direct = apply_vector_clear_menu(doc.data, o, s, packet);
        check(!direct.handled && !direct.history_required && encode_cel(doc.data) == encode_cel(input),
              "explicit packet compares original live mask contents before source snapshot");
        RegionSelection state4;
        state4.state = SelectionLayerState::VectorIndicated;
        state4.bounds = {0, 0, 1, 1};
        const auto cached = outlined_cache(bits);
        const auto shifted = freeze_cached_vector_tool_selection(cached, {1, 0}, state4);
        doc = Document(input);
        doc.set_region_selection(state4);
        forbidden = doc.data.layers[0].specific.size();
        observed = false;
        const auto mismatch = execute_vector_clear_menu(doc, o, shifted);
        forbidden = 0;
        check(!mismatch.handled && !observed && !mismatch.history_required && !doc.can_undo() &&
                  encode_cel(doc.data) == encode_cel(input),
              "cached native origin must equal ORIGINAL selection origin before any owning source clone");
        auto identical_mask = std::make_shared<BinaryMask>(16, 16);
        s.mask = identical_mask;
        doc = Document(input);
        doc.set_region_selection(s);
        check(!execute_vector_clear_menu(doc, o, packet).handled && !doc.can_undo(),
              "equal mask dimensions/content with a different identity cannot reuse explicit packet");
        std::stop_source stopped;
        stopped.request_stop();
        doc = Document(input);
        doc.set_region_selection(state4);
        const auto cancelled = execute_vector_clear_menu(doc, o, shifted, stopped.get_token());
        check(cancelled.cancelled && !cancelled.history_recorded && encode_cel(doc.data) == encode_cel(input) &&
                  !doc.can_undo(),
              "stop-taking explicit constructor rejects before selection/source preparation");
    }
}
void selected_joint_budgets() {
    for (int bits : {32, 64})
        for (bool explicit_packet : {false, true}) {
            auto input = spatial_exterior(bits, false);
            input.trailing.resize(1024 * 1024, 0xcd);
            if (!explicit_packet)
                input.layers[0].common.suffix.resize(6u * 1024 * 1024, 0xdb);
            Document doc(input);
            RegionSelection selection = rectangle_selection({2, 2, 4, 4});
            std::optional<FrozenVectorToolSelection> packet;
            if (explicit_packet) {
                selection.state = SelectionLayerState::VectorIndicated;
                selection.bounds = {0, 0, 1, 1};
                auto cached = outlined_cache(bits);
                auto a = decode_vector_paint_archive(cached);
                a.outer_suffix.resize(1024 * 1024, 0xed);
                cached.specific = encode_vector_paint_archive(a);
                packet = freeze_cached_vector_tool_selection(cached, {}, selection);
            }
            doc.set_region_selection(selection);
            doc.transact(
                "old combined budget Redo", [](DocumentData& d) { d.layers[0].common.color = 0xabcdef; },
                HistorySelection::PreserveCurrent);
            const auto redo = doc.data;
            const auto redo_wire = encode_cel(redo);
            doc.undo();
            const auto before = encode_cel(doc.data);
            const auto generation = doc.state_generation(), selection_generation = doc.region_selection_generation();
            VectorClearMenuOptions o;
            o.application_flags = 0x201;
            forbidden = doc.data.layers[0].specific.size();
            observed = false;
            const auto r = packet ? execute_vector_clear_menu(doc, o, *packet) : execute_vector_clear_menu(doc, o);
            forbidden = 0;
            check(!r.handled && !r.history_required && !r.history_recorded && observed &&
                      encode_cel(doc.data) == before && same_high(doc.data, input),
                  "a failed source clone preserves both explicit and automatic selection inputs");
            check(doc.state_generation() == generation && doc.region_selection_generation() == selection_generation &&
                      doc.region_selection == selection && !doc.can_undo() && doc.can_redo(),
                  "allocation failure preserves current selection/generations and old Redo");
            doc.redo();
            check(encode_cel(doc.data) == redo_wire && same_high(doc.data, redo) && doc.can_undo() && !doc.can_redo(),
                  "combined selection failure leaves the old Redo executable");
        }
}
void selected_empty_collectors() {
    for (int bits : {32, 64})
        for (bool no_selected_plane : {false, true}) {
            auto input = spatial_exterior(bits, true);
            auto cache = outlined_cache(bits);
            if (no_selected_plane)
                input.layers[0].planes[0].common.flags[2] = 0;
            else {
                auto a = decode_vector_paint_archive(cache);
                a.faces.clear();
                a.regions[0].value.faces.clear();
                a.face_high_water[2] = -1;
                Writer p;
                for (int i = 0; i < 3; ++i)
                    p.i32(0);
                p.u8(0xbe);
                cache.planes[0].specific = p.data;
                cache.specific = encode_vector_paint_archive(a);
            }
            auto expected = outlined_spatial_literal(input, {});
            auto& l = expected.layers[0];
            auto a = decode_vector_paint_archive(l);
            a.faces.push_back({1, {1, 1, 0xffff00000000ffffull, -1}, {}});
            a.regions[1].value.faces = {1};
            a.face_high_water[2] = 1;
            l.runtime_vector_high_water[8] = 1;
            Writer p;
            vector_refs(p, {0, 1});
            vector_refs(p, {});
            vector_refs(p, {});
            p.u8(0xbe);
            l.planes[0].specific = p.data;
            l.specific = encode_vector_paint_archive(a);
            RegionSelection selection;
            selection.state = SelectionLayerState::VectorIndicated;
            selection.bounds = {0, 0, 1, 1};
            const auto packet = freeze_cached_vector_tool_selection(cache, {}, selection);
            VectorClearMenuOptions o;
            o.application_flags = 0x201;
            Document doc(input);
            doc.set_region_selection(selection);
            const auto r = execute_vector_clear_menu(doc, o, packet);
            check(
                r.handled && !r.performed && !r.erased_faces && r.storage_changed && r.history_recorded &&
                    encode_cel(doc.data) == encode_cel(expected) && same_high(doc.data, expected),
                "no selected Paint plane or available empty Face collector still runs single converter and unconditional history");
            const auto image = doc.data.composite(bits);
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                    check(
                        image.pixel(x, y) == (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(255, 0, 0) : Pixel{}),
                        "complete inherited bounded Face RGBA comes from converter even when deletion collector/plane set is empty");
            doc.undo();
            check(typed_equal(doc.data, input), "empty collector Undo restores complete source wire/H");
            doc.redo();
            check(typed_equal(doc.data, expected),
                  "empty collector Redo restores complete independent donor Face and geometry");
        }
}
void producer_capture_atomicity() {
    for (int bits : {32, 64})
        for (int kind = 0; kind < 4; ++kind)
            for (bool wrapper : {false, true}) {
                auto input = spatial_exterior(bits, false);
                input.layers[0].common.suffix.resize(64 * 1024, 0x9d);
                input.layers.push_back(make_document(16, 16, bits, 144).layers[0]);
                Document doc(input);
                const auto selection = rectangle_selection({2, 2, 4, 4});
                doc.set_region_selection(selection);
                doc.transact(
                    "old producer Redo", [](DocumentData& d) { d.trailing.push_back(0xea); },
                    HistorySelection::PreserveCurrent);
                auto redo = doc.data;
                doc.undo();
                auto expected = doc.data;
                if (kind == 0) {
                    expected.current_layer = 1;
                    redo.current_layer = 1;
                }
                if (kind == 1) {
                    expected.layers[0].specific.back() ^= 1;
                    expected.layers[0].runtime_vector_high_water[8] = 44;
                }
                const auto expected_wire = encode_cel(expected), redo_wire = encode_cel(redo);
                const auto generation = doc.state_generation(),
                           selection_generation = doc.region_selection_generation();
                std::stop_source stop;
                watched = 64 * 1024;
                copies = 0;
                if (kind < 2) {
                    owner_hook_document = &doc;
                    owner_hook_at = 2;
                    owner_hook_mode = kind;
                    owner_hook_triggered = false;
                }
                if (kind == 2) {
                    allocation_stop = &stop;
                    stop_on_copy = 2;
                }
                if (kind == 3)
                    fail_on_copy = 2;
                VectorClearMenuOptions o;
                o.application_flags = 0x201;
                const auto r = wrapper ? execute_vector_clear_menu(doc, o, stop.get_token())
                                       : apply_vector_clear_menu(doc.data, o, selection, stop.get_token());
                watched = stop_on_copy = fail_on_copy = owner_hook_at = 0;
                allocation_stop = nullptr;
                owner_hook_document = nullptr;
                owner_hook_mode = 0;
                check(
                    copies >= 2 &&
                        (kind < 2    ? r.stale
                         : kind == 2 ? r.cancelled
                                     : !r.handled) &&
                        !r.history_required && !r.history_recorded && !r.storage_changed,
                    "actual automatic producer copy detects changed owner/same-index bytes-H or stop/allocation failure after bounded source capture");
                check(encode_cel(doc.data) == expected_wire && same_high(doc.data, expected) &&
                          doc.data.current_layer == expected.current_layer && doc.state_generation() == generation &&
                          doc.region_selection_generation() == selection_generation &&
                          doc.region_selection == selection && !doc.can_undo() && doc.can_redo(),
                      "producer-time failure retains full actual live CEL/H/current/epochs/selection and old Redo");
                doc.redo();
                check(encode_cel(doc.data) == redo_wire && same_high(doc.data, redo) &&
                          doc.data.current_layer == redo.current_layer && doc.can_undo() && !doc.can_redo(),
                      "producer-time rejected capture leaves actual old Redo payload executable");
            }
}
void whole_current_atomicity() {
    for (int bits : {32, 64})
        for (int kind : {2, 3})
            for (int phase = 0; phase < 3; ++phase)
                for (bool cancel : {false, true}) {
                    if (kind == 3 && phase == 0)
                        continue;
                    auto input = spatial_exterior(bits, false);
                    auto unrelated = make_document(16, 16, bits, 144).layers[0];
                    unrelated.common.name = {0x61};
                    unrelated.planes[0].raster->tiles[{0, 0}] =
                        std::make_shared<Bytes>(unrelated.planes[0].raster->tile_bytes(), 0x62);
                    input.layers.push_back(std::move(unrelated));
                    input.preview.resize(2 * 1024 * 1024, 0x63);
                    Document doc(input);
                    const auto selection = rectangle_selection({2, 2, 4, 4});
                    doc.set_region_selection(selection);
                    doc.transact(
                        "old complete-current Redo", [](DocumentData& d) { d.trailing.push_back(0xee); },
                        HistorySelection::PreserveCurrent);
                    auto redo = modal_detail::frozen(doc.data, {});
                    doc.undo();
                    auto original = std::make_shared<Bytes>(Bytes{0x71, 0x72});
                    auto nested = std::make_shared<DocumentData>(make_document(2, 2, bits, 144));
                    nested->layers[0].common.name = {0x73};
                    auto raster = std::make_shared<Bytes>(*doc.data.layers[1].planes[0].raster->tiles.begin()->second);
                    doc.data.original = original;
                    doc.data.original_content = nested;
                    doc.data.layers[1].planes[0].raster->tiles.begin()->second = raster;
                    auto expected = modal_detail::frozen(doc.data, {});
                    if (kind == 2) {
                        expected.layers[1].common.name[0] = 0xa1;
                        expected.layers[1].runtime_vector_high_water[0] = 777;
                        expected.preview[0] = 0xa2;
                        redo.layers[1].common.name[0] = 0xa1;
                    } else {
                        (*expected.layers[1].planes[0].raster->tiles.begin()->second)[0] = 0xa3;
                        auto eo = std::make_shared<Bytes>(*expected.original);
                        (*eo)[0] = 0xa4;
                        expected.original = eo;
                        auto en = std::make_shared<DocumentData>(*expected.original_content);
                        en->layers[0].common.name[0] = 0xa5;
                        expected.original_content = en;
                    }
                    redo.original = expected.original;
                    redo.original_content = expected.original_content;
                    const auto wanted = encode_cel(expected), wanted_redo = encode_cel(redo);
                    const auto generation = doc.state_generation(),
                               selection_generation = doc.region_selection_generation();
                    VectorClearMenuOptions o;
                    o.application_flags = 0x201;
                    std::stop_source stop;
                    const auto arm = [&](std::size_t at) {
                        watched = 2 * 1024 * 1024;
                        copies = 0;
                        owner_hook_document = &doc;
                        owner_hook_mode = kind;
                        owner_hook_at = at;
                        owner_hook_triggered = false;
                        original_hook_bytes = original.get();
                        original_hook_content = nested.get();
                        raster_hook_bytes = raster.get();
                        if (cancel) {
                            allocation_stop = &stop;
                            stop_on_copy = at;
                        }
                    };
                    VectorClearMenuResult result;
                    if (phase == 0) {
                        arm(1);
                        result = execute_vector_clear_menu(doc, o, stop.get_token());
                    } else {
                        VectorClearMenuSession session(doc, o);
                        arm(std::size_t(phase));
                        result = session.finish(stop.get_token());
                    }
                    watched = owner_hook_at = stop_on_copy = 0;
                    owner_hook_document = nullptr;
                    owner_hook_mode = 0;
                    allocation_stop = nullptr;
                    original_hook_bytes = raster_hook_bytes = nullptr;
                    original_hook_content = nullptr;
                    check(owner_hook_triggered && !result.history_required && !result.history_recorded &&
                              !result.storage_changed && (cancel ? result.cancelled : result.stale && !result.handled),
                          "whole-current source/candidate/rollback changes reject even when stop is already requested");
                    check(
                        encode_cel(doc.data) == wanted && modal_detail::data_same(doc.data, expected) &&
                            same_high(doc.data, expected) && doc.data.current_layer == 0,
                        "complete actual live CEL/H/preview/unrelated metadata and mutable original/nested/raster bytes survive rejected Clear");
                    check(doc.state_generation() == generation &&
                              doc.region_selection_generation() == selection_generation &&
                              doc.region_selection == selection && !doc.can_undo() && doc.can_redo(),
                          "complete-current rejection retains epochs/selection and old Redo without new Undo");
                    doc.redo();
                    check(
                        encode_cel(doc.data) == wanted_redo && modal_detail::data_same(doc.data, redo) &&
                            doc.can_undo() && !doc.can_redo(),
                        "actual old Redo payload replays with preserved live properties/originals and original unrelated pixel content");
                }
}
void packet_capture_boundaries() {
    for (int bits : {32, 64})
        for (bool direct : {false, true})
            for (bool bit : {false, true})
                for (bool cancel : {false, true})
                    for (int phase = 0; phase < (direct ? 2 : 3); ++phase) {
                        auto input = spatial_exterior(bits, false);
                        auto mask = std::make_shared<BinaryMask>(16, 16);
                        RegionSelection selection;
                        selection.state = SelectionLayerState::Mask;
                        selection.bounds = {0, 0, 8, 8};
                        selection.carrier_size = {16, 16};
                        selection.mask = mask;
                        const auto packet = prepare_vector_tool_selection(selection, input.layers[0].common, 144);
                        input.layers[0].common.suffix.resize(3 * 1024 * 1024, 0x5a);
                        Document doc(input);
                        doc.set_region_selection(selection);
                        doc.transact(
                            "old packet-capture Redo", [](DocumentData& d) { d.trailing.push_back(0xef); },
                            HistorySelection::PreserveCurrent);
                        const auto redo = modal_detail::frozen(doc.data, {});
                        const auto wanted_redo = encode_cel(redo);
                        doc.undo();
                        const auto before = modal_detail::frozen(doc.data, {});
                        const auto wanted = encode_cel(before);
                        const auto generation = doc.state_generation(),
                                   selection_generation = doc.region_selection_generation();
                        VectorClearMenuOptions o;
                        o.application_flags = 0x201;
                        std::stop_source stop;
                        watched = 3 * 1024 * 1024;
                        copies = 0;
                        owner_hook_document = &doc;
                        owner_hook_mode = 4;
                        owner_hook_at = phase == 0 ? 1u : phase == 1 ? 2u : 4u;
                        owner_hook_triggered = false;
                        packet_hook_mask = mask.get();
                        packet_hook_bit = bit;
                        if (cancel) {
                            allocation_stop = &stop;
                            stop_on_copy = owner_hook_at;
                        }
                        const auto result = direct ? apply_vector_clear_menu(doc.data, o, doc.region_selection, packet,
                                                                             stop.get_token())
                                                   : execute_vector_clear_menu(doc, o, packet, stop.get_token());
                        watched = owner_hook_at = stop_on_copy = 0;
                        owner_hook_document = nullptr;
                        owner_hook_mode = 0;
                        allocation_stop = nullptr;
                        packet_hook_mask = nullptr;
                        check(
                            owner_hook_triggered && !result.history_required && !result.history_recorded &&
                                !result.storage_changed &&
                                (cancel ? result.cancelled : result.stale && !result.handled),
                            "explicit immutable packet rechecks bit/allocated-zero changes at source/candidate/rollback boundaries including cancellation");
                        check(
                            mask->block_present(0, 0) && mask->test(3, 3) == bit &&
                                !packet.source_snapshot().mask->block_present(0, 0) &&
                                !packet.source_snapshot().mask->test(3, 3),
                            "old packet snapshot stays immutable while actual original mask retains external alias update");
                        check(encode_cel(doc.data) == wanted && modal_detail::data_same(doc.data, before) &&
                                  same_high(doc.data, before) && doc.state_generation() == generation &&
                                  doc.region_selection_generation() == selection_generation &&
                                  doc.region_selection == selection && !doc.can_undo() && doc.can_redo(),
                              "packet boundary rejection keeps whole CEL/H/nonwire/current/epochs and old Redo");
                        doc.redo();
                        check(
                            encode_cel(doc.data) == wanted_redo && modal_detail::data_same(doc.data, redo) &&
                                doc.region_selection == selection && doc.can_undo() && !doc.can_redo(),
                            "packet boundary rejection leaves actual old Redo replay complete while preserving live mask identity");
                    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (forbidden && n == forbidden) {
        observed = true;
        throw std::bad_alloc();
    }
    if (watched && n == watched) {
        ++copies;
        if (owner_hook_document && copies == owner_hook_at) {
            owner_hook_triggered = true;
            owner_hook_before = owner_hook_document->data.current_layer;
            owner_hook_generation_before = owner_hook_document->state_generation();
            if (owner_hook_mode == 1) {
                owner_hook_document->data.layers[0].specific.back() ^= 1;
                owner_hook_document->data.layers[0].runtime_vector_high_water[8] = 44;
            } else if (owner_hook_mode == 2) {
                auto& d = owner_hook_document->data;
                d.layers[1].common.name[0] = 0xa1;
                d.layers[1].runtime_vector_high_water[0] = 777;
                d.preview[0] = 0xa2;
            } else if (owner_hook_mode == 3) {
                (*raster_hook_bytes)[0] = 0xa3;
                (*original_hook_bytes)[0] = 0xa4;
                original_hook_content->layers[0].common.name[0] = 0xa5;
            } else if (owner_hook_mode == 4) {
                if (packet_hook_bit)
                    packet_hook_mask->set(3, 3);
                else
                    packet_hook_mask->materialize_block(0, 0);
            } else
                owner_hook_document->data.current_layer = 1;
            owner_hook_after = owner_hook_document->data.current_layer;
            owner_hook_generation_after = owner_hook_document->state_generation();
        }
        if (allocation_stop && copies == stop_on_copy)
            allocation_stop->request_stop();
        if (copies == fail_on_copy)
            throw std::bad_alloc();
    }
    if (auto p = std::malloc(n ? n : 1))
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
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        complete_literals();
        scope_and_noops();
        selective_hidden();
        grouped_budget();
        solid_alpha_matrix();
        materializer_only();
        metadata_limits();
        rejection_and_stale();
        terminal_sessions();
        borrowed_graph_limits();
        late_owner_publication();
        atomic_publication();
        full_plane_literals();
        full_plane_marker_and_scope();
        spatial_blank_literals();
        actual_cached_spatial_literal();
        selected_null_empty_and_coarse();
        selected_packet_ownership();
        selected_joint_budgets();
        selected_empty_collectors();
        producer_capture_atomicity();
        whole_current_atomicity();
        packet_capture_boundaries();
        std::cout << "PASS " << checks << " vector Clear menu contracts\n";
        return 0;
    } catch (const std::exception& e) {
        forbidden = watched = fail_on_copy = owner_hook_at = 0;
        allocation_stop = nullptr;
        owner_hook_document = nullptr;
        std::cerr << "FAIL after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
