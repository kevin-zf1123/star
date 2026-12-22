#include "retas/floating.hpp"
#include "retas/fill.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <iostream>
#include <chrono>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
const auto red = retas::Pixel::rgba8(220, 20, 30), blue = retas::Pixel::rgba8(20, 30, 220),
           white = retas::Pixel::rgba8(255, 255, 255);
retas::DocumentData fixture(int width = 8, int height = 8, int depth = 32) {
    auto data = retas::make_document(width, height, depth);
    data.layers[0].common.flags[2] = 1;
    data.layers[0].planes[0].common.flags[2] = 1;
    return data;
}
const retas::Raster& payload(const retas::FloatingCapture& capture) {
    return *capture.floating->layers->at(0).planes.at(0).raster;
}
void pixel_modes() {
    for (int depth : {32, 64})
        for (int state : {1, 2, 3, 4}) {
            auto data = fixture(8, 8, depth);
            auto& source = *data.active_plane()->raster;
            source.set_pixel(2, 2, red);
            source.set_pixel(3, 2, blue);
            source.set_pixel(5, 5, {1234, 4321, 5678, 0});
            auto mask = std::make_shared<retas::BinaryMask>(8, 8);
            mask->set(2, 2);
            retas::RegionSelection selection{
                static_cast<retas::SelectionLayerState>(state), {2, 2, 2, 2}, {}, mask, {8, 8}};
            const auto original = retas::encode_offscreen(source);
            const auto capture = retas::prepare_floating_capture(data, selection);
            check(capture.floating && capture.source_history && capture.floating->target == std::nullopt,
                  "ordinary capture produces live content and source history without an explicit target");
            check(capture.floating->delta == std::array<int, 2>{} &&
                      capture.floating->tight_bounds == selection.bounds &&
                      capture.floating->capture_frame == selection.bounds && payload(capture).width == 8,
                  "capture retains complete raster dimensions and the untightened selection frame");
            check(payload(capture).pixel(2, 2) == red, "selected raw color is copied into the payload");
            const auto& remaining = *capture.remainder.active_plane()->raster;
            if (state == 1) {
                check(
                    remaining.tiles.empty() && retas::encode_offscreen(payload(capture)) == original,
                    "FullPlane ignores its bounds and physical mask, copies all bytes and releases every source block");
            } else if (state == 2) {
                check(
                    payload(capture).pixel(3, 2) == blue && remaining.pixel(2, 2) == retas::Pixel{} &&
                        remaining.pixel(3, 2) == retas::Pixel{},
                    "native rectangle ClrRect uses Initialize transparent-white clear colour while copying all rectangle pixels");
            } else {
                check(
                    payload(capture).pixel(3, 2) == retas::Pixel{} && remaining.pixel(2, 2) == retas::Pixel{} &&
                        remaining.pixel(3, 2) == blue,
                    "mask clears destination outside and source inside to transparent white without clearing its holes");
            }
            check(retas::encode_offscreen(source) == original, "prepared cut never mutates its source document");
        }
    for (int depth : {32, 64})
        for (bool full : {false, true}) {
            auto data = fixture(8, 8, depth);
            data.active_plane()->common.opacity_mode = 5;
            data.active_plane()->raster->set_pixel(2, 2, white);
            const auto selected = full ? retas::full_selection(8, 8) : retas::rectangle_selection({1, 1, 3, 3});
            auto capture = retas::prepare_floating_capture(data, selected);
            check(payload(capture).pixel(2, 2).a == (depth == 32 && !full ? 0 : 65535),
                  "mode5 white conversion is 32-bit rectangle/mask only; FullPlane and 64-bit preserve white alpha");
        }
}
void marker_scope() {
    auto data = fixture();
    data.layers[0].common.flags[0] = 7;
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    data.layers[0].planes[1].common.flags[2] = 0;
    auto capture = retas::prepare_floating_capture(data, retas::full_selection(8, 8));
    check(capture.floating->layers->size() == 1 && capture.floating->layers->at(0).planes.size() == 1,
          "a single selected layer uses plane markers and does not add a busy-flag gate");
    data.layers.push_back(data.layers[0]);
    data.layers[1].common.flags[1] = 0;
    capture = retas::prepare_floating_capture(data, retas::full_selection(8, 8));
    check(capture.floating->layers->size() == 1 && capture.floating->layers->at(0).planes.size() == 2,
          "hidden selected layer still contributes to the pre-filter count that disables plane-marker filtering");
    data.layers[1].common.flags[1] = 1;
    data.layers[1].planes[1].common.flags[1] = 0;
    capture = retas::prepare_floating_capture(data, retas::full_selection(8, 8));
    check(capture.floating->layers->size() == 2 && capture.floating->layers->at(1).planes.size() == 1,
          "multiple selected layers contribute each visible plane in source order");
    data = fixture();
    data.active_plane()->common.flags[2] = 0;
    capture = retas::prepare_floating_capture(data, retas::full_selection(8, 8));
    check(!capture.floating && !capture.source_history,
          "zero qualifying planes do not create a live floater or source content history");
    data = fixture();
    capture = retas::prepare_floating_capture(data, retas::rectangle_selection({1, 1, 4, 4}));
    check(capture.floating && payload(capture).tiles.size() == 1 &&
              capture.floating->tight_bounds == retas::Rect{1, 1, 4, 4},
          "partial rectangle materializes absent clear pixels and retains the complete capture frame");
}
void origins_and_tiles() {
    auto data = fixture();
    data.layers[0].common.x = 4;
    data.layers[0].common.y = -2;
    data.active_plane()->common.x = 200;
    data.active_plane()->common.y = -300;
    data.active_plane()->raster->set_pixel(1, 3, red);
    auto selected = retas::rectangle_selection({8, -4, 2, 2}, {-3, 5}, {8, 8});
    auto capture = retas::prepare_floating_capture(data, selected);
    check(payload(capture).pixel(1, 3) == red && capture.floating->capture_frame == retas::Rect{5, 1, 2, 2} &&
              capture.floating->layers->at(0).common.x == 4 &&
              capture.floating->layers->at(0).planes[0].common.x == 200,
          "capture maps selection origin against owning-layer origin and preserves unused child metadata origin");
    data = fixture(260, 260);
    data.active_plane()->raster->set_pixel(1, 1, red);
    data.active_plane()->raster->set_pixel(259, 259, blue);
    auto& edge = *data.active_plane()->raster->tiles.at({1, 1});
    edge.back() = 37;
    capture = retas::prepare_floating_capture(data, retas::rectangle_selection({0, 0, 260, 260}));
    const auto& remainder = *capture.remainder.active_plane()->raster;
    check(
        !remainder.tiles.contains({0, 0}) && remainder.tiles.contains({1, 1}) &&
            remainder.pixel(259, 259) == retas::Pixel{} && remainder.tiles.at({1, 1})->back() == 37,
        "rectangle releases complete physical tiles while retaining partial logical edge tiles and their latent tails");
    auto mask = std::make_shared<retas::BinaryMask>(260, 260);
    selected = {retas::SelectionLayerState::Mask, {0, 0, 8, 8}, {}, mask, {260, 260}};
    capture = retas::prepare_floating_capture(data, selected);
    check(!payload(capture).tiles.contains({0, 0}) && payload(capture).pixel(1, 1) == retas::Pixel{} &&
              capture.remainder.active_plane()->raster->pixel(1, 1) == red,
          "empty mask optimizes the transparent payload block while leaving opaque source pixels unchanged");
}
void history_subset_and_failures() {
    auto data = fixture();
    auto capture = retas::prepare_floating_capture(data, retas::rectangle_selection({1, 2, 3, 4}));
    const auto snapshot = retas::floating_history_snapshot(*capture.floating);
    check(
        snapshot->capture_frame == retas::Rect{} && snapshot->tight_bounds == retas::Rect{1, 2, 3, 4} &&
            snapshot->layers == capture.floating->layers && !snapshot->same_document_source,
        "history omits capture frame and source provenance while sharing immutable content and retaining tight bounds");
    data.layers.push_back(data.layers[0]);
    data.layers[1].planes[0].raster->resolution = 72;
    const auto original = retas::encode_cel(data);
    bool rejected{};
    try {
        retas::prepare_floating_capture(data, retas::full_selection(8, 8));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && retas::encode_cel(data) == original,
          "unsupported later sibling rejects before any source cut is published");
}
void document_history() {
    auto data = fixture();
    data.active_plane()->raster->set_pixel(2, 2, red);
    data.active_plane()->raster->set_pixel(3, 2, blue);
    retas::Document document(data);
    const auto initial = retas::rectangle_selection({1, 1, 3, 3}, {}, {8, 8});
    document.set_region_selection(initial);
    check(document.begin_floating_selection_move("浮动移动") && document.has_floating_selection() &&
              document.modified() && document.can_undo() &&
              document.data.active_plane()->raster->pixel(2, 2) == retas::Pixel{},
          "begin immediately cuts pixels and records one grouped selection/content/floating step");
    const auto content = document.floating_selection()->layers;
    const auto cut = retas::encode_offscreen(*document.data.active_plane()->raster);
    document.move_floating_selection(2, 1);
    check(document.floating_selection()->delta == std::array<int, 2>{2, 1} &&
              document.region_selection.document_bounds() == retas::Rect{3, 2, 3, 3} &&
              retas::encode_offscreen(*document.data.active_plane()->raster) == cut,
          "live movement changes selection and payload offset without moving or recutting source pixels");
    const auto first_region = document.region_selection;
    check(document.begin_floating_selection_move("再次移动"),
          "existing floating content admits an offset-only history group");
    document.move_floating_selection(-1, 2);
    const auto second_region = document.region_selection;
    document.undo();
    check(document.floating_selection()->layers == content &&
              document.floating_selection()->delta == std::array<int, 2>{2, 1} &&
              document.region_selection == first_region,
          "offset undo restores coordinates and selection while preserving payload identity");
    document.redo();
    check(document.floating_selection()->layers == content &&
              document.floating_selection()->delta == std::array<int, 2>{1, 3} &&
              document.region_selection == second_region,
          "offset redo restores the lazy opposite coordinates without replacing content");
    document.undo();
    document.data.active_plane()->common.flags[2] = -7;
    document.undo();
    auto restored_initial = initial;
    restored_initial.carrier_dpi = 144;
    check(
        !document.has_floating_selection() && !document.can_undo() && document.region_selection == restored_initial &&
            document.modified() && document.data.active_plane()->raster->pixel(2, 2) == red &&
            document.data.active_plane()->common.flags[2] == -7,
        "creation undo restores source and selection but retains current object markers and native content-dirty latch");
    document.redo();
    check(document.has_floating_selection() && document.floating_selection()->layers == content &&
              document.floating_selection()->delta == std::array<int, 2>{2, 1} &&
              document.floating_selection()->capture_frame == retas::Rect{} &&
              document.floating_selection()->same_document_source,
          "creation redo restores the history subset while retaining sticky live receiver provenance");
    const auto floating = document.floating_selection();
    const auto generation = document.state_generation();
    bool rejected{};
    try {
        document.save({}, retas::SavePolicy::ExactRaw);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    check(rejected && document.floating_selection() == floating && document.state_generation() == generation,
          "ExactRaw rejects pending content before settling or writing");
    rejected = false;
    auto staged = document;
    try {
        staged.adopt_current_runtime(document);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    check(rejected && staged.floating_selection() == floating,
          "staged runtime adoption refuses to attach pending content to an unverified data replacement");
    document.undo();
    check(!document.has_floating_selection() && document.modified(),
          "restoring source content does not reset native raster dirty state");
    document.mark_saved({}, {});
    check(!document.modified() && document.can_redo(),
          "successful save initialization clears the dirty latch without discarding history");
    document.redo();
    check(document.has_floating_selection() && document.modified(),
          "content replay after save marks the document modified again");
    retas::Document empty(fixture());
    empty.data.active_plane()->common.flags[2] = 0;
    empty.set_region_selection(initial);
    check(!empty.begin_floating_selection_move("空目标") && !empty.has_floating_selection() && empty.can_undo() &&
              !empty.modified(),
          "zero qualifying planes still admit a selection-only history item without dirtying content");
    empty.undo();
    check(empty.region_selection == initial && !empty.can_undo(),
          "empty-target selection snapshot remains undoable as one step");
}
void sparse_capture() {
    for (int depth : {32, 64}) {
        auto data = fixture(512, 512, depth);
        auto capture = retas::prepare_floating_capture(data, retas::rectangle_selection({0, 0, 256, 256}));
        check(payload(capture).tiles.size() == (depth == 32 ? 0u : 1u) &&
                  capture.remainder.active_plane()->raster->tiles.empty(),
              "general Copy32 preserves full missing blocks while Copy64 allocates them; source ClrRect stays sparse");
        capture = retas::prepare_floating_capture(data, retas::rectangle_selection({0, 0, 512, 512}));
        check(payload(capture).tiles.empty(),
              "exact full-canvas request takes CopyAll and preserves missing blocks at both depths");
        capture = retas::prepare_floating_capture(data, retas::rectangle_selection({-1, -1, 514, 514}));
        check(payload(capture).tiles.size() == (depth == 32 ? 0u : 4u),
              "clipping an oversized request to full canvas does not trigger CopyAll");
        data = fixture(260, 260, depth);
        data.active_plane()->raster->set_pixel(259, 259, {});
        auto& tail = *data.active_plane()->raster->tiles.at({1, 1});
        tail.back() = 255;
        auto mask = std::make_shared<retas::BinaryMask>(260, 260);
        mask->set(259, 259);
        capture = retas::prepare_floating_capture(
            data, {retas::SelectionLayerState::Mask, {258, 258, 2, 2}, {}, mask, {260, 260}});
        check(
            payload(capture).tiles.empty() && capture.remainder.active_plane()->raster->tiles.empty(),
            "mask cleanup ignores latent alpha outside logical edge when removing empty source and destination tiles");
    }
    auto data = fixture();
    data.active_plane()->raster->set_pixel(6, 2, red);
    auto mask = std::make_shared<retas::BinaryMask>(4, 4);
    auto capture =
        retas::prepare_floating_capture(data, {retas::SelectionLayerState::Mask, {0, 0, 8, 8}, {}, mask, {4, 4}});
    check(payload(capture).pixel(6, 2) == red && capture.remainder.active_plane()->raster->pixel(6, 2) == red,
          "outside physical mask carrier no mask pixels are visited; bbox-copied payload and source remain intact");
    data = fixture();
    data.layers[0].common.width = 12;
    data.active_plane()->common.width = 12;
    data.active_plane()->raster = retas::Raster(12, 8);
    data.active_plane()->raster->set_pixel(6, 2, red);
    mask = std::make_shared<retas::BinaryMask>(8, 8);
    mask->set(6, 2);
    capture = retas::prepare_floating_capture(data, {retas::SelectionLayerState::Mask, {0, 0, 8, 8}, {}, mask, {}});
    check(payload(capture).pixel(6, 2) == red && !capture.remainder.active_plane()->raster->pixel(6, 2).a,
          "legacy carrier resolves against the document page even when the source raster has expanded");
}
void sparse_mask_capture() {
    for (int depth : {32, 64}) {
        auto data = fixture(512, 256, depth);
        data.active_plane()->raster->set_pixel(256, 1, blue);
        data.active_plane()->raster->set_pixel(257, 1, red);
        auto mask = std::make_shared<retas::BinaryMask>(512, 256);
        mask->set(256, 1);
        const retas::RegionSelection sparse{
            retas::SelectionLayerState::Mask, {0, 0, 512, 256}, {1, 0}, mask, {512, 256}};
        auto capture = retas::prepare_floating_capture(data, sparse);
        check(
            payload(capture).pixel(256, 1) == retas::Pixel{} && payload(capture).pixel(257, 1) == red,
            "missing mask block ClrRect writes initialized transparent-white holes beside adjacent selected pixels after a non-tile-aligned translation");
        check(
            capture.remainder.active_plane()->raster->pixel(256, 1) == blue &&
                capture.remainder.active_plane()->raster->pixel(257, 1) == retas::Pixel{},
            "missing mask block is a no-op for source inside-clear while selected source pixels become transparent white");
        auto allocated = std::make_shared<retas::BinaryMask>(*mask);
        allocated->materialize_block(0, 0);
        auto selection = sparse;
        selection.mask = allocated;
        capture = retas::prepare_floating_capture(data, selection);
        check(payload(capture).pixel(256, 1) == retas::Pixel{} && payload(capture).pixel(257, 1) == red,
              "present-zero mask block writes transparent-white holes with exactly the same logical selection bits");
        check(!mask->block_present(0, 0) && allocated->block_present(0, 0),
              "materializing copied mask backing does not change the shared source snapshot");
    }
}

void masked_move_roundtrip() {
    for (int depth : {32, 64}) {
        auto data = fixture(16, 12, depth);
        data.layers[0].common.x = 3;
        data.layers[0].common.y = -2;
        auto& raster = *data.active_plane()->raster;
        raster.set_pixel(2, 5, red);
        raster.set_pixel(4, 5, blue);
        raster.set_pixel(3, 5, white);
        raster.set_pixel(6, 6, white);
        auto mask = std::make_shared<retas::BinaryMask>(16, 12);
        mask->set(4, 4);
        mask->set(6, 4);
        retas::RegionSelection selection{retas::SelectionLayerState::Mask, {4, 4, 3, 1}, {1, -1}, mask, {16, 12}};
        selection.carrier_dpi = data.base.dpi;
        retas::Document document(data);
        document.set_region_selection(selection);
        const auto original = retas::encode_offscreen(raster);
        document.begin_floating_selection_move("masked move");
        document.move_floating_selection(3, 1);
        const auto pending = document.floating_selection();
        const auto moved_selection = document.region_selection;
        check(!document.data.active_plane()->raster->pixel(2, 5).a &&
                  !document.data.active_plane()->raster->pixel(4, 5).a &&
                  document.data.active_plane()->raster->pixel(3, 5) == white,
              "translated mask capture cuts only selected pixels and preserves its source hole");
        document.undo();
        check(!document.has_floating_selection() && document.region_selection == selection &&
                  retas::encode_offscreen(*document.data.active_plane()->raster) == original,
              "undoing a masked move restores exact source bytes and original carrier geometry");
        document.redo();
        check(document.has_floating_selection() && document.floating_selection()->layers == pending->layers &&
                  document.region_selection == moved_selection,
              "masked move redo restores immutable payload and translated selection");
        // A failed destination admission must leave the cut pixels recoverable
        // through the still-live payload and its existing history.
        document.data.active_plane()->raster->resolution = 72;
        const auto failed_generation = document.state_generation();
        const auto live = document.floating_selection();
        bool rejected = false;
        try {
            document.finalize_floating_selection();
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && document.floating_selection() == live && document.state_generation() == failed_generation &&
                  document.region_selection == moved_selection && document.modified(),
              "failed masked materialization preserves payload, selection, history generation and dirty state");
        document.data.active_plane()->raster->resolution = data.base.dpi;
        document.finalize_floating_selection();
        const auto& settled = *document.data.active_plane()->raster;
        check(settled.pixel(5, 6) == red && settled.pixel(7, 6) == blue && settled.pixel(6, 6) == white &&
                  settled.pixel(3, 5) == white && !settled.pixel(2, 5).a && !settled.pixel(4, 5).a,
              "masked writeback translates selected pixels while preserving both source and destination holes");
        const auto saved = retas::encode_cel(document.data);
        const auto loaded = retas::decode_cel(saved);
        check(loaded.layers[0].common.x == 3 && loaded.layers[0].common.y == -2 &&
                  loaded.active_plane()->raster->depth == depth &&
                  retas::encode_offscreen(*loaded.active_plane()->raster) == retas::encode_offscreen(settled),
              "masked move CEL roundtrip preserves owner origin, bit depth and all settled raster bytes");
        document.undo();
        check(document.has_floating_selection() && document.region_selection == moved_selection &&
                  !document.data.active_plane()->raster->pixel(5, 6).a &&
                  document.data.active_plane()->raster->pixel(6, 6) == white,
              "masked settlement undo restores the pending payload without disturbing the destination hole");
        document.redo();
        check(!document.has_floating_selection() && retas::encode_cel(document.data) == saved,
              "masked settlement redo reproduces the saved result");
    }
}

void discard_history() {
    for (int depth : {32, 64}) {
        auto data = fixture(8, 8, depth);
        data.active_plane()->raster->set_pixel(2, 2, red);
        data.active_plane()->raster->set_pixel(3, 2, blue);
        auto mask = std::make_shared<retas::BinaryMask>(8, 8);
        mask->set(2, 2);
        retas::Document document(data);
        document.set_region_selection({retas::SelectionLayerState::Mask, {2, 2, 2, 1}, {}, mask, {8, 8}});
        document.begin_floating_selection_move("capture");
        document.move_floating_selection(2, 1);
        const auto live = document.floating_selection();
        const auto selected = document.region_selection;
        const auto remainder = retas::encode_offscreen(*document.data.active_plane()->raster);
        document.discard_floating_selection("cut live");
        check(!document.has_floating_selection() && document.region_selection == selected && document.modified() &&
                  retas::encode_offscreen(*document.data.active_plane()->raster) == remainder,
              "live discard removes only floating payload and leaves source remainder and selection intact");
        document.undo();
        check(document.has_floating_selection() && document.floating_selection()->layers == live->layers &&
                  document.floating_selection()->delta == std::array<int, 2>{2, 1} &&
                  document.region_selection == selected &&
                  retas::encode_offscreen(*document.data.active_plane()->raster) == remainder,
              "live discard Undo restores payload and delta without writing any pixels back");
        document.redo();
        check(!document.has_floating_selection() &&
                  retas::encode_offscreen(*document.data.active_plane()->raster) == remainder,
              "live discard Redo clears the restored payload without materialization");
        const auto loaded = retas::decode_cel(retas::encode_cel(document.data));
        check(
            !loaded.active_plane()->raster->pixel(2, 2).a && !loaded.active_plane()->raster->pixel(4, 3).a &&
                loaded.active_plane()->raster->pixel(3, 2) == blue,
            "serialized discarded payload appears at neither its original nor moved location and preserves the source hole");
        const auto generation = document.state_generation();
        document.discard_floating_selection("empty cut");
        check(document.state_generation() == generation && !document.has_floating_selection(),
              "discard without a live payload creates no history step");
    }
}

retas::Pixel mixed(retas::Pixel source, retas::Pixel destination, int source_depth, int target_depth,
                   int source_mode = 0, int target_mode = 0) {
    auto data = fixture(8, 8, source_depth);
    data.active_plane()->common.opacity_mode = source_mode;
    data.active_plane()->raster->set_pixel(1, 1, source);
    auto capture = retas::prepare_floating_capture(data, retas::full_selection(8, 8));
    auto& target = *capture.remainder.active_plane();
    target.raster = retas::Raster(8, 8, target_depth);
    target.common.depth = target_depth;
    target.common.opacity_mode = target_mode;
    target.raster->set_pixel(1, 1, destination);
    return retas::prepare_floating_materialization(capture.remainder, *capture.floating)
        .data.active_plane()
        ->raster->pixel(1, 1);
}
void materialize_pixels() {
    check(mixed(retas::Pixel::rgba8(100, 150, 200, 128), retas::Pixel::rgba8(30, 200, 50, 64), 32, 32) ==
              retas::Pixel::rgba8(86, 160, 170, 160),
          "32-bit partial destination uses native complement blend and nearest output rounding");
    // Independent source-instruction reference gives128 at both x87
    // significand53 and64; division shortcuts give129 at this tie.
    check(mixed(retas::Pixel::rgba8(2, 2, 2, 2), retas::Pixel::rgba8(171, 171, 171, 6), 32, 32) ==
              retas::Pixel::rgba8(128, 128, 128, 8),
          "floating partial-alpha32 writeback retains stored reciprocal and inverse-alpha multiplication order");
    check(
        mixed({0x1234, 0x789a, 0xabcd, 0x80ff}, {0x4567, 0xcdef, 0x2468, 0x6789}, 64, 64) ==
            retas::Pixel{8391, 37106, 34032, 46097},
        "64-bit blend samples high bytes and computes destination alpha separately from source plus destination weight");
    check(mixed({0x1234, 0x789a, 0xabcd, 0xffff}, {}, 64, 64) == retas::Pixel{0x1212, 0x7878, 0xabab, 65535},
          "opaque 64-bit writeback also loses source low bytes through the native packed32 sampler");
    for (int depth : {32, 64}) {
        const auto sample = retas::Pixel::rgba8(180, 90, 30, 128), destination = retas::Pixel::rgba8(60, 80, 100, 220);
        auto expected = destination;
        expected.a = std::uint16_t(depth == 32 ? (180u * 128 / 255) * 257 : (180ull * 257 * 128 * 257 / 65535));
        check(
            mixed(sample, destination, depth, depth, 5, 4) == expected,
            "destination mode4 copies sampled RED times alpha into destination alpha and preserves RGB, taking precedence over source white skip");
        check(mixed(white, destination, depth, depth, 5, 0) == destination, "source mode5 skips exact sampled white");
        check(mixed(sample, destination, depth, depth, 4, 5) == mixed(sample, destination, depth, depth),
              "source AlphaOnly and destination WhiteKey do not select the reversed writeback gates");
        check(mixed({1000, 2000, 3000, 100}, destination, 64, depth, 0, 4) == destination,
              "high-depth alpha with zero high byte is skipped before AlphaCopy");
    }
    check(mixed({0xff00, 0xff10, 0xff20, 65535}, blue, 64, 64, 5, 0) == blue,
          "source white-key in this writeback path tests packed32 sampled channels");
}
void materialize_geometry() {
    auto data = fixture(300, 300);
    data.active_plane()->raster->set_pixel(1, 1, red);
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    data.layers[0].planes[1].common.flags[2] = 0;
    data.layers[0].planes[1].raster->set_pixel(20, 20, blue);
    auto capture = retas::prepare_floating_capture(data, retas::full_selection(300, 300));
    auto floating = *capture.floating;
    floating.delta = {-2, -3};
    auto restored = retas::prepare_floating_materialization(capture.remainder, floating);
    check(restored.content_history && restored.data.layers[0].common.x == -256 &&
              restored.data.layers[0].common.y == -256 && restored.data.layers[0].common.width == 556 &&
              restored.data.active_plane()->raster->pixel(255, 254) == red,
          "negative local writeback pads left and top by 256 and rebases source coordinates");
    check(restored.data.layers[0].planes[1].raster->width == 556 &&
              restored.data.layers[0].planes[1].raster->pixel(276, 276) == blue,
          "owner expansion includes unselected companion rasters and preserves their content");
    floating.delta = {100, 80};
    restored = retas::prepare_floating_materialization(capture.remainder, floating);
    check(restored.data.layers[0].common.width == 356 && restored.data.layers[0].common.height == 336 &&
              restored.data.active_plane()->raster->pixel(101, 81) == red,
          "positive expansion uses backed block extent, not full 300-pixel source dimensions or alpha-tight bounds");
    data = fixture(300, 300);
    data.active_plane()->raster->set_pixel(1, 1, {});
    capture = retas::prepare_floating_capture(data, retas::full_selection(300, 300));
    floating = *capture.floating;
    floating.delta = {100, 0};
    restored = retas::prepare_floating_materialization(capture.remainder, floating);
    check(
        restored.content_history && restored.data.layers[0].common.width == 356 &&
            restored.data.active_plane()->raster->tiles.size() == 2 &&
            !restored.data.active_plane()->raster->pixel(100, 0).a,
        "allocated transparent source blocks expand the owner and allocate write-locked destination blocks before skipping alpha-zero setters");
}
void visibility_runtime() {
    retas::Document document(fixture());
    document.transact(
        "pixel", [](retas::DocumentData& data) { data.active_plane()->raster->set_pixel(2, 2, red); },
        retas::HistorySelection::PreserveCurrent);
    document.undo();
    const auto generation = document.state_generation();
    check(document.set_visibility(0, 0, false) && document.modified() && document.can_redo() && !document.can_undo() &&
              document.state_generation() == generation + 1,
          "row visibility marks dirty without history or truncating redo");
    document.redo();
    check(!document.data.active_plane()->common.flags[1] && document.data.active_plane()->raster->pixel(2, 2) == red &&
              document.modified(),
          "pixel redo retains the current plane visibility and its independent dirty contribution");
    document.undo();
    check(!document.data.active_plane()->common.flags[1] && !document.can_undo() && document.modified(),
          "pixel undo cannot rewind a later no-history visibility change");
    document.mark_saved({}, {});
    check(document.set_visibility(0, 0, true, false) && !document.modified() && document.can_redo(),
          "hidden target activation reveals without dirty or history");
    document.redo();
    document.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}, {}, {8, 8}));
    document.begin_floating_selection_move("capture");
    const auto payload = document.floating_selection();
    document.set_visibility(0, {}, false);
    check(document.floating_selection() == payload && !document.data.layers[0].common.flags[1],
          "layer eye changes keep the live floating payload");
    document.undo();
    check(!document.has_floating_selection() && !document.data.layers[0].common.flags[1] &&
              document.data.active_plane()->raster->pixel(2, 2) == red,
          "capture undo restores pixels while preserving a later hidden layer");
    document.redo();
    check(document.has_floating_selection() && !document.data.layers[0].common.flags[1],
          "capture redo also keeps live visibility independent of its snapshot");
}

