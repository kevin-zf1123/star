#include "retas/vanishing_point_move.hpp"
#include "retas/document.hpp"
#include "retas/fill.hpp"
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <new>
#include <unistd.h>
namespace {
int checks{};
long fail_after = -1;
void check(bool b, const char* message) {
    ++checks;
    if (!b)
        throw std::runtime_error(message);
}
template <class F> void reject(F f, const char* message) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}
std::string hex(const retas::Bytes& b) {
    std::string s;
    for (auto v : b) {
        s.push_back("0123456789abcdef"[v >> 4]);
        s.push_back("0123456789abcdef"[v & 15]);
    }
    return s;
}
retas::Bytes unhex(const std::string& s) {
    retas::Bytes b;
    for (std::size_t i = 0; i < s.size(); i += 2)
        b.push_back(std::uint8_t(std::stoul(s.substr(i, 2), nullptr, 16)));
    return b;
}
constexpr retas::VanishingPointTarget target{1, 0};
retas::VanishingPointParameters one() {
    retas::VanishingPointParameters p;
    p.points = {{{10.25, 0, 144}, {20.5, 0, 144}, 7}, {{100, 0, 144}, {200, 0, 144}, -2}};
    p.header_suffix = {0xfa};
    p.points_suffix = {0xfb};
    p.suffix = {0xfc};
    return p;
}
retas::Document fixture(retas::VanishingPointParameters p = one()) {
    auto data = retas::make_document(105, 87);
    retas::Layer l;
    l.family = 0x40020000;
    l.common.x = 123;
    l.common.y = -99;
    l.specific = {0x21};
    l.suffix = {0x22};
    l.plane_suffix = {0x23};
    retas::Plane plane;
    plane.family = 0x40000080;
    plane.common.width = plane.common.height = plane.common.depth = 0;
    plane.common.name = {0x31};
    plane.common.suffix = {0x32};
    plane.suffix = {0x33};
    plane.specific = retas::encode_vanishing_point_parameters(p);
    l.planes.push_back(plane);
    data.layers.push_back(l);
    return retas::Document(std::move(data));
}
retas::VanishingPointParameters params(const retas::Document& d) {
    return retas::vanishing_point_parameters(d.data, target);
}
retas::VanishingPointSample sample(int x, int y) {
    return {{x, y}, {x, y}};
}
struct State {
    retas::Bytes cel;
    bool modified, undo, redo, active;
    std::uint64_t generation;
};
State state(const retas::Document& d) {
    return {retas::encode_cel(d.data),    d.modified(),        d.can_undo(), d.can_redo(),
            d.has_vanishing_point_move(), d.state_generation()};
}
bool same(const State& a, const State& b) {
    return a.cel == b.cel && a.modified == b.modified && a.undo == b.undo && a.redo == b.redo && a.active == b.active &&
           a.generation == b.generation;
}
template <class F> void sweep(int preparation, F operation) {
    int failures{};
    for (long n = 0; n < 256; ++n) {
        auto d = fixture();
        if (preparation) {
            d.begin_vanishing_point_move(target);
            if (preparation >= 2) {
                d.begin_vanishing_point_drag(sample(10, 20));
                d.update_vanishing_point_drag(sample(13, 25));
                d.release_vanishing_point_drag();
                d.accept_vanishing_point_move("Long vanishing history label for allocation failure");
                if (preparation == 3)
                    d.undo();
            }
        }
        const auto before = state(d);
        try {
            fail_after = n;
            operation(d);
            fail_after = -1;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(same(before, state(d)), "allocation failure leaves CEL/history/modal/generation/dirty intact");
            continue;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        check(failures > 0, "actual allocation sweep exercised");
        return;
    }
    throw std::runtime_error("allocation sweep did not finish");
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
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
        using namespace retas;
        const auto empty = unhex("000000100000000000000005008080800000003200000000");
        check(encode_vanishing_point_parameters({}) == empty, "independent empty24 BE literal");
        const auto before = unhex(
            "00000010000000010000000500808080000000320000002c4024800000000000000000004062000000000000403480000000000000000000406200000000000000000007");
        auto q = decode_vanishing_point_parameters(before);
        check(q.points.size() == 1 && q.points[0].x.value == 10.25 && q.points[0].y.value == 20.5 &&
                  q.points[0].selected == 7 && encode_vanishing_point_parameters(q) == before,
              "independent one68 two-Length literal");
        for (std::size_t n = 0; n < before.size(); ++n)
            reject([&] { decode_vanishing_point_parameters(std::span(before).first(n)); },
                   "all truncated required bytes reject");
        for (int n = 13; n < 16; ++n) {
            Writer w;
            w.u32(std::uint32_t(n));
            w.raw(Bytes(std::size_t(n), 0));
            w.u32(0);
            reject([&] { decode_vanishing_point_parameters(w.data); }, "invalid13..15 header rejects");
        }
        auto invalid = before;
        invalid[7] = 2;
        reject([&] { decode_vanishing_point_parameters(invalid); }, "declared points exceed actual44 records rejects");
        auto raw = one();
        raw.points[0].x.value = std::bit_cast<double>(0x7ff8123456789012ull);
        raw.points[0].x.reference = std::bit_cast<double>(0x8000000000000000ull);
        auto wire = encode_vanishing_point_parameters(raw);
        check(encode_vanishing_point_parameters(decode_vanishing_point_parameters(wire)) == wire,
              "raw IEEE payload signedzero and all three tails retained");
        auto legacy = decode_vanishing_point_parameters(unhex("0000000c00000000000000000080808000000000"));
        check(legacy.legacy_header && legacy.opacity == 50 && encode_vanishing_point_parameters(legacy).size() == 20,
              "legacy12 raw transport unchanged");
        auto effective = materialize_vanishing_point_parameters(legacy);
        check(encode_vanishing_point_parameters(effective) == empty,
              "legacy+invalidangle Begin materialization canonical24");
        raw = one();
        raw.angle_step = 0;
        raw.points[0].x = {10, -2, std::bit_cast<double>(0x7ff8000000001234ull)};
        raw.points[0].y = {20, 0, -7};
        raw.points[0].selected = -3;
        effective = materialize_vanishing_point_parameters(raw);
        auto projected = vanishing_point_pixels(effective, 144);
        check(effective.angle_step == 5 && effective.points[0].x.unit == 1 && effective.points[0].x.reference == 0 &&
                  effective.points[0].y.reference == 0 && effective.points[0].selected == -3 &&
                  projected[0] == VanishingPointPixel{567, 0},
              "source sentinel normalization cm active and pixel/ref0 zero");
        raw.points[0].x = {std::bit_cast<double>(0x7ff8000000005678ull), 0, 0};
        raw.points[0].y = {std::numeric_limits<double>::infinity(), 4, 1};
        check(vanishing_point_pixels(materialize_vanishing_point_parameters(raw), 144)[0] == VanishingPointPixel{0, 0},
              "inactive zero-return Length does not consume value");
        raw.points[0].x.unit = 1;
        reject([&] { vanishing_point_pixels(materialize_vanishing_point_parameters(raw), 144); },
               "active nonfinite Length conversion rejects");
        raw.points[0].x.value = std::bit_cast<double>(0x7ff0000000000001ull);
        check(encode_vanishing_point_parameters(decode_vanishing_point_parameters(
                  encode_vanishing_point_parameters(raw))) == encode_vanishing_point_parameters(raw),
              "raw signalingNaN bits transport");
        reject([&] { materialize_vanishing_point_parameters(raw); },
               "modern active materialization rejects signalingNaN");
        for (std::size_t limit : {0u, 1u, 101u}) {
            auto doc = fixture();
            doc.set_history_limit(limit);
            for (std::size_t i = 0; i <= limit; ++i) {
                doc.begin_vanishing_point_move(target);
                doc.accept_vanishing_point_move();
            }
            std::size_t kept{};
            while (doc.can_undo()) {
                doc.undo();
                ++kept;
            }
            check(kept == limit, "accepted modal edits honor the document history depth");
        }
        const std::array<VanishingPointPixel, 2> centers{{{10, 20}, {12, 20}}};
        check(hit_vanishing_points(centers, {6, 16}).index == 0 && hit_vanishing_points(centers, {13, 23}).index == 0,
              "halfopen marker lefttop and inside rightbottom");
        check(!hit_vanishing_points(std::span(centers).first(1), {14, 20}).index &&
                  !hit_vanishing_points(std::span(centers).first(1), {10, 24}).index,
              "exclusive rightbottom boundaries");
        check(hit_vanishing_points(centers, {11, 20}).index == 0 &&
                  hit_vanishing_points(centers, {11, 20}, true).kind == VanishingPointHitKind::Delete,
              "first overlapping marker and Alt delete");
        {
            auto d = fixture();
            d.begin_vanishing_point_move(target);
            const auto saved = state(d);
            const std::array<VanishingPointPixel, 2> overflow{{{INT32_MAX - 5, 20}, {100, 200}}};
            reject([&] { d.begin_vanishing_point_drag_projected(sample(INT32_MAX - 5, 20), overflow); },
                   "native marker center+8 signed32 intermediate overflow rejects");
            check(same(saved, state(d)), "overflow hit is atomic and modal remains usable");
            d.cancel_vanishing_point_move();
            check(!d.has_vanishing_point_move(), "overflowed marker leaves reserved Cancel available");
        }
        {
            auto d = fixture();
            const auto start = d.data.layers[1].planes[0].specific;
            d.begin_vanishing_point_move(target);
            check(d.modified() && !d.can_undo() && d.has_vanishing_point_move(),
                  "Bind dirty and exclusive modal before edits");
            check(d.begin_vanishing_point_drag(sample(10, 20)), "press move hit");
            check(!d.update_vanishing_point_drag(sample(10, 20)),
                  "zero firstmove selection notification without move repaint");
            auto p = params(d);
            check(p.points[0].selected == 1 && p.points[1].selected == 0 && p.points[0].x.value == 10.25 &&
                      p.points[0].y.value == 20.5,
                  "zero firstmove does not normalize fractional coordinates");
            check(d.vanishing_point_move()->state().notifications == 1 &&
                      d.vanishing_point_move()->state().redraws == 0,
                  "selection firstmove notify exactlyonce");
            check(d.update_vanishing_point_drag(sample(13, 25)), "nonzero total moves");
            check(vanishing_point_pixels(params(d), 144)[0] == VanishingPointPixel{13, 25},
                  "captured getter plus total displacement");
            check(d.update_vanishing_point_drag(sample(17, 31)) && d.update_vanishing_point_drag(sample(17, 31)),
                  "duplicate nonzero still setter+redraw");
            check(!d.update_vanishing_point_drag(sample(10, 20)) &&
                      vanishing_point_pixels(params(d), 144)[0] == VanishingPointPixel{17, 31},
                  "return totalzero retains last movedpoint");
            d.release_vanishing_point_drag();
            check(!d.can_undo() && !d.vanishing_point_move()->state().dragging, "release not accept/history");
            d.accept_vanishing_point_move();
            check(d.can_undo(), "accept one actual history");
            auto post = params(d);
            post.color = 0x123456;
            post.points[1].selected = 9;
            d.data.layers[1].planes[0].specific = encode_vanishing_point_parameters(post);
            d.undo();
            check(d.data.layers[1].planes[0].specific == start && d.modified(),
                  "full primary ordered typed parameters restored, owner staysdirty");
            d.redo();
            check(params(d).color == 0x123456 && params(d).points[1].selected == 9 &&
                      vanishing_point_pixels(params(d), 144)[0] == VanishingPointPixel{17, 31},
                  "firstUndo secondary captures latest headers+pointflags");
            d.undo();
            post.color = 0x654321;
            d.data.layers[1].planes[0].specific = encode_vanishing_point_parameters(post);
            d.redo();
            check(params(d).color == 0x123456, "secondary fixed after firstUndo");
        }
        {
            auto d = fixture(q);
            d.begin_vanishing_point_move(target);
            d.begin_vanishing_point_drag(sample(10, 20));
            d.update_vanishing_point_drag(sample(13, 25));
            check(
                hex(d.data.layers[1].planes[0].specific) ==
                    "00000010000000010000000500808080000000320000002c402a000000000000000000004062000000000000403900000000000000000000406200000000000000000001",
                "independent exact NZ after68 literal");
            d.cancel_vanishing_point_move();
            check(d.data.layers[1].planes[0].specific == before && !d.can_undo() && d.modified(),
                  "Cancel restores full effective parameter backup no new history");
        }
        {
            auto d = fixture();
            d.begin_vanishing_point_move(target);
            d.begin_vanishing_point_drag(sample(10, 20));
            d.release_vanishing_point_drag();
            check(params(d).points[0].selected == 7 && params(d).points[1].selected == -2,
                  "pureclick existing does not select");
            d.begin_vanishing_point_drag(sample(10, 20), true);
            check(params(d).points.size() == 1 && params(d).points[0].selected == -2,
                  "delete compacts preserving followingflag");
            check(!d.update_vanishing_point_drag(sample(101, 201)) && params(d).points[0].x.value == 100,
                  "deleted gesture never moves compactednext");
            d.release_vanishing_point_drag();
            d.cancel_vanishing_point_move();
        }
        for (int count : {9, 10, 11}) {
            VanishingPointParameters p;
            for (int i = 0; i < count; ++i)
                p.points.push_back({{double(i * 20), 0, 144}, {0, 0, 144}, -i});
            auto d = fixture(p);
            d.begin_vanishing_point_move(target);
            check(d.begin_vanishing_point_drag(sample(1000, 1000), true) == (count < 10),
                  "ten only limits empty-space add, Alt empty stilladd");
            if (count == 9) {
                check(params(d).points.size() == 10 && params(d).points.back().x.value == 1000 &&
                          params(d).points.back().selected == 0,
                      "newpoint canonicalpx and selected0");
                d.release_vanishing_point_drag();
                check(params(d).points.back().selected == 0, "addrelease flag0");
            } else {
                check(!d.update_vanishing_point_drag(sample(1001, 1000)), "neutral move inert");
                d.release_vanishing_point_drag();
                check(d.begin_vanishing_point_drag(sample((count - 1) * 20, 0)), "overcap existing still movable");
                d.update_vanishing_point_drag(sample((count - 1) * 20 + 1, 1));
                check(params(d).points.back().selected == 1, "overcap currentpoint selection");
                d.release_vanishing_point_drag();
            }
            d.cancel_vanishing_point_move();
        }
        {
            auto d = fixture(legacy);
            d.begin_vanishing_point_move(target);
            check(d.data.layers[1].planes[0].specific == empty, "Begin promotes legacy header and angle");
            d.cancel_vanishing_point_move();
            check(d.data.layers[1].planes[0].specific == empty && !d.can_undo() && d.modified(),
                  "Cancel does not restore raw legacy sentinel/header");
            d.begin_vanishing_point_move(target);
            d.accept_vanishing_point_move();
            check(d.can_undo(), "noop Accept queues even unchanged knownbytes");
            d.undo();
            check(d.can_redo(), "noop Undo exists");
            d.begin_vanishing_point_move(target);
            d.accept_vanishing_point_move();
            check(!d.can_redo(), "noop Accept clearsredo");
        }
        for (bool preserve : {false, true}) {
            auto d = fixture();
            d.transact(
                "pixel", [](auto& data) { data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3)); },
                preserve ? HistorySelection::PreserveCurrent : HistorySelection::RestoreSnapshot);
            auto p = params(d);
            p.color = 0xabcdef;
            d.data.layers[1].planes[0].specific = encode_vanishing_point_parameters(p);
            d.undo();
            check(params(d).color == 0xabcdef, "pixel history retains later vanishing fields");
            d.redo();
            check(params(d).color == 0xabcdef, "pixel redo retains fields");
        }
        {
            auto d = fixture();
            const auto before_cel = encode_cel(d.data);
            d.transact("generic parameter", [](auto& data) {
                auto p = vanishing_point_parameters(data, target);
                p.color = 0x123456;
                data.layers[1].planes[0].specific = encode_vanishing_point_parameters(p);
            });
            const auto after_cel = encode_cel(d.data);
            d.undo();
            check(encode_cel(d.data) == before_cel, "generic snapshot parameter transaction owns its edits");
            d.redo();
            check(encode_cel(d.data) == after_cel, "generic parameter redo restores edits");
        }
        {
            auto d = fixture();
            d.begin_vanishing_point_move(target);
            auto p = d.vanishing_point_move()->state();
            p.parameters.points[0].x.value = 999;
            check(params(d).points[0].x.value == 10.25, "public state has no mutable payload alias");
            const auto before_state = state(d);
            reject([&] { d.transact("blocked", [](auto&) {}); }, "ordinary Doc mutations blocked");
            reject([&] { d.undo(); }, "Undo blocked during modal");
            reject([&] { d.mark_saved({}, {}); }, "save publication blocked");
            reject([&] { d.begin_frame_move({0, 0}); }, "other modal blocked before target access");
            check(same(before_state, state(d)), "rejected ordinary API leaves modal untouched");
            d.data.layers[1].planes[0].specific.back() = 0x77;
            reject([&] { d.accept_vanishing_point_move(); }, "stale unknownsuffix rejectsaccept");
            reject([&] { d.cancel_vanishing_point_move(); }, "stalecancel rejectsforeignrollback");
            check(!d.has_vanishing_point_move() && d.data.layers[1].planes[0].specific.back() == 0x77,
                  "stalecancel releases ownership preservesforeignedit");
        }
        {
            auto d = fixture();
            d.data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
            auto alias = d.data.layers[0].planes[0].raster->tiles.begin()->second;
            d.begin_vanishing_point_move(target);
            (*alias)[0] = 0x42;
            reject([&] { d.accept_vanishing_point_move(); }, "mutable source tilealias guard detects mutation");
            reject([&] { d.cancel_vanishing_point_move(); }, "stale tilealias cancellation preservesoutside mutation");
        }
        {
            auto d = fixture();
            std::stop_source stop;
            stop.request_stop();
            auto s = state(d);
            reject([&] { d.begin_vanishing_point_move(target, stop.get_token()); }, "stoppedbegin rejects");
            check(same(s, state(d)), "stoppedbegin nopublication");
            d.begin_vanishing_point_move(target);
            s = state(d);
            reject([&] { d.begin_vanishing_point_drag(sample(30, 40), false, stop.get_token()); },
                   "stoppedpress rejects");
            check(same(s, state(d)), "stoppedpress nopublication");
            d.cancel_vanishing_point_move();
        }
        sweep(0, [](auto& d) { d.begin_vanishing_point_move(target); });
        sweep(1, [](auto& d) { d.begin_vanishing_point_drag(sample(30, 40)); });
        sweep(1, [](auto& d) {
            auto p = params(d);
            p.opacity = -23;
            d.apply_vanishing_point_parameters(p);
        });
        sweep(1, [](auto& d) { d.cancel_vanishing_point_move(); });
        sweep(1, [](auto& d) { d.accept_vanishing_point_move("Long vanishing label allocation before publication"); });
        sweep(2, [](auto& d) { d.undo(); });
        sweep(3, [](auto& d) { d.redo(); });
        {
            auto d = fixture();
            d.data.layers[0].planes[0].raster = Raster(17664, 256, 64);
            auto& r = *d.data.layers[0].planes[0].raster;
            auto bytes = std::make_shared<Bytes>(r.tile_bytes(), 0);
            for (int x = 0; x < 69; ++x)
                r.tiles[{x, 0}] = bytes;
            d.begin_vanishing_point_move(target);
            (*bytes)[0] = 1;
            reject([&] { d.accept_vanishing_point_move(); }, "foreign tile writes invalidate the modal capture");
            reject([&] { d.cancel_vanishing_point_move(); },
                   "stale cancel releases modal ownership without overwriting the tile");
            check(!d.has_vanishing_point_move() && !d.can_undo() && (*r.tiles.at({0, 0}))[0] == 1,
                  "external edit survives");
        }
        {
            auto d = fixture();
            d.data.trailing = Bytes(2 * 1024 * 1024, 0x55);
            d.begin_vanishing_point_move(target);
            for (int n = 0; n < 64; ++n) {
                d.begin_vanishing_point_drag(sample(10, 20));
                d.release_vanishing_point_drag();
            }
            d.cancel_vanishing_point_move();
            check(!d.has_vanishing_point_move() && !d.can_undo() && d.modified() &&
                      d.data.trailing == Bytes(2 * 1024 * 1024, 0x55),
                  "repeated operations remain cancellable and preserve opaque data");
        }
        {
            auto d = fixture();
            d.begin_vanishing_point_move(target);
            auto p = params(d);
            p.angle_step = 17;
            p.opacity = -99;
            p.color = 0xaabbccdd;
            d.apply_vanishing_point_parameters(p);
            d.accept_vanishing_point_move();
            d.undo();
            d.redo();
            check(params(d).angle_step == 17 && params(d).opacity == -99 && params(d).color == 0xaabbccdd,
                  "runtime fullparam copy preserves header integers unlike Load-angle switch");
            const auto path = std::filesystem::path("/tmp") / ("paintman-vpmv-" + std::to_string(getpid()) + ".cel");
            d.save(path);
            check(!d.modified() && !d.data.layers[1].planes[0].vanishing_modified, "normal CELsave clearsownerdirty");
            Document reopened(decode_cel(read_file(path)));
            check(encode_vanishing_point_parameters(params(reopened)) == encode_vanishing_point_parameters(params(d)) &&
                      reopened.data.layers[1].suffix == Bytes{0x22} &&
                      reopened.data.layers[1].planes[0].suffix == Bytes{0x33},
                  "productionCELsaved/reopen fulltyped params and unrelatedtails");
            std::filesystem::remove(path);
        }
        std::cout << "vanishing point move contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        std::cerr << "vanishing contracts failure after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
