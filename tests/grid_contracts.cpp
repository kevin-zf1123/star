#include "retas/document.hpp"
#include "retas/numeric.hpp"
#include <cmath>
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
}  // namespace
int main() {
    try {
        retas::Document document(retas::make_document(20, 16, 32, 300));
        const auto original = retas::encode_cel(document.data);
        check(document.grid.dpi == 300 && !document.grid.enabled && document.grid.origin == std::array<int, 2>{} &&
                  document.grid.position[0] == retas::Length{0, 2, 300} &&
                  document.grid.position[1] == retas::Length{0, 2, 300} &&
                  document.grid.spacing == retas::Length{10, 2, 300} && document.grid.subdivisions == 4,
              "native bootstrap creates hidden 0mm/10mm/four-division Grid at document dpi");
        retas::move_grid(document.grid, 300, -150);
        check(document.grid.origin == std::array<int, 2>{300, -150} &&
                  document.grid.position[0] == retas::Length{25.4, 2, 300} &&
                  document.grid.position[1] == retas::Length{-12.7, 2, 300},
              "move adds cached pixels and physical millimeter delta independently on both axes");
        check(retas::encode_cel(document.data) == original,
              "moving the runtime Grid cannot add or alter CEL root records");
        retas::Document reopened(retas::decode_cel(original));
        check(reopened.grid.origin == std::array<int, 2>{} && reopened.grid.spacing == retas::Length{10, 2, 300},
              "native reopen builds a fresh session Grid");
        auto primary = document.data;
        primary.layers[0].family = 0x40008000;
        primary.layers[0].planes.clear();
        primary.layers[0].current_plane = -1;
        primary.layers[0].common.x = 19;
        retas::Document primary_loaded(retas::decode_cel(retas::encode_cel(primary)));
        check(primary_loaded.data.layers.size() == 1 && primary_loaded.data.layers[0].family == 0x40008000 &&
                  primary_loaded.data.layers[0].common.x == 19 && primary_loaded.grid.origin == std::array<int, 2>{},
              "explicit primary Grid-family records keep their codec identity and do not replace runtime support");
        document.grid.position = {retas::Length{2, 1, 72}, retas::Length{144, 0, 144}};
        document.grid.origin = {7, 9};
        retas::move_grid(document.grid, 0, 0);
        check(document.grid.origin == std::array<int, 2>{7, 9} &&
                  document.grid.position[0] == retas::Length{20, 2, 300} &&
                  document.grid.position[1] == retas::Length{25.4, 2, 300},
              "zero mapped increment still normalizes the stored origins to unit 2 at Grid dpi");
        const auto old = document.grid;
        document.grid.position[0] = {11, 2, 300};
        retas::move_grid_to(document.grid, {10, 9});
        check(
            document.grid.position[0].value ==
                    retas::numeric_detail::binary64(
                        11 + retas::numeric_detail::binary64(retas::numeric_detail::binary64(3.0 / 300) * 25.4)) &&
                document.grid.spacing == old.spacing,
            "history replay applies cached-point difference to current physical origin instead of restoring a stale Length");
        for (int kind = 0; kind < 4; ++kind) {
            auto grid = retas::make_grid(144);
            if (kind == 0)
                grid.origin[1] = std::numeric_limits<int>::max();
            if (kind == 1)
                grid.position[1].unit = 99;
            if (kind == 2)
                grid.position[1] = {1, 0, 0};
            if (kind == 3)
                grid.position[1].value = std::numeric_limits<double>::max();
            if (kind == 3)
                grid.position[1].unit = 3;
            const auto before = grid;
            bool rejected = false;
            try {
                retas::move_grid(grid, 4, 1);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && grid == before, "a failure preparing the second axis leaves both Grid axes unchanged");
        }
        auto wide = retas::make_grid(144);
        wide.origin[0] = std::numeric_limits<int>::min();
        const auto before = wide;
        bool rejected = false;
        try {
            retas::move_grid_to(wide, {std::numeric_limits<int>::max(), 0});
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && wide == before, "out-of-domain replay delta fails before publication");
        const auto layout_grid = retas::make_grid(300);
        auto layout = retas::grid_layout(layout_grid, 1);
        check(layout.spacing_mm == 10 && layout.subdivisions == 4,
              "normal zoom keeps the native default major spacing and subdivisions");
        layout = retas::grid_layout(layout_grid, 0.001);
        check(layout.spacing_mm == 10 && layout.subdivisions == 1,
              "adaptive layout uses zoom times 100 and halves subdivisions before enlarging spacing");
        layout = retas::grid_layout(layout_grid, 0.0001);
        check(layout.spacing_mm == 80 && layout.subdivisions == 1,
              "adaptive layout doubles the physical spacing after reaching one division");
        auto lines_grid = retas::make_grid(25.4);
        lines_grid.spacing = {10, 2, 25.4};
        lines_grid.subdivisions = 2;
        auto lines = retas::grid_lines(lines_grid, 0, 16, 1);
        check(lines == std::vector<retas::GridLine>{{0, true}, {5, false}, {10, true}, {15, false}},
              "Grid lines use physical major spacing, subdivision and per-line native pixel rounding");
        retas::move_grid(lines_grid, 3, 0);
        lines = retas::grid_lines(lines_grid, 0, 16, 1);
        // The candidate just above -2px enters rtDouble2Int's intentional
        // negative-near-integer branch and becomes 0, so it remains visible.
        check(lines == std::vector<retas::GridLine>{{3, true}, {0, false}, {8, false}, {13, true}},
              "moved Grid lines retain native rounding including the negative-near-integer edge line");
        lines_grid.position[0] = {1000, 2, 25.4};
        lines = retas::grid_lines(lines_grid, 0, 16, 1);
        check(lines == std::vector<retas::GridLine>{{15, false}, {10, true}, {5, false}, {0, true}},
              "far off-page Grid origin keeps native line order and major-line phase");
        for (const int subdivisions : {0, -1}) {
            lines_grid.subdivisions = subdivisions;
            bool failed = false;
            try {
                (void)retas::grid_layout(lines_grid, 1);
            } catch (const std::invalid_argument&) {
                failed = true;
            }
            check(failed, "invalid Grid subdivision fails instead of entering a non-terminating spacing loop");
        }
        auto settings_grid = retas::make_grid(100);
        auto settings = retas::grid_settings(settings_grid);
        settings.position = {retas::Length{2.54, 1, 144}, retas::Length{-10, 0, 100}};
        settings.spacing = {5, 2, 100};
        settings.subdivisions = 3;
        retas::set_grid_settings(settings_grid, settings, false);
        check(settings_grid.position[0] == retas::Length{0, 2, 100} && settings_grid.origin == std::array<int, 2>{} &&
                  settings_grid.spacing == settings.spacing && settings_grid.subdivisions == 3,
              "secondary-only Grid packet changes spacing and subdivisions without writing typed or cached origins");
        retas::set_grid_settings(settings_grid, settings, true);
        check(settings_grid.position == settings.position && settings_grid.origin == std::array<int, 2>{100, -10},
              "primary Grid packet keeps source units and references while converting its cached pixel origins");
        settings_grid.origin = {27, 39};
        retas::set_grid_settings(settings_grid, retas::grid_settings(settings_grid), true);
        check(
            settings_grid.origin == std::array<int, 2>{100, -10},
            "reapplying a saved packet on Cancel recomputes cached origins instead of restoring a possibly divergent cached point");
        settings.position[1].value = std::numeric_limits<double>::infinity();
        const auto valid = settings_grid;
        bool invalid_packet = false;
        try {
            retas::set_grid_settings(settings_grid, settings, true);
        } catch (const std::invalid_argument&) {
            invalid_packet = true;
        }
        check(invalid_packet && settings_grid == valid,
              "invalid second origin leaves both axes and secondary Grid fields untouched");
        const auto page = retas::make_document(200, 100, 32, 100).base;
        const auto center = retas::grid_anchor_position(page, retas::GridAnchor::Center);
        check(center == std::array<retas::Length, 2>{retas::Length{25.4, 2, 100}, retas::Length{12.7, 2, 100}},
              "center anchor uses physical page dimensions and half multiplications");
        check(retas::grid_anchor_position(page, retas::GridAnchor::BottomRight) ==
                  std::array<retas::Length, 2>{retas::Length{50.8, 2, 100}, retas::Length{25.4, 2, 100}},
              "corner anchor reaches full physical page edges");
        auto matching = retas::make_grid(100);
        matching.position = center;
        check(retas::matching_grid_anchor(matching, page) == retas::GridAnchor::Center,
              "dialog recognizes matching page anchor in physical units");
        matching.position = {retas::Length{0, 1, 72}, retas::Length{0, 0, 100}};
        check(retas::matching_grid_anchor(matching, page) == retas::GridAnchor::TopLeft,
              "matching ignores stored unit and reference differences after physical conversion");
        const double edge = 1.0 + 1e-8;
        check(!retas::numeric_detail::native_point_axis_matches(1.0, edge) &&
                  retas::numeric_detail::native_point_axis_matches(1.0, std::nextafter(edge, 1.0)),
              "point matching compares against rounded open endpoints");
        matching.position[0] = {1e-8, 2, 100};
        check(!retas::matching_grid_anchor(matching, page), "anchor epsilon endpoints are strictly excluded");
        matching.position[0].value = std::nextafter(1e-8, 0);
        check(retas::matching_grid_anchor(matching, page) == retas::GridAnchor::TopLeft,
              "anchor value just inside the strict epsilon interval is recognized");
        matching.spacing = {100, 0, 100};
        check(retas::grid_spacing_cm(matching) == 2.54,
              "Grid dialog converts pixel spacing to fixed centimeter controls");
        matching.spacing = {72, 5, 100};
        check(retas::grid_spacing_cm(matching) == retas::numeric_detail::binary64(72 * 0.03527777777777778),
              "centimeter conversion keeps the direct native source-unit factor");
        std::cout << checks << " Grid contracts passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
