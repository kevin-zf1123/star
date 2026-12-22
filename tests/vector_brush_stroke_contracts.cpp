#include "vector_native_history_fields.hpp"
#include "retas/vector_brush_stroke.hpp"
#include "retas/vector_fill_menu.hpp"
#include "retas/retas_resources.hpp"
#include "../src/tools/vector/vector_brush_stroke.hpp"
#include "../src/vector/render/vector_square_mask_render.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "vector_brush_stroke_fixture.hpp"
#include "vector_brush_interval_fixture.hpp"
#include "vector_brush_pressure_fixture.hpp"
#include "vector_brush_sampling_fixture.hpp"
#include "vector_brush_sampling_state_fixture.hpp"
#include <iostream>
#include <cstdlib>
#include <new>
#include <filesystem>

namespace watch {
void (*callback)(){};
int mutation{};
retas::BinaryMask* mask{};
bool on{}, fail{}, all{};
std::size_t large{}, at{}, largest{}, seen{}, stop_at{};
retas::Document* document{};
std::stop_source* stop{};
}  // namespace watch
void* operator new(std::size_t n) {
    if (watch::all && ++watch::seen == watch::stop_at && watch::stop)
        watch::stop->request_stop();
    if (watch::on)
        watch::largest = std::max(watch::largest, n);
    if (watch::on && n >= 1024 * 1024) {
        ++watch::large;
        if (watch::large == watch::at) {
            if (watch::callback)
                watch::callback();
            if (watch::document) {
                if (watch::mutation == 1)
                    watch::document->data.layers[1].common.field_14 ^= 1;
                else if (watch::mutation == 2)
                    watch::document->data.layers[0].runtime_vector_high_water[0] = 42;
                else if (watch::mutation == 3)
                    watch::mask->set(31, 31, false);
                else if (watch::mutation == 4) {
                    watch::mask->set(31, 31, false);
                    watch::mask->set(31, 31, true);
                } else if (watch::mutation == 5)
                    watch::document->region_selection.carrier_dpi = 72;
                else
                    watch::document->data.current_layer = 1;
            }
            if (watch::stop)
                watch::stop->request_stop();
            if (watch::fail)
                throw std::bad_alloc();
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
#include "vector_brush_click_color_contracts.hpp"
namespace {
using namespace retas;
using retas_test::typed_equal;
int checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
// Independent positional empty-Paint input with nontrivial tails. No edit,
// transfer, mask or target graph builder produces the source/expected fields.
DocumentData fixture(int depth = 32, unsigned family = 0x21200000, unsigned child = 0x22100001, int x = 0, int y = 0) {
    return brsh_oracle::input(depth, family, child, x, y);
}

const std::array<VectorBrushStrokeSample, 5> gesture{
    {{{0, 4}, .2}, {{4, 4}, .4}, {{5, 4.125}, .6}, {{6, 4}, .8}, {{7, 4.125}, .1}}};
BrushToolSettings settings(int pattern = 0, int width = 4) {
    BrushToolSettings s;
    s.width_px = width;
    s.pattern_raw = pattern;
    return s;
}
void inputs() {
    auto owner = fixture().layers[0];
    std::uint64_t work{};
    auto p = vector_brush_detail::accepted_packets(owner, gesture, {}, {work, {}});
    const std::array<VectorFaceVertex, 4> positions{{{80, 66}, {96, 64}, {112, 66}, {112, 66}}};
    check(p.size() == 4, "BRSH pressureOFF pending1 accepts genuine client packets without ERAS averaging");
    for (int i = 0; i < 4; ++i)
        check(p[std::size_t(i)].point == positions[std::size_t(i)] && p[std::size_t(i)].pressure == 1 &&
                  p[std::size_t(i)].mode == (i == 0   ? 1
                                             : i == 3 ? 2
                                                      : 0),
              "BRSH four release moves preserve native duplicate terminal packet");
    const auto t = vector_eraser_stroke_detail::temporary_stroke(owner, 8, false, p, {0, 64}, {}, {}, true);
    VectorLineArchive wanted;
    wanted.high_water = {4, -1, 2, 1, -1, 2};
    wanted.vertices = {{3, {80, 66, {2}}, {}}, {4, {112, 66, {2}}, {}}};
    wanted.subcurves = {{2, {3, 4, 96, 64, 1, {}}, {}}};
    VectorModelCurve m;
    m.flags = 2;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    m.subcurves = {2};
    m.scalars = {80, 64, 113, 67, 72, 56, 121, 75};
    wanted.models = {{1, m, {}}};
    wanted.lines = {{0, {{{1, 1}}, 0x41000000, 0xffff000000000000ull, {72, 56, 121, 75}}, {}}};
    check(encode_vector_line_archive(t.graph) == encode_vector_line_archive(wanted) &&
              t.dirty == VectorBounds{71, 55, 122, 76},
          "actual BRSH release complete sparse Temp graph/H/auxiliary destruction equals native primitive literal");
    owner.common.x = 3;
    owner.common.y = -2;
    VectorBrushStrokeView view;
    view.drawable_origin = {20, 30};
    view.mapper.zoom_units = 8192;
    auto moved = gesture;
    for (auto& q : moved) {
        q.client.x = (q.client.x + 3) * 2 + 20;
        q.client.y = (q.client.y - 2) * 2 + 30;
    }
    auto shifted = vector_brush_detail::accepted_packets(owner, moved, view, {work, {}});
    for (std::size_t i = 0; i < p.size(); ++i)
        check(shifted[i].point == p[i].point, "continuous view/drawable/owner map retains exact local raw input");
    auto q = p;
    q.back().point = {128, 70};
    std::uint64_t storage{};
    auto steps = vector_mask_detail::sample_stroke_packets(q, {0, 64}, storage, {work, {}});
    check(!steps.empty() && steps.back().raw.mode == 2,
          "SamplingOFF uses genuine accuracy0 sampler rather than Polyline substitution");
}
vector_render_detail::StoredLinePlane line(float radius = 8) {
    VectorLineSpan s;
    s.model_index = 0;
    s.start = {64, 64};
    s.control = {80, 66};
    s.end = {88, 65};
    s.half_width = radius;
    s.fixed_width = true;
    auto z = s;
    z.subcurve_index = 1;
    z.start = {88, 65};
    z.control = {96, 64};
    z.end = {112, 66};
    vector_render_detail::StoredLinePlane p;
    p.lines.strokes = {{0, 0, {s, z}}};
    p.line_bounds = {{-128, -128, 2048, 2048}};
    p.model_bounds = {{0, p.line_bounds[0]}};
    return p;
}
void patterns() {
    using namespace vector_render_detail;
    VectorRenderContext c{128, 96, 1, 576, 4, {}, VectorBounds{0, 0, 128, 96}, 1};
    for (bool circle : {false, true}) {
        auto r = render_stored_line_brush_pattern_mask_4x(line(), c, circle);
        auto legacy = render_stored_line_brush_pattern_mask_4x(line(), c, circle, {});
        auto explicit_legacy = render_stored_line_brush_pattern_mask_4x(line(), c, circle, {}, {});
        std::size_t set{};
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 128; ++x) {
                const bool wanted =
                    circle ? ((y == 14 || y == 17) ? x >= 15 && x < 29 : (y == 15 || y == 16) && x >= 14 && x < 30)
                           : y >= 14 && y < 18 && x >= 14 && x < 30;
                check(
                    r.mask.test(x, y) == wanted && legacy.mask.test(x, y) == wanted &&
                        explicit_legacy.mask.test(x, y) == wanted,
                    "configured and legacy brace-initialized BRSH15 masks equal independent Decimal/raw-curve witness");
                set += r.mask.test(x, y);
            }
        check(set == (circle ? 60u : 64u) && r.mask.extent({0, 0, 128, 96}) == Rect{14, 14, 16, 4},
              "BRSH Pattern minimum radius and Circle/Square footprint are exact");
        auto clipped = c;
        clipped.clip = VectorBounds{16, 15, 20, 17};
        auto part = render_stored_line_brush_pattern_mask_4x(line(), clipped, circle);
        check(part.mask.extent({0, 0, 128, 96}) == Rect{16, 15, 4, 2},
              "Pattern per-dab clip obeys actual physical intersection");
        clipped.clip = VectorBounds{1000, 1000, 1001, 1001};
        auto fail = render_stored_line_brush_pattern_mask_4x(line(), clipped, circle);
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 128; ++x)
                check(fail.mask.test(x, y) == r.mask.test(x, y),
                      "540B90 failed outer intersection keeps physical bitmap");
    }
    auto wide = line(80);
    auto& span = wide.lines.strokes[0].spans;
    span.resize(1);
    span[0].start = {64, 128};
    span[0].control = {192, 128};
    span[0].end = {320, 128};
    auto r = render_stored_line_brush_pattern_mask_4x(wide, c, false);
    for (int y = 0; y < 96; ++y)
        for (int x = 0; x < 128; ++x)
            check(r.mask.test(x, y) == (x < 96 && y >= 12 && y < 52),
                  "interval15 unclamped spacing yields3840 bits, interval1 would produce4000");
    for (bool circle : {false, true}) {
        auto edge = line(8);
        auto& spans = edge.lines.strokes[0].spans;
        spans.resize(1);
        auto& s = spans[0];
        s.linear = true;
        s.start = {64, 1016};
        s.end = {65, 1016};
        s.control = s.start;
        c = {512, 512, 1, 576, 4, {}, VectorBounds{0, 0, 512, 512}, 1};
        auto q = render_stored_line_brush_pattern_mask_4x(edge, c, circle);
        check(q.mask.block_present(0, 0) && q.mask.block_present(0, 1) == circle && !q.mask.test(16, 256),
              "SDK Circle nextY retains allocated zero block distinct from Square");
    }
    for (int center : {256, 257}) {
        auto edge = line(8);
        auto& spans = edge.lines.strokes[0].spans;
        spans.resize(1);
        auto& s = spans[0];
        s.linear = true;
        s.start = {double(center * 4), 1016};
        s.end = {double(center * 4 + 1), 1016};
        s.control = s.start;
        c = {512, 512, 1, 576, 4, {}, VectorBounds{0, 0, 512, 512}, 1};
        auto q = render_stored_line_brush_pattern_mask_4x(edge, c, true);
        check(q.mask.block_present(0, 0) && q.mask.block_present(1, 0) && !q.mask.block_present(0, 1) &&
                  q.mask.block_present(1, 1),
              "Circle final NextY retains final row end+1 x across tile boundary");
    }
    auto corner = line(8);
    auto& spans = corner.lines.strokes[0].spans;
    spans.resize(1);
    spans[0].linear = true;
    spans[0].start = {1024, 1016};
    spans[0].end = {1025, 1016};
    spans[0].control = spans[0].start;
    c.clip = VectorBounds{254, 252, 255, 256};
    auto partial = render_stored_line_brush_pattern_mask_4x(corner, c, true);
    check(partial.mask.test(254, 253) && partial.mask.test(254, 254) && partial.mask.block_present(0, 1) &&
              !partial.mask.block_present(1, 1),
          "clipped no-ink Circle rows still advance retained SDK cursor and empty bottom block");
}
void work_literals() {
    for (int pattern : {0, 1}) {
        auto source = fixture(64);
        RasterStrokeTargetContext target;
        target.plane_family = 0x22100001;
        const auto runtime = configure_raster_stroke(settings(pattern), target);
        auto prepared =
            vector_brush_detail::prepare(source.layers[0], runtime, 0x4567abcd23451234ull, gesture, {}, {}, {}, {}, {});
        auto wanted = brsh_oracle::expected_work(pattern, 0x4567abcd23451234ull);
        check(
            prepared.work_owner.specific == wanted.specific &&
                encode_vector_paint_archive(prepared.work) == wanted.specific,
            "complete sparse Work twelve pools/H/MC cached stroke/boundary/Face equal independent native kept-peer closure literal");
        check(modal_detail::common(prepared.work_owner.common, wanted.common) && prepared.work_owner.planes.size() == 2,
              "fresh Work header metadata is32-bit independently of requested64-bit target");
        for (int plane = 0; plane < 2; ++plane)
            check(prepared.work_owner.planes[plane].family == wanted.planes[plane].family &&
                      modal_detail::common(prepared.work_owner.planes[plane].common, wanted.planes[plane].common) &&
                      prepared.work_owner.planes[plane].specific == wanted.planes[plane].specific,
                  "complete Work Paint/PureLine zero-dimension metadata and live ownership equal primitive");
        check(prepared.temporary.dirty == VectorBounds{47, 31, 146, 100} &&
                  prepared.bitmap.trace_clip == VectorBounds{10, 6, 37, 26},
              "real client release rawTemp dirty and trunc raw/4 traceclip retain separate native channels");
        check(prepared.conversion.temporary_lines &&
                  prepared.conversion.temporary_lines->array == std::vector<int>{0} &&
                  prepared.conversion.temporary_lines->count == 0 && prepared.conversion.temporary_lines->cursor == 0 &&
                  prepared.conversion.temporary_lines->high == -1 &&
                  !prepared.conversion.temporary_lines->native_archive_would_fail,
              "single actual WorkLC soft cleanup retains complete native allocator/header terminal state");
    }
}
void public_paths() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u})
                for (int pattern : {INT32_MIN, -7, -1, 0, 1, 2, 3, INT32_MAX}) {
                    const int shape = pattern == 1 ? 1 : 0;
                    RasterStrokeTargetContext target;
                    target.plane_family = child;
                    const auto runtime = configure_raster_stroke(settings(pattern), target);
                    check(runtime.pattern_raw == pattern &&
                              runtime.pattern == (shape ? RasterStrokePattern::Circle : RasterStrokePattern::Square),
                          "full raw Brush Pattern is preserved and only raw1 lowers to Circle");
                    const auto source = fixture(depth, family, child);
                    Document d(source);
                    const auto before = encode_cel(d.data);
                    auto r = execute_vector_brush_stroke(d, settings(pattern), 0x4567abcd23451234ull, gesture);
                    check(r.accepted && r.performed && r.storage_changed && r.history_recorded && r.error.empty(),
                          "actual client BRSH release drives complete Work/copy/history on Paint/Select aliases32/64");
                    check(
                        r.source_dirty == VectorBounds{47, 31, 146, 100} &&
                            r.context_dirty == VectorBounds{48, 32, 133, 93} &&
                            r.history_dirty == VectorBounds{32, 16, 149, 109} && r.dirty == Rect{1, 0, 9, 7} &&
                            r.document_damage == r.dirty,
                        "actual Temp source and original converter/native inflated history channels equal independent raw literals; modern bounded publication union is conservative");
                    const auto wanted = brsh_oracle::expected(source, shape, 0x4567abcd23451234ull);
                    check(
                        encode_cel(d.data) == encode_cel(wanted) &&
                            d.data.layers[0].runtime_vector_high_water == wanted.layers[0].runtime_vector_high_water,
                        "complete destination twelve pools/ownership/cache/tails/runtimeH match independent positional primitive");
                    const auto after = encode_cel(d.data);
                    check(after != before && encode_cel(decode_cel(after)) == after,
                          "complete BRSH destination CEL/save-reopen is stable");
                    check(modal_detail::common(d.data.layers[0].common, source.layers[0].common) &&
                              d.data.layers[0].suffix == source.layers[0].suffix &&
                              d.data.layers[0].planes[0].suffix == source.layers[0].planes[0].suffix &&
                              d.data.preview == source.preview,
                          "BRSH retains target metadata and unknown tails");
                    const auto a = decode_vector_paint_archive(d.data.layers[0]);
                    check(a.faces.size() == 1 && a.faces[0].value.color == 0x4567abcd23451234ull &&
                              a.base.lines.empty(),
                          "final Face retains full requested Color64 and temporary LCs do not enter target");
                    for (int precision : {32, 64}) {
                        const auto pixels = d.data.composite(precision);
                        for (int y = 0; y < 24; ++y)
                            for (int x = 0; x < 32; ++x)
                                check(pixels.pixel(x, y) ==
                                          brsh_oracle::pixel(x, y, precision, shape, 0x4567abcd23451234ull),
                                      "every RGBA32/64 sample matches independent Q8/AA2 fixture");
                    }
                    const auto word = d.data.composite(64);
                    check(word.pixel(6, 4).a > 0, "actual complete vector consumer renders finished BRSH Face");
                    d.undo();
                    check(typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                          "one BRSH release owns one exact Undo");
                    d.redo();
                    check(typed_equal(d.data, decode_cel(after)), "Redo restores complete CEL/H destination");
                    auto copy = source;
                    auto applied = apply_vector_brush_stroke(copy, settings(pattern), 0x4567abcd23451234ull, gesture);
                    check(applied.accepted && !applied.history_recorded && encode_cel(copy) == after,
                          "direct DocumentData apply and public Document execute agree on full persistent output");
                    Document alpha(source);
                    const auto transparent =
                        execute_vector_brush_stroke(alpha, settings(pattern), 0x0000abcd23451234ull, gesture);
                    check(transparent.storage_changed && transparent.history_recorded &&
                              decode_vector_paint_archive(alpha.data.layers[0]).faces[0].value.color ==
                                  0x0000abcd23451234ull,
                          "requested alpha0 still creates real Face/CEL/history through nonzero temporary raster seed");
                    for (int y = 0; y < 24; ++y)
                        for (int x = 0; x < 32; ++x)
                            check(alpha.data.composite_pixel(x, y).a == 0,
                                  "alpha0 functional output preserves transparent RGBA throughout page");
                }
}
void existing_material_intersection(bool color_mask = false) {
    for (int depth : {32, 64})
        for (int pattern : {0, 1}) {
            // Both source and expected pixels come from the independent primitive:
            // painting the identical boundary replaces its blue material with red.
            // MaskON Down is inside the independent blue contour; its initial packet
            // is pending, so later accepted Temp/Work geometry remains identical.
            auto source = brsh_oracle::expected(fixture(depth), pattern, 0xffffffff00000000ull);
            Document d(source);
            const auto before = encode_cel(source);
            auto s = settings(pattern);
            s.mask_mode_raw = color_mask;
            auto input = gesture;
            if (color_mask)
                input[0].client = {5, 4};
            auto result = execute_vector_brush_stroke(d, s, brsh_oracle::red, input);
            check(
                result.accepted && result.performed && result.history_recorded && result.storage_changed,
                "real preexisting Face and coincident boundary invoke source intersection/repair/material replacement");
            const auto a = decode_vector_paint_archive(d.data.layers[0]);
            check(a.faces.size() == 1 && a.faces[0].value.color == brsh_oracle::red && a.base.lines.empty(),
                  "coincident old material is replaced without retaining old Face or temporary LC ownership");
            for (int precision : {32, 64}) {
                const auto image = d.data.composite(precision);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(image.pixel(x, y) == brsh_oracle::pixel(x, y, precision, pattern, brsh_oracle::red),
                              "existing-boundary repair every RGBA32/64 pixel equals independent new material oracle");
            }
            const auto after = encode_cel(d.data);
            const auto loaded_save = encode_cel(decode_cel(after));
            check(encode_cel(decode_cel(loaded_save)) == loaded_save,
                  "existing-material repair preserves stable persistent topology after native load reconstructs H");
            d.undo();
            check(typed_equal(d.data, decode_cel(before)),
                  "actual material intersection Undo restores all original twelve pools and tails");
            d.redo();
            check(typed_equal(d.data, decode_cel(after)),
                  "actual material intersection Redo restores all repaired topology and materials");
        }
}
void selection_paths() {
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane, SelectionLayerState::Rectangle,
                       SelectionLayerState::Mask, SelectionLayerState::VectorIndicated}) {
        auto source = fixture();
        Document d(source);
        RegionSelection selection;
        selection.state = state;
        selection.bounds = {6, 3, 2, 3};
        selection.carrier_size = {32, 24};
        if (state == SelectionLayerState::Mask || state == SelectionLayerState::VectorIndicated) {
            auto m = std::make_shared<BinaryMask>(32, 24);
            for (int y = 3; y < 6; ++y)
                for (int x = 6; x < 8; ++x)
                    m->set(x, y);
            selection.mask = m;
        }
        d.region_selection = selection;
        const auto before = encode_cel(d.data);
        auto r = execute_vector_brush_stroke(d, settings(), 0xffff00000000ffffull, gesture);
        check(r.accepted && r.error.empty(),
              "BRSH state0..4 takes real raster selection before contour tracing, state4 needs no208 cache");
        const auto saved = d.region_selection;
        const auto after = encode_cel(d.data);
        if (r.history_recorded) {
            d.undo();
            check(typed_equal(d.data, decode_cel(before)) && d.region_selection == saved,
                  "BRSH history preserves actual runtime selection");
            d.redo();
            check(typed_equal(d.data, decode_cel(after)) && d.region_selection == saved,
                  "BRSH Redo preserves runtime selection");
        }
        selection.state = SelectionLayerState::Rectangle;
        selection.bounds = {25, 20, 2, 2};
        d.region_selection = selection;
        const auto current = encode_cel(d.data);
        r = execute_vector_brush_stroke(d, settings(), 0xffff00000000ffffull, gesture);
        check(r.accepted && !r.performed && !r.history_recorded && encode_cel(d.data) == current,
              "disjoint original4x selection clip aborts before trace and publication");
    }
}
void selection_effective_clip() {
    auto source = fixture();
    RegionSelection sparse;
    sparse.state = SelectionLayerState::Mask;
    sparse.bounds = {6, 3, 2, 3};
    sparse.carrier_size = {32, 24};
    auto within = std::make_shared<BinaryMask>(32, 24), all = std::make_shared<BinaryMask>(32, 24);
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 32; ++x) {
            all->set(x, y);
            if (sparse.bounds.contains(x, y))
                within->set(x, y);
        }
    sparse.mask = within;
    auto stray = sparse;
    stray.mask = all;
    RasterStrokeTargetContext target;
    target.plane_family = 0x22100001;
    const auto runtime = configure_raster_stroke(settings(), target);
    auto one = vector_brush_detail::prepare(source.layers[0], runtime, 0xffff00000000ffffull, gesture, {}, sparse,
                                            {32, 24}, {}, {});
    auto two = vector_brush_detail::prepare(source.layers[0], runtime, 0xffff00000000ffffull, gesture, {}, stray,
                                            {32, 24}, {}, {});
    check(one.bitmap.trace_clip == VectorBounds{24, 12, 32, 24} && two.bitmap.trace_clip == one.bitmap.trace_clip,
          "native selection mutates effective4x trace clip while keeping original cleanup working rectangle");
    check(encode_vector_paint_archive(one.work) == encode_vector_paint_archive(two.work) &&
              one.work_owner.specific == two.work_owner.specific,
          "reported bounds prevent stray selected backing bits from entering Work contours");
    auto a = source, b = source;
    auto ra = apply_vector_brush_stroke(a, settings(), 0xffff00000000ffffull, gesture, {}, sparse);
    auto rb = apply_vector_brush_stroke(b, settings(), 0xffff00000000ffffull, gesture, {}, stray);
    check(ra.accepted && rb.accepted && encode_cel(a) == encode_cel(b),
          "actual public state3 effective clip is independent of selected bits outside bounds");
    stray.state = SelectionLayerState::VectorIndicated;
    b = source;
    rb = apply_vector_brush_stroke(b, settings(), 0xffff00000000ffffull, gesture, {}, stray);
    check(rb.accepted && encode_cel(a) == encode_cel(b),
          "state4 actual raster backing shares native PRETRACE ROI policy");
}
void origins_and_zero_face() {
    for (int depth : {32, 64}) {
        auto source = fixture(depth, 0x21200000, 0x22100001, 3, -2);
        auto moved = gesture;
        for (auto& p : moved) {
            p.client.x += 3;
            p.client.y -= 2;
        }
        RasterStrokeTargetContext target;
        target.plane_family = 0x22100001;
        const auto runtime = configure_raster_stroke(settings(), target);
        auto prepared =
            vector_brush_detail::prepare(source.layers[0], runtime, 0xffff00000000ffffull, moved, {}, {}, {}, {}, {});
        check(prepared.temporary.owner.common.x == 3 && prepared.temporary.owner.common.y == -2 &&
                  prepared.work_owner.common.x == 3 && prepared.work_owner.common.y == -2 &&
                  prepared.work_owner.common.depth == 32 && prepared.work.border.common.depth == 0 &&
                  prepared.work_owner.planes[0].common.depth == 0 && prepared.work_owner.planes[1].common.depth == 0 &&
                  prepared.temporary.owner.planes[0].common.depth == 0,
              "actual Temp/Work preserve owner origin independently, Work depth remains32 even target64");
        check(prepared.work.base.lines.empty() && prepared.conversion.temporary_lines &&
                  prepared.conversion.temporary_lines->count == 0,
              "real Work normalization records exact temporaryLC cleanup instead of retaining Main geometry");
        Document d(source);
        auto r = execute_vector_brush_stroke(d, settings(), 0xffff00000000ffffull, moved);
        check(r.accepted && r.history_recorded && d.data.composite(64).pixel(9, 2).a > 0 &&
                  r.document_damage.x == r.dirty.x + 3 && r.document_damage.y == r.dirty.y - 2,
              "nonzero origin genuineclientrelease reaches actual consumer and translated damage");
        auto tiny = fixture(depth);
        Document e(tiny);
        const auto before = encode_cel(e.data);
        r = execute_vector_brush_stroke(e, settings(0, 1), 0xffff00000000ffffull, gesture);
        check(r.accepted && r.performed && r.storage_changed && r.history_recorded &&
                  decode_vector_paint_archive(e.data.layers[0]).faces.empty() && encode_cel(e.data) != before,
              "traceLC result withzero Work Faces still copies allBorder/Regions and records positivecontext history");
        e.undo();
        check(typed_equal(e.data, decode_cel(before)), "zeroFace nativecopy H residue remains exactly undoable");
    }
    Document click(fixture());
    const std::array<VectorBrushStrokeSample, 1> point{{{{5, 4}, 1}}};
    auto r = execute_vector_brush_stroke(click, settings(), 0xffff00000000ffffull, point);
    check(r.accepted && r.performed && r.history_recorded &&
              decode_vector_paint_archive(click.data.layers[0]).faces.size() == 1,
          "one actual click uses release nudge and creates native short stroke, not rectangular fill");
}
void owner_carriers() {
    for (int depth : {32, 64})
        for (int pattern : {0, 1})
            for (auto size : std::array<std::array<int, 2>, 2>{{{16, 12}, {48, 40}}}) {
                auto source = fixture(depth, 0x21200000, 0x22100001, 3, -2);
                source.layers[0].common.width = size[0];
                source.layers[0].common.height = size[1];
                auto points = gesture;
                for (auto& q : points) {
                    q.client.x += 3;
                    q.client.y -= 2;
                }
                const auto wanted = brsh_oracle::expected(source, pattern);
                Document d(source);
                RegionSelection selection = rectangle_selection({0, 0, 32, 24}, {3, -2}, {32, 24});
                d.region_selection = selection;
                const auto r = execute_vector_brush_stroke(d, settings(pattern), brsh_oracle::red, points);
                check(r.accepted && r.history_recorded && encode_cel(d.data) == encode_cel(wanted),
                      "actual smaller/larger owner carrier publishes complete independent Brush CEL at nonzero XY");
                const auto image = d.data.composite(depth);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(image.pixel(x, y) == brsh_oracle::pixel(x - 3, y + 2, depth, pattern),
                              "non-page Brush carrier whole RGBA matches independent translated oracle");
                check(encode_cel(decode_cel(encode_cel(d.data))) == encode_cel(wanted),
                      "non-page Brush result saves and reopens byte-exactly");
                d.undo();
                check(typed_equal(d.data, source) && d.region_selection == selection,
                      "non-page Brush Undo retains typed source and independent selection carrier");
                d.redo();
                check(typed_equal(d.data, wanted), "non-page Brush Redo retains typed output");
            }
}
void alpha_targets() {
    constexpr std::uint64_t input = 0x123456789abcdef0ull;
    // Independent native packed luma: input R=def0,G=9abc,B=5678.
    constexpr std::uint64_t y = (4897ull * 0xdef0 + 9611ull * 0x9abc + 1876ull * 0x5678) >> 14;
    constexpr std::uint64_t projected = (y << 48) | 0x0000ffffffffffffull;
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x22100001u, 0x22100002u})
                for (int owner_mode : {1, 4})
                    for (int child_mode : {1, 2, 3, 4, 5})
                        for (int density : {0, 50, 100}) {
                            auto source = fixture(depth, family, alias);
                            source.layers[0].common.opacity_mode = owner_mode;
                            source.layers[0].planes[0].common.opacity_mode = child_mode;
                            source.layers[0].planes[0].common.opacity = density;
                            Document doc(source);
                            const auto r = execute_vector_brush_stroke(doc, settings(), input, gesture);
                            check(r.accepted && r.performed && r.history_recorded,
                                  "Brush admits both Paint aliases with independent owner/child alpha mode");
                            const auto a = decode_vector_paint_archive(doc.data.layers[0]);
                            check(!a.faces.empty(), "Brush alpha target emits persistent Faces");
                            for (const auto& face : a.faces)
                                check(
                                    face.value.color == (child_mode == 4 ? projected : input),
                                    "Brush child4 stores white RGB with luma alpha; owner4 alone retains complete Color64");
                            const auto after = encode_cel(doc.data);
                            check(encode_cel(decode_cel(after)) == after && !doc.data.has_unrendered_content(),
                                  "Brush mode4 complete archive reopens through real Document consumer");
                            for (int precision : {32, 64}) {
                                const auto image = doc.data.composite(precision);
                                for (int yy = 0; yy < 24; ++yy)
                                    for (int x = 0; x < 32; ++x)
                                        check(
                                            image.pixel(x, yy) ==
                                                brsh_oracle::pixel(x, yy, precision, 0,
                                                                   child_mode == 4 ? projected : input),
                                            "all Paint child modes and densities retain independent full RGBA material output");
                            }
                            doc.undo();
                            check(typed_equal(doc.data, source), "Brush mode4 Undo restores complete source");
                            doc.redo();
                            check(encode_cel(doc.data) == after, "Brush mode4 Redo restores complete output");
                            auto direct = source;
                            const auto result = apply_vector_brush_stroke(direct, settings(), input, gesture);
                            check(result.accepted && encode_cel(direct) == after,
                                  "Brush mode4 direct apply matches document publication");
                        }
}
void owner_terminals() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x22100001u, 0x22100002u})
                for (int mode : {1, 2, 3, 4, 5})
                    for (int density : {0, 1, 50, 100}) {
                        if (density == 100 && (mode == 1 || mode == 4))
                            continue;  // existing normal2 oracle owns these profiles
                        auto source = fixture(depth, family, alias);
                        source.layers[0].common.opacity_mode = mode;
                        source.layers[0].common.opacity = density;
                        Document doc(source);
                        const auto r = execute_vector_brush_stroke(doc, settings(), brsh_oracle::red, gesture);
                        if (!r.accepted)
                            std::cerr << r.error << '\n';
                        check(
                            r.accepted && r.history_recorded && !doc.data.has_unrendered_content(),
                            "Brush owner modes1..5 and density0..100 publish renderable native whole-document results");
                        const auto wanted = brsh_oracle::expected(source);
                        check(encode_cel(doc.data) == encode_cel(wanted),
                              "owner terminal metadata never changes independent Brush geometry or stored Color64");
                        for (int target : {32, 64}) {
                            const auto image = doc.data.composite(target),
                                       exported = render_retas_image_base(doc.data, target);
                            const auto alpha = mode == 2      ? (target == 32 ? 65535 : 255)
                                               : target == 32 ? (density == 0    ? 0
                                                                 : density == 1  ? 3
                                                                 : density == 50 ? 127
                                                                                 : 255) *
                                                                    257
                                                              : (density == 0    ? 0
                                                                 : density == 1  ? 655
                                                                 : density == 50 ? 32767
                                                                                 : 65535);
                            check(image.pixel(6, 4) == Pixel{65535, 0, 0, std::uint16_t(alpha)},
                                  "Brush interior uses independent typed owner density or opaque terminal");
                            check(image.pixel(0, 0) ==
                                      (mode == 2 ? Pixel{65535, 65535, 65535, std::uint16_t(target == 32 ? 65535 : 255)}
                                                 : Pixel{}),
                                  "Brush opaque mode covers the fresh request outside geometry");
                            check(image.same_pixels(exported),
                                  "new Brush owner profiles use the same whole-document image and composite route");
                            if (target == 32)
                                check(doc.data.composite_pixel(6, 4) == image.pixel(6, 4),
                                      "Brush point query retains the native owner terminal");
                        }
                        const auto after = encode_cel(doc.data);
                        doc.undo();
                        check(typed_equal(doc.data, source), "extended Brush owner Undo restores native source fields");
                        doc.redo();
                        check(encode_cel(doc.data) == after,
                              "extended Brush owner Redo restores native output and metadata");
                        const auto fill = execute_vector_fill_menu(doc, {});
                        check(!fill.accepted && !fill.error.empty() && encode_cel(doc.data) == after,
                              "Brush owner extension does not silently broaden ordinary Fill metadata");
                    }
    for (bool page_limit : {false, true}) {
        auto source = fixture(64);
        source.layers[0].common.opacity = 50;
        if (page_limit)
            source.base = make_document(8000, 8000, 64, 144).base;
        else {
            auto sibling = source.layers[0];
            sibling.family = 0x40004000;
            sibling.planes.clear();
            source.layers.push_back(sibling);
        }
        Document doc(source);
        doc.transact("old terminal Redo", [](auto& q) { q.trailing.push_back(9); });
        doc.undo();
        const auto before = modal_detail::frozen(doc.data, {});
        const auto generation = doc.state_generation();
        const auto r = execute_vector_brush_stroke(doc, settings(), brsh_oracle::red, gesture);
        if (page_limit) {
            check(r.accepted && r.history_recorded, "large page accepts a small editable brush owner");
            doc.undo();
            check(typed_equal(doc.data, before), "large page brush undo restores input");
            continue;
        }
        check(!r.accepted && !r.error.empty() && !r.history_recorded && modal_detail::data_same(doc.data, before) &&
                  doc.state_generation() == generation && !doc.can_undo() && doc.can_redo(),
              "unsupported whole stack preserves Brush source and real old Redo");
        doc.redo();
        check(doc.data.trailing.back() == 9, "refused owner terminal leaves prior Redo executable");
    }
}
void rejection() {
    for (int kind = 0; kind < 16; ++kind) {
        Document d(fixture());
        auto s = settings();
        if (kind == 0) {
            s.sampling_on = true;
            s.sampling_level = 0;
        }
        if (kind == 1)
            s.stationary_repeat = true;
        if (kind == 2)
            s.pressure_on_opacity = true;
        if (kind == 3)
            s.fade_on = true;
        if (kind == 4)
            s.hardness = 50;
        if (kind == 5)
            s.tool_kind = RasterStrokeTool::Airbrush;
        if (kind == 6)
            s.auxiliary_54_raw = 1;
        if (kind == 7)
            s.writeback_mode_raw = 1;
        if (kind == 8)
            d.data.layers[0].planes[0].common.opacity_mode = 0;
        if (kind == 9)
            d.data.layers[0].common.flags[0] = 1;
        if (kind == 10)
            s.mask_mode_raw = 2;
        if (kind == 11)
            d.data.layers[0].common.width = 0;
        if (kind == 12)
            d.data.layers[0].common.opacity = -1;
        if (kind == 13)
            d.data.layers[0].common.opacity = 101;
        if (kind == 14)
            d.data.layers[0].common.opacity_mode = 0;
        if (kind == 15)
            d.data.layers[0].common.opacity_mode = 6;
        d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
        d.undo();
        const auto before = encode_cel(d.data);
        auto r = execute_vector_brush_stroke(d, s, 0xffff00000000ffffull, gesture);
        check(!r.accepted && !r.error.empty() && !r.history_recorded && encode_cel(d.data) == before && d.can_redo(),
              "unsupported native/provider profile rejects before publishing and preserves oldRedo");
        d.redo();
        check(d.data.preview.back() == 7, "rejected brush leaves actual oldRedo replayable");
    }
    std::stop_source stop;
    stop.request_stop();
    Document d(fixture());
    auto r = execute_vector_brush_stroke(d, settings(), 0, gesture, {}, stop.get_token());
    check(r.cancelled && !r.accepted && !d.can_undo(), "pre-cancelled BRSH has no history");
}
void borrowed_graph_and_cancel() {
    for (int entry = 0; entry < 2; ++entry) {
        auto source = fixture();
        auto a = decode_vector_paint_archive(source.layers[0]);
        for (int id = 0; id < 4096; ++id)
            a.gradnodes.push_back({id, {}, {}});
        a.face_high_water[3] = 4095;
        source.layers[0].specific = encode_vector_paint_archive(a);
        source.layers[0].common.suffix.resize(2 * 1024 * 1024, 0x62);
        Document d(source);
        d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
        d.undo();
        const auto before = encode_cel(d.data);
        watch::on = true;
        watch::large = watch::largest = 0;
        watch::at = 1;
        watch::fail = true;
        auto r = entry ? execute_vector_brush_stroke(d, settings(), 0, gesture)
                       : apply_vector_brush_stroke(d.data, settings(), 0, gesture);
        watch::on = watch::fail = false;
        check(!r.accepted && !r.error.empty() && watch::large >= 1 && encode_cel(d.data) == before && d.can_redo(),
              "large graph preserves redo when allocation fails");
    }
    for (int at : {1, 2, 3}) {
        auto source = fixture();
        source.preview.resize(2 * 1024 * 1024, 0x63);
        Document d(source);
        d.transact("old", [](DocumentData& q) { q.preview[0] = 7; });
        d.undo();
        const auto before = encode_cel(d.data);
        const auto h = d.data.layers[0].runtime_vector_high_water;
        std::stop_source stop;
        watch::on = true;
        watch::large = watch::largest = 0;
        watch::at = at;
        watch::stop = &stop;
        auto r = execute_vector_brush_stroke(d, settings(), 0, gesture, {}, stop.get_token());
        watch::on = false;
        watch::stop = nullptr;
        check(
            r.cancelled && !r.accepted && !r.history_recorded && encode_cel(d.data) == before &&
                d.data.layers[0].runtime_vector_high_water == h && d.can_redo(),
            "capture/candidate/transactionrollback allocation-delivered cancellation preserves complete source/H/oldRedo");
        d.redo();
        check(d.data.preview[0] == 7, "actual oldRedo remains replayable after late BRSH cancellation");
    }
}
void publication() {
    for (int at : {1, 2, 3})
        for (bool fail : {false, true}) {
            auto source = fixture();
            source.preview.resize(2 * 1024 * 1024, 0x7a);
            source.layers.push_back(make_document(32, 24, 32, 144).layers[0]);
            Document d(source);
            d.transact("old", [](DocumentData& q) { q.layers[0].common.name.push_back(7); });
            d.undo();
            auto expected = d.data;
            if (!fail)
                expected.current_layer = 1;
            watch::on = true;
            watch::fail = fail;
            watch::large = watch::largest = 0;
            watch::at = at;
            watch::document = fail ? nullptr : &d;
            auto r = execute_vector_brush_stroke(d, settings(), 0xffff00000000ffffull, gesture);
            watch::on = watch::fail = false;
            watch::document = nullptr;
            check(
                !r.accepted && !r.history_recorded && modal_detail::data_same(d.data, expected) && d.can_redo() &&
                    !d.can_undo(),
                "capture/candidate/rollback allocation failure or actual late owner change preserves full live CEL/H and oldRedo");
            d.redo();
            check(d.data.layers[0].common.name.back() == 7, "actual oldRedo survives late Brush rejection");
        }
    for (int entry = 0; entry < 2; ++entry) {
        auto source = fixture();
        source.layers[0].common.suffix.resize(2 * 1024 * 1024, 0x62);
        source.layers.push_back(fixture().layers[0]);
        Document d(source);
        auto expected = source;
        expected.current_layer = 1;
        watch::on = true;
        watch::large = watch::largest = 0;
        watch::at = 1;
        watch::document = &d;
        auto r = entry ? execute_vector_brush_stroke(d, settings(), 0, gesture)
                       : apply_vector_brush_stroke(d.data, settings(), 0, gesture);
        watch::on = false;
        watch::document = nullptr;
        check(r.stale && !r.accepted && modal_detail::data_same(d.data, expected),
              "initial target ordinals precede owning Layer allocation, including direct apply");
    }
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
        Document d(fixture());
        d.data.original = std::make_shared<const Bytes>(2ull * 1024 * 1024, 0);
        d.region_selection.state = state;
        d.region_selection.mask = std::make_shared<const BinaryMask>(20000, 10000);
        watch::on = watch::fail = true;
        watch::at = 1;
        watch::large = watch::largest = 0;
        auto r = execute_vector_brush_stroke(d, settings(), 0, gesture);
        watch::on = watch::fail = false;
        check(!r.accepted && watch::large >= 1 && !d.can_undo(),
              "failed large allocation leaves brush history unchanged");
    }
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
        Document d(fixture());
        d.region_selection.state = state;
        d.region_selection.mask = std::make_shared<const BinaryMask>(8000, 8000);
        watch::on = watch::fail = true;
        watch::at = 1;
        watch::large = watch::largest = 0;
        auto r = execute_vector_brush_stroke(d, settings(), 0, gesture);
        watch::on = watch::fail = false;
        check(!r.accepted && watch::large >= 1 && !d.can_undo(),
              "failed large allocation leaves brush history unchanged");
    }
    for (int kind = 0; kind < 3; ++kind) {
        auto source = fixture();
        auto huge = std::make_shared<Bytes>(2ull * 1024 * 1024, 0);
        if (kind == 0)
            source.original = huge;
        if (kind == 1) {
            auto nested = std::make_shared<DocumentData>();
            nested->preview = *huge;
            source.original_content = nested;
        }
        if (kind == 2) {
            auto other = make_document(32, 24, 32, 144).layers[0];
            other.planes[0].raster->tiles[{0, 0}] = huge;
            source.layers.push_back(std::move(other));
        }
        Document d(source);
        watch::on = watch::fail = true;
        watch::at = 1;
        watch::large = watch::largest = 0;
        auto r = execute_vector_brush_stroke(d, settings(), 0, gesture);
        watch::on = watch::fail = false;
        check(!r.accepted && watch::large >= 1 && !d.can_undo(),
              "failed large allocation leaves brush history unchanged");
    }
}
void configured_intervals() {
    for (int interval : {INT32_MIN, -1, 0, 1, 25, 100, 1000, 1001, INT32_MAX})
        for (int pattern : {0, 1}) {
            // This fixed-width short gesture has the same unique centers for <=0
            // and1; >1000 emits only its first dab. This is not a general interval map.
            const int oracle_interval = interval <= 0 ? 1 : interval > 1000 ? 1000 : interval;
            auto s = settings(pattern);
            s.interval = interval;
            auto source = fixture();
            RasterStrokeTargetContext target;
            target.plane_family = 0x22100001;
            auto prepared = vector_brush_detail::prepare(source.layers[0], configure_raster_stroke(s, target),
                                                         brsh_oracle::red, gesture, {}, {}, {}, {}, {});
            if (interval == 0) {
                auto positive = s;
                positive.interval = 1;
                const auto reference =
                    vector_brush_detail::prepare(source.layers[0], configure_raster_stroke(positive, target),
                                                 brsh_oracle::red, gesture, {}, {}, {}, {}, {});
                check(
                    prepared.bitmap.costs.storage == reference.bitmap.costs.storage &&
                        prepared.bitmap.costs.work == reference.bitmap.costs.work + 576,
                    "zero interval repeats the sample-pair join stamp: two passes charge the independent 2*16*18 work increment");
            }
            VectorLineArchive temp;
            temp.high_water = {4, -1, 2, 1, -1, 2};
            temp.vertices = {{3, {80, 66, {2}}, {}}, {4, {112, 66, {2}}, {}}};
            temp.subcurves = {{2, {3, 4, 96, 64, 1, {}}, {}}};
            VectorModelCurve model;
            model.flags = 2;
            model.line = 0;
            model.targets = {-1, -1};
            model.crosspoints = {-1, -1};
            model.subcurves = {2};
            model.scalars = {80, 64, 113, 67, 48, 32, 145, 99};
            temp.models = {{1, model, {}}};
            temp.lines = {{0, {{{1, 1}}, 0x42000000, 0xffff000000000000ull, {48, 32, 145, 99}}, {}}};
            check(
                encode_vector_line_archive(prepared.temporary.graph) == encode_vector_line_archive(temp),
                "every configured interval retains complete genuine width4 Temp graph, sparse identities and H literal");
            const auto literal = brsh_interval_oracle::bytes(oracle_interval, pattern, ".mask.bin");
            Reader mask(literal);
            check(mask.u32() == 128 && mask.u32() == 96 && mask.u32() == 1 && mask.i32() == 0 && mask.i32() == 0,
                  "independent interval mask dimensions and allocated cursor block");
            const auto rows = mask.take(96 * 16);
            std::size_t bits{};
            for (int y = 0; y < 96; ++y)
                for (int x = 0; x < 128; ++x) {
                    const bool want = rows[std::size_t(y * 16 + x / 8)] & (128u >> (x % 8));
                    check(prepared.bitmap.mask.test(x, y) == want,
                          "every actual configured interval mask bit matches independent raw pattern oracle");
                    bits += want;
                }
            check(!mask.remaining() && prepared.bitmap.mask.block_present(0, 0) &&
                      bits == std::size_t(pattern ? (interval < 100 ? 340 : 212) : (interval < 100 ? 384 : 256)),
                  "configured interval changes the full footprint and preserves native block presence");
            check(prepared.work_owner.specific ==
                          brsh_interval_oracle::bytes(oracle_interval, pattern, ".work.specific.bin") &&
                      encode_vector_paint_archive(prepared.work) == prepared.work_owner.specific,
                  "actual sparse Work twelve pools/H/caches/tails match full independent interval literal");
            const auto wanted_work = brsh_interval_oracle::work(oracle_interval, pattern);
            check(modal_detail::common(prepared.work_owner.common, wanted_work.common) &&
                      prepared.work_owner.family == wanted_work.family &&
                      prepared.work_owner.current_plane == wanted_work.current_plane &&
                      prepared.work_owner.planes.size() == wanted_work.planes.size(),
                  "complete Work owner metadata matches independent layer framing");
            for (std::size_t p = 0; p < wanted_work.planes.size(); ++p)
                check(prepared.work_owner.planes[p].family == wanted_work.planes[p].family &&
                          modal_detail::common(prepared.work_owner.planes[p].common, wanted_work.planes[p].common) &&
                          prepared.work_owner.planes[p].specific == wanted_work.planes[p].specific,
                      "complete interval Work children retain native black Line and Paint ownership");
            for (int depth : {32, 64})
                for (unsigned family : {0x21200000u, 0x20800000u})
                    for (unsigned child : {0x22100001u, 0x22100002u}) {
                        source = fixture(depth, family, child);
                        Document d(source);
                        const auto before = encode_cel(d.data);
                        const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, gesture);
                        const int right = interval < 100 ? 141 : 109;
                        check(
                            r.accepted && r.performed && r.storage_changed && r.history_recorded && r.error.empty(),
                            "public configured interval release executes full Temp/mask/Work/copy/history on every target alias");
                        check(
                            r.source_dirty == VectorBounds{47, 31, 146, 100} &&
                                r.context_dirty == VectorBounds{48, 32, right, 93} &&
                                r.history_dirty == VectorBounds{32, 16, right + 16, 109} &&
                                r.dirty == Rect{1, 0, 9, 7} && r.document_damage == r.dirty,
                            "interval preserves original source damage while converter/history bounds match actual new footprint");
                        const auto after = encode_cel(d.data);
                        const auto want = brsh_interval_oracle::cel(oracle_interval, pattern, depth, family, child);
                        check(
                            after == want && encode_cel(decode_cel(after)) == want,
                            "complete canonical interval destination CEL and save/reopen match independent framing and thumbnail");
                        check(
                            d.data.layers[0].specific ==
                                brsh_interval_oracle::bytes(oracle_interval, pattern, ".destination.specific.bin"),
                            "all twelve destination graph pools/H/metadata/suffixes match independent source-copy literal");
                        const int n = pattern ? 7 : interval < 100 ? 6 : 5;
                        auto runtime = source.layers[0].runtime_vector_high_water;
                        for (auto [slot, h] : std::array<std::pair<int, int>, 6>{
                                 {{0, n - 1}, {2, n - 1}, {3, 0}, {6, 0}, {7, 2}, {8, 0}}})
                            runtime[std::size_t(slot)] = h;
                        check(
                            d.data.layers[0].runtime_vector_high_water == runtime,
                            "complete optional runtime H preserves untouched lanes and publishes all actual allocation lanes");
                        for (int precision : {32, 64}) {
                            const auto rgba = brsh_interval_oracle::bytes(oracle_interval, pattern,
                                                                          ".rgba" + std::to_string(precision) + ".bin");
                            const auto image = d.data.composite(precision);
                            for (int y = 0; y < 24; ++y)
                                for (int x = 0; x < 32; ++x) {
                                    const auto actual = image.pixel(x, y),
                                               wanted = brsh_interval_oracle::pixel(rgba, x, y, precision);
                                    if (actual != wanted) {
                                        std::cerr << "interval=" << interval << " pattern=" << pattern
                                                  << " target=" << depth << " precision=" << precision << " x=" << x
                                                  << " y=" << y << " actual=" << actual.r << ',' << actual.g << ','
                                                  << actual.b << ',' << actual.a << " want=" << wanted.r << ','
                                                  << wanted.g << ',' << wanted.b << ',' << wanted.a << '\n';
                                    }
                                    check(actual == wanted,
                                          "all actual RGBA32/64 consumer pixels equal independent interval AA2 oracle");
                                }
                        }
                        const auto saved_h = d.data.layers[0].runtime_vector_high_water;
                        d.undo();
                        check(typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                              "configured interval Undo restores complete original graph, tails and runtime H");
                        d.redo();
                        check(typed_equal(d.data, decode_cel(after)) &&
                                  d.data.layers[0].runtime_vector_high_water == saved_h,
                              "configured interval Redo restores complete destination graph and runtime H");
                        auto direct = source;
                        const auto applied = apply_vector_brush_stroke(direct, s, brsh_oracle::red, gesture);
                        check(applied.accepted && applied.performed && !applied.history_recorded &&
                                  encode_cel(direct) == want && direct.layers[0].runtime_vector_high_water == saved_h,
                              "direct public apply agrees with history-owning execute for configured intervals");
                    }
        }
}
void signed_interval_masks() {
    using namespace vector_render_detail;
    const VectorRenderContext c{128, 96, 1, 576, 4, {}, VectorBounds{0, 0, 128, 96}, 1};
    auto source = line(16);
    auto& spans = source.lines.strokes[0].spans;
    spans.resize(1);
    spans[0].linear = true;
    spans[0].start = spans[0].control = {64, 64};
    spans[0].end = {400, 64};
    // Independent inclusive horizontal centers: gap=8*(I>0?I*.01:0).
    for (int interval : {INT32_MIN, -1, 0, 1000, 1001, INT32_MAX})
        for (bool circle : {false, true}) {
            const auto r = render_stored_line_brush_pattern_mask_4x(source, c, circle, interval, {}, {});
            std::size_t bits{};
            for (int y = 0; y < 96; ++y)
                for (int x = 0; x < 128; ++x) {
                    bool wanted{};
                    if (y >= 12 && y < 20) {
                        const int inset = circle && (y == 12 || y == 19) ? 2 : 0;
                        const auto dab = [&](int center) { return x >= center - 4 + inset && x < center + 4 - inset; };
                        if (interval <= 0)
                            wanted = x >= 12 + inset && x < 104 - inset;
                        else
                            wanted = dab(16) || (interval != INT32_MAX && dab(interval == 1000 ? 96 : 97));
                    }
                    check(
                        r.mask.test(x, y) == wanted,
                        "signed interval complete mask equals independent dense,80,80.08 and huge-gap center literals");
                    bits += wanted;
                }
            const std::size_t count = interval <= 0           ? (circle ? 728 : 736)
                                      : interval == INT32_MAX ? (circle ? 56 : 64)
                                                              : (circle ? 112 : 128);
            check(bits == count && r.mask.block_present(0, 0),
                  "signed interval independent bit count and retained physical block");
        }
    spans[0].fixed_width = false;
    spans[0].width_nodes = {{0, 0}, {1, 0}};
    for (bool circle : {false, true}) {
        const auto r = render_stored_line_brush_pattern_mask_4x(source, c, circle, INT32_MAX, {}, {});
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 128; ++x) {
                const int inset = circle && (y == 14 || y == 17) ? 1 : 0;
                check(r.mask.test(x, y) == (y >= 14 && y < 18 && x >= 14 + inset && x < 102 - inset),
                      "zero pressure forces zero gap even for INTMAX while stamp radius retains scalar2 minimum");
            }
    }
}
void interval_limits_and_budget() {
    using namespace vector_render_detail;
    const VectorRenderContext c{128, 96, 1, 576, 4, {}, VectorBounds{0, 0, 128, 96}, 1};
    for (int interval : {INT32_MIN, 0, 1, 1000, 1001, INT32_MAX})
        for (bool circle : {false, true}) {
            const auto source = line();
            const auto baseline = render_stored_line_brush_pattern_mask_4x(source, c, circle, interval, {}, {});
            for (int lane : {0, 1})
                for (int extra : {0, 1}) {
                    StoredLineCacheCosts prior;
                    constexpr std::uint64_t memory = PTRDIFF_MAX, work = UINT64_MAX;
                    if (lane)
                        prior.work = work - baseline.costs.work + extra;
                    else
                        prior.storage = memory - baseline.costs.storage + extra;
                    bool threw{};
                    try {
                        const auto exact =
                            render_stored_line_brush_pattern_mask_4x(source, c, circle, interval, prior, {});
                        check(!extra && (lane ? exact.costs.work == work : exact.costs.storage == memory),
                              "configured interval admits exactly the remaining cumulative resource budget");
                        for (int y = 0; y < 96; ++y)
                            for (int x = 0; x < 128; ++x)
                                check(exact.mask.test(x, y) == baseline.mask.test(x, y),
                                      "budget-bound interval mask equals unconstrained complete logical output");
                    } catch (const std::length_error&) {
                        threw = true;
                    }
                    check(threw == bool(extra),
                          "configured interval rejects one unit beyond cumulative work or storage bound");
                }
            std::stop_source stopped;
            stopped.request_stop();
            bool threw{};
            try {
                (void)render_stored_line_brush_pattern_mask_4x(source, c, circle, interval, {}, stopped.get_token());
            } catch (const std::runtime_error&) {
                threw = true;
            }
            check(threw, "pre-cancelled configured interval mask produces no result");
        }
    auto narrow = line(4);
    auto& spans = narrow.lines.strokes[0].spans;
    spans.resize(1);
    spans[0].linear = true;
    spans[0].start = {64, 64};
    spans[0].end = {112, 64};
    spans[0].control = spans[0].start;
    const auto small = render_stored_line_brush_pattern_mask_4x(narrow, c, true, 100, {}, {});
    for (int y = 0; y < 96; ++y)
        for (int x = 0; x < 128; ++x) {
            const bool wanted = (y == 14 || y == 17) ? x >= 15 && x < 29 : (y == 15 || y == 16) && x >= 14 && x < 30;
            check(small.mask.test(x, y) == wanted,
                  "interval100 uses original F32 diameter before scalar2 radius clamp:60 bits, not erroneous48");
        }
    for (bool separate : {false, true}) {
        auto joined = line(40);
        auto& pieces = joined.lines.strokes[0].spans;
        pieces[0].linear = pieces[1].linear = true;
        pieces[0].start = pieces[0].control = {64, 128};
        pieces[0].end = {80, 128};
        pieces[1].start = pieces[1].control = {80, 128};
        pieces[1].end = {112, 128};
        if (separate) {
            auto second = joined.lines.strokes[0];
            second.line_index = 1;
            second.spans.erase(second.spans.begin());
            second.spans[0].model_index = 1;
            pieces.resize(1);
            joined.lines.strokes.push_back(second);
            joined.line_bounds.push_back(joined.line_bounds[0]);
            joined.model_bounds.emplace(1, joined.line_bounds[0]);
        }
        const auto result = render_stored_line_brush_pattern_mask_4x(joined, c, false, 25, {}, {});
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 128; ++x)
                check(result.mask.test(x, y) == (x >= 6 && x < (separate ? 35 : 36) && y >= 22 && y < 42),
                      "interval25 retains spacing across SC and resets each LC: exact600/580 independent footprints");
    }
    for (int interval : {INT32_MIN, 0, 1001, INT32_MAX})
        for (int at : {1, 2, 3}) {
            auto source = fixture();
            source.preview.resize(2 * 1024 * 1024, 0x63);
            Document d(source);
            d.transact("old", [](DocumentData& q) { q.preview[0] = 7; });
            d.undo();
            const auto before = encode_cel(d.data);
            const auto h = d.data.layers[0].runtime_vector_high_water;
            std::stop_source stop;
            auto s = settings();
            s.interval = interval;
            watch::on = true;
            watch::large = watch::largest = 0;
            watch::at = std::size_t(at);
            watch::stop = &stop;
            const auto r = execute_vector_brush_stroke(d, s, 0, gesture, {}, stop.get_token());
            watch::on = false;
            watch::stop = nullptr;
            check(r.cancelled && !r.accepted && !r.history_recorded && encode_cel(d.data) == before &&
                      d.data.layers[0].runtime_vector_high_water == h && d.can_redo(),
                  "configured interval capture/preparation/rollback cancellation retains full source/H/Redo");
            d.redo();
            check(d.data.preview[0] == 7, "configured interval cancellation retains usable old Redo");
        }
}
const std::array<VectorBrushStrokeSample, 4> pressure_gesture{
    {{{0, 8}, .9}, {{4, 8}, .25}, {{8, 8}, 1}, {{16, 8}, .8}}};
