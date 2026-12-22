#include "vector_load_expectations.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_select_whole_clear_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <algorithm>
#include <iostream>
namespace {
using namespace retas;
namespace f = select_whole_fixture;
std::size_t checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
void retain_source(DocumentData& q, const DocumentData& source) {
    q.original = source.original;
    q.original_content = source.original_content;
    for (std::size_t i = 0; i < q.layers.size(); ++i) {
        q.layers[i].opaque_record = source.layers[i].opaque_record;
        for (std::size_t j = 0; j < q.layers[i].planes.size(); ++j)
            q.layers[i].planes[j].opaque_record = source.layers[i].planes[j].opaque_record;
    }
}
void complete(const DocumentData& actual, const DocumentData& wanted) {
    check(encode_cel(actual) == encode_cel(wanted) && modal_detail::data_same(actual, wanted),
          "Select marked Whole complete independent CEL/H/metadata preserves all unrelated fields");
    const auto reopened = decode_cel(encode_cel(actual));
    check(encode_cel(reopened) == retas_test::load_expectation::file(encode_cel(wanted)),
          "Select marked Whole reopens complete native CEL");
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth), again = reopened.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const auto pixel = x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(255, 0, 0) : Pixel{};
                check(image.pixel(x, y) == pixel && again.pixel(x, y) == pixel,
                      "Select marked Whole current/reopened full RGBA retains independent red Face map");
            }
    }
}
void exercise(const DocumentData& source, const DocumentData& literal, const RegionSelection& selection, unsigned flags,
              bool hit, VectorBounds dirty = pure_clear_research_v2::lc_saved) {
    auto wanted = literal;
    retain_source(wanted, source);
    VectorClearMenuOptions options{flags, true};
    check(can_clear_vector_menu(source, options, selection),
          "caller-enabled Select marked Whole admits the actual nonFull selection");
    auto direct = source;
    const auto r = apply_vector_clear_menu(direct, options, selection);
    if (!r.error.empty())
        std::cerr << r.error << '\n';
    check(
        r.handled && r.performed == hit && r.storage_changed == hit && r.erased_lines == unsigned(hit) &&
            !r.erased_faces && !r.history_required && !r.history_recorded &&
            r.immediate_dirty == (hit ? dirty : VectorBounds{}) && r.context_dirty == (hit ? dirty : VectorBounds{}),
        "Select marked Whole uses ANY MC mark, LC-only retirement and native immediate/context dirty without history");
    complete(direct, wanted);
    Document d(source);
    d.set_region_selection(selection);
    d.transact("actual old Redo", [](auto& q) { q.trailing.push_back(0x71); }, HistorySelection::PreserveCurrent);
    const auto redo = d.data;
    d.undo();
    const auto generation = d.state_generation();
    VectorClearMenuSession session(d, options);
    const auto done = session.finish();
    check(done.handled && done.performed == hit && !done.history_required && !done.history_recorded && !d.can_undo() &&
              d.can_redo() && d.state_generation() == generation + 1 && d.region_selection == selection,
          "Select marked Whole publishes once only on storage change and preserves the real old Redo and selection");
    complete(d.data, wanted);
    d.redo();
    check(modal_detail::data_same(d.data, redo),
          "Select marked Whole old Redo remains executable with complete original graph");
    Document execution(source);
    execution.set_region_selection(selection);
    check(execute_vector_clear_menu(execution, options).handled && !execution.can_undo(),
          "Select marked Whole execute has no Clear history even with positive actual scope");
    complete(execution.data, wanted);
}
RegionSelection actual(int state, bool miss = false) {
    if (state == 0)
        return {};
    if (state == 2)
        return rectangle_selection(miss ? Rect{14, 14, 1, 1} : Rect{3, 5, 11, 3}, {}, {16, 16});
    auto mask = std::make_shared<BinaryMask>(16, 16);
    mask->set(miss ? 15 : 5, miss ? 15 : 6);
    return {SelectionLayerState(state), {14, 14, 1, 1}, {}, std::move(mask), {16, 16}};
}
void matrix() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool mark : {false, true})
                for (bool scope : {false, true})
                    for (int state : {0, 2, 3, 4})
                        for (unsigned flags : {0u, 4u, 0x100u, 0x200u, 0x300u, 0x304u}) {
                            auto source = f::literal(depth, alias, mark, false, scope),
                                 wanted = f::literal(depth, alias, mark, mark && scope, scope);
                            source.layers[0].common.flags[0] = wanted.layers[0].common.flags[0] = 1;
                            source.active_plane()->common.flags[0] = wanted.active_plane()->common.flags[0] = 1;
                            exercise(source, wanted, actual(state, true), flags, mark && scope);
                        }
}
void retained() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                exercise(f::two_lines(depth, alias, false, reverse), f::two_lines(depth, alias, true, reverse),
                         actual(3), 0x304, true, {55, 87, 138, 106});
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u}) {
            exercise(f::unoutlined(depth, alias, false), f::unoutlined(depth, alias, true), {}, 0x300, true);
            exercise(f::null_parent(depth, alias, false), f::null_parent(depth, alias, true), actual(4), 0x304, true);
            exercise(f::literal(depth, alias, true, false, true, 97), f::literal(depth, alias, true, true, true, 97),
                     actual(4), 4, true);
            const auto empty =
                select_fullplane_fixture::literal(depth, alias, pure_fullplane_fixture::Case::EmptyLC, false, true);
            exercise(empty, empty, actual(2), 0x300, false);
        }
}
void protection() {
    const auto source = f::literal(64, 0x21110001, true, false);
    for (unsigned flags : {1u, 5u, 0x11u, 0x315u, 0x311u}) {
        auto q = source;
        check(!can_clear_vector_menu(q, {flags, true}, {}) && !apply_vector_clear_menu(q, {flags, true}, {}).handled &&
                  modal_detail::data_same(q, source),
              "Select state0 Point rejects before an unconfigured scope");
    }
    for (int state : {3, 4}) {
        auto selection = actual(state);
        selection.mask.reset();
        auto q = source;
        const auto r = apply_vector_clear_menu(q, {0, true}, selection);
        check(!r.handled && !r.history_required && modal_detail::data_same(q, source),
              "Select marked Whole still requires actual mask carrier for state3/4 despite ignoring point hits");
    }
    auto invalid = source;
    auto graph = decode_vector_paint_archive(invalid.layers[0]);
    graph.base.models[5].value.targets[0] = -1;
    graph.base.models[5].value.target_kinds[0] = -1;
    auto& members = graph.loops[1].value.members;
    members.erase(std::remove_if(members.begin(), members.end(), [](auto m) { return m.model == 5 && !m.selector; }),
                  members.end());
    invalid.layers[0].specific = encode_vector_paint_archive(graph);
    const auto bytes = encode_cel(invalid);
    check(
        !apply_vector_clear_menu(invalid, {0, true}, {}).handled && encode_cel(invalid) == bytes,
        "ANY marked member selects the entire LC and requires the unmarked member side ownership before atomic publication");
    const auto selection = actual(3);
    Document d(source);
    d.set_region_selection(selection);
    VectorClearMenuSession pending(d, {0, true});
    auto* mask = const_cast<BinaryMask*>(d.region_selection.mask.get());
    mask->set(1, 1);
    const auto live = d.data;
    const auto r = pending.finish();
    check(r.stale && !r.history_recorded && modal_detail::data_same(d.data, live) && !d.can_undo(),
          "Select marked Whole snapshots actual mask bits even though mark admission ignores their coverage");
    Document stop(source);
    stop.set_region_selection(actual(4));
    VectorClearMenuSession cancelled(stop, {4, true});
    std::stop_source request;
    request.request_stop();
    check(cancelled.finish(request.get_token()).cancelled && modal_detail::data_same(stop.data, source) &&
              !stop.can_undo(),
          "Select marked Whole cancellation preserves complete source and history");
    const auto full = full_selection(16, 16);
    const auto packet = prepare_vector_tool_selection(full, source.layers[0].common, 144);
    auto q = source;
    check(!can_clear_vector_menu(q, {0, true}, {}, packet) &&
              !apply_vector_clear_menu(q, {0, true}, {}, packet).handled && modal_detail::data_same(q, source),
          "generic Select marked Whole rejects Paint packets without side effects");
}
}  // namespace
int main() {
    try {
        protection();
        retained();
        matrix();
        std::cout << checks << " Select marked Whole Clear checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Select marked Whole Clear after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
