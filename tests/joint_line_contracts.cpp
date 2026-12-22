#include "retas/joint_line.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include "../src/canvas/raster/native_offscreen.hpp"
#include "../src/vector/geometry/vector_mask_contour.hpp"
#include <algorithm>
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
const auto red = retas::Pixel::rgba8(210, 30, 40, 127), blue = retas::Pixel::rgba8(20, 60, 190, 201);
retas::DocumentData document(int depth = 32, int width = 40, int height = 40, double dpi = 100) {
    auto d = retas::make_document(width, height, depth, dpi);
    d.active_plane()->common.flags[2] = 1;
    return d;
}
retas::Raster& raster(retas::DocumentData& d) {
    return *d.active_plane()->raster;
}
void horizontal(retas::Raster& r, retas::Pixel a = red, retas::Pixel b = red, int gap_end = 15) {
    for (int x = 8; x <= 10; ++x)
        r.set_pixel(x, 20, a);
    for (int x = gap_end; x <= gap_end + 2; ++x)
        r.set_pixel(x, 20, b);
}
bool same(retas::Rect a, retas::Rect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
void packed() {
    for (int depth : {1, 2, 8, 16, 24}) {
        auto d = document();
        auto& p = *d.active_plane();
        p.common.depth = depth;
        p.raster = retas::Raster(40, 40, depth, 100);
        p.raster->color_order = depth == 24 ? 4 : 0;
        if (depth == 24)
            p.common.opacity_mode = 5;
        const auto raw = depth == 1    ? 1ull
                         : depth == 2  ? 3ull
                         : depth == 8  ? 91ull
                         : depth == 16 ? 0x597full
                                       : 0x102030ull;
        for (int x : {8, 9, 10, 15, 16, 17})
            retas::selection_detail::store_raw_pixel(*p.raster, x, 20, raw);
        retas::JointLineSettings s;
        s.gap_px = 2;
        s.line_width_px = 1;
        auto r = retas::apply_joint_line(d, s, false);
        const auto expected = depth == 1    ? 1ull
                              : depth == 2  ? 3ull
                              : depth == 8  ? 255ull
                              : depth == 16 ? 0x597full
                                            : 0x102030ull;
        check(r.handled && r.performed && r.changed_pixels == 4 &&
                  retas::selection_detail::raw_pixel(raster(d), 12, 20) == expected,
              "packed JINT uses black for depth<=8 and actual sampled gray/BGR for higher depths");
    }
}
void quantized_contours() {
    using namespace retas;
    using namespace vector_probe_detail;
    BinaryMask carrier(32, 32);
    Scope scope;
    scope.configured = true;
    scope.mask = &carrier;
    scope.mask_bounds = {2, 2, 26, 20};
    scope.forward = 8;
    scope.inverse = .125;
    scope.bounds = {16, 16, 224, 176};
    for (int depth : {32, 64})
        for (int gray : {126, 127})
            for (int alpha : {127, 128}) {
                Raster source(32, 32, depth, 200);
                for (int y = 2; y < 20; ++y)
                    for (int x = 2; x < 20; ++x)
                        source.set_pixel(x, y, Pixel::rgba8(gray, gray, gray, alpha));
                std::uint64_t storage{}, work{};
                const auto graph = vector_mask_detail::trace_raster(scope, source, storage, {work, {}});
                check(!graph.models.empty() == (gray == 126 && alpha == 128),
                      "high-DPI source2 conversion uses strict gray127 and alpha128 thresholds before tracing");
            }
    Raster source(32, 32, 2, 200);
    source.color_order = 0;
    for (int y = 2; y < 20; ++y)
        for (int x = 2; x < 20; ++x)
            selection_detail::store_raw_pixel(source, x, y, 3);
    std::uint64_t storage{}, work{};
    const auto black = vector_mask_detail::trace_raster(scope, source, storage, {work, {}});
    for (int y = 2; y < 20; ++y)
        for (int x = 20; x < 28; ++x)
            selection_detail::store_raw_pixel(source, x, y, 1);
    storage = work = 0;
    const auto neighbor = vector_mask_detail::trace_raster(scope, source, storage, {work, {}});
    check(!neighbor.models.empty() && neighbor.bounds.right > black.bounds.right,
          "raw2bit code1 is a contour neighbor even though it cannot seed a black contour");
    for (int y = 2; y < 20; ++y)
        for (int x = 2; x < 28; ++x)
            selection_detail::store_raw_pixel(source, x, y, 1);
    storage = work = 0;
    check(vector_mask_detail::trace_raster(scope, source, storage, {work, {}}).models.empty(),
          "code1-only source extent does not invent black seeds");
}
void mixed_dpi() {
    using namespace retas;
    JointLineSettings s;
    s.gap_px = 2;
    s.line_width_px = 1;
    auto low = document();
    low.active_plane()->common.resolution = 50;
    low.active_plane()->raster->resolution = 50;
    horizontal(raster(low));
    BinaryMask ends(40, 40);
    ends.set(10, 20);
    ends.set(15, 20);
    const auto lower = apply_joint_line(low, s, false, Rect{10, 20, 6, 1}, &ends);
    check(lower.handled && lower.performed && raster(low).pixel(12, 20) == red && same(lower.dirty, {10, 20, 6, 1}),
          "lower-DPI JINT retains unscaled ROI endpoint mask and target dirty");
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto high = document(32, 64, 48);
        auto& p = *high.active_plane();
        p.common.depth = depth;
        p.common.resolution = 200;
        p.raster = Raster(128, 96, depth, 200);
        p.raster->color_order = depth == 24 ? 4 : depth < 24 ? 0 : p.raster->color_order;
        const auto ink = Pixel::rgba8(0, 0, 0);
        for (int y = 37; y <= 43; ++y) {
            for (int x = 10; x <= 40; ++x)
                offscreen_detail::store_color(*p.raster, x, y, ink);
            for (int x = 50; x <= 100; ++x)
                offscreen_detail::store_color(*p.raster, x, y, ink);
        }
        if (depth >= 32)
            p.raster->set_pixel(45, 39, Pixel::rgba8(20, 60, 190, 127));
        s.gap_px = 8;
        s.line_width_px = 1;
        const auto result = apply_joint_line(high, s, false);
        check(result.handled, "high-DPI JINT accepts canonical native contour depth");
        if (depth == 24)
            check(!result.performed && result.changed_pixels == 0,
                  "allocated 24-bit white neighbors suppress black seed transitions in native2bit tracing");
        else
            check(result.performed && raster_stroke_surface_pixel(raster(high), 45, 39) == ink,
                  "high-DPI JINT uses black coverage and overwrites occupied low-alpha pixels");
    }
}
void basic() {
    for (int depth : {32, 64})
        for (int width : {1, 2, 5}) {
            auto d = document(depth);
            const auto color = depth == 32 ? red : retas::Pixel{1234, 23456, 34567, 45678};
            horizontal(raster(d), color, color);
            const auto before = d;
            retas::JointLineSettings s;
            s.gap_px = 1;
            s.line_width_px = width;
            auto result = retas::apply_joint_line(d, s, false);
            check(result.handled && !result.performed && raster(d).same_pixels(*before.active_plane()->raster),
                  "one search step cannot reach a five-pixel endpoint distance");
            s.gap_px = 2;
            result = retas::apply_joint_line(d, s, false);
            check(result.handled && result.performed && result.changed_pixels == 4 && result.connectors == 2 &&
                      same(result.dirty, {10, 20, 6, 1}),
                  "two directional searches find one gap and report its endpoint bbox");
            for (int y = 0; y < 40; ++y)
                for (int x = 0; x < 40; ++x) {
                    const auto wanted = y == 20 && x >= 8 && x <= 17 ? color : retas::Pixel{};
                    check(raster(d).pixel(x, y) == wanted,
                          "horizontal connector preserves exact RGBA and clips square-cap width to endpoint bbox");
                }
            auto again = retas::apply_joint_line(d, s, false);
            check(!again.performed && !again.connectors,
                  "continuous line has no new endpoint gap and creates no additional operation");
        }
    auto d = document();
    horizontal(raster(d), red, blue);
    retas::JointLineSettings s;
    s.line_width_px = 1;
    auto result = retas::apply_joint_line(d, s, false);
    check(result.performed && raster(d).pixel(12, 20) == red && raster(d).pixel(15, 20) == blue,
          "row-major first endpoint color fills gap without recoloring occupied pixels");
    d = document();
    raster(d).set_pixel(10, 20, red);
    raster(d).set_pixel(15, 20, blue);
    result = retas::apply_joint_line(d, s, false);
    check(!result.performed, "isolated pixels with no neighboring pattern do not invent a connector");
    d = document();
    horizontal(raster(d));
    result = retas::apply_joint_line(d, s, false, retas::Rect{10, 20, 6, 1});
    check(result.performed && raster(d).pixel(12, 20) == red,
          "one-pixel ROI inflation supplies endpoint-neighbor evidence outside original work bounds");
}
void masks_and_zero_width() {
    retas::JointLineSettings s;
    s.line_width_px = 1;
    auto d = document();
    horizontal(raster(d));
    retas::BinaryMask mask(40, 40);
    mask.set(10, 20);
    mask.set(15, 20);
    auto result = retas::apply_joint_line(d, s, false, {}, &mask);
    check(result.performed && result.changed_pixels == 4 && raster(d).pixel(12, 20) == red && !mask.test(12, 20),
          "only connector endpoints are mask-gated; line interior may cross denied pixels");
    d = document();
    horizontal(raster(d));
    mask.set(15, 20, false);
    result = retas::apply_joint_line(d, s, false, {}, &mask);
    check(!result.performed && !raster(d).pixel(12, 20).a, "denied destination endpoint rejects the entire connection");
    d = document();
    horizontal(raster(d), red, red, 18);
    raster(d).set_pixel(14, 20, blue);
    mask.set(18, 20);
    result = retas::apply_joint_line(d, s, false, {}, &mask);
    check(!result.performed && !raster(d).pixel(12, 20).a,
          "first occupied search hit denied by the mask does not fall through to a farther allowed hit");
    for (const retas::Rect bounds :
         {retas::Rect{std::numeric_limits<int>::max(), 0, 1, 40},
          retas::Rect{0, std::numeric_limits<int>::min(), 40, std::numeric_limits<int>::max()},
          retas::Rect{10, 20, -1, 1}}) {
        d = document();
        horizontal(raster(d));
        const auto before = d;
        result = retas::apply_joint_line(d, s, false, {}, nullptr, bounds);
        check(result.handled && !result.performed && raster(d).same_pixels(*before.active_plane()->raster),
              "extreme/negative endpoint bounds clip safely without signed overflow");
    }
    d = document(32, 40, 40, 25.4);
    horizontal(raster(d));
    s.gap_mm = 5;
    s.line_width_mm = .1;
    const auto before = d;
    result = retas::apply_joint_line(d, s, true);
    check(result.performed && result.connectors == 2 && result.changed_pixels == 0 &&
              raster(d).same_pixels(*before.active_plane()->raster),
          "metric width truncates to zero but qualifying connectors still own native history");
    retas::Document owner(before);
    const auto snapshot = owner.data;
    result = retas::apply_joint_line(owner.data, s, true);
    if (result.performed)
        owner.commit(snapshot, "接线", retas::HistorySelection::PreserveCurrent);
    check(owner.modified() && owner.can_undo(), "zero-width connector is a document edit even without changed pixels");
    owner.undo();
    check(!owner.modified() && !owner.can_undo() && owner.can_redo(), "zero-width history can be undone independently");
    d = document(32, 40, 40, 1);
    horizontal(raster(d));
    s.gap_mm = .1;
    result = retas::apply_joint_line(d, s, true);
    check(!result.performed, "zero normalized Gap skips processing entirely");
}
void diagonal_geometry() {
    retas::JointLineSettings s;
    s.gap_px = 1;
    s.line_width_px = 2;
    auto d = document();
    for (int n : {8, 9, 10, 13, 14, 15})
        raster(d).set_pixel(n, n, red);
    auto result = retas::apply_joint_line(d, s, false);
    check(result.performed && result.connectors == 2 && result.changed_pixels == 8 &&
              same(result.dirty, {10, 10, 4, 4}),
          "square-capped diagonal uses six-point polygon and endpoint-box dirty bounds");
    for (int y = 10; y <= 13; ++y)
        for (int x = 10; x <= 13; ++x) {
            const bool filled = std::abs(x - y) <= 1;
            check(bool(raster(d).pixel(x, y).a) == filled,
                  "width-two 45-degree native polygon covers the three diagonal bands inside endpoint bounds");
        }
    check(!raster(d).pixel(10, 9).a && !raster(d).pixel(9, 10).a,
          "scratch square cap outside endpoint box is not immediately copied back");
    d = document();
    raster(d).set_pixel(8, 8, red);
    raster(d).set_pixel(9, 9, red);
    raster(d).set_pixel(10, 10, red);
    raster(d).set_pixel(12, 11, blue);
    raster(d).set_pixel(13, 12, blue);
    raster(d).set_pixel(14, 13, blue);
    s.line_width_px = 1;
    result = retas::apply_joint_line(d, s, false);
    check(
        result.performed && result.connectors == 2 && result.changed_pixels == 2 && raster(d).pixel(11, 11) == red &&
            raster(d).pixel(11, 10) == blue,
        "frozen snapshot permits reverse connector and preserves direction-dependent Bresenham tie phase and endpoint colors");
}
void accumulated_scratch() {
    // Fixed ASM vector: the first connector leaves (4,4) outside its own
    // write box; only the second connector's box publishes that retained bit.
    for (int depth : {32, 64}) {
        auto d = document(depth, 16, 12);
        auto& r = raster(d);
        r.set_pixel(4, 2, blue);
        r.set_pixel(4, 5, blue);
        r.set_pixel(6, 6, red);
        r.set_pixel(7, 7, red);
        r.set_pixel(9, 6, blue);
        r.set_pixel(10, 7, blue);
        retas::BinaryMask endpoints(16, 12);
        for (const auto p : {std::pair{4, 2}, std::pair{4, 5}, std::pair{6, 6}, std::pair{9, 6}})
            endpoints.set(p.first, p.second);
        retas::JointLineSettings s;
        s.gap_px = 2;
        s.line_width_px = 2;
        auto result = retas::apply_joint_line(d, s, false, retas::Rect{4, 2, 6, 5}, &endpoints);
        check(result.performed && result.connectors == 2 && result.changed_pixels == 16 &&
                  raster(d).pixel(4, 4) == blue && raster(d).pixel(3, 4).a == 0,
              "later connector copies earlier scratch bit inside its own box using its own source color");
        for (const auto p : {std::pair{5, 5}, std::pair{6, 5}, std::pair{5, 6}})
            check(raster(d).pixel(p.first, p.second) == red,
                  "earlier connector's opaque red pixels retain their color");
    }
}
void color_modes() {
    retas::JointLineSettings s;
    s.line_width_px = 1;
    for (int depth : {32, 64})
        for (int mode : {1, 5}) {
            auto d = document(depth);
            d.active_plane()->common.opacity_mode = mode;
            const auto white = retas::Pixel::rgba8(255, 255, 255);
            horizontal(raster(d), white, white);
            auto result = retas::apply_joint_line(d, s, false);
            check(result.performed == (mode == 1) && bool(raster(d).pixel(12, 20).a) == (mode == 1),
                  "mode5 excludes white ink from the candidate snapshot");
            d = document(depth);
            d.active_plane()->common.opacity_mode = mode;
            retas::fill_rectangle(raster(d), {0, 0, 40, 40}, white);
            horizontal(raster(d));
            result = retas::apply_joint_line(d, s, false);
            check(result.performed == (mode == 5) && raster(d).pixel(12, 20) == (mode == 5 ? red : white),
                  "mode5 lets connector writes replace opaque white while normal mode treats it as occupied");
        }
}
void raw(retas::Raster& image, int x, int y, unsigned value) {
    auto& tile = image.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<retas::Bytes>(image.tile_bytes());
    const auto pixel = std::size_t(y % 256) * 256 + x % 256;
    if (image.depth >= 8) {
        (*tile)[pixel * (image.depth / 8)] = std::uint8_t(value);
        if (image.depth == 16)
            (*tile)[pixel * 2 + 1] = std::uint8_t(value >> 8);
    } else {
        const auto shift = 8 - image.depth - (pixel * image.depth) % 8;
        (*tile)[pixel * image.depth / 8] |= std::uint8_t(value << shift);
    }
}
void companion_evidence() {
    retas::JointLineSettings s;
    s.line_width_px = 1;
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (bool enabled : {false, true}) {
            auto d = document();
            d.active_plane()->family = 0x12100001;
            d.active_plane()->raster->set_pixel(15, 20, blue);
            auto line = *d.active_plane();
            line.family = 0x11110002;
            line.common.depth = depth;
            line.common.flags[2] = 0;
            line.raster = retas::Raster(40, 40, depth, 100);
            for (int x : {8, 9, 10, 16, 17}) {
                if (depth >= 32)
                    line.raster->set_pixel(x, 20, enabled ? red : retas::Pixel::rgba8(255, 255, 255));
                else if (depth == 24)
                    retas::selection_detail::store_raw_pixel(*line.raster, x, 20, enabled ? 0x123456 : 0xffffff);
                else
                    raw(*line.raster, x, 20,
                        enabled ? (depth == 2 ? 3 : 1)
                                : (depth == 2    ? 1
                                   : depth == 16 ? 0xff00
                                                 : 0));
            }
            d.layers[0].planes.push_back(std::move(line));
            const auto reference = *d.layers[0].planes[1].raster;
            auto result = retas::apply_joint_line(d, s, false);
            check(
                result.handled && result.performed == enabled &&
                    raster(d).pixel(12, 20) == (enabled ? blue : retas::Pixel{}),
                "exact main-line sibling supplies raw depth-specific snapshot evidence and source falls back to endpoint color");
            check(d.layers[0].planes[1].raster->same_pixels(reference), "unmarked evidence plane is read-only");
        }
}
void targets_and_limits() {
    retas::JointLineSettings s;
    s.line_width_px = 1;
    auto d = document();
    horizontal(raster(d));
    auto second = *d.active_plane();
    second.raster = retas::Raster(40, 40, 64, 100);
    horizontal(*second.raster);
    d.layers[0].planes.push_back(second);
    auto hidden = second;
    hidden.common.flags[1] = 0;
    d.layers[0].planes.push_back(hidden);
    auto busy = second;
    busy.common.flags[0] = 1;
    d.layers[0].planes.push_back(busy);
    auto result = retas::apply_joint_line(d, s, false);
    check(result.performed && result.changed_pixels == 8 && raster(d).pixel(12, 20) == red &&
              d.layers[0].planes[1].raster->pixel(12, 20) == red && !d.layers[0].planes[2].raster->pixel(12, 20).a &&
              !d.layers[0].planes[3].raster->pixel(12, 20).a,
          "all visible marked non-busy targets run while hidden and busy siblings are skipped");
    d = document();
    horizontal(raster(d));
    const auto before = d;
    std::stop_source stop;
    stop.request_stop();
    result = retas::apply_joint_line(d, s, false, {}, nullptr, {}, stop.get_token());
    check(result.cancelled && !result.performed && raster(d).same_pixels(*before.active_plane()->raster),
          "pre-requested cancellation leaves pixels unchanged");
    auto bad = *d.active_plane();
    bad.raster->tiles.begin()->second = std::make_shared<retas::Bytes>(1);
    d.layers[0].planes.push_back(bad);
    result = retas::apply_joint_line(d, s, false);
    check(!result.handled && !result.performed && raster(d).same_pixels(*before.active_plane()->raster),
          "malformed later target fails before any plane is published");
    d = document();
    s.gather_vector_edge = 1;
    check(!retas::can_apply_joint_line(d, s), "gather option refuses raster targets");
    s.gather_vector_edge = 0;
    d.active_plane()->common.opacity_mode = 4;
    check(!retas::can_apply_joint_line(d, s), "current mode4 mask target is rejected");
    d.active_plane()->common.opacity_mode = 1;
    d.active_plane()->raster->resolution = 200;
    check(!retas::can_apply_joint_line(d, s), "inconsistent plane and raster DPI rejects before dispatch");
    d = document(32, 40, 40, 1e9);
    horizontal(raster(d));
    result = retas::apply_joint_line(d, s, true);
    check(!result.handled && !result.performed, "extreme finite DPI is rejected before unbounded search");
    d = document(32, 4000, 4000);
    result = retas::apply_joint_line(d, s, false);
    check(result.handled && !result.cancelled && !result.performed && result.error.empty() && raster(d).tiles.empty(),
          "empty large raster should remain sparse when no endpoints meet");
    d = document(32, 16384, 16384);
    const auto empty = *d.active_plane();
    for (int n = 1; n < 9; ++n)
        d.layers[0].planes.push_back(empty);
    result = retas::apply_joint_line(d, s, false, retas::Rect{100, 100, 1, 1});
    check(
        result.handled && !result.cancelled && !result.performed && result.error.empty() &&
            d.layers[0].planes.size() == 9 &&
            std::ranges::all_of(d.layers[0].planes, [](const auto& p) { return p.raster && p.raster->tiles.empty(); }),
        "a small empty join should leave every sparse sibling untouched");
}
}  // namespace
int main() {
    try {
        basic();
        mixed_dpi();
        quantized_contours();
        packed();
        masks_and_zero_width();
        diagonal_geometry();
        accumulated_scratch();
        color_modes();
        companion_evidence();
        targets_and_limits();
        std::cout << "PASS " << checks << " JointLine contracts\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
