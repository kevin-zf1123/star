#include "retas/vector_clear_menu.hpp"
#include "vector_select_point_clear_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <iostream>
namespace {
using namespace retas;
namespace f = select_point_fixture;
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
          "Select Point complete independent CEL/metadata/twelve H");
    const auto reopened = decode_cel(encode_cel(actual));
    auto loaded_wanted = wanted;
    for (auto& owner : loaded_wanted.layers) {
        auto a = decode_vector_paint_archive(owner);
        const auto maximum = [](const auto& records) {
            int high = -1;
            for (const auto& r : records)
                high = std::max(high, r.index);
            return high;
        };
        a.base.high_water = {maximum(a.base.vertices), maximum(a.base.scales),      maximum(a.base.subcurves),
                             maximum(a.base.models),   maximum(a.base.crosspoints), maximum(a.base.lines)};
        a.face_high_water = {maximum(a.loops),     maximum(a.regions),    maximum(a.faces),
                             maximum(a.gradnodes), maximum(a.gradations), maximum(a.textures)};
        owner.runtime_vector_high_water = {};
        store_vector_paint_archive(owner, a);
    }
    check(encode_cel(reopened) == encode_cel(loaded_wanted),
          "Select reopen rebuilds pool H from independent literal active IDs");
    check(encode_cel(reopened, SavePolicy::ExactRaw, true) == encode_cel(actual),
          "Select ExactRaw retains live-save H bytes");
    const auto stable = encode_cel(reopened);
    check(encode_cel(decode_cel(stable)) == stable, "Select canonical output is stable after the first load");
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth), again = reopened.composite(depth),
                   reference = wanted.composite(depth);
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x) {
                const auto pixel = big ? reference.pixel(x, y)
                                       : (x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(255, 0, 0) : Pixel{});
                check(
                    image.pixel(x, y) == pixel && again.pixel(x, y) == pixel,
                    "Select Point current/reopened full RGBA matches independent red Face map or complete structural split oracle");
            }
    }
}
void exercise(const DocumentData& source, const DocumentData& literal, const RegionSelection& selection, unsigned flags,
              bool hit, unsigned erased, VectorBounds dirty, bool big = false) {
    auto wanted = literal;
    retain_source(wanted, source);
    const bool changed = encode_cel(source) != encode_cel(wanted);
    check(can_clear_vector_menu(source, {flags, true}, selection),
          "Select Point caller-enabled query admits actual scope");
    auto direct = source;
    const auto r = apply_vector_clear_menu(direct, {flags, true}, selection);
    if (!r.error.empty())
        std::cerr << r.error << '\n';
    check(r.handled && r.performed == hit && r.storage_changed == changed && r.erased_lines == erased &&
              !r.erased_faces && !r.history_required && !r.history_recorded && r.immediate_dirty == dirty &&
              r.context_dirty == dirty,
          "Select Point ANY/ALL admission, native original LC dirty and no materializer/history");
    if (hit)
        check(r.document_damage == (dirty == VectorBounds{}                   ? Rect{}
                                    : big                                     ? Rect{6, 6, 20, 19}
                                    : dirty == VectorBounds{70, 87, 151, 106} ? Rect{4, 5, 6, 1}
                                                                              : Rect{3, 5, 10, 1}),
              "Select Point document damage truncates native saved raw boxes");
    complete(direct, wanted, big);
    Document d(source);
    d.set_region_selection(selection);
    d.transact("actual old Redo", [](auto& q) { q.trailing.push_back(0x71); }, HistorySelection::PreserveCurrent);
    const auto redo = d.data;
    d.undo();
    const auto generation = d.state_generation();
    VectorClearMenuSession session(d, {flags, true});
    const auto done = session.finish();
    check(done.handled && done.performed == hit && !done.history_required && !done.history_recorded && d.can_redo() &&
              !d.can_undo() && d.state_generation() == generation + 1 && d.region_selection == selection,
          "Select Point publishes storage only and preserves actual selection and executable old Redo");
    complete(d.data, wanted, big);
    d.redo();
    check(modal_detail::data_same(d.data, redo), "Select Point retains actual old Redo graph");
    Document execution(source);
    execution.set_region_selection(selection);
    check(execute_vector_clear_menu(execution, {flags, true}).handled && !execution.can_undo(),
          "Select Point execute reaches admitted generic route without Clear history");
    complete(execution.data, wanted, big);
}
void matrix() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool marked : {false, true})
                for (unsigned flags : {1u, 5u, 0x11u, 0x15u, 0x101u, 0x205u, 0x311u, 0x315u}) {
                    for (int state : {2, 3, 4})
                        for (bool hit : {false, true}) {
                            auto s = state == 2 ? rectangle_selection(hit ? Rect{3, 5, 11, 3} : Rect{14, 14, 1, 1})
                                                : f::mask(hit, state);
                            exercise(f::literal(depth, alias, marked, false), f::literal(depth, alias, marked, hit), s,
                                     flags, hit, hit ? 1 : 0, hit ? f::p::lc_saved : VectorBounds{});
                        }
                    for (bool orphan : {false, true})
                        exercise(f::whole_variant(depth, alias, false, orphan),
                                 f::whole_variant(depth, alias, true, orphan), f::mask(true, 4, true), flags, true, 1,
                                 f::p::lc_saved);
                }
}
void partial_and_all() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u}) {
            for (unsigned flags : {1u, 0x11u, 0x301u, 0x311u})
                exercise(f::rectangle(depth, alias, false), f::rectangle(depth, alias, true),
                         rectangle_selection({10, 7, 4, 3}), flags, true, 0, {111, 111, 402, 402}, true);
            for (unsigned flags : {1u, 5u, 0x11u, 0x315u})
                exercise(f::carried_state(depth, alias, false), f::carried_state(depth, alias, true),
                         f::carried::selection(), flags, true, 0, f::carried::lc_saved);
            for (auto kind : f::c::cases)
                for (unsigned flags : {5u, 0x315u}) {
                    const bool hit = f::c::hit(kind);
                    exercise(f::contained(depth, alias, kind, false), f::contained(depth, alias, kind, hit),
                             f::c::selection(kind), flags, hit, hit ? 1 : 0, hit ? f::c::lc_saved : VectorBounds{});
                }
            for (unsigned flags : {1u, 5u}) {
                auto source = f::rectangle(depth, alias, false);
                exercise(source, source, rectangle_selection({10, 7, 4, 3}), flags | 4, false, 0, {}, true);
            }
            for (bool reverse : {false, true})
                for (bool warm : {false, true}) {
                    f::c::Options o;
                    o.reverse = reverse;
                    o.multi = true;
                    o.warm = warm;
                    o.sparse = true;
                    auto source = f::contained(depth, alias, f::c::Case::ContainRectHit, false, o),
                         wanted = f::contained(depth, alias, f::c::Case::ContainRectHit, true, o);
                    exercise(source, wanted, rectangle_selection({3, 5, 11, 3}), 0x315, true, 2, f::p::lc_saved);
                }
        }
}
void protection() {
    const auto source = f::literal(64, 0x21110001, false, false);
    for (unsigned flags : {1u, 5u, 0x11u, 0x315u}) {
        auto q = source;
        check(!can_clear_vector_menu(q, {flags, true}, {}) && !apply_vector_clear_menu(q, {flags, true}, {}).handled &&
                  modal_detail::data_same(q, source),
              "Select Point state0 rejects before unconfigured predicate");
    }
    for (int state : {3, 4}) {
        auto s = f::mask(true, state);
        s.mask.reset();
        auto q = source;
        check(!apply_vector_clear_menu(q, {1, true}, s).handled && modal_detail::data_same(q, source),
              "Select Point requires actual state3/4 raster backing atomically");
    }
    auto empty = select_fullplane_fixture::literal(64, 0x21110001, pure_fullplane_fixture::Case::EmptyLC, false, false);
    exercise(empty, empty, f::mask(true), 0x315, false, 0, {});
    for (int lane : {1, 2}) {
        auto q = source;
        q.active_plane()->common.flags[lane] = 0;
        exercise(q, q, f::mask(true), 0x315, false, 0, {});
    }
    auto empty_mask = f::mask(true);
    empty_mask.mask = std::make_shared<const BinaryMask>(16, 16);
    exercise(source, source, empty_mask, 1, false, 0, {});
    auto zero = source, zero_wanted = f::literal(64, 0x21110001, false, true);
    auto za = decode_vector_paint_archive(zero.layers[0]);
    za.base.lines[0].value.archived_bounds = {80, 96, 80, 96};
    zero.layers[0].specific = encode_vector_paint_archive(za);
    exercise(zero, zero_wanted, rectangle_selection({3, 5, 11, 3}), 1, true, 1, {});
    for (bool repeat : {false, true}) {
        auto invalid = source;
        auto graph = decode_vector_paint_archive(invalid.layers[0]);
        if (repeat)
            graph.base.lines[0].value.members.push_back({4, 1});
        else {
            graph.base.models[5].value.targets[0] = -1;
            graph.base.models[5].value.target_kinds[0] = -1;
            auto& members = graph.loops[1].value.members;
            std::erase_if(members, [](auto m) { return m.model == 5 && !m.selector; });
        }
        invalid.layers[0].specific = encode_vector_paint_archive(graph);
        const auto before = encode_cel(invalid);
        check(!apply_vector_clear_menu(invalid, {1, true}, f::mask(true)).handled && encode_cel(invalid) == before,
              "Select Point rejects repeated members or consumed missing side Loop atomically");
    }
    const auto s = f::mask(true);
    Document d(source);
    d.set_region_selection(s);
    VectorClearMenuSession pending(d, {0x315, true});
    const_cast<BinaryMask*>(d.region_selection.mask.get())->set(1, 1);
    const auto live = d.data;
    check(pending.finish().stale && modal_detail::data_same(d.data, live) && !d.can_undo(),
          "Select Point rejects drifted actual mask before publication");
    Document cancelled(source);
    cancelled.set_region_selection(s);
    VectorClearMenuSession stopping(cancelled, {1, true});
    std::stop_source stop;
    stop.request_stop();
    check(stopping.finish(stop.get_token()).cancelled && modal_detail::data_same(cancelled.data, source) &&
              !cancelled.can_undo(),
          "Select Point cancellation preserves complete graph and history");
    const auto packet = prepare_vector_tool_selection(full_selection(16, 16), source.layers[0].common, 144);
    auto q = source;
    check(!can_clear_vector_menu(q, {1, true}, s, packet) &&
              !apply_vector_clear_menu(q, {1, true}, s, packet).handled && modal_detail::data_same(q, source),
          "Select Point rejects Paint indication packets before production");
}
}  // namespace
int main() {
    try {
        protection();
        partial_and_all();
        matrix();
        std::cout << checks << " Select Point Clear checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Select Point Clear after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
