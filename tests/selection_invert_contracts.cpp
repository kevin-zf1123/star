#include "retas/document.hpp"
#include "retas/fill.hpp"
#include "retas/floating.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {
int checks{};
using State = retas::SelectionLayerState;
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
void bits(const retas::RegionSelection& selected, std::initializer_list<std::string_view> rows) {
    check(bool(selected.mask), "result has immutable physical backing");
    int y{};
    for (const auto row : rows) {
        int x{};
        for (char c : row)
            check(selected.mask->test(x++, y) == (c == '#'), "physical bits match an independent literal");
        ++y;
    }
}
void states_and_pixels() {
    auto selected = retas::rectangle_selection({1, 1, 2, 2});
    auto result = retas::invert_selection(selected, 4, 4);
    check(result.state == State::Mask && result.bounds == retas::Rect{0, 0, 4, 4},
          "strict interior rectangle retains complete page bounds");
    bits(result, {"####", "#..#", "#..#", "####"});
    check(!selected.mask && selected.bounds == retas::Rect{1, 1, 2, 2}, "lazy rectangle input remains unchanged");
    check(retas::invert_selection(retas::rectangle_selection({0, 0, 4, 4}), 4, 4) ==
              retas::cleared_selection({}, {4, 4}),
          "page-filled rectangle inverts to cleared with explicit carrier size");
    auto full = retas::full_selection(4, 4, {8, -9}, {6, 6});
    full.vector_flags = 0xDEAD;
    result = retas::invert_selection(full, 4, 4);
    check(result.state == State::Cleared && result.origin == std::array<int, 2>{} &&
              result.carrier_size == std::array<int, 2>{6, 6} && result.vector_flags == 0xDEAD && !result.mask,
          "FullPlane clears state, origin and storage while retaining size and vector flags");
    auto cleared = retas::cleared_selection({7, 8}, {6, 6});
    cleared.vector_flags = 0xBAD;
    result = retas::invert_selection(cleared, 4, 4);
    check(result.state == State::FullPlane && result.bounds == retas::Rect{0, 0, 4, 4} &&
              result.origin == std::array<int, 2>{} && result.vector_flags == 0xBAD,
          "direct worker Cleared fallback resets origin and selects the page");
    bits(result, {"####..", "####..", "####..", "####..", "......", "......"});
    auto mask = std::make_shared<retas::BinaryMask>(4, 4);
    mask->set(1, 1);
    mask->set(2, 1);
    mask->set(2, 2);
    selected = {State::Mask, {0, 0, 4, 4}, {}, mask, {4, 4}};
    result = retas::invert_selection(selected, 4, 4);
    bits(result, {"####", "#..#", "##.#", "####"});
    check(mask->test(1, 1) && !mask->test(0, 0), "mask input remains immutable");
    // A materialized rectangle uses its stored physical bits, including holes.
    selected.state = State::Rectangle;
    result = retas::invert_selection(selected, 4, 4);
    bits(result, {"####", "#..#", "##.#", "####"});
}
void origins_bounds_and_cache() {
    auto mask = std::make_shared<retas::BinaryMask>(6, 6);
    mask->set(2, 2);
    mask->set(0, 0);
    auto cache = std::make_shared<retas::Layer>();
    retas::RegionSelection selected{
        State::VectorIndicated, {2, 2, 1, 1}, {-1, -1}, mask, {6, 6}, cache, {13, 14}, 0x765};
    auto result = retas::invert_selection(selected, 4, 4);
    bits(result, {"#.....", ".####.", ".#.##.", ".####.", ".####.", "......"});
    check(result.bounds == retas::Rect{1, 1, 4, 4} && result.origin == selected.origin &&
              result.carrier_size == selected.carrier_size && !result.vector_cache &&
              result.vector_cache_origin == std::array<int, 2>{} && result.vector_flags == 0x765,
          "state4 clears vector indication and retains carrier origin, size and flags");
    check(result.mask->test(0, 0) && !result.contains_local(0, 0) && selected.vector_cache == cache,
          "strict interior shortcut preserves a physical stray bit outside logical bounds");
    // Touching any one page edge selects the complete-carrier extent branch.
    for (retas::Rect bounds :
         {retas::Rect{0, 1, 2, 2}, retas::Rect{1, 0, 2, 2}, retas::Rect{1, 1, 3, 2}, retas::Rect{1, 1, 2, 3}}) {
        auto backing = std::make_shared<retas::BinaryMask>(6, 6);
        backing->set(5, 5);
        result = retas::invert_selection({State::Mask, bounds, {}, backing, {6, 6}}, 4, 4);
        check(result.bounds == retas::Rect{0, 0, 6, 6} && result.mask->test(5, 5),
              "page-edge equality scans complete backing and retains out-of-bounds stray ink");
    }
    result = retas::invert_selection(retas::rectangle_selection({1, 1, 1, 1}, {}, {4, 4}), 8, 8);
    check(result.bounds == retas::Rect{0, 0, 8, 8} && result.mask->width() == 4 && !result.mask->test(6, 6),
          "strict shortcut keeps page bounds beyond the smaller physical carrier");
    auto outside = std::make_shared<retas::BinaryMask>(6, 6);
    outside->set(0, 0);
    outside->set(3, 3);
    outside->set(5, 5);
    result = retas::invert_selection({State::Mask, {0, 0, 6, 6}, {-1, -1}, outside, {6, 6}}, 4, 4);
    bits(result, {"......", ".####.", ".####.", ".##.#.", ".####.", "......"});
    check(result.bounds == retas::Rect{1, 1, 4, 4},
          "four old-bounds strips clear physical ink beyond the translated page");
}
void physical_blocks() {
    // Touched all-zero block is optimized; untouched present-zero is retained.
    auto mask = std::make_shared<retas::BinaryMask>(768, 256);
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x)
            mask->set(x, y);
    mask->set(300, 1);
    mask->materialize_block(2, 0);
    auto result = retas::invert_selection({State::Mask, {0, 0, 256, 256}, {}, mask, {768, 256}}, 256, 256);
    check(!result.mask->block_present(0, 0) && result.mask->block_present(1, 0) && result.mask->block_present(2, 0) &&
              result.bounds == retas::Rect{300, 1, 1, 1},
          "Optimize releases touched empty tile while untouched live and present-zero tiles survive");
    // Optimize sees the strip's last ink before ClrRect clears it.
    mask = std::make_shared<retas::BinaryMask>(512, 256);
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 128; ++x)
            mask->set(x, y);
    mask->set(200, 1);
    mask->set(300, 1);
    result = retas::invert_selection({State::Mask, {0, 0, 256, 256}, {}, mask, {512, 256}}, 128, 256);
    check(result.mask->block_present(0, 0) && !result.mask->test(200, 1) &&
              result.mask->extent({0, 0, 256, 256}) == retas::Rect{} && result.bounds == retas::Rect{300, 1, 1, 1},
          "partial strip retains present-zero after pre-strip Optimize");
    // The complete second nominal tile is released, the smaller edge remains.
    mask = std::make_shared<retas::BinaryMask>(520, 256);
    mask->set(300, 1);
    mask->set(519, 1);
    result = retas::invert_selection({State::Mask, {0, 0, 520, 256}, {}, mask, {520, 256}}, 256, 256);
    check(result.mask->block_present(0, 0) && !result.mask->block_present(1, 0) && result.mask->block_present(2, 0) &&
              !result.mask->test(519, 1),
          "ClrRect releases a full 256-square tile and retains an empty logical edge tile");
    result = retas::invert_selection({State::Mask, {0, 0, 768, 256}, {}, mask, {520, 256}}, 256, 256);
    check(!result.mask->block_present(1, 0) && !result.mask->block_present(2, 0),
          "strip extending beyond storage releases a complete nominal edge tile before logical clipping");
    auto tall = std::make_shared<retas::BinaryMask>(256, 520);
    tall->set(1, 519);
    result = retas::invert_selection({State::Mask, {0, 0, 256, 768}, {}, tall, {256, 520}}, 256, 256);
    check(result.mask->block_present(0, 0) && !result.mask->block_present(0, 2),
          "bottom strip also compares original bounds before clipping the logical edge");
    // Left strip uses translated page coordinates and does not allocate holes.
    mask = std::make_shared<retas::BinaryMask>(768, 256);
    mask->set(1, 1);
    result = retas::invert_selection({State::Mask, {0, 0, 512, 256}, {-256, 0}, mask, {768, 256}}, 256, 256);
    check(!result.mask->block_present(0, 0) && result.mask->block_present(1, 0) && !result.mask->block_present(2, 0) &&
              result.bounds == retas::Rect{256, 0, 256, 256},
          "left full-tile strip releases old bits and leaves absent untouched blocks absent");
}
void admission_and_history() {
    for (int depth : {32, 64}) {
        retas::Document document(retas::make_document(4, 4, depth));
        const auto original = retas::encode_cel(document.data);
        const auto generation = document.state_generation();
        check(!document.invert_region_selection("invert") && !document.can_undo() && !document.modified() &&
                  document.state_generation() == generation,
              "public Cleared admission leaves content, history and generation unchanged");
        auto mask = std::make_shared<retas::BinaryMask>(4, 4);
        mask->set(1, 1);
        auto cache = std::make_shared<retas::Layer>();
        const retas::RegionSelection selected{
            State::VectorIndicated, {1, 1, 1, 1}, {}, mask, {4, 4}, cache, {7, 9}, 0xABC};
        auto replayed = selected;
        replayed.state = State::Mask;
        replayed.vector_cache.reset();
        replayed.vector_cache_origin = {};
        document.set_region_selection(selected);
        check(document.invert_region_selection("invert") && document.can_undo() && !document.modified() &&
                  retas::encode_cel(document.data) == original,
              "selection-only invert records history and preserves exact CEL and ordinary dirty");
        const auto inverted = document.region_selection;
        document.undo();
        check(document.region_selection == replayed && !document.can_undo() && document.can_redo() &&
                  !document.modified(),
              "one Undo restores immutable snapshot with selection history's state4-to-state3 normalization");
        document.redo();
        check(document.region_selection == inverted && !document.modified(),
              "one Redo restores the inverted selection");
        document.undo();
        auto invalid = selected;
        invalid.origin = {std::numeric_limits<int>::min(), 0};
        document.set_region_selection(invalid);
        const auto before_generation = document.state_generation(),
                   before_selection_generation = document.region_selection_generation();
        bool rejected{};
        try {
            document.invert_region_selection("invalid");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && document.region_selection == invalid && document.can_redo() && !document.can_undo() &&
                  document.state_generation() == before_generation &&
                  document.region_selection_generation() == before_selection_generation &&
                  retas::encode_cel(document.data) == original && !document.modified(),
              "overflow failure preserves selection, content, existing Redo and both generations");
        document.redo();
        check(document.region_selection == inverted, "failed invert leaves prior Redo functional");
    }
    // No active artwork plane is needed by this selection-only command.
    auto data = retas::make_document(4, 4);
    data.layers.clear();
    retas::Document empty(data);
    empty.set_region_selection(retas::rectangle_selection({1, 1, 1, 1}));
    check(empty.invert_region_selection("invert") && empty.region_selection.state == State::Mask,
          "public invert is independent of active artwork targets");
    for (auto invalid : {retas::RegionSelection{State::Mask, {0, 0, 1, 1}},
                         retas::RegionSelection{State::VectorIndicated, {0, 0, 1, 1}}}) {
        bool rejected{};
        try {
            (void)retas::invert_selection(invalid, 4, 4);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "masked states without physical backing are rejected");
    }
}
void floating_history() {
    const auto red = retas::Pixel::rgba8(210, 20, 30);
    for (int depth : {32, 64}) {
        auto data = retas::make_document(8, 8, depth);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        data.active_plane()->raster->set_pixel(2, 2, red);
        retas::Document document(data);
        document.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}));
        check(document.begin_floating_selection_move("capture"), "fixture captures a live floater");
        document.move_floating_selection(2, 1);
        const auto pending = document.floating_selection();
        const auto selected = document.region_selection;
        const auto cut = retas::encode_cel(document.data);
        check(document.invert_region_selection("invert") && !document.has_floating_selection() &&
                  document.data.active_plane()->raster->pixel(4, 3) == red,
              "invert settles translated floating pixels before publishing the new selection");
        const auto result = document.region_selection;
        const auto saved = retas::encode_cel(document.data);
        document.undo();
        check(document.has_floating_selection() && document.floating_selection()->layers == pending->layers &&
                  document.region_selection == selected && retas::encode_cel(document.data) == cut,
              "one Undo restores both floating content and pre-invert selection");
        document.redo();
        check(!document.has_floating_selection() && document.region_selection == result &&
                  retas::encode_cel(document.data) == saved,
              "one Redo repeats floating settlement plus inversion");
        document.undo();
        auto invalid = selected;
        invalid.mask.reset();
        invalid.state = State::Mask;
        document.set_region_selection(invalid);
        const auto live = document.floating_selection();
        const auto generation = document.state_generation();
        bool rejected{};
        try {
            document.invert_region_selection("invalid");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && document.floating_selection() == live && document.region_selection == invalid &&
                  document.state_generation() == generation && document.can_redo() &&
                  retas::encode_cel(document.data) == cut,
              "failed candidate inversion does not publish a prepared floating settlement or destroy Redo");
    }
}
}  // namespace
int main() {
    try {
        states_and_pixels();
        origins_bounds_and_cache();
        physical_blocks();
        admission_and_history();
        floating_history();
        std::cout << checks << " selection invert checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
