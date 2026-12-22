#include "retas/capacity.hpp"
#include "retas/clipboard.hpp"
#include "retas/operations.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
int checks{};
long fail_after = -1;
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
const retas::Pixel precise{0x1234, 0x4567, 0x89ab, 0xabcd};
retas::FloatingSelection exported(int depth = 64) {
    auto data = retas::make_document(8, 6, depth);
    auto& layer = data.layers[0];
    layer.common.x = 2;
    layer.common.y = 3;
    layer.common.name = retas::ascii("Original layer");
    layer.common.flags[2] = -7;
    auto& plane = layer.planes[0];
    plane.common.name = retas::ascii("Original plane");
    plane.common.x = 91;
    plane.common.y = -37;
    plane.common.flags[2] = 3;
    plane.raster->set_pixel(2, 2, depth == 64 ? precise : retas::Pixel::rgba8(12, 45, 89, 171));
    retas::FloatingSelection result;
    result.kind = retas::FloatingKind::General;
    result.layers = std::make_shared<const std::vector<retas::Layer>>(std::move(data.layers));
    result.sources =
        std::make_shared<const std::vector<retas::FloatingSource>>(std::vector<retas::FloatingSource>{{999, {777}}});
    result.same_document_source = true;
    result.delta = {9, -7};
    result.capture_frame = {3, 4, 4, 3};
    result.tight_bounds = {4, 5, 1, 1};
    return result;
}
retas::Bytes pixels(const retas::FloatingSelection& value) {
    return retas::encode_offscreen(*value.layers->front().planes[0].raster);
}
void positioning_and_precision() {
    for (int depth : {32, 64}) {
        const auto target = retas::make_document(16, 12, 32);
        const auto source = exported(depth);
        const auto target_before = retas::encode_cel(target), source_before = pixels(source);
        const auto imported = retas::prepare_plain_paste(target, source);
        const auto& live = *imported.floating;
        check(
            !live.same_document_source && !live.sources && !live.target && live.kind == retas::FloatingKind::General &&
                live.delta == std::array<int, 2>{},
            "cross-document import discards exported source indices and live delta without manufacturing local membership");
        check(live.capture_frame == source.capture_frame && live.tight_bounds == source.tight_bounds &&
                  live.layers->front().common.x == 2 && live.layers->front().common.y == 3,
              "source frame inside the target page preserves both distinct frames and layer origin");
        check(imported.selection.state == retas::SelectionLayerState::Rectangle &&
                  imported.selection.bounds == source.capture_frame &&
                  imported.selection.origin == std::array<int, 2>{} &&
                  imported.selection.carrier_size == std::array<int, 2>{16, 12},
              "default plain paste creates a full source-frame rectangle rather than an alpha-tight selection");
        check(live.layers != source.layers && pixels(live) == source_before &&
                  live.layers->front().planes[0].raster->depth == depth,
              "import clones metadata while preserving exact source depth, alpha and raster bytes");
        check(retas::encode_cel(target) == target_before && pixels(source) == source_before &&
                  source.delta == std::array<int, 2>{9, -7},
              "import preparation changes neither target nor exported payload");
        auto moved = live;
        moved.delta = {4, -2};
        auto layers = retas::prepare_pasted_layers(target, moved);
        check(layers.size() == 1 && layers[0].common.x == 6 && layers[0].common.y == 1 &&
                  layers[0].planes[0].common.x == 91 && layers[0].planes[0].common.y == -37,
              "finalization applies live delta to owning layers while retaining child metadata origins");
        check(layers[0].common.name == source.layers->front().common.name &&
                  layers[0].common.flags == source.layers->front().common.flags &&
                  layers[0].planes[0].common.name == source.layers->front().planes[0].common.name &&
                  layers[0].planes[0].common.flags == source.layers->front().planes[0].common.flags,
              "prepared appended layers preserve names and flags without inventing target activation");
        auto completed = target;
        completed.layers.insert(completed.layers.end(), layers.begin(), layers.end());
        const auto loaded = retas::decode_cel(retas::encode_cel(completed));
        check(loaded.layers.size() == 2 && loaded.layers.back().planes[0].raster->depth == depth &&
                  retas::encode_offscreen(*loaded.layers.back().planes[0].raster) == source_before,
              "appended ordinary layers survive CEL serialization without 64-bit or alpha quantization");
        layers[0].planes[0].raster->set_pixel(2, 2, {});
        check(pixels(live) == source_before && pixels(source) == source_before,
              "editing a prepared target layer cannot mutate either immutable clipboard payload");
    }
    auto target = retas::make_document(16, 12);
    auto source = exported();
    source.capture_frame = {-3, 4, 4, 3};
    source.tight_bounds = {-2, 5, 1, 1};
    auto imported = retas::prepare_plain_paste(target, source);
    check(imported.floating->capture_frame == retas::Rect{0, 0, 4, 3} &&
              imported.floating->tight_bounds == retas::Rect{1, 1, 1, 1} &&
              imported.floating->layers->front().common.x == 5 && imported.floating->layers->front().common.y == -1,
          "any out-of-page frame rebases both axes and both frames by negative source-frame top-left");
    source = exported();
    source.capture_frame = {3, 4, 20, 15};
    source.tight_bounds = {4, 5, 1, 1};
    imported = retas::prepare_plain_paste(target, source);
    check(
        imported.floating->capture_frame == retas::Rect{0, 0, 20, 15} &&
            imported.selection.carrier_size == std::array<int, 2>{16, 12} &&
            imported.selection.bounds == retas::Rect{0, 0, 20, 15} &&
            imported.floating->layers->front().common.x == -1 && imported.floating->layers->front().common.y == -1,
        "oversized paste retains complete source bounds and artwork while the selection carrier remains target-page-sized");
    retas::Document selected_target(target);
    selected_target.set_region_selection(imported.selection);
    retas::Raster larger_probe(24, 20, 32, target.base.dpi);
    const auto coverage = retas::raster_selection(selected_target, target.layers[0], larger_probe,
                                                  retas::RasterSelectionSource::BackingSurface);
    check(coverage && coverage->bounds() == retas::Rect{0, 0, 16, 12} && coverage->contains(15, 11) &&
              !coverage->contains(16, 11) && !coverage->contains(15, 12) &&
              imported.selection.contains_document(19, 14),
          "oversized paste keeps stored rectangle hit bounds distinct from physically clipped backing coverage");
    auto moved = retas::move_selection(imported.selection, 16, 12, 1, 0);
    moved.state = retas::SelectionLayerState::Mask;
    check(
        moved.mask && moved.document_bounds() == retas::Rect{1, 0, 20, 15} && moved.contains_document(16, 11) &&
            !moved.contains_document(17, 11) && !moved.contains_document(15, 12),
        "moving oversized paste materializes only original carrier bits and never invents backing for outsize stored bounds");
    source = exported();
    source.tight_bounds = {};
    imported = retas::prepare_plain_paste(target, source);
    check(imported.floating->tight_bounds == retas::Rect{} && imported.floating->capture_frame == source.capture_frame,
          "empty tight bounds are not silently replaced with the capture frame");
    target.layers.clear();
    target.current_layer = -1;
    imported = retas::prepare_plain_paste(target, exported());
    retas::validate_foreign_floating(target, *imported.floating);
    check(retas::prepare_pasted_layers(target, *imported.floating).size() == 1,
          "foreign import and finalization do not require any current target layer or plane");
    source = exported();
    auto group = std::make_shared<std::vector<retas::Layer>>(*source.layers);
    group->push_back(group->front());
    group->back().common.name = retas::ascii("Second layer");
    source.layers = group;
    imported = retas::prepare_plain_paste(target, source);
    const auto appended = retas::prepare_pasted_layers(target, *imported.floating);
    check(appended.size() == 2 && appended[0].common.name == retas::ascii("Original layer") &&
              appended[1].common.name == retas::ascii("Second layer"),
          "prepared appended layer list retains the imported payload order");
}
template <class Mutation> void rejects(Mutation mutation) {
    auto target = retas::make_document(16, 12);
    auto source = exported();
    mutation(target, source);
    const auto target_before = retas::encode_cel(target);
    const auto source_before = pixels(source);
    bool rejected = false;
    try {
        retas::prepare_plain_paste(target, source);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && retas::encode_cel(target) == target_before && pixels(source) == source_before,
          "unsupported import fails without changing target or source data");
}
void failure_boundaries() {
    {
        auto target = retas::make_document(16, 12);
        auto source = exported();
        source.kind = retas::FloatingKind::PaintMono;
        const auto imported = retas::prepare_plain_paste(target, source);
        check(imported.floating->kind == retas::FloatingKind::General && pixels(*imported.floating) == pixels(source),
              "plain import recalculates PaintMono provenance in receiver and preserves typed pixels");
    }
    rejects([](auto&, auto& source) { source.target = retas::FloatingTarget{0, 0}; });
    rejects([](auto&, auto& source) { source.capture_frame = {}; });
    rejects([](auto&, auto& source) { source.capture_frame = {std::numeric_limits<int>::max(), 0, 2, 1}; });
    rejects([](auto&, auto& source) {
        source.capture_frame = {-3, 4, 4, 3};
        auto layers = std::make_shared<std::vector<retas::Layer>>(*source.layers);
        layers->front().common.x = std::numeric_limits<int>::max() - 8;
        source.layers = layers;
    });
    {
        auto target = retas::make_document(1, 100000);
        auto source = exported();
        source.capture_frame = {0, 0, 100000, 1};
        // The helper is sparse. Its union can exceed 32-bit area even
        // though the individual strips and sixteenth-pixel extents fit.
        auto pasted = retas::prepare_plain_paste(target, source);
        retas::validate_foreign_floating(target, *pasted.floating);
        check(pasted.floating->capture_frame == source.capture_frame && pixels(*pasted.floating) == pixels(source),
              "large sparse union damaged the payload");
    }
    rejects([](auto&, auto& source) { source.capture_frame = {0, 0, retas::capacity::extent + 1, 1}; });
    for (bool horizontal : {true, false}) {
        const auto target = retas::make_document(16, 12);
        auto foreign = exported();
        foreign.sources.reset();
        foreign.same_document_source = false;
        foreign.delta = {};
        foreign.capture_frame = horizontal ? retas::Rect{-retas::capacity::extent, 0, 1, 1}
                                           : retas::Rect{0, -retas::capacity::extent, 1, 1};
        const auto target_before = retas::encode_cel(target), source_before = pixels(foreign);
        const auto capture = foreign.capture_frame;
        bool rejected = false;
        try {
            retas::validate_foreign_floating(target, foreign);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && retas::encode_cel(target) == target_before && pixels(foreign) == source_before &&
                  foreign.capture_frame == capture,
              "foreign admission rejects helper union beyond coordinate limits without changing target or payload");
    }
    {
        auto target = retas::make_document(16, 12, 32, 72);
        const auto source = exported();
        const auto imported = retas::prepare_plain_paste(target, source);
        check(imported.floating->layers->front().common.resolution == 72 &&
                  imported.floating->layers->front().planes[0].raster->resolution == 72 &&
                  imported.floating->layers->front().planes[0].raster->pixel(2, 2) == precise,
              "foreign import retags owner/plane DPI without changing pixel coordinates or precision");
    }
    for (int field = 0; field < 6; ++field)
        rejects([&](auto&, auto& source) {
            auto layers = std::make_shared<std::vector<retas::Layer>>(*source.layers);
            auto& layer = layers->front();
            auto& plane = layer.planes[0];
            if (field == 0)
                layer.family = 0x40001000;
            if (field == 1)
                plane.family = 0x20000200;
            if (field == 2)
                layer.opaque = true;
            if (field == 3)
                plane.common.resolution = std::numeric_limits<double>::infinity();
            if (field == 4)
                plane.raster->resolution = 72;
            if (field == 5)
                plane.opaque = true;
            source.layers = layers;
        });
    const auto target = retas::make_document(16, 12);
    const auto source = exported();
    bool rejected = false;
    const auto shrunk = retas::prepare_plain_paste(target, source, true);
    check(shrunk.floating && shrunk.selection.state == retas::SelectionLayerState::Mask &&
              shrunk.selection.bounds == retas::Rect{4, 5, 1, 1},
          "shrink-on-paste selects helper content at the translated source owner origin");
    auto imported = retas::prepare_plain_paste(target, source);
    auto moved = *imported.floating;
    moved.delta = {std::numeric_limits<int>::max(), 0};
    rejected = false;
    try {
        retas::prepare_pasted_layers(target, moved);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && moved.layers == imported.floating->layers,
          "overflowing finalization translation fails before any published layer change");
    moved = *imported.floating;
    moved.sources = source.sources;
    rejected = false;
    try {
        retas::validate_foreign_floating(target, moved);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "foreign preview admission rejects local index mappings");
    auto invalid = *imported.floating;
    auto layers = std::make_shared<std::vector<retas::Layer>>(*invalid.layers);
    layers->front().planes[0].raster->tiles.begin()->second = std::make_shared<retas::Bytes>(1);
    invalid.layers = layers;
    rejected = false;
    try {
        retas::validate_foreign_floating(target, invalid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "foreign preview validation rejects malformed tile storage");
}
void allocation_failures() {
    const auto target = retas::make_document(16, 12);
    const auto source = exported();
    const auto imported = retas::prepare_plain_paste(target, source);
    const auto target_before = retas::encode_cel(target), source_before = pixels(source);
    for (bool materialize : {false, true}) {
        int failures = 0;
        bool succeeded = false;
        for (long allocation = 0; allocation < 256; ++allocation) {
            try {
                fail_after = allocation;
                if (materialize)
                    (void)retas::prepare_pasted_layers(target, *imported.floating);
                else
                    (void)retas::prepare_plain_paste(target, source);
                fail_after = -1;
                succeeded = true;
            } catch (const std::bad_alloc&) {
                fail_after = -1;
                ++failures;
            } catch (...) {
                fail_after = -1;
                throw;
            }
            check(retas::encode_cel(target) == target_before && pixels(source) == source_before &&
                      pixels(*imported.floating) == source_before,
                  "allocation failure or success never mutates target or retained payload bytes");
            if (succeeded)
                break;
        }
        check(succeeded && failures > 0,
              "allocation fault sweep reaches successful preparation after testing real allocation failures");
    }
}
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (auto* result = std::malloc(size ? size : 1))
        return result;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* value) noexcept {
    std::free(value);
}
void operator delete[](void* value) noexcept {
    std::free(value);
}
void operator delete(void* value, std::size_t) noexcept {
    std::free(value);
}
void operator delete[](void* value, std::size_t) noexcept {
    std::free(value);
}
int main() {
    try {
        positioning_and_precision();
        failure_boundaries();
        allocation_failures();
        std::cout << checks << " clipboard core checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        fail_after = -1;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
