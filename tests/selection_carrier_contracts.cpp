#include "retas/document.hpp"
#include "retas/fill.hpp"
#include "retas/floating.hpp"
#include "retas/floating_transform.hpp"
#include <cmath>
#include <iostream>
#include <limits>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void reject(F operation, const char* message) {
    bool rejected{};
    try {
        operation();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
RegionSelection marked(std::array<int, 2> size, double dpi) {
    auto mask = std::make_shared<BinaryMask>(size[0], size[1]);
    mask->set(1, 2);
    mask->materialize_block(0, 0);
    RegionSelection s{SelectionLayerState::VectorIndicated,
                      {1, 2, 2, 3},
                      {3, -2},
                      mask,
                      size,
                      std::make_shared<Layer>(),
                      {9, 11},
                      0x123};
    s.carrier_dpi = dpi;
    return s;
}
Document raster(int depth) {
    auto data = make_document(16, 16, depth);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->raster->set_pixel(3, 3, Pixel::rgba8(91, 27, 53));
    return Document(std::move(data));
}
void resolution() {
    auto s = cleared_selection();
    check(selection_carrier_dpi(s, 144) == 144, "unmaterialized carrier resolves initial document DPI");
    s.carrier_dpi = 72;
    check(selection_carrier_dpi(s, std::numeric_limits<double>::quiet_NaN()) == 72,
          "actual carrier DPI is independent of document DPI");
    for (double dpi : {-1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        s.carrier_dpi = dpi;
        reject([&] { selection_carrier_dpi(s, 144); }, "invalid actual carrier DPI rejects");
        s.carrier_dpi = 0;
        reject([&] { selection_carrier_dpi(s, dpi); }, "invalid fallback document DPI rejects");
    }
}
void selection_history() {
    for (int depth : {32, 64}) {
        Document d(make_document(16, 16, depth));
        const auto cel = encode_cel(d.data);
        auto first = marked({8, 8}, 72);
        d.set_region_selection(first);
        auto second = rectangle_selection({2, 1, 3, 4}, {-4, 7}, {8, 8});
        second.carrier_dpi = 96;
        d.select_region(second, "select");
        d.region_selection.vector_flags = 0xABC;
        d.undo();
        check(d.region_selection.state == SelectionLayerState::Mask && d.region_selection.mask == first.mask &&
                  d.region_selection.bounds == first.bounds && d.region_selection.origin == first.origin,
              "active snapshot restores bitmap bounds and owner origin");
        check(d.region_selection.carrier_size == std::array<int, 2>{8, 8} && d.region_selection.carrier_dpi == 96,
              "same-size Undo retains live carrier DPI rather than saved DPI");
        check(!d.region_selection.vector_cache && d.region_selection.vector_cache_origin == std::array<int, 2>{} &&
                  d.region_selection.vector_flags == 0xABC,
              "selection history drops indication cache and retains live preference");
        d.region_selection.carrier_dpi = 120;
        d.region_selection.vector_flags = 0xDEF;
        d.redo();
        check(d.region_selection.bounds == second.bounds && d.region_selection.origin == second.origin &&
                  d.region_selection.carrier_dpi == 120 && d.region_selection.vector_flags == 0xDEF,
              "same-size Redo also retains current DPI and preference");
        check(encode_cel(d.data) == cel && !d.modified(),
              "selection carrier replay leaves persisted CEL and dirty state unchanged");

        d.set_region_selection(first);
        auto larger = rectangle_selection({1, 1, 4, 4}, {}, {10, 9});
        larger.carrier_dpi = 90;
        d.select_region(larger, "resize selection");
        d.undo();
        check(d.region_selection.carrier_size == std::array<int, 2>{8, 8} && d.region_selection.carrier_dpi == 72,
              "Undo rebuilds a differently sized carrier with primary snapshot DPI");
        d.region_selection.carrier_dpi = 222;
        d.redo();
        check(d.region_selection.carrier_size == std::array<int, 2>{10, 9} && d.region_selection.carrier_dpi == 90,
              "Redo rebuilds a differently sized carrier with secondary snapshot DPI");

        auto empty = cleared_selection({19, -4}, {8, 8});
        empty.carrier_dpi = 72;
        empty.vector_cache = first.vector_cache;
        d.set_region_selection(empty);
        d.select_region(larger, "from empty");
        d.region_selection.vector_flags = 0x456;
        d.undo();
        check(d.region_selection.state == SelectionLayerState::Cleared && d.region_selection.bounds == Rect{} &&
                  d.region_selection.origin == std::array<int, 2>{} && !d.region_selection.mask &&
                  !d.region_selection.vector_cache,
              "state-zero snapshot restores a cleared carrier without stale bounds origin or cache");
        check(d.region_selection.carrier_size == std::array<int, 2>{10, 9} && d.region_selection.carrier_dpi == 90 &&
                  d.region_selection.vector_flags == 0x456,
              "state-zero replay retains live dimensions DPI and preference");
    }
    Document d(make_document(16, 16));
    auto initial = marked({8, 8}, 0);
    d.set_region_selection(initial);
    auto larger = rectangle_selection({0, 0, 1, 1}, {}, {10, 10});
    larger.carrier_dpi = 72;
    d.select_region(larger, "capture actual DPI");
    d.data.base.dpi = 300;
    d.undo();
    check(d.region_selection.carrier_dpi == 144, "snapshot freezes deferred DPI before a later document DPI change");
    d.application_vector_selection_flags = 0x789;
    d.redo();
    check(d.region_selection.vector_flags == 0x789, "application preference takes precedence during replay");
    d.select_region(rectangle_selection({0, 0, 2, 2}), "retain actual carrier");
    check(d.region_selection.carrier_dpi == 72 && d.region_selection.carrier_size == std::array<int, 2>{10, 10},
          "selection command retains existing carrier when input leaves its binding deferred");
    d.select_region(cleared_selection(), "clear existing carrier");
    check(d.region_selection.carrier_dpi == 72 && d.region_selection.carrier_size == std::array<int, 2>{10, 10},
          "clear command retains existing physical carrier rather than resetting to page size");
}
void floating_history() {
    for (int depth : {32, 64}) {
        auto d = raster(depth);
        auto s = rectangle_selection({2, 2, 4, 4}, {}, {16, 16});
        s.carrier_dpi = 72;
        d.set_region_selection(s);
        check(d.begin_floating_selection_move("capture"), "capture creates actual floating content");
        d.region_selection.carrier_dpi = 96;
        d.undo();
        check(!d.has_floating_selection() && d.region_selection.carrier_dpi == 96,
              "capture Undo retains live carrier DPI");
        d.region_selection.carrier_dpi = 120;
        d.redo();
        check(d.has_floating_selection() && d.region_selection.carrier_dpi == 120,
              "capture Redo retains live carrier DPI");
        check(d.begin_floating_selection_move("offset"), "existing floating content begins offset history");
        d.move_floating_selection(1, 1);
        d.region_selection.carrier_dpi = 180;
        d.undo();
        check(d.floating_selection()->delta == std::array<int, 2>{0, 0} &&
                  d.region_selection.carrier_size == std::array<int, 2>{16, 16} &&
                  d.region_selection.carrier_dpi == 120,
              "offset Undo rebuilds original carrier with saved DPI after tile padding");
        d.redo();
        check(d.floating_selection()->delta == std::array<int, 2>{1, 1} &&
                  d.region_selection.carrier_size == std::array<int, 2>{272, 272} &&
                  d.region_selection.carrier_dpi == 180,
              "offset Redo rebuilds padded carrier with opposite snapshot DPI");
        d.select_region(cleared_selection(), "finalize and clear");
        check(!d.has_floating_selection() && d.region_selection.carrier_dpi == 180 &&
                  d.region_selection.carrier_size == std::array<int, 2>{272, 272},
              "finalization command retains expanded carrier and its DPI");
        d.region_selection.carrier_dpi = 240;
        d.undo();
        check(d.has_floating_selection() && d.region_selection.active() && d.region_selection.carrier_dpi == 240,
              "finalization Undo preserves current carrier DPI");
        d.redo();
        check(!d.has_floating_selection() && !d.region_selection.active() && d.region_selection.carrier_dpi == 240,
              "finalization Redo to state zero preserves current carrier DPI");
    }
}
void paired_history() {
    auto d = raster(32);
    auto first = marked({16, 16}, 72);
    d.set_region_selection(first);
    auto before = d.data;
    auto second = rectangle_selection({0, 0, 3, 3}, {}, {16, 16});
    second.carrier_dpi = 96;
    d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(8, 9, 10));
    d.commit_raster_selection(std::move(before), first, second, "paired raster");
    d.undo();
    check(d.region_selection == first, "paired raster history retains its exact state-four cache and DPI policy");
    d.redo();
    check(d.region_selection == second, "paired raster Redo restores exact prepared selection");
}
void invalid_snapshots() {
    Document d(make_document(16, 16));
    auto first = rectangle_selection({1, 1, 2, 2}, {}, {8, 8});
    first.carrier_dpi = 72;
    d.set_region_selection(first);
    auto second = rectangle_selection({2, 2, 3, 3}, {}, {9, 9});
    second.carrier_dpi = 96;
    d.select_region(second, "selection history");
    const auto cel = encode_cel(d.data);
    auto generation = d.state_generation(), selection_generation = d.region_selection_generation();
    d.region_selection.carrier_dpi = std::numeric_limits<double>::quiet_NaN();
    reject([&] { d.undo(); }, "invalid opposite snapshot DPI rejects Undo before publication");
    check(d.can_undo() && !d.can_redo() && d.state_generation() == generation &&
              d.region_selection_generation() == selection_generation && std::isnan(d.region_selection.carrier_dpi) &&
              encode_cel(d.data) == cel,
          "failed opposite snapshot retains newer selection artwork and both history directions");
    d.region_selection.carrier_dpi = 96;
    d.undo();
    generation = d.state_generation();
    selection_generation = d.region_selection_generation();
    d.region_selection.carrier_dpi = -1;
    reject([&] { d.select_region(cleared_selection(), "invalid primary"); },
           "invalid primary snapshot DPI rejects a new command");
    check(!d.can_undo() && d.can_redo() && d.region_selection.carrier_dpi == -1 && d.state_generation() == generation &&
              d.region_selection_generation() == selection_generation && encode_cel(d.data) == cel,
          "failed primary snapshot preserves existing Redo and current runtime");
    d.region_selection.carrier_dpi = 72;
    d.redo();
    check(d.region_selection.carrier_dpi == 96, "preserved Redo remains executable after correcting invalid live DPI");
}
void transform() {
    auto d = raster(32);
    auto s = rectangle_selection({2, 2, 4, 4}, {}, {16, 16});
    s.carrier_dpi = 72;
    d.set_region_selection(s);
    check(d.begin_floating_transform(FloatingTransformOperation::Scale, 123) == FloatingTransformBegin::Started,
          "actual transform session starts");
    d.reverse_floating_transform(false);
    check(d.region_selection.carrier_dpi == 72, "transformed selection retains original carrier DPI");
    d.region_selection.carrier_dpi = 96;
    const auto cel = encode_cel(d.data);
    reject([&] { d.reverse_floating_transform(true); }, "DPI-only selection mutation invalidates a transform session");
    check(d.region_selection.carrier_dpi == 96 && encode_cel(d.data) == cel,
          "stale transform preserves newer DPI and artwork");
}
}  // namespace
int main() {
    try {
        resolution();
        selection_history();
        floating_history();
        paired_history();
        invalid_snapshots();
        transform();
        std::cout << checks << " selection carrier checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