void generated_selection() {
    auto data = fixture();
    data.active_plane()->raster->set_pixel(2, 2, red);
    retas::Document document(data);
    document.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}, {}, {8, 8}));
    document.begin_floating_selection_move("capture");
    document.move_floating_selection(2, 1);
    const auto selection = document.region_selection;
    const auto payload = document.floating_selection();
    document.edit_region_selection(
        "generated selection", [&](const retas::DocumentData& settled, const retas::RegionSelection& previous) {
            check(settled.active_plane()->raster->pixel(4, 3) == red &&
                      !settled.active_plane()->raster->pixel(2, 2).a && previous == selection,
                  "new selection generation sees materialized artwork and the original selection before publication");
            return retas::cleared_selection();
        });
    check(!document.has_floating_selection() && !document.region_selection.active() &&
              document.data.active_plane()->raster->pixel(4, 3) == red,
          "generated selection publishes materialization and replacement together");
    document.undo();
    check(document.has_floating_selection() && document.floating_selection()->layers == payload->layers &&
              document.region_selection == selection && !document.data.active_plane()->raster->pixel(4, 3).a,
          "one undo restores live floating content and old selection after generated selection");
    const auto generation = document.state_generation();
    const auto before = retas::encode_cel(document.data);
    bool failed{};
    try {
        document.edit_region_selection("failed generation", [](const auto&, const auto&) -> retas::RegionSelection {
            throw std::runtime_error("candidate failure");
        });
    } catch (const std::runtime_error&) {
        failed = true;
    }
    check(failed && document.has_floating_selection() && document.region_selection == selection &&
              document.state_generation() == generation && retas::encode_cel(document.data) == before,
          "failed selection candidate does not publish staged materialization or consume history");
    const auto newer = retas::rectangle_selection({7, 7, 1, 1}, {}, {8, 8});
    failed = false;
    try {
        document.edit_region_selection("reentrant generation", [&](const auto&, const auto&) {
            document.set_region_selection(newer);
            return retas::cleared_selection();
        });
    } catch (const std::logic_error&) {
        failed = true;
    }
    check(failed && document.has_floating_selection() && document.region_selection == newer &&
              retas::encode_cel(document.data) == before,
          "selection generator cannot overwrite newer callback-owned state");
    for (bool pending : {false, true}) {
        retas::Document target(data);
        target.set_region_selection(selection);
        if (pending)
            target.begin_floating_selection_move("capture");
        auto replacement = target;
        replacement.region_selection = newer;
        const auto old_float = target.floating_selection();
        failed = false;
        try {
            target.edit_region_selection("runtime replacement", [&](const auto&, const auto&) {
                if (pending)
                    target.swap_runtime(replacement);
                else
                    target.adopt_current_runtime(replacement);
                return retas::cleared_selection();
            });
        } catch (const std::logic_error&) {
            failed = true;
        }
        check(failed && target.region_selection == newer && target.floating_selection() == old_float,
              "generated selection preserves same-generation adopted runtime");
        replacement = target;
        replacement.data.layers[0].common.flags[2] = 0;
        failed = false;
        const auto pixels = retas::encode_offscreen(*target.data.active_plane()->raster);
        try {
            target.edit_region_selection("marker replacement", [&](const auto&, const auto&) {
                target.adopt_current_selection(replacement);
                return retas::cleared_selection();
            });
        } catch (const std::logic_error&) {
            failed = true;
        }
        check(failed && !target.data.layers[0].common.flags[2] && target.floating_selection() == old_float &&
                  retas::encode_offscreen(*target.data.active_plane()->raster) == pixels,
              "generated selection preserves adopted markers without materializing stale pixels");
    }
}

