#include "retas/vector_line_smooth_command.hpp"
#include "vector_joint_line_fixture.hpp"
#include <filesystem>
#include <iostream>
#include <limits>
#include <unistd.h>

namespace {
using namespace retas;
int checks{};
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
joint_oracle::Graph straight(int x = 128, unsigned flags = 3) {
    return {{{0, x, 128, {0}, {}}, {1, x + 256, 128, {0}, {}}},
            {},
            {{0, 0, 1, x + 128, 128, 0, {}, {}}},
            {{0, {0}, 0, flags, {x, 128, x + 257, 129}, {x - 16, 112, x + 273, 145}, {}}},
            {{0, {{0, 1}}, 0x41800000, 0xffffffff00000000ull, {x - 16, 112, x + 273, 145}, {}}},
            {1, -1, 0, 0, -1, 0},
            {{{0, 1}, {0}, {0}}}};
}
DocumentData command_fixture(const joint_oracle::Graph& g, int depth = 32, unsigned family = 0x22100000) {
    return decode_cel(joint_oracle::fixture(g, depth, family));
}
RegionSelection selection(int state) {
    RegionSelection s;
    s.state = SelectionLayerState(state);
    s.bounds = {0, 0, 64, 64};
    s.carrier_size = {64, 64};
    if (state >= 3) {
        auto mask = std::make_shared<BinaryMask>(64, 64);
        mask->set(8, 8);
        s.mask = std::move(mask);
    }
    return s;
}
void mode_matrix() {
    LineSmoothToolSettings tool;
    tool.smooth_level = 0;
    tool.smooth_corner = 0;
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (unsigned app : {0u, 1u, 0x20u, 0x21u})
                for (int owner_marker : {0, -9})
                    for (int state = 0; state <= 4; ++state)
                        for (int whole : {0, -7}) {
                            auto initial = command_fixture(straight(128, 0x10003), depth, family);
                            initial.layers[0].common.flags[3] = owner_marker;
                            // Plane marker is deliberately clear:9009 gates only visible/selected.
                            initial.layers[0].planes[0].common.flags[3] = 0;
                            const auto before = encode_cel(initial);
                            Document d(initial);
                            d.set_region_selection(selection(state));
                            const auto captured = d.region_selection;
                            tool.whole_line = whole;
                            const auto r = execute_vector_line_smooth_command(d, tool, {app});
                            const bool skip = !(app & 1) && owner_marker == 0 && state != 0;
                            const bool marked = !(app & 1) && owner_marker != 0;
                            const bool full = (app & 1) ? whole != 0 : owner_marker ? bool(app & 0x20) : state == 0;
                            check(r.handled && !r.cancelled && r.context_skipped == skip &&
                                      r.marked_curve_mode == marked && r.whole_line_mode == full,
                                  "9009 literal branch matrix preserves distinct whole/marked/skip policies");
                            check(r.performed == !skip && r.history_recorded == !skip &&
                                      r.processed_lines == std::uint64_t(!skip) && !r.storage_changed &&
                                      encode_cel(d.data) == before,
                                  "context-qualified processing owns no-delta history with exact source graph");
                            check(d.region_selection == captured,
                                  "current command preserves state4 and immutable selection carrier");
                            if (!skip) {
                                d.undo();
                                check(encode_cel(d.data) == before && d.region_selection == captured,
                                      "command Undo preserves current captured selection");
                                d.redo();
                                check(encode_cel(d.data) == before && d.region_selection == captured,
                                      "command Redo preserves current selection and no-delta graph");
                            }
                        }
    auto d = command_fixture(straight());
    d.layers[0].common.flags[3] = 1;
    const auto before = encode_cel(d);
    const auto unmarked = apply_vector_line_smooth_command(d, tool, {0}, selection(3));
    check(unmarked.handled && unmarked.marked_curve_mode && !unmarked.performed && encode_cel(d) == before,
          "marked command filters unmarked LC instead of substituting geometric selection");
    d = command_fixture(straight(128, 0x10003));
    d.layers[0].common.flags[3] = 1;
    RegionSelection ignored;
    ignored.state = SelectionLayerState::Mask;
    ignored.bounds = {0, 0, -1, -1};
    const auto marked = apply_vector_line_smooth_command(d, tool, {0}, ignored);
    check(marked.handled && marked.marked_curve_mode && marked.performed,
          "marked context skips geometric binding and does not consume stale missing mask payload");
}
void corner_boolean() {
    for (int value : {1, 2, -1, INT32_MIN})
        for (int depth : {32, 64}) {
            auto initial = command_fixture(straight(), depth);
            auto expected = command_fixture(straight(128, 2), depth);
            LineSmoothToolSettings tool;
            tool.smooth_level = 0;
            tool.smooth_corner = value;
            tool.whole_line = -3;
            Document d(initial);
            const auto before = encode_cel(initial);
            const auto wanted = encode_cel(expected);
            const auto r = execute_vector_line_smooth_command(d, tool);
            check(r.handled && r.performed && r.storage_changed && r.history_recorded && encode_cel(d.data) == wanted,
                  "raw SmoothCorner nonzero2 and negative values lower to selector1 representation write");
            d.undo();
            check(encode_cel(d.data) == before, "corner boolean write Undo restores linear MC flag");
            d.redo();
            check(encode_cel(d.data) == wanted && encode_cel(decode_cel(wanted)) == wanted,
                  "corner boolean representation write Redo and reopen preserve full literal graph");
        }
}
void carrier_dpi_scopes() {
    for (int depth : {32, 64})
        for (int state : {3, 4})
            for (auto scale : std::array<std::array<int, 2>, 3>{{{576, 33}, {72, 5}, {216, 13}}}) {
                auto original = command_fixture(straight(), depth), wanted = command_fixture(straight(128, 2), depth);
                RegionSelection selected;
                selected.state = SelectionLayerState(state);
                selected.origin = {-1, -1};
                selected.carrier_dpi = scale[0];
                selected.carrier_size = {64, 64};
                selected.bounds = {scale[1], scale[1], 1, 1};
                auto mask = std::make_shared<BinaryMask>(64, 64);
                mask->set(scale[1], scale[1]);
                mask->set(63, 63);
                selected.mask = mask;
                Document d(original);
                d.set_region_selection(selected);
                LineSmoothToolSettings settings;
                settings.smooth_level = 0;
                settings.smooth_corner = 1;
                settings.whole_line = 1;
                const auto r = execute_vector_line_smooth_command(d, settings, {1});
                check(
                    r.handled && r.performed && r.history_recorded && encode_cel(d.data) == encode_cel(wanted),
                    "Smooth actual4x, half and fractional DPI bitmap admits the selected LC with negative floor offset");
                check(d.region_selection == selected, "Smooth keeps original carrier DPI bounds and physical bits");
                d.undo();
                check(encode_cel(d.data) == encode_cel(original), "DPI-aware Smooth Undo restores complete input");
                d.redo();
                check(encode_cel(d.data) == encode_cel(wanted), "DPI-aware Smooth Redo restores independent output");
            }
}
void translated_mask() {
    for (int state : {3, 4})
        for (int depth : {32, 64})
            for (bool hit : {false, true}) {
                auto initial = command_fixture(straight(2048), depth);
                initial.layers[0].common.x = 5;
                initial.layers[0].common.y = -3;
                RegionSelection s;
                s.state = SelectionLayerState(state);
                s.bounds = {0, 0, 16, 16};
                s.origin = {125, -3};
                s.carrier_size = {16, 16};
                auto mask = std::make_shared<BinaryMask>(16, 16);
                mask->set(0, 7);
                mask->set(15, 9);
                if (hit)
                    mask->set(8, 8);
                s.mask = mask;
                const auto before = encode_cel(initial);
                Document d(initial);
                d.set_region_selection(s);
                LineSmoothToolSettings tool;
                tool.smooth_level = 0;
                tool.whole_line = 1;
                const auto r = execute_vector_line_smooth_command(d, tool);
                check(r.handled && r.performed == hit && r.history_recorded == hit && encode_cel(d.data) == before,
                      "actual translated16x16 mask carrier admits outside-owner geometry only at selected samples");
                check(d.region_selection.mask == s.mask && mask->test(0, 7) && mask->test(15, 9) &&
                          mask->test(8, 8) == hit,
                      "selection carrier is borrowed without rematerializing or mutating original bits");
                if (hit)
                    check(r.dirty == Rect{131, 3, 21, 5},
                          "native public owner-local damage receives owner origin once");
            }
    auto original = command_fixture(straight());
    LineSmoothToolSettings tool;
    tool.smooth_level = 0;
    RegionSelection stale;
    stale.state = SelectionLayerState::FullPlane;
    stale.bounds = {INT32_MAX, INT32_MAX, -1, -1};
    const auto full = apply_vector_line_smooth_command(original, tool, {1}, stale);
    check(full.handled && full.performed, "state1 resets scope without reading stale bounds or bitmap");
    for (bool hit : {false, true}) {
        auto d = command_fixture(straight());
        d.layers[0].common.x = -7;
        d.layers[0].common.y = 11;
        auto s = rectangle_selection({0, 0, 1, 1}, {hit ? 1 : 100, 19});
        const auto r = apply_vector_line_smooth_command(d, tool, {1}, s);
        check(r.handled && r.performed == hit, "rectangle selection origin subtracts owner origin exactly once");
    }
}
void actual_width_merge() {
    // Independent full S1 width-remapping literals from the native Smooth
    // solver/writer contract. Command selection hits the physical shared node.
    const joint_oracle::Graph source{{{0, 0, 0, {0}, {}}, {1, 64, 0, {0, 1}, {}}, {2, 256, 0, {1}, {}}},
                                     {{0, 0, 0x40000000, {}},
                                      {1, 0x3f000000, 0x40800000, {}},
                                      {2, 0x3f800000, 0x40c00000, {}},
                                      {3, 0, 0x41200000, {}},
                                      {4, 0x3f000000, 0x41400000, {}},
                                      {5, 0x3f800000, 0x41600000, {}}},
                                     {{0, 0, 1, 32, 0, 0, {0, 1, 2}, {}}, {1, 1, 2, 160, 0, 0, {3, 4, 5}, {}}},
                                     {{0, {0, 1}, 0, 0, {0, 0, 257, 1}, {-160, -224, 481, 225}, {}}},
                                     {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {-160, -224, 481, 225}, {}}},
                                     {2, 5, 1, 0, -1, 0},
                                     {{{0, 1, 2}, {0}, {0}}}};
    const joint_oracle::Graph expected{{{0, 0, 0, {1}, {}}, {2, 256, 0, {1}, {}}},
                                       {{3, 0, 0x40000000, {}},
                                        {5, 0x3e800000, 0x40c00000, {}},
                                        {6, 0x3f200000, 0x41400000, {}},
                                        {7, 0x3f800000, 0x41600000, {}}},
                                       {{1, 0, 2, 64, 0, 0, {3, 5, 6, 7}, {}}},
                                       {{0, {1}, 0, 0, {0, 0, 257, 1}, {-224, -224, 481, 225}, {}}},
                                       {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {-224, -224, 481, 225}, {}}},
                                       {2, 7, 1, 0, -1, 0},
                                       {{{0, 2}, {0}, {0}}}};
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u}) {
            auto initial = command_fixture(source, depth, family), wanted = command_fixture(expected, depth, family);
            initial.layers[0].common.x = wanted.layers[0].common.x = 5;
            initial.layers[0].common.y = wanted.layers[0].common.y = -3;
            Document d(initial);
            d.set_region_selection(rectangle_selection({0, 0, 1, 1}, {9, -3}));
            const auto selection = d.region_selection;
            const auto before = encode_cel(initial), after = encode_cel(wanted);
            LineSmoothToolSettings tool;
            tool.smooth_level = 1;
            tool.whole_line = 0;
            const auto r = execute_vector_line_smooth_command(d, tool);
            check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.processed_lines == 1 &&
                      !r.whole_line_mode && !r.marked_curve_mode && r.dirty == Rect{-10, -18, 47, 31},
                  "translated local rectangle drives actual scoped fit/profile merge and document damage");
            check(encode_cel(d.data) == after && encode_cel(decode_cel(after)) == after,
                  "command publishes complete independent right-SC and F32 profile identities/H/material literal");
            d.undo();
            check(encode_cel(d.data) == before && d.region_selection == selection,
                  "actual scoped merge Undo restores all pools without changing current selection");
            d.redo();
            check(encode_cel(d.data) == after && d.region_selection == selection,
                  "actual scoped merge Redo restores full native graph and selection");
        }
}
void atomicity_and_save() {
    auto initial = command_fixture(straight());
    LineSmoothToolSettings tool;
    tool.smooth_level = 0;
    tool.smooth_corner = 1;
    const auto before = encode_cel(initial);
    Document d(initial);
    std::stop_source stop;
    stop.request_stop();
    auto r = execute_vector_line_smooth_command(d, tool, {}, stop.get_token());
    check(r.cancelled && !r.performed && !d.can_undo() && encode_cel(d.data) == before,
          "cancelled local command leaves graph and history atomic");
    RegionSelection missing;
    missing.state = SelectionLayerState::Mask;
    missing.bounds = {0, 0, 64, 64};
    r = apply_vector_line_smooth_command(initial, tool, {1}, missing);
    check(!r.handled && !r.performed && encode_cel(initial) == before,
          "missing actual mask rejects without bounded-box substitution");
    auto ignored = tool;
    ignored.smooth_level = INT32_MIN;
    r = apply_vector_line_smooth_command(initial, ignored, {1, false}, RegionSelection{SelectionLayerState(9)});
    check(r.handled && r.context_skipped && !r.performed && !r.storage_changed && encode_cel(initial) == before,
          "disabled native runtime target gate skips before invalid settings and selection payload consumption");
    r = execute_vector_line_smooth_command(d, ignored, {0, false});
    check(r.handled && r.context_skipped && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before,
          "disabled runtime gate does not invent processed history or alter persisted owner flags");
    auto huge = command_fixture(straight());
    huge.layers[0].common.x = INT32_MAX;
    const auto huge_before = encode_cel(huge);
    r = apply_vector_line_smooth_command(huge, tool);
    check(!r.handled && !r.performed && encode_cel(huge) == huge_before,
          "document dirty overflow rolls back staged representation writes");
    r = apply_vector_line_smooth_command(initial, tool, {1}, RegionSelection{SelectionLayerState(9)});
    check(!r.handled && !r.performed && encode_cel(initial) == before,
          "invalid captured selection state rejects atomically");
    const auto path =
        std::filesystem::temp_directory_path() / ("retas-smooth-command-" + std::to_string(getpid()) + ".cel");
    r = execute_vector_line_smooth_command(d, tool);
    check(r.history_recorded && d.modified(), "actual command representation write dirties document");
    const auto expected = encode_cel(d.data);
    d.save(path);
    check(!d.modified() && encode_cel(decode_cel(read_file(path))) == expected,
          "actual disk save and reopen retain command topology and MC class");
    std::filesystem::remove(path);
}
}  // namespace
int main() {
    try {
        mode_matrix();
        corner_boolean();
        translated_mask();
        carrier_dpi_scopes();
        actual_width_merge();
        atomicity_and_save();
        std::cout << "PASS " << checks << " local SmoothLine command checks\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "after " << checks << ": " << ex.what() << '\n';
        return 1;
    }
}
