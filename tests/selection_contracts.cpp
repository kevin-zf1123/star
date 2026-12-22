#include "retas/selection.hpp"
#include "retas/fill.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/filter_tool_settings.hpp"
#include <bit>
#include "retas/raster_stroke_geometry.hpp"
#include <algorithm>
#include <iostream>
#include <limits>
#include <climits>
#include <stdexcept>
#include <string_view>

namespace {
int checks{};
void check(bool b, const char* message) {
    ++checks;
    if (!b)
        throw std::runtime_error(message);
}
using State = retas::SelectionLayerState;
using Mode = retas::SelectionCombine;
void pixels(const retas::RegionSelection& selection, std::initializer_list<std::string_view> rows) {
    int y{};
    for (const auto row : rows) {
        int x{};
        for (const auto c : row)
            check(selection.contains_local(x++, y) == (c == '#'), "selection matches the native static bit vector");
        ++y;
    }
}
retas::BinaryMask input() {
    retas::BinaryMask b(4, 4);
    b.set(1, 1);
    b.set(2, 1);
    b.set(2, 2);
    return b;
}
void mask_backing() {
    retas::BinaryMask mask(520, 270);
    check(!mask.block_present(0, 0) && !mask.block_present(2, 1), "new one-bit storage starts with absent blocks");
    mask.materialize_block(2, 1);
    check(mask.block_present(2, 1) && mask.extent({0, 0, 520, 270}) == retas::Rect{},
          "present-zero backing is independent of selected-bit extent");
    mask.set(1, 1);
    mask.set(1, 1, false);
    check(mask.block_present(0, 0) && !mask.test(1, 1), "clearing the last bit retains its allocated block");
    const auto snapshot = mask;
    mask.optimize_blocks({1, 1, 1, 1});
    check(!mask.block_present(0, 0) && mask.block_present(2, 1) && snapshot.block_present(0, 0),
          "Optimize releases only request-touched zero blocks and does not mutate a snapshot");
    mask.set(255, 255);
    mask.optimize_blocks({0, 0, 1, 1});
    check(mask.block_present(0, 0) && mask.test(255, 255),
          "Optimize scans the entire logical block and retains ink outside its request");
    mask.set(256, 255);
    mask.release_block(0, 0);
    check(!mask.test(255, 255) && mask.test(256, 255) && mask.block_present(1, 0),
          "releasing one physical block clears its bits without changing the adjacent block");
    auto moved = mask;
    retas::BinaryMask destination;
    destination = std::move(moved);
    check(destination.block_present(2, 1) && destination.block_present(1, 0) && destination.test(256, 255),
          "mask move transfers logical data and present-zero ownership together");
    destination.clear();
    check(!destination.block_present(2, 1) && !destination.block_present(1, 0) && !destination.test(256, 255),
          "clear destroys all one-bit backing");
}

void mask_capture_generation() {
    retas::BinaryMask mask(520, 270);
    auto generation = mask.mutation_generation();
    mask.set(-1, 0);
    mask.set(1, 1, false);
    mask.materialize_block(-1, 0);
    mask.release_block(0, 0);
    mask.clear();
    check(mask.mutation_generation() == generation,
          "out-of-range and already-empty mask operations preserve capture identity");
    mask.set(1, 1);
    check(mask.mutation_generation() > generation && mask.test(1, 1) && mask.block_present(0, 0),
          "selected bit and backing changes advance mask capture identity");
    generation = mask.mutation_generation();
    mask.set(1, 1);
    mask.materialize_block(0, 0);
    check(mask.mutation_generation() == generation, "same bit and present block writes retain capture identity");
    const auto copy = mask;
    mask.set(1, 1, false);
    mask.set(1, 1);
    check(mask.test(1, 1) && mask.mutation_generation() > generation && copy.test(1, 1),
          "bit ABA is observable even when complete logical data returns to its captured value");
    generation = mask.mutation_generation();
    mask.materialize_block(2, 1);
    mask.optimize_blocks({512, 256, 8, 14});
    check(mask.mutation_generation() > generation && !mask.block_present(2, 1),
          "allocated-zero block ABA is observable to capture guards");
    generation = mask.mutation_generation();
    mask = copy;
    check(mask.mutation_generation() > generation && mask.test(1, 1),
          "same-valued copy replacement advances target identity independently of source");
    generation = mask.mutation_generation();
    mask = mask;
    check(mask.mutation_generation() == generation, "self copy assignment preserves capture identity");
    retas::BinaryMask moved(mask);
    const auto moved_generation = moved.mutation_generation();
    retas::BinaryMask destination(1, 1);
    const auto destination_generation = destination.mutation_generation();
    destination = std::move(moved);
    check(destination.mutation_generation() > destination_generation && destination.test(1, 1) &&
              moved.mutation_generation() > moved_generation,
          "move replacement updates both object identities");
    check(moved.width() == 0 && moved.height() == 0 && !moved.test(0, 0) && !moved.block_present(0, 0),
          "moved-from mask remains safely empty");
    generation = destination.mutation_generation();
    destination.clear();
    check(destination.mutation_generation() > generation && !destination.test(1, 1) && !destination.block_present(0, 0),
          "clear invalidates an existing mask capture");
    generation = destination.mutation_generation();
    destination.clear();
    check(destination.mutation_generation() == generation, "clearing an empty mask preserves identity");
}

void combinations() {
    const auto a = retas::rectangle_selection({0, 0, 2, 3});
    const auto b = input();
    const retas::Rect request{1, 0, 3, 4};
    const auto combine = [&](Mode mode, const retas::RegionSelection& previous) {
        return retas::combine_selection_mask(previous, mode, 4, 4, request, b);
    };
    auto s = combine(Mode::Replace, a);
    pixels(s, {"....", ".##.", "..#.", "...."});
    check(s.state == State::Mask && s.bounds == request,
          "Replace preserves clipped request bbox rather than tightening to painted bits");
    s = combine(Mode::Add, a);
    pixels(s, {"##..", "###.", "###.", "...."});
    check(s.state == State::Mask && s.bounds == retas::Rect{0, 0, 4, 4}, "Add keeps the union of stored bounds");
    s = combine(Mode::Subtract, a);
    pixels(s, {"##..", "#...", "##..", "...."});
    check(s.bounds == retas::Rect{0, 0, 2, 3}, "Subtract derives the remaining extent");
    s = combine(Mode::Intersect, a);
    pixels(s, {"....", ".#..", "....", "...."});
    check(s.bounds == retas::Rect{1, 1, 1, 1}, "Intersect tightens to surviving pixels");
    s = combine(Mode::Subtract, retas::full_selection(4, 4));
    pixels(s, {"####", "#..#", "##.#", "####"});
    check(s.state == State::Mask && s.bounds == retas::Rect{0, 0, 4, 4},
          "state1 Subtract materializes Full minus incoming");
    const auto full = retas::full_selection(4, 4);
    check(combine(Mode::Add, full) == full, "Add on full selection keeps state1 and backing identity");
    check(combine(Mode::Subtract, {}) == retas::RegionSelection{}, "Subtract on cleared selection is a stateful no-op");
    for (const auto& previous : {retas::RegionSelection{}, full}) {
        s = combine(Mode::Intersect, previous);
        pixels(s, {"....", ".##.", "..#.", "...."});
        check(s.state == State::Mask && s.bounds == request,
              "Intersect from cleared/full selection uses the Replace fallback");
    }
    s = retas::combine_selection_mask({}, Mode::Replace, 4, 4, {-10, -10, 12, 12}, b);
    pixels(s, {"....", ".#..", "....", "...."});
    check(s.bounds == retas::Rect{0, 0, 2, 2}, "request clipping happens before copying source bits");
    auto translated = a;
    translated.origin = {7, -2};
    check(translated.contains_document(8, 0) && !translated.contains_document(6, 0) &&
              translated.document_bounds() == retas::Rect{7, -2, 2, 3},
          "mask coordinates and saved selection-owner point are distinct");
    for (const auto mode : {Mode::Replace, Mode::Add, Mode::Subtract, Mode::Intersect}) {
        s = retas::combine_selection_mask(a, mode, 4, 4, {8, 8, 1, 1}, b);
        check(s == (mode == Mode::Replace || mode == Mode::Intersect ? retas::cleared_selection({}, {4, 4}) : a),
              "empty clip clears only Replace and Intersect while retaining carrier dimensions");
        const auto offset = retas::combine_selection_mask(translated, mode, 4, 4, {0, 0, 4, 4}, b);
        check(offset == (mode == Mode::Replace || mode == Mode::Intersect ? retas::cleared_selection({}, {4, 4})
                                                                          : translated),
              "translated page admission, not storage bounds alone, determines an empty operation");
    }
    check(retas::rectangle_selection({2, 3, 0, 0}, {7, -2}).document_bounds() == retas::Rect{9, 1, 0, 0},
          "empty stored bounds retain their representable translated point");
}
void empty_masks_and_snapshots() {
    const retas::BinaryMask empty(4, 4);
    const retas::Rect request{1, 1, 2, 2};
    auto s = retas::combine_selection_mask({}, Mode::Replace, 4, 4, request, empty);
    check(s.state == State::Mask && s.bounds == request && s.mask,
          "valid empty source still creates state3 and nonempty bounds");
    pixels(s, {"....", "....", "....", "...."});
    const auto snapshot = s;
    auto next = retas::combine_selection_mask(s, Mode::Add, 4, 4, {0, 0, 4, 4}, input());
    pixels(snapshot, {"....", "....", "....", "...."});
    pixels(next, {"....", ".##.", "..#.", "...."});
    check(snapshot.mask != next.mask, "new selection does not mutate a shared snapshot backing");
    s = retas::combine_selection_mask(snapshot, Mode::Subtract, 4, 4, request, empty);
    check(s.state == State::Cleared && !s.mask, "Subtract tightens an already empty state3 to cleared");
    s = retas::combine_selection_mask(retas::rectangle_selection({0, 0, 1, 1}), Mode::Add, 4, 4, request, empty);
    check(s.state == State::Mask && s.bounds == retas::Rect{0, 0, 3, 3} && s.contains_local(0, 0) &&
              !s.contains_local(2, 2),
          "empty Add expands stored bounds without selecting those pixels");
    for (const auto& previous : {retas::RegionSelection{}, retas::full_selection(4, 4)}) {
        s = retas::combine_selection_mask(previous, Mode::Intersect, 4, 4, request, empty);
        check(s.state == State::Mask && s.bounds == request,
              "empty Intersect source still preserves Replace fallback state/bounds");
    }
    bool rejected{};
    try {
        retas::combine_selection_mask({}, Mode::Replace, 4, 5, request, empty);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "mismatched mask dimensions reject before selection publication");
    rejected = false;
    try {
        retas::combine_selection_mask({}, Mode::Replace, INT_MAX, 1, request, empty);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "a page outside the raw coordinate range cannot supply a selection");
}
void translated_carrier_combinations() {
    const retas::BinaryMask empty(6, 4);
    auto current = retas::cleared_selection({2, 0}, {6, 4});
    auto next = retas::combine_selection_mask(current, Mode::Replace, 4, 4, {-2, 1, 2, 2}, empty);
    check(next.state == State::Mask && next.bounds == retas::Rect{-2, 1, 2, 2} && next.origin == current.origin &&
              next.carrier_size == current.carrier_size && next.mask->extent({0, 0, 6, 4}) == retas::Rect{},
          "page-admitted negative local bounds survive Replace even with no physical bits");
    auto bits = std::make_shared<retas::BinaryMask>(6, 4);
    bits->set(4, 1);
    current = {State::Mask, {4, 1, 1, 1}, {2, 0}, bits, {6, 4}};
    next = retas::combine_selection_mask(current, Mode::Add, 4, 4, {-2, 1, 2, 2}, empty);
    check(next.bounds == retas::Rect{-2, 1, 7, 2} && next.contains_local(4, 1) &&
              next.carrier_size == current.carrier_size,
          "Add preserves existing storage bits and unions admitted bounds outside storage");
    retas::BinaryMask right(6, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 2; x < 6; ++x)
            right.set(x, y);
    current = retas::full_selection(6, 4, {-2, 0});
    next = retas::combine_selection_mask(current, Mode::Subtract, 4, 4, {2, 0, 4, 4}, right);
    check(next.state == State::Mask && next.bounds == retas::Rect{0, 0, 2, 4} && next.origin == current.origin &&
              next.carrier_size == current.carrier_size,
          "full-state Subtract materializes the entire carrier rather than only the page intersection");
    pixels(next, {"##....", "##....", "##....", "##...."});
    bits = std::make_shared<retas::BinaryMask>(6, 4);
    bits->set(2, 1);
    current = {State::Mask, {2, 1, 1, 1}, {-2, 0}, bits, {6, 4}};
    next = retas::combine_selection_mask(current, Mode::Subtract, 4, 4, {2, 1, 1, 1}, *bits);
    check(next == retas::cleared_selection({}, {6, 4}),
          "empty subtraction clears origin/state/bounds without resizing the physical carrier");
    current = retas::cleared_selection({-2, 0}, {6, 4});
    next = retas::combine_selection_mask(current, Mode::Intersect, 4, 4, {1, 1, 3, 2}, empty);
    check(next.state == State::Mask && next.bounds == retas::Rect{2, 1, 2, 2} && next.origin == current.origin &&
              !next.mask->test(2, 1),
          "cleared Intersect uses Replace with page-clipped bounds even for an empty source");
    bits = std::make_shared<retas::BinaryMask>(6, 4);
    bits->set(0, 1);
    current = {State::Mask, {0, 1, 1, 1}, {-2, 0}, bits, {6, 4}};
    next = retas::combine_selection_mask(current, Mode::Intersect, 4, 4, {0, 0, 3, 3}, *bits);
    check(next.contains_local(0, 1) && next.bounds == current.bounds && next.origin == current.origin,
          "materialized Intersect reads full source within old bounds once request admission succeeds");
    next = retas::combine_selection_mask(current, Mode::Intersect, 4, 4, {0, 0, 1, 1}, *bits);
    check(next == retas::cleared_selection({}, {6, 4}),
          "empty page admission still clears materialized Intersect and retains the expanded carrier");
    retas::Document document(retas::make_document(4, 4));
    document.set_region_selection(retas::rectangle_selection({4, 0, 2, 4}, {-2, 0}, {6, 4}));
    const auto& layer = document.data.layers[0];
    const auto coverage =
        retas::raster_selection(document, layer, *layer.planes[0].raster, retas::RasterSelectionSource::BackingSurface);
    check(coverage && coverage->contains(2, 1) && coverage->contains(3, 1),
          "state2 physical coverage uses carrier dimensions after expansion");
}
void carrier_moves() {
    const auto clipped = retas::rectangle_selection({-2, 0, 4, 4}, {}, {4, 4});
    auto moved = retas::move_selection(clipped, 4, 4, 1, 0);
    check(moved.origin == std::array<int, 2>{-255, 0} && moved.carrier_size == std::array<int, 2>{260, 4} &&
              moved.bounds == retas::Rect{254, 0, 4, 4} && moved.mask,
          "rightward move adds a tile of left padding while preserving document bounds");
    check(
        !moved.mask->test(255, 1) && moved.mask->test(256, 1) && moved.mask->test(257, 1) && !moved.mask->test(258, 1),
        "expanded rectangle backing preserves old physical clipping instead of synthesizing formerly out-of-storage pixels");
    const auto storage = moved.mask;
    moved = retas::move_selection(moved, 4, 4, -1, 0);
    check(moved.mask == storage && moved.carrier_size == std::array<int, 2>{260, 4} &&
              moved.document_bounds() == clipped.bounds,
          "movement within retained page coverage reuses immutable backing without shrinking the carrier");
    moved = retas::move_selection(clipped, 4, 4, -1, -2);
    check(moved.origin == std::array<int, 2>{-1, -2} && moved.carrier_size == std::array<int, 2>{6, 7},
          "right and bottom deficits include the native extra pixel without tile rounding");
    moved = retas::move_selection(clipped, 4, 4, 20, 0);
    check(moved.origin == std::array<int, 2>{20, 0} && moved.carrier_size == std::array<int, 2>{9, 9},
          "disjoint carrier uses the native empty-intersection expansion rule");
    const auto wide = retas::rectangle_selection({0, 0, 1, 1}, {}, {100000, 1});
    auto padded = retas::move_selection(wide, 4, 1, 1, 0);
    check(padded.carrier_size == std::array<int, 2>{100256, 1} && padded.contains_document(1, 0) && !wide.mask,
          "a wide selection retains its original physical bit during left padding");
    bool rejected{};
    try {
        retas::move_selection(retas::rectangle_selection({0, 0, 1, 1}, {}, {retas::capacity::extent, 1}), 4, 1, 1, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && clipped.mask == nullptr, "carrier padding outside raw coordinates fails before allocation");
    rejected = false;
    try {
        retas::move_selection(clipped, 4, 4, std::numeric_limits<int>::max(), 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "extreme movement rejects overflowing physical endpoints");
}
void selection_backing_transitions() {
    const int width = 768, height = 512;
    retas::BinaryMask absent(width, height);
    auto source = absent;
    source.materialize_block(1, 0);
    source.set(520, 20);
    const auto full = retas::combine_selection_mask({}, Mode::Replace, width, height, {0, 0, width, height}, source);
    check(!full.mask->block_present(0, 0) && full.mask->block_present(1, 0) && full.mask->block_present(2, 0),
          "exact full Replace copies absent, present-zero and present-live topology");

    const retas::BinaryMask edge_absent(520, 270);
    auto page_clipped = retas::combine_selection_mask({}, Mode::Replace, 520, 270, {-1, -1, 522, 272}, edge_absent);
    check(
        !page_clipped.mask->block_present(2, 1),
        "page admission precedes CopyAll: an oversized tool request admitted as the exact carrier may preserve all absence");
    page_clipped = retas::combine_selection_mask(retas::cleared_selection({}, {520, 270}), Mode::Replace, 522, 272,
                                                 {0, 0, 522, 272}, edge_absent);
    check(!page_clipped.mask->block_present(0, 0) && page_clipped.mask->block_present(2, 0) &&
              page_clipped.mask->block_present(0, 1),
          "storage clipping after page admission does not turn a general Copy into CopyAll");
    retas::BinaryMask polygon(width, height);
    const std::vector<retas::MaskPoint> points{{0, 0}, {300, 0}, {300, 260}, {520, 260}, {520, 300}, {0, 300}};
    retas::mask_polygon(polygon, points, 1000, retas::PolygonEdgeMode::HalfOpen);
    const auto lasso = retas::combine_selection_mask({}, Mode::Replace, width, height, {0, 0, 521, 301}, polygon);
    check(
        !polygon.block_present(2, 0) && lasso.mask->block_present(2, 0) &&
            lasso.mask->extent({512, 0, 256, 256}) == retas::Rect{} && lasso.mask->test(515, 280),
        "lasso polygon followed by native partial Copy creates a present-zero block inside the concave bounding rectangle");
    auto replaced = retas::combine_selection_mask({}, Mode::Replace, width, height, {0, 0, 512, 300}, absent);
    check(!replaced.mask->block_present(0, 0) && !replaced.mask->block_present(1, 0) &&
              replaced.mask->block_present(0, 1) && replaced.mask->block_present(1, 1),
          "partial missing one-bit copy allocates zero edge blocks while full missing blocks stay absent");
    replaced = retas::combine_selection_mask({}, Mode::Replace, width, height, {0, 0, 512, 256}, source);
    check(!replaced.mask->block_present(0, 0) && replaced.mask->block_present(1, 0) &&
              replaced.mask->extent({0, 0, width, height}) == retas::Rect{},
          "a present-zero source block survives full-block Replace without optimization");
    auto added = retas::combine_selection_mask(replaced, Mode::Add, width, height, {0, 0, 256, 256}, absent);
    check(!added.mask->block_present(0, 0) && added.mask->block_present(1, 0),
          "Add with missing source backing neither allocates nor optimizes destination blocks");
    auto zero = absent;
    zero.materialize_block(0, 0);
    added = retas::combine_selection_mask(replaced, Mode::Add, width, height, {0, 0, 256, 256}, zero);
    check(added.mask->block_present(0, 0) && added.mask->block_present(1, 0),
          "Add materializes the destination for a present-zero source block even when no selected bit changes");
    auto storage = std::make_shared<retas::BinaryMask>(*added.mask);
    storage->set(520, 20);
    retas::RegionSelection stray{State::Mask, {0, 0, 10, 10}, {}, storage, {width, height}};
    auto subtracted = retas::combine_selection_mask(stray, Mode::Subtract, width, height, {0, 0, 10, 10}, absent);
    check(
        !subtracted.mask->block_present(0, 0) && subtracted.mask->block_present(1, 0) &&
            subtracted.contains_local(520, 20) && subtracted.bounds == retas::Rect{520, 20, 1, 1},
        "Subtract optimizes touched zero blocks, retains untouched backing and derives bounds from stray bits across the whole carrier");
    auto intersected = retas::combine_selection_mask(stray, Mode::Intersect, width, height, {700, 400, 1, 1}, absent);
    check(
        !intersected.mask->block_present(0, 0) && intersected.mask->block_present(1, 0) &&
            intersected.contains_local(520, 20) && intersected.bounds == retas::Rect{520, 20, 1, 1},
        "Intersect only clears/optimizes old bounds while physical bits outside old bounds survive into the global extent");
    auto all_zero = std::make_shared<retas::BinaryMask>(*added.mask);
    stray.mask = all_zero;
    subtracted = retas::combine_selection_mask(stray, Mode::Subtract, width, height, {0, 0, 10, 10}, absent);
    check(!subtracted.active() && !subtracted.mask,
          "no remaining bits clears all backing, including untouched present-zero blocks");
    auto edge = std::make_shared<retas::BinaryMask>(260, 260);
    edge->materialize_block(1, 1);
    const retas::RegionSelection original{State::Mask, {256, 256, 4, 4}, {}, edge, {260, 260}};
    auto moved = retas::move_selection(original, 260, 260, 1, 1);
    check(moved.mask->block_present(2, 2) && !moved.mask->block_present(1, 1) && !moved.mask->block_present(0, 0) &&
              moved.mask->extent({0, 0, moved.carrier_size[0], moved.carrier_size[1]}) == retas::Rect{},
          "carrier growth shifts present-zero block ownership by complete tiles and leaves new slots absent");
    retas::Document document(retas::make_document(width, height));
    document.set_region_selection(replaced);
    document.select_region(added, "topology-only Add");
    document.undo();
    check(!document.region_selection.mask->block_present(0, 0) && document.region_selection.mask->block_present(1, 0) &&
              !document.modified(),
          "selection Undo restores absent versus present-zero topology without content dirty");
    document.redo();
    check(document.region_selection.mask->block_present(0, 0) && document.region_selection.mask->block_present(1, 0) &&
              !document.modified(),
          "selection Redo restores a topology-only change with identical logical bits");
}

void polygon_edges() {
    using retas::MaskPoint;
    using retas::PolygonEdgeMode;
    for (bool reverse : {false, true}) {
        std::vector<MaskPoint> points{{1, 1}, {4, 1}, {4, 4}, {1, 4}};
        if (reverse)
            std::reverse(points.begin(), points.end());
        retas::BinaryMask mask(6, 6);
        const auto bounds = retas::mask_polygon(mask, points, 100, PolygonEdgeMode::HalfOpen);
        check(bounds == retas::Rect{1, 1, 3, 3},
              "flag0 rectangle excludes right and bottom edges regardless of winding");
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 6; ++x)
                check(mask.test(x, y) == (x >= 1 && x < 4 && y >= 1 && y < 4), "flag0 rectangle static coverage");
    }
    retas::BinaryMask triangle(6, 6);
    std::vector<MaskPoint> points{{0, 0}, {4, 0}, {0, 4}};
    retas::mask_polygon(triangle, points, 100, PolygonEdgeMode::HalfOpen);
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 6; ++x)
            check(triangle.test(x, y) == (x + y < 4), "flag0 static right-triangle rows have widths 4,3,2,1");
    retas::BinaryMask inclusive(6, 6);
    points = {{1, 1}, {4, 1}, {4, 4}, {1, 4}};
    retas::mask_polygon(inclusive, points);
    check(inclusive.test(4, 4) && inclusive.test(4, 2),
          "existing flag1 filter rasterizer retains horizontal replay and inclusive right endpoints");
    retas::BinaryMask outside(6, 6);
    points = {{-6, 1}, {0, 1}, {0, 4}, {-6, 4}};
    check(retas::mask_polygon(outside, points, 100, PolygonEdgeMode::HalfOpen) == retas::Rect{},
          "exclusive right=0 safely writes nothing outside the image");
}
void projection() {
    using retas::Rect;
    auto source = retas::combine_selection_mask({}, Mode::Replace, 4, 4, {0, 0, 4, 4}, input());
    source.origin = {7, -3};
    const auto projected = retas::project_selection(source, {5, -4}, 8, 6);
    check(projected && projected->bounds() == Rect{2, 1, 4, 4},
          "mask bounds project from selection-owner to target-owner coordinates");
    check(projected->extent({0, 0, 8, 6}) == Rect{3, 2, 2, 2} && projected->extent({2, 2, 2, 1}) == Rect{3, 2, 1, 1},
          "translated extent follows actual selected bits inside the requested rectangle");
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 8; ++x)
            check(projected->contains(x, y) == ((y == 2 && (x == 3 || x == 4)) || (x == 4 && y == 3)),
                  "coverage reads the translated source mask instead of its rectangular bbox");
    source.mask.reset();
    check(projected->contains(3, 2), "projected coverage owns its immutable mask after the live selection changes");
    check(!retas::project_selection({}, {}, 4, 4), "cleared state lowers to absent coverage");
    const auto empty = retas::project_selection(source, {5, -4}, 8, 6);
    check(empty && !empty->contains(3, 2), "state3 with no backing cannot become a solid rectangle");
    const auto extreme =
        retas::project_selection(retas::rectangle_selection({0, 0, 4, 4}, {std::numeric_limits<int>::max(), 0}),
                                 {std::numeric_limits<int>::min(), 0}, 4, 4);
    check(extreme && extreme->bounds().width == 0 && !extreme->contains(0, 0),
          "extreme owner deltas clip without signed overflow");
    const auto full = retas::full_selection(4, 4);
    check(full.contains_local(-50, 100) && full.contains_document(100, -50),
          "native state1 point hit is unrestricted before bounds checks");
    retas::Document doc(retas::make_document(4, 4));
    doc.set_region_selection(retas::rectangle_selection({-2, 0, 4, 4}, {2, 0}));
    const auto& layer = doc.data.layers[0];
    const auto& raster = *layer.planes[0].raster;
    const auto bucket = retas::raster_selection(doc, layer, raster);
    const auto backing = retas::raster_selection(doc, layer, raster, retas::RasterSelectionSource::BackingSurface);
    check(bucket && backing && bucket->contains(0, 1) && !backing->contains(0, 1) && backing->contains(2, 1),
          "state2 stored bounds and clipped backing differ for a translated negative-local rectangle");
    auto mixed = raster;
    mixed.resolution = 72;
    bool rejected{};
    try {
        retas::raster_selection(doc, layer, mixed);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "mixed-resolution selection projection rejects before editing");
    retas::BinaryMask words(70, 3);
    for (const auto p : {retas::MaskPoint{0, 0}, {31, 0}, {32, 1}, {63, 2}, {69, 2}})
        words.set(p.x, p.y);
    check(words.extent({1, 0, 68, 3}) == Rect{31, 0, 33, 3}, "mask extent clips partial first and last words");
    check(words.extent({32, 1, 32, 2}) == Rect{32, 1, 32, 2} && words.extent({33, 0, 30, 3}) == Rect{},
          "word-aligned and empty regions preserve half-open endpoints");
    check(words.extent({64, 2, std::numeric_limits<int>::max(), 1}) == Rect{69, 2, 1, 1} &&
              words.extent({-100, -100, 132, 103}) == Rect{0, 0, 32, 1},
          "extent clips extreme and negative bounds before scanning storage");
}
void native_mask_window() {
    auto bits = std::make_shared<retas::BinaryMask>(6, 4);
    bits->set(2, 1);
    retas::RegionSelection stored{State::Mask, {-2, -1, 10, 6}, {4, 3}, bits, {6, 4}};
    const auto projected = retas::project_selection(stored, {1, 1}, 20, 20);
    check(projected && projected->bounds() == retas::Rect{1, 1, 10, 6} && projected->has_materialized_mask(),
          "native cleanup retains stored bounds and a translated physical carrier");
    check(projected->native_mask_contains(5, 3) && projected->contains(5, 3),
          "selected source bit survives both coverage predicates");
    check(!projected->native_mask_contains(4, 3) && !projected->contains(4, 3),
          "zero source bit clears native coverage inside the carrier");
    for (const auto p : {retas::MaskPoint{2, 3}, {9, 3}, {5, 1}, {5, 6}, {1, 1}, {10, 6}})
        check(projected->native_mask_contains(p.x, p.y) && !projected->contains(p.x, p.y),
              "native mask cleanup leaves points outside the physical source carrier unvisited");
    for (const auto p : {retas::MaskPoint{0, 3}, {11, 3}, {5, 0}, {5, 7}})
        check(!projected->native_mask_contains(p.x, p.y),
              "stored half-open bounds still restrict native carrier cleanup");
    stored.mask.reset();
    const auto missing = retas::project_selection(stored, {1, 1}, 20, 20);
    check(missing && !missing->has_materialized_mask() && !missing->native_mask_contains(5, 3) &&
              !missing->native_mask_contains(1, 1),
          "missing masked backing is detectable rather than treated as an unvisited carrier");
    stored.state = State::Rectangle;
    const auto rectangle = retas::project_selection(stored, {1, 1}, 20, 20);
    check(rectangle && rectangle->has_materialized_mask() && rectangle->native_mask_contains(1, 1) &&
              rectangle->native_mask_contains(10, 6) && !rectangle->native_mask_contains(11, 6),
          "rectangle cleanup needs no bitmap and preserves its half-open coverage");
}
void history() {
    retas::Document d(retas::make_document(4, 4));
    const auto bytes = retas::encode_cel(d.data);
    const auto a = retas::rectangle_selection({0, 0, 2, 3}, {}, {4, 4});
    const auto b = retas::combine_selection_mask({}, Mode::Replace, 4, 4, {0, 0, 4, 4}, input());
    d.set_region_selection(a);
    d.select_region(b, "选择");
    check(!d.modified() && d.can_undo() && !d.can_redo(), "selection has undo without changing file-dirty revision");
    check(retas::encode_cel(d.data) == bytes, "selection backing and history are not serialized into CEL");
    const auto red = retas::Pixel::rgba8(255, 0, 0);
    d.transact(
        "paint", [&](auto& data) { data.active_plane()->raster->set_pixel(0, 0, red); },
        retas::HistorySelection::PreserveCurrent);
    auto late = retas::rectangle_selection({2, 2, 1, 1}, {3, -4}, {4, 4});
    d.set_region_selection(late);
    d.data.layers[0].common.flags[2] = 7;
    d.undo();
    check(d.region_selection == late && !d.modified() && !d.data.active_plane()->raster->pixel(0, 0).a,
          "raster undo preserves the current runtime selection");
    d.undo();
    check(d.region_selection == a && !d.modified() && d.data.layers[0].common.flags[2] == 7,
          "selection undo changes neither pixels nor current layer markers");
    d.set_region_selection(retas::full_selection(4, 4));
    d.redo();
    check(d.region_selection == late,
          "first undo lazily captures opposite state and redo restores it instead of a later live replacement");
    d.redo();
    check(d.region_selection == late && d.modified() && d.data.active_plane()->raster->pixel(0, 0) == red,
          "raster redo restores pixels while preserving live selection");
    retas::Document normalized(retas::make_document(4, 4));
    auto abnormal = retas::cleared_selection({9, 8});
    abnormal.bounds = {1, 1, 1, 1};
    normalized.set_region_selection(abnormal);
    normalized.select_region(b, "select");
    normalized.undo();
    check(normalized.region_selection == retas::cleared_selection({}, {4, 4}),
          "saved state0 replay canonicalizes point, mask and bounds while retaining live carrier dimensions");
    auto indicated = b;
    indicated.state = State::VectorIndicated;
    indicated.origin = {3, 7};
    normalized.set_region_selection(indicated);
    normalized.select_region({}, "clear");
    normalized.undo();
    indicated.state = State::Mask;
    check(normalized.region_selection == indicated,
          "state4 snapshot replays as state3 while preserving mask, bounds and point");
    retas::Document expanded(retas::make_document(4, 4));
    expanded.set_region_selection(retas::cleared_selection({9, 8}, {6, 4}));
    auto big_mask = std::make_shared<retas::BinaryMask>(10, 4);
    big_mask->set(2, 1);
    const retas::RegionSelection big{State::Mask, {2, 1, 1, 1}, {-2, 0}, big_mask, {10, 4}};
    expanded.select_region(big, "expanded selection");
    expanded.undo();
    check(expanded.region_selection == retas::cleared_selection({}, {10, 4}),
          "state0 history has no backing snapshot and preserves live expanded dimensions during undo");
    expanded.redo();
    check(expanded.region_selection == big, "redo restores the lazily captured expanded mask and dimensions");
    const auto small = retas::rectangle_selection({1, 1, 2, 2}, {1, 0}, {6, 4});
    expanded.set_region_selection(small);
    expanded.select_region(big, "replace size");
    expanded.undo();
    auto saved_small = small;
    saved_small.carrier_dpi = 144;
    check(
        expanded.region_selection == saved_small,
        "nonzero selection history rebuilds saved carrier size with captured actual DPI independently of selected bounds");
    expanded.redo();
    auto saved_big = big;
    saved_big.carrier_dpi = 144;
    check(expanded.region_selection == saved_big && !expanded.modified(),
          "expanded selection redo restores its physical backing and captured DPI without file dirty");
    auto staged = d;
    d.set_region_selection(b);
    staged.adopt_current_runtime(d);
    check(staged.region_selection == b && staged.region_selection_generation() == d.region_selection_generation(),
          "staged document publication adopts the latest selection runtime");
    auto other = normalized;
    const auto prior = staged.region_selection;
    staged.swap_runtime(other);
    check(other.region_selection == prior && staged.region_selection == normalized.region_selection,
          "noexcept runtime handoff transfers selection with other session objects");
}
void stylos_range_stamps() {
    using namespace retas;
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        FilterToolRangeSettings setting;
        setting.pen_width_mm = std::bit_cast<double>(0x3ff451eb7792c5f9ull);
        for (int zoom : {4096, 2048}) {
            setting.sync_view_scale = zoom != 4096;
            BinaryMask footprint(64, 64);
            StylosRangeBrush metric({32, 32}, 1, setting, true, 120, zoom, platform);
            const int diameter = (zoom == 4096 ? 6 : 12) - (platform == StylosInputPlatform::Win32 ? 1 : 0);
            check(metric.append(footprint, {32, 32}, 1, true) ==
                      Rect{32 - diameter / 2, 32 - diameter / 2, diameter, diameter},
                  "metric range stamp uses the host radius store before view synchronization");
        }
        BinaryMask cropped(5, 7);
        StylosRangeBrush wide({2, 3}, 1, 200000.f, false, platform);
        check(wide.append(cropped, {2, 3}, 1, true) == Rect{0, 0, 5, 7} && cropped.test(0, 0) && cropped.test(4, 6),
              "large range stamps clip to the actual mask");
        bool overflow = false;
        try {
            StylosRangeBrush invalid({0, 0}, 1, 1073741824.f, false, platform);
        } catch (const std::invalid_argument&) {
            overflow = true;
        }
        check(overflow, "range diameter must fit the signed scanline primitive");
        StylosRangeBrush outside({10000000, 3}, 1, 1.f, false, platform);
        check(outside.append(cropped, {10000000, 3}, 1, true) == Rect{},
              "representable off-canvas point has no damage");
        BinaryMask mask(32, 32);
        StylosRangeBrush brush({10.9375, 10.9375}, 1, 1.5f, false, platform);
        check(mask.extent({0, 0, 32, 32}).width == 0, "press only seeds the Stylos range brush");
        const auto d = brush.append(mask, {14.9375, 10.9375}, 1, false);
        brush.append(mask, {14.9375, 10.9375}, 1, true);
        check(d == Rect{9, 9, 7, 3}, "3px range emits integer stamp boxes before work-box inflation");
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const bool set = y == 10 ? (x >= 9 && x <= 15) : ((y == 9 || y == 11) && x >= 10 && x <= 14);
                check(mask.test(x, y) == set, "3px range must produce exactly 17 native mask bits");
            }
        for (bool pressure : {false, true}) {
            BinaryMask click(32, 32);
            StylosRangeBrush tap({10, 10}, .5, 3.f, pressure, platform);
            const auto box = tap.append(click, {10, 10}, .1, true);
            check(box == (pressure ? Rect{9, 9, 3, 3} : Rect{7, 7, 6, 6}),
                  "stationary release uses the down pressure for its first stamp");
            BinaryMask tail(32, 32), expected(32, 32);
            StylosRangeBrush stroke({10, 10}, .5, 3.f, pressure, platform);
            stroke.append(tail, {14, 10}, .2, true);
            const std::array<int, 5> diameters = pressure ? std::array{3, 3, 4, 5, 6} : std::array{6, 4, 3, 1, 1};
            for (int i = 0; i < 5; ++i) {
                const int d = diameters[i], left = 10 + i - d / 2, top = 10 - d / 2;
                for (int y = 0; y < d; ++y) {
                    const auto span = raster_stroke_detail::circle_span(left, d, y);
                    for (int x = span[0]; x <= span[1]; ++x)
                        expected.set(x, top + y);
                }
            }
            for (int y = 5; y < 16; ++y)
                for (int x = 5; x < 21; ++x)
                    check(tail.test(x, y) == expected.test(x, y),
                          "range release uses the tool pressure setting instead of the event pressure");
        }
    }
}
}  // namespace
int main() {
    try {
        stylos_range_stamps();
        mask_backing();
        mask_capture_generation();
        combinations();
        empty_masks_and_snapshots();
        translated_carrier_combinations();
        carrier_moves();
        selection_backing_transitions();
        polygon_edges();
        projection();
        native_mask_window();
        history();
        std::cout << checks << " selection contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
