#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include "../src/filters/filter_lut.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>

namespace allocation_hook {
std::size_t size{};
std::stop_source* cancel{};
bool fail{}, fired{};
void visit(std::size_t n) {
    if (n == size && (cancel || fail)) {
        fired = true;
        if (cancel)
            cancel->request_stop();
        if (fail)
            throw std::bad_alloc();
    }
}
}  // namespace allocation_hook
void* operator new(std::size_t size) {
    allocation_hook::visit(size);
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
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
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
void put(Raster& r, int x, int y, Pixel p) {
    if (r.depth != 24) {
        r.set_pixel(x, y, p);
        return;
    }
    auto& tile = r.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<Bytes>(r.tile_bytes(), 255);
    const auto at = (std::size_t(y % 256) * 256 + x % 256) * 3;
    (*tile)[at] = p.b / 257;
    (*tile)[at + 1] = p.g / 257;
    (*tile)[at + 2] = p.r / 257;
}
Raster uniform(int depth, int width, int height, unsigned value, unsigned alpha = 65535) {
    Raster r(width, height, depth, 100);
    const auto p = depth == 64
                       ? Pixel{std::uint16_t(value), std::uint16_t(value), std::uint16_t(value), std::uint16_t(alpha)}
                       : Pixel::rgba8(value, value, value, alpha / 257);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            put(r, x, y, p);
    return r;
}
FilterResult run(Raster& r, const FilterExecutionOptions& options = {}) {
    return apply_filter(r, FilterKind::AutoContrast, std::monostate{}, options);
}
RasterSelection mask(int width, int height, bool first) {
    auto bits = std::make_shared<BinaryMask>(width, height);
    if (first)
        bits->set(0, 0);
    return *project_selection({SelectionLayerState::Mask, {0, 0, width, height}, {}, bits}, {}, width, height);
}
DocumentData document(Raster r) {
    auto d = make_document(r.width, r.height, r.depth, r.resolution);
    d.layers[0].planes[0].raster = std::move(r);
    return d;
}
void numerics() {
    for (int depth : {24, 32, 64}) {
        const auto maximum = depth == 64 ? 65535 : 255;
        auto r = uniform(depth, 2, 2, maximum);
        const auto backing = r.tiles.at({0, 0});
        const auto result = run(r);
        check(result.modified() && result.changed_pixels == 4 && r.pixel(1, 1) == Pixel::rgba8(0, 0, 0),
              "upper excluded histogram bins retain native negative span and map white to black");
        check((*backing)[0] == 255, "original source backing survives successful AutoContrast");
        r = uniform(depth, 2, 2, 42);
        const auto identity = r.tiles.at({0, 0});
        check(!run(r).modified() && r.tiles.at({0, 0}) == identity,
              "constant in-range image retains backing on identity output");
    }
    for (int depth : {24, 32}) {
        auto r = uniform(depth, 21, 21, 255);
        int index{};
        for (int value = 10; value <= 30; ++value, ++index)
            put(r, index % 21, index / 21, Pixel::rgba8(value, value, value));
        for (int value = 160; value <= 180; ++value, ++index)
            put(r, index % 21, index / 21, Pixel::rgba8(value, value, value));
        check(run(r).modified() && r.pixel(20, 1) == Pixel::rgba8(253, 253, 253) &&
                  r.pixel(20, 0) == Pixel::rgba8(29, 29, 29),
              "two wide clusters use the first low and second high");
        r = uniform(depth, 2, 2, 10);
        for (int y = 0; y < 2; ++y) {
            put(r, 0, y, Pixel::rgba8(0, 10, 10));
            put(r, 1, y, Pixel::rgba8(1, 200, 200));
        }
        check(run(r).modified() && r.pixel(1, 1) == Pixel::rgba8(0, 254, 254),
              "narrow 0..1 early return does not expand the red range");
        r = uniform(depth, 142, 142, 255);
        put(r, 0, 0, Pixel::rgba8(10, 10, 10));
        put(r, 1, 0, Pixel::rgba8(10, 10, 10));
        put(r, 2, 0, Pixel::rgba8(200, 200, 200));
        put(r, 3, 0, Pixel::rgba8(201, 201, 201));
        check(run(r).modified() && r.pixel(2, 0) == Pixel::rgba8(252, 252, 252) &&
                  r.pixel(3, 0) == Pixel::rgba8(254, 254, 254),
              "binary64 factor subtraction makes the third threshold zero");
        r = uniform(depth, 142, 142, 255);
        put(r, 0, 0, Pixel::rgba8(10, 10, 10));
        put(r, 1, 0, Pixel::rgba8(11, 11, 11));
        check(run(r).modified() && r.pixel(2, 0) == Pixel::rgba8(255, 255, 0) &&
                  r.pixel(1, 0) == Pixel::rgba8(255, 255, 255),
              "only BYTE blue narrows the divided result through signed AX");
        r = uniform(depth, 142, 142, 255);
        put(r, 0, 0, Pixel::rgba8(42, 42, 42));
        check(run(r).modified() && r.pixel(1, 0) == Pixel::rgba8(0, 0, 0),
              "zero native span uses masked CRT AX zero rather than identity or rejection");
    }
    auto word = uniform(64, 5, 5, 65535);
    int i{};
    for (unsigned v = 250; v <= 260; ++v, ++i)
        put(word, i % 5, i / 5, Pixel{std::uint16_t(v), std::uint16_t(v), std::uint16_t(v), 65535});
    for (unsigned v = 1000; v <= 1010; ++v, ++i)
        put(word, i % 5, i / 5, Pixel{std::uint16_t(v), std::uint16_t(v), std::uint16_t(v), 65535});
    for (unsigned v : {63748u, 63749u}) {
        put(word, i % 5, i / 5, Pixel{std::uint16_t(v), std::uint16_t(v), std::uint16_t(v), 65535});
        ++i;
    }
    check(run(word).modified() && word.pixel(3, 4) == Pixel{63499, 63499, 63499, 65535},
          "WORD cluster high starts at literal 249 and negative-span scale wraps through signed AX");
}
void sampling_and_selection() {
    constexpr unsigned samples[]{50, 51, 70, 200, 201, 130};
    constexpr unsigned byte24[]{0, 1, 33, 252, 253, 134}, byte32[]{63, 64, 88, 252, 253, 163},
        word64[]{16319, 16645, 22847, 65278, 65535, 42430};
    for (int depth : {24, 32, 64}) {
        auto r = uniform(depth, 3, 2, 1);
        for (int i = 0; i < 6; ++i) {
            const auto v = std::uint16_t(samples[i] * (depth == 64 ? 257 : 1));
            put(r, i % 3, i / 3, depth == 64 ? Pixel{v, v, v, 65535} : Pixel::rgba8(v, v, v));
        }
        check(run(r).modified(), "nonsquare AutoContrast executes");
        for (int i = 0; i < 6; ++i) {
            const auto v = std::uint16_t(depth == 24 ? byte24[i] * 257 : depth == 32 ? byte32[i] * 257 : word64[i]);
            check(
                r.pixel(i % 3, i / 3) == Pixel{v, v, v, 65535},
                "transposed histogram uses depth-specific out-of-range getter and normal second-pass observed colors");
        }
        r = uniform(depth, 2, 2, depth == 64 ? 65535 : 255);
        const auto original = r;
        const auto result = apply_filter_region(r, FilterKind::AutoContrast, std::monostate{}, Rect{0, 0, 1, 1}, {}, {},
                                                mask(2, 2, true));
        check(result.modified() && result.changed_pixels == 1 && r.pixel(0, 0) == Pixel::rgba8(0, 0, 0) &&
                  r.pixel(1, 0) == original.pixel(1, 0),
              "actual mask gates final writes after full-surface statistics");
        r = uniform(depth, 2, 2, depth == 64 ? 65535 : 255);
        check(run(r, {true, false}).modified() && r.pixel(0, 0) == Pixel::rgba8(0, 0, 0),
              "AutoContrast ordinary table path has no additional mode5 white key");
    }
    for (int depth : {32, 64}) {
        auto r = uniform(depth, 2, 2, 10, 100 * 257);
        put(r, 1, 0, Pixel::rgba8(200, 200, 200, 100));
        put(r, 1, 1, Pixel::rgba8(200, 200, 200, 0));
        const auto source = r;
        const auto pointer = r.tiles.at({0, 0});
        check(!run(r, {false, true}).modified() && r.tiles.at({0, 0}) == pointer,
              "unobserved alpha entries retain identity rather than full-domain remapping");
        auto latent = uniform(depth, 2, 2, 10, 100 * 257);
        put(latent, 1, 1, Pixel::rgba8(200, 200, 200, 0));
        const auto transparent = latent.pixel(1, 1);
        run(latent);
        check(latent.pixel(0, 0) == Pixel::rgba8(0, 0, 0, 100) && latent.pixel(1, 1) == transparent,
              "unique zero-alpha latent RGB contributes the histogram maximum while its final RGB is skipped");
    }
    auto r = uniform(24, 2, 2, 255);
    const auto result =
        apply_filter_region(r, FilterKind::AutoContrast, std::monostate{}, Rect{0, 0, 1, 1}, {false, true});
    check(result.modified() && result.changed_pixels == 1 && r.pixel(1, 0) == Pixel::rgba8(255, 255, 0) &&
              r.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "RGB24 mode4 can change the next unselected physical B byte");
    r = uniform(24, 2, 2, 42);
    const auto pointer = r.tiles.at({0, 0});
    check(!run(r, {false, true}).modified() && r.tiles.at({0, 0}) == pointer,
          "unobserved RGB24 padding remains identity even when statistics sees other values");
}
void topology_and_failures() {
    for (int depth : {24, 32, 64}) {
        Raster r(257, 1, depth, 100);
        const auto result = apply_filter_region(r, FilterKind::AutoContrast, std::monostate{}, Rect{0, 0, 1, 1}, {}, {},
                                                mask(257, 1, false));
        check(result.modified() && result.changed_pixels == (depth == 24 ? 257u : 0u) && r.tiles.size() == 2,
              "statistics materializes every logical tile even with empty actual coverage");
        check((*r.tiles.at({1, 0}))[0] == 255 && (depth == 24 || (*r.tiles.at({1, 0}))[depth / 8 - 1] == 0),
              "missing valid tiles retain white RGB and typed zero alpha");
        Raster empty(257, 1, depth, 100);
        check(!apply_filter_region(empty, FilterKind::AutoContrast, std::monostate{}, Rect{300, 0, 1, 1}).modified() &&
                  empty.tiles.empty(),
              "empty clipped rectangle preserves absent topology");
        allocation_hook::size = empty.tile_bytes();
        std::stop_source during;
        allocation_hook::cancel = &during;
        allocation_hook::fired = false;
        const auto cancelled = apply_filter(empty, FilterKind::AutoContrast, std::monostate{}, during.get_token());
        allocation_hook::cancel = nullptr;
        check(allocation_hook::fired && cancelled.cancelled() && empty.tiles.empty(),
              "cancellation during missing-tile materialization publishes no storage");
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        const auto failed = run(empty);
        allocation_hook::fail = false;
        check(allocation_hook::fired && failed.rejected() && empty.tiles.empty(),
              "tile allocation failure preserves the complete input");
        filter_detail::FilterCosts costs{0, UINT64_MAX};
        check(filter_detail::apply_auto_contrast(empty, std::monostate{}, {}, {}, {}, {}, &costs).rejected() &&
                  empty.tiles.empty(),
              "shared work budget rejects before staging or allocation");
        costs = {std::uint64_t(PTRDIFF_MAX), 0};
        check(filter_detail::apply_auto_contrast(empty, std::monostate{}, {}, {}, {}, {}, &costs).rejected() &&
                  empty.tiles.empty(),
              "shared storage budget rejects before staging or allocation");
        std::stop_source pre;
        pre.request_stop();
        check(apply_filter(empty, FilterKind::AutoContrast, std::monostate{}, pre.get_token()).cancelled() &&
                  empty.tiles.empty(),
              "pre-cancel avoids source materialization");
        auto present = uniform(depth, 2, 2, depth == 64 ? 65535 : 255);
        const auto backing = present.tiles.at({0, 0});
        const auto physical = *backing;
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        const auto clone_failed = run(present);
        allocation_hook::fail = false;
        check(allocation_hook::fired && clone_failed.rejected() && present.tiles.at({0, 0}) == backing &&
                  *backing == physical,
              "existing source tile clone failure leaves every original byte untouched");
    }
    auto r = uniform(24, 256, 256, 255);
    const auto pointer = r.tiles.at({0, 0});
    const auto before = *pointer;
    check(run(r).rejected() && r.tiles.at({0, 0}) == pointer && *pointer == before,
          "late physical fourth-byte refusal rolls back earlier mapped pixels");
    check(apply_filter_region(r, FilterKind::AutoContrast, std::monostate{}, Rect{0, 0, 255, 256}).modified(),
          "selection excluding the physical final sample can execute safely");
    Raster missing(256, 256, 24);
    check(run(missing).rejected() && missing.tiles.empty(),
          "AutoContrast stats allocation does not use the ordinary LUT missing RectFill shortcut");
    for (int depth : {1, 2, 8, 16}) {
        Raster unsupported(2, 2, depth);
        check(run(unsupported).rejected() && unsupported.tiles.empty(),
              "low-depth shared-worker rejection does not publish histogram allocations");
    }
    r = uniform(32, 2, 2, 255);
    const auto identity = r.tiles.at({0, 0});
    check(apply_filter(r, FilterKind::AutoContrast, ContrastSettings{}).rejected() && r.tiles.at({0, 0}) == identity,
          "mismatched settings reject atomically");
    auto bad = r;
    bad.tiles[{0, 0}] = std::make_shared<Bytes>(3);
    check(run(bad).rejected() && bad.tiles.at({0, 0})->size() == 3, "short source tiles reject before any typed read");
    bad = r;
    bad.resolution = std::numeric_limits<double>::quiet_NaN();
    check(run(bad).rejected() && bad.tiles.at({0, 0}) == identity, "nonfinite metadata rejects atomically");
}
void publication() {
    auto d = document(uniform(24, 2, 2, 255));
    for (int depth : {32, 64}) {
        auto p = document(uniform(depth, 2, 2, depth == 64 ? 65535 : 255)).layers[0].planes[0];
        d.layers[0].planes.push_back(std::move(p));
    }
    auto result = apply_filter(d, FilterKind::AutoContrast, std::monostate{});
    check(result.modified() && result.changed_pixels == 12,
          "one Document execution handles mixed canonical precisions with shared costs");
    for (const auto& p : d.layers[0].planes)
        check(p.pixels_changed && p.raster->pixel(1, 1) == Pixel::rgba8(0, 0, 0),
              "every consumed plane marks and publishes typed output");
    auto reopened = decode_cel(encode_cel(d));
    check(reopened.layers[0].planes[0].raster->tiles.empty(),
          "canonical CEL Optimize removes a completely black RGB24 tile");
    auto retained = document(uniform(24, 2, 2, 10));
    for (int x = 0; x < 2; ++x)
        put(*retained.layers[0].planes[0].raster, x, 1, Pixel::rgba8(200, 200, 200));
    apply_filter(retained, FilterKind::AutoContrast, std::monostate{});
    check(decode_cel(encode_cel(retained)).layers[0].planes[0].raster->pixel(1, 1) == Pixel::rgba8(254, 254, 254),
          "nonempty RGB24 AutoContrast output survives canonical CEL save/reopen");
    auto invalid = document(uniform(24, 2, 2, 255));
    auto sibling = invalid.layers[0].planes[0];
    sibling.common.depth = 16;
    sibling.raster.emplace(2, 2, 16);
    invalid.layers[0].planes.push_back(sibling);
    const auto original = invalid.layers[0].planes[0].raster->tiles.at({0, 0});
    check(apply_filter(invalid, FilterKind::AutoContrast, std::monostate{}).rejected() &&
              invalid.layers[0].planes[0].raster->tiles.at({0, 0}) == original,
          "later unsupported sibling rolls back all earlier mapped targets");
    invalid = document(uniform(24, 2, 2, 255));
    invalid.layers[0].planes[0].common.depth = 64;
    check(apply_filter(invalid, FilterKind::AutoContrast, std::monostate{}).rejected(),
          "mismatched Common table precision is explicitly rejected");
    invalid = document(uniform(24, 2, 2, 255));
    invalid.layers[0].planes[0].common.opacity_mode = 4;
    check(apply_filter(invalid, FilterKind::AutoContrast, std::monostate{}).rejected(),
          "ordinary Document command retains native mode4 admission boundary");
    Document doc(document(Raster(2, 2, 32, 100)));
    doc.transact(
        "AutoContrast storage",
        [&](DocumentData& candidate) {
            const auto outcome = apply_filter(candidate, FilterKind::AutoContrast, std::monostate{});
            if (!outcome.modified() || outcome.changed_pixels)
                throw std::runtime_error("missing storage-only result");
        },
        HistorySelection::PreserveCurrent);
    check(doc.can_undo() && doc.data.layers[0].planes[0].pixels_changed &&
              doc.data.layers[0].planes[0].raster->tiles.size() == 1,
          "real Document history publishes transparent materialization with zero changed pixels");
    doc.undo();
    check(doc.data.layers[0].planes[0].raster->tiles.empty(), "Undo restores absent source backing");
    doc.redo();
    check(doc.data.layers[0].planes[0].raster->tiles.size() == 1, "Redo restores allocated transparent backing");
    check(decode_cel(encode_cel(doc.data)).layers[0].planes[0].raster->tiles.empty(),
          "canonical save applies its independent transparent storage Optimize");
}
}  // namespace
int main() {
    try {
        numerics();
        sampling_and_selection();
        topology_and_failures();
        publication();
        std::cout << checks << " AutoContrast checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::cancel = nullptr;
        allocation_hook::fail = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
