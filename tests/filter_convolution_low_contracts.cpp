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
constexpr std::array kinds{FilterKind::SharpSoft, FilterKind::SharpHard, FilterKind::BlurSoft, FilterKind::BlurHard};
constexpr std::array<FilterExecutionOptions, 3> modes{{{}, {false, true}, {true, false}}};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
bool white(const Raster& r) {
    const auto& b = *r.tiles.at({0, 0});
    return std::all_of(b.begin(), b.end(), [](auto v) { return v == 255; });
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
Raster impulse() {
    Raster r(3, 3, 24, 100);
    r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
    auto& b = *r.tiles.at({0, 0});
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x) {
            const auto at = (y * 256 + x) * 3;
            b[at] = b[at + 1] = b[at + 2] = 0;
        }
    b[(256 + 1) * 3 + 2] = 255;
    return r;
}
void depth_matrix() {
    for (auto kind : kinds)
        for (int depth : {1, 2, 8, 16})
            for (const auto& mode : modes) {
                Raster r(257, 257, depth, 100);
                r.tiles[{1, 1}] = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
                const auto tiles = r.tiles;
                const auto bytes = *r.tiles.at({1, 1});
                auto result = apply_filter(r, kind, std::monostate{}, mode);
                check(result.status == FilterStatus::Unchanged && r.tiles == tiles && *r.tiles.at({1, 1}) == bytes,
                      "native successful low-depth bypass preserves all physical bytes and missing topology");
                result = apply_filter_region(r, kind, std::monostate{}, Rect{0, 0, 257, 257}, mode, {},
                                             mask(257, 257, {{0, 0}, {256, 256}}));
                check(result.status == FilterStatus::Unchanged && r.tiles == tiles,
                      "low-depth bypass remains unchanged with actual coverage and mode4/5");
                Raster empty(2, 1, depth, 100);
                check(apply_filter(empty, kind, std::monostate{}, mode).status == FilterStatus::Unchanged &&
                          empty.tiles.empty(),
                      "low-depth bypass never materializes a missing top-left tile");
            }
    for (auto kind : kinds)
        for (const auto& mode : modes) {
            auto r = impulse();
            const auto backing = r.tiles.at({0, 0});
            const auto bytes = *backing;
            check(apply_filter(r, kind, std::monostate{}, mode).status == FilterStatus::Unchanged &&
                      r.tiles.at({0, 0}) == backing && *backing == bytes,
                  "RGB24 impulse is identity for every fixed preset and mode, including padding");
            check(apply_filter_region(r, kind, std::monostate{}, Rect{1, 1, 1, 1}, mode).status ==
                          FilterStatus::Unchanged &&
                      r.tiles.at({0, 0}) == backing,
                  "selected RGB24 copyback preserves stored RGB rather than substituting an RGBA convolution");
            Raster missing(3, 3, 24, 100);
            auto result = apply_filter(missing, kind, std::monostate{}, mode);
            check(result.modified() && result.changed_pixels == 9 && missing.tiles.size() == 1 && white(missing),
                  "RGB24 missing top-left materializes complete physical white backing for each preset and mode");
        }
}
void topology_and_selection() {
    for (auto kind : kinds) {
        Raster source(257, 257, 24, 100);
        source.tiles[{1, 1}] = std::make_shared<Bytes>(source.tile_bytes(), 0xa5);
        const auto backing = source.tiles.at({1, 1});
        const auto bytes = *backing;
        for (int selection = 0; selection < 4; ++selection) {
            auto r = source;
            const Rect bounds = selection == 0   ? Rect{256, 256, 1, 1}
                                : selection == 1 ? Rect{300, 300, 1, 1}
                                : selection == 2 ? Rect{0, 0, 0, 0}
                                                 : Rect{0, 0, 257, 257};
            const auto coverage = selection == 3 ? std::optional<RasterSelection>(mask(257, 257, {})) : std::nullopt;
            const auto result = apply_filter_region(r, kind, std::monostate{}, bounds, {}, {}, coverage);
            check(result.modified() && result.changed_pixels == 65536 && r.tiles.size() == 2 && white(r),
                  "top-left white materialization precedes safe, disjoint, empty or zero-mask ROI");
            check(r.tiles.at({1, 1}) == backing && *backing == bytes && !r.tiles.contains({1, 0}) &&
                      !r.tiles.contains({0, 1}),
                  "other missing tiles stay absent and existing physical backing remains shared");
        }
        auto r = source;
        check(apply_filter(r, kind, std::monostate{}).rejected() && r.tiles == source.tiles,
              "selected physical bottom-right in the newly allocated tile rejects the entire candidate");
        r = source;
        const auto result =
            apply_filter_region(r, kind, std::monostate{}, Rect{0, 0, 257, 257}, {}, {}, mask(257, 257, {{256, 256}}));
        check(result.modified() && r.tiles.size() == 2 && white(r),
              "mask excludes unsafe materialized block tail before access and admits safe sibling sample");
        Raster absent(512, 512, 24, 100);
        check(apply_filter_region(absent, kind, std::monostate{}, Rect{511, 511, 1, 1}).modified() &&
                  absent.tiles.size() == 1 && white(absent),
              "unsafe coordinate in a still-missing non-top-left tile is skipped");
        Raster partial(256, 255, 24, 100);
        check(apply_filter(partial, kind, std::monostate{}).modified() && white(partial),
              "logical surface that excludes the final physical row safely materializes white");
        Raster full(256, 256, 24, 100);
        full.tiles[{0, 0}] = std::make_shared<Bytes>(full.tile_bytes(), 0x5a);
        const auto pointer = full.tiles.at({0, 0});
        check(apply_filter(full, kind, std::monostate{}).rejected() && full.tiles.at({0, 0}) == pointer &&
                  (*pointer)[0] == 0x5a,
              "present RGB24 tile tail refuses before publishing or touching source bytes");
        check(apply_filter_region(full, kind, std::monostate{}, Rect{0, 0, 256, 255}).status ==
                      FilterStatus::Unchanged &&
                  full.tiles.at({0, 0}) == pointer,
              "rectangular selection excluding the final physical sample succeeds without copies");
        check(apply_filter_region(full, kind, std::monostate{}, Rect{255, 255, 1, 1}, {}, {}, mask(256, 256, {}))
                      .status == FilterStatus::Unchanged,
              "zero-mask gate bypasses an otherwise unsafe present sample");
        Raster extreme(3, 3, 24, 100);
        const auto clipped =
            apply_filter_region(extreme, kind, std::monostate{},
                                Rect{std::numeric_limits<int>::max(), 0, std::numeric_limits<int>::max(), 1});
        check(clipped.modified() && white(extreme),
              "overflow-safe empty clipping still retains native top-left materialization");
    }
}
void failures() {
    for (int depth : {1, 2, 8, 16, 24})
        for (int bad = 0; bad < 7; ++bad) {
            Raster r(3, 3, depth, 100);
            r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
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
            if (bad == 6)
                r.tiles[{-1, 0}] = r.tiles.at({0, 0});
            const auto tiles = r.tiles;
            check(apply_filter(r, FilterKind::SharpSoft, std::monostate{}).rejected() && r.tiles == tiles,
                  "malformed canonical metadata or backing rejects even an arithmetic no-op");
        }
    Raster r(3, 3, 24, 100);
    check(apply_filter(r, FilterKind::BlurHard, ContrastSettings{}).rejected() && r.tiles.empty(),
          "fixed convolution rejects mismatched settings before materialization");
    check(filter_detail::apply_low_convolution(r, FilterKind::Hsv, std::monostate{}, {}, {}, {}).rejected() &&
              r.tiles.empty(),
          "private low-depth worker admits only the four fixed presets");
    std::stop_source pre;
    pre.request_stop();
    check(apply_filter(r, FilterKind::BlurHard, std::monostate{}, pre.get_token()).cancelled() && r.tiles.empty(),
          "pre-cancel does not publish white backing");
    std::stop_source during;
    allocation_hook::cancel = &during;
    allocation_hook::fired = false;
    const auto cancelled = apply_filter(r, FilterKind::BlurHard, std::monostate{}, during.get_token());
    allocation_hook::cancel = nullptr;
    check(allocation_hook::fired && cancelled.cancelled() && r.tiles.empty(),
          "cancellation during candidate allocation leaves input absent");
    allocation_hook::fail = true;
    allocation_hook::fired = false;
    const auto failed = apply_filter(r, FilterKind::BlurHard, std::monostate{});
    allocation_hook::fail = false;
    check(allocation_hook::fired && failed.rejected() && r.tiles.empty(),
          "white-tile allocation failure leaves input absent");
    filter_detail::FilterCosts costs{0, UINT64_MAX};
    check(filter_detail::apply_low_convolution(r, FilterKind::BlurHard, std::monostate{}, {}, {}, {}, &costs)
                  .rejected() &&
              r.tiles.empty(),
          "shared work exhaustion rejects atomically");
    costs = {std::uint64_t(PTRDIFF_MAX), 0};
    check(filter_detail::apply_low_convolution(r, FilterKind::BlurHard, std::monostate{}, {}, {}, {}, &costs)
                  .rejected() &&
              r.tiles.empty(),
          "shared storage exhaustion rejects atomically");
    Raster huge(100000, 1000, 24, 100);
    check(apply_filter_region(huge, FilterKind::BlurHard, std::monostate{}, Rect{100001, 0, 1, 1}).modified() &&
              huge.tiles.size() == 1 && huge.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "a sparse RGB24 write-lock materializes the white entry tile even for an empty ROI");
}
void publication() {
    for (auto kind : kinds) {
        auto d = document(Raster(3, 3, 24, 100));
        auto& layer = d.layers[0];
        layer.common.x = 7;
        layer.common.y = -2;
        layer.planes[0].common.x = 999;
        layer.planes[0].common.y = 999;
        for (int depth : {1, 2, 8, 16}) {
            auto p = document(Raster(3, 3, depth, 100)).layers[0].planes[0];
            p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(p.raster->tile_bytes(), 0xa5);
            layer.planes.push_back(std::move(p));
        }
        const auto source = d;
        const auto result = apply_filter_region(d, kind, std::monostate{}, Rect{8, -1, 1, 1});
        check(result.modified() && result.changed_pixels == 9 && d.layers[0].planes[0].pixels_changed &&
                  white(*d.layers[0].planes[0].raster),
              "Document admits mixed low depths and translates by owner origin without child-origin translation");
        for (std::size_t i = 1; i < source.layers[0].planes.size(); ++i)
            check(d.layers[0].planes[i].raster->tiles == source.layers[0].planes[i].raster->tiles &&
                      !d.layers[0].planes[i].pixels_changed,
                  "successful low-depth no-op sibling retains bytes and payload flag");
    }
    auto d = document(Raster(3, 3, 24, 100));
    auto sibling = d.layers[0].planes[0];
    sibling.raster->tiles[{0, 0}] = std::make_shared<Bytes>(3);
    d.layers[0].planes.push_back(sibling);
    check(apply_filter(d, FilterKind::SharpHard, std::monostate{}).rejected() &&
              d.layers[0].planes[0].raster->tiles.empty() && !d.layers[0].planes[0].pixels_changed,
          "later malformed sibling rolls back earlier top-left allocation");
    d = document(Raster(3, 3, 24, 100));
    sibling = d.layers[0].planes[0];
    sibling.raster->resolution = 200;
    d.layers[0].planes.push_back(sibling);
    check(apply_filter_region(d, FilterKind::SharpHard, std::monostate{}, Rect{0, 0, 1, 1}).rejected() &&
              d.layers[0].planes[0].raster->tiles.empty(),
          "selected mixed-DPI sibling rejects the complete candidate");
    d = document(Raster(3, 3, 24, 100));
    d.layers[0].planes[0].common.opacity_mode = 4;
    sibling = d.layers[0].planes[0];
    sibling.raster->tiles[{0, 0}] = std::make_shared<Bytes>(3);
    d.layers[0].planes.push_back(sibling);
    check(apply_filter(d, FilterKind::SharpHard, std::monostate{}).modified() && white(*d.layers[0].planes[0].raster) &&
              d.layers[0].planes[1].raster->tiles.at({0, 0})->size() == 3,
          "mode4 retains existing current-plane policy and ignores malformed sibling");
    d = document(Raster(40000, 1000, 24, 100));
    d.layers[0].planes.push_back(d.layers[0].planes[0]);
    check(apply_filter_region(d, FilterKind::SharpHard, std::monostate{}, Rect{50000, 0, 1, 1}).modified() &&
              d.layers[0].planes[0].raster->tiles.size() == 1 && d.layers[0].planes[1].raster->tiles.size() == 1,
          "empty RGB24 copyback retains the entry lock on both sparse siblings");
    Document doc(document(Raster(3, 3, 24, 100)));
    doc.transact(
        "Fixed convolution storage",
        [](DocumentData& candidate) {
            if (!apply_filter_region(candidate, FilterKind::BlurSoft, std::monostate{}, Rect{100, 100, 0, 0})
                     .modified())
                throw std::runtime_error("white materialization did not apply");
        },
        HistorySelection::PreserveCurrent);
    check(doc.can_undo() && doc.modified() && white(*doc.data.layers[0].planes[0].raster),
          "real Document transaction records materialization even with empty output bounds");
    const auto saved = decode_cel(encode_cel(doc.data));
    check(saved.layers[0].planes[0].raster->tiles.size() == 1 && white(*saved.layers[0].planes[0].raster),
          "canonical CEL save/reopen retains white RGB24 physical backing");
    doc.undo();
    check(doc.data.layers[0].planes[0].raster->tiles.empty(), "Undo restores missing topology");
    doc.redo();
    check(white(*doc.data.layers[0].planes[0].raster), "Redo restores full white physical backing");
    auto no_op = document(Raster(3, 3, 8, 100));
    no_op.layers[0].planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(65536, 0xa5);
    Document low(no_op);
    auto candidate = low.data;
    const auto outcome = apply_filter(candidate, FilterKind::BlurSoft, std::monostate{});
    if (outcome.modified())
        low.transact(
            "Low-depth fixed bypass", [&](DocumentData& target) { target = std::move(candidate); },
            HistorySelection::PreserveCurrent);
    check(outcome.status == FilterStatus::Unchanged && !low.can_undo() && !low.modified() &&
              !low.data.layers[0].planes[0].pixels_changed,
          "caller publication through modified() preserves history and dirty for native successful low-depth bypass");
}
}  // namespace
int main() {
    try {
        depth_matrix();
        topology_and_selection();
        failures();
        publication();
        std::cout << checks << " low-depth fixed convolution checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::cancel = nullptr;
        allocation_hook::fail = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
