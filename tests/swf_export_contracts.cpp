#include "retas/swf_export.hpp"
#include "swf_export_fixture.hpp"
#include "../src/io/swf_movie.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
namespace allocation_watch {
bool enabled{}, hit{};
std::size_t threshold = 1000000;
unsigned allowance{};
}  // namespace allocation_watch
void* operator new(std::size_t n) {
    if (allocation_watch::enabled && n >= allocation_watch::threshold) {
        if (allocation_watch::allowance)
            --allocation_watch::allowance;
        else {
            allocation_watch::hit = true;
            throw std::bad_alloc();
        }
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
namespace f = swf_fixture;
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
std::string hex(const Bytes& b) {
    constexpr char h[] = "0123456789abcdef";
    std::string out;
    for (auto c : b) {
        out += h[c >> 4];
        out += h[c & 15];
    }
    return out;
}
void exact(const DocumentData& source, const Bytes& expected) {
    const auto before = modal_detail::frozen(source, {});
    check(can_export_swf(source), "SWF query finds first visible exact root");
    const auto bytes = encode_swf(source);
    if (bytes != expected)
        std::cerr << "actual=" << hex(bytes) << "\nexpected=" << hex(expected) << '\n';
    check(bytes == expected, "complete independent SWF literal oracle");
    check(modal_detail::data_same(source, before), "SWF generation preserves all source data and backing");
}
void matrix() {
    for (int depth : {1, 8, 32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
            for (int variant = 0; variant < 14; ++variant)
                if (variant != 7)
                    exact(f::line_source(variant, depth, alias), f::line_expected(variant));
    for (int depth : {32, 64})
        for (unsigned alias : {0x22100001u, 0x22100002u})
            for (int variant = 0; variant < 8; ++variant)
                exact(f::paint_source(variant, depth, alias), f::paint_expected(variant));
}
void selection() {
    for (unsigned family : {0x24400000u, 0x20800000u, 0x20000200u}) {
        auto d = f::line_source();
        d.layers[0].family = family;
        check(!can_export_swf(d) && encode_swf(d).empty(), "SWF excludes Select/Shape/Temp roots");
        d.layers.push_back(f::paint_source().layers[0]);
        exact(d, f::paint_expected());
    }
    auto hidden = f::line_source();
    hidden.layers[0].common.flags[1] = 0;
    check(!can_export_swf(hidden) && encode_swf(hidden).empty(), "hidden roots do not export");
    hidden.layers.push_back(f::paint_source().layers[0]);
    exact(hidden, f::paint_expected());
    auto blank = f::line_source();
    blank.active_plane()->common.flags[1] = 0;
    blank.layers.push_back(f::paint_source().layers[0]);
    exact(blank, f::blank_expected());
    blank = f::line_source();
    auto a = decode_vector_line_archive(blank.layers[0]);
    a.lines[0].value.archived_bounds = {};
    blank.layers[0].specific = encode_vector_line_archive(a);
    exact(blank, f::blank_expected());
    auto ignore = f::line_source();
    ignore.current_layer = -1;
    ignore.layers[0].current_plane = -1;
    ignore.layers[0].common.flags[0] = 1;
    ignore.layers[0].common.flags[2] = 0;
    ignore.layers[0].planes[0].common.flags[0] = 1;
    ignore.layers[0].planes[0].common.flags[2] = 0;
    ignore.layers[0].common.opacity = 0;
    ignore.layers[0].planes[0].common.opacity = 0;
    exact(ignore, f::line_expected());
    Document doc(f::line_source());
    doc.set_region_selection(full_selection(32, 24));
    doc.transact("old SWF Redo", [](auto& q) { q.preview.push_back(9); }, HistorySelection::PreserveCurrent);
    const auto redo = doc.data;
    doc.undo();
    const auto generation = doc.state_generation();
    check(encode_swf(doc.data) == f::line_expected() && !doc.can_undo() && doc.can_redo() &&
              doc.state_generation() == generation && doc.region_selection.state == SelectionLayerState::FullPlane,
          "SWF keeps real history and selection epochs");
    doc.redo();
    check(modal_detail::data_same(doc.data, redo), "SWF preserves executable prior Redo");
    check(encode_swf(f::line_source()) == encode_swf(f::line_source()),
          "independent exports reset local character IDs");
}
void order_styles_and_stage() {
    for (int count : {255, 256})
        exact(f::many_styles_source(count), f::many_styles_expected(count));
    exact(f::many_stops_source(), f::many_stops_expected());
    reject([&] { encode_swf(f::many_stops_source(256)); },
           "SWF rejects unique stops beyond the native byte count domain");
    for (bool reverse : {false, true})
        exact(f::mixed_source(reverse), f::mixed_expected(reverse));
    for (bool empty_bounds : {false, true})
        exact(f::hole_source(empty_bounds), f::hole_expected(empty_bounds));
    for (int kind = 0; kind < 3; ++kind) {
        auto d = f::line_source();
        if (kind == 0) {
            for (int id = 6; id < 10; ++id)
                d.base.lengths[std::size_t(id)].value = id - 5;
            d.layers[0].common.x = 2;
            d.layers[0].common.y = -1;
        }
        if (kind == 1) {
            d.base.dpi = 72;
            d.layers[0].common.resolution = 144;
            auto a = decode_vector_line_archive(d.layers[0]);
            a.vertices[0].value.x = a.vertices[0].value.y = -3;
            a.vertices[1].value.x = 95;
            a.lines[0].value.archived_bounds = {-3, -3, 95, 47};
            d.layers[0].specific = encode_vector_line_archive(a);
        }
        if (kind == 2)
            d.layers[0].common.x = INT32_MAX;
        exact(d, f::stage_expected(kind));
    }
    for (bool alpha_key : {false, true}) {
        auto d = f::line_source(0, 32, 0x21120001);
        auto a = decode_vector_line_archive(d.layers[0]);
        auto lc = a.lines[0];
        lc.index = 1;
        if (alpha_key)
            lc.value.color ^= 0xff00000000000000ull;
        auto model = a.models[0];
        model.index = 1;
        model.value.line = 1;
        model.value.subcurves = {1};
        auto sc = a.subcurves[0];
        sc.index = 1;
        sc.value.model = 1;
        for (auto& v : a.vertices)
            v.value.subcurves.push_back(1);
        a.subcurves.push_back(sc);
        a.models.push_back(model);
        lc.value.members = {{1, 1}};
        a.lines.push_back(lc);
        a.high_water[2] = a.high_water[3] = a.high_water[5] = 1;
        d.layers[0].specific = encode_vector_line_archive(a);
        Writer refs;
        retas_test::vector_refs(refs, {0, 1});
        d.active_plane()->specific = refs.data;
        exact(d, f::duplicate_style_expected(alpha_key));
    }
    auto d = f::line_source();
    d.base.lengths[0].value = 32767;
    d.layers[0].common.resolution = 1440;
    check(encode_swf(d).size() > 30, "SWF accepts fixed16 stage maximum after native Length rounding");
    // Fill chooses the first same-plane Face; only the scanned prefix is consumed.
    auto p = f::paint_source();
    auto a = decode_vector_paint_archive(p.layers[0]);
    a.regions[0].value.faces.push_back(-1);
    p.layers[0].specific = encode_vector_paint_archive(a);
    exact(p, f::paint_expected());
    a.regions[0].value.faces.insert(a.regions[0].value.faces.begin(), -1);
    p.layers[0].specific = encode_vector_paint_archive(a);
    reject([&] { encode_swf(p); }, "SWF rejects actual scanned NULL Face before a matching Face");
}
void failures() {
    for (int kind = 0; kind < 12; ++kind) {
        auto d = f::line_source();
        if (kind == 0)
            d.layers[0].common.resolution = 0;
        if (kind == 1)
            d.base.dpi = INFINITY;
        if (kind == 2)
            d.layers[0].opaque = true;
        if (kind == 3)
            d.active_plane()->opaque = true;
        if (kind == 4)
            d.active_plane()->specific = {1, 2};
        if (kind == 5)
            d.base.lengths[0].value = 2048;
        if (kind == 6)
            d.base.lengths[0].value = 0;
        if (kind == 7)
            d.layers[0].common.x = 100000000;
        if (kind == 8)
            d = f::line_source(7);
        if (kind == 9)
            d = f::line_source(14);
        if (kind == 10) {
            auto a = decode_vector_line_archive(d.layers[0]);
            a.lines[0].value.half_width_bits = 0x7f800000;
            d.layers[0].specific = encode_vector_line_archive(a);
        }
        if (kind == 11) {
            auto a = decode_vector_line_archive(d.layers[0]);
            a.models[0].value.flags = 1;
            d.layers[0].specific = encode_vector_line_archive(a);
        }
        const auto before = modal_detail::frozen(d, {});
        reject([&] { encode_swf(d); }, "invalid SWF envelope, stage, numeric or consumed path rejects");
        check(modal_detail::data_same(d, before), "SWF failure preserves complete source");
    }
    for (int kind = 0; kind < 6; ++kind) {
        auto d = f::paint_source(1);
        auto a = decode_vector_paint_archive(d.layers[0]);
        if (kind == 0) {
            a.base.models[0].value.targets[0] = -1;
            a.loops[0].value.members.clear();
        }
        if (kind == 1) {
            a.loops[0].value.region = -1;
            a.regions[1].value.holes.clear();
        }
        if (kind == 2)
            a.gradnodes[0].value = encode_vector_gradnode({1, 0x7fc12345, {}});
        if (kind == 3) {
            auto g = decode_vector_gradation(a.gradations[0].value);
            g.stops.assign(256, 0);
            a.gradations[0].value = encode_vector_gradation(g);
        }
        if (kind == 4)
            a.gradations[0].value = {1, 2};
        if (kind == 5)
            a.faces[0].value.flags = 10;
        d.layers[0].specific = encode_vector_paint_archive(a);
        reject([&] { encode_swf(d); }, "SWF rejects unsafe Paint side chains or consumed malformed material");
    }
    auto truncated = f::line_source();
    truncated.layers[0].specific = {0xff, 0xff, 0xff, 0xff};
    allocation_watch::enabled = true;
    allocation_watch::hit = false;
    reject([&] { encode_swf(truncated); }, "SWF accepted a missing section payload");
    allocation_watch::enabled = false;
    check(!allocation_watch::hit, "unreadable section length triggered a large allocation");
    const auto many = eps_fixture::with_unused_nodes(f::paint_source());
    const auto pristine = modal_detail::frozen(many, {});
    allocation_watch::enabled = true;
    allocation_watch::hit = false;
    reject([&] { encode_swf(many); }, "injected SWF pool allocation failure was ignored");
    allocation_watch::enabled = false;
    check(allocation_watch::hit && modal_detail::data_same(many, pristine),
          "pool allocation failure changed the SWF source");
    exact(many, f::paint_expected());
    for (bool descriptor : {false, true}) {
        auto d = f::paint_source(1);
        auto a = decode_vector_paint_archive(d.layers[0]);
        (descriptor ? a.gradations[0].value : a.gradnodes[0].value).resize(7 * 1024 * 1024);
        d.layers[0].specific = encode_vector_paint_archive(a);
        allocation_watch::threshold = 6 * 1024 * 1024;
        allocation_watch::allowance = 1;
        allocation_watch::enabled = true;
        allocation_watch::hit = false;
        const auto bytes = encode_swf(d);
        allocation_watch::enabled = false;
        check(bytes == f::paint_expected(1) && !allocation_watch::hit && allocation_watch::allowance == 0,
              "padded gradient has only the single raw pool allocation, with no unused suffix copies");
        allocation_watch::threshold = 1000000;
    }
    // A loaded node is its own intrusive stop: duplicates can loop forever,
    // and an unused descriptor can rewire an otherwise exported chain.
    for (int kind = 0; kind < 3; ++kind) {
        auto d = f::paint_source(1);
        auto a = decode_vector_paint_archive(d.layers[0]);
        auto g = decode_vector_gradation(a.gradations[0].value);
        if (kind == 0) {
            g.stops.assign(255, 0);
            a.gradations[0].value = encode_vector_gradation(g);
            a.gradnodes[0].value.resize(7 * 1024 * 1024);
        } else {
            g.faces.clear();
            if (kind == 2)
                g.stops = {0};
            a.gradations.push_back({1, encode_vector_gradation(g), {}});
            a.face_high_water[4] = 1;
        }
        d.layers[0].specific = encode_vector_paint_archive(a);
        allocation_watch::enabled = true;
        allocation_watch::hit = false;
        reject([&] { encode_swf(d); },
               "SWF rejects repeated or shared intrusive stops, including an unexported descriptor");
        allocation_watch::enabled = false;
        check(!allocation_watch::hit, "unsafe stop links reject before owning padded material allocation");
    }
    const auto expanded = f::expansion_source();
    const auto frozen = modal_detail::frozen(expanded, {});
    const auto load = [&](std::size_t) { return expanded; };
    swf_detail::Budget count{};
    const auto complete = swf_detail::encode_sequence(1, load, count);
    check(complete.frames == 1 && !complete.bytes.empty() && count.work > 1,
          "a repeated model did not produce a complete movie");
    swf_detail::Budget limited{};
    limited.work = capacity::counter - count.work + 1;
    bool exhausted{};
    try {
        (void)swf_detail::encode_sequence(1, load, limited);
    } catch (const std::length_error&) {
        exhausted = true;
    }
    check(exhausted && modal_detail::data_same(expanded, frozen),
          "SWF repeated path expansion must reject work overflow without source mutation");
    std::stop_source stop;
    stop.request_stop();
    reject([&] { encode_swf(f::line_source(), stop.get_token()); }, "SWF pre-cancellation rejects");
    exact(f::line_source(), f::line_expected());
}
}  // namespace
int main() {
    try {
        matrix();
        selection();
        order_styles_and_stage();
        failures();
        std::cout << checks << " SWF export checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_watch::enabled = false;
        std::cerr << "SWF export after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
