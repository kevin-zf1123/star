#include "retas/capacity.hpp"
#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include "../src/filters/filter_lut.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <set>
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
using selection_detail::raw_pixel;
using selection_detail::store_raw_pixel;
namespace {
int checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
DustSettings settings(DustMode mode = DustMode::Opaque, int size = 1) {
    DustSettings s;
    s.use_millimeters = false;
    s.mode = mode;
    s.size_px = size;
    return s;
}
FilterResult run(Raster& r, DustMode mode = DustMode::Opaque, int size = 1, FilterExecutionOptions options = {}) {
    return apply_filter(r, FilterKind::Dust, settings(mode, size), options);
}
Raster raster(int depth, std::uint64_t raw, int w = 5, int h = 5) {
    Raster r(w, h, depth, 100);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            store_raw_pixel(r, x, y, raw);
    return r;
}
DocumentData document(Raster r) {
    auto d = make_document(r.width, r.height, r.depth, r.resolution);
    d.layers[0].planes[0].raster = std::move(r);
    d.layers[0].planes[0].pixels_changed = false;
    return d;
}
std::set<std::pair<int, int>> tiles(const Raster& r) {
    std::set<std::pair<int, int>> keys;
    for (const auto& [k, b] : r.tiles)
        keys.emplace(k.x, k.y);
    return keys;
}
RasterSelection mask(int w, int h, std::initializer_list<std::array<int, 2>> points) {
    auto bits = std::make_shared<BinaryMask>(w, h);
    for (auto p : points)
        bits->set(p[0], p[1]);
    return *project_selection({SelectionLayerState::Mask, {0, 0, w, h}, {}, bits}, {}, w, h);
}
void typed() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        const auto clear = selection_detail::clear_word(depth);
        const auto ink = depth == 1    ? 1ull
                         : depth == 2  ? 3ull
                         : depth == 8  ? 200ull
                         : depth == 16 ? 0x7f01ull
                         : depth == 24 ? 0ull
                         : depth == 32 ? 0xff000000ull
                                       : 0xffff000001000000ull;
        auto r = raster(depth, clear);
        store_raw_pixel(r, 2, 2, ink);
        const auto ptr = r.tiles.at({0, 0});
        const auto bytes = *ptr;
        const auto removed = run(r, DustMode::Opaque, 1, {depth == 24, false});
        check(removed.modified() && removed.changed_pixels == 1 && raw_pixel(r, 2, 2) == clear,
              "all canonical depths erase an isolated opaque component with typed default");
        check(*ptr == bytes && r.tiles.size() == 1, "Dust retains source COW and existing clear backing");
        auto hole = raster(depth, ink);
        store_raw_pixel(hole, 2, 2, clear);
        auto filled = run(hole, DustMode::Transparent, 1, {depth == 24, false});
        check(!filled.rejected() && filled.changed_pixels == 1 && raw_pixel(hole, 2, 2) == ink,
              "all canonical depths replace a transparent hole from native typed neighbors");
    }
    auto raw1 = raster(2, 0);
    store_raw_pixel(raw1, 2, 2, 1);
    check(run(raw1).changed_pixels == 1 && raw_pixel(raw1, 2, 2) == 0,
          "ordinary raw2 code1 is opaque even though Get32 has zero alpha");
    raw1 = raster(2, 0);
    store_raw_pixel(raw1, 2, 2, 1);
    const auto before = raw1.tiles;
    check(run(raw1, DustMode::Opaque, 1, {true, false}).status == FilterStatus::Applied && raw1.tiles == before,
          "mode5 treats raw2 code1 as transparent");
    auto latent = raster(16, 0xff00);
    store_raw_pixel(latent, 2, 2, 0x7f01);
    check(run(latent).changed_pixels == 1 && raw_pixel(latent, 2, 2) == 0,
          "raw16 opaque fallback clears latent gray rather than writing transparent white");
    latent = raster(16, 0xff01);
    store_raw_pixel(latent, 2, 2, 0);
    check(run(latent, DustMode::Transparent, 1, {true, false}).changed_pixels == 1 && raw_pixel(latent, 2, 2) == 0xff01,
          "raw16 gray white with nonzero alpha stays opaque in mode5");
    auto white = raster(32, 0xffffffff);
    store_raw_pixel(white, 2, 2, 0xffffff);
    const auto white_before = white.tiles;
    const auto white_result = run(white, DustMode::Transparent, 1, {true, false});
    check(white_result.status == FilterStatus::Applied && white_result.changed_pixels == 0 &&
              white.tiles == white_before,
          "mode5 white background connects its transparent hole to work boundary without changing stored bytes");
    auto islands = raster(32, 0xff000000);
    store_raw_pixel(islands, 2, 2, 0xffffffff);
    store_raw_pixel(islands, 1, 2, 0x00ffffff);
    store_raw_pixel(islands, 3, 2, 0x00ffffff);
    store_raw_pixel(islands, 2, 1, 0x00ffffff);
    store_raw_pixel(islands, 2, 3, 0x00ffffff);
    check(run(islands, DustMode::Transparent, 3, {true, false}).modified() && raw_pixel(islands, 2, 2) == 0xff000000,
          "cached mode5 Transparent selects ordinary opaque surrounding colors");
}
void worker_success() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        for (auto mode : {DustMode::Opaque, DustMode::Transparent, DustMode::ExactColor}) {
            Raster empty(9, 9, depth, 100);
            const auto result = run(empty, mode, 0);
            check(
                result.status == FilterStatus::Applied && result.changed_pixels == 0 && empty.tiles.empty(),
                "a normally completed nonempty worker succeeds at every depth and mode without source pieces or writes");
        }
        auto d = document(Raster(9, 9, depth, 100));
        const auto result = apply_filter(d, FilterKind::Dust, settings());
        check(result.modified() && result.changed_pixels == 0 && d.active_plane()->pixels_changed &&
                  d.active_plane()->raster->tiles.empty(),
              "Document data publishes successful empty-source execution and its payload dirty flag");
        Document owner(document(Raster(9, 9, depth, 100)));
        owner.transact(
            "Dust worker",
            [](DocumentData& data) {
                if (!apply_filter(data, FilterKind::Dust, settings()).modified())
                    throw std::runtime_error("Native Dust worker did not succeed");
            },
            HistorySelection::PreserveCurrent);
        check(owner.can_undo() && owner.modified() && owner.data.active_plane()->raster->tiles.empty(),
              "ordinary consumer can record successful worker execution even without pixel or backing differences");
        owner.undo();
        check(!owner.can_undo() && owner.can_redo() && owner.data.active_plane()->raster->tiles.empty(),
              "successful no-write consumer history remains replayable");
    }
    auto r = raster(8, 0);
    store_raw_pixel(r, 2, 2, 200);
    const auto before = r.tiles;
    const auto zero = run(r, DustMode::Opaque, 0);
    check(zero.modified() && zero.changed_pixels == 0 && r.tiles == before && raw_pixel(r, 2, 2) == 200,
          "size0 can complete successfully while rejecting the positive component and preserving backing identity");
}
void votes() {
    for (int depth : {24, 32, 64}) {
        const auto white = depth == 24 ? 0xffffffull : depth == 32 ? 0x00ffffffull : 0x0000ffffffffffffull;
        const auto red = depth == 64 ? 0xffffffff00000000ull : 0xffff0000ull,
                   blue = depth == 64 ? 0xffff00000000ffffull : 0xff0000ffull;
        auto r = raster(depth, depth == 64 ? 0xffffffffffffffffull : 0xffffffffull);
        store_raw_pixel(r, 2, 2, white);
        store_raw_pixel(r, 1, 2, red);
        store_raw_pixel(r, 2, 1, red);
        store_raw_pixel(r, 3, 2, blue);
        store_raw_pixel(r, 2, 3, blue);
        // G=0 makes both WORD candidates ineligible under the native byte3 gate.
        const auto result = run(r, DustMode::Transparent, 1, {depth == 24, false});
        check(result.changed_pixels == (depth == 64 ? 0u : 1u) &&
                  raw_pixel(r, 2, 2) == (depth == 64 ? white : (depth == 24 ? red & 0xffffff : red)),
              "equal votes use R-low unsigned key order; WORD gate tests high G byte");
    }
    auto r = raster(64, 0xffff444400ff3333ull);
    store_raw_pixel(r, 2, 2, 0xffff0000ffff0000ull);
    for (auto p : {std::array{1, 2}, std::array{3, 2}, std::array{2, 1}, std::array{2, 3}})
        store_raw_pixel(r, p[0], p[1], 0x0000222201001111ull);
    check(apply_filter_region(r, FilterKind::Dust, settings(DustMode::ExactColor), Rect{0, 0, 5, 5}, {}, {},
                              mask(5, 5, {{2, 2}}))
                      .changed_pixels == 1 &&
              raw_pixel(r, 2, 2) == 0x0000222201001111ull,
          "transparent WORD neighbor with nonzero high G can win with complete latent payload");
    // ExactColor's32-bit mode5 equality merges alpha0 and white before size tests.
    auto merged = raster(32, 0x00112233);
    store_raw_pixel(merged, 2, 2, 0x01ffffff);
    const auto ptr = merged.tiles.at({0, 0});
    check(run(merged, DustMode::ExactColor, 1, {true, false}).status == FilterStatus::Applied &&
              merged.tiles.at({0, 0}) == ptr,
          "Exact32 mode5 merges arbitrary-alpha white with latent transparent RGB");
}
void sparse() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster absent(513, 513, depth, 100);
        check(run(absent, DustMode::ExactColor, 0).status == FilterStatus::Applied && absent.tiles.empty(),
              "all-missing source has no eligible piece and remains sparse");
        Raster r(513, 513, depth, 100);
        r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0);
        if (depth == 24 || depth == 2 || depth == 16)
            std::fill(r.tiles.at({0, 0})->begin(), r.tiles.at({0, 0})->end(), 0xa5);
        const auto ptr = r.tiles.at({0, 0});
        const auto bytes = *ptr;
        const auto result = run(r, DustMode::ExactColor, 0);
        check(result.modified() && result.changed_pixels == (depth == 24 ? 197633u : 0u) && r.tiles.size() == 9,
              "ExactColor drains page flood and materializes all touched blocks even at size0");
        check(r.tiles.at({0, 0}) == ptr && *ptr == bytes,
              "storage-only scan leaves original physical bytes and tail padding intact");
        check(raw_pixel(r, 512, 512) == selection_detail::clear_word(depth),
              "new page-edge blocks have typed clear storage");
        const auto& last = *r.tiles.at({2, 2});
        check(last.back() == (depth == 24   ? 255
                              : depth >= 32 ? 0
                                            : 0),
              "new block physical padding follows typed initialization");
    }
    const std::set<std::pair<int, int>> expected{{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    for (int depth : {1, 8})
        for (auto mode : {DustMode::Opaque, DustMode::ExactColor}) {
            Raster r(513, 513, depth, 100);
            store_raw_pixel(r, 255, 255, depth == 1 ? 1 : 200);
            const auto ptr = r.tiles.at({0, 0});
            const auto bytes = *ptr;
            auto outcome = apply_filter_region(r, FilterKind::Dust, settings(mode), Rect{255, 255, 1, 1});
            const bool actual_source = depth == 1 || mode == DustMode::ExactColor;
            check(!outcome.rejected() && outcome.modified() && outcome.changed_pixels == 0 &&
                      tiles(r) == (actual_source ? expected : std::set<std::pair<int, int>>{{0, 0}}),
                  "scanline skip lookahead visits lower-right diagonal while cached8 Opaque retains source topology");
            check(r.tiles.at({0, 0}) == ptr && *ptr == bytes,
                  "strict ROI boundary rejects paint after retaining ordered source probes");
        }
    for (int width : {31, 32, 33, 63, 64, 65}) {
        auto r = raster(8, 0, width, 3);
        check(!run(r, DustMode::ExactColor, 0).rejected(),
              "safe zero sentinel handles scanline W+1 lookahead at packed row edges");
    }
    Raster line(513, 1, 8, 100);
    store_raw_pixel(line, 0, 0, 0);
    check(run(line, DustMode::Transparent, 0).modified() && line.tiles.size() == 3,
          "reported single-row bbox limits visited export and later cached seeds restore every source block");
    // Native660580 materializes color neighbors under the outer write lock.
    // The right neighbor occupies a tile with no retained component bit.
    Raster frame(1025, 769, 8, 100);
    for (int x = 1; x <= 1023; ++x) {
        store_raw_pixel(frame, x, 1, 255);
        store_raw_pixel(frame, x, 767, 255);
    }
    for (int y = 1; y <= 767; ++y) {
        store_raw_pixel(frame, 1, y, 255);
        store_raw_pixel(frame, 1023, y, 255);
    }
    const auto original = frame.tiles;
    check(!frame.tiles.contains({1, 1}) && !frame.tiles.contains({2, 1}),
          "neighbor-read witness begins with two missing interior blocks");
    const auto result = apply_filter_region(frame, FilterKind::Dust, settings(DustMode::Transparent, 1024),
                                            Rect{1, 1, 1023, 767}, {}, {}, mask(1025, 769, {{511, 300}}));
    check(result.modified() && result.changed_pixels == 0 && frame.tiles.size() == original.size() + 2 &&
              frame.tiles.contains({1, 1}) && frame.tiles.contains({2, 1}),
          "neighbor color reads publish both typed blocks even when fallback writes no changed pixel");
    for (const auto& [tile, bytes] : original)
        check(frame.tiles.at(tile) == bytes, "neighbor-only materialization preserves every original backing pointer");
    Raster trimmed(1281, 769, 8, 100);
    for (int x = 1; x <= 1279; ++x) {
        store_raw_pixel(trimmed, x, 1, 255);
        store_raw_pixel(trimmed, x, 767, 255);
    }
    for (int y = 1; y <= 767; ++y) {
        store_raw_pixel(trimmed, 1, y, 255);
        store_raw_pixel(trimmed, 1279, y, 255);
    }
    const auto count = trimmed.tiles.size();
    const auto pruned = apply_filter_region(trimmed, FilterKind::Dust, settings(DustMode::Transparent, 1278),
                                            Rect{1, 1, 1279, 767}, {}, {}, mask(1281, 769, {{300, 2}}));
    check(pruned.changed_pixels == 1 && raw_pixel(trimmed, 300, 2) == 255 && trimmed.tiles.size() == count &&
              !trimmed.tiles.contains({1, 1}) && !trimmed.tiles.contains({2, 1}) && !trimmed.tiles.contains({3, 1}),
          "physical component Optimize prevents opaque fill from allocating zero mask blocks");
}
void selections() {
    auto r = raster(8, 0);
    store_raw_pixel(r, 2, 2, 200);
    auto original = r.tiles;
    check(apply_filter_region(r, FilterKind::Dust, settings(), Rect{0, 0, 5, 5}, {}, {}, mask(5, 5, {})).status ==
                  FilterStatus::Applied &&
              r.tiles == original,
          "actual zero mask is applied after discovery and retains existing bytes");
    check(apply_filter_region(r, FilterKind::Dust, settings(), Rect{0, 0, 5, 5}, {}, {}, mask(5, 5, {{2, 2}}))
                  .changed_pixels == 1,
          "actual mask admits a qualified low-depth component");
    r = raster(8, 0);
    store_raw_pixel(r, 2, 2, 200);
    auto bits = std::make_shared<BinaryMask>(1, 1);
    auto outside = project_selection({SelectionLayerState::Mask, {0, 0, 5, 5}, {}, bits}, {}, 5, 5);
    check(apply_filter_region(r, FilterKind::Dust, settings(), Rect{0, 0, 5, 5}, {}, {}, outside).changed_pixels == 1,
          "same-DPI AreaMask retains component points outside physical carrier");
    for (Rect b : {Rect{0, 0, 0, 0}, Rect{INT32_MAX, 0, INT32_MAX, 1}}) {
        Raster r(513, 513, 8, 100);
        store_raw_pixel(r, 255, 255, 200);
        const auto before = r.tiles;
        check(apply_filter_region(r, FilterKind::Dust, settings(DustMode::ExactColor), b).status ==
                      FilterStatus::Unchanged &&
                  r.tiles == before,
              "empty clipped rectangle exits before source probes");
    }
}
void failures() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster r(513, 513, depth, 100);
        store_raw_pixel(r, 0, 0, 0);
        const auto before = r.tiles;
        std::stop_source pre;
        pre.request_stop();
        check(apply_filter(r, FilterKind::Dust, settings(), pre.get_token()).cancelled() && r.tiles == before,
              "pre-cancel leaves input unchanged");
        allocation_hook::size = r.tile_bytes();
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        auto failed = run(r, DustMode::ExactColor, 0);
        allocation_hook::fail = false;
        check(allocation_hook::fired && failed.rejected() && r.tiles == before,
              "allocation failure during source block materialization rolls back all private state");
        std::stop_source during;
        allocation_hook::cancel = &during;
        allocation_hook::fired = false;
        auto cancelled = apply_filter(r, FilterKind::Dust, settings(DustMode::ExactColor, 0), during.get_token());
        allocation_hook::cancel = nullptr;
        check(allocation_hook::fired && cancelled.cancelled() && r.tiles == before,
              "stop during block initialization cannot publish source probes");
        filter_detail::FilterCosts costs{0, retas::capacity::counter};
        check(filter_detail::apply_dust(r, settings(), {}, {}, {}, {}, &costs).rejected() && r.tiles == before,
              "shared work budget rejects before publication");
        costs = {retas::capacity::bytes, 0};
        check(filter_detail::apply_dust(r, settings(), {}, {}, {}, {}, &costs).rejected() && r.tiles == before,
              "shared storage budget rejects before publication");
    }
    for (int bad = 0; bad < 6; ++bad) {
        auto r = raster(8, 0);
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
        if (bad == 5)
            r.width = 0;
        const auto before = r.tiles;
        check(run(r).rejected() && r.tiles == before,
              "invalid canonical metadata or any malformed tile rejects atomically");
    }
    auto r = raster(8, 0);
    check(apply_filter(r, FilterKind::Dust, HsvSettings{}).rejected(), "mismatched settings reject");
    auto s = settings();
    s.mode = DustMode(3);
    check(apply_filter(r, FilterKind::Dust, s).rejected(), "invalid mode rejects");
    s = settings();
    s.size_mm = std::numeric_limits<double>::quiet_NaN();
    check(apply_filter(r, FilterKind::Dust, s).rejected(), "nonfinite settings reject");
}
void publication() {
    auto d = document(raster(8, 0));
    store_raw_pixel(*d.active_plane()->raster, 2, 2, 200);
    d.layers[0].common.x = 7;
    d.layers[0].common.y = -2;
    d.active_plane()->common.x = 99;
    d.active_plane()->common.y = 99;
    check(apply_filter_region(d, FilterKind::Dust, settings(), Rect{7, -2, 5, 5}).changed_pixels == 1 &&
              raw_pixel(*d.active_plane()->raster, 2, 2) == 0 && d.active_plane()->pixels_changed,
          "Document low-depth bounds use owner origin and publish dirty payload");
    d = document(raster(8, 0));
    store_raw_pixel(*d.active_plane()->raster, 2, 2, 200);
    d.layers[0].common.resolution = 400;
    d.active_plane()->common.resolution = 150;
    d.active_plane()->raster->resolution = 150;
    check(apply_filter(d, FilterKind::Dust, settings(DustMode::Opaque, 5)).changed_pixels == 1,
          "menu PX truncates (5/owner400)*plane150 to1 before size tests");
    d = document(raster(8, 0));
    store_raw_pixel(*d.active_plane()->raster, 2, 2, 200);
    d.layers[0].common.resolution = 400;
    d.active_plane()->common.resolution = 150;
    d.active_plane()->raster->resolution = 150;
    const auto zero_size = apply_filter(d, FilterKind::Dust, settings(DustMode::Opaque, 2));
    check(zero_size.status == FilterStatus::Applied && zero_size.changed_pixels == 0 &&
              raw_pixel(*d.active_plane()->raster, 2, 2) == 200,
          "menu PX scaled to0 still scans without erasing a positive component");
    d = document(raster(8, 0));
    auto sibling = *d.active_plane();
    sibling.raster->color_order = 9;
    d.layers[0].planes.push_back(sibling);
    store_raw_pixel(*d.active_plane()->raster, 2, 2, 200);
    const auto before = d.active_plane()->raster->tiles;
    check(apply_filter(d, FilterKind::Dust, settings()).rejected() && d.active_plane()->raster->tiles == before &&
              !d.active_plane()->pixels_changed,
          "later malformed sibling rolls back earlier modified candidate");
    d = document(raster(8, 0));
    d.layers[0].common.resolution = 200;
    check(apply_filter_region(d, FilterKind::Dust, settings(), Rect{0, 0, 5, 5}).rejected(),
          "selected different-DPI mapping remains explicit atomic rejection");
    d = document(raster(8, 0));
    d.active_plane()->common.resolution = 150;
    check(apply_filter(d, FilterKind::Dust, settings()).rejected(),
          "inconsistent planeCommon/offscreen DPI rejects before native mask-transfer ambiguity");
    d = document(raster(8, 0));
    store_raw_pixel(*d.active_plane()->raster, 2, 2, 200);
    const auto initial = d.active_plane()->raster->tiles;
    sibling = document(Raster(8192, 8192, 8, 100)).layers[0].planes[0];
    d.layers[0].planes.push_back(sibling);
    d.layers[0].planes.push_back(sibling);
    const auto large = apply_filter(d, FilterKind::Dust, settings());
    check(large.status == FilterStatus::Applied && d.active_plane()->raster->tiles != initial &&
              raw_pixel(*d.active_plane()->raster, 2, 2) == 0 && d.active_plane()->pixels_changed,
          "large sparse siblings preserve the first plane's completed Dust edit");
    d = document(raster(8, 0));
    d.active_plane()->family = 0x12100001;
    store_raw_pixel(*d.active_plane()->raster, 2, 2, 200);
    sibling = document(raster(32, 0xff000000)).layers[0].planes[0];
    sibling.family = 0x11110002;
    d.layers[0].planes.push_back(sibling);
    check(apply_filter(d, FilterKind::Dust, settings()).status == FilterStatus::Applied &&
              raw_pixel(*d.active_plane()->raster, 2, 2) == 200,
          "special primary uses first visible same-owner companion opaque cache");
    d.layers[0].planes[1].common.flags[1] = 0;
    d.layers[0].planes.push_back(sibling);
    check(apply_filter(d, FilterKind::Dust, settings()).changed_pixels == 1 &&
              raw_pixel(*d.active_plane()->raster, 2, 2) == 0,
          "hidden first matching companion suppresses lookup of later matches");
    d = document(raster(8, 255, 9, 9));
    d.active_plane()->family = 0x12100001;
    store_raw_pixel(*d.active_plane()->raster, 2, 2, 0);
    store_raw_pixel(*d.active_plane()->raster, 4, 2, 0);
    sibling = document(raster(32, 0, 9, 9)).layers[0].planes[0];
    sibling.family = 0x11110002;
    store_raw_pixel(*sibling.raster, 4, 3, 0xff000000);
    sibling.common.opacity_mode = 4;
    d.layers[0].planes.push_back(sibling);
    check(apply_filter(d, FilterKind::Dust, settings(DustMode::Transparent)).changed_pixels == 1 &&
              raw_pixel(*d.active_plane()->raster, 2, 2) == 255 && raw_pixel(*d.active_plane()->raster, 4, 2) == 0,
          "neighbor selector leaves companion cursor on the previous row's down neighbor and can block a later seed");
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster r(257, 257, depth, 100);
        store_raw_pixel(r, 0, 0, 0);
        Document doc(document(std::move(r)));
        doc.transact(
            "Dust backing",
            [](DocumentData& candidate) {
                const auto result = apply_filter(candidate, FilterKind::Dust, settings(DustMode::ExactColor, 0));
                if (!result.modified())
                    throw std::runtime_error("Dust backing not published");
            },
            HistorySelection::PreserveCurrent);
        check(doc.can_undo() && doc.data.active_plane()->pixels_changed &&
                  doc.data.active_plane()->raster->tiles.size() == 4,
              "real Document history records backing-only source-flood publication");
        doc.undo();
        check(doc.data.active_plane()->raster->tiles.size() == 1, "Undo restores sparse source topology");
        doc.redo();
        check(doc.data.active_plane()->raster->tiles.size() == 4, "Redo restores complete backing");
        auto reopened = decode_cel(encode_cel(doc.data));
        check(reopened.active_plane()->raster->tiles.size() == std::size_t(depth == 24 ? 4 : 0),
              "canonical CEL independently optimizes typed zero-coverage blocks while retaining RGB24");
    }
}
}  // namespace
int main() {
    try {
        typed();
        worker_success();
        votes();
        sparse();
        selections();
        failures();
        publication();
        std::cout << checks << " Dust checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::cancel = nullptr;
        allocation_hook::fail = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
