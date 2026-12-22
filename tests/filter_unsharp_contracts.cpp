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
constexpr std::array<FilterExecutionOptions, 3> modes{{{}, {false, true}, {true, false}}};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
bool uniform(const Raster& r, unsigned value) {
    const auto& b = *r.tiles.at({0, 0});
    return std::all_of(b.begin(), b.end(), [&](auto v) { return v == value; });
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
FilterResult run(Raster& r, UnsharpMaskSettings settings = {1, 0, 50}, FilterExecutionOptions options = {}) {
    return apply_filter(r, FilterKind::UnsharpMask, settings, options);
}
Raster flat(int depth, int width, int height, Pixel value) {
    Raster r(width, height, depth, 100);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            r.set_pixel(x, y, value);
    return r;
}
void low_depths() {
    for (int depth : {1, 2, 8, 16, 24})
        for (const auto& mode : modes)
            for (const auto& settings : {UnsharpMaskSettings{1, 0, 1}, UnsharpMaskSettings{100, 255, 500}}) {
                Raster r(257, 257, depth, 100);
                r.tiles[{1, 1}] = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
                const auto pointer = r.tiles.at({1, 1});
                const auto bytes = *pointer;
                const auto result = apply_filter_region(r, FilterKind::UnsharpMask, settings, Rect{256, 256, 1, 1},
                                                        mode, {}, mask(257, 257, {}));
                check(result.modified() && result.changed_pixels == (depth == 24 ? 65536u : 0u) &&
                          r.tiles.size() == 2 && uniform(r, depth == 24 ? 255 : 0),
                      "low-depth successful identity creates only typed top-left clear backing despite zero mask");
                check(r.tiles.at({1, 1}) == pointer && *pointer == bytes && !r.tiles.contains({1, 0}) &&
                          !r.tiles.contains({0, 1}),
                      "low-depth unsharp retains every existing byte, pointer and other missing tile");
                const auto tiles = r.tiles;
                check(run(r, settings, mode).status == FilterStatus::Unchanged && r.tiles == tiles,
                      "existing top-left low-depth output stays identity for all settings and modes");
            }
    Raster full(256, 256, 24, 100);
    check(run(full).modified() && uniform(full, 255), "RGB24 full CopyAll has no fourth-byte physical-tail refusal");
    const auto pointer = full.tiles.at({0, 0});
    (*pointer)[pointer->size() - 1] = 37;
    check(apply_filter_region(full, FilterKind::UnsharpMask, UnsharpMaskSettings{}, Rect{255, 255, 1, 1}).status ==
                  FilterStatus::Unchanged &&
              full.tiles.at({0, 0}) == pointer && pointer->back() == 37,
          "RGB24 final physical sample is safe and retains stored color");
}
void numeric_literals() {
    for (const auto& mode : modes) {
        auto word = flat(64, 2, 1, Pixel{510, 1000, 60000, 12345});
        auto lower = word;
        check(run(word, {1, 255, 100}, mode).modified() && word.pixel(0, 0) == Pixel{383, 1500, 65535, 12345},
              "WORD threshold equality uses raw255 and center seed divided by N2");
        check(run(lower, {1, 254, 100}, mode).modified() && lower.pixel(1, 0) == Pixel{765, 1500, 65535, 12345},
              "WORD threshold254 selects strength branch without scaling by257");
        word = flat(64, 3, 3, Pixel{1000, 2000, 3000, 0});
        const auto source = word.tiles.at({0, 0});
        check(run(word, {1, 0, 50}, mode).modified() && word.pixel(1, 1) == Pixel{1444, 2889, 4333, 0} &&
                  word.pixel(0, 0) == Pixel{1375, 2750, 4125, 0},
              "WORD constant color changes under zero-return native GetColor slot, independent of alpha and modes");
        check((*source)[0] == 0xb8 && (*source)[1] == 0x0b, "WORD successful mapping never writes shared source bytes");
        auto only = flat(64, 1, 1, Pixel{1, 32768, 65535, 65535});
        const auto identity = only.tiles.at({0, 0});
        check(run(only, {100, 0, 500}, mode).status == FilterStatus::Unchanged && only.tiles.at({0, 0}) == identity,
              "WORD N1 identity retains backing even with maximum radius and strength");
        auto byte = flat(32, 3, 1, Pixel::rgba8(104, 104, 104, 93));
        byte.set_pixel(1, 0, Pixel::rgba8(99, 99, 99, 0));
        auto sharp = byte;
        check(run(byte, {1, 3, 50}, mode).modified() && byte.pixel(1, 0) == Pixel::rgba8(100, 100, 100, 0),
              "BYTE negative odd difference divides halfway toward zero at threshold equality");
        check(run(sharp, {1, 2, 50}, mode).modified() && sharp.pixel(1, 0) == Pixel::rgba8(98, 98, 98, 0),
              "BYTE below threshold selects signed strength division toward zero");
    }
    auto large = flat(64, 201, 201, Pixel{1000, 65534, 65535, 321});
    check(apply_filter_region(large, FilterKind::UnsharpMask, UnsharpMaskSettings{100, 0, 500}, Rect{100, 100, 1, 1})
                  .modified() &&
              large.pixel(100, 100) == Pixel{6000, 65535, 65535, 321},
          "WORD maximum legal N40401 uses only center seed with bounded signed arithmetic");
}
void topology_and_selection() {
    for (int depth : {32, 64}) {
        Raster r(513, 257, depth, 100);
        const auto result = run(r);
        check(result.modified() && !result.changed_pixels && r.tiles.size() == 6,
              "whole sparse RGBA materializes all selected output blocks even when RGB is unchanged");
        check(r.pixel(512, 256) == Pixel{65535, 65535, 65535, 0},
              "missing RGBA neighborhood samples are typed white with zero alpha");
        Raster sparse(513, 257, depth, 100);
        const auto zero = apply_filter_region(sparse, FilterKind::UnsharpMask, UnsharpMaskSettings{},
                                              Rect{0, 0, 513, 257}, {}, {}, mask(513, 257, {}));
        check(zero.modified() && !zero.changed_pixels && sparse.tiles.size() == 1 && sparse.tiles.contains({0, 0}),
              "zero mask skips all neighborhood and setter work while retaining top-left storage");
        Raster selected(513, 257, depth, 100);
        const auto chosen =
            apply_filter_region(selected, FilterKind::UnsharpMask, UnsharpMaskSettings{}, Rect{256, 256, 1, 1});
        check(chosen.modified() && selected.tiles.size() == 2 && selected.tiles.contains({0, 0}) &&
                  selected.tiles.contains({1, 1}) && !selected.tiles.contains({1, 0}),
              "selected output block survives copyback but missing halo-only blocks stay absent");
    }
    Raster halo(258, 1, 32, 100);
    halo.tiles[{0, 0}] = std::make_shared<Bytes>(halo.tile_bytes(), 0);
    halo.set_pixel(255, 0, Pixel::rgba8(100, 100, 100, 73));
    const auto original = halo.tiles.at({0, 0});
    check(apply_filter_region(halo, FilterKind::UnsharpMask, UnsharpMaskSettings{1, 18, 50}, Rect{255, 0, 1, 1})
                  .modified() &&
              halo.pixel(255, 0) == Pixel::rgba8(109, 109, 109, 73) && !halo.tiles.contains({1, 0}),
          "BYTE missing white halo contributes RGB before its source-only allocation is discarded");
    check((*original)[255 * 4] == 100, "selected BYTE write preserves original shared source");
    Raster missing(258, 1, 32, 100);
    missing.tiles[{0, 0}] = std::make_shared<Bytes>(missing.tile_bytes(), 0);
    missing.set_pixel(255, 0, Pixel::rgba8(100, 100, 100));
    const auto present = missing.tiles.at({0, 0});
    const auto result =
        apply_filter_region(missing, FilterKind::UnsharpMask, UnsharpMaskSettings{1, 255, 50}, Rect{256, 0, 1, 1});
    check(result.modified() && result.changed_pixels == 1 && missing.pixel(256, 0) == Pixel::rgba8(229, 229, 229, 0) &&
              missing.tiles.at({0, 0}) == present,
          "selected missing output materializes and transforms white RGB while unselected backing remains shared");
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (Rect bounds : {Rect{300, 300, 1, 1}, Rect{0, 0, 0, 0},
                            Rect{std::numeric_limits<int>::max(), 0, std::numeric_limits<int>::max(), 1}}) {
            Raster r(3, 3, depth, 100);
            check(apply_filter_region(r, FilterKind::UnsharpMask, UnsharpMaskSettings{}, bounds).status ==
                          FilterStatus::Unchanged &&
                      r.tiles.empty(),
                  "modern empty-clipped-bounds policy preserves input before native pre-lock materialization");
        }
}
void failures() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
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
            const auto tiles = r.tiles;
            check(run(r).rejected() && r.tiles == tiles,
                  "Unsharp validates canonical metadata and complete source backing before staging");
        }
        Raster r(3, 3, depth, 100);
        check(apply_filter(r, FilterKind::UnsharpMask, HsvSettings{}).rejected() && r.tiles.empty(),
              "Unsharp rejects mismatched settings before materialization");
        for (const auto& settings :
             {UnsharpMaskSettings{0, 0, 50}, UnsharpMaskSettings{101, 0, 50}, UnsharpMaskSettings{1, -1, 50},
              UnsharpMaskSettings{1, 256, 50}, UnsharpMaskSettings{1, 0, 0}, UnsharpMaskSettings{1, 0, 501}})
            check(run(r, settings).rejected() && r.tiles.empty(),
                  "Unsharp rejects invalid radius, raw contain or strength without writes");
        std::stop_source pre;
        pre.request_stop();
        check(apply_filter(r, FilterKind::UnsharpMask, UnsharpMaskSettings{}, pre.get_token()).cancelled() &&
                  r.tiles.empty(),
              "pre-cancel leaves backing absent");
        allocation_hook::size = r.tile_bytes();
        std::stop_source during;
        allocation_hook::cancel = &during;
        allocation_hook::fired = false;
        const auto stopped = apply_filter(r, FilterKind::UnsharpMask, UnsharpMaskSettings{}, during.get_token());
        allocation_hook::cancel = nullptr;
        check(allocation_hook::fired && stopped.cancelled() && r.tiles.empty(),
              "stop during first clear allocation never publishes partial storage");
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        const auto failed = run(r);
        allocation_hook::fail = false;
        check(allocation_hook::fired && failed.rejected() && r.tiles.empty(),
              "clear allocation failure preserves complete input");
        filter_detail::FilterCosts costs{0, UINT64_MAX};
        check(filter_detail::apply_unsharp(r, UnsharpMaskSettings{}, {}, {}, {}, &costs).rejected() && r.tiles.empty(),
              "shared work exhaustion rejects before publication");
        costs = {std::uint64_t(PTRDIFF_MAX), 0};
        check(filter_detail::apply_unsharp(r, UnsharpMaskSettings{}, {}, {}, {}, &costs).rejected() && r.tiles.empty(),
              "shared storage exhaustion rejects before publication");
    }
    for (int depth : {32, 64}) {
        auto r = flat(depth, 3, 3, depth == 64 ? Pixel{1000, 2000, 3000, 0} : Pixel::rgba8(100, 100, 100));
        r.set_pixel(1, 1, depth == 64 ? Pixel{2000, 2000, 2000, 0} : Pixel::rgba8(150, 150, 150));
        const auto pointer = r.tiles.at({0, 0});
        const auto bytes = *pointer;
        allocation_hook::size = r.tile_bytes();
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        const auto failed = run(r);
        allocation_hook::fail = false;
        check(allocation_hook::fired && failed.rejected() && r.tiles.at({0, 0}) == pointer && *pointer == bytes,
              "existing output COW allocation failure preserves every source byte");
    }
}
void publication() {
    auto d = document(Raster(3, 3, 24, 100));
    for (int depth : {1, 2, 8, 16, 32, 64})
        d.layers[0].planes.push_back(document(Raster(3, 3, depth, 100)).layers[0].planes[0]);
    d.layers[0].common.x = 7;
    d.layers[0].common.y = -2;
    for (auto& p : d.layers[0].planes) {
        p.common.x = 99;
        p.common.y = 99;
    }
    auto result = apply_filter_region(d, FilterKind::UnsharpMask, UnsharpMaskSettings{1, 0, 50}, Rect{8, -1, 1, 1});
    check(result.modified() && result.changed_pixels == 9,
          "one Document request handles all canonical depths and translated owner bounds");
    for (const auto& p : d.layers[0].planes)
        check(p.pixels_changed && p.raster->tiles.size() == 1,
              "all consumed typed storage changes mark payload dirty, including Applied0");
    auto bad = document(Raster(3, 3, 24, 100));
    auto sibling = bad.layers[0].planes[0];
    sibling.raster->tiles[{0, 0}] = std::make_shared<Bytes>(3);
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter(bad, FilterKind::UnsharpMask, UnsharpMaskSettings{}).rejected() &&
              bad.layers[0].planes[0].raster->tiles.empty(),
          "later malformed sibling rolls back earlier typed materialization");
    bad = document(Raster(3, 3, 24, 100));
    sibling = bad.layers[0].planes[0];
    sibling.raster->resolution = 200;
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter_region(bad, FilterKind::UnsharpMask, UnsharpMaskSettings{}, Rect{0, 0, 1, 1}).rejected() &&
              bad.layers[0].planes[0].raster->tiles.empty(),
          "selected mixed-DPI sibling rejects the complete candidate");
    bad = document(Raster(3, 3, 24, 100));
    bad.layers[0].planes[0].common.opacity_mode = 4;
    sibling = bad.layers[0].planes[0];
    sibling.raster->tiles[{0, 0}] = std::make_shared<Bytes>(3);
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter(bad, FilterKind::UnsharpMask, UnsharpMaskSettings{}).modified() &&
              bad.layers[0].planes[0].raster->tiles.size() == 1,
          "mode4 retains current-plane policy and ignores malformed unconsumed sibling");
    auto many = Raster(7168, 12800, 24, 100);
    auto shared = std::make_shared<Bytes>(many.tile_bytes(), 42);
    for (int y = 0; y < 50; ++y)
        for (int x = 0; x < 28; ++x)
            many.tiles[{x, y}] = shared;
    bad = document(Raster(3, 3, 24, 100));
    sibling = document(many).layers[0].planes[0];
    bad.layers[0].planes.push_back(sibling);
    bad.layers[0].planes.push_back(sibling);
    check(apply_filter(bad, FilterKind::UnsharpMask, UnsharpMaskSettings{}).modified() &&
              bad.layers[0].planes[0].raster->tiles.size() == 1 &&
              bad.layers[0].planes[1].raster->tiles == many.tiles &&
              bad.layers[0].planes[2].raster->tiles == many.tiles && (*shared)[0] == 42,
          "unsharp initializes missing storage and retains both sets of aliased RGB24 tiles");
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Document doc(document(Raster(3, 3, depth, 100)));
        doc.transact(
            "Unsharp storage",
            [](DocumentData& candidate) {
                if (!apply_filter(candidate, FilterKind::UnsharpMask, UnsharpMaskSettings{1, 0, 50}).modified())
                    throw std::runtime_error("Unsharp storage did not apply");
            },
            HistorySelection::PreserveCurrent);
        check(doc.can_undo() && doc.data.layers[0].planes[0].pixels_changed &&
                  doc.data.layers[0].planes[0].raster->tiles.size() == 1,
              "real Document transaction records typed materialization even when logical count is zero");
        doc.undo();
        check(doc.data.layers[0].planes[0].raster->tiles.empty(), "Undo restores missing topology");
        doc.redo();
        check(doc.data.layers[0].planes[0].raster->tiles.size() == 1, "Redo restores physical backing");
        const auto saved = decode_cel(encode_cel(doc.data));
        check(saved.layers[0].planes[0].raster->tiles.size() == std::size_t(depth == 24),
              "canonical CEL Optimize independently removes zero-coverage storage and retains white RGB24");
    }
}
}  // namespace
int main() {
    try {
        low_depths();
        numeric_literals();
        topology_and_selection();
        failures();
        publication();
        std::cout << checks << " Unsharp checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::cancel = nullptr;
        allocation_hook::fail = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
