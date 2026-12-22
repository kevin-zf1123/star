#include "retas/vector_indication.hpp"
#include "retas/fill.hpp"
#include "retas/vector_extension_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <new>

namespace {
using namespace retas;
int checks{};
long fail_after = -1, inject_after = -1;
bool injected{};
Document* receiver{};
const RegionSelection* late_selection{};
std::stop_source* late_stop{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char* message) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
void operable(DocumentData& d) {
    for (auto& l : d.layers) {
        l.common.runtime_operable = true;
        for (auto& p : l.planes)
            p.common.runtime_operable = true;
    }
}
DocumentData line(std::uint32_t root = 0x22100000, std::uint32_t plane = 0x21120001) {
    auto d = decode_cel(retas_test::vector_line_fixture(32, root, plane));
    operable(d);
    return d;
}
void refs(Plane& p, std::initializer_list<int> ids) {
    Writer w;
    retas_test::vector_refs(w, ids);
    p.specific = std::move(w.data);
}
void set_flag(Layer& l, std::uint32_t value) {
    auto a = decode_vector_line_archive(l);
    a.models[0].value.flags = value;
    l.specific = encode_vector_line_archive(a);
}
std::uint32_t flag(const Layer& l, int index = 0) {
    return decode_vector_line_archive(l).models.at(index).value.flags;
}
auto refresh(const DocumentData& d, const RegionSelection& s, std::uint32_t flags, bool active = false,
             double dpi = 144) {
    return prepare_vector_indication_refresh(d, active, s, flags, dpi);
}
DocumentData ruler() {
    auto d = decode_cel(retas_test::vector_extension_fixture());
    operable(d);
    return d;
}
DocumentData shape() {
    auto d = retas_test::vector_shape_selection_fixture();
    operable(d);
    d.layers[0].planes[0].common.flags[3] = 0;
    return d;
}
DocumentData two_models() {
    auto d = line();
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    a.vertices = {{0, {16, 16, {0}}, {}}, {1, {80, 16, {0, 1}}, {}}, {2, {160, 16, {1}}, {}}};
    a.subcurves = {{0, {0, 1, 48, 16, 0, {}}, {}}, {1, {1, 2, 120, 16, 1, {}}, {}}};
    a.models[0].value.flags = 3;
    a.models[0].value.scalars = {16, 16, 81, 17, 16, 16, 81, 17};
    auto other = a.models[0];
    other.index = 1;
    other.value.subcurves = {1};
    other.value.scalars = {80, 16, 161, 17, 80, 16, 161, 17};
    a.models.push_back(other);
    a.lines[0].value.members = {{0, 1}, {1, 1}};
    a.lines[0].value.archived_bounds = {16, 16, 161, 17};
    a.high_water[0] = 2;
    a.high_water[2] = a.high_water[3] = 1;
    l.specific = encode_vector_line_archive(a);
    return d;
}

void clear_contract() {
    auto d = retas_test::vector_joined_width_fixture();
    auto& owner = d.layers[0];
    refs(owner.planes[0], {0});
    auto a = decode_vector_line_archive(owner);
    a.models[0].value.flags = 0x10002;
    a.models[1].value.flags = 0x10004;
    owner.specific = encode_vector_line_archive(a);
    owner.common.flags = {9, 0, 0, 1, 7};
    owner.planes[0].common.flags = {9, 0, 0, 1, 8};
    auto b = owner, c = owner;
    b.common.flags[3] = 0;
    c.planes[0].common.flags[3] = 0;
    d.layers.push_back(b);
    d.layers.push_back(c);
    auto raster = make_document(32, 24, 32).layers[0];
    raster.common.flags[3] = raster.planes[0].common.flags[3] = 1;
    d.layers.push_back(raster);
    const auto bytes = encode_cel(d);
    auto unchanged = prepare_vector_indication_clear(d, false);
    check(!unchanged.active && !unchanged.redraw && encode_cel(unchanged.data) == bytes,
          "Doc284=0 preserves stale markers and wire bytes");
    auto expected = d;
    a.models[0].value.flags = 2;
    expected.layers[0].specific = encode_vector_line_archive(a);
    expected.layers[0].common.flags[3] = expected.layers[0].planes[0].common.flags[3] = 0;
    expected.layers[2].common.flags[3] = 0;
    const auto cleared = prepare_vector_indication_clear(d, true);
    check(!cleared.active && cleared.redraw && encode_cel(cleared.data) == encode_cel(expected),
          "clear visits only marked ordinary owners/planes and LC members; hidden/busy do not gate");
    check(encode_cel(d) == bytes, "clear preparation preserves source content");
    auto f = decode_cel(retas_test::vector_paint_fixture());
    auto pa = decode_vector_paint_archive(f.layers[0]);
    pa.faces[0].value.flags = 0x10001;
    pa.base.models[0].value.flags = 0x10003;
    f.layers[0].specific = encode_vector_paint_archive(pa);
    f.layers[0].common.flags[3] = f.layers[0].planes[0].common.flags[3] = 1;
    const auto fc = prepare_vector_indication_clear(f, true);
    const auto p = decode_vector_paint_archive(fc.data.layers[0]);
    check(p.faces[0].value.flags == 1 && p.base.models[0].value.flags == 0x10003 &&
              !fc.data.layers[0].planes[0].common.flags[3],
          "Face clear removes listed Face marks and child summary, retaining MC marks");
}

void line_contract() {
    for (auto root : {0x22100000u, 0x24400000u, 0x20000200u})
        for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            auto d = line(root, alias);
            const auto bytes = encode_cel(d);
            const auto hit = refresh(d, rectangle_selection({7, 7, 18, 3}), 0x120);
            check(hit.active && hit.redraw && flag(hit.data.layers[0]) == 0x10003 &&
                      hit.data.layers[0].common.flags[3] == 1 && hit.data.layers[0].planes[0].common.flags[3] == 1,
                  "ordinary aliases mark whole LC and summaries from rectangle");
            check(encode_cel(d) == bytes, "refresh leaves source archive immutable");
        }
    {
        auto d = line();
        set_flag(d.layers[0], 0x10002);
        d.layers[0].planes[0].common.flags[3] = 3;
        const auto miss = refresh(d, rectangle_selection({0, 0, 1, 1}), 0x120);
        check(!miss.active && !miss.redraw && encode_cel(miss.data) == encode_cel(d),
              "Doc284=0 miss preserves primitive and plane marker without folding owner");
        const auto cleared = refresh(d, {}, 0x120, true);
        check(!cleared.active && cleared.redraw && cleared.data.layers[0].planes[0].common.flags[3] == 3,
              "state0 first clears only gated owners");
        d.layers[0].common.flags[3] = 1;
        const auto bitmap = refresh(d, full_selection(32, 24), 0x121, true);
        check(!bitmap.active && bitmap.redraw && flag(bitmap.data.layers[0]) == 2 &&
                  !bitmap.data.layers[0].planes[0].common.flags[3],
              "bit0 disables refresh after clearing old gated indications");
    }
    const auto partial = rectangle_selection({0, 0, 6, 3});
    const auto d = two_models();
    for (auto f : {0x120u, 0x110u, 0x130u}) {
        const auto any = refresh(d, partial, f);
        check(any.active && flag(any.data.layers[0], 0) == 0x10003 && flag(any.data.layers[0], 1) == 0x10003,
              "any queries both MC spans in raw scope");
    }
    const auto whole = refresh(d, partial, 0x124);
    check(!whole.active && flag(whole.data.layers[0], 0) == 3 && flag(whole.data.layers[0], 1) == 3,
          "all whole LC rejects partial coverage");
    for (auto f : {0x114u, 0x134u}) {
        const auto each = refresh(d, partial, f);
        check(each.active && flag(each.data.layers[0], 0) == 0x10003 && flag(each.data.layers[0], 1) == 3,
              "bit10 takes priority and all tests individual MCs");
    }
    check(!refresh(d, full_selection(32, 24), 0x110).active && refresh(d, full_selection(32, 24), 0x120).active,
          "FullPlane bypasses whole LC while per-MC retains LC bbox gate against zero bounds");
    auto zero = d;
    auto a = decode_vector_line_archive(zero.layers[0]);
    a.lines[0].value.archived_bounds = {-1, -1, 1, 1};
    zero.layers[0].specific = encode_vector_line_archive(a);
    check(refresh(zero, full_selection(32, 24), 0x110).active, "FullPlane per-MC bbox must strictly straddle origin");
}

