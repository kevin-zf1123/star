#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include "../src/filters/filter_lut.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>

namespace allocation_hook {
std::stop_source* cancel{};
bool fail{}, fired{};
void visit(std::size_t size) {
    if (size == 256u * 256 * 3 && (cancel || fail)) {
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
Raster source(int width = 2, int height = 1) {
    Raster r(width, height, 24);
    r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 255);
    auto& b = *r.tiles.at({0, 0});
    b[0] = 10;
    b[1] = 20;
    b[2] = 30;
    b[3] = 0;
    b[4] = 50;
    b[5] = 60;
    return r;
}
FilterSettings constant(FilterKind kind) {
    if (kind == FilterKind::Level) {
        LevelSettings s;
        for (int c = 1; c < 4; ++c)
            s.channels[c].output_low = s.channels[c].output_high = c * 11;
        return s;
    }
    ToneCurveSettings s;
    s.interpolation = 1;
    for (int c = 1; c < 4; ++c)
        s.curves[c].points = {{0, c * 11}, {255, c * 11}};
    return s;
}
RasterSelection mask(int width, int height, std::initializer_list<std::array<int, 2>> points) {
    auto bits = std::make_shared<BinaryMask>(width, height);
    for (auto p : points)
        bits->set(p[0], p[1]);
    return *project_selection({SelectionLayerState::Mask, {0, 0, width, height}, {}, bits}, {}, width, height);
}
DocumentData document(Raster r) {
    auto data = make_document(r.width, r.height, 24, r.resolution);
    data.layers[0].planes[0].raster = std::move(r);
    data.layers[0].planes[0].pixels_changed = false;
    return data;
}
void literals() {
    for (auto kind : {FilterKind::Level, FilterKind::ToneCurve}) {
        const auto settings = constant(kind);
        auto r = source();
        const auto witness = r.tiles.at({0, 0});
        auto expected = *witness;
        expected[3] = 33;
        expected[4] = 22;
        expected[5] = 11;
        auto result = apply_filter(r, kind, settings);
        check(result.modified() && result.changed_pixels == 1 && *r.tiles.at({0, 0}) == expected,
              "RGB24 normal gate reads next physical B rather than an alpha lane");
        check((*witness)[3] == 0 && (*witness)[4] == 50 && (*witness)[5] == 60,
              "RGB24 filter clones backing before writes");
        r = source();
        expected = *r.tiles.at({0, 0});
        expected[3] = 11;
        expected[6] = 11;
        result = apply_filter(r, kind, settings, {false, true});
        check(result.modified() && result.changed_pixels == 1 && *r.tiles.at({0, 0}) == expected,
              "mode4 writes red table into next B and logical padding");
        r = source();
        expected = *r.tiles.at({0, 0});
        expected[3] = 11;
        result = apply_filter_region(r, kind, settings, {0, 0, 1, 1}, {false, true});
        check(result.modified() && result.changed_pixels == 1 && *r.tiles.at({0, 0}) == expected,
              "selection gates current pixel but mode4 can change an unselected neighbor");
        r = source();
        expected = *r.tiles.at({0, 0});
        expected[6] = 11;
        result = apply_filter_region(r, kind, settings, {1, 0, 1, 1}, {false, true});
        check(result.modified() && result.changed_pixels == 0 && *r.tiles.at({0, 0}) == expected,
              "padding-only output is Applied with zero changed logical pixels");
        const auto unchanged = r.tiles.at({0, 0});
        check(!apply_filter_region(r, kind, settings, {1, 0, 1, 1}, {false, true}).modified() &&
                  r.tiles.at({0, 0}) == unchanged,
              "unchanged padding preserves backing identity");
        r = source();
        const auto original = r.tiles.at({0, 0});
        result = apply_filter_region(r, kind, settings, {0, 0, 1, 1});
        check(!result.modified() && r.tiles.at({0, 0}) == original,
              "normal zero fourth byte skips without allocating a candidate tile");
        r = source();
        result = apply_filter_region(r, kind, settings, {0, 0, 2, 1}, {false, true}, {}, mask(2, 1, {{0, 0}}));
        check(result.modified() && (*r.tiles.at({0, 0}))[3] == 11 && (*r.tiles.at({0, 0}))[6] == 255,
              "holed coverage retains fourth-byte side effects outside selected bits");
        r = source();
        std::fill(r.tiles.at({0, 0})->begin(), r.tiles.at({0, 0})->end(), 255);
        result = apply_filter(r, kind, settings, {true, false});
        check(result.modified() && r.pixel(0, 0) == Pixel::rgba8(11, 22, 33),
              "RGB24 mode5 has no extra white-key gate");
    }
    auto r = source();
    auto result = apply_filter(r, FilterKind::Contrast, ContrastSettings{0, 20});
    check(result.modified() && r.pixel(0, 0) == Pixel::rgba8(30, 20, 10) && r.pixel(1, 0) == Pixel::rgba8(80, 70, 20),
          "Contrast uses byte-domain brightness with the native fourth-byte gate");
    r = source(256, 2);
    auto& b = *r.tiles.at({0, 0});
    b[768] = 0;
    result = apply_filter_region(r, FilterKind::Level, constant(FilterKind::Level), {255, 0, 1, 1}, {false, true});
    check(result.modified() && result.changed_pixels == 1 && (*r.tiles.at({0, 0}))[768] == 11,
          "last logical column can write the next physical row");
}
void missing_and_limits() {
    const auto settings = constant(FilterKind::Level);
    Raster r(2, 1, 24);
    check(!apply_filter(r, FilterKind::Level, settings).modified() && r.tiles.empty(),
          "normal missing tiles remain absent");
    check(apply_filter(r, FilterKind::Level, settings, {false, true}).changed_pixels == 2 && r.tiles.size() == 1 &&
              std::all_of(r.tiles.begin()->second->begin(), r.tiles.begin()->second->end(),
                          [](auto b) { return b == 255; }),
          "whole-image mode4 missing uses white RectFill rather than lookahead mapping");
    r = Raster(257, 1, 24);
    auto result = apply_filter_region(r, FilterKind::Level, settings, {0, 0, 1, 1}, {false, true});
    check(result.modified() && result.changed_pixels == 257 && r.tiles.size() == 2 && (*r.tiles.at({0, 0}))[3] == 11,
          "selected mode4 materializes every surface tile before selection checks");
    check(std::all_of(r.tiles.at({1, 0})->begin(), r.tiles.at({1, 0})->end(), [](auto b) { return b == 255; }),
          "tile wholly outside selection remains allocated white");
    r = Raster(257, 1, 24);
    result = apply_filter_region(r, FilterKind::Contrast, ContrastSettings{}, {0, 0, 1, 1}, {false, true});
    check(result.modified() && result.changed_pixels == 257 && r.tiles.size() == 2 && (*r.tiles.at({0, 0}))[3] == 255,
          "selected mode4 materializes white even when the identity red table maps zero to zero");
    r = Raster(257, 1, 24);
    result = apply_filter_region(r, FilterKind::Level, settings, {0, 0, 1, 1}, {false, true}, {}, mask(257, 1, {}));
    check(result.modified() && result.changed_pixels == 257 && r.tiles.size() == 2,
          "empty coverage with nonempty bounds still retains native selected-mode4 allocation");
    r = Raster(256, 256, 24);
    check(!apply_filter(r, FilterKind::Contrast, ContrastSettings{}, {false, true}).modified() && r.tiles.empty(),
          "TR0 zero skips whole-image missing mode4");
    check(apply_filter(r, FilterKind::Level, settings, {false, true}).modified(),
          "white RectFill missing fast path does not read final physical fourth byte");
    const auto full = r.tiles.at({0, 0});
    check(apply_filter(r, FilterKind::Level, settings, {false, true}).rejected() && r.tiles.at({0, 0}) == full,
          "subsequent present scan rejects final unowned byte without modifying input");
    r = source(256, 256);
    auto before = *r.tiles.at({0, 0});
    const auto backing = r.tiles.at({0, 0});
    check(apply_filter(r, FilterKind::Level, settings).rejected() && *r.tiles.at({0, 0}) == before &&
              r.tiles.at({0, 0}) == backing,
          "late normal unowned-byte failure rolls back all earlier pixel writes");
    check(apply_filter_region(r, FilterKind::Level, settings, {0, 0, 255, 256}).modified(),
          "selection excluding final physical sample safely executes");
    r = Raster(256, 256, 24);
    check(apply_filter_region(r, FilterKind::Level, settings, {255, 255, 1, 1}, {false, true}).rejected() &&
              r.tiles.empty(),
          "unsafe selected missing mode4 allocation remains private on rejection");
    r = source(256, 256);
    const auto untouched = r.tiles.at({0, 0});
    result =
        apply_filter_region(r, FilterKind::Level, settings, {255, 255, 1, 1}, {false, true}, {}, mask(256, 256, {}));
    check(!result.modified() && !result.rejected() && r.tiles.at({0, 0}) == untouched,
          "coverage excludes unsafe fourth-byte access before dereference");
    r = source();
    auto identity = r.tiles.at({0, 0});
    check(!apply_filter_region(r, FilterKind::Level, settings,
                               {std::numeric_limits<int>::max(), 0, std::numeric_limits<int>::max(), 1}, {false, true})
                  .modified() &&
              r.tiles.at({0, 0}) == identity,
          "clipped empty bounds preserve the original source");
    filter_detail::FilterCosts costs{0, UINT64_MAX};
    result = filter_detail::apply_rgb24(r, FilterKind::Level, settings, {}, {}, {}, {}, &costs);
    check(result.rejected() && r.tiles.at({0, 0}) == identity,
          "shared work exhaustion rejects before building or publishing");
    costs = {PTRDIFF_MAX, 0};
    check(filter_detail::apply_rgb24(r, FilterKind::Level, settings, {}, {}, {}, {}, &costs).rejected() &&
              r.tiles.at({0, 0}) == identity,
          "shared storage exhaustion rejects before copying source backing");
    costs = {600ull << 20, 9ull << 30};
    check(!filter_detail::apply_rgb24(r, FilterKind::Level, settings, {}, {}, {}, {}, &costs).rejected(),
          "prior work and storage remain additive for small edits");
}
void failures_and_document() {
    const auto settings = constant(FilterKind::Level);
    for (int depth : {1, 2, 8, 16}) {
        Raster r(2, 1, depth);
        r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0xab);
        const auto backing = r.tiles.at({0, 0});
        check(apply_filter(r, FilterKind::Level, settings).rejected() && r.tiles.at({0, 0}) == backing,
              "native false low depths do not enter an RGBA substitute algorithm");
    }
    for (int bad = 0; bad < 5; ++bad) {
        auto r = source();
        if (bad == 0)
            r.tiles[{0, 0}] = {};
        if (bad == 1)
            r.tiles[{0, 0}] = std::make_shared<Bytes>(3);
        if (bad == 2)
            r.tiles[{1, 0}] = r.tiles.at({0, 0});
        if (bad == 3)
            r.color_order = 3;
        if (bad == 4)
            r.resolution = std::numeric_limits<double>::quiet_NaN();
        const auto tiles = r.tiles;
        check(apply_filter(r, FilterKind::Level, settings).rejected() && r.tiles == tiles,
              "malformed RGB24 metadata/backing rejects before writes");
    }
    auto r = source();
    const auto backing = r.tiles.at({0, 0});
    check(apply_filter(r, FilterKind::Level, ContrastSettings{}).rejected() && r.tiles.at({0, 0}) == backing,
          "settings mismatch remains atomic");
    std::stop_source stop;
    stop.request_stop();
    check(apply_filter(r, FilterKind::Level, settings, stop.get_token()).cancelled() && r.tiles.at({0, 0}) == backing,
          "pre-cancel preserves RGB24 input");
    std::stop_source during;
    allocation_hook::cancel = &during;
    allocation_hook::fired = false;
    const auto cancelled = apply_filter(r, FilterKind::Level, settings, during.get_token());
    allocation_hook::cancel = nullptr;
    check(allocation_hook::fired && cancelled.cancelled() && r.tiles.at({0, 0}) == backing,
          "stop during candidate tile allocation never publishes partial bytes");
    allocation_hook::fail = true;
    allocation_hook::fired = false;
    const auto failed = apply_filter(r, FilterKind::Level, settings);
    allocation_hook::fail = false;
    check(allocation_hook::fired && failed.rejected() && r.tiles.at({0, 0}) == backing,
          "candidate allocation failure preserves shared source backing");
    auto data = document(source());
    data.layers[0].common.x = 7;
    data.layers[0].common.y = -2;
    data.layers[0].planes[0].common.opacity_mode = 4;
    data.layers[0].planes[0].common.flags[4] = 1;
    data.layers[0].planes[0].common.color = 0;
    auto result = apply_filter_region(data, FilterKind::Level, settings, Rect{8, -2, 1, 1});
    check(result.modified() && result.changed_pixels == 0 && data.layers[0].planes[0].pixels_changed &&
              (*data.layers[0].planes[0].raster->tiles.at({0, 0}))[6] == 11,
          "Document publishes translated padding-only edit and marks payload changed");
    auto reopened = decode_cel(encode_cel(data));
    check((*reopened.layers[0].planes[0].raster->tiles.at({0, 0}))[6] == 11,
          "canonical CEL save/reopen preserves changed physical padding");
    data = document(source());
    auto sibling = data.layers[0].planes[0];
    data.layers[0].planes.push_back(sibling);
    result = apply_filter(data, FilterKind::Level, settings);
    check(result.modified() && result.changed_pixels == 2 &&
              data.layers[0].planes[0].raster->pixel(1, 0) == Pixel::rgba8(11, 22, 33) &&
              data.layers[0].planes[1].raster->pixel(1, 0) == Pixel::rgba8(11, 22, 33),
          "existing Document policy executes every visible RGB24 sibling atomically");
    data = document(source());
    sibling = data.layers[0].planes[0];
    sibling.common.depth = 16;
    sibling.raster.emplace(2, 1, 16);
    data.layers[0].planes.push_back(sibling);
    const auto first = data.layers[0].planes[0].raster->tiles.at({0, 0});
    check(apply_filter(data, FilterKind::Level, settings).rejected() &&
              data.layers[0].planes[0].raster->tiles.at({0, 0}) == first,
          "later unsupported sibling rolls back earlier RGB24 writes");
    data = document(source());
    data.layers[0].planes[0].common.opacity_mode = 4;
    Document doc(data);
    const auto original = *doc.data.layers[0].planes[0].raster->tiles.at({0, 0});
    doc.transact(
        "RGB24 padding",
        [&](DocumentData& candidate) {
            const auto outcome = apply_filter_region(candidate, FilterKind::Level, settings, Rect{1, 0, 1, 1});
            if (outcome.rejected() || !outcome.modified())
                throw std::runtime_error("padding transaction did not apply");
        },
        HistorySelection::PreserveCurrent);
    check(doc.can_undo() && (*doc.data.layers[0].planes[0].raster->tiles.at({0, 0}))[6] == 11,
          "real Document transaction records a padding-only payload edit");
    doc.undo();
    check(*doc.data.layers[0].planes[0].raster->tiles.at({0, 0}) == original,
          "Undo restores every physical RGB24 source byte");
    doc.redo();
    check((*doc.data.layers[0].planes[0].raster->tiles.at({0, 0}))[6] == 11, "Redo replays physical padding bytes");
}
}  // namespace
int main() {
    try {
        literals();
        missing_and_limits();
        failures_and_document();
        std::cout << checks << " RGB24 filter checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::cancel = nullptr;
        allocation_hook::fail = false;
        std::cerr << e.what() << '\n';
        return 1;
    }
}