void pressure_adapter() {
    const auto owner = fixture().layers[0];
    std::uint64_t work{};
    const auto actual = vector_brush_detail::accepted_packets(owner, pressure_gesture, {}, {work, {}}, true);
    check(actual.size() == 3, "size-pressure actual client release produces pending1 raw and duplicate terminal");
    for (std::size_t i = 0; i < actual.size(); ++i)
        check(actual[i].point == VectorFaceVertex{i ? 256 : 128, 128} && actual[i].pressure == (i ? 0.f : 1.f) &&
                  actual[i].mode == (i == 0   ? 1
                                     : i == 2 ? 2
                                              : 0),
              "Begin/Move F32 and ordinary Release zero match independent native adapter");
    struct Case {
        std::vector<VectorBrushStrokeSample> client;
        float pressure;
        bool origin;
    };
    const std::array<Case, 4> cases{{{{{{4, 8}, 1}, {{4, 8}, 0}}, 1.f, true},
                                     {{{{4, 8}, .6}, {{5, 8}, .2}, {{4, 8}, .9}}, float(.2), false},
                                     {{{{4, 8}, .5}, {{5, 8}, 1}, {{4, 8}, 0}}, 1.f / 256, false},
                                     {{{{4, 8}, .1}, {{4, 8}, 1}, {{4, 8}, .75}, {{4, 8}, 0}}, .75f, false}}};
    for (const auto& c : cases) {
        const auto packets = vector_brush_detail::accepted_packets(owner, c.client, {}, {work, {}}, true);
        check(packets.size() == 2 && packets[0].point == VectorFaceVertex{c.origin ? 64 : 67, 128} &&
                  packets[1].point == VectorFaceVertex{67, 128} && packets[0].pressure == c.pressure &&
                  packets[1].pressure == c.pressure && packets[0].mode == 1 && packets[1].mode == 2,
              "same-Down release uses prior F32 pressure, first sentinel and duplicate-Down update before nudge");
    }
    const std::array<VectorBrushStrokeSample, 3> off_return{{{{4, 8}, .5}, {{5, 8}, .2}, {{4, 8}, .9}}};
    const auto off = vector_brush_detail::accepted_packets(owner, off_return, {}, {work, {}});
    check(
        off.size() == 2 && off[0].pressure == 1.f / 256 && off[1].pressure == 1.f / 256,
        "pressureOFF still preserves first-Move sentinel and previous-strength same-Down release packets; fixed Temp chooses its own width");
    auto duplicate = pressure_gesture;
    std::vector<VectorBrushStrokeSample> client(duplicate.begin(), duplicate.end());
    client.insert(client.begin() + 2, {{4, 8}, .75});
    const auto packets = vector_brush_detail::accepted_packets(owner, client, {}, {work, {}}, true);
    check(packets.size() == actual.size(), "non-Down repeated raw Move early returns even with a different pressure");
    for (std::size_t i = 0; i < actual.size(); ++i)
        check(packets[i].point == actual[i].point && packets[i].pressure == actual[i].pressure &&
                  packets[i].mode == actual[i].mode,
              "ordinary duplicate does not change any accepted packet");
}
void pressure_constructor_boundary() {
    const std::array<VectorBrushStrokeSample, 6> client{{{{0, 0}, .5},
                                                         {{1, 1}, .3},
                                                         {{10, 8.375}, 1},
                                                         {{11, 8.4375}, .25},
                                                         {{11.0625, 8.4375}, .5},
                                                         {{16.3125, 9.4375}, .8}}};
    const auto owner = fixture().layers[0];
    std::uint64_t work{};
    const auto packets = vector_brush_detail::accepted_packets(owner, client, {}, {work, {}}, true);
    check(packets.size() == 5 && packets[0].point == VectorFaceVertex{160, 134} &&
              packets[1].point == VectorFaceVertex{176, 135} && packets[2].point == VectorFaceVertex{177, 135} &&
              packets[3].point == VectorFaceVertex{261, 151} && packets[4].mode == 2,
          "real pressure client reaches independent F32 repeated-t1 constructor boundary");
    const auto temp = vector_eraser_stroke_detail::temporary_stroke(owner, 32, true, packets, {0, 64}, {}, {}, true);
    const auto sc = std::ranges::find(temp.graph.subcurves, 3, &VectorPoolRecord<VectorSubcurve>::index);
    check(
        sc != temp.graph.subcurves.end() && sc->value.control_x == 176 && sc->value.control_y == 135 &&
            sc->value.scales.size() == 2,
        "first smooth SC native endpoint is integer midpoint B, and equal terminal t1 retains only two live width nodes");
    const auto& a =
        std::ranges::find(temp.graph.scales, sc->value.scales[0], &VectorPoolRecord<VectorLineScale>::index)->value;
    const auto& z =
        std::ranges::find(temp.graph.scales, sc->value.scales[1], &VectorPoolRecord<VectorLineScale>::index)->value;
    check(a.parameter_bits == 0 && a.scale_bits == 0x3f800000 && z.parameter_bits == 0x3f800000 &&
              z.scale_bits == 0x3e800000,
          "requested t1=.375 returns previous t1=.25 unchanged, matching545A40 rather than renderer dedup");
    for (const auto& curve : temp.graph.subcurves) {
        float previous = -1;
        for (int id : curve.value.scales) {
            const auto node = std::ranges::find(temp.graph.scales, id, &VectorPoolRecord<VectorLineScale>::index);
            const auto t = std::bit_cast<float>(node->value.parameter_bits);
            check(t > previous, "new native constructor retains strictly increasing parameters across actual Temp SCs");
            previous = t;
        }
    }
    (void)vector_render_detail::decode_stored_line_planes(temp.owner);
    check(temp.owner.specific == encode_vector_line_archive(temp.graph),
          "reduced live width chain publishes valid complete Temp graph wire and consumer profile");
}

