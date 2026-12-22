#include "vector_load_expectations.hpp"
#include "vector_clear_history_expectations.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_pure_fullplane_clear_fixture.hpp"
#include "vector_pure_contained_clear_fixture.hpp"
#include "vector_pure_marked_trim_fixture.hpp"
#include "vector_pure_point_state_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <iostream>
#include <new>

namespace allocation_watch {
bool enabled{};
std::size_t count{}, stop_at{};
std::stop_source* stop{};
std::size_t watched{};
bool fired{};
int mutation{};
retas::BinaryMask* mask{};
retas::Document* live{};
}  // namespace allocation_watch
void* operator new(std::size_t n) {
    using namespace allocation_watch;
    if (enabled && ++count == stop_at && stop)
        stop->request_stop();
    if (watched && n == watched) {
        watched = 0;
        fired = true;
        if (mutation == 4) {
            live->data.layers[0].runtime_vector_high_water[5] = 777;
            live->data.preview[0] ^= 1;
        } else if (mutation == 3) {
            mask->materialize_block(2, 1);
            mask->release_block(2, 1);
        } else if (mutation == 5) {
            const retas::BinaryMask replacement(*mask);
            *mask = replacement;
        } else {
            const bool before = mask->test(10, 6);
            mask->set(10, 6, !before);
            if (mutation == 2)
                mask->set(10, 6, before);
        }
    }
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
namespace f = pure_fullplane_fixture;
namespace c = pure_contained_fixture;
namespace t = pure_marked_trim_fixture;
std::size_t checks{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
void complete(const DocumentData& actual, const DocumentData& wanted) {
    check(encode_cel(actual) == encode_cel(wanted), "complete independent CEL matches public output");
    if (!modal_detail::data_same(actual, wanted))
        clear_history_expectation::difference(actual, wanted);
    check(modal_detail::data_same(actual, wanted), "complete public payload including every runtime H lane matches");
    const auto reopened = decode_cel(encode_cel(actual));
    check(encode_cel(reopened) == retas_test::load_expectation::file(encode_cel(wanted)),
          "full public CEL reopens exactly");
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth), again = reopened.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const auto pixel = x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(255, 0, 0) : Pixel{};
                check(image.pixel(x, y) == pixel && again.pixel(x, y) == pixel,
                      "complete public and reopened RGBA match independent rectangle");
            }
    }
}
void exercise(const DocumentData& source, const DocumentData& literal, unsigned flags, const RegionSelection& selection,
              bool performed, unsigned erased, VectorBounds dirty, VectorBounds context) {
    auto wanted = literal;
    wanted.original = source.original;
    wanted.original_content = source.original_content;
    for (std::size_t i = 0; i < wanted.layers.size(); ++i) {
        wanted.layers[i].opaque_record = source.layers[i].opaque_record;
        for (std::size_t j = 0; j < wanted.layers[i].planes.size(); ++j)
            wanted.layers[i].planes[j].opaque_record = source.layers[i].planes[j].opaque_record;
    }
    // Expected runtime cursors also feed the live writer when a Clear
    // publishes a changed archive (distinct from load's active-max header).
    if (!modal_detail::data_same(source, wanted))
        clear_history_expectation::published_headers(wanted, source);
    VectorClearMenuOptions options{flags, true};
    check(can_clear_vector_menu(source, options, selection), "supported Pure public query admits");
    auto direct = source;
    const auto out = apply_vector_clear_menu(direct, options, selection);
    if (!out.error.empty())
        std::cerr << out.error << '\n';
    check(out.handled && !out.cancelled && !out.stale && out.performed == performed && out.erased_lines == erased &&
              out.history_required && !out.history_recorded,
          "public direct Pure BOOL/count/history policy");
    check(out.immediate_dirty == dirty && out.context_dirty == context,
          "public Pure preserves distinct native damage channels");
    check(out.storage_changed != modal_detail::data_same(source, wanted),
          "public storage change includes marker and cursor changes");
    complete(direct, wanted);
    const auto published =
        clear_history_expectation::bound_source(wanted, selection.state == SelectionLayerState::FullPlane);
    Document doc(source);
    doc.set_region_selection(selection);
    doc.transact(
        "actual old Redo", [](DocumentData& d) { d.trailing.push_back(0xe7); }, HistorySelection::PreserveCurrent);
    doc.undo();
    const auto generation = doc.state_generation(), selection_generation = doc.region_selection_generation();
    VectorClearMenuSession session(doc, options);
    const auto result = session.finish();
    check(result.handled && result.performed == performed && result.erased_lines == erased && result.history_recorded &&
              doc.can_undo() && !doc.can_redo(),
          "Pure Session records Paint prelude independently of leaf BOOL");
    check(doc.state_generation() == generation + 1 && doc.region_selection_generation() == selection_generation &&
              doc.region_selection == selection,
          "Pure Session preserves selection identity and publishes one generation");
    complete(doc.data, published);
    const auto scope =
        clear_history_expectation::scope(source, wanted, selection.state == SelectionLayerState::FullPlane, context,
                                         false, {}, !modal_detail::data_same(source, wanted));
    const auto undo = clear_history_expectation::replay(source, published, scope);
    const auto redo = clear_history_expectation::replay(published, undo, scope);
    doc.undo();
    complete(doc.data, undo);
    check(doc.can_redo(), "Pure typed Undo retains opposite item");
    doc.redo();
    complete(doc.data, redo);
    Document execution(source);
    execution.set_region_selection(selection);
    const auto done = execute_vector_clear_menu(execution, options);
    check(done.handled && done.history_recorded && done.performed == performed,
          "Pure execute consumes the public route");
    check(modal_detail::data_same(execution.data, published),
          "Pure execute publishes the same complete independent result");
}
void fullplane() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (auto kind : f::cases)
                for (unsigned flags : {0x100u, 0x101u, 0x104u, 0x105u, 0x110u, 0x111u, 0x114u, 0x115u}) {
                    auto source = decode_cel(f::source(depth, alias, kind));
                    auto wanted = decode_cel(f::want(depth, alias, kind));
                    wanted.layers[0].runtime_vector_high_water = f::want_runtime_h(kind);
                    const auto result = f::result(kind);
                    source.layers[0].current_plane = 1;
                    wanted.layers[0].current_plane = 1;
                    exercise(source, wanted, flags, full_selection(16, 16), result.performed, result.erased_lines,
                             result.changed, result.context);
                }
}
void contained() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (auto kind : c::cases)
                for (unsigned flags : {0x105u, 0x115u}) {
                    const auto source = decode_cel(c::source(depth, alias, kind));
                    auto wanted = decode_cel(c::want(depth, alias, kind));
                    const bool hit = c::hit(kind);
                    if (hit)
                        wanted.layers[0].runtime_vector_high_water[5] = c::wire_h(kind, true)[5];
                    exercise(source, wanted, flags, c::selection(kind), hit, hit ? 1 : 0,
                             hit ? c::lc_saved : VectorBounds{}, hit ? c::lc_saved : VectorBounds{});
                    if (kind == c::Case::ContainMaskHit || kind == c::Case::ContainMaskPartialMiss) {
                        auto indicated = c::selection(kind);
                        indicated.state = SelectionLayerState::VectorIndicated;
                        exercise(source, wanted, flags, indicated, hit, hit ? 1 : 0, hit ? c::lc_saved : VectorBounds{},
                                 hit ? c::lc_saved : VectorBounds{});
                    }
                }
}
void marked_trim() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (unsigned marks : {0u, 1u, 2u, 5u, 10u, 14u, 15u})
                    for (unsigned flags : {0x110u, 0x114u}) {
                        t::Settings settings;
                        settings.depth = depth;
                        settings.alias = alias;
                        settings.reverse = reverse;
                        settings.marks = marks;
                        const auto source = decode_cel(t::fixture(settings, false));
                        auto wanted = decode_cel(t::fixture(settings, true));
                        if (marks) {
                            wanted.layers[0].runtime_vector_high_water[5] = t::high_water(settings, true)[5];
                            if (!t::endpoints(settings).empty())
                                wanted.layers[0].runtime_vector_high_water[4] = t::high_water(settings, true)[4];
                        }
                        exercise(source, wanted, flags, {}, marks != 0, marks ? 1 : 0,
                                 marks ? f::lc_saved : VectorBounds{}, marks ? f::lc_saved : VectorBounds{});
                    }
}
void point_priority() {
    namespace p = pure_clear_research_v2;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x101u, 0x111u}) {
                const auto source = decode_cel(p::source(depth, alias, p::Case::ActualMaskHit));
                auto wanted = decode_cel(p::want(depth, alias, p::Case::ActualMaskHit));
                wanted.layers[0].runtime_vector_high_water = p::want_runtime_h(p::Case::ActualMaskHit);
                RegionSelection selection;
                selection.state = SelectionLayerState::Mask;
                selection.bounds = {3, 5, 11, 3};
                selection.carrier_size = {16, 16};
                selection.mask = std::make_shared<const BinaryMask>(p::actual_mask(true));
                exercise(source, wanted, flags, selection, true, 1, p::lc_saved, p::lc_saved);
            }
}
void packet_rejection() {
    for (unsigned flags : {0x100u, 0x105u, 0x110u})
        for (int mode = 0; mode < 4; ++mode) {
            auto source = decode_cel(f::source(64, 0x21110001, f::Case::FullSoft));
            RegionSelection selection;
            if (mode == 1)
                selection = full_selection(16, 16);
            if (mode >= 2)
                selection = rectangle_selection({mode == 2 ? 16 : 20, 0, 1, 1});
            const auto packet = prepare_vector_tool_selection(selection, source.layers[0].common, 144);
            check(!can_clear_vector_menu(source, {flags, true}, selection, packet),
                  "Pure packet query consistently rejects before coarse gates");
            const auto before = source;
            const auto result = apply_vector_clear_menu(source, {flags, true}, selection, packet);
            check(!result.handled && !result.history_required && !result.history_recorded &&
                      modal_detail::data_same(source, before),
                  "Pure packet direct rejects atomically even on coarse misses");
            Document doc(source);
            doc.set_region_selection(selection);
            doc.transact(
                "packet old Redo", [](DocumentData& d) { d.trailing.push_back(0xee); },
                HistorySelection::PreserveCurrent);
            const auto redo = doc.data;
            doc.undo();
            const auto generation = doc.state_generation();
            const auto out = execute_vector_clear_menu(doc, {flags, true}, packet);
            check(!out.handled && !out.history_recorded && doc.state_generation() == generation && !doc.can_undo() &&
                      doc.can_redo() && modal_detail::data_same(doc.data, before),
                  "Pure packet execute leaves complete old history and document");
            doc.redo();
            check(modal_detail::data_same(doc.data, redo), "rejected packet retains real executable old Redo");
        }
}
void carried_point_state() {
    namespace p = pure_clear_point_state_public16_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x101u, 0x105u, 0x111u, 0x115u}) {
                const auto source = decode_cel(p::source(depth, alias));
                auto wanted = decode_cel(p::want(depth, alias));
                for (auto [slot, value] : std::array<std::pair<unsigned, int>, 4>{{{0, 7}, {2, 7}, {3, 7}, {4, 1}}})
                    wanted.layers[0].runtime_vector_high_water[slot] = value;
                exercise(source, wanted, flags, p::selection(), true, 0, p::lc_saved, p::lc_saved);
            }
}
void last_allocations() {
    for (int route = 0; route < 3; ++route) {
        DocumentData source;
        RegionSelection selection;
        unsigned flags;
        if (route == 0) {
            source = decode_cel(f::source(32, 0x21110001, f::Case::FullSoft));
            selection = full_selection(16, 16);
            flags = 0x100;
        } else if (route == 1) {
            source = decode_cel(c::source(32, 0x21110001, c::Case::ContainRectHit));
            selection = c::selection(c::Case::ContainRectHit);
            flags = 0x105;
        } else {
            t::Settings settings;
            settings.marks = 5;
            settings.depth = 32;
            source = decode_cel(t::fixture(settings, false));
            flags = 0x110;
        }
        const auto run = [&](std::size_t stop_at) {
            Document seed(source);
            seed.set_region_selection(selection);
            seed.transact(
                "allocation old Redo", [](DocumentData& d) { d.trailing.push_back(0xed); },
                HistorySelection::PreserveCurrent);
            const auto redo = seed.data;
            seed.undo();
            Document doc(seed);
            const auto before = modal_detail::frozen(doc.data, {});
            const auto generation = doc.state_generation(), selection_generation = doc.region_selection_generation();
            std::stop_source stop;
            allocation_watch::count = 0;
            allocation_watch::stop_at = stop_at;
            allocation_watch::stop = &stop;
            allocation_watch::enabled = true;
            const auto out = execute_vector_clear_menu(doc, {flags, true}, stop.get_token());
            allocation_watch::enabled = false;
            allocation_watch::stop = nullptr;
            const auto count = allocation_watch::count;
            if (!stop_at)
                check(out.handled && out.history_recorded, "actual Pure allocation baseline succeeds");
            else {
                check(stop.stop_requested() && out.cancelled && !out.history_recorded && !out.storage_changed &&
                          modal_detail::data_same(doc.data, before) && doc.state_generation() == generation &&
                          doc.region_selection_generation() == selection_generation &&
                          doc.region_selection == selection && !doc.can_undo() && doc.can_redo(),
                      "stop in last Pure allocation preserves full document/H/selection/generations and old history");
                doc.redo();
                check(modal_detail::data_same(doc.data, redo), "last Pure allocation stop retains actual old Redo");
            }
            return count;
        };
        const auto count = run(0);
        check(count >= 5, "actual Pure baseline has five final allocations");
        for (std::size_t i = 0; i < 5; ++i)
            run(count - i);
    }
}
void capture_reentry() {
    for (int depth : {32, 64})
        for (int state : {3, 4})
            for (int path = 0; path < 3; ++path)
                for (int mutation = 0; mutation < 6; ++mutation) {
                    auto input = decode_cel(c::source(depth, 0x21110001, c::Case::ContainMaskHit));
                    input.preview.resize(mutation == 0 || mutation == 5 ? 2 * 1024 * 1024 : 2, 0x77);
                    Document doc(input);
                    auto selection = c::selection(c::Case::ContainMaskHit);
                    selection.state = SelectionLayerState(state);
                    selection.carrier_size = {4096, 2048};
                    auto mask = std::make_shared<BinaryMask>(4096, 2048);
                    for (int y = 5; y < 8; ++y)
                        for (int x = 3; x < 14; ++x)
                            mask->set(x, y);
                    selection.mask = mask;
                    doc.set_region_selection(selection);
                    doc.transact(
                        "capture actual old Redo", [](DocumentData& d) { d.trailing.push_back(0xe8); },
                        HistorySelection::PreserveCurrent);
                    const auto redo = modal_detail::frozen(doc.data, {});
                    doc.undo();
                    auto expected = modal_detail::frozen(doc.data, {});
                    if (mutation == 4) {
                        expected.layers[0].runtime_vector_high_water[5] = 777;
                        expected.preview[0] ^= 1;
                    }
                    const auto generation = doc.state_generation(),
                               selection_generation = doc.region_selection_generation(),
                               floating_generation = doc.floating_selection_generation(),
                               grid_generation = doc.grid_generation(), guide_generation = doc.guide_generation();
                    const auto mask_generation = mask->mutation_generation();
                    allocation_watch::watched = mutation == 0 || mutation == 5 ? 2 * 1024 * 1024 : 1024 * 1024;
                    allocation_watch::fired = false;
                    allocation_watch::mutation = mutation;
                    allocation_watch::mask = mask.get();
                    allocation_watch::live = &doc;
                    bool rejected{};
                    if (path == 0) {
                        const auto out = apply_vector_clear_menu(doc.data, {0x105, true}, doc.region_selection);
                        rejected = out.stale && !out.handled && !out.history_required && !out.history_recorded &&
                                   !out.storage_changed;
                    } else if (path == 1) {
                        try {
                            VectorClearMenuSession session(doc, {0x105, true});
                            const auto out = session.finish();
                            rejected = out.stale && !out.handled && !out.history_recorded;
                        } catch (const std::exception&) {
                            rejected = true;
                        }
                    } else {
                        const auto out = execute_vector_clear_menu(doc, {0x105, true});
                        rejected = out.stale && !out.handled && !out.history_recorded && !out.storage_changed;
                    }
                    allocation_watch::watched = 0;
                    allocation_watch::mask = nullptr;
                    allocation_watch::live = nullptr;
                    check(
                        allocation_watch::fired && rejected,
                        "actual Doc/mask clone mutation invalidates Pure capture, including bit/block/replacement ABA");
                    check(modal_detail::data_same(doc.data, expected) && encode_cel(doc.data) == encode_cel(expected) &&
                              doc.region_selection == selection && !doc.can_undo() && doc.can_redo(),
                          "capture rejection preserves actual live document/H/preview/new mask and history");
                    check(doc.state_generation() == generation &&
                              doc.region_selection_generation() == selection_generation &&
                              doc.floating_selection_generation() == floating_generation &&
                              doc.grid_generation() == grid_generation && doc.guide_generation() == guide_generation,
                          "capture rejection preserves all five generations");
                    check(mutation == 4 ? mask->mutation_generation() == mask_generation
                                        : mask->mutation_generation() > mask_generation,
                          "the selected real callback advances only its actual object identity");
                    doc.redo();
                    check(modal_detail::data_same(doc.data, redo) && encode_cel(doc.data) == encode_cel(redo),
                          "capture rejection retains actual executable old Redo");
                }
}
}  // namespace
int main() {
    try {
        fullplane();
        contained();
        marked_trim();
        point_priority();
        carried_point_state();
        packet_rejection();
        last_allocations();
        capture_reentry();
        std::cout << "public Pure Clear checks:" << checks << '\n';
        return 0;
    } catch (const std::exception& e) {
        allocation_watch::enabled = false;
        allocation_watch::watched = 0;
        std::cerr << e.what() << " checks=" << checks << '\n';
        return 1;
    }
}
