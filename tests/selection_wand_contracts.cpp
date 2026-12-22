#include "retas/selection_wand.hpp"
#include "retas/document.hpp"
#include "retas/fill.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
const auto red = retas::Pixel::rgba8(180, 20, 30), blue = retas::Pixel::rgba8(20, 30, 180),
           black = retas::Pixel::rgba8(0, 0, 0);
std::size_t count(const retas::SelectionWandResult& r) {
    std::size_t n{};
    if (r.mask)
        for (int y = 0; y < r.mask->height(); ++y)
            for (int x = 0; x < r.mask->width(); ++x)
                n += r.mask->test(x, y);
    return n;
}
auto solve(const retas::DocumentData& d, retas::Point p, const retas::SelectWandSettings& s = {},
           const retas::RegionSelection& carrier = {}) {
    return retas::solve_selection_wand(d, carrier, p, s, false);
}
void color_and_modes() {
    for (int depth : {32, 64}) {
        auto strip = retas::make_document(5, 1, depth);
        for (int x = 0; x < 4; ++x)
            strip.active_plane()->raster->set_pixel(x, 0, red);
        strip.active_plane()->raster->set_pixel(4, 0, blue);
        const auto horizontal = retas::selection_wand_detail::solve_surface(*strip.active_plane()->raster, nullptr,
                                                                            {0, 0, 5, 1}, {0, 0}, 1, 0, 0, {});
        check(horizontal.handled && horizontal.solved && horizontal.bounds == retas::Rect{0, 0, 1, 1} &&
                  count(horizontal) == 1 && horizontal.mask->test(0, 0) && !horizontal.mask->test(1, 0),
              "native one-row Wand writeback preserves descriptor bounds and crops the solved span");
        auto d = retas::make_document(5, 3, depth);
        auto& image = *d.active_plane()->raster;
        for (int y = 0; y < 3; ++y) {
            image.set_pixel(0, y, red);
            image.set_pixel(1, y, red);
            image.set_pixel(2, y, blue);
            image.set_pixel(3, y, red);
            image.set_pixel(4, y, red);
        }
        const auto original = retas::encode_cel(d);
        const bool dirty = d.active_plane()->pixels_changed;
        auto r = solve(d, {0, 1});
        check(r.handled && r.solved && count(r) == 6 && r.mask->test(1, 2) && !r.mask->test(3, 1),
              "Wand selects connected exact-color component, not all matching islands");
        check(retas::encode_cel(d) == original && d.active_plane()->pixels_changed == dirty,
              "Wand temporary mask leaves source pixels and metadata untouched");
        image.set_pixel(1, 1, retas::Pixel::rgba8(181, 20, 30));
        r = solve(d, {0, 1});
        check(count(r) == 5, "zero margin excludes adjacent differing color");
        retas::SelectWandSettings s;
        s.color_margin = 1;
        r = solve(d, {0, 1}, s);
        check(count(r) == 6, "margin threshold maps to 257 units in 64-bit channel space");
        d = retas::make_document(3, 3, depth);
        for (int y = 0; y < 3; ++y) {
            d.active_plane()->raster->set_pixel(0, y, black);
            d.active_plane()->raster->set_pixel(1, y, black);
        }
        r = solve(d, {0, 1});
        check(r.solved && count(r) == 6, "Wand selects black seeds without Bucket structural-black policy");
        d = retas::make_document(3, 3, depth);
        auto& scalar = *d.active_plane()->raster;
        for (int y = 0; y < 3; ++y) {
            scalar.set_pixel(0, y, retas::Pixel::rgba8(30, 40, 50, 100));
            scalar.set_pixel(1, y, retas::Pixel::rgba8(80, 90, 100, 100));
            scalar.set_pixel(2, y, retas::Pixel::rgba8(30, 40, 50, 101));
        }
        d.active_plane()->common.opacity_mode = 4;
        r = solve(d, {0, 1});
        check(count(r) == 6, "mode4 compares coverage independently of RGB");
        r = solve(d, {0, 1}, s);
        check(count(r) == 9, "mode4 routes color margin to alpha tolerance");
        d = retas::make_document(2, 3, depth);
        d.active_plane()->common.opacity_mode = 5;
        for (int y = 0; y < 3; ++y) {
            d.active_plane()->raster->set_pixel(0, y, retas::Pixel::rgba8(255, 255, 255, 0));
            d.active_plane()->raster->set_pixel(1, y, retas::Pixel::rgba8(255, 0, 0, 0));
        }
        r = solve(d, {0, 1});
        check(count(r) == (depth == 32 ? 6u : 3u), "only 32-bit mode5 groups transparent and white-family samples");
    }
}
void geometry_and_combine() {
    auto d = retas::make_document(12, 10);
    d.layers[0].common.x = 2;
    d.layers[0].common.y = 1;
    d.active_plane()->common.x = 100;
    d.active_plane()->common.y = -300;
    auto carrier = retas::cleared_selection({4, 3}, {5, 4});
    auto r = solve(d, {5, 4}, {}, carrier);
    check(
        r.solved && r.mask->width() == 5 && r.mask->height() == 4 && count(r) == 20 &&
            r.bounds == retas::Rect{0, 0, 5, 4},
        "solver maps independent owner/carrier origins and physical dimensions while ignoring child metadata origins");
    auto prior = retas::rectangle_selection({1, 1, 2, 2}, {4, 3}, {5, 4});
    auto selected = solve(d, {5, 4}, {}, prior);
    check(count(selected) == 20, "existing selection bounds and bits do not clip new Wand solve");
    auto combined = retas::combine_selection_mask(prior, retas::SelectionCombine::Subtract, 12, 10, selected.bounds,
                                                  *selected.mask);
    check(!combined.active(), "Wand result feeds shared combine without source-aware validator");
    retas::Document doc(d);
    doc.set_region_selection(carrier);
    const auto pixels = retas::encode_cel(doc.data);
    doc.edit_region_selection("Wand", [&](const auto&, const auto& previous) {
        return retas::combine_selection_mask(previous, retas::SelectionCombine::Replace, 12, 10, r.bounds, *r.mask);
    });
    check(doc.can_undo() && !doc.modified() && retas::encode_cel(doc.data) == pixels,
          "mask publication records only selection history");
    doc.undo();
    check(!doc.region_selection.active() && !doc.modified(), "Wand selection undo remains file-clean");
    d = retas::make_document(5, 3);
    d.base.lengths[6] = {1, 0, 144};
    d.base.lengths[8] = {1, 0, 144};
    r = solve(d, {2, 1});
    check(r.solved && count(r) == 9 && !r.mask->test(0, 0) && !r.mask->test(4, 0),
          "seed inside inner frame uses inner-frame work bounds");
    r = solve(d, {0, 1});
    check(r.solved && count(r) == 15, "seed outside inner frame switches to full source offscreen");
    r = solve(d, {-0.5, 1});
    check(r.solved && count(r) == 15, "Wand seed truncation follows __ftol2 instead of Bucket floor");
    auto single = retas::make_document(3, 1);
    single.active_plane()->raster->set_pixel(0, 0, black);
    single.active_plane()->raster->set_pixel(1, 0, black);
    const auto narrow = solve(single, {0, 0});
    check(narrow.solved && narrow.bounds == retas::Rect{0, 0, 1, 1} && count(narrow) == 1,
          "single-row Wand preserves descriptor-reported writeback bounds instead of expanding to all solved bits");
    r = solve(d, {8, 0});
    check(r.handled && !r.solved && !r.mask, "outside source seed publishes no mask");
    r = solve(d, {2, 0}, {}, retas::cleared_selection({20, 0}, {5, 1}));
    check(!r.solved, "disjoint carrier rejects seed without mutating selection");
}
void companions_and_gate() {
    auto d = retas::make_document(5, 3);
    d.layers[0].family = 0x11000800;
    d.active_plane()->family = 0x12100001;
    auto line = *d.active_plane();
    line.family = 0x11110002;
    line.raster = retas::Raster(5, 3);
    for (int y = 0; y < 3; ++y)
        line.raster->set_pixel(2, y, black);
    d.layers[0].planes.push_back(line);
    auto r = solve(d, {0, 1});
    check(r.solved && count(r) == 6, "Wand attaches visible exact-family companion as barrier");
    r = solve(d, {2, 1});
    check(!r.solved, "opaque companion seed fails explicit reference gate");
    d.layers[0].planes[1].common.flags[1] = 0;
    r = solve(d, {0, 1});
    check(count(r) == 15, "hidden companion is not attached");
    d.layers[0].planes[1].common.flags[1] = 1;
    d.layers[0].planes[1].family = 0x11110001;
    r = solve(d, {0, 1});
    check(count(r) == 15, "nearby but different line family is not an implicit Wand reference");
    d.layers[0].family = 0x10040000;
    d.layers[0].planes[1].family = 0x11410001;
    r = solve(d, {0, 1});
    check(count(r) == 6, "second proven owner family attaches its exact shadow companion");
    d.layers[0].common.flags[0] = 1;
    d.active_plane()->common.flags[0] = 1;
    check(retas::can_select_wand(d), "native Wand gate does not inherit drawing busy gate");
    d.layers[0].common.flags[1] = 0;
    check(!retas::can_select_wand_native(d), "invisible owner fails native Wand gate");
    d.layers[0].common.flags[1] = 1;
    d.active_plane()->common.flags[1] = 0;
    check(!retas::can_select_wand_native(d), "invisible current plane fails native Wand gate");
    d.active_plane()->common.flags[1] = 1;
    d.active_plane()->family |= 0x200000;
    check(!retas::can_select_wand_native(d), "plane family 0x200000 bit rejects Wand");
    d.active_plane()->family = 0x21100001;
    check(retas::can_select_wand_native(d) && retas::can_select_wand(d),
          "native vector query admits a helper preparation attempt");
    const auto failed = solve(d, {0, 1});
    check(!failed.handled && !failed.mask,
          "malformed vector owner cannot use an unrelated editable child as its helper");
    d.layers[0].family = 0x40000000;
    check(!retas::can_select_wand_native(d), "owner family 0x40000000 bit rejects Wand");
}
void gap_and_failures() {
    for (int depth : {32, 64}) {
        auto d = retas::make_document(15, 15, depth);
        auto& image = *d.active_plane()->raster;
        for (int x = 3; x <= 11; ++x) {
            if (x != 7)
                image.set_pixel(x, 3, black);
            image.set_pixel(x, 11, black);
        }
        for (int y = 3; y <= 11; ++y) {
            image.set_pixel(3, y, black);
            image.set_pixel(11, y, black);
        }
        auto r = solve(d, {7, 7});
        check(r.solved && r.mask->test(0, 0), "without close-gap the open contour reaches outside");
        retas::SelectWandSettings s;
        s.close_gap_on = 1;
        s.close_gap_px = 3;
        r = solve(d, {7, 7}, s);
        check(r.solved && r.mask->test(7, 7) && !r.mask->test(0, 0) && !r.mask->test(7, 1),
              "nonzero Wand gap uses shared perimeter/closure primitive");
        s.close_gap_mm = 3 * 25.4 / 144;
        const auto metric = retas::solve_selection_wand(d, {}, {7, 7}, s, true);
        check(metric.solved && metric.bounds == r.bounds && count(metric) == count(r),
              "metric Wand distance lowers from document DPI to same radius");
        s.close_gap_on = 0;
        s.close_gap_mm = std::numeric_limits<double>::quiet_NaN();
        s.close_gap_px = 999;
        check(solve(d, {7, 7}, s).solved, "disabled gap fields are not validated or consumed");
        s.color_margin = 255;
        check(!solve(d, {7, 7}, s).handled, "Wand margin rejects 255 even though Bucket supports it");
        std::stop_source stop;
        stop.request_stop();
        r = retas::solve_selection_wand(d, {}, {7, 7}, {}, false, stop.get_token());
        check(r.cancelled && !r.solved && !r.mask, "cancelled solve publishes no partial mask");
        d.active_plane()->raster->tiles.begin()->second = std::make_shared<retas::Bytes>(1);
        r = solve(d, {7, 7});
        check(!r.handled && !r.solved && !r.mask, "malformed source rejects before sampling");
    }
    auto d = retas::make_document(4, 4);
    d.active_plane()->raster->resolution = 72;
    check(retas::can_select_wand_native(d) && retas::can_select_wand(d) && solve(d, {1, 1}).handled,
          "mixed DPI is admitted and only the seed uses the plane-owner scale");
    d = retas::make_document(4, 4);
    auto invalid = retas::cleared_selection({}, {4, 4});
    invalid.mask = std::make_shared<retas::BinaryMask>(3, 3);
    check(!solve(d, {1, 1}, {}, invalid).handled, "mismatched carrier mask dimensions reject atomically");
    check(!solve(d, {std::numeric_limits<double>::quiet_NaN(), 1}).handled,
          "nonfinite seed rejects before coordinate conversion");
}
}  // namespace
int main() {
    try {
        color_and_modes();
        geometry_and_combine();
        companions_and_gate();
        gap_and_failures();
        std::cout << "PASS " << checks << " Wand contracts\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