void pressure_release_literals() {
    for (int interval : {1, 15, 25, 100, 1000})
        for (int pattern : {0, 1}) {
            auto s = settings(pattern);
            s.pressure_on = true;
            s.interval = interval;
            const auto carrier = brsh_pressure_oracle::input(32, 0x21200000, 0x22100001);
            RasterStrokeTargetContext target;
            target.plane_family = 0x22100001;
            const auto prepared = vector_brush_detail::prepare(carrier.layers[0], configure_raster_stroke(s, target),
                                                               brsh_oracle::red, pressure_gesture, {}, {}, {}, {}, {});
            check(
                prepared.temporary.owner.specific == brsh_pressure_oracle::named("expected-full-temp.bin") &&
                    encode_vector_line_archive(prepared.temporary.graph) == prepared.temporary.owner.specific &&
                    prepared.temporary.owner.planes[0].specific ==
                        brsh_pressure_oracle::named("expected-owner-lists.bin"),
                "pressure release complete native sparse Temp Scale/SC/MC/LC/H and owner lists match independent hand wire");
            check(prepared.temporary.dirty == VectorBounds{95, 95, 290, 162} &&
                      prepared.bitmap.trace_clip == VectorBounds{22, 22, 73, 41},
                  "pressure release keeps original raw Temp dirty and trunc4 clip");
            const auto mask = brsh_pressure_oracle::bytes(interval, pattern, ".mask.bin");
            check(mask.size() == 2048 && prepared.bitmap.mask.block_present(0, 0),
                  "pressure independent full128-square mask and cursor block dimensions");
            for (int y = 0; y < 128; ++y)
                for (int x = 0; x < 128; ++x)
                    check(prepared.bitmap.mask.test(x, y) ==
                              bool(mask[std::size_t(y * 16 + x / 8)] & (128u >> (x % 8))),
                          "pressure x interval actual mask equals every independently generated bit");
            const auto wanted_work = brsh_pressure_oracle::work(interval, pattern);
            check(prepared.work_owner.specific == wanted_work.specific &&
                      encode_vector_paint_archive(prepared.work) == wanted_work.specific &&
                      modal_detail::common(prepared.work_owner.common, wanted_work.common) &&
                      prepared.work_owner.family == wanted_work.family &&
                      prepared.work_owner.current_plane == wanted_work.current_plane &&
                      prepared.work_owner.planes.size() == wanted_work.planes.size(),
                  "complete pressure Work twelve pools/H/cache and metadata equal independent frame");
            for (std::size_t p = 0; p < wanted_work.planes.size(); ++p)
                check(prepared.work_owner.planes[p].family == wanted_work.planes[p].family &&
                          modal_detail::common(prepared.work_owner.planes[p].common, wanted_work.planes[p].common) &&
                          prepared.work_owner.planes[p].specific == wanted_work.planes[p].specific,
                      "complete pressure Work child ownership/black native Pure-Line profile");
            for (int depth : {32, 64})
                for (unsigned family : {0x21200000u, 0x20800000u})
                    for (unsigned child : {0x22100001u, 0x22100002u}) {
                        const auto source = brsh_pressure_oracle::input(depth, family, child);
                        Document d(source);
                        const auto before = encode_cel(source);
                        const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, pressure_gesture);
                        if (!r.accepted)
                            std::cerr << r.error << '\n';
                        const auto context = brsh_pressure_oracle::context(interval, pattern);
                        check(
                            r.accepted && r.performed && r.storage_changed && r.history_recorded && r.error.empty(),
                            "actual public size-pressure x positive interval release reaches complete copy/history on every alias");
                        check(r.source_dirty == VectorBounds{95, 95, 290, 162} && r.context_dirty == context &&
                                  r.history_dirty == VectorBounds{context.left - 16, context.top - 16,
                                                                  context.right + 16, context.bottom + 16} &&
                                  r.dirty == Rect{4, 4, 15, 7} && r.document_damage == r.dirty,
                              "pressure public dirty/context/history channels equal independent native bounds");
                        const auto after = encode_cel(d.data),
                                   want = brsh_pressure_oracle::cel(interval, pattern, depth, family, child);
                        check(
                            after == want && encode_cel(decode_cel(after)) == want &&
                                d.data.layers[0].specific ==
                                    brsh_pressure_oracle::bytes(interval, pattern, ".destination.specific.bin"),
                            "complete pressure destination twelve pools/H/tails/CEL/preview and reopen match independent bytes");
                        const auto wanted = decode_vector_paint_archive(decode_cel(want).layers[0]);
                        auto runtime = source.layers[0].runtime_vector_high_water;
                        for (int k : {0, 2, 3})
                            runtime[std::size_t(k)] = wanted.base.high_water[std::size_t(k)];
                        for (int k : {0, 1, 2})
                            runtime[std::size_t(k + 6)] = wanted.face_high_water[std::size_t(k)];
                        check(
                            d.data.layers[0].runtime_vector_high_water == runtime,
                            "pressure source copy publishes every actual runtime allocator lane while retaining untouched lanes");
                        const auto geometry = project_vector_paint_planes(decode_vector_paint_archive(d.data.layers[0]),
                                                                          d.data.layers[0]);
                        std::vector<const VectorFaceGeometry*> faces;
                        for (const auto& f : geometry[0].faces)
                            faces.push_back(&f.geometry);
                        const std::array<VectorFacePlaneView, 1> views{{{faces}}};
                        for (int precision : {32, 64}) {
                            const auto rgba = brsh_pressure_oracle::bytes(interval, pattern,
                                                                          ".rgba" + std::to_string(precision) + ".bin");
                            const auto image = d.data.composite(precision);
                            const auto native = render_vector_face_planes(
                                views, VectorRenderContext{32, 32, precision, 144, 16, {}, std::nullopt, 2});
                            for (int y = 0; y < 32; ++y)
                                for (int x = 0; x < 32; ++x) {
                                    const auto pixel = brsh_pressure_oracle::pixel(rgba, x, y, precision);
                                    check(
                                        image.pixel(x, y) == pixel && native.pixel(x, y) == pixel,
                                        "all public and Face-owner RGBA32/64 samples, including transparent WHITE RGB, exactly equal independent AA oracle");
                                }
                        }
                        const auto saved_h = d.data.layers[0].runtime_vector_high_water;
                        d.undo();
                        check(typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                              "pressure Undo restores full source/H once");
                        d.redo();
                        check(typed_equal(d.data, decode_cel(after)) && !d.can_redo(),
                              "pressure Redo restores full output/H once");
                        auto direct = source;
                        const auto applied = apply_vector_brush_stroke(direct, s, brsh_oracle::red, pressure_gesture);
                        check(applied.accepted && applied.performed && !applied.history_recorded &&
                                  encode_cel(direct) == want && direct.layers[0].runtime_vector_high_water == saved_h,
                              "direct apply and actual Document history release agree on exact pressure output");
                    }
        }
}
void pressure_selection_and_admission() {
    for (int pattern : {0, 1})
        for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane, SelectionLayerState::Rectangle,
                           SelectionLayerState::Mask, SelectionLayerState::VectorIndicated}) {
            auto source = brsh_pressure_oracle::input(32, 0x21200000, 0x22100001);
            Document d(source);
            auto s = settings(pattern);
            s.pressure_on = true;
            d.region_selection.state = state;
            d.region_selection.bounds = {0, 0, 32, 32};
            d.region_selection.carrier_size = {32, 32};
            auto mask = std::make_shared<BinaryMask>(32, 32);
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    mask->set(x, y);
            d.region_selection.mask = mask;
            const auto selection = d.region_selection;
            const auto before = encode_cel(d.data);
            const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, pressure_gesture);
            check(
                r.accepted && r.history_recorded &&
                    encode_cel(d.data) == brsh_pressure_oracle::cel(15, pattern, 32, 0x21200000, 0x22100001),
                "size pressure consumes full actual state0..4 selection and exactly matches independent complete CEL");
            d.undo();
            check(typed_equal(d.data, decode_cel(before)) && d.region_selection == selection,
                  "pressure history preserves actual selection and restores exact source");
            d.redo();
            check(d.region_selection == selection, "pressure Redo preserves current selection");
            d.transact("older", [](DocumentData& q) { q.preview.push_back(7); });
            d.undo();
            d.region_selection = rectangle_selection({25, 25, 2, 2}, {}, {32, 32});
            const auto unchanged = encode_cel(d.data);
            const auto miss = execute_vector_brush_stroke(d, s, brsh_oracle::red, pressure_gesture);
            check(miss.accepted && !miss.performed && !miss.history_recorded && encode_cel(d.data) == unchanged &&
                      d.can_redo(),
                  "pressure actual selection miss produces no output/history and keeps old Redo");
            d.redo();
            check(d.data.preview.back() == 7, "pressure selection miss leaves old Redo replayable");
        }
    for (int entry : {0, 1})
        for (int fault : {0, 1, 2}) {
            auto source = brsh_pressure_oracle::input(32, 0x21200000, 0x22100001);
            auto input = pressure_gesture;
            if (fault == 0)
                input[1].pressure = 1.0001;
            if (fault == 1)
                input[1].pressure = std::numeric_limits<double>::quiet_NaN();
            if (fault == 2) {
                auto a = decode_vector_paint_archive(source.layers[0]);
                for (int id = 0; id < 4096; ++id)
                    a.gradnodes.push_back({id, Bytes(12), {}});
                a.face_high_water[3] = 4095;
                source.layers[0].specific = encode_vector_paint_archive(a);
            }
            source.preview.resize(2 * 1024 * 1024, 0x63);
            Document d(source);
            d.transact("old", [](DocumentData& q) { q.preview[0] = 7; });
            d.undo();
            const auto before = encode_cel(d.data);
            auto s = settings();
            s.pressure_on = true;
            watch::on = true;
            watch::large = watch::largest = 0;
            const auto r =
                entry ? execute_vector_brush_stroke(d, s, 0, input) : apply_vector_brush_stroke(d.data, s, 0, input);
            watch::on = false;
            if (fault == 2) {
                check(r.accepted && r.error.empty(),
                      "pressure brush accepts a large graph with complete gradient records");
                continue;
            }
            check(!r.accepted && !r.error.empty() && watch::large == 0 && encode_cel(d.data) == before && d.can_redo(),
                  "invalid pressure preserves source and redo");
            d.redo();
            check(d.data.preview[0] == 7, "pressure invalid admission keeps old Redo replayable");
        }
}

