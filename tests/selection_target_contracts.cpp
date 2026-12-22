#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/selection_tools.hpp"
#include "retas/selection_wand.hpp"
#include "retas/floating.hpp"
#include "retas/floating_transform.hpp"
#include "retas/clipboard.hpp"
#include "retas/preview.hpp"
#include "retas/fill.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/vector_extension_archive.hpp"
#include "retas/vector_tool_selection.hpp"
#include "retas/vector_gradation.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/vector/vector_clipboard_context.hpp"
#include "../src/document/selection/selection_vector_render.hpp"
#include "../src/document/selection/selection_clipboard_target.hpp"
#include "vector_ordinary_vert_trim_fixture.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
namespace {
int checks{};
void check(bool value, const char* m) {
    ++checks;
    if (!value)
        throw std::runtime_error(m);
}
void raw(retas::Raster& r, int x, int y, std::uint64_t value) {
    auto& bytes = r.tiles[{x / 256, y / 256}];
    if (!bytes)
        bytes = std::make_shared<retas::Bytes>(r.tile_bytes(), 0);
    const auto p = std::size_t(y % 256) * 256 + x % 256;
    if (r.depth < 8) {
        const unsigned shift = 8 - r.depth - unsigned((p * r.depth) % 8), mask = ((1u << r.depth) - 1) << shift;
        (*bytes)[p * r.depth / 8] = std::uint8_t(((*bytes)[p * r.depth / 8] & ~mask) | (value << shift));
    } else
        for (int i = 0; i < r.depth / 8; ++i)
            (*bytes)[p * (r.depth / 8) + i] = std::uint8_t(value >> (8 * i));
}
std::uint64_t word(const retas::Raster& r, int x, int y) {
    const auto block = r.tiles.find({x / 256, y / 256});
    if (block == r.tiles.end())
        return 0;
    const auto& b = *block->second;
    const auto p = std::size_t(y % 256) * 256 + x % 256;
    if (r.depth < 8)
        return (b[p * r.depth / 8] >> (8 - r.depth - (p * r.depth) % 8)) & ((1u << r.depth) - 1);
    std::uint64_t v{};
    for (int i = 0; i < r.depth / 8; ++i)
        v |= std::uint64_t(b[p * (r.depth / 8) + i]) << (8 * i);
    return v;
}
void wand_depths() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto data = retas::make_document(8, 6, depth);
        auto& r = *data.active_plane()->raster;
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 8; ++x)
                raw(r, x, y,
                    x < 4 ? (depth == 1    ? 1
                             : depth == 2  ? 3
                             : depth == 8  ? 100
                             : depth == 16 ? 0x64ff
                             : depth == 24 ? 0x102030
                             : depth == 32 ? 0xff102030ull
                                           : 0xffff111122223333ull)
                          : 0);
        const auto original = retas::encode_cel(data);
        const auto result = retas::solve_selection_wand(data, {}, {1, 2}, {}, false);
        check(result.handled && result.solved && result.mask, "seven-depth Wand executes without rewriting source");
        check(result.mask->test(1, 2) && result.mask->test(6, 2) == (depth == 2 || depth == 16 || depth == 24),
              "native unsupported equality depths flood the false class, supported depths stay component-local");
        check(retas::encode_cel(data) == original, "Wand source bytes remain exact");
    }
    auto data = retas::make_document(8, 6, 8);
    auto& r = *data.active_plane()->raster;
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 8; ++x)
            raw(r, x, y, x < 4 ? 100 : 101);
    retas::SelectWandSettings s;
    s.color_margin = 1;
    const auto result = retas::solve_selection_wand(data, {}, {1, 2}, s, false);
    check(result.solved && result.mask->test(6, 2),
          "Wand native8 margin retains WORD-sized margin against byte samples");
}
void mixed_queries() {
    auto data = retas::make_document(8, 6);
    auto& p = *data.active_plane();
    p.common.resolution = 288;
    p.raster->resolution = 288;
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 8; ++x)
            p.raster->set_pixel(x, y, retas::Pixel::rgba8(x < 4 ? 10 : 200, 20, 30));
    const auto result = retas::solve_selection_wand(data, {}, {3, 1}, {}, false);
    check(result.solved && result.mask->test(6, 2) && !result.mask->test(2, 2),
          "mixed DPI scales only seed; result retains native source coordinate translation");
    retas::BinaryMask mask(8, 6);
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 8; ++x)
            mask.set(x, y);
    retas::Rect bounds{0, 0, 8, 6};
    check(retas::validate_selection_mask(data, {}, 3, bounds, mask) && mask.test(6, 2),
          "mixed DPI ShrinkType keeps carrier coordinates rather than resampling");
    auto malformed = retas::make_document(8, 6, 8);
    malformed.layers[0].common.resolution = std::numeric_limits<double>::min();
    malformed.active_plane()->common.resolution = std::numeric_limits<double>::max();
    malformed.active_plane()->raster->resolution = std::numeric_limits<double>::max();
    const auto invalid = retas::solve_selection_wand(malformed, {}, {0, 0}, {}, false);
    check(!invalid.handled && !invalid.error.empty(), "overflowing derived DPI rejects before converting a NaN seed");
    malformed.layers[0].common.resolution = malformed.base.dpi;
    malformed.active_plane()->common.resolution = 1e-300;
    malformed.active_plane()->raster->resolution = 1e-300;
    bool rejected{};
    try {
        retas::PreviewScene preview(malformed);
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, "preview rejects overflowing mapped dimensions before integer conversion");
    malformed.active_plane()->common.width = malformed.active_plane()->raster->width = 12000;
    malformed.active_plane()->common.height = malformed.active_plane()->raster->height = 12000;
    malformed.active_plane()->common.resolution = malformed.active_plane()->raster->resolution = 1728000;
    const auto empty_sample = [](auto& source) {
        return retas::PreviewScene(source).render_layers({0, 0, 1, 1}).pixel(0, 0).a == 0;
    };
    check(empty_sample(malformed), "a reduced sparse empty plane remains transparent");
    auto up = retas::make_document(1, 1, 8);
    up.layers[0].planes.resize(4, up.layers[0].planes[0]);
    for (auto& p : up.layers[0].planes) {
        p.common.width = p.common.height = 2000;
        p.common.resolution = 72;
        p.raster = retas::Raster(2000, 2000, 8, 72);
    }
    check(empty_sample(up), "overlapping sparse upsampled planes preserve transparent output");
    up.layers[0].planes.resize(11, up.layers[0].planes[0]);
    for (auto& p : up.layers[0].planes) {
        p.common.width = p.common.height = 200;
        p.common.resolution = 14.4;
        p.raster = retas::Raster(200, 200, 8, 14.4);
    }
    check(empty_sample(up), "fractional resampling leaves each missing tile transparent");
    auto vector = retas::decode_cel(retas_test::vector_line_fixture()).layers[0];
    vector.common.width = vector.common.height = 2000;
    auto target = retas::make_document(2000, 2000);
    retas::FloatingSelection large;
    large.kind = retas::FloatingKind::General;
    large.layers = std::make_shared<const std::vector<retas::Layer>>(std::vector{vector, vector, vector});
    large.capture_frame = large.tight_bounds = {0, 0, 2000, 2000};
    check(bool(retas::prepare_floating_preview(target, large)),
          "three sparse Vert owners fit the floating helper budget");
    large.layers = std::make_shared<const std::vector<retas::Layer>>(16, vector);
    check(bool(retas::prepare_floating_preview(target, large)), "preview sixteen sparse vector sources");
    auto dense = retas::make_document(4096, 4096, 8).layers[0];
    auto block = std::make_shared<retas::Bytes>(65536, 255);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            dense.planes[0].raster->tiles[{x, y}] = block;
    auto wide = retas::make_document(8192, 8192);
    large.layers = std::make_shared<const std::vector<retas::Layer>>(std::vector{dense, dense, dense, dense});
    large.capture_frame = large.tight_bounds = {0, 0, 8192, 8192};
    check(bool(retas::prepare_floating_preview(wide, large)) && block->front() == 255 && block->back() == 255,
          "a wide floating preview leaves repeated source tiles intact");
}
void mixed_capture() {
    for (const int depth : {8, 32}) {
        auto data = retas::make_document(12, 8, depth);
        data.layers[0].common.flags[2] = 1;
        auto& plane = *data.active_plane();
        plane.common.flags[2] = 1;
        plane.common.resolution = 288;
        plane.common.width = 24;
        plane.common.height = 16;
        plane.raster = retas::Raster(24, 16, depth, 288);
        raw(*plane.raster, 8, 8, depth == 8 ? 255 : 0xff123456ull);
        const auto capture =
            retas::prepare_floating_capture(data, retas::rectangle_selection({4, 4, 3, 3}, {}, {12, 8}));
        check(capture.floating &&
                  word(*capture.remainder.active_plane()->raster, 8, 8) == (depth == 32 ? 0xffffffull : 0),
              "mixed capture scales rectangle edges into physical plane coordinates");
        auto moved = *capture.floating;
        moved.delta = {2, 0};
        const auto result = retas::prepare_floating_materialization(capture.remainder, moved);
        check(word(*result.data.active_plane()->raster, 10, 8) == (depth == 8 ? 255 : 0xff123456ull),
              "same-owner DPI writeback uses raw integer placement even with mixed child DPI");
        check(result.data.layers[0].common.width == 28 && result.data.active_plane()->raster->width == 28,
              "native owner expansion converts raw child box by last child DPI before applying document delta");
    }
    auto data = retas::make_document(8, 6, 8);
    data.layers[0].common.flags[2] = 1;
    auto& p = *data.active_plane();
    p.common.flags[2] = 1;
    p.common.resolution = 72;
    p.raster->resolution = 72;
    raw(*p.raster, 2, 2, 100);
    auto mask = std::make_shared<retas::BinaryMask>(8, 6);
    mask->set(4, 4);
    auto s = retas::rectangle_selection({3, 3, 3, 3}, {}, {8, 6});
    s.state = retas::SelectionLayerState::Mask;
    s.mask = mask;
    const auto capture = retas::prepare_floating_capture(data, s);
    check(word(*capture.remainder.active_plane()->raster, 2, 2) == 100 &&
              word(*capture.floating->layers->front().planes.front().raster, 2, 2) == 100,
          "lower-DPI mask transfer copies capture rectangle but performs no source cut");
}
void independent_transform_gate() {
    for (const bool low : {true, false}) {
        auto data = retas::make_document(8, 6, low ? 8 : 32);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        raw(*data.active_plane()->raster, 2, 2, low ? 255 : 0xff123456);
        if (!low)
            data.active_plane()->common.resolution = data.active_plane()->raster->resolution = 288;
        retas::Document d(data);
        d.set_region_selection(retas::rectangle_selection({1, 1, 4, 4}));
        const auto before = retas::encode_cel(d.data);
        const auto generation = d.state_generation();
        check(d.begin_floating_transform() == retas::FloatingTransformBegin::Unsupported &&
                  !d.has_floating_transform() && !d.has_floating_selection() && !d.can_undo() &&
                  d.state_generation() == generation && retas::encode_cel(d.data) == before,
              "selection admission does not widen TRNS modal profile or publish unsupported capture");
    }
}
void foreign_depths() {
    for (const int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto data = retas::make_document(12, 8, depth);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        raw(*data.active_plane()->raster, 4, 4,
            depth < 8     ? (1u << depth) - 1
            : depth == 8  ? 255
            : depth == 16 ? 0x40ff
            : depth == 24 ? 0x123456
            : depth == 32 ? 0xff123456ull
                          : 0xffff121234345656ull);
        const auto captured =
            retas::prepare_floating_capture(data, retas::rectangle_selection({3, 3, 4, 4}, {}, {12, 8}));
        retas::Document target(retas::make_document(12, 8, 32, 72));
        target.paste_foreign_floating(*captured.floating, "foreign",
                                      [](const auto& d, auto f) { retas::prepare_floating_preview(d, *f); });
        target.move_floating_selection(1, 0);
        target.finalize_floating_selection();
        check(target.data.layers.size() == 2 && target.data.layers.back().common.resolution == 72 &&
                  target.data.layers.back().planes[0].raster->resolution == 72 &&
                  target.data.layers.back().common.x == 1,
              "seven-depth foreign payload follows DPI-retag, floating move and AddLayer finalization");
        const auto saved = retas::decode_cel(retas::encode_cel(target.data));
        check(word(*saved.layers.back().planes[0].raster, 4, 4) ==
                  word(*captured.floating->layers->front().planes[0].raster, 4, 4),
              "foreign CEL save and reopen preserves physical typed pixels");
        target.undo();
        check(target.has_floating_selection() && target.data.layers.size() == 1,
              "foreign finalization undo restores floater and original layer topology");
    }
    auto first = retas::decode_cel(retas_test::vector_line_fixture()).layers[0], second = first;
    second.common.resolution = 72;
    second.planes[0].common.resolution = 1152;
    retas::FloatingSelection f;
    f.kind = retas::FloatingKind::General;
    f.layers = std::make_shared<const std::vector<retas::Layer>>(std::vector{first, second});
    f.capture_frame = {0, 0, 32, 24};
    f.tight_bounds = f.capture_frame;
    retas::Document d(retas::make_document(32, 24, 32, 72));
    d.paste_foreign_floating(f, "actual child DPI");
    check(d.has_floating_selection(), "foreign vector retag admits actual child DPI without a preview callback");
    const auto before = retas::encode_cel(d.data);
    (void)retas::prepare_floating_preview(d.data, *d.floating_selection());
    d.finalize_floating_selection();
    check(d.data.layers.size() == 3 && d.data.layers[1].common.resolution == 72 &&
              d.data.layers[2].common.resolution == 72 && d.data.layers[1].planes[0].common.resolution == 1152 &&
              d.data.layers[2].planes[0].common.resolution == 576,
          "foreign child DPI retag uses FIRST source owner DPI for every imported owner");
    check(d.data.layers[1].specific == first.specific && d.data.layers[2].specific == second.specific,
          "foreign retag keeps raw vector geometry and materials unchanged");
    const auto reopened = retas::decode_cel(retas::encode_cel(d.data));
    check(!reopened.has_unrendered_content(),
          "actual child DPI foreign output saves and reopens as renderable content");
    // Typed AddLayer removal selects the surviving current layer.
    auto restored = retas::decode_cel(before);
    restored.layers[0].common.flags[2] = 1;
    d.undo();
    check(d.has_floating_selection() && retas::encode_cel(d.data) == retas::encode_cel(restored),
          "foreign finalization Undo restores floater and original content with native surviving-layer selection");
}
void vector_queries() {
    for (const auto source :
         {retas_test::vector_line_fixture(32, 0x22100000, 0x21110001), retas_test::vector_paint_fixture(32)}) {
        auto data = retas::decode_cel(source);
        data.base.lengths[6] = {0, 0, 144};
        data.base.lengths[7] = {0, 0, 144};
        data.base.lengths[8] = {0, 0, 144};
        data.base.lengths[9] = {0, 0, 144};
        const auto before = retas::encode_cel(data);
        const auto result = retas::solve_selection_wand(data, {}, {0, 0}, {}, false);
        if (!result.handled)
            std::cerr << result.error << '\n';
        check(result.handled && result.solved && result.mask,
              "native vector selection reads the isolated owner helper");
        check(retas::encode_cel(data) == before, "transient vector helper cannot rewrite persistent pool bytes");
    }
}
void vector_moves() {
    {
        auto data = retas::decode_cel(retas_test::vector_paint_fixture(32, 0x20800000));
        data.layers[0].common.runtime_operable = true;
        const auto before = retas::encode_cel(data);
        const auto capture = retas::prepare_floating_capture(data, retas::full_selection(32, 24));
        check(!capture.floating && !capture.source_history && retas::encode_cel(capture.remainder) == before,
              "Select208 helper owner does not enter native top-level Paint212 capture");
    }
    for (auto family : {0x21110001u, 0x21120001u}) {
        auto data = retas::decode_cel(retas_test::vector_line_fixture(32, 0x22100000, family));
        data.layers[0].common.runtime_operable = true;
        const auto before = retas::encode_cel(data);
        const auto capture = retas::prepare_floating_capture(data, retas::full_selection(32, 24));
        check(!capture.floating && !capture.source_history && retas::encode_cel(capture.remainder) == before,
              "ordinary Pure-Line capture preserves native failed Vert-Line RTTI no-op");
    }
    for (const auto root : {0x22100000u, 0x24400000u})
        for (const bool full : {true, false}) {
            auto data = retas::decode_cel(retas_test::vector_line_fixture(32, root));
            data.layers[0].common.runtime_operable = true;
            retas::Document d(data);
            const auto original = retas::encode_cel(data);
            d.set_region_selection(full ? retas::full_selection(32, 24)
                                        : retas::rectangle_selection({16, 0, 16, 24}, {}, {32, 24}));
            check(d.begin_floating_selection_move(
                      "vector cut", [](const auto& data, auto f) { retas::prepare_floating_preview(data, *f); }),
                  "ordinary Vert owner reaches native geometric capture and floating preview");
            const auto pending = d.floating_selection();
            check(d.begin_floating_transform() == retas::FloatingTransformBegin::Unsupported &&
                      d.floating_selection() == pending,
                  "prior vector floater rejects TRNS before dereferencing raster backing");
            const auto cut = retas::decode_vector_line_archive(d.data.layers[0]);
            const auto payload = retas::decode_vector_line_archive(d.floating_selection()->layers->front());
            check(full ? cut.lines.empty() : !cut.lines.empty(),
                  "full vector cut clears source lines; partial cut retains outside styled lines");
            check(payload.lines.size() == 1,
                  "vector payload contains actual styled geometry rather than a rendered bitmap");
            retas::Document foreign(retas::make_document(32, 24, 32, 72));
            foreign.paste_foreign_floating(
                *d.floating_selection(), "vector foreign",
                [](const auto& candidate, auto floating) { retas::prepare_floating_preview(candidate, *floating); });
            foreign.move_floating_selection(2, 1);
            foreign.finalize_floating_selection();
            check(foreign.data.layers.back().specific == retas::encode_vector_line_archive(payload),
                  "foreign retag preserves every live vector pool and suffix before serialization");
            const auto imported = retas::decode_cel(retas::encode_cel(foreign.data)).layers.back();
            check(imported.common.resolution == 72 && imported.planes[0].common.resolution == 1152 &&
                      imported.common.x == 2 &&
                      imported.specific == retas_test::load_expectation::specific(
                                               imported.family, retas::encode_vector_line_archive(payload), true),
                  "vector foreign import retags native16 DPI and owner placement without transforming raw pools");
            foreign.undo();
            check(foreign.has_floating_selection() && foreign.data.layers.size() == 1,
                  "foreign vector AddLayer finalization undo restores the actual payload");
            int left = INT32_MAX, right = INT32_MIN;
            for (const auto& v : payload.vertices) {
                left = std::min(left, v.value.x);
                right = std::max(right, v.value.x);
            }
            check(left == (full ? 128 : 256) && right == 384,
                  "native Point split keeps exact selected raw geometry endpoints");
            d.move_floating_selection(3, 1);
            d.finalize_floating_selection();
            const auto result = retas::decode_vector_line_archive(d.data.layers[0]);
            check(std::ranges::any_of(result.vertices,
                                      [](const auto& v) { return v.value.x == 432 && v.value.y == 144; }),
                  "vector writeback applies document delta times native16 to real pool vertices");
            const auto reopened = retas::decode_cel(retas::encode_cel(d.data));
            check(!retas::decode_vector_line_archive(reopened.layers[0]).lines.empty(),
                  "vector floating geometry survives CEL save and reopen");
            d.undo();
            d.undo();
            check(retas::encode_cel(d.data) == original && !d.has_floating_selection(),
                  "vector capture and writeback undo restores exact original pool bytes");
        }
}
void alpha_only_depths() {
    for (const int depth : {1, 2, 8, 16, 24}) {
        auto data = retas::make_document(12, 8, depth);
        data.layers[0].common.flags[2] = 1;
        auto& p = *data.active_plane();
        p.common.flags[2] = 1;
        p.common.opacity_mode = 4;
        raw(*p.raster, 4, 4, depth < 8 ? (1u << depth) - 1 : depth == 8 ? 128 : depth == 16 ? 0x4080 : 0x123456);
        auto capture = retas::prepare_floating_capture(data, retas::rectangle_selection({3, 3, 4, 4}, {}, {12, 8}));
        auto floating = *capture.floating;
        floating.delta = {2, 0};
        const auto result = retas::prepare_floating_materialization(capture.remainder, floating);
        check(word(*result.data.active_plane()->raster, 6, 4) == (depth <= 8    ? 0
                                                                  : depth == 16 ? 0x40ff
                                                                                : 0x123456),
              "low-source AlphaCopy retains native zero tint while16/24 use Do24 typed setters");
    }
    auto data = retas::make_document(12, 8, 2);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->common.opacity_mode = 4;
    raw(*data.active_plane()->raster, 4, 4, 2);
    raw(*data.active_plane()->raster, 6, 4, 3);
    auto capture = retas::prepare_floating_capture(data, retas::rectangle_selection({3, 3, 3, 3}));
    auto moved = *capture.floating;
    moved.delta = {2, 0};
    const auto result = retas::prepare_floating_materialization(capture.remainder, moved);
    check(word(*result.data.active_plane()->raster, 6, 4) == 3,
          "native Get8 source2 skips white code2 rather than clearing the destination under AlphaOnly");
}
void targeted_paste() {
    for (const bool mono : {true, false}) {
        auto source = retas::make_document(12, 8);
        source.layers[0].common.flags[2] = 1;
        source.active_plane()->common.flags[2] = 1;
        source.active_plane()->raster->set_pixel(4, 4, retas::Pixel::rgba8(12, 70, 130));
        const auto capture = retas::prepare_floating_capture(source, retas::rectangle_selection({3, 3, 4, 4}));
        auto data = retas::make_document(12, 8);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        if (mono) {
            data.layers[0].family = 0x11000800;
            data.active_plane()->family = 0x12100001;
        }
        retas::Document d(data);
        const auto before = retas::encode_cel(data);
        d.paste_targeted_floating(*capture.floating, {0, 0}, "targeted", [](const auto& candidate, auto floating) {
            retas::prepare_floating_preview(candidate, *floating);
        });
        check(d.floating_selection()->target == retas::FloatingTarget{0, 0} &&
                  d.floating_selection()->kind ==
                      (mono ? retas::FloatingKind::TargetedPaintMono : retas::FloatingKind::General),
              "explicit paste classifies bound121 PaintMono separately from General");
        const auto pending = d.floating_selection();
        check(d.begin_floating_transform() == retas::FloatingTransformBegin::Unsupported &&
                  d.floating_selection() == pending,
              "bound General and PaintMono payloads cannot enter TRNS's local-source profile");
        d.insert_layer(0, retas::make_document(12, 8).layers[0], "insert target peer");
        check(d.floating_selection()->target == retas::FloatingTarget{1, 0},
              "insert layer remaps the bound target identity");
        d.undo();
        d.insert_plane(0, 0, retas::make_document(12, 8).layers[0].planes[0], "insert bound peer");
        check(d.floating_selection()->target == retas::FloatingTarget{0, 1},
              "insert plane remaps explicit target identity");
        d.order_planes(0, {1, 0}, "order bound peer");
        check(d.floating_selection()->target == retas::FloatingTarget{0, 0},
              "plane order remaps explicit target identity");
        d.undo();
        d.undo();
        d.move_floating_selection(2, 0);
        d.finalize_floating_selection();
        check(d.data.layers.size() == 1 &&
                  d.data.active_plane()->raster->pixel(6, 4) == retas::Pixel::rgba8(12, 70, 130),
              "explicit paste writes only the bound plane and creates no layer");
        d.undo();
        check(d.has_floating_selection() && d.floating_selection()->target == retas::FloatingTarget{0, 0} &&
                  retas::encode_cel(d.data) == before,
              "targeted finalization undo restores binding and original pixel bytes");
        d.redo();
        check(!d.has_floating_selection() && d.data.active_plane()->raster->pixel(6, 4).a,
              "targeted redo reapplies bound target pixels");
    }
}
void skipped_setter_storage() {
    for (const int depth : {1, 2, 8, 32, 64}) {
        auto data = retas::make_document(512, 256, depth);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        data.active_plane()->common.opacity_mode = 4;
        data.active_plane()->raster->tiles[{0, 0}] =
            std::make_shared<retas::Bytes>(data.active_plane()->raster->tile_bytes(), 0);
        const auto captured = retas::prepare_floating_capture(data, retas::full_selection(512, 256));
        auto moved = *captured.floating;
        moved.delta = {256, 0};
        const auto result = retas::prepare_floating_materialization(captured.remainder, moved);
        check(result.data.active_plane()->raster->tiles.contains({1, 0}),
              "CommonCopy3 backed source visits allocate destination storage before skipped alpha setters");
    }
    for (int delta : {1, -255}) {
        auto data = retas::make_document(600, 1, 32);
        auto source = retas::make_document(255, 1, 32).layers[0];
        source.planes[0].raster->tiles[{0, 0}] =
            std::make_shared<retas::Bytes>(source.planes[0].raster->tile_bytes(), 0);
        retas::FloatingSelection f;
        f.kind = retas::FloatingKind::General;
        f.target = retas::FloatingTarget{0, 0};
        f.layers = std::make_shared<const std::vector<retas::Layer>>(std::vector{source});
        f.delta = {delta, 0};
        const auto result = retas::prepare_floating_materialization(data, f);
        check(delta == 1 ? result.data.active_plane()->raster->tiles.contains({1, 0})
                         : result.data.active_plane()->raster->tiles.empty(),
              "unaligned terminal cursor allocates next in-range block only after a nonempty mapped visit");
    }
}
void targeted_depth_conversion() {
    // Literal native Get32/Set32 oracles, independently chosen asymmetric RGB.
    const std::array<int, 7> depths{1, 2, 8, 16, 24, 32, 64};
    const std::array<std::uint64_t, 7> ink{1, 2, 128, 0xc880, 0x0a14c8, 0x800a14c8, 0x80800a0a1414c8c8ull};
    const std::array<std::array<std::uint64_t, 5>, 7> expected{{{1, 3, 255, 0x00ff, 0},
                                                                {0, 2, 0, 0xffff, 0xffffff},
                                                                {1, 3, 128, 0x0080, 0x7f7f7f},
                                                                {0, 2, 27, 0xc880, 0xc8c8c8},
                                                                {1, 3, 185, 0x46ff, 0x0a14c8},
                                                                {0, 3, 93, 0x4680, 0x0a14c8},
                                                                {0, 3, 93, 0x4680, 0x0a14c8}}};
    for (std::size_t s = 0; s < depths.size(); ++s)
        for (std::size_t t = 0; t < 5; ++t) {
            auto source = retas::make_document(512, 1, depths[s]);
            raw(*source.active_plane()->raster, 2, 0, ink[s]);
            retas::FloatingSelection f;
            f.kind = retas::FloatingKind::General;
            f.layers = std::make_shared<const std::vector<retas::Layer>>(source.layers);
            f.capture_frame = {0, 0, 512, 1};
            f.tight_bounds = f.capture_frame;
            retas::Document d(retas::make_document(512, 1, depths[t]));
            d.paste_targeted_floating(f, {0, 0}, "typed paste");
            d.finalize_floating_selection();
            check(word(*d.data.active_plane()->raster, 2, 0) == expected[s][t],
                  "cross-depth explicit target uses native typed conversion and low three-pass copy");
            check(d.data.active_plane()->raster->tiles.contains({1, 0}) == (s != t),
                  "different-depth mode1 traverses and allocates missing logical source blocks");
        }
    for (bool missing : {false, true}) {
        auto source = retas::make_document(missing ? 511 : 255, 1, 32);
        raw(*source.active_plane()->raster, 0, 0, 0xff123456);
        retas::FloatingSelection f;
        f.kind = retas::FloatingKind::General;
        f.layers = std::make_shared<const std::vector<retas::Layer>>(source.layers);
        f.capture_frame = {0, 0, source.base.width(), 1};
        f.tight_bounds = f.capture_frame;
        retas::Document d(retas::make_document(600, 1, 8));
        d.paste_targeted_floating(f, {0, 0}, "typed terminal");
        d.move_floating_selection(1, 0);
        d.finalize_floating_selection();
        check(d.data.active_plane()->raster->tiles.contains({missing ? 2 : 1, 0}) == missing,
              "typed Copy mode1 has missing-source-only terminal prefetch, distinct from CommonCopy3");
    }
}
void paint_vector_moves() {
    for (const bool full : {true, false}) {
        auto data = retas::decode_cel(retas_test::vector_paint_fixture());
        auto graph = retas::decode_vector_paint_archive(data.layers[0]);
        graph.gradnodes.clear();
        graph.face_high_water[3] = -1;
        graph.border.vertices = {0, 1, 2, 3};
        graph.faces[0].value.flags |= 0x10000;
        graph.loops[0].value.region = 1;
        retas::VectorArchiveRegion exterior;
        exterior.outer.region = 1;
        exterior.holes = {0};
        graph.regions.push_back({1, exterior, {}});
        graph.border.regions.push_back(1);
        graph.face_high_water[1] = 1;
        data.layers[0].specific = retas::encode_vector_paint_archive(graph);
        retas::Document d(data);
        const auto before = retas::encode_cel(data);
        d.set_region_selection(full ? retas::full_selection(32, 24) : retas::rectangle_selection({16, 0, 16, 24}));
        check(d.begin_floating_selection_move(
                  "Paint vector cut",
                  [](const auto& candidate, auto floating) { retas::prepare_floating_preview(candidate, *floating); }),
              "Paint Face-only owner reaches native Region capture and preview");
        const auto payload = retas::decode_vector_paint_archive(d.floating_selection()->layers->front());
        check(!payload.faces.empty(), "Paint vector payload retains actual Face and Region topology");
        d.move_floating_selection(3, 1);
        d.finalize_floating_selection();
        const auto raster = d.data.composite();
        check(raster.pixel(full ? 15 : 23, 15).a, "Paint vector writeback renders actual moved Face geometry");
        const auto reopen = retas::decode_cel(retas::encode_cel(d.data));
        check(!retas::decode_vector_paint_archive(reopen.layers[0]).faces.empty(),
              "Paint vector move saves and reopens typed Face pools");
        d.undo();
        d.undo();
        check(retas_test::native_history_equal(d.data, retas::decode_cel(before)),
              "Paint vector capture and writeback undo restore original pool bytes");
    }
    for (int material : {2, 4})
        for (bool degenerate : {false, true}) {
            auto data = retas::decode_cel(retas_test::vector_paint_fixture(
                32, 0x21200000, 0, 0, material,
                material == 2 ? retas_test::vector_gradient_leaf() : retas_test::vector_texture_leaf(),
                retas_test::vector_material_nodes()));
            auto a = retas::decode_vector_paint_archive(data.layers[0]);
            a.border.vertices = {0, 1, 2, 3};
            a.loops[0].value.region = 1;
            retas::VectorArchiveRegion exterior;
            exterior.outer.region = 1;
            exterior.holes = {0};
            a.regions.push_back({1, exterior, {}});
            a.border.regions.push_back(1);
            a.face_high_water[1] = 1;
            if (material == 2) {
                auto g = retas::decode_vector_gradation(a.gradations[0].value);
                g.faces = {0};
                g.flags = 1;
                g.start_x = g.start_y = 128;
                g.end_x = degenerate ? 128 : 384;
                g.end_y = 128;
                a.gradations[0].value = retas::encode_vector_gradation(g);
            } else {
                auto t = retas::decode_vector_texture(a.textures[0].value);
                t.faces = {0};
                if (degenerate)
                    t.scale_x_bits = 0;
                a.textures[0].value = retas::encode_vector_texture(t);
            }
            data.layers[0].specific = retas::encode_vector_paint_archive(a);
            retas::Document d(data);
            const auto before = retas::encode_cel(data);
            d.set_region_selection(retas::full_selection(32, 24));
            if (material == 4 && degenerate) {
                bool rejected = false;
                try {
                    d.begin_floating_selection_move("unsupported material");
                } catch (const std::exception&) {
                    rejected = true;
                }
                check(rejected && !d.has_floating_selection() && !d.can_undo() && retas::encode_cel(d.data) == before,
                      "zero texture basis rejects atomically at the actual persistent renderer boundary");
                continue;
            }
            check(d.begin_floating_selection_move("material cut"),
                  "Paint material pools enter native typed floating capture");
            d.move_floating_selection(3, 1);
            d.finalize_floating_selection();
            const auto reopened =
                retas::decode_vector_paint_archive(retas::decode_cel(retas::encode_cel(d.data)).layers[0]);
            if (material == 2) {
                const auto g = retas::decode_vector_gradation(reopened.gradations.back().value);
                check(g.start_x == (degenerate ? 128 : 176) && g.start_y == (degenerate ? 128 : 144) &&
                          g.end_x == (degenerate ? 128 : 432),
                      "gradient translation retains degenerate tail and transforms active raw16 axis");
            } else {
                const auto t = retas::decode_vector_texture(reopened.textures.back().value);
                check(t.origin_x == 176 && t.origin_y == 144 && t.scale_x_bits == (degenerate ? 0 : 0x41800000) &&
                          t.scale_y_bits == 0x41800000,
                      "texture translation updates origin and preserves literal aligned or zero basis scalar bits");
            }
            d.undo();
            d.undo();
            check(retas_test::native_history_equal(d.data, retas::decode_cel(before)),
                  "material capture and writeback undo restore exact original pool bytes");
        }
}
retas::DocumentData mixed_paint() {
    auto d = retas::decode_cel(retas_test::vector_paint_fixture());
    auto a = retas::decode_vector_paint_archive(d.layers[0]);
    a.gradnodes.clear();
    a.face_high_water[3] = -1;
    a.border.vertices = {0, 1, 2, 3};
    a.loops[0].value.region = 1;
    retas::VectorArchiveRegion exterior;
    exterior.outer.region = 1;
    exterior.holes = {0};
    a.regions.push_back({1, exterior, {}});
    a.border.regions.push_back(1);
    a.face_high_water[1] = 1;
    retas::VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41800000;
    line.color = 0xffffffff00000000ull;
    line.archived_bounds = {112, 112, 401, 401};
    a.base.lines.push_back({0, line, {}});
    a.base.high_water[5] = 0;
    a.base.models[0].value.line = 0;
    auto p = d.layers[0].planes[0];
    p.family = 0x21110001;
    retas::Writer w;
    retas_test::vector_refs(w, {0});
    p.specific = w.data;
    d.layers[0].planes.push_back(p);
    d.layers[0].specific = retas::encode_vector_paint_archive(a);
    return d;
}
void mixed_paint_moves() {
    for (bool full : {true, false}) {
        auto data = mixed_paint();
        retas::Document d(data);
        auto before = retas::encode_cel(data);
        d.set_region_selection(full ? retas::full_selection(32, 24) : retas::rectangle_selection({16, 0, 16, 24}));
        check(d.begin_floating_selection_move(
                  "mixed cut", [](const auto& data, auto f) { retas::prepare_floating_preview(data, *f); }),
              "mixed Paint/Pure reaches shared Border capture and preview");
        auto payload = retas::decode_vector_paint_archive(d.floating_selection()->layers->front());
        check(!payload.faces.empty() && !payload.base.lines.empty(),
              "mixed payload retains actual Faces and styled Pure geometry");
        d.move_floating_selection(3, 1);
        d.finalize_floating_selection();
        auto output = retas::decode_vector_paint_archive(d.data.layers[0]);
        check(std::ranges::any_of(output.base.lines,
                                  [](const auto& l) { return l.value.color == 0xffffffff00000000ull; }),
              "mixed Pure writeback preserves source LC color");
        d.undo();
        d.undo();
        check(retas_test::native_history_equal(d.data, retas::decode_cel(before)),
              "mixed capture/writeback undo restores exact pool bytes");
    }
}
retas::DocumentData shape_selection_fixture() {
    auto d = retas_test::vector_shape_selection_fixture();
    auto a = retas::decode_vector_shape_archive(d.layers[0]);
    a.paint.gradnodes.clear();
    a.paint.face_high_water[3] = -1;
    d.layers[0].specific = retas::encode_vector_shape_archive(a);
    d.layers[0].common.runtime_operable = true;
    return d;
}
void extension_moves() {
    for (auto [shape, drawing] : {std::pair{false, false}, std::pair{false, true}, std::pair{true, false}}) {
        auto data = shape ? shape_selection_fixture() : retas::decode_cel(retas_test::vector_ruler_render_fixture());
        data.dga = drawing;
        data.layers[0].common.runtime_operable = true;
        data.layers[0].planes[0].common.flags[3] = 1;
        if (!shape) {
            auto a = retas::decode_vector_ruler_archive(data.layers[0]);
            for (auto& r : a.rulers)
                r.value.flags |= 0x10000;
            data.layers[0].specific = retas::encode_vector_ruler_archive(a);
        }
        retas::Document d(data);
        const auto before = retas::encode_cel(data);
        d.set_region_selection(retas::full_selection(data.base.width(), data.base.height()));
        check(d.begin_floating_selection_move(
                  "extension cut", [](const auto& data, auto f) { retas::prepare_floating_preview(data, *f); }),
              "marked Ruler/Shape enters actual capture and preview");
        if (shape)
            check(retas::decode_vector_shape_archive(d.data.layers[0]).shapes.empty(),
                  "Shape cut retires extension and its owned Face/geometry");
        else
            check(retas::decode_vector_ruler_archive(d.data.layers[0]).rulers.empty(),
                  "Ruler cut retires regular and point extensions");
        d.move_floating_selection(3, 1);
        d.finalize_floating_selection();
        const auto moved = retas::encode_cel(d.data);
        const auto saved = retas::decode_cel(moved);
        check(!saved.has_unrendered_content(), "extension cloned geometry saves/reopens through actual renderer");
        d.undo();
        d.undo();
        check(retas::encode_cel(d.data) == before, "extension capture/writeback history restores exact source");
        if (!shape) {
            const auto rulers = retas::decode_vector_ruler_archive(saved.layers[0]);
            check(rulers.rulers.size() == 3 && rulers.rulers[0].value.x == 560 && rulers.rulers[0].value.y == 272 &&
                      rulers.rulers[1].value.x == 48 && rulers.rulers[1].value.y == 16 &&
                      rulers.rulers[2].value.x == 816 && rulers.rulers[2].value.y == 272,
                  "a three-by-one pixel move translates the three saved ruler origins by 48 and 16 raw units");
            d.redo();
            d.redo();
            check(retas::encode_cel(d.data) == moved, "both Redos reproduce the complete moved Ruler file");
        }
    }
    auto data = shape_selection_fixture();
    data.layers[0].planes[0].common.flags[3] = 0;
    auto a = retas::decode_vector_shape_archive(data.layers[0]);
    a.shapes[0].value.flags &= ~0x10000u;
    data.layers[0].specific = retas::encode_vector_shape_archive(a);
    auto s = retas::full_selection(32, 24);
    s.vector_flags = 0x700;
    auto capture = retas::prepare_floating_capture(data, s);
    check(capture.floating && retas::decode_vector_shape_archive(capture.floating->layers->front()).shapes.size() == 1,
          "FullPlane refresh marks eligible Shape before actual capture");
    s = retas::rectangle_selection({10, 10, 2, 2});
    s.vector_flags = 0x700;
    capture = retas::prepare_floating_capture(data, s);
    check(bool(capture.floating),
          "Shape Region containing a small rectangle is marked even without boundary intersection");
    s.vector_flags |= 4;
    capture = retas::prepare_floating_capture(data, s);
    check(!capture.floating, "whole-object selection rejects Shape not contained by rectangle");
}
void state4_capture() {
    auto data = mixed_paint();
    auto cache = retas::decode_cel(retas_test::vector_paint_fixture(32, 0x20800000)).layers[0];
    auto a = retas::decode_vector_paint_archive(cache);
    a.faces[0].value.color = 0xffff000000000000ull;
    a.border.vertices = {0, 1, 2, 3};
    a.loops[0].value.region = 1;
    retas::VectorArchiveRegion outside;
    outside.outer.region = 1;
    outside.holes = {0};
    a.regions.push_back({1, outside, {}});
    a.border.regions.push_back(1);
    a.face_high_water[1] = 1;
    a.gradnodes.clear();
    a.gradations.clear();
    a.textures.clear();
    a.face_high_water[3] = a.face_high_water[4] = a.face_high_water[5] = -1;
    cache.specific = retas::encode_vector_paint_archive(a);
    auto bitmap = std::make_shared<retas::BinaryMask>(32, 24);
    bitmap->set(16, 16);
    auto source = retas::rectangle_selection({0, 0, 32, 24});
    source.mask = bitmap;
    auto selected = retas::vector_indicated_selection(cache, {}, source);
    retas::Document d(data);
    d.select_region(selected, "actual state4");
    check(d.region_selection.vector_cache && d.region_selection.vector_cache.get() != &cache,
          "state4 stores independently owned actual indication cache");
    check(d.begin_floating_selection_move("state4 cut",
                                          [](const auto& data, auto f) { retas::prepare_floating_preview(data, *f); }),
          "state4 actual cache reaches mixed Paint capture and preview");
    auto payload = retas::decode_vector_paint_archive(d.floating_selection()->layers->front());
    check(!payload.faces.empty(), "state4 copies vector indication geometry independently of one-bit carrier");
    d.move_floating_selection(1, 0);
    d.finalize_floating_selection();
    d.undo();
    d.undo();
    check(d.region_selection.state == retas::SelectionLayerState::Mask && !d.region_selection.vector_cache &&
              d.region_selection.mask,
          "native floating undo restores state4 as3 with its original bitmap carrier");
}
retas::FloatingSelection exported(const retas::DocumentData& d) {
    retas::FloatingSelection f;
    f.kind = retas::FloatingKind::General;
    f.layers = std::make_shared<const std::vector<retas::Layer>>(d.layers);
    f.capture_frame = f.tight_bounds = {0, 0, d.base.width(), d.base.height()};
    return f;
}
void extension_resource_guards() {
    auto ruler = retas::decode_cel(retas_test::vector_ruler_render_fixture());
    auto a = retas::decode_vector_ruler_archive(ruler.layers[0]);
    auto point = a.rulers.front().value;
    point.length_20 = 0;
    point.flags = 4;
    point.line = -1;
    a.base = {};
    a.base.high_water.fill(-1);
    a.rulers.clear();
    std::vector<int> ids;
    for (int i = 0; i < 4096; ++i) {
        a.rulers.push_back({i, point, {}});
        ids.push_back(i);
    }
    a.high_water = 4095;
    retas::Writer topology, lines, bundle, child;
    retas_test::vector_refs(topology, {});
    retas_test::vector_refs(topology, {});
    bundle.section(topology.data);
    retas_test::vector_refs(lines, {});
    bundle.section(lines.data);
    child.section(bundle.data);
    child.i32(int(ids.size()));
    for (int id : ids)
        child.i32(id);
    ruler.layers[0].planes[0].specific = child.data;
    ruler.layers[0].specific = retas::encode_vector_ruler_archive(a);
    auto one = ruler;
    a.rulers.resize(1);
    a.high_water = 0;
    one.layers[0].specific = retas::encode_vector_ruler_archive(a);
    retas::Writer one_child;
    one_child.section(bundle.data);
    retas_test::vector_refs(one_child, {0});
    one.layers[0].planes[0].specific = one_child.data;
    auto payload = exported(one);
    payload.same_document_source = true;
    payload.sources =
        std::make_shared<const std::vector<retas::FloatingSource>>(std::vector<retas::FloatingSource>{{0, {0}}});
    const auto before = retas::encode_cel(ruler);
    const auto placed = retas::prepare_floating_materialization(ruler, payload);
    check(retas::decode_vector_ruler_archive(placed.data.layers.at(0)).rulers.size() == ids.size() + 1 &&
              retas::encode_cel(ruler) == before,
          "adding a point ruler preserves every existing ruler and the source");
    auto shape = shape_selection_fixture();
    auto archive = retas::decode_vector_shape_archive(shape.layers[0]);
    archive.paint.faces[0].value.flags = 2;
    archive.paint.faces[0].value.material = 0;
    retas::VectorArchiveGradation gradient;
    gradient.flags = 1;
    gradient.start_x = 128;
    gradient.end_x = 384;
    gradient.stops = {0, 1};
    gradient.faces.assign(8192, 0);
    archive.paint.gradations = {{0, retas::encode_vector_gradation(gradient), {}}};
    archive.paint.gradnodes = {{0, retas::encode_vector_gradnode({0xffff000000000000ull, 0, {}}), {}},
                               {1, retas::encode_vector_gradnode({0xffffffffffffffffull, 0x3f800000, {}}), {}}};
    archive.paint.face_high_water[3] = 1;
    archive.paint.face_high_water[4] = 0;
    shape.layers[0].specific = retas::encode_vector_shape_archive(archive);
    retas::Writer top, b, line, paint, w;
    retas_test::vector_refs(top, {0, 1, 2, 3});
    retas_test::vector_refs(top, {0});
    b.section(top.data);
    retas_test::vector_refs(b, {0});
    w.section(b.data);
    retas_test::vector_refs(line, {});
    w.section(line.data);
    retas_test::vector_refs(paint, {0});
    retas_test::vector_refs(paint, {0});
    retas_test::vector_refs(paint, {});
    w.section(paint.data);
    retas_test::vector_refs(w, {64});
    shape.layers[0].planes[0].specific = w.data;
    payload = exported(shape);
    payload.same_document_source = true;
    payload.sources =
        std::make_shared<const std::vector<retas::FloatingSource>>(std::vector<retas::FloatingSource>{{0, {0}}});
    auto copy = retas::prepare_floating_materialization(shape_selection_fixture(), payload);
    const auto cloned = retas::decode_vector_shape_archive(copy.data.layers.front());
    check(cloned.paint.gradations.size() == 1 &&
              retas::decode_vector_gradation(cloned.paint.gradations[0].value).faces.size() == 1,
          "copying a gradient rebuilds reverse references for the copied face");
}

