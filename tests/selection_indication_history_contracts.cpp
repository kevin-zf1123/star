#include "retas/document.hpp"
#include "retas/fill.hpp"
#include "retas/floating.hpp"
#include "retas/selection_color.hpp"
#include "retas/vector_extension_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <new>

namespace {
using namespace retas;
int checks{};
long fail_after = -1, inject_after = -1, allocation_count{};
bool count_allocations{}, injected{};
Document* receiver{};
RegionSelection late_selection;
enum class Injection { Modal, Selection, Flags, Latch, Content };
Injection injection{};
const std::string label = "Selection indication history with an allocating label";
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void reject(F f, const char* message) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
DocumentData line(int depth = 32) {
    auto data = decode_cel(retas_test::vector_line_fixture(depth));
    data.layers[0].common.runtime_operable = true;
    return data;
}
void mark(DocumentData& data, std::uint32_t flags, int summary) {
    auto& l = data.layers[0];
    auto archive = decode_vector_line_archive(l);
    archive.models[0].value.flags = flags;
    l.specific = encode_vector_line_archive(archive);
    l.common.flags[3] = l.planes[0].common.flags[3] = summary;
}
std::uint32_t flags(const DocumentData& data) {
    return decode_vector_line_archive(data.layers[0]).models[0].value.flags;
}
void publication() {
    for (int depth : {32, 64}) {
        const auto data = line(depth);
        Document d(data);
        d.application_vector_selection_flags = 0x120;
        d.set_region_selection(full_selection(32, 24));
        check(!d.vector_indication_active && !d.can_undo() && flags(d.data) == 3,
              "raw selection assignment keeps marks and history unchanged");
        d.set_region_selection(cleared_selection());
        auto incoming = full_selection(32, 24);
        incoming.vector_flags = 1;
        check(d.select_region_with_effect(incoming, label) == Document::SelectionEffect::Artwork,
              "native marks must invalidate prepared artwork");
        auto expected = data;
        mark(expected, 0x10003, 1);
        check(d.vector_indication_active && encode_cel(d.data) == encode_cel(expected),
              "standalone FullPlane publishes literal MC and owner/plane marks");
        check(d.region_selection.vector_flags == 0x120 && d.can_undo() && !d.can_redo() && !d.modified(),
              "command uses current application flags and selection-only history");
        const auto reopened = decode_cel(encode_cel(d.data));
        check(
            flags(reopened) == 3 && reopened.layers[0].common.flags[3] == 1 && flags(d.data) == 0x10003,
            "canonical CEL masks transient primitive flags, retains summary marks and leaves live indication unchanged");
        const auto generation = d.state_generation();
        d.select_region(full_selection(32, 24), label);
        check(d.state_generation() == generation + 1 && encode_cel(d.data) == encode_cel(expected),
              "equal selection command still records history without changing marked bytes");
        d.undo();
        check(d.can_undo() && d.region_selection.state == SelectionLayerState::FullPlane && d.vector_indication_active,
              "equal selection has its own executable selection-only history item");
        d.undo();
        check(!d.vector_indication_active && !d.region_selection.active() && encode_cel(d.data) == encode_cel(data) &&
                  d.can_redo() && !d.modified(),
              "Undo restores empty selection and clears old indicated content");
        d.redo();
        check(d.vector_indication_active && encode_cel(d.data) == encode_cel(expected),
              "Redo recomputes marks for the restored FullPlane");
        d.select_region(cleared_selection(), label);
        check(!d.vector_indication_active && !d.region_selection.active() && encode_cel(d.data) == encode_cel(data),
              "Deselect clears live marks before publishing state zero");
        d.application_vector_selection_flags = 0x121;
        d.undo();
        check(d.region_selection.state == SelectionLayerState::FullPlane && d.region_selection.vector_flags == 0x121 &&
                  !d.vector_indication_active && flags(d.data) == 3,
              "Undo uses current bitmap preference instead of saved marks");
        d.redo();
        d.application_vector_selection_flags = 0x120;
        d.undo();
        check(d.vector_indication_active && flags(d.data) == 0x10003,
              "a later Undo recomputes using changed live preferences");

        Document fallback(data);
        auto live = cleared_selection();
        live.vector_flags = 0x120;
        fallback.set_region_selection(live);
        fallback.select_region(incoming, label);
        check(fallback.vector_indication_active && fallback.region_selection.vector_flags == 0x120,
              "unattached preference falls back to live selection rather than incoming flags");
        auto detached = cleared_selection();
        detached.vector_flags = 1;
        fallback.set_region_selection(detached);
        check(fallback.vector_indication_active && flags(fallback.data) == 0x10003,
              "raw setter leaves the independent global latch and marks live");
        fallback.select_region(cleared_selection(), label);
        check(!fallback.vector_indication_active && flags(fallback.data) == 3,
              "state-zero command clears marker-only global state");
    }
}
void orphan_gate() {
    auto data = line();
    auto archive = decode_vector_line_archive(data.layers[0]);
    auto orphan = archive.models[0];
    orphan.index = 7;
    orphan.value.flags = 0x10063;
    orphan.value.subcurves.clear();
    orphan.value.line = -1;
    archive.models.push_back(orphan);
    archive.high_water[3] = 7;
    archive.models[0].value.flags = 0x10003;
    data.layers[0].specific = encode_vector_line_archive(archive);
    data.layers[0].common.flags[3] = data.layers[0].planes[0].common.flags[3] = 1;
    Document d(data);
    d.application_vector_selection_flags = 0x120;
    const auto bytes = encode_cel(d.data);
    d.select_region(cleared_selection(), label);
    check(!d.vector_indication_active && encode_cel(d.data) == bytes,
          "inactive global gate preserves stale marks and summaries for state-zero command");
    d.undo();
    d.redo();
    check(encode_cel(d.data) == bytes && !d.vector_indication_active,
          "empty selection Undo/Redo preserve inactive orphan markers");
    d.data.layers[0].common.flags[3] = 0;
    d.vector_indication_active = true;
    const auto unmarked_owner = encode_cel(d.data);
    d.select_region(cleared_selection(), label);
    check(!d.vector_indication_active && encode_cel(d.data) == unmarked_owner,
          "active global clear still skips an unmarked owner and retains its child summary");
    d.data.layers[0].common.flags[3] = 1;
    d.vector_indication_active = true;
    d.select_region(cleared_selection(), label);
    const auto result = decode_vector_line_archive(d.data.layers[0]);
    check(!d.vector_indication_active && result.models[0].value.flags == 3 && result.models[1].value.flags == 0x10063,
          "active command clears only referenced marked records and retains orphan flags");
    check(d.data.layers[0].common.flags[3] == 0 && d.data.layers[0].planes[0].common.flags[3] == 0,
          "active clear resets visited ordinary summaries");
}
void carrier_and_paired() {
    auto mask = std::make_shared<BinaryMask>(32, 24);
    mask->set(8, 4);
    RegionSelection selected{SelectionLayerState::VectorIndicated,
                             {8, 4, 1, 1},
                             {},
                             mask,
                             {32, 24},
                             std::make_shared<Layer>(),
                             {2, 3},
                             0x120};
    selected.carrier_dpi = 72;
    Document d(line());
    d.application_vector_selection_flags = 0x120;
    d.select_region(selected, label);
    check(d.vector_indication_active && flags(d.data) == 0x10003 &&
              d.region_selection.vector_cache == selected.vector_cache,
          "command consumes actual carrier DPI while retaining the producer cache");
    d.undo();
    d.region_selection.carrier_dpi = 144;
    d.redo();
    check(d.region_selection.state == SelectionLayerState::Mask && !d.region_selection.vector_cache &&
              d.region_selection.mask == mask && d.region_selection.carrier_dpi == 144,
          "native selection replay drops state-four cache and retains same-size live DPI");
    check(!d.vector_indication_active && flags(d.data) == 3,
          "replay predicates use retained live carrier DPI rather than saved snapshot DPI");

    auto data = line();
    mark(data, 0x10003, 1);
    auto raster = make_document(32, 24).layers[0];
    data.layers.push_back(std::move(raster));
    Document paired(data);
    paired.application_vector_selection_flags = 0x120;
    paired.vector_indication_active = true;
    auto primary = selected;
    primary.carrier_dpi = 144;
    paired.set_region_selection(primary);
    auto before = paired.data;
    paired.data.layers[1].planes[0].raster->set_pixel(1, 1, Pixel::rgba8(1, 2, 3));
    const auto secondary = full_selection(32, 24);
    paired.commit_raster_selection(std::move(before), primary, secondary, label);
    paired.undo();
    check(paired.region_selection == primary && paired.vector_indication_active && flags(paired.data) == 0x10003,
          "paired raster replay retains exact state-four selection and does not recompute its missing geometry hit");
    paired.application_vector_selection_flags = 0x121;
    paired.redo();
    check(paired.vector_indication_active && flags(paired.data) == 0x10003 &&
              paired.data.layers[1].planes[0].raster->pixel(1, 1) == Pixel::rgba8(1, 2, 3),
          "paired raster Redo preserves its explicit storage policy without native indication refresh");
}
void producers() {
    for (int depth : {32, 64}) {
        Document d(line(depth));
        d.application_vector_selection_flags = 0x120;
        d.select_region(full_selection(32, 24), label);
        check(d.invert_region_selection(label) && !d.vector_indication_active && flags(d.data) == 3,
              "public inversion clears live global indications with its cleared result");
        d.undo();
        check(d.vector_indication_active && flags(d.data) == 0x10003,
              "public inversion Undo restores selection and recomputes indications");
        d.redo();
        d.set_region_selection(rectangle_selection({7, 7, 18, 3}));
        check(d.morph_region_selection(SelectionMorphology::Expand, 0, label) && d.vector_indication_active &&
                  flags(d.data) == 0x10003,
              "public zero-radius morphology refreshes vector marks through shared selection publication");

        auto data = line(depth);
        auto raster = make_document(32, 24, depth).layers[0];
        const auto color = Pixel::rgba8(19, 57, 91);
        raster.planes[0].raster->set_pixel(16, 8, color);
        data.layers.push_back(std::move(raster));
        data.current_layer = 1;
        Document colored(data);
        colored.application_vector_selection_flags = 0x120;
        check(colored.select_raster_color(SelectionColorCommand::Color, color, label) &&
                  colored.vector_indication_active && flags(colored.data) == 0x10003,
              "public raster color selection refreshes other admitted vector owners from its actual bitmap");
        colored.undo();
        check(!colored.vector_indication_active && flags(colored.data) == 3 && !colored.modified(),
              "raster color Undo clears global indications without artwork dirty state");
        colored.redo();
        check(colored.vector_indication_active && flags(colored.data) == 0x10003,
              "raster color Redo recomputes indications from restored selection");
    }
}
void live_capture() {
    auto selected = rectangle_selection({0, 0, 1, 1});
    selected.vector_flags = 0x120;
    auto data = line();
    mark(data, 0x10003, 1);
    const auto original = encode_cel(data);
    const auto cut = prepare_live_floating_capture(data, selected, true);
    check(cut.floating && cut.source_history &&
              decode_vector_line_archive(cut.floating->layers->front()).lines.size() == 1,
          "live capture consumes marked LC outside current selection geometry");
    check(decode_vector_line_archive(cut.remainder.layers[0]).lines.empty() && !cut.indication_active &&
              cut.indication_redraw,
          "capture tail clears remainder summaries and reports old-active redraw separately");
    check(cut.remainder.layers[0].common.flags[3] == 0 && cut.remainder.layers[0].planes[0].common.flags[3] == 0 &&
              encode_cel(data) == original,
          "live capture privately clears referenced remainder summaries without changing source");
    check(
        cut.floating->capture_frame == Rect{0, 0, 1, 1} && cut.floating->tight_bounds == Rect{0, 0, 25, 9},
        "live vector payload expands its frame from cached raw LC bounds while retaining the original capture rectangle");

    auto full = full_selection(32, 24);
    full.vector_flags = 0x120;
    const auto missed = prepare_live_floating_capture(line(), full, false);
    auto expected = line();
    mark(expected, 0x10003, 1);
    check(!missed.floating && !missed.source_history && missed.indication_active && missed.indication_redraw &&
              encode_cel(missed.remainder) == encode_cel(expected),
          "unmarked FullPlane fails capture admission before tail independently marks current artwork");
    auto loaded = decode_cel(encode_cel(line()));
    const auto inactive = prepare_live_floating_capture(loaded, full, false);
    check(!inactive.floating && !inactive.indication_active && !inactive.indication_redraw,
          "loaded inoperable Line owner cannot acquire fresh tail marks");
    mark(loaded, 0x10003, 1);
    const auto loaded_cut = prepare_live_floating_capture(loaded, selected, true);
    check(!loaded_cut.floating && !loaded_cut.source_history &&
              decode_vector_line_archive(loaded_cut.remainder.layers[0]).lines.size() == 1,
          "loaded inoperable owner cannot transfer even explicitly marked live geometry");
    check(!loaded_cut.indication_active && loaded_cut.indication_redraw && flags(loaded_cut.remainder) == 3,
          "capture tail still clears old active marks on a skipped inoperable owner");

    auto disabled = selected;
    disabled.vector_flags = 2;
    const auto retained_gate = prepare_live_floating_capture(data, disabled, false);
    check(
        retained_gate.floating && !retained_gate.indication_active && !retained_gate.indication_redraw &&
            retained_gate.remainder.layers[0].common.flags[3] == 1,
        "ordinary marked transfer does not require current category flags and inactive tail preserves stale summaries");
    auto peers = data;
    peers.layers[0].planes[0].common.flags[2] = 0;
    peers.layers.push_back(data.layers[0]);
    peers.layers[1].common.runtime_operable = false;
    const auto with_peer = prepare_live_floating_capture(peers, disabled, false);
    check(with_peer.floating && with_peer.floating->layers->size() == 1 &&
              with_peer.floating->sources->front().layer == 0,
          "inoperable selected peer remains in the capture count while its content is skipped");
    peers.layers[1].common.flags[2] = 0;
    const auto single = prepare_live_floating_capture(peers, disabled, false);
    check(!single.floating,
          "removing the inoperable peer from selection restores the single-owner child-selection gate");
    auto child = data;
    child.layers[0].planes[0].common.runtime_operable = false;
    child.layers[0].common.flags[0] = child.layers[0].planes[0].common.flags[0] = 1;
    check(bool(prepare_live_floating_capture(child, disabled, false).floating),
          "owner/child busy and child operability do not replace the source owner operability gate");
    auto skipped = loaded;
    skipped.layers[0].specific = {0xde, 0xad};
    skipped.layers[0].common.flags[3] = 0;
    const auto untouched = prepare_live_floating_capture(skipped, disabled, false);
    check(!untouched.floating && untouched.remainder.layers[0].specific == Bytes({0xde, 0xad}),
          "an inoperable owner is skipped before decoding its unconsumed vector bytes");
    auto state0 = cleared_selection();
    state0.vector_flags = 0x120;
    auto combined = data;
    auto raster = make_document(32, 24).layers[0];
    raster.planes[0].raster->set_pixel(1, 1, Pixel::rgba8(3, 7, 9));
    combined.layers.push_back(raster);
    const auto zero = prepare_live_floating_capture(combined, state0, true);
    check(zero.floating && zero.floating->layers->size() == 1 &&
              zero.remainder.layers[1].planes[0].raster->pixel(1, 1) == Pixel::rgba8(3, 7, 9),
          "state-zero consume-cut transfers positive-coordinate marked LC while excluding raster content");
    check(
        zero.floating->capture_frame == Rect{} && zero.floating->tight_bounds == Rect{7, 7, 18, 2},
        "state-zero payload obtains its live frame from vector geometry independently of an empty original selection");
    state0.vector_flags = 1;
    const auto bitmap_zero = prepare_live_floating_capture(data, state0, true);
    check(!bitmap_zero.floating && !bitmap_zero.indication_active && flags(bitmap_zero.remainder) == 3,
          "state-zero bitmap preference skips ordinary transfer and still clears old indications");
    auto stale = data;
    stale.layers[0].planes[0].common.flags[3] = 0;
    const auto no_member = prepare_live_floating_capture(stale, disabled, false);
    check(!no_member.floating && flags(no_member.remainder) == 0x10003,
          "a primitive mark cannot replace the ordinary plane summary admission gate");
    auto summary_only = line();
    summary_only.layers[0].planes[0].common.flags[3] = 1;
    const auto empty = prepare_live_floating_capture(summary_only, disabled, false);
    check(!empty.floating && !empty.source_history,
          "an ordinary plane summary without an admitted LC is not capture success");
    const auto all = prepare_live_floating_capture(summary_only, full, false);
    check(all.floating && decode_vector_line_archive(all.remainder.layers[0]).lines.empty(),
          "FullPlane copies every LC after its summary gate even if no member is marked");
    auto empty_lc = summary_only;
    auto empty_archive = decode_vector_line_archive(empty_lc.layers[0]);
    empty_archive.lines.clear();
    empty_archive.models[0].value.line = -1;
    empty_lc.layers[0].specific = encode_vector_line_archive(empty_archive);
    Writer topology, lines, plane;
    retas_test::vector_refs(topology, {0, 1});
    retas_test::vector_refs(topology, {0});
    retas_test::vector_refs(lines, {});
    plane.section(topology.data);
    plane.section(lines.data);
    empty_lc.layers[0].planes[0].specific = plane.data;
    const auto empty_full = prepare_live_floating_capture(empty_lc, full, false);
    check(empty_full.floating && empty_full.source_history &&
              decode_vector_line_archive(empty_full.floating->layers->front()).lines.empty(),
          "Vert FullPlane success remains true for an admitted empty LC chain");
    auto empty_seed = full;
    empty_seed.bounds = {7, 9, 0, 0};
    const auto preserved_seed = prepare_live_floating_capture(empty_lc, empty_seed, false);
    check(preserved_seed.floating && preserved_seed.floating->tight_bounds == Rect{7, 9, 0, 0},
          "empty vector frame union retains the original nonzero-position empty seed");

    auto shaped = retas_test::vector_shape_selection_fixture();
    shaped.layers[0].common.runtime_operable = true;
    auto shape = decode_vector_shape_archive(shaped.layers[0]);
    shape.shapes[0].value.flags |= 0x10000u;
    shaped.layers[0].specific = encode_vector_shape_archive(shape);
    shaped.layers[0].planes[0].common.flags[3] = 1;
    const auto extension = prepare_live_floating_capture(shaped, state0, false);
    check(extension.floating && decode_vector_shape_archive(extension.remainder.layers[0]).shapes.empty(),
          "state-zero Shape consumes marked records with bitmap preference and extension category disabled");
    shape.shapes[0].value.flags &= ~0x10000u;
    shaped.layers[0].specific = encode_vector_shape_archive(shape);
    const auto empty_extension = prepare_live_floating_capture(shaped, state0, false);
    check(!empty_extension.floating && !empty_extension.source_history,
          "Shape summary with no marked record does not create a floating payload");
    for (bool shape_owner : {false, true}) {
        auto inoperable = shape_owner ? retas_test::vector_shape_selection_fixture()
                                      : decode_cel(retas_test::vector_ruler_render_fixture());
        inoperable.layers[0].common.flags[3] = inoperable.layers[0].planes[0].common.flags[3] = 1;
        const auto bytes = inoperable.layers[0].specific;
        const auto skipped_extension = prepare_live_floating_capture(inoperable, state0, false);
        check(!inoperable.layers[0].common.runtime_operable && !skipped_extension.floating &&
                  !skipped_extension.source_history && skipped_extension.remainder.layers[0].specific == bytes,
              "inoperable Ruler/Shape owner is skipped despite retained child and record marks");
    }
    std::stop_source stopped;
    stopped.request_stop();
    reject([&] { prepare_live_floating_capture(data, selected, true, stopped.get_token()); },
           "cancelled live capture rejects without publishing source changes");
    check(encode_cel(data) == original, "cancelled live capture preserves caller artwork");
    auto large = make_document(8192, 8192);
    large.layers[0].common.flags[2] = large.active_plane()->common.flags[2] = 1;
    auto shared = std::make_shared<Bytes>(large.active_plane()->raster->tile_bytes(), 0);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
            large.active_plane()->raster->tiles[{x, y}] = shared;
    const auto cow = prepare_live_floating_capture(large, full_selection(8192, 8192), false);
    check(cow.floating && cow.floating->layers->front().planes[0].raster->tiles.size() == 1024 &&
              cow.remainder.active_plane()->raster->tiles.empty(),
          "FullPlane COW capture charges metadata rather than multiplying shared raster backing");
    check(cow.floating->layers->front().planes[0].raster->tiles.begin()->second == shared &&
              large.active_plane()->raster->tiles.size() == 1024,
          "large FullPlane capture retains shared immutable backing and caller tile topology");

    Document d(line());
    d.application_vector_selection_flags = 0x120;
    d.set_region_selection(full);
    check(!d.begin_floating_selection_move(label) && !d.has_floating_selection() && d.vector_indication_active &&
              !d.modified(),
          "Document empty capture publishes its tail marks and selection-only history");
    d.undo();
    check(!d.can_undo() && d.can_redo() && !d.has_floating_selection(),
          "empty capture publishes exactly one selection history item");
    d.redo();
    check(d.begin_floating_selection_move(label) && d.has_floating_selection() && !d.vector_indication_active,
          "subsequent Document capture consumes the marks produced by the previous tail");
    Document raw(data);
    raw.application_vector_selection_flags = 0x120;
    raw.vector_indication_active = true;
    raw.set_region_selection(selected);
    check(raw.begin_floating_selection_move(label) && decode_vector_line_archive(raw.data.layers[0]).lines.empty() &&
              !raw.vector_indication_active,
          "actual Tool Document path consumes current marks before tail refresh");
    Document loaded_document(loaded);
    loaded_document.application_vector_selection_flags = 0x120;
    loaded_document.vector_indication_active = true;
    loaded_document.set_region_selection(selected);
    check(
        !loaded_document.begin_floating_selection_move(label) && !loaded_document.has_floating_selection() &&
            loaded_document.can_undo() && !loaded_document.modified() && !loaded_document.vector_indication_active &&
            flags(loaded_document.data) == 3,
        "Document skips an inoperable marked source while atomically publishing tail clear and selection-only history");
    Document zero_tool(data);
    zero_tool.vector_indication_active = true;
    zero_tool.set_region_selection(cleared_selection());
    check(!zero_tool.begin_floating_selection_move(label) && !zero_tool.can_undo() &&
              zero_tool.vector_indication_active,
          "Tool MoveImage retains state-nonzero admission independently of low-level command capture");
}
DocumentData marked_paint(int depth = 32) {
    auto data = decode_cel(
        retas_test::vector_paint_fixture(depth, 0x21200000, 0, 0, 1, {}, retas_test::vector_material_nodes()));
    auto& owner = data.layers[0];
    auto archive = decode_vector_paint_archive(owner);
    archive.faces[0].value.flags = (archive.faces[0].value.flags & ~0x10000000u) | 0x10000u;
    owner.specific = encode_vector_paint_archive(archive);
    owner.common.flags[3] = owner.planes[0].common.flags[3] = 1;
    return data;
}
void empty_paint_bind() {
    for (int depth : {32, 64}) {
        auto data = marked_paint(depth);
        auto selected = rectangle_selection({0, 0, 1, 1});
        selected.vector_flags = 2;
        const auto wire = encode_cel(data);
        const auto disabled = prepare_live_floating_capture(data, selected, false);
        check(
            !disabled.floating && disabled.source_history && encode_cel(disabled.remainder) == wire,
            "Paint prelude binds source history before category filtering, without decoding or moving disabled content");
        Document document(data);
        document.application_vector_selection_flags = 2;
        document.set_region_selection(selected);
        check(
            !document.begin_floating_selection_move(label) && !document.has_floating_selection() &&
                document.modified() && document.can_undo() && !document.can_redo() && encode_cel(document.data) == wire,
            "actual Document empty Paint capture publishes source-bind dirty state even when no pixel or pool byte changes");
        document.undo();
        document.redo();
        check(
            !document.has_floating_selection() && document.modified() && encode_cel(document.data) == wire,
            "empty Paint capture retains executable selection history independently of its initial source-bind dirty state");
        auto state0 = cleared_selection();
        state0.vector_flags = 2;
        const auto marked = prepare_live_floating_capture(data, state0, false);
        check(!marked.floating && marked.source_history,
              "state-zero object capture binds a marked Paint owner even when both categories are disabled");
        selected.vector_flags = 1;
        data.layers[0].common.flags[3] = 0;
        const auto point = prepare_live_floating_capture(data, selected, false);
        check(!point.floating && point.source_history,
              "bitmap-mode Paint source binding requires active selection rather than owner summary");
        state0.vector_flags = 1;
        check(!prepare_live_floating_capture(data, state0, false).source_history,
              "state-zero bitmap capture does not admit Paint source binding");
        selected.vector_flags = 2;
        check(!prepare_live_floating_capture(data, selected, false).source_history,
              "unmarked object-mode Paint owner has no source binding");
        for (int gate : {0, 1, 2}) {
            auto skipped = marked_paint(depth);
            if (gate == 0)
                skipped.layers[0].common.flags[1] = 0;
            else if (gate == 1)
                skipped.layers[0].common.flags[2] = 0;
            else
                skipped.layers[0].common.runtime_operable = false;
            check(!prepare_live_floating_capture(skipped, selected, false).source_history,
                  "Paint source binding retains visible, selected and owner-operable admission");
        }
        data = marked_paint(depth);
        data.layers[0].common.flags[0] = 1;
        data.layers[0].planes[0].common.flags[0] = 1;
        data.layers[0].planes[0].common.runtime_operable = false;
        check(prepare_live_floating_capture(data, selected, false).source_history,
              "owner and child busy flags and child operability do not gate Paint source binding");
        selected.vector_flags = 0x201;
        data.layers[0].common.flags[0] = 0;
        const auto missed = prepare_live_floating_capture(data, selected, false);
        check(!missed.floating && missed.source_history,
              "Paint worker returning false retains its previously admitted source binding");
        selected.bounds = {32, 0, 1, 1};
        check(!prepare_live_floating_capture(data, selected, false).source_history,
              "bitmap capture requires positive-area owner frame intersection before binding");
        selected.vector_flags = 2;
        check(prepare_live_floating_capture(data, selected, false).source_history,
              "marked object-mode Paint capture bypasses the spatial owner-frame rejection");
        for (bool hidden : {false, true}) {
            auto no_child = marked_paint(depth);
            if (hidden)
                no_child.layers[0].planes[0].common.flags[1] = 0;
            else
                no_child.layers[0].planes[0].common.flags[2] = 0;
            selected = full_selection(32, 24);
            selected.vector_flags = 0x301;
            const auto empty = prepare_live_floating_capture(no_child, selected, false);
            check(!empty.floating && empty.source_history,
                  "Paint source history survives having no eligible visible or selected child");
        }
        auto alias = marked_paint(depth);
        alias.layers[0].family = 0x20800000;
        check(!prepare_live_floating_capture(alias, selected, false).source_history,
              "Select208 does not inherit Paint212 source binding");
    }
}
Document offset_document() {
    auto data = line();
    data.layers[0].common.flags[2] = 0;
    auto raster = make_document(32, 24, 1).layers[0];
    raster.common.flags[2] = raster.planes[0].common.flags[2] = 1;
    retas_test::mask_sample(*raster.planes[0].raster, 16, 8, 1);
    data.layers.push_back(std::move(raster));
    data.current_layer = 1;
    Document d(data);
    auto selected = rectangle_selection({16, 8, 1, 1});
    selected.carrier_dpi = 144;
    d.set_region_selection(std::move(selected));
    check(d.begin_floating_selection_move(label), "offset fixture captures a physical raster payload");
    d.data.layers[0].common.flags[2] = 1;
    d.data.layers[1].common.flags[2] = 0;
    d.application_vector_selection_flags = 0x120;
    check(d.refresh_vector_indications(144),
          "offset fixture establishes live indications independently of floating content");
    check(d.begin_floating_selection_move(label), "existing floating content records native offset history");
    d.move_floating_selection(0, 8);
    return d;
}
void offset_history() {
    auto d = offset_document();
    const auto moved = d.region_selection;
    check(d.floating_selection()->delta == std::array<int, 2>{0, 8} && d.vector_indication_active,
          "live movement leaves the prior indication state for ordered history replay");
    d.undo();
    check(d.floating_selection()->delta == std::array<int, 2>{0, 0} && d.vector_indication_active &&
              flags(d.data) == 0x10003,
          "offset Undo restores the prior floating delta and refreshes restored selection marks");
    d.redo();
    check(d.floating_selection()->delta == std::array<int, 2>{0, 8} && d.region_selection == moved &&
              !d.vector_indication_active && flags(d.data) == 3,
          "offset Redo refreshes the moved selection instead of retaining old marks");
    d.application_vector_selection_flags = 0x121;
    d.undo();
    check(!d.vector_indication_active && flags(d.data) == 3 && d.region_selection.vector_flags == 0x121,
          "offset Undo consumes the current application preference");
    d.redo();
    d.application_vector_selection_flags = 0x120;
    d.undo();
    check(d.vector_indication_active && flags(d.data) == 0x10003,
          "offset Undo can recompute new hits after a preference change");

    auto empty = offset_document();
    empty.set_region_selection(cleared_selection());
    empty.undo();
    check(empty.vector_indication_active && flags(empty.data) == 0x10003,
          "offset history lazily snapshots an independently cleared opposite selection");
    empty.redo();
    check(!empty.region_selection.active() && !empty.vector_indication_active && flags(empty.data) == 3 &&
              empty.has_floating_selection(),
          "state-zero offset Redo clears old indications and retains the moved floater");
}
enum class Operation { Select, Undo, Redo, OffsetUndo, OffsetRedo, Capture, CaptureMiss, PaintCaptureMiss };
Document prepared(Operation operation) {
    if (operation == Operation::PaintCaptureMiss) {
        Document d(marked_paint());
        d.application_vector_selection_flags = 2;
        d.select_region(rectangle_selection({0, 0, 1, 1}), label);
        d.select_region(full_selection(32, 24), label);
        d.undo();
        d.vector_indication_active = true;
        return d;
    }
    if (operation == Operation::Capture || operation == Operation::CaptureMiss) {
        Document d(line());
        d.application_vector_selection_flags = 0x120;
        d.select_region(rectangle_selection({0, 0, 1, 1}), label);
        d.select_region(full_selection(32, 24), label);
        d.undo();
        if (operation == Operation::Capture) {
            mark(d.data, 0x10003, 1);
            d.vector_indication_active = true;
            d.set_region_selection(rectangle_selection({0, 0, 1, 1}));
        } else
            d.set_region_selection(full_selection(32, 24));
        return d;
    }
    if (operation == Operation::OffsetUndo || operation == Operation::OffsetRedo) {
        auto d = offset_document();
        if (operation == Operation::OffsetRedo)
            d.undo();
        return d;
    }
    Document d(line());
    d.application_vector_selection_flags = 0x120;
    d.select_region(rectangle_selection({0, 0, 1, 1}), label);
    d.select_region(full_selection(32, 24), label);
    if (operation != Operation::Undo)
        d.undo();
    return d;
}
void perform(Document& d, Operation operation) {
    if (operation == Operation::Capture || operation == Operation::CaptureMiss ||
        operation == Operation::PaintCaptureMiss)
        d.begin_floating_selection_move(label);
    else if (operation == Operation::Select)
        d.select_region(full_selection(32, 24), label);
    else if (operation == Operation::Undo || operation == Operation::OffsetUndo)
        d.undo();
    else
        d.redo();
}
struct Current {
    Bytes cel;
    RegionSelection selection;
    std::optional<std::uint32_t> application_flags;
    bool active{}, dirty{}, undo{}, redo{};
    std::uint64_t generation{}, selection_generation{}, floating_generation{};
    std::shared_ptr<const FloatingSelection> floating;
    bool operator==(const Current&) const = default;
};
Current current(const Document& d) {
    return {encode_cel(d.data),
            d.region_selection,
            d.application_vector_selection_flags,
            d.vector_indication_active,
            d.modified(),
            d.can_undo(),
            d.can_redo(),
            d.state_generation(),
            d.region_selection_generation(),
            d.floating_selection_generation(),
            d.floating_selection()};
}
struct FloatingState {
    FloatingKind kind{};
    std::array<int, 2> delta{};
    Rect tight, capture;
    std::shared_ptr<const std::vector<Layer>> layers;
    std::shared_ptr<const std::vector<FloatingSource>> sources;
    std::optional<FloatingTarget> target;
    bool same_source{};
    bool operator==(const FloatingState&) const = default;
};
std::optional<FloatingState> floating_state(const Document& d) {
    const auto f = d.floating_selection();
    if (!f)
        return {};
    return FloatingState{f->kind,   f->delta,   f->tight_bounds, f->capture_frame,
                         f->layers, f->sources, f->target,       f->same_document_source};
}
struct Saved {
    Bytes cel;
    RegionSelection selection;
    std::optional<FloatingState> floating;
    bool indications{};
    bool operator==(const Saved&) const = default;
};
Saved saved(const Document& d) {
    return {encode_cel(d.data), d.region_selection, floating_state(d), d.vector_indication_active};
}
struct State {
    Current now;
    std::vector<Saved> past, future;
    bool operator==(const State&) const = default;
};
State state(const Document& d) {
    State result{current(d)};
    auto past = d, future = d;
    while (past.can_undo()) {
        past.undo();
        result.past.push_back(saved(past));
    }
    while (future.can_redo()) {
        future.redo();
        result.future.push_back(saved(future));
    }
    return result;
}
void failures_and_currency() {
    for (auto operation :
         {Operation::Select, Operation::Undo, Operation::Redo, Operation::OffsetUndo, Operation::OffsetRedo,
          Operation::Capture, Operation::CaptureMiss, Operation::PaintCaptureMiss}) {
        const auto baseline = prepared(operation);
        const auto original = state(baseline);
        auto counted = baseline;
        allocation_count = 0;
        count_allocations = true;
        perform(counted, operation);
        count_allocations = false;
        const auto allocations = allocation_count;
        check(allocations > 0, "allocation failure sweep must exercise preparation");
        for (long i = 0; i < allocations; ++i) {
            auto d = baseline;
            bool failed{};
            try {
                fail_after = i;
                perform(d, operation);
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                fail_after = -1;
                throw;
            }
            fail_after = -1;
            check(failed && state(d) == original,
                  "every allocation failure preserves artwork, marks, latch, selection and both history directions");
        }
        for (auto kind : {Injection::Modal, Injection::Selection, Injection::Flags, Injection::Latch})
            for (long i = 0; i < allocations; ++i) {
                auto d = baseline, expected = baseline;
                late_selection = rectangle_selection({3, 5, 2, 1});
                late_selection.vector_flags = 0x120;
                if (kind == Injection::Selection)
                    expected.set_region_selection(late_selection);
                if (kind == Injection::Flags)
                    expected.application_vector_selection_flags = 0x121;
                if (kind == Injection::Latch)
                    expected.vector_indication_active = !expected.vector_indication_active;
                const auto wanted = state(expected);
                bool rejected{};
                receiver = &d;
                injection = kind;
                injected = false;
                inject_after = i;
                try {
                    perform(d, operation);
                } catch (const std::logic_error&) {
                    rejected = true;
                } catch (...) {
                    inject_after = -1;
                    receiver = nullptr;
                    throw;
                }
                inject_after = -1;
                receiver = nullptr;
                check(
                    injected && rejected,
                    "allocation-delivered modal owner, selection, preference or latch invalidates the prepared operation");
                if (kind == Injection::Modal) {
                    check(d.has_text_preview(), "new modal owner remains attached");
                    d.end_text_preview(19);
                }
                check(state(d) == wanted,
                      "stale publication preserves newer runtime and original history without partial marks");
            }
        auto d = baseline, expected = baseline;
        expected.data.layers[0].common.flags[0] = 1;
        const auto wanted = state(expected);
        receiver = &d;
        injection = Injection::Content;
        injected = false;
        inject_after = allocations - 1;
        bool rejected{};
        try {
            perform(d, operation);
        } catch (const std::logic_error&) {
            rejected = true;
        } catch (...) {
            inject_after = -1;
            receiver = nullptr;
            throw;
        }
        inject_after = -1;
        receiver = nullptr;
        check(injected && rejected && state(d) == wanted,
              "metadata change at the final history allocation rejects the old owning source candidate");
    }
    auto d = prepared(Operation::Undo);
    d.data.layers[0].opaque = true;
    const auto before = current(d);
    reject([&] { d.undo(); }, "consumed opaque vector rejects native indication replay");
    check(current(d) == before, "invalid replay source retains current state and history");
}
}  // namespace
void* operator new(std::size_t n) {
    if (count_allocations)
        ++allocation_count;
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (inject_after == 0) {
        inject_after = -1;
        injected = true;
        if (injection == Injection::Modal)
            receiver->begin_text_preview(19);
        else if (injection == Injection::Selection)
            receiver->set_region_selection(late_selection);
        else if (injection == Injection::Flags)
            receiver->application_vector_selection_flags = 0x121;
        else if (injection == Injection::Latch)
            receiver->vector_indication_active = !receiver->vector_indication_active;
        else
            receiver->data.layers[0].common.flags[0] = 1;
    } else if (inject_after > 0)
        --inject_after;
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
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        publication();
        orphan_gate();
        carrier_and_paired();
        producers();
        live_capture();
        empty_paint_bind();
        offset_history();
        failures_and_currency();
        std::cout << checks << " selection indication history checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        fail_after = inject_after = -1;
        count_allocations = false;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
