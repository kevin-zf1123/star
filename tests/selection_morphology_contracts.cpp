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
using Mode = retas::SelectionMorphology;
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
void bits(const retas::RegionSelection& result, std::initializer_list<std::string_view> rows) {
    check(bool(result.mask), "nonempty morphology result retains backing");
    int y{};
    for (auto row : rows) {
        int x{};
        for (char c : row)
            check(result.mask->test(x++, y) == (c == '#'), "mask matches literal 2D morphology oracle");
        ++y;
    }
}
void literals() {
    auto point = retas::rectangle_selection({3, 3, 1, 1});
    auto result = retas::morph_selection(point, 7, 7, Mode::Expand, 1);
    bits(result, {".......", ".......", "..###..", "..###..", "..###..", ".......", "......."});
    check(result.bounds == retas::Rect{2, 2, 3, 3} && result.state == State::Mask,
          "expand retains inflated work bounds");
    result = retas::morph_selection(retas::rectangle_selection({2, 2, 3, 3}), 7, 7, Mode::Shrink, 1);
    bits(result, {".......", ".......", ".......", "...#...", ".......", ".......", "......."});
    check(result.bounds == retas::Rect{3, 3, 1, 1}, "shrink tightens complete carrier extent");
    result = retas::morph_selection(retas::rectangle_selection({0, 0, 3, 3}), 7, 7, Mode::Shrink, 1);
    bits(result, {"##.....", "##.....", ".......", ".......", ".......", ".......", "......."});
    result = retas::morph_selection(retas::rectangle_selection({0, 0, 5, 5}), 5, 5, Mode::Shrink, 9);
    bits(result, {"#####", "#####", "#####", "#####", "#####"});
    check(result.bounds == retas::Rect{0, 0, 5, 5}, "large shrink radius truncates its sample window at page edges");
    result = retas::morph_selection(point, 7, 7, Mode::Shrink, 1);
    check(result.state == State::Cleared && !result.mask && result.origin == std::array<int, 2>{} &&
              result.bounds == retas::Rect{},
          "empty shrink clears state, origin and backing");
    auto mask = std::make_shared<retas::BinaryMask>(8, 8);
    mask->set(5, 5);
    result = retas::morph_selection({State::Mask, {5, 5, 1, 1}, {}, mask, {8, 8}}, 3, 3, Mode::Expand, 1);
    bits(result, {"........", "........", "........", "........", "....###.", "....###.", "....###.", "........"});
    check(result.bounds == retas::Rect{4, 4, 3, 3}, "failed page intersection preserves valid off-page work rectangle");
    mask = std::make_shared<retas::BinaryMask>(7, 7);
    mask->set(0, 0);
    mask->set(3, 3);
    mask->set(6, 6);
    const retas::RegionSelection stray{State::Mask, {3, 3, 1, 1}, {}, mask, {7, 7}};
    result = retas::morph_selection(stray, 7, 7, Mode::Expand, 1);
    bits(result, {"#......", ".......", "..###..", "..###..", "..###..", ".......", "......#"});
    check(result.bounds == retas::Rect{2, 2, 3, 3},
          "expand does not replace work bounds with complete physical extent");
    result = retas::morph_selection(stray, 7, 7, Mode::Shrink, 1);
    bits(result, {"#......", ".......", ".......", ".......", ".......", ".......", "......#"});
    check(result.bounds == retas::Rect{0, 0, 7, 7}, "shrink retains stray bits outside work and uses complete extent");
    mask = std::make_shared<retas::BinaryMask>(9, 9);
    mask->set(4, 4);
    auto cache = std::make_shared<retas::Layer>();
    const retas::RegionSelection indicated{
        State::VectorIndicated, {4, 4, 1, 1}, {-1, -1}, mask, {9, 9}, cache, {12, 13}, 0xBAD};
    result = retas::morph_selection(indicated, 7, 7, Mode::Expand, 1);
    check(result.bounds == retas::Rect{3, 3, 3, 3} && result.origin == indicated.origin && !result.vector_cache &&
              result.vector_cache_origin == std::array<int, 2>{} && result.vector_flags == 0xBAD &&
              indicated.vector_cache == cache,
          "translated state4 morphology clears only the result's vector indication metadata");
    mask = std::make_shared<retas::BinaryMask>(7, 7);
    mask->materialize_block(0, 0);
    result = retas::morph_selection({State::Mask, {2, 2, 1, 1}, {}, mask, {7, 7}}, 7, 7, Mode::Expand, 1);
    check(result.state == State::Mask && result.bounds == retas::Rect{1, 1, 3, 3} &&
              result.mask->extent({0, 0, 7, 7}) == retas::Rect{} && result.mask->block_present(0, 0),
          "empty expansion commits Mask and work bounds without optimizing present-zero");
}
void independent_window_oracle() {
    // Direct square-window enumeration is independent of separable passes,
    // rolling counts and cursor-presence accounting in the implementation.
    for (unsigned pattern = 0; pattern < 512; ++pattern)
        for (int radius : {0, 1, 4})
            for (auto mode : {Mode::Expand, Mode::Shrink}) {
                auto mask = std::make_shared<retas::BinaryMask>(3, 3);
                for (int i = 0; i < 9; ++i)
                    if (pattern & (1u << i))
                        mask->set(i % 3, i / 3);
                auto result = retas::morph_selection({State::Mask, {0, 0, 3, 3}, {}, mask, {3, 3}}, 3, 3, mode, radius);
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 3; ++x) {
                        bool expected = mode == Mode::Shrink;
                        for (int sy = 0; sy < 3; ++sy)
                            for (int sx = 0; sx < 3; ++sx)
                                if (std::abs(sx - x) <= radius && std::abs(sy - y) <= radius) {
                                    const bool value = (pattern & (1u << (sy * 3 + sx))) != 0;
                                    expected = mode == Mode::Expand ? expected || value : expected && value;
                                }
                        check((result.mask && result.mask->test(x, y)) == expected,
                              "all 3x3 masks match direct clipped square-window oracle");
                    }
            }
}
void backing() {
    auto mask = std::make_shared<retas::BinaryMask>(520, 1);
    for (int x = 249; x <= 254; ++x)
        mask->set(x, 0);
    mask->materialize_block(2, 0);
    auto result = retas::morph_selection({State::Mask, {249, 0, 6, 1}, {}, mask, {520, 1}}, 520, 1, Mode::Expand, 1);
    for (int x = 0; x < 520; ++x)
        check(result.mask->test(x, 0) == (x >= 248 && x <= 255), "grow literal run has exact endpoints");
    check(result.bounds == retas::Rect{248, 0, 8, 1} && result.mask->block_present(1, 0) &&
              result.mask->block_present(2, 0) && !mask->block_present(1, 0),
          "grow final NextX materializes one-past present-zero and retains untouched zero tile");
    mask = std::make_shared<retas::BinaryMask>(520, 1);
    for (int x = 250; x <= 255; ++x)
        mask->set(x, 0);
    mask->materialize_block(2, 0);
    for (int radius : {0, 1}) {
        result =
            retas::morph_selection({State::Mask, {250, 0, 6, 1}, {}, mask, {520, 1}}, 520, 1, Mode::Shrink, radius);
        check(result.bounds == retas::Rect{250 + radius, 0, 6 - 2 * radius, 1} && result.mask->block_present(1, 0) &&
                  result.mask->block_present(2, 0) && !mask->block_present(1, 0),
              "shrink radius zero and one both retain transition cursor's present-zero tile");
    }
    // Vertical scratch visits are copied into the shrink result as well.
    mask = std::make_shared<retas::BinaryMask>(1, 520);
    for (int y = 250; y <= 255; ++y)
        mask->set(0, y);
    result = retas::morph_selection({State::Mask, {0, 250, 1, 6}, {}, mask, {1, 520}}, 1, 520, Mode::Shrink, 0);
    check(result.mask->block_present(0, 1) && !mask->block_present(0, 1),
          "vertical shrink scratch CopyAll retains one-past NextY allocation");
    mask = std::make_shared<retas::BinaryMask>(1, 520);
    mask->set(0, 255);
    result = retas::morph_selection({State::Mask, {0, 254, 1, 2}, {}, mask, {1, 520}}, 1, 520, Mode::Expand, 0);
    check(!result.mask->block_present(0, 1), "grow scratch presence is not copied into final backing");
}
void units_and_admission() {
    check(retas::selection_morphology_radius(0.1, 72) == 0 && retas::selection_morphology_radius(1, 254) == 10 &&
              retas::selection_morphology_radius(0.5, 25.4) == 0,
          "metric conversion uses explicit carrier DPI and native ties toward zero");
    for (auto pair : {std::array<double, 2>{-1, 72},
                      {1, 0},
                      {1, std::numeric_limits<double>::infinity()},
                      {std::numeric_limits<double>::quiet_NaN(), 72},
                      {1e30, 72}}) {
        bool rejected{};
        try {
            (void)retas::selection_morphology_radius(pair[0], pair[1]);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "invalid or overflowing metric distance rejects");
    }
    for (auto initial : {retas::cleared_selection(), retas::full_selection(5, 5)})
        for (auto mode : {Mode::Expand, Mode::Shrink}) {
            retas::Document document(retas::make_document(5, 5));
            document.set_region_selection(initial);
            const auto generation = document.state_generation();
            check(!document.morph_region_selection(mode, 1, "morph") && document.region_selection == initial &&
                      !document.can_undo() && document.state_generation() == generation && !document.modified(),
                  "public states0/1 reject independently of operation without history");
        }
    auto data = retas::make_document(5, 5);
    data.layers.clear();
    retas::Document document(data);
    document.set_region_selection(retas::rectangle_selection({0, 0, 5, 5}, {}, {5, 5}));
    check(document.morph_region_selection(Mode::Shrink, 9, "shrink") && !document.modified(),
          "morphology admits without an artwork target");
}
void history_and_failure() {
    for (int depth : {32, 64}) {
        retas::Document document(retas::make_document(7, 7, depth));
        const auto original = retas::encode_cel(document.data);
        const auto initial = retas::rectangle_selection({3, 3, 1, 1}, {}, {7, 7});
        document.set_region_selection(initial);
        check(document.morph_region_selection(Mode::Expand, 0, "zero") && document.can_undo() && !document.modified() &&
                  retas::encode_cel(document.data) == original,
              "admitted zero radius creates history while preserving CEL and content dirty");
        const auto result = document.region_selection;
        document.undo();
        check(document.region_selection == initial && document.can_redo(), "Undo restores lazy rectangle snapshot");
        for (int failure = 0; failure < 4; ++failure) {
            auto selected = initial;
            if (failure == 1)
                selected.origin = {std::numeric_limits<int>::min(), 0};
            if (failure == 2)
                selected = retas::rectangle_selection({20, 20, 1, 1}, {}, {7, 7});
            document.set_region_selection(selected);
            const auto generation = document.state_generation(),
                       selection_generation = document.region_selection_generation();
            std::stop_source stop;
            if (failure == 3)
                stop.request_stop();
            bool rejected{};
            try {
                document.morph_region_selection(Mode::Expand, failure == 0 ? -1 : 1, "fail", stop.get_token());
            } catch (const std::exception&) {
                rejected = true;
            }
            check(rejected && document.region_selection == selected && document.state_generation() == generation &&
                      document.region_selection_generation() == selection_generation && document.can_redo() &&
                      !document.can_undo() && !document.modified() && retas::encode_cel(document.data) == original,
                  "invalid radius, overflow, unsafe carrier or observed stop preserves all published state and Redo");
        }
        document.redo();
        check(document.region_selection == result, "failed morphology leaves original Redo functional");
        auto data = retas::make_document(8, 8, depth);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        const auto red = retas::Pixel::rgba8(220, 20, 30);
        data.active_plane()->raster->set_pixel(2, 2, red);
        retas::Document floating(data);
        floating.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}));
        floating.begin_floating_selection_move("capture");
        floating.move_floating_selection(2, 1);
        const auto live = floating.floating_selection();
        const auto selected = floating.region_selection;
        const auto cut = retas::encode_cel(floating.data);
        check(floating.morph_region_selection(Mode::Expand, 1, "grow") && !floating.has_floating_selection() &&
                  floating.data.active_plane()->raster->pixel(4, 3) == red,
              "grow settles live floating pixels as part of the selection edit");
        const auto saved = retas::encode_cel(floating.data);
        const auto grown = floating.region_selection;
        floating.undo();
        check(floating.has_floating_selection() && floating.floating_selection()->layers == live->layers &&
                  floating.region_selection == selected && retas::encode_cel(floating.data) == cut,
              "one Undo restores both floating pixels and selection");
        floating.redo();
        check(!floating.has_floating_selection() && floating.region_selection == grown &&
                  retas::encode_cel(floating.data) == saved,
              "one Redo restores the complete morphology group");
        floating.undo();
        std::stop_source stop;
        stop.request_stop();
        const auto pending = floating.floating_selection();
        bool rejected{};
        try {
            floating.morph_region_selection(Mode::Shrink, 1, "stop", stop.get_token());
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        check(rejected && floating.floating_selection() == pending && floating.region_selection == selected &&
                  floating.can_redo() && retas::encode_cel(floating.data) == cut,
              "stopped morphology leaves prepared floating settlement unpublished");
    }
}
}  // namespace
int main() {
    try {
        literals();
        independent_window_oracle();
        backing();
        units_and_admission();
        history_and_failure();
        std::cout << checks << " selection morphology checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