void admission() {
    for (int ob : {0, 1, 2})
        for (int cb : {0, 1, 2}) {
            auto d = line();
            d.layers[0].common.flags[0] = ob;
            d.layers[0].planes[0].common.flags[0] = cb;
            check(refresh(d, full_selection(32, 24), 0x120).active == (ob == 0),
                  "owner busy gates while child busy never gates");
        }
    {
        auto d = line();
        d.layers[0].planes[0].common.flags[2] = 0;
        check(!refresh(d, full_selection(32, 24), 0x120).active, "one candidate owner requires selected child");
        auto other = make_document(32, 24, 32).layers[0];
        other.common.runtime_operable = false;
        other.common.flags = {0, 1, 1, 0, 0};
        d.layers.push_back(other);
        check(refresh(d, full_selection(32, 24), 0x120).active,
              "candidate count includes inoperable raster owner before filtering");
        d.layers[1].common.flags[0] = 1;
        check(!refresh(d, full_selection(32, 24), 0x120).active, "busy secondary owner does not count");
        d.layers[0].planes[0].common.flags[2] = 1;
        d.layers[0].common.runtime_operable = false;
        check(!refresh(d, full_selection(32, 24), 0x120).active, "operability is independent of common flags");
    }
    {
        auto d = line();
        auto& p = d.layers[0].planes[0];
        p.common.flags[1] = 0;
        check(!refresh(d, full_selection(32, 24), 0x120).active, "hidden child is skipped");
        p.common.flags[1] = 1;
        d.layers[0].common.flags[1] = 0;
        check(!refresh(d, full_selection(32, 24), 0x120).active, "hidden owner is skipped");
    }
    {
        auto d = line();
        d.layers[0].common.x = 5;
        d.layers[0].common.y = -2;
        check(refresh(d, rectangle_selection({7, 7, 18, 3}, {5, -2}), 0x120).active &&
                  !refresh(d, rectangle_selection({7, 7, 18, 3}, {-30, 0}), 0x120).active,
              "rectangle scope maps selection origin minus owner origin in raw16");
    }
}