void pressure_guards(bool sampling = false) {
    for (int pattern : {0, 1})
        for (int interval : {1, 1000})
            for (int at : {1, 2, 3})
                for (int mode : {0, 1, 2}) {
                    auto source = brsh_pressure_oracle::input(32, 0x21200000, 0x22100001);
                    source.preview.resize(2 * 1024 * 1024, 0x63);
                    source.layers.push_back(make_document(32, 32, 32, 144).layers[0]);
                    Document d(source);
                    d.transact("old", [](DocumentData& q) { q.preview[0] = 7; });
                    d.undo();
                    const auto before = encode_cel(d.data);
                    const auto h = d.data.layers[0].runtime_vector_high_water;
                    auto expected = d.data;
                    if (mode == 2)
                        expected.current_layer = 1;
                    std::stop_source stop;
                    auto s = settings(pattern);
                    s.interval = interval;
                    s.pressure_on = true;
                    s.sampling_on = sampling;
                    watch::on = true;
                    watch::large = watch::largest = 0;
                    watch::at = std::size_t(at);
                    watch::stop = mode == 0 ? &stop : nullptr;
                    watch::fail = mode == 1;
                    watch::document = mode == 2 ? &d : nullptr;
                    const auto r =
                        execute_vector_brush_stroke(d, s, brsh_oracle::red, pressure_gesture, {}, stop.get_token());
                    watch::on = watch::fail = false;
                    watch::stop = nullptr;
                    watch::document = nullptr;
                    check(
                        !r.accepted && !r.history_recorded && (mode != 0 || r.cancelled) &&
                            modal_detail::data_same(d.data, expected) &&
                            d.data.layers[0].runtime_vector_high_water == h && d.can_redo() && !d.can_undo(),
                        "pressure capture/candidate/rollback cancellation, bad_alloc and target mutation retain full actual live state/H/old Redo");
                    if (mode != 2)
                        check(encode_cel(d.data) == before,
                              "pressure failure leaves complete source CEL bytes unchanged");
                    d.redo();
                    check(d.data.preview[0] == 7, "pressure failed command preserves actual old Redo replay");
                }
    for (int entry : {0, 1}) {
        auto source = brsh_pressure_oracle::input(32, 0x21200000, 0x22100001);
        source.original = std::make_shared<const Bytes>(2ull * 1024 * 1024, 0);
        Document d(source);
        auto s = settings();
        s.pressure_on = true;
        s.sampling_on = sampling;
        watch::on = watch::fail = true;
        watch::at = 1;
        watch::large = watch::largest = 0;
        const auto r = entry ? execute_vector_brush_stroke(d, s, 0, pressure_gesture)
                             : apply_vector_brush_stroke(d.data, s, 0, pressure_gesture);
        watch::on = watch::fail = false;
        check(!r.accepted && !r.error.empty() && watch::large >= 1 && !d.can_undo(),
              "failed large allocation leaves brush history unchanged");
    }
}

