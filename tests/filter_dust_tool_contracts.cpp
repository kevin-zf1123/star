#include "retas/filter_tools.hpp"
#include "../src/filters/filter_dust.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <cstdlib>
#include <iostream>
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
void* operator new(std::size_t n) {
    allocation_hook::visit(n);
    if (auto* p = std::malloc(n ? n : 1))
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
using namespace retas;
using selection_detail::raw_pixel;
using selection_detail::store_raw_pixel;
namespace {
int checks{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
DocumentData source(int w = 9, int h = 9, int depth = 32, double dpi = 100) {
    auto d = make_document(w, h, depth, dpi);
    d.active_plane()->common.flags[2] = 1;
    d.active_plane()->pixels_changed = false;
    return d;
}
FilterToolSettings settings(int type = 0, int size = 1) {
    auto s = default_filter_tool_settings(FilterToolKind::Dust);
    s.dust_type = type;
    s.size_px = size;
    return s;
}
FillResult run(DocumentData& d, int type = 0, int size = 1, std::optional<Rect> roi = {}) {
    return apply_filter_tool(d, FilterToolKind::Dust, settings(type, size), false, roi);
}
void gates() {
    auto d = source();
    store_raw_pixel(*d.active_plane()->raster, 4, 4, 0xff102030);
    d.active_plane()->common.flags[2] = 0;
    check(!can_apply_filter_tool(d, FilterToolKind::Dust) && !run(d).handled,
          "current unmarked plane does not implicitly admit or execute Dust");
    auto sibling = *d.active_plane();
    sibling.common.flags[2] = 1;
    d.layers[0].planes.push_back(sibling);
    check(can_apply_filter_tool(d, FilterToolKind::Dust) && run(d).changed_pixels == 1 &&
              raw_pixel(*d.layers[0].planes[0].raster, 4, 4) == 0xff102030 &&
              raw_pixel(*d.layers[0].planes[1].raster, 4, 4) == 0xffffff,
          "marked sibling executes while the unmarked active plane remains untouched");
    d.layers[0].planes[0].family = 0x22100001;
    d.layers[0].planes[0].raster.reset();
    d.layers[0].planes[0].common.flags[1] = 0;
    check(can_apply_filter_tool(d, FilterToolKind::Dust),
          "active non-raster hidden child does not suppress a valid marked raster sibling");
    d.layers[0].planes[1].common.flags[0] = 1;
    check(!can_apply_filter_tool(d, FilterToolKind::Dust), "all marked raster targets busy1 fails the query");
    auto other = d.layers[0].planes[1];
    other.common.flags[0] = 0;
    store_raw_pixel(*other.raster, 4, 4, 0xff102030);
    store_raw_pixel(*d.layers[0].planes[1].raster, 4, 4, 0xff102030);
    d.layers[0].planes.push_back(other);
    check(can_apply_filter_tool(d, FilterToolKind::Dust) && run(d).changed_pixels == 2,
          "nonbusy witness admits execution of both nonbusy and busy marked raster targets");
    d.layers[0].common.runtime_operable = false;
    check(!can_apply_filter_tool(d, FilterToolKind::Dust), "nonoperable owner fails query");
    d.layers[0].common.runtime_operable = true;
    d.layers[0].planes[0].common.opacity_mode = 4;
    check(!can_apply_filter_tool(d, FilterToolKind::Dust), "active mode4 still gates the whole Dust tool");
    d = source();
    const auto backing = d.active_plane()->raster->tiles;
    const auto r = run(d, 0, 1, Rect{20, 20, 1, 1});
    check(r.handled && !r.changed && !r.storage_changed && !r.performed && r.dirty == Rect{20, 20, 1, 1} &&
              d.active_plane()->pixels_changed && d.active_plane()->raster->tiles == backing,
          "empty worker ROI retains bound-plane dirty prelude and original refresh rectangle");
}
void scans() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto d = source(513, 513, depth);
        d.layers[0].common.resolution = 200;
        auto& image = *d.active_plane()->raster;
        store_raw_pixel(image, 0, 0, selection_detail::clear_word(depth));
        const auto ptr = image.tiles.at({0, 0});
        const auto bytes = *ptr;
        const auto r = run(d, 2, 1);
        check(r.handled && r.storage_changed && !r.performed && image.tiles.size() == 9 &&
                  r.dirty == Rect{0, 0, 513, 513},
              "PX1 scaled to0 still write-probes all nine source blocks without positive component damage");
        check(r.changed_pixels == (depth == 24 ? 197633u : 0u) && *ptr == bytes && image.tiles.at({0, 0}) == ptr,
              "seven-depth zero-size probes preserve source bytes and count newly opaque RGB24 samples");
        if (depth == 1 || depth == 8 || depth == 32 || depth == 64) {
            d = source(513, 513, depth);
            store_raw_pixel(*d.active_plane()->raster, 255, 255,
                            depth == 1    ? 1ull
                            : depth == 8  ? 200ull
                            : depth == 32 ? 0xff102030ull
                                          : 0xffff123456789abcull);
            const auto look = run(d, 2, 1, Rect{255, 255, 1, 1});
            check(look.handled && look.storage_changed && !look.performed &&
                      d.active_plane()->raster->tiles.size() == 4 && d.active_plane()->raster->tiles.contains({1, 1}),
                  "failed left scan retains diagonal lookahead before rejecting a boundary-touching component");
        }
    }
    auto d = source(513, 1, 8);
    store_raw_pixel(*d.active_plane()->raster, 0, 0, 0);
    const auto one = run(d, 1, 1);
    check(one.handled && !one.performed && one.storage_changed && d.active_plane()->raster->tiles.size() == 3,
          "single-row reported bounds export leaves later cached seeds able to materialize each piece");
    for (int mode : {1, 5}) {
        d = source(7, 7, 2);
        d.active_plane()->common.opacity_mode = mode;
        store_raw_pixel(*d.active_plane()->raster, 3, 3, 1);
        const auto r = run(d);
        check(r.handled && r.changed == (mode == 1) &&
                  raw_pixel(*d.active_plane()->raster, 3, 3) == (mode == 1 ? 0 : 1),
              "raw2 code1 uses native ordinary/white-key transparency independently of its Get32 alpha");
    }
    d = source(7, 7);
    auto& image = *d.active_plane()->raster;
    store_raw_pixel(image, 3, 3, 0xff00ff00);
    for (auto p : {std::pair{2, 3}, std::pair{3, 2}})
        store_raw_pixel(image, p.first, p.second, 0xff100000);
    for (auto p : {std::pair{4, 3}, std::pair{3, 4}})
        store_raw_pixel(image, p.first, p.second, 0xff0000f0);
    check(run(d, 2, 1, Rect{2, 2, 3, 3}).changed_pixels == 1 && raw_pixel(image, 3, 3) == 0xff100000,
          "equal neighbor votes choose unsigned R-low key order rather than stored BGR order");
    d = source(7, 7, 8);
    auto& hole = *d.active_plane()->raster;
    for (int y = 1; y <= 5; ++y)
        for (int x = 1; x <= 5; ++x)
            if (x == 1 || x == 5 || y == 1 || y == 5)
                store_raw_pixel(hole, x, y, 255);
    BinaryMask center(7, 7);
    center.set(3, 3);
    const auto identity = apply_filter_tool(d, FilterToolKind::Dust, settings(1, 3), false, {}, &center);
    check(identity.handled && !identity.changed && !identity.storage_changed && identity.performed &&
              identity.dirty == Rect{1, 1, 6, 6},
          "same-value fill of a retained component block reports original component damage");
}
void masks() {
    // Native request truncates inverse edges, then forward replication uses k.
    for (double ratio : {0.5, 1.0, 1.5, 2.0}) {
        Raster image(12, 10, 8, 100 * ratio);
        for (int y = 2; y < 6; ++y)
            for (int x = 4; x < 8; ++x)
                store_raw_pixel(image, x, y, 200);
        filter_detail::DustMask mask{8, 5, {1, -1}, 1 / ratio, ratio, [](int, int) {return false; }};
        auto out = filter_detail::dust_region(image, 0, 4, false, {0, 0, 12, 10}, std::span(&mask, 1), {});
        check(out.result.handled && out.result.performed == (ratio != 2),
              "mixed-DPI component remains eligible before physical cleanup");
        for (int y = 2; y < 6; ++y)
            for (int x = 4; x < 8; ++x) {
                const bool cleared = ratio == 1     ? x < 7
                                     : ratio == 1.5 ? x < 6 && y < 5
                                     : ratio == 2   ? x < 10 && y >= 2
                                                    : false;
                check(
                    raw_pixel(image, x, y) == (cleared ? 200u : 0u),
                    "literal0.5/1/1.5/2 forward-cell cleanup retains carrier-zero points and clears surviving component points");
            }
    }
    auto d = source(12, 10, 8);
    auto& p = *d.active_plane();
    p.common.width = 24;
    p.common.height = 20;
    p.common.resolution = 200;
    p.raster = Raster(24, 20, 8, 200);
    store_raw_pixel(*p.raster, 1, 4, 200);
    auto bits = std::make_shared<BinaryMask>(12, 10);
    const auto selection = project_selection({SelectionLayerState::Mask, {0, 0, 12, 10}, {1, 0}, bits}, {}, 12, 10);
    const auto r = apply_filter_tool(d, FilterToolKind::Dust, settings(), false, {}, nullptr, {}, selection);
    check(r.handled && r.changed && raw_pixel(*p.raster, 1, 4) == 0,
          "negative inverse difference cannot map target x1 into a forward cell beginning at x2");
    auto inverse = source(20, 8, 8, 3);
    auto& target = *inverse.active_plane();
    target.common.width = 74;
    target.common.height = 30;
    target.common.resolution = 11;
    target.raster = Raster(74, 30, 8, 11);
    for (int x = 1; x < 55; ++x)
        store_raw_pixel(*target.raster, x, 5, 200);
    BinaryMask zero(20, 8);
    const auto exact = apply_filter_tool(inverse, FilterToolKind::Dust, settings(0, 20), false, {}, &zero);
    check(exact.handled && exact.changed_pixels == 10 && raw_pixel(*target.raster, 44, 5) == 200 &&
              raw_pixel(*target.raster, 45, 5) == 0 && raw_pixel(*target.raster, 54, 5) == 0,
          "direct55*(3/11) inverse truncates to14; reciprocal roundtrip to15 would suppress three valid output points");
    Raster crossing(520, 10, 8, 100);
    store_raw_pixel(crossing, 255, 5, 200);
    filter_detail::DustMask triple{200, 10, {}, 1.0 / 3, 3, [](int, int) {return false; }};
    auto safe = filter_detail::dust_region(crossing, 0, 1, false, {250, 0, 15, 10}, std::span(&triple, 1), {});
    check(safe.result.handled && !safe.result.performed && raw_pixel(crossing, 255, 5) == 200,
          "safe forward cell crossing a256 boundary clears membership without native cursor underflow");
    const auto unchanged = crossing.tiles;
    triple.offset = {INT32_MAX, 0};
    safe = filter_detail::dust_region(crossing, 0, 1, false, {250, 0, 15, 10}, std::span(&triple, 1), {});
    check(!safe.result.handled && crossing.tiles == unchanged,
          "native point multiplication overflow rejects without publishing a candidate");
    // Partial carrier: job touches tile11 even though carrier writes cannot.
    Raster image(260, 260, 8, 100), companion(260, 260, 32, 100);
    for (int y = 0; y < 260; ++y)
        for (int x = 0; x < 260; ++x)
            store_raw_pixel(companion, x, y, 0xff000000);
    for (auto point :
         {std::pair{255, 255}, std::pair{256, 255}, std::pair{257, 255}, std::pair{255, 256}, std::pair{255, 257}}) {
        store_raw_pixel(image, point.first, point.second, 0);
        store_raw_pixel(companion, point.first, point.second, 0xffffff);
    }
    for (auto point : {std::pair{256, 254}, std::pair{257, 254}, std::pair{254, 256}, std::pair{254, 257}}) {
        store_raw_pixel(image, point.first, point.second, 255);
        store_raw_pixel(companion, point.first, point.second, 0xffffff);
    }
    filter_detail::DustMask partial{256, 256, {}, 1, 1, [](int, int) {return false; }};
    const auto out =
        filter_detail::dust_region(image, 1, 5, false, {252, 252, 8, 8}, std::span(&partial, 1), {}, &companion);
    check(out.result.handled && out.result.changed_pixels == 4 && !image.tiles.contains({1, 1}) &&
              image.tiles.size() == 3,
          "Optimize prunes an empty component corner tile beyond partial carrier extent before opaque fill");
}
void companions_and_failures() {
    auto d = source();
    d.active_plane()->family = 0x12100001;
    store_raw_pixel(*d.active_plane()->raster, 4, 4, 0xff000000);
    auto companion = *d.active_plane();
    companion.family = 0x11110002;
    companion.common.flags[2] = 0;
    companion.common.flags[1] = 0;
    d.layers[0].planes.push_back(companion);
    companion.common.flags[1] = 1;
    d.layers[0].planes.push_back(companion);
    check(run(d).changed_pixels == 1, "hidden first companion suppresses later visible matches");
    d = source(9, 9, 8);
    d.active_plane()->family = 0x12100001;
    for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 9; ++x)
            store_raw_pixel(*d.active_plane()->raster, x, y, 255);
    store_raw_pixel(*d.active_plane()->raster, 2, 2, 0);
    store_raw_pixel(*d.active_plane()->raster, 4, 2, 0);
    companion = source().layers[0].planes[0];
    companion.family = 0x11110002;
    companion.common.flags[2] = 0;
    store_raw_pixel(*companion.raster, 4, 3, 0xff000000);
    d.layers[0].planes.push_back(companion);
    check(run(d, 1).changed_pixels == 1 && raw_pixel(*d.active_plane()->raster, 2, 2) == 255 &&
              raw_pixel(*d.active_plane()->raster, 4, 2) == 0,
          "neighbor voting retains companion cursor and can block a later seed on a prior down-neighbor");
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        d = source(513, 513, depth);
        store_raw_pixel(*d.active_plane()->raster, 0, 0, 0);
        const auto before = d.active_plane()->raster->tiles;
        allocation_hook::size = d.active_plane()->raster->tile_bytes();
        allocation_hook::fail = true;
        allocation_hook::fired = false;
        auto failed = run(d, 2);
        allocation_hook::fail = false;
        check(allocation_hook::fired && !failed.handled && d.active_plane()->raster->tiles == before &&
                  !d.active_plane()->pixels_changed,
              "allocation failure in source probing discards backing and bound-plane dirty prelude together");
        std::stop_source stop;
        allocation_hook::cancel = &stop;
        allocation_hook::fired = false;
        auto cancelled = apply_filter_tool(d, FilterToolKind::Dust, settings(2), false, {}, nullptr, stop.get_token());
        allocation_hook::cancel = nullptr;
        check(allocation_hook::fired && cancelled.cancelled && d.active_plane()->raster->tiles == before &&
                  !d.active_plane()->pixels_changed,
              "stop during block creation preserves input and staged dirty flags");
    }
    d = source();
    store_raw_pixel(*d.active_plane()->raster, 4, 4, 0xff102030);
    const auto initial = d.active_plane()->raster->tiles;
    auto huge = source(8192, 8192, 8).layers[0].planes[0];
    d.layers[0].planes.push_back(huge);
    d.layers[0].planes.push_back(huge);
    check(!run(d).handled && d.active_plane()->raster->tiles == initial && !d.active_plane()->pixels_changed,
          "targets share actual scan/allocation accounting and later exhaustion discards an earlier changed target");
}
}  // namespace
int main() {
    try {
        gates();
        scans();
        masks();
        companions_and_failures();
        std::cout << checks << " Dust tool checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::fail = false;
        allocation_hook::cancel = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