void face_contract() {
    for (auto root : {0x21200000u, 0x20800000u}) {
        auto d = retas_test::vector_paint_line_fixture(32, root);
        operable(d);
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        a.faces[0].value.flags = 1;
        a.base.models[0].value.line = 1;
        a.base.lines.push_back({1, {{{0, 1}}, 0x41800000, 0, {128, 128, 385, 385}}, {}});
        a.base.high_water[5] = 1;
        l.specific = encode_vector_paint_archive(a);
        refs(l.planes[1], {0, 1});
        for (bool selected : {false, true}) {
            l.planes[1].common.flags[2] = selected;
            l.planes[1].common.flags[1] = 0;
            const auto r = refresh(d, full_selection(32, 24), 0x140);
            const auto pa = decode_vector_paint_archive(r.data.layers[0]);
            check(r.active && r.data.layers[0].common.flags[3] == 1 && r.data.layers[0].planes[0].common.flags[3] == 1,
                  "Face boundary hit sets global/owner/Face-plane summary");
            check(pa.faces[0].value.flags == 1 && pa.base.models[0].value.flags == (selected ? 0x10003u : 3u) &&
                      r.data.layers[0].planes[1].common.flags[3] == int(selected),
                  "boundary marks require owning Line plane selected and ignore visibility");
        }
        const auto face = refresh(d, full_selection(32, 24), 0x200);
        const auto pa = decode_vector_paint_archive(face.data.layers[0]);
        check(pa.faces[0].value.flags == 0x10001 && pa.base.models[0].value.flags == 3,
              "Face-only flags leave MC marks unchanged");
    }
    auto d = decode_cel(retas_test::vector_paint_fixture());
    operable(d);
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.base.models[0].value.flags = 0x10003;
    d.layers[0].specific = encode_vector_paint_archive(a);
    const auto r = refresh(d, full_selection(32, 24), 0x140);
    check(r.active && decode_vector_paint_archive(r.data.layers[0]).base.models[0].value.flags == 0x10003,
          "unowned boundary MC preserves existing bit");
}