void pressure_late_history_stop(bool sampling = false) {
    for (bool redo : {false, true}) {
        const auto setup = [&] {
            Document d(brsh_pressure_oracle::input(32, 0x21200000, 0x22100001));
            if (redo) {
                d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
                d.undo();
            }
            return d;
        };
        auto baseline = setup();
        auto s = settings();
        s.pressure_on = true;
        s.sampling_on = sampling;
        watch::all = true;
        watch::seen = watch::stop_at = 0;
        const auto completed = execute_vector_brush_stroke(baseline, s, brsh_oracle::red, pressure_gesture);
        watch::all = false;
        const auto allocations = watch::seen;
        check(completed.accepted && completed.history_recorded && allocations >= 5,
              "pressure transaction successfully completes while counting actual allocation boundaries");
        for (std::size_t tail = 0; tail < 5; ++tail) {
            auto d = setup();
            const auto before = encode_cel(d.data);
            const auto h = d.data.layers[0].runtime_vector_high_water;
            const auto generation = d.state_generation();
            const bool dirty = d.modified();
            std::stop_source stop;
            watch::seen = 0;
            watch::stop_at = allocations - tail;
            watch::stop = &stop;
            watch::all = true;
            const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, pressure_gesture, {}, stop.get_token());
            watch::all = false;
            watch::stop = nullptr;
            check(
                stop.stop_requested() && r.cancelled && !r.accepted && !r.history_recorded &&
                    encode_cel(d.data) == before && d.data.layers[0].runtime_vector_high_water == h &&
                    d.state_generation() == generation && d.modified() == dirty && !d.can_undo() &&
                    d.can_redo() == redo,
                "last five actual allocations including transaction history preparation honor stop before publication and retain full source/H/generation/history");
            if (redo) {
                d.redo();
                check(d.data.preview.back() == 7,
                      "late transaction-allocation cancellation keeps actual old Redo replayable");
            }
        }
    }
}

