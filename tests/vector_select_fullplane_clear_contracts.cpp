#include "retas/vector_clear_menu.hpp"
#include "vector_select_fullplane_clear_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
namespace allocation_watch {
bool enabled{};
std::size_t count{}, fail_at{};
}  // namespace allocation_watch
void* operator new(std::size_t n) {
    if (allocation_watch::enabled && ++allocation_watch::count == allocation_watch::fail_at)
        throw std::bad_alloc();
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
namespace {
using namespace retas;
namespace f = select_fullplane_fixture;
namespace p = pure_fullplane_fixture;
std::size_t checks{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
void complete(const DocumentData& actual, const DocumentData& wanted) {
    check(encode_cel(actual) == encode_cel(wanted), "Select Full1 complete independent positional CEL");
    check(modal_detail::data_same(actual, wanted), "Select Full1 complete metadata and twelve runtime H slots");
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
    const auto& origin = actual.layers[0].common;
    for (int depth : {32, 64}) {
        const auto raster = actual.composite(depth), again = reopened.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const auto pixel = x >= 2 + origin.x && x < 14 + origin.x && y >= 2 + origin.y && y < 14 + origin.y
                                       ? Pixel::rgba8(255, 0, 0)
                                       : Pixel{};
                check(
                    raster.pixel(x, y) == pixel && again.pixel(x, y) == pixel,
                    "Select Full1 current/reopened RGBA32/64 retains independent red Face map and transparent exterior");
            }
    }
}
void retain_source(DocumentData& wanted, const DocumentData& source) {
    wanted.original = source.original;
    wanted.original_content = source.original_content;
    for (std::size_t i = 0; i < wanted.layers.size(); ++i) {
        wanted.layers[i].opaque_record = source.layers[i].opaque_record;
        for (std::size_t j = 0; j < wanted.layers[i].planes.size(); ++j)
            wanted.layers[i].planes[j].opaque_record = source.layers[i].planes[j].opaque_record;
    }
}
void exercise(const DocumentData& source, const DocumentData& literal, unsigned flags, bool performed, unsigned erased,
              VectorBounds dirty) {
    auto wanted = literal;
    retain_source(wanted, source);
    const VectorClearMenuOptions options{flags, true};
    const auto selection = full_selection(16, 16);
    check(can_clear_vector_menu(source, options, selection), "explicit caller-enabled Select Pure Full1 query");
    auto direct = source;
    const auto r = apply_vector_clear_menu(direct, options, selection);
    if (!r.error.empty())
        std::cerr << r.error << '\n';
    check(r.handled && r.performed == performed && r.storage_changed == (encode_cel(source) != encode_cel(wanted)) &&
              !r.history_required && !r.history_recorded && r.erased_lines == erased && !r.erased_faces,
          "Select direct keeps generic BOOL, empty-LC retirement and no Paint history");
    check(r.immediate_dirty == dirty && r.context_dirty == VectorBounds{},
          "Select Full1 old saved LC damage has no materializer context");
    complete(direct, wanted);
    Document d(source);
    d.set_region_selection(selection);
    d.transact("actual old Redo", [](auto& q) { q.preview.push_back(0x73); }, HistorySelection::PreserveCurrent);
    const auto redo = d.data;
    d.undo();
    const auto generation = d.state_generation(), selection_generation = d.region_selection_generation();
    VectorClearMenuSession session(d, options);
    const auto done = session.finish();
    check(done.handled && done.performed == performed && !done.history_required && !done.history_recorded &&
              d.can_redo() && !d.can_undo() && d.state_generation() == generation + 1 &&
              d.region_selection_generation() == selection_generation && d.region_selection == selection,
          "Select session publishes indication state once, preserves selection and actual old Redo");
    complete(d.data, wanted);
    d.redo();
    check(modal_detail::data_same(d.data, redo),
          "Select no-history Clear retains executable old Redo with complete source graph");
    Document execution(source);
    execution.set_region_selection(selection);
    const auto result = execute_vector_clear_menu(execution, options);
    check(result.handled && result.performed == performed && !result.history_recorded && !execution.can_undo(),
          "Select execute reaches generic Full1 with no Clear history");
    complete(execution.data, wanted);
}
void matrix() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (auto kind : p::cases)
                for (bool scope : {false, true})
                    for (unsigned flags : {0u, 1u, 4u, 0x10u, 0x100u, 0x200u, 0x301u, 0x315u}) {
                        const bool eligible = kind != p::Case::FullNoSelected && kind != p::Case::FullPendingOnly &&
                                              (scope || (flags & 1));
                        const bool released = eligible && !p::line_absent_source(kind);
                        const auto source = f::literal(depth, alias, kind, false, scope),
                                   wanted = f::literal(depth, alias, kind, eligible, scope);
                        exercise(source, wanted, flags, eligible, released ? 1 : 0,
                                 released ? p::lc_saved : VectorBounds{});
                    }
}
void sparse_width_busy() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool multiple : {false, true})
                for (bool sparse : {false, true})
                    for (int warm : {-2, 97}) {
                        auto source = f::literal(depth, alias, p::Case::FullSoft, false, false, multiple, sparse, warm,
                                                 true, true),
                             wanted = f::literal(depth, alias, p::Case::FullSoft, true, false, multiple, sparse, warm,
                                                 true, true);
                        for (auto* d : {&source, &wanted}) {
                            d->layers[0].common.flags[0] = 1;
                            for (auto& child : d->layers[0].planes)
                                child.common.flags[0] = 1;
                        }
                        exercise(source, wanted, 0x201, true, multiple ? 2 : 1, p::lc_saved);
                    }
}
void damage() {
    const std::array<Rect, 4> expected_damage{{{2, 7, 10, 1}, {-4, -3, 16, 11}, {-4, -3, 4, 5}, {}}};
    std::size_t at{};
    for (auto bounds : std::array<VectorBounds, 4>{
             {{55, 87, 202, 106}, {-55, -87, 202, 106}, {-55, -87, -2, -3}, {20, 30, 20, 40}}}) {
        auto source = f::literal(64, 0x21110001, p::Case::EmptyLC, false),
             wanted = f::literal(64, 0x21110001, p::Case::EmptyLC, true);
        auto graph = decode_vector_paint_archive(source.layers[0]);
        graph.base.lines[0].value.archived_bounds = bounds;
        source.layers[0].specific = encode_vector_paint_archive(graph);
        source.layers[0].common.x = wanted.layers[0].common.x = -1;
        source.layers[0].common.y = wanted.layers[0].common.y = 2;
        retain_source(wanted, source);
        auto actual = source;
        const auto result = apply_vector_clear_menu(actual, {0x201, true}, full_selection(16, 16, {-1, 2}));
        const bool positive = bounds.left < bounds.right && bounds.top < bounds.bottom;
        const Rect expected = expected_damage[at++];
        check(result.handled && result.performed && result.erased_lines == 1 &&
                  result.immediate_dirty == (positive ? bounds : VectorBounds{}) &&
                  result.context_dirty == VectorBounds{} && result.document_damage == expected,
              "generic native damage uses truncation on negative/fractional/empty saved LC boxes");
        complete(actual, wanted);
    }
}
void protection() {
    const auto source = f::literal(64, 0x21110001, p::Case::FullCombined, false);
    const auto full = full_selection(16, 16);
    for (int gate = 0; gate < 7; ++gate) {
        auto q = source;
        VectorClearMenuOptions options{1, true};
        auto selection = full;
        if (gate == 0)
            options.runtime_enabled = false;
        if (gate == 1)
            q.layers[0].common.flags[1] = 0;
        if (gate == 2)
            q.layers[0].common.flags[2] = 0;
        if (gate == 3)
            selection = {};
        if (gate == 4)
            selection.state = SelectionLayerState(5);
        if (gate == 5)
            q.active_plane()->opaque = true;
        if (gate == 6)
            q.active_plane()->common.opacity_mode = 4;
        const auto before = encode_cel(q);
        check(!can_clear_vector_menu(q, options, selection) &&
                  !apply_vector_clear_menu(q, options, selection).handled && encode_cel(q) == before,
              "Select invalid-state/opaque-child/mode4/runtime/owner gate rejects atomically");
    }
    Document d(source);
    d.set_region_selection(full);
    d.transact("old redo", [](auto& q) { q.trailing.push_back(0x77); }, HistorySelection::PreserveCurrent);
    const auto redo = d.data;
    d.undo();
    VectorClearMenuSession stale(d, {1, true});
    d.data.preview.push_back(0x59);
    const auto live = d.data;
    const auto bad = stale.finish();
    check(bad.stale && !bad.history_recorded && modal_detail::data_same(d.data, live) && d.can_redo(),
          "Select stale full-document capture preserves the newer live edit and old Redo");
    d.redo();
    check(modal_detail::data_same(d.data, redo), "Select stale rejection keeps old Redo replayable");
    Document cancelled(source);
    cancelled.set_region_selection(full);
    std::stop_source stop;
    VectorClearMenuSession pending(cancelled, {1, true});
    stop.request_stop();
    check(pending.finish(stop.get_token()).cancelled && modal_detail::data_same(cancelled.data, source) &&
              !cancelled.can_undo(),
          "Select cancelled session leaves every original pool and H unchanged");
    check(!pending.finish().handled, "Select finish remains terminal after cancellation");
    const auto packet = prepare_vector_tool_selection(full, source.layers[0].common, 144);
    auto q = source;
    check(!can_clear_vector_menu(q, {1, true}, full, packet) &&
              !apply_vector_clear_menu(q, {1, true}, full, packet).handled && modal_detail::data_same(q, source),
          "Select generic Full1 never consumes a Paint selection packet");
    for (std::size_t fail_at : {1u, 20u, 100u}) {
        Document q(source);
        q.set_region_selection(full);
        VectorClearMenuSession session(q, {1, true});
        allocation_watch::count = 0;
        allocation_watch::fail_at = fail_at;
        allocation_watch::enabled = true;
        const auto result = session.finish();
        allocation_watch::enabled = false;
        check(!result.handled && modal_detail::data_same(q.data, source) && !q.can_undo(),
              "Select allocation failure during staged finish rejects complete candidate");
    }
    auto huge = source;
    auto graph = decode_vector_paint_archive(huge.layers[0]);
    graph.outer_suffix.resize(9 * 1024 * 1024, 0x59);
    huge.layers[0].specific = encode_vector_paint_archive(graph);
    const auto original = encode_cel(huge);
    const auto result = apply_vector_clear_menu(huge, {1, true}, full);
    check(result.handled && result.performed && encode_cel(huge) != original &&
              decode_vector_paint_archive(huge.layers[0]).outer_suffix == graph.outer_suffix,
          "Select clears its target and preserves the complete raw archive tail");
}
}  // namespace
int main() {
    try {
        damage();
        protection();
        matrix();
        sparse_width_busy();
        std::cout << checks << " Select FullPlane Clear checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_watch::enabled = false;
        std::cerr << "Select FullPlane Clear after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