void extension_contract() {
    {
        auto d = ruler();
        auto& l = d.layers[0];
        auto a = decode_vector_ruler_archive(l);
        a.base.models[0].value.flags = 0x10003;
        a.rulers[0].value.flags = 0x10005;
        a.rulers[1].value.flags = 0x10007;
        l.specific = encode_vector_ruler_archive(a);
        l.common.flags[3] = l.planes[0].common.flags[3] = 1;
        auto sibling = l.planes[0];
        sibling.common.flags[3] = 0;
        Writer outer, top, lines, bundle;
        retas_test::vector_refs(top, {});
        retas_test::vector_refs(top, {});
        bundle.section(top.data);
        retas_test::vector_refs(lines, {});
        bundle.section(lines.data);
        outer.section(bundle.data);
        retas_test::vector_refs(outer, {2});
        sibling.specific = outer.data;
        l.planes.push_back(sibling);
        const auto r = prepare_vector_indication_clear(d, true);
        const auto out = decode_vector_ruler_archive(r.data.layers[0]);
        check(!r.active && !r.data.layers[0].common.flags[3] && r.data.layers[0].planes[0].common.flags[3] == 1 &&
                  r.data.layers[0].planes[1].common.flags[3] == 0,
              "Ruler clear resets owner but preserves child summaries");
        check(out.rulers[0].value.flags == 5 && out.rulers[1].value.flags == 0x10007 &&
                  out.base.models[0].value.flags == 0x10003,
              "Ruler clear visits only marked child extension refs, leaving MC pool alone");
    }
    {
        auto d = shape();
        auto a = decode_vector_shape_archive(d.layers[0]);
        a.shapes[0].value.flags = 0x10005;
        a.paint.faces[0].value.flags = 0x10001;
        a.paint.base.models[0].value.flags = 0x10003;
        d.layers[0].specific = encode_vector_shape_archive(a);
        d.layers[0].common.flags[3] = d.layers[0].planes[0].common.flags[3] = 1;
        const auto r = prepare_vector_indication_clear(d, true);
        const auto out = decode_vector_shape_archive(r.data.layers[0]);
        check(out.shapes[0].value.flags == 5 && out.paint.faces[0].value.flags == 0x10001 &&
                  out.paint.base.models[0].value.flags == 0x10003 && r.data.layers[0].planes[0].common.flags[3] == 1,
              "Shape clear preserves Face/MC marks and child summary");
    }
    {
        auto d = ruler();
        auto a = decode_vector_ruler_archive(d.layers[0]);
        a.base = decode_vector_line_archive(two_models().layers[0]);
        a.rulers[0].value.flags = 1;
        d.layers[0].specific = encode_vector_ruler_archive(a);
        for (auto f : {0x400u, 0x730u}) {
            const auto r = refresh(d, rectangle_selection({0, 0, 6, 3}), f);
            const auto out = decode_vector_ruler_archive(r.data.layers[0]);
            check(r.active && out.rulers[0].value.flags == 0x10001 && out.base.models[0].value.flags == 3 &&
                      out.base.models[1].value.flags == 3,
                  "Ruler any tests whole LC and marks extension only, ignoring ordinary flags");
        }
        check(!refresh(d, rectangle_selection({0, 0, 6, 3}), 0x404).active &&
                  !refresh(d, full_selection(32, 24), 0x300).active,
              "Ruler all rejects partial LC and extension requires bit400");
        a.rulers[0].value.line = -17;
        d.layers[0].specific = encode_vector_ruler_archive(a);
        check(refresh(d, full_selection(32, 24), 0x400).active, "Ruler FullPlane bypass admits null LC");
        rejects([&] { refresh(d, rectangle_selection({0, 0, 6, 3}), 0x400); },
                "configured Ruler safely rejects null LC");
    }
    {
        auto d = shape();
        auto a = decode_vector_shape_archive(d.layers[0]);
        a.shapes[0].value.flags = 1;
        const auto base = decode_vector_line_archive(line().layers[0]);
        a.paint.base.lines = base.lines;
        auto m = a.paint.base.models[0];
        m.index = 1;
        m.value = base.models[0].value;
        m.value.subcurves = {4};
        a.paint.base.models.push_back(m);
        for (auto v : base.vertices) {
            v.index += 4;
            for (auto& id : v.value.subcurves)
                id += 4;
            a.paint.base.vertices.push_back(v);
        }
        auto sc = base.subcurves[0];
        sc.index = 4;
        sc.value.vertex_a += 4;
        sc.value.vertex_b += 4;
        sc.value.model = 1;
        a.paint.base.subcurves.push_back(sc);
        a.paint.base.lines[0].value.members = {{1, 1}};
        a.paint.base.high_water[0] = 5;
        a.paint.base.high_water[2] = 4;
        a.paint.base.high_water[3] = 1;
        a.paint.base.high_water[5] = 0;
        a.shapes[0].value.line = 0;
        a.paint.regions[0].value.outer.archived_bounds = {1000, 1000, 1100, 1100};
        d.layers[0].specific = encode_vector_shape_archive(a);
        const auto selected = rectangle_selection({7, 7, 18, 3});
        check(!refresh(d, selected, 0x400).active, "Shape first Face region has priority over a matching fallback LC");
        a.paint.regions[0].value.faces = {-17, 0};
        d.layers[0].specific = encode_vector_shape_archive(a);
        check(refresh(d, selected, 0x400).active, "negative first Face pointer falls back to Shape LC");
        a.shapes[0].value.line = -17;
        d.layers[0].specific = encode_vector_shape_archive(a);
        check(!refresh(d, full_selection(32, 24), 0x400).active,
              "Shape with neither Face nor LC misses even FullPlane");
    }
}

