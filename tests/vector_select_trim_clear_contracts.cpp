#include "vector_load_expectations.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_select_trim_clear_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <iostream>
namespace {
using namespace retas;
namespace f = select_trim_fixture;
namespace t = f::t;
std::size_t checks{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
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
          "Select marked Trim complete independent CEL and twelve runtime H");
    const auto reopened = decode_cel(encode_cel(actual));
    check(encode_cel(reopened) == retas_test::load_expectation::file(encode_cel(wanted)),
          "Select marked Trim complete canonical reopen");
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth), again = reopened.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const auto color = x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(255, 0, 0) : Pixel{};
                check(image.pixel(x, y) == color && again.pixel(x, y) == color,
                      "Select marked Trim current/reopened full RGBA retains independent red Face map");
            }
    }
}
void exercise(const DocumentData& source, const DocumentData& literal, const RegionSelection& selection, unsigned flags,
              bool hit, VectorBounds immediate = {55, 87, 202, 106}, VectorBounds context = {55, 87, 202, 106}) {
    auto wanted = literal;
    retain_source(wanted, source);
    if (!hit)
        immediate = context = {};
    auto direct = source;
    check(can_clear_vector_menu(source, {flags, true}, selection),
          "caller-enabled Select marked Trim query accepts actual selection");
    const auto r = apply_vector_clear_menu(direct, {flags, true}, selection);
    if (!r.error.empty())
        std::cerr << r.error << '\n';
    check(r.handled && r.performed == hit && r.storage_changed == hit && r.erased_lines == unsigned(hit) &&
              !r.erased_faces && !r.history_required && !r.history_recorded && r.immediate_dirty == immediate &&
              r.context_dirty == context,
          "Select marked Trim ANY marks, old/new saved damage and no materializer/history");
    const Rect damage = immediate == VectorBounds{55, 87, 202, 106} ? Rect{3, 5, 10, 1} : Rect{};
    check(r.document_damage == damage, "Select marked Trim document damage uses old LC only with native truncation");
    complete(direct, wanted);
    Document d(source);
    d.set_region_selection(selection);
    d.transact("actual old Redo", [](auto& q) { q.trailing.push_back(0x71); }, HistorySelection::PreserveCurrent);
    const auto redo = d.data;
    d.undo();
    const auto generation = d.state_generation();
    VectorClearMenuSession pending(d, {flags, true});
    const auto done = pending.finish();
    check(done.handled && done.performed == hit && !done.history_required && !done.history_recorded && d.can_redo() &&
              !d.can_undo() && d.state_generation() == generation + 1 && d.region_selection == selection,
          "Select marked Trim publishes storage only and retains actual selection and old Redo");
    complete(d.data, wanted);
    d.redo();
    check(modal_detail::data_same(d.data, redo), "Select marked Trim keeps actual old Redo replayable");
    Document execution(source);
    execution.set_region_selection(selection);
    check(execute_vector_clear_menu(execution, {flags, true}).handled && !execution.can_undo(),
          "Select marked Trim execute reaches generic route without Clear history");
    complete(execution.data, wanted);
}
void matrix() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (unsigned marks = 0; marks < 16; ++marks)
                    for (unsigned flags : {0x10u, 0x14u, 0x110u, 0x314u}) {
                        t::Settings s{marks, reverse, false, false, depth, alias};
                        exercise(f::literal(s, false), f::literal(s, true), {}, flags, marks != 0);
                    }
}
void scope_and_cursors() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (bool warm : {false, true})
                    for (bool cp : {false, true})
                        for (int state : {0, 2, 3, 4}) {
                            t::Settings s{5, reverse, warm, cp, depth, alias};
                            exercise(f::literal(s, false), f::literal(s, true), f::actual(state), 0x314, true);
                            auto q = f::literal(s, false, false);
                            exercise(q, q, f::actual(state), 0x114, false);
                        }
    for (bool orphan : {false, true})
        for (unsigned marks : {5u, 15u})
            for (bool reverse : {false, true}) {
                t::Settings s{marks, reverse, false, false, 64, 0x21120001};
                exercise(f::literal(s, false, true, orphan, true), f::literal(s, true, true, orphan, true),
                         f::actual(4), 0x314, true);
            }
    t::Settings s{5};
    auto source = f::literal(s, false);
    auto a = decode_vector_paint_archive(source.layers[0]);
    a.base.lines[0].value.archived_bounds = {};
    source.layers[0].specific = encode_vector_paint_archive(a);
    exercise(source, f::literal(s, true), {}, 0x10, true, {}, {87, 87, 202, 106});
}
void variable_width() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (unsigned marks : {5u, 10u}) {
                    t::Settings settings{marks, reverse, false, false, depth, alias};
                    auto source = f::literal(settings, false), wanted = f::literal(settings, true);
                    auto a = decode_vector_paint_archive(source.layers[0]),
                         w = decode_vector_paint_archive(wanted.layers[0]);
                    const auto box = [](int id) {
                        return VectorBounds{51 + 32 * (id - 4), 83, 110 + 32 * (id - 4), 110};
                    };
                    for (auto* graph : {&a, &w}) {
                        for (int id = 4; id < 8; ++id) {
                            const int first = 2 * (id - 4);
                            graph->base.scales.push_back({first, {0x3f000000u, 0}, {}});
                            graph->base.scales.push_back({first + 1, {0x3fc00000u, 0x3f800000u}, {}});
                            graph->base.subcurves[std::size_t(id)].value.scales = {first, first + 1};
                            auto& m = graph->base.models[std::size_t(id)].value;
                            m.flags &= ~2u;
                            const auto b = box(id);
                            m.scalars[4] = b.left;
                            m.scalars[5] = b.top;
                            m.scalars[6] = b.right;
                            m.scalars[7] = b.bottom;
                        }
                        graph->base.high_water[1] = 7;
                    }
                    for (auto& line : w.base.lines) {
                        int low = 8, high = 3;
                        for (auto member : line.value.members) {
                            low = std::min(low, member.model);
                            high = std::max(high, member.model);
                        }
                        line.value.archived_bounds = {box(low).left, 83, box(high).right, 110};
                    }
                    const auto endpoints = t::endpoints(settings);
                    for (std::size_t i = 0; i < endpoints.size(); ++i) {
                        const auto [id, head] = endpoints[i];
                        (void)id;
                        const unsigned radius = head ? 4u : 12u;
                        auto& cp = w.base.crosspoints[i].value;
                        cp.words[5] = head ? 96u + radius : 96u - radius;
                        cp.words[13] = head ? 96u - radius : 96u + radius;
                    }
                    source.layers[0].specific = encode_vector_paint_archive(a);
                    wanted.layers[0].specific = encode_vector_paint_archive(w);
                    exercise(source, wanted, f::actual(4), 0x314, true, {55, 87, 202, 106},
                             marks == 5 ? VectorBounds{55, 83, 206, 110} : VectorBounds{51, 83, 202, 110});
                }
}
void protection() {
    t::Settings s{5};
    const auto source = f::literal(s, false);
    for (int state : {3, 4}) {
        auto scope = f::actual(state);
        scope.mask.reset();
        auto q = source;
        check(!apply_vector_clear_menu(q, {0x10, true}, scope).handled && modal_detail::data_same(q, source),
              "Select marked Trim still validates actual mask carrier before mark-only partition");
    }
    const auto empty =
        select_fullplane_fixture::literal(64, 0x21110001, pure_fullplane_fixture::Case::EmptyLC, false, true);
    exercise(empty, empty, f::actual(3), 0x314, false);
    auto invalid = source;
    auto graph = decode_vector_paint_archive(invalid.layers[0]);
    graph.base.lines[0].value.members.push_back({4, 1});
    invalid.layers[0].specific = encode_vector_paint_archive(graph);
    const auto before = encode_cel(invalid);
    check(!apply_vector_clear_menu(invalid, {0x10, true}, {}).handled && encode_cel(invalid) == before,
          "Select marked Trim repeated members reject atomically");
    const auto scope = f::actual(3);
    Document d(source);
    d.set_region_selection(scope);
    VectorClearMenuSession pending(d, {0x314, true});
    const_cast<BinaryMask*>(d.region_selection.mask.get())->set(1, 1);
    const auto live = d.data;
    check(pending.finish().stale && modal_detail::data_same(d.data, live) && !d.can_undo(),
          "Select marked Trim freezes actual mask bits even when spatial hits do not select MCs");
    Document cancelled(source);
    cancelled.set_region_selection(scope);
    VectorClearMenuSession stopping(cancelled, {0x10, true});
    std::stop_source stop;
    stop.request_stop();
    check(stopping.finish(stop.get_token()).cancelled && modal_detail::data_same(cancelled.data, source) &&
              !cancelled.can_undo(),
          "Select marked Trim cancellation preserves complete graph and history");
    const auto packet = prepare_vector_tool_selection(full_selection(16, 16), source.layers[0].common, 144);
    auto q = source;
    check(!can_clear_vector_menu(q, {0x10, true}, {}, packet) &&
              !apply_vector_clear_menu(q, {0x10, true}, {}, packet).handled && modal_detail::data_same(q, source),
          "Select marked Trim rejects Paint packets before publication");
}
}  // namespace
int main() {
    try {
        protection();
        scope_and_cursors();
        variable_width();
        matrix();
        std::cout << checks << " Select marked Trim Clear checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Select marked Trim Clear after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
