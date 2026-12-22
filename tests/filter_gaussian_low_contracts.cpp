#include "retas/filters.hpp"
#include "retas/filter_tools.hpp"
#include "../src/filters/filter_lut.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <set>

namespace allocation_hook {
std::size_t size{};
int remaining{};
bool fail{}, fired{};
std::stop_source* cancel{};
void visit(std::size_t n) {
    if (n == size && remaining > 0 && !--remaining) {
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
GaussianBlurSettings pixels(int radius = 1) {
    GaussianBlurSettings value;
    value.use_millimeters = false;
    value.size_px = radius;
    return value;
}
FilterResult run(Raster& r, int radius = 1) {
    return apply_filter(r, FilterKind::GaussianBlur, pixels(radius));
}
std::set<TileCoord> keys(const Raster& r) {
    std::set<TileCoord> result;
    for (const auto& [key, bytes] : r.tiles)
        result.insert(key);
    return result;
}
bool uniform(const Raster& r) {
    for (const auto& [key, bytes] : r.tiles)
        if (!std::all_of(bytes->begin(), bytes->end(), [&](auto b) { return b == (r.depth == 24 ? 255 : 0); }))
            return false;
    return true;
}
RasterSelection mask(int width, int height, bool selected = false) {
    auto bits = std::make_shared<BinaryMask>(width, height);
    if (selected)
        bits->set(width - 1, height - 1);
    return *project_selection({SelectionLayerState::Mask, {0, 0, width, height}, {}, bits}, {}, width, height);
}
DocumentData document(Raster r) {
    auto d = make_document(r.width, r.height, r.depth, r.resolution);
    d.layers[0].planes[0].raster = std::move(r);
    d.layers[0].planes[0].pixels_changed = false;
    return d;
}
void footprint_literals() {
    for (int depth : {1, 2, 8, 16, 24})
        for (int radius : {0, 1, 127, 128, 20000})
            for (const auto& mode :
                 {FilterExecutionOptions{}, FilterExecutionOptions{false, true}, FilterExecutionOptions{true, false}}) {
                Raster r(769, 769, depth, 100);
                const auto result = apply_filter_region(r, FilterKind::GaussianBlur, pixels(radius),
                                                        Rect{768, 300, 1, 1}, mode, {}, mask(769, 769));
                const std::set<TileCoord> expected = depth <= 2   ? std::set<TileCoord>{{3, 0}, {3, 1}, {3, 2}}
                                                     : depth == 8 ? std::set<TileCoord>{{3, 0}, {3, 1}}
                                                                  : std::set<TileCoord>{{2, 0}, {3, 0}, {2, 1}, {3, 1}};
                check(
                    result.modified() && keys(r) == expected && uniform(r),
                    "native copy footprint depends on depth and page edges, independent of radius, mode and zero mask");
                check(result.changed_pixels == (depth == 24 ? 131584u : 0u),
                      "RGB24 counts newly opaque logical samples while low-depth zero backing is Applied0");
                const auto pointers = r.tiles;
                check(apply_filter_region(r, FilterKind::GaussianBlur, pixels(radius), Rect{768, 300, 1, 1}, mode, {},
                                          mask(769, 769, true))
                                  .status == FilterStatus::Unchanged &&
                          r.tiles == pointers,
                      "repeat keeps raw identity and backing pointers with nonzero mask");
            }
    for (int depth : {1, 2, 8, 16, 24}) {
        Raster complete(512, 512, depth, 100);
        const auto full = run(complete);
        check(full.modified() == (depth >= 16) && complete.tiles.size() == std::size_t(depth >= 16 ? 4 : 0) &&
                  uniform(complete),
              "complete missing blocks survive Copy1/2/8 but CommonCopy16/24 initializes all four");
        Raster edges(513, 513, depth, 100);
        const auto edge = run(edges);
        const std::set<TileCoord> expected =
            depth <= 8 ? std::set<TileCoord>{{2, 0}, {2, 1}, {0, 2}, {1, 2}, {2, 2}}
                       : std::set<TileCoord>{{0, 0}, {1, 0}, {2, 0}, {0, 1}, {1, 1}, {2, 1}, {0, 2}, {1, 2}, {2, 2}};
        check(edge.modified() && keys(edges) == expected && uniform(edges) &&
                  edge.changed_pixels == (depth == 24 ? 263169u : 0u),
              "whole-image low-depth final copy materializes exactly the partial page-edge blocks");
        Raster corner(769, 769, depth, 100);
        const auto chosen = apply_filter_region(corner, FilterKind::GaussianBlur, pixels(), Rect{768, 768, 1, 1});
        const std::set<TileCoord> corner_keys = depth <= 8 ? std::set<TileCoord>{{3, 2}, {2, 3}, {3, 3}}
                                                           : std::set<TileCoord>{{2, 2}, {3, 2}, {2, 3}, {3, 3}};
        check(chosen.modified() && keys(corner) == corner_keys && !corner.tiles.contains({0, 0}),
              "low-depth Gaussian adds margin only on top and left and does not preallocate top-left");
        Raster inside(769, 769, depth, 100);
        check(apply_filter_region(inside, FilterKind::GaussianBlur, pixels(), Rect{256, 256, 1, 1}).modified() ==
                      (depth >= 16) &&
                  inside.tiles.size() == std::size_t(depth >= 16 ? 4 : 0),
              "interior work rounds to tiles before one-sided 256-pixel margin");
        for (Rect bounds : {Rect{0, 0, 0, 1}, Rect{-100, -100, 1, 1},
                            Rect{std::numeric_limits<int>::max(), 0, std::numeric_limits<int>::max(), 1}}) {
            Raster empty(3, 3, depth, 100);
            check(apply_filter_region(empty, FilterKind::GaussianBlur, pixels(), bounds).status ==
                          FilterStatus::Unchanged &&
                      empty.tiles.empty(),
                  "empty clipping returns before all copy allocations");
        }
        auto bits = std::make_shared<BinaryMask>(769, 769);
        bits->set(0, 0);
        const auto narrow = project_selection({SelectionLayerState::Mask, {0, 0, 1, 1}, {}, bits}, {}, 769, 769);
        Raster excluded(769, 769, depth, 100);
        check(apply_filter_region(excluded, FilterKind::GaussianBlur, pixels(), Rect{768, 300, 1, 1}, {}, {}, narrow)
                      .modified() &&
                  excluded.tiles.contains({3, 0}) && excluded.tiles.contains({3, 1}),
              "low-depth final copy uses supplied work bounds even when mask extent excludes the entire ROI");
    }
}
void raw_identity_and_tail() {
    for (int depth : {1, 2, 8, 16, 24})
        for (int width : {769, 770, 773}) {
            Raster r(width, 769, depth, 100);
            r.tiles[{3, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
            r.tiles[{3, 2}] = std::make_shared<Bytes>(r.tile_bytes(), 0x5a);
            r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0x3c);
            const auto original = r.tiles;
            const auto result = apply_filter_region(r, FilterKind::GaussianBlur, pixels(), Rect{768, 300, 1, 1});
            check(!result.rejected(), "partial bit widths, including less than one BYTE, are admitted");
            for (const auto& [key, bytes] : original)
                check(r.tiles.at(key) == bytes && std::all_of(bytes->begin(), bytes->end(),
                                                              [&](auto b) {
                                                                  return b == (key == TileCoord{3, 0}   ? 0xa5
                                                                               : key == TileCoord{3, 2} ? 0x5a
                                                                                                        : 0x3c);
                                                              }),
                      "existing full backing including padding and one-past tail retains exact pointer and bytes");
            check(r.tiles.contains({3, 1}), "existing source edge does not suppress missing output edge allocation");
        }
    for (int depth : {1, 2, 8}) {
        Raster no_tail(768, 769, depth, 100);
        check(apply_filter_region(no_tail, FilterKind::GaussianBlur, pixels(), Rect{767, 300, 1, 1}).status ==
                      FilterStatus::Unchanged &&
                  no_tail.tiles.empty(),
              "full-width right block uses fast Copy without NextY tail");
        Raster one(769, 769, depth, 100);
        apply_filter_region(one, FilterKind::GaussianBlur, pixels(), Rect{768, 300, 1, 1});
        check(one.tiles.contains({3, 2}) == (depth <= 2), "normal NextY adds one-past row only to bit-packed copy");
    }
    Raster final(256, 256, 24, 100);
    check(run(final).modified() && uniform(final),
          "RGB24 Gaussian admits complete physical final sample without fourth-byte access");
    final.tiles.at({0, 0})->back() = 37;
    const auto source = final.tiles.at({0, 0});
    check(run(final).status == FilterStatus::Unchanged && final.tiles.at({0, 0}) == source && source->back() == 37,
          "RGB24 raw last byte is identity");
}
void failures_and_units() {
    for (int depth : {1, 2, 8, 16, 24}) {
        for (int bad = 0; bad < 6; ++bad) {
            Raster r(3, 3, depth, 100);
            r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
            if (bad == 0)
                r.tiles[{0, 0}] = {};
            if (bad == 1)
                r.tiles[{0, 0}] = std::make_shared<Bytes>(3);
            if (bad == 2)
                r.tiles[{1, 0}] = r.tiles.at({0, 0});
            if (bad == 3)
                r.color_order = 7;
            if (bad == 4)
                r.resolution = std::numeric_limits<double>::quiet_NaN();
            if (bad == 5)
                r.width = 0;
            const auto before = r.tiles;
            check(run(r).rejected() && r.tiles == before,
                  "complete canonical validation precedes any low-depth Gaussian writes");
        }
        Raster r(769, 769, depth, 100);
        check(apply_filter(r, FilterKind::GaussianBlur, HsvSettings{}).rejected() && r.tiles.empty(),
              "mismatched settings reject without allocation");
        for (int bad = 0; bad < 5; ++bad) {
            auto settings = pixels();
            if (bad == 0)
                settings.size_px = -1;
            if (bad == 1)
                settings.size_px = 20001;
            if (bad == 2)
                settings.size_mm = -.1;
            if (bad == 3)
                settings.size_mm = 1001;
            if (bad == 4)
                settings.size_mm = std::numeric_limits<double>::infinity();
            check(apply_filter(r, FilterKind::GaussianBlur, settings).rejected() && r.tiles.empty(),
                  "modern menu settings domain validates inactive values too");
        }
        std::stop_source pre;
        pre.request_stop();
        check(apply_filter(r, FilterKind::GaussianBlur, pixels(), pre.get_token()).cancelled() && r.tiles.empty(),
              "pre-cancel preserves sparse input");
        allocation_hook::size = r.tile_bytes();
        allocation_hook::remaining = 2;
        allocation_hook::fired = false;
        std::stop_source actual;
        allocation_hook::cancel = &actual;
        const auto cancelled = apply_filter(r, FilterKind::GaussianBlur, pixels(), actual.get_token());
        allocation_hook::cancel = nullptr;
        check(allocation_hook::fired && cancelled.cancelled() && r.tiles.empty(),
              "stop during a later clear rolls back all prior staged blocks");
        allocation_hook::remaining = 2;
        allocation_hook::fired = false;
        allocation_hook::fail = true;
        const auto failed = run(r);
        allocation_hook::fail = false;
        check(allocation_hook::fired && failed.rejected() && r.tiles.empty(),
              "later allocation failure rolls back earlier new backing");
        filter_detail::FilterCosts costs{std::uint64_t(PTRDIFF_MAX), 0};
        check(filter_detail::apply_low_gaussian(r, pixels(), {}, {}, &costs).rejected() && r.tiles.empty(),
              "accounted source storage limit rejects atomically");
        costs = {0, UINT64_MAX};
        check(filter_detail::apply_low_gaussian(r, pixels(), {}, {}, &costs).rejected() && r.tiles.empty(),
              "accounted work limit rejects atomically");
        auto mm = pixels();
        mm.use_millimeters = true;
        mm.size_mm = 0;
        auto copy = r;
        check(apply_filter(copy, FilterKind::GaussianBlur, mm).modified() && uniform(copy),
              "zero millimeter radius retains the same final Copy allocation profile");
        r.resolution = 1e300;
        mm.size_mm = 1000;
        check(apply_filter(r, FilterKind::GaussianBlur, mm).rejected() && r.tiles.empty(),
              "undefined signed support conversion domain rejects before staging");
    }
    Raster large(7168, 25600, 24, 100);
    auto shared = std::make_shared<Bytes>(large.tile_bytes(), 0xa5);
    for (int y = 0; y < 100; ++y)
        for (int x = 0; x < 28; ++x)
            large.tiles[{x, y}] = shared;
    const auto before = large.tiles;
    filter_detail::FilterCosts retained{};
    const auto result = filter_detail::apply_low_gaussian(large, pixels(), {}, {}, &retained);
    check(result.status == FilterStatus::Unchanged && large.tiles == before && shared->front() == 0xa5 &&
              retained.storage >= large.tiles.size() * large.tile_bytes(),
          "Gaussian accounts the logical backing of all aliases without replacing their storage");
}
void document_and_tool() {
    for (int depth : {1, 2, 8, 16, 24}) {
        auto d = document(Raster(769, 769, depth, 100));
        d.layers[0].common.x = 7;
        d.layers[0].common.y = -2;
        d.layers[0].planes[0].common.x = 99;
        d.layers[0].planes[0].common.y = 99;
        auto sibling = d.layers[0].planes[0];
        sibling.raster->tiles[{0, 0}] = std::make_shared<Bytes>(3);
        d.layers[0].planes.push_back(sibling);
        const auto result = apply_gaussian_filter(d, pixels(), Rect{775, 298, 1, 1}, {}, mask(769, 769));
        check(result.modified() && d.active_plane()->pixels_changed &&
                  d.active_plane()->raster->tiles.contains({3, 0}) && !d.layers[0].planes[1].pixels_changed &&
                  d.layers[0].planes[1].raster->tiles.at({0, 0})->size() == 3,
              "Document maps owner origin and publishes only active low-depth plane, ignoring unconsumed bad sibling");
        auto hidden = document(Raster(3, 3, depth, 100));
        hidden.layers[0].common.flags[1] = 0;
        check(!apply_filter(hidden, FilterKind::GaussianBlur, pixels()).modified() &&
                  hidden.active_plane()->raster->tiles.empty(),
              "hidden Gaussian owner keeps input untouched");
        hidden.layers[0].common.flags[1] = 1;
        hidden.active_plane()->common.flags[1] = 0;
        check(!apply_filter(hidden, FilterKind::GaussianBlur, pixels()).modified(),
              "hidden active Gaussian plane is not consumed");
        auto mismatch = document(Raster(3, 3, depth, 100));
        mismatch.active_plane()->common.resolution = 200;
        check(apply_gaussian_filter(mismatch, pixels(), Rect{0, 0, 1, 1}).rejected() &&
                  mismatch.active_plane()->raster->tiles.empty(),
              "low-depth Document region keeps selected mixed-DPI rejection");
        auto tool = document(Raster(3, 3, depth, 100));
        FilterToolSettings tool_settings;
        tool_settings.size_px = 1;
        const auto blurred = apply_filter_tool(tool, FilterToolKind::Blur, tool_settings, false);
        check((depth <= 2 ? !blurred.handled : blurred.handled && blurred.performed) &&
                  tool.active_plane()->raster->tiles.empty() && !tool.active_plane()->pixels_changed,
              "ordinary Gaussian does not change BLUR tool admission or successful no-op storage");
        Document doc(document(Raster(3, 3, depth, 100)));
        doc.transact(
            "Gaussian low storage",
            [](DocumentData& candidate) {
                if (!apply_filter(candidate, FilterKind::GaussianBlur, pixels()).modified())
                    throw std::runtime_error("Gaussian clear was not published");
            },
            HistorySelection::PreserveCurrent);
        check(doc.can_undo() && doc.data.active_plane()->pixels_changed &&
                  doc.data.active_plane()->raster->tiles.size() == 1,
              "actual Document transaction records storage-only Gaussian changes");
        doc.undo();
        check(doc.data.active_plane()->raster->tiles.empty(), "Undo restores missing Gaussian backing");
        doc.redo();
        check(doc.data.active_plane()->raster->tiles.size() == 1, "Redo restores typed Gaussian backing");
        const auto reopened = decode_cel(encode_cel(doc.data));
        check(reopened.layers[0].planes[0].raster->tiles.size() == std::size_t(depth == 24),
              "canonical CEL Optimize is independent of committed low-depth backing");
    }
}
}  // namespace
int main() {
    try {
        footprint_literals();
        raw_identity_and_tail();
        failures_and_units();
        document_and_tool();
        std::cout << checks << " Gaussian low-depth checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::cancel = nullptr;
        allocation_hook::fail = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
