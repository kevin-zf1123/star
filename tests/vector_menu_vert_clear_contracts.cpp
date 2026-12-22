#include "vector_load_expectations.hpp"
#include "vector_clear_history_expectations.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_line_fullplane_reset_fixture.hpp"
#include "vector_ordinary_vert_clear_fixture.hpp"
#include "vector_ordinary_vert_trim_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <iostream>
#include <new>

namespace allocation_watch {
bool on{}, fail{};
std::size_t count{}, at{};
std::stop_source* stop{};
retas::Document* document{};
std::shared_ptr<retas::DocumentData> cycle;
retas::RasterTile* null_tile{};
std::size_t copies{};
bool triggered{};
std::size_t source_bytes{}, source_copies{};
}  // namespace allocation_watch
void* operator new(std::size_t n) {
    using namespace allocation_watch;
    if (on && source_bytes && n == source_bytes) {
        ++source_copies;
        throw std::bad_alloc();
    }
    if (on && document && cycle && n == 2 * 1024 * 1024) {
        ++copies;
        if (!triggered) {
            triggered = true;
            document->data.original_content = cycle;
        }
        if (copies >= 12)
            throw std::bad_alloc();
    }
    if (on && null_tile && n == sizeof(retas::Layer)) {
        triggered = true;
        null_tile->reset();
        null_tile = nullptr;
    }
    if (on && ++count == at) {
        if (stop)
            stop->request_stop();
        if (fail)
            throw std::bad_alloc();
    }
    if (auto* p = std::malloc(n ? n : 1))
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
namespace {
using namespace retas;
namespace f = fullplane_oracle;
namespace o = ordinary_vert_clear_oracle;
namespace reverse = ordinary_vert_clear_reverse_oracle;
std::size_t checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
void complete(const DocumentData& got, const DocumentData& want) {
    const auto saved = encode_cel(got);
    check(saved == encode_cel(want), "public Vert complete independent CEL literal");
    check(got.layers[0].runtime_vector_high_water == want.layers[0].runtime_vector_high_water,
          "public Vert complete twelve optional runtime H slots");
    const auto reopened = decode_cel(saved);
    check(encode_cel(reopened) == retas_test::load_expectation::file(saved),
          "Vert save/reopen preserves complete native archive and opaque tails");
    for (int depth : {32, 64}) {
        const auto image = got.composite(depth), expected = want.composite(depth), again = reopened.composite(depth);
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x) {
                check(image.pixel(x, y) == expected.pixel(x, y),
                      "whole current normal consumer equals independent complete graph");
                check(again.pixel(x, y) == expected.pixel(x, y),
                      "whole reopened normal consumer equals independent complete graph");
            }
    }
}
void replay(Document& d, const DocumentData& source, const DocumentData& want) {
    check(d.can_undo(), "conditional Vert history exists");
    const bool full = d.region_selection.state == SelectionLayerState::FullPlane;
    const auto box = d.region_selection.bounds;
    VectorBounds damage{box.x * 16, box.y * 16, (box.x + box.width) * 16, (box.y + box.height) * 16};
    if (source.layers[0].specific != want.layers[0].specific)
        for (const auto* doc : {&source, &want})
            for (const auto& line : decode_vector_line_archive(doc->layers[0]).lines)
                if (line.index == 0 ||
                    !clear_history_expectation::find(decode_vector_line_archive(source.layers[0]).lines, line.index))
                    clear_history_expectation::unite(damage, line.value.archived_bounds);
    const auto scope = clear_history_expectation::scope(source, want, full, damage, true, {0});
    const auto undo = clear_history_expectation::replay(source, want, scope),
               redo = clear_history_expectation::replay(want, undo, scope);
    d.undo();
    if (!modal_detail::data_same(d.data, undo))
        clear_history_expectation::difference(d.data, undo);
    if (!modal_detail::data_same(d.data, undo))
        std::cerr << "Vert replay owner " << std::hex << source.layers[0].family << std::dec << " full " << full
                  << "\n";
    check(modal_detail::data_same(d.data, undo), "Vert Undo matches complete receiver-owned typed expectation");
    complete(d.data, undo);
    d.redo();
    check(modal_detail::data_same(d.data, redo), "Vert Redo matches complete receiver-owned typed expectation");
    complete(d.data, redo);
}
void full() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned child : {0x21210001u, 0x21220001u})
                for (int selector : {0, 1})
                    for (bool orphan : {false, true}) {
                        auto source = f::simple::document_literal(depth, owner, child, selector, false, orphan),
                             want = f::simple::document_literal(depth, owner, child, selector, true, orphan);
                        source.layers[0].common.flags[3] = want.layers[0].common.flags[3] = 0;
                        source.active_plane()->common.flags[0] = want.active_plane()->common.flags[0] = 1;
                        Document d(source);
                        d.set_region_selection(full_selection(32, 24));
                        const auto selection = d.region_selection;
                        const auto r = execute_vector_clear_menu(d, {0x314, true});
                        check(
                            r.handled && !r.cancelled && !r.stale && r.performed && r.storage_changed &&
                                r.history_required && r.history_recorded && r.erased_lines == 1,
                            "FullPlane ignores ordinary flag lanes and owner scope/busy while owning one reset history");
                        check(r.immediate_dirty == VectorBounds{} && r.context_dirty == VectorBounds{15, 47, 114, 82} &&
                                  r.document_damage == Rect{0, 2, 8, 4},
                              "FullPlane original saved LC damage is context damage");
                        complete(d.data, want);
                        replay(d, source, want);
                        check(d.region_selection == selection, "reset replay retains exact selection identity");
                        const auto again = execute_vector_clear_menu(d, {0x314, true});
                        check(again.performed && !again.storage_changed && again.history_recorded &&
                                  again.erased_lines == 0,
                              "eligible empty FullPlane still owns native BOOL/history");
                        complete(d.data, want);
                    }
}
void whole() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned child : {0x21210001u, 0x21220001u})
                for (int selector : {0, 1})
                    for (bool hidden : {false, true}) {
                        for (unsigned flags : {0u, 4u, 0x100u, 0x200u, 0x300u}) {
                            auto source = o::whole(depth, owner, child, selector, false, hidden),
                                 want = o::whole(depth, owner, child, selector, true, hidden);
                            source.layers[0].common.flags[3] = want.layers[0].common.flags[3] = 0;
                            Document d(source);
                            d.transact("real prior Redo", [](auto& data) { data.preview.push_back(0x77); });
                            d.undo();
                            const auto generation = d.state_generation();
                            const auto r = execute_vector_clear_menu(d, {flags, true});
                            check(
                                r.handled && r.performed && r.storage_changed && !r.history_required &&
                                    !r.history_recorded && r.erased_lines == 1 && d.can_redo() &&
                                    d.state_generation() == generation + 1,
                                "marked Whole with unconfigured actual scope publishes storage once and retains old Redo");
                            complete(d.data, want);
                            d.redo();
                            check(d.data.preview.back() == 0x77,
                                  "storage-only clear retains an actual replayable old Redo");
                        }
                    }
}
void point() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned child : {0x21210001u, 0x21220001u})
                for (bool reversed : {false, true})
                    for (int state : {2, 3, 4})
                        for (unsigned flags : {1u, 0x111u, 0x201u, 0x311u}) {
                            const bool mask = state >= 3;
                            const auto source = reversed ? reverse::literal(depth, owner, child, false, mask)
                                                         : o::point_partial(depth, owner, child, false, mask);
                            const auto want = reversed ? reverse::literal(depth, owner, child, true, mask)
                                                       : o::point_partial(depth, owner, child, true, mask);
                            Document d(source);
                            d.set_region_selection(mask ? o::actual_mask(SelectionLayerState(state)) : o::rectangle());
                            const auto selection = d.region_selection;
                            const auto r = execute_vector_clear_menu(d, {flags, true});
                            check(
                                r.handled && r.performed && r.storage_changed && r.history_required &&
                                    r.history_recorded && r.erased_lines == 1,
                                "actual Point priority retains independent left/right native copies even with Trim and high flags");
                            check(r.immediate_dirty == VectorBounds{-2, 126, 515, 131} &&
                                      r.context_dirty == VectorBounds{-2, 126, 515, 131},
                                  "Point preserves original saved LC as independent dirty/context union");
                            complete(d.data, want);
                            replay(d, source, want);
                            check(d.region_selection == selection,
                                  "actual mask/rectangle retains original source identity through history");
                            Document all(source);
                            all.set_region_selection(d.region_selection);
                            const auto no = execute_vector_clear_menu(all, {flags | 4, true});
                            check(no.handled && !no.performed && !no.storage_changed && no.history_recorded,
                                  "ALL miss with positive actual scope still records conditional native history");
                            complete(all.data, source);
                            replay(all, source, source);
                        }
}
RegionSelection trim_selection(int state, bool miss = false) {
    if (state == 2)
        return rectangle_selection(miss ? Rect{50, 25, 1, 1} : Rect{14, 7, 2, 3}, {}, {64, 32});
    auto mask = std::make_shared<BinaryMask>(64, 32);
    if (miss)
        mask->set(50, 25);
    else
        for (int y = 7; y < 10; ++y)
            for (int x = 14; x < 16; ++x)
                mask->set(x, y);
    return {SelectionLayerState(state), miss ? Rect{50, 25, 1, 1} : Rect{14, 7, 2, 3}, {}, std::move(mask), {64, 32}};
}
void trim() {
    namespace t = vert_trim_oracle;
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned child : {0x21210001u, 0x21220001u})
                for (int forward : {0, 1})
                    for (int state : {2, 3, 4})
                        for (bool visible : {false, true})
                            for (bool same : {false, true}) {
                                if (same && !visible)
                                    continue;
                                auto source = t::fixture(depth, owner, child, forward, false, visible, true, same),
                                     want = t::fixture(depth, owner, child, forward, true, visible, true, same);
                                source.layers[0].common.flags[3] = want.layers[0].common.flags[3] = 0;
                                if (!same)
                                    source.layers[0].planes[1].common.flags[0] =
                                        want.layers[0].planes[1].common.flags[0] = 1;
                                const auto selection = trim_selection(state);
                                for (unsigned flags : {0x10u, 0x14u, 0x110u, 0x314u}) {
                                    const VectorClearMenuOptions options{flags, true};
                                    check(can_clear_vector_menu(source, options, selection),
                                          "paired Trim public query admits marks and all high flag lanes");
                                    Document d(source);
                                    d.set_region_selection(selection);
                                    const auto generations = d.state_generation();
                                    VectorClearMenuSession session(d, options);
                                    const auto out = session.finish();
                                    check(
                                        out.handled && out.performed && out.storage_changed && out.history_required &&
                                            out.history_recorded && !out.stale && !out.cancelled &&
                                            out.erased_lines == 1 && out.erased_faces == 0,
                                        "paired Trim session publishes native directed copies with one actual history");
                                    check(out.immediate_dirty == VectorBounds{-2, 126, 515, 131} &&
                                              out.context_dirty == out.immediate_dirty &&
                                              d.state_generation() == generations + 1,
                                          "paired Trim retains original saved cache damage and advances once");
                                    complete(d.data, want);
                                    replay(d, source, want);
                                    check(d.region_selection == selection,
                                          "paired Trim replay retains original rectangle/mask selection");
                                    auto direct = source;
                                    const auto applied = apply_vector_clear_menu(direct, options, selection);
                                    check(applied.handled && applied.performed && applied.history_required &&
                                              !applied.history_recorded && applied.erased_lines == 1,
                                          "direct paired Trim owns candidate publication without Document history");
                                    complete(direct, want);
                                }
                            }
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x20000200u})
            for (int forward : {0, 1})
                for (int state : {0, 2, 3, 4}) {
                    auto source = t::marked_inactive_scope(depth, owner, 0x21210001, forward, false);
                    auto want = state ? t::marked_scope_miss(depth, owner, 0x21210001, forward, true)
                                      : t::marked_inactive_scope(depth, owner, 0x21210001, forward, true);
                    source.layers[0].common.flags[3] = want.layers[0].common.flags[3] = 0;
                    Document d(source);
                    d.transact("real prior Trim Redo", [](auto& data) { data.preview.push_back(0x77); });
                    d.undo();
                    if (state)
                        d.set_region_selection(trim_selection(state, true));
                    const auto selection = d.region_selection;
                    const auto out = execute_vector_clear_menu(d, {0x314, true});
                    check(
                        out.handled && out.performed && out.storage_changed && out.erased_lines == 1 &&
                            out.history_required == bool(state) && out.history_recorded == bool(state),
                        "inactive actual scope deletes; marked actual miss makes a fresh whole copy with independent history admission");
                    complete(d.data, want);
                    check(d.region_selection == selection, "marked Trim keeps exact selection state");
                    if (state)
                        replay(d, source, want);
                    else {
                        check(d.can_redo(), "inactive paired Trim storage publication retains old Redo");
                        d.redo();
                        check(d.data.preview.back() == 0x77, "inactive Trim retains replayable real prior Redo");
                    }
                }
    const auto source = t::fixture(64, 0x24400000, 0x21220001, 0, false, true, true, false);
    auto factory = [&] {
        Document d(source);
        d.set_region_selection(trim_selection(3));
        d.transact("real Trim Redo", [](auto& data) { data.preview.push_back(0x77); });
        d.undo();
        return d;
    };
    auto counted = factory();
    allocation_watch::count = 0;
    allocation_watch::at = 0;
    allocation_watch::on = true;
    const auto ok = execute_vector_clear_menu(counted, {0x314, true});
    allocation_watch::on = false;
    const auto count = allocation_watch::count;
    check(ok.history_recorded && count > 5, "paired Trim actual allocation count includes history admission");
    for (bool fail : {false, true})
        for (std::size_t at : {std::size_t(1), count / 2, count - 2, count - 1, count}) {
            auto d = factory();
            const auto before = d.data;
            const auto generation = d.state_generation();
            std::stop_source stop;
            allocation_watch::count = 0;
            allocation_watch::at = at;
            allocation_watch::fail = fail;
            allocation_watch::stop = fail ? nullptr : &stop;
            allocation_watch::on = true;
            const auto out = execute_vector_clear_menu(d, {0x314, true}, stop.get_token());
            allocation_watch::on = false;
            allocation_watch::stop = nullptr;
            allocation_watch::fail = false;
            check(!out.history_recorded && (fail ? !out.handled : out.cancelled) &&
                      d.state_generation() == generation && d.can_redo() && modal_detail::data_same(d.data, before),
                  "paired Trim early/late stop or allocation failure preserves complete live state and history");
            d.redo();
            check(d.data.preview.back() == 0x77, "paired Trim failure retains real prior Redo");
        }
    allocation_watch::at = 0;
}
void gates() {
    for (unsigned owner : {0x22100000u, 0x20000200u}) {
        const auto source = o::whole(32, owner, 0x21210001, 1, false, false);
        check(can_clear_vector_menu(source, {0x10, true}),
              "marked paired Trim query admits an inactive actual selection");
        for (int kind = 0; kind < 8; ++kind) {
            auto input = source;
            VectorClearMenuOptions options{0, true};
            if (kind == 0)
                options.runtime_enabled = false;
            if (kind == 1)
                input.layers[0].common.flags[1] = 0;
            if (kind == 2)
                input.layers[0].common.flags[2] = 0;
            if (kind == 3)
                input.layers[0].planes[0].common.opacity_mode = 4;
            if (kind == 4)
                input.layers[0].planes[0].opaque = true;
            if (kind == 5)
                input.layers[0].planes[0].common.flags[1] = 0;
            if (kind == 6)
                options.application_flags = 1;
            if (kind == 7)
                input.layers[0].opaque = true;
            check(!can_clear_vector_menu(input, options),
                  "public query rejects unsupported owner or selection conditions");
            Document d(input);
            const auto before = d.data;
            const auto out = execute_vector_clear_menu(d, options);
            check(!out.handled && !out.history_recorded && !d.can_undo() && modal_detail::data_same(d.data, before),
                  "rejected public Vert command publishes neither content nor history");
        }
        for (int kind = 0; kind < 3; ++kind) {
            auto input = source;
            if (kind == 0)
                input.active_plane()->common.flags[3] = 0;
            if (kind == 1)
                input.active_plane()->common.flags[2] = 0;
            if (kind == 2)
                input.active_plane()->common.flags[1] = 0;
            if (kind == 2) {
                auto child = input.layers[0].planes[0];
                child.common.flags[1] = 1;
                child.common.flags[2] = 0;
                child.specific = o::plane({}, {}, {});
                input.layers[0].planes.push_back(child);
            }
            Document d(input);
            const auto out = execute_vector_clear_menu(d, {0, true});
            check(out.handled && !out.performed && !out.storage_changed && !out.history_required &&
                      !out.history_recorded && modal_detail::data_same(d.data, input),
                  "no eligible child has no conditional Vert history");
        }
        for (int state : {2, 3, 4}) {
            Document d(source);
            auto selection = state == 2 ? rectangle_selection({1, 1, 0, 1}, {}, {64, 32})
                                        : o::actual_mask(SelectionLayerState(state));
            if (state >= 3)
                selection.bounds = {50, 25, 1, 1};
            d.set_region_selection(selection);
            const auto out = execute_vector_clear_menu(d, {0, true});
            check(
                out.handled && out.performed && out.history_recorded == (state >= 3),
                "marked Whole derives history from independent actual scope; failed mask intersection keeps native extent");
        }
        for (int x : {64, 80}) {
            const auto selection = rectangle_selection({x, 7, 1, 2}, {}, {64, 32});
            const auto packet = prepare_vector_tool_selection(selection, source.layers[0].common, 144);
            const VectorClearMenuOptions options{0x301, true};
            auto direct = source;
            const auto applied = apply_vector_clear_menu(direct, options, selection, packet);
            Document d(source);
            d.set_region_selection(selection);
            const auto executed = execute_vector_clear_menu(d, options, packet);
            check(!can_clear_vector_menu(source, options, selection, packet) && !applied.handled && !executed.handled &&
                      applied.error == executed.error && modal_detail::data_same(direct, source) &&
                      modal_detail::data_same(d.data, source),
                  "unsupported explicit Paint packet rejects consistently before touch/disjoint coarse miss");
        }
    }
}
void prefix_limits() {
    for (unsigned owner : {0x24400000u, 0x20000200u})
        for (int resource : {0, 1})
            for (bool direct : {false, true}) {
                auto source = o::whole(64, owner, 0x21220001, 1, false, false);
                auto a = decode_vector_line_archive(source.layers[0]);
                if (resource == 0) {
                    for (int i = 4; i < 4088; ++i)
                        a.scales.push_back({i, {0x3f800000, 0}, {}});
                    a.high_water[1] = 4087;
                } else {
                    a.vertices.push_back({3, {300, 300, std::vector<int>(8175, -1)}, {}});
                    a.high_water[0] = 3;
                }
                a.layer_suffix.assign(256 * 1024 + 7, 0xdb);
                source.layers[0].specific = encode_vector_line_archive(a);
                Document d(source);
                d.transact("real old Redo", [](auto& data) { data.preview.push_back(0x77); });
                d.undo();
                const auto before = d.data;
                const auto generation = d.state_generation();
                allocation_watch::source_bytes = d.data.layers[0].specific.size();
                allocation_watch::source_copies = 0;
                allocation_watch::at = 0;
                allocation_watch::on = true;
                const auto out = direct ? apply_vector_clear_menu(d.data, {0x300, true})
                                        : execute_vector_clear_menu(d, {0x300, true});
                allocation_watch::on = false;
                allocation_watch::source_bytes = 0;
                check(!out.handled && !out.history_recorded && !out.storage_changed &&
                          allocation_watch::source_copies == 1 && d.state_generation() == generation && d.can_redo() &&
                          modal_detail::data_same(d.data, before),
                      "failed owning copy of a large vertex graph preserves the complete current state");
                d.redo();
                check(d.data.preview.back() == 0x77, "failed graph copy retains prior Redo");
            }
}
void currency_and_stop() {
    for (unsigned owner : {0x22100000u, 0x20000200u}) {
        const auto source = o::point_partial(32, owner, 0x21210001, false, false);
        for (int kind = 0; kind < 4; ++kind) {
            Document d(source);
            d.set_region_selection(o::rectangle());
            d.transact("old", [](auto& data) { data.preview.push_back(0x77); });
            d.undo();
            VectorClearMenuSession session(d, {1, true});
            if (kind == 0)
                d.data.preview.push_back(0x42);
            if (kind == 1)
                d.data.layers[0].common.name.push_back(0x43);
            if (kind == 2)
                d.data.layers[0].runtime_vector_high_water[0] = 123;
            if (kind == 3)
                d.data.base.lengths[2].reference = 123;
            const auto changed = d.data;
            const auto r = session.finish();
            check(r.stale && !r.history_recorded && d.can_redo() && modal_detail::data_same(d.data, changed),
                  "complete source witness rejects unrelated bytes/H/metadata and retains actual old Redo");
        }
        auto factory = [&] {
            Document d(source);
            d.set_region_selection(o::rectangle());
            d.transact("old", [](auto& data) { data.preview.push_back(0x77); });
            d.undo();
            return d;
        };
        auto counted = factory();
        allocation_watch::on = true;
        allocation_watch::count = 0;
        const auto ok = execute_vector_clear_menu(counted, {1, true});
        allocation_watch::on = false;
        const auto count = allocation_watch::count;
        check(ok.history_recorded && count > 5,
              "actual allocation count includes capture, candidate, rollback and history admission");
        for (bool fail : {false, true})
            for (std::size_t at : {std::size_t(1), count / 2, count - 2, count - 1, count}) {
                auto d = factory();
                const auto before = d.data;
                const auto generation = d.state_generation();
                std::stop_source stop;
                allocation_watch::count = 0;
                allocation_watch::at = at;
                allocation_watch::fail = fail;
                allocation_watch::stop = fail ? nullptr : &stop;
                allocation_watch::on = true;
                const auto r = execute_vector_clear_menu(d, {1, true}, stop.get_token());
                allocation_watch::on = false;
                allocation_watch::stop = nullptr;
                allocation_watch::fail = false;
                check(
                    !r.history_recorded && (fail ? !r.handled : r.cancelled) && d.state_generation() == generation &&
                        d.can_redo() && modal_detail::data_same(d.data, before),
                    "allocation failure or stop at actual late history admission preserves complete content/H/history");
                d.redo();
                check(d.data.preview.back() == 0x77,
                      "late allocation cancellation/failure leaves true old Redo usable");
            }
    }
}
void reentrant_freeze() {
    const auto source = o::point_partial(32, 0x22100000, 0x21210001, false, false);
    Document d(source);
    d.data.preview.resize(2 * 1024 * 1024, 0x62);
    d.set_region_selection(o::rectangle());
    d.transact("real old Redo", [](auto& data) { data.preview[0] = 0x77; });
    d.undo();
    auto cycle = std::make_shared<DocumentData>(source);
    cycle->preview.resize(2 * 1024 * 1024, 0x63);
    cycle->original_content = cycle;
    allocation_watch::document = &d;
    allocation_watch::cycle = cycle;
    allocation_watch::copies = 0;
    allocation_watch::triggered = false;
    allocation_watch::at = 0;
    allocation_watch::on = true;
    const auto out = execute_vector_clear_menu(d, {1, true});
    allocation_watch::on = false;
    allocation_watch::document = nullptr;
    allocation_watch::cycle.reset();
    check(
        allocation_watch::triggered && allocation_watch::copies <= 9 && !out.handled && !out.history_recorded &&
            out.error.find("bad_alloc") == std::string::npos && d.data.original_content == cycle && d.can_redo(),
        "actual allocator-delivered original self-cycle rejects within admitted depth before unbounded recursive clones and preserves newer live source");
    d.data.original_content.reset();
    cycle->original_content.reset();
    d.redo();
    check(d.data.preview[0] == 0x77, "cycle capture rejection leaves real prior Redo replayable");
    auto raster = std::make_shared<DocumentData>(make_document(512, 512, 64));
    auto backing = std::make_shared<Bytes>(raster->active_plane()->raster->tile_bytes(), 0x55);
    raster->active_plane()->raster->tiles[{0, 0}] = backing;
    Document null_source(source);
    null_source.data.original_content = raster;
    null_source.set_region_selection(o::rectangle());
    null_source.transact("real old Redo", [](auto& data) { data.preview.push_back(0x77); });
    null_source.undo();
    allocation_watch::null_tile = &raster->active_plane()->raster->tiles.begin()->second;
    allocation_watch::triggered = false;
    allocation_watch::on = true;
    const auto rejected = execute_vector_clear_menu(null_source, {1, true});
    allocation_watch::on = false;
    allocation_watch::null_tile = nullptr;
    check(allocation_watch::triggered && !rejected.handled && !rejected.history_recorded &&
              !raster->active_plane()->raster->tiles.begin()->second && null_source.can_redo(),
          "actual post-admission tile reset rejects safely and retains newer null backing plus old Redo");
    raster->active_plane()->raster->tiles.begin()->second = backing;
    null_source.redo();
    check(null_source.data.preview.back() == 0x77, "null backing capture rejection retains usable old Redo");
}
void temp_retained_pixels() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21210001u, 0x21220001u})
            for (bool full : {false, true}) {
                const auto literal = [&](bool after) {
                    auto d = o::whole(depth, 0x20000200, alias, 1, after, true);
                    auto& owner = d.layers[0];
                    auto a = decode_vector_line_archive(owner);
                    for (auto& lc : a.lines)
                        lc.value.color = 0xffff0000ffff0000ull;
                    owner.specific = encode_vector_line_archive(a);
                    owner.planes[1].common.flags[1] = 1;
                    owner.planes[1].common.flags[2] = 0;
                    return d;
                };
                const auto source = literal(false), want = literal(true);
                check(source.composite(depth).pixel(4, 4) == Pixel::rgba8(0, 255, 0) &&
                          source.composite(depth).pixel(20, 16) == Pixel::rgba8(0, 255, 0),
                      "Temp opaque source contains independent active and retained green Lines");
                Document doc(source);
                doc.set_region_selection(full ? full_selection(64, 32) : o::rectangle());
                const auto r = execute_vector_clear_menu(doc, {full ? 0x314u : 0u, true});
                check(r.handled && r.performed && r.erased_lines == 1 && r.history_recorded,
                      "Temp Full or marked Whole keeps a visible unmarked sibling and records actual history");
                complete(doc.data, want);
                replay(doc, source, want);
                const auto image = doc.data.composite(depth);
                check(image.pixel(4, 4).a == 0 && image.pixel(20, 16) == Pixel::rgba8(0, 255, 0),
                      "Temp Clear removes active opaque pixels and retains literal sibling pixels");
            }
}
void full_scope_gate() {
    for (unsigned owner : {0x22100000u, 0x24400000u, 0x20000200u}) {
        auto source = o::whole(32, owner, 0x21210001, 1, false, true),
             want = o::whole(32, owner, 0x21210001, 1, true, true);
        for (auto* data : {&source, &want}) {
            auto& peer = data->layers[0].planes[1];
            peer.common.flags[1] = peer.common.flags[2] = 1;
            peer.common.flags[3] = 0;
        }
        Document doc(source);
        doc.set_region_selection(full_selection(64, 32));
        const auto result = execute_vector_clear_menu(doc, {0x314, true});
        check(result.handled && result.history_recorded && result.erased_lines == 1,
              "FullPlane collector retains worker scope gate for an unmarked visible peer");
        complete(doc.data, want);
        replay(doc, source, want);
    }
}
void temp_metadata_and_mask() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21210001u, 0x21220001u}) {
            const auto source = o::point_partial(depth, 0x20000200, alias, false, false);
            for (int bad = 0; bad < 6; ++bad) {
                auto input = source;
                if (bad == 0)
                    input.layers[0].family = 0x20000100;
                if (bad == 1)
                    input.active_plane()->family = 0x21110001;
                if (bad == 2)
                    input.active_plane()->common.resolution *= 2;
                if (bad == 3) {
                    auto child = *input.active_plane();
                    child.family = 0x21120001;
                    Writer list;
                    list.i32(1);
                    list.i32(0);
                    child.specific = list.data;
                    child.common.flags[1] = 0;
                    input.layers[0].planes.push_back(child);
                }
                if (bad == 4)
                    input.layers[0].common.depth = 8;
                if (bad == 5)
                    input.layers[0].common.opacity_mode = 4;
                Document doc(input);
                doc.transact("real Temp Redo", [](auto& data) { data.preview.push_back(0x77); });
                const auto redo = doc.data;
                doc.undo();
                const auto before = modal_detail::frozen(doc.data, {});
                const auto generation = doc.state_generation();
                const auto out = execute_vector_clear_menu(doc, {0x300, true});
                check(!out.handled && !out.error.empty() && !out.storage_changed && !out.history_recorded &&
                          !doc.can_undo() && doc.can_redo() && doc.state_generation() == generation &&
                          modal_detail::data_same(doc.data, before),
                      "Temp Clear family/DPI/depth/mode or conflicting hidden LC ownership rejects atomically");
                doc.redo();
                check(modal_detail::data_same(doc.data, redo),
                      "Temp Clear failed metadata retains executable old Redo");
            }
            auto mixed = source;
            auto pure = mixed.layers[0].planes[0];
            pure.common.runtime_identity = next_element_identity();
            pure.family = 0x21120001;
            pure.common.flags[1] = 0;
            pure.specific = Bytes(4, 0);
            mixed.layers[0].planes.push_back(pure);
            Document allowed(mixed);
            const auto accepted = execute_vector_clear_menu(allowed, {0x300, true});
            check(accepted.handled && !accepted.performed && !accepted.history_recorded &&
                      modal_detail::data_same(allowed.data, mixed),
                  "legal empty hidden Pure sibling admits the mixed Temp nonFull no-op");
            Document doc(source);
            auto selection = o::actual_mask(SelectionLayerState::VectorIndicated);
            doc.set_region_selection(selection);
            VectorClearMenuSession session(doc, {1, true});
            std::const_pointer_cast<BinaryMask>(selection.mask)->set(8, 7, false);
            const auto out = session.finish();
            check(out.stale && !out.handled && !out.history_recorded && !doc.can_undo() &&
                      modal_detail::data_same(doc.data, source),
                  "Temp Clear captures actual state4 mask and rejects real bit drift");
        }
}
}  // namespace
int main() {
    try {
        full();
        whole();
        point();
        trim();
        gates();
        prefix_limits();
        currency_and_stop();
        reentrant_freeze();
        temp_retained_pixels();
        full_scope_gate();
        temp_metadata_and_mask();
        std::cout << checks << " public Vert Clear checks passed\n";
    } catch (const std::exception& e) {
        allocation_watch::on = false;
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
