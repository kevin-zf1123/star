#include "retas/selection_tools.hpp"
#include "retas/document.hpp"
#include "retas/fill.hpp"
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
const auto ink = retas::Pixel::rgba8(200, 30, 60), hidden = retas::Pixel::rgba8(30, 60, 90, 0),
           white = retas::Pixel::rgba8(255, 255, 255);
void prune_modes() {
    for (int depth : {32, 64})
        for (int source : {0, 1, 2})
            for (int mode : {1, 2, 3}) {
                auto data = retas::make_document(1, 1, depth);
                if (source)
                    data.active_plane()->raster->set_pixel(0, 0, source == 1 ? ink : hidden);
                retas::BinaryMask mask(1, 1);
                mask.set(0, 0);
                retas::Rect bounds{0, 0, 1, 1};
                const bool kept = retas::validate_selection_mask(data, {}, mode, bounds, mask);
                check(
                    kept == (mode == 1 || (mode == 2 ? source != 1 : source == 1)),
                    "one-pixel grid has no edge seed; source-prune modes preserve native missing/opaque/transparent polarity");
                check(mask.test(0, 0) && bounds == retas::Rect{0, 0, 1, 1},
                      "failed validation preserves incoming mask and bounds");
            }
    auto data = retas::make_document(3, 1);
    data.active_plane()->raster->set_pixel(1, 0, ink);
    retas::BinaryMask mask(3, 1);
    mask.set(1, 0);
    const auto original = mask;
    retas::Rect bounds{0, 0, 3, 1};
    check(retas::validate_selection_mask(data, {}, 0, bounds, mask) && mask.test(1, 0),
          "normal selection bypasses source-aware validation");
    check(!retas::validate_selection_mask(data, {}, 1, bounds, mask) && mask.test(1, 0) &&
              bounds == retas::Rect{0, 0, 3, 1},
          "baseline removes a component seeded at an in-bounds clear neighbor and leaves failed input untouched");
    data.active_plane()->raster->tiles.clear();
    bool rejected{};
    try {
        retas::validate_selection_mask(data, {}, 1, bounds, mask);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && mask.test(1, 0),
          "undefined native first-pass absent-block Fast sampling is rejected without rewriting the mask");
}
void companion_and_equality() {
    for (int depth : {32, 64})
        for (int optional : {0, 1, 2})
            for (int mode : {2, 3}) {
                auto data = retas::make_document(1, 1, depth);
                auto& owner = data.layers[0];
                owner.family = 0x11000800;
                owner.planes[0].family = 0x12100001;
                owner.planes.push_back(owner.planes[0]);
                owner.planes[1].family = 0x11110002;
                if (optional)
                    owner.planes[1].raster->set_pixel(0, 0, optional == 1 ? ink : white);
                retas::BinaryMask mask(1, 1);
                mask.set(0, 0);
                retas::Rect bounds{0, 0, 1, 1};
                const bool kept = retas::validate_selection_mask(data, {}, mode, bounds, mask);
                check(
                    kept == (mode == 2 ? optional != 1 : optional == 1),
                    "second pass uses optional block presence and white-key transparency independently of missing primary");
            }
    for (int depth : {32, 64}) {
        auto data = retas::make_document(5, 5, depth);
        data.active_plane()->common.opacity_mode = 5;
        retas::BinaryMask mask(5, 5);
        for (int y = 1; y <= 3; ++y)
            for (int x = 1; x <= 3; ++x) {
                mask.set(x, y);
                data.active_plane()->raster->set_pixel(x, y, white);
            }
        data.active_plane()->raster->set_pixel(2, 2, hidden);
        retas::Rect bounds{1, 1, 3, 3};
        const bool kept = retas::validate_selection_mask(data, {}, 1, bounds, mask);
        check(kept == (depth == 64),
              "primary mode5 unifies white and transparency only for the 32-bit equality branch");
        if (kept)
            check(bounds == retas::Rect{2, 2, 1, 1} && mask.test(2, 2) && !mask.test(1, 1),
                  "64-bit inner transparent pixel has no immutable-original edge seed after the white ring is removed");
    }
    {
        auto data = retas::make_document(5, 5, 64);
        auto& owner = data.layers[0];
        owner.family = 0x11000800;
        owner.planes[0].family = 0x12100001;
        owner.planes.push_back(owner.planes[0]);
        owner.planes[1].family = 0x11110002;
        retas::BinaryMask mask(5, 5);
        for (int y = 1; y <= 3; ++y)
            for (int x = 1; x <= 3; ++x) {
                mask.set(x, y);
                owner.planes[1].raster->set_pixel(x, y, {0x1234, 0x3456, 0x5678, 0xffff});
            }
        owner.planes[1].raster->set_pixel(2, 2, {0x12ff, 0x34fe, 0x56fd, 0xffee});
        retas::Rect bounds{1, 1, 3, 3};
        check(
            !retas::validate_selection_mask(data, {}, 1, bounds, mask),
            "cached companion flood compares only projected high-byte colors and reaches a different-low-byte interior");
    }
    {
        auto data = retas::make_document(3, 1, 64);
        auto& owner = data.layers[0];
        owner.family = 0x11000800;
        owner.planes[0].family = 0x12100001;
        owner.planes.push_back(owner.planes[0]);
        owner.planes[1].family = 0x11110002;
        retas::BinaryMask mask(3, 1);
        for (int x : {0, 2}) {
            mask.set(x, 0);
            owner.planes[0].raster->set_pixel(x, 0, ink);
            owner.planes[1].raster->set_pixel(x, 0, {0xff00, 0xff00, 0xff00, 0xffff});
        }
        retas::Rect bounds{0, 0, 3, 1};
        check(
            !retas::validate_selection_mask(data, {}, 1, bounds, mask),
            "zero-class flood crosses clear pixels when projected-white companion differs from full-depth transparency");
    }
}
void optional_missing_flood() {
    auto data = retas::make_document(258, 1);
    auto& owner = data.layers[0];
    owner.family = 0x11000800;
    owner.planes[0].family = 0x12100001;
    owner.planes.push_back(owner.planes[0]);
    owner.planes[1].family = 0x11110002;
    for (int x : {255, 256})
        owner.planes[0].raster->set_pixel(x, 0, ink);
    owner.planes[1].raster->set_pixel(255, 0, hidden);
    retas::BinaryMask mask(258, 1);
    mask.set(255, 0);
    mask.set(256, 0);
    retas::Rect bounds{255, 0, 2, 1};
    check(
        !retas::validate_selection_mask(data, {}, 1, bounds, mask),
        "primary-route optional transparency accepts a missing neighboring tile and still floods both selected pixels");
    owner.planes[1].raster->set_pixel(255, 0, ink);
    bool rejected{};
    try {
        retas::validate_selection_mask(data, {}, 1, bounds, mask);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && mask.test(255, 0) && mask.test(256, 0),
          "cached-color route still rejects undefined Fast sampling of a missing optional tile");
    owner.planes[1].raster->width = 257;
    rejected = false;
    try {
        retas::validate_selection_mask(data, {}, 2, bounds, mask);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && mask.test(255, 0) && mask.test(256, 0) && bounds == retas::Rect{255, 0, 2, 1},
          "unequal companion dimensions reject before logical pixel reads can replace native block-edge semantics");
}
void geometry_and_failures() {
    auto data = retas::make_document(5, 1);
    data.base.lengths[6] = {1, 0, 144};
    data.base.lengths[8] = {1, 0, 144};
    retas::BinaryMask mask(5, 1);
    for (int x = 0; x < 5; ++x)
        mask.set(x, 0);
    retas::Rect bounds{0, 0, 5, 1};
    check(retas::validate_selection_mask(data, {}, 1, bounds, mask) && bounds == retas::Rect{1, 0, 3, 1} &&
              !mask.test(0, 0) && !mask.test(4, 0),
          "inner-paper side lengths restrict the working domain independently of page dimensions");
    data.base.lengths[6] = {123, 4, 144};
    data.base.lengths[8] = {123, 4, 144};
    mask = retas::BinaryMask(5, 1);
    for (int x = 0; x < 5; ++x)
        mask.set(x, 0);
    bounds = {0, 0, 5, 1};
    check(retas::validate_selection_mask(data, {}, 1, bounds, mask) && bounds == retas::Rect{0, 0, 5, 1},
          "unit4 side lengths evaluate to zero instead of rejecting or cropping the page");
    data.base.lengths[6] = {4, 0, 144};
    data.base.lengths[8] = {0, 0, 144};
    mask.clear();
    mask.set(0, 0);
    mask.set(1, 0);
    bounds = {0, 0, 1, 1};
    check(
        retas::validate_selection_mask(data, {}, 1, bounds, mask) && bounds == retas::Rect{0, 0, 2, 1},
        "nonintersecting inner paper falls back to the primary rectangle and retains source bits in the one-pixel halo");
    data = retas::make_document(32, 24);
    data.layers[0].common.x = 3;
    data.layers[0].common.y = 2;
    data.active_plane()->common.x = 100;
    data.active_plane()->common.y = 100;
    data.active_plane()->raster->set_pixel(9, 8, ink);
    retas::RegionSelection selection = retas::cleared_selection({7, -3}, {32, 24});
    mask = retas::BinaryMask(32, 24);
    for (int y = 12; y <= 14; ++y)
        for (int x = 4; x <= 6; ++x)
            mask.set(x, y);
    bounds = {5, 13, 1, 1};
    check(retas::validate_selection_mask(data, selection, 3, bounds, mask) && bounds == retas::Rect{5, 13, 1, 1} &&
              mask.test(5, 13) && !mask.test(4, 12),
          "validation maps selection carrier through owning layer offset and ignores child metadata origin");
    data.active_plane()->raster->resolution = 72;
    check(
        !retas::validate_selection_mask(data, selection, 3, bounds, mask) && mask.test(5, 13) &&
            bounds == retas::Rect{5, 13, 1, 1},
        "mixed DPI validation retains its native one-bit edge rejection without resampling or mutating a rejected mask");
    bool rejected{};
    data.active_plane()->raster->resolution = 144;
    data.layers[0].family = 0x20000100;
    rejected = false;
    try {
        retas::validate_selection_mask(data, selection, 3, bounds, mask);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && mask.test(5, 13),
          "vector-family embedded validation target is not replaced by an otherwise editable child raster");
}
void large_component() {
    auto data = retas::make_document(512, 512);
    auto& raster = *data.active_plane()->raster;
    retas::BinaryMask mask(512, 512);
    for (int y = 1; y < 511; ++y)
        for (int x = 1; x < 511; ++x) {
            mask.set(x, y);
            raster.set_pixel(x, y, ink);
        }
    retas::Rect bounds{1, 1, 510, 510};
    check(!retas::validate_selection_mask(data, {}, 1, bounds, mask) && mask.test(256, 256) &&
              bounds == retas::Rect{1, 1, 510, 510},
          "span flood removes a large uniform component while failed validation keeps its original input");
    for (int y = 250; y < 258; ++y)
        for (int x = 250; x < 258; ++x)
            raster.set_pixel(x, y, white);
    check(retas::validate_selection_mask(data, {}, 1, bounds, mask) && bounds == retas::Rect{250, 250, 8, 8} &&
              mask.test(250, 250) && mask.test(257, 257) && !mask.test(249, 250),
          "span flood preserves an interior color island with no edge in the immutable incoming mask");
}
void validated_backing() {
    for (int depth : {32, 64}) {
        auto data = retas::make_document(1024, 1, depth);
        data.active_plane()->raster->set_pixel(1, 0, ink);
        data.active_plane()->raster->set_pixel(700, 0, ink);
        retas::BinaryMask mask(1024, 1);
        for (int x = 0; x < 1024; ++x)
            mask.set(x, 0);
        retas::Rect bounds{0, 0, 1024, 1};
        check(retas::validate_selection_mask(data, {}, 3, bounds, mask) && bounds == retas::Rect{1, 0, 700, 1} &&
                  mask.test(1, 0) && mask.test(700, 0) && !mask.test(300, 0),
              "source pruning retains separated ink samples and their global tight result rectangle");
        check(
            mask.block_present(0, 0) && mask.block_present(1, 0) && mask.block_present(2, 0) &&
                !mask.block_present(3, 0),
            "validator replaces all old backing and materializes every block touched by the result rectangle, including an empty middle block");
        mask.materialize_block(3, 0);
        data.active_plane()->raster->tiles.clear();
        const auto prior = bounds;
        bool rejected{};
        try {
            retas::validate_selection_mask(data, {}, 1, bounds, mask);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && bounds == prior && mask.block_present(3, 0) && mask.block_present(1, 0) && mask.test(700, 0),
              "failed validator keeps original present-zero backing outside the requested result range");
    }
}