const std::array<VectorBrushStrokeSample, 6> sampling_gesture{
    {{{8, 8}, 1}, {{8.1875, 8}, 1}, {{8.25, 8}, 1}, {{8.25, 8}, 1}, {{8.25, 8}, 1}, {{8.25, 8}, 1}}};
void sampling_states() {
    const auto owner = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001).layers[0];
    for (const auto& c : brsh_sampling_state_oracle::cases) {
        VectorBrushStrokeView view;
        view.mapper.zoom_units = c.zoom;
        std::uint64_t work{};
        const auto packets =
            vector_brush_detail::accepted_packets(owner, c.client, view, {work, {}}, c.pressure, c.sampling);
        check(packets.size() == c.packets.size(),
              "actual sampling client adapter matches independent complete packet count");
        for (std::size_t i = 0; i < packets.size(); ++i)
            check(
                packets[i].point == c.packets[i].point && packets[i].pressure == c.packets[i].pressure &&
                    packets[i].mode == c.packets[i].mode,
                "actual client adapter every point/F32 pressure/event matches independent negative/duplicate/click/ring/zoom oracle");
        std::uint64_t storage{};
        const auto steps =
            vector_mask_detail::sample_stroke_packets(packets, {c.accuracy, c.maximum}, storage, {work, {}});
        std::size_t next{};
        for (const auto& step : steps)
            for (const auto& span : step.emitted) {
                check(next < c.spans.size(), "no extra sampled geometry");
                const auto& wanted = c.spans[next++];
                const auto control = span.control ? span.control->point
                                                  : VectorFaceVertex{(span.first.point.x + span.last.point.x) >> 1,
                                                                     (span.first.point.y + span.last.point.y) >> 1};
                check(
                    span.first.point == wanted.a && span.last.point == wanted.z && control == wanted.c &&
                        bool(span.control) == wanted.controlled,
                    "every emitted actual geometry span follows independent SamplingLevel accuracy/perpendicular/angle contract");
            }
        check(next == c.spans.size(), "sampling emits complete expected geometry");
    }
}
void sampling_public_literals(bool color_mask = false) {
    for (int level : {1, 4, 20})
        for (int pressure : {0, 1})
            for (int interval : {1, 15, 1000})
                for (int pattern : {0, 1}) {
                    auto s = settings(pattern);
                    s.sampling_on = true;
                    s.sampling_level = level;
                    s.pressure_on = pressure;
                    s.interval = interval;
                    s.mask_mode_raw = color_mask;
                    const auto source = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001);
                    RasterStrokeTargetContext target;
                    target.plane_family = 0x22100001;
                    const auto prepared =
                        vector_brush_detail::prepare(source.layers[0], configure_raster_stroke(s, target),
                                                     brsh_oracle::red, sampling_gesture, {}, {}, {}, {}, {});
                    check(prepared.temporary.owner.specific ==
                                  brsh_sampling_oracle::named("p" + std::to_string(pressure) + ".temp.bin") &&
                              prepared.temporary.owner.planes[0].specific ==
                                  brsh_sampling_oracle::named("p" + std::to_string(pressure) + ".temp.child.bin") &&
                              prepared.temporary.dirty == VectorBounds{98, 95, 166, 162},
                          "actual client sampling publishes complete native Temp/Scale/H/lists and dirty literal");
                    check(prepared.bitmap.trace_clip == VectorBounds{23, 22, 42, 41},
                          "sampling original release dirty owns exact trace clip");
                    const auto mask = brsh_sampling_oracle::bytes(pressure, interval, pattern, ".mask.bin");
                    check(prepared.bitmap.mask.block_present(0, 0), "sampling retains native mask block");
                    for (int y = 0; y < 128; ++y)
                        for (int x = 0; x < 128; ++x)
                            check(prepared.bitmap.mask.test(x, y) ==
                                      bool(mask[std::size_t(y * 16 + x / 8)] & (128u >> (x % 8))),
                                  "every actual sampling mask bit equals independent golden");
                    const auto wanted_work = brsh_sampling_oracle::work(pressure, interval, pattern);
                    check(prepared.work_owner.specific == wanted_work.specific &&
                              encode_vector_paint_archive(prepared.work) == wanted_work.specific &&
                              modal_detail::common(prepared.work_owner.common, wanted_work.common) &&
                              prepared.work_owner.family == wanted_work.family &&
                              prepared.work_owner.current_plane == wanted_work.current_plane &&
                              prepared.work_owner.planes.size() == wanted_work.planes.size(),
                          "complete sampling Work12pool/H/cache and owner metadata equal independent framing");
                    for (std::size_t p = 0; p < wanted_work.planes.size(); ++p)
                        check(prepared.work_owner.planes[p].family == wanted_work.planes[p].family &&
                                  modal_detail::common(prepared.work_owner.planes[p].common,
                                                       wanted_work.planes[p].common) &&
                                  prepared.work_owner.planes[p].specific == wanted_work.planes[p].specific,
                              "all sampling Work children retain native zero-size metadata and lists");
                    for (int depth : {32, 64})
                        for (unsigned family : {0x21200000u, 0x20800000u})
                            for (unsigned child : {0x22100001u, 0x22100002u}) {
                                const auto initial = brsh_sampling_oracle::input(depth, family, child);
                                Document d(initial);
                                const auto before = encode_cel(initial);
                                const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, sampling_gesture);
                                if (!r.accepted)
                                    std::cerr << r.error << '\n';
                                check(
                                    r.accepted && r.performed && r.storage_changed && r.history_recorded &&
                                        r.error.empty(),
                                    "public sampling actual release performs complete target copy/history on all aliases32/64");
                                const auto context = brsh_sampling_oracle::context(pressure, interval);
                                check(r.source_dirty == VectorBounds{98, 95, 166, 162} && r.context_dirty == context &&
                                          r.history_dirty == VectorBounds{context.left - 16, context.top - 16,
                                                                          context.right + 16, context.bottom + 16} &&
                                          r.dirty == Rect{5, 4, !pressure && interval == 1 ? 7 : 6, 7} &&
                                          r.document_damage == r.dirty,
                                      "sampling keeps source/converter/inflated history damage channels literal");
                                const auto after = encode_cel(d.data),
                                           want = brsh_sampling_oracle::cel(pressure, interval, pattern, depth, family,
                                                                            child);
                                check(
                                    after == want && encode_cel(decode_cel(after)) == want &&
                                        d.data.layers[0].specific ==
                                            brsh_sampling_oracle::bytes(pressure, interval, pattern,
                                                                        ".destination.specific.bin"),
                                    "sampling CEL keeps independent tails/pools and current request61 preview through reopen");
                                const auto wanted = decode_vector_paint_archive(decode_cel(want).layers[0]);
                                auto runtime = initial.layers[0].runtime_vector_high_water;
                                for (int k : {0, 2, 3})
                                    runtime[std::size_t(k)] = wanted.base.high_water[std::size_t(k)];
                                for (int k : {0, 1, 2})
                                    runtime[std::size_t(k + 6)] = wanted.face_high_water[std::size_t(k)];
                                check(
                                    d.data.layers[0].runtime_vector_high_water == runtime,
                                    "sampling publishes every actual allocation lane and retains untouched runtime H");
                                for (int precision : {32, 64}) {
                                    const auto rgba = brsh_sampling_oracle::bytes(
                                        pressure, interval, pattern, ".rgba" + std::to_string(precision) + ".bin");
                                    const auto image = d.data.composite(precision);
                                    for (int y = 0; y < 32; ++y)
                                        for (int x = 0; x < 32; ++x)
                                            check(
                                                image.pixel(x, y) == brsh_sampling_oracle::pixel(rgba, x, y, precision),
                                                "every public sampling RGBA32/64 including transparent WHITE equals independent AA");
                                }
                                d.undo();
                                check(typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                                      "sampling release owns one full source/H Undo");
                                d.redo();
                                check(typed_equal(d.data, decode_cel(after)) && !d.can_redo(),
                                      "sampling Redo restores full output/H");
                                auto direct = initial;
                                const auto a = apply_vector_brush_stroke(direct, s, brsh_oracle::red, sampling_gesture);
                                check(a.accepted && a.performed && !a.history_recorded && encode_cel(direct) == want &&
                                          direct.layers[0].runtime_vector_high_water == runtime,
                                      "direct apply equals actual public history sampling release");
                            }
                }
}
void sampling_selection_and_resources() {
    for (int pressure : {0, 1})
        for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane, SelectionLayerState::Rectangle,
                           SelectionLayerState::Mask, SelectionLayerState::VectorIndicated}) {
            Document d(brsh_sampling_oracle::input(32, 0x21200000, 0x22100001));
            auto s = settings();
            s.sampling_on = true;
            s.pressure_on = pressure;
            d.region_selection.state = state;
            d.region_selection.bounds = {0, 0, 32, 32};
            d.region_selection.carrier_size = {32, 32};
            auto mask = std::make_shared<BinaryMask>(32, 32);
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    mask->set(x, y);
            d.region_selection.mask = mask;
            const auto selection = d.region_selection;
            const auto before = encode_cel(d.data);
            const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, sampling_gesture);
            check(r.accepted && r.history_recorded &&
                      encode_cel(d.data) == brsh_sampling_oracle::cel(pressure, 15, 0, 32, 0x21200000, 0x22100001),
                  "sampling consumes actual selection0..4 and retains complete expected output");
            d.undo();
            check(typed_equal(d.data, decode_cel(before)) && d.region_selection == selection,
                  "sampling Undo preserves actual selection");
            d.redo();
            check(d.region_selection == selection, "sampling Redo preserves actual selection");
            d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
            d.undo();
            d.region_selection = rectangle_selection({25, 25, 2, 2}, {}, {32, 32});
            const auto unchanged = encode_cel(d.data);
            const auto miss = execute_vector_brush_stroke(d, s, brsh_oracle::red, sampling_gesture);
            check(miss.accepted && !miss.performed && !miss.history_recorded && encode_cel(d.data) == unchanged &&
                      d.can_redo(),
                  "sampling selection miss has no output/history and keeps genuine old Redo");
            d.redo();
            check(d.data.preview.back() == 7, "sampling miss retains usable old Redo");
        }
    for (int level : {-1, 0, 21, INT32_MAX})
        for (int entry : {0, 1}) {
            auto source = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001);
            source.preview.resize(2 * 1024 * 1024, 0x63);
            Document d(source);
            d.transact("old", [](DocumentData& q) { q.preview[0] = 7; });
            d.undo();
            const auto before = encode_cel(d.data);
            auto s = settings();
            s.sampling_on = true;
            s.sampling_level = level;
            watch::on = true;
            watch::large = watch::largest = 0;
            const auto r = entry ? execute_vector_brush_stroke(d, s, 0, sampling_gesture)
                                 : apply_vector_brush_stroke(d.data, s, 0, sampling_gesture);
            watch::on = false;
            check(
                !r.accepted && !r.error.empty() && !r.history_recorded && watch::large == 0 &&
                    encode_cel(d.data) == before && d.can_redo(),
                "invalid enabled SamplingLevel rejects before owning source allocation and preserves full source/Redo");
            d.redo();
            check(d.data.preview[0] == 7, "invalid SamplingLevel keeps genuine old Redo replayable");
        }
    for (int level : {1, 20}) {
        auto s = settings();
        s.sampling_on = true;
        s.sampling_level = level;
        const auto source = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001);
        RasterStrokeTargetContext t;
        t.plane_family = 0x22100001;
        const auto runtime = configure_raster_stroke(s, t);
        const auto baseline = vector_brush_detail::prepare(source.layers[0], runtime, brsh_oracle::red,
                                                           sampling_gesture, {}, {}, {}, {}, {});
        for (int lane : {0, 1})
            for (int extra : {0, 1}) {
                vector_render_detail::StoredLineCacheCosts prior;
                constexpr std::uint64_t memory = PTRDIFF_MAX, work = UINT64_MAX;
                if (lane)
                    prior.work = work - baseline.bitmap.costs.work + extra;
                else
                    prior.storage = memory - baseline.bitmap.costs.storage + extra;
                bool threw{};
                try {
                    const auto p = vector_brush_detail::prepare(source.layers[0], runtime, brsh_oracle::red,
                                                                sampling_gesture, {}, {}, {}, prior, {});
                    check(!extra && (lane ? p.bitmap.costs.work == work : p.bitmap.costs.storage == memory) &&
                              p.work_owner.specific == baseline.work_owner.specific,
                          "sampling state/packets/geometry/mask/Work consume exactly remaining shared resource ledger");
                } catch (const std::length_error&) {
                    threw = true;
                }
                check(threw == bool(extra), "sampling rejects one unit beyond shared storage/work cap");
            }
    }
}
void sampling_mapped_public_paths() {
    for (const auto& c : brsh_sampling_state_oracle::cases) {
        if (!c.sampling)
            continue;
        const auto source = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001);
        Document d(source);
        auto s = settings();
        s.sampling_on = true;
        s.sampling_level = c.level;
        s.pressure_on = c.pressure;
        VectorBrushStrokeView view;
        view.mapper.zoom_units = c.zoom;
        RasterStrokeTargetContext target;
        target.plane_family = 0x22100001;
        const auto prepared = vector_brush_detail::prepare(source.layers[0], configure_raster_stroke(s, target),
                                                           brsh_oracle::red, c.client, view, {}, {}, {}, {});
        std::size_t geometry_index{};
        for (const auto& lc : prepared.temporary.graph.lines)
            for (const auto& member : lc.value.members) {
                const auto model = std::ranges::find(prepared.temporary.graph.models, member.model,
                                                     &VectorPoolRecord<VectorModelCurve>::index);
                check(model != prepared.temporary.graph.models.end(), "sampling Temp has live model");
                for (int id : model->value.subcurves) {
                    const auto sub = std::ranges::find(prepared.temporary.graph.subcurves, id,
                                                       &VectorPoolRecord<VectorSubcurve>::index);
                    check(sub != prepared.temporary.graph.subcurves.end() && geometry_index < c.spans.size(),
                          "sampling Temp has complete independent main geometry");
                    const auto a = std::ranges::find(prepared.temporary.graph.vertices, sub->value.vertex_a,
                                                     &VectorPoolRecord<VectorVertex>::index),
                               z = std::ranges::find(prepared.temporary.graph.vertices, sub->value.vertex_b,
                                                     &VectorPoolRecord<VectorVertex>::index);
                    const auto& expected = c.spans[geometry_index++];
                    check(
                        a != prepared.temporary.graph.vertices.end() && z != prepared.temporary.graph.vertices.end() &&
                            VectorFaceVertex{a->value.x, a->value.y} == expected.a &&
                            VectorFaceVertex{z->value.x, z->value.y} == expected.z &&
                            VectorFaceVertex{sub->value.control_x, sub->value.control_y} == expected.c,
                        "actual configured prepare routes level/zoom into independently expected full Temp main geometry");
                }
            }
        check(geometry_index == c.spans.size(), "configured sampling preserves every independent main span");
        const auto before = encode_cel(source);
        const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, c.client, view);
        if (!r.accepted)
            std::cerr << "sample level=" << c.level << " zoom=" << c.zoom << " pressure=" << c.pressure << ": "
                      << r.error << '\n';
        check(r.accepted && r.error.empty(),
              "actual public Sampling accepts bounded negative/duplicate/click/ring/turn/zoom gestures");
        auto direct = source;
        const auto a = apply_vector_brush_stroke(direct, s, brsh_oracle::red, c.client, view);
        const auto after = encode_cel(d.data);
        check(a.accepted && a.performed == r.performed && a.storage_changed == r.storage_changed &&
                  a.source_dirty == r.source_dirty && a.context_dirty == r.context_dirty &&
                  encode_cel(direct) == after &&
                  direct.layers[0].runtime_vector_high_water == d.data.layers[0].runtime_vector_high_water,
              "public direct and history sampling paths agree on full mapped client output/channels/H");
        const auto loaded_save = encode_cel(decode_cel(after));
        check(encode_cel(decode_cel(loaded_save)) == loaded_save,
              "all mapped public sampling CELs stabilize after native loaded H reconstruction");
        if (r.history_recorded) {
            d.undo();
            check(typed_equal(d.data, decode_cel(before)), "mapped sampling history restores exact complete source");
            d.redo();
            check(typed_equal(d.data, decode_cel(after)), "mapped sampling Redo restores exact complete output");
        } else
            check(!d.can_undo(), "mapped no-context sampling publishes no history");
    }
}
void sampling_current_currency() {
    for (int at : {1, 2, 3})
        for (int mutation : {1, 2, 3}) {
            auto source = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001);
            source.preview.resize(2 * 1024 * 1024, 0x63);
            source.layers.push_back(make_document(32, 32, 32, 144).layers[0]);
            Document d(source);
            d.transact("old", [](DocumentData& q) { q.preview[0] = 7; });
            d.undo();
            d.region_selection.state = SelectionLayerState::Mask;
            d.region_selection.bounds = {0, 0, 32, 32};
            d.region_selection.carrier_size = {32, 32};
            auto mask = std::make_shared<BinaryMask>(32, 32);
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    mask->set(x, y);
            d.region_selection.mask = mask;
            auto expected = d.data;
            if (mutation == 1)
                expected.layers[1].common.field_14 ^= 1;
            if (mutation == 2)
                expected.layers[0].runtime_vector_high_water[0] = 42;
            auto s = settings();
            s.sampling_on = true;
            watch::on = true;
            watch::large = watch::largest = 0;
            watch::at = std::size_t(at);
            watch::document = &d;
            watch::mutation = mutation;
            watch::mask = mask.get();
            const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, sampling_gesture);
            watch::on = false;
            watch::document = nullptr;
            watch::mutation = 0;
            watch::mask = nullptr;
            check(
                r.stale && !r.accepted && !r.history_recorded && modal_detail::data_same(d.data, expected) &&
                    d.can_redo() && !d.can_undo(),
                "sampling capture/candidate/rollback complete source witnesses reject unrelated metadata/H/actual selection-bit changes and preserve latest live state");
            check(mask->test(31, 31) == (mutation != 3),
                  "sampling stale rejection preserves actual latest selection backing");
            d.redo();
            check(d.data.preview[0] == 7, "sampling source-currency rejection keeps genuine old Redo usable");
        }
}
void sampling_input_admission() {
    for (int fault : {0, 1})
        for (int entry : {0, 1}) {
            auto source = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001);
            source.preview.resize(2 * 1024 * 1024, 0x63);
            Document d(source);
            d.transact("old", [](DocumentData& q) { q.preview[0] = 7; });
            d.undo();
            std::vector<VectorBrushStrokeSample> client(sampling_gesture.begin(), sampling_gesture.end());
            if (fault == 0)
                client[1].pressure = std::numeric_limits<double>::quiet_NaN();
            if (fault == 1)
                client[1].client.x = std::numeric_limits<double>::infinity();
            const auto expected = encode_cel(d.data);
            auto s = settings();
            s.sampling_on = true;
            watch::on = true;
            watch::large = watch::largest = 0;
            const auto r =
                entry ? execute_vector_brush_stroke(d, s, 0, client) : apply_vector_brush_stroke(d.data, s, 0, client);
            watch::on = false;
            check(!r.accepted && !r.error.empty() && !r.history_recorded && watch::large == 0 &&
                      encode_cel(d.data) == expected && d.can_redo(),
                  "invalid sampling input rejects before owning snapshot and retains source/old Redo");
            d.redo();
            check(d.data.preview[0] == 7, "sampling input admission preserves genuine old Redo replay");
        }
    for (int level : {-1, 0, 21, INT32_MAX})
        for (int entry : {0, 1}) {
            const auto source = fixture();
            Document d(source);
            auto s = settings();
            s.sampling_level = level;
            const auto r = entry ? execute_vector_brush_stroke(d, s, brsh_oracle::red, gesture)
                                 : apply_vector_brush_stroke(d.data, s, brsh_oracle::red, gesture);
            check(r.accepted && r.performed &&
                      encode_cel(d.data) == encode_cel(brsh_oracle::expected(source, 0, brsh_oracle::red)),
                  "SamplingOFF ignores saved SamplingLevel and retains exact native level0 original output");
        }
}