void small_face(VectorPaintArchive& a) {
    constexpr std::array<VectorFaceVertex, 4> xy{{{16, 16}, {48, 16}, {48, 48}, {16, 48}}};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices[i].value.x = xy[i].x;
        a.base.vertices[i].value.y = xy[i].y;
    }
    a.base.models[0].value.scalars = {16, 16, 49, 49, 0, 0, 0, 0};
    if (!a.loops.empty())
        a.loops[0].value.archived_bounds = {16, 16, 49, 49};
    a.regions[0].value.outer.archived_bounds = {16, 16, 49, 49};
}
void masks_and_load() {
    auto d = line();
    auto mask = std::make_shared<BinaryMask>(32, 24);
    mask->set(16, 8);
    RegionSelection s{SelectionLayerState::Mask, {16, 8, 1, 1}, {}, mask, {32, 24}};
    check(refresh(d, s, 0x120).active && !refresh(d, s, 0x124).active,
          "actual sparse bitmap any/all consumes selected bits");
    s.state = SelectionLayerState::VectorIndicated;
    s.vector_cache = std::make_shared<const Layer>(make_document(32, 24, 32).layers[0]);
    check(refresh(d, s, 0x120).active, "state4 consumes actual mask instead of unrelated indication cache");
    s.carrier_size = {64, 24};
    rejects([&] { refresh(d, s, 0x120); }, "stale physical carrier metadata rejects");
    s.carrier_size = {32, 24};
    rejects([&] { refresh(d, s, 0x120, false, 0); }, "bitmap requires finite positive actual carrier DPI");
    mask = std::make_shared<BinaryMask>(32, 24);
    mask->set(8, 4);
    s = {SelectionLayerState::Mask, {8, 4, 1, 1}, {}, mask, {32, 24}};
    check(refresh(d, s, 0x120, false, 72).active, "carrier DPI changes raw mask scale independently");
    mask = std::make_shared<BinaryMask>(32, 24);
    mask->set(2, 2);
    s = {SelectionLayerState::Mask, {2, 2, 1, 1}, {}, mask, {32, 24}};
    for (bool shape_owner : {false, true}) {
        auto p = shape_owner ? shape() : decode_cel(retas_test::vector_paint_fixture());
        operable(p);
        auto pa =
            shape_owner ? decode_vector_shape_archive(p.layers[0]).paint : decode_vector_paint_archive(p.layers[0]);
        small_face(pa);
        const auto install = [&](double dpi) {
            if (shape_owner) {
                auto a = decode_vector_shape_archive(p.layers[0]);
                a.paint = pa;
                p.layers[0].planes[0].common.resolution = dpi;
                p.layers[0].specific = encode_vector_shape_archive(a);
            } else {
                pa.border.common.resolution = dpi;
                p.layers[0].specific = encode_vector_paint_archive(pa);
            }
        };
        const auto flags = shape_owner ? 0x400u : 0x200u;
        install(2304);
        check(refresh(p, s, flags).active, "raw16 topology/carrier geometry reaches literal mask bit2,2");
        install(576);
        check(!refresh(p, s, flags).active,
              "topology/carrier raw4 geometry stays independent of raw16 selection bbox and misses bit2,2");
        install(0);
        check(refresh(p, full_selection(32, 24), flags).active &&
                  refresh(p, rectangle_selection({0, 0, 4, 4}), flags).active,
              "FullPlane and rectangle do not consume topology-owner DPI");
        rejects([&] { refresh(p, s, flags); }, "masked Region safely rejects invalid consumed topology DPI");
        pa.regions[0].value.outer.archived_bounds = {-100, -100, 100, 100};
        install(9216);
        auto translated = std::make_shared<BinaryMask>(32, 24);
        translated->set(1, 1);
        for (int offset : {-1, 1}) {
            RegionSelection t{SelectionLayerState::Mask, {1, 1, 1, 1}, {offset, offset}, translated, {32, 24}};
            check(refresh(p, t, flags, false, 576).active,
                  "raw4 selection offset +/-4 truncates toward zero in the independent raw16 geometry matrix");
        }
    }
    for (auto data : {line(), ruler(), shape()}) {
        const auto wire = encode_cel(data);
        const auto loaded = decode_cel(wire);
        check(data.layers[0].common.runtime_operable && !loaded.layers[0].common.runtime_operable &&
                  !loaded.layers[0].planes[0].common.runtime_operable && encode_cel(loaded) == wire,
              "load derives runtime gate independently of wire bytes");
        const auto flags = data.layers[0].family & 0x20000000u ? 0x120u : 0x400u;
        check(refresh(data, full_selection(32, 24), flags).active &&
                  !refresh(loaded, full_selection(32, 24), flags).active,
              "fresh owner refreshes but loaded owner is inoperable");
    }
    const auto paint = decode_cel(retas_test::vector_paint_fixture());
    check(paint.layers[0].common.runtime_operable && paint.layers[0].planes[0].common.runtime_operable,
          "Paint owner is admitted by load family table");
}