void combine_validation_order() {
    const auto initial = retas::rectangle_selection({1, 1, 1, 1}, {}, {4, 4});
    retas::BinaryMask mask(4, 4);
    mask.set(1, 1);
    mask.set(3, 3);
    int calls{};
    const retas::SelectionMaskValidator reject = [&](retas::Rect&, retas::BinaryMask& candidate) {
        ++calls;
        candidate.clear();
        return false;
    };
    for (const auto mode :
         {retas::SelectionCombine::Add, retas::SelectionCombine::Subtract, retas::SelectionCombine::Intersect}) {
        const auto result = retas::combine_selection_mask(initial, mode, 4, 4, {1, 1, 1, 1}, mask, reject);
        check(result == initial, "failed non-Replace validation preserves the live selection");
    }
    auto result =
        retas::combine_selection_mask(initial, retas::SelectionCombine::Replace, 4, 4, {1, 1, 1, 1}, mask, reject);
    check(result == retas::cleared_selection({}, {4, 4}), "failed Replace validation clears the staged live surface");
    const auto before = calls;
    retas::combine_selection_mask(retas::full_selection(4, 4), retas::SelectionCombine::Add, 4, 4, {1, 1, 1, 1}, mask,
                                  reject);
    retas::combine_selection_mask({}, retas::SelectionCombine::Subtract, 4, 4, {1, 1, 1, 1}, mask, reject);
    check(calls == before, "full Add and cleared Subtract bypass validation");
    result = retas::combine_selection_mask(retas::full_selection(2, 2, {}, {4, 4}), retas::SelectionCombine::Subtract,
                                           2, 2, {1, 1, 1, 1}, mask, reject);
    check(result.state == retas::SelectionLayerState::FullPlane && result.mask && result.mask->test(3, 3) &&
              result.bounds == retas::Rect{0, 0, 2, 2},
          "failed FullPlane subtraction retains state/bounds but materializes the entire physical carrier");
    bool outside{};
    const retas::SelectionMaskValidator inspect = [&](retas::Rect&, retas::BinaryMask& candidate) {
        outside = candidate.test(3, 3);
        return true;
    };
    retas::combine_selection_mask(initial, retas::SelectionCombine::Replace, 4, 4, {1, 1, 1, 1}, mask, inspect);
    check(!outside, "Replace validates only the source already copied into its admitted rectangle");
    retas::combine_selection_mask(initial, retas::SelectionCombine::Add, 4, 4, {1, 1, 1, 1}, mask, inspect);
    check(outside,
          "Add validation receives the full temporary source including halo bits outside the admitted rectangle");
}
}  // namespace
int main() {
    try {
        prune_modes();
        companion_and_equality();
        optional_missing_flood();
        geometry_and_failures();
        large_component();
        validated_backing();
        combine_validation_order();
        std::cout << checks << " selection tool contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
