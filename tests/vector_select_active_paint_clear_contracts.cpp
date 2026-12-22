#include "vector_load_expectations.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_select_active_paint_clear_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <iostream>
namespace {
using namespace retas;
namespace f = select_active_paint_fixture;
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
void complete(const DocumentData& actual, const DocumentData& wanted, bool big = false) {
    check(encode_cel(actual) == encode_cel(wanted) && modal_detail::data_same(actual, wanted),
          "active Paint generic Clear matches independent complete CEL/H/metadata");
    const auto reopened = decode_cel(encode_cel(actual));
    check(encode_cel(reopened) == retas_test::load_expectation::file(encode_cel(wanted)),
          "active Paint generic Clear complete canonical reopen");
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth), again = reopened.composite(depth),
                   reference = wanted.composite(depth);
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x) {
                const auto color = big                                    ? reference.pixel(x, y)
                                   : x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(255, 0, 0)
                                                                          : Pixel{};
                check(
                    image.pixel(x, y) == color && again.pixel(x, y) == color,
                    "active Paint preserves independent red Face map or hand-authored rectangle split consumer pixels");
            }
    }
}
void exercise(const DocumentData& source, const DocumentData& literal, const RegionSelection& selection, unsigned flags,
              bool hit, unsigned erased, VectorBounds immediate, VectorBounds context, bool big = false) {
    auto wanted = literal;
    retain_source(wanted, source);
    check(can_clear_vector_menu(source, {flags, true}, selection),
          "caller-enabled Select active Paint admits generic Pure siblings or valid only-Paint no-op");
    auto direct = source;
    const auto r = apply_vector_clear_menu(direct, {flags, true}, selection);
    if (!r.error.empty())
        std::cerr << r.error << '\n';
    check(r.handled && r.performed == hit && r.storage_changed == hit && r.erased_lines == erased && !r.erased_faces &&
              !r.history_required && !r.history_recorded && r.immediate_dirty == immediate &&
              r.context_dirty == context,
          "active Paint does not select a Paint Face/combined worker or change Pure branch results");
    complete(direct, wanted, big);
    Document d(source);
    d.set_region_selection(selection);
    d.transact("actual old Redo", [](auto& q) { q.trailing.push_back(0x71); }, HistorySelection::PreserveCurrent);
    const auto redo = d.data;
    d.undo();
    const auto generation = d.state_generation();
    VectorClearMenuSession pending(d, {flags, true});
    const auto done = pending.finish();
    check(done.handled && done.performed == hit && !done.history_recorded && !done.history_required && d.can_redo() &&
              !d.can_undo() && d.state_generation() == generation + 1 && d.region_selection == selection,
          "active Paint generic Clear publishes storage only and retains actual selection and old Redo");
    complete(d.data, wanted, big);
    d.redo();
    check(modal_detail::data_same(d.data, redo), "active Paint generic Clear actual old Redo replays");
    Document execution(source);
    execution.set_region_selection(selection);
    check(execute_vector_clear_menu(execution, {flags, true}).handled && !execution.can_undo(),
          "active Paint generic execute preserves no-Clear-history policy");
    complete(execution.data, wanted, big);
}
void siblings() {
    for (int depth : {32, 64})
        for (unsigned paint : {0x22100001u, 0x22100002u})
            for (unsigned pure : {0x21110001u, 0x21120001u})
                for (int route = 0; route < 6; ++route)
                    for (unsigned high : {0u, 0x100u, 0x200u, 0x300u}) {
                        const unsigned flags = high | (route == 3                               ? 0x14u
                                                       : route == 2 || route == 4 || route == 5 ? 1u
                                                                                                : 0u);
                        const auto immediate = route == 4   ? VectorBounds{70, 87, 151, 106}
                                               : route == 5 ? VectorBounds{111, 111, 402, 402}
                                                            : VectorBounds{55, 87, 202, 106};
                        exercise(f::routed(depth, paint, pure, route, false),
                                 f::routed(depth, paint, pure, route, true), f::selection(route), flags, true,
                                 route >= 4 ? 0 : 1, immediate, route == 0 ? VectorBounds{} : immediate, route == 5);
                    }
}
void only_paint() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x22100001u, 0x22100002u})
            for (bool scope : {false, true})
                for (int state : {0, 1, 2, 3, 4})
                    for (unsigned flags : {0u, 1u, 0x10u, 0x15u, 0x100u, 0x201u, 0x300u, 0x314u}) {
                        const auto source = f::paint_only(depth, alias, scope);
                        auto selection = state == 1 ? full_selection(16, 16) : select_trim_fixture::actual(state);
                        if (state == 0 && (flags & 1)) {
                            auto q = source;
                            check(!can_clear_vector_menu(q, {flags, true}, selection) &&
                                      !apply_vector_clear_menu(q, {flags, true}, selection).handled &&
                                      modal_detail::data_same(q, source),
                                  "only-Paint still rejects state0 Point before an unconfigured scope");
                            continue;
                        }
                        exercise(source, source, selection, flags, false, 0, {}, {});
                    }
}
void protection() {
    const auto source = f::routed(64, 0x22100002, 0x21110001, 4, false);
    const auto scope = f::selection(4);
    Document d(source);
    d.set_region_selection(scope);
    VectorClearMenuSession pending(d, {0x301, true});
    const_cast<BinaryMask*>(d.region_selection.mask.get())->set(5, 6);
    const auto live = d.data;
    check(pending.finish().stale && modal_detail::data_same(d.data, live) && !d.can_undo(),
          "active Paint preserves full actual-mask currency guard");
    std::stop_source stop;
    stop.request_stop();
    auto q = source;
    check(apply_vector_clear_menu(q, {0x301, true}, scope, stop.get_token()).cancelled &&
              modal_detail::data_same(q, source),
          "active Paint cancellation preserves complete source");
    const auto packet = prepare_vector_tool_selection(full_selection(16, 16), source.layers[0].common, 144);
    check(!can_clear_vector_menu(q, {0x301, true}, scope, packet) &&
              !apply_vector_clear_menu(q, {0x301, true}, scope, packet).handled && modal_detail::data_same(q, source),
          "active Paint Select does not acquire the Paint indication converter");
    for (bool mode4 : {false, true}) {
        auto invalid = source;
        if (mode4)
            invalid.active_plane()->common.opacity_mode = 4;
        check(!can_clear_vector_menu(invalid, {0x301, mode4}, scope) &&
                  !apply_vector_clear_menu(invalid, {0x301, mode4}, scope).handled,
              "active Paint retains caller runtime and modern mode4 rejection");
    }
}
}  // namespace
int main() {
    try {
        protection();
        siblings();
        only_paint();
        std::cout << checks << " Select active Paint Clear checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Select active Paint Clear after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