void pure_history_then_vert() {
    auto source = retas::decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21110001));
    auto vert = source.layers[0].planes[0];
    vert.family = 0x21210001;
    retas::Writer topology, lines, body;
    retas_test::vector_refs(topology, {});
    retas_test::vector_refs(topology, {});
    retas_test::vector_refs(lines, {});
    body.section(topology.data);
    body.section(lines.data);
    vert.specific = body.data;
    source.layers[0].planes.push_back(vert);
    auto incoming = source;
    incoming.layers[0].planes.resize(1);
    retas::Document d(source);
    d.paste_targeted_floating(exported(incoming), {0, 0}, "Pure history");
    d.finalize_floating_selection();
    d.undo();
    d.redo();
    const auto pure_refs = d.data.layers[0].planes[0].specific;
    const auto count = retas::decode_vector_line_archive(d.data.layers[0]).lines.size();
    check(count == 2, "Pure paste redo refreshes a mixed owner with two source curves");
    d.data.layers[0].current_plane = 1;
    d.set_region_selection({});
    retas::LineToolSettings settings;
    settings.pen_width_px = 2;
    retas::LineCurveToolSession edit(d, retas::VectorLineCurveKind::Line, settings, 0xffff0000ffff0000ull, false);
    edit.begin_raw({128, 256});
    const auto result = edit.release_endpoint_raw({256, 256});
    check(result.performed && retas::decode_vector_line_archive(d.data.layers[0]).lines.size() == count + 1,
          "a later Vert edit uses the refreshed same-owner baseline");
    d.undo();
    check(d.data.layers[0].planes[0].specific == pure_refs &&
              retas::decode_vector_line_archive(d.data.layers[0]).lines.size() == count,
          "Vert Undo preserves both restored Pure curves and their list");
    d.redo();
    check(d.data.layers[0].planes[0].specific == pure_refs &&
              retas::decode_vector_line_archive(d.data.layers[0]).lines.size() == count + 1 &&
              !d.data.has_unrendered_content(),
          "Vert Redo preserves the Pure list and all live pool references");
}
void clipboard_target_families() {
    for (auto family : {0x21210001u, 0x21220001u, 0x21110001u, 0x21120001u}) {
        auto data = retas::decode_cel(retas_test::vector_line_fixture(32, 0x22100000, family));
        retas::Document d(data);
        auto f = exported(data);
        const auto before = retas::encode_cel(data);
        d.paste_targeted_floating(f, {0, 0}, "typed vector paste",
                                  [](const auto& data, auto f) { retas::prepare_floating_preview(data, *f); });
        d.move_floating_selection(2, 1);
        d.finalize_floating_selection();
        const auto a = retas::decode_vector_line_archive(d.data.layers[0]);
        check(a.lines.size() == 2, "explicit Pure/Vert target deep-clones actual styled geometry into the bound plane");
        d.undo();
        d.undo();
        check((family == 0x21110001u || family == 0x21120001u)
                  ? retas::encode_cel(d.data) == before
                  : retas_test::native_history_equal(d.data, retas::decode_cel(before)),
              "explicit vector paste restores Pure whole storage or Vert typed history");
        d.redo();
        d.redo();
        check(retas::decode_vector_line_archive(d.data.layers[0]).lines.size() == 2 && !d.data.has_unrendered_content(),
              "explicit Pure/Vert paste Redo restores both curves and valid owner lists");
    }
    for (auto family : {0x22100001u, 0x22100002u}) {
        auto data = mixed_paint();
        data.layers[0].planes[0].family = family;
        retas::Document d(data);
        auto source = mixed_paint();
        if (family == 0x22100001u)
            source.layers[0].planes.erase(source.layers[0].planes.begin() + 1);
        auto f = exported(source);
        const auto before = retas::encode_cel(data);
        d.paste_targeted_floating(f, {0, 0}, "Paint target");
        d.move_floating_selection(2, 0);
        d.finalize_floating_selection();
        check(!retas::decode_vector_paint_archive(d.data.layers[0]).faces.empty(),
              "Paint aliases execute exactPaint0 source all-copy and retain actual bound topology");
        d.undo();
        d.undo();
        check(retas_test::native_history_equal(d.data, retas::decode_cel(before)),
              "Paint explicit target history restores exact source");
    }
    for (bool shape : {false, true}) {
        auto data = shape ? shape_selection_fixture() : retas::decode_cel(retas_test::vector_ruler_render_fixture());
        auto raster = retas::make_document(data.base.width(), data.base.height());
        raw(*raster.active_plane()->raster, 4, 4, 0xff123456);
        retas::Document d(data);
        const auto before = retas::encode_cel(data);
        d.paste_targeted_floating(exported(raster), {0, 0}, "native no-op target");
        d.finalize_floating_selection();
        check(retas::encode_cel(d.data) == before && !d.has_floating_selection(),
              "Ruler/Shape explicit target preserves native fixed-zero execution slot");
    }
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (bool face : {false, true}) {
            auto source = face ? retas::decode_cel(retas_test::vector_paint_fixture())
                               : retas::decode_cel(retas_test::vector_line_fixture());
            retas::Document d(retas::make_document(32, 24, depth));
            d.paste_targeted_floating(exported(source), {0, 0}, "vector raster converter");
            d.finalize_floating_selection();
            const auto& r = *d.data.active_plane()->raster;
            if (depth == 8 && face)
                check(word(r, 16, 16) == 0, "native8 solid Face writes green high byte, independent of red/alpha");
            else
                check(
                    !r.tiles.empty(),
                    "vector clipboard writes each canonical raster target through its native temporary-depth profile");
            const auto reopened = retas::decode_cel(retas::encode_cel(d.data));
            check(word(*reopened.active_plane()->raster, 16, 8) == word(r, 16, 8),
                  "converted target typed pixels survive save/reopen");
        }
    for (int depth : {16, 24}) {
        auto source = retas::decode_cel(retas_test::vector_line_fixture());
        retas::Document d(retas::make_document(256, 256, depth));
        const auto before = retas::encode_cel(d.data);
        bool rejected = false;
        try {
            d.paste_targeted_floating(exported(source), {0, 0}, "unsafe native low tile");
            d.finalize_floating_selection();
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected && retas::encode_cel(d.data) == before,
              "native low-depth DWORD tile overrun is rejected before publication");
    }
    for (auto family : {0x11210001u, 0x11220001u, 0x11240001u}) {
        auto source = retas::make_document(8, 8, 1);
        source.layers[0].family = 0x12000200;
        auto& p = *source.active_plane();
        p.family = family;
        p.common.width = p.common.height = 64;
        p.common.resolution = 1152;
        p.common.flags[4] = 1;
        p.common.color = 0xffff00000000ffffull;
        p.raster = retas::Raster(64, 64, 1, 1152);
        for (int y = 16; y < 24; ++y)
            for (int x = 16; x < 24; ++x)
                raw(*p.raster, x, y, 1);
        retas::Document d(retas::make_document(8, 8));
        d.paste_targeted_floating(exported(source), {0, 0}, "112 threshold");
        d.finalize_floating_selection();
        check(word(*d.data.active_plane()->raster, 2, 2) == 0xffff0000ull,
              "112 source converter applies8x popcount,127 threshold and source plane color");
        auto target = source;
        target.active_plane()->raster = retas::Raster(64, 64, 1, 1152);
        retas::Document line(target);
        line.paste_targeted_floating(exported(source), {0, 0}, "112 target");
        line.move_floating_selection(1, 0);
        line.finalize_floating_selection();
        check(word(*line.data.active_plane()->raster, 24, 16) == 1,
              "112 explicit destination multiplies owner-space placement by target8x grid");
    }
}
void native_target_regressions() {
    auto far = mixed_paint();
    const auto original = retas::decode_vector_paint_archive(far.layers[0]);
    const auto captured = retas::prepare_floating_capture(far, retas::rectangle_selection({0, 0, 4, 4}));
    const auto retained = retas::decode_vector_paint_archive(captured.remainder.layers[0]);
    check(retained.base.lines.size() == original.base.lines.size() &&
              retained.base.lines.front().index == original.base.lines.front().index &&
              retained.base.lines.front().value.archived_bounds == original.base.lines.front().value.archived_bounds &&
              retained.base.high_water[5] == original.base.high_water[5],
          "far bitmap Scope preserves saved Pure LC identities and high-water");
    auto shaped = shape_selection_fixture();
    auto shape = retas::decode_vector_shape_archive(shaped.layers[0]);
    shape.shapes[0].value.flags &= ~0x10000u;
    shaped.layers[0].common.flags[3] = shaped.layers[0].planes[0].common.flags[3] = 0;
    shaped.layers[0].specific = retas::encode_vector_shape_archive(shape);
    auto mask = std::make_shared<retas::BinaryMask>(16, 16);
    for (int y = 8; y < 16; ++y)
        for (int x = 8; x < 16; ++x)
            mask->set(x, y);
    auto scope = retas::rectangle_selection({8, 8, 8, 8}, {}, {16, 16});
    scope.mask = mask;
    scope.state = retas::SelectionLayerState::Mask;
    scope.vector_flags = 0x704;
    check(!retas::prepare_floating_capture(shaped, scope).floating,
          "masked ALL Shape rejects bbox extending past active carrier extent");
    for (auto& v : shape.paint.base.vertices) {
        ++v.value.x;
        ++v.value.y;
    }
    shaped.layers[0].specific = retas::encode_vector_shape_archive(shape);
    mask = std::make_shared<retas::BinaryMask>(32, 24);
    mask->set(8, 9);
    scope = retas::rectangle_selection({8, 9, 1, 1}, {}, {32, 24});
    scope.mask = mask;
    scope.state = retas::SelectionLayerState::Mask;
    scope.vector_flags = 0x700;
    check(bool(retas::prepare_floating_capture(shaped, scope).floating),
          "Shape stencil quantizes subpixel boundaries before bitmap AND");
    auto multiple = shape_selection_fixture();
    auto unmarked = retas::decode_vector_shape_archive(multiple.layers[0]);
    unmarked.shapes[0].value.flags &= ~0x10000u;
    multiple.layers[0].specific = retas::encode_vector_shape_archive(unmarked);
    multiple.layers[0].common.flags[3] = multiple.layers[0].planes[0].common.flags[3] = 0;
    multiple.layers.push_back(multiple.layers[0]);
    for (auto& l : multiple.layers)
        l.planes[0].common.flags[2] = 0;
    scope = retas::full_selection(32, 24);
    scope.vector_flags = 0x700;
    check(retas::prepare_floating_capture(multiple, scope).floating->layers->size() == 2,
          "multiple visible unlocked selected owners include unselected visible children");
    multiple.layers[1].common.flags[1] = 0;
    check(!retas::prepare_floating_capture(multiple, scope).floating,
          "hidden selected peer cannot disable single-owner child selection gate");
    auto line = retas::decode_cel(retas_test::vector_line_fixture());
    line.layers[0].common.runtime_operable = true;
    scope = retas::rectangle_selection({14, 6, 3, 4});
    scope.vector_flags = 0x322;
    const auto whole = retas::prepare_floating_capture(line, scope);
    check(retas::decode_vector_line_archive(whole.remainder.layers[0]).lines.empty() &&
              retas::decode_vector_line_archive(whole.floating->layers->front()).vertices.front().value.x ==
                  retas::decode_vector_line_archive(line.layers[0]).vertices.front().value.x,
          "object Whole selection copies entire intersecting Vert LC");
    scope.vector_flags = 0x312;
    auto trim_source = vert_trim_oracle::fixture(32, 0x22100000, 0x21210001, 1, false);
    trim_source.layers[0].common.runtime_operable = true;
    const auto trim = retas::prepare_floating_capture(trim_source, scope);
    check(!retas::decode_vector_line_archive(trim.remainder.layers[0]).lines.empty() &&
              !retas::decode_vector_line_archive(trim.floating->layers->front()).lines.empty(),
          "marked paired Trim publishes both retained and captured styled geometry");
    auto paint = mixed_paint();
    scope = retas::rectangle_selection({10, 10, 2, 2});
    scope.vector_flags = 0x322;
    const auto marked = retas::prepare_floating_capture(paint, scope);
    check(!retas::decode_vector_paint_archive(marked.floating->layers->front()).faces.empty() &&
              retas::decode_vector_paint_archive(marked.floating->layers->front()).base.vertices.front().value.x == 128,
          "marked Paint copies original whole Region rather than clipping with208");
    scope = retas::rectangle_selection({14, 6, 4, 4});
    scope.vector_flags = 0x101;
    const auto only = retas::prepare_floating_capture(paint, scope);
    check(only.floating && !retas::decode_vector_paint_archive(only.floating->layers->front()).base.lines.empty() &&
              retas::decode_vector_paint_archive(only.floating->layers->front()).faces.empty(),
          "Point line-only capture splits Pure MCs without copying Faces");
    auto stale = line;
    auto stale_a = retas::decode_vector_line_archive(stale.layers[0]);
    stale_a.models[0].value.flags |= 0x10000u;
    stale.layers[0].specific = retas::encode_vector_line_archive(stale_a);
    scope = retas::rectangle_selection({10, 6, 8, 4});
    scope.vector_flags = 2;
    check(!retas::prepare_floating_capture(stale, scope).floating,
          "disabled object categories cannot consume stale MC-only marks");
    auto angled = shape_selection_fixture();
    auto angled_a = retas::decode_vector_shape_archive(angled.layers[0]);
    angled_a.shapes[0].value.angle_bits = std::bit_cast<std::uint32_t>(450.f);
    angled.layers[0].specific = retas::encode_vector_shape_archive(angled_a);
    retas::Document angled_doc(angled);
    angled_doc.set_region_selection(retas::full_selection(32, 24));
    angled_doc.begin_floating_selection_move("angle");
    angled_doc.move_floating_selection(1, 0);
    angled_doc.finalize_floating_selection();
    check(std::bit_cast<float>(
              retas::decode_vector_shape_archive(angled_doc.data.layers[0]).shapes[0].value.angle_bits) == 90.f,
          "nonzero Shape writeback matrix performs native single-wrap angle normalization");
    auto mono = retas::make_document(8, 8);
    mono.layers[0].family = 0x11000800;
    mono.active_plane()->family = 0x12100001;
    auto foreign = exported(mono);
    foreign.kind = retas::FloatingKind::General;
    check(retas::prepare_plain_paste(mono, foreign).floating->kind == retas::FloatingKind::PaintMono,
          "plain paste reclassifies eligible General source as PaintMono in receiver");
    foreign.kind = retas::FloatingKind::PaintMono;
    check(retas::prepare_plain_paste(retas::make_document(8, 8), foreign).floating->kind ==
              retas::FloatingKind::General,
          "plain paste reclassifies PaintMono source as General without receiver family");
    for (int depth : {1, 2}) {
        retas::Document duplicate(line);
        duplicate.paste_targeted_floating(exported(line), {0, 0}, "overlap");
        duplicate.finalize_floating_selection();
        auto source = duplicate.data;
        auto a = retas::decode_vector_line_archive(source.layers[0]);
        a.lines.back().value.color = 0;
        source.layers[0].specific = retas::encode_vector_line_archive(a);
        retas::Document target(retas::make_document(32, 24, depth));
        target.paste_targeted_floating(exported(source), {0, 0}, "transparent last");
        target.finalize_floating_selection();
        check(word(*target.data.active_plane()->raster, 16, 8) == 0,
              "binary converter visits LC forward and transparent later LC erases prior LC");
    }
    auto face = retas::decode_cel(retas_test::vector_paint_fixture());
    auto a = retas::decode_vector_paint_archive(face.layers[0]);
    a.faces.push_back(a.faces[0]);
    a.faces.back().index = 1;
    a.faces.back().value.color = 0xffffffff00000000ull;
    a.face_high_water[2] = 1;
    a.regions[0].value.faces.push_back(1);
    retas::Writer refs;
    retas_test::vector_refs(refs, {0, 1});
    retas_test::vector_refs(refs, {});
    retas_test::vector_refs(refs, {});
    face.layers[0].planes[0].specific = refs.data;
    face.layers[0].specific = retas::encode_vector_paint_archive(a);
    retas::Document face_target(retas::make_document(32, 24));
    face_target.paste_targeted_floating(exported(face), {0, 0}, "last Face");
    face_target.finalize_floating_selection();
    check(word(*face_target.data.active_plane()->raster, 16, 16) == 0xff0000ffu,
          "Paint converter draws all Faces before its single scratch flush");
    auto shape_source = shape_selection_fixture();
    retas::FloatingSelection clone = exported(shape_source);
    clone.same_document_source = true;
    clone.sources =
        std::make_shared<const std::vector<retas::FloatingSource>>(std::vector<retas::FloatingSource>{{0, {0}}});
    auto twice = retas::prepare_floating_materialization(shape_source, clone).data;
    auto sa = retas::decode_vector_shape_archive(twice.layers[0]);
    sa.paint.faces[0].value.color = 0xffff000080000000ull;
    sa.paint.faces[1].value.color = 0xffff000040000000ull;
    twice.layers[0].specific = retas::encode_vector_shape_archive(sa);
    retas::Document byte_target(retas::make_document(32, 24, 8));
    byte_target.paste_targeted_floating(exported(twice), {0, 0}, "byte behind");
    byte_target.finalize_floating_selection();
    check(word(*byte_target.data.active_plane()->raster, 16, 16) == 159,
          "Shape converter byte companion uses literal128 behind64 equals159");
    for (double dpi : {216., 288.}) {
        auto target = retas::make_document(64, 48);
        target.active_plane()->common.width = 64;
        target.active_plane()->common.height = 48;
        target.active_plane()->common.resolution = dpi;
        target.active_plane()->raster = retas::Raster(64, 48, 32, dpi);
        retas::Document converted(target);
        converted.paste_targeted_floating(exported(line), {0, 0}, "affine native DPI");
        converted.finalize_floating_selection();
        check(word(*converted.data.active_plane()->raster, int(16 * dpi / 144), int(8 * dpi / 144)) >> 24,
              "vector converter uses target actual offscreen DPI and complete affine matrix");
    }
    auto texture = retas::decode_cel(
        retas_test::vector_paint_fixture(32, 0x21200000, 1, 0, 4, retas_test::vector_shape_texture_leaf()));
    auto texture_a = retas::decode_vector_paint_archive(texture.layers[0]);
    auto material = retas::decode_vector_texture(texture_a.textures[0].value);
    material.faces = {0};
    material.origin_x = material.origin_y = 0;
    material.scale_x_bits = material.scale_y_bits = std::bit_cast<std::uint32_t>(1.f);
    texture_a.textures[0].value = retas::encode_vector_texture(material);
    texture.layers[0].specific = retas::encode_vector_paint_archive(texture_a);
    retas::Document texture_target(retas::make_document(32, 24));
    texture_target.paste_targeted_floating(exported(texture), {0, 0}, "native C times B");
    texture_target.finalize_floating_selection();
    check(word(*texture_target.data.active_plane()->raster, 16, 16) == 0xff00ff00u,
          "clipboard Texture uses C times B and final cursor truncation without geometry-origin query compensation");
    auto gradient = retas::decode_cel(retas_test::vector_paint_fixture(
        32, 0x21200000, 4, 0, 2, retas_test::vector_gradient_leaf(), retas_test::vector_material_nodes()));
    auto gradient_a = retas::decode_vector_paint_archive(gradient.layers[0]);
    auto grad = retas::decode_vector_gradation(gradient_a.gradations[0].value);
    grad.faces = {0};
    grad.flags = 1;
    grad.start_x = grad.start_y = 128;
    grad.end_x = 384;
    grad.end_y = 128;
    gradient_a.gradations[0].value = retas::encode_vector_gradation(grad);
    gradient_a.gradnodes[0].value = retas::encode_vector_gradnode({0xffff00000000ffffull, 0, {}});
    gradient_a.gradnodes[1].value = retas::encode_vector_gradnode({0xffffffff00000000ull, 0x3f800000, {}});
    gradient.layers[0].specific = retas::encode_vector_paint_archive(gradient_a);
    retas::Document gradient_target(retas::make_document(32, 24));
    gradient_target.paste_targeted_floating(exported(gradient), {0, 0}, "native gradient query");
    gradient_target.finalize_floating_selection();
    check(word(*gradient_target.data.active_plane()->raster, 16, 16) == 0xff7f007fu,
          "clipboard gradient keeps original raw axis and samples untranslated global raw Q");
    auto empty = line;
    auto empty_a = retas::decode_vector_line_archive(empty.layers[0]);
    empty_a.vertices.clear();
    empty_a.scales.clear();
    empty_a.subcurves.clear();
    empty_a.models.clear();
    empty_a.crosspoints.clear();
    empty_a.lines.clear();
    empty_a.high_water.fill(-1);
    empty.layers[0].specific = retas::encode_vector_line_archive(empty_a);
    retas::Writer topology, links, body;
    retas_test::vector_refs(topology, {});
    retas_test::vector_refs(topology, {});
    retas_test::vector_refs(links, {});
    body.section(topology.data);
    body.section(links.data);
    empty.layers[0].planes[0].specific = body.data;
    for (int depth : {8, 16, 24, 32, 64}) {
        retas::Document target(retas::make_document(256, 256, depth));
        if (depth == 24)
            raw(*target.data.active_plane()->raster, 16, 16, 0x123456);
        target.paste_targeted_floating(exported(empty), {0, 0}, "empty native temp");
        target.finalize_floating_selection();
        check(target.data.active_plane()->raster->tiles.contains({0, 0}),
              "fresh depth>=8 vector temporary materializes allocated clear blocks even without primitive draws");
        if (depth == 24)
            check(word(*target.data.active_plane()->raster, 16, 16) == 0xffffff,
                  "unresolved freshTMP24 keeps opaque white and safely overwrites old target");
    }
    for (int depth : {1, 2}) {
        auto alpha = line;
        auto alpha_a = retas::decode_vector_line_archive(alpha.layers[0]);
        alpha_a.lines[0].value.color = 0x0001000000000000ull;
        alpha.layers[0].specific = retas::encode_vector_line_archive(alpha_a);
        retas::Document target(retas::make_document(32, 24, depth));
        target.paste_targeted_floating(exported(alpha), {0, 0}, "WORDalpha1");
        target.finalize_floating_selection();
        check(word(*target.data.active_plane()->raster, 16, 8) == (depth == 1 ? 1u : 3u),
              "binary LC converter observes alphaWORD1 before byte quantization");
    }
    auto ruler = retas::decode_cel(retas_test::vector_ruler_render_fixture());
    ruler.active_plane()->common.color = 0;
    retas::Document ruler_target(retas::make_document(64, 32, 1));
    ruler_target.paste_targeted_floating(exported(ruler), {0, 0}, "pointRulerzeroalpha");
    ruler_target.finalize_floating_selection();
    check(word(*ruler_target.data.active_plane()->raster, 32, 16) == 1,
          "native point Ruler binary pigment remains black despite zero common alpha");
    retas::VectorRenderContext material_context{32, 24, 32, 216, 3200. / 216, {}, std::nullopt, 4, true};
    check(retas::vector_render_detail::clipboard_material_coordinate(27, material_context) == 99,
          "material query uses native reciprocal-AA-reciprocal operation order");
    retas::VectorRenderContext affine{32, 24, 32, 96, 1152. / 96, {}, std::nullopt, 4, true};
    const double q = 96. / 72, reciprocal = 1. / q;
    affine.clipboard_matrix = {q * .0625, 0, (-10. - (-10. * reciprocal)) * q, 0, q * .0625, 0};
    check(retas::vector_render_detail::clipboard_quantize({97, 0}, affine, 4).x == 18,
          "geometry quantization keeps full native G coefficient and translation stores at negative tie");
    retas::VectorRenderContext c{16, 16, 32, 216, 16 / 1.5, {}, std::nullopt, 4, true};
    c.clipboard_matrix = {1.5 / 16, 0, 0, 0, 1.5 / 16, 0};
    c.clipboard_inverse = {16 / 1.5, 0, 0, 0, 16 / 1.5, 0};
    check(retas::vector_render_detail::clipboard_raw_block({0, 0, 16, 16}, c).right == 179,
          "native inverse bbox roundtrip adds a shared one-raw-unit halo");
}
void clipboard_halo_and_clear() {
    using namespace retas;
    using namespace retas::vector_render_detail;
    StoredLinePlane p;
    VectorLineSpan span;
    span.start = span.control = {130, 32};
    span.end = {130, 64};
    span.linear = span.fixed_width = true;
    span.half_width = 1;
    span.model_index = 0;
    p.lines.strokes.push_back({0, 0xffff000000000000ull, {span}});
    p.model_bounds[0] = {129, 31, 132, 66};
    p.line_bounds.push_back(p.model_bounds[0]);
    VectorRenderContext context{8, 4, 32, 144, 16, {}, std::nullopt, 4, true};
    const auto rendered = render_clipboard_lines({&p, 1}, context, {});
    check(rendered.resolved_blocks.contains({0, 0}), "raw halo-only primitive triggers native clipboard block resolve");
    check(!rendered.touched_blocks.contains({0, 0}) && rendered.pixels.tiles.empty(),
          "raw halo-only primitive writes no logical sample");
    auto empty = decode_cel(retas_test::vector_line_fixture()).layers[0];
    auto a = decode_vector_line_archive(empty);
    a = {};
    a.high_water.fill(-1);
    empty.specific = encode_vector_line_archive(a);
    Writer topology, links, body;
    retas_test::vector_refs(topology, {});
    retas_test::vector_refs(topology, {});
    retas_test::vector_refs(links, {});
    body.section(topology.data);
    body.section(links.data);
    empty.planes[0].specific = body.data;
    for (int depth : {32, 64}) {
        auto target = make_document(8, 4, depth);
        std::uint64_t bytes = 512ull * 1024 * 1024, work = 128ull * 1024 * 1024;
        const auto tmp = selection_detail::clipboard_vector_raster(empty, 0, target.layers[0], *target.active_plane(),
                                                                   {}, bytes, work);
        const auto clear = depth == 32 ? 0x00ffffffull : 0x0000ffffffffffffull;
        check(word(tmp, 0, 0) == clear, "unresolved private TMP32/64 retains native zero-alpha white logical RGB");
        const auto& tile = *tmp.tiles.at({0, 0});
        const auto at = std::size_t(255 * 256 + 255) * (depth / 8);
        std::uint64_t padding{};
        for (int i = 0; i < depth / 8; ++i)
            padding |= std::uint64_t(tile[at + i]) << (8 * i);
        check(padding == clear, "native private temporary keeps physical padding clear words");
    }
}

