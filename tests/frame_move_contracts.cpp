#include "retas/frame_move.hpp"
#include "retas/document.hpp"
#include "retas/fill.hpp"
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <new>
#include <stdexcept>
#include <unistd.h>
namespace {
int checks{};
long fail_after = -1;
void check(bool v, const char* text) {
    ++checks;
    if (!v)
        throw std::runtime_error(text);
}
template <class F> void reject(F f, const char* text) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, text);
}
retas::Document fixture(bool origin = false) {
    auto d = retas::make_document(105, 87);
    d.base.lengths[4] = {5, 0, 144};
    d.base.lengths[5] = {3, 0, 144};
    d.base.lengths[2] = {100, 0, 144};
    d.base.lengths[3] = {50, 0, 144};
    d.base.lengths[6] = {2, 0, 144};
    d.base.lengths[7] = {3, 0, 144};
    d.base.lengths[8] = {4, 0, 144};
    d.base.lengths[9] = {4, 0, 144};
    retas::Layer l;
    l.family = 0x40001000;
    l.common.x = 10;
    l.common.y = 20;
    l.specific = {0x33};
    l.suffix = {0x44};
    l.plane_suffix = {0x55};
    retas::Plane p;
    p.family = origin ? 0x40001008 : 0x40002008;
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.name = {0x46};
    p.common.suffix = {0x11};
    p.suffix = {0x77};
    p.specific = retas::encode_frame_parameters({{0, 0}, 200, 0}, retas::Bytes{0xfa, 0x11});
    l.planes.push_back(p);
    d.layers.push_back(l);
    return retas::Document(std::move(d));
}
constexpr retas::FrameTarget target{1, 0};
retas::FramePoint point(const retas::Document& d) {
    return retas::frame_parameters(d.data, target).point;
}
retas::FrameParameters raw(const retas::Document& d) {
    return retas::decode_frame_parameters(d.data.layers[1].planes[0].specific);
}
void position(retas::Document& d, int x, int y) {
    auto p = retas::frame_settings(d.data, target);
    p.position = {retas::FrameLength{double(x), 0, 144}, retas::FrameLength{double(y), 0, 144}};
    d.apply_frame_settings(p);
}
std::string hex(const retas::Bytes& bytes) {
    std::string out;
    for (auto n : bytes) {
        out.push_back("0123456789abcdef"[n >> 4]);
        out.push_back("0123456789abcdef"[n & 15]);
    }
    return out;
}
struct State {
    retas::Bytes bytes;
    bool modified, undo, redo, active;
    std::uint64_t generation;
};
State state(const retas::Document& d) {
    return {retas::encode_cel(d.data), d.modified(),        d.can_undo(), d.can_redo(),
            d.has_frame_move(),        d.state_generation()};
}
bool same(const State& a, const State& b) {
    return a.bytes == b.bytes && a.modified == b.modified && a.undo == b.undo && a.redo == b.redo &&
           a.active == b.active && a.generation == b.generation;
}
template <class Factory, class Op> void sweep(Factory factory, Op op) {
    int failures{};
    for (long n = 0; n < 256; ++n) {
        auto d = factory();
        const auto before = state(d);
        try {
            fail_after = n;
            op(d);
            fail_after = -1;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(same(state(d), before),
                  "allocation failure preserves live fields/cache/dirty/history/modal/generation");
            continue;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        check(failures > 0, "sweep faults actual allocation");
        return;
    }
    throw std::runtime_error("allocation sweep never succeeded");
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
        {
            const std::array<FramePoint, 4> corners{{{10, 10}, {10, 30}, {30, 30}, {30, 10}}};
            check(hit_frame_move(corners, {6, 6}, true) == FrameDragOperation::Scale,
                  "projected handle includes lower edge");
            check(hit_frame_move(corners, {14, 14}, true) == FrameDragOperation::Translate,
                  "projected handle excludes upper edge");
            check(hit_frame_move(corners, {40, 20}, true) == FrameDragOperation::Rotate &&
                      !hit_frame_move(corners, {40, 20}, false),
                  "only Camera exterior rotates");
            check(!hit_frame_move(corners, {10, 20}, false), "unverified exact polygon edge stays unbound");
        }

        check(hex(encode_frame_parameters({{12, -34}, 250, -45})) == "0000000cffffffde406f400000000000c046800000000000",
              "independent24-byte BE literal");
        auto bits = FrameParameters{
            {-123, 456}, std::bit_cast<double>(0x7ff8123456789012ull), std::bit_cast<double>(0x8000000000000000ull)};
        auto encoded = encode_frame_parameters(bits, Bytes{0xfa, 0x11});
        auto decoded = decode_frame_parameters(encoded);
        check(decoded.point == bits.point && std::bit_cast<std::uint64_t>(decoded.scale) == 0x7ff8123456789012ull &&
                  std::bit_cast<std::uint64_t>(decoded.angle) == 0x8000000000000000ull && encoded.size() == 26,
              "raw NaN payload/signed-zero/tail roundtrip");
        for (std::size_t n = 0; n < 24; ++n)
            reject([&] { decode_frame_parameters(std::span(encoded).first(n)); }, "all short Frame packets reject");
        auto geometry = fixture();
        auto g = frame_geometry(geometry.data, target);
        check(g.unscaled == Rect{8, 19, 5, 3} && g.scaled == Rect{5, 17, 10, 6},
              "frameW/H not pageW/H and scaled axis integer centers");
        check(g.corners == std::array<FramePoint, 4>{{{6, 18}, {6, 24}, {16, 24}, {16, 18}}},
              "independent LT/LB/RB/RT Rotate then Scale literal");
        for (std::size_t limit : {0u, 1u, 101u}) {
            auto doc = fixture();
            doc.set_history_limit(limit);
            for (std::size_t i = 0; i <= limit; ++i) {
                doc.begin_frame_move(target);
                doc.accept_frame_move();
            }
            std::size_t kept{};
            while (doc.can_undo()) {
                doc.undo();
                ++kept;
            }
            check(kept == limit, "accepted modal edits honor the document history depth");
        }
        const std::array<FramePoint, 5> presets{{{7, 6}, {7, 80}, {51, 43}, {96, 6}, {96, 80}}};
        for (int i = 0; i < 5; ++i) {
            auto d = fixture();
            d.begin_frame_move(target);
            d.apply_frame_preset(FramePreset(i));
            check(point(d) == presets[std::size_t(i)], "five presets use effective margins and scaled axis");
            d.accept_frame_move();
            check(d.can_undo(), "preset accepts one actual history item");
            d.undo();
            check(point(d) == FramePoint{10, 20}, "preset Undo restores Camera known packet");
            d.redo();
            check(point(d) == presets[std::size_t(i)], "preset Redo restores packet");
        }
        for (bool origin : {false, true}) {
            auto d = fixture(origin);
            check(!d.modified(), "fresh no runtimeFrame counter");
            auto before = raw(d);
            d.begin_frame_move(target);
            check(d.modified() && !d.can_undo() && !d.can_redo(),
                  "Bind dirties owner before any changes and exclusively owns Undo");
            auto view = d.frame_move();
            d.cancel_frame_move();
            check(d.modified() && !d.can_undo() && !d.has_frame_move(),
                  "fresh Cancel remains dirty and no new history");
            check(view->state().target == target, "retained immutable modal view lifetime");
            check(point(d) == (origin ? FramePoint{100, 50} : FramePoint{10, 20}), "Cancel projected world point");
            check(raw(d).scale == (origin ? 100 : before.scale) && raw(d).angle == 0,
                  "Origin Cancel resets hidden100/0; Camera restores four fields");
            d.begin_frame_move(target);
            d.accept_frame_move();
            check(d.can_undo(), "accept no-op appends history");
            d.undo();
            check(d.can_redo() && d.modified(), "Frame Undo still dirties owner");
            d.begin_frame_move(target);
            d.accept_frame_move();
            check(!d.can_redo(), "new no-op accept clears redo");
        }
        {
            auto d = fixture(true);
            d.begin_frame_move(target);
            check(raw(d).point == FramePoint{90, 30}, "Origin Bind getter cache before local point");
            d.begin_frame_drag({FrameDragOperation::Translate, {0, 0}, {0, 0}, {100, 50}});
            check(d.update_frame_drag({30, 30}, {30, 30}) && point(d) == FramePoint{130, 80} &&
                      raw(d).point == FramePoint{90, 30},
                  "Origin live position setter leaves getter cache");
            check(d.update_frame_drag({30, 30}, {30, 30}), "duplicate nonzero translation notifies again");
            check(!d.update_frame_drag({0, 0}, {0, 0}) && point(d) == FramePoint{130, 80},
                  "return to captured zero delta skips setter and leaves last point");
            d.release_frame_drag();
            check(!d.frame_move()->state().dragging && !d.can_undo(), "release only ends drag, no history");
            d.accept_frame_move();
            d.undo();
            check(point(d) == FramePoint{100, 50} && raw(d).point == FramePoint{120, 60},
                  "first Undo lazy getter caches after point then applies primary position");
            d.data.layers[1].common.x = 20;
            d.data.layers[1].common.y = 30;
            d.redo();
            check(point(d) == FramePoint{140, 90} && raw(d).point == FramePoint{120, 60},
                  "Origin Redo uses live owner origin and does not refresh cache");
            d.undo();
            check(point(d) == FramePoint{110, 60}, "subsequent Origin Undo also uses live owner");
        }
        {
            auto d = fixture();
            d.begin_frame_move(target);
            d.begin_frame_drag({FrameDragOperation::Scale, {11, 20}, {11, 20}, {10, 20}});
            check(d.update_frame_drag({12, 20}, {12, 20}) && raw(d).scale == 400,
                  "native ordered ratio100capturedScale.01");
            check(!d.update_frame_drag({12, 20}, {12, 20}), "Scale compares current value and suppresses equal update");
            d.release_frame_drag();
            d.begin_frame_drag({FrameDragOperation::Rotate, {11, 20}, {11, 20}, {10, 20}});
            check(d.update_frame_drag({10, 21}, {10, 21}) && raw(d).angle == 90,
                  "Right360 to Down270 produces positive90");
            d.release_frame_drag();
            auto p = frame_settings(d.data, target);
            p.angle = 30;
            d.apply_frame_settings(p);
            d.begin_frame_drag({FrameDragOperation::Rotate, {11, 20}, {11, 20}, {10, 20}});
            d.update_frame_drag({11, 21}, {11, 21}, true);
            check(raw(d).angle == 75, "Shift quantizes signed delta, not final angle");
            d.accept_frame_move();
            d.undo();
            check(raw(d).scale == 200 && raw(d).angle == 0, "Camera history applies all four fields");
            d.redo();
            check(raw(d).scale == 400 && raw(d).angle == 75, "Camera lazy opposite replay");
        }
        {
            auto d = fixture(true);
            d.data.base.lengths[2] = {50, 0, 72};
            d.data.base.lengths[3] = {25, 0, 72};
            d.begin_frame_move(target);
            reject([&] { d.begin_frame_drag({FrameDragOperation::Rotate, {1, 0}, {1, 0}, {0, 0}}); },
                   "Origin rejects unsupported rotation");
            position(d, 130, 80);
            check(raw(d).scale == 100 && raw(d).angle == 0,
                  "Origin numeric position applies projected whole dialog packet");
            d.cancel_frame_move();
            check(d.data.base.lengths[2].value == 100 && d.data.base.lengths[2].unit == 0 &&
                      d.data.base.lengths[2].reference == 144,
                  "Cancel normalizes typed Length world projection, not raw rollback");
        }
        for (bool preserve : {false, true}) {
            auto d = fixture(true);
            auto before = d.data;
            d.data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            d.commit(std::move(before), "pixel",
                     preserve ? HistorySelection::PreserveCurrent : HistorySelection::RestoreSnapshot);
            d.begin_frame_move(target);
            position(d, 130, 80);
            d.accept_frame_move();
            d.undo();  // Frame undo yields100,50
            d.data.base.lengths[2] = {222, 0, 144};
            auto b = encode_frame_parameters({{9, 8}, 250, -45}, Bytes{0xfa, 0x11});
            d.data.layers[1].planes[0].specific = b;
            d.undo();
            check(point(d).x == 222 && raw(d).scale == 250 && raw(d).point == FramePoint{9, 8},
                  "pixel Undo preserves later Frame point/scalars/cache");
            d.redo();
            check(point(d).x == 222 && raw(d).scale == 250, "pixel Redo also preserves later Frame fields");
        }
        for (bool origin : {false, true}) {
            auto d = fixture(origin);
            const auto before = encode_cel(d.data);
            d.transact("generic Frame content", [&](auto& data) {
                if (origin) {
                    data.base.lengths[2] = {130, 0, 144};
                    data.base.lengths[3] = {80, 0, 144};
                } else
                    data.layers[1].planes[0].specific =
                        encode_frame_parameters({{120, 60}, 250, -45}, Bytes{0xfa, 0x11});
            });
            const auto after = encode_cel(d.data);
            d.undo();
            check(encode_cel(d.data) == before,
                  "default snapshot transaction owns the Frame fields it actually changed");
            d.redo();
            check(encode_cel(d.data) == after, "default Frame-containing transaction Redo restores its own fields");
        }
        for (bool preserve : {false, true}) {
            auto d = fixture(true);
            d.data.layers[1].planes[0].specific = encode_frame_parameters({{9, 8}, 250, -45}, Bytes{0xfa, 0x11});
            d.data.base.lengths[2] = {50, 0, 72};
            d.transact(
                "pixel before modalCancel",
                [](auto& data) { data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3)); },
                preserve ? HistorySelection::PreserveCurrent : HistorySelection::RestoreSnapshot);
            d.begin_frame_move(target);
            d.cancel_frame_move();
            d.undo();
            check(raw(d).scale == 100 && raw(d).angle == 0 && d.data.base.lengths[2].reference == 144 &&
                      d.data.base.lengths[2].value == 100,
                  "pixel Undo retains later projected Cancel fields in both selection policies");
            d.redo();
            check(raw(d).scale == 100 && d.data.base.lengths[2].reference == 144,
                  "pixel Redo retains Cancel-normalized Frame state");
        }
        {
            auto d = fixture();
            d.begin_frame_move(target);
            const auto before = state(d);
            reject([&] { d.transact("blocked", [](auto&) {}); }, "ordinary transaction blocked during modal");
            reject([&] { d.undo(); }, "Undo execution blocked during modal");
            reject([&] { d.set_region_selection(full_selection(2, 2)); }, "selection publication blocked during modal");
            reject([&] { d.set_visibility(0, {}, false); }, "eye setter blocked during modal");
            reject([&] { d.mark_saved({}, {}); }, "save completion blocked during modal");
            check(same(state(d), before), "modal rejects no partial effects");
            d.data.layers[1].planes[0].specific.back() = 0x99;
            reject([&] { position(d, 30, 40); }, "raw suffix mutation makes session stale");
            reject([&] { d.cancel_frame_move(); }, "stale Cancel rejects preserving external bytes");
            check(!d.has_frame_move() && d.data.layers[1].planes[0].specific.back() == 0x99,
                  "stale Cancel releases modal without foreign rollback");
        }
        {
            auto d = fixture();
            d.data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
            auto alias = d.data.layers[0].planes[0].raster->tiles.begin()->second;
            d.begin_frame_move(target);
            (*alias)[0] = 0x42;
            reject([&] { d.accept_frame_move(); }, "caller mutable tile alias invalidates frozen source");
            reject([&] { d.cancel_frame_move(); }, "stale alias Cancel preserves foreign edit");
        }
        {
            std::stop_source stop;
            stop.request_stop();
            auto d = fixture();
            auto before = state(d);
            reject([&] { d.begin_frame_move(target, stop.get_token()); }, "cancelled begin rejects");
            check(same(before, state(d)), "cancelled begin no cache/dirty publication");
            d.begin_frame_move(target);
            before = state(d);
            reject([&] { d.apply_frame_preset(FramePreset::Center, stop.get_token()); }, "cancelled settings reject");
            check(same(before, state(d)), "cancelled live update strong failure");
            d.cancel_frame_move();
        }
        sweep([] { return fixture(true); }, [](auto& d) { d.begin_frame_move(target); });
        // Active sessions bind one Document object. Factories must build them on the
        // final object after return, rather than move a live modal owner.
        for (int op = 0; op < 4; ++op) {
            int failures{};
            for (long n = 0; n < 128; ++n) {
                auto d = fixture(true);
                d.begin_frame_move(target);
                const auto before = state(d);
                try {
                    fail_after = n;
                    if (op == 0)
                        position(d, 130, 80);
                    else if (op == 1)
                        d.accept_frame_move("Frame history label exceeding small string storage");
                    else if (op == 2)
                        d.cancel_frame_move();
                    else
                        d.begin_frame_drag({FrameDragOperation::Translate, {0, 0}, {0, 0}, {100, 50}});
                    fail_after = -1;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++failures;
                    check(same(state(d), before), "modal preparation allocation failure is atomic");
                    continue;
                } catch (...) {
                    fail_after = -1;
                    throw;
                }
                check(failures > 0, "modal sweep faults allocation");
                break;
            }
        }
        for (bool redo : {false, true}) {
            int failures{};
            for (long n = 0; n < 128; ++n) {
                auto d = fixture(true);
                d.begin_frame_move(target);
                position(d, 130, 80);
                d.accept_frame_move("Long Frame history allocation test label");
                if (redo)
                    d.undo();
                auto before = state(d);
                try {
                    fail_after = n;
                    if (redo)
                        d.redo();
                    else
                        d.undo();
                    fail_after = -1;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++failures;
                    check(same(before, state(d)), "lazy history allocation failure leaves cache/stacks/fields intact");
                    continue;
                } catch (...) {
                    fail_after = -1;
                    throw;
                }
                check(failures > 0, "history fault sweep exercises actual allocation");
                break;
            }
        }
        {
            auto d = fixture();
            d.data.layers[1].planes[0].specific = encode_frame_parameters({{0, 0}, 0, -45}, Bytes{0xfa, 0x11});
            d.begin_frame_move(target);
            auto settings = frame_settings(d.data, target);
            reject([&] { d.apply_frame_settings(settings); }, "new numeric scale0 rejects control range");
            settings.scale = 250;
            d.apply_frame_settings(settings);
            d.cancel_frame_move();
            check(raw(d).scale == 0 && raw(d).angle == -45 && !d.can_undo() && d.modified(),
                  "Cancel restores already-admitted Camera rawscale0, independent of numeric control range");
        }
        {
            auto d = fixture(true);
            d.data.layers[1].planes[0].specific = encode_frame_parameters({{91, -123}, 250, -45}, Bytes{0xfa, 0x11});
            d.begin_frame_move(target);
            d.apply_frame_preset(FramePreset::TopLeft);
            check(raw(d).scale == 250 && raw(d).angle == -45,
                  "Origin preset point-only preserves hidden scalars unlike numeric settings");
            d.accept_frame_move();
            d.undo();
            check(raw(d).scale == 250 && raw(d).angle == -45,
                  "Origin history point-only preserves live hidden scalars");
        }
        {
            auto d = fixture();
            auto payload =
                encode_frame_parameters({{0, 0}, 200, std::bit_cast<double>(0x8000000000000000ull)}, Bytes{0xfa, 0x11});
            d.data.layers[1].planes[0].specific = payload;
            d.begin_frame_move(target);
            d.accept_frame_move();
            check(d.data.layers[1].planes[0].specific == payload,
                  "unchanged Camera bind/accept preserves signed zero and suffix exactly");
            d.undo();
            d.redo();
            check(d.data.layers[1].planes[0].specific == payload, "Camera history retains exact IEEE signed zero");
            d.data.base.lengths[15].value = std::bit_cast<double>(0x7ff8123456789012ull);
            d.begin_frame_move(target);
            d.begin_frame_drag({FrameDragOperation::Translate, {0, 0}, {0, 0}, {10, 20}});
            check(d.update_frame_drag({1, 0}, {1, 0}), "inactive NaN Length remains bit-stable for modal guard");
            d.cancel_frame_move();
        }
        {
            auto d = fixture();
            d.data.layers[0].planes[0].raster = Raster(17664, 256, 64);
            auto& r = *d.data.layers[0].planes[0].raster;
            auto bytes = std::make_shared<Bytes>(r.tile_bytes(), 0);
            for (int x = 0; x < 69; ++x)
                r.tiles[{x, 0}] = bytes;
            d.begin_frame_move(target);
            (*bytes)[0] = 1;
            reject([&] { d.accept_frame_move(); }, "foreign tile writes invalidate the modal capture");
            reject([&] { d.cancel_frame_move(); },
                   "stale cancel releases modal ownership without overwriting the tile");
            check(!d.has_frame_move() && !d.can_undo() && (*r.tiles.at({0, 0}))[0] == 1, "external edit survives");
        }
        {
            auto d = fixture();
            d.data.base.lengths[0] = {100, 0, 144};
            d.data.base.lengths[1] = {100, 0, 144};
            d.data.base.lengths[4] = {10, 0, 144};
            d.data.base.lengths[5] = {6, 0, 144};
            d.data.base.lengths[6] = {1500000000, 0, 144};
            d.data.base.lengths[7] = {0, 0, 144};
            d.data.base.lengths[8] = {-1599999900, 0, 144};
            d.data.base.lengths[9] = {0, 0, 144};
            d.data.layers[1].planes[0].specific = encode_frame_parameters({{90, 30}, 100, 0}, Bytes{0xfa, 0x11});
            d.begin_frame_move(target);
            const auto before = state(d);
            reject([&] { d.apply_frame_preset(FramePreset::Center); },
                   "native CenterPoint intermediate signed32 edge sum overflow rejects");
            check(same(before, state(d)),
                  "overflowed Center preset preserves fields/modal/history/dirty/generation atomically");
            d.cancel_frame_move();
            check(!d.has_frame_move() && point(d) == FramePoint{100, 50},
                  "overflowed preset leaves reserved Cancel available");
        }
        {
            auto d = fixture();
            d.data.trailing = Bytes(2 * 1024 * 1024, 0x55);
            d.begin_frame_move(target);
            for (int i = 0; i < 32; ++i)
                position(d, 30 + i, 40);
            d.cancel_frame_move();
            check(!d.has_frame_move() && !d.can_undo() && d.modified() &&
                      d.data.trailing == Bytes(2 * 1024 * 1024, 0x55),
                  "repeated operations remain cancellable and preserve opaque data");
        }
        {
            auto d = fixture(true);
            d.begin_frame_move(target);
            position(d, 130, 80);
            d.accept_frame_move();
            const auto dir = std::filesystem::temp_directory_path() /
                             std::filesystem::path("retas-frame-" + std::to_string(getpid()));
            std::filesystem::create_directory(dir);
            auto path = dir / "frame.cel";
            d.save(path);
            check(!d.modified() && !d.data.layers[1].planes[0].frame_modified,
                  "normal save clears live Frame dirty marker");
            auto bytes = read_file(path);
            auto loaded = decode_cel(bytes);
            check(frame_parameters(loaded, target).point == FramePoint{130, 80} &&
                      decode_frame_parameters(loaded.layers[1].planes[0].specific).point == FramePoint{90, 30},
                  "productionCEL save/reopen authoritative Origin and retained cache are distinct");
            check(loaded.layers[1].specific == Bytes{0x33} && loaded.layers[1].planes[0].specific.back() == 0x11 &&
                      loaded.layers[1].planes[0].suffix == Bytes{0x77},
                  "layer/specific/plane unknown tails retained through realCEL");
            check(d.can_save_exact() && encode_cel(loaded, SavePolicy::ExactRaw, true) == bytes,
                  "production exact raw baseline retained");
            d.undo();
            check(d.modified(), "Frame Undo after saved token remains dirty owner");
            d.redo();
            check(d.modified(), "Frame Redo never clears native owner counter");
            std::filesystem::remove_all(dir);
        }
        std::cout << checks << " Frame Move contract checks passed\n";
    } catch (const std::exception& e) {
        fail_after = -1;
        std::cerr << e.what() << '\n';
        return 1;
    }
}