void preview_admission() {
    auto data = fixture();
    data.active_plane()->raster->set_pixel(2, 2, red);
    retas::Document document(data);
    document.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}, {}, {8, 8}));
    const auto original = retas::encode_cel(document.data);
    const auto selected = document.region_selection;
    const auto generation = document.state_generation();
    bool rejected = false, called = false;
    try {
        document.begin_floating_selection_move("rejected preview", [&](const auto& candidate, auto floating) {
            called = true;
            check(!candidate.active_plane()->raster->pixel(2, 2).a &&
                      document.data.active_plane()->raster->pixel(2, 2) == red && floating,
                  "capture validator sees cut candidate and payload before original document publication");
            throw std::bad_alloc();
        });
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    check(called && rejected && !document.has_floating_selection() && !document.can_undo() && !document.modified() &&
              document.region_selection == selected && document.state_generation() == generation &&
              retas::encode_cel(document.data) == original,
          "capture preview failure preserves pixels, selection, dirty state and history");
    const auto newer = retas::rectangle_selection({6, 6, 1, 1}, {}, {8, 8});
    rejected = false;
    try {
        document.begin_floating_selection_move("reentrant capture",
                                               [&](const auto&, auto) { document.set_region_selection(newer); });
    } catch (const std::logic_error&) {
        rejected = true;
    }
    check(rejected && !document.has_floating_selection() && !document.can_undo() &&
              document.region_selection == newer && retas::encode_cel(document.data) == original,
          "capture validator cannot overwrite a newer reentrant selection");
    for (int route = 0; route < 2; ++route) {
        retas::Document target(data), replacement(data);
        target.set_region_selection(selected);
        replacement.set_region_selection(newer);
        rejected = false;
        try {
            target.begin_floating_selection_move("runtime adoption", [&](const auto&, auto) {
                if (route == 0)
                    target.adopt_current_runtime(replacement);
                else
                    target.swap_runtime(replacement);
            });
        } catch (const std::logic_error&) {
            rejected = true;
        }
        check(rejected && target.region_selection == newer && !target.has_floating_selection() && !target.can_undo() &&
                  retas::encode_cel(target.data) == original,
              "same-generation runtime adoption cannot publish stale capture");
    }
    for (int field = 0; field < 6; ++field) {
        retas::Document target(data), replacement(data);
        target.set_region_selection(selected);
        if (field == 0)
            replacement.data.current_layer = -1;
        if (field == 1)
            replacement.data.layers[0].current_plane = -1;
        if (field == 2)
            replacement.data.layers[0].common.flags[1] = 0;
        if (field == 3)
            replacement.data.layers[0].common.flags[2] = 0;
        if (field == 4)
            replacement.data.layers[0].planes[0].common.flags[1] = 0;
        if (field == 5)
            replacement.data.layers[0].planes[0].common.flags[2] = 0;
        rejected = false;
        try {
            target.begin_floating_selection_move(
                "marker adoption", [&](const auto&, auto) { target.adopt_current_selection(replacement); });
        } catch (const std::logic_error&) {
            rejected = true;
        }
        check(rejected && !target.has_floating_selection() && !target.can_undo() &&
                  retas::encode_cel(target.data) == retas::encode_cel(replacement.data),
              "generation-free marker and visibility adoption survives rejected capture");
    }
    document.set_region_selection(selected);
    document.begin_floating_selection_move("capture");
    const auto pending = document.floating_selection();
    const auto captured_generation = document.state_generation();
    rejected = false;
    try {
        document.begin_floating_selection_move("rejected offset", [](const auto&, auto) { throw std::bad_alloc(); });
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    check(rejected && document.floating_selection() == pending && document.state_generation() == captured_generation,
          "offset-only begin also validates before adding its history item");
    try {
        document.move_floating_selection(2, 0, [&](const auto&, auto floating) {
            check(floating->delta == std::array<int, 2>{2, 0} && document.floating_selection() == pending,
                  "move validator sees proposed delta while the old payload remains published");
            throw std::bad_alloc();
        });
    } catch (const std::bad_alloc&) {
    }
    check(document.floating_selection() == pending && document.state_generation() == captured_generation &&
              document.region_selection == selected,
          "movement preview failure leaves delta and selection unchanged");
    {
        auto replacement = document;
        replacement.region_selection = newer;
        rejected = false;
        try {
            document.move_floating_selection(2, 0, [&](const auto&, auto) { document.swap_runtime(replacement); });
        } catch (const std::logic_error&) {
            rejected = true;
        }
        check(rejected && document.region_selection == newer && document.floating_selection() == pending,
              "same-generation runtime swap preserves newer selection during offset preflight");
        document.swap_runtime(replacement);
    }
    rejected = false;
    try {
        document.move_floating_selection(2, 0, [&](const auto&, auto) { document.move_floating_selection(1, 0); });
    } catch (const std::logic_error&) {
        rejected = true;
    }
    check(rejected && document.floating_selection()->delta == std::array<int, 2>{1, 0},
          "reentrant offset publication invalidates the old preview without overwriting the newer delta");
    document.undo();
    check(!document.has_floating_selection() && document.data.active_plane()->raster->pixel(2, 2) == red &&
              !document.can_undo(),
          "rejected offset preflight did not append a hidden extra undo item");
}
void inserted_layers() {
    auto data = fixture();
    data.active_plane()->raster->set_pixel(2, 2, red);
    data.layers.resize(3, data.layers[0]);
    data.layers[1].common.flags[2] = 0;
    data.layers[2].planes[0].raster->set_pixel(2, 2, blue);
    retas::Document doc(data);
    doc.set_region_selection(retas::full_selection(8, 8));
    doc.begin_floating_selection_move("capture");
    doc.move_floating_selection(2, 1);
    const auto payload = doc.floating_selection()->layers;
    const auto selection = doc.region_selection;
    auto extra = retas::make_document(8, 8).layers[0];
    extra.common.name = retas::ascii("inserted");
    extra.planes[0].raster->set_pixel(0, 0, white);
    const auto tile = extra.planes[0].raster->tiles.begin()->second;
    doc.insert_layer(1, std::move(extra), "insert");
    check(doc.data.layers.size() == 4 && doc.data.current_layer == 1 && doc.floating_selection()->layers == payload &&
              doc.region_selection == selection && doc.floating_selection()->sources->at(0).layer == 0 &&
              doc.floating_selection()->sources->at(1).layer == 3,
          "insertion remaps every later floating source without settling its payload");
    doc.data.layers[1].common.name = retas::ascii("later name");
    doc.set_visibility(1, {}, false);
    doc.data.layers[0].common.name = retas::ascii("source later name");
    doc.undo();
    check(doc.data.layers.size() == 3 && doc.data.current_layer == 0 &&
              doc.floating_selection()->sources->at(1).layer == 2 &&
              doc.data.layers[0].common.name == retas::ascii("source later name"),
          "insert undo removes only the added object and repairs source references/current selection");
    doc.redo();
    check(doc.data.layers[1].common.name == retas::ascii("later name") && doc.data.layers[1].common.flags[1] &&
              doc.data.layers[1].planes[0].raster->tiles.begin()->second == tile && doc.data.current_layer == 1,
          "insert redo returns the same retained payload and properties, reveals it and makes it current");
    doc.finalize_floating_selection();
    check(doc.data.layers[0].planes[0].raster->pixel(4, 3) == red &&
              doc.data.layers[3].planes[0].raster->pixel(4, 3) == blue &&
              !doc.data.layers[1].planes[0].raster->pixel(4, 3).a,
          "writeback after insertion still reaches original source layers");
    doc.undo();
    doc.undo();
    doc.undo();
    check(!doc.has_floating_selection() && doc.data.layers.size() == 3 &&
              doc.data.layers[0].planes[0].raster->pixel(2, 2) == red,
          "finalization insertion capture history unwind without a stale topology snapshot");
    doc.redo();
    doc.redo();
    doc.redo();
    check(doc.data.layers[3].planes[0].raster->pixel(4, 3) == blue,
          "full redo chain retains remapped writeback identity");
    for (int operation = 0; operation < 2; ++operation) {
        retas::Document clean(fixture());
        clean.insert_layer(1, retas::make_document(8, 8).layers[0], "add");
        clean.mark_saved({}, {});
        if (operation == 0)
            clean.order_layers({1, 0}, "order");
        else {
            clean.guide.records.push_back({{2, 0, 144}, 1, 0});
            clean.commit_guide_created(0, "guide");
        }
        clean.undo();
        check(clean.modified(), "order and guide replay retain their shared document counter contribution");
        clean.undo();
        check(
            !clean.modified(),
            "bounded AddLayer undo consumes the shared post-save document counter rather than an independent insertion flag");
        clean.redo();
        check(clean.modified(), "AddLayer redo pushes a document counter even after a successful save");
    }
    {
        retas::Document counted(fixture());
        for (int i = 0; i < 3; ++i)
            counted.insert_layer(counted.data.layers.size(), retas::make_document(8, 8).layers[0], "add");
        counted.undo();
        counted.undo();
        check(counted.modified(), "multiple insertions retain independent document counter contributions");
        counted.undo();
        check(!counted.modified(), "undoing every insertion clears its balanced document contributions");
    }
    {
        retas::Document retained(fixture());
        retained.data.active_plane()->raster->set_pixel(2, 2, red);
        retained.set_region_selection(retas::full_selection(8, 8));
        retained.begin_floating_selection_move("capture");
        for (int i = 0; i < 101; ++i)
            retained.insert_layer(0, retas::make_document(8, 8).layers[0], "insert before source");
        retained.finalize_floating_selection();
        check(retained.data.layers[101].planes[0].raster->pixel(2, 2) == red,
              "insertions retain remapped floating sources after capture history eviction");
    }
    retas::Document appended(fixture());
    appended.data.layers.resize(3, appended.data.layers[0]);
    appended.data.current_layer = 0;
    appended.insert_layer(3, retas::make_document(8, 8).layers[0], "append");
    appended.data.current_layer = 0;
    appended.data.layers[1].common.flags[2] = -7;
    appended.undo();
    check(appended.data.current_layer == 0 && appended.data.layers[1].common.flags[2] == -7,
          "removing an appended layer above current leaves newer selection markers untouched");
    const auto generation = appended.state_generation();
    bool rejected = false;
    try {
        appended.insert_layer(4, retas::make_document(8, 8).layers[0], "bad index");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && appended.state_generation() == generation,
          "invalid insertion slot is rejected before history admission");
}
void stable_group_order() {
    const std::vector<std::vector<std::size_t>> expected{{1, 3, 0, 2, 4}, {0, 1, 3, 2, 4}, {0, 1, 3, 2, 4},
                                                         {0, 2, 1, 3, 4}, {0, 2, 1, 3, 4}, {0, 2, 4, 1, 3}};
    for (bool planes : {false, true})
        for (std::size_t gap = 0; gap <= 5; ++gap) {
            auto data = fixture();
            if (planes)
                data.layers[0].planes.resize(5, data.layers[0].planes[0]);
            else
                data.layers.resize(5, data.layers[0]);
            for (std::size_t i = 0; i < 5; ++i) {
                auto& common = planes ? data.layers[0].planes[i].common : data.layers[i].common;
                common.name = retas::ascii(std::to_string(i));
                common.flags[2] = i == 1 ? -7 : (i == 3 ? 1 : 0);
            }
            if (planes)
                data.layers[0].current_plane = 1;
            else
                data.current_layer = 1;
            retas::Document doc(data);
            if (planes)
                doc.move_selected_planes(0, gap, "group");
            else
                doc.move_selected_layers(gap, "group");
            for (std::size_t i = 0; i < 5; ++i) {
                const auto& common = planes ? doc.data.layers[0].planes[i].common : doc.data.layers[i].common;
                check(common.name == retas::ascii(std::to_string(expected[gap][i])),
                      "stable group insertion preserves both selected and unselected relative order at every gap");
            }
            const auto current = planes ? doc.data.layers[0].current_plane : doc.data.current_layer;
            check(expected[gap][current] == 1, "group sorting retains the current marked object");
            doc.undo();
            check(retas::encode_cel(doc.data) == retas::encode_cel(data),
                  "group undo restores source ordering and markers");
            doc.redo();
            check(doc.modified(), "group redo keeps the native live-order dirty latch");
        }
}
void ordered_sources() {
    for (bool plane_order : {false, true}) {
        auto data = fixture();
        data.layers[0].planes.push_back(data.layers[0].planes[0]);
        data.layers[0].planes[1].common.flags[2] = 0;
        data.layers[0].planes[0].raster->set_pixel(2, 2, red);
        auto other = data.layers[0];
        other.common.flags[2] = 0;
        other.planes[0].raster->set_pixel(2, 2, blue);
        data.layers.push_back(other);
        retas::Document doc(data);
        doc.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}, {}, {8, 8}));
        doc.begin_floating_selection_move("capture");
        doc.move_floating_selection(2, 1);
        const auto payload = doc.floating_selection()->layers;
        const auto selection = doc.region_selection;
        const auto delta = doc.floating_selection()->delta;
        if (plane_order)
            doc.order_planes(0, {1, 0}, "plane order");
        else
            doc.order_layers({1, 0}, "layer order");
        const std::size_t layer = plane_order ? 0 : 1, plane = plane_order ? 1 : 0;
        check(doc.floating_selection()->layers == payload && doc.floating_selection()->delta == delta &&
                  doc.region_selection == selection && doc.floating_selection()->sources->at(0).layer == layer &&
                  doc.floating_selection()->sources->at(0).planes[0] == plane,
              "order retains payload and geometry while remapping the original layer or plane identity");
        doc.data.layers[layer].common.name = retas::ascii("newer name");
        doc.set_visibility(layer, plane, false);
        doc.undo();
        check(doc.floating_selection()->sources->at(0).layer == 0 &&
                  doc.floating_selection()->sources->at(0).planes[0] == 0 &&
                  doc.data.layers[0].common.name == retas::ascii("newer name") &&
                  !doc.data.layers[0].planes[0].common.flags[1] && doc.floating_selection()->layers == payload,
              "order undo preserves newer object properties and restores the source map without a pixel snapshot");
        doc.redo();
        check(doc.floating_selection()->sources->at(0).layer == layer &&
                  doc.floating_selection()->sources->at(0).planes[0] == plane,
              "order redo restores the remapped floating source");
        doc.finalize_floating_selection();
        check(doc.data.layers[layer].planes[plane].raster->pixel(4, 3) == red &&
                  !doc.data.layers[layer].planes[plane].raster->pixel(2, 2).a,
              "writeback after order reaches the captured source even while it is hidden");
        doc.undo();
        doc.undo();
        doc.undo();
        check(!doc.has_floating_selection() && doc.data.layers[0].planes[0].raster->pixel(2, 2) == red,
              "finalization, order and capture unwind in separate steps with consistent object maps");
        doc.redo();
        doc.redo();
        doc.redo();
        check(!doc.has_floating_selection() && doc.data.layers[layer].planes[plane].raster->pixel(4, 3) == red,
              "full redo sequence writes back to the same remapped source");
    }
    {
        auto data = fixture();
        data.layers[0].planes.resize(3, data.layers[0].planes[0]);
        data.layers[0].planes[1].common.flags[1] = 0;
        data.layers.resize(3, data.layers[0]);
        for (int i = 0; i < 3; ++i)
            data.layers[i].planes[0].raster->set_pixel(2, 2, red);
        retas::Document grouped(data);
        grouped.set_region_selection(retas::full_selection(8, 8));
        grouped.begin_floating_selection_move("capture group");
        const auto content = grouped.floating_selection()->layers;
        grouped.order_layers({2, 0, 1}, "cycle layers");
        grouped.order_planes(1, {1, 2, 0}, "cycle planes");
        const auto& sources = *grouped.floating_selection()->sources;
        check(sources.size() == 3 && sources[0].layer == 1 && sources[1].layer == 2 && sources[2].layer == 0 &&
                  sources[0].planes == std::vector<std::size_t>{2, 1} &&
                  sources[1].planes == std::vector<std::size_t>{0, 2} &&
                  grouped.floating_selection()->layers == content,
              "non-self-inverse permutations remap every selected source and only the reordered plane owner");
        grouped.undo();
        grouped.undo();
        const auto& restored = *grouped.floating_selection()->sources;
        check(restored[0].layer == 0 && restored[1].layer == 1 && restored[2].layer == 2 &&
                  restored[0].planes == std::vector<std::size_t>{0, 2},
              "inverse history restores non-self-inverse layer and plane cycles");
        grouped.redo();
        grouped.redo();
        grouped.finalize_floating_selection();
        check(grouped.data.layers[1].planes[2].raster->pixel(2, 2) == red &&
                  grouped.data.layers[2].planes[0].raster->pixel(2, 2) == red &&
                  grouped.data.layers[0].planes[0].raster->pixel(2, 2) == red,
              "group writeback preserves all original source bindings after cycle redo");
    }
    retas::Document doc(fixture());
    doc.data.layers.push_back(doc.data.layers[0]);
    doc.data.layers[1].common.name = retas::ascii("second");
    doc.order_layers({1, 0}, "order");
    doc.undo();
    check(doc.modified(), "native order undo does not decrement the live ordering dirty contribution");
    doc.mark_saved({}, {});
    doc.redo();
    check(!doc.modified(), "native order redo after save does not reintroduce a dirty contribution");
    doc.data.current_layer = 0;
    doc.data.layers[0].common.flags[2] = -7;
    doc.undo();
    check(doc.data.current_layer == 1 && doc.data.layers[1].common.flags[2] == -7,
          "replay follows the currently active object and preserves later selection markers");
    const auto before = retas::encode_cel(doc.data);
    const auto generation = doc.state_generation();
    for (const auto& order : std::vector<std::vector<std::size_t>>{{0}, {0, 0}, {0, 2}}) {
        bool rejected = false;
        try {
            doc.order_layers(order, "bad");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && doc.state_generation() == generation && retas::encode_cel(doc.data) == before,
              "invalid order is rejected without mutation or history publication");
    }
    auto pending = retas::Document(fixture());
    pending.data.active_plane()->raster->set_pixel(2, 2, red);
    pending.set_region_selection(retas::full_selection(8, 8));
    pending.begin_floating_selection_move("capture");
    const auto payload = pending.floating_selection();
    for (int i = 0; i < 101; ++i)
        pending.order_layers({0}, "identity order");
    pending.finalize_floating_selection();
    check(!pending.has_floating_selection() && pending.data.active_plane()->raster->pixel(2, 2) == red,
          "history eviction and admitted identity orders do not orphan floating source references");
}
void deleted_planes() {
    auto data = fixture();
    data.layers[0].planes.resize(4, data.layers[0].planes[0]);
    for (int i = 0; i < 4; ++i) {
        auto& p = data.layers[0].planes[i];
        p.common.name = retas::ascii(std::to_string(i));
        p.common.flags[2] = i == 0 || i == 2;
    }
    {
        retas::Document d(data);
        check(d.delete_selected_planes("delete planes") && d.data.layers[0].planes.size() == 2,
              "plane deletion removes the complete noncontiguous selected group");
        d.set_visibility(0, 1, false, true);
        d.mark_saved({}, {});
        d.undo();
        check(d.data.layers[0].planes.size() == 4 && d.data.layers[0].current_plane == 2 &&
                  !d.data.layers[0].planes[3].common.flags[1] && !d.modified(),
              "plane deletion Undo restores original positions and retains newer survivor visibility");
        check(!d.can_undo() && d.can_redo(), "one grouped plane deletion creates one outer history entry");
        d.redo();
        check(d.data.layers[0].planes.size() == 2 && d.modified(), "grouped deletion Redo pushes one structural token");
    }
    {
        auto unknown = data;
        auto& opaque = unknown.layers[0].planes[0];
        opaque.opaque = true;
        opaque.family = 0x77770001;
        opaque.raster.reset();
        opaque.opaque_record = retas::ascii("unparsed plane payload");
        retas::Document d(unknown);
        check(d.can_delete_selected_planes() && d.delete_selected_planes("opaque group"),
              "native family-only deletion gate permits an opaque current plane");
        d.undo();
        const auto restored = retas::decode_cel(retas::encode_cel(d.data));
        check(restored.layers[0].planes[0].opaque && restored.layers[0].planes[0].opaque_record == opaque.opaque_record,
              "opaque plane Delete Undo preserves the complete raw payload through CEL encoding");
        d.redo();
        check(d.data.layers[0].planes.size() == 2,
              "opaque current-plane group can be deleted again without parsing its payload");
    }
    for (bool all : {false, true}) {
        retas::Document d(data);
        for (auto& p : d.data.layers[0].planes)
            p.common.flags[2] = all;
        d.data.layers[0].planes[0].raster->set_pixel(2, 2, red);
        // Capture from one source first, then change only the candidate markers.
        d.data.layers[0].planes[0].common.flags[2] = 1;
        d.set_region_selection(retas::full_selection(8, 8));
        d.begin_floating_selection_move("capture");
        for (auto& p : d.data.layers[0].planes)
            p.common.flags[2] = all;
        const auto payload = d.floating_selection();
        const auto generation = d.state_generation();
        check(!d.delete_selected_planes("guard") && d.floating_selection() == payload &&
                  d.state_generation() == generation,
              "zero/all plane candidates reject before floating settlement or dirty publication");
    }
    {
        retas::Document d(data);
        d.data.layers[0].planes[0].raster->set_pixel(2, 2, red);
        d.set_region_selection(retas::full_selection(8, 8));
        d.begin_floating_selection_move("capture");
        d.move_floating_selection(1, 0);
        const auto content = d.floating_selection()->layers;
        const auto selection = d.region_selection;
        const auto generation = d.state_generation();
        d.delete_selected_planes("group");
        check(!d.has_floating_selection() && d.data.layers[0].planes.size() == 2 &&
                  d.state_generation() == generation + 1,
              "floating writeback and selected-plane removal publish one compound edit");
        d.undo();
        check(d.has_floating_selection() && d.floating_selection()->layers->size() == content->size() &&
                  d.floating_selection()->layers->front().planes[0].raster->same_pixels(
                      *content->front().planes[0].raster) &&
                  d.region_selection == selection && d.data.layers[0].planes.size() == 4 &&
                  !d.data.layers[0].planes[0].raster->pixel(3, 2).a,
              "one Undo restores deleted planes and the prior floating pixels before writeback");
        d.redo();
        check(!d.has_floating_selection() && d.data.layers[0].planes.size() == 2,
              "one Redo repeats floating settlement then plane removal");
        d.undo();
        d.set_visibility(0, 3, false, true);
        d.redo();
        d.undo();
        check(!d.data.layers[0].planes[3].common.flags[1] && d.has_floating_selection(),
              "compound replay retains newer visibility through both its children");
    }
    {
        retas::Document d(data);
        d.data.layers[0].planes[0].family = 0x11110002;
        check(!d.can_delete_selected_planes() && !d.delete_selected_planes("protected current"),
              "native guard protects the current line plane");
        d.data.layers[0].current_plane = 2;
        check(d.can_delete_selected_planes() && d.delete_selected_planes("mixed group") &&
                  d.data.layers[0].planes.size() == 2,
              "native deletion checks only current family and permits another selected protected family in the group");
        d.undo();
        check(d.data.layers[0].planes[0].family == 0x11110002,
              "Undo restores protected family included through the native mixed-group route");
    }
}
void copied_planes() {
    {
        auto data = fixture();
        data.layers[0].family = 0x10020000;
        data.layers[0].common.depth = 64;
        auto& source = data.layers[0].planes[0];
        source.common.depth = 64;
        source.raster = retas::Raster(8, 8, 64);
        source.pixels_changed = true;
        const retas::Pixel precise{12345, 23456, 34567, 45678};
        source.raster->set_pixel(2, 2, precise);
        retas::Document d(data);
        d.copy_current_plane("64-bit copy");
        const auto loaded = retas::decode_cel(retas::encode_cel(d.data));
        check(loaded.layers[0].planes.size() == 2 && loaded.layers[0].planes[1].raster->depth == 64 &&
                  loaded.layers[0].planes[1].raster->pixel(2, 2) == precise,
              "plane copy survives CEL roundtrip without packed32 quantization");
    }
    for (auto family : {0x10000001u, 0x11210001u, 0x11220001u, 0x11240001u}) {
        auto data = fixture();
        data.layers[0].family = 0x10020000;
        auto& source = data.layers[0].planes[0];
        source.family = family;
        source.common.name = retas::ascii("Plane");
        source.common.opacity_mode = 4;
        source.common.opacity = 37;
        source.raster->set_pixel(2, 2, red);
        retas::Document d(data);
        check(d.copy_current_plane("copy"), "supported raster plane copy is handled");
        const int mode = 1;
        check(d.data.layers[0].planes.size() == 2 && d.data.layers[0].current_plane == 1 &&
                  d.data.layers[0].planes[1].common.opacity_mode == mode &&
                  d.data.layers[0].planes[0].common.opacity_mode == 4 &&
                  d.data.layers[0].planes[1].common.opacity == 37,
              "copy retains metadata but uses the new family's constructed opacity mode");
        d.data.layers[0].planes[1].raster->set_pixel(2, 2, blue);
        check(d.data.layers[0].planes[0].raster->pixel(2, 2) == red,
              "copied plane pixels have independent COW ownership");
        d.set_visibility(0, 1, false, true);
        d.undo();
        check(!d.modified() && d.data.layers[0].current_plane == 0,
              "AddPlane undo detaches its own dirty visibility and repairs current");
        d.mark_saved({}, {});
        d.redo();
        check(!d.data.layers[0].planes[1].common.flags[1] && d.data.layers[0].planes[1].raster->pixel(2, 2) == blue,
              "AddPlane redo retains later pixels and hidden state instead of forcing visibility");
    }
    {
        auto data = fixture();
        data.layers[0].family = 0x10020000;
        data.layers[0].planes.push_back(data.layers[0].planes[0]);
        data.layers[0].planes[1].common.flags[2] = 0;
        retas::Document d(data);
        d.data.layers[0].planes[0].raster->set_pixel(2, 2, red);
        d.set_region_selection(retas::full_selection(8, 8));
        d.begin_floating_selection_move("capture");
        const auto floating = d.floating_selection();
        d.copy_current_plane("copy");
        check(d.floating_selection() == floating && d.data.layers[0].current_plane == 2 &&
                  !d.data.layers[0].planes[2].raster->pixel(2, 2).a,
              "current-plane copy appends only live remainder and keeps the pending overlay on its source");
        d.undo();
        check(d.data.layers[0].current_plane == 1 && d.floating_selection() == floating,
              "copy Undo selects last remaining plane, not the original copied source");
        d.redo();
        d.finalize_floating_selection();
        check(d.data.layers[0].planes[0].raster->pixel(2, 2) == red &&
                  !d.data.layers[0].planes[2].raster->pixel(2, 2).a,
              "settlement after plane copy writes only the original source plane");
    }
    {
        retas::Document blocked(fixture());
        check(!blocked.can_copy_current_plane() && !blocked.copy_current_plane("blocked") && !blocked.can_undo(),
              "native generic-layer Copy gate is a no-op");
        for (auto family :
             {0x10000100u, 0x10000400u, 0x10008000u, 0x10010000u, 0x10040000u, 0x40000800u, 0x40020000u, 0x48040800u}) {
            blocked.data.layers[0].family = family;
            check(!blocked.can_copy_current_plane(), "native owner-family exclusions disable public plane copy");
        }
        blocked.data.layers[0].family = 0x10020000;
        for (auto family : {0x11110002u, 0x11410001u, 0x12100001u, 0x12400001u, 0x11110001u}) {
            blocked.data.layers[0].planes[0].family = family;
            check(!blocked.can_copy_current_plane() && !blocked.copy_current_plane("protected"),
                  "native protected raster families cannot be copied through the public command");
        }
    }
    {
        retas::Document d(fixture());
        d.data.active_plane()->raster->set_pixel(2, 2, red);
        d.set_region_selection(retas::full_selection(8, 8));
        d.begin_floating_selection_move("capture");
        const auto content = d.floating_selection()->layers;
        d.insert_plane(0, 0, fixture().layers[0].planes[0], "insert");
        check(d.floating_selection()->sources->front().planes == std::vector<std::size_t>{1} &&
                  d.floating_selection()->layers == content,
              "plane insertion before a bound source remaps indices without cloning floating payload");
        d.undo();
        check(d.floating_selection()->sources->front().planes == std::vector<std::size_t>{0},
              "AddPlane inverse history restores source indices");
        d.redo();
        d.finalize_floating_selection();
        check(d.data.layers[0].planes[1].raster->pixel(2, 2) == red, "remapped inserted-plane source remains writable");
    }
}
void deleted_layers() {
    auto data = fixture();
    data.layers.resize(4, data.layers[0]);
    for (int i = 0; i < 4; ++i) {
        data.layers[i].common.name = retas::ascii(std::to_string(i));
        data.layers[i].common.flags[2] = i == 0 || i == 2;
    }
    retas::Document d(data);
    check(d.delete_selected_layers("delete") && d.data.layers.size() == 2 &&
              d.data.layers[0].common.name == retas::ascii("1") && d.data.layers[1].common.name == retas::ascii("3"),
          "selected deletion removes a noncontiguous group in one operation");
    d.set_visibility(1, {}, false, true);
    d.mark_saved({}, {});
    d.undo();
    check(d.data.layers.size() == 4 && d.data.layers[0].common.name == retas::ascii("0") &&
              d.data.layers[2].common.name == retas::ascii("2") && !d.data.layers[3].common.flags[1] && !d.modified(),
          "Delete Undo restores captured objects at original positions and retains newer survivor visibility");
    check(d.data.current_layer == 2 && d.data.layers[2].common.flags[2] && !d.data.layers[0].common.flags[2],
          "Delete Undo activates the last restored object rather than restoring old markers");
    d.redo();
    check(d.data.layers.size() == 2 && d.modified(), "Delete Redo removes the same group and pushes one token");
    d.undo();
    for (auto& layer : d.data.layers)
        layer.common.flags[2] = 1;
    const auto generation = d.state_generation();
    check(!d.delete_selected_layers("all") && d.data.layers.size() == 4 && d.modified() && d.can_redo() &&
              d.state_generation() == generation + 1,
          "delete-all rejection leaves one native token and retains redo without deleting layers");
    d.mark_saved({}, {});
    for (auto& layer : d.data.layers)
        layer.common.flags[2] = 0;
    check(!d.delete_selected_layers("none") && !d.modified() && d.can_redo(),
          "zero selected deletion is a clean no-op retaining redo");
    {
        retas::Document hidden(data);
        hidden.data.layers[1].common.flags[1] = 0;
        hidden.data.layers[3].common.flags[1] = 0;
        check(hidden.delete_invisible_layers("hidden") && hidden.data.layers.size() == 2 &&
                  hidden.data.layers[1].common.name == retas::ascii("2"),
              "delete-invisible derives candidates from visibility independently of selection markers");
        hidden.undo();
        check(hidden.data.layers.size() == 4 && hidden.data.current_layer == 3 &&
                  hidden.data.layers[1].common.flags[1] && hidden.data.layers[3].common.flags[1],
              "hidden-layer Undo reveals restored original objects");
        for (auto& layer : hidden.data.layers)
            layer.common.flags[1] = 0;
        hidden.mark_saved({}, {});
        check(!hidden.delete_invisible_layers("all hidden") && hidden.modified() && hidden.can_redo(),
              "all-hidden guard leaves the same native token and retained redo");
    }
    {
        auto fdata = fixture();
        fdata.layers.push_back(fdata.layers[0]);
        fdata.layers[1].common.flags[2] = 0;
        retas::Document f(fdata);
        f.data.active_plane()->raster->set_pixel(2, 2, red);
        f.set_region_selection(retas::full_selection(8, 8));
        f.begin_floating_selection_move("capture");
        f.move_floating_selection(1, 0);
        f.delete_selected_layers("delete");
        check(!f.has_floating_selection() && f.data.layers.size() == 1,
              "native deletion settles pending pixels before detaching their source");
        f.undo();
        check(!f.has_floating_selection() && f.data.layers[0].planes[0].raster->pixel(3, 2) == red,
              "first Undo restores the settled deleted object");
        f.undo();
        check(f.has_floating_selection() && !f.data.layers[0].planes[0].raster->pixel(3, 2).a,
              "second Undo independently reverses deletion preflight writeback");
        f.redo();
        f.redo();
        check(f.data.layers.size() == 1 && !f.has_floating_selection(),
              "redo repeats settlement before deletion in two steps");
    }
    {
        retas::Document one(fixture());
        one.data.active_plane()->raster->set_pixel(2, 2, red);
        one.set_region_selection(retas::full_selection(8, 8));
        one.begin_floating_selection_move("capture");
        const auto pending = one.floating_selection();
        check(!one.delete_selected_layers("last") && one.floating_selection() == pending,
              "one-layer guard runs before floating settlement");
    }
}
void layer_property_history() {
    for (int mask = 1; mask < 8; ++mask) {
        retas::Document d(fixture());
        const auto before = d.layer_properties(0);
        auto changed = before;
        if (mask & 1)
            changed.name = retas::ascii("Renamed");
        if (mask & 2)
            changed.opacity = 37;
        if (mask & 4)
            changed.opacity_mode = 2;
        check(d.set_layer_properties(0, changed, "properties") && d.layer_properties(0) == changed && d.modified(),
              "property dialog applies all changed fields");
        d.undo();
        auto undone = changed;
        if (mask & 4)
            undone.opacity_mode = before.opacity_mode;
        else if (mask & 2)
            undone.opacity = before.opacity;
        else
            undone.name = before.name;
        check(d.layer_properties(0) == undone && !d.can_undo() && d.modified(),
              "one native property item undoes only the last changed field and leaves its document token");
        const auto generation = d.state_generation();
        check(!d.set_layer_properties(0, undone, "equal") && d.can_redo() && d.state_generation() == generation,
              "equal properties do not discard redo or publish history");
        d.mark_saved({}, {});
        d.redo();
        check(d.layer_properties(0) == changed && !d.modified(),
              "property redo after Save changes fields without pushing another token");
        d.undo();
        check(d.layer_properties(0) == undone && !d.modified(), "property undo after Save also stays clean");
    }
    {
        retas::Document d(fixture());
        d.data.active_plane()->raster->set_pixel(2, 2, red);
        d.set_region_selection(retas::full_selection(8, 8));
        d.begin_floating_selection_move("capture");
        const auto payload = d.floating_selection();
        const auto selection = d.region_selection;
        auto changed = d.layer_properties(0);
        changed.name = retas::ascii("Renamed");
        d.set_layer_properties(0, changed, "rename");
        d.order_layers({0}, "order");
        d.undo();
        d.undo();
        check(d.floating_selection() == payload && d.region_selection == selection &&
                  !d.data.active_plane()->raster->pixel(2, 2).a,
              "property and order undo keep pending immutable content, cut pixels and selection");
        d.redo();
        check(d.layer_properties(0) == changed && d.floating_selection() == payload,
              "rename redo restores the name without settling the floater");
    }
    for (bool floating : {false, true}) {
        retas::Document d(fixture());
        d.data.active_plane()->raster->set_pixel(2, 2, red);
        if (floating) {
            d.set_region_selection(retas::full_selection(8, 8));
            d.begin_floating_selection_move("capture");
        } else
            d.transact(
                "pixel", [](auto& data) { data.active_plane()->raster->set_pixel(2, 2, blue); },
                retas::HistorySelection::PreserveCurrent);
        auto changed = d.layer_properties(0);
        changed.name = retas::ascii("later name");
        changed.opacity = 37;
        changed.opacity_mode = 2;
        d.set_layer_properties(0, changed, "properties");
        d.undo();
        changed.opacity_mode = 1;
        d.undo();
        check(d.layer_properties(0) == changed && d.data.active_plane()->raster->pixel(2, 2) == red,
              "older pixel or capture Undo cannot undo earlier fields omitted by the property item's last binding");
        d.redo();
        check(d.layer_properties(0) == changed, "pixel or capture Redo also retains current element properties");
        d.redo();
        changed.opacity_mode = 2;
        check(d.layer_properties(0) == changed, "later property Redo still swaps only its saved mode");
    }
    for (bool save_before : {false, true}) {
        retas::Document d(fixture());
        d.insert_layer(1, d.data.layers[0], "add");
        if (save_before)
            d.mark_saved({}, {});
        auto changed = d.layer_properties(1);
        changed.name = retas::ascii("Renamed");
        d.set_layer_properties(1, changed, "rename");
        d.undo();
        d.undo();
        check(d.modified() != save_before, "property token shares bounded document counter with Add undo");
    }
    for (bool plane : {false, true}) {
        retas::Document d(fixture());
        d.insert_layer(1, d.data.layers[0], "add");
        d.set_visibility(1, plane ? std::optional<std::size_t>(0) : std::nullopt, false, true);
        d.undo();
        check(!d.modified(), "dirty visibility on detached Add object does not dirty the live document");
        d.mark_saved({}, {});
        d.redo();
        check(plane ? d.data.layers[1].planes[0].visibility_modified : d.data.layers[1].visibility_modified,
              "save while detached preserves that object's visibility dirty state");
        d.mark_saved({}, {});
        check(!d.modified() && !d.data.layers[1].visibility_modified && !d.data.layers[1].planes[0].visibility_modified,
              "save clears the live tree's visibility contributions");
    }
    {
        retas::Document d(fixture());
        const auto before = d.layer_properties(0);
        auto invalid = before;
        invalid.opacity = 101;
        bool rejected = false;
        try {
            d.set_layer_properties(0, invalid, "invalid");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && d.layer_properties(0) == before && !d.can_undo() && !d.modified(),
              "invalid changed opacity cannot mutate properties or history");
        d.transact(
            "pixel", [](auto& data) { data.active_plane()->raster->set_pixel(0, 0, red); },
            retas::HistorySelection::PreserveCurrent);
        d.set_visibility(0, {}, false, true);
        d.mark_saved({}, {});
        d.undo();
        check(!d.data.layers[0].visibility_modified && !d.data.layers[0].common.flags[1],
              "pixel replay preserves saved visibility ownership instead of restoring a historical dirty flag");
    }
}
void finalization_history() {
    auto data = fixture();
    data.active_plane()->raster->set_pixel(2, 2, red);
    retas::Document document(data);
    document.set_history_limit(100);
    document.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}, {}, {8, 8}));
    document.begin_floating_selection_move("capture");
    document.move_floating_selection(2, 1);
    const auto selection = document.region_selection;
    const auto content = document.floating_selection()->layers;
    const auto selection_generation = document.region_selection_generation();
    document.finalize_floating_selection();
    check(!document.has_floating_selection() && document.region_selection == selection &&
              document.region_selection_generation() == selection_generation &&
              document.data.active_plane()->raster->pixel(4, 3) == red,
          "ordinary mode1 writeback leaves selection and its generation unchanged");
    document.undo();
    check(document.has_floating_selection() && document.floating_selection()->layers->size() == content->size() &&
              document.floating_selection()->layers->front().planes[0].raster->same_pixels(
                  *content->front().planes[0].raster) &&
              document.floating_selection()->same_document_source &&
              document.floating_selection()->capture_frame == retas::Rect{} &&
              !document.data.active_plane()->raster->pixel(4, 3).a,
          "mode1 undo restores the sticky-provenance floating history subset before restoring destination pixels");
    document.redo();
    check(!document.has_floating_selection() && document.data.active_plane()->raster->pixel(4, 3) == red,
          "mode1 redo writes content back and clears the live payload");
    document.undo();
    document.select_region(retas::cleared_selection(), "deselect");
    check(!document.has_floating_selection() && !document.region_selection.active(),
          "selection command combines settlement and selection replacement");
    document.undo();
    check(document.has_floating_selection() &&
              retas::modal_detail::selection_same(document.region_selection, selection) &&
              !document.data.active_plane()->raster->pixel(4, 3).a,
          "one undo restores both the previous floating content and selection");
    document.redo();
    check(!document.has_floating_selection() && !document.region_selection.active(),
          "one redo repeats the whole selection-plus-materialization group");
    document.undo();
    bool called{};
    try {
        document.transact("failing edit", [&](auto& target) {
            called = true;
            check(!document.has_floating_selection(), "ordinary transaction callback starts after settlement");
            target.active_plane()->raster->set_pixel(0, 0, blue);
            throw std::runtime_error("edit failure");
        });
    } catch (const std::runtime_error&) {
    }
    check(called && !document.has_floating_selection() && !document.data.active_plane()->raster->pixel(0, 0).a &&
              document.data.active_plane()->raster->pixel(4, 3) == red,
          "failed next edit rolls back its own pixels and retains the independently completed settlement");
    document.undo();
    check(document.has_floating_selection(), "settlement remains undoable after the following edit fails");
    for (int i = 0; i < 101; ++i)
        document.begin_floating_selection_move("offset");
    while (document.can_undo())
        document.undo();
    check(document.has_floating_selection(),
          "bounded history may evict creation while retaining the live payload after all offset undos");
    document.finalize_floating_selection();
    check(!document.has_floating_selection() && document.can_undo(),
          "finalizer resolves pending content even after the creation item has been evicted");
    document.undo();
    const auto directory =
        std::filesystem::temp_directory_path() /
        ("paintman-floating-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    bool failed{};
    try {
        document.save(directory / "missing" / "failed.cel");
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed && !document.has_floating_selection() && document.modified(),
          "failed file write keeps settlement and dirty state instead of restoring a pending cache");
    document.undo();
    check(document.has_floating_selection(), "failed-save settlement still has a working mode1 undo");
    std::filesystem::create_directory(directory);
    const auto path = directory / "saved.cel";
    try {
        document.save(path);
        auto loaded = retas::decode_cel(retas::read_file(path));
        check(!document.has_floating_selection() && !document.modified() &&
                  loaded.active_plane()->raster->pixel(4, 3) == red,
              "successful save serializes settled content and clears the dirty latch");
        document.undo();
        check(document.has_floating_selection() && document.modified(),
              "undo after save restores pending content and marks dirty again");
    } catch (...) {
        std::filesystem::remove_all(directory);
        throw;
    }
    std::filesystem::remove_all(directory);
}

}  // namespace
int main() {
    try {
        pixel_modes();
        marker_scope();
        origins_and_tiles();
        history_subset_and_failures();
        document_history();
        sparse_capture();
        sparse_mask_capture();
        masked_move_roundtrip();
        discard_history();
        materialize_pixels();
        materialize_geometry();
        visibility_runtime();
        generated_selection();
        preview_admission();
        inserted_layers();
        stable_group_order();
        ordered_sources();
        deleted_planes();
        copied_planes();
        deleted_layers();
        layer_property_history();
        finalization_history();
        std::cout << checks << " floating contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