void optimize_two_bit() {
    for (const int width : {256, 255}) {
        auto data = retas::make_document(width, 256, 2);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        data.active_plane()->raster->tiles[{0, 0}] = std::make_shared<retas::Bytes>(16384, 0x55);
        auto mask = std::make_shared<retas::BinaryMask>(width, 256);
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < width; ++x)
                mask->set(x, y);
        auto selection = retas::rectangle_selection({0, 0, width, 256});
        selection.state = retas::SelectionLayerState::Mask;
        selection.mask = mask;
        const auto captured = retas::prepare_floating_capture(data, selection);
        check(captured.floating->layers->front().planes[0].raster->tiles.empty() == (width == 256),
              "native2 full block prunes code1 while logical edge block retains it");
    }
}
void low_copy_oracles() {
    for (const auto values : {std::array<std::uint64_t, 4>{2, 3, 2, 2}, std::array<std::uint64_t, 4>{8, 128, 64, 161},
                              std::array<std::uint64_t, 4>{16, 0xc880, 0x6480, 0xa2c0},
                              std::array<std::uint64_t, 4>{24, 0xffffff, 0x123456, 0xffffff}}) {
        const int depth = int(values[0]);
        auto data = retas::make_document(8, 4, depth);
        raw(*data.active_plane()->raster, 2, 2, values[2]);
        auto payload = data.layers[0];
        payload.planes[0].raster = retas::Raster(8, 4, depth);
        raw(*payload.planes[0].raster, 2, 2, values[1]);
        retas::FloatingSelection f;
        f.kind = retas::FloatingKind::General;
        f.same_document_source = true;
        f.layers = std::make_shared<const std::vector<retas::Layer>>(std::vector<retas::Layer>{payload});
        f.sources =
            std::make_shared<const std::vector<retas::FloatingSource>>(std::vector<retas::FloatingSource>{{0, {0}}});
        f.tight_bounds = f.capture_frame = {0, 0, 8, 4};
        if (depth == 24)
            data.active_plane()->common.opacity_mode = 5;
        const auto result = retas::prepare_floating_materialization(data, f);
        check(word(*result.data.active_plane()->raster, 2, 2) == values[3],
              "low-depth native three-pass copy matches independent literal oracle and ignores whitekey");
    }
}
void floating_depths() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto data = retas::make_document(12, 8, depth);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        const std::uint64_t ink = depth == 1    ? 1
                                  : depth == 2  ? 3
                                  : depth == 8  ? 91
                                  : depth == 16 ? 0x6fff
                                  : depth == 24 ? 0x123456
                                  : depth == 32 ? 0xff123456ull
                                                : 0xffff123456789abcull;
        raw(*data.active_plane()->raster, 4, 4, ink);
        raw(*data.active_plane()->raster, 6, 4, ink);
        retas::Document d(data);
        auto mask = std::make_shared<retas::BinaryMask>(12, 8);
        mask->set(4, 4);
        auto selection = retas::rectangle_selection({3, 3, 5, 3}, {}, {12, 8});
        selection.state = retas::SelectionLayerState::Mask;
        selection.mask = mask;
        d.set_region_selection(selection);
        check(d.begin_floating_selection_move("target move"), "seven-depth masked move captures a typed payload");
        check(word(*d.data.active_plane()->raster, 6, 4) == ink, "source mask hole is preserved");
        d.move_floating_selection(2, 1);
        d.finalize_floating_selection();
        check(word(*d.data.active_plane()->raster, 6, 5) == (depth == 64 ? 0xffff121256569a9aull : ink),
              "native writeback shifts low-depth raw words and retains64 high-byte copy semantics");
        const auto loaded = retas::decode_cel(retas::encode_cel(d.data));
        check(word(*loaded.active_plane()->raster, 6, 5) == word(*d.data.active_plane()->raster, 6, 5),
              "moved native bytes survive CEL save and reopen");
        d.undo();
        d.undo();
        check(word(*d.data.active_plane()->raster, 4, 4) == ink && word(*d.data.active_plane()->raster, 6, 4) == ink,
              "capture and materialization undo restore exact source words");
    }
}
}  // namespace
int main() {
    try {
        wand_depths();
        mixed_queries();
        mixed_capture();
        independent_transform_gate();
        foreign_depths();
        vector_queries();
        vector_moves();
        paint_vector_moves();
        mixed_paint_moves();
        extension_moves();
        state4_capture();
        alpha_only_depths();
        targeted_paste();
        clipboard_target_families();
        pure_history_then_vert();
        extension_resource_guards();
        native_target_regressions();
        clipboard_halo_and_clear();
        skipped_setter_storage();
        targeted_depth_conversion();
        optimize_two_bit();
        low_copy_oracles();
        floating_depths();
        std::cout << checks << " selection target checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