void sampling_mask_clone_currency() {
    for (int sampling : {0, 1})
        for (int entry : {0, 1})
            for (int mutation : {1, 2, 3, 4, 5}) {
                auto source = brsh_sampling_oracle::input(32, 0x21200000, 0x22100001);
                source.layers.push_back(make_document(32, 32, 32, 144).layers[0]);
                Document d(source);
                d.transact("old", [](DocumentData& q) { q.preview[0] = 7; });
                d.undo();
                auto mask = std::make_shared<BinaryMask>(4096, 2048);
                for (int y = 0; y < 32; ++y)
                    for (int x = 0; x < 32; ++x)
                        mask->set(x, y);
                d.region_selection.state = SelectionLayerState::Mask;
                d.region_selection.bounds = {0, 0, 32, 32};
                d.region_selection.carrier_size = {4096, 2048};
                d.region_selection.mask = mask;
                auto expected = d.data;
                if (mutation == 1)
                    expected.layers[1].common.field_14 ^= 1;
                if (mutation == 2)
                    expected.layers[0].runtime_vector_high_water[0] = 42;
                auto s = settings();
                s.sampling_on = sampling;
                watch::on = true;
                watch::large = watch::largest = 0;
                watch::at = 1;
                watch::document = &d;
                watch::mutation = mutation;
                watch::mask = mask.get();
                const auto r = entry ? execute_vector_brush_stroke(d, s, brsh_oracle::red, sampling_gesture)
                                     : apply_vector_brush_stroke(d.data, s, brsh_oracle::red, sampling_gesture, {},
                                                                 d.region_selection);
                watch::on = false;
                watch::document = nullptr;
                watch::mask = nullptr;
                watch::mutation = 0;
                check(
                    watch::large >= 1 && r.stale && !r.accepted && !r.history_recorded &&
                        modal_detail::data_same(d.data, expected) && d.can_redo() && !d.can_undo(),
                    "actual first1MiB mask clone rejects bit/ABA mutation and reverse activeDoc H/unrelated metadata mutation before frozen producer, retaining source and old Redo ON/OFF both public entries");
                check(mask->test(31, 31) == (mutation != 3),
                      "mask clone rejection retains actual latest mutable backing");
                d.redo();
                check(d.data.preview[0] == 7, "mask clone currency rejection retains real old Redo replay");
            }
    for (int sampling : {0, 1})
        for (int entry : {0, 1}) {
            Document d(brsh_sampling_oracle::input(32, 0x21200000, 0x22100001));
            d.transact("old", [](DocumentData& q) { q.preview.push_back(7); });
            d.undo();
            auto mask = std::make_shared<BinaryMask>(4096, 2048);
            mask->set(31, 31);
            d.region_selection.state = SelectionLayerState::Mask;
            d.region_selection.bounds = {0, 0, 32, 32};
            d.region_selection.carrier_size = {4096, 2048};
            d.region_selection.mask = mask;
            const auto before = encode_cel(d.data);
            std::stop_source stop;
            stop.request_stop();
            auto s = settings();
            s.sampling_on = sampling;
            watch::on = true;
            watch::large = watch::largest = 0;
            const auto r = entry ? execute_vector_brush_stroke(d, s, 0, sampling_gesture, {}, stop.get_token())
                                 : apply_vector_brush_stroke(d.data, s, 0, sampling_gesture, {}, d.region_selection,
                                                             stop.get_token());
            watch::on = false;
            check(
                r.cancelled && !r.accepted && !r.history_recorded && watch::large == 0 &&
                    encode_cel(d.data) == before && mask->test(31, 31) && d.can_redo() && !d.can_undo(),
                "pre-stopped large-mask capture allocates no owning witness, changes no source/selection and retains old Redo");
            d.redo();
            check(d.data.preview.back() == 7, "pre-stopped large-mask source keeps old Redo usable");
        }
}

