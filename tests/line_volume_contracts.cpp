#include "vector_load_expectations.hpp"
#include "retas/line_volume.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/vector_face_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <algorithm>
#include <bit>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool b, const char* message) {
    ++checks;
    if (!b)
        throw std::runtime_error(message);
}
retas::DocumentData document(int w = 16, int h = 16, int depth = 32) {
    auto d = retas::make_document(w, h, depth, 100);
    d.active_plane()->common.flags[2] = 1;
    return d;
}
retas::Raster& raster(retas::DocumentData& d) {
    return *d.active_plane()->raster;
}
const auto red = retas::Pixel::rgba8(200, 30, 40), blue = retas::Pixel::rgba8(20, 30, 200),
           black = retas::Pixel::rgba8(0, 0, 0);
bool rect(retas::Rect a, retas::Rect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
void packed() {
    for (int depth : {1, 8}) {
        auto empty = document();
        empty.active_plane()->common.depth = depth;
        empty.active_plane()->raster = retas::Raster(16, 16, depth, 100);
        empty.active_plane()->raster->color_order = 0;
        retas::Document empty_owner(empty);
        retas::LineVolumeSettings sub;
        sub.type = 1;
        sub.sub_px = 3;
        const auto absent = retas::execute_line_volume(empty_owner, sub, false);
        check(absent.handled && absent.performed && absent.history_recorded && !absent.changed_pixels &&
                  empty_owner.can_undo(),
              "empty packed Sub records execution without fictitious color changes on absent blocks");
        empty_owner.undo();
        check(empty_owner.data.active_plane()->raster->tiles.empty(), "empty packed Sub Undo restores sparse backing");
        empty_owner.redo();
        check(retas::selection_detail::raw_pixel(*empty_owner.data.active_plane()->raster, 8, 8) == 0,
              "empty packed Sub Redo preserves the zero storage word");
        auto d = document();
        auto& p = *d.active_plane();
        p.common.depth = depth;
        p.raster = retas::Raster(16, 16, depth, 100);
        p.raster->color_order = 0;
        const auto value = depth == 1 ? 1u : 73u;
        retas::selection_detail::store_raw_pixel(*p.raster, 8, 8, value);
        retas::LineVolumeSettings s;
        s.add_px = depth == 1 ? 3 : 2;
        const auto r = retas::apply_line_volume(d, s, false);
        check(r.handled && r.performed && r.changed_pixels == std::size_t(depth == 1 ? 8 : 4),
              "packed LineVolume uses its depth-specific expansion");
        for (int y = 7; y <= 9; ++y)
            for (int x = 7; x <= 9; ++x) {
                const bool filled = depth == 1 || x == 8 || y == 8;
                check(retas::selection_detail::raw_pixel(raster(d), x, y) == (filled ? value : 0),
                      "one-bit grows a square while eight-bit keeps native Manhattan output and coverage");
            }
    }
    for (int depth : {2, 16, 24}) {
        auto data = document();
        auto& p = *data.active_plane();
        p.common.depth = depth;
        p.raster = retas::Raster(16, 16, depth, 100);
        p.raster->color_order = depth == 24 ? 4 : 0;
        retas::selection_detail::store_raw_pixel(*p.raster, 8, 8, depth == 2 ? 3 : depth == 16 ? 0x537f : 0x123456);
        retas::Document d(data);
        const auto before = retas::encode_cel(data);
        retas::LineVolumeSettings s;
        s.add_px = 2;
        const auto r = retas::execute_line_volume(d, s, false);
        check(r.handled && r.performed && r.history_recorded && !r.changed_pixels && d.can_undo() &&
                  retas::encode_cel(d.data) == before,
              "no-write native LineVolume depth still records an executed operation");
        d.undo();
        check(retas::encode_cel(d.data) == before && d.can_redo(), "no-write width operation preserves source on Undo");
        d.redo();
        check(retas::encode_cel(d.data) == before, "no-write width operation replays without invented pixel output");
    }
}
void morphology() {
    for (int depth : {32, 64}) {
        auto d = document(16, 16, depth);
        auto before = d;
        retas::LineVolumeSettings s;
        auto result = retas::apply_line_volume(d, s, false);
        check(result.handled && !result.performed && raster(d).same_pixels(raster(before)),
              "Add one pixel truncates to zero radius without execution");
        s.type = 1;
        s.sub_px = 2;
        check(!retas::apply_line_volume(d, s, false).performed, "Sub two pixels truncates to zero radius");
        const auto color = depth == 32 ? red : retas::Pixel{0x1234, 0xabcd, 0x0246, 0x789a};
        raster(d).set_pixel(8, 8, color);
        s.type = 0;
        s.add_px = 2;
        result = retas::apply_line_volume(d, s, false);
        int filled{};
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const bool wanted = std::abs(x - 8) + std::abs(y - 8) <= 1;
                check(bool(raster(d).pixel(x, y).a) == wanted, "one Add round creates only the Manhattan cross");
                if (wanted) {
                    ++filled;
                    check(raster(d).pixel(x, y) == color, "Add preserves complete source color and alpha");
                }
            }
        check(result.performed && result.changed_pixels == 4 && filled == 5 && rect(result.dirty, {0, 0, 17, 17}),
              "performed and actual pixel count remain separate from native extra-edge invalidation");
        d = document(16, 16, depth);
        raster(d).set_pixel(8, 8, color);
        s.add_px = 4;
        result = retas::apply_line_volume(d, s, false);
        filled = 0;
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                filled += raster(d).pixel(x, y).a != 0;
        check(result.performed && filled == 13, "two Add rounds create a Manhattan diamond");
        d = document(16, 16, depth);
        retas::fill_rectangle(raster(d), {4, 4, 7, 7}, color);
        s.type = 1;
        s.sub_px = 3;
        result = retas::apply_line_volume(d, s, false);
        filled = 0;
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const bool wanted = x >= 5 && x < 10 && y >= 5 && y < 10;
                check(bool(raster(d).pixel(x, y).a) == wanted,
                      "Sub clears one pixel from each internal vertical and horizontal transition");
                filled += raster(d).pixel(x, y).a != 0;
            }
        check(result.performed && filled == 25 && raster(d).pixel(4, 4) == retas::Pixel{},
              "eroded present pixels become transparent white");
        d = document(16, 16, depth);
        retas::fill_rectangle(raster(d), {3, 3, 6, 6}, color);
        result = retas::apply_line_volume(d, s, false, retas::Rect{3, 3, 6, 6});
        check(result.performed && result.changed_pixels == 0 && raster(d).pixel(3, 3) == color &&
                  raster(d).pixel(8, 8) == color,
              "Sub does not invent transparent neighbors beyond the work ROI");
    }
    auto d = document();
    raster(d).set_pixel(7, 8, red);
    raster(d).set_pixel(9, 8, blue);
    retas::LineVolumeSettings s;
    s.add_px = 2;
    retas::apply_line_volume(d, s, false);
    check(raster(d).pixel(8, 8) == blue, "later same-row source wins a color collision");
    d = document(520, 32);
    raster(d).set_pixel(255, 9, red);
    raster(d).set_pixel(256, 8, blue);
    retas::apply_line_volume(d, s, false);
    check(raster(d).pixel(255, 8) == blue, "tile order wins over global row order at a 256-pixel boundary");
}
void masks_and_modes() {
    retas::LineVolumeSettings s;
    s.add_px = 2;
    auto d = document();
    raster(d).set_pixel(5, 5, red);
    retas::BinaryMask mask(16, 16);
    mask.set(6, 5);
    auto result = retas::apply_line_volume(d, s, false, retas::Rect{3, 3, 8, 8}, &mask);
    check(result.performed && result.changed_pixels == 1 && raster(d).pixel(6, 5) == red &&
              raster(d).pixel(4, 5).a == 0 && raster(d).pixel(5, 5) == red,
          "masked-out source contributes to the final allowed output but mask limits writeback");
    for (const retas::Rect writes :
         {retas::Rect{std::numeric_limits<int>::max(), 0, 1, 16},
          retas::Rect{std::numeric_limits<int>::min(), 0, std::numeric_limits<int>::max(), 16},
          retas::Rect{8, 8, -1, -1}}) {
        d = document();
        raster(d).set_pixel(8, 8, red);
        const auto before = d;
        result = retas::apply_line_volume(d, s, false, {}, nullptr, writes);
        check(result.handled && result.performed && result.changed_pixels == 0 &&
                  raster(d).same_pixels(*before.active_plane()->raster),
              "extreme or negative write bounds safely form an empty gate without overflowing integer endpoints");
    }
    d = document();
    raster(d).set_pixel(2, 5, red);
    result = retas::apply_line_volume(d, s, false, retas::Rect{3, 3, 8, 8});
    check(result.performed && !raster(d).pixel(3, 5).a, "source beyond the work ROI does not grow into it");
    for (int depth : {32, 64})
        for (int mode : {1, 5}) {
            d = document(16, 16, depth);
            d.active_plane()->common.opacity_mode = mode;
            raster(d).set_pixel(8, 8, retas::Pixel::rgba8(255, 255, 255));
            result = retas::apply_line_volume(d, s, false);
            check(result.performed && bool(raster(d).pixel(9, 8).a) == (mode == 1),
                  "mode5 treats exact white as transparent while normal mode grows white ink");
        }
    for (int mode : {2, 3, 4}) {
        d = document();
        s.type = mode;
        const auto before = d;
        result = retas::apply_line_volume(d, s, false);
        check(!retas::can_apply_line_volume(d, s) && !result.performed &&
                  raster(d).same_pixels(*before.active_plane()->raster),
              "vector factor/constant modes never run a raster substitute");
    }
    s.type = 0;
    s.whole_line = 1;
    d = document();
    raster(d).set_pixel(8, 8, red);
    auto other = d;
    s.whole_line = 0;
    retas::apply_line_volume(other, s, false);
    s.whole_line = 1;
    retas::apply_line_volume(d, s, false);
    check(raster(d).same_pixels(raster(other)), "WholeLine is stored but has no raster arithmetic effect");
    d = document();
    raster(d).set_pixel(8, 8, red);
    s.add_mm = .5;
    result = retas::apply_line_volume(d, s, true);
    check(!result.performed, "metric amount converts before truncating the half width");
    s.add_mm = .51;
    result = retas::apply_line_volume(d, s, true);
    check(result.performed && raster(d).pixel(9, 8) == red,
          "metric threshold crosses to one radius at actual document DPI");
}
void sparse_and_history() {
    const auto latent = retas::Pixel::rgba8(20, 70, 100, 0);
    retas::LineVolumeSettings s;
    s.add_px = 2;
    auto d = document(256, 256);
    raster(d).set_pixel(100, 100, latent);
    auto result = retas::apply_line_volume(d, s, false);
    check(result.performed && result.changed_pixels == 0 && raster(d).pixel(100, 100) == latent,
          "odd Add absent full result block skips merging and preserves target hidden RGB");
    d = document(256, 256);
    raster(d).set_pixel(100, 100, latent);
    result = retas::apply_line_volume(d, s, false, retas::Rect{90, 90, 20, 20});
    check(result.performed && raster(d).pixel(100, 100) == retas::Pixel{},
          "odd Add partial Copy materializes transparent white before merge");
    d = document(256, 256);
    raster(d).set_pixel(100, 100, latent);
    s.add_px = 4;
    retas::apply_line_volume(d, s, false, retas::Rect{90, 90, 20, 20});
    check(raster(d).pixel(100, 100) == latent, "even Add retains the initial scratch hidden RGB");
    s.add_px = 2;
    d = document(256, 256, 64);
    raster(d).set_pixel(100, 100, {12, 345, 678, 0});
    retas::apply_line_volume(d, s, false);
    check(raster(d).tiles.size() == 1 && raster(d).pixel(100, 100) == retas::Pixel{},
          "64-bit Copy materializes even a full missing result block as transparent white");
    for (int depth : {32, 64}) {
        d = document(256, 256, depth);
        s.type = 1;
        s.sub_px = 3;
        result = retas::apply_line_volume(d, s, false, retas::Rect{90, 90, 20, 20});
        check(result.performed && raster(d).tiles.size() == 1 &&
                  raster(d).pixel(100, 100) == retas::Pixel{0, 0, 0, 0} && raster(d).pixel(80, 80) == retas::Pixel{},
              "Sub absent getter writes transparent black only inside the eligible work ROI");
    }
    for (int depth : {32, 64}) {
        d = document(512, 16, depth);
        for (int y = 0; y < 16; ++y)
            raster(d).set_pixel(255, y, red);
        check(!raster(d).tiles.contains({1, 0}), "Sub boundary fixture starts with its right tile absent");
        retas::BinaryMask boundary(512, 16);
        boundary.set(270, 8);
        s.sub_px = 20;
        result = retas::apply_line_volume(d, s, false, retas::Rect{250, 0, 30, 16}, &boundary);
        check(
            result.performed && raster(d).tiles.contains({1, 0}) && raster(d).pixel(270, 8) == retas::Pixel{},
            "Sub transition clear materializes the next tile before final mask writeback, yielding white instead of absent black");
    }
    d = document();
    s.type = 0;
    s.add_px = 2;
    retas::BinaryMask denied(16, 16);
    result = retas::apply_line_volume(d, s, false, retas::Rect{2, 2, 4, 4}, &denied);
    check(result.performed && result.changed_pixels == 0,
          "nonempty native operation with a fully denying mask is still performed");
    retas::Document owner(d);
    const auto before = owner.data;
    result = retas::apply_line_volume(owner.data, s, false, retas::Rect{2, 2, 4, 4}, &denied);
    if (result.performed)
        owner.commit(before, "线宽", retas::HistorySelection::PreserveCurrent);
    check(owner.can_undo() && owner.modified(), "performed without pixel changes still creates native edit history");
    owner.undo();
    check(!owner.can_undo() && owner.can_redo(), "no-op pixel history remains an undoable operation");
}
void mixed_dpi() {
    using namespace retas;
    for (double ratio : {.5, 1.0, 1.5, 2.0}) {
        auto d = document(32, 24);
        auto& p = *d.active_plane();
        p.common.resolution = 100 * ratio;
        p.raster = Raster(64, 64, 32, 100 * ratio);
        p.raster->set_pixel(8, 8, red);
        LineVolumeSettings s;
        s.add_px = 4;
        BinaryMask mask(32, 24);
        mask.set(int(9 / ratio), int(8 / ratio));
        const auto r = apply_line_volume(d, s, false, Rect{4, 4, 24, 24}, &mask);
        check(r.handled && r.performed && raster(d).pixel(9, 8) == red,
              "LVOL final mask samples truncated inverse DPI owner coordinates");
        const int edge = int(int(28 * ratio) / ratio);
        check(rect(r.dirty, {4, 4, edge - 4 + 1, edge - 4 + 1}),
              "LVOL damage inversely truncates target ROI edges before the native extra edge");
    }
    auto d = document(32, 24);
    auto& p = *d.active_plane();
    p.raster->set_pixel(10, 10, red);
    auto small = p;
    small.common.resolution = 25;
    small.raster = Raster(8, 6, 32, 25);
    d.layers[0].planes.push_back(small);
    LineVolumeSettings s;
    s.add_px = 2;
    const auto before = encode_cel(d);
    Document owner(d);
    const auto r = execute_scoped_line_volume(owner, s, false, Rect{8, 8, 8, 8});
    check(r.performed && r.history_recorded && rect(r.dirty, {0, 0, 17, 17}),
          "zero-radius marked sibling contributes the native origin damage anchor");
    owner.undo();
    check(encode_cel(owner.data) == before, "mixed-DPI LVOL publishes one compound undo");
    owner.redo();
    check(owner.data.layers[0].planes[1].raster->tiles.empty() &&
              owner.data.active_plane()->raster->pixel(11, 10) == red,
          "compound redo retains no-op sibling and changed target");
    d = document(32, 24);
    raster(d).set_pixel(10, 10, red);
    RegionSelection selected;
    selected.state = SelectionLayerState::Mask;
    selected.bounds = {0, 0, 1, 1};
    selected.mask = std::make_shared<BinaryMask>(32, 24);
    const_cast<BinaryMask&>(*selected.mask).set(11, 10);
    const auto projected = project_selection(selected, {0, 0}, 32, 24);
    const auto physical =
        apply_line_volume(d, s, false, Rect{8, 8, 8, 8}, nullptr, {}, {}, LineEditCaller::Tool, projected);
    check(physical.performed && raster(d).pixel(11, 10) == red,
          "LVOL reads physical carrier bits outside logical selection bounds");
}
void targets_and_failure() {
    retas::LineVolumeSettings s;
    s.add_px = 2;
    auto d = document();
    raster(d).set_pixel(8, 8, red);
    auto sibling = *d.active_plane();
    sibling.raster = retas::Raster(16, 16, 64, 100);
    sibling.raster->set_pixel(5, 5, {12, 345, 678, 12345});
    d.layers[0].planes.push_back(sibling);
    auto unmarked = sibling;
    unmarked.common.flags[2] = 0;
    d.layers[0].planes.push_back(unmarked);
    auto hidden = sibling;
    hidden.common.flags[1] = 0;
    d.layers[0].planes.push_back(hidden);
    auto result = retas::apply_line_volume(d, s, false);
    check(result.performed && raster(d).pixel(9, 8) == red &&
              d.layers[0].planes[1].raster->pixel(6, 5) == retas::Pixel{12, 345, 678, 12345} &&
              !d.layers[0].planes[2].raster->pixel(6, 5).a && !d.layers[0].planes[3].raster->pixel(6, 5).a,
          "runner edits every visible marked plane, excluding hidden and unmarked siblings");
    d = document();
    raster(d).set_pixel(8, 8, red);
    auto busy = *d.active_plane();
    busy.common.flags[0] = 1;
    d.layers[0].planes.push_back(busy);
    result = retas::apply_line_volume(d, s, false);
    check(result.performed && raster(d).pixel(9, 8) == red && d.layers[0].planes[1].raster->same_pixels(*busy.raster) &&
              d.layers[0].planes[1].pixels_changed == busy.pixels_changed &&
              d.layers[0].planes[1].common.flags == busy.common.flags,
          "busy marked siblings retain pixels and raw state while ordinary marked siblings execute");
    d = document();
    d.active_plane()->common.flags[0] = 1;
    const auto busy_changed = d.active_plane()->pixels_changed;
    result = retas::apply_line_volume(d, s, false);
    check(result.handled && !result.performed && d.active_plane()->pixels_changed == busy_changed,
          "only busy targets do not produce performed history");
    d = document();
    d.layers[0].common.flags[0] = 1;
    check(!retas::can_apply_line_volume(d, s) && retas::can_apply_line_volume(d, s, retas::LineEditCaller::Menu),
          "owner busy disables the interactive tool but does not block the direct menu's per-plane enumeration");
    d = document();
    raster(d).set_pixel(8, 8, red);
    busy.raster->tiles.begin()->second = std::make_shared<retas::Bytes>(1);
    busy.raster->resolution = 200;
    d.layers[0].planes.push_back(busy);
    result = retas::apply_line_volume(d, s, false);
    check(result.handled && result.performed && raster(d).pixel(9, 8) == red,
          "busy siblings are skipped by target preflight and data validation too");
    d = document();
    raster(d).set_pixel(8, 8, red);
    auto before = d;
    std::stop_source stop;
    stop.request_stop();
    result = retas::apply_line_volume(d, s, false, {}, nullptr, {}, stop.get_token());
    check(result.cancelled && !result.performed && raster(d).same_pixels(raster(before)),
          "pre-requested cancellation leaves the entire target unchanged");
    auto bad = *d.active_plane();
    bad.raster->tiles.begin()->second = std::make_shared<retas::Bytes>(1);
    d.layers[0].planes.push_back(bad);
    before = d;
    result = retas::apply_line_volume(d, s, false);
    check(!result.handled && !result.performed && raster(d).same_pixels(*before.active_plane()->raster),
          "malformed later sibling rejects before any plane output is published");
    d = document();
    d.active_plane()->common.opacity_mode = 4;
    check(!retas::can_apply_line_volume(d, s), "current mask mode is rejected before a gesture");
    d = document();
    d.active_plane()->raster->resolution = 200;
    check(!retas::can_apply_line_volume(d, s), "inconsistent plane and raster DPI rejects before dispatch");
    d = document();
    d.active_plane()->common.resolution = d.active_plane()->raster->resolution = 150;
    result = retas::apply_line_volume(d, s, false, retas::Rect{1073741823, 0, INT32_MIN, 1});
    check(!result.handled && !result.performed, "negative mixed-DPI extent rejects before signed32 subtraction");
    d = document(1, 1);
    d.layers[0].common.resolution = 144.0 * INT32_MAX;
    d.active_plane()->common.resolution = d.active_plane()->raster->resolution = 144;
    s.add_mm = 2;
    const auto damage_before = retas::encode_cel(d);
    result = retas::apply_line_volume(d, s, true, retas::Rect{0, 0, INT32_MAX, INT32_MAX});
    check(!result.handled && !result.performed && retas::encode_cel(d) == damage_before,
          "inverse dirty INTMAX plus native extra edge rejects atomically");
    d = document();
    s.add_mm = std::numeric_limits<double>::quiet_NaN();
    result = retas::apply_line_volume(d, s, true);
    check(!result.handled && !result.performed, "nonfinite operation parameters do not publish a partial result");
    for (int type : {0, 1}) {
        d = retas::make_document(16, 16, 32, 1e9);
        d.active_plane()->common.flags[2] = 1;
        raster(d).set_pixel(8, 8, red);
        before = d;
        s.type = type;
        s.add_mm = s.sub_mm = 2;
        result = retas::apply_line_volume(d, s, true);
        check(!result.handled && !result.performed && !result.error.empty() && raster(d).same_pixels(raster(before)) &&
                  d.active_plane()->pixels_changed == before.active_plane()->pixels_changed,
              "extreme finite DPI rejects before unbounded morphology and publishes no plane changes");
    }
    d = document(4000, 4000);
    s.type = 0;
    s.add_px = 20;
    raster(d).set_pixel(8, 8, red);
    before = d;
    result = retas::apply_line_volume(d, s, false);
    // Twenty added pixels produce ten four-neighbour passes, clipped at the page edges.
    unsigned filled = 0;
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) {
            const bool inside = std::abs(x - 8) + std::abs(y - 8) <= 10;
            filled += inside;
            check(inside ? raster(d).pixel(x, y) == red : !raster(d).pixel(x, y).a,
                  "large-page line width changed the clipped Manhattan footprint");
        }
    check(result.handled && result.performed && result.changed_pixels == filled - 1 && !raster(before).pixel(8, 9).a &&
              !raster(d).pixel(3999, 3999).a,
          "sparse expansion must preserve the input and report exactly the changed pixels");
}
void vector_contracts() {
    using namespace retas;
    using retas_test::vector_line_fixture;
    for (int depth : {32, 64})
        for (auto family : {0x22100000u, 0x24400000u, 0x20000200u})
            for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
                for (int type = 0; type < 5; ++type) {
                    const auto source = decode_cel(vector_line_fixture(depth, family, alias));
                    const auto before = encode_cel(source);
                    LineVolumeSettings s;
                    s.type = type;
                    s.whole_line = 1;
                    s.add_px = s.sub_px = 1;
                    s.mult = 1.25;
                    s.div = .5;
                    s.const_px = 3;
                    Document d(source);
                    const auto result = execute_line_volume(d, s, false);
                    auto expected = decode_vector_line_archive(source.layers[0]);
                    const int half = type == 0 || type == 4 ? 24 : type == 2 ? 20 : 8;
                    expected.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(float(half));
                    expected.lines[0].value.archived_bounds = {128 - half, 128 - half, 385 + half, 129 + half};
                    expected.models[0].value.scalars = {128,        128,        385,        129,
                                                        128 - half, 128 - half, 385 + half, 129 + half};
                    check(
                        result.handled && result.performed && result.history_recorded && result.changed_pixels == 0 &&
                            d.data.layers[0].specific == encode_vector_line_archive(expected),
                        "five direct vector modes publish exact F32 width and native persistent MC/LC caches for every base alias/depth");
                    check(d.data.layers[0].planes[0].specific == source.layers[0].planes[0].specific &&
                              !d.data.active_plane()->raster,
                          "vector width preserves raw plane membership and installs no raster");
                    const int lo = std::min(112, 128 - half) / 16, hi = std::max(401, 385 + half) / 16,
                              bot = std::max(145, 129 + half) / 16;
                    check(result.dirty == Rect{lo, lo, hi - lo + 1, bot - lo + 1},
                          "vector width maps old/new raw bounds then adds the native right/bottom caller edge");
                    const auto saved = encode_cel(d.data);
                    check(encode_cel(decode_cel(saved)) == retas_test::load_expectation::from_document(d.data),
                          "vector width saves/reopens complete persistent output");
                    d.undo();
                    check(encode_cel(d.data) == before && !d.can_undo(),
                          "vector width Undo restores all exact raw bytes");
                    d.redo();
                    check(encode_cel(d.data) == saved, "vector width Redo restores exact compound output");
                }
    const auto variable = [](int depth) {
        auto d = decode_cel(vector_line_fixture(depth));
        auto a = decode_vector_line_archive(d.layers[0]);
        a.models[0].value.flags = 1;
        const std::array<int, 3> ids{0, 2, 63};
        const std::array<float, 3> values{.5f, 1, 2};
        for (int i = 0; i < 3; ++i)
            a.scales.push_back(
                {ids[i], {std::bit_cast<std::uint32_t>(values[i]), i == 1 ? 0x3f000000u : 0x7fc12345u}, {0xdf}});
        a.high_water[1] = 99;
        a.subcurves[0].value.scales = {0, 2, 63};
        d.layers[0].specific = encode_vector_line_archive(a);
        return d;
    };
    for (int type = 0; type < 5; ++type) {
        const auto source = variable(64);
        Document d(source);
        LineVolumeSettings s;
        s.type = type;
        s.whole_line = 1;
        s.add_px = s.sub_px = 1;
        s.mult = 1.25;
        s.div = .5;
        s.const_px = 3;
        const auto result = execute_line_volume(d, s, false);
        auto expected = decode_vector_line_archive(source.layers[0]);
        int inflate{};
        if (type <= 1) {
            const std::array<float, 3> values = type == 0 ? std::array{1.0f, 1.5f, 2.5f} : std::array{0.0f, .5f, 1.5f};
            for (int i = 0; i < 3; ++i)
                expected.scales[i].value.scale_bits = std::bit_cast<std::uint32_t>(values[i]);
            inflate = type ? 24 : 40;
        } else if (type <= 3) {
            expected.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(type == 2 ? 20.0f : 8.0f);
            inflate = type == 2 ? 40 : 16;
        } else {
            expected.lines[0].value.half_width_bits = 0x41c00000;
            expected.scales.clear();
            expected.high_water[1] = 63;
            expected.subcurves[0].value.scales.clear();
            expected.models[0].value.flags = 3;
            inflate = 24;
        }
        expected.models[0].value.scalars = {128,           128,           385,           129,
                                            128 - inflate, 128 - inflate, 385 + inflate, 129 + inflate};
        expected.lines[0].value.archived_bounds = {128 - inflate, 128 - inflate, 385 + inflate, 129 + inflate};
        check(
            result.performed && result.history_recorded &&
                d.data.layers[0].specific == encode_vector_line_archive(expected),
            "variable Add/Sub update raw profile multipliers, Mult/Div scale base and Const frees sparse nodes with native H63");
        d.undo();
        check(encode_cel(d.data) == encode_cel(source),
              "variable profile edit restores exact node parameters/suffixes and H with Undo");
    }
    auto d = decode_cel(vector_line_fixture());
    LineVolumeSettings s;
    s.type = 1;
    s.sub_px = 100;
    auto result = apply_line_volume(d, s, false, {}, nullptr, {}, {}, LineEditCaller::Menu);
    check(result.performed && decode_vector_line_archive(d.layers[0]).lines[0].value.half_width_bits == 0x3f800000,
          "fixed vector Sub clamps half width at native1.0 rather than zero");
    d = decode_cel(vector_line_fixture());
    s.type = 2;
    s.mult = 1;
    Document noop(d);
    check(execute_line_volume(noop, s, false).history_recorded && noop.can_undo(),
          "equal vector width still performs cache rebuild and owns native history");
    d = variable(32);
    s.type = 1;
    s.sub_px = 100;
    check(apply_line_volume(d, s, false, {}, nullptr, {}, {}, LineEditCaller::Menu).performed &&
              decode_vector_line_archive(d.layers[0]).scales[2].value.scale_bits == 0,
          "variable Sub clamps multipliers at zero without changing base");
    d = variable(32);
    auto a = decode_vector_line_archive(d.layers[0]);
    a.scales[0].value.scale_bits = 0x80000000;
    d.layers[0].specific = encode_vector_line_archive(a);
    s.sub_px = 0;
    check(apply_line_volume(d, s, false, {}, nullptr, {}, {}, LineEditCaller::Menu).performed &&
              decode_vector_line_archive(d.layers[0]).scales[0].value.scale_bits == 0x80000000,
          "variable Sub clamps only strict negative values and preserves negative zero at zero amount");
    d = variable(32);
    a = decode_vector_line_archive(d.layers[0]);
    a.lines[0].value.half_width_bits = 0x40400000;
    d.layers[0].specific = encode_vector_line_archive(a);
    s.type = 0;
    s.add_px = 1;
    result = apply_line_volume(d, s, false, {}, nullptr, {}, {}, LineEditCaller::Menu);
    a = decode_vector_line_archive(d.layers[0]);
    check(
        result.performed && a.scales[0].value.scale_bits == 0x404aaaab && a.scales[1].value.scale_bits == 0x406aaaab &&
            a.scales[2].value.scale_bits == 0x40955555 &&
            a.models[0].value.scalars == std::array<int, 8>{128, 128, 385, 129, 115, 115, 398, 142},
        "binary64 8/3 quotient stays un-narrowed: exact profile bit and inflate13 differ from early F32 quotient/inflate14");
    for (int depth : {32, 64}) {
        auto source = variable(depth);
        auto a = decode_vector_line_archive(source.layers[0]);
        a.vertices.push_back({2, {128, 256, {1}}, {0xe1}});
        a.vertices.push_back({3, {384, 256, {1}}, {0xe2}});
        a.subcurves.push_back({1, {2, 3, 128, 256, 1, {}}, {0xe3}});
        auto m = a.models[0];
        m.index = 1;
        m.value.subcurves = {1};
        m.value.flags = 3;
        m.value.scalars = {128, 256, 385, 257, 112, 240, 401, 273};
        a.models.push_back(m);
        a.lines[0].value.members.push_back({1, 1});
        a.high_water[0] = 3;
        a.high_water[2] = a.high_water[3] = 1;
        source.layers[0].specific = encode_vector_line_archive(a);
        source.layers[0].planes[0].family = 0x21120001;
        Writer refs;
        refs.i32(1);
        refs.i32(0);
        refs.u8(0xc3);
        source.layers[0].planes[0].specific = refs.data;
        const auto before = encode_cel(source);
        Document doc(source);
        s.type = 0;
        s.add_px = 20;
        s.whole_line = 1;
        const auto result = execute_line_volume(doc, s, false);
        auto expected = a;
        expected.scales[0].value.scale_bits = 0x408c0000;
        expected.scales[1].value.scale_bits = 0x4092aaaa;
        expected.scales[2].value.scale_bits = 0x40a00000;
        expected.scales.push_back({1, {0x3ed55555, 0}, {}});
        expected.scales.push_back({3, {0x3ed55555, 0x3f800000}, {}});
        std::ranges::sort(expected.scales, {}, &VectorPoolRecord<VectorLineScale>::index);
        expected.high_water[1] = 63;
        expected.lines[0].value.half_width_bits = 0x4219999a;
        expected.subcurves[1].value.scales = {1, 3};
        expected.models[0].value.scalars = {128, 128, 385, 129, -64, -64, 577, 321};
        expected.models[1].value.flags = 1;
        expected.lines[0].value.archived_bounds = {-64, -64, 577, 321};
        check(
            result.performed && result.history_recorded &&
                doc.data.layers[0].specific == encode_vector_line_archive(expected),
            "Add maximum12 normalizes with exact F32 literals, uses first member class and creates empty fixed profile in native lowest-free slots1/3/H63");
        doc.undo();
        check(encode_cel(doc.data) == before, "normalized mixed-member profile creation is fully undoable");
        doc.redo();
        check(doc.data.layers[0].specific == encode_vector_line_archive(expected),
              "normalized mixed-member profile Redo retains exact bits and IDs");
    }
    d = decode_cel(vector_line_fixture());
    auto empty = d.layers[0].planes[0];
    Writer topology, refs, specific;
    topology.i32(0);
    topology.i32(0);
    refs.i32(0);
    specific.section(topology.data);
    specific.section(refs.data);
    empty.specific = specific.data;
    d.layers[0].planes.push_back(empty);
    s.type = 0;
    s.add_px = 1;
    result = apply_line_volume(d, s, false, {}, nullptr, {}, {}, LineEditCaller::Menu);
    check(
        result.performed && result.dirty == Rect{0, 0, 26, 10},
        "empty selected sibling contributes its native zero-rect plus1 caller damage alongside a changed positive Line");
    const auto source = variable(32);
    for (unsigned fault = 0; fault < 4; ++fault) {
        auto invalid = source;
        s.type = 0;
        s.add_px = 1;
        s.whole_line = 1;
        std::stop_source stop;
        std::optional<Rect> bounds;
        if (fault == 0)
            bounds = Rect{8, 8, -2, 2};
        else if (fault == 1)
            s.add_mm = std::numeric_limits<double>::infinity();
        else if (fault == 2)
            stop.request_stop();
        else {
            invalid.layers[0].planes.push_back(invalid.layers[0].planes[0]);
            invalid.layers[0].planes[1].family = 0x40000001;
        }
        const auto before = encode_cel(invalid);
        result = apply_line_volume(invalid, s, fault == 1, bounds, nullptr, {}, stop.get_token(), LineEditCaller::Menu);
        check(!result.performed && (!result.handled || result.cancelled) && encode_cel(invalid) == before,
              "invalid scope/numeric packet, cancellation and sibling failures roll back the complete vector graph");
    }
    for (bool first : {false, true}) {
        auto d = source;
        auto a = decode_vector_line_archive(d.layers[0]);
        auto empty = a.models[0];
        empty.index = 1;
        empty.value.subcurves.clear();
        a.models.push_back(empty);
        a.high_water[3] = 1;
        if (first)
            a.lines[0].value.members.insert(a.lines[0].value.members.begin(), {1, 1});
        else
            a.lines[0].value.members.push_back({1, 1});
        d.layers[0].specific = encode_vector_line_archive(a);
        const auto before = encode_cel(d);
        s.type = 0;
        const auto result = apply_line_volume(d, s, false, {}, nullptr, {}, {}, LineEditCaller::Menu);
        check(
            !result.handled && !result.performed && encode_cel(d) == before,
            "empty first/last MC is outside the endpoint-rebuild proof and rejects atomically even when another MC hits");
    }
    {
        auto d = source;
        d.active_plane()->common.opacity_mode = 4;
        const auto before = encode_cel(d);
        s.type = 0;
        Document doc(d);
        check(
            !can_apply_line_volume(d, s, LineEditCaller::Menu) &&
                !apply_line_volume(d, s, false, {}, nullptr, {}, {}, LineEditCaller::Menu).handled &&
                !execute_line_volume(doc, s, false).handled && encode_cel(d) == before &&
                encode_cel(doc.data) == before && !doc.can_undo(),
            "native mode4 query refusal applies to vector current target before family dispatch and preserves data/history");
    }
    {
        auto source = variable(32);
        auto a = decode_vector_line_archive(source.layers[0]);
        a.scales.erase(a.scales.begin() + 1);
        a.subcurves[0].value.scales = {0, 63};
        a.scales[1].index = 2;
        a.subcurves[0].value.scales = {0, 2};
        a.scales.push_back({63, {0x3f800000, 0}, {0xe1}});
        for (int i = 1; i < 3; ++i) {
            const int va = i * 2;
            const int y = 128 + i * 96;
            a.vertices.push_back({va, {128, y, {i}}, {0xe2}});
            a.vertices.push_back({va + 1, {384, y, {i}}, {0xe3}});
            a.subcurves.push_back(
                {i, {va, va + 1, 128, y, i, i == 1 ? std::vector<int>{63} : std::vector<int>{}}, {0xe4}});
            auto m = a.models[0];
            m.index = i;
            m.value.subcurves = {i};
            m.value.flags = 3;
            m.value.line = i == 1 ? 1 : 0;
            m.value.scalars = {128, y, 385, y + 1, 112, y - 16, 401, y + 17};
            a.models.push_back(m);
        }
        auto line = a.lines[0];
        line.index = 1;
        line.value.members = {{1, 1}};
        line.value.archived_bounds = {112, 208, 401, 241};
        a.lines.push_back(line);
        a.lines[0].value.members.push_back({2, 1});
        a.lines[0].value.archived_bounds = {112, 112, 401, 337};
        a.high_water[0] = 5;
        a.high_water[2] = a.high_water[3] = 2;
        a.high_water[5] = 1;
        source.layers[0].specific = encode_vector_line_archive(a);
        auto& p = source.layers[0].planes[0];
        p.family = 0x21120001;
        Writer r0;
        r0.i32(1);
        r0.i32(0);
        p.specific = r0.data;
        p.common.flags[2] = 0;
        auto other = p;
        other.common.flags[2] = 1;
        Writer r1;
        r1.i32(1);
        r1.i32(1);
        other.specific = r1.data;
        source.layers[0].planes.push_back(other);
        source.layers[0].current_plane = 1;
        Document doc(source);
        s.type = 4;
        s.const_px = 3;
        check(execute_line_volume(doc, s, false).performed &&
                  decode_vector_line_archive(doc.data.layers[0]).high_water[1] == 63 &&
                  doc.data.layers[0].runtime_vector_high_water[1] == 63,
              "Const releases high slot63 without collapsing live allocator H");
        doc.data.layers[0].current_plane = 0;
        doc.data.layers[0].planes[0].common.flags[2] = 1;
        doc.data.layers[0].planes[1].common.flags[2] = 0;
        const auto before = encode_cel(doc.data);
        auto reopened = decode_cel(before);
        check(!reopened.layers[0].runtime_vector_high_water[1],
              "native save/reopen reconstructs runtime allocator state rather than serializing the live tag");
        s.type = 0;
        s.add_px = 20;
        const auto live = execute_line_volume(doc, s, false);
        const auto fresh = apply_line_volume(reopened, s, false, {}, nullptr, {}, {}, LineEditCaller::Menu);
        const auto live_archive = decode_vector_line_archive(doc.data.layers[0]),
                   fresh_archive = decode_vector_line_archive(reopened.layers[0]);
        check(live.performed && live.history_recorded && fresh.performed && live_archive.high_water[1] == 63 &&
                  fresh_archive.high_water[1] == 3 &&
                  live_archive.subcurves[2].value.scales == std::vector<int>{1, 3} &&
                  fresh_archive.subcurves[2].value.scales == std::vector<int>{1, 3},
              "successive live Const/Add retains H63 while reopened-file Add correctly rebuilds H2 then extends to3");
        const auto after = encode_cel(doc.data);
        doc.undo();
        check(encode_cel(doc.data) == before && doc.data.layers[0].runtime_vector_high_water[1] == 63,
              "Undo restores exact allocator runtime state as well as archive bytes");
        doc.redo();
        check(encode_cel(doc.data) == after && doc.data.layers[0].runtime_vector_high_water[1] == 63,
              "Redo restores allocator H for subsequent live operations");
    }
}
void paint_width_contracts() {
    using namespace retas;
    for (int depth : {32, 64})
        for (auto family : {0x21200000u, 0x20800000u})
            for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
                for (int type = 0; type < 5; ++type) {
                    auto source = retas_test::vector_paint_line_fixture(depth, family, alias);
                    for (int i = 0; i < 12; ++i)
                        if (i != 1)
                            source.layers[0].runtime_vector_high_water[i] = 100 + i;
                    auto a = decode_vector_paint_archive(source.layers[0]);
                    a.gradations = {{37, {0xde, 0xad, 0x81}, {0xef}}};
                    a.textures = {{39, {0xff, 0, 0x80}, {0xab}}};
                    a.face_high_water[4] = 37;
                    a.face_high_water[5] = 39;
                    source.layers[0].specific = encode_vector_paint_archive(a);
                    auto expected = source;
                    const int width = type == 0 || type == 4 ? 24 : type == 2 ? 20 : 8;
                    a.base.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(float(width));
                    a.base.lines[0].value.archived_bounds = {128 - width, 128 - width, 385 + width, 129 + width};
                    a.base.models[1].value.scalars = {128,         128,         385,         129,
                                                      128 - width, 128 - width, 385 + width, 129 + width};
                    expected.layers[0].specific = encode_vector_paint_archive(a);
                    Document doc(source);
                    LineVolumeSettings settings;
                    settings.type = type;
                    settings.whole_line = 1;
                    settings.add_px = settings.sub_px = 1;
                    settings.mult = 1.25;
                    settings.div = .5;
                    settings.const_px = 3;
                    const auto result = execute_line_volume(doc, settings, false);
                    check(
                        result.handled && result.performed && result.history_recorded &&
                            encode_cel(doc.data) == encode_cel(expected),
                        "all five Paint/Select Line modes retain complete Face/Border/opaque material archives, raw H and sibling plane bytes");
                    const int low = std::min(112, 128 - width) / 16, high = std::max(401, 385 + width) / 16,
                              bottom = std::max(145, 129 + width) / 16;
                    check(result.dirty == Rect{low, low, high - low + 1, bottom - low + 1},
                          "marked Face sibling skips width execution and contributes no empty rectangle damage");
                    expected.layers[0].runtime_vector_high_water[1] = -1;
                    check(
                        doc.data.layers[0].runtime_vector_high_water == expected.layers[0].runtime_vector_high_water,
                        "Paint width updates only the Scale live H and retains all eleven unrelated runtime pool tags");
                    const auto saved = encode_cel(doc.data);
                    check(encode_cel(decode_cel(saved)) == retas_test::load_expectation::from_document(doc.data),
                          "Paint line edit survives actual native envelope save/reopen");
                    doc.undo();
                    check(encode_cel(doc.data) == encode_cel(source) && doc.data.layers[0].runtime_vector_high_water ==
                                                                            source.layers[0].runtime_vector_high_water,
                          "Paint width Undo restores full owner and opaque Face leaves");
                    doc.redo();
                    check(encode_cel(doc.data) == saved && doc.data.layers[0].runtime_vector_high_water ==
                                                               expected.layers[0].runtime_vector_high_water,
                          "Paint width Redo restores complete candidate");
                }
    for (int depth : {32, 64}) {
        auto source = retas_test::vector_paint_line_fixture(depth);
        LineVolumeSettings s;
        s.type = 2;
        s.mult = 2;
        Document d(source);
        for (auto alias : {0x22100001u, 0x22100002u}) {
            auto current_face = source;
            current_face.layers[0].current_plane = 0;
            current_face.layers[0].planes[0].family = alias;
            Document face(current_face);
            check(!can_apply_line_volume(current_face, s, LineEditCaller::Menu) &&
                      !execute_line_volume(face, s, false).handled && !face.can_undo() &&
                      encode_cel(face.data) == encode_cel(current_face),
                  "current Paint Face/Select query remains refused while marked Face siblings skip");
        }
        source.layers[0].planes[1].common.flags[2] = 0;
        Document skipped(source);
        const auto no_op = execute_line_volume(skipped, s, false);
        check(no_op.handled && !no_op.performed && !skipped.can_undo() &&
                  encode_cel(skipped.data) == encode_cel(source),
              "only marked Faces cause no Line edit or history");
        std::stop_source stop;
        stop.request_stop();
        check(execute_line_volume(d, s, false, stop.get_token()).cancelled && !d.can_undo() &&
                  encode_cel(d.data) == encode_cel(retas_test::vector_paint_line_fixture(depth)),
              "Paint width cancellation retains complete graph and history");
    }
    for (int depth : {32, 64}) {
        auto source = retas_test::vector_paint_line_fixture(depth);
        auto a = decode_vector_paint_archive(source.layers[0]);
        a.base.models[1].value.flags = 1;
        a.base.subcurves[4].value.scales = {0, 63};
        a.base.scales = {{0, {0x3f800000, 0x7fc12345}, {0xe1}}, {63, {0x40e00000, 0xffc12345}, {0xe2}}};
        a.base.high_water[1] = 99;
        source.layers[0].specific = encode_vector_paint_archive(a);
        Document doc(source);
        LineVolumeSettings s;
        s.type = 0;
        s.add_px = 1;
        const auto added = execute_line_volume(doc, s, false);
        a.base.scales[0].value.scale_bits = 0x3f800000;
        a.base.scales[1].value.scale_bits = 0x40a00000;
        a.base.lines[0].value.half_width_bits = 0x41c00000;
        a.base.models[1].value.scalars = {128, 128, 385, 129, 8, 8, 505, 249};
        a.base.lines[0].value.archived_bounds = {8, 8, 505, 249};
        check(
            added.performed && doc.data.layers[0].specific == encode_vector_paint_archive(a) &&
                doc.data.layers[0].runtime_vector_high_water[1] == 63,
            "Paint variable Add renormalizes stored endpoint profiles and reconstructs live Scale H63 while retaining raw H99");
        const auto before_const = encode_cel(doc.data);
        s.type = 4;
        s.const_px = 2;
        const auto fixed = execute_line_volume(doc, s, false);
        a.base.scales.clear();
        a.base.subcurves[4].value.scales.clear();
        a.base.high_water[1] = 63;
        a.base.models[1].value.flags = 3;
        a.base.lines[0].value.half_width_bits = 0x41800000;
        a.base.models[1].value.scalars = {128, 128, 385, 129, 112, 112, 401, 145};
        a.base.lines[0].value.archived_bounds = {112, 112, 401, 145};
        check(fixed.performed && doc.data.layers[0].specific == encode_vector_paint_archive(a) &&
                  doc.data.layers[0].runtime_vector_high_water[1] == 63,
              "successive Paint Const frees only owned sparse Scale nodes and retains native live H63");
        const auto after = encode_cel(doc.data);
        doc.undo();
        check(encode_cel(doc.data) == before_const && doc.data.layers[0].runtime_vector_high_water[1] == 63,
              "Paint Const Undo restores variable profile values, suffixes and live H");
        doc.redo();
        check(encode_cel(doc.data) == after, "Paint Const Redo restores complete owner");
    }
}
void attached_width_contracts() {
    using namespace retas;
    for (int depth : {32, 64}) {
        auto source = retas_test::vector_joined_width_fixture(depth);
        auto a = decode_vector_line_archive(source.layers[0]);
        const auto before = encode_cel(source);
        Document doc(source);
        LineVolumeSettings s;
        s.type = 2;
        s.mult = 2;
        const auto result = execute_line_volume(doc, s, false);
        a.lines[0].value.half_width_bits = 0x41020000;
        a.lines[1].value.half_width_bits = 0x41810000;
        a.lines[0].value.archived_bounds = {239, 247, 394, 266};
        a.lines[1].value.archived_bounds = {239, 112, 273, 273};
        a.models[0].value.scalars = {256, 256, 385, 257, 239, 247, 394, 266};
        a.models[1].value.scalars = {256, 128, 257, 257, 239, 112, 273, 273};
        a.models[0].value.crosspoints[0] = 0;
        a.models[1].value.crosspoints[0] = 1;
        a.crosspoints = {{0, {{3, 0, 0, 0, 239, 264, 0, 0, 0, 0, 0, 0, 255, 247}}, {}},
                         {1, {{0, 3, 0, 0, 272, 255, 0, 0, 0, 0, 0, 0, 239, 264}}, {}}};
        a.high_water[4] = 1;
        auto expected = source;
        expected.layers[0].specific = encode_vector_line_archive(a);
        if (!result.handled)
            std::cerr << result.error << '\n';
        check(
            result.handled && result.performed && result.history_recorded &&
                encode_cel(doc.data) == encode_cel(expected),
            "actual shared-Vertex width rebuild uses asymmetric CP literals and visits a later Line after its live saved gate becomes eligible");
        check(doc.data.layers[0].runtime_vector_high_water[4] == 1 && !(a.models[0].value.flags & 0x30) &&
                  !(a.models[1].value.flags & 0x30),
              "automatic same-plane corner CP allocation reconstructs H without setting retention flags");
        const auto after = encode_cel(doc.data);
        doc.undo();
        check(encode_cel(doc.data) == before && !doc.data.layers[0].runtime_vector_high_water[4],
              "attached width Undo restores both neighboring Lines and allocator tags");
        doc.redo();
        check(encode_cel(doc.data) == after && doc.data.layers[0].runtime_vector_high_water[4] == 1,
              "attached width Redo restores exact full and incremental cache ordering");
        check(encode_cel(decode_cel(after)) == retas_test::load_expectation::from_document(doc.data),
              "attached width output retains native CP and member identities across save/reopen");
    }
    for (int depth : {32, 64}) {
        auto source = decode_cel(retas_test::vector_line_fixture(depth, 0x22100000, 0x21120001, 0, 0, 32, 32));
        auto a = decode_vector_line_archive(source.layers[0]);
        a.vertices = {{0, {128, 128, {0, 3}}, {}},
                      {1, {384, 128, {0, 1}}, {}},
                      {2, {384, 384, {1, 2}}, {}},
                      {3, {128, 384, {2, 3}}, {}}};
        a.subcurves.clear();
        for (int i = 0; i < 4; ++i) {
            const auto& start = a.vertices[i].value;
            const auto& end = a.vertices[(i + 1) % 4].value;
            a.subcurves.push_back({i, {i, (i + 1) % 4, (start.x + end.x) / 2, (start.y + end.y) / 2, 0, {}}, {}});
        }
        a.models[0].value.flags = 15;
        a.models[0].value.subcurves = {0, 1, 2, 3};
        a.models[0].value.scalars = {128, 128, 385, 385, 112, 112, 401, 401};
        a.lines[0].value.archived_bounds = {112, 112, 401, 401};
        a.high_water[0] = a.high_water[2] = 3;
        source.layers[0].specific = encode_vector_line_archive(a);
        Document doc(source);
        LineVolumeSettings s;
        s.type = 2;
        s.mult = 1;
        const auto result = execute_line_volume(doc, s, false);
        a.models[0].value.crosspoints = {0, 1};
        a.crosspoints = {{0, {{0, 3, 0, 0, 128, 143, 0, 0, 0, 0, 0, 0, 112, 112}}, {}},
                         {1, {{3, 0, 0, 0, 112, 112, 0, 0, 0, 0, 0, 0, 143, 127}}, {}}};
        a.high_water[4] = 1;
        check(
            result.performed && result.history_recorded && doc.data.layers[0].specific == encode_vector_line_archive(a),
            "closed single-MC Line rebuild repeats its shared start/end Vertex and skips degree2 internal vertices with literal seam CPs");
        doc.undo();
        check(encode_cel(doc.data) == encode_cel(source), "closed width Undo restores the unallocated seam profiles");
    }
    for (int depth : {32, 64})
        for (bool alias : {false, true}) {
            auto source = decode_cel(retas_test::vector_line_fixture(depth, 0x22100000, 0x21120001));
            auto a = decode_vector_line_archive(source.layers[0]);
            a.vertices[0].value.x = 256;
            a.vertices[0].value.y = a.vertices[1].value.y = 256;
            a.subcurves[0].value.control_x = 272;
            a.subcurves[0].value.control_y = 256;
            a.models[0].value.flags = alias ? 0x33 : 0x13;
            a.models[0].value.crosspoints = {7, alias ? 7 : -1};
            a.lines[0].value.half_width_bits = 0x40820000;
            a.high_water[4] = 99;
            VectorCrosspoint cp;
            cp.words = alias ? std::array<std::uint32_t, 14>{1,   1,   0x3ba3d70a, 0x3c23d70a, 257, 258, 111,
                                                             222, 999, 888,        333,        444, 257, 254}
                             : std::array<std::uint32_t, 14>{2,   4,   0x3e99999a, 0x3f333333, 248, 260, 111,
                                                             222, 232, 260,        333,        444, 255, 252};
            a.crosspoints = {{7, cp, {0xee}}};
            source.layers[0].specific = encode_vector_line_archive(a);
            Document doc(source);
            LineVolumeSettings s;
            s.type = 2;
            s.mult = 1;
            const auto result = execute_line_volume(doc, s, false);
            a.crosspoints[0].value.words =
                alias ? std::array<std::uint32_t, 14>{1,   1,   0x3f800000, 0x3f800000, 384, 251, 111,
                                                      222, 384, 256,        333,        444, 384, 260}
                      : std::array<std::uint32_t, 14>{3,   3,   0x3e99999a, 0x3f333333, 248, 260, 111,
                                                      222, 232, 260,        333,        444, 254, 251};
            a.models[0].value.scalars = {256, 256, 385, 257, alias ? 252 : 248, 251, 389, 261};
            a.lines[0].value.archived_bounds = {alias ? 252 : 248, 251, 389, 261};
            check(
                result.performed && result.history_recorded &&
                    doc.data.layers[0].specific == encode_vector_line_archive(a) &&
                    !doc.data.layers[0].runtime_vector_high_water[4],
                "retained width rebuild converts modes2/4 or live sameCP trim alias in native head then tail order, preserving inactive fields and raw H");
            const auto after = encode_cel(doc.data);
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(source), "retained CP width Undo restores complete source");
            doc.redo();
            check(encode_cel(doc.data) == after, "retained CP width Redo restores all raw words");
        }
    {
        auto source = decode_cel(retas_test::vector_line_fixture());
        auto a = decode_vector_line_archive(source.layers[0]);
        a.subcurves[0].value.control_x = INT32_MIN;
        a.subcurves[0].value.control_y = INT32_MAX;
        source.layers[0].specific = encode_vector_line_archive(a);
        auto ignored = make_document(32, 24, 32, 144).layers[0].planes[0];
        ignored.common.flags[2] = 0;
        ignored.raster->set_pixel(0, 0, red);
        source.layers[0].planes.push_back(ignored);
        Document doc(source);
        LineVolumeSettings s;
        s.type = 2;
        s.mult = 1;
        check(execute_line_volume(doc, s, false).performed &&
                  doc.data.layers[0].specific == source.layers[0].specific &&
                  doc.data.layers[0].planes[1].raster->same_pixels(*ignored.raster),
              "ordinary linear no-CP width ignores unused raw controls and unselected known non-Line sibling content");
    }
    {
        auto source = decode_cel(retas_test::vector_line_fixture());
        auto a = decode_vector_line_archive(source.layers[0]);
        for (auto& r : a.vertices) {
            r.value.x += 1000;
            r.value.y += 1000;
        }
        a.lines[0].value.archived_bounds = {1000, 1000, 2000, 2000};
        source.layers[0].specific = encode_vector_line_archive(a);
        Document doc(source);
        LineVolumeSettings s;
        s.type = 2;
        s.mult = 2;
        const auto result = execute_line_volume(doc, s, false);
        check(result.handled && !result.performed && !doc.can_undo() && encode_cel(doc.data) == encode_cel(source),
              "saved off-frame Line gate skips geometry validation and retains untouched out-of-frame records");
    }
    {
        auto source = decode_cel(retas_test::vector_line_fixture());
        auto a = decode_vector_line_archive(source.layers[0]);
        a.models[0].value.crosspoints = {7, 7};
        a.high_water[4] = 99;
        a.crosspoints = {{7, {}, {0xef}}};
        source.layers[0].specific = encode_vector_line_archive(a);
        Document doc(source);
        LineVolumeSettings s;
        s.type = 2;
        s.mult = 1;
        const auto result = execute_line_volume(doc, s, false);
        check(!result.handled && !result.performed && !doc.can_undo() && encode_cel(doc.data) == encode_cel(source),
              "unretained shared CP deletion refuses atomically instead of publishing a dangling sibling endpoint");
    }
    for (int depth : {32, 64})
        for (int order = 0; order < 3; ++order) {
            auto source = decode_cel(retas_test::vector_line_fixture(depth));
            auto a = decode_vector_line_archive(source.layers[0]);
            a.high_water[4] = 99;
            a.models[0].value.crosspoints = order == 0   ? std::array{0, 1}
                                            : order == 1 ? std::array{1, 0}
                                                         : std::array{63, 2};
            a.crosspoints =
                order == 2 ? std::vector<VectorPoolRecord<VectorCrosspoint>>{{0, {}, {}}, {2, {}, {}}, {63, {}, {}}}
                           : std::vector<VectorPoolRecord<VectorCrosspoint>>{{0, {}, {}}, {1, {}, {}}};
            source.layers[0].specific = encode_vector_line_archive(a);
            Document doc(source);
            LineVolumeSettings s;
            s.type = 2;
            s.mult = 1;
            const auto result = execute_line_volume(doc, s, false);
            a.models[0].value.crosspoints = {-1, -1};
            if (order == 2)
                a.crosspoints.resize(1);
            else
                a.crosspoints.clear();
            const int high = order == 0 ? 1 : order == 1 ? -1 : 63;
            a.high_water[4] = high;
            check(
                result.history_recorded && doc.data.layers[0].specific == encode_vector_line_archive(a) &&
                    doc.data.layers[0].runtime_vector_high_water[4] == high,
                "actual public width releases unretained dense/sparse CPs in head/tail order with native H1/-1/63 and unchanged geometry caches");
            const auto after = encode_cel(doc.data);
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(source) && !doc.data.layers[0].runtime_vector_high_water[4],
                  "CP release Undo restores complete raw pool and original allocator reconstruction state");
            doc.redo();
            check(encode_cel(doc.data) == after && doc.data.layers[0].runtime_vector_high_water[4] == high,
                  "CP release Redo retains native live H distinct from maxlive");
        }
}
}  // namespace
int main() {
    try {
        morphology();
        packed();
        masks_and_modes();
        sparse_and_history();
        mixed_dpi();
        targets_and_failure();
        vector_contracts();
        paint_width_contracts();
        attached_width_contracts();
        std::cout << "PASS " << checks << " LineVolume contracts\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
}
