#include "retas/eps_export.hpp"
#include "eps_export_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
namespace allocation_watch {
bool enabled{}, hit{};
std::size_t threshold = 1000000;
}  // namespace allocation_watch
void* operator new(std::size_t n) {
    if (allocation_watch::enabled && n >= allocation_watch::threshold) {
        allocation_watch::hit = true;
        throw std::bad_alloc();
    }
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
namespace {
using namespace retas;
namespace f = eps_fixture;
int checks{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
}
template <class F> void reject(F fn, const char* why) {
    bool failed{};
    try {
        fn();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
void exact(const DocumentData& source, const Bytes& expected) {
    const auto before = modal_detail::frozen(source, {});
    check(can_export_eps(source), "native EPS query finds exact visible root");
    const auto bytes = encode_eps(source);
    if (bytes != expected) {
        std::cerr << "actual EPS:\n"
                  << std::string(bytes.begin(), bytes.end()) << "expected EPS:\n"
                  << std::string(expected.begin(), expected.end());
    }
    check(bytes == expected, "complete independent EPS byte oracle");
    check(modal_detail::data_same(source, before),
          "EPS generation preserves complete source, metadata, original backing and runtime H");
}
void matrix() {
    for (int depth : {1, 8, 32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
            for (int variant = 0; variant < 15; ++variant)
                exact(f::line_source(variant, depth, alias), f::line_expected(variant));
    for (int depth : {32, 64})
        for (unsigned alias : {0x22100001u, 0x22100002u})
            for (int variant = 0; variant < 6; ++variant)
                exact(f::paint_source(variant, depth, alias), f::paint_expected(variant));
}
void selection() {
    auto source = f::line_source();
    source.layers[0].common.x = 999;
    source.layers[0].common.y = -999;
    source.layers[0].common.flags[0] = 1;
    source.layers[0].common.flags[2] = source.layers[0].common.flags[3] = 0;
    source.active_plane()->common.flags[0] = 1;
    source.active_plane()->common.flags[2] = source.active_plane()->common.flags[3] = 0;
    source.active_plane()->common.opacity_mode = 4;
    source.active_plane()->common.resolution = 777;
    source.current_layer = -1;
    exact(source, f::line_expected());
    for (unsigned family : {0x24400000u, 0x20800000u, 0x20000200u}) {
        auto skipped = source;
        skipped.layers[0].family = family;
        check(!can_export_eps(skipped) && encode_eps(skipped).empty(),
              "native EPS root equality excludes aliases and Temp");
        skipped.layers.push_back(f::paint_source().layers[0]);
        exact(skipped, f::paint_expected());
    }
    auto roots = f::line_source();
    auto first = roots.layers[0];
    first.common.flags[1] = 0;
    roots.layers.insert(roots.layers.begin(), first);
    roots.layers.push_back(f::paint_source().layers[0]);
    exact(roots, f::line_expected());
    auto no_page = f::line_source();
    auto a = decode_vector_line_archive(no_page.layers[0]);
    a.lines[0].value.archived_bounds = {0, 0, 0, 48};
    no_page.layers[0].specific = encode_vector_line_archive(a);
    no_page.layers.push_back(f::paint_source().layers[0]);
    check(can_export_eps(no_page) && encode_eps(no_page).empty(),
          "empty first eligible root gives no file instead of selecting a later root");
    auto hidden = f::line_source();
    hidden.active_plane()->common.flags[1] = 0;
    check(can_export_eps(hidden) && encode_eps(hidden).empty(), "hidden child contributes neither bounds nor path");
    auto ignored = f::line_source();
    Plane unrelated;
    unrelated.family = 0x24100001;
    unrelated.common.flags[1] = 1;
    unrelated.opaque = true;
    unrelated.specific = {1, 2, 3};
    ignored.layers[0].planes.push_back(unrelated);
    exact(ignored, f::line_expected());
    Document doc(f::line_source());
    doc.set_region_selection(full_selection(32, 24));
    doc.transact("old EPS Redo", [](auto& q) { q.preview.push_back(9); }, HistorySelection::PreserveCurrent);
    const auto redo = doc.data;
    doc.undo();
    const auto generation = doc.state_generation();
    check(encode_eps(doc.data) == f::line_expected() && !doc.can_undo() && doc.can_redo() &&
              doc.state_generation() == generation && doc.region_selection.state == SelectionLayerState::FullPlane,
          "read-only EPS does not alter selection, dirty/history epochs or actual old Redo");
    doc.redo();
    check(modal_detail::data_same(doc.data, redo), "EPS preserves executable old Redo");
}
void order_and_width() {
    for (bool reverse : {false, true})
        exact(f::mixed_source(reverse), f::mixed_expected(reverse));
    auto face = f::paint_source();
    auto a = decode_vector_paint_archive(face.layers[0]);
    auto second = a.faces[0];
    second.index = 1;
    second.value.color = 0x00000000ffff0000ull;
    a.faces.push_back(second);
    a.regions[0].value.faces.push_back(1);
    a.face_high_water[2] = 1;
    face.layers[0].specific = encode_vector_paint_archive(a);
    Writer refs;
    retas_test::vector_refs(refs, {1, 0});
    retas_test::vector_refs(refs, {});
    retas_test::vector_refs(refs, {});
    face.active_plane()->specific = refs.data;
    exact(face, f::bytes(f::header("0.000 0.000 6.000 6.000") + "0.000 1.000 0.000 setrgbcolor\n" + f::outer() +
                         "fill\n\n1.000 0.000 0.000 setrgbcolor\n" + f::outer() + "fill\n\n%%EOF\n"));
    auto fixed = f::line_source(3);
    auto line = decode_vector_line_archive(fixed.layers[0]);
    line.models[0].value.flags = 0xffff0033;
    line.scales[0].value.scale_bits = 0x7fc12345;
    line.models[0].value.crosspoints = {0, 0};
    line.crosspoints.push_back({0, {}, {}});
    line.high_water[4] = 0;
    fixed.layers[0].specific = encode_vector_line_archive(line);
    exact(fixed, f::line_expected());
    auto normalized = f::line_source();
    auto g = decode_vector_line_archive(normalized.layers[0]);
    g.lines[0].value.archived_bounds = {std::numeric_limits<int>::min(), 0, 0, 1};
    normalized.layers[0].specific = encode_vector_line_archive(g);
    check(encode_eps(normalized).empty(),
          "native wrapping negative-origin normalization can yield a degenerate no-file page");
}
void expansion_budget() {
    auto source = f::line_source();
    auto a = decode_vector_line_archive(source.layers[0]);
    const auto sc = a.subcurves[0];
    a.subcurves.clear();
    a.models[0].value.subcurves.clear();
    a.vertices[0].value.subcurves.clear();
    a.vertices[1].value.subcurves.clear();
    for (int i = 0; i < 2048; ++i) {
        auto s = sc;
        s.index = i;
        a.subcurves.push_back(s);
        a.models[0].value.subcurves.push_back(i);
        a.vertices[0].value.subcurves.push_back(i);
        a.vertices[1].value.subcurves.push_back(i);
    }
    a.high_water[2] = 2047;
    a.lines[0].value.members.assign(20000, {0, 1});
    source.layers[0].specific = encode_vector_line_archive(a);
    const auto before = modal_detail::frozen(source, {});
    bool budget{};
    try {
        encode_eps(source);
    } catch (const std::length_error& e) {
        budget = std::string_view(e.what()).find("work") != std::string_view::npos;
    }
    check(budget && modal_detail::data_same(source, before),
          "bounded repeated-member expansion exhausts shared work before output publication");
}
void failures() {
    const auto source = f::line_source();
    for (int bad = 0; bad < 7; ++bad) {
        auto d = source;
        if (bad == 0)
            d.layers[0].common.resolution = 0;
        if (bad == 1)
            d.layers[0].common.resolution = std::numeric_limits<double>::infinity();
        if (bad == 2)
            d.layers[0].opaque = true;
        if (bad == 3)
            d.active_plane()->opaque = true;
        if (bad == 4)
            d.active_plane()->specific = f::bytes("bad");
        if (bad == 5) {
            auto a = decode_vector_line_archive(d.layers[0]);
            a.lines[0].value.half_width_bits = 0x7f800000;
            d.layers[0].specific = encode_vector_line_archive(a);
        }
        if (bad == 6) {
            auto a = decode_vector_line_archive(d.layers[0]);
            a.models[0].value.flags = 1;
            d.layers[0].specific = encode_vector_line_archive(a);
        }
        const auto before = modal_detail::frozen(d, {});
        reject([&] { encode_eps(d); }, "invalid EPS metadata/framing/nonfinite/zero-count width rejects");
        check(modal_detail::data_same(d, before), "EPS failure preserves every source field");
    }
    auto huge = source;
    huge.layers[0].specific.resize(8 * 1024 * 1024 + 1);
    allocation_watch::enabled = true;
    allocation_watch::hit = false;
    reject([&] { encode_eps(huge); }, "EPS oversized wire rejects before owning decode");
    allocation_watch::enabled = false;
    check(!allocation_watch::hit, "wire admission made no large owning allocation");
    auto many = source;
    Writer t, ll, p;
    t.i32(100001);
    for (int i = 0; i < 100001; ++i)
        t.i32(0);
    t.i32(0);
    ll.i32(0);
    p.section(t.data);
    p.section(ll.data);
    many.active_plane()->specific = p.data;
    allocation_watch::threshold = 100001 * sizeof(int);
    allocation_watch::enabled = true;
    allocation_watch::hit = false;
    reject([&] { encode_eps(many); }, "EPS occurrence cap rejects before typed child reference allocation");
    allocation_watch::enabled = false;
    check(!allocation_watch::hit, "oversized list admission avoided typed owning vector");
    const auto records = f::record_limit_source();
    allocation_watch::enabled = true;
    allocation_watch::hit = false;
    reject([&] { encode_eps(records); }, "EPS aggregate live-record cap rejects before owning pool decode");
    allocation_watch::enabled = false;
    check(!allocation_watch::hit, "record admission avoids large typed pool allocation");
    for (bool reverse : {false, true}) {
        const auto null = f::null_start_source(reverse);
        reject([&] { encode_eps(null); }, "EPS rejects a NULL endpoint actually consumed by the initial moveto");
    }
    std::stop_source stop;
    stop.request_stop();
    reject([&] { encode_eps(source, stop.get_token()); }, "EPS pre-cancellation rejects before generation");
    check(encode_eps(source) == f::line_expected(), "cancelled EPS leaves a subsequent full export unchanged");
}
}  // namespace
int main() {
    try {
        matrix();
        selection();
        order_and_width();
        failures();
        expansion_budget();
        std::cout << checks << " EPS export checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_watch::enabled = false;
        std::cerr << "EPS export after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