void raw_pattern_pressure_sampling() {
    for (bool sampling : {false, true}) {
        const auto initial = sampling ? brsh_sampling_oracle::input(64, 0x20800000, 0x22100002)
                                      : brsh_pressure_oracle::input(64, 0x20800000, 0x22100002);
        auto s = settings(-7);
        s.pressure_on = true;
        s.sampling_on = sampling;
        const auto wanted = sampling ? brsh_sampling_oracle::cel(1, 15, 0, 64, 0x20800000, 0x22100002)
                                     : brsh_pressure_oracle::cel(15, 0, 64, 0x20800000, 0x22100002);
        Document d(initial);
        const auto before = encode_cel(initial);
        const std::span<const VectorBrushStrokeSample> samples =
            sampling ? std::span<const VectorBrushStrokeSample>(sampling_gesture)
                     : std::span<const VectorBrushStrokeSample>(pressure_gesture);
        const auto r = execute_vector_brush_stroke(d, s, brsh_oracle::red, samples);
        check(r.accepted && r.history_recorded && encode_cel(d.data) == wanted && s.pattern_raw == -7,
              "raw negative Pattern pressure and Sampling releases equal independent Square complete CEL");
        d.undo();
        check(typed_equal(d.data, decode_cel(before)), "raw Pattern pressure/Sampling Undo restores original");
        d.redo();
        check(encode_cel(d.data) == wanted, "raw Pattern pressure/Sampling Redo restores independent output");
    }
}

}  // namespace
int main() {
    try {
        inputs();
        patterns();
        work_literals();
        public_paths();
        raw_pattern_pressure_sampling();
        existing_material_intersection();
        selection_paths();
        selection_effective_clip();
        origins_and_zero_face();
        owner_carriers();
        alpha_targets();
        owner_terminals();
        rejection();
        borrowed_graph_and_cancel();
        publication();
        configured_intervals();
        signed_interval_masks();
        interval_limits_and_budget();
        pressure_adapter();
        pressure_constructor_boundary();
        pressure_release_literals();
        pressure_selection_and_admission();
        pressure_guards();
        pressure_late_history_stop();
        sampling_states();
        sampling_public_literals();
        sampling_selection_and_resources();
        sampling_mapped_public_paths();
        sampling_current_currency();
        sampling_input_admission();
        sampling_mask_clone_currency();
        pressure_guards(true);
        pressure_late_history_stop(true);
        checks += brsh_click_tests::run();
        sampling_public_literals(true);
        existing_material_intersection(true);
        std::cout << checks << " Vector Brush stroke checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
