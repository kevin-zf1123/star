#include "retas/layer_move.hpp"
#include "retas/raster_stroke_session.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <array>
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
const auto color = retas::Pixel{1234, 2345, 3456, 45678};
retas::DocumentData fixture(int depth = 32) {
    auto data = retas::make_document(100, 80, depth);
    data.layers[0].common.flags[2] = 1;
    data.layers[0].common.position = {retas::Length{3.25, 2, 96}, retas::Length{-4.5, 1, 120}};
    data.active_plane()->raster->set_pixel(10, 12, color);
    return data;
}
bool move(retas::DocumentData& data, int x, int y) {
    const auto selected = retas::selected_move_layers(data);
    return retas::move_raster_layers(data, selected, x, y);
}
void vector_movement() {
    using namespace retas;
    for (int depth : {32, 64})
        for (bool paint : {false, true}) {
            auto d =
                decode_cel(paint ? retas_test::vector_paint_fixture(depth) : retas_test::vector_line_fixture(depth));
            d.base.lengths[0].value = 100;
            d.base.lengths[1].value = 80;
            d.layers[0].common.width = 100;
            d.layers[0].common.height = 80;
            d.layers[0].common.flags[2] = 1;
            const auto before = encode_cel(d);
            auto initial =
                paint ? decode_vector_paint_archive(d.layers[0]).base : decode_vector_line_archive(d.layers[0]);
            check(move(d, 10, 5), "vector layer increment reaches primitive cache expansion");
            const auto& c = d.layers[0].common;
            check(c.x == -246 && c.y == -251 && c.width == 356 && c.height == 336,
                  "vector cache padding compensates root geometry like the native offscreen");
            auto after =
                paint ? decode_vector_paint_archive(d.layers[0]).base : decode_vector_line_archive(d.layers[0]);
            check(after.vertices[0].value.x == initial.vertices[0].value.x + 4096 &&
                      after.vertices[0].value.y == initial.vertices[0].value.y + 4096,
                  "vector internal raw caches absorb the tile padding");
            check(after.vertices[0].suffix == initial.vertices[0].suffix && after.high_water == initial.high_water &&
                      d.active_plane()->common.width == 0,
                  "vector translation retains native suffixes, pool high water and zero child metadata");
            auto expected = d.layers[0].specific;
            if (paint) {
                auto wire = decode_vector_paint_archive(d.layers[0]);
                for (auto& face : wire.faces)
                    face.value.flags &= 0xffffu;
                expected = encode_vector_paint_archive(wire);
            }
            const auto live = d.layers[0].specific;
            const auto reopened = decode_cel(encode_cel(d));
            check(
                reopened.layers[0].specific == expected && d.layers[0].specific == live,
                "translated vector geometry and suffixes survive reopen with canonical Face flag mask and immutable live payload");
            auto right = decode_cel(before);
            const auto payload = right.layers[0].specific;
            move(right, -1, -1);
            check(right.layers[0].specific == payload && right.layers[0].common.width == 102 &&
                      right.layers[0].common.height == 82,
                  "right and bottom vector expansion keeps raw graph coordinates unchanged");
        }
}
void compensated_move_history() {
    using namespace retas;
    auto data = decode_cel(retas_test::vector_line_fixture());
    data.base.lengths[0].value = 600;
    data.base.lengths[1].value = 80;
    auto& layer = data.layers[0];
    layer.common.width = 600;
    layer.common.height = 80;
    layer.common.flags[2] = 1;
    Document d(data);
    check(move(d.data, 10, 0), "first vector move expands its cache");
    auto before = d.data;
    check(move(d.data, 256, 0) && d.data.layers[0].common.x == before.layers[0].common.x &&
              d.data.layers[0].specific != before.layers[0].specific,
          "second expansion compensates XY while changing raw geometry");
    d.commit_layer_move(DocumentData(before), {}, "Compensated vector move", false);
    d.vector_indication_active = true;
    d.undo();
    check(!d.vector_indication_active && d.data.layers[0].common.width == before.layers[0].common.width,
          "compensated vector movement Undo refreshes current cleared selection");
    d.vector_indication_active = true;
    d.redo();
    check(!d.vector_indication_active && d.data.layers[0].common.width > before.layers[0].common.width,
          "compensated vector movement Redo refreshes after restoring content");
}
void vector_materials_and_temporary() {
    using namespace retas;
    for (unsigned kind : {2u, 4u}) {
        auto d = decode_cel(retas_test::vector_paint_fixture(64, 0x21200000, 0, 0, kind,
                                                             kind == 2 ? retas_test::vector_gradient_leaf()
                                                                       : retas_test::vector_texture_leaf(64),
                                                             retas_test::vector_material_nodes()));
        d.base.lengths[0].value = 100;
        d.base.lengths[1].value = 80;
        auto& owner = d.layers[0];
        owner.common.width = 100;
        owner.common.height = 80;
        owner.common.flags[2] = 1;
        const auto before = decode_vector_paint_archive(owner);
        check(move(d, 10, 5), "material vector owner moves through native cache expansion");
        const auto after = decode_vector_paint_archive(owner);
        if (kind == 2) {
            const auto old = decode_vector_gradation(before.gradations[0].value),
                       now = decode_vector_gradation(after.gradations[0].value);
            check(now.start_x == old.start_x + 4096 && now.start_y == old.start_y + 4096 &&
                      now.end_x == old.end_x + 4096 && now.end_y == old.end_y + 4096 &&
                      now.minor_ratio_bits == old.minor_ratio_bits && now.faces == old.faces &&
                      now.flags == old.flags && now.suffix == old.suffix,
                  "LYMV translates gradient endpoints while retaining raw NaN ratio flags backlinks and suffix");
        } else {
            const auto old = decode_vector_texture(before.textures[0].value),
                       now = decode_vector_texture(after.textures[0].value);
            check(now.origin_x == old.origin_x + 4096 && now.origin_y == old.origin_y + 4096 &&
                      now.offscreen == old.offscreen && now.scale_x_bits == old.scale_x_bits &&
                      now.scale_y_bits == old.scale_y_bits && now.rotation_bits == old.rotation_bits &&
                      now.faces == old.faces && now.suffix == old.suffix,
                  "LYMV texture translation retains embedded offscreen bytes and transform bits");
        }
        check(std::ranges::equal(after.gradnodes, before.gradnodes,
                                 [](const auto& a, const auto& b) {
                                     return a.index == b.index && a.value == b.value && a.suffix == b.suffix;
                                 }) &&
                  std::ranges::equal(after.faces, before.faces,
                                     [](const auto& a, const auto& b) {
                                         return a.index == b.index && a.value.region == b.value.region &&
                                                a.value.flags == b.value.flags && a.value.color == b.value.color &&
                                                a.value.material == b.value.material && a.suffix == b.suffix;
                                     }) &&
                  after.face_high_water == before.face_high_water,
              "LYMV retains unrelated materials Faces and sparse pool high water");
    }
    for (bool shape : {false, true}) {
        auto d = decode_cel(retas_test::vector_extension_fixture(shape));
        d.base.lengths[0].value = 100;
        d.base.lengths[1].value = 80;
        auto& owner = d.layers[0];
        owner.common.width = 100;
        owner.common.height = 80;
        owner.common.flags[2] = 1;
        const auto old = owner;
        check(move(d, 10, 5), "extension vector owner participates in cached LYMV");
        if (shape) {
            const auto a = decode_vector_shape_archive(owner), b = decode_vector_shape_archive(old);
            auto expected = b.shapes;
            for (auto& r : expected) {
                r.value.x += 4096;
                r.value.y += 4096;
            }
            check(std::ranges::equal(a.shapes, expected,
                                     [](const auto& a, const auto& b) {
                                         return a.index == b.index && a.value == b.value && a.suffix == b.suffix;
                                     }),
                  "LYMV Shape changes only native origin preserving dimensions angles flags IDs and suffix");
        } else {
            const auto a = decode_vector_ruler_archive(owner), b = decode_vector_ruler_archive(old);
            auto expected = b.rulers;
            for (auto& r : expected) {
                r.value.x += 4096;
                r.value.y += 4096;
            }
            check(std::ranges::equal(a.rulers, expected,
                                     [](const auto& a, const auto& b) {
                                         return a.index == b.index && a.value == b.value && a.suffix == b.suffix;
                                     }),
                  "LYMV Ruler changes only native origin preserving lengths angles flags IDs and suffix");
        }
    }
    auto d = decode_cel(retas_test::vector_line_fixture(32, 0x20000200));
    d.base.lengths[0].value = 100;
    d.base.lengths[1].value = 80;
    d.layers[0].common.width = 100;
    d.layers[0].common.height = 80;
    d.layers[0].common.flags[2] = 1;
    auto child = fixture().layers[0].planes[0];
    child.common.resolution = 72;
    child.common.width = 50;
    child.common.height = 40;
    child.raster = Raster(50, 40, 32, 72);
    child.raster->set_pixel(10, 12, color);
    const auto stored = child.raster->pixel(10, 12);
    d.layers[0].planes.push_back(child);
    check(move(d, 10, 5), "full Temporary vector owner expands ordinary raster child after its cache");
    const auto& moved = d.layers[0];
    check(moved.common.width == 356 && moved.common.height == 336 && moved.common.x == -246 && moved.common.y == -251,
          "mixed Temporary raster child never overrides root cache correction or dimensions");
    check(moved.planes[1].raster->width == 306 && moved.planes[1].raster->height == 296 &&
              moved.planes[1].raster->pixel(266, 268) == stored,
          "Temporary raster child applies its own truncated DPI expansion and whole-tile shift");
    auto absent = decode_cel(retas_test::vector_line_fixture());
    absent.base.lengths[0].value = 100;
    absent.base.lengths[1].value = 80;
    auto& no_cache = absent.layers[0];
    no_cache.common.width = 100;
    no_cache.common.height = 80;
    no_cache.common.flags[2] = 1;
    no_cache.runtime_vector_cache_present = false;
    const auto payload = no_cache.specific;
    check(move(absent, 10, 5) && no_cache.common.x == 10 && no_cache.common.y == 5 && no_cache.common.width == 100 &&
              no_cache.common.height == 80 && no_cache.specific == payload,
          "absent native view cache moves only root origin without pool or descriptor expansion");
    auto atomic = decode_cel(retas_test::vector_line_fixture());
    atomic.layers[0].common.flags[2] = 1;
    auto bad = fixture().layers[0];
    bad.common.x = INT32_MAX;
    atomic.layers.push_back(bad);
    const auto first = atomic.layers[0];
    bool rejected{};
    try {
        move(atomic, 10, 5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && atomic.layers[0].common.x == first.common.x &&
              atomic.layers[0].common.width == first.common.width && atomic.layers[0].specific == first.specific &&
              atomic.layers[1].common.x == INT32_MAX,
          "later raster geometry overflow leaves the first prepared vector target untouched");
}
void attached_producer() {
    using namespace retas;
    auto data = fixture(64);
    BrushToolSettings settings;
    settings.width_px = 4;
    settings.sampling_on = 1;
    settings.sampling_level = 4;
    auto runtime = configure_raster_stroke(settings, RasterStrokeTargetContext{});
    RasterStrokeSession stroke(*data.active_plane()->raster, runtime, Pixel::rgba8(0, 0, 0));
    check(stroke.begin({8, 8}).handled && stroke.append({40, 8}).handled,
          "actual sampled Brush produces native temporary carriers");
    auto actual = stroke.temporary_layers();
    check(actual && actual->vector && actual->raster && !decode_vector_line_archive(*actual->vector).models.empty() &&
              !actual->raster->planes[0].raster->tiles.empty(),
          "actual producer exports a nonempty RV graph and native8-bit coverage rather than composited artwork");
    check(actual->vector->family == 0x20000200 && actual->vector->planes[1].family == 0x11240001 &&
              actual->vector->planes[1].raster->depth == 1 && actual->vector->planes[1].raster->resolution == 8 * 144 &&
              actual->raster->family == 0x10020000 && actual->raster->planes[0].raster->depth == 8,
          "actual carrier factory matches native TempLine/8xDetailLine and TempRaster8 families");
    Document owner(data);
    owner.publish_attached_temporary_layers(actual);
    const auto before = owner.data;
    const auto wire = encode_cel(before);
    const auto ids = selected_move_layers(before);
    const auto graph = decode_vector_line_archive(*actual->vector);
    check(move_layer_targets(owner, ids, 10, 5), "current-root public LYMV moves the actual sampled carriers");
    const auto moved = owner.attached_temporary_layers();
    check(moved->vector->common.x == -246 && moved->raster->common.x == -246 && moved->vector->common.width == 356 &&
              moved->raster->common.width == 356,
          "hidden native carriers move exactly once with the current root");
    check(moved->vector->planes[1].raster->width == 2848 && moved->vector->planes[1].raster->height == 2688 &&
              decode_vector_line_archive(*moved->vector).vertices[0].value.x == graph.vertices[0].value.x + 4096,
          "actual8xDetailLine expands independently while RV graph absorbs root cache padding");
    const auto& old_bits = *actual->raster->planes[0].raster;
    const auto& new_bits = *moved->raster->planes[0].raster;
    for (int x = 8; x <= 40; ++x)
        check(selection_detail::raw_pixel(new_bits, x + 256, 8 + 256) == selection_detail::raw_pixel(old_bits, x, 8),
              "TempRaster move retains exact native coverage bytes and sparse backing");
    owner.commit_layer_move(DocumentData(before), actual, "Move actual Temp pair");
    const auto after = encode_cel(owner.data);
    owner.undo();
    check(encode_cel(owner.data) == wire && owner.attached_temporary_layers() == actual,
          "one Undo exchanges primary artwork and actual pair together");
    owner.redo();
    check(encode_cel(owner.data) == after && owner.attached_temporary_layers() == moved,
          "one Redo restores the same prepared pair identity");
    Document reopened(decode_cel(after));
    check(!reopened.attached_temporary_layers() && reopened.data.layers.size() == owner.data.layers.size(),
          "CEL reopen preserves artwork without serializing native temporary carriers");
    auto offset = std::make_shared<AttachedTemporaryLayers>(*actual);
    offset->vector->common.x = 5;
    offset->raster->common.x = 5;
    Document zero(data);
    zero.publish_attached_temporary_layers(offset);
    check(move_layer_targets(zero, ids, 0, 0) && zero.data.layers[0].common.x == 0 &&
              zero.attached_temporary_layers()->vector->common.width == 356,
          "zero mapped delta still expands offset attached carriers for a selected eligible current root");
    owner.undo();
    owner.data.layers.push_back(fixture().layers[0]);
    owner.data.layers[0].common.flags[2] = 0;
    const auto saved_pair = owner.attached_temporary_layers();
    const auto generation = owner.attached_temporary_generation();
    const std::array<std::size_t, 1> other{1};
    check(move_layer_targets(owner, other, 1, 0) && owner.attached_temporary_layers() == saved_pair &&
              owner.attached_temporary_generation() == generation,
          "moving a selected noncurrent root leaves the native attached pair untouched");
    Document adopted(fixture());
    adopted.adopt_current_runtime(owner);
    check(adopted.attached_temporary_layers() == saved_pair, "runtime adoption retains native carrier ownership");
    Document empty(fixture());
    adopted.swap_runtime(empty);
    check(!adopted.attached_temporary_layers() && empty.attached_temporary_layers() == saved_pair,
          "runtime swap exchanges carriers and their generation");
    auto bad = std::make_shared<AttachedTemporaryLayers>(*actual);
    bad->raster->planes[0].common.resolution = 72;
    Document atomic(data);
    atomic.publish_attached_temporary_layers(bad);
    bool rejected{};
    try {
        move_layer_targets(atomic, ids, 10, 5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && encode_cel(atomic.data) == wire && atomic.attached_temporary_layers() == bad,
          "invalid later attached raster leaves primary and prepared vector unpublished");
    stroke.cancel();
    check(!stroke.temporary_layers(), "cancelled source producer cannot export stale nonempty carriers");
}
void movement() {
    for (int depth : {32, 64}) {
        auto data = fixture(depth);
        const auto bytes = data.active_plane()->raster->tiles.begin()->second;
        const auto pixel = data.active_plane()->raster->pixel(10, 12);
        check(move(data, 10, 5), "positive pointer delta moves an eligible layer");
        const auto& layer = data.layers[0];
        const auto& raster = *data.active_plane()->raster;
        check(layer.common.x == -246 && layer.common.y == -251 && layer.common.width == 356 &&
                  layer.common.height == 336,
              "left/top page deficit expands whole tiles and compensates outer origin");
        check(raster.tiles.size() == 1 && raster.tiles.at({1, 1}) == bytes && raster.pixel(266, 268) == pixel,
              "expansion relocates sparse tile descriptors without copying or changing pixels");
        check(data.composite_pixel(20, 17).a != 0, "origin compensation preserves the requested visible displacement");
        check(layer.common.position[0].value == 3.25 && layer.common.position[1].value == -4.5 &&
                  data.active_plane()->common.x == 0,
              "ordinary layer movement does not rewrite Length positions or plane origins");
        auto reopened = retas::decode_cel(retas::encode_cel(data));
        check(reopened.layers[0].common.x == -246 && reopened.active_plane()->raster->pixel(266, 268) == pixel &&
                  reopened.active_plane()->common.width == 356,
              "native save/reopen retains compensated layer and expanded raster geometry");
        check(!move(data, 0, 0), "zero increment with existing page coverage changes nothing");
    }
    auto right = fixture();
    const auto backing = right.active_plane()->raster->tiles.at({0, 0});
    check(move(right, -1, -1) && right.layers[0].common.x == -1 && right.layers[0].common.y == -1 &&
              right.active_plane()->raster->width == 102 && right.active_plane()->raster->height == 82,
          "right/bottom deficits include one extra pixel but do not round logical dimensions to tiles");
    check(right.active_plane()->raster->tiles.at({0, 0}) == backing && right.active_plane()->raster->tiles.size() == 1,
          "expansion inside existing edge tiles leaves backing bytes intact");
    auto far = fixture();
    check(move(far, 200, 0) && far.layers[0].common.x == 200 && far.layers[0].common.width == 201 &&
              far.layers[0].common.height == 161,
          "disjoint proposed layer rectangle uses the host zero-initialized intersection on both axes");
    for (int delta : {255, 256}) {
        auto data = fixture();
        data.base.lengths[0].value = 1000;
        data.base.lengths[1].value = 80;
        move(data, delta, 0);
        const int pad = delta == 255 ? 256 : 512;
        check(data.layers[0].common.x == delta - pad && data.active_plane()->raster->tiles.contains({pad / 256, 0}),
              "positive deficit plus one crosses the 256-pixel left-pad threshold exactly");
    }
    auto latent = fixture(64);
    auto& raster = *latent.active_plane()->raster;
    raster.width = 256;
    raster.set_pixel(100, 12, color);
    raster.width = 100;
    const auto latent_backing = raster.tiles.at({0, 0});
    move(latent, -1, 0);
    check(latent.active_plane()->raster->tiles.at({0, 0}) == latent_backing &&
              latent.active_plane()->raster->pixel(100, 12) == color,
          "newly visible edge-tile tails retain latent bytes rather than being cleared");
    auto covered = retas::make_document(100, 80);
    auto& covered_layer = covered.layers[0];
    covered_layer.common.x = -10;
    covered_layer.common.y = -10;
    covered_layer.common.width = 120;
    covered_layer.common.height = 100;
    covered_layer.common.flags[2] = 1;
    auto& covered_plane = covered_layer.planes[0];
    covered_plane.common.width = 120;
    covered_plane.common.height = 100;
    covered_plane.raster = retas::Raster(120, 100);
    covered_plane.raster->set_pixel(10, 12, retas::Pixel::rgba8(20, 30, 40));
    covered = retas::decode_cel(retas::encode_cel(covered));
    const auto native_payload = covered.active_plane()->specific;
    const auto* payload_address = covered.active_plane()->specific.data();
    check(move(covered, 1, 2) && covered.layers[0].common.x == -9 && covered.layers[0].common.y == -8,
          "already covering layer takes the raw nonzero origin-translation path");
    check(!covered.active_plane()->pixels_changed && covered.active_plane()->specific == native_payload &&
              covered.active_plane()->specific.data() == payload_address &&
              covered.active_plane()->raster->width == 120,
          "fast translation preserves the loaded native plane payload and avoids raster rewrites");
    check(move(covered, 20, 0) && covered.active_plane()->pixels_changed,
          "expansion promotes a loaded unchanged plane to native raster serialization");
    const auto expanded_reopen = retas::decode_cel(retas::encode_cel(covered));
    check(expanded_reopen.active_plane()->raster->width == 376 && expanded_reopen.layers[0].common.x == -245,
          "saved expanded plane cannot accidentally reuse its old-size native payload");
}
void targets_and_atomicity() {
    auto data = fixture();
    data.layers.push_back(data.layers[0]);
    data.layers[1].common.flags[0] = 1;
    data.layers.push_back(data.layers[0]);
    data.layers[2].common.flags[1] = 0;
    check(retas::selected_move_layers(data) == std::vector<std::size_t>({0, 1, 2}),
          "history selection retains hidden and inhibited participants");
    check(move(data, 3, 0) && data.layers[0].common.x == -253 && data.layers[1].common.x == 0 &&
              data.layers[2].common.x == 0,
          "only the visible uninhibited subset moves");
    auto invalid = fixture();
    invalid.layers.push_back(invalid.layers[0]);
    invalid.layers[1].family = 0x22100000;
    const auto before = retas::encode_cel(invalid);
    bool rejected{};
    try {
        move(invalid, 1, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && retas::encode_cel(invalid) == before,
          "unsupported second target rolls back the entire prepared group");
    auto huge = fixture();
    const auto original = retas::encode_cel(huge);
    rejected = false;
    try {
        move(huge, std::numeric_limits<int>::max(), 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && retas::encode_cel(huge) == original,
          "unrepresentable outer origin leaves the document unchanged");
    rejected = false;
    try {
        move(huge, std::numeric_limits<int>::max() - 150, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && retas::encode_cel(huge) == original,
          "post-expansion layer edges remain representable as native integer rectangles");
    const std::array<std::size_t, 2> duplicate{0, 0};
    rejected = false;
    try {
        retas::move_raster_layers(huge, duplicate, 1, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && retas::encode_cel(huge) == original, "duplicate targets are rejected atomically");
    auto inactive = fixture();
    inactive.layers[0].common.flags[2] = 0;
    check(!move(inactive, 1, 1) && inactive.layers[0].common.x == 0,
          "empty selection cannot move the current layer implicitly");
    retas::Document document(fixture());
    auto baseline = document.data;
    move(document.data, 2, 3);
    move(document.data, -1, 4);
    document.commit(std::move(baseline), "图层移动");
    const auto final = retas::encode_cel(document.data);
    document.undo();
    check(document.data.layers[0].common.x == 0 && document.data.active_plane()->raster->width == 100 &&
              !document.modified(),
          "one pre-move snapshot restores the origin, expanded dimensions and dirty state");
    document.redo();
    check(retas::encode_cel(document.data) == final, "redo restores the complete translated state");
}
void multiple_planes() {
    auto data = fixture(64);
    auto& layer = data.layers[0];
    auto second = layer.planes[0];
    second.raster = retas::Raster(800, 640, 64, 1152);
    second.common.width = 800;
    second.common.height = 640;
    second.common.resolution = 1152;
    second.family = 0x11210001;
    second.raster->set_pixel(80, 96, color);
    layer.planes.push_back(second);
    move(data, 1, 0);
    check(layer.common.x == -31 && layer.common.width == 132 && layer.common.height == 80,
          "last raster child owns correction and eightfold-family layer dimensions");
    check(layer.planes[0].raster->width == 356 && layer.planes[1].raster->width == 1056 &&
              layer.planes[1].raster->pixel(336, 96) == color,
          "each plane expands independently in its own resolution");
    auto partial = fixture();
    partial.layers[0].planes.push_back(partial.layers[0].planes[0]);
    partial.layers[0].planes[0].raster = retas::Raster(50, 40);
    partial.layers[0].planes[0].common.width = 50;
    partial.layers[0].planes[0].common.height = 40;
    partial.layers[0].common.width = 50;
    partial.layers[0].common.height = 40;
    check(move(partial, 0, 0) && partial.layers[0].planes[0].raster->width == 101,
          "zero mapped delta can still expand a layer that did not already cover the page");
    auto tiny = retas::make_document(1, 1);
    tiny.layers[0].common.flags[2] = 1;
    tiny.active_plane()->family = 0x11210001;
    const auto tiny_before = retas::encode_cel(tiny);
    bool rejected{};
    try {
        move(tiny, -1, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && retas::encode_cel(tiny) == tiny_before,
          "eightfold-family division cannot publish a zero-sized layer");
}
void low_depth_and_allocation() {
    for (int depth : {1, 2, 8, 16, 24}) {
        auto data = retas::make_document(100, 80, depth);
        data.layers[0].common.flags[2] = 1;
        auto& raster = *data.active_plane()->raster;
        auto tile = std::make_shared<retas::Bytes>(raster.tile_bytes(), 0x5a);
        raster.tiles[{0, 0}] = tile;
        check(move(data, 1, 1) && data.active_plane()->raster->tiles.at({1, 1}) == tile,
              "all low-depth AllocateRect classes preserve raw backing without pixel conversion");
        const auto reopened = retas::decode_cel(retas::encode_cel(data));
        check(reopened.active_plane()->raster->depth == depth &&
                  *reopened.active_plane()->raster->tiles.at({1, 1}) == *tile,
              "low-depth expanded geometry and raw bit layout survive native save/reopen");
    }
    int failures{};
    bool completed{};
    for (long allocation = 0; allocation < 80; ++allocation) {
        auto data = fixture();
        data.layers.push_back(data.layers[0]);
        const auto original = retas::encode_cel(data);
        const std::array<std::size_t, 2> targets{0, 1};
        try {
            fail_after = allocation;
            retas::move_raster_layers(data, targets, 10, 5);
            fail_after = -1;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(retas::encode_cel(data) == original, "allocation failure cannot publish a partial layer group");
            continue;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        completed = true;
        check(failures > 0 && data.layers[0].common.x == -246 && data.layers[1].common.x == -246,
              "successful final allocation attempt publishes both layers together");
        break;
    }
    check(completed, "allocation sweep reaches the successful operation");
}
void page_rounding() {
    for (const auto length :
         std::array<retas::Length, 6>{retas::Length{50.25, 0, 72}, retas::Length{100.5 * 2.54 / 144, 1, 144},
                                      retas::Length{100.5 * 25.4 / 144, 2, 144}, retas::Length{100.5 / 144, 3, 144},
                                      retas::Length{50.25, 5, 144}, retas::Length{100.5 * 101.6 / 144, 6, 144}}) {
        auto data = retas::make_document(101, 80);
        data.layers[0].common.flags[2] = 1;
        data.base.lengths[0] = length;
        check(data.base.width() == 100 && data.composite().width == 100,
              "document and compositor use native half-tie rounding for pixel and physical units");
        check(move(data, -1, 0) && data.layers[0].common.x == -1 && data.active_plane()->raster->width == 101,
              "layer movement uses the same rounded page width as rendering");
    }
    for (const auto length : {retas::Length{-0.9999, 0, 144}, retas::Length{-0.9999 / 144, 3, 144}}) {
        auto invalid = retas::make_document(1, 1);
        invalid.base.lengths[0] = length;
        bool rejected{};
        try {
            (void)invalid.base.width();
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "negative physical lengths cannot exploit legacy rounding to become positive dimensions");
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
    if (auto* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* memory) noexcept {
    std::free(memory);
}
void operator delete[](void* memory) noexcept {
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}
int main() {
    try {
        vector_movement();
        compensated_move_history();
        vector_materials_and_temporary();
        attached_producer();
        movement();
        targets_and_atomicity();
        multiple_planes();
        low_depth_and_allocation();
        page_rounding();
        std::cout << checks << " layer-move core checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
