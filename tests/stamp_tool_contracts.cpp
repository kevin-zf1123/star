#include "retas/stamp_tool.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <unistd.h>
using namespace retas;
namespace {
std::atomic<long> fail_after{-1};
std::stop_source* stop_on_allocate{};
StampTool* clear_on_allocate{};
Bytes* shorten_on_allocate{};
}  // namespace
void* operator new(std::size_t n) {
    if (shorten_on_allocate) {
        auto* tile = shorten_on_allocate;
        shorten_on_allocate = nullptr;
        tile->resize(1);
    }
    if (clear_on_allocate) {
        auto* tool = clear_on_allocate;
        clear_on_allocate = nullptr;
        tool->clear();
    }
    if (stop_on_allocate) {
        auto* stop = stop_on_allocate;
        stop_on_allocate = nullptr;
        stop->request_stop();
    }
    auto count = fail_after.load();
    if (count >= 0) {
        if (!count) {
            fail_after = -1;
            throw std::bad_alloc();
        }
        fail_after = count - 1;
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
namespace {
int checks{};
void check(bool p, const char* s) {
    ++checks;
    if (!p)
        throw std::runtime_error(s);
}
const Pixel R = Pixel::rgba8(255, 0, 0), G = Pixel::rgba8(0, 255, 0), B = Pixel::rgba8(0, 0, 255),
            W = Pixel::rgba8(255, 255, 255), D = Pixel::rgba8(9, 8, 7), T = Pixel::rgba8(17, 34, 51, 0);
std::shared_ptr<Document> doc(int w, int h, int depth) {
    auto d = std::make_shared<Document>(make_document(w, h, depth));
    d->data.layers[0].common.flags[2] = 1;
    return d;
}
void fill(Document& d, Pixel p) {
    auto& r = *d.data.active_plane()->raster;
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x)
            r.set_pixel(x, y, p);
}
std::shared_ptr<Document> colors(int depth) {
    auto d = doc(2, 2, depth);
    auto& r = *d->data.active_plane()->raster;
    r.set_pixel(0, 0, R);
    r.set_pixel(1, 0, G);
    r.set_pixel(0, 1, B);
    r.set_pixel(1, 1, T);
    return d;
}
StampToolSettings settings(int px = 2, int interval = 25) {
    StampToolSettings s;
    s.width_px = px;
    s.interval = interval;
    return s;
}
template <class F> void throws(F f, const char* s) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, s);
}
void map(const Raster& r, std::span<const Pixel> expected) {
    check(expected.size() == std::size_t(r.width * r.height), "literal map dimensions");
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x) {
            const auto a = r.pixel(x, y), b = expected[std::size_t(y * r.width + x)];
            if (a != b)
                std::cerr << "depth" << r.depth << " (" << x << ',' << y << ") actual " << a.r << ',' << a.g << ','
                          << a.b << ',' << a.a << " expected " << b.r << ',' << b.g << ',' << b.b << ',' << b.a << "\n";
            check(a == b, "complete independent literal pixel map");
        }
}
void bit(Raster& r, int x, int y, bool value) {
    auto& tile = r.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<Bytes>(8192, 0);
    const auto at = std::size_t(y % 256) * 32 + x % 256 / 8;
    const auto mask = std::uint8_t(0x80u >> (x % 8));
    if (value)
        (*tile)[at] |= mask;
    else
        (*tile)[at] &= std::uint8_t(~mask);
}
void bit_map(const Raster& r, std::span<const std::string_view> rows) {
    check(r.depth == 1 && r.color_order == 0 && rows.size() == std::size_t(r.height),
          "one-bit map retains native depth/order and height");
    for (int y = 0; y < r.height; ++y) {
        check(rows[y].size() == std::size_t(r.width), "one-bit literal row width");
        for (int x = 0; x < r.width; ++x)
            check(r.pixel(x, y).a == (rows[y][x] == '1' ? 65535 : 0), "complete independent bit map");
    }
}
void source_value(Raster& r, int x, int y, unsigned value) {
    auto& tile = r.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<Bytes>(r.tile_bytes(), 0);
    const auto p = std::size_t(y % 256) * 256 + x % 256;
    if (r.depth == 2) {
        const auto shift = 6 - 2 * (p % 4);
        (*tile)[p / 4] = std::uint8_t(((*tile)[p / 4] & ~(3u << shift)) | ((value & 3u) << shift));
    } else
        for (int i = 0; i < r.depth / 8; ++i)
            (*tile)[p * (r.depth / 8) + i] = std::uint8_t(value >> (8 * i));
}
unsigned stored_value(const Raster& r, int x, int y) {
    const auto found = r.tiles.find({x / 256, y / 256});
    if (found == r.tiles.end())
        return 0;
    const auto p = std::size_t(y % 256) * 256 + x % 256;
    return r.depth == 2 ? ((*found->second)[p / 4] >> (6 - 2 * (p % 4))) & 3u : (*found->second)[p];
}
void coverage_map(const Raster& r, std::span<const unsigned> expected) {
    check((r.depth == 2 || r.depth == 8) && r.color_order == 0 && expected.size() == std::size_t(r.width * r.height),
          "literal coverage storage dimensions/order");
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x)
            check(stored_value(r, x, y) == expected[y * r.width + x], "complete independent raw pair/byte map");
}
void rgb_storage_map(const Raster& r, std::span<const unsigned> expected) {
    check((r.depth == 16 || r.depth == 24) && r.color_order == (r.depth == 16 ? 0 : 4) &&
              expected.size() == std::size_t(r.width * r.height),
          "literal gray/RGB storage dimensions/order");
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x) {
            const auto block = r.tiles.find({x / 256, y / 256});
            unsigned value{};
            if (block != r.tiles.end()) {
                const auto p = (std::size_t(y % 256) * 256 + x % 256) * (r.depth / 8);
                for (int i = 0; i < r.depth / 8; ++i)
                    value |= unsigned((*block->second)[p + i]) << (8 * i);
            }
            check(value == expected[y * r.width + x], "complete independent raw alpha-gray/BGR literal map");
        }
}
void bit_target_contracts() {
    for (int sd : {32, 64})
        for (int mode : {1, 4, 5})
            for (int opacity : {0, -7}) {
                auto source = doc(8, 1, sd), target = doc(8, 1, 1);
                target->data.active_plane()->common.opacity_mode = mode;
                auto& r = *target->data.active_plane()->raster;
                r.tiles[{0, 0}] = std::make_shared<Bytes>(8192, 255);
                const auto original = r.tiles.at({0, 0});
                const std::array<unsigned, 8> alphas =
                    sd == 32 ? std::array<unsigned, 8>{0, 127, 128, 255, 128, 127, 255, 0}
                             : std::array<unsigned, 8>{0, 0x7fff, 0x8000, 0xffff, 0x80ff, 0x7f00, 0xff00, 0x00ff};
                for (int x = 0; x < 8; ++x)
                    source->data.active_plane()->raster->set_pixel(
                        x, 0,
                        sd == 32 ? Pixel::rgba8(x % 2 ? 255 : 0, x % 2 ? 255 : 0, x % 2 ? 255 : 0, alphas[x])
                                 : Pixel{std::uint16_t(x % 2 ? 65535 : 0), 17, 31, std::uint16_t(alphas[x])});
                const auto source_before = *source->data.active_plane()->raster;
                StampTool tool;
                tool.capture(source, 0, 0, {0, 0});
                auto cfg = settings(1, 0);
                cfg.pressure_on_opacity = opacity;
                auto stroke = tool.begin_sample(target, cfg, {0, 0}, 0);
                const auto result = stroke->finish({7, 0});
                check(result.performed && result.changed_pixels == 4 && result.dabs_emitted == 8 &&
                          result.dirty == Rect{0, 0, 8, 1},
                      "source alpha threshold127/128 ignores RGB and independent opacity in every bit target mode");
                bit_map(*target->data.active_plane()->raster, std::array<std::string_view, 1>{"00111010"});
                const auto& bytes = *target->data.active_plane()->raster->tiles.at({0, 0});
                check(bytes[0] == 0x3a && bytes[1] == 255 && bytes[32] == 255 && *original == Bytes(8192, 255) &&
                          source->data.active_plane()->raster->same_pixels(source_before),
                      "bit COW preserves source/preimage and complete nonlogical padding");
                auto preview = stroke->raster();
                (*preview.tiles.at({0, 0}))[0] ^= 255;
                check(stroke->raster().tiles.at({0, 0})->at(0) == 0x3a, "bit preview exposes a detached deep copy");
                target->undo();
                check(target->data.active_plane()->raster->tiles.at({0, 0})->at(0) == 255 && !target->can_undo(),
                      "bit target one Undo restores complete backing");
                target->redo();
                check(target->data.active_plane()->raster->tiles.at({0, 0})->at(0) == 0x3a,
                      "bit target Redo restores exact result");
            }
    for (int sd : {32, 64}) {
        auto source = doc(7, 7, sd), target = doc(7, 7, 1);
        fill(*source, W);
        StampTool tool;
        tool.capture(source, 0, 0, {3, 3});
        auto cfg = settings(4);
        cfg.pattern = 1;
        cfg.hardness = 80;
        cfg.pressure_on_opacity = 1;
        auto stroke = tool.begin_sample(target, cfg, {3, 3}, 0);
        const auto result = stroke->finish({3, 3});
        check(result.performed && result.changed_pixels == 8 && result.dirty == Rect{1, 1, 4, 4},
              "soft bit Gaussian filters source alpha before threshold instead of opacity weight");
        bit_map(*target->data.active_plane()->raster,
                std::array<std::string_view, 7>{"0000000", "0000000", "0011100", "0011100", "0011000", "0000000",
                                                "0000000"});
        auto empty = doc(7, 7, 1);
        tool.capture(source, 0, 0, {3, 3});
        cfg.hardness = 0;
        auto none = tool.begin(empty, cfg, {3, 3});
        const auto zero = none->finish({3, 3});
        check(zero.performed && zero.changed_pixels == 0 && empty->data.active_plane()->raster->tiles.size() == 1 &&
                  !empty->data.active_plane()->raster->pixel(3, 3).a,
              "softH0 retains zero physical bit block and geometric history without alpha pruning");
        auto edge = doc(257, 1, 1);
        tool.capture(source, 0, 0, {3, 3});
        auto crossed = tool.begin(edge, settings(1), {255, 0});
        const auto cross = crossed->finish({255, 0});
        const auto& bits = *edge->data.active_plane()->raster;
        check(cross.performed && cross.changed_pixels == 1 && bits.tiles.size() == 2 &&
                  bits.tiles.at({0, 0})->at(31) == 1 && *bits.tiles.at({1, 0}) == Bytes(8192, 0),
              "bit row-end NextX materializes an unpainted zero tile with native MSB stride");
        edge->undo();
        check(edge->data.active_plane()->raster->tiles.empty(), "bit prefetch history restores absent tiles");
        edge->redo();
        check(edge->data.active_plane()->raster->tiles.size() == 2, "bit prefetch Redo restores physical topology");
        auto masked = doc(3, 1, 1);
        bit(*masked->data.active_plane()->raster, 1, 0, true);
        tool.capture(source, 0, 0, {3, 3});
        cfg = settings(1, 0);
        cfg.mask_mode = 1;
        auto live = tool.begin(masked, cfg, {0, 0});
        check(live->finish({2, 0}).changed_pixels == 2,
              "bit live mask matches initial clear reference and protects original set bit");
        bit_map(*masked->data.active_plane()->raster, std::array<std::string_view, 1>{"111"});
        auto selected = doc(3, 1, 1);
        selected->region_selection = rectangle_selection({1, 0, 1, 1}, {}, {3, 1});
        tool.capture(source, 0, 0, {3, 3});
        auto selection = tool.begin(selected, settings(1, 0), {0, 0});
        check(selection->finish({2, 0}).changed_pixels == 1,
              "bit target uses the shared selection predicate before source/target advancement");
        bit_map(*selected->data.active_plane()->raster, std::array<std::string_view, 1>{"010"});
        selected->undo();
        check(selected->data.active_plane()->raster->tiles.empty() &&
                  selected->region_selection.bounds == Rect{1, 0, 1, 1},
              "paired bit/selection history restores content and selection");
        auto erase = doc(1, 1, 1);
        bit(*erase->data.active_plane()->raster, 0, 0, true);
        tool.capture(source, 0, 0, {-1, -1});
        auto clearing = tool.begin(erase, settings(1), {0, 0});
        check(clearing->finish({0, 0}).changed_pixels == 1 && !erase->data.active_plane()->raster->pixel(0, 0).a &&
                  erase->data.active_plane()->raster->tiles.size() == 1,
              "unbound clone source clears bit without deleting zero backing");
        auto stopped = doc(1, 1, 1);
        tool.capture(source, 0, 0, {3, 3});
        auto pending = tool.begin(stopped, settings(1), {0, 0});
        std::stop_source stop;
        stop_on_allocate = &stop;
        const auto aborted = pending->finish({0, 0}, stop.get_token());
        stop_on_allocate = nullptr;
        check(aborted.cancelled && !stopped->can_undo() && stopped->data.active_plane()->raster->tiles.empty(),
              "bit COW allocation cancellation publishes no content or history");
        auto stale_target = doc(1, 1, 1);
        auto stale = tool.begin(stale_target, settings(1), {0, 0});
        source->data.active_plane()->raster->set_pixel(3, 3, R);
        check(stale->finish({0, 0}).stale && !stale_target->can_undo() &&
                  stale_target->data.active_plane()->raster->tiles.empty(),
              "bit session detects source content edits before publication");
    }
    auto source = colors(32), target = doc(1, 1, 1);
    target->data.active_plane()->raster->color_order = 3;
    StampTool tool;
    tool.capture(source, 0, 0, {0, 0});
    throws([&] { tool.begin(target, settings(1), {0, 0}); }, "bit target requires canonical order0");
    throws([&] { tool.capture(doc(1, 1, 1), 0, 0, {0, 0}); }, "bit source capture requires present physical backing");
}
void bit_source_contracts() {
    const Pixel opaque{0, 0, 0, 65535}, zero{0, 0, 0, 0};
    for (int td : {1, 32, 64})
        for (int mode : {1, 4, 5}) {
            auto source = doc(8, 1, 1), target = doc(8, 1, td);
            auto& sr = *source->data.active_plane()->raster;
            for (int x = 0; x < 8; ++x)
                bit(sr, x, 0, (0x3au & (0x80u >> x)) != 0);
            const auto original = *sr.tiles.at({0, 0});
            target->data.active_plane()->common.opacity_mode = mode;
            auto& dst = *target->data.active_plane()->raster;
            if (td == 1)
                for (int x = 0; x < 8; ++x)
                    bit(dst, x, 0, true);
            else
                fill(*target, D);
            const auto preimage = dst;
            StampTool tool;
            tool.capture(source, 0, 0, {0, 0});
            auto stroke = tool.begin(target, settings(1, 0), {0, 0});
            const auto result = stroke->finish({7, 0});
            check(result.performed && result.changed_pixels == (td == 1 || mode == 4 ? 4 : 8) &&
                      result.dabs_emitted == 8 && result.dirty == Rect{0, 0, 8, 1},
                  "bound bit source reaches all copy terminals and target depths");
            // Native AlphaWeightCopy performs unsigned wrapped reciprocal division
            // even at full weight: opaque -> zero leaves alpha1 in its lane.
            if (td == 1)
                bit_map(dst, std::array<std::string_view, 1>{"00111010"});
            else {
                std::array<Pixel, 8> expected;
                for (int x = 0; x < 8; ++x) {
                    expected[x] = (0x3au & (0x80u >> x)) ? opaque : zero;
                    if (mode == 4) {
                        expected[x].r = D.r;
                        expected[x].g = D.g;
                        expected[x].b = D.b;
                        if (!expected[x].a)
                            expected[x].a = td == 32 ? 257 : 1;
                    }
                }
                map(dst, expected);
            }
            check(*sr.tiles.at({0, 0}) == original && !source->can_undo(),
                  "bit source raw backing and history remain untouched");
            auto preview = stroke->raster();
            (*preview.tiles.at({0, 0}))[0] ^= 255;
            check(stroke->raster().same_pixels(dst), "bit source result preview is detached");
            target->undo();
            check(target->data.active_plane()->raster->same_pixels(preimage) && !target->can_undo(),
                  "bit source one Undo restores exact preimage");
            target->redo();
            check(target->data.active_plane()->raster->same_pixels(stroke->raster()),
                  "bit source Redo restores full result");
        }
    auto source = doc(3, 4, 1);
    auto& sr = *source->data.active_plane()->raster;
    for (int y = 0; y < 4; ++y)
        bit(sr, 3, y, true);
    const auto backing = *sr.tiles.at({0, 0});
    for (int td : {1, 32, 64}) {
        auto target = doc(4, 4, td);
        StampTool tool;
        tool.capture(source, 0, 0, {2, 2});
        auto stroke = tool.begin(target, settings(4), {2, 2});
        check(stroke->finish({2, 2}).performed, "bound bit cursor may read physical right padding");
        if (td == 1)
            bit_map(*target->data.active_plane()->raster,
                    std::array<std::string_view, 4>{"0001", "0001", "0001", "0001"});
        else {
            std::array<Pixel, 16> expected;
            for (int i = 0; i < 16; ++i)
                expected[i] = i % 4 == 3 ? opaque : zero;
            map(*target->data.active_plane()->raster, expected);
        }
        check(*sr.tiles.at({0, 0}) == backing, "bit right padding reads preserve entire physical source");
    }
    for (int td : {1, 32, 64}) {
        auto crossed = doc(258, 1, 1), target = doc(4, 1, td);
        auto& r = *crossed->data.active_plane()->raster;
        for (int x = 254; x < 258; ++x)
            bit(r, x, 0, (x % 2) == 0);
        StampTool tool;
        tool.capture(crossed, 0, 0, {254, 0});
        auto stroke = tool.begin(target, settings(1, 0), {0, 0});
        check(stroke->finish({3, 0}).performed, "bit source crosses a present second physical block");
        if (td == 1)
            bit_map(*target->data.active_plane()->raster, std::array<std::string_view, 1>{"1010"});
        else
            map(*target->data.active_plane()->raster, std::array<Pixel, 4>{opaque, zero, opaque, zero});
        for (bool outside : {false, true}) {
            auto incomplete = doc(outside ? 256 : 258, 1, 1);
            bit(*incomplete->data.active_plane()->raster, 254, 0, true);
            auto untouched = doc(4, 1, td);
            if (td == 1)
                bit(*untouched->data.active_plane()->raster, 3, 0, true);
            else
                fill(*untouched, D);
            const auto before = *untouched->data.active_plane()->raster;
            tool.capture(incomplete, 0, 0, {254, 0});
            auto failing = tool.begin(untouched, settings(1, 0), {0, 0});
            check(failing->update({1, 0}).accepted, "private dabs precede bit source late binding failure");
            const auto rejected = failing->finish({3, 0});
            check(!rejected.performed && !rejected.accepted && !rejected.error.empty() && !untouched->can_undo() &&
                      untouched->data.active_plane()->raster->same_pixels(before) &&
                      failing->raster().same_pixels(before),
                  "used absent or outside bit source cancels all prior candidate content and history");
            check(incomplete->data.active_plane()->raster->tiles.size() == 1,
                  "bit source rejection does not allocate missing physical blocks");
        }
        auto edge = doc(256, 1, 1);
        bit(*edge->data.active_plane()->raster, 255, 0, true);
        auto endpoint = doc(1, 1, td);
        tool.capture(edge, 0, 0, {255, 0});
        check(tool.begin(endpoint, settings(1), {0, 0})->finish({0, 0}).performed,
              "unbound bit NextX after the last used sample is admitted");
    }
    auto full = doc(7, 7, 1);
    for (int y = 0; y < 7; ++y)
        for (int x = 0; x < 7; ++x)
            bit(*full->data.active_plane()->raster, x, y, true);
    StampTool soft;
    soft.capture(full, 0, 0, {3, 3});
    auto cfg = settings(4);
    cfg.pattern = 1;
    cfg.hardness = 80;
    cfg.pressure_on_opacity = 1;
    auto filtered = doc(7, 7, 1);
    auto session = soft.begin_sample(filtered, cfg, {3, 3}, 0);
    check(session->finish({3, 3}).changed_pixels == 8,
          "bit source Gaussian alpha ignores independent zero opacity pressure for bit target");
    bit_map(
        *filtered->data.active_plane()->raster,
        std::array<std::string_view, 7>{"0000000", "0000000", "0011100", "0011100", "0011000", "0000000", "0000000"});
    auto together = doc(6, 1, 1);
    for (int x = 0; x < 6; ++x)
        bit(*together->data.active_plane()->raster, x, 0, x == 0 || x == 2);
    StampTool same;
    same.capture(together, 0, 0, {0, 0});
    auto clone = same.begin(together, settings(1, 0), {1, 0});
    check(clone->finish({4, 0}).performed, "same-plane bit clone samples a private preimage");
    bit_map(*together->data.active_plane()->raster, std::array<std::string_view, 1>{"110100"});
    together->undo();
    bit_map(*together->data.active_plane()->raster, std::array<std::string_view, 1>{"101000"});
    together->redo();
    bit_map(*together->data.active_plane()->raster, std::array<std::string_view, 1>{"110100"});
    auto metric = doc(3, 1, 1);
    bit(*metric->data.active_plane()->raster, 1, 0, true);
    metric->data.active_plane()->common.resolution = 72;
    metric->data.active_plane()->raster->resolution = 72;
    StampTool scaled;
    scaled.capture(metric, 0, 0, {2, 0});
    auto dst = doc(1, 1, 64);
    check(scaled.begin(dst, settings(1), {0, 0})->finish({0, 0}).performed &&
              dst->data.active_plane()->raster->pixel(0, 0) == opaque,
          "bit source capture FTOL uses its own physical DPI without resampling");
    auto sparse = doc(2, 1, 1);
    bit(*sparse->data.active_plane()->raster, 0, 0, true);
    StampTool gate;
    gate.capture(sparse, 0, 0, {0, 0});
    auto existing_target = doc(1, 1, 64);
    auto existing = gate.begin(existing_target, settings(1), {0, 0});
    throws([&] { gate.capture(doc(1, 1, 1), 0, 0, {0, 0}); },
           "absent bit capture refuses before replacing old source binding");
    throws([&] { gate.capture(sparse, 0, 0, {-1, 0}); },
           "outside bit capture refuses before replacing old source binding");
    auto wrong = doc(1, 1, 1);
    bit(*wrong->data.active_plane()->raster, 0, 0, true);
    wrong->data.active_plane()->raster->color_order = 3;
    throws([&] { gate.capture(wrong, 0, 0, {0, 0}); }, "bit source requires canonical color order");
    check(existing->finish({0, 0}).performed && existing_target->data.active_plane()->raster->pixel(0, 0) == opaque,
          "failed recapture preserves the epoch of a pending valid session");
    auto surviving = doc(1, 1, 64);
    check(gate.begin(surviving, settings(1), {0, 0})->finish({0, 0}).performed &&
              surviving->data.active_plane()->raster->pixel(0, 0) == opaque,
          "failed bit recapture retains previous valid source");
    for (bool selection : {false, true}) {
        auto src = doc(1, 1, 1);
        bit(*src->data.active_plane()->raster, 0, 0, true);
        auto target = doc(1, 2, 32);
        target->data.active_plane()->raster->set_pixel(0, 0, R);
        target->data.active_plane()->raster->set_pixel(0, 1, G);
        auto mask_cfg = settings(1, 0);
        if (selection)
            target->region_selection = rectangle_selection({0, 0, 1, 1}, {}, {1, 2});
        else
            mask_cfg.mask_mode = 1;
        StampTool tool;
        tool.capture(src, 0, 0, {0, 0});
        auto masked = tool.begin(target, mask_cfg, {0, 0});
        check(masked->finish({0, 1}).performed && target->data.active_plane()->raster->pixel(0, 0) == opaque &&
                  target->data.active_plane()->raster->pixel(0, 1) == G,
              "selection or live mask skips an unused outside bit sample");
    }
    auto safe = doc(1, 1, 64);
    StampTool pending;
    pending.capture(sparse, 0, 0, {0, 0});
    auto aborted = pending.begin(safe, settings(1), {0, 0});
    std::stop_source stop;
    stop_on_allocate = &stop;
    const auto cancelled = aborted->finish({0, 0}, stop.get_token());
    stop_on_allocate = nullptr;
    check(cancelled.cancelled && !safe->can_undo() && safe->data.active_plane()->raster->tiles.empty(),
          "bit source allocation cancellation preserves destination and history");
    auto stale = pending.begin(safe, settings(1), {0, 0});
    (*sparse->data.active_plane()->raster->tiles.at({0, 0}))[31] ^= 1;
    check(stale->finish({0, 0}).stale && !safe->can_undo(),
          "bit source physical padding alias edits invalidate pending session");
}
void packed_source_contracts() {
    const Pixel black{0, 0, 0, 65535}, zero{0, 0, 0, 0};
    for (int sd : {2, 8, 16, 24}) {
        const std::array<unsigned, 8> values =
            sd == 2   ? std::array<unsigned, 8>{0, 1, 2, 3, 3, 2, 1, 0}
            : sd == 8 ? std::array<unsigned, 8>{0, 1, 127, 128, 254, 255, 128, 127}
            : sd == 16
                ? std::array<unsigned, 8>{0xff00, 0xc801, 0x007f, 0x1180, 0xf1fe, 0x03ff, 0x7f80, 0xff7f}
                : std::array<unsigned, 8>{0x030201, 0x0001ff, 0x01ff00, 0x312111, 0xfd07c9, 0, 0xffffff, 0x81807f};
        const std::array<Pixel, 8> raw =
            sd == 2    ? std::array<Pixel, 8>{zero, zero, W, black, black, W, zero, zero}
            : sd == 8  ? std::array<Pixel, 8>{zero,
                                              Pixel::rgba8(0, 0, 0, 1),
                                              Pixel::rgba8(0, 0, 0, 127),
                                              Pixel::rgba8(0, 0, 0, 128),
                                              Pixel::rgba8(0, 0, 0, 254),
                                              black,
                                              Pixel::rgba8(0, 0, 0, 128),
                                              Pixel::rgba8(0, 0, 0, 127)}
            : sd == 16 ? std::array<Pixel, 8>{Pixel::rgba8(255, 255, 255, 0),   Pixel::rgba8(200, 200, 200, 1),
                                              Pixel::rgba8(0, 0, 0, 127),       Pixel::rgba8(17, 17, 17, 128),
                                              Pixel::rgba8(241, 241, 241, 254), Pixel::rgba8(3, 3, 3),
                                              Pixel::rgba8(127, 127, 127, 128), Pixel::rgba8(255, 255, 255, 127)}
                       : std::array<Pixel, 8>{Pixel::rgba8(3, 2, 1),
                                              Pixel::rgba8(0, 1, 255),
                                              Pixel::rgba8(1, 255, 0),
                                              Pixel::rgba8(49, 33, 17),
                                              Pixel::rgba8(253, 7, 201),
                                              black,
                                              W,
                                              Pixel::rgba8(129, 128, 127)};
        for (int td : {1, 32, 64})
            for (int mode : {1, 4, 5}) {
                auto source = doc(8, 1, sd), target = doc(8, 1, td);
                auto& sr = *source->data.active_plane()->raster;
                for (int x = 0; x < 8; ++x)
                    source_value(sr, x, 0, values[x]);
                const auto original = *sr.tiles.at({0, 0});
                source->data.active_plane()->common.opacity_mode = mode;
                target->data.active_plane()->common.opacity_mode = mode;
                if (td == 1)
                    for (int x = 0; x < 8; ++x)
                        bit(*target->data.active_plane()->raster, x, 0, true);
                else
                    fill(*target, D);
                const auto before = *target->data.active_plane()->raster;
                StampTool tool;
                tool.capture(source, 0, 0, {0, 0});
                auto stroke = tool.begin(target, settings(1, 0), {0, 0});
                const auto done = stroke->finish({7, 0});
                check(done.performed && done.dabs_emitted == 8 && done.dirty == Rect{0, 0, 8, 1},
                      "canonical packed/RGB source reaches all existing targets and copy modes");
                if (td == 1)
                    bit_map(*target->data.active_plane()->raster,
                            std::array<std::string_view, 1>{sd == 2    ? "00111100"
                                                            : sd == 24 ? "11111111"
                                                                       : "00011110"});
                else {
                    auto expected = raw;
                    if (mode == 4)
                        for (auto& p : expected) {
                            p.r = D.r;
                            p.g = D.g;
                            p.b = D.b;
                            if (p.a < 65535)
                                p.a = std::uint16_t(p.a + (td == 32 ? 257 : 1));
                        }
                    map(*target->data.active_plane()->raster, expected);
                }
                check(sr.tiles.size() == 1 && *sr.tiles.at({0, 0}) == original && !source->can_undo(),
                      "raw source alpha/gray/palette/RGB backing and history are unchanged");
                auto saved = stroke->raster();
                target->undo();
                check(target->data.active_plane()->raster->same_pixels(before) && !target->can_undo(),
                      "packed/RGB source has one exact Undo");
                target->redo();
                check(target->data.active_plane()->raster->same_pixels(saved),
                      "packed/RGB source Redo restores exact backing");
            }
        auto valid = doc(258, 1, sd);
        source_value(*valid->data.active_plane()->raster, 254, 0, values[3]);
        source_value(*valid->data.active_plane()->raster, 255, 0, values[2]);
        source_value(*valid->data.active_plane()->raster, 256, 0, values[1]);
        source_value(*valid->data.active_plane()->raster, 257, 0, values[0]);
        StampTool crossing;
        crossing.capture(valid, 0, 0, {254, 0});
        auto target = doc(4, 1, 64);
        auto stroke = crossing.begin(target, settings(1, 0), {0, 0});
        check(stroke->finish({3, 0}).performed, "packed/RGB cursor crosses present physical block256");
        map(*target->data.active_plane()->raster, std::array<Pixel, 4>{raw[3], raw[2], raw[1], raw[0]});
        auto padded = doc(3, 4, sd);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                source_value(*padded->data.active_plane()->raster, x, y, values[x]);
        crossing.capture(padded, 0, 0, {2, 2});
        auto padding_target = doc(4, 4, 64);
        auto padding = crossing.begin(padding_target, settings(4), {2, 2});
        check(padding->finish({2, 2}).performed, "packed/RGB bound source reads right physical padding");
        std::array<Pixel, 16> padding_map;
        for (int i = 0; i < 16; ++i)
            padding_map[i] = raw[i % 4];
        map(*padding_target->data.active_plane()->raster, padding_map);
        for (bool outside : {false, true}) {
            auto sparse = doc(outside ? 256 : 258, 1, sd);
            source_value(*sparse->data.active_plane()->raster, 254, 0, values[3]);
            auto unchanged = doc(4, 1, 64);
            fill(*unchanged, D);
            const auto preimage = *unchanged->data.active_plane()->raster;
            crossing.capture(sparse, 0, 0, {254, 0});
            auto failed = crossing.begin(unchanged, settings(1, 0), {0, 0});
            check(failed->update({1, 0}).accepted, "packed/RGB private samples precede late refusal");
            const auto result = failed->finish({3, 0});
            check(!result.performed && !result.error.empty() && !unchanged->can_undo() &&
                      unchanged->data.active_plane()->raster->same_pixels(preimage) &&
                      failed->raster().same_pixels(preimage) && sparse->data.active_plane()->raster->tiles.size() == 1,
                  "missing/outside packed/RGB sample rolls back preimage and history without source allocation");
        }
        auto sparse = doc(1, 1, sd);
        throws([&] { crossing.capture(sparse, 0, 0, {0, 0}); }, "packed/RGB capture requires present physical backing");
        auto wrong = doc(1, 1, sd);
        source_value(*wrong->data.active_plane()->raster, 0, 0, values[3]);
        wrong->data.active_plane()->raster->color_order = sd == 24 ? 3 : 4;
        throws([&] { crossing.capture(wrong, 0, 0, {0, 0}); }, "packed/RGB source refuses noncanonical order");
        if (sd == 16 || sd == 24) {
            auto wrong_target = doc(1, 1, sd);
            wrong_target->data.active_plane()->raster->color_order = sd == 24 ? 3 : 4;
            throws([&] { crossing.begin(wrong_target, settings(1), {0, 0}); },
                   "gray/RGB target requires canonical color order");
        }
        auto alias = doc(1, 1, sd);
        source_value(*alias->data.active_plane()->raster, 0, 0, values[3]);
        crossing.capture(alias, 0, 0, {0, 0});
        auto stale_target = doc(1, 1, 64);
        auto stale = crossing.begin(stale_target, settings(1), {0, 0});
        (*alias->data.active_plane()->raster->tiles.at({0, 0}))[alias->data.active_plane()->raster->tile_bytes() - 1] ^=
            1;
        check(stale->finish({0, 0}).stale && !stale_target->can_undo() &&
                  stale_target->data.active_plane()->raster->tiles.empty(),
              "packed/RGB source padding alias invalidates pending publication");
    }
}
void coverage_target_contracts() {
    for (int sd : {32, 64})
        for (int td : {2, 8})
            for (int mode : {1, 4, 5})
                for (int opacity : {0, -7}) {
                    auto source = doc(8, 1, sd), target = doc(8, 1, td);
                    const std::array<unsigned, 8> alphas =
                        sd == 32 ? std::array<unsigned, 8>{0, 126, 127, 128, 255, 254, 1, 0}
                                 : std::array<unsigned, 8>{0, 0x7eff, 0x7f00, 0x8000, 0xffff, 0xff00, 0x00ff, 0};
                    for (int x = 0; x < 8; ++x)
                        source->data.active_plane()->raster->set_pixel(
                            x, 0,
                            sd == 32 ? Pixel::rgba8(19 * x, 255 - 21 * x, x, alphas[x])
                                     : Pixel{std::uint16_t(131 * x), 0xffff, 0x1234, std::uint16_t(alphas[x])});
                    const auto source_before = *source->data.active_plane()->raster->tiles.at({0, 0});
                    target->data.active_plane()->common.opacity_mode = mode;
                    auto& dst = *target->data.active_plane()->raster;
                    dst.tiles[{0, 0}] = std::make_shared<Bytes>(dst.tile_bytes(), 255);
                    const auto old = dst.tiles.at({0, 0});
                    StampTool tool;
                    tool.capture(source, 0, 0, {0, 0});
                    auto cfg = settings(1, 0);
                    cfg.pressure_on_opacity = opacity;
                    auto stroke = tool.begin_sample(target, cfg, {0, 0}, 0);
                    const auto result = stroke->finish({7, 0});
                    const std::array<unsigned, 8> expected =
                        td == 2    ? std::array<unsigned, 8>{0, 0, 3, 3, 3, 3, 0, 0}
                        : sd == 32 ? std::array<unsigned, 8>{0, 126, 127, 128, 255, 254, 1, 0}
                                   : std::array<unsigned, 8>{0, 126, 127, 128, 255, 255, 0, 0};
                    check(result.performed &&
                              result.changed_pixels == (td == 2    ? 4
                                                        : sd == 32 ? 7
                                                                   : 6) &&
                              result.dabs_emitted == 8 && result.dirty == Rect{0, 0, 8, 1},
                          "native Do8 writers use source alpha irrespective of RGB, mode and zero opacity");
                    coverage_map(dst, expected);
                    check((td != 2 || dst.tiles.at({0, 0})->at(0) == 15 && dst.tiles.at({0, 0})->at(1) == 240) &&
                              dst.tiles.at({0, 0})->at(td == 2 ? 2 : 8) == 255 &&
                              *old == Bytes(dst.tile_bytes(), 255) &&
                              *source->data.active_plane()->raster->tiles.at({0, 0}) == source_before,
                          "coverage COW preserves source, preimage and full physical padding");
                    auto preview = stroke->raster();
                    (*preview.tiles.at({0, 0}))[0] ^= 255;
                    check(stroke->raster().same_pixels(dst), "coverage preview is detached");
                    target->undo();
                    check(*target->data.active_plane()->raster->tiles.at({0, 0}) == *old && !target->can_undo(),
                          "coverage target one Undo restores all physical bytes");
                    target->redo();
                    coverage_map(*target->data.active_plane()->raster, expected);
                }
    for (int td : {2, 8}) {
        auto source = doc(7, 7, 32);
        fill(*source, W);
        StampTool tool;
        tool.capture(source, 0, 0, {3, 3});
        auto target = doc(7, 7, td);
        auto cfg = settings(4);
        cfg.pattern = 1;
        cfg.hardness = 80;
        cfg.pressure_on_opacity = 1;
        auto soft = tool.begin_sample(target, cfg, {3, 3}, 0);
        const std::array<unsigned, 49> alpha{0,   0,   0, 0, 0, 0,  0,   0,   0,   30, 35, 0, 0, 0,   0,   30, 135,
                                             165, 135, 0, 0, 0, 35, 165, 195, 165, 0,  0,  0, 0, 135, 165, 0,  0,
                                             0,   0,   0, 0, 0, 0,  0,   0,   0,   0,  0,  0, 0, 0,   0};
        auto expected = alpha;
        if (td == 2)
            for (auto& v : expected)
                v = v >= 127 ? 3 : 0;
        const auto result = soft->finish({3, 3});
        check(result.performed && result.changed_pixels == (td == 2 ? 8 : 12),
              "Gaussian filters source alpha before target2 threshold or target8 byte store");
        coverage_map(*target->data.active_plane()->raster, expected);
        auto clear = doc(1, 1, 32);
        fill(*clear, Pixel::rgba8(17, 34, 51, 0));
        tool.capture(clear, 0, 0, {0, 0});
        auto blank = doc(1, 1, td);
        const auto noop = tool.begin(blank, settings(1), {0, 0})->finish({0, 0});
        check(noop.performed && noop.changed_pixels == 0 && blank->can_undo() &&
                  blank->data.active_plane()->raster->tiles.size() == 1 &&
                  *blank->data.active_plane()->raster->tiles.at({0, 0}) ==
                      Bytes(blank->data.active_plane()->raster->tile_bytes(), 0),
              "zero coverage COW is geometric history but no native visible pixel change");
        auto edge = doc(257, 257, td);
        tool.capture(source, 0, 0, {1, 1});
        cfg = settings(2);
        cfg.pattern = 1;
        auto prefetch = tool.begin(edge, cfg, {255, 255});
        check(prefetch->finish({255, 255}).changed_pixels == 4 &&
                  edge->data.active_plane()->raster->tiles.size() == 3 &&
                  edge->data.active_plane()->raster->tiles.contains({1, 0}) &&
                  edge->data.active_plane()->raster->tiles.contains({1, 1}),
              "coverage circle row-end NextX/NextY materializes exact physical neighbor blocks");
        edge->undo();
        check(edge->data.active_plane()->raster->tiles.empty(), "coverage prefetch Undo restores absent blocks");
        edge->redo();
        check(edge->data.active_plane()->raster->tiles.size() == 3,
              "coverage prefetch Redo restores neighbor topology");
        auto stopped = doc(1, 1, td);
        tool.capture(source, 0, 0, {3, 3});
        auto pending = tool.begin(stopped, settings(1), {0, 0});
        std::stop_source stop;
        stop_on_allocate = &stop;
        const auto cancelled = pending->finish({0, 0}, stop.get_token());
        stop_on_allocate = nullptr;
        check(cancelled.cancelled && !stopped->can_undo() && stopped->data.active_plane()->raster->tiles.empty(),
              "coverage allocation cancellation publishes no bytes/history");
        auto wrong = doc(1, 1, td);
        wrong->data.active_plane()->raster->color_order = 3;
        throws([&] { tool.begin(wrong, settings(1), {0, 0}); }, "coverage target requires canonical order0");
    }
    auto source = doc(5, 1, 32);
    fill(*source, R);
    auto target = doc(5, 1, 2);
    for (int x = 0; x < 5; ++x)
        source_value(*target->data.active_plane()->raster, x, 0, std::array<unsigned, 5>{0, 1, 2, 3, 0}[x]);
    StampTool tool;
    tool.capture(source, 0, 0, {0, 0});
    auto cfg = settings(1, 0);
    cfg.mask_mode = 1;
    const auto masked = tool.begin(target, cfg, {0, 0})->finish({4, 0});
    check(masked.changed_pixels == 3, "native target2 mask treats codes0/1 as equal transmit");
    coverage_map(*target->data.active_plane()->raster, std::array<unsigned, 5>{3, 3, 2, 3, 3});
    fill(*source, Pixel::rgba8(255, 255, 255, 0));
    for (int mode : {1, 4, 5}) {
        auto white = doc(5, 1, 2);
        white->data.active_plane()->common.opacity_mode = mode;
        for (int x = 0; x < 5; ++x)
            source_value(*white->data.active_plane()->raster, x, 0, std::array<unsigned, 5>{2, 3, 2, 0, 1}[x]);
        tool.capture(source, 0, 0, {0, 0});
        const auto result = tool.begin(white, cfg, {0, 0})->finish({4, 0});
        check(result.changed_pixels == (mode == 4 ? 3 : 2),
              "target2 live mask distinguishes native white/black except AlphaOnly alpha predicate");
        coverage_map(*white->data.active_plane()->raster, std::array<unsigned, 5>{0, mode == 4 ? 0u : 3u, 0, 0, 1});
    }
    auto transmit = doc(1, 1, 2);
    source_value(*transmit->data.active_plane()->raster, 0, 0, 1);
    tool.capture(source, 0, 0, {0, 0});
    const auto result = tool.begin(transmit, settings(1), {0, 0})->finish({0, 0});
    check(result.performed && result.changed_pixels == 0 &&
              stored_value(*transmit->data.active_plane()->raster, 0, 0) == 0 && transmit->can_undo(),
          "target2 code1-to0 is storage-only native transmit normalization");
    transmit->undo();
    check(stored_value(*transmit->data.active_plane()->raster, 0, 0) == 1, "storage-only Undo restores original code1");
    transmit->redo();
    check(stored_value(*transmit->data.active_plane()->raster, 0, 0) == 0,
          "storage-only Redo restores normalized code0");
    fill(*source, R);
    auto white = doc(1, 1, 2);
    source_value(*white->data.active_plane()->raster, 0, 0, 2);
    tool.capture(source, 0, 0, {0, 0});
    const auto black = tool.begin(white, settings(1), {0, 0})->finish({0, 0});
    check(black.performed && black.changed_pixels == 1 && stored_value(*white->data.active_plane()->raster, 0, 0) == 3,
          "target2 white-to-black counts RGB change despite equal opaque alpha");
    white->undo();
    check(stored_value(*white->data.active_plane()->raster, 0, 0) == 2,
          "opaque color Undo restores original white code2");
}
void rgb_target_contracts() {
    for (int sd : {1, 2, 8, 16, 24, 32, 64})
        for (int td : {16, 24})
            for (int mode : {1, 4, 5})
                for (int opacity : {0, -7})
                    for (int hardness : {0, 100}) {
                        auto source = doc(8, 1, sd), target = doc(8, 1, td);
                        const std::array<unsigned, 8> stored =
                            sd == 2    ? std::array<unsigned, 8>{0, 1, 2, 3, 3, 2, 1, 0}
                            : sd == 8  ? std::array<unsigned, 8>{0, 126, 127, 128, 255, 254, 1, 0}
                            : sd == 16 ? std::array<unsigned, 8>{0xff00, 0xc801, 0x007f, 0x1180,
                                                                 0xf1fe, 0x03ff, 0x7f80, 0xff7f}
                                       : std::array<unsigned, 8>{0x030201, 0x0001ff, 0x01ff00, 0x312111,
                                                                 0xfd07c9, 0,        0xffffff, 0x81807f};
                        const std::array<unsigned, 8> colors =
                            sd == 1 || sd == 8 ? std::array<unsigned, 8>{0, 0, 0, 0, 0, 0, 0, 0}
                            : sd == 2          ? std::array<unsigned, 8>{0, 0, 0xffffff, 0, 0, 0xffffff, 0, 0}
                            : sd == 16         ? std::array<unsigned, 8>{0xffffff, 0xc8c8c8, 0,        0x111111,
                                                                         0xf1f1f1, 0x030303, 0x7f7f7f, 0xffffff}
                            : sd == 24         ? stored
                                               : std::array<unsigned, 8>{0xff0000, 0x00ff00, 0x0000ff, 0xffffff,
                                                                         0x312111, 0,        0x7f7f7f, 0x030201};
                        const std::array<unsigned, 8> gray =
                            sd == 1 || sd == 8 ? std::array<unsigned, 8>{0, 0, 0, 0, 0, 0, 0, 0}
                            : sd == 2          ? std::array<unsigned, 8>{0, 0, 255, 0, 0, 255, 0, 0}
                            : sd == 16         ? std::array<unsigned, 8>{255, 200, 0, 17, 241, 3, 127, 255}
                            : sd == 24         ? std::array<unsigned, 8>{1, 73, 145, 30, 97, 0, 255, 127}
                                               : std::array<unsigned, 8>{36, 145, 72, 255, 30, 0, 127, 1};
                        for (int x = 0; x < 8; ++x) {
                            if (sd == 1)
                                bit(*source->data.active_plane()->raster, x, 0, (0x3au & (0x80u >> x)) != 0);
                            else if (sd <= 24)
                                source_value(*source->data.active_plane()->raster, x, 0, stored[x]);
                            else {
                                const auto c = colors[x];
                                const unsigned a = std::array<unsigned, 8>{0, 1, 127, 128, 254, 255, 1, 0}[x];
                                source->data.active_plane()->raster->set_pixel(
                                    x, 0,
                                    sd == 32
                                        ? Pixel::rgba8(c >> 16, (c >> 8) & 255, c & 255, a)
                                        : Pixel{std::uint16_t((c >> 16) * 256), std::uint16_t(((c >> 8) & 255) * 256),
                                                std::uint16_t((c & 255) * 256), std::uint16_t(a * 256)});
                            }
                            source_value(*target->data.active_plane()->raster, x, 0, td == 16 ? 0xd530 : 0x090807);
                        }
                        const auto source_before = *source->data.active_plane()->raster->tiles.at({0, 0});
                        const auto old = target->data.active_plane()->raster->tiles.at({0, 0});
                        const auto preimage = *old;
                        target->data.active_plane()->common.opacity_mode = mode;
                        StampTool tool;
                        tool.capture(source, 0, 0, {0, 0});
                        auto cfg = settings(1, 0);
                        cfg.pattern = 1;
                        cfg.hardness = hardness;
                        cfg.pressure_on_opacity = opacity;
                        auto stroke = tool.begin_sample(target, cfg, {0, 0}, 0);
                        const auto done = stroke->finish({7, 0});
                        std::array<unsigned, 8> expected;
                        for (int x = 0; x < 8; ++x)
                            expected[x] = td == 16 ? 255 | (gray[x] << 8) : colors[x];
                        check(
                            done.performed && done.changed_pixels == 8 && done.dabs_emitted == 8,
                            "Do24 directly writes opaque gray/RGB across all sources and ignores source alpha/opacity/Gaussian color weights");
                        rgb_storage_map(*target->data.active_plane()->raster, expected);
                        check(*old == preimage &&
                                  *source->data.active_plane()->raster->tiles.at({0, 0}) == source_before,
                              "Do24 COW leaves full source and target preimage unchanged");
                        auto preview = stroke->raster();
                        (*preview.tiles.at({0, 0}))[0] ^= 255;
                        check(stroke->raster().same_pixels(*target->data.active_plane()->raster),
                              "Do24 preview is detached");
                        target->undo();
                        check(*target->data.active_plane()->raster->tiles.at({0, 0}) == preimage && !target->can_undo(),
                              "Do24 one Undo restores exact raw backing");
                        target->redo();
                        rgb_storage_map(*target->data.active_plane()->raster, expected);
                    }
    auto source = doc(4, 4, 32);
    fill(*source, Pixel::rgba8(0, 255, 0, 0));
    auto cfg = settings(1, 0);
    cfg.mask_mode = 1;
    StampTool tool;
    for (int mode : {1, 4, 5}) {
        auto target = doc(4, 1, 16);
        target->data.active_plane()->common.opacity_mode = mode;
        for (int x = 0; x < 4; ++x)
            source_value(*target->data.active_plane()->raster, x, 0,
                         std::array<unsigned, 4>{0x11ff, 0xeeff, 0x1100, 0xee00}[x]);
        tool.capture(source, 0, 0, {0, 0});
        check(tool.begin(target, cfg, {0, 0})->finish({3, 0}).changed_pixels == (mode == 4 ? 2 : 1),
              "native target16 mask compares gray plus alpha or AlphaOnly alpha");
        rgb_storage_map(*target->data.active_plane()->raster,
                        std::array<unsigned, 4>{0x91ff, mode == 4 ? 0x91ffu : 0xeeffu, 0x1100, 0xee00});
    }
    auto transparent = doc(2, 1, 16);
    source_value(*transparent->data.active_plane()->raster, 0, 0, 0x1100);
    source_value(*transparent->data.active_plane()->raster, 1, 0, 0xee00);
    tool.capture(source, 0, 0, {0, 0});
    check(tool.begin(transparent, cfg, {0, 0})->finish({1, 0}).changed_pixels == 2,
          "native target16 mask equates two alpha0 gray colors");
    rgb_storage_map(*transparent->data.active_plane()->raster, std::array<unsigned, 2>{0x91ff, 0x91ff});
    auto masked_white = doc(4, 4, 24);
    tool.capture(source, 0, 0, {2, 2});
    cfg = settings(4);
    cfg.mask_mode = 1;
    auto materialized = tool.begin(masked_white, cfg, {2, 2});
    const auto white = materialized->finish({2, 2});
    check(
        white.performed && white.changed_pixels == 16 &&
            *masked_white->data.active_plane()->raster->tiles.at({0, 0}) == Bytes(196608, 255),
        "missing24 begin reference is zero while live RW mask sees white COW; fully masked materialization changes logical colors");
    masked_white->undo();
    check(masked_white->data.active_plane()->raster->tiles.empty(), "white COW Undo restores absent tile");
    masked_white->redo();
    check(*masked_white->data.active_plane()->raster->tiles.at({0, 0}) == Bytes(196608, 255),
          "white COW Redo restores full padding");
    for (int td : {16, 24}) {
        auto black_source = doc(1, 1, 8);
        source_value(*black_source->data.active_plane()->raster, 0, 0, 0);
        auto target = doc(1, 1, td);
        tool.capture(black_source, 0, 0, {0, 0});
        cfg = settings(1);
        cfg.pressure_on_opacity = 1;
        auto session = tool.begin_sample(target, cfg, {0, 0}, 0);
        check(session->finish({0, 0}).changed_pixels == 1 && target->data.active_plane()->raster->tiles.size() == 1,
              "alpha0 source and opacity0 Do24 produce a stored opaque black sample");
        const auto live = *target->data.active_plane()->raster->tiles.at({0, 0});
        check(td == 16 ? live[0] == 255 && live[1] == 0 &&
                             std::all_of(live.begin() + 2, live.end(), [](auto b) { return b == 0; })
                       : live[0] == 0 && live[1] == 0 && live[2] == 0 &&
                             std::all_of(live.begin() + 3, live.end(), [](auto b) { return b == 255; }),
              "new Do24 tile has native zero16 or white24 full backing");
        const auto saved = decode_cel(encode_cel(target->data));
        check(td == 16 ? saved.layers[0].planes[0].raster->tiles.size() == 1
                       : saved.layers[0].planes[0].raster->tiles.empty(),
              "canonical save retains opaque16 alpha and prunes logical black24 despite white padding");
        check(*target->data.active_plane()->raster->tiles.at({0, 0}) == live,
              "canonical encoding does not optimize live history content");
        target->undo();
        check(target->data.active_plane()->raster->tiles.empty(), "Do24 opaque black Undo restores absent backing");
        target->redo();
        check(*target->data.active_plane()->raster->tiles.at({0, 0}) == live,
              "Do24 opaque black Redo restores raw backing before save");
        auto crossing_source = doc(258, 1, 24);
        for (int x = 254; x < 258; ++x)
            source_value(*crossing_source->data.active_plane()->raster, x, 0,
                         std::array<unsigned, 4>{0xff0000, 0x00ff00, 0x0000ff, 0xffffff}[x - 254]);
        auto crossing_target = doc(4, 1, td);
        tool.capture(crossing_source, 0, 0, {254, 0});
        check(tool.begin(crossing_target, settings(1, 0), {0, 0})->finish({3, 0}).performed,
              "Do24 reads source RGB across physical block256");
        rgb_storage_map(*crossing_target->data.active_plane()->raster,
                        td == 16 ? std::array<unsigned, 4>{0x24ff, 0x91ff, 0x48ff, 0xffff}
                                 : std::array<unsigned, 4>{0xff0000, 0x00ff00, 0x0000ff, 0xffffff});
        crossing_source->data.active_plane()->raster->tiles.erase({1, 0});
        auto unchanged = doc(4, 1, td);
        const auto initial = *unchanged->data.active_plane()->raster;
        tool.capture(crossing_source, 0, 0, {254, 0});
        auto failed = tool.begin(unchanged, settings(1, 0), {0, 0});
        check(failed->update({1, 0}).accepted, "Do24 private writes precede late source refusal");
        const auto denied = failed->finish({3, 0});
        check(!denied.performed && !denied.error.empty() && !unchanged->can_undo() &&
                  unchanged->data.active_plane()->raster->same_pixels(initial) && failed->raster().same_pixels(initial),
              "Do24 late source refusal publishes no partial raw backing or history");
    }
}
}  // namespace
int main() {
    try {
        bit_target_contracts();
        bit_source_contracts();
        packed_source_contracts();
        coverage_target_contracts();
        rgb_target_contracts();
        for (int sd : {32, 64})
            for (int td : {32, 64}) {
                auto source = colors(sd), target = doc(5, 4, td);
                fill(*target, D);
                StampTool tool;
                tool.capture(source, 0, 0, {1, 1});
                auto session = tool.begin(target, settings(), {3, 2});
                check(!target->can_undo() && target->data.active_plane()->raster->pixel(2, 1) == D, "begin only seeds");
                const auto done = session->finish({3, 2});
                check(done.performed && done.dabs_emitted == 1 && done.dirty == Rect{2, 1, 2, 2} &&
                          done.changed_pixels == 4,
                      "unclipped2x2 source map and geometric damage");
                const std::vector<Pixel> expected{D, D, D, D, D, D, D, R, G, D, D, D, B, T, D, D, D, D, D, D};
                map(*target->data.active_plane()->raster, expected);
                check(session->raster().pixel(3, 2) == T, "finished preview remains frozen");
                target->undo();
                check(target->data.active_plane()->raster->pixel(3, 2) == D && !target->can_undo(), "one raster undo");
                target->redo();
                map(*target->data.active_plane()->raster, expected);
                tool.capture(source, 0, 0, {0, 0});
                auto erase_target = doc(5, 4, td);
                fill(*erase_target, D);
                auto erase = tool.begin(erase_target, settings(), {3, 2});
                check(erase->finish({3, 2}).performed, "offsource clone admitted");
                const std::vector<Pixel> blankmap{D, D, D,       D, D, D, D, Pixel{}, Pixel{}, D,
                                                  D, D, Pixel{}, R, D, D, D, D,       D,       D};
                map(*erase_target->data.active_plane()->raster, blankmap);
                auto edge = doc(3, 3, td);
                fill(*edge, D);
                tool.capture(source, 0, 0, {1, 1});
                auto clipped = tool.begin(edge, settings(4), {0, 0});
                const auto c = clipped->finish({0, 0});
                check(c.performed && c.dirty == Rect{0, 0, 2, 2}, "native clipped square damage");
                const std::vector<Pixel> edge_map{Pixel{}, Pixel{}, D, Pixel{}, R, D, D, D, D};
                map(*edge->data.active_plane()->raster, edge_map);
            }
        for (int depth : {32, 64}) {
            auto d = doc(6, 1, depth);
            auto& r = *d->data.active_plane()->raster;
            for (int i = 0; i < 6; ++i)
                r.set_pixel(i, 0, std::array<Pixel, 6>{R, G, B, W, D, D}[std::size_t(i)]);
            StampTool tool;
            tool.capture(d, 0, 0, {0, 0});
            auto s = tool.begin(d, settings(1), {1, 0});
            check(s->update({3, 0}).accepted && d->data.active_plane()->raster->pixel(2, 0) == B,
                  "update paints detached candidate only");
            auto preview = s->raster();
            (*preview.tiles.begin()->second)[0] ^= 0xff;
            check(s->raster().pixel(1, 0) == R,
                  "public preview mutation cannot corrupt private source/preimage/candidate");
            const auto end = s->finish({3, 0});
            check(end.performed && end.dabs_emitted == 4, "radius0 emits all inclusive move and finish candidates");
            const std::array<Pixel, 6> expected{R, R, G, B, D, D};
            map(*d->data.active_plane()->raster, expected);
            auto second = tool.begin(d, settings(1), {4, 0});
            check(second->finish({4, 0}).performed && d->data.active_plane()->raster->pixel(4, 0) == B,
                  "persistent alignment reads fresh stroke preimage");
            tool.capture(d, 0, 0, {0, 0});
            auto reset = tool.begin(d, settings(1), {5, 0});
            check(reset->finish({5, 0}).performed && d->data.active_plane()->raster->pixel(5, 0) == R,
                  "recapture resets firstdestination anchor");
            auto blank = doc(1, 1, depth), src = doc(1, 1, depth);
            tool.capture(src, 0, 0, {0, 0});
            auto same = tool.begin(blank, settings(1), {0, 0});
            const auto identical = same->finish({0, 0});
            check(identical.performed && identical.changed_pixels == 0 &&
                      blank->data.active_plane()->raster->tiles.size() == 1 && blank->can_undo(),
                  "samevalue blank materializes physicaltile and native geometryhistory");
            blank->undo();
            check(blank->data.active_plane()->raster->tiles.empty(), "undo absenttile");
            blank->redo();
            check(blank->data.active_plane()->raster->tiles.size() == 1, "redo presentblanktile");
            auto outside = doc(3, 3, depth);
            tool.capture(src, 0, 0, {0, 0});
            auto os = tool.begin(outside, settings(4), {-10, -10});
            const auto noop = os->finish({-10, -10});
            check(!noop.performed && !outside->can_undo() && outside->data.active_plane()->raster->tiles.empty() &&
                      noop.dabs_emitted == 1,
                  "wholeoffclip advancesdab but nohistory");
            auto live = colors(depth), target = doc(3, 3, depth);
            tool.capture(live, 0, 0, {0, 0});
            live->data.active_plane()->raster->set_pixel(0, 0, B);
            auto fresh = tool.begin(target, settings(1), {1, 1});
            check(fresh->finish({1, 1}).performed && target->data.active_plane()->raster->pixel(1, 1) == B,
                  "crossplane pixels are live at begin not Alt-time frozen");
            auto cancelled = tool.begin(target, settings(1), {2, 1});
            check(cancelled->update({2, 2}).accepted, "cancellable candidate advanced");
            cancelled->cancel();
            check(target->data.active_plane()->raster->pixel(2, 2).a == 0, "explicitcancel leaves target untouched");
            std::stop_source stop;
            auto token = tool.begin(target, settings(1), {2, 1});
            stop.request_stop();
            check(token->finish({2, 1}, stop.get_token()).cancelled &&
                      target->data.active_plane()->raster->pixel(2, 1).a == 0,
                  "stop before finish publishes nothing");
            auto stale = tool.begin(target, settings(1), {2, 1});
            live->data.active_plane()->raster->set_pixel(0, 0, G);
            check(stale->finish({2, 1}).stale && target->data.active_plane()->raster->pixel(2, 1).a == 0,
                  "sourcecontent edit invalidatesstroke");
            auto target_stale = tool.begin(target, settings(1), {2, 1});
            target->data.layers[0].common.color = 7;
            check(target_stale->update({2, 2}).stale, "inactive metadata change detected");
            for (bool source : {false, true}) {
                auto htarget = doc(3, 3, depth);
                tool.capture(live, 0, 0, {0, 0});
                auto hstroke = tool.begin(htarget, settings(1), {1, 1});
                auto owner = source ? live : htarget;
                owner->data.layers[0].runtime_vector_high_water[1] = 63;
                check(
                    hstroke->finish({1, 1}).stale && !htarget->can_undo() &&
                        htarget->data.active_plane()->raster->tiles.empty() &&
                        owner->data.layers[0].runtime_vector_high_water[1] == 63,
                    "allocator-only source/target mutation invalidates Stamp publication and preserves foreign live H");
            }
            auto recapture = tool.begin(target, settings(1), {2, 1});
            tool.capture(live, 0, 0, {1, 0});
            check(recapture->finish({2, 1}).stale, "capture epoch invalidates existing session");
            auto alias_source = colors(depth), alias_target = doc(3, 3, depth);
            auto alias = alias_source->data.active_plane()->raster->tiles.begin()->second;
            tool.capture(alias_source, 0, 0, {0, 0});
            auto alias_s = tool.begin(alias_target, settings(1), {0, 0});
            (*alias)[0] ^= 1;
            check(alias_s->finish({0, 0}).stale, "mutating shared source tile alias detected by privatebytes");
            fill(*alias_target, D);
            auto dstalias = alias_target->data.active_plane()->raster->tiles.begin()->second;
            auto alias_d = tool.begin(alias_target, settings(1), {0, 0});
            (*dstalias)[0] ^= 1;
            check(alias_d->finish({0, 0}).stale, "mutating target tile alias detected");
            auto original = std::make_shared<Bytes>(Bytes{7, 8, 9});
            alias_target->data.original = original;
            auto raw = tool.begin(alias_target, settings(1), {0, 0});
            (*original)[1] = 17;
            check(raw->finish({0, 0}).stale, "mutable original-byte alias detected");
            auto mask = std::make_shared<BinaryMask>(3, 3);
            alias_target->region_selection.mask = mask;
            auto masked = tool.begin(alias_target, settings(1), {0, 0});
            mask->set(1, 1);
            check(masked->finish({0, 0}).stale, "inactive cleared-carrier mutable mask alias detected");
            alias_target->region_selection.mask.reset();
            auto inactive = settings(1);
            inactive.width_mm = std::numeric_limits<double>::quiet_NaN();
            inactive.hardness = std::numeric_limits<int>::min();
            auto unused = tool.begin(alias_target, inactive, {0, 0});
            check(unused->finish({0, 0}).performed, "inactive mmNaN and forced hardness ignored");
            auto middle = doc(16, 16, depth);
            auto ms = tool.begin(middle, settings(10), {8, 8});
            std::stop_source midstop;
            stop_on_allocate = &midstop;
            const auto midway = ms->finish({8, 8}, midstop.get_token());
            stop_on_allocate = nullptr;
            check(midway.cancelled && !middle->can_undo() && middle->data.active_plane()->raster->tiles.empty(),
                  "stop raised during private tile allocation publishes no partial dab");
            auto history = doc(3, 3, depth);
            tool.capture(live, 0, 0, {0, 0});
            auto hs = tool.begin(history, settings(1), {0, 0});
            fail_after = 0;
            const auto allocation = hs->finish({0, 0});
            fail_after = -1;
            check(!allocation.performed && !allocation.error.empty() && !history->can_undo() &&
                      history->data.active_plane()->raster->tiles.empty(),
                  "allocation failure in candidate never publishes");
            // Exhaust every allocation position through publication; each rejected
            // run leaves target and history unchanged, including commit allocation.
            bool succeeded{};
            for (long fault = 0; fault < 40 && !succeeded; ++fault) {
                auto f = doc(1, 1, depth);
                auto fs = tool.begin(f, settings(1), {0, 0});
                fail_after = fault;
                const auto result = fs->finish({0, 0});
                fail_after = -1;
                succeeded = result.performed;
                if (!succeeded)
                    check(!f->can_undo() && f->data.active_plane()->raster->tiles.empty(),
                          "all finish allocation failure points rollback");
            }
            check(succeeded, "allocation fault sweep reaches successful commit");
        }
        for (int depth : {32, 64}) {
            auto source = doc(8, 3, depth), target = doc(8, 3, depth);
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 8; ++x)
                    source->data.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(unsigned(x + 1), 0, 0));
            StampTool spacing;
            spacing.capture(source, 0, 0, {1, 1});
            auto spaced = spacing.begin(target, settings(2, 200), {1, 1});
            check(spaced->update({5, 1}).dabs_emitted == 2, "spacing4 emits first and fifth candidate");
            check(spaced->update({5, 1}).dabs_emitted == 2, "samepointmove does not advance");
            check(spaced->finish({5, 1}).dabs_emitted == 2,
                  "positive spacing preserves phase with no forced terminal dab");
            const Pixel C1 = Pixel::rgba8(1, 0, 0), C2 = Pixel::rgba8(2, 0, 0), C5 = Pixel::rgba8(5, 0, 0),
                        C6 = Pixel::rgba8(6, 0, 0);
            const std::vector<Pixel> expected{C1,      C2,      Pixel{}, Pixel{}, C5,      C6,      Pixel{}, Pixel{},
                                              C1,      C2,      Pixel{}, Pixel{}, C5,      C6,      Pixel{}, Pixel{},
                                              Pixel{}, Pixel{}, Pixel{}, Pixel{}, Pixel{}, Pixel{}, Pixel{}, Pixel{}};
            map(*target->data.active_plane()->raster, expected);
            auto zero = doc(8, 3, depth);
            spacing.capture(source, 0, 0, {1, 1});
            auto every = spacing.begin(zero, settings(2, 0), {1, 1});
            check(every->update({5, 1}).dabs_emitted == 5 && every->finish({5, 1}).dabs_emitted == 6,
                  "Interval0 emits every candidate including repeated endpoint");
            auto odd = doc(3, 3, depth);
            spacing.capture(source, 0, 0, {1, 1});
            auto o = spacing.begin(odd, settings(3), {1, 1});
            check(o->finish({1, 1}).dirty == Rect{0, 0, 2, 2}, "Px3 SAR1 has square side2");
            auto nullradius = doc(3, 3, depth);
            spacing.capture(source, 0, 0, {1, 1});
            auto n = spacing.begin(nullradius, settings(0), {1, 1});
            check(n->finish({1, 1}).dirty == Rect{1, 1, 1, 1}, "Px0 native minimum side1");
            auto negative = doc(3, 3, depth);
            fill(*negative, D);
            spacing.capture(colors(depth), 0, 0, {1, 1});
            auto edge = spacing.begin(negative, settings(4), {-1, -1});
            check(edge->finish({-1, -1}).dirty == Rect{0, 0, 1, 1}, "negative centre sourceStart precedes clipping");
            const std::vector<Pixel> negative_map{Pixel{}, D, D, D, D, D, D, D, D};
            map(*negative->data.active_plane()->raster, negative_map);
            auto nan = doc(1, 1, depth);
            nan->data.base.lengths[15].value = std::bit_cast<double>(0x7ff8000000001234ull);
            spacing.capture(source, 0, 0, {0, 0});
            auto normal = spacing.begin(nan, settings(1), {0, 0});
            check(normal->finish({0, 0}).performed, "inactive metadata NaN matching bits remains current");
            nan->undo();
            check(std::bit_cast<std::uint64_t>(nan->data.base.lengths[15].value) == 0x7ff8000000001234ull,
                  "undo preserves inactiveNaN payload");
            spacing.capture(source, 0, 0, {0, 0});
            auto payload = spacing.begin(nan, settings(1), {0, 0});
            nan->data.base.lengths[15].value = std::bit_cast<double>(0x7ff8000000001235ull);
            check(payload->finish({0, 0}).stale, "NaN payload edit detected");
        }
        for (int depth : {32, 64}) {
            auto together = doc(3, 3, depth);
            fill(*together, R);
            auto extra = together->data.layers[0].planes[0];
            extra.raster = Raster(3, 3, depth);
            together->data.layers[0].planes.push_back(std::move(extra));
            StampTool local;
            local.capture(together, 0, 0, {0, 0});
            together->data.layers[0].current_plane = 1;
            auto cross = local.begin(together, settings(1), {1, 1});
            check(cross->finish({1, 1}).performed && together->data.layers[0].planes[1].raster->pixel(1, 1) == R &&
                      together->data.layers[0].planes[0].raster->pixel(1, 1) == R,
                  "capture reads bound source plane despite activeplane change");
            auto replacement = together->data.layers[0].planes;
            together->data.layers[0].planes = std::move(replacement);
            throws([&] { local.begin(together, settings(1), {1, 1}); },
                   "captured plane object replacement rejects safely");
        }
        for (int depth : {32, 64}) {
            auto source = doc(1, 1, depth), target = doc(100, 1, depth);
            fill(*source, G);
            fill(*target, D);
            StampTool precise;
            precise.capture(source, 0, 0, {50, 50});
            auto s = precise.begin(target, settings(100, 7), {0, 0});
            const auto result = s->finish({7, 0});
            check(result.performed && result.dabs_emitted == 1 && result.dirty == Rect{0, 0, 50, 1} &&
                      result.changed_pixels == 50,
                  "native DOUBLE spacing7.000000000000001 discards candidate atdistance7");
            check(target->data.active_plane()->raster->pixel(0, 0) == G,
                  "sourceStart retains first sourcecell under numeric spacing oracle");
            for (int x = 1; x < 50; ++x)
                check(target->data.active_plane()->raster->pixel(x, 0) == Pixel{},
                      "firstdab missing-source copy erases");
            for (int x = 50; x < 100; ++x)
                check(target->data.active_plane()->raster->pixel(x, 0) == D,
                      "discarded second dab does not extend pixel limit");
        }
        for (int depth : {32, 64}) {
            auto source = colors(depth), target = doc(3, 3, depth);
            source->data.layers[0].common.x = -30;
            source->data.layers[0].common.y = 40;
            target->data.layers[0].common.x = 100;
            target->data.layers[0].common.y = -50;
            target->data.active_plane()->common.x = 500;
            target->data.active_plane()->common.y = -800;
            target->data.active_plane()->common.position[0] = {999, 2, 72};
            StampTool local;
            local.capture(source, 0, 0, {0, 0});
            auto s = local.begin(target, settings(1), {1, 1});
            const auto result = s->finish({1, 1});
            check(result.performed && result.dirty == Rect{1, 1, 1, 1} &&
                      result.document_damage == Rect{101, -49, 1, 1},
                  "owner-local damage adds cached owner point and ignores plane metadata offsets");
            check(target->data.active_plane()->raster->pixel(1, 1) == R && target->data.active_plane()->common.x == 500,
                  "source/local sampling independent of owner document origins and inactive plane positions");
        }
        for (int sd : {32, 64})
            for (int td : {32, 64}) {
                auto source = doc(2, 1, sd), target = doc(5, 4, td);
                source->data.active_plane()->raster->set_pixel(0, 0, R);
                source->data.active_plane()->raster->set_pixel(1, 0, G);
                auto& bytes = *source->data.active_plane()->raster->tiles.begin()->second;
                const std::size_t offset = std::size_t(sd / 8) * 2;
                for (int i = 0; i < sd / 8; ++i)
                    bytes[offset + std::size_t(i)] = 0;
                bytes[offset] = 255;
                if (sd == 64) {
                    bytes[offset + 1] = 255;
                    bytes[offset + 6] = bytes[offset + 7] = 255;
                } else
                    bytes[offset + 3] = 255;
                const auto vertical = std::size_t(256) * std::size_t(sd / 8);
                for (int c = 0; c < sd / 8; ++c)
                    bytes[vertical + std::size_t(c)] = 255;
                fill(*target, D);
                StampTool cursor;
                cursor.capture(source, 0, 0, {1, 0});
                auto s = cursor.begin(target, settings(4), {2, 2});
                const auto result = s->finish({2, 2});
                check(result.performed && result.dirty == Rect{0, 0, 4, 4}, "physical source cursor reported geometry");
                const std::vector<Pixel> literal{Pixel{}, Pixel{}, Pixel{}, Pixel{}, D,       Pixel{}, Pixel{},
                                                 Pixel{}, Pixel{}, D,       Pixel{}, R,       G,       B,
                                                 D,       Pixel{}, Pixel{}, Pixel{}, Pixel{}, D};
                map(*target->data.active_plane()->raster, literal);
                auto unbound = doc(1, 1, td);
                cursor.capture(source, 0, 0, {2, 0});
                auto outside = cursor.begin(unbound, settings(1), {0, 0});
                check(outside->finish({0, 0}).performed && unbound->data.active_plane()->raster->pixel(0, 0) == Pixel{},
                      "row starting at logicalright cannot bind existing padding");
            }
        for (int depth : {32, 64}) {
            auto source = doc(1, 1, depth), target = doc(257, 1, depth);
            fill(*source, R);
            StampTool next;
            next.capture(source, 0, 0, {0, 0});
            auto s = next.begin(target, settings(1), {255, 0});
            const auto result = s->finish({255, 0});
            const auto& raster = *target->data.active_plane()->raster;
            check(result.performed && result.dirty == Rect{255, 0, 1, 1} && result.changed_pixels == 1,
                  "lastpixel cursor allocation leaves geometric damage unchanged");
            check(raster.tiles.size() == 2 && raster.tiles.contains({0, 0}) && raster.tiles.contains({1, 0}) &&
                      raster.pixel(255, 0) == R && raster.pixel(256, 0) == Pixel{},
                  "native lastNextX materializes unpainted nextphysicaltile");
            for (int y = 0; y < 256; ++y)
                for (int x = 0; x < 256; ++x) {
                    const auto& b = *raster.tiles.at({1, 0});
                    const auto off = (std::size_t(y) * 256 + x) * std::size_t(depth / 8);
                    if (depth == 32) {
                        if (b[off] != 255 || b[off + 1] != 255 || b[off + 2] != 255 || b[off + 3] != 0)
                            throw std::runtime_error("nexttile32 notwhiteA0");
                    } else {
                        for (int c = 0; c < 6; ++c)
                            if (b[off + std::size_t(c)] != 255)
                                throw std::runtime_error("nexttile64 notwhiteRGB");
                        if (b[off + 6] || b[off + 7])
                            throw std::runtime_error("nexttile64 notA0");
                    }
                }
            check(true, "all physicalcells of unpainted nexttile remain WHITE/A0");
            target->undo();
            check(target->data.active_plane()->raster->tiles.empty(),
                  "modern fullsnapshot undo restores absent pre-stroke tiles");
            target->redo();
            check(target->data.active_plane()->raster->tiles.size() == 2,
                  "modern fullsnapshot redo restores extra cursor tile");
        }
        auto repeated = doc(1, 1, 64);
        fill(*repeated, R);
        auto shared = repeated->data.layers[0].planes[0];
        repeated->data.layers[0].planes.resize(600, shared);
        StampTool stamp;
        stamp.capture(repeated, 0, 0, {0, 0});
        auto copy_target = doc(1, 1, 64);
        auto result = stamp.begin(copy_target, settings(1), {0, 0})->finish({0, 0});
        check(result.performed && copy_target->data.active_plane()->raster->pixel(0, 0) == R,
              "stamp through aliased plane backing");
        copy_target->undo();
        check(copy_target->data.active_plane()->raster->tiles.empty() &&
                  repeated->data.active_plane()->raster->pixel(0, 0) == R,
              "stamp undo preserves shared source tiles");
        auto low = doc(1, 1, 64);
        const Pixel literal{0x1234, 0x5678, 0x9abc, 0x00ff};
        low->data.active_plane()->raster->set_pixel(0, 0, literal);
        for (int depth : {32, 64}) {
            auto target = doc(1, 1, depth);
            StampTool tool;
            tool.capture(low, 0, 0, {0, 0});
            auto s = tool.begin(target, settings(1), {0, 0});
            check(s->finish({0, 0}).performed, "lowWORDsourcecopy admitted");
            check(target->data.active_plane()->raster->pixel(0, 0) ==
                      (depth == 64 ? literal : Pixel::rgba8(0x12, 0x56, 0x9a, 0)),
                  "fullWORD64/highbyte32 including alpha0 latentRGB");
        }
        // Independent Pattern1/pressure/Gaussian source literals, never rendered
        // by the production kernel to generate these expected values.
        for (int depth : {32, 64})
            for (int flag : {1, -7, 2}) {
                auto source = doc(8, 8, 32), target = doc(8, 8, depth);
                fill(*target, D);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        source->data.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(10 + x, 20 + y, 30 + x + y));
                StampTool tool;
                tool.capture(source, 0, 0, {4, 4});
                auto cfg = settings(6);
                cfg.pattern = 1;
                cfg.pressure_on = flag;
                auto stroke = tool.begin_sample(target, cfg, {4, 4}, .5);
                check(stroke->update_sample({4, 4}, 0).dabs_emitted == 0, "duplicate move ignores changed pressure");
                const auto result = stroke->finish({4, 4});
                check(result.performed && result.dabs_emitted == 1 && result.changed_pixels == 5 &&
                          result.dirty == Rect{3, 3, 3, 3},
                      "size .5 click retains previous pressure on release");
                std::vector<Pixel> expected(64, D);
                expected[3 * 8 + 4] = Pixel::rgba8(13, 22, 35);
                expected[4 * 8 + 3] = Pixel::rgba8(12, 23, 35);
                expected[4 * 8 + 4] = Pixel::rgba8(13, 23, 36);
                expected[4 * 8 + 5] = Pixel::rgba8(14, 23, 37);
                expected[5 * 8 + 4] = Pixel::rgba8(13, 24, 37);
                map(*target->data.active_plane()->raster, expected);
                auto zero = doc(8, 8, depth);
                fill(*zero, D);
                tool.capture(source, 0, 0, {4, 4});
                auto zs = tool.begin_sample(zero, cfg, {4, 4}, 0);
                check(zs->finish({4, 4}).changed_pixels == 1 &&
                          zero->data.active_plane()->raster->pixel(4, 4) == Pixel::rgba8(14, 24, 38),
                      "zero size still minimumD1 fullRGBA clone");
            }
        for (int depth : {32, 64}) {
            auto source = doc(5, 2, depth), target = doc(6, 3, depth);
            fill(*source, R);
            fill(*target, D);
            StampTool tool;
            tool.capture(source, 0, 0, {1, 1});
            auto cfg = settings(2, 0);
            cfg.pattern = 1;
            cfg.pressure_on = 1;
            auto stroke = tool.begin_sample(target, cfg, {1, 1}, .5);
            const auto result = stroke->finish({4, 1});
            check(result.performed && result.dabs_emitted == 4 && result.changed_pixels == 4,
                  "F32 pressure release negative drift retains minimumD1");
            std::vector<Pixel> expected(18, D);
            for (int x = 1; x <= 4; ++x)
                expected[6 + x] = R;
            map(*target->data.active_plane()->raster, expected);
            auto alpha_source = doc(1, 1, depth), alpha_target = doc(1, 1, depth);
            const Pixel old = depth == 32 ? Pixel::rgba8(20, 40, 60) : Pixel{12345, 23456, 34567, 65535};
            fill(*alpha_target, old);
            fill(*alpha_source, depth == 32 ? Pixel::rgba8(100, 130, 200, 0) : Pixel{1000, 2000, 60000, 0});
            alpha_target->data.active_plane()->common.opacity_mode = 4;
            tool.capture(alpha_source, 0, 0, {0, 0});
            auto alpha = tool.begin(alpha_target, settings(1), {0, 0});
            check(alpha->finish({0, 0}).performed, "AlphaOnly normal source clone supported");
            const Pixel alpha_expected{old.r, old.g, old.b, std::uint16_t(depth == 32 ? 257 : 1)};
            check(alpha_target->data.active_plane()->raster->pixel(0, 0) == alpha_expected,
                  "AlphaOnly fullweight wraps erased alpha to1 preserving RGB");
            alpha_target->undo();
            check(alpha_target->data.active_plane()->raster->pixel(0, 0) == old, "AlphaOnly undo");
            alpha_target->redo();
            check(alpha_target->data.active_plane()->raster->pixel(0, 0) == alpha_expected, "AlphaOnly redo");
            auto ghost = doc(5, 257, depth);
            auto gs = doc(2, 2, depth);
            fill(*gs, R);
            tool.capture(gs, 0, 0, {1, 1});
            auto gc = settings(2);
            gc.pattern = 1;
            auto g = tool.begin(ghost, gc, {2, 255});
            const auto gr = g->finish({2, 255});
            check(gr.performed && gr.changed_pixels == 4 && gr.dirty == Rect{1, 254, 2, 2},
                  "integer circle near lower tile edge literal");
            check(ghost->data.active_plane()->raster->tiles.size() == 2 &&
                      ghost->data.active_plane()->raster->tiles.contains({0, 1}) &&
                      ghost->data.active_plane()->raster->pixel(3, 256) == Pixel{},
                  "circle final NextY allocates untouched lower physical tile");
            const Pixel dst = depth == 32 ? Pixel::rgba8(20, 40, 60, 192) : Pixel{50000, 40000, 30000, 65535};
            const Pixel pigment = depth == 32 ? Pixel::rgba8(100, 130, 200, 128) : Pixel{1000, 2000, 60000, 0};
            auto soft_source = doc(7, 7, depth), soft_target = doc(7, 7, depth);
            fill(*soft_source, pigment);
            fill(*soft_target, dst);
            tool.capture(soft_source, 0, 0, {3, 3});
            auto soft = settings(4);
            soft.pattern = 1;
            soft.hardness = 50;
            auto ss = tool.begin(soft_target, soft, {3, 3});
            check(ss->finish({3, 3}).performed, "Gaussian hardness50 circle supported");
            const std::array<int, 25> codes{-1, 0, 1, 0, -1, 0, 2, 3,  2, 0, 1, 3, 4,
                                            3,  1, 0, 2, 3,  2, 0, -1, 0, 1, 0, -1};
            const std::array<Pixel, 5> values =
                depth == 32 ? std::array<Pixel, 5>{Pixel::rgba8(27, 48, 73, 186), Pixel::rgba8(29, 50, 75, 185),
                                                   Pixel::rgba8(42, 65, 100, 174), Pixel::rgba8(46, 69, 105, 172),
                                                   Pixel::rgba8(49, 72, 111, 169)}
                            : std::array<Pixel, 5>{Pixel{45025, 36142, 33046, 58881}, Pixel{44259, 35548, 33515, 57857},
                                                   Pixel{35837, 29017, 38671, 46593}, Pixel{33923, 27532, 39843, 44033},
                                                   Pixel{32009, 26048, 41015, 41473}};
            std::vector<Pixel> soft_expected(49, dst);
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 5; ++x)
                    if (codes[y * 5 + x] >= 0)
                        soft_expected[(y + 1) * 7 + x + 1] = values[std::size_t(codes[y * 5 + x])];
            map(*soft_target->data.active_plane()->raster, soft_expected);
            for (int hardness : {99, 100}) {
                auto checker = doc(8, 8, depth), out = doc(8, 8, depth);
                fill(*out, D);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        checker->data.active_plane()->raster->set_pixel(
                            x, y, (y & 1) ? ((x & 1) ? W : B) : ((x & 1) ? G : R));
                tool.capture(checker, 0, 0, {4, 4});
                auto cfg = settings(4);
                cfg.pattern = 1;
                cfg.hardness = hardness;
                auto st = tool.begin(out, cfg, {4, 4});
                check(st->finish({4, 4}).performed, "hardness99/100 admitted");
                const std::array<Pixel, 16> cells =
                    hardness == 100 ? std::array<Pixel, 16>{D, G, R, D, B, W, B, W, R, G, R, G, D, W, B, D}
                                    : std::array<Pixel, 16>{D, B, W, D, G, R, G, R, W, B, W, B, D, R, G, D};
                std::vector<Pixel> table(64, D);
                for (int y = 0; y < 4; ++y)
                    for (int x = 0; x < 4; ++x)
                        table[(y + 2) * 8 + x + 2] = cells[y * 4 + x];
                map(*out->data.active_plane()->raster, table);
            }
            for (double mm : {.5, 1.0}) {
                auto src = doc(9, 9, depth), out = doc(9, 9, depth);
                fill(*src, R);
                fill(*out, D);
                tool.capture(src, 0, 0, {4, 4});
                auto cfg = settings(-100);
                cfg.pattern = 1;
                cfg.width_mm = mm;
                auto st = tool.begin_sample(out, cfg, {4, 4}, 1, true);
                const auto done = st->finish({4, 4});
                check(done.performed && done.changed_pixels == std::uint64_t(mm == .5 ? 4 : 21),
                      "active millimeter radius nativeF32 D2/D5");
                std::vector<Pixel> table(81, D);
                if (mm == .5) {
                    for (int y = 3; y <= 4; ++y)
                        for (int x = 3; x <= 4; ++x)
                            table[y * 9 + x] = R;
                } else {
                    for (int y = 2; y <= 6; ++y)
                        for (int x = (y == 2 || y == 6) ? 3 : 2; x <= ((y == 2 || y == 6) ? 5 : 6); ++x)
                            table[y * 9 + x] = R;
                }
                map(*out->data.active_plane()->raster, table);
            }
        }
        for (int flag : {1, -1, 2}) {
            auto src = doc(7, 7, 32), out = doc(7, 7, 32);
            fill(*src, Pixel::rgba8(100, 130, 200, 128));
            fill(*out, Pixel::rgba8(20, 40, 60, 192));
            StampTool tool;
            tool.capture(src, 0, 0, {3, 3});
            auto cfg = settings(4);
            cfg.pattern = 1;
            cfg.pressure_on_opacity = flag;
            auto st = tool.begin_sample(out, cfg, {3, 3}, std::bit_cast<double>(0x3fe010101010100full));
            check(st->finish({3, 3}).performed, "DOUBLE event storedF32 before opacityBYTE");
            std::vector<Pixel> table(49, Pixel::rgba8(20, 40, 60, 192));
            for (int y = 1; y <= 4; ++y)
                for (int x = (y == 1 || y == 4) ? 2 : 1; x <= ((y == 1 || y == 4) ? 3 : 4); ++x)
                    table[y * 7 + x] = Pixel::rgba8(60, 85, 130, 160);
            map(*out->data.active_plane()->raster, table);
        }
        for (int depth : {32, 64}) {
            auto src = doc(7, 7, 32), out = doc(7, 7, depth);
            const auto old = Pixel::rgba8(20, 40, 60, 192);
            fill(*src, Pixel::rgba8(100, 130, 200, 128));
            fill(*out, old);
            StampTool tool;
            tool.capture(src, 0, 0, {3, 3});
            auto cfg = settings(4);
            cfg.pattern = 1;
            cfg.pressure_on_opacity = 1;
            auto st = tool.begin_sample(out, cfg, {3, 3}, std::bit_cast<double>(0x3fe010101010100full));
            check(st->finish({3, 3}).performed, "crossdepth opacityF32 weight supported");
            std::vector<Pixel> table(49, old);
            for (int y = 1; y <= 4; ++y)
                for (int x = (y == 1 || y == 4) ? 2 : 1; x <= ((y == 1 || y == 4) ? 3 : 4); ++x)
                    table[y * 7 + x] = depth == 32 ? Pixel::rgba8(60, 85, 130, 160) : Pixel{15460, 21890, 33480, 41088};
            map(*out->data.active_plane()->raster, table);
            auto sign_source = doc(5, 2, depth), sign_target = doc(6, 3, depth);
            fill(*sign_source, R);
            fill(*sign_target, D);
            tool.capture(sign_source, 0, 0, {-4, 1});
            auto sign_cfg = settings(2, 0);
            sign_cfg.pattern = 1;
            sign_cfg.pressure_on = 1;
            auto sign = tool.begin_sample(sign_target, sign_cfg, {1, 1}, .5);
            check(sign->finish({4, 1}).performed, "signed pressure release retains source FTOL direction");
            std::vector<Pixel> sign_map(18, D);
            sign_map[7] = sign_map[8] = sign_map[9] = Pixel{};
            sign_map[10] = R;
            map(*sign_target->data.active_plane()->raster, sign_map);
            auto edge = doc(3, 3, depth);
            fill(*edge, D);
            tool.capture(colors(depth), 0, 0, {1, 1});
            auto circle = settings(4);
            circle.pattern = 1;
            auto clipped = tool.begin(edge, circle, {0, 0});
            check(clipped->finish({0, 0}).dirty == Rect{0, 0, 2, 2}, "circle clipping keeps original source origin");
            const std::array<Pixel, 9> edge_table{T, Pixel{}, D, Pixel{}, D, D, D, D, D};
            map(*edge->data.active_plane()->raster, edge_table);
            auto zero = doc(1, 1, depth);
            fill(*zero, D);
            tool.capture(src, 0, 0, {0, 0});
            auto zcfg = settings(1);
            zcfg.pressure_on_opacity = 1;
            auto z = tool.begin_sample(zero, zcfg, {0, 0}, 0);
            const auto zr = z->finish({0, 0});
            check(zr.performed && zr.changed_pixels == 0 && zero->can_undo() &&
                      zero->data.active_plane()->raster->pixel(0, 0) == D,
                  "zero opacity has geometric history without changed pixels");
            auto admission = doc(3, 3, depth);
            tool.capture(src, 0, 0, {0, 0});
            auto pressure = settings(1);
            pressure.pressure_on = -1;
            for (double bad :
                 {-.001, 1.001, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
                throws([&] { tool.begin_sample(admission, pressure, {0, 0}, bad); },
                       "active event pressure bounded before snapshot");
            auto valid = tool.begin_sample(admission, pressure, {0, 0}, .5);
            check(valid->update_sample({0, 0}, std::numeric_limits<double>::quiet_NaN()).accepted,
                  "samepoint unused pressure is ignored");
            check(!valid->update_sample({1, 0}, std::numeric_limits<double>::quiet_NaN()).error.empty() &&
                      !admission->can_undo() && admission->data.active_plane()->raster->tiles.empty(),
                  "invalid updated pressure publishes nothing");
            auto inactive = settings(1);
            inactive.width_mm = std::numeric_limits<double>::quiet_NaN();
            inactive.hardness = -999;
            auto ignored = tool.begin_sample(admission, inactive, {0, 0}, std::numeric_limits<double>::quiet_NaN());
            check(ignored->finish({0, 0}).performed, "inactive pressure/mm/hardness ignore raw NaN and values");
            for (double bad :
                 {-1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(), 1e100}) {
                auto mm = settings();
                mm.width_mm = bad;
                throws([&] { tool.begin_sample(admission, mm, {0, 0}, 1, true); },
                       "active mm validates before narrowing/allocation");
            }
            auto unsafe = settings(INT32_MAX);
            unsafe.pattern = 1;
            unsafe.hardness = 0;
            throws([&] { tool.begin(admission, unsafe, {0, 0}); }, "expanded map cannot fit an int32 diameter");
            for (int diameter : {10000, 100002}) {
                auto soft = settings(diameter);
                soft.pattern = 1;
                soft.hardness = 50;
                auto clipped = tool.begin(admission, soft, {0, 0})->finish({0, 0});
                check(clipped.performed && clipped.dirty == Rect{0, 0, 3, 3},
                      "wide Gaussian is clipped to the small target");
            }
            auto fresh = doc(3, 3, depth);
            tool.capture(src, 0, 0, {0, 0});
            auto stop_cfg = settings(4);
            stop_cfg.pattern = 1;
            stop_cfg.hardness = 50;
            auto stopped = tool.begin_sample(fresh, stop_cfg, {1, 1}, 1);
            std::stop_source stop;
            stop_on_allocate = &stop;
            const auto cancelled = stopped->finish({1, 1}, stop.get_token());
            stop_on_allocate = nullptr;
            check(cancelled.cancelled && !fresh->can_undo() && fresh->data.active_plane()->raster->tiles.empty(),
                  "Gaussian private COW stop cannot publish");
        }
        auto src = colors(32), target = doc(3, 3, 32);
        StampTool tool;
        tool.capture(src, 0, 0, {0, 0});
        for (int field = 0; field < 4; ++field) {
            auto bad = settings();
            if (field == 0)
                bad.pattern = 2;
            if (field == 1) {
                bad.pattern = 1;
                bad.hardness = -1;
            }
            if (field == 2) {
                bad.pattern = 1;
                bad.hardness = 101;
            }
            if (field == 3)
                bad.width_px = -1;
            throws([&] { tool.begin(target, bad, {0, 0}); }, "unsupported material rejects beforecopy");
        }
        target->region_selection = {SelectionLayerState::Mask, {0, 0, 1, 1}, {}, {}, {3, 3}};
        throws([&] { tool.begin(target, settings(), {0, 0}); }, "active mask state without bitmap rejects");
        target->region_selection = {};
        auto large_mm = settings();
        large_mm.pressure_on = 1;
        large_mm.width_mm = double(std::numeric_limits<float>::max()) * .75 * 50.8 / target->data.base.dpi;
        throws([&] { tool.begin_sample(target, large_mm, {0, 0}, 0, true); },
               "unrepresentable spacing diameter at zero pressure");
        check(!target->modified() && !target->can_undo(), "invalid spacing leaves the drawing intact");
        clear_on_allocate = &tool;
        throws([&] { tool.begin(target, settings(1), {0, 0}); }, "reentrant clear invalidates the source capture");
        check(!tool.has_source() && !target->modified() && !target->can_undo(), "cancelled capture retains target");
        tool.capture(src, 0, 0, {0, 0});
        for (auto source_change : {true, false}) {
            auto source = doc(3, 3, 8), destination = doc(3, 3, 8);
            source_value(*source->data.active_plane()->raster, 1, 1, 255);
            source_value(*destination->data.active_plane()->raster, 1, 1, 128);
            StampTool active;
            active.capture(source, 0, 0, {1, 1});
            auto tile = (source_change ? source : destination)->data.active_plane()->raster->tiles.at({0, 0});
            shorten_on_allocate = tile.get();
            throws([&] { active.begin(destination, settings(1), {1, 1}); }, "cannot capture a shortened packed tile");
            check(tile->size() == 1 && !destination->can_undo(), "truncated tile was not sampled or published");
        }
        auto giant = settings(100002);
        auto big = tool.begin(target, giant, {0, 0});
        check(big->finish({0, 0}).dirty == Rect{0, 0, 3, 3}, "large square clips to the target");
        auto far = doc(1, 1, 32);
        tool.capture(src, 0, 0, {INT32_MAX, 0});
        auto outside = tool.begin(far, settings(1), {INT32_MAX, 0})->finish({INT32_MAX, 0});
        check(outside.accepted && !outside.performed && !far->can_undo(), "off-page int32 endpoint is a no-op");
        auto deep = doc(3, 3, 32);
        auto chain = std::make_shared<DocumentData>();
        for (int i = 0; i < 16; ++i) {
            auto next = std::make_shared<DocumentData>();
            next->original_content = chain;
            chain = std::move(next);
        }
        deep->data.original_content = chain;
        tool.capture(src, 0, 0, {1, 1});
        check(tool.begin(deep, settings(1), {1, 1})->finish({1, 1}).performed, "acyclic snapshot chains are valid");
        auto cyclic = doc(1, 1, 32);
        auto loop = std::make_shared<DocumentData>();
        loop->original_content = loop;
        cyclic->data.original_content = loop;
        throws([&] { tool.begin(cyclic, settings(1), {0, 0}); }, "cycle must reject without recursive traversal");
        loop->original_content.reset();
        auto mismatch = doc(1, 1, 32);
        mismatch->data.base.dpi = 72;
        throws([&] { tool.begin(mismatch, settings(), {0, 0}); }, "inconsistent owner DPI metadata rejects");
        for (int depth : {32, 64})
            for (int raw_state : {0, 1, 2, 3, 4}) {
                auto source = doc(5, 3, depth), target = doc(5, 3, depth);
                fill(*source, R);
                fill(*target, D);
                auto bits = std::make_shared<BinaryMask>(5, 3);
                bits->set(3, 1);
                target->region_selection = {SelectionLayerState(raw_state), {0, 0, 1, 1}, {}, bits, {5, 3}};
                StampTool tool;
                tool.capture(source, 0, 0, {1, 1});
                auto stroke = tool.begin(target, settings(1), {1, 1});
                const auto done = stroke->finish({4, 1});
                check(done.performed && done.dabs_emitted == 4 &&
                          done.changed_pixels == std::uint64_t(raw_state ? 1 : 4),
                      "all active states consume actual bits independently of stored bounds");
                std::vector<Pixel> expected(15, D);
                if (raw_state)
                    expected[8] = R;
                else
                    for (int x = 1; x <= 4; ++x)
                        expected[5 + x] = R;
                map(*target->data.active_plane()->raster, expected);
                check(int(target->region_selection.state) == raw_state,
                      "paired publication preserves exact active state");
                target->undo();
                check(int(target->region_selection.state) == raw_state &&
                          target->data.active_plane()->raster->pixel(3, 1) == D,
                      "paired undo restores exact state4 and pixels");
                target->redo();
                map(*target->data.active_plane()->raster, expected);
            }
        for (int depth : {32, 64}) {
            auto source = doc(258, 1, depth), target = doc(258, 1, depth);
            fill(*source, R);
            auto bits = std::make_shared<const BinaryMask>(258, 1);
            target->region_selection = {SelectionLayerState::VectorIndicated, {0, 0, 1, 1}, {}, bits, {258, 1}};
            StampTool tool;
            tool.capture(source, 0, 0, {255, 0});
            auto stroke = tool.begin(target, settings(1), {255, 0});
            const auto before_gen = target->region_selection_generation();
            const auto result = stroke->finish({257, 0});
            check(result.performed && result.changed_pixels == 0 && result.dirty == Rect{255, 0, 3, 1} &&
                      target->can_undo(),
                  "allmasked stroke records geometric raster plus mask storage history");
            check(target->region_selection.mask->block_present(0, 0) &&
                      target->region_selection.mask->block_present(1, 0) &&
                      target->data.active_plane()->raster->tiles.size() == 2 &&
                      target->region_selection_generation() == before_gen + 1,
                  "RW selection queries materialize zero blocks alongside target cursor tiles");
            check(!target->region_selection.mask->test(255, 0) && !bits->block_present(0, 0),
                  "private candidate preserves bits and cannot mutate caller mask alias");
            target->undo();
            check(target->region_selection.state == SelectionLayerState::VectorIndicated &&
                      !target->region_selection.mask->block_present(0, 0) &&
                      !target->region_selection.mask->block_present(1, 0) &&
                      target->data.active_plane()->raster->tiles.empty() && !target->can_undo(),
                  "single paired undo restores absent target and selection blocks");
            target->redo();
            check(target->region_selection.state == SelectionLayerState::VectorIndicated &&
                      target->region_selection.mask->block_present(1, 0) &&
                      target->data.active_plane()->raster->tiles.size() == 2,
                  "single paired redo restores exact physical presence");
            for (bool full : {false, true}) {
                auto src = doc(5, 3, depth), out = doc(5, 3, depth);
                fill(*src, R);
                fill(*out, D);
                out->region_selection =
                    full ? full_selection(3, 3, {}, {5, 3}) : rectangle_selection({1, 1, 2, 1}, {}, {5, 3});
                tool.capture(src, 0, 0, {1, 1});
                auto st = tool.begin(out, settings(1), {1, 1});
                check(st->finish({4, 1}).changed_pixels == 2,
                      "compact full/rectangle materializes bounds intersect physical carrier");
                check(out->region_selection.mask && out->region_selection.mask->test(1, 1) &&
                          out->region_selection.mask->test(2, 1) && !out->region_selection.mask->test(3, 1),
                      "compact full does not mean unrestricted or whole larger carrier");
                out->undo();
                check(!out->region_selection.mask, "paired compact adapter undo restores original null representation");
            }
            auto offset_source = doc(5, 5, depth), offset_target = doc(5, 5, depth);
            fill(*offset_source, R);
            auto offset_bits = std::make_shared<BinaryMask>(5, 5);
            offset_bits->set(2, 2);
            offset_target->data.layers[0].common.x = 10;
            offset_target->data.layers[0].common.y = -2;
            offset_target->region_selection = {SelectionLayerState::Mask, {}, {12, 0}, offset_bits, {5, 5}};
            tool.capture(offset_source, 0, 0, {4, 4});
            auto offset = tool.begin(offset_target, settings(1), {4, 4});
            const auto offset_result = offset->finish({4, 4});
            check(offset_result.performed && offset_target->data.active_plane()->raster->pixel(4, 4) == R &&
                      offset_result.document_damage == Rect{14, 2, 1, 1},
                  "raw selection owner minus target owner offset and owner-local damage");
            auto source_color = doc(5, 3, depth), live = doc(5, 3, depth);
            fill(*source_color, Pixel::rgba8(100, 130, 200, 128));
            fill(*live, Pixel::rgba8(20, 40, 60, 192));
            tool.capture(source_color, 0, 0, {1, 1});
            auto cfg = settings(2, 0);
            cfg.mask_mode = -7;
            cfg.pressure_on_opacity = 1;
            auto ls = tool.begin_sample(live, cfg, {1, 1}, .5);
            check(ls->update_sample({3, 1}, .5).accepted, "live target predicate pressure update");
            const auto lr = ls->finish({3, 1});
            check(lr.performed && lr.dabs_emitted == 4, "masked repeats still advance spacing and dabs");
            {
                std::vector<Pixel> expected(15, Pixel::rgba8(20, 40, 60, 192));
                for (int y = 0; y < 2; ++y)
                    for (int x = 0; x < 4; ++x)
                        expected[y * 5 + x] =
                            depth == 32 ? Pixel::rgba8(59, 84, 129, 161) : Pixel{15379, 21799, 33339, 41153};
                map(*live->data.active_plane()->raster, expected);
                auto second = tool.begin_sample(live, cfg, {2, 1}, .5);
                check(second->finish({2, 1}).performed &&
                          live->data.active_plane()->raster->pixel(1, 0) ==
                              (depth == 32 ? Pixel::rgba8(79, 106, 164, 145) : Pixel{20519, 27581, 42334, 37041}),
                      "later stroke samples fresh reference independently of saved alignment");
            }
            auto alpha_source = doc(3, 1, depth), alpha_target = doc(3, 1, depth);
            fill(*alpha_source, Pixel::rgba8(100, 130, 200, 0));
            alpha_target->data.active_plane()->common.opacity_mode = 4;
            const std::array<Pixel, 3> alpha_old =
                depth == 32 ? std::array<Pixel, 3>{Pixel::rgba8(20, 40, 60, 128), Pixel::rgba8(80, 90, 100, 128),
                                                   Pixel::rgba8(10, 30, 50, 129)}
                            : std::array<Pixel, 3>{Pixel{1201, 3401, 5601, 0x8001}, Pixel{1299, 3499, 5699, 0x80ff},
                                                   Pixel{1000, 3000, 5000, 0x8100}};
            for (int x = 0; x < 3; ++x)
                alpha_target->data.active_plane()->raster->set_pixel(x, 0, alpha_old[x]);
            tool.capture(alpha_source, 0, 0, {0, 0});
            auto alpha_cfg = settings(1);
            alpha_cfg.mask_mode = 2;
            auto alpha = tool.begin(alpha_target, alpha_cfg, {0, 0});
            check(alpha->finish({2, 0}).changed_pixels == 2,
                  "AlphaOnly mask compares alpha highBYTE ignoring RGB and lowWORD");
            for (int x = 0; x < 3; ++x) {
                auto expected = alpha_old[x];
                if (x < 2)
                    expected.a = std::uint16_t(depth == 32 ? 257 : 1);
                check(alpha_target->data.active_plane()->raster->pixel(x, 0) == expected,
                      "independent AlphaOnly masked fullweight wrap map");
            }
            auto mutable_bits = std::make_shared<BinaryMask>(3, 3);
            auto cancel_target = doc(3, 3, depth);
            mutable_bits->set(1, 1);
            cancel_target->region_selection = {SelectionLayerState::Mask, {}, {}, mutable_bits, {3, 3}};
            tool.capture(offset_source, 0, 0, {1, 1});
            auto stale = tool.begin(cancel_target, settings(1), {1, 1});
            mutable_bits->materialize_block(0, 0);
            mutable_bits->set(2, 2);
            check(stale->finish({1, 1}).stale && !cancel_target->can_undo() &&
                      cancel_target->data.active_plane()->raster->tiles.empty(),
                  "active bitmap mutable alias invalidates before paired publication");
            auto stopped = tool.begin(cancel_target, settings(1), {1, 1});
            std::stop_source stop;
            stop_on_allocate = &stop;
            const auto cancelled = stopped->finish({1, 1}, stop.get_token());
            stop_on_allocate = nullptr;
            check(cancelled.cancelled && !cancel_target->can_undo() &&
                      cancel_target->data.active_plane()->raster->tiles.empty(),
                  "cancel during selection/raster candidate allocation publishes neither");
        }
        for (int depth : {32, 64}) {
            auto source = doc(5, 4, depth), target = std::make_shared<Document>(make_document(6, 4, depth, 72));
            target->data.layers[0].common.flags[2] = 1;
            auto& plane = *target->data.active_plane();
            plane.common.resolution = 144;
            plane.raster->resolution = 144;
            target->data.layers[0].common.x = 10;
            target->data.layers[0].common.y = -3;
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 5; ++x)
                    source->data.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(10 + x, 20 + y, 30 + x + y));
            StampTool tool;
            tool.capture(source, 0, 0, {1, 1});
            auto stroke = tool.begin(target, settings(1), {1, 1});
            const auto result = stroke->finish({2, 1});
            check(result.performed && result.dabs_emitted == 3 && result.dirty == Rect{2, 2, 3, 1} &&
                      result.document_damage == Rect{11, -2, 1, 0},
                  "mixedDPI events FTOL once and damage projects four edges independently");
            for (int x = 2; x <= 4; ++x)
                check(target->data.active_plane()->raster->pixel(x, 2) == Pixel::rgba8(9 + x, 21, 30 + x),
                      "mixedDPI source remains contiguous1to1 not resampled");
            auto mask_source = std::make_shared<Document>(make_document(3, 3, depth, 96)),
                 mask_target = std::make_shared<Document>(make_document(3, 3, depth, 72));
            mask_source->data.layers[0].common.flags[2] = mask_target->data.layers[0].common.flags[2] = 1;
            mask_target->data.active_plane()->common.resolution = 96;
            mask_target->data.active_plane()->raster->resolution = 96;
            fill(*mask_source, R);
            auto bitmap = std::make_shared<BinaryMask>(3, 3);
            bitmap->set(0, 1);
            mask_target->region_selection = {SelectionLayerState::Mask, {}, {}, bitmap, {3, 3}};
            tool.capture(mask_source, 0, 0, {1, 1});
            auto masked = tool.begin(mask_target, settings(1), {1, 1});
            check(masked->finish({1, 1}).performed && mask_target->data.active_plane()->raster->pixel(1, 1) == R,
                  "mask DPI .75 X trunc0 Y rtDouble2Int1 asymmetry");
            auto mm = settings(-1);
            mm.width_mm = .5;
            mm.pattern = 1;
            auto mm_target = std::make_shared<Document>(make_document(6, 6, depth, 72));
            mm_target->data.layers[0].common.flags[2] = 1;
            mm_target->data.active_plane()->common.resolution = 144;
            mm_target->data.active_plane()->raster->resolution = 144;
            fill(*source, R);
            tool.capture(source, 0, 0, {2, 2});
            auto metric = tool.begin_sample(mm_target, mm, {2, 2}, 1, true);
            check(metric->finish({2, 2}).dirty == Rect{3, 3, 2, 2},
                  "millimeter radius uses target plane DPI rather than owner DPI");
        }
        for (int depth : {32, 64}) {
            auto source = doc(8, 7, depth), target = doc(8, 7, depth);
            fill(*source, R);
            fill(*target, G);
            StampTool tool;
            tool.capture(source, 0, 0, {3, 3});
            auto cfg = settings(4, 0);
            cfg.pattern = 1;
            cfg.hardness = 50;
            cfg.mask_mode = 2;
            auto stroke = tool.begin(target, cfg, {3, 3});
            const auto result = stroke->finish({4, 3});
            check(result.performed && result.dabs_emitted == 2 && result.changed_pixels == 26,
                  "live Gaussian masks preserve first-touch overlap instead of reading preimage predicate");
            const std::array<int, 30> first_touch{0, 1, 2, 1, 1, 0, 1, 3, 4, 3, 1, 1, 2, 4, 5,
                                                  4, 2, 2, 1, 3, 4, 3, 1, 1, 0, 1, 2, 1, 1, 0};
            const std::array<Pixel, 6> values = depth == 32 ? std::array<Pixel, 6>{G,
                                                                                   Pixel::rgba8(25, 230, 0),
                                                                                   Pixel::rgba8(29, 226, 0),
                                                                                   Pixel::rgba8(73, 182, 0),
                                                                                   Pixel::rgba8(83, 172, 0),
                                                                                   Pixel::rgba8(93, 162, 0)}
                                                            : std::array<Pixel, 6>{G,
                                                                                   Pixel{6655, 58881, 0, 65535},
                                                                                   Pixel{7679, 57857, 0, 65535},
                                                                                   Pixel{18943, 46593, 0, 65535},
                                                                                   Pixel{21503, 44033, 0, 65535},
                                                                                   Pixel{24063, 41473, 0, 65535}};
            std::vector<Pixel> expected(56, G);
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 6; ++x)
                    expected[(y + 1) * 8 + x + 1] = values[first_touch[y * 6 + x]];
            map(*target->data.active_plane()->raster, expected);
            auto low_source = doc(4, 1, depth), low_target = doc(4, 1, depth);
            fill(*low_source, R);
            const std::array<Pixel, 4> old =
                depth == 32
                    ? std::array<Pixel, 4>{Pixel::rgba8(18, 52, 86, 0), Pixel::rgba8(171, 238, 153, 0),
                                           Pixel::rgba8(18, 52, 86, 1), Pixel::rgba8(1, 2, 3, 0)}
                    : std::array<Pixel, 4>{Pixel{0x1201, 0x3403, 0x5605, 1}, Pixel{0xabcd, 0xeeee, 0x9999, 0x00ff},
                                           Pixel{0x1202, 0x3404, 0x5606, 0x0100},
                                           Pixel{0x0101, 0x0202, 0x0303, 0x00ff}};
            for (int x = 0; x < 4; ++x)
                low_target->data.active_plane()->raster->set_pixel(x, 0, old[x]);
            tool.capture(low_source, 0, 0, {0, 0});
            auto low_cfg = settings(1);
            low_cfg.mask_mode = -1;
            auto low_stroke = tool.begin(low_target, low_cfg, {0, 0});
            check(low_stroke->finish({3, 0}).changed_pixels == 3,
                  "normal target mask compares high-byte alpha zero and not fullWORD opacity");
            const std::array<Pixel, 4> low_expected{R, R, old[2], R};
            map(*low_target->data.active_plane()->raster, low_expected);
            bool success{};
            for (long allocation = 0; allocation < 40 && !success; ++allocation) {
                auto fault_target = doc(1, 1, depth);
                auto mask = std::make_shared<const BinaryMask>(1, 1);
                fault_target->region_selection = {SelectionLayerState::VectorIndicated, {}, {}, mask, {1, 1}};
                tool.capture(low_source, 0, 0, {0, 0});
                auto active = tool.begin(fault_target, settings(1), {0, 0});
                const auto generation = fault_target->state_generation(),
                           selection_generation = fault_target->region_selection_generation();
                fail_after = allocation;
                const auto done = active->finish({0, 0});
                fail_after = -1;
                success = done.performed;
                if (!success)
                    check(fault_target->data.active_plane()->raster->tiles.empty() && !fault_target->can_undo() &&
                              fault_target->region_selection.mask == mask && !mask->block_present(0, 0) &&
                              fault_target->state_generation() == generation &&
                              fault_target->region_selection_generation() == selection_generation,
                          "paired stroke allocation failure keeps pixels/mask/history/generations untouched");
                else {
                    check(done.changed_pixels == 0 && fault_target->region_selection.mask->block_present(0, 0),
                          "allmasked paired allocation sweep reaches successful geometric commit");
                    fault_target->undo();
                    check(fault_target->data.active_plane()->raster->tiles.empty() &&
                              !fault_target->region_selection.mask->block_present(0, 0),
                          "paired fault sweep leaves functional single undo");
                }
            }
            check(success, "paired stroke allocation sweep reaches publication");
        }
        for (int depth : {32, 64}) {
            auto source = doc(8, 8, depth), target = doc(8, 8, depth);
            fill(*source, R);
            fill(*target, D);
            source->data.active_plane()->common.resolution = 72;
            source->data.active_plane()->raster->resolution = 72;
            target->data.active_plane()->common.resolution = 72;
            target->data.active_plane()->raster->resolution = 72;
            StampTool tool;
            tool.capture(source, 0, 0, {3, 3});
            auto cfg = settings(6);
            cfg.pattern = 1;
            cfg.pressure_on = 1;
            auto stroke = tool.begin_sample(target, cfg, {3, 3}, .5);
            check(stroke->update_sample({2, 2}, 0).dabs_emitted == 0,
                  "different owner points mapping to identical plane pixel ignore pressure update");
            const auto done = stroke->finish({3, 3});
            check(done.performed && done.changed_pixels == 5 && done.dirty == Rect{0, 0, 3, 3},
                  "plane-space duplicate preserves .5 click strength after mixed-DPI lowering");
            std::vector<Pixel> expected(64, D);
            for (auto p : std::array<StampPoint, 5>{{{1, 0}, {0, 1}, {1, 1}, {2, 1}, {1, 2}}})
                expected[p.y * 8 + p.x] = R;
            map(*target->data.active_plane()->raster, expected);
            auto half_source = colors(depth), half_target = doc(3, 3, depth);
            half_source->data.active_plane()->common.resolution = 72;
            half_source->data.active_plane()->raster->resolution = 72;
            tool.capture(half_source, 0, 0, {-1, 2});
            auto half = tool.begin(half_target, settings(1), {1, 1});
            check(half->finish({1, 1}).performed && half_target->data.active_plane()->raster->pixel(1, 1) == B,
                  "capture negative-half DPI FTOL0 preserved rather than floor minus1");
            auto white_source = doc(4, 1, depth), white_target = doc(4, 1, depth);
            fill(*white_source, R);
            white_source->data.active_plane()->common.opacity_mode = 5;
            white_target->data.active_plane()->common.opacity_mode = 5;
            const std::array<Pixel, 4> old =
                depth == 32 ? std::array<Pixel, 4>{W, Pixel::rgba8(255, 255, 255, 17), Pixel::rgba8(254, 255, 255),
                                                   Pixel::rgba8(255, 255, 255, 0)}
                            : std::array<Pixel, 4>{W, Pixel{0xff01, 0xff88, 0xfffe, 0x1111},
                                                   Pixel{0xfeff, 0xffff, 0xffff, 0xffff},
                                                   Pixel{0xffff, 0xffff, 0xffff, 0x00ff}};
            for (int x = 0; x < 4; ++x)
                white_target->data.active_plane()->raster->set_pixel(x, 0, old[x]);
            tool.capture(white_source, 0, 0, {0, 0});
            auto white_cfg = settings(1);
            white_cfg.mask_mode = -1;
            auto white = tool.begin(white_target, white_cfg, {0, 0});
            check(white->finish({3, 0}).changed_pixels == 3,
                  "mode5 white-key compares high-byte WHITE regardless of different alpha");
            const std::array<Pixel, 4> white_expected{R, R, old[2], R};
            map(*white_target->data.active_plane()->raster, white_expected);
            auto raw_source = doc(1, 1, 64), raw_target = doc(1, 1, depth);
            const Pixel raw{0x1234, 0x5678, 0x9abc, 0x00ff};
            raw_source->data.active_plane()->common.opacity_mode = 5;
            raw_source->data.active_plane()->raster->set_pixel(0, 0, raw);
            raw_target->data.active_plane()->common.opacity_mode = 5;
            fill(*raw_target, D);
            tool.capture(raw_source, 0, 0, {0, 0});
            auto copy = tool.begin(raw_target, settings(1), {0, 0});
            check(copy->finish({0, 0}).performed && raw_target->data.active_plane()->raster->pixel(0, 0) ==
                                                        (depth == 64 ? raw : Pixel::rgba8(0x12, 0x56, 0x9a, 0)),
                  "mode5 with MaskMode0 uses full rawRGBA WeightCopy including source alpha0");
            auto soft_source = doc(7, 7, depth), soft_target = doc(7, 7, depth);
            fill(*soft_source, R);
            fill(*soft_target, W);
            soft_target->data.active_plane()->common.opacity_mode = 5;
            tool.capture(soft_source, 0, 0, {3, 3});
            auto soft_cfg = settings(4);
            soft_cfg.pattern = 1;
            soft_cfg.hardness = 50;
            soft_cfg.mask_mode = 1;
            auto soft = tool.begin(soft_target, soft_cfg, {3, 3});
            check(soft->finish({3, 3}).changed_pixels == 21, "mode5 Gaussian retains normal RGB writer");
            const std::array<int, 25> cells{0, 1, 2, 1, 0, 1, 3, 4, 3, 1, 2, 4, 5, 4, 2, 1, 3, 4, 3, 1, 0, 1, 2, 1, 0};
            const std::array<Pixel, 6> values = depth == 32 ? std::array<Pixel, 6>{W,
                                                                                   Pixel::rgba8(255, 230, 230),
                                                                                   Pixel::rgba8(255, 226, 226),
                                                                                   Pixel::rgba8(255, 182, 182),
                                                                                   Pixel::rgba8(255, 172, 172),
                                                                                   Pixel::rgba8(255, 162, 162)}
                                                            : std::array<Pixel, 6>{W,
                                                                                   Pixel{65535, 58881, 58881, 65535},
                                                                                   Pixel{65535, 57857, 57857, 65535},
                                                                                   Pixel{65535, 46593, 46593, 65535},
                                                                                   Pixel{65535, 44033, 44033, 65535},
                                                                                   Pixel{65535, 41473, 41473, 65535}};
            std::vector<Pixel> soft_expected(49, W);
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 5; ++x)
                    soft_expected[(y + 1) * 7 + x + 1] = values[cells[y * 5 + x]];
            map(*soft_target->data.active_plane()->raster, soft_expected);
        }
        for (int depth : {32, 64}) {
            auto source = doc(4, 257, depth), target = doc(2, 257, depth);
            fill(*source, R);
            StampTool tool;
            tool.capture(source, 0, 0, {2, 255});
            auto cfg = settings(6, 0);
            cfg.pattern = 1;
            cfg.pressure_on = 1;
            cfg.mask_mode = 1;
            auto stroke = tool.begin_sample(target, cfg, {2, 255}, .5);
            const auto result = stroke->finish({2, 255});
            check(result.performed && result.changed_pixels == 1 && result.dirty == Rect{1, 254, 1, 3},
                  "clipped plus-circle live mask aliases destination cursor across lower boundary");
            const auto& raster = *target->data.active_plane()->raster;
            check(raster.tiles.size() == 1 && raster.tiles.contains({0, 0}) && !raster.tiles.contains({0, 1}),
                  "shared live-mask cursor retains x2 and does not allocate false lower tile at width2");
            for (int y = 0; y < 257; ++y)
                for (int x = 0; x < 2; ++x)
                    check(raster.pixel(x, y) == (x == 1 && y == 255 ? R : Pixel{}),
                          "complete independent alias-boundary map has only middle row red");
            target->undo();
            check(target->data.active_plane()->raster->tiles.empty(), "alias boundary undo restores absent target");
            target->redo();
            check(target->data.active_plane()->raster->tiles.size() == 1 &&
                      target->data.active_plane()->raster->pixel(1, 255) == R,
                  "alias boundary redo retains exact one-tile topology");
        }
        for (int depth : {32, 64}) {
            auto source = doc(257, 257, depth), target = doc(257, 257, depth);
            fill(*source, R);
            StampTool tool;
            tool.capture(source, 0, 0, {255, 255});
            auto cfg = settings(1);
            cfg.mask_mode = 1;
            auto stroke = tool.begin(target, cfg, {255, 255});
            const auto result = stroke->finish({256, 256});
            const auto& raster = *target->data.active_plane()->raster;
            check(result.performed && result.changed_pixels == 2 && result.dirty == Rect{255, 255, 2, 2},
                  "square row setup moves shared DST before mask Y");
            check(raster.tiles.size() == 3 && raster.tiles.contains({0, 0}) && raster.tiles.contains({1, 0}) &&
                      raster.tiles.contains({1, 1}) && !raster.tiles.contains({0, 1}),
                  "square does not materialize stale mask old-X column in the next block row");
            check(raster.pixel(255, 255) == R && raster.pixel(256, 256) == R && raster.pixel(256, 255) == Pixel{} &&
                      raster.pixel(255, 256) == Pixel{},
                  "square two-pixel diagonal and final NextX blank tile literal");
            target->undo();
            check(target->data.active_plane()->raster->tiles.empty(),
                  "shared square cursor undo restores absent tiles");
            target->redo();
            check(target->data.active_plane()->raster->tiles.size() == 3,
                  "shared square cursor redo restores only actual touched blocks");
        }
        for (int depth : {32, 64}) {
            auto source = doc(4, 3, depth), target = doc(4, 3, depth);
            fill(*source, R);
            target->data.active_plane()->common.width = 2;
            target->data.active_plane()->raster = Raster(2, 3, depth);
            target->data.active_plane()->common.opacity_mode = 5;
            fill(*target, W);
            StampTool tool;
            tool.capture(source, 0, 0, {2, 1});
            auto cfg = settings(2, 0);
            cfg.mask_mode = 1;
            auto outside = tool.begin(target, cfg, {2, 1});
            const auto result = outside->finish({2, 1});
            check(result.performed && result.changed_pixels == 0 && result.dirty == Rect{1, 0, 1, 2} &&
                      target->can_undo(),
                  "out-of-plane begin reference is BLACK/A0 and mode5 cannot match opaque WHITE");
            const std::array<Pixel, 6> all_white{W, W, W, W, W, W};
            map(*target->data.active_plane()->raster, all_white);
            check(source->data.active_plane()->raster->pixel(2, 1) == R,
                  "read-only begin reference does not mutate source");
            target->undo();
            map(*target->data.active_plane()->raster, all_white);
            check(!target->can_undo(), "unchanged geometric reference-boundary stroke retains one undo");
            target->redo();
            map(*target->data.active_plane()->raster, all_white);
            auto missing_source = doc(257, 3, depth), missing_target = doc(257, 3, depth);
            fill(*missing_source, R);
            missing_target->data.active_plane()->common.opacity_mode = 5;
            auto& raster = *missing_target->data.active_plane()->raster;
            raster.set_pixel(255, 0, W);
            raster.set_pixel(255, 1, W);
            check(!raster.tiles.contains({1, 0}), "missing-reference fixture has no second block");
            tool.capture(missing_source, 0, 0, {256, 1});
            auto missing = tool.begin(missing_target, cfg, {256, 1});
            const auto drawn = missing->finish({256, 1});
            check(drawn.performed && drawn.changed_pixels == 2 && drawn.dirty == Rect{255, 0, 2, 2},
                  "in-bounds missing reference uses BLACK/A0 while RW newly materialized clear pixels remain WHITE/A0");
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 257; ++x)
                    check(missing_target->data.active_plane()->raster->pixel(x, y) == (y < 2 && x == 255   ? W
                                                                                       : y < 2 && x == 256 ? R
                                                                                                           : Pixel{}),
                          "complete literal missing-reference map blocks opaque WHITE and copies only clear neighbour");
            check(missing_target->data.active_plane()->raster->tiles.size() == 2,
                  "RW target mask still materializes absent block after begin read");
            missing_target->undo();
            check(missing_target->data.active_plane()->raster->tiles.size() == 1 &&
                      !missing_target->data.active_plane()->raster->tiles.contains({1, 0}) &&
                      missing_target->data.active_plane()->raster->pixel(255, 0) == W,
                  "missing-reference undo restores original allocated WHITE block and absent neighbour");
            missing_target->redo();
            check(missing_target->data.active_plane()->raster->tiles.size() == 2 &&
                      missing_target->data.active_plane()->raster->pixel(256, 0) == R,
                  "missing-reference redo restores physical block and clone colour");
        }
        // Actual CEL persistence, not a raw raster serialization oracle.
        tool.capture(src, 0, 0, {0, 0});
        char temporary[] = "/tmp/paintman-stamp-XXXXXX";
        const int fd = ::mkstemp(temporary);
        if (fd < 0)
            throw std::runtime_error("mkstemp");
        ::close(fd);
        auto persistent = doc(3, 3, 64);
        auto copy = tool.begin(persistent, settings(1), {1, 1});
        check(copy->finish({1, 1}).performed, "persistentstroke");
        persistent->save(temporary);
        const auto reopened = decode_cel(read_file(temporary));
        ::unlink(temporary);
        check(reopened.active_plane()->raster->pixel(1, 1) == R, "actualCELsave/reopen clonepixel");
        std::cout << checks << " stamp tool checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        std::cerr << e.what() << '\n';
        return 1;
    }
}
