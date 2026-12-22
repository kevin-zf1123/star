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
constexpr std::array<FilterExecutionOptions, 4> modes{{{}, {false, true}, {true, false}, {true, true}}};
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
FilterResult run(Raster& r, ColorBalanceSettings settings = {}, FilterExecutionOptions options = {}) {
    return apply_filter(r, FilterKind::ColorBalance, settings, options);
}
struct Literal {
    Rgb input;
    ColorBalanceSettings settings;
    Rgb output;
};
void literals() {
    const auto huge = std::numeric_limits<double>::max();
    // Independently derived PC53 literals from 65C6E0, including exponent1.
    const std::array byte{Literal{{33, 37, 41}, {0, 0, 0, 0}, {32, 36, 40}},
                          Literal{{1, 64, 128}, {-100, 100, 100, 1}, {0, 127, 180}},
                          Literal{{0, 127, 255}, {100, 0, -100, 0}, {0, 127, 255}},
                          Literal{{1, 64, 128}, {huge, -huge, huge, 0}, {15, 16, 180}},
                          Literal{{33, 127, 201}, {12.5, -37.25, 63.125, 0}, {39, 103, 218}},
                          Literal{{3, 87, 254}, {0.125, -0.5, 99.75, 0}, {3, 86, 254}}};
    const std::array word{Literal{{33, 37, 41}, {0, 0, 0, 0}, {32, 36, 40}},
                          Literal{{1, 64, 128}, {-100, 100, 100, 1}, {0, 2047, 2896}},
                          Literal{{33, 32768, 65534}, {0, -100, 0, 0}, {32, 16384, 65534}},
                          Literal{{1, 64, 128}, {huge, -huge, huge, 0}, {255, 0, 2896}},
                          Literal{{264, 1056, 4224}, {0, 0, 0, 0}, {263, 1055, 4223}},
                          Literal{{16896, 33792, 65534}, {0, 0, 0, 0}, {16895, 33791, 65534}},
                          Literal{{4660, 32769, 65534}, {12.5, -37.25, 63.125, 0}, {5803, 26716, 65534}},
                          Literal{{257, 32769, 65534}, {-99.75, 33.3, -0.125, 0}, {1, 37801, 65533}}};
    const auto verify = [&](int depth, Literal literal, FilterExecutionOptions mode, unsigned alpha, int keep) {
        auto r = sample(depth, literal.input, alpha);
        const auto source = r.tiles.at({0, 0});
        const auto original = *source;
        auto expected = original;
        literal.settings.keep_luminosity = keep;
        const bool wide = depth == 64;
        const int lane = wide ? 2 : 1;
        for (int c = 0; c < 3; ++c)
            write(expected, (2 - c) * lane, literal.output[c], wide);
        const auto result = run(r, literal.settings, mode);
        const auto changed = std::size_t(literal.input != literal.output);
        check(
            !result.rejected() && result.modified() == bool(changed) && result.changed_pixels == changed &&
                *r.tiles.at({0, 0}) == expected,
            "ColorBalance matches independent literal and retains alpha/fourth-byte/padding for every mode, alpha and ignored keep flag");
        check(*source == original && (changed || r.tiles.at({0, 0}) == source),
              "ColorBalance never mutates shared source and retains identity backing pointers");
    };
    for (const auto& mode : modes)
        for (unsigned alpha : {0u, 1u, 65535u})
            for (int keep : {std::numeric_limits<int>::min(), 0, 1, std::numeric_limits<int>::max()}) {
                for (int depth : {24, 32})
                    for (const auto& literal : byte)
                        verify(depth, literal, mode, alpha, keep);
                for (const auto& literal : word)
                    verify(64, literal, mode, alpha, keep);
            }
}
void storage_and_selection() {
    for (int depth : {24, 32, 64}) {
        Raster source(257, 257, depth, 100);
        put(source, 256, 256, {0, 0, 0}, 0);
        const auto pointer = source.tiles.at({1, 1});
        const auto bytes = *pointer;
        for (bool empty_mask : {false, true}) {
            auto r = source;
            const auto outcome =
                apply_filter_region(r, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{0, 0, 257, 257}, {}, {},
                                    mask(257, 257,
                                         empty_mask ? std::initializer_list<std::array<int, 2>>{}
                                                    : std::initializer_list<std::array<int, 2>>{{256, 256}}));
            check(outcome.modified() && outcome.changed_pixels == (depth == 24 ? 65536u : 0u) && r.tiles.size() == 2 &&
                      r.tiles.at({1, 1}) == pointer && *pointer == bytes,
                  "nonempty work bounds materialize only typed top-left backing independently of selected mask bits");
            check(!r.tiles.contains({1, 0}) && !r.tiles.contains({0, 1}) &&
                      r.pixel(0, 0) == Pixel{65535, 65535, 65535, std::uint16_t(depth == 24 ? 65535 : 0)},
                  "other missing blocks stay absent and new clear values follow actual depth");
            const auto& white = *r.tiles.at({0, 0});
            check(white[white.size() - depth / 8] == 255 && (depth == 24 || white.back() == 0),
                  "new physical padding retains typed default values");
        }
        for (Rect bounds : {Rect{300, 300, 1, 1}, Rect{0, 0, 0, 0},
                            Rect{std::numeric_limits<int>::max(), 0, std::numeric_limits<int>::max(), 1}}) {
            auto r = source;
            check(apply_filter_region(r, FilterKind::ColorBalance, ColorBalanceSettings{}, bounds).status ==
                          FilterStatus::Unchanged &&
                      r.tiles == source.tiles,
                  "modern empty-bounds policy skips native pre-lock allocation");
        }
        auto r = sample(depth, {33, 37, 41});
        const auto original = r.tiles;
        check(apply_filter_region(r, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{0, 0, 1, 1}, {}, {},
                                  mask(1, 1, {}))
                          .status == FilterStatus::Unchanged &&
                  r.tiles == original,
              "actual zero mask preserves existing nonidentity RGB without COW");
        Raster missing(3, 3, depth, 100);
        const auto result = run(missing, {100, -100, 37.5, 1});
        check(result.modified() && result.changed_pixels == (depth == 24 ? 9u : 0u) && missing.tiles.size() == 1 &&
                  missing.pixel(1, 1) == Pixel{65535, 65535, 65535, std::uint16_t(depth == 24 ? 65535 : 0)},
              "newly allocated white RGB remains white for finite settings, including zero-alpha backing");
    }
    auto r = sample(24, {33, 37, 41});
    r.width = 256;
    r.height = 256;
    const auto pointer = r.tiles.at({0, 0});
    const auto original = *pointer;
    check(run(r).rejected() && r.tiles.at({0, 0}) == pointer && *pointer == original,
          "late selected physical-tail refusal rolls back earlier transformed RGB");
    check(apply_filter_region(r, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{0, 0, 256, 256}, {}, {},
                              mask(256, 256, {{0, 0}}))
                      .changed_pixels == 1 &&
              r.pixel(0, 0) == Pixel::rgba8(32, 36, 40),
          "actual mask gate excludes unsafe physical sample before fourth-byte access");
    Raster missing(256, 256, 24, 100);
    check(run(missing).rejected() && missing.tiles.empty(),
          "unsafe top-left physical corner rolls back initial materialization");
    check(apply_filter_region(missing, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{255, 255, 1, 1}, {}, {},
                              mask(256, 256, {}))
                  .modified() &&
              missing.tiles.size() == 1,
          "zero mask can exclude unsafe corner while retaining typed allocation");
    Raster skip(512, 512, 24, 100);
    check(
        apply_filter_region(skip, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{511, 511, 1, 1}).modified() &&
            skip.tiles.size() == 1 && !skip.tiles.contains({1, 1}),
        "missing non-top-left unsafe corner is skipped without allocation or read");
    Raster row(256, 1, 24, 100);
    put(row, 255, 0, {33, 37, 41});
    (*row.tiles.at({0, 0}))[768] = 91;
    const auto row_source = row.tiles.at({0, 0});
    auto expected = *row_source;
    for (int c = 0; c < 3; ++c)
        expected[255 * 3 + (2 - c)] = std::uint8_t(Rgb{32, 36, 40}[c]);
    check(apply_filter_region(row, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{255, 0, 1, 1}).modified() &&
              *row.tiles.at({0, 0}) == expected && (*row_source)[768] == 91,
          "safe next-row/padding fourth-byte copy retains original bytes and immutable source");
}
void failures() {
    for (int depth : {1, 2, 8, 16}) {
        Raster r(2, 1, depth, 100);
        r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
        const auto before = r.tiles;
        check(run(r).rejected() && r.tiles == before,
              "lower packed/gray depths retain native rejection before allocation");
    }
    for (int depth : {24, 32, 64}) {
        for (int bad = 0; bad < 6; ++bad) {
            auto r = sample(depth, {33, 37, 41});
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
            const auto before = r.tiles;
            check(run(r).rejected() && r.tiles == before,
                  "canonical metadata and all tile backing validate before any private writes");
        }
        Raster missing(3, 3, depth, 100);
        check(apply_filter(missing, FilterKind::ColorBalance, HsvSettings{}).rejected() && missing.tiles.empty(),
              "settings variant mismatch preserves input");
        for (const auto& settings : {ColorBalanceSettings{std::numeric_limits<double>::infinity(), 0, 0, 0},
                                     ColorBalanceSettings{0, -std::numeric_limits<double>::infinity(), 0, 0},
                                     ColorBalanceSettings{0, 0, std::numeric_limits<double>::quiet_NaN(), 0}})
            check(run(missing, settings).rejected() && missing.tiles.empty(),
                  "nonfinite channel amounts reject atomically");
        std::stop_source pre;
        pre.request_stop();
        check(apply_filter(missing, FilterKind::ColorBalance, ColorBalanceSettings{}, pre.get_token()).cancelled() &&
                  missing.tiles.empty(),
              "pre-cancel preserves sparse input");
        allocation_hook::size = missing.tile_bytes();
        std::stop_source during;
        allocation_hook::cancel = &during;
        allocation_hook::fired = false;
        const auto cancelled =
            apply_filter(missing, FilterKind::ColorBalance, ColorBalanceSettings{}, during.get_token());
        allocation_hook::cancel = nullptr;
        check(allocation_hook::fired && cancelled.cancelled() && missing.tiles.empty(),
              "stop during initial tile allocation cannot publish partial backing");
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        const auto failed = run(missing);
        allocation_hook::fail = false;
        check(allocation_hook::fired && failed.rejected() && missing.tiles.empty(),
              "initial allocation failure preserves input");
        auto r = sample(depth, {33, 37, 41});
        const auto pointer = r.tiles.at({0, 0});
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        const auto clone = run(r);
        allocation_hook::fail = false;
        check(allocation_hook::fired && clone.rejected() && r.tiles.at({0, 0}) == pointer,
              "existing COW allocation failure leaves source backing intact");
        filter_detail::FilterCosts costs{0, UINT64_MAX};
        check(filter_detail::apply_color_balance(missing, ColorBalanceSettings{}, {}, {}, {}, &costs).rejected() &&
                  missing.tiles.empty(),
              "shared work exhaustion rejects before publication");
        costs = {std::uint64_t(PTRDIFF_MAX), 0};
        check(filter_detail::apply_color_balance(missing, ColorBalanceSettings{}, {}, {}, {}, &costs).rejected() &&
                  missing.tiles.empty(),
              "shared storage exhaustion rejects before publication");
        costs = {0, UINT64_MAX - 4};
        check(filter_detail::apply_color_balance(r, ColorBalanceSettings{}, {}, {}, {}, &costs).rejected() &&
                  r.tiles.at({0, 0}) == pointer,
              "numeric work has a separate charge after source scan admission");
    }
}
void publication() {
    auto d = document(sample(24, {33, 37, 41}));
    for (int depth : {32, 64})
        d.layers[0].planes.push_back(document(sample(depth, {33, 37, 41})).layers[0].planes[0]);
    d.layers[0].common.x = 7;
    d.layers[0].common.y = -2;
    for (auto& p : d.layers[0].planes) {
        p.common.x = 99;
        p.common.y = 99;
    }
    const auto result = apply_filter_region(d, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{7, -2, 1, 1});
    check(result.modified() && result.changed_pixels == 3 &&
              d.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(32, 36, 40),
          "mixed-depth Document request transforms by owner-origin bounds and publishes all eligible siblings");
    for (const auto& p : d.layers[0].planes)
        check(p.pixels_changed, "every modified consumed plane marks payload dirty");
    auto bad = document(Raster(3, 3, 24, 100));
    auto sibling = bad.layers[0].planes[0];
    sibling.common.depth = 16;
    sibling.raster.emplace(3, 3, 16, 100);
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter(bad, FilterKind::ColorBalance, ColorBalanceSettings{}).rejected() &&
              bad.active_plane()->raster->tiles.empty() && !bad.active_plane()->pixels_changed,
          "later unsupported sibling rolls back earlier materialization");
    bad = document(Raster(3, 3, 24, 100));
    sibling = bad.layers[0].planes[0];
    sibling.raster->resolution = 200;
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter_region(bad, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{0, 0, 1, 1}).rejected() &&
              bad.active_plane()->raster->tiles.empty(),
          "selected different-DPI sibling rejects the complete candidate");
    bad = document(sample(24, {33, 37, 41}));
    bad.active_plane()->common.opacity_mode = 4;
    sibling = bad.layers[0].planes[0];
    sibling.raster.emplace(3, 3, 16, 100);
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter(bad, FilterKind::ColorBalance, ColorBalanceSettings{}).modified() &&
              bad.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(32, 36, 40) &&
              bad.layers[0].planes[1].raster->tiles.empty(),
          "mode4 transforms current-plane RGB and ignores unconsumed unsupported sibling");
    bad = document(Raster(40000, 1000, 24, 100));
    bad.layers[0].planes.push_back(bad.layers[0].planes[0]);
    check(apply_filter_region(bad, FilterKind::ColorBalance, ColorBalanceSettings{}, Rect{0, 0, 1, 1}).modified() &&
              bad.layers[0].planes[0].raster->tiles.size() == 1 && bad.layers[0].planes[1].raster->tiles.size() == 1,
          "one-pixel ColorBalance edits initialize both large sparse siblings");
    for (int depth : {24, 32, 64}) {
        Document doc(document(Raster(3, 3, depth, 100)));
        doc.transact(
            "ColorBalance backing",
            [](DocumentData& candidate) {
                const auto r = apply_filter(candidate, FilterKind::ColorBalance, ColorBalanceSettings{});
                if (!r.modified())
                    throw std::runtime_error("ColorBalance backing was not published");
            },
            HistorySelection::PreserveCurrent);
        check(doc.can_undo() && doc.data.active_plane()->pixels_changed &&
                  doc.data.active_plane()->raster->tiles.size() == 1,
              "real Document transaction records typed backing changes, including Applied0");
        doc.undo();
        check(doc.data.active_plane()->raster->tiles.empty(), "Undo restores missing topology");
        doc.redo();
        check(doc.data.active_plane()->raster->tiles.size() == 1, "Redo restores complete physical backing");
        check(decode_cel(encode_cel(doc.data)).layers[0].planes[0].raster->tiles.size() == std::size_t(depth == 24),
              "canonical save independently optimizes zero-coverage backing and retains white RGB24");
    }
    auto saved = document(sample(24, {33, 37, 41}));
    apply_filter(saved, FilterKind::ColorBalance, ColorBalanceSettings{});
    check(decode_cel(encode_cel(saved)).layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(32, 36, 40),
          "mapped RGB24 output survives canonical CEL save/reopen");
}
}  // namespace
int main() {
    try {
        literals();
        storage_and_selection();
        failures();
        publication();
        std::cout << checks << " ColorBalance checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::cancel = nullptr;
        allocation_hook::fail = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