void document_and_failures() {
    const auto data = line();
    const auto s = rectangle_selection({7, 7, 18, 3});
    {
        Document d(data);
        d.set_region_selection(s);
        d.application_vector_selection_flags = 0x120;
        const auto selection = d.region_selection;
        const auto generation = d.state_generation();
        auto attached = std::make_shared<AttachedTemporaryLayers>();
        attached->vector = data.layers[0];
        attached->vector->common.flags[3] = 1;
        d.publish_attached_temporary_layers(attached);
        check(d.refresh_vector_indications(144) && d.vector_indication_active && !d.modified() && !d.can_undo() &&
                  d.state_generation() > generation && d.region_selection == selection,
              "Document refresh publishes marks/latch without content dirty or selection history");
        check(d.attached_temporary_layers() == attached && d.attached_temporary_layers()->vector->common.flags[3] == 1,
              "global updates exclude attached temporary layers");
        const auto marked = encode_cel(d.data);
        std::stop_source stop;
        stop.request_stop();
        rejects([&] { d.clear_vector_indications(stop.get_token()); }, "cancelled active clear throws");
        check(d.vector_indication_active && encode_cel(d.data) == marked,
              "cancelled clear retains old latch and marks");
        check(d.clear_vector_indications() && !d.vector_indication_active && !d.clear_vector_indications() &&
                  !d.modified(),
              "clear returns old latch while inactive clear immediately returns false");
    }
    bool complete{};
    long allocations{};
    for (; allocations < 1024 && !complete; ++allocations) {
        Document d(data);
        d.select_region(s, "previous");
        d.undo();
        d.set_region_selection(s);
        d.application_vector_selection_flags = 0x120;
        const auto bytes = encode_cel(d.data);
        const auto generation = d.state_generation();
        try {
            fail_after = allocations;
            d.refresh_vector_indications(144);
            fail_after = -1;
            complete = true;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            check(!d.vector_indication_active && encode_cel(d.data) == bytes && d.state_generation() == generation &&
                      d.can_redo() && !d.can_undo(),
                  "every allocation failure preserves marks, latch, history and generation");
        } catch (...) {
            fail_after = -1;
            throw;
        }
    }
    check(complete && allocations > 1, "allocation sweep reaches successful publication");
    auto late = rectangle_selection({1, 1, 1, 1});
    late.vector_flags = 0x120;
    for (bool stop : {false, true})
        for (long i = 0; i < allocations + 1; ++i) {
            Document d(data);
            d.set_region_selection(s);
            d.application_vector_selection_flags = 0x120;
            std::stop_source source;
            const auto bytes = encode_cel(d.data);
            receiver = &d;
            late_selection = &late;
            late_stop = stop ? &source : nullptr;
            inject_after = i;
            injected = false;
            try {
                d.refresh_vector_indications(144, source.get_token());
            } catch (const std::runtime_error&) {
            } catch (const std::logic_error&) {
            }
            inject_after = -1;
            receiver = nullptr;
            late_selection = nullptr;
            late_stop = nullptr;
            if (!injected)
                break;
            check(!d.vector_indication_active && encode_cel(d.data) == bytes && d.region_selection == (stop ? s : late),
                  "allocation-delivered cancellation or newer selection rejects stale publication");
        }
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (inject_after == 0) {
        inject_after = -1;
        injected = true;
        if (late_stop)
            late_stop->request_stop();
        else
            receiver->set_region_selection(*late_selection);
    } else if (inject_after > 0)
        --inject_after;
    if (auto* p = std::malloc(n ? n : 1))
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
        clear_contract();
        line_contract();
        admission();
        face_contract();
        extension_contract();
        masks_and_load();
        document_and_failures();
        std::cout << checks << " vector indication checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
