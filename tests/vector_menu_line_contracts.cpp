#include "vector_native_history_fields.hpp"
#include "retas/vector_fill_menu.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_menu_gray_line_fixture.hpp"
#include "vector_menu_pure_line_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <source_location>
#include <new>

namespace menu_allocation_watch {
std::size_t owner_bytes{}, list_bytes{};
bool owner_allocated{}, list_allocated{};
}  // namespace menu_allocation_watch
void* operator new(std::size_t n) {
    using namespace menu_allocation_watch;
    if (owner_bytes && n == owner_bytes) {
        owner_allocated = true;
        throw std::bad_alloc();
    }
    if (list_bytes && n == list_bytes) {
        list_allocated = true;
        throw std::bad_alloc();
    }
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}

namespace {
using namespace retas;
namespace g = gray_line_oracle;
namespace p = pure_clear_research_v2;
std::size_t checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
VectorFillMenuRequest gray(unsigned flags) {
    return {VectorFillMenuOperation::ChangeGray, g::requested_color, flags, true};
}
void complete(const DocumentData& got, const DocumentData& want,
              const std::source_location& caller = std::source_location::current()) {
    if (encode_cel(got) != encode_cel(want))
        std::cerr << "Complete caller " << caller.line() << " owner " << std::hex << want.layers[0].family << std::dec
                  << "\n";
    check(encode_cel(got) == encode_cel(want), "public edit complete independent CEL");
    check(got.layers[0].runtime_vector_high_water == want.layers[0].runtime_vector_high_water,
          "public edit complete runtime H");
    const auto saved = encode_cel(got);
    const auto reopened = decode_cel(saved);
    const auto loaded_save = encode_cel(reopened);
    check(encode_cel(decode_cel(loaded_save)) == loaded_save,
          "canonical save is stable after native load reconstructs allocator H");
    for (int depth : {32, 64}) {
        const auto image = got.composite(depth), expected = want.composite(depth), again = reopened.composite(depth);
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x) {
                check(image.pixel(x, y) == expected.pixel(x, y), "full normal consumer matches independent graph");
                check(again.pixel(x, y) == expected.pixel(x, y), "full reopened consumer matches independent graph");
            }
    }
}
DocumentData gray_replay_expected(DocumentData expected) {
    auto& owner = expected.layers[0];
    const auto* child = expected.active_plane();
    const bool paint = owner.family == 0x21200000u;
    const bool draw = owner.family == 0x22100000u || owner.family == 0x24400000u || paint;
    if (draw && child && (child->family == 0x21210001u || child->family == 0x21220001u)) {
        auto archive = paint ? decode_vector_paint_archive(owner) : VectorPaintArchive{};
        auto& graph = archive.base;
        if (!paint)
            graph = decode_vector_line_archive(owner);
        vector_graph_detail::OwnerLists lists(*child, nullptr);
        std::vector<int> vertices, models;
        const auto add = [](std::vector<int>& ids, int id) {
            if (std::ranges::find(ids, id) == ids.end())
                ids.push_back(id);
        };
        // 646550 discovers topology in the captured LC chain's physical order.
        // This only changes the expected replay; first application stays exact.
        for (int id : lists.lines) {
            auto& line = vector_graph_detail::record(graph.lines, id).value;
            line.color = child->common.color;
            for (const auto member : line.members) {
                add(models, member.model);
                const auto& model = vector_graph_detail::record(graph.models, member.model).value;
                for (int sid : model.subcurves) {
                    const auto& sc = vector_graph_detail::record(graph.subcurves, sid).value;
                    add(vertices, sc.vertex_a);
                    add(vertices, sc.vertex_b);
                }
            }
        }
        lists.vertices = std::move(vertices);
        lists.models = std::move(models);
        lists.publish(owner.planes[std::size_t(owner.current_plane)], nullptr);
        owner.specific = paint ? encode_vector_paint_archive(archive) : encode_vector_line_archive(graph);
    }
    if (paint && child && (child->family == 0x21110001u || child->family == 0x21120001u))
        return retas_test::replay_vertex_discovery(std::move(expected));
    return expected;
}
void history(Document& d, const DocumentData& source, const DocumentData& want,
             const std::source_location& caller = std::source_location::current()) {
    // Literal after-files can have separately generated preview/raw baselines.
    // This command changes only the target layer; retained document backing
    // and stored preview still belong to the source revision on both replays.
    auto expected = source;
    expected.layers = want.layers;
    check(d.can_undo(), "actual native history is present");
    d.undo();
    if (!retas_test::native_history_equal(d.data, gray_replay_expected(source)) &&
        source.layers[0].family == 0x21200000) {
        std::cerr << "Undo caller " << caller.line() << " Border regions:";
        for (int id : decode_vector_paint_archive(d.data.layers[0]).border.regions)
            std::cerr << " " << id;
        std::cerr << " expected:";
        for (int id : decode_vector_paint_archive(source.layers[0]).border.regions)
            std::cerr << " " << id;
        std::cerr << "\n";
    }
    check(retas_test::native_history_equal(d.data, gray_replay_expected(source)),
          "Undo restores native copied fields and receiver properties");
    d.redo();
    if (!retas_test::native_history_equal(d.data, gray_replay_expected(expected)))
        std::cerr << "History caller " << caller.line() << " owner " << std::hex << source.layers[0].family << " child "
                  << source.active_plane()->family << std::dec << "\n";
    check(retas_test::native_history_equal(d.data, gray_replay_expected(expected)),
          "Redo restores native copied fields and receiver properties");
}
void gray_direct() {
    for (int depth : {32, 64})
        for (auto kind : {g::Owner::Vert2121, g::Owner::Vert2122, g::Owner::PaintPure, g::Owner::SelectPure,
                          g::Owner::Temp2121, g::Owner::Temp2122, g::Owner::PaintVert2121, g::Owner::PaintVert2122,
                          g::Owner::SelectVert2121, g::Owner::SelectVert2122})
            for (bool other_alias : {false, true}) {
                if (other_alias && (g::temp(kind) || g::paint_vert(kind)))
                    continue;
                auto source = g::direct(depth, kind, false);
                auto want = g::direct(depth, kind, true);
                if (other_alias) {
                    if (g::pure(kind))
                        source.active_plane()->family = want.active_plane()->family = 0x21110001;
                    else
                        source.layers[0].family = want.layers[0].family = 0x24400000;
                }
                check(can_apply_vector_fill_menu(source, gray(0x200)),
                      "native Gray query admits supported actual owner");
                auto direct = source;
                const auto out = apply_vector_fill_menu(direct, gray(0x200));
                check(out.accepted && out.performed && out.storage_changed && !out.history_recorded &&
                          out.changed_bounds == g::direct_changed && out.context_dirty == g::direct_context &&
                          out.dirty == g::direct_redraw,
                      "direct MC marked-run native channels");
                complete(direct, want);
                Document d(source);
                auto result = execute_vector_fill_menu(d, gray(0x200));
                check(result.accepted && result.history_recorded && result.document_damage == g::direct_redraw,
                      "marked Gray public history and document damage");
                complete(d.data, want);
                history(d, source, want);
                for (unsigned flags : {0x220u, 0x201u, 0x221u}) {
                    auto all = source;
                    auto expected = g::color_only(source);
                    Document doc(all);
                    const auto r = execute_vector_fill_menu(doc, gray(flags));
                    check(r.accepted && r.performed && r.history_recorded,
                          "skip/force direct writes report native BOOL/history");
                    complete(doc.data, expected);
                    history(doc, all, expected);
                }
                auto no_scope = source;
                no_scope.active_plane()->common.flags[3] = 0;
                Document forced(no_scope);
                const auto forced_want = g::color_only(no_scope);
                check(execute_vector_fill_menu(forced, gray(0x200)).history_recorded,
                      "child scope0 forces full Line write");
                complete(forced.data, forced_want);
                auto none = g::direct(depth, kind, false, g::old_color, 0);
                Document noop(none);
                const auto n = execute_vector_fill_menu(noop, gray(0x200));
                check(n.accepted && !n.performed && !n.storage_changed && !n.history_recorded && !noop.can_undo() &&
                          modal_detail::data_same(noop.data, none),
                      "no MC marks leaves actual history and data untouched");
                auto equal = g::color_only(source);
                Document same(equal);
                const auto same_result = execute_vector_fill_menu(same, gray(0x220));
                check(same_result.accepted && same_result.performed && !same_result.storage_changed &&
                          same_result.history_recorded,
                      "equal Line RGB still owns native bounds and history");
                history(same, equal, equal);
            }
}
void gray_spatial() {
    for (int depth : {32, 64})
        for (auto kind : {g::Owner::Vert2121, g::Owner::Vert2122, g::Owner::PaintPure, g::Owner::SelectPure,
                          g::Owner::Temp2121, g::Owner::Temp2122, g::Owner::PaintVert2121, g::Owner::PaintVert2122,
                          g::Owner::SelectVert2121, g::Owner::SelectVert2122})
            for (int selector : {0, 1})
                for (int state : {1, 2, 3, 4}) {
                    const bool mask = state >= 3;
                    auto source = state == 1 ? g::spatial_full(depth, kind, selector, false)
                                             : g::spatial(depth, kind, selector, false, mask);
                    auto want = state == 1 ? g::spatial_full(depth, kind, selector, true)
                                           : g::spatial(depth, kind, selector, true, mask);
                    auto selection = state == 1 ? full_selection(64, 32)
                                     : mask     ? g::actual_mask(SelectionLayerState(state))
                                                : g::rectangle();
                    Document doc(source);
                    doc.set_region_selection(selection);
                    const auto original_selection = doc.region_selection;
                    const auto r = execute_vector_fill_menu(doc, gray(0x221));
                    check(r.accepted && r.performed && r.storage_changed && r.history_recorded,
                          "actual spatial Gray uses rect/mask with positive native history");
                    if (state != 1)
                        check(r.changed_bounds == (mask ? g::mask_changed : g::rectangle_changed) &&
                                  r.context_dirty == g::spatial_context && r.dirty == g::spatial_redraw,
                              "actual rectangle/mask exact split CP bounds and redraw");
                    complete(doc.data, want);
                    check(doc.region_selection == original_selection,
                          "spatial public command preserves original selection identity");
                    history(doc, source, want);
                    check(doc.region_selection == original_selection, "Undo/Redo preserves current selection identity");
                }
}
void gray_snap_and_currency() {
    for (int depth : {32, 64})
        for (auto kind :
             {g::Owner::Vert2121, g::Owner::PaintPure, g::Owner::Temp2121, g::Owner::Temp2122, g::Owner::PaintVert2121,
              g::Owner::PaintVert2122, g::Owner::SelectVert2121, g::Owner::SelectVert2122}) {
            const auto source = g::no_selected(depth, kind, false), want = g::no_selected(depth, kind, true);
            Document doc(source);
            doc.set_region_selection(rectangle_selection({1, 0, 1, 1}, {}, {64, 32}));
            const auto r = execute_vector_fill_menu(doc, gray(0x201));
            check(r.accepted && !r.performed && r.storage_changed && r.history_recorded &&
                      r.changed_bounds == VectorBounds{} && r.dirty == Rect{} &&
                      r.context_dirty == g::no_selected_context,
                  "BOOLfalse selected-empty internal snap still publishes topology/history");
            complete(doc.data, want);
            history(doc, source, want);
            for (bool zero_block : {false, true}) {
                Document d(g::spatial(depth, kind, 1, false, true));
                auto selected = g::actual_mask(SelectionLayerState::VectorIndicated);
                auto mask = std::const_pointer_cast<BinaryMask>(selected.mask);
                if (zero_block) {
                    mask = std::make_shared<BinaryMask>(512, 32);
                    for (int y = 7; y < 9; ++y)
                        for (int x = 8; x < 16; ++x)
                            mask->set(x, y);
                    selected.mask = mask;
                }
                d.set_region_selection(selected);
                const auto before = d.data;
                VectorFillMenuSession session(d, gray(0x201));
                if (zero_block)
                    mask->materialize_block(1, 0);
                else
                    mask->set(8, 7, false);
                const auto out = session.finish();
                check(!out.accepted && out.stale && !out.history_recorded && !d.can_undo() &&
                          modal_detail::data_same(d.data, before),
                      "retained actual mask witness rejects bit or block drift without publication");
            }
            Document stale(g::direct(depth, kind, false));
            VectorFillMenuSession session(stale, gray(0x200));
            stale.data.preview.push_back(0x67);
            const auto changed = stale.data;
            const auto rejected = session.finish();
            check(rejected.stale && !rejected.accepted && !stale.can_undo() &&
                      modal_detail::data_same(stale.data, changed),
                  "complete document witness preserves unrelated current preview changes");
            Document cancelled(g::direct(depth, kind, false));
            const auto initial = cancelled.data;
            std::stop_source stop;
            stop.request_stop();
            const auto out = execute_vector_fill_menu(cancelled, gray(0x200), stop.get_token());
            check(out.cancelled && !out.accepted && !cancelled.can_undo() &&
                      modal_detail::data_same(cancelled.data, initial),
                  "pre-cancel public Line Gray is atomic");
        }
}
DocumentData pure_case(const Bytes& wire) {
    auto d = decode_cel(wire);
    auto a = decode_vector_paint_archive(d.layers[0]);
    // Keep this Clear geometry matrix free of transient material markers.
    // Partial history binding consumes bit28; its separate history contract
    // tests that side effect with the original marked positional fixtures.
    for (auto& g : a.gradations) {
        auto material = decode_vector_gradation(g.value);
        material.flags &= ~0x10000000u;
        g.value = encode_vector_gradation(material);
    }
    for (auto& t : a.textures) {
        auto material = decode_vector_texture(t.value);
        material.flags &= ~0x10000000u;
        t.value = encode_vector_texture(material);
    }
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData pure_partial_replay(DocumentData d) {
    // Partial history retains the exterior Region1, then appends restored0.
    // The copied LC is inside0; no source field is sorted or discarded.
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.border.regions = {1, 0};
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
void pure_clear() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (auto selected :
                 {p::Case::NoMark, p::Case::PartialMCMark, p::Case::ActualMaskHit, p::Case::ActualMaskMiss})
                for (bool indicated : {false, true}) {
                    const bool spatial = selected == p::Case::ActualMaskHit || selected == p::Case::ActualMaskMiss;
                    const auto source = pure_case(p::source(depth, alias, selected));
                    auto want = pure_case(p::want(depth, alias, selected));
                    want.layers[0].runtime_vector_high_water = p::want_runtime_h(selected);
                    VectorClearMenuOptions options;
                    options.application_flags = spatial ? 0x101 : 0x100;
                    RegionSelection selection;
                    if (spatial) {
                        selection.state = indicated ? SelectionLayerState::VectorIndicated : SelectionLayerState::Mask;
                        selection.bounds = {3, 5, 11, 3};
                        selection.carrier_size = {16, 16};
                        selection.mask =
                            std::make_shared<const BinaryMask>(p::actual_mask(selected == p::Case::ActualMaskHit));
                    }
                    Document doc(source);
                    doc.set_region_selection(selection);
                    const auto identity = doc.region_selection;
                    const auto r = execute_vector_clear_menu(doc, options);
                    const auto expected = p::result(selected);
                    check(r.handled && !r.cancelled && !r.stale && r.error.empty() &&
                              r.performed == expected.performed && r.storage_changed == expected.storage_changed &&
                              r.erased_lines == expected.erased_lines && !r.erased_faces && r.history_required &&
                              r.history_recorded,
                          "ordinary Pure-Line Clear BOOL/soft release/unconditional Paint history");
                    check(r.immediate_dirty == expected.immediate && r.context_dirty == expected.broad_context,
                          "ordinary Pure-Line Clear separate damage channels");
                    complete(doc.data, want);
                    history(doc, expected.performed ? pure_partial_replay(source) : source,
                            expected.performed ? pure_partial_replay(want) : want);
                    check(doc.region_selection == identity, "ordinary Clear history keeps actual selection identity");
                    const auto image = doc.data.composite(depth);
                    const auto pixels = p::want_rgba();
                    for (int y = 0; y < 16; ++y)
                        for (int x = 0; x < 16; ++x)
                            check(image.pixel(x, y) == pixels[std::size_t(y) * 16 + x],
                                  "Pure-Line public consumer full independent opaque red/white transparent pixels");
                }
}
void mask_failed_clip() {
    // SDK IntersectRect leaves its existing mask extent intact on failure.
    // These logical boxes pass the independent native four-edge owner test,
    // so the complete independently authored actual-mask output still applies.
    for (int depth : {32, 64})
        for (auto kind : {g::Owner::Vert2121, g::Owner::Vert2122, g::Owner::PaintPure, g::Owner::SelectPure,
                          g::Owner::Temp2121, g::Owner::Temp2122, g::Owner::PaintVert2121, g::Owner::PaintVert2122,
                          g::Owner::SelectVert2121, g::Owner::SelectVert2122})
            for (int selector : {0, 1})
                for (int state : {3, 4})
                    for (Rect clip : {Rect{24, 7, 8, 2}, Rect{16, 7, 4, 2}, Rect{12, 8, 0, 0}, Rect{12, 7, 0, 2},
                                      Rect{8, 8, 8, 0}}) {
                        const auto source = g::spatial(depth, kind, selector, false, true),
                                   want = g::spatial(depth, kind, selector, true, true);
                        auto selection = g::actual_mask(SelectionLayerState(state));
                        selection.bounds = clip;
                        auto direct = source;
                        const auto out = apply_vector_fill_menu(direct, gray(0x201), selection);
                        check(out.accepted && out.performed && out.storage_changed &&
                                  out.changed_bounds == g::mask_changed && out.context_dirty == g::spatial_context,
                              "Gray failed logical clip retains actual mask extent and native damage");
                        complete(direct, want);
                        Document doc(source);
                        doc.set_region_selection(selection);
                        const auto identity = doc.region_selection;
                        const auto result = execute_vector_fill_menu(doc, gray(0x201));
                        check(result.accepted && result.performed && result.history_recorded,
                              "Gray failed mask clip owns actual public history");
                        complete(doc.data, want);
                        history(doc, source, want);
                        check(doc.region_selection == identity,
                              "Gray failed clip preserves actual selection on Undo/Redo");
                    }
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (int state : {3, 4})
                for (Rect clip :
                     {Rect{0, 5, 2, 3}, Rect{0, 5, 3, 3}, Rect{4, 6, 0, 0}, Rect{4, 5, 0, 3}, Rect{3, 6, 11, 0}}) {
                    const auto source = pure_case(p::source(depth, alias, p::Case::ActualMaskHit));
                    auto want = pure_case(p::want(depth, alias, p::Case::ActualMaskHit));
                    want.layers[0].runtime_vector_high_water = p::want_runtime_h(p::Case::ActualMaskHit);
                    RegionSelection selection;
                    selection.state = SelectionLayerState(state);
                    selection.bounds = clip;
                    selection.carrier_size = {16, 16};
                    selection.mask = std::make_shared<const BinaryMask>(p::actual_mask(true));
                    auto direct = source;
                    const auto out = apply_vector_clear_menu(direct, {0x101, true}, selection);
                    check(out.handled && out.performed && out.erased_lines == 1 && out.history_required,
                          "Pure Clear failed logical clip retains actual mask extent");
                    complete(direct, want);
                    Document doc(source);
                    doc.set_region_selection(selection);
                    const auto identity = doc.region_selection;
                    const auto result = execute_vector_clear_menu(doc, {0x101, true});
                    check(result.handled && result.performed && result.history_recorded && result.erased_lines == 1,
                          "Pure Clear failed mask clip owns actual public history");
                    complete(doc.data, want);
                    history(doc, pure_partial_replay(source), pure_partial_replay(want));
                    check(doc.region_selection == identity,
                          "Pure Clear failed clip preserves actual selection on Undo/Redo");
                }
}
void public_gates() {
    auto source = g::direct(64, g::Owner::Vert2121, false);
    VectorFillMenuRequest fill;
    fill.operation = VectorFillMenuOperation::Fill;
    check(!can_apply_vector_fill_menu(source, fill), "ordinary Fill remains forbidden on Line child");
    for (int bad = 0; bad < 5; ++bad) {
        auto input = source;
        auto request = gray(0x200);
        if (bad == 0)
            request.owner_enabled = false;
        if (bad == 1)
            input.layers[0].common.flags[1] = 0;
        if (bad == 2)
            input.active_plane()->common.flags[1] = 0;
        if (bad == 3)
            input.active_plane()->common.opacity_mode = 4;
        if (bad == 4)
            input.active_plane()->family = 0x40000001;
        const auto before = input;
        const auto r = apply_vector_fill_menu(input, request);
        check(!r.accepted && !r.error.empty() && modal_detail::data_same(input, before),
              "native Gray query declines runtime/visibility/mode4/blocked family atomically");
    }
    auto pure = pure_case(p::source(64, 0x21110001, p::Case::PartialMCMark));
    for (bool active_paint : {false, true}) {
        auto input = pure;
        if (active_paint)
            input.layers[0].current_plane = 1;
        VectorClearMenuOptions options{0x100, true};
        check(can_clear_vector_menu(input, options), "ordinary Paint Clear admits active Pure or Paint child");
        Document doc(input);
        auto r = execute_vector_clear_menu(doc, options);
        check(r.handled && r.performed && r.erased_lines == 1 && r.history_recorded,
              "active Paint dispatch still clears eligible Pure sibling");
    }
    for (int no_eligible = 0; no_eligible < 3; ++no_eligible) {
        auto input = pure;
        auto& child = input.layers[0].planes[0];
        if (no_eligible == 0)
            child.common.flags[1] = 0;
        if (no_eligible == 1)
            child.common.flags[2] = 0;
        if (no_eligible == 2)
            child.common.flags[0] = 1;
        input.layers[0].current_plane = 1;
        Document doc(input);
        const auto r = execute_vector_clear_menu(doc, {0x100, true});
        check(r.handled && !r.performed && !r.storage_changed && r.history_required && r.history_recorded &&
                  modal_detail::data_same(doc.data, input),
              "no eligible Pure retains unconditional Paint-prelude history");
        history(doc, input, input);
    }
    Document busy(pure);
    busy.data.active_plane()->common.flags[0] = 2;
    check(execute_vector_clear_menu(busy, {0x100, true}).erased_lines == 1,
          "native busy2 remains eligible; busy1 alone is excluded");
    for (unsigned flags : {0x100u, 0x101u, 0x104u, 0x105u, 0x110u, 0x111u, 0x114u, 0x115u})
        check(can_clear_vector_menu(pure, {flags, true}, full_selection(16, 16)),
              "Pure FullPlane query admits low-bit variants before fixed Full dispatch");
    check(can_clear_vector_menu(pure, {0x300, true}, full_selection(16, 16)),
          "combined Line and Face query admits an active Pure child");
    for (unsigned flags : {0x104u, 0x110u, 0x114u})
        check(can_clear_vector_menu(pure, {flags, true}),
              "marked Pure Whole/Trim query does not require actual spatial selection");
    auto missing = g::actual_mask(SelectionLayerState::VectorIndicated);
    missing.mask.reset();
    Document no_mask(source);
    no_mask.set_region_selection(missing);
    const auto before = no_mask.data;
    const auto r = execute_vector_fill_menu(no_mask, gray(0x201));
    check(!r.accepted && !r.error.empty() && !no_mask.can_undo() && modal_detail::data_same(no_mask.data, before),
          "actual Gray state4 without backing rejects atomically");
}
void temp_gates() {
    for (int depth : {32, 64})
        for (auto kind : {g::Owner::Temp2121, g::Owner::Temp2122}) {
            auto input = g::direct(depth, kind, false);
            VectorFillMenuRequest fill;
            fill.operation = VectorFillMenuOperation::Fill;
            fill.app_flags = 0;
            check(!can_apply_vector_fill_menu(input, fill), "Temp ChangeGray admission does not admit Fill");
            auto busy = input, want = g::direct(depth, kind, true);
            for (auto* data : {&busy, &want}) {
                data->layers[0].common.flags[0] = data->active_plane()->common.flags[0] = 1;
                data->layers[0].common.flags[2] = data->active_plane()->common.flags[2] = 0;
            }
            check(can_apply_vector_fill_menu(busy, gray(0x200)) && apply_vector_fill_menu(busy, gray(0x200)).performed,
                  "Temp query and execution use enabled/visible gates, not saved busy or marked lanes");
            complete(busy, want);
            for (int bad = 0; bad < 8; ++bad) {
                auto invalid = input;
                auto request = gray(0x201);
                auto selection = g::rectangle();
                if (bad == 0)
                    request.owner_enabled = false;
                if (bad == 1)
                    invalid.layers[0].common.flags[1] = 0;
                if (bad == 2)
                    invalid.active_plane()->common.flags[1] = 0;
                if (bad == 3)
                    invalid.active_plane()->common.opacity_mode = 4;
                if (bad == 4)
                    invalid.active_plane()->family = 0x21110001;
                if (bad == 5)
                    invalid.active_plane()->common.resolution *= 2;
                if (bad == 6)
                    invalid.layers[0].common.opacity_mode = 4;
                if (bad == 7) {
                    selection.state = SelectionLayerState::VectorIndicated;
                    selection.mask.reset();
                }
                Document doc(invalid);
                doc.set_region_selection(selection);
                doc.transact("old Redo", [](auto& q) { q.trailing.push_back(9); }, HistorySelection::PreserveCurrent);
                doc.undo();
                const auto before = modal_detail::frozen(doc.data, {});
                const auto gen = doc.state_generation();
                const auto r = execute_vector_fill_menu(doc, request);
                check(!r.error.empty() && !r.storage_changed && !r.history_recorded && !doc.can_undo() &&
                          doc.can_redo() && doc.state_generation() == gen && modal_detail::data_same(doc.data, before),
                      "Temp query/profile/missing-mask failure preserves full CEL/H/generation and old Redo");
            }
            auto none = g::direct(depth, kind, false, g::old_color, 0);
            Document noop(none);
            noop.transact("old Redo", [](auto& q) { q.trailing.push_back(9); }, HistorySelection::PreserveCurrent);
            const auto redo = noop.data;
            noop.undo();
            const auto gen = noop.state_generation();
            const auto n = execute_vector_fill_menu(noop, gray(0x200));
            check(n.accepted && !n.performed && !n.storage_changed && !n.history_recorded && !noop.can_undo() &&
                      noop.can_redo() && noop.state_generation() == gen && modal_detail::data_same(noop.data, none),
                  "Temp no-mark no-op preserves executable prior Redo");
            noop.redo();
            check(modal_detail::data_same(noop.data, redo), "Temp retained prior Redo still replays");
            const auto selected = full_selection(64, 32);
            const auto packet = prepare_vector_tool_selection(selected, input.layers[0].common, input.base.dpi);
            auto direct = input;
            const auto r = apply_vector_fill_menu(direct, gray(0x201), selected, packet);
            check(!r.error.empty() && !r.storage_changed && modal_detail::data_same(direct, input),
                  "Temp rejects explicit Paint indication packet and never invokes616950");
            Document doc(input);
            doc.set_region_selection(selected);
            bool rejected{};
            try {
                VectorFillMenuSession session(doc, gray(0x201), packet);
            } catch (const std::exception&) {
                rejected = true;
            }
            check(rejected && !doc.can_undo() && modal_detail::data_same(doc.data, input),
                  "Temp frozen-packet constructor rejects atomically");
        }
}
DocumentData with_pure_sibling(DocumentData d) {
    auto& owner = d.layers[0];
    auto a = decode_vector_paint_archive(owner);
    a.base.vertices.push_back({20, {64, 320, {20}}, {0xe1}});
    a.base.vertices.push_back({21, {192, 320, {20}}, {0xe2}});
    a.base.subcurves.push_back({20, {20, 21, 128, 320, 9, {}}, {0xe3}});
    VectorModelCurve model;
    model.subcurves = {20};
    model.flags = 3;
    model.line = 9;
    model.targets = {-1, -1};
    model.crosspoints = {-1, -1};
    model.scalars = {64, 320, 193, 321, 48, 304, 209, 337};
    a.base.models.push_back({9, model, {0xe4}});
    VectorLine line;
    line.members = {{9, 1}};
    line.half_width_bits = 0x41800000;
    line.color = 0xffff0000ffff0000ull;
    line.archived_bounds = {48, 304, 209, 337};
    a.base.lines.push_back({9, line, {0xe5}});
    a.border.vertices.insert(a.border.vertices.end(), {20, 21});
    a.border.models.push_back(9);
    for (auto [pool, high] : std::array<std::pair<unsigned, int>, 4>{{{0, 21}, {2, 20}, {3, 9}, {5, 9}}}) {
        a.base.high_water[pool] = std::max(a.base.high_water[pool], high);
        if (owner.runtime_vector_high_water[pool])
            owner.runtime_vector_high_water[pool] = std::max(*owner.runtime_vector_high_water[pool], high);
    }
    owner.specific = encode_vector_paint_archive(a);
    Plane pure = *d.active_plane();
    pure.family = 0x21110001;
    pure.specific = g::pure_list({9});
    pure.suffix = {0xe6};
    owner.planes.push_back(pure);
    return d;
}
void mixed_pure_sibling() {
    for (int depth : {32, 64})
        for (auto kind :
             {g::Owner::PaintVert2121, g::Owner::PaintVert2122, g::Owner::SelectVert2121, g::Owner::SelectVert2122})
            for (bool spatial : {false, true}) {
                const auto input = with_pure_sibling(spatial ? g::spatial(depth, kind, 1, false, false)
                                                             : g::direct(depth, kind, false)),
                           want = with_pure_sibling(spatial ? g::spatial(depth, kind, 1, true, false)
                                                            : g::direct(depth, kind, true));
                Document doc(input);
                if (spatial)
                    doc.set_region_selection(g::rectangle());
                const auto r = execute_vector_fill_menu(doc, gray(spatial ? 0x201 : 0x200));
                check(r.accepted && r.performed && r.history_recorded,
                      "current Vert on mixed Paint/Select owner edits only its own Line graph");
                complete(doc.data, want);
                check(doc.data.layers[0].planes[2].specific == input.layers[0].planes[2].specific &&
                          doc.data.composite(depth).pixel(6, 20) == Pixel::rgba8(0, 255, 0),
                      "independent Pure sibling keeps complete LC ownership and opaque green pixels");
                history(doc, input, want);
            }
}
void paint_vert_gates() {
    for (int depth : {32, 64})
        for (auto kind :
             {g::Owner::PaintVert2121, g::Owner::PaintVert2122, g::Owner::SelectVert2121, g::Owner::SelectVert2122}) {
            const auto input = g::direct(depth, kind, false);
            VectorFillMenuRequest fill;
            fill.operation = VectorFillMenuOperation::Fill;
            fill.app_flags = 0;
            check(!can_apply_vector_fill_menu(input, fill),
                  "Paint/Select current Vert ChangeGray route does not admit Fill");
            for (int bad = 0; bad < 6; ++bad) {
                auto invalid = input;
                auto request = gray(0x200);
                if (bad == 0)
                    request.owner_enabled = false;
                if (bad == 1)
                    invalid.active_plane()->common.flags[1] = 0;
                if (bad == 2)
                    invalid.layers[0].common.flags[1] = 0;
                if (bad == 3)
                    invalid.active_plane()->common.opacity_mode = 4;
                if (bad == 4)
                    invalid.active_plane()->common.resolution *= 2;
                if (bad == 5) {
                    auto a = decode_vector_paint_archive(invalid.layers[0]);
                    const auto topology = vector_line_plane_topology(*invalid.active_plane());
                    a.border.vertices.insert(a.border.vertices.end(), topology.vertices.begin(),
                                             topology.vertices.end());
                    a.border.models.insert(a.border.models.end(), topology.models.begin(), topology.models.end());
                    invalid.layers[0].specific = encode_vector_paint_archive(a);
                }
                const auto before = invalid;
                const auto r = apply_vector_fill_menu(invalid, request);
                check(!r.error.empty() && !r.storage_changed && modal_detail::data_same(invalid, before),
                      "Paint/Select Vert runtime/hidden/mode/DPI or competing Border/Vert topology rejects atomically");
            }
            auto none = g::direct(depth, kind, false, g::old_color, 0);
            Document noop(none);
            noop.transact("old Redo", [](auto& q) { q.trailing.push_back(9); }, HistorySelection::PreserveCurrent);
            const auto redo = noop.data;
            noop.undo();
            const auto gen = noop.state_generation();
            const auto n = execute_vector_fill_menu(noop, gray(0x200));
            check(n.accepted && !n.performed && !n.storage_changed && !n.history_recorded && !noop.can_undo() &&
                      noop.can_redo() && noop.state_generation() == gen && modal_detail::data_same(noop.data, none),
                  "Paint/Select Vert no-mark release preserves real old Redo without Paint history");
            noop.redo();
            check(modal_detail::data_same(noop.data, redo), "Paint/Select Vert retained Redo still replays");
            const auto selected = full_selection(64, 32);
            const auto packet = prepare_vector_tool_selection(selected, input.layers[0].common, input.base.dpi);
            auto direct = input;
            const auto r = apply_vector_fill_menu(direct, gray(0x201), selected, packet);
            check(!r.error.empty() && !r.storage_changed && modal_detail::data_same(direct, input),
                  "Paint/Select Vert requires actual selection and rejects a Paint indication packet");
        }
}
void ordinary_active_pure_boundary() {
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (bool mixed : {false, true}) {
                    auto input = g::direct(depth, g::Owner::Vert2121, false);
                    input.layers[0].family = family;
                    auto& plane = *input.active_plane();
                    plane.family = alias;
                    plane.specific = g::pure_list({0});
                    if (mixed) {
                        auto sibling = plane;
                        sibling.family = 0x21220001;
                        sibling.specific = g::vert_lists({}, {}, {});
                        sibling.common.flags[1] = sibling.common.flags[2] = 0;
                        input.layers[0].planes.push_back(sibling);
                    }
                    const auto wire = encode_cel(input);
                    const auto reopened = decode_cel(wire);
                    check(encode_cel(reopened) == wire &&
                              vector_line_plane_references(*reopened.active_plane()) == std::vector<int>{0},
                          "ordinary active Pure archive remains readable independently of editing admission");
                    Document doc(input);
                    doc.transact(
                        "old Redo", [](auto& q) { q.trailing.push_back(9); }, HistorySelection::PreserveCurrent);
                    const auto redo = doc.data;
                    doc.undo();
                    for (int state : {0, 1, 2, 3, 4}) {
                        auto selected = state == 0   ? RegionSelection{}
                                        : state == 1 ? full_selection(64, 32)
                                        : state == 2 ? g::rectangle()
                                                     : g::actual_mask(SelectionLayerState(state));
                        doc.set_region_selection(selected);
                        const auto before = modal_detail::frozen(doc.data, {});
                        const auto generation = doc.state_generation(),
                                   selection_generation = doc.region_selection_generation();
                        for (unsigned flags : {0x200u, 0x220u, 0x201u, 0x221u}) {
                            const auto request = gray(flags);
                            check(!can_apply_vector_fill_menu(doc.data, request, selected),
                                  "ordinary active Pure public query rejects native Border/history layout mismatch");
                            using namespace menu_allocation_watch;
                            owner_bytes = doc.data.layers[0].specific.size();
                            owner_allocated = false;
                            const auto direct = apply_vector_fill_menu(doc.data, request, selected),
                                       out = execute_vector_fill_menu(doc, request);
                            owner_bytes = 0;
                            check(!direct.accepted && !direct.error.empty() && !direct.storage_changed &&
                                      !out.accepted && !out.error.empty() && !out.history_recorded && !owner_allocated,
                                  "ordinary active Pure direct and public rejection precede owning graph clone");
                            bool rejected{};
                            try {
                                VectorFillMenuSession session(doc, request);
                            } catch (const std::exception&) {
                                rejected = true;
                            }
                            check(
                                rejected && modal_detail::data_same(doc.data, before) &&
                                    doc.state_generation() == generation &&
                                    doc.region_selection_generation() == selection_generation &&
                                    doc.region_selection == selected && !doc.can_undo() && doc.can_redo(),
                                "ordinary active Pure rejection preserves complete CEL/H, selection, epochs and actual Redo");
                        }
                    }
                    const auto selected = full_selection(64, 32);
                    const auto packet = prepare_vector_tool_selection(selected, input.layers[0].common, input.base.dpi);
                    doc.set_region_selection(selected);
                    bool rejected{};
                    try {
                        VectorFillMenuSession session(doc, gray(0x201), packet);
                    } catch (const std::exception&) {
                        rejected = true;
                    }
                    check(rejected && !doc.can_undo() && doc.can_redo() && modal_detail::data_same(doc.data, input),
                          "ordinary active Pure frozen-packet session also rejects atomically");
                    doc.redo();
                    check(modal_detail::data_same(doc.data, redo),
                          "ordinary active Pure rejection retains executable prior Redo");
                }
}
void temp_mixed_gray() {
    for (int depth : {32, 64})
        for (auto kind : {g::Owner::Temp2121, g::Owner::Temp2122})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (bool hidden : {false, true}) {
                    const auto sibling = [&](DocumentData d) {
                        return g::temp_pure_sibling(std::move(d), alias, hidden);
                    };
                    const auto input = sibling(g::direct(depth, kind, false)),
                               want = sibling(g::direct(depth, kind, true));
                    auto direct = input;
                    check(apply_vector_fill_menu(direct, gray(0x200)).performed,
                          "Temp current Vert direct mark partition admits an independent loaded Pure sibling");
                    complete(direct, want);
                    Document marked(input);
                    check(execute_vector_fill_menu(marked, gray(0x200)).history_recorded,
                          "Temp mixed owner owns positive-context public history");
                    complete(marked.data, want);
                    history(marked, input, want);
                    for (unsigned flags : {0x220u, 0x201u, 0x221u}) {
                        Document doc(input);
                        const auto expected = g::color_only(input);
                        const auto r = execute_vector_fill_menu(doc, gray(flags));
                        check(r.accepted && r.performed && r.history_recorded,
                              "Temp mixed skip/force keeps native Line damage and history");
                        complete(doc.data, expected);
                        history(doc, input, expected);
                    }
                    for (int selector : {0, 1})
                        for (int state : {1, 2, 3, 4}) {
                            const auto source =
                                sibling(state == 1 ? g::spatial_full(depth, kind, selector, false)
                                                   : g::spatial(depth, kind, selector, false, state >= 3));
                            const auto expected =
                                sibling(state == 1 ? g::spatial_full(depth, kind, selector, true)
                                                   : g::spatial(depth, kind, selector, true, state >= 3));
                            Document doc(source);
                            const auto selection = state == 1   ? full_selection(64, 32)
                                                   : state == 2 ? g::rectangle()
                                                                : g::actual_mask(SelectionLayerState(state));
                            doc.set_region_selection(selection);
                            const auto r = execute_vector_fill_menu(doc, gray(0x201));
                            check(r.accepted && r.performed && r.history_recorded && doc.region_selection == selection,
                                  "Temp mixed current Vert cuts only its actual state1–4 scope");
                            complete(doc.data, expected);
                            history(doc, source, expected);
                            check(doc.data.layers[0].planes[1].specific == source.layers[0].planes[1].specific,
                                  "Temp mixed spatial edit retains literal Pure LC list and suffix");
                        }
                    const auto pixels = marked.data.composite(depth);
                    check(hidden ? pixels.pixel(6, 20).a == 0 : pixels.pixel(6, 20) == Pixel::rgba8(0, 255, 0),
                          "Temp mixed consumer respects hidden Pure and renders independent visible green pixels");
                    const auto source = sibling(g::no_selected(depth, kind, false)),
                               expected = sibling(g::no_selected(depth, kind, true));
                    Document snapped(source);
                    snapped.set_region_selection(rectangle_selection({1, 0, 1, 1}, {}, {64, 32}));
                    const auto r = execute_vector_fill_menu(snapped, gray(0x201));
                    check(r.accepted && !r.performed && r.storage_changed && r.history_recorded,
                          "Temp mixed BOOLfalse snap retains independent Pure graph and positive-context history");
                    complete(snapped.data, expected);
                    history(snapped, source, expected);
                }
}
DocumentData temp_pure_topology(DocumentData d, bool shared, bool own, bool split) {
    auto& owner = d.layers[0];
    auto a = decode_vector_line_archive(owner);
    // Native append-new/remove-old keeps the sibling SC before the new SC.
    if (shared) {
        auto& vertex = a.vertices[0].value;
        if (split)
            vertex.subcurves.insert(vertex.subcurves.begin(), 20);
        else
            vertex.subcurves.push_back(20);
        a.vertices[a.vertices.size() - 2].value.subcurves.clear();
        auto& sub = a.subcurves.back().value;
        sub.vertex_a = 0;
        sub.control_x = (vertex.x + 192) / 2;
        sub.control_y = (vertex.y + 320) / 2;
        auto& model = a.models.back().value;
        model.scalars = {vertex.x, 128, 193, 321, vertex.x - 17, 111, 209, 337};
        a.lines.back().value.archived_bounds = {vertex.x - 17, 111, 209, 337};
    }
    if (own) {
        auto topology = owner.planes[0];
        topology.family = 0x21220001;
        topology.common.flags[1] = 0;
        topology.specific = g::vert_lists({20, 21}, {9}, {});
        owner.planes.push_back(topology);
    }
    owner.specific = encode_vector_line_archive(a);
    return d;
}
void temp_mixed_topology() {
    for (int depth : {32, 64})
        for (auto kind : {g::Owner::Temp2121, g::Owner::Temp2122})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (int layout : {0, 1, 2})
                    for (bool spatial : {false, true}) {
                        const auto make = [&](bool after) {
                            return temp_pure_topology(
                                g::temp_pure_sibling(spatial ? g::spatial(depth, kind, 1, after, false)
                                                             : g::direct(depth, kind, after),
                                                     alias, false),
                                layout != 0, layout != 1, after && spatial);
                        };
                        const auto input = make(false), want = make(true);
                        Document doc(input);
                        if (spatial)
                            doc.set_region_selection(g::rectangle());
                        const auto r = execute_vector_fill_menu(doc, gray(spatial ? 0x201 : 0x200));
                        check(r.accepted && r.performed && r.history_recorded,
                              "Temp Pure LC ownership is independent of another Vert topology or a shared endpoint");
                        complete(doc.data, want);
                        history(doc, input, want);
                        const auto retained = [](const Layer& layer) {
                            std::array<Bytes, 3> out;
                            Reader outer(layer.specific);
                            (void)outer.section();
                            auto body = outer.section();
                            for (int kind = 0; kind < 6; ++kind) {
                                auto pool = body.section();
                                while (pool.remaining()) {
                                    const auto id = pool.i32();
                                    auto leaf = pool.section();
                                    if (kind == 2 && id == 20)
                                        out[0] = leaf.rest();
                                    if (kind == 3 && id == 9)
                                        out[1] = leaf.rest();
                                    if (kind == 5 && id == 9)
                                        out[2] = leaf.rest();
                                }
                            }
                            return out;
                        };
                        check(retained(doc.data.layers[0]) == retained(input.layers[0]) &&
                                  doc.data.layers[0].planes[1].specific == input.layers[0].planes[1].specific,
                              "Temp shared endpoint keeps complete Pure MC/SC/LC payload and plane ownership");
                    }
}
void temp_mixed_gates() {
    for (int depth : {32, 64})
        for (auto kind : {g::Owner::Temp2121, g::Owner::Temp2122})
            for (unsigned alias : {0x21110001u, 0x21120001u}) {
                const auto input = g::temp_pure_sibling(g::direct(depth, kind, false), alias, true);
                for (int bad = 0; bad < 10; ++bad) {
                    auto invalid = input;
                    if (bad < 2)
                        invalid.layers[0].family = bad ? 0x24400000 : 0x22100000;
                    if (bad == 2)
                        invalid.layers[0].planes[1].specific = g::pure_list({0});
                    if (bad == 3)
                        invalid.layers[0].planes[1].specific = g::pure_list({999});
                    if (bad == 4)
                        invalid.layers[0].planes[1].common.resolution *= 2;
                    if (bad == 5)
                        invalid.layers[0].planes[1].opaque = true;
                    if (bad == 6) {
                        auto a = decode_vector_line_archive(invalid.layers[0]);
                        a.vertices.back().value.subcurves.clear();
                        invalid.layers[0].specific = encode_vector_line_archive(a);
                    }
                    if (bad == 7) {
                        auto duplicate = invalid.layers[0].planes[0];
                        duplicate.specific = g::vert_lists({0}, {0}, {});
                        invalid.layers[0].planes.push_back(duplicate);
                    }
                    if (bad == 8)
                        invalid.layers[0].planes[1].family = 0x22100001;
                    if (bad == 9)
                        invalid.layers[0].common.opacity_mode = 4;
                    Document doc(invalid);
                    doc.transact(
                        "old Redo", [](auto& q) { q.trailing.push_back(9); }, HistorySelection::PreserveCurrent);
                    const auto redo = doc.data;
                    doc.undo();
                    const auto before = modal_detail::frozen(doc.data, {});
                    const auto generation = doc.state_generation();
                    const auto r = execute_vector_fill_menu(doc, gray(0x200));
                    check(!r.accepted && !r.error.empty() && !r.storage_changed && !r.history_recorded &&
                              modal_detail::data_same(doc.data, before) && doc.state_generation() == generation &&
                              !doc.can_undo() && doc.can_redo(),
                          "Temp mixed unsupported owner/metadata/ownership/adjacency rejects complete edit atomically");
                    doc.redo();
                    check(modal_detail::data_same(doc.data, redo),
                          "Temp mixed failed edit keeps actual prior Redo executable");
                }
                const auto none = g::temp_pure_sibling(g::direct(depth, kind, false, g::old_color, 0), alias, true);
                Document noop(none);
                noop.transact("old Redo", [](auto& q) { q.trailing.push_back(9); }, HistorySelection::PreserveCurrent);
                const auto redo = noop.data;
                noop.undo();
                const auto generation = noop.state_generation();
                const auto n = execute_vector_fill_menu(noop, gray(0x200));
                check(n.accepted && !n.performed && !n.storage_changed && !n.history_recorded &&
                          noop.state_generation() == generation && !noop.can_undo() && noop.can_redo() &&
                          modal_detail::data_same(noop.data, none),
                      "Temp mixed no-mark release retains complete source and old Redo");
                noop.redo();
                check(modal_detail::data_same(noop.data, redo), "Temp mixed no-mark prior Redo still replays");
                Document stale(input);
                auto selection = g::actual_mask();
                stale.set_region_selection(selection);
                VectorFillMenuSession session(stale, gray(0x201));
                std::const_pointer_cast<BinaryMask>(selection.mask)->set(8, 7, false);
                const auto s = session.finish();
                check(s.stale && !s.accepted && !stale.can_undo() && modal_detail::data_same(stale.data, input),
                      "Temp mixed actual mask currency rejects changed backing");
                Document cancelled(input);
                std::stop_source stop;
                stop.request_stop();
                const auto c = execute_vector_fill_menu(cancelled, gray(0x200), stop.get_token());
                check(c.cancelled && !c.accepted && !cancelled.can_undo() &&
                          modal_detail::data_same(cancelled.data, input),
                      "Temp mixed pre-cancel does not publish source or history");
                const auto full = full_selection(64, 32);
                const auto packet = prepare_vector_tool_selection(full, input.layers[0].common, input.base.dpi);
                auto direct = input;
                const auto rejected = apply_vector_fill_menu(direct, gray(0x201), full, packet);
                check(!rejected.accepted && !rejected.error.empty() && modal_detail::data_same(direct, input),
                      "Temp mixed actual Line route rejects Paint indication packets");
            }
}
void hidden_pure_prefix() {
    for (unsigned alias : {0x21110001u, 0x21120001u})
        for (bool direct : {false, true}) {
            auto input = g::temp_pure_sibling(g::direct(64, g::Owner::Temp2121, false), alias, true);
            Writer refs;
            refs.i32(8193);
            refs.i32(9);
            input.layers[0].planes[1].specific = refs.data;
            Document doc(input);
            doc.transact("old Redo", [](auto& q) { q.trailing.push_back(9); }, HistorySelection::PreserveCurrent);
            const auto redo = doc.data;
            doc.undo();
            const auto before = modal_detail::frozen(doc.data, {});
            const auto generation = doc.state_generation();
            using namespace menu_allocation_watch;
            owner_bytes = input.layers[0].specific.size();
            list_bytes = 8193 * sizeof(int);
            owner_allocated = list_allocated = false;
            const auto r =
                direct ? apply_vector_fill_menu(doc.data, gray(0x200)) : execute_vector_fill_menu(doc, gray(0x200));
            owner_bytes = list_bytes = 0;
            check(!r.accepted && !r.error.empty() && !owner_allocated && !list_allocated && !doc.can_undo() &&
                      doc.can_redo() && doc.state_generation() == generation &&
                      modal_detail::data_same(doc.data, before),
                  "truncated hidden Temp Pure reference list rejects before owner or typed list allocation");
            doc.redo();
            check(modal_detail::data_same(doc.data, redo), "hidden Pure framing failure retains executable prior Redo");
        }
}
void temp_pure_full() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned sibling_alias : {0x21110001u, 0x21120001u})
                for (int variant : {0, 1, 2, 3, 4, 5, 6, 7})
                    for (bool warm : {false, true}) {
                        const auto source = g::temp_pure_full(depth, alias, sibling_alias, variant, false, warm),
                                   want = g::temp_pure_full(depth, alias, sibling_alias, variant, true, warm);
                        const auto full = full_selection(64, 32);
                        for (unsigned flags : {0u, 4u, 0x10u, 0x100u, 0x200u, 0x300u, 0x315u}) {
                            const VectorClearMenuOptions options{flags, true};
                            check(can_clear_vector_menu(source, options, full),
                                  "Temp Pure-only Full query admits both aliases independently of busy and high flags");
                            auto direct = source;
                            const auto result = apply_vector_clear_menu(direct, options, full);
                            const bool changed = variant != 3 && variant != 5;
                            check(
                                result.handled && result.performed == (variant != 3) &&
                                    result.storage_changed == changed && !result.history_required &&
                                    !result.history_recorded &&
                                    result.erased_lines == unsigned(variant == 1 ? 2
                                                                    : changed    ? 1
                                                                                 : 0) &&
                                    result.context_dirty == VectorBounds{},
                                "Temp Pure Full soft release, empty LC/plane BOOL and no-history channels match native generic slot");
                            complete(direct, want);
                            Document doc(source);
                            doc.set_region_selection(full);
                            doc.transact(
                                "old Pure Full Redo", [](auto& d) { d.preview.push_back(0xe7); },
                                HistorySelection::PreserveCurrent);
                            const auto redo = doc.data;
                            doc.undo();
                            const auto generation = doc.state_generation();
                            VectorClearMenuSession session(doc, options);
                            const auto out = session.finish();
                            check(out.handled && out.performed == result.performed && out.storage_changed == changed,
                                  "Temp Pure Full public operation matches direct storage result");
                            check(!out.history_required && !out.history_recorded && !doc.can_undo() && doc.can_redo(),
                                  "Temp Pure Full keeps the existing history and real Redo");
                            check(
                                doc.state_generation() == generation + 1,
                                "published Clear selection command advances its generation once, including storage no-ops");
                            check(doc.region_selection == full, "Temp Pure Full retains current selection");
                            complete(doc.data, want);
                            doc.redo();
                            check(modal_detail::data_same(doc.data, redo),
                                  "Temp Pure Full old Redo remains executable");
                            if (variant == 0) {
                                const auto image = direct.composite(depth);
                                check(
                                    image.pixel(16, 8).a == 0 && image.pixel(6, 20) == Pixel::rgba8(0, 255, 0),
                                    "Temp Pure Full removes active opaque red and retains literal green unselected Pure sibling");
                            }
                            if (variant == 7)
                                check(
                                    result.immediate_dirty == VectorBounds{-31, -15, 30, 14} &&
                                        result.document_damage == Rect{-1, 0, 3, 0},
                                    "Temp Pure Full negative saved bounds use generic truncation with zero-height damage");
                        }
                    }
}
// 3002 base records and2500 LC occurrences stay below the existing graph caps.
// Two MC lookups per member must retain the original linear-search work charge.
void generic_full_work_boundary() {
    for (bool temp : {false, true})
        for (int depth : {32, 64}) {
            auto primitive = g::direct(depth, g::Owner::Vert2121, false);
            auto& l = primitive.layers[0];
            auto a = decode_vector_line_archive(l);
            const auto vertex = a.vertices[0];
            const auto subcurve = a.subcurves[0];
            const auto model = a.models[0];
            a.vertices.clear();
            a.subcurves.clear();
            a.models.clear();
            std::vector<int> vv, mm;
            for (int id = 0; id <= 1000; ++id) {
                auto v = vertex;
                v.index = id;
                v.value.x = 16 + id;
                v.value.subcurves = id == 0      ? std::vector<int>{0}
                                    : id == 1000 ? std::vector<int>{999}
                                                 : std::vector<int>{id - 1, id};
                a.vertices.push_back(v);
                vv.push_back(id);
            }
            for (int id = 0; id < 1000; ++id) {
                auto sc = subcurve;
                sc.index = id;
                sc.value.vertex_a = id;
                sc.value.vertex_b = id + 1;
                sc.value.control_x = 16 + id;
                sc.value.model = id;
                a.subcurves.push_back(sc);
                auto m = model;
                m.index = id;
                m.value.subcurves = {id};
                m.value.line = 0;
                a.models.push_back(m);
                mm.push_back(id);
            }
            a.lines[0].value.members.clear();
            for (int i = 0; i < 2500; ++i)
                a.lines[0].value.members.push_back({i % 1000, 1});
            a.high_water[0] = 1000;
            a.high_water[2] = a.high_water[3] = 999;
            l.specific = encode_vector_line_archive(a);
            l.planes[0].specific = g::vert_lists(vv, mm, {0});
            auto source =
                temp ? primitive : g::owner_fixture(encode_cel(primitive), g::Owner::SelectPure, false, false);
            auto& owner = source.layers[0];
            if (temp) {
                owner.family = 0x20000200;
                owner.planes[0].family = 0x21110001;
                owner.planes[0].specific = g::pure_list({0});
            }
            auto want = source;
            if (temp) {
                auto graph = decode_vector_line_archive(want.layers[0]);
                for (auto& m : graph.models)
                    m.value.line = -1;
                graph.lines.clear();
                graph.high_water[5] = -1;
                want.layers[0].specific = encode_vector_line_archive(graph);
            } else {
                auto graph = decode_vector_paint_archive(want.layers[0]);
                for (auto& m : graph.base.models)
                    if (m.value.line == 0)
                        m.value.line = -1;
                graph.base.lines.clear();
                graph.base.high_water[5] = -1;
                want.layers[0].specific = encode_vector_paint_archive(graph);
            }
            want.active_plane()->specific = g::pure_list({});
            want.layers[0].runtime_vector_high_water[5] = -1;
            Document doc(source);
            doc.set_region_selection(full_selection(64, 32));
            doc.transact(
                "large graph old Redo", [](auto& d) { d.preview.push_back(9); }, HistorySelection::PreserveCurrent);
            const auto redo = doc.data;
            doc.undo();
            const auto r = execute_vector_clear_menu(doc, {1, true});
            if (!r.error.empty())
                std::cerr << r.error << '\n';
            check(r.handled && r.performed && r.storage_changed && r.erased_lines == 1 && !r.history_recorded &&
                      !doc.can_undo() && doc.can_redo(),
                  "generic Full accepts bounded large repeated-member graph within existing work budget");
            complete(doc.data, want);
            doc.redo();
            check(modal_detail::data_same(doc.data, redo), "large generic Full retains executable old Redo");
        }
}
void temp_pure_full_gates() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u}) {
            const auto source = g::temp_pure_full(depth, alias, 0x21120001, 0, false);
            const auto full = full_selection(64, 32);
            const auto rejected = [&](DocumentData input, VectorClearMenuOptions options, RegionSelection selected) {
                Document doc(input);
                doc.set_region_selection(selected);
                doc.transact(
                    "old Full Redo", [](auto& d) { d.preview.push_back(0xe7); }, HistorySelection::PreserveCurrent);
                const auto redo = doc.data;
                doc.undo();
                const auto before = modal_detail::frozen(doc.data, {});
                const auto generation = doc.state_generation(),
                           selection_generation = doc.region_selection_generation();
                const auto r = execute_vector_clear_menu(doc, options);
                check(!r.handled && !r.error.empty() && !r.storage_changed && !r.history_recorded && !doc.can_undo() &&
                          doc.can_redo() && doc.state_generation() == generation &&
                          doc.region_selection_generation() == selection_generation &&
                          modal_detail::data_same(doc.data, before),
                      "Temp Pure Full unsupported query/profile/ownership rejects all content/H/epochs atomically");
                doc.redo();
                check(modal_detail::data_same(doc.data, redo), "Temp Pure Full rejection retains executable old Redo");
            };
            for (int state : {0, 2, 3, 4})
                rejected(source, {0x300, true},
                         state == 0   ? RegionSelection{}
                         : state == 2 ? g::rectangle()
                                      : g::actual_mask(SelectionLayerState(state)));
            for (int bad = 0; bad < 11; ++bad) {
                if (bad == 7)
                    continue;
                auto input = source;
                VectorClearMenuOptions options{0x300, true};
                if (bad == 0)
                    options.runtime_enabled = false;
                if (bad == 1)
                    input.layers[0].common.flags[1] = 0;
                if (bad == 2)
                    input.layers[0].common.flags[2] = 0;
                if (bad == 3)
                    input.active_plane()->common.opacity_mode = 4;
                if (bad == 4)
                    input.layers[0].family = 0x22100000;
                if (bad == 5)
                    input.active_plane()->common.resolution *= 2;
                if (bad == 6)
                    input.layers[0].common.depth = 8;
                if (bad == 7) {
                    input.layers[0].planes[1].family = 0x21210001;
                    input.layers[0].planes[1].specific = g::vert_lists({}, {}, {});
                    input.layers[0].planes[1].common.flags[1] = input.layers[0].planes[1].common.flags[2] =
                        input.layers[0].planes[1].common.flags[3] = 1;
                }
                if (bad == 8)
                    input.layers[0].planes[1].specific = g::pure_list({0});
                if (bad == 9)
                    input.layers[0].planes[1].specific = g::pure_list({999});
                if (bad == 10)
                    input.layers[0].planes[1].opaque = true;
                rejected(std::move(input), options, full);
            }
            auto scoped = source;
            scoped.active_plane()->common.flags[3] = 0;
            Document inactive(scoped);
            inactive.set_region_selection(full);
            const auto skip = execute_vector_clear_menu(inactive, {0x300, true});
            check(skip.handled && !skip.performed && !skip.storage_changed && !skip.history_recorded &&
                      modal_detail::data_same(inactive.data, scoped),
                  "Temp Pure Full bit0 clear respects child scope without manufacturing H");
            auto want = g::temp_pure_full(depth, alias, 0x21120001, 0, true);
            want.active_plane()->common.flags[3] = 0;
            Document forced(scoped);
            forced.set_region_selection(full);
            const auto performed = execute_vector_clear_menu(forced, {0x301, true});
            check(performed.handled && performed.performed && !performed.history_recorded,
                  "Temp Pure Full bit0 set ignores child scope");
            complete(forced.data, want);
            const auto packet = prepare_vector_tool_selection(full, source.layers[0].common, source.base.dpi);
            auto direct = source;
            const auto p = apply_vector_clear_menu(direct, {0x301, true}, full, packet);
            check(!can_clear_vector_menu(source, {0x301, true}, full, packet) && !p.handled && !p.error.empty() &&
                      modal_detail::data_same(direct, source),
                  "Temp Pure Full rejects explicit Paint packets before publication");
            Document stale(source);
            stale.set_region_selection(full);
            VectorClearMenuSession session(stale, {0x300, true});
            stale.data.preview.push_back(9);
            const auto current = stale.data;
            const auto s = session.finish();
            check(s.stale && !s.handled && !s.history_recorded && modal_detail::data_same(stale.data, current),
                  "Temp Pure Full complete source capture preserves newer unrelated data");
            Document cancelled(source);
            cancelled.set_region_selection(full);
            std::stop_source stop;
            stop.request_stop();
            const auto c = execute_vector_clear_menu(cancelled, {0x300, true}, stop.get_token());
            check(c.cancelled && c.handled && !c.history_recorded && modal_detail::data_same(cancelled.data, source),
                  "Temp Pure Full cancellation publishes neither content nor history");
            Document failed(source);
            failed.set_region_selection(full);
            failed.transact(
                "retained Full Redo", [](auto& d) { d.preview.push_back(9); }, HistorySelection::PreserveCurrent);
            const auto redo = failed.data;
            failed.undo();
            using namespace menu_allocation_watch;
            owner_bytes = source.layers[0].specific.size();
            owner_allocated = false;
            const auto f = execute_vector_clear_menu(failed, {0x300, true});
            owner_bytes = 0;
            check(owner_allocated && !f.handled && !f.history_recorded && failed.can_redo() &&
                      modal_detail::data_same(failed.data, source),
                  "Temp Pure Full owning-copy allocation failure preserves source and Redo");
            failed.redo();
            check(modal_detail::data_same(failed.data, redo),
                  "Temp Pure Full failed copy retains actual executable Redo");
            auto oversized = source;
            Writer list;
            list.i32(8193);
            list.i32(9);
            oversized.layers[0].planes[1].specific = list.data;
            oversized.layers[0].planes[1].common.flags[1] = 0;
            Document budget(oversized);
            budget.set_region_selection(full);
            owner_bytes = oversized.layers[0].specific.size();
            list_bytes = 8193 * sizeof(int);
            owner_allocated = list_allocated = false;
            const auto limit = execute_vector_clear_menu(budget, {0x300, true});
            owner_bytes = list_bytes = 0;
            check(!limit.handled && !owner_allocated && !list_allocated && !budget.can_undo() &&
                      modal_detail::data_same(budget.data, oversized),
                  "Temp Pure Full hidden reference framing rejects before owner or typed-list allocation");
        }
}
void temp_pure_mixed_full() {
    for (int depth : {32, 64})
        for (unsigned pure_alias : {0x21110001u, 0x21120001u})
            for (unsigned vert_alias : {0x21210001u, 0x21220001u})
                for (int gate : {0, 1, 2})
                    for (int topology : {0, 1, 2})
                        for (bool reverse : {false, true})
                            for (bool current_vert : {false, true})
                                for (bool warm : {false, true}) {
                                    const auto source = g::temp_pure_mixed_full(depth, pure_alias, vert_alias, gate,
                                                                                topology, 0, reverse, current_vert,
                                                                                false, warm),
                                               want = g::temp_pure_mixed_full(depth, pure_alias, vert_alias, gate,
                                                                              topology, 0, reverse, current_vert, true,
                                                                              warm);
                                    const auto full = full_selection(64, 32);
                                    for (unsigned flags : {0u, 4u, 0x10u, 0x300u, 0x315u}) {
                                        if (gate == 2 && (flags & 1))
                                            continue;
                                        const VectorClearMenuOptions options{flags, true};
                                        auto direct = source;
                                        const auto r = apply_vector_clear_menu(direct, options, full);
                                        const bool rejected = gate == 2 && (flags & 1);
                                        if (rejected) {
                                            check(!r.handled && !r.error.empty() &&
                                                      modal_detail::data_same(direct, source),
                                                  "bit0 forcing a scope0 Vert makes mixed Full reject atomically");
                                            continue;
                                        }
                                        check(
                                            r.handled && r.performed && r.storage_changed && r.erased_lines == 1 &&
                                                !r.history_required && !r.history_recorded &&
                                                r.context_dirty == VectorBounds{},
                                            "mixed Temp Full only clears Pure and leaves Vert history collector empty");
                                        complete(direct, want);
                                        Document doc(source);
                                        doc.set_region_selection(full);
                                        doc.transact(
                                            "mixed Full old Redo", [](auto& q) { q.preview.push_back(9); },
                                            HistorySelection::PreserveCurrent);
                                        const auto redo = doc.data;
                                        doc.undo();
                                        const auto generation = doc.state_generation();
                                        VectorClearMenuSession session(doc, options);
                                        const auto out = session.finish();
                                        check(
                                            out.handled && out.performed && out.storage_changed &&
                                                !out.history_recorded && !doc.can_undo() && doc.can_redo() &&
                                                doc.state_generation() == generation + 1 &&
                                                doc.region_selection == full &&
                                                doc.data.layers[0].current_plane == source.layers[0].current_plane,
                                            "mixed Pure Full publishes once with retained active ordinal and old Redo");
                                        complete(doc.data, want);
                                        doc.redo();
                                        check(modal_detail::data_same(doc.data, redo),
                                              "mixed Pure Full actual old Redo remains executable");
                                        if (gate != 0 && topology != 1) {
                                            const auto image = direct.composite(depth);
                                            check(
                                                image.pixel(16, 8).a == 0 &&
                                                    image.pixel(6, 20) == Pixel::rgba8(0, 255, 0),
                                                "mixed Pure Full erases red and retains literal opaque green Vert sibling");
                                        }
                                    }
                                }
}
void temp_pure_mixed_empty_and_gates() {
    for (int variant : {4, 5, 6, 7})
        for (int depth : {32, 64}) {
            const auto source =
                           g::temp_pure_mixed_full(depth, 0x21110001, 0x21220001, 1, 2, variant, true, false, false),
                       want = g::temp_pure_mixed_full(depth, 0x21110001, 0x21220001, 1, 2, variant, true, false, true);
            auto direct = source;
            const auto r = apply_vector_clear_menu(direct, {0x300, true}, full_selection(64, 32));
            check(r.handled && r.performed && r.storage_changed == (variant != 5) && !r.history_recorded &&
                      r.erased_lines == unsigned(variant != 5),
                  "mixed Pure Full preserves empty child/LC and repeated-member behavior");
            complete(direct, want);
            for (int bad = 1; bad < 7; ++bad) {
                auto input = source;
                auto& owner = input.layers[0];
                auto& vert = owner.planes[0];
                if (bad == 1)
                    vert.common.resolution *= 2;
                if (bad == 2)
                    vert.opaque = true;
                if (bad == 3) {
                    vert.specific = g::vert_lists({0, 1, 2, 3, 4, 20, 21}, {0, 1, 2, 3, 9}, {0, 9});
                    input.active_plane()->specific = g::pure_list({0});
                }
                if (bad == 4)
                    vert.specific = g::vert_lists({0, 1, 2, 3, 4, 20, 21}, {0, 1, 2, 3, 9}, {999});
                if (bad == 5)
                    owner.family = 0x22100000;
                if (bad == 6)
                    vert.family = 0x22100001;
                Document doc(input);
                doc.set_region_selection(full_selection(64, 32));
                doc.transact(
                    "mixed failure old Redo", [](auto& q) { q.preview.push_back(9); },
                    HistorySelection::PreserveCurrent);
                const auto redo = doc.data;
                doc.undo();
                const auto before = modal_detail::frozen(doc.data, {});
                const auto generation = doc.state_generation();
                const auto out = execute_vector_clear_menu(doc, {0x300, true});
                check(!out.handled && !out.history_recorded && !doc.can_undo() && doc.can_redo() &&
                          doc.state_generation() == generation && modal_detail::data_same(doc.data, before),
                      "mixed Pure Full rejects invalid hidden metadata and competing/dead ownership atomically");
                doc.redo();
                check(modal_detail::data_same(doc.data, redo), "mixed Full rejected profile retains actual old Redo");
            }
        }
}
void temp_mixed_selected_history() {
    for (int depth : {32, 64})
        for (bool hidden : {false, true}) {
            auto source = g::temp_pure_sibling(g::direct(depth, g::Owner::Temp2121, false), 0x21110001, hidden);
            source.layers[0].planes[1].common.flags[2] = 0;
            Document doc(source);
            doc.set_region_selection(g::rectangle());
            const auto result = execute_vector_clear_menu(doc, {0, true});
            if (!result.handled)
                std::cerr << "mixed nonFull " << result.error << '\n';
            check(result.handled && result.history_recorded &&
                      doc.data.layers[0].planes[1].specific == source.layers[0].planes[1].specific,
                  "nonFull Temp Clear admits ineligible Pure sibling and captures only Vert history");
            const auto a = decode_vector_line_archive(doc.data.layers[0]);
            const auto line = std::ranges::find(a.lines, 9, &VectorPoolRecord<VectorLine>::index);
            check(line != a.lines.end() && line->value.color == 0xffff0000ffff0000ull,
                  "nonFull Temp retains independent Pure LC material");
            doc.undo();
            check(doc.data.layers[0].planes[1].specific == source.layers[0].planes[1].specific,
                  "nonFull selected history keeps Pure ownership through Undo");
            doc.redo();
        }
    for (int depth : {32, 64})
        for (unsigned pa : {0x21110001u, 0x21120001u})
            for (unsigned va : {0x21210001u, 0x21220001u})
                for (bool reverse : {false, true})
                    for (bool warm : {false, true}) {
                        auto source = g::temp_pure_mixed_full(depth, pa, va, 2, 0, 0, reverse, false, false, warm);
                        auto& owner = source.layers[0];
                        const auto vi = std::size_t(reverse ? 0 : 1), pi = std::size_t(reverse ? 1 : 0);
                        owner.planes[vi].common.flags[3] = 1;
                        owner.planes[vi].common.color = 0xffff0000ffff0000ull;
                        auto want = source;
                        auto a = decode_vector_line_archive(want.layers[0]);
                        for (auto& m : a.models)
                            if (m.index != 9)
                                m.value.line = -1;
                        std::erase_if(a.vertices, [](const auto& v) { return v.index == 20 || v.index == 21; });
                        std::erase_if(a.subcurves, [](const auto& r) { return r.index == 20; });
                        std::erase_if(a.models, [](const auto& r) { return r.index == 9; });
                        a.lines.clear();
                        a.high_water[5] = warm ? 12 : 9;
                        for (auto [pool, high] :
                             std::array<std::pair<unsigned, int>, 4>{{{0, 21}, {2, 20}, {3, 9}, {5, warm ? 12 : 9}}})
                            want.layers[0].runtime_vector_high_water[pool] = high;
                        want.layers[0].specific = encode_vector_line_archive(a);
                        want.layers[0].planes[pi].specific = g::pure_list({});
                        want.layers[0].planes[vi].specific = g::vert_lists({}, {}, {});
                        Document doc(source);
                        doc.set_region_selection(full_selection(64, 32));
                        const auto result = execute_vector_clear_menu(doc, {0x300, true});
                        if (!result.handled)
                            std::cerr << "mixed selected " << result.error << '\n';
                        check(result.handled && result.history_recorded && result.erased_lines == 2,
                              "mixed Full resets eligible Pure and Vert with selective history");
                        complete(doc.data, want);
                        doc.undo();
                        const auto undo = decode_vector_line_archive(doc.data.layers[0]);
                        check(undo.lines.size() == 1 && undo.lines[0].index == 9 &&
                                  vector_line_plane_references(doc.data.layers[0].planes[pi]).empty(),
                              "mixed Full Undo restores only Vert LC and keeps Pure reset");
                        for (const auto& m : undo.models)
                            if (m.index != 9)
                                check(m.value.line == -1, "mixed Full Undo never revives Pure backlinks");
                        check(vector_line_plane_references(doc.data.layers[0].planes[vi]) == std::vector<int>{9} &&
                                  doc.data.composite(depth).pixel(6, 20) == Pixel::rgba8(0, 255, 0),
                              "mixed Full Undo restores independent green Vert pixels");
                        doc.redo();
                        check(encode_cel(doc.data) == encode_cel(want),
                              "mixed Full Redo repeats only selected Vert reset");
                        auto direct = source;
                        const auto applied = apply_vector_clear_menu(direct, {0x300, true}, full_selection(64, 32));
                        check(applied.handled && applied.history_required && !applied.history_recorded,
                              "mixed Full direct result requests selective Vert history");
                        complete(direct, want);
                    }
}
void temp_mixed_orphan_history() {
    auto source = g::temp_pure_mixed_full(32, 0x21110001, 0x21210001, 2, 0, 0, false, false, false, false);
    auto& owner = source.layers[0];
    owner.planes[1].common.flags[3] = 1;
    auto graph = decode_vector_line_archive(owner);
    VectorVertex vertex;
    vertex.x = 400;
    vertex.y = 400;
    graph.vertices.push_back({30, vertex, {}});
    VectorModelCurve model;
    model.line = -1;
    model.targets = {-1, -1};
    model.crosspoints = {-1, -1};
    graph.models.push_back({30, model, {}});
    graph.high_water[0] = graph.high_water[3] = 30;
    owner.specific = encode_vector_line_archive(graph);
    owner.planes[1].specific = g::vert_lists({20, 21, 30}, {9, 30}, {9});
    Document doc(source);
    doc.set_region_selection(full_selection(64, 32));
    const auto result = execute_vector_clear_menu(doc, {0x300, true});
    check(result.handled && result.history_recorded, "mixed Full accepts independent Vert topology");
    doc.undo();
    const auto restored = decode_vector_line_archive(doc.data.layers[0]);
    check(std::ranges::none_of(restored.vertices, [](const auto& r) { return r.index == 30; }),
          "native grouped history does not capture vertices outside LC membership");
    check(std::ranges::none_of(restored.models, [](const auto& r) { return r.index == 30; }),
          "native grouped history does not capture models outside LC membership");
    const auto topology = vector_line_plane_topology(doc.data.layers[0].planes[1]);
    check(topology.vertices == std::vector<int>({20, 21}) && topology.models == std::vector<int>({9}) &&
              topology.lines == std::vector<int>({9}),
          "mixed Full Undo restores captured LC topology in discovery order");
    doc.redo();
    const auto cleared = vector_line_plane_topology(doc.data.layers[0].planes[1]);
    check(cleared.vertices.empty() && cleared.models.empty() && cleared.lines.empty(),
          "mixed Full Redo releases all selected Vert topology");
}
void temp_pure_mixed_atomicity() {
    const auto source = g::temp_pure_mixed_full(64, 0x21110001, 0x21220001, 1, 2, 0, true, false, false);
    const auto full = full_selection(64, 32);
    auto no_target = source;
    no_target.active_plane()->common.flags[2] = 0;
    Document untouched(no_target);
    untouched.set_region_selection(full);
    const auto empty = execute_vector_clear_menu(untouched, {0x300, true});
    check(empty.handled && !empty.performed && !empty.storage_changed && !empty.history_recorded &&
              modal_detail::data_same(untouched.data, no_target),
          "mixed Full without eligible Pure preserves whole graph and runtime H");
    auto extra = source;
    auto vert = extra.layers[0].planes[0];
    vert.common.flags[1] = vert.common.flags[2] = vert.common.flags[3] = 1;
    vert.specific = g::vert_lists({}, {}, {});
    extra.layers[0].planes.push_back(vert);
    auto rejected = extra;
    const auto e = apply_vector_clear_menu(rejected, {0x300, true}, full);
    check(e.handled && e.history_required && e.erased_lines == 1,
          "empty eligible Vert records history alongside Pure storage-only Full reset");
    const auto packet = prepare_vector_tool_selection(full, source.layers[0].common, source.base.dpi);
    auto direct = source;
    const auto p = apply_vector_clear_menu(direct, {0x300, true}, full, packet);
    check(!p.handled && modal_detail::data_same(direct, source),
          "mixed Full rejects explicit Paint packets atomically");
    Document changed(source);
    changed.set_region_selection(full);
    VectorClearMenuSession pending(changed, {0x300, true});
    changed.data.layers[0].planes[0].common.flags[2] = 1;
    const auto live = changed.data;
    const auto stale = pending.finish();
    check(stale.stale && !stale.handled && modal_detail::data_same(changed.data, live),
          "mixed Full source capture preserves newer eligibility change");
    Document stopped(source);
    stopped.set_region_selection(full);
    VectorClearMenuSession session(stopped, {0x300, true});
    std::stop_source stop;
    stop.request_stop();
    const auto c = session.finish(stop.get_token());
    check(c.cancelled && !c.history_recorded && modal_detail::data_same(stopped.data, source),
          "mixed Full finish cancellation preserves all source geometry");
    Document failed(source);
    failed.set_region_selection(full);
    failed.transact(
        "mixed allocated old Redo", [](auto& q) { q.preview.push_back(9); }, HistorySelection::PreserveCurrent);
    const auto redo = failed.data;
    failed.undo();
    using namespace menu_allocation_watch;
    owner_bytes = source.layers[0].specific.size();
    owner_allocated = false;
    const auto f = execute_vector_clear_menu(failed, {0x300, true});
    owner_bytes = 0;
    check(owner_allocated && !f.handled && failed.can_redo() && modal_detail::data_same(failed.data, source),
          "mixed Full owning-copy failure retains original graph and old Redo");
    failed.redo();
    check(modal_detail::data_same(failed.data, redo), "mixed Full failed copy leaves old Redo executable");
    auto oversized = source;
    oversized.layers[0].planes[0].common.flags[1] = 0;
    Writer short_list, bundle;
    short_list.i32(8193);
    short_list.i32(20);
    bundle.section(short_list.data);
    bundle.section({});
    oversized.layers[0].planes[0].specific = bundle.data;
    Document budget(oversized);
    budget.set_region_selection(full);
    owner_bytes = oversized.layers[0].specific.size();
    list_bytes = 8193 * sizeof(int);
    owner_allocated = list_allocated = false;
    const auto b = execute_vector_clear_menu(budget, {0x300, true});
    owner_bytes = list_bytes = 0;
    check(!b.handled && !owner_allocated && !list_allocated && modal_detail::data_same(budget.data, oversized),
          "mixed Full hidden Vert references reject before owning graph or typed-list allocation");
}
void hidden_vert_prefix() {
    for (auto kind : {g::Owner::PaintPure, g::Owner::Temp2121, g::Owner::Temp2122, g::Owner::PaintVert2121,
                      g::Owner::PaintVert2122, g::Owner::SelectVert2121, g::Owner::SelectVert2122})
        for (bool aggregate : {false, true})
            for (bool direct : {false, true}) {
                auto source = g::direct(64, kind, false);
                auto sibling = *source.active_plane();
                sibling.family = 0x21210001;
                sibling.common.flags[1] = sibling.common.flags[2] = 0;
                sibling.common.field_14 = 3;
                // The declared vertex or model list is one record longer than its
                // framing. Inspect every hidden sibling before copying graph data.
                const int vertices = aggregate ? 5000 : 8193, models = aggregate ? 5000 : 0;
                Writer topology, lines, specific;
                topology.i32(vertices);
                for (int i = 0; i < vertices; ++i)
                    topology.i32(0);
                topology.i32(models + 1);
                for (int i = 0; i < models; ++i)
                    topology.i32(0);
                lines.i32(0);
                specific.section(topology.data);
                specific.section(lines.data);
                sibling.specific = specific.data;
                source.layers[0].planes.push_back(sibling);
                Document doc(source);
                doc.transact(
                    "retained Redo", [](DocumentData& d) { d.trailing.push_back(0xe7); },
                    HistorySelection::PreserveCurrent);
                const auto redo = doc.data;
                doc.undo();
                const auto before = modal_detail::frozen(doc.data, {});
                const auto generation = doc.state_generation(),
                           selection_generation = doc.region_selection_generation();
                using namespace menu_allocation_watch;
                owner_bytes = source.layers[0].specific.size();
                list_bytes = std::size_t(vertices) * sizeof(int);
                owner_allocated = list_allocated = false;
                const auto r =
                    direct ? apply_vector_fill_menu(doc.data, gray(0x200)) : execute_vector_fill_menu(doc, gray(0x200));
                owner_bytes = list_bytes = 0;
                check(!r.accepted && !r.error.empty() && !r.storage_changed && !r.history_recorded,
                      "a truncated second list in hidden Vert framing rejects");
                check(!owner_allocated && !list_allocated,
                      "reference count rejects before owning target clone or typed list allocation");
                check(modal_detail::data_same(doc.data, before) && doc.state_generation() == generation &&
                          doc.region_selection_generation() == selection_generation && !doc.can_undo() &&
                          doc.can_redo(),
                      "truncated hidden Vert rejection retains complete live bytes/H/epochs and real Redo");
                doc.redo();
                check(modal_detail::data_same(doc.data, redo), "truncated hidden Vert leaves retained Redo executable");
            }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--mixed-full") {
            temp_mixed_orphan_history();
            temp_mixed_selected_history();
            std::cout << "mixed Full checks:" << checks << '\n';
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--temp-pure") {
            temp_pure_full();
            temp_pure_full_gates();
            std::cout << "Temp Pure checks:" << checks << '\n';
            return 0;
        }
        gray_direct();
        gray_spatial();
        gray_snap_and_currency();
        pure_clear();
        mask_failed_clip();
        public_gates();
        temp_gates();
        paint_vert_gates();
        mixed_pure_sibling();
        ordinary_active_pure_boundary();
        temp_mixed_gray();
        temp_mixed_topology();
        temp_mixed_gates();
        hidden_pure_prefix();
        temp_pure_full();
        temp_pure_full_gates();
        generic_full_work_boundary();
        temp_pure_mixed_full();
        temp_pure_mixed_empty_and_gates();
        temp_mixed_orphan_history();
        temp_mixed_selected_history();
        temp_pure_mixed_atomicity();
        hidden_vert_prefix();
        std::cout << "vector menu Line checks:" << checks << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << " checks=" << checks << '\n';
        return 1;
    }
}
