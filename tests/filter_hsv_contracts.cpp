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
using Rgb = std::array<unsigned, 3>;
constexpr std::array<FilterExecutionOptions, 3> modes{{{}, {false, true}, {true, false}}};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
void write(Bytes& bytes, std::size_t at, unsigned value, bool word) {
    bytes[at] = std::uint8_t(value);
    if (word)
        bytes[at + 1] = std::uint8_t(value >> 8);
}
void put(Raster& r, int x, int y, Rgb rgb, unsigned alpha = 0) {
    const bool word = r.depth == 64;
    const int lane = word ? 2 : 1;
    auto& backing = r.tiles[{x / 256, y / 256}];
    if (!backing)
        backing = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
    const auto at = (std::size_t(y % 256) * 256 + x % 256) * (r.depth / 8);
    for (int c = 0; c < 3; ++c)
        write(*backing, at + (2 - c) * lane, rgb[c], word);
    if (r.depth != 24)
        write(*backing, at + 3 * lane, alpha, word);
}
Raster sample(int depth, Rgb rgb, unsigned alpha = 0) {
    Raster r(1, 1, depth, 100);
    put(r, 0, 0, rgb, alpha);
    if (depth == 24)
        (*r.tiles.at({0, 0}))[3] = 0;
    return r;
}
RasterSelection mask(int width, int height, std::initializer_list<std::array<int, 2>> points) {
    auto bits = std::make_shared<BinaryMask>(width, height);
    for (auto p : points)
        bits->set(p[0], p[1]);
    return *project_selection({SelectionLayerState::Mask, {0, 0, width, height}, {}, bits}, {}, width, height);
}
DocumentData document(Raster r) {
    auto d = make_document(r.width, r.height, r.depth, r.resolution);
    d.layers[0].planes[0].raster = std::move(r);
    d.layers[0].planes[0].pixels_changed = false;
    return d;
}
FilterResult run(Raster& r, HsvSettings settings = {}, FilterExecutionOptions options = {}) {
    return apply_filter(r, FilterKind::Hsv, settings, options);
}
struct Literal {
    Rgb input;
    HsvSettings settings;
    Rgb output;
};
void literals() {
    // Independent literals from 662E10/662FE0/663120 in the PC53 profile.
    const std::array byte{Literal{{108, 248, 192}, {0, 0, 0}, {107, 248, 192}},
                          Literal{{108, 248, 192}, {180, 0, 0}, {248, 107, 164}},
                          Literal{{101, 30, 243}, {0, 100, 0}, {81, 0, 243}},
                          Literal{{64, 160, 78}, {60, 50, -25}, {24, 106, 120}},
                          Literal{{160, 78, 0}, {-17.25, 33.3, -62.5}, {60, 12, 0}},
                          Literal{{62, 255, 79}, {0, 0, 100}, {62, 255, 79}},
                          Literal{{0, 255, 255}, {180, 0, 0}, {255, 0, 4}},
                          Literal{{0, 255, 255}, {-180, 0, 0}, {255, 0, 0}},
                          Literal{{255, 0, 0}, {-180, 0, 0}, {0, 255, 255}},
                          Literal{{32, 128, 255}, {0, -100, 0}, {255, 255, 255}},
                          Literal{{32, 128, 255}, {0, 0, -100}, {0, 0, 0}},
                          Literal{{32, 128, 255}, {0, 100, 0}, {0, 109, 255}},
                          Literal{{42, 42, 42}, {180, 100, 0}, {0, 42, 42}},
                          Literal{{0, 0, 0}, {0, 100, 100}, {255, 0, 0}},
                          Literal{{200, 100, 20}, {17, 33.3, -25}, {150, 111, 10}},
                          Literal{{200, 20, 100}, {17, 33.3, -25}, {150, 10, 32}},
                          Literal{{100, 200, 20}, {17, 33.3, -25}, {32, 150, 10}},
                          Literal{{20, 200, 100}, {17, 33.3, -25}, {10, 150, 111}},
                          Literal{{100, 20, 200}, {17, 33.3, -25}, {111, 10, 150}},
                          Literal{{20, 100, 200}, {17, 33.3, -25}, {10, 32, 150}}};
    const std::array word{Literal{{27756, 63736, 49344}, {0, 0, 0}, {27755, 63736, 49344}},
                          Literal{{0, 65535, 65535}, {180, 0, 0}, {65535, 0, 1092}},
                          Literal{{12345, 45678, 60000}, {0, -100, 0}, {60000, 60000, 60000}},
                          Literal{{12345, 45678, 60000}, {0, 100, 0}, {0, 41967, 60000}},
                          Literal{{12345, 45678, 60000}, {0, 0, 100}, {13483, 49891, 65535}},
                          Literal{{12345, 45678, 60000}, {0, 0, -100}, {0, 0, 0}}};
    const auto verify = [&](int depth, const Literal& literal, FilterExecutionOptions mode) {
        auto r = sample(depth, literal.input, 0);
        const auto source = r.tiles.at({0, 0});
        const auto original = *source;
        auto expected = original;
        const bool wide = depth == 64;
        const int lane = wide ? 2 : 1;
        for (int c = 0; c < 3; ++c)
            write(expected, (2 - c) * lane, literal.output[c], wide);
        const auto result = run(r, literal.settings, mode);
        const auto changed = std::size_t(literal.input != literal.output);
        check(
            !result.rejected() && result.modified() == bool(changed) && result.changed_pixels == changed &&
                *r.tiles.at({0, 0}) == expected,
            "HSV matches independent literal, retains alpha/fourth-byte/padding, and processes zero-alpha RGB in every mode");
        check(*source == original && (changed || r.tiles.at({0, 0}) == source),
              "successful HSV uses private backing and preserves identity pointers on no-op");
    };
    for (const auto& mode : modes) {
        for (int depth : {24, 32})
            for (const auto& literal : byte)
                verify(depth, literal, mode);
        for (const auto& literal : word)
            verify(64, literal, mode);
    }
    for (int depth : {32, 64}) {
        auto r = sample(depth, depth == 64 ? Rgb{27756, 63736, 49344} : Rgb{108, 248, 192}, 0x4567);
        const auto alpha = r.pixel(0, 0).a;
        check(run(r).modified() && r.pixel(0, 0).a == alpha,
              "HSV preserves nonzero BYTE/WORD alpha while neutral settings can change RGB");
    }
}
void storage_and_selection() {
    for (int depth : {24, 32, 64}) {
        Raster source(257, 257, depth, 100);
        put(source, 256, 256, {42, 42, 42}, 0);
        const auto backing = source.tiles.at({1, 1});
        const auto bytes = *backing;
        for (bool empty_mask : {false, true}) {
            auto r = source;
            const auto outcome =
                apply_filter_region(r, FilterKind::Hsv, HsvSettings{}, Rect{0, 0, 257, 257}, {}, {},
                                    mask(257, 257,
                                         empty_mask ? std::initializer_list<std::array<int, 2>>{}
                                                    : std::initializer_list<std::array<int, 2>>{{256, 256}}));
            check(outcome.modified() && outcome.changed_pixels == (depth == 24 ? 65536u : 0u) && r.tiles.size() == 2 &&
                      r.tiles.at({1, 1}) == backing && *backing == bytes,
                  "nonempty ROI materializes only top-left white storage even when actual mask has no bits");
            check(!r.tiles.contains({1, 0}) && !r.tiles.contains({0, 1}) &&
                      r.pixel(0, 0) == Pixel{65535, 65535, 65535, std::uint16_t(depth == 24 ? 65535 : 0)},
                  "other missing blocks stay absent and new RGB24/RGBA clear values are typed");
            const auto& white = *r.tiles.at({0, 0});
            const auto stride = depth / 8;
            check(white[white.size() - stride] == 255 && (depth == 24 || white.back() == 0),
                  "new block physical padding retains typed clear bytes");
        }
        for (Rect bounds : {Rect{300, 300, 1, 1}, Rect{0, 0, 0, 0},
                            Rect{std::numeric_limits<int>::max(), 0, std::numeric_limits<int>::max(), 1}}) {
            auto r = source;
            check(apply_filter_region(r, FilterKind::Hsv, HsvSettings{}, bounds).status == FilterStatus::Unchanged &&
                      r.tiles == source.tiles,
                  "modern empty clipped bounds skip native pre-lock allocation and preserve topology");
        }
        Raster missing(3, 3, depth, 100);
        const auto result = run(missing, HsvSettings{0, 100, 0});
        check(result.modified() && result.changed_pixels == 9 && missing.tiles.size() == 1 &&
                  missing.pixel(1, 1) == Pixel{65535, 0, 0, std::uint16_t(depth == 24 ? 65535 : 0)},
              "HSV processes newly materialized white RGB regardless of clear alpha");
        const auto& padding = *missing.tiles.at({0, 0});
        check(padding[padding.size() - depth / 8] == 255, "output leaves unvisited physical padding at clear RGB");
    }
    auto r = sample(24, {108, 248, 192});
    r.width = 256;
    r.height = 256;
    const auto pointer = r.tiles.at({0, 0});
    const auto original = *pointer;
    check(run(r).rejected() && r.tiles.at({0, 0}) == pointer && *pointer == original,
          "late selected physical-tail refusal rolls back earlier transformed RGB bytes");
    const auto selected =
        apply_filter_region(r, FilterKind::Hsv, HsvSettings{}, Rect{0, 0, 256, 256}, {}, {}, mask(256, 256, {{0, 0}}));
    check(selected.modified() && selected.changed_pixels == 1 && r.pixel(0, 0) == Pixel::rgba8(107, 248, 192),
          "mask excludes unsafe physical tail before its fourth-byte access");
    Raster missing(256, 256, 24, 100);
    check(run(missing).rejected() && missing.tiles.empty(),
          "unsafe final sample rolls back new top-left materialization");
    check(apply_filter_region(missing, FilterKind::Hsv, HsvSettings{}, Rect{255, 255, 1, 1}, {}, {}, mask(256, 256, {}))
                  .modified() &&
              missing.tiles.size() == 1,
          "empty mask with nonempty bounds suppresses unsafe access but retains successful materialization");
    Raster skip(512, 512, 24, 100);
    check(apply_filter_region(skip, FilterKind::Hsv, HsvSettings{}, Rect{511, 511, 1, 1}).modified() &&
              skip.tiles.size() == 1 && !skip.tiles.contains({1, 1}),
          "unselected top-left materializes while missing unsafe non-top-left block is skipped");
    Raster row(256, 2, 24, 100);
    put(row, 255, 0, {108, 248, 192});
    auto expected = *row.tiles.at({0, 0});
    expected[255 * 3 + 2] = 107;
    const auto row_source = row.tiles.at({0, 0});
    check(apply_filter_region(row, FilterKind::Hsv, HsvSettings{}, Rect{255, 0, 1, 1}).modified() &&
              *row.tiles.at({0, 0}) == expected && (*row_source)[255 * 3 + 2] == 108,
          "HSV next-row fourth-byte copy is identity and does not transform unselected neighbor or padding");
}
void failures() {
    for (int depth : {1, 2, 8, 16}) {
        Raster r(2, 1, depth, 100);
        r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
        const auto tiles = r.tiles;
        check(run(r).rejected() && r.tiles == tiles, "HSV preserves native rejection for lower packed/gray depths");
    }
    for (int depth : {24, 32, 64}) {
        for (int bad = 0; bad < 6; ++bad) {
            auto r = sample(depth, {108, 248, 192});
            if (bad == 0)
                r.tiles[{0, 0}] = {};
            if (bad == 1)
                r.tiles[{0, 0}] = std::make_shared<Bytes>(3);
            if (bad == 2)
                r.tiles[{1, 0}] = r.tiles.at({0, 0});
            if (bad == 3)
                r.color_order = 0;
            if (bad == 4)
                r.resolution = std::numeric_limits<double>::quiet_NaN();
            if (bad == 5)
                r.width = 0;
            const auto tiles = r.tiles;
            check(run(r).rejected() && r.tiles == tiles,
                  "malformed HSV target rejects before private allocation or reads");
        }
        Raster missing(3, 3, depth, 100);
        check(apply_filter(missing, FilterKind::Hsv, ContrastSettings{}).rejected() && missing.tiles.empty(),
              "HSV settings variant mismatch leaves missing topology unchanged");
        for (const auto& settings : {HsvSettings{181, 0, 0}, HsvSettings{0, -101, 0}, HsvSettings{0, 0, 101},
                                     HsvSettings{0, 0, std::numeric_limits<double>::infinity()},
                                     HsvSettings{std::numeric_limits<double>::quiet_NaN(), 0, 0}})
            check(run(missing, settings).rejected() && missing.tiles.empty(),
                  "HSV out-of-range or nonfinite settings reject atomically");
        std::stop_source pre;
        pre.request_stop();
        check(apply_filter(missing, FilterKind::Hsv, HsvSettings{}, pre.get_token()).cancelled() &&
                  missing.tiles.empty(),
              "pre-cancel leaves input missing");
        allocation_hook::size = missing.tile_bytes();
        std::stop_source during;
        allocation_hook::cancel = &during;
        allocation_hook::fired = false;
        const auto cancelled = apply_filter(missing, FilterKind::Hsv, HsvSettings{}, during.get_token());
        allocation_hook::cancel = nullptr;
        check(allocation_hook::fired && cancelled.cancelled() && missing.tiles.empty(),
              "cancellation during clear-tile allocation publishes no backing");
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        const auto failed = run(missing);
        allocation_hook::fail = false;
        check(allocation_hook::fired && failed.rejected() && missing.tiles.empty(),
              "clear-tile allocation failure leaves complete input unchanged");
        auto r = sample(depth, depth == 64 ? Rgb{27756, 63736, 49344} : Rgb{108, 248, 192});
        const auto pointer = r.tiles.at({0, 0});
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        const auto clone = run(r);
        allocation_hook::fail = false;
        check(allocation_hook::fired && clone.rejected() && r.tiles.at({0, 0}) == pointer,
              "existing-tile clone failure preserves original shared backing");
        filter_detail::FilterCosts costs{0, UINT64_MAX};
        check(filter_detail::apply_hsv(missing, HsvSettings{}, {}, {}, {}, &costs).rejected() && missing.tiles.empty(),
              "shared work exhaustion refuses before publication");
        costs = {std::uint64_t(PTRDIFF_MAX), 0};
        check(filter_detail::apply_hsv(missing, HsvSettings{}, {}, {}, {}, &costs).rejected() && missing.tiles.empty(),
              "shared storage exhaustion refuses before publication");
        costs = {0, UINT64_MAX - 4};
        check(filter_detail::apply_hsv(r, HsvSettings{}, {}, {}, {}, &costs).rejected() &&
                  r.tiles.at({0, 0}) == pointer,
              "numeric work is charged separately after logical scan admission");
    }
}
void publication() {
    auto d = document(sample(24, {108, 248, 192}));
    for (int depth : {32, 64})
        d.layers[0].planes.push_back(
            document(sample(depth, depth == 64 ? Rgb{27756, 63736, 49344} : Rgb{108, 248, 192})).layers[0].planes[0]);
    d.layers[0].common.x = 7;
    d.layers[0].common.y = -2;
    for (auto& p : d.layers[0].planes) {
        p.common.x = 99;
        p.common.y = 99;
    }
    const auto result = apply_filter_region(d, FilterKind::Hsv, HsvSettings{}, Rect{7, -2, 1, 1});
    check(result.modified() && result.changed_pixels == 3 &&
              d.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(107, 248, 192),
          "Document handles mixed canonical depths and translates by owner origin only");
    for (const auto& p : d.layers[0].planes)
        check(p.pixels_changed, "every modified consumed sibling marks payload changed");
    auto bad = document(Raster(3, 3, 24, 100));
    auto sibling = bad.layers[0].planes[0];
    sibling.common.depth = 16;
    sibling.raster.emplace(3, 3, 16, 100);
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter(bad, FilterKind::Hsv, HsvSettings{}).rejected() &&
              bad.layers[0].planes[0].raster->tiles.empty() && !bad.layers[0].planes[0].pixels_changed,
          "later native-unsupported sibling rolls back earlier materialization");
    bad = document(Raster(3, 3, 24, 100));
    sibling = bad.layers[0].planes[0];
    sibling.raster->resolution = 200;
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter_region(bad, FilterKind::Hsv, HsvSettings{}, Rect{0, 0, 1, 1}).rejected() &&
              bad.layers[0].planes[0].raster->tiles.empty(),
          "selected different-DPI sibling rejects the whole candidate");
    bad = document(Raster(3, 3, 24, 100));
    bad.layers[0].planes[0].common.opacity_mode = 4;
    sibling = bad.layers[0].planes[0];
    sibling.raster.emplace(3, 3, 16, 100);
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter(bad, FilterKind::Hsv, HsvSettings{0, 100, 0}).modified() &&
              bad.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(255, 0, 0) &&
              bad.layers[0].planes[1].raster->tiles.empty(),
          "mode4 changes current-plane RGB and retains existing sibling target policy");
    bad = document(Raster(40000, 1000, 24, 100));
    bad.layers[0].planes.push_back(bad.layers[0].planes[0]);
    check(apply_filter_region(bad, FilterKind::Hsv, HsvSettings{}, Rect{0, 0, 1, 1}).modified() &&
              bad.layers[0].planes[0].raster->tiles.size() == 1 && bad.layers[0].planes[1].raster->tiles.size() == 1,
          "one-pixel Hsv edits initialize both large sparse siblings");
    Document doc(document(Raster(3, 3, 32, 100)));
    doc.transact(
        "HSV transparent storage",
        [](DocumentData& candidate) {
            const auto r = apply_filter(candidate, FilterKind::Hsv, HsvSettings{});
            if (!r.modified() || r.changed_pixels)
                throw std::runtime_error("storage-only HSV did not apply");
        },
        HistorySelection::PreserveCurrent);
    check(doc.can_undo() && doc.data.layers[0].planes[0].pixels_changed &&
              doc.data.layers[0].planes[0].raster->tiles.size() == 1,
          "real Document transaction records zero-pixel transparent materialization");
    doc.undo();
    check(doc.data.layers[0].planes[0].raster->tiles.empty(), "Undo restores missing topology");
    doc.redo();
    check(doc.data.layers[0].planes[0].raster->tiles.size() == 1, "Redo restores complete transparent backing");
    check(decode_cel(encode_cel(doc.data)).layers[0].planes[0].raster->tiles.empty(),
          "canonical save applies independent transparent storage Optimize");
    auto saved = document(Raster(3, 3, 24, 100));
    apply_filter(saved, FilterKind::Hsv, HsvSettings{0, 100, 0});
    const auto reopened = decode_cel(encode_cel(saved));
    check(reopened.layers[0].planes[0].raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0) &&
              reopened.layers[0].planes[0].raster->tiles.size() == 1,
          "nonempty RGB24 output survives canonical CEL save/reopen");
}
}  // namespace
int main() {
    try {
        literals();
        storage_and_selection();
        failures();
        publication();
        std::cout << checks << " HSV checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::cancel = nullptr;
        allocation_hook::fail = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
