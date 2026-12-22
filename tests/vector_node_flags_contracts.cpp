#include "retas/vector_node_flags.hpp"
#include "retas/fill.hpp"
#include "retas/vector_geometry.hpp"
#include "vector_joint_line_fixture.hpp"
#include <iostream>
#include <stop_token>
#include <unistd.h>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
joint_oracle::Graph isolated() {
    return joint_oracle::cases.front().source;
}
DocumentData data_fixture(const joint_oracle::Graph& graph, int depth = 32, unsigned family = 0x22100000) {
    return decode_cel(joint_oracle::fixture(graph, depth, family));
}
void same_graph(const DocumentData& actual, const joint_oracle::Graph& expected, int depth, unsigned family) {
    const auto wanted = encode_cel(data_fixture(expected, depth, family));
    check(encode_cel(actual) == wanted,
          "literal full CEL preserves geometry pools IDs suffixes material caches and owners");
    check(encode_cel(decode_cel(wanted)) == wanted, "literal edited graph save encoding reopens exactly");
}
void isolated_matrix() {
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (bool set : {false, true})
                for (int selector : {0, 1}) {
                    auto source = isolated();
                    for (auto& model : source.models)
                        model.flags = set ? 0x40000003 : 0x4000000f;
                    source.lines[0].members[0][1] = selector;
                    source.lines[1].members[0][1] = selector;
                    auto expected = source;
                    for (auto& model : expected.models)
                        model.flags = set ? 0x4000000f : 0x40000003;
                    Document d(data_fixture(source, depth, family));
                    const auto before = encode_cel(d.data);
                    const auto r = execute_vector_node_flags(d, {set, 1});
                    if (!r.handled)
                        std::cerr << r.error << '\n';
                    check(r.handled && r.performed && r.storage_changed && r.history_recorded && !r.marked_curve_mode,
                          "full-context set and clear admit both isolated LCs");
                    check(r.changed_nodes == 2 && r.processed_lines == 2 && r.dirty == Rect{-2, 6, 25, 5},
                          "native full processing counts and expanded RVVecDraw host dirty literal");
                    same_graph(d.data, expected, depth, family);
                    d.undo();
                    check(encode_cel(d.data) == before, "Undo restores original side words");
                    d.redo();
                    same_graph(d.data, expected, depth, family);
                    const auto no_delta = execute_vector_node_flags(d, {set, 1});
                    check(no_delta.performed && !no_delta.storage_changed && no_delta.history_recorded &&
                              no_delta.changed_nodes == 0,
                          "matching flags still rebuild and append native processed history");
                }
}
void clip_matrix() {
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (bool set : {false, true})
                for (int selector : {0, 1})
                    for (bool end : {false, true}) {
                        auto source = isolated();
                        for (auto& model : source.models)
                            model.flags = set ? 3 : 15;
                        source.lines[0].members[0][1] = selector;
                        auto expected = source;
                        expected.models[0].flags = set ? (end ? 11 : 7) : (end ? 7 : 11);
                        Document d(data_fixture(source, depth, family));
                        const auto scope = rectangle_selection({end ? 8 : 0, 8, 1, 1});
                        d.set_region_selection(scope);
                        const auto r = execute_vector_node_flags(d, {set, 1});
                        check(r.handled && r.performed && r.processed_lines == 1 && r.changed_nodes == 1 &&
                                  !r.marked_curve_mode,
                              "clip selects one physical MC side independently of LC selector");
                        same_graph(d.data, expected, depth, family);
                        check(d.region_selection == scope, "flag execution preserves captured selection");
                        d.undo();
                        check(d.region_selection == scope, "Undo preserves current selection context");
                    }
    Document d(data_fixture(isolated()));
    d.set_region_selection(rectangle_selection({3, 8, 1, 1}));
    const auto before = encode_cel(d.data);
    const auto r = execute_vector_node_flags(d, {true, 1});
    check(r.performed && r.processed_lines == 1 && r.changed_nodes == 0 && !r.storage_changed && r.history_recorded &&
              encode_cel(d.data) == before,
          "interior-only LC admission records rebuild history despite neither physical side probe passing");
}
void marked_matrix() {
    for (int state = 0; state <= 4; ++state)
        for (unsigned app : {0u, 1u, 2u, 3u})
            for (bool owner_scope : {false, true}) {
                auto source = isolated();
                source.models[0].flags |= 0x10000;
                Document d(data_fixture(source));
                d.data.layers[0].common.flags[3] = owner_scope;
                d.data.layers[0].planes[0].common.flags[3] = 1;
                RegionSelection selection;
                selection.state = SelectionLayerState(state);
                selection.bounds = {0, 8, 1, 1};
                auto mask = std::make_shared<BinaryMask>(64, 64);
                mask->set(0, 8);
                selection.mask = mask;
                d.set_region_selection(selection);
                const bool marked = !(app & 1) && (state != 0 || owner_scope);
                const auto r = execute_vector_node_flags(d, {true, app});
                check(r.handled && r.performed && r.marked_curve_mode == marked,
                      "app bit0 selection marker owner marker derived native branch matrix");
                const auto a = decode_vector_line_archive(d.data.layers[0]);
                check(a.models[0].value.flags == (marked ? 0x1000fu : (state < 2 ? 0x1000fu : 0x10007u)),
                      "marked toggles both bits while configured clip toggles only start");
                check(a.models[1].value.flags == (marked || state >= 2 ? 3u : 15u),
                      "unmarked LC exclusion distinct from fullclip LC processing");
            }
    auto source = joint_oracle::cases.front().expected;
    source.models[0].flags |= 0x10000;
    auto expected = source;
    for (auto& m : expected.models)
        m.flags |= 12;
    Document d(data_fixture(source));
    d.data.layers[0].planes[0].common.flags[3] = 1;
    d.set_region_selection(full_selection(64, 64));
    const auto r = execute_vector_node_flags(d, {true, 0});
    auto wanted = data_fixture(expected);
    wanted.layers[0].planes[0].common.flags[3] = 1;
    check(r.handled && r.marked_curve_mode && r.changed_nodes == 2 && r.processed_lines == 1,
          "one marked MC admits all MC nodes in that LC");
    check(encode_cel(d.data) == encode_cel(wanted),
          "marked curve whole-MC flags exact literal with shared collinear joint");
}
void origins_and_masks() {
    auto source = isolated();
    auto original = data_fixture(source);
    original.layers[0].common.x = 5;
    original.layers[0].common.y = -2;
    auto expected = source;
    expected.models[0].flags = 7;
    auto wanted = data_fixture(expected);
    wanted.layers[0].common.x = 5;
    wanted.layers[0].common.y = -2;
    Document d(original);
    d.set_region_selection(rectangle_selection({-1, 8, 1, 1}, {6, -2}));
    auto r = execute_vector_node_flags(d, {true, 1});
    check(r.handled && r.changed_nodes == 1 && r.dirty == Rect{3, 4, 13, 5},
          "selection owner delta applied once and expanded dirty mapped back to document origin");
    check(encode_cel(d.data) == encode_cel(wanted), "translated rectangle exact graph");
    RegionSelection selection;
    selection.state = SelectionLayerState::Mask;
    selection.bounds = {0, 0, 16, 16};
    selection.origin = {4, -2};
    auto mask = std::make_shared<BinaryMask>(16, 16);
    mask->set(1, 8);
    selection.mask = mask;
    d = Document(original);
    d.set_region_selection(selection);
    r = execute_vector_node_flags(d, {true, 1});
    check(r.handled && r.changed_nodes == 1 && encode_cel(d.data) == encode_cel(wanted),
          "independent-size translated immutable mask carrier probes physical first endpoint");
    mask = std::make_shared<BinaryMask>(16, 16);
    mask->set(4, 8);
    selection.mask = mask;
    d = Document(original);
    d.set_region_selection(selection);
    r = execute_vector_node_flags(d, {true, 1});
    check(r.handled && r.performed && r.changed_nodes == 0 && r.history_recorded && !r.storage_changed,
          "mask interior samples admit LC while endpoint holes leave both flags intact");
    mask = std::make_shared<BinaryMask>(16, 16);
    mask->materialize_block(0, 0);
    selection.mask = mask;
    d = Document(original);
    d.set_region_selection(selection);
    r = execute_vector_node_flags(d, {true, 1});
    check(r.handled && !r.performed && !d.can_undo(),
          "empty selected-bit extent ignores physically allocated mask blocks");
}
void carrier_dpi_scopes() {
    for (int depth : {32, 64})
        for (int state : {3, 4})
            for (auto scale : std::array<std::array<int, 3>, 3>{{{576, 1, 33}, {72, 1, 5}, {216, 1, 13}}}) {
                auto original = data_fixture(isolated(), depth);
                original.layers[0].common.x = 5;
                original.layers[0].common.y = -2;
                auto expected = isolated();
                expected.models[0].flags = 7;
                auto wanted = data_fixture(expected, depth);
                wanted.layers[0].common = original.layers[0].common;
                RegionSelection selection;
                selection.state = SelectionLayerState(state);
                selection.origin = {4, -3};
                selection.carrier_dpi = scale[0];
                selection.carrier_size = {64, 64};
                selection.bounds = {scale[1], scale[2], 1, 1};
                auto mask = std::make_shared<BinaryMask>(64, 64);
                mask->set(scale[1], scale[2]);
                mask->set(63, 63);
                selection.mask = mask;
                Document d(original);
                d.set_region_selection(selection);
                const auto result = execute_vector_node_flags(d, {true, 1});
                check(
                    result.handled && result.changed_nodes == 1 && result.history_recorded &&
                        encode_cel(d.data) == encode_cel(wanted),
                    "4x, half and fractional mask DPI use staged scale and negative floor origin to set only physical start");
                check(d.region_selection == selection, "node flag DPI binding preserves physical mask and stray bits");
                d.undo();
                check(encode_cel(d.data) == encode_cel(original), "DPI-aware node flag Undo restores original fields");
                d.redo();
                check(encode_cel(d.data) == encode_cel(wanted),
                      "DPI-aware node flag Redo restores independent complete CEL");
                for (double invalid : {-1.0, std::numeric_limits<double>::infinity()}) {
                    Document bad(original);
                    selection.carrier_dpi = invalid;
                    bad.set_region_selection(selection);
                    const auto before = encode_cel(bad.data);
                    const auto r = execute_vector_node_flags(bad, {true, 1});
                    check(!r.handled && !r.performed && !bad.can_undo() && encode_cel(bad.data) == before,
                          "invalid consumed mask DPI rejects atomically");
                }
            }
}
void endpoint_lifecycle() {
    // Independently recovered5B5290 unequal-width fan literals, also exercised
    // by the shared endpoint contracts. This public operation must actually
    // drive5B7D70, allocate CPs and update the unprocessed neighbor's cache.
    const std::array<std::array<int, 2>, 3> rays{{{-120, -44}, {0, -128}, {120, -44}}};
    const std::array<std::array<std::uint32_t, 14>, 3> first{
        {{2, 0, 0, 0, 256, 260, 255, 260, 254, 261, 0, 0, 255, 252},
         {3, 0, 0, 0, 248, 260, 0, 0, 0, 0, 0, 0, 255, 252},
         {4, 0, 0, 0, 256, 260, 0, 0, 232, 260, 0, 0, 255, 252}}};
    const std::array<std::array<std::uint32_t, 14>, 3> second{
        {{0, 2, 0, 0, 258, 248, 0, 0, 254, 261, 254, 262, 253, 263},
         {0, 3, 0, 0, 264, 255, 0, 0, 0, 0, 0, 0, 248, 260},
         {0, 4, 0, 0, 258, 263, 0, 0, 232, 260, 0, 0, 253, 248}}};
    const std::array<std::array<int, 4>, 3> first_stroke{
        {{252, 252, 389, 262}, {248, 252, 389, 261}, {232, 252, 389, 261}}};
    const std::array<std::array<int, 4>, 3> neighbor_stroke{
        {{127, 203, 266, 266}, {247, 119, 266, 266}, {232, 203, 386, 266}}};
    for (int kind = 0; kind < 3; ++kind)
        for (int depth : {32, 64})
            for (unsigned family : {0x22100000u, 0x24400000u}) {
                const auto ray = rays[kind];
                const int ex = 256 + ray[0], ey = 256 + ray[1];
                joint_oracle::Graph source{{{0, 256, 256, {0, 1}, {}}, {1, 384, 256, {0}, {}}, {2, ex, ey, {1}, {}}},
                                           {},
                                           {{0, 0, 1, 272, 256, 0, {}, {}}, {1, 0, 2, 256, 256, 1, {}, {}}},
                                           {{0, {0}, 0, 0x10003, {256, 256, 385, 257}, {252, 252, 389, 261}, {}},
                                            {1,
                                             {1},
                                             1,
                                             7,
                                             {std::min(256, ex), ey, std::max(256, ex) + 1, 257},
                                             {std::min(256, ex) - 8, ey - 8, std::max(256, ex) + 9, 265},
                                             {}}},
                                           {{0, {{0, 1}}, 0x40820000, 0x123400000000ffffull, {252, 252, 389, 261}, {}},
                                            {1,
                                             {{1, 1}},
                                             0x41010000,
                                             0x98760000ffff0000ull,
                                             {std::min(256, ex) - 8, ey - 8, std::max(256, ex) + 9, 265},
                                             {}}},
                                           {2, -1, 1, 1, -1, 1},
                                           {{{0, 1, 2}, {0, 1}, {0, 1}}}};
                auto initial = data_fixture(source, depth, family);
                initial.layers[0].planes[0].common.flags[3] = 1;
                Document d(initial);
                d.set_region_selection(full_selection(64, 64));
                const auto before = encode_cel(d.data);
                auto expected = decode_vector_line_archive(initial.layers[0]);
                expected.models[0].value.flags = 0x1000f;
                expected.models[0].value.crosspoints = {0, -1};
                expected.models[1].value.crosspoints = {1, -1};
                expected.crosspoints = {{0, {first[kind]}, {}}, {1, {second[kind]}, {}}};
                expected.high_water[4] = 1;
                for (int i = 0; i < 4; ++i) {
                    expected.models[0].value.scalars[4 + i] = first_stroke[kind][i];
                    expected.models[1].value.scalars[4 + i] = neighbor_stroke[kind][i];
                }
                const auto& a = first_stroke[kind];
                const auto& b = neighbor_stroke[kind];
                expected.lines[0].value.archived_bounds = {a[0], a[1], a[2], a[3]};
                expected.lines[1].value.archived_bounds = {b[0], b[1], b[2], b[3]};
                auto wanted = initial;
                wanted.layers[0].specific = encode_vector_line_archive(expected);
                const auto r = execute_vector_node_flags(d, {true, 0});
                check(r.handled && r.performed && r.processed_lines == 1 && r.changed_nodes == 1 && r.history_recorded,
                      "marked command drives actual shared endpoint fan while leaving neighbor LC unprocessed");
                if (encode_cel(d.data) != encode_cel(wanted)) {
                    const auto actual = decode_vector_line_archive(d.data.layers[0]);
                    for (const auto& m : actual.models) {
                        std::cerr << "MC " << m.index << ":";
                        for (auto v : m.value.scalars)
                            std::cerr << ' ' << v;
                        std::cerr << '\n';
                    }
                }
                check(
                    encode_cel(d.data) == encode_cel(wanted),
                    "complete CP pool words IDs H selected full cache and neighbor incremental cache match independent literals");
                check(d.data.layers[0].runtime_vector_high_water[4] == 1,
                      "CP allocator high-water publishes alongside persistent graph");
                d.undo();
                check(encode_cel(d.data) == before && !d.data.layers[0].runtime_vector_high_water[4],
                      "Undo restores empty CP pool and original runtime allocator");
                d.redo();
                check(encode_cel(d.data) == encode_cel(wanted) && d.data.layers[0].runtime_vector_high_water[4] == 1,
                      "Redo restores CP graph and runtime allocator atomically");
            }
}
void disk_save() {
    const auto path =
        std::filesystem::temp_directory_path() / ("retas-node-flags-" + std::to_string(getpid()) + ".cel");
    Document d(data_fixture(isolated()));
    const auto r = execute_vector_node_flags(d, {true, 1});
    check(r.history_recorded && d.modified(), "flag edit dirties save state");
    const auto expected = encode_cel(d.data);
    d.save(path);
    const auto reopened = decode_cel(read_file(path));
    check(encode_cel(reopened) == expected && !d.modified(),
          "actual disk save clears dirty and decoded side flags reopen");
    std::filesystem::remove(path);
}
void saved_cache_history() {
    auto source = isolated();
    for (auto& m : source.models) {
        m.center = {};
        m.stroke = {};
    }
    for (auto& l : source.lines)
        l.bounds = {};
    auto expected = isolated();
    for (auto& m : expected.models)
        m.flags = 15;
    Document d(data_fixture(source));
    const auto before = encode_cel(d.data);
    const auto r = execute_vector_node_flags(d, {true, 1});
    check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.processed_lines == 2,
          "empty saved LC/MC bounds cannot suppress admitted command cache rebuilding or history");
    same_graph(d.data, expected, 32, 0x22100000);
    d.undo();
    check(encode_cel(d.data) == before,
          "empty saved cache transaction Undo restores raw input rather than regenerated caches");
    d.redo();
    same_graph(d.data, expected, 32, 0x22100000);
    source = isolated();
    source.vertices[1].x = source.vertices[0].x;
    source.subs[0].x = source.vertices[0].x;
    source.lines[0].width = 0;
    source.models[0].center = {0, 128, 1, 129};
    source.models[0].stroke = {0, 128, 1, 129};
    source.lines[0].bounds = {0, 128, 1, 129};
    d = Document(data_fixture(source));
    const auto degenerate_before = encode_cel(d.data);
    const auto degenerate = execute_vector_node_flags(d, {true, 1});
    check(degenerate.handled && degenerate.performed && degenerate.history_recorded,
          "zero-width coincident physical endpoints still process and own history");
    d.undo();
    check(encode_cel(d.data) == degenerate_before, "degenerate admitted edit remains undoable");
}
void draw_damage_literals() {
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (int y : {0, 128}) {
                // Radius1 produces fractional negative raw edges after44D560. Native
                // __ftol2 maps-17/16 to-1, so a floor-based mapping yields a wrong ROI.
                joint_oracle::Graph source{
                    {{0, 0, y, {0}, {}}, {1, 128, y, {0}, {}}},
                    {},
                    {{0, 0, 1, 64, y, 0, {}, {}}},
                    {{0, {0}, 0, 3, {0, y, 129, y + 1}, {-1, y - 1, 130, y + 2}, {}}},
                    {{0, {{0, 1}}, 0x3f800000, 0x123400000000ffffull, {-1, y - 1, 130, y + 2}, {}}},
                    {1, -1, 0, 0, -1, 0},
                    {{{0, 1}, {0}, {0}}}};
                auto expected = source;
                expected.models[0].flags = 15;
                Document d(data_fixture(source, depth, family));
                const auto r = execute_vector_node_flags(d, {true, 1});
                check(
                    r.handled && r.performed && r.dirty == (y ? Rect{-1, 6, 11, 4} : Rect{-1, -1, 11, 3}),
                    "raw one-pixel draw expansion then host truncation handles negative fractional edges and right/bottom increment exactly");
                same_graph(d.data, expected, depth, family);
            }
}
void gates_and_atomicity() {
    for (unsigned alias : {0x21210001u, 0x21220001u}) {
        Document d(data_fixture(isolated()));
        auto& p = d.data.layers[0].planes[0];
        p.family = alias;
        p.common.flags[0] = 1;
        p.common.flags[3] = 0;
        p.common.opacity_mode = 4;
        d.data.layers[0].common.flags[0] = 1;
        const auto r = execute_vector_node_flags(d, {true, 1});
        check(r.handled && r.performed,
              "native clip uses selected-visible VertLine independent of busy scope and opacity");
    }
    for (int gate : {1, 2}) {
        Document d(data_fixture(isolated()));
        d.data.layers[0].planes[0].common.flags[gate] = 0;
        const auto before = encode_cel(d.data);
        const auto r = execute_vector_node_flags(d, {true, 1});
        check(r.handled && !r.performed && !d.can_undo() && encode_cel(d.data) == before,
              "missing physical CPlane gate yields atomic no processing");
    }
    {
        Document pure(data_fixture(isolated()));
        auto& p = pure.data.layers[0].planes[0];
        p.family = 0x21110001;
        Writer ids;
        joint_oracle::refs(ids, {0, 1});
        p.specific = ids.data;
        const auto before = encode_cel(pure.data);
        const auto r = execute_vector_node_flags(pure, {true, 1});
        check(r.handled && !r.performed && !pure.can_undo() && encode_cel(pure.data) == before,
              "generic pure Line sibling is outside actual VertLine command RTTI");
    }
    {
        auto source = joint_oracle::cases[1].source;
        auto expected = source;
        for (auto& m : expected.models)
            m.flags = 15;
        Document multiple(data_fixture(source));
        const auto r = execute_vector_node_flags(multiple, {true, 1});
        check(r.handled && r.processed_lines == 2 && r.changed_nodes == 2,
              "eligible independent VertLine planes share one processed transaction");
        same_graph(multiple.data, expected, 32, 0x22100000);
    }
    {
        Document full(data_fixture(isolated()));
        RegionSelection ignored;
        ignored.state = SelectionLayerState::FullPlane;
        ignored.bounds = {INT32_MAX, INT32_MAX, -1, -1};
        full.set_region_selection(ignored);
        const auto r = execute_vector_node_flags(full, {true, 1});
        check(r.handled && r.processed_lines == 2,
              "kind1 resets probing context without consuming stale rectangle payload");
    }
    Document d(data_fixture(isolated()));
    d.set_region_selection(full_selection(64, 64));
    const auto marked = execute_vector_node_flags(d, {true, 0});
    check(marked.handled && !marked.performed && !d.can_undo(),
          "marked mode requires per-plane scope marker even when global marker active");
    auto original = data_fixture(isolated());
    original.layers[0].common.resolution = 72;
    const auto before = encode_cel(original);
    auto r = apply_vector_node_flags(original, {true, 1});
    check(!r.handled && !r.performed && encode_cel(original) == before,
          "crossDPI rejection publishes no partial flag graph");
    original = data_fixture(isolated());
    RegionSelection missing;
    missing.state = SelectionLayerState::Mask;
    missing.bounds = {0, 0, 64, 64};
    const auto missing_before = encode_cel(original);
    r = apply_vector_node_flags(original, {true, 1}, missing);
    check(!r.handled && encode_cel(original) == missing_before, "missing mask carrier explicitly rejects atomically");
    std::stop_source stop;
    stop.request_stop();
    r = apply_vector_node_flags(original, {true, 1}, {}, stop.get_token());
    check(r.cancelled && !r.performed && !r.storage_changed && encode_cel(original) == missing_before,
          "pre-cancelled direct apply preserves all archives");
    d = Document(original);
    r = execute_vector_node_flags(d, {true, 1}, stop.get_token());
    check(r.cancelled && !d.can_undo() && encode_cel(d.data) == missing_before,
          "cancelled execute preserves data and history");
    auto a = decode_vector_line_archive(original.layers[0]);
    a.subcurves[1].value.control_x = INT32_MAX;
    a.models[1].value.flags &= ~1u;
    original.layers[0].specific = encode_vector_line_archive(a);
    const auto invalid_before = encode_cel(original);
    d = Document(original);
    r = execute_vector_node_flags(d, {true, 1});
    check(!r.handled && !r.performed && !d.can_undo() && encode_cel(d.data) == invalid_before,
          "later invalid admitted LC rolls back previously staged flags and caches");
    original = data_fixture(isolated());
    a = decode_vector_line_archive(original.layers[0]);
    a.crosspoints.push_back({0, {}, {}});
    a.high_water[4] = 0;
    a.models[0].value.crosspoints[0] = 0;
    a.models[1].value.crosspoints[0] = 0;
    original.layers[0].specific = encode_vector_line_archive(a);
    const auto shared_before = encode_cel(original);
    r = apply_vector_node_flags(original, {true, 1});
    check(!r.handled && r.error.find("shared CP") != std::string::npos && encode_cel(original) == shared_before,
          "shared CP owner rejected before endpoint release or fan overwrite");
    original = data_fixture(isolated());
    a = decode_vector_line_archive(original.layers[0]);
    VectorCrosspoint cp;
    cp.words[0] = cp.words[1] = 3;
    cp.words[4] = 0;
    cp.words[5] = 144;
    cp.words[12] = 0;
    cp.words[13] = 112;
    a.crosspoints = {{7, cp, {0xcb}}};
    a.high_water[4] = 99;
    a.models[0].value.crosspoints = {7, 7};
    a.models[0].value.flags |= 0x30;
    original.layers[0].specific = encode_vector_line_archive(a);
    d = Document(original);
    const auto alias_before = encode_cel(original);
    r = execute_vector_node_flags(d, {true, 1});
    a = decode_vector_line_archive(d.data.layers[0]);
    check(r.handled && r.performed && r.history_recorded && a.crosspoints.size() == 1 && a.crosspoints[0].index == 7 &&
              a.crosspoints[0].suffix == Bytes{0xcb} && a.models[0].value.crosspoints == std::array<int, 2>{7, 7},
          "retained same-MC endpoint alias rewrites existing CP without splitting identity or losing suffix");
    d.undo();
    check(encode_cel(d.data) == alias_before, "retained same-MC alias rewrite restores exact descriptors on Undo");
    a.models[0].value.flags &= ~0x30u;
    original.layers[0].specific = encode_vector_line_archive(a);
    d = Document(original);
    const auto release_before = encode_cel(original);
    r = execute_vector_node_flags(d, {false, 1});
    check(!r.handled && !r.performed && !r.history_recorded &&
              r.error.find("shared endpoint CP") != std::string::npos && !d.can_undo() &&
              encode_cel(d.data) == release_before,
          "unsupported same-MC alias release rejects atomically with both descriptors and flags retained");
}
}  // namespace
int main() {
    try {
        isolated_matrix();
        clip_matrix();
        marked_matrix();
        origins_and_masks();
        carrier_dpi_scopes();
        endpoint_lifecycle();
        disk_save();
        saved_cache_history();
        draw_damage_literals();
        gates_and_atomicity();
        std::cout << "PASS " << checks << " vector node side flag contracts\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "after " << checks << ": " << ex.what() << '\n';
        return 1;
    }
}
