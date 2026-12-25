#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/frame_move.hpp"
#include "retas/capacity.hpp"
#include "../src/vector/vector_polyline_paint.hpp"
#include <cstdlib>
#include <algorithm>
#include <iostream>
#include <limits>

namespace {
using namespace retas;
int checks{};
long stop_after = -1;
std::stop_source* allocation_stop{};
std::size_t forbidden_allocation{};
bool forbidden_observed{};
std::size_t watched_allocation{}, watched_copies{}, stop_on_copy{};
void check(bool yes, const char* reason) {
    ++checks;
    if (!yes)
        throw std::runtime_error(reason);
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
DocumentData blank(int depth, unsigned family = 0x21200000, unsigned paint = 0x22100001) {
    auto d = make_document(8, 8, depth);
    auto& l = d.layers[0];
    l.family = family;
    l.common.flags[2] = 1;
    l.current_plane = 0;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = l.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    Plane p;
    p.family = paint;
    p.common = a.border.common;
    p.common.flags[2] = 1;
    Writer w;
    refs(w, {});
    refs(w, {});
    refs(w, {});
    w.u8(0xc4);
    p.specific = w.data;
    l.planes = {p};
    a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xd1}}};
    a.border.regions = {0};
    a.face_high_water[1] = 0;
    a.outer_suffix = {0xd2};
    l.specific = encode_vector_paint_archive(a);
    return d;
}
PolylineToolSettings fill_settings() {
    PolylineToolSettings s;
    s.create_line = 0;
    s.create_fill = 1;
    s.close_shape = 0;
    s.fill_color = 0xffff0000ffff0000ull;
    s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
    s.pen_width_px = INT32_MIN;
    return s;
}
constexpr std::array<PolylineRawPoint, 4> square{{{32, 32}, {96, 32}, {96, 96}, {32, 96}}};
DocumentData square_expected(DocumentData d) {
    // Independent55C430/5D4440 literals: Temp LC closure0→4 weld is
    // followed by a fresh typed Border copy, so destination V0..3 are dense.
    // Copied exterior1 retires into original0, positive2 keeps new Face0.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices = {
        {0, {32, 32, {0, 3}}, {}}, {1, {96, 32, {0, 1}}, {}}, {2, {96, 96, {1, 2}}, {}}, {3, {32, 96, {2, 3}}, {}}};
    a.base.subcurves = {{0, {0, 1, 64, 32, 0, {}}, {}},
                        {1, {1, 2, 96, 64, 1, {}}, {}},
                        {2, {2, 3, 64, 96, 2, {}}, {}},
                        {3, {3, 0, 32, 64, 3, {}}, {}}};
    const std::array<std::array<int, 8>, 4> boxes{{{32, 32, 97, 33, 0, 0, 0, 0},
                                                   {96, 32, 97, 97, 0, 0, 0, 0},
                                                   {32, 96, 97, 97, 0, 0, 0, 0},
                                                   {32, 32, 33, 97, 0, 0, 0, 0}}};
    for (int i = 0; i < 4; ++i) {
        VectorModelCurve m;
        m.flags = 15;
        m.line = -1;
        m.subcurves = {i};
        m.targets = {0, 2};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.scalars = boxes[std::size_t(i)];
        a.base.models.push_back({i, m, {}});
    }
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 2};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 2, {32, 32, 97, 97}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{0, 0}, {3, 0}, {2, 0}, {1, 0}}, 0, {32, 32, 97, 97}, {}}, {}}};
    a.faces = {{0, {2, 1, 0xffff0000ffff0000ull, -1}, {}}};
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 2, 0, -1, -1, -1};
    Writer p;
    refs(p, {0});
    refs(p, {});
    refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData same_material_expected(DocumentData original) {
    // Original geometry/material remain unchanged. New inner identities
    // release through native lowest-free cursors, preserving these sparse Hs.
    auto a = decode_vector_paint_archive(original.layers[0]);
    a.base.high_water = {7, -1, 7, 7, -1, -1};
    a.face_high_water = {0, 3, 0, -1, -1, -1};
    original.layers[0].specific = encode_vector_paint_archive(a);
    return original;
}
void append(PolylineToolSession& s, std::span<const PolylineRawPoint> points) {
    for (auto p : points)
        check(s.append_raw_point(p).accepted, "captured vector fill accepts raw point without publication");
}
void ordinary() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (unsigned paint : {0x22100001u, 0x22100002u}) {
                auto d = blank(depth, family, paint);
                const auto before = encode_cel(d);
                const auto r = apply_polyline(d, fill_settings(), square, false);
                if (!r.handled)
                    std::cerr << "fill=" << r.error << '\n';
                check(
                    r.handled && r.performed && !r.cancelled && !r.changed_pixels && r.dirty == Rect{0, 0, 9, 9},
                    "public fill-only Paint route forces closure, ignores dormant pen settings and returns native source padding");
                const auto a = decode_vector_paint_archive(d.layers[0]);
                check(a.faces.size() == 1 && a.faces[0].value.flags == 1 &&
                          a.faces[0].value.color == fill_settings().fill_color && a.base.lines.empty(),
                      "typed native Paint copy retains exact new Face but no scratch LC");
                check(
                    encode_cel(d) == encode_cel(square_expected(blank(depth, family, paint))),
                    "entire public square CEL matches independent twelve-pool ownership, membership, allocator and suffix literal");
                check(
                    a.regions.size() == 2 && a.loops.size() == 1 && a.base.vertices.size() == 4 &&
                        a.base.models.size() == 4 && a.base.subcurves.size() == 4,
                    "actual centerline converter closes endpoint identities and emits positive and exterior topology");
                check(!d.has_unrendered_content(), "public Paint graph reaches real archive/render consumer");
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        check(d.composite_pixel(x, y) ==
                                  (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                              "complete independent square RGBA literal matches native public fill");
                const auto after = encode_cel(d);
                check(after != before && encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
                      "public Fill persists complete native graph and tails through CEL reopen");
            }
}
void session() {
    for (int depth : {32, 64}) {
        Document d(blank(depth));
        d.set_region_selection(full_selection(8, 8, {7, -3}, {8, 8}));
        const auto selected = d.region_selection;
        const auto before = encode_cel(d.data);
        PolylineToolSession s(d, fill_settings(), true);
        append(s, square);
        check(encode_cel(d.data) == before && !d.can_undo(),
              "point capture leaves actual target and history unchanged");
        const auto r = s.finish();
        check(r.handled && r.performed && r.document_damage == Rect{0, 0, 9, 9} && d.can_undo() &&
                  d.region_selection == selected,
              "Enter vector fill publishes one history and preserves FullPlane selection");
        const auto after = encode_cel(d.data);
        d.undo();
        check(retas_test::native_history_equal(d.data, decode_cel(before)) && d.region_selection == selected &&
                  !d.can_undo() && d.can_redo(),
              "actual vector fill Undo restores all-pool CEL and selection in one step");
        d.redo();
        check(retas_test::native_history_equal(d.data, decode_cel(after)) && d.region_selection == selected &&
                  d.data.composite_pixel(3, 3) == Pixel::rgba8(0, 255, 0),
              "actual Redo restores persistent Face/topology and consumer output");
    }
}
void rejects() {
    for (int mode = 0; mode < 6; ++mode) {
        Document d(blank(64));
        auto settings = fill_settings();
        std::stop_source stop;
        if (mode == 0) {
            settings.create_line = 1;
            settings.pen_width_px = 2;
            settings.pen_width_mm = .5;
        }
        if (mode == 1)
            d.data.layers[0].common.width = capacity::extent + 1;
        if (mode == 2)
            d.data.layers[0].planes[0].common.resolution += 1;
        if (mode == 3)
            d.data.layers[0].planes[0].common.flags[0] = 1;
        const auto before = encode_cel(d.data);
        const auto selection = d.region_selection;
        PolylineToolSession s(d, settings, false);
        auto points = square;
        if (mode == 0)
            for (auto& p : points)
                p.x += 134217728;
        append(s, points);
        if (mode == 4)
            stop.request_stop();
        if (mode == 5)
            d.data.layers[0].specific.push_back(0xaa);
        const auto current = encode_cel(d.data);
        const auto r = s.finish(stop.get_token());
        check(
            !r.performed && (!r.handled || r.cancelled || r.stale) && encode_cel(d.data) == current && !d.can_undo() &&
                d.region_selection == selection,
            "unsupported native endpoint domain/owner bounds/DPI/locked target, cancellation and direct graph stale reject atomically");
        if (mode != 5)
            check(current == before, "rejection preserves exact original native document");
    }
}
void topology_cases() {
    for (int depth : {32, 64}) {
        auto d = square_expected(blank(depth));
        auto settings = fill_settings();
        settings.fill_color = 0xffff00000000ffffull;
        const std::array<PolylineRawPoint, 4> overlap{{{64, 16}, {112, 16}, {112, 80}, {64, 80}}};
        const auto r = apply_polyline(d, settings, overlap, false);
        check(r.handled && r.performed && !d.has_unrendered_content(),
              "second public fill executes real target intersection/material copy");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const auto expected = x >= 4 && x < 7 && y >= 1 && y < 5   ? Pixel::rgba8(255, 0, 0)
                                      : x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0)
                                                                           : Pixel{};
                check(d.composite_pixel(x, y) == expected,
                      "second intersecting fill exact complete RGBA preserves outside material and replaces overlap");
            }
        auto after = encode_cel(d);
        check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
              "crossed second fill saves/reopens all split Face/Border ownership");
        const std::array<PolylineRawPoint, 4> inside{{{48, 48}, {80, 48}, {80, 80}, {48, 80}}};
        d = square_expected(blank(depth));
        const auto contained = apply_polyline(d, settings, inside, false);
        check(contained.handled && contained.performed && !d.has_unrendered_content() &&
                  d.composite_pixel(3, 3) == Pixel::rgba8(255, 0, 0) &&
                  d.composite_pixel(2, 3) == Pixel::rgba8(0, 255, 0),
              "contained public fill retains original outside Face and installs copied inner material");
        d = blank(depth);
        settings = fill_settings();
        settings.curve = 1;
        const auto curved = apply_polyline(d, settings, square, false);
        check(curved.handled && curved.performed && !d.has_unrendered_content() &&
                  d.composite_pixel(4, 4) == Pixel::rgba8(0, 255, 0) && d.composite_pixel(0, 0) == Pixel{},
              "public Curve fill consumes actual quadratic centerline and persistent converter output");
        auto a = decode_vector_paint_archive(d.layers[0]);
        check(std::ranges::any_of(a.base.models, [](const auto& m) { return !(m.value.flags & 1); }),
              "curve output persists actual quadratic Models instead of a polygon replacement");
        d = blank(depth);
        settings.curve = 0;
        const std::array<PolylineRawPoint, 4> bowtie{{{32, 32}, {96, 96}, {32, 96}, {96, 32}}};
        const auto crossed = apply_polyline(d, settings, bowtie, false);
        check(crossed.handled && crossed.performed && !d.has_unrendered_content(),
              "self-intersecting public fill runs native normalization and multi-positive Region emission");
        a = decode_vector_paint_archive(d.layers[0]);
        check(a.faces.size() == 2 && d.composite_pixel(4, 2) == Pixel::rgba8(0, 255, 0) &&
                  d.composite_pixel(4, 5) == Pixel::rgba8(0, 255, 0) && d.composite_pixel(2, 4) == Pixel{},
              "all positive scratch Regions receive fill Faces without sampler-firstmember filtering");
        const auto source = d;
        after = encode_cel(d);
        check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after) && encode_cel(source) == after,
              "multi-positive copied graph persists through real CEL reopen");
        d = blank(depth);
        auto empty = settings;
        empty.create_fill = 0;
        const auto before = encode_cel(d);
        check(apply_polyline(d, empty, square, false).handled && encode_cel(d) == before,
              "both outputs disabled is a clean public vector no-op");
        const std::array<PolylineRawPoint, 2> pair{{{32, 32}, {96, 96}}};
        Document short_path(d);
        PolylineToolSession short_session(short_path, settings, false);
        append(short_session, pair);
        const auto too_short = short_session.finish();
        check(too_short.handled && !too_short.performed && !short_path.can_undo() &&
                  encode_cel(short_path.data) == before,
              "two-point fill-only Enter returns without graph or history");
        settings.curve = 1;
        const std::array<PolylineRawPoint, 3> collapsed{{{32, 32}, {32, 32}, {32, 32}}};
        const auto pruned = apply_polyline(d, settings, collapsed, false);
        check(pruned.handled && !pruned.performed && encode_cel(d) == before,
              "fully pruned quadratic fill leaves target graph and allocator unchanged");
    }
}
void ownership_and_atomicity() {
    for (int depth : {32, 64})
        for (int kind = 0; kind < 4; ++kind) {
            auto bad = blank(depth);
            Writer p;
            for (int group = 0; group < 3; ++group)
                refs(p, group == (kind == 3 ? 0 : kind) ? std::vector<int>{kind == 3 ? -1 : 19} : std::vector<int>{});
            p.u8(0xc4);
            bad.layers[0].planes[0].specific = p.data;
            const auto before = encode_cel(bad);
            const auto r = apply_polyline(bad, fill_settings(), square, false);
            check(!r.handled && !r.performed && encode_cel(bad) == before,
                  "dead Face/Grad/Texture or negative Paint owner cannot publish a malformed new graph");
            if (kind == 0) {
                Document document(bad);
                document.commit(document.data, "old history");
                document.undo();
                PolylineToolSession pending(document, fill_settings(), false);
                append(pending, square);
                const auto rejected = pending.finish();
                check(
                    !rejected.handled && !rejected.performed && encode_cel(document.data) == before &&
                        !document.can_undo() && document.can_redo(),
                    "malformed Paint target rejects public Session without replacing existing redo or recording history");
            }
        }
    auto data = blank(64);
    auto& l = data.layers[0];
    auto other = l.planes[0];
    l.planes.push_back(other);
    l.current_plane = 1;
    Plane line;
    line.family = 0x21110001;
    line.common = other.common;
    Writer lw;
    refs(lw, {0});
    line.specific = lw.data;
    l.planes.push_back(line);
    auto a = decode_vector_paint_archive(l);
    a.base.lines = {{0, {}, {0xe1}}};
    a.base.high_water[5] = 0;
    l.specific = encode_vector_paint_archive(a);
    const auto original_line = line.specific, original_paint = l.planes[0].specific;
    const auto r = apply_polyline(data, fill_settings(), square, false);
    check(r.handled && r.performed && data.layers[0].planes[0].specific == original_paint &&
              data.layers[0].planes[2].specific == original_line,
          "actual current Paint mapping preserves sibling Paint and pure-Line lists");
    a = decode_vector_paint_archive(data.layers[0]);
    check(a.base.lines.size() == 1 && a.base.lines[0].index == 0 && a.base.lines[0].suffix == Bytes{0xe1} &&
              a.base.lines[0].value.members.empty(),
          "scratch LC cannot replace retained native target Line identity or envelope");
    Document d(blank(64));
    d.commit(d.data, "existing history", HistorySelection::PreserveCurrent);
    d.undo();
    const auto before = encode_cel(d.data);
    const auto selected = d.region_selection;
    PolylineToolSession s(d, fill_settings(), false);
    append(s, square);
    std::stop_source stop;
    allocation_stop = &stop;
    stop_after = 180;
    const auto stopped = s.finish(stop.get_token());
    stop_after = -1;
    allocation_stop = nullptr;
    check(
        stop.stop_requested() && stopped.cancelled && !stopped.performed && encode_cel(d.data) == before &&
            !d.can_undo() && d.can_redo() && d.region_selection == selected,
        "deterministic cancellation during real candidate allocations retains CEL, selection and existing redo history");
    auto padded = blank(64);
    auto archive = decode_vector_paint_archive(padded.layers[0]);
    archive.outer_suffix.resize(4099, 0x5a);
    padded.layers[0].specific = encode_vector_paint_archive(archive);
    const auto padded_before = encode_cel(padded);
    const auto wire_size = padded.layers[0].specific.size();
    forbidden_allocation = wire_size;
    forbidden_observed = false;
    const auto denied = apply_polyline(padded, fill_settings(), square, false);
    forbidden_allocation = 0;
    check(!denied.handled && !denied.performed && forbidden_observed && encode_cel(padded) == padded_before,
          "failure cloning the owner must leave the document intact");
    Document session_owner(padded);
    forbidden_allocation = wire_size;
    forbidden_observed = false;
    bool capture_rejected{};
    try {
        PolylineToolSession blocked(session_owner, fill_settings(), false);
    } catch (const std::bad_alloc&) {
        capture_rejected = true;
    }
    forbidden_allocation = 0;
    check(capture_rejected && forbidden_observed && encode_cel(session_owner.data) == padded_before &&
              !session_owner.can_undo(),
          "failed session capture must preserve the owner and history");
    std::uint64_t storage = capacity::bytes - 1, work{};
    bool overflow{};
    try {
        (void)vector_polyline_detail::prepare_paint_target(padded, storage, work, {});
    } catch (const std::length_error&) {
        overflow = true;
    }
    check(overflow && encode_cel(padded) == padded_before, "snapshot byte overflow modified the target");
    const auto retry = apply_polyline(padded, fill_settings(), square, false);
    check(retry.handled && retry.performed &&
              decode_vector_paint_archive(padded.layers[0]).outer_suffix == archive.outer_suffix,
          "retry must keep the unused owner suffix");
    auto modal = blank(64);
    Layer frame;
    frame.family = 0x40001000;
    Plane fp;
    fp.family = 0x40002008;
    fp.specific = encode_frame_parameters({{0, 0}, 100, 0});
    frame.planes = {fp};
    modal.layers.push_back(frame);
    Document owner(modal);
    PolylineToolSession pending(owner, fill_settings(), false);
    append(pending, square);
    owner.begin_frame_move({1, 0});
    const auto held = encode_cel(owner.data);
    const auto stale = pending.finish();
    check(stale.stale && !stale.performed && owner.has_frame_move() && encode_cel(owner.data) == held,
          "modal Frame begun after capture invalidates Polyline without disturbing modal ownership");
    owner.cancel_frame_move();
}
void same_material_overlay() {
    for (int depth : {32, 64}) {
        auto original = square_expected(blank(depth));
        const auto before = encode_cel(original);
        Document d(original);
        const auto selection = full_selection(8, 8, {3, -2}, {8, 8});
        d.set_region_selection(selection);
        const std::array<PolylineRawPoint, 4> inner{{{48, 48}, {80, 48}, {80, 80}, {48, 80}}};
        PolylineToolSession s(d, fill_settings(), false);
        append(s, inner);
        const auto r = s.finish();
        check(r.handled && r.performed && d.can_undo(),
              "NULL selected output forces native target rerun and accepted same-material overlay history");
        const auto expected = same_material_expected(original);
        const auto after = encode_cel(d.data);
        check(
            after == encode_cel(expected),
            "same-material contained overlay dissolves every copied Face/Loop/MC/SC/Vertex and matches complete independent native allocator-H CEL literal");
        check(!d.data.has_unrendered_content() && d.region_selection == selection,
              "same-material materializer keeps original renderable Face and selection");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(d.data.composite_pixel(x, y) ==
                          (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                      "same-material overlay complete RGBA retains original single green cell");
        check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
              "same-material dissolution and sparse H reopen byte-exactly");
        d.undo();
        check(retas_test::native_history_equal(d.data, decode_cel(before)) && d.region_selection == selection &&
                  !d.can_undo(),
              "actual same-material overlay Undo restores complete original archive in one step");
        d.redo();
        check(retas_test::native_history_equal(d.data, decode_cel(after)) && d.region_selection == selection,
              "actual same-material overlay Redo restores dissolved graph and allocator history");
    }
}
void history_snapshot_budget() {
    for (int depth : {32, 64}) {
        constexpr std::size_t historical_bytes = 4ull * 1024 * 1024;
        auto original = blank(depth);
        original.trailing.assign(historical_bytes, 0xb3);
        const auto historical = encode_cel(original);
        Document d(std::move(original));
        d.transact(
            "prior metadata edit", [](DocumentData& live) { live.trailing.clear(); },
            HistorySelection::PreserveCurrent);
        d.set_region_selection(full_selection(8, 8, {2, -1}, {8, 8}));
        const auto selected = d.region_selection;
        const auto before = encode_cel(d.data);
        const auto expected = encode_cel(square_expected(d.data));
        PolylineToolSession s(d, fill_settings(), false);
        append(s, square);
        forbidden_allocation = historical_bytes;
        forbidden_observed = false;
        const auto r = s.finish();
        forbidden_allocation = 0;
        check(r.handled && r.performed && !forbidden_observed,
              "vector publication never clones real 4 MiB old Revision data");
        check(encode_cel(d.data) == expected && d.region_selection == selected && d.can_undo() && !d.can_redo(),
              "prepared DocData publishes complete independent CEL and preserves selection with one new history item");
        d.undo();
        check(retas_test::native_history_equal(d.data, decode_cel(before)) && d.can_undo() && d.can_redo() &&
                  d.region_selection == selected,
              "new vector Undo restores current content and retains the prior metadata Revision");
        const auto replayed_before = encode_cel(d.data);
        d.undo();
        check(encode_cel(d.data) == historical && !d.can_undo() && d.can_redo() && d.region_selection == selected,
              "older Undo still restores all 4 MiB of original Revision bytes");
        d.redo();
        check(encode_cel(d.data) == replayed_before && d.can_redo(),
              "prior metadata Redo survives vector publication unchanged");
        d.redo();
        check(retas_test::native_history_equal(d.data, decode_cel(expected)) && !d.can_redo() &&
                  d.data.composite_pixel(3, 3) == Pixel::rgba8(0, 255, 0),
              "new vector Redo restores exact native output after older history replay");

        auto current = blank(depth);
        current.trailing.assign(1024ull * 1024, 0xc7);
        const auto previous = encode_cel(current);
        Document cancelled(std::move(current));
        cancelled.transact(
            "previous edit", [](DocumentData& live) { live.trailing.push_back(0xa1); },
            HistorySelection::PreserveCurrent);
        const auto unchanged = encode_cel(cancelled.data);
        cancelled.transact(
            "future edit", [](DocumentData& live) { live.trailing.push_back(0xa2); },
            HistorySelection::PreserveCurrent);
        const auto future = encode_cel(cancelled.data);
        cancelled.undo();
        cancelled.set_region_selection(full_selection(8, 8, {2, -1}, {8, 8}));
        const auto selection = cancelled.region_selection;
        const auto generation = cancelled.state_generation();
        PolylineToolSession pending(cancelled, fill_settings(), false);
        append(pending, square);
        std::stop_source stop;
        // The captured snapshot predates this hook. The first exact-size trailing
        // copy prepares the candidate; the second is transact's rollback snapshot.
        watched_allocation = cancelled.data.trailing.size();
        watched_copies = 0;
        stop_on_copy = 2;
        allocation_stop = &stop;
        const auto stopped = pending.finish(stop.get_token());
        watched_allocation = 0;
        stop_on_copy = 0;
        allocation_stop = nullptr;
        check(watched_copies == 2 && stop.stop_requested() && stopped.cancelled && !stopped.performed,
              "callback entry polls cancellation requested during actual transact rollback allocation");
        check(
            encode_cel(cancelled.data) == unchanged && cancelled.region_selection == selection &&
                cancelled.state_generation() == generation && cancelled.can_undo() && cancelled.can_redo(),
            "rollback-period cancellation preserves complete CEL, selection, generation and both existing history branches");
        check(cancelled.data.composite_pixel(3, 3) == Pixel{},
              "cancelled rollback snapshot cannot publish prepared native Face output");
        cancelled.undo();
        check(encode_cel(cancelled.data) == previous && !cancelled.can_undo(),
              "cancelled publication leaves previous Undo contents byte-exact");
        cancelled.redo();
        check(encode_cel(cancelled.data) == unchanged && cancelled.can_redo(),
              "cancelled publication preserves intermediate Redo contents");
        cancelled.redo();
        check(encode_cel(cancelled.data) == future && !cancelled.can_redo(),
              "cancelled publication retains the original future Redo contents");
    }
}
void unmarked_targets() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u}) {
                auto before = blank(depth, owner, child);
                before.layers[0].common.flags[2] = 0;
                before.layers[0].planes[0].common.flags[2] = 0;
                const auto initial = encode_cel(before);
                const auto expected = encode_cel(square_expected(before));
                auto direct = before;
                const auto applied = apply_polyline(direct, fill_settings(), square, false);
                check(
                    applied.handled && applied.performed && encode_cel(direct) == expected,
                    "native Polyline eligibility permits unmarked current Paint/Select owner and child without changing their flags");
                Document d(before);
                PolylineToolSession session(d, fill_settings(), false);
                append(session, square);
                const auto r = session.finish();
                check(r.handled && r.performed && encode_cel(d.data) == expected && d.can_undo(),
                      "unmarked native Polyline Session publishes actual fill with one history item");
                d.undo();
                check(retas_test::native_history_equal(d.data, decode_cel(initial)) && !d.can_undo() && d.can_redo(),
                      "unmarked Polyline Undo retains original zero marker flags and complete graph");
                d.redo();
                check(retas_test::native_history_equal(d.data, decode_cel(expected)) &&
                          d.data.composite_pixel(3, 3) == Pixel::rgba8(0, 255, 0),
                      "unmarked native Paint Redo reaches actual render consumer");
            }
}
}  // namespace
void* operator new(std::size_t n) {
    if (forbidden_allocation && n == forbidden_allocation) {
        forbidden_observed = true;
        throw std::bad_alloc();
    }
    if (watched_allocation && n == watched_allocation && ++watched_copies == stop_on_copy && allocation_stop)
        allocation_stop->request_stop();
    if (stop_after >= 0 && stop_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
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
        ordinary();
        session();
        rejects();
        topology_cases();
        ownership_and_atomicity();
        same_material_overlay();
        history_snapshot_budget();
        unmarked_targets();
        std::cout << "Vector Polyline Paint contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
