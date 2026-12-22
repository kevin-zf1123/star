#include "retas/polyline_tool.hpp"
#include "native_storage_fixture.hpp"
#include "retas/shape_tool.hpp"
#include "retas/fill.hpp"
#include <bit>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>
namespace {
using namespace retas;
int checks{};
long fail_after = -1, stop_after = -1;
std::stop_source* allocation_stop{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
PolylineToolSettings settings() {
    PolylineToolSettings s;
    s.pen_width_px = 2;
    s.pen_color = 0xffff00000000ffffull;
    return s;
}
constexpr std::array<PolylineRawPoint, 4> square{{{64, 64}, {320, 64}, {320, 320}, {64, 320}}};
constexpr std::array<PolylineRawPoint, 3> elbow{{{64, 64}, {192, 64}, {192, 192}}};
DocumentData fixture(int depth = 32) {
    auto d = make_document(25, 25, depth);
    d.layers[0].common.flags[2] = d.active_plane()->common.flags[2] = 1;
    d.active_plane()->pixels_changed = false;
    return d;
}
Bytes state(const DocumentData& data) {
    Writer w;
    w.section(encode_cel(data));
    for (const auto& [p, t] : data.active_plane()->raster->tiles) {
        w.i32(p.x);
        w.i32(p.y);
        w.section(*t);
    }
    return std::move(w.data);
}
void append(PolylineToolSession& s, std::span<const PolylineRawPoint> points) {
    for (auto p : points)
        check(s.append_raw_point(p).accepted, "materialized raw node accepted");
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after >= 0 && fail_after-- == 0)
        throw std::bad_alloc();
    if (stop_after >= 0 && stop_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    using namespace retas;
    try {
        {
            const auto d = PolylineToolSettings{};
            check(!d.curve && !d.close_shape && d.create_line && !d.create_fill && !d.magnet_on && !d.angle_lock &&
                      d.magnet_power == 2 && d.pen_color == 0xffff000000000000ull && d.fill_color == d.pen_color &&
                      d.pen_width_mm == .5 && d.pen_width_px == 5,
                  "all11 retained native PLLN setting defaults");
            auto s = settings();
            s.pen_width_px = 2;
            const auto open = polyline_outline_contour(s, elbow, 144, false);
            const auto& g = open.geometry;
            check(g.archive.vertices.size() == 3 && g.archive.models.size() == 2 &&
                      g.archive.lines[0].value.members.size() == 2 && open.profiles.size() == 2,
                  "open PLLN points emit N-1 native Model15 edges with shared adjacent identities");
            for (std::size_t i = 0; i < 2; ++i) {
                const auto& span = g.strokes[0].spans[i];
                check(span.start == VectorPoint{double(elbow[i].x), double(elbow[i].y)} &&
                          span.end == VectorPoint{double(elbow[i + 1].x), double(elbow[i + 1].y)} &&
                          span.control == (i ? VectorPoint{192, 128} : VectorPoint{128, 64}) && span.linear &&
                          span.fixed_width && span.half_width == 16 && span.round_start == (i == 0) &&
                          span.round_end == (i == 1) && g.archive.models[i].value.flags == 15 &&
                          g.archive.lines[0].value.members[i].selector == 1 &&
                          g.archive.subcurves[i].value.vertex_a == int(i) &&
                          g.archive.subcurves[i].value.vertex_b == int(i + 1),
                      "native straight open edges preserve midpointSAR, member order and endpoint-only round flags");
            }
            check(!open.profiles[0].start && !open.profiles[1].end, "open input has no duplicate-first seam profiles");
            const auto& incoming = *open.profiles[0].end;
            const auto& outgoing = *open.profiles[1].start;
            // Independent rectangle corner CP11 table translated from(320,64)
            // to(192,64), halfwidth16 and retained corner width15.9375.
            check(incoming.first_kind == 3 && incoming.second_kind == 0 && incoming.point0 == VectorPoint{207, 48} &&
                      incoming.point2 == VectorPoint{192, 79} && outgoing.first_kind == 0 &&
                      outgoing.second_kind == 3 && outgoing.point0 == VectorPoint{176, 64} &&
                      outgoing.point2 == VectorPoint{207, 48},
                  "openL native interior profile matches independently translated rectangle corner");
            s.close_shape = 1;
            const auto closed = polyline_outline_contour(s, square, 144, false);
            check(closed.geometry.archive.vertices.size() == 5 && closed.geometry.archive.models.size() == 4 &&
                      closed.geometry.archive.vertices[0].index != closed.geometry.archive.vertices[4].index &&
                      closed.geometry.archive.vertices[0].value.x == closed.geometry.archive.vertices[4].value.x &&
                      closed.geometry.archive.subcurves[3].value.vertex_b == 4,
                  "CloseShape emits closing edge and separate coordinate-equal first vertex identity");
            const auto& first = *closed.profiles[0].start;
            const auto& last = *closed.profiles[3].end;
            check(first.first_kind == 1 && first.second_kind == 3 && first.point0 == VectorPoint{79, 79} &&
                      first.middle == VectorPoint{64, 64} && first.point2 == VectorPoint{48, 48} &&
                      std::bit_cast<std::uint32_t>(first.first_trim) == 0x3d7effff && last.first_kind == 3 &&
                      last.second_kind == 1 && last.point0 == VectorPoint{48, 48} &&
                      last.point2 == VectorPoint{79, 79} &&
                      std::bit_cast<std::uint32_t>(last.second_trim) == 0x3f701000 &&
                      closed.geometry.archive.models[0].value.flags == 31 &&
                      closed.geometry.archive.models[3].value.flags == 47,
                  "closed PLLN retains independent source rectangle seam descriptor fields and exact trims");
            auto metric = s;
            metric.pen_width_mm = 25.4 / 144;
            metric.pen_width_px = 99;
            check(polyline_outline_contour(metric, square, 144, true).geometry.strokes[0].spans[0].half_width == 8,
                  "sameDPI native physical width projects into rawhalfwidth without radius rounding");
            const std::array<PolylineRawPoint, 2> negative{{{-3, -3}, {-1, -1}}};
            s.close_shape = 0;
            check(polyline_outline_contour(s, negative, 144, false).geometry.strokes[0].spans[0].control ==
                      VectorPoint{-2, -2},
                  "signed raw midpoint preserves arithmetic right shift");
        }
        for (int depth : {32, 64})
            for (bool closed : {false, true}) {
                auto s = settings();
                s.close_shape = closed;
                s.pen_color = 0xffffabcd789a1234ull;
                const auto points =
                    closed ? std::span<const PolylineRawPoint>(square) : std::span<const PolylineRawPoint>(elbow);
                Document doc(fixture(depth));
                const auto original = *doc.data.active_plane()->raster;
                const auto before = state(doc.data);
                PolylineToolSession session(doc, s, false);
                append(session, points);
                check(session.active() && state(doc.data) == before && !doc.can_undo() && !doc.modified(),
                      "raw pointlist sessions remain transient until native commit");
                s.pen_color = 0;
                s.close_shape = !closed;
                const auto result = session.finish();
                const auto raster = *doc.data.active_plane()->raster;
                check(result.performed && result.changed_pixels && session.finished() && session.points().empty() &&
                          doc.can_undo() && doc.modified(),
                      "true PLLN Session publishes real native contours once and clears point capture");
                check(
                    raster.pixel(8, 4) == Pixel{0x1212, 0x7878, 0xabab, 65535} && raster.pixel(8, 8) == Pixel{},
                    "native horizontal AA2 midpoint matches independent two-pixel full-coverage pigment literal and leaves interior untouched");
                std::size_t changed{};
                for (int y = 0; y < 25; ++y)
                    for (int x = 0; x < 25; ++x)
                        changed += raster.pixel(x, y) != original.pixel(x, y);
                check(result.changed_pixels == changed && result.document_damage == result.dirty,
                      "PLLN atomic publication counts exact final delta and damage");
                doc.undo();
                check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->same_pixels(original),
                      "oneUndo restores entire open or closed native path");
                doc.redo();
                check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(raster),
                      "oneRedo restores all native path edges and profiles");
                const auto file =
                    std::filesystem::temp_directory_path() /
                    ("paintman-polyline-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                doc.save(file);
                const auto reopened = decode_cel(read_file(file));
                std::filesystem::remove(file);
                check(reopened.active_plane()->raster->same_pixels(raster),
                      "CEL save/reopen retains actual PLLN raster without transient nodes/models/history");
                auto painted = fixture(depth);
                painted.active_plane()->raster->set_pixel(8, 4, Pixel::rgba8(0, 0, 255));
                auto red = settings();
                red.close_shape = closed;
                red.pen_color = 0x80ff00000000ffffull;
                const auto mixed = apply_polyline_outline(painted, red, points, false);
                check(mixed.performed && painted.active_plane()->raster->pixel(8, 4) ==
                                             (depth == 32 ? Pixel::rgba8(128, 0, 127) : Pixel{32896, 0, 32639, 65535}),
                      "PLLN native CommonCopy3 Blend reaches independent partial-alpha painted-target literal");
                Document masked(fixture(depth));
                masked.data.layers[0].common.x = 30;
                masked.data.layers[0].common.y = -7;
                masked.data.active_plane()->common.x = 999;
                auto mask = std::make_shared<BinaryMask>(27, 27);
                for (int y = 1; y < 26; ++y)
                    for (int x = 1; x < 26; ++x)
                        mask->set(x, y);
                mask->set(9, 5, false);
                masked.set_region_selection({SelectionLayerState::Mask, {1, 1, 25, 25}, {29, -8}, mask, {27, 27}});
                PolylineToolSession selected(masked, red, false);
                append(selected, points);
                const auto clipped = selected.finish();
                check(
                    clipped.performed && masked.data.active_plane()->raster->pixel(8, 4) == Pixel{} &&
                        clipped.document_damage.x == clipped.dirty.x + 30 &&
                        clipped.document_damage.y == clipped.dirty.y - 7,
                    "normal PLLN final writes honor selection holes and owner origin while ignoring plane metadata offsets");
                masked.undo();
                check(!masked.can_undo() && masked.region_selection.mask == mask,
                      "single PLLN undo preserves selection outside raster history");
            }
        {
            Document doc(fixture());
            PolylineToolSession session(doc, settings(), false);
            append(session, elbow);
            check(session.append_raw_point(elbow.back()).accepted && session.points().size() == 3,
                  "repeated normalized raw node changes no stored pointlist");
            check(session.escape().accepted && session.points().size() == 2 && session.escape().accepted &&
                      session.points().size() == 1 && !doc.can_undo(),
                  "Escape removes only last node while multiple points remain");
            check(session.escape().handled && session.finished() && session.points().empty() && !doc.modified(),
                  "Escape at one point cancels and releases capture");
            PolylineToolSession empty(doc, settings(), false);
            check(empty.finish().handled && !doc.can_undo() && empty.finished(),
                  "Enter with fewer than2 materialized nodes is a clean no-op");
            for (bool closed : {false, true}) {
                auto s = settings();
                s.close_shape = closed;
                PolylineToolSession near(doc, s, false);
                append(near, square);
                check(!near.finish_near_start({193, 64}).performed && !near.finished() && near.points().size() == 4,
                      "near-first input termination uses exact8pixel threshold in normalized identity-view slice");
                check(near.finish_near_start({192, 64}).performed && near.finished() && near.points().empty(),
                      "near-first termination finishes without appending its probe or changing CloseShape");
                doc.undo();
            }
        }
        for (int invalid = 0; invalid < 10; ++invalid) {
            auto s = settings();
            std::vector<PolylineRawPoint> points(elbow.begin(), elbow.end());
            switch (invalid) {
            case 0:
                s.pen_width_px = -1;
                break;
            case 1:
                s.create_fill = 1;
                break;
            case 2:
                s.create_line = 0;
                break;
            case 3:
                s.magnet_on = 1;
                break;
            case 4:
                s.angle_lock = 1;
                break;
            case 5:
                s.pen_width_px = 0;
                break;
            case 6:
                points[1] = points[0];
                break;
            case 7:
                points[0].x = std::numeric_limits<int>::max();
                break;
            case 8:
                points.resize(1);
                break;
            case 9:
                s.close_shape = 1;
                points.push_back(points.front());
                break;
            }
            auto data = fixture();
            const auto before = state(data);
            const auto tiles = data.active_plane()->raster->tiles;
            const auto result = apply_polyline_outline(data, s, points, false);
            check(!result.handled && !result.performed && !result.error.empty() && state(data) == before &&
                      data.active_plane()->raster->tiles == tiles && !data.active_plane()->pixels_changed,
                  "unsupported PLLN settings/geometry explicitly reject with immutable source pixels and COW storage");
        }
        {
            Document doc(fixture());
            PolylineToolSession one(doc, settings(), false);
            check(one.append_raw_point(elbow[0]).accepted, "single raw node captured");
            const auto before = state(doc.data);
            const auto generation = doc.state_generation();
            const auto probe = one.finish_near_start(elbow[0]);
            check(probe.handled && !probe.performed && !one.finished() && one.active() && one.points().size() == 1 &&
                      state(doc.data) == before && doc.state_generation() == generation && !doc.can_undo(),
                  "single exact-point near-start probe preserves editable capture instead of ending input");
            check(
                one.append_raw_point(elbow[1]).accepted && one.points().size() == 2 && one.finish().performed &&
                    doc.can_undo(),
                "single-point probe leaves session capable of appending second node and committing real native pixels");
            doc.undo();
            check(!doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "single-point probe regression owns only one eventual history item");
            PolylineToolSession same_last(doc, settings(), false);
            append(same_last, std::span<const PolylineRawPoint>(elbow).first(2));
            check(same_last.finish_near_start(elbow[1]).handled && !same_last.finished() &&
                      same_last.points().size() == 2 && !doc.can_undo(),
                  "two-node unchanged-last-point probe precedes native near-first termination");
            same_last.cancel();
            // Last point is within8pixels of first, so this protects branch order
            // rather than merely using a duplicate point outside the threshold.
            const std::array<PolylineRawPoint, 2> close{{{64, 64}, {128, 64}}};
            PolylineToolSession near_last(doc, settings(), false);
            append(near_last, close);
            check(near_last.finish_near_start(close[1]).handled && !near_last.finished() &&
                      near_last.points().size() == 2 && !doc.can_undo(),
                  "unchanged near-first last point remains preview without automatic termination");
            near_last.cancel();
        }
        {
            const std::array<PolylineRawPoint, 5> explicit_loop{{{64, 64}, {320, 64}, {320, 320}, {64, 320}, {64, 64}}};
            auto open = settings();
            auto close = open;
            close.close_shape = 1;
            const auto a = polyline_outline_contour(open, explicit_loop, 144, false),
                       b = polyline_outline_contour(close, square, 144, false);
            check(a.geometry.archive.vertices.size() == 5 && a.geometry.archive.models.size() == 4 &&
                      a.geometry.archive.models.front().value.flags == 31 &&
                      a.geometry.archive.models.back().value.flags == 47,
                  "coordinate-closed open raw input receives native seam finalizer without an additional edge");
            const auto same = [](const VectorEndpointProfile& x, const VectorEndpointProfile& y) {
                return x.first_kind == y.first_kind && x.second_kind == y.second_kind && x.point0 == y.point0 &&
                       x.control0 == y.control0 && x.middle == y.middle && x.control1 == y.control1 &&
                       x.point2 == y.point2 && x.first_trim == y.first_trim && x.second_trim == y.second_trim;
            };
            check(a.profiles.front().start && b.profiles.front().start && a.profiles.back().end &&
                      b.profiles.back().end && same(*a.profiles.front().start, *b.profiles.front().start) &&
                      same(*a.profiles.back().end, *b.profiles.back().end),
                  "native5B4470 depends on endpoint coordinates independently of CloseShape setting");
            for (int depth : {32, 64}) {
                Document direct(fixture(depth)), closed(fixture(depth));
                PolylineToolSession raw(direct, open, false), configured(closed, close, false);
                append(raw, explicit_loop);
                append(configured, square);
                check(
                    raw.finish().performed && configured.finish().performed &&
                        direct.data.active_plane()->raster->same_pixels(*closed.data.active_plane()->raster),
                    "actual raw point Session preserves coordinate seam profiles and matches equivalent CloseShape raster");
                direct.undo();
                check(!direct.can_undo() && direct.data.active_plane()->raster->tiles.empty(),
                      "coordinate-closed open Session publishes exactly one reversible raster operation");
            }
        }
        for (int unsupported : {0, 1}) {
            Document doc(fixture());
            auto s = settings();
            if (unsupported == 0)
                s.magnet_on = 1;
            else
                s.angle_lock = 1;
            const auto before = state(doc.data);
            bool rejected{};
            try {
                PolylineToolSession session(doc, s, false);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && state(doc.data) == before && !doc.can_undo() && !doc.modified(),
                  "unsupported PLLN constraints reject before storing points/history");
        }
        for (int mutation = 0; mutation < 5; ++mutation) {
            Document doc(fixture());
            PolylineToolSession session(doc, settings(), false);
            append(session, elbow);
            switch (mutation) {
            case 0:
                doc.transact("other",
                             [](auto& d) { d.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0)); });
                break;
            case 1:
                doc.data.layers[0].common.x = 1;
                break;
            case 2:
                doc.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
                break;
            case 3:
                doc.set_region_selection(rectangle_selection({1, 1, 3, 3}));
                break;
            case 4:
                doc.data.active_plane()->common.opacity_mode = 5;
                break;
            }
            const auto before = state(doc.data);
            const auto generation = doc.state_generation();
            const auto undo = doc.can_undo();
            const auto result = session.finish();
            check(result.stale && !result.performed && session.finished() && session.points().empty() &&
                      state(doc.data) == before && doc.state_generation() == generation && doc.can_undo() == undo,
                  "stale PLLN target/mask/epoch rejects without destroying newer state");
        }
        for (bool closed : {false, true}) {
            auto s = settings();
            s.close_shape = closed;
            const auto points =
                closed ? std::span<const PolylineRawPoint>(square) : std::span<const PolylineRawPoint>(elbow);
            bool success{};
            int faults{};
            for (long n = 0; n < 2500 && !success; ++n) {
                Document doc(fixture());
                PolylineToolSession session(doc, s, false);
                append(session, points);
                const auto before = state(doc.data);
                const auto tiles = doc.data.active_plane()->raster->tiles;
                const auto generation = doc.state_generation();
                PolylineToolResult output;
                fail_after = n;
                try {
                    output = session.finish();
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                }
                fail_after = -1;
                success = output.performed;
                if (!success) {
                    ++faults;
                    check(state(doc.data) == before && doc.data.active_plane()->raster->tiles == tiles &&
                              doc.state_generation() == generation && !doc.can_undo() && !doc.modified(),
                          "PLLN builder/render/COW/history allocation faults preserve full ledger");
                }
                check(session.finished() && session.points().empty(),
                      "PLLN allocation failure or successful terminal publication releases all point capture");
            }
            check(success && faults > 30, "PLLN allocation sweep reaches real transactional publication");
            success = false;
            int cancellations{};
            for (long n = 0; n < 2500 && !success; ++n) {
                Document doc(fixture());
                PolylineToolSession session(doc, s, false);
                append(session, points);
                const auto before = state(doc.data);
                std::stop_source stop;
                allocation_stop = &stop;
                stop_after = n;
                const auto output = session.finish(stop.get_token());
                stop_after = -1;
                allocation_stop = nullptr;
                if (stop.stop_requested()) {
                    ++cancellations;
                    check(output.cancelled && !output.performed && session.finished() && session.points().empty() &&
                              state(doc.data) == before && !doc.can_undo() && !doc.modified(),
                          "PLLN cancellation during native geometry/render/history staging is atomic");
                } else
                    success = output.performed;
            }
            check(success && cancellations > 30,
                  "PLLN cancellation sweep reaches successful publication after every allocation boundary");
        }
        {
            Document doc(fixture());
            PolylineToolSession session(doc, settings(), false);
            const auto before = state(doc.data);
            fail_after = 0;
            const auto result = session.append_raw_point(elbow[0]);
            fail_after = -1;
            check(!result.accepted && session.finished() && session.points().empty() && state(doc.data) == before &&
                      !doc.can_undo(),
                  "point append allocation failure cancels without any pixel or history mutation");
            PolylineToolSession cancelled(doc, settings(), false);
            std::stop_source stop;
            stop.request_stop();
            check(cancelled.append_raw_point(elbow[0], stop.get_token()).cancelled && cancelled.finished() &&
                      !doc.can_undo(),
                  "pre-cancelled raw node append releases captured target");
        }
        {
            const std::array<PolylineRawPoint, 16> round{{{192, 65},
                                                          {240, 74},
                                                          {282, 102},
                                                          {310, 144},
                                                          {320, 192},
                                                          {310, 240},
                                                          {282, 282},
                                                          {240, 310},
                                                          {192, 319},
                                                          {144, 310},
                                                          {102, 282},
                                                          {74, 240},
                                                          {65, 192},
                                                          {74, 144},
                                                          {102, 102},
                                                          {144, 74}}};
            auto s = settings();
            s.close_shape = 1;
            const auto contour = polyline_outline_contour(s, round, 144, false);
            const auto& p = *contour.profiles[0].end;
            const auto& q = *contour.profiles[1].start;
            check(
                contour.geometry.archive.models.size() == 16 && p.first_kind == 2 && p.second_kind == 0 &&
                    p.point0 == VectorPoint{242, 58} && p.control0 == VectorPoint{244, 58} &&
                    p.middle == VectorPoint{246, 59} && p.point2 == VectorPoint{237, 89} && q.first_kind == 0 &&
                    q.second_kind == 2 && q.point0 == VectorPoint{231, 87} && q.control1 == VectorPoint{247, 59} &&
                    q.point2 == VectorPoint{248, 60},
                "PLLN raw16-node contour reaches independently recovered CP11 kind2 controls rather than generic polyline painting");
            for (int depth : {32, 64}) {
                Document doc(fixture(depth));
                PolylineToolSession session(doc, s, false);
                append(session, round);
                check(
                    session.finish().performed &&
                        doc.data.active_plane()->raster->pixel(19, 12) == Pixel::rgba8(255, 0, 0) &&
                        doc.data.active_plane()->raster->pixel(12, 12) == Pixel{},
                    "real rounded PLLN production renderer reaches source-derived opaque cardinal pixel at both depths");
                doc.undo();
                check(!doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                      "rounded PLLN remains one history operation");
                auto shifted = round;
                for (auto& point : shifted)
                    point.x += 3808;
                auto cross = make_document(280, 25, depth);
                cross.layers[0].common.flags[2] = cross.active_plane()->common.flags[2] = 1;
                check(apply_polyline_outline(cross, s, shifted, false).performed &&
                          cross.active_plane()->raster->pixel(257, 12) == Pixel::rgba8(255, 0, 0),
                      "raw rounded PLLN crosses physical tile boundary using source-derived endpoint profiles");
            }
        }
        {
            auto data = make_document(25, 25, 32, 72);
            data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
            auto s = settings();
            s.pen_width_mm = .5;
            const auto before = state(data);
            const auto thin = apply_polyline_outline(data, s, elbow, true);
            check(thin.handled && thin.performed &&
                      data.active_plane()->raster->pixel(8, 4) == Pixel::rgba8(255, 0, 0) && state(data) != before,
                  "native physical fullwidth1.417 at72DPI reaches direct integer-mask thin raster path");
            std::vector<PolylineRawPoint> excessive(100002, {64, 64});
            auto normal = fixture();
            check(!apply_polyline_outline(normal, settings(), excessive, false).handled &&
                      normal.active_plane()->raster->tiles.empty(),
                  "a path made of identical points cannot form an outline");
            auto huge = settings();
            huge.pen_width_px = 8192;
            auto resource = make_document(512, 512, 64);
            resource.layers[0].common.flags[2] = resource.active_plane()->common.flags[2] = 1;
            // The original block-center test rejects the endpoints of these
            // short spans. A covering span instead projects onto its interior.
            const auto corners = apply_polyline_outline(resource, huge, square, false);
            check(corners.handled && !corners.performed && corners.error.empty() &&
                      resource.active_plane()->raster->tiles.empty(),
                  "off-block outlines with endpoint-only projections leave the drawing alone");
            const std::array<PolylineRawPoint, 2> covering{{{-1024, 4096}, {9216, 4096}}};
            const auto wide = apply_polyline_outline(resource, huge, covering, false);
            check(wide.handled && wide.performed && wide.error.empty() &&
                      resource.active_plane()->raster->pixel(255, 255).a &&
                      resource.active_plane()->raster->pixel(511, 511).a,
                  "covering span projects to the interior on every block");
            auto exact = make_document(16000, 16000, 64);
            exact.layers[0].common.flags[2] = exact.active_plane()->common.flags[2] = 1;
            exact.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto backing = exact.active_plane()->raster->tiles.begin()->second;
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    exact.active_plane()->raster->tiles[{x, y}] = backing;
            exact.active_plane()->pixels_changed = false;
            Document guarded(std::move(exact));
            const auto tiles = guarded.data.active_plane()->raster->tiles;
            const auto generation = guarded.state_generation();
            const std::array<PolylineRawPoint, 2> distant{{{185600, 185600}, {198400, 185600}}};
            PolylineToolSession operation(guarded, settings(), false);
            append(operation, distant);
            const auto output = operation.finish();
            check(output.performed && output.error.empty() &&
                      guarded.data.active_plane()->raster->pixel(11601, 11600).a &&
                      guarded.state_generation() != generation && guarded.can_undo() && guarded.modified() &&
                      operation.finished() && operation.points().empty(),
                  "distant stroke adds a tile on a shared sparse drawing");
            guarded.undo();
            check(guarded.data.active_plane()->raster->tiles == tiles, "undo restores original aliased tiles");
        }
        for (int depth : {32, 64}) {
            auto s = settings();
            s.pen_width_px = 1;
            s.pen_color = 0x7807560534031201ull;
            Document doc(fixture(depth));
            doc.data.active_plane()->raster->set_pixel(8, 4, Pixel::rgba8(0, 0, 255));
            doc.data.active_plane()->pixels_changed = false;
            const auto original = *doc.data.active_plane()->raster;
            PolylineToolSession operation(doc, s, false);
            append(operation, elbow);
            const auto output = operation.finish();
            const auto painted = *doc.data.active_plane()->raster;
            const Pixel ink =
                depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            for (int y = 0; y < 25; ++y)
                for (int x = 0; x < 25; ++x) {
                    const bool on = (y == 4 && x >= 4 && x <= 12) || (x == 12 && y >= 4 && y <= 12);
                    check(painted.pixel(x, y) == (on ? ink : Pixel{}),
                          "thin PLLN openL directly copies independent17point integer centerline mask");
                }
            check(output.performed && output.changed_pixels == 17 && output.dirty == Rect{4, 4, 9, 9} && doc.can_undo(),
                  "thin raw pointlist Session publishes exact counter and damage in one history item");
            doc.undo();
            check(!doc.can_undo() && doc.data.active_plane()->raster->same_pixels(original),
                  "thin PLLN one Undo restores painted target");
            doc.redo();
            check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(painted),
                  "thin PLLN one Redo restores raw-word direct copy");
            const auto file = std::filesystem::temp_directory_path() /
                              ("paintman-thin-polyline-" +
                               std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
            doc.save(file);
            const auto reopened = decode_cel(read_file(file));
            std::filesystem::remove(file);
            check(reopened.active_plane()->raster->same_pixels(painted),
                  "thin PLLN CEL save/reopen preserves actual direct-copy raster");
            Document hidden(fixture(depth));
            hidden.data.active_plane()->raster->set_pixel(0, 0,
                                                          depth == 32 ? Pixel::rgba8(1, 2, 3, 0) : Pixel{1, 2, 3, 0});
            hidden.data.active_plane()->pixels_changed = false;
            const auto prior = *hidden.data.active_plane()->raster;
            auto mask = std::make_shared<BinaryMask>(25, 25);
            hidden.set_region_selection({SelectionLayerState::Mask, {0, 0, 25, 25}, {}, mask, {25, 25}});
            auto zero = s;
            zero.pen_color = 0x0000560534031201ull;
            PolylineToolSession optimize(hidden, zero, false);
            append(optimize, elbow);
            const auto removed = optimize.finish();
            check(removed.performed && removed.changed_pixels == 1 && removed.dirty == Rect{0, 0, 1, 1} &&
                      hidden.data.active_plane()->raster->tiles.empty(),
                  "thin PLLN empty mask still applies whole alpha-zero tile Optimize and reports latentRGB deletion");
            hidden.undo();
            check(!hidden.can_undo() && hidden.data.active_plane()->raster->same_pixels(prior) &&
                      hidden.region_selection.mask == mask,
                  "thin PLLN cleanup participates in one Undo with mask ownership preserved");
            auto blank = fixture(depth);
            zero.pen_color = 0x0001000300020001ull;
            const auto almost = apply_polyline_outline(blank, zero, elbow, false);
            check(depth == 32 ? (!almost.performed && blank.active_plane()->raster->tiles.empty())
                              : (almost.performed && blank.active_plane()->raster->pixel(8, 4) == Pixel{1, 2, 3, 1}),
                  "native thin32 samples alpha highbyte while64 preserves alphaWord1 and all low-word pigment lanes");
            Document stale(fixture(depth));
            PolylineToolSession capture(stale, s, false);
            append(capture, elbow);
            stale.set_region_selection(rectangle_selection({1, 1, 3, 3}));
            const auto newer = state(stale.data);
            check(capture.finish().stale && capture.finished() && state(stale.data) == newer && !stale.can_undo(),
                  "thin PLLN refuses changed captured selection without publishing source pixels");
            for (bool cancellation : {false, true}) {
                bool success{};
                int interrupted{};
                for (long n = 0; n < 1000 && !success; ++n) {
                    Document safe(fixture(depth));
                    PolylineToolSession session(safe, s, false);
                    append(session, elbow);
                    const auto before = state(safe.data);
                    const auto tiles = safe.data.active_plane()->raster->tiles;
                    const auto generation = safe.state_generation();
                    PolylineToolResult result;
                    std::stop_source stop;
                    if (cancellation) {
                        allocation_stop = &stop;
                        stop_after = n;
                    } else
                        fail_after = n;
                    try {
                        result = session.finish(stop.get_token());
                    } catch (const std::bad_alloc&) {
                    }
                    fail_after = stop_after = -1;
                    allocation_stop = nullptr;
                    success = result.performed;
                    if (!success) {
                        ++interrupted;
                        check(state(safe.data) == before && safe.data.active_plane()->raster->tiles == tiles &&
                                  safe.state_generation() == generation && !safe.can_undo() && !safe.modified(),
                              "thin mask/directcopy/COW/history interruption preserves original ledger atomically");
                    }
                    if (stop.stop_requested())
                        check(result.cancelled && !result.performed,
                              "thin backend stop exception keeps frontend public cancellation classification");
                    check(session.finished() && session.points().empty(),
                          "thin transactional terminal paths release all captured raw nodes");
                }
                check(success && interrupted > 10,
                      "thin allocation and cancellation sweeps reach actual successful publication");
            }
        }
        for (int depth : {32, 64})
            for (bool padding : {false, true})
                for (bool selected : {false, true}) {
                    auto data = fixture(depth);
                    data.active_plane()->raster->set_pixel(0, 0, Pixel{});
                    if (padding) {
                        auto& bytes = *data.active_plane()->raster->tiles.at({0, 0});
                        bytes[(std::size_t(255) * 256 + 255) * std::size_t(depth / 8) + std::size_t(depth / 8) - 1] =
                            255;
                    }
                    data.active_plane()->specific = retas_test::raw_offscreen(*data.active_plane()->raster);
                    data.active_plane()->pixels_changed = false;
                    if (padding)
                        check(
                            decode_cel(encode_cel(data)).active_plane()->raster->tiles.empty(),
                            "PLLN canonical Save removes padding-only backing independently of the drawing operation");
                    Document doc(data);
                    std::shared_ptr<BinaryMask> mask;
                    if (selected) {
                        mask = std::make_shared<BinaryMask>(25, 25);
                        doc.set_region_selection({SelectionLayerState::Mask, {0, 0, 25, 25}, {}, mask, {25, 25}});
                    }
                    const auto original = doc.data.active_plane()->raster->tiles;
                    const auto generation = doc.state_generation();
                    auto s = settings();
                    s.pen_width_px = 1;
                    s.pen_color = 0x0000ffffffffffffull;
                    const auto selection = selected ? project_selection(doc.region_selection, {}, 25, 25)
                                                    : std::optional<RasterSelection>{};
                    auto raw = data;
                    const auto direct = apply_polyline_outline(raw, s, elbow, false, selection);
                    check(
                        direct.performed && !direct.changed_pixels && direct.dirty == Rect{0, 0, 25, 25} &&
                            raw.active_plane()->raster->tiles.empty() && data.active_plane()->raster->tiles == original,
                        "raw thin PLLN publishes physical Optimize topology change while logical pixels and shared source remain unchanged");
                    PolylineToolSession session(doc, s, false);
                    append(session, elbow);
                    const auto result = session.finish();
                    check(
                        result.performed && !result.changed_pixels && result.dirty == Rect{0, 0, 25, 25} &&
                            result.document_damage == result.dirty && doc.data.active_plane()->raster->tiles.empty() &&
                            doc.data.active_plane()->pixels_changed && doc.can_undo() && doc.modified() &&
                            doc.state_generation() > generation,
                        "PLLN canonical empty and edge-padding tile deletion own storage history with zero logical changed pixels");
                    doc.undo();
                    check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->tiles == original,
                          "PLLN one Undo restores exact physical tile presence and padding");
                    doc.redo();
                    check(!doc.can_redo() && doc.data.active_plane()->raster->tiles.empty() &&
                              (!selected || doc.region_selection.mask == mask),
                          "PLLN one Redo replays native tile deletion and retains selection carrier");
                    const auto file =
                        std::filesystem::temp_directory_path() /
                        ("paintman-thin-storage-polyline-" +
                         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                    doc.save(file);
                    const auto reopened = decode_cel(read_file(file));
                    std::filesystem::remove(file);
                    check(reopened.active_plane()->raster->tiles.empty(),
                          "PLLN storage-only native Optimize persists physical absence through CEL save/reopen");
                    PolylineToolSession again(doc, s, false);
                    append(again, elbow);
                    const auto saved_generation = doc.state_generation();
                    const auto noop = again.finish();
                    check(noop.handled && !noop.performed && !noop.changed_pixels && noop.dirty == Rect{} &&
                              doc.state_generation() == saved_generation && !doc.modified(),
                          "absent native PLLN storage remains a no-op without another modification/history item");
                }
        for (int depth : {32, 64}) {
            Document doc(fixture(depth));
            doc.data.active_plane()->raster->set_pixel(0, 0, Pixel{});
            const auto original = doc.data.active_plane()->raster->tiles;
            auto s = settings();
            s.pen_color = 0x0000ffffffffffffull;
            PolylineToolSession session(doc, s, false);
            append(session, elbow);
            const auto generation = doc.state_generation();
            const auto noop = session.finish();
            check(noop.handled && !noop.performed && !noop.changed_pixels && noop.dirty == Rect{} &&
                      doc.data.active_plane()->raster->tiles == original && doc.state_generation() == generation &&
                      !doc.can_undo() && !doc.modified(),
                  "ordinary AA2 transparent PLLN no-op preserves existing physical storage and creates no history");
        }
        {
            // Independent native55B4E0/5BA580/5923D0 triples: the original
            // point chords are normalized into one Model2, never Model15 edges.
            struct Triple {
                VectorPoint a, c, e;
            };
            const std::array<Triple, 6> open{{{{64, 64}, {96, 64}, {128, 64}},
                                              {{128, 64}, {144, 64}, {156, 68}},
                                              {{156, 68}, {168, 72}, {176, 80}},
                                              {{176, 80}, {184, 88}, {188, 100}},
                                              {{188, 100}, {192, 112}, {192, 128}},
                                              {{192, 128}, {192, 160}, {192, 192}}}};
            const std::array<PolylineRawPoint, 4> loop{{{64, 64}, {192, 64}, {192, 192}, {64, 192}}};
            const std::array<Triple, 16> closed{{{{128, 64}, {144, 64}, {156, 68}},
                                                 {{156, 68}, {168, 72}, {176, 80}},
                                                 {{176, 80}, {184, 88}, {188, 100}},
                                                 {{188, 100}, {192, 112}, {192, 128}},
                                                 {{192, 128}, {192, 144}, {188, 156}},
                                                 {{188, 156}, {184, 168}, {176, 176}},
                                                 {{176, 176}, {168, 184}, {156, 188}},
                                                 {{156, 188}, {144, 192}, {128, 192}},
                                                 {{128, 192}, {112, 192}, {100, 188}},
                                                 {{100, 188}, {88, 184}, {80, 176}},
                                                 {{80, 176}, {72, 168}, {68, 156}},
                                                 {{68, 156}, {64, 144}, {64, 128}},
                                                 {{64, 128}, {64, 112}, {68, 100}},
                                                 {{68, 100}, {72, 88}, {80, 80}},
                                                 {{80, 80}, {88, 72}, {100, 68}},
                                                 {{100, 68}, {112, 64}, {128, 64}}}};
            for (bool close : {false, true}) {
                auto s = settings();
                s.curve = 1;
                s.close_shape = close;
                const auto g = polyline_outline_contour(
                    s, close ? std::span<const PolylineRawPoint>(loop) : std::span<const PolylineRawPoint>(elbow), 144,
                    false);
                const auto expected = close ? std::span<const Triple>(closed) : std::span<const Triple>(open);
                const auto& spans = g.geometry.strokes[0].spans;
                check(
                    spans.size() == expected.size() && g.geometry.archive.models.size() == 1 &&
                        g.geometry.archive.models[0].value.flags == 2 && g.profiles.empty() &&
                        g.geometry.archive.lines[0].value.members.size() == 1 &&
                        g.geometry.archive.lines[0].value.members[0].selector == 1 &&
                        g.geometry.archive.vertices.size() == spans.size() + 1,
                    "PLLN Curve producer adapts exact native one-Model2 graph without linear joins or lost tuple fields");
                for (std::size_t i = 0; i < spans.size(); ++i) {
                    const auto& span = spans[i];
                    check(
                        span.start == expected[i].a && span.control == expected[i].c && span.end == expected[i].e &&
                            span.fixed_width && span.half_width == 16 && span.round_start == (i == 0) &&
                            span.round_end == (i + 1 == spans.size()) && span.model_index == 0 &&
                            span.subcurve_index == int(i) && g.geometry.archive.subcurves[i].value.model == 0 &&
                            g.geometry.archive.subcurves[i].value.vertex_a == int(i) &&
                            g.geometry.archive.subcurves[i].value.vertex_b == int(i + 1),
                        "PLLN Curve public contour retains every independently derived normalized triple, Model identity and outer cap");
                }
                if (close)
                    check(
                        g.geometry.archive.vertices.front().index != g.geometry.archive.vertices.back().index &&
                            spans.front().start == spans.back().end,
                        "closed Curve preserves distinct coordinate-equal midpoint ends without invoking linear seam finalization");
            }
        }
        for (int depth : {32, 64})
            for (bool thin : {false, true}) {
                auto s = settings();
                s.curve = 1;
                s.pen_width_px = thin ? 1 : 2;
                s.pen_color = 0xffffabcd789a1234ull;
                auto data = fixture(depth);
                data.active_plane()->raster->set_pixel(0, 0,
                                                       depth == 64 ? Pixel{1, 2, 3, 4} : Pixel::rgba8(1, 2, 3, 4));
                data.layers.push_back(data.layers[0]);
                data.layers[1].planes[0].pixels_changed = true;
                const auto sibling = *data.layers[1].planes[0].raster;
                const auto original = *data.active_plane()->raster;
                const auto before = state(data);
                Document doc(data);
                PolylineToolSession session(doc, s, false);
                append(session, elbow);
                check(state(doc.data) == before && !doc.can_undo() && !doc.modified(),
                      "Curve point capture remains transient until real raster publication");
                s.curve = 0;
                s.pen_color = 0;
                s.pen_width_px = 99;
                const auto output = session.finish();
                const auto painted = *doc.data.active_plane()->raster;
                const auto ink =
                    thin && depth == 64 ? Pixel{0x1234, 0x789a, 0xabcd, 65535} : Pixel{0x1212, 0x7878, 0xabab, 65535};
                check(
                    output.performed && painted.pixel(6, 4) == ink && painted.pixel(12, 10) == ink &&
                        painted.pixel(0, 0) == original.pixel(0, 0) && painted.pixel(6, 2) == Pixel{} &&
                        doc.data.layers[1].planes[0].raster->same_pixels(sibling) &&
                        data.active_plane()->raster->same_pixels(original),
                    "Curve production preserves frozen material, source/sibling ownership and source-derived horizontal/vertical interior pixels");
                if (thin) {
                    std::size_t hits{};
                    for (int y = 0; y < 25; ++y)
                        for (int x = 0; x < 25; ++x) {
                            const bool hit = (y == 4 && x >= 4 && x <= 10) || (x == 11 && y >= 5 && y <= 7) ||
                                             (x == 12 && y >= 8 && y <= 12);
                            hits += hit;
                            check(
                                painted.pixel(x, y) == (hit ? ink : original.pixel(x, y)),
                                "original-Model Curve thin mask matches independent15point normalized centerline rows");
                        }
                    check(hits == 15 && output.changed_pixels == 15,
                          "Curve thin publication counts15 original normalized mask hits rather than17 chord points");
                }
                std::size_t differences{};
                for (int y = 0; y < 25; ++y)
                    for (int x = 0; x < 25; ++x)
                        differences += painted.pixel(x, y) != original.pixel(x, y);
                check(output.changed_pixels == differences && doc.can_undo() && doc.modified() && session.finished() &&
                          session.points().empty(),
                      "Curve publishes one exact final diff and clears captured nodes");
                doc.undo();
                check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->tiles == original.tiles,
                      "one Curve Undo restores complete original tile map");
                doc.redo();
                check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(painted),
                      "one Curve Redo restores normalized native raster");
                const auto file =
                    std::filesystem::temp_directory_path() /
                    ("paintman-polyline-curve-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                doc.save(file);
                const auto reopened = decode_cel(read_file(file));
                std::filesystem::remove(file);
                check(reopened.active_plane()->raster->same_pixels(painted),
                      "Curve CEL reopen retains raster without transient normalized models or input nodes");
                auto mm = settings();
                mm.curve = 1;
                mm.pen_width_mm = 25.4 * (thin ? 1 : 2) / 144;
                auto metric = fixture(depth), pixels = fixture(depth);
                auto px = mm;
                px.pen_width_px = thin ? 1 : 2;
                check(
                    apply_polyline_outline(metric, mm, elbow, true).performed &&
                        apply_polyline_outline(pixels, px, elbow, false).performed &&
                        metric.active_plane()->raster->same_pixels(*pixels.active_plane()->raster),
                    "Curve native physical width reaches the same proven thin or AA2 production branch as equal pixel width");
                Document masked(fixture(depth));
                masked.data.layers[0].common.x = 30;
                masked.data.layers[0].common.y = -7;
                auto mask = std::make_shared<BinaryMask>(27, 27);
                for (int y = 1; y < 26; ++y)
                    for (int x = 1; x < 26; ++x)
                        mask->set(x, y);
                mask->set(7, 5, false);
                masked.set_region_selection({SelectionLayerState::Mask, {1, 1, 25, 25}, {29, -8}, mask, {27, 27}});
                PolylineToolSession selected(masked, px, false);
                append(selected, elbow);
                const auto result = selected.finish();
                check(
                    result.performed && masked.data.active_plane()->raster->pixel(6, 4) == Pixel{} &&
                        result.document_damage.x == result.dirty.x + 30 &&
                        result.document_damage.y == result.dirty.y - 7,
                    "Curve final writes honor captured translated mask holes and owner damage in both raster branches");
            }
        for (int depth : {32, 64})
            for (bool curve : {false, true})
                for (bool thin : {false, true}) {
                    const std::array<PolylineRawPoint, 4> loop{{{64, 64}, {192, 64}, {192, 192}, {64, 192}}};
                    auto s = settings();
                    s.curve = curve;
                    s.pen_width_px = thin ? 1 : 2;
                    Document near(fixture(depth)), enter(fixture(depth));
                    PolylineToolSession force(near, s, false), ordinary(enter, s, false);
                    append(force, loop);
                    append(ordinary, loop);
                    check(force.settings().close_shape == 0 && force.points().size() == 4,
                          "captured CloseShape remains open before near-first termination");
                    const auto closed = force.finish_near_start({192, 64});
                    const auto open = ordinary.finish();
                    auto explicit_close = s;
                    explicit_close.close_shape = 1;
                    auto expected = fixture(depth);
                    const auto reference = apply_polyline_outline(expected, explicit_close, loop, false);
                    check(
                        closed.performed && open.performed && reference.performed && force.settings() == s &&
                            force.finished() && force.points().empty() &&
                            near.data.active_plane()->raster->same_pixels(*expected.active_plane()->raster) &&
                            near.data.active_plane()->raster->pixel(4, 8) == Pixel::rgba8(255, 0, 0) &&
                            enter.data.active_plane()->raster->pixel(4, 8) == Pixel{},
                        "native near-first forces effective Line/Curve closure without appending probe or mutating captured settings; Enter obeys open policy");
                    near.undo();
                    check(!near.can_undo() && near.data.active_plane()->raster->tiles.empty(),
                          "forced runtime closure owns one reversible raster history item");
                }
        for (int depth : {32, 64})
            for (bool thin : {false, true})
                for (bool closed : {false, true}) {
                    const std::array<PolylineRawPoint, 2> nodes =
                        closed ? std::array<PolylineRawPoint, 2>{{{64, 64}, {192, 64}}}
                               : std::array<PolylineRawPoint, 2>{{{64, 64}, {66, 64}}};
                    auto s = settings();
                    s.curve = 1;
                    s.close_shape = closed;
                    s.pen_width_px = thin ? 1 : 2;
                    auto data = fixture(depth);
                    data.active_plane()->raster->set_pixel(0, 0, Pixel{});
                    const auto original = data.active_plane()->raster->tiles;
                    const auto contour = polyline_outline_contour(s, nodes, 144, false);
                    check(contour.geometry.strokes.empty(),
                          "native closed-two or fully-pruned Curve returns empty typed geometry");
                    const auto result = apply_polyline_outline(data, s, nodes, false);
                    check(result.handled && !result.performed && !result.changed_pixels && result.error.empty() &&
                              data.active_plane()->raster->tiles == original,
                          "empty native Curve is a safe handled no-op before first-span dereference or thin Optimize");
                    Document doc(data);
                    PolylineToolSession session(doc, s, false);
                    append(session, nodes);
                    const auto generation = doc.state_generation();
                    const auto output = session.finish();
                    check(output.handled && !output.performed && !output.changed_pixels && output.error.empty() &&
                              session.finished() && session.points().empty() &&
                              doc.data.active_plane()->raster->tiles == original &&
                              doc.state_generation() == generation && !doc.can_undo() && !doc.modified(),
                          "empty Curve Session preserves physical storage and ledger while cleaning captured points");
                }
        {
            auto s = settings();
            s.curve = 1;
            Document doc(fixture());
            PolylineToolSession near(doc, s, false);
            append(near, std::span<const PolylineRawPoint>(elbow).first(2));
            check(near.finish_near_start(elbow[1]).handled && !near.finished() && near.points().size() == 2 &&
                      !doc.can_undo(),
                  "Curve unchanged-last probe preserves input before near-first closure gate");
            const auto noop = near.finish_near_start(elbow[0]);
            check(noop.handled && !noop.performed && noop.error.empty() && near.finished() &&
                      near.settings().close_shape == 0 && !doc.can_undo(),
                  "near-first runtime override makes an originally open two-point Curve a native empty closed no-op");
            const std::array<PolylineRawPoint, 3> reversal{{{64, 64}, {192, 64}, {64, 64}}};
            auto data = fixture();
            const auto before = state(data);
            const auto partitioned = polyline_outline_contour(s, reversal, 144, false);
            check(partitioned.geometry.archive.models.size() == 2 &&
                      partitioned.geometry.archive.lines[0].value.members.size() == 2,
                  "native Curve ordered partitions retain both Model2 members instead of a one-Model policy rejection");
            const auto accepted = apply_polyline_outline(data, s, reversal, false);
            check(accepted.performed && accepted.error.empty(),
                  "partitioned Curve output reaches the production renderer without substituting point chords");
            data = fixture();
            std::vector<PolylineRawPoint> many(30000);
            for (std::size_t i = 0; i < many.size(); ++i)
                many[i] = {int(i * 32), i % 2 ? 192 : 64};
            const auto detailed = apply_polyline_outline(data, s, many, false);
            check(detailed.performed && detailed.changed_pixels && state(data) != before,
                  "dense curve renders inside the clipped target");
        }
        for (bool thin : {false, true}) {
            auto s = settings();
            s.curve = 1;
            s.pen_width_px = thin ? 1 : 2;
            for (int mutation = 0; mutation < 5; ++mutation) {
                Document doc(fixture(64));
                PolylineToolSession session(doc, s, false);
                append(session, elbow);
                switch (mutation) {
                case 0:
                    doc.transact("other", [](auto& d) { d.active_plane()->raster->set_pixel(0, 0, {1, 2, 3, 4}); });
                    break;
                case 1:
                    doc.data.layers[0].common.x = 1;
                    break;
                case 2:
                    doc.data.active_plane()->raster->set_pixel(0, 0, {1, 2, 3, 4});
                    break;
                case 3:
                    doc.set_region_selection(rectangle_selection({1, 1, 3, 3}));
                    break;
                case 4:
                    doc.data.active_plane()->common.opacity_mode = 5;
                    break;
                }
                const auto original = state(doc.data);
                const auto generation = doc.state_generation();
                const auto undo = doc.can_undo();
                const auto stale = session.finish_near_start(elbow[0]);
                check(stale.stale && !stale.performed && session.finished() && session.points().empty() &&
                          state(doc.data) == original && doc.state_generation() == generation && doc.can_undo() == undo,
                      "Curve forced-closure path refuses changed source/mask/epoch and preserves newer content ledger");
            }
            Document editable(fixture());
            PolylineToolSession escape(editable, s, false);
            append(escape, elbow);
            check(escape.escape().accepted && escape.points().size() == 2 && escape.escape().accepted &&
                      escape.points().size() == 1 && !editable.can_undo(),
                  "Curve Escape pops only materialized tail nodes before any raster publication");
            check(escape.escape().handled && escape.finished() && escape.points().empty() && !editable.modified(),
                  "Curve single-node Escape cancels editable capture");
            for (bool cancellation : {false, true}) {
                bool success{};
                int interrupted{};
                for (long n = 0; n < 1500 && !success; ++n) {
                    Document doc(fixture());
                    PolylineToolSession session(doc, s, false);
                    append(session, elbow);
                    const auto original = state(doc.data);
                    const auto tiles = doc.data.active_plane()->raster->tiles;
                    const auto generation = doc.state_generation();
                    const auto frozen = session.settings();
                    PolylineToolResult result;
                    std::stop_source stop;
                    if (cancellation) {
                        allocation_stop = &stop;
                        stop_after = n;
                    } else
                        fail_after = n;
                    try {
                        result = session.finish(stop.get_token());
                    } catch (const std::bad_alloc&) {
                    }
                    fail_after = stop_after = -1;
                    allocation_stop = nullptr;
                    success = result.performed;
                    if (!success) {
                        ++interrupted;
                        check(
                            state(doc.data) == original && doc.data.active_plane()->raster->tiles == tiles &&
                                doc.state_generation() == generation && !doc.can_undo() && !doc.modified(),
                            "native Curve recursive normalization, raster transfer and history allocation/cancellation retain original state atomically");
                    }
                    if (stop.stop_requested())
                        check(result.cancelled && !result.performed && result.error.empty(),
                              "Curve builder and renderer cancellation keep public stop classification");
                    check(
                        session.finished() && session.points().empty() && session.settings() == frozen,
                        "Curve terminal interruption/publication cleans nodes without altering captured provider settings");
                }
                check(success && interrupted > 30,
                      "Curve allocation and cancellation sweeps reach real single-history production output");
            }
            Document stopdoc(fixture());
            PolylineToolSession stopped(stopdoc, s, false);
            append(stopped, elbow);
            std::stop_source stop;
            stop.request_stop();
            check(stopped.finish_near_start(elbow[0], stop.get_token()).cancelled && stopped.finished() &&
                      !stopdoc.can_undo() && !stopdoc.modified(),
                  "pre-cancelled Curve forced closure leaves original document untouched");
            auto huge = s;
            huge.pen_width_px = 8192;
            auto resource = make_document(512, 512, 64);
            resource.layers[0].common.flags[2] = resource.active_plane()->common.flags[2] = 1;
            const auto before = state(resource);
            const auto wide = apply_polyline_outline(resource, huge, elbow, false);
            check(!wide.handled && !wide.performed &&
                      wide.error.find("deferred-width integer overflow") != std::string::npos &&
                      state(resource) == before,
                  "the deferred curve threshold must fit a signed integer before any writes");
        }
        {
            auto exact = make_document(16000, 16000, 64);
            exact.layers[0].common.flags[2] = exact.active_plane()->common.flags[2] = 1;
            exact.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto backing = exact.active_plane()->raster->tiles.begin()->second;
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    exact.active_plane()->raster->tiles[{x, y}] = backing;
            exact.active_plane()->pixels_changed = false;
            Document doc(std::move(exact));
            const auto tiles = doc.data.active_plane()->raster->tiles;
            const auto generation = doc.state_generation();
            auto s = settings();
            s.curve = 1;
            const std::array<PolylineRawPoint, 2> distant{{{185600, 185600}, {198400, 185600}}};
            PolylineToolSession session(doc, s, false);
            append(session, distant);
            const auto result = session.finish();
            check(result.performed && doc.state_generation() != generation && doc.can_undo() && doc.modified() &&
                      session.finished() && session.points().empty() &&
                      doc.data.active_plane()->raster->pixel(11601, 11600).a,
                  "a curve can publish a new tile outside a large aliased block");
            doc.undo();
            check(doc.data.active_plane()->raster->tiles == tiles, "curve undo restores the shared tile map");
        }

        // Source-only55B4E0/55C430 face rows, independently reconstructed in the
        // fill-builder contracts. These test actual frontend overwrite/publication.
        constexpr std::array<PolylineRawPoint, 4> small{{{64, 64}, {192, 64}, {192, 192}, {64, 192}}};
        constexpr std::array<PolylineRawPoint, 3> triangle{{{64, 64}, {192, 64}, {192, 192}}};
        for (int depth : {32, 64})
            for (int kind : {0, 1, 2})
                for (bool transparent : {false, true}) {
                    auto s = settings();
                    s.create_line = 0;
                    s.create_fill = 1;
                    s.curve = kind == 2;
                    s.close_shape = 0;
                    s.pen_width_px = 0;
                    s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
                    s.fill_color = transparent ? 0x0000560534031201ull : 0x7807560534031201ull;
                    auto data = fixture(depth);
                    for (int y = 0; y < 25; ++y)
                        for (int x = 0; x < 25; ++x)
                            data.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
                    data.active_plane()->pixels_changed = false;
                    data.layers.push_back(data.layers[0]);
                    data.layers[1].planes[0].pixels_changed = true;
                    const auto sibling = *data.layers[1].planes[0].raster;
                    const auto source = *data.active_plane()->raster;
                    Document doc(data);
                    PolylineToolSession session(doc, s, true);
                    append(session, kind == 1 ? std::span<const PolylineRawPoint>(triangle)
                                              : std::span<const PolylineRawPoint>(small));
                    check(session.settings().close_shape == 0 && std::isnan(session.settings().pen_width_mm),
                          "fill-only capture keeps inactive NaN width and open stored policy unchanged");
                    const auto result = session.finish();
                    const auto painted = *doc.data.active_plane()->raster;
                    const auto pigment = depth == 32
                                             ? Pixel::rgba8(0x12, 0x34, 0x56, transparent ? 0 : 0x78)
                                             : Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(transparent ? 0 : 0x7807)};
                    std::size_t hits{};
                    for (int y = 0; y < 25; ++y)
                        for (int x = 0; x < 25; ++x) {
                            const bool covered = kind == 0   ? (x >= 4 && x < 12 && y >= 4 && y < 12)
                                                 : kind == 1 ? (y >= 4 && y < 12 && x >= y && x < 12)
                                                             : (y == 4              ? (x >= 5 && x < 10)
                                                                : y >= 5 && y <= 10 ? (x >= 4 && x < 11)
                                                                                    : y == 11 && x == 7);
                            hits += covered;
                            check(
                                painted.pixel(x, y) == (covered ? pigment : source.pixel(x, y)),
                                "native PLLN fill literal square64/triangle36/Curve48 overwrites alpha0 and keeps64 low words");
                        }
                    check(
                        result.performed && result.error.empty() && result.changed_pixels == hits &&
                            hits == std::size_t(kind == 0   ? 64
                                                : kind == 1 ? 36
                                                            : 48) &&
                            session.settings().close_shape == 0 && session.finished() && doc.can_undo() &&
                            doc.modified() && data.active_plane()->raster->same_pixels(source) &&
                            doc.data.layers[1].planes[0].raster->same_pixels(sibling),
                        "fill-only forces effective closure without dormant-width validation, input mutation or source/sibling writes");
                    doc.undo();
                    check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->tiles == source.tiles,
                          "one fill Undo restores all overwritten pigment and alpha");
                    doc.redo();
                    check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(painted),
                          "one fill Redo restores exact direct face output");
                    const auto file =
                        std::filesystem::temp_directory_path() /
                        ("paintman-polyline-fill-" +
                         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                    doc.save(file);
                    const auto reopened = decode_cel(read_file(file));
                    std::filesystem::remove(file);
                    check(reopened.active_plane()->raster->same_pixels(painted),
                          "PLLN fill CEL persists runtime material words and covered alpha0");
                    auto reversed = small;
                    std::reverse(reversed.begin(), reversed.end());
                    auto reverse = fixture(depth);
                    if (kind != 1) {
                        check(apply_polyline(reverse, s, reversed, false).performed,
                              "reverse face orientation reaches actual PLLN fill");
                        for (int y = 0; y < 25; ++y)
                            for (int x = 0; x < 25; ++x)
                                check(reverse.active_plane()->raster->pixel(x, y) ==
                                          (painted.pixel(x, y) == pigment ? pigment : Pixel{}),
                                      "reverse native finite-face traversal retains literal coverage");
                    }
                }
        for (int depth : {32, 64})
            for (bool curve : {false, true})
                for (bool thin : {false, true}) {
                    auto s = settings();
                    s.create_fill = 1;
                    s.close_shape = 1;
                    s.curve = curve;
                    s.pen_width_px = thin ? 1 : 2;
                    s.fill_color = 0xffffFFFF00000000ull;
                    s.pen_color = 0x80ff00000000ffffull;
                    Document doc(fixture(depth));
                    const auto source = *doc.data.active_plane()->raster;
                    PolylineToolSession session(doc, s, false);
                    append(session, small);
                    const auto result = session.finish();
                    const auto raster = *doc.data.active_plane()->raster;
                    // x8,y4 is native centerline coverage and finite-face coverage for both
                    // straight and Curve square; full AA2 source alpha is0x8080.
                    const auto expected =
                        thin ? (depth == 32 ? Pixel::rgba8(255, 0, 0, 128) : Pixel{65535, 0, 0, 0x80ff})
                             : (depth == 32 ? Pixel::rgba8(128, 0, 127) : Pixel{32896, 0, 32639, 65535});
                    check(
                        result.performed && raster.pixel(8, 4) == expected &&
                            raster.pixel(8, 8) == Pixel::rgba8(0, 0, 255),
                        "combined PLLN fills first then native Thin direct-copy or AA2 Blend consumes the filled candidate");
                    std::size_t changed{};
                    for (int y = 0; y < 25; ++y)
                        for (int x = 0; x < 25; ++x)
                            changed += raster.pixel(x, y) != source.pixel(x, y);
                    check(result.changed_pixels == changed && doc.can_undo() && doc.modified(),
                          "combined overlap counts the final diff once and creates one history item");
                    doc.undo();
                    check(!doc.can_undo() && doc.data.active_plane()->raster->same_pixels(source),
                          "combined fill and outline undo together");
                    doc.redo();
                    check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(raster),
                          "combined fill and outline redo together");
                    auto open = s;
                    open.close_shape = 0;
                    auto empty_face = fixture(depth), outline = fixture(depth);
                    auto line = open;
                    line.create_fill = 0;
                    const auto continued = apply_polyline(empty_face, open, elbow, false),
                               reference = apply_polyline_outline(outline, line, elbow, false);
                    check(continued.performed && reference.performed &&
                              empty_face.active_plane()->raster->same_pixels(*outline.active_plane()->raster),
                          "zero finite region is a successful fill stage and continues native outline");
                }
        for (int depth : {32, 64})
            for (bool curve : {false, true}) {
                auto s = settings();
                s.create_line = 0;
                s.create_fill = 1;
                s.curve = curve;
                s.pen_width_px = 0;
                s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
                s.fill_color = 0x0000560534031201ull;
                Document doc(fixture(depth));
                doc.data.layers[0].common.x = 30;
                doc.data.layers[0].common.y = -7;
                doc.data.active_plane()->common.x = 999;
                auto mask = std::make_shared<BinaryMask>(27, 27);
                for (int y = 1; y < 26; ++y)
                    for (int x = 1; x < 26; ++x)
                        mask->set(x, y);
                mask->set(9, 9, false);
                doc.set_region_selection({SelectionLayerState::Mask, {1, 1, 25, 25}, {29, -8}, mask, {27, 27}});
                PolylineToolSession selected(doc, s, true);
                append(selected, small);
                const auto result = selected.finish();
                check(
                    result.performed && doc.data.active_plane()->raster->pixel(8, 8) == Pixel{} &&
                        doc.data.active_plane()->raster->pixel(7, 8).a == 0 &&
                        doc.data.active_plane()->raster->pixel(7, 8).r == (depth == 32 ? 0x1212 : 0x1201) &&
                        result.document_damage.x == result.dirty.x + 30 &&
                        result.document_damage.y == result.dirty.y - 7,
                    "PLLN alpha0 fill final writes preserve mask holes, translated owner damage and ignored plane metadata origin");
                doc.undo();
                check(!doc.can_undo() && doc.region_selection.mask == mask,
                      "fill Undo preserves captured selection outside content history");
                auto missed = fixture(depth);
                missed.active_plane()->raster->set_pixel(0, 0, {1, 2, 3, 0});
                const auto original = missed.active_plane()->raster->tiles;
                s.create_line = 1;
                s.pen_width_px = 1;
                s.pen_color = 0;
                const std::optional<RasterSelection> selection = RasterSelection(Rect{1, 1, 1, 1});
                const auto output = apply_polyline(missed, s, square, false, selection);
                check(output.performed && missed.active_plane()->raster->tiles.empty() && original.size() == 1,
                      "PLLN fill selection-bbox miss does not abort later native whole-tile Thin Optimize");
            }
        for (bool curve : {false, true}) {
            auto s = settings();
            s.create_fill = 1;
            s.create_line = 0;
            s.curve = curve;
            s.pen_width_px = 0;
            s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
            Document doc(fixture());
            doc.data.active_plane()->raster->set_pixel(0, 0, Pixel{});
            const auto tiles = doc.data.active_plane()->raster->tiles;
            PolylineToolSession two(doc, s, true);
            append(two, std::span<const PolylineRawPoint>(small).first(2));
            const auto noop = two.finish();
            check(noop.handled && !noop.performed && noop.error.empty() &&
                      doc.data.active_plane()->raster->tiles == tiles && !doc.can_undo(),
                  "fill-only fewer than3 nodes remains a clean no-op without optimizing existing storage");
            s.create_fill = 0;
            PolylineToolSession disabled(doc, s, true);
            append(disabled, small);
            const auto nothing = disabled.finish();
            check(nothing.handled && !nothing.performed && nothing.error.empty() &&
                      doc.data.active_plane()->raster->tiles == tiles && !doc.can_undo(),
                  "both output flags off ignores inactive width and performs no raster/history operation");
            s.create_fill = 1;
            s.create_line = 1;
            s.pen_width_px = 2;
            s.close_shape = 1;
            const std::array<PolylineRawPoint, 4> crossing{{{64, 64}, {192, 192}, {64, 192}, {192, 64}}};
            const auto before = state(doc.data);
            PolylineToolSession invalid(doc, s, false);
            append(invalid, crossing);
            const auto rejected = invalid.finish();
            check(!rejected.performed && !rejected.error.empty() && state(doc.data) == before &&
                      doc.data.active_plane()->raster->tiles == tiles && !doc.can_undo(),
                  "uncertified native finite-face builder failure aborts both staged passes atomically");
        }
        for (bool curve : {false, true})
            for (bool line : {false, true})
                for (bool cancellation : {false, true}) {
                    auto s = settings();
                    s.curve = curve;
                    s.create_line = line;
                    s.create_fill = 1;
                    s.close_shape = 1;
                    s.pen_width_px = 2;
                    s.fill_color = 0x7807560534031201ull;
                    bool success{};
                    int interrupted{};
                    for (long n = 0; n < 1800 && !success; ++n) {
                        Document doc(fixture(64));
                        PolylineToolSession session(doc, s, false);
                        append(session, small);
                        const auto original = state(doc.data);
                        const auto tiles = doc.data.active_plane()->raster->tiles;
                        const auto generation = doc.state_generation();
                        const auto frozen = session.settings();
                        PolylineToolResult result;
                        std::stop_source stop;
                        if (cancellation) {
                            allocation_stop = &stop;
                            stop_after = n;
                        } else
                            fail_after = n;
                        try {
                            result = session.finish(stop.get_token());
                        } catch (const std::bad_alloc&) {
                        }
                        fail_after = stop_after = -1;
                        allocation_stop = nullptr;
                        success = result.performed;
                        if (!success) {
                            ++interrupted;
                            check(
                                state(doc.data) == original && doc.data.active_plane()->raster->tiles == tiles &&
                                    doc.state_generation() == generation && !doc.can_undo() && !doc.modified(),
                                "PLLN source conversion, fill, outline and history allocation/stop failures preserve original COW/history atomically");
                        }
                        if (stop.stop_requested())
                            check(
                                result.cancelled && !result.performed && result.error.empty(),
                                "fill certification and both native render stages retain cancellation classification");
                        check(session.finished() && session.points().empty() && session.settings() == frozen,
                              "fill terminal cleanup preserves frozen captured settings");
                    }
                    check(
                        success && interrupted > 30,
                        "fill-only and combined allocation/cancellation sweeps reach one actual production publication");
                }

        for (int depth : {32, 64}) {
            auto d = make_document(280, 24, depth);
            d.layers[0].common.flags[2] = d.active_plane()->common.flags[2] = 1;
            d.active_plane()->pixels_changed = false;
            const std::array<PolylineRawPoint, 4> broad{{{64, 64}, {4352, 64}, {4352, 320}, {64, 320}}};
            auto s = settings();
            s.create_line = 0;
            s.create_fill = 1;
            s.fill_color = 0x7807560534031201ull;
            s.pen_width_px = 0;
            Document doc(d);
            PolylineToolSession session(doc, s, false);
            append(session, broad);
            const auto result = session.finish();
            const auto raster = *doc.data.active_plane()->raster;
            const auto pigment =
                depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            check(result.performed && result.changed_pixels == 4288 && raster.tiles.size() == 2 &&
                      result.dirty == Rect{4, 4, 268, 16},
                  "PLLN direct face crosses256 tile boundary and counts native half-open rectangle coverage");
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 280; ++x)
                    check(raster.pixel(x, y) == (x >= 4 && x < 272 && y >= 4 && y < 20 ? pigment : Pixel{}),
                          "cross-tile fill mask remains literal without per-model previous-router leakage");
            doc.undo();
            check(!doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "cross-tile direct face is one history transaction");
            doc.redo();
            check(doc.data.active_plane()->raster->same_pixels(raster),
                  "cross-tile direct face redo preserves both native destination tiles");
            auto huge = fixture(depth);
            const std::array<PolylineRawPoint, 4> unbounded{{{64, 64}, {134217728, 64}, {134217728, 320}, {64, 320}}};
            const auto before = state(huge);
            check(!apply_polyline(huge, s, unbounded, false).performed && state(huge) == before,
                  "fill raw-domain certification failure preserves source before allocation/publication");
        }
        for (bool line : {false, true})
            for (bool curve : {false, true}) {
                auto s = settings();
                s.create_line = line;
                s.create_fill = 1;
                s.close_shape = 1;
                s.curve = curve;
                for (int mutation : {0, 1, 2}) {
                    Document doc(fixture(64));
                    PolylineToolSession session(doc, s, false);
                    append(session, small);
                    if (mutation == 0)
                        doc.transact("other", [](auto& d) { d.active_plane()->raster->set_pixel(0, 0, {1, 2, 3, 4}); });
                    else if (mutation == 1)
                        doc.set_region_selection(rectangle_selection({1, 1, 3, 3}));
                    else
                        doc.data.layers[0].common.x = 9;
                    const auto original = state(doc.data);
                    const auto generation = doc.state_generation();
                    const auto undo = doc.can_undo();
                    const auto result = session.finish();
                    check(
                        result.stale && !result.performed && session.finished() && session.points().empty() &&
                            state(doc.data) == original && doc.state_generation() == generation &&
                            doc.can_undo() == undo,
                        "fill-only/combined snapshots refuse stale source, selection and owner translation without erasing newer content/history");
                }
            }
        {
            auto s = settings();
            s.create_line = 0;
            s.create_fill = 1;
            s.curve = 1;
            s.pen_width_px = 0;
            const std::array<PolylineRawPoint, 3> short_nodes{{{64, 64}, {65, 64}, {66, 64}}};
            auto data = fixture();
            data.active_plane()->raster->set_pixel(0, 0, Pixel{});
            const auto tiles = data.active_plane()->raster->tiles;
            const auto result = apply_polyline(data, s, short_nodes, false);
            check(
                result.handled && !result.performed && result.error.empty() &&
                    data.active_plane()->raster->tiles == tiles,
                "three-node fully-pruned fresh H0 Curve fill is a successful zero-region no-op without Thin Optimize");
            s.create_line = 1;
            s.pen_width_px = 2;
            const auto both = apply_polyline(data, s, short_nodes, false);
            check(both.handled && !both.performed && both.error.empty() && data.active_plane()->raster->tiles == tiles,
                  "combined empty Curve fill/line skips first-span access and preserves physical storage");
        }
        for (bool line : {false, true}) {
            auto exact = make_document(16000, 16000, 64);
            exact.layers[0].common.flags[2] = exact.active_plane()->common.flags[2] = 1;
            exact.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto backing = exact.active_plane()->raster->tiles.begin()->second;
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    exact.active_plane()->raster->tiles[{x, y}] = backing;
            exact.active_plane()->pixels_changed = false;
            const std::array<PolylineRawPoint, 4> distant{
                {{185600, 185600}, {185728, 185600}, {185728, 185728}, {185600, 185728}}};
            auto s = settings();
            s.create_line = line;
            s.create_fill = 1;
            s.close_shape = 1;
            Document doc(std::move(exact));
            const auto tiles = doc.data.active_plane()->raster->tiles;
            const auto generation = doc.state_generation();
            PolylineToolSession session(doc, s, false);
            append(session, distant);
            const auto result = session.finish();
            check(result.performed && doc.state_generation() != generation && doc.can_undo() && doc.modified() &&
                      doc.data.active_plane()->raster->pixel(11604, 11604).a,
                  "large sparse canvas receives the closed face");
            doc.undo();
            check(doc.data.active_plane()->raster->tiles == tiles, "undo restores every input tile after distant fill");
        }

        for (int depth : {32, 64}) {
            // Native H0 LC center bounds are[-65,-65,64,64], projected using
            // signed truncation to[-4,-4,5,5] before inflation. Face quantization
            // independently floors the path, giving visible rows/columns0..2.
            const std::array<PolylineRawPoint, 4> negative{{{-65, -65}, {63, -65}, {63, 63}, {-65, 63}}};
            auto s = settings();
            s.create_line = 0;
            s.create_fill = 1;
            s.pen_width_px = 0;
            s.fill_color = 0x7807560534031201ull;
            auto data = fixture(depth);
            const auto result = apply_polyline(data, s, negative, false);
            const auto pigment =
                depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            check(result.performed && result.changed_pixels == 9 && result.dirty == Rect{0, 0, 3, 3},
                  "negative raw source LC projection preserves signed-trunc admission and floor-sampled finite face");
            for (int y = 0; y < 25; ++y)
                for (int x = 0; x < 25; ++x)
                    check(data.active_plane()->raster->pixel(x, y) == (x < 3 && y < 3 ? pigment : Pixel{}),
                          "negative raw face clips to independent nine-pixel visible literal");
            for (int x : {3, 4, 12}) {
                Document doc(fixture(depth));
                doc.set_region_selection(rectangle_selection({x, 8, 1, 1}));
                PolylineToolSession session(doc, s, false);
                append(session, small);
                const auto output = session.finish();
                check(
                    output.handled && output.error.empty() && output.performed == (x == 4) &&
                        output.changed_pixels == std::size_t(x == 4) && doc.can_undo() == (x == 4),
                    "native H0 LC[64,64,193,193] source bbox admits left4/right13, while final face coverage excludes right12 and earlier left3");
                check(doc.data.active_plane()->raster->pixel(x, 8) == (x == 4 ? pigment : Pixel{}),
                      "stored-selection boundary gates actual fill write without tightening to dirty/coverage extent");
            }
            for (bool metric : {false, true}) {
                // At H8 (px1), native linear LC/PF left is64, versus the
                // private SC body-margin left63. At metricH15.5 use Curve
                // center/control79: trunc(H)=15 gives native64/private63.
                const int start = metric ? 79 : 72;
                const std::array<PolylineRawPoint, 4> shifted{
                    {{start, start}, {start + 128, start}, {start + 128, start + 128}, {start, start + 128}}};
                s.create_line = 1;
                s.close_shape = 1;
                s.curve = metric;
                s.pen_width_px = 1;
                s.pen_width_mm = 15.5 / (144 * 16 * 0.01968503937007874);
                s.pen_color = 0;
                Document doc(fixture(depth));
                doc.data.active_plane()->raster->set_pixel(0, 0, Pixel{});
                const auto original = doc.data.active_plane()->raster->tiles;
                doc.set_region_selection(rectangle_selection({3, 7, 1, 1}));
                PolylineToolSession session(doc, s, metric);
                append(session, shifted);
                const auto output = session.finish();
                check(
                    output.performed && output.changed_pixels == 0 && output.error.empty() &&
                        doc.data.active_plane()->raster->tiles.empty(),
                    "native LC left4 selection miss suppresses fill only; below-H16 Thin still optimizes whole physical empty tile without finite-body coverage");
                doc.undo();
                check(!doc.can_undo() && doc.data.active_plane()->raster->tiles == original,
                      "raw16 boundary selection miss retains one storage-only outline history transaction");
                s.create_line = 0;
                s.curve = 0;
            }
        }

        for (int depth : {32, 64})
            for (bool line : {false, true}) {
                // Independent source normalization of raw square24 gives the diamond
                // (12,0),(24,12),(12,24),(0,12), with midpoint controls and original
                // Model2 owners. Face N2 samples cover only destination pixel(0,0).
                const std::array<PolylineRawPoint, 4> tiny{{{0, 0}, {24, 0}, {24, 24}, {0, 24}}};
                auto s = settings();
                s.curve = 1;
                s.create_line = line;
                s.create_fill = 1;
                s.close_shape = line;
                s.pen_color = 0;
                s.fill_color = 0x7807560534031201ull;
                auto outline = s;
                outline.create_line = 1;
                outline.create_fill = 0;
                outline.close_shape = 1;
                const auto contour = polyline_outline_contour(outline, tiny, 144, false);
                check(
                    contour.geometry.archive.models.size() > 1 &&
                        contour.geometry.archive.lines[0].value.members.size() ==
                            contour.geometry.archive.models.size(),
                    "actual Curve square24 retains ordered partitioned Model2 source owners before finite-face conversion");
                Document doc(fixture(depth));
                PolylineToolSession session(doc, s, false);
                append(session, tiny);
                const auto result = session.finish();
                const auto raster = *doc.data.active_plane()->raster;
                const auto pigment =
                    depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
                check(result.performed && result.changed_pixels == 1 && result.dirty == Rect{0, 0, 1, 1},
                      "partitioned Curve fill-only and combined production publish exact native one-pixel face");
                for (int y = 0; y < 25; ++y)
                    for (int x = 0; x < 25; ++x)
                        check(raster.pixel(x, y) == (x == 0 && y == 0 ? pigment : Pixel{}),
                              "actual ordered multiple Model2 face keeps independent whole one-pixel mask");
                doc.undo();
                check(!doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                      "partitioned fill and transparent outline share one reversible publication");
                doc.redo();
                check(doc.data.active_plane()->raster->same_pixels(raster),
                      "partitioned native finite face replays exact Color64 output");
            }

        {
            auto exact = make_document(16000, 16000, 64);
            exact.layers[0].common.flags[2] = exact.active_plane()->common.flags[2] = 1;
            exact.active_plane()->raster->set_pixel(256, 0, Pixel::rgba8(255, 0, 0));
            const auto backing = exact.active_plane()->raster->tiles.begin()->second;
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    if (x || y)
                        exact.active_plane()->raster->tiles[{x, y}] = backing;
            exact.active_plane()->raster->tiles[{32, 0}] = backing;
            exact.active_plane()->pixels_changed = false;
            auto s = settings();
            s.create_line = 1;
            s.create_fill = 1;
            s.close_shape = 0;
            s.pen_width_px = 2;
            // The open contour has no finite face. Its outline writes to a
            // previously absent tile alongside aliased depth-64 blocks.
            Document doc(std::move(exact));
            const auto tiles = doc.data.active_plane()->raster->tiles;
            const auto generation = doc.state_generation();
            check(tiles.size() == 1024 && !tiles.contains({0, 0}), "the target origin tile starts absent");
            const std::array<PolylineRawPoint, 3> open{{{64, 64}, {160, 64}, {160, 160}}};
            PolylineToolSession session(doc, s, false);
            append(session, open);
            const auto result = session.finish();
            check(result.performed && doc.data.active_plane()->raster->tiles.contains({0, 0}) &&
                      doc.data.active_plane()->raster->pixel(8, 4) == Pixel::rgba8(255, 0, 0) &&
                      doc.state_generation() != generation && doc.can_undo() && doc.modified() && session.finished() &&
                      session.points().empty(),
                  "combined open outline creates a reversible origin tile");
            doc.undo();
            check(doc.data.active_plane()->raster->tiles == tiles && !doc.modified(),
                  "undo restores absence and dirty state");
        }
        std::cout << checks << " PLLN contracts passed\n";
    } catch (const std::exception& e) {
        fail_after = stop_after = -1;
        allocation_stop = nullptr;
        std::cerr << "PLLN check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
