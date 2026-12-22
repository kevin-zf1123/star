#include "retas/filter_tools.hpp"
#include "retas/filters.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
retas::Pixel ink(int depth) {
    return depth == 32 ? retas::Pixel::rgba8(37, 71, 103) : retas::Pixel{1234, 23456, 34567, 45678};
}
retas::DocumentData tool_document(int width, int height, int depth = 32, double dpi = 144) {
    auto d = retas::make_document(width, height, depth, dpi);
    d.active_plane()->common.flags[2] = 1;
    return d;
}
}  // namespace
int main() {
    using namespace retas;
    try {
        {
            auto d = tool_document(260, 260, 64);
            auto companion = *d.active_plane();
            companion.family = 0x11110002;
            companion.common.flags[2] = 0;
            companion.raster = Raster(260, 260, 64);
            for (int y = 0; y < 260; ++y)
                for (int x = 0; x < 260; ++x)
                    companion.raster->set_pixel(x, y, Pixel{0, 0, 0, 65535});
            for (int y = 255; y <= 256; ++y)
                for (int x = 255; x <= 256; ++x)
                    companion.raster->set_pixel(x, y, Pixel{});
            auto& primary = *d.active_plane();
            primary.family = 0x12100001;
            primary.raster->set_pixel(255, 255, Pixel{40000, 0x1200, 30000, 0});
            d.layers[0].planes.insert(d.layers[0].planes.begin(), companion);
            d.layers[0].current_plane = 1;
            BinaryMask keep(260, 260);
            keep.set(256, 255);
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            settings.dust_type = 2;
            settings.size_px = 5;
            auto r = apply_filter_tool(d, FilterToolKind::Dust, settings, false, Rect{252, 252, 8, 8}, &keep);
            check(
                r.handled && r.changed_pixels == 1 && r.performed && r.storage_changed &&
                    d.active_plane()->raster->tiles.size() == 4 &&
                    d.active_plane()->raster->pixel(256, 255) == Pixel{40000, 0x1200, 30000, 0},
                "scanline probes materialize all four target blocks before alpha-zero replacement paints the retained neighbor sample");
        }
        for (int mode : {1, 5}) {
            auto d = tool_document(260, 260, 24);
            auto& primary = *d.active_plane();
            primary.family = 0x12100001;
            primary.raster->color_order = 4;
            primary.common.opacity_mode = mode;
            selection_detail::store_raw_pixel(*primary.raster, 255, 255, mode == 1 ? 0 : 0xffffff);
            primary.pixels_changed = false;
            auto companion = primary;
            companion.family = 0x11110002;
            companion.common.flags[2] = 0;
            companion.common.depth = 32;
            companion.raster = Raster(260, 260, 32);
            for (int y = 0; y < 260; ++y)
                for (int x = 0; x < 260; ++x)
                    companion.raster->set_pixel(x, y, Pixel::rgba8(0, 0, 0));
            for (int y = 255; y <= 256; ++y)
                for (int x = 255; x <= 256; ++x)
                    companion.raster->set_pixel(x, y, Pixel{});
            d.layers[0].planes.insert(d.layers[0].planes.begin(), companion);
            d.layers[0].current_plane = 1;
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            settings.dust_type = mode == 1 ? 0 : 1;
            settings.size_px = mode == 1 ? 1 : 5;
            BinaryMask keep(260, 260);
            keep.set(256, 255);
            auto r = apply_filter_tool(d, FilterToolKind::Dust, settings, false, Rect{252, 252, 8, 8},
                                       mode == 1 ? nullptr : &keep);
            if (mode == 1)
                check(r.handled && r.changed_pixels == 1 &&
                          selection_detail::raw_pixel(*d.active_plane()->raster, 255, 255) == 0xffffff,
                      "24-bit frozen opaque predicate never visits an absent primary block");
            else
                check(r.handled && r.changed_pixels == 1040 && r.performed && r.storage_changed &&
                          d.active_plane()->raster->tiles.size() == 3 &&
                          d.active_plane()->raster->tiles.contains({1, 0}) && d.active_plane()->pixels_changed,
                      "opaque Set32 white materializes logically opaque white RGB24 samples");
        }
        {
            auto d = tool_document(16, 16);
            auto& p = *d.active_plane();
            p.raster = Raster(32, 32, 32, 288);
            p.common.width = p.common.height = 32;
            p.common.resolution = 288;
            p.raster->set_pixel(8, 8, ink(32));
            auto r = apply_filter_tool(d, FilterToolKind::Blur, default_filter_tool_settings(FilterToolKind::Blur),
                                       false, Rect{8, 8, 2, 2});
            check(r.handled && r.performed && r.dirty == Rect{8, 8, 2, 2},
                  "mixed-DPI Blur retains its numeric owner work damage instead of inverse-scaling a target pixel box");
        }
        for (double ratio : {0.5, 1.5, 2.0}) {
            auto d = tool_document(16, 16);
            auto& p = *d.active_plane();
            p.raster = Raster(int(16 * ratio), int(16 * ratio), 32, 144 * ratio);
            p.common.width = p.raster->width;
            p.common.height = p.raster->height;
            p.common.resolution = 144 * ratio;
            const int x = int(8 * ratio), y = int(8 * ratio);
            p.raster->set_pixel(x, y, ink(32));
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            settings.size_px = 4;
            BinaryMask mask(16, 16);
            const auto r = apply_filter_tool(d, FilterToolKind::Dust, settings, false, Rect{2, 2, 12, 12}, &mask);
            check(
                r.handled && r.changed == (ratio != 2) &&
                    d.active_plane()->raster->pixel(x, y) == (ratio != 2 ? Pixel{} : ink(32)),
                "Dust lower-DPI and noninteger pixels outside cleanup retain membership; integer expansion clears zero cells");
        }
        {
            auto d = tool_document(24, 24);
            auto second = *d.active_plane();
            second.common.flags[2] = 1;
            second.raster = Raster(48, 48, 32, 288);
            second.common.width = second.common.height = 48;
            second.common.resolution = 288;
            d.active_plane()->raster->set_pixel(10, 10, ink(32));
            second.raster->set_pixel(20, 20, ink(32));
            d.layers[0].planes.push_back(second);
            auto result = apply_filter_tool(d, FilterToolKind::Dust, default_filter_tool_settings(FilterToolKind::Dust),
                                            false, Rect{4, 4, 14, 14});
            check(result.handled && result.changed_pixels == 2 &&
                      d.layers[0].planes[0].raster->pixel(10, 10) == Pixel{} &&
                      d.layers[0].planes[1].raster->pixel(20, 20) == Pixel{},
                  "Dust marked mixed-DPI planes publish atomically under a shared owner ROI");
        }
        for (int depth : {1, 2, 8, 16, 24}) {
            auto data = tool_document(12, 12);
            auto& plane = *data.active_plane();
            plane.common.depth = depth;
            plane.raster = Raster(12, 12, depth);
            plane.raster->color_order = depth == 24 ? 4 : 0;
            if (depth == 24)
                plane.common.opacity_mode = 5;
            const auto black = depth == 1    ? 1ull
                               : depth == 2  ? 3ull
                               : depth == 8  ? 255ull
                               : depth == 16 ? 255ull
                                             : 0ull;
            selection_detail::store_raw_pixel(*plane.raster, 6, 6, black);
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            auto r = apply_filter_tool(data, FilterToolKind::Dust, settings, false, Rect{2, 2, 8, 8});
            check(r.handled && r.changed && r.performed &&
                      selection_detail::raw_pixel(*data.active_plane()->raster, 6, 6) ==
                          (depth == 24 ? 0xffffffull : 0ull),
                  "packed Dust removes native opaque component with exact Set32 clear");
            if (depth != 24) {
                for (int yy = 3; yy <= 9; ++yy)
                    for (int xx = 3; xx <= 9; ++xx)
                        selection_detail::store_raw_pixel(*plane.raster, xx, yy, black);
                selection_detail::store_raw_pixel(*plane.raster, 6, 6, 0);
                settings.dust_type = 1;
                r = apply_filter_tool(data, FilterToolKind::Dust, settings, false, Rect{2, 2, 8, 8});
                check(r.handled && r.performed && r.changed &&
                          selection_detail::raw_pixel(*data.active_plane()->raster, 6, 6) == black,
                      "packed Dust fills enclosed transparent holes using native32 dominant neighbor keys");
                settings.dust_type = 0;
            }
            if (depth >= 8) {
                const auto source = *data.active_plane()->raster;
                r = apply_filter_tool(data, FilterToolKind::Blur, default_filter_tool_settings(FilterToolKind::Blur),
                                      false, Rect{2, 2, 8, 8});
                check(r.handled && r.performed && !r.changed && data.active_plane()->raster->same_pixels(source),
                      "low-depth Gaussian succeeds without publishing scratch pixels");
            }
            if (depth == 2 || depth == 16 || depth == 24) {
                settings.dust_type = 2;
                const auto source = *data.active_plane()->raster;
                r = apply_filter_tool(data, FilterToolKind::Dust, settings, false, Rect{2, 2, 8, 8});
                check(r.handled && !r.performed && !r.changed && data.active_plane()->raster->same_pixels(source),
                      "unsupported equality leaf remains an accepted Dust no-op without native damage or history");
            }
        }
        for (int depth : {32, 64}) {
            auto document = tool_document(24, 24, depth);
            auto& raster = *document.active_plane()->raster;
            raster.set_pixel(10, 10, ink(depth));
            const auto original = raster;
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            auto result = apply_filter_tool(document, FilterToolKind::Dust, settings, false, Rect{5, 5, 12, 12});
            check(result.handled && result.changed && result.changed_pixels == 1 &&
                      document.active_plane()->raster->pixel(10, 10) == Pixel{},
                  "dust removes enclosed opaque component");
            check(result.dirty.x == 9 && result.dirty.y == 9 && result.dirty.width == 4 && result.dirty.height == 4,
                  "dust expands changed damage once by one pixel");
            check(!apply_filter_tool(document, FilterToolKind::Dust, settings, false, Rect{5, 5, 12, 12}).changed,
                  "empty dust operation is unchanged");
            document.active_plane()->raster = original;
            check(!apply_filter_tool(document, FilterToolKind::Dust, settings, false, Rect{10, 5, 7, 12}).changed &&
                      document.active_plane()->raster->same_pixels(original),
                  "dust rejects component touching clipped work rectangle");
            auto& target = *document.active_plane()->raster;
            for (int x = 7; x <= 13; ++x)
                target.set_pixel(x, 10, ink(depth));
            const auto long_line = target;
            BinaryMask one(24, 24);
            one.set(10, 10);
            result = apply_filter_tool(document, FilterToolKind::Dust, settings, false, Rect{5, 5, 12, 12}, &one);
            check(!result.changed && document.active_plane()->raster->same_pixels(long_line),
                  "dust measures full component before applying sparse selection");
            settings.size_px = 8;
            result = apply_filter_tool(document, FilterToolKind::Dust, settings, false, Rect{5, 5, 12, 12}, &one);
            check(result.changed_pixels == 1 && document.active_plane()->raster->pixel(10, 10) == Pixel{} &&
                      document.active_plane()->raster->pixel(9, 10) == ink(depth),
                  "dust clips component writes to mask after eligibility");
            auto gaussian = tool_document(24, 24, depth);
            gaussian.active_plane()->raster->set_pixel(9, 10, ink(depth));
            const auto before = *gaussian.active_plane()->raster;
            auto blur = default_filter_tool_settings(FilterToolKind::Blur);
            blur.size_px = 4;
            result = apply_filter_tool(gaussian, FilterToolKind::Blur, blur, false, Rect{10, 10, 1, 1});
            check(result.changed && gaussian.active_plane()->raster->pixel(10, 10).a > 0,
                  "blur samples source outside selected rectangle");
            check(gaussian.active_plane()->raster->pixel(9, 10) == before.pixel(9, 10) &&
                      gaussian.active_plane()->raster->pixel(10, 9) == before.pixel(10, 9),
                  "blur limits destination writes to bounds");
            auto masked = tool_document(24, 24, depth);
            masked.active_plane()->raster = before;
            result = apply_filter_tool(masked, FilterToolKind::Blur, blur, false, Rect{5, 5, 12, 12}, &one);
            check(result.changed_pixels == 1 &&
                      masked.active_plane()->raster->same_pixels(*gaussian.active_plane()->raster),
                  "blur sparse mask is destination-only, independent of work rectangle");
            auto mm = tool_document(24, 24, depth, 254);
            mm.active_plane()->raster->set_pixel(9, 10, ink(depth));
            auto px = mm;
            blur.size_mm = .4;
            apply_filter_tool(mm, FilterToolKind::Blur, blur, true);
            apply_filter_tool(px, FilterToolKind::Blur, blur, false);
            check(mm.active_plane()->raster->same_pixels(*px.active_plane()->raster),
                  "equivalent blur mm and px radii agree");
        }
        {
            auto document = tool_document(24, 24);
            auto& layer = document.layers[0];
            layer.common.x = 100;
            layer.planes[0].common.x = 10;
            layer.planes[0].raster->set_pixel(10, 10, ink(32));
            auto sibling = layer.planes[0];
            sibling.common.flags[2] = 0;
            sibling.common.x = 13;
            sibling.raster = Raster(24, 24);
            sibling.raster->set_pixel(7, 10, ink(32));
            layer.planes.push_back(sibling);
            auto hidden = sibling;
            hidden.common.flags[1] = 0;
            layer.planes.push_back(hidden);
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            const auto result = apply_filter_tool(document, FilterToolKind::Dust, settings, false, Rect{5, 5, 12, 12});
            check(result.changed_pixels == 1 && document.layers[0].planes[0].raster->pixel(10, 10) == Pixel{} &&
                      document.layers[0].planes[1].raster->pixel(7, 10) == ink(32),
                  "tool changes only marked plane and preserves unmarked visible sibling");
            check(document.layers[0].planes[2].raster->pixel(7, 10) == ink(32) &&
                      document.layers[0].planes[2].pixels_changed == hidden.pixels_changed,
                  "hidden sibling is preserved");
            check(result.dirty.x == 9 && result.dirty.width == 4,
                  "damage stays active-plane-local despite document and plane offsets");
        }
        {
            auto document = tool_document(24, 24);
            document.active_plane()->raster->set_pixel(10, 10, ink(32));
            auto other = *document.active_plane();
            other.common.flags[2] = 0;
            other.pixels_changed = false;
            other.raster->tiles.begin()->second = std::make_shared<Bytes>(1);
            document.layers[0].planes.push_back(other);
            const auto before = *document.active_plane()->raster;
            auto result = apply_filter_tool(document, FilterToolKind::Dust, {}, false);
            check(result.changed && document.active_plane()->raster->pixel(10, 10) == Pixel{},
                  "malformed unselected sibling does not participate");
            document.layers[0].current_plane = 1;
            document.active_plane()->common.flags[2] = 1;
            result = apply_filter_tool(document, FilterToolKind::Dust, {}, false);
            check(!result.handled && !document.active_plane()->pixels_changed,
                  "malformed selected plane rejected before mutation");
            document.layers[0].current_plane = 0;
            document.layers[0].planes.pop_back();
            document.active_plane()->raster = before;
            document.active_plane()->pixels_changed = false;
            std::stop_source stop;
            stop.request_stop();
            result =
                apply_filter_tool(document, FilterToolKind::Blur, default_filter_tool_settings(FilterToolKind::Blur),
                                  false, {}, nullptr, stop.get_token());
            check(result.cancelled && document.active_plane()->raster->same_pixels(before),
                  "cancelled tool leaves source unchanged");
            BinaryMask mismatch(1, 1);
            check(!apply_filter_tool(document, FilterToolKind::Dust, {}, false, {}, &mismatch).handled,
                  "mismatched selection dimensions rejected");
            auto bad = default_filter_tool_settings(FilterToolKind::Blur);
            bad.size_mm = std::numeric_limits<double>::infinity();
            check(!apply_filter_tool(document, FilterToolKind::Blur, bad, true).handled &&
                      document.active_plane()->raster->same_pixels(before),
                  "nonfinite physical size rejected atomically");
            document.active_plane()->common.opacity_mode = 4;
            check(!can_apply_filter_tool(document, FilterToolKind::Dust) &&
                      can_apply_filter_tool(document, FilterToolKind::Blur),
                  "dust and blur have distinct mode4 gates");
            document.active_plane()->common.opacity_mode = 1;
            document.active_plane()->raster->resolution = 72;
            check(!can_apply_filter_tool(document, FilterToolKind::Blur),
                  "inconsistent plane and offscreen DPI is rejected");
            document.active_plane()->raster->resolution = 144;
            document.active_plane()->family = 0xdeadbeef;
            check(!can_apply_filter_tool(document, FilterToolKind::Dust),
                  "unknown plane families are not treated as supported pixels");
        }
        {
            // Exact native arithmetic vectors: radius 2 => weights 255,63,1,
            // fixed sum 384, two truncating passes and transparent-white halo.
            for (int depth : {32, 64}) {
                auto d = tool_document(1, 1, depth);
                d.active_plane()->raster->set_pixel(0, 0, Pixel{0, 0, 0, 65535});
                auto settings = default_filter_tool_settings(FilterToolKind::Blur);
                settings.size_px = 2;
                apply_filter_tool(d, FilterToolKind::Blur, settings, false);
                const auto maximum = depth == 32 ? 255 : 65535;
                const auto horizontal_rgb = (maximum * 128) / 384, horizontal_alpha = (maximum * 255) / 384;
                const auto padding = depth == 32 ? 255 : (maximum * 383) / 384;
                const auto rgb = (horizontal_rgb * 255 + padding * 128) / 384, alpha = (horizontal_alpha * 255) / 384;
                const auto scale = depth == 32 ? 257 : 1;
                check(d.active_plane()->raster->pixel(0, 0) ==
                          Pixel{std::uint16_t(rgb * scale), std::uint16_t(rgb * scale), std::uint16_t(rgb * scale),
                                std::uint16_t(alpha * scale)},
                      "host Gaussian uses straight lanes and fixed-sum white padding on both passes");
                auto coverage = tool_document(1, 1, depth);
                const Pixel color = depth == 32 ? Pixel::rgba8(17, 34, 51) : Pixel{1234, 2345, 3456, 65535};
                coverage.active_plane()->raster->set_pixel(0, 0, color);
                coverage.active_plane()->common.opacity_mode = 4;
                apply_filter_tool(coverage, FilterToolKind::Blur, settings, false);
                auto expected = color;
                expected.a = std::uint16_t(alpha * scale);
                check(coverage.active_plane()->raster->pixel(0, 0) == expected,
                      "mode4 Gaussian preserves original RGB and convolves only coverage");
            }
        }
        {
            // 64-bit selector validity is key byte 3 (high green), not alpha.
            auto d = tool_document(9, 9, 64);
            const Pixel invalid{50000, 0, 40000, 65535}, valid{40000, 0x1200, 30000, 0};
            auto& r = *d.active_plane()->raster;
            for (int y = 0; y < 9; ++y)
                for (int x = 0; x < 9; ++x)
                    r.set_pixel(x, y, invalid);
            r.set_pixel(4, 4, Pixel{1000, 2000, 3000, 65535});
            r.set_pixel(5, 4, valid);
            auto menu = r;
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            settings.dust_type = 2;
            settings.size_px = 1;
            BinaryMask center(9, 9);
            center.set(4, 4);
            auto result = apply_filter_tool(d, FilterToolKind::Dust, settings, false, Rect{2, 2, 5, 5}, &center);
            check(result.changed && d.active_plane()->raster->pixel(4, 4) == valid,
                  "64-bit dust accepts alpha-zero candidate with nonzero key byte3 over opaque invalid keys");
            DustSettings menu_settings;
            menu_settings.mode = DustMode::ExactColor;
            menu_settings.size_px = 1;
            menu_settings.use_millimeters = false;
            apply_filter(menu, FilterKind::Dust, menu_settings);
            check(menu.pixel(4, 4) == valid, "menu dust shares original 64-bit candidate validity correction");
            auto partial = tool_document(9, 9);
            const auto red = Pixel::rgba8(200, 20, 30), blue = Pixel::rgba8(10, 20, 200);
            auto& source = *partial.active_plane()->raster;
            for (int y = 0; y < 9; ++y)
                for (int x = 0; x < 9; ++x)
                    source.set_pixel(x, y, blue);
            for (auto p : {std::pair{4, 4}, std::pair{3, 4}, std::pair{5, 4}, std::pair{4, 3}, std::pair{4, 5}})
                source.set_pixel(p.first, p.second, red);
            settings.size_px = 5;
            result = apply_filter_tool(partial, FilterToolKind::Dust, settings, false, Rect{1, 1, 7, 7}, &center);
            check(!result.changed && source.pixel(4, 4) == red,
                  "masked-out original component points participate as exterior neighbors after prefilter");
        }
        {
            for (int depth : {32, 64})
                for (int mode : {1, 4}) {
                    auto d = tool_document(9, 9, depth);
                    auto& r = *d.active_plane()->raster;
                    for (int y = 0; y < 9; ++y)
                        for (int x = 0; x < 9; ++x)
                            r.set_pixel(x, y, Pixel{0, 0, 0, 0});
                    d.active_plane()->common.opacity_mode = mode;
                    auto settings = default_filter_tool_settings(FilterToolKind::Blur);
                    settings.size_px = 2;
                    auto result = apply_filter_tool(d, FilterToolKind::Blur, settings, false, Rect{4, 4, 1, 1});
                    const auto expected = depth == 64 && mode == 1 ? Pixel{65364, 65364, 65364, 0} : Pixel{};
                    check(result.changed && d.active_plane()->raster->pixel(4, 4) == expected,
                          "raw-zero first-pass scratch stays white before second-pass lane rules");
                }
        }
        {
            // A is recolored B before B's next seed. The next component must
            // include previously visited A, making its width exceed the limit.
            auto d = tool_document(9, 9);
            auto& r = *d.active_plane()->raster;
            const auto a = Pixel::rgba8(200, 10, 20), b = Pixel::rgba8(20, 200, 30), c = Pixel::rgba8(10, 30, 200);
            r.set_pixel(3, 3, a);
            r.set_pixel(4, 3, b);
            r.set_pixel(5, 3, b);
            for (int x = 4; x < 9; ++x) {
                r.set_pixel(x, 2, c);
                r.set_pixel(x, 4, c);
            }
            for (int x = 6; x < 9; ++x)
                r.set_pixel(x, 3, c);
            auto menu = r;
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            settings.dust_type = 2;
            settings.size_px = 2;
            apply_filter_tool(d, FilterToolKind::Dust, settings, false);
            check(d.active_plane()->raster->pixel(3, 3) == b && d.active_plane()->raster->pixel(4, 3) == b &&
                      d.active_plane()->raster->pixel(5, 3) == b,
                  "later component crosses previously visited recolored pixels before size gate");
            DustSettings ms;
            ms.mode = DustMode::ExactColor;
            ms.size_px = 2;
            ms.use_millimeters = false;
            apply_filter(menu, FilterKind::Dust, ms);
            check(menu.same_pixels(*d.active_plane()->raster),
                  "menu and active dust share full component visitation contract");
            auto half = tool_document(9, 9, 32, 254);
            half.active_plane()->raster->set_pixel(3, 3, a);
            half.active_plane()->raster->set_pixel(4, 3, a);
            ms.mode = DustMode::Opaque;
            ms.size_mm = .15;
            ms.use_millimeters = true;
            const auto metric = apply_filter(*half.active_plane()->raster, FilterKind::Dust, ms);
            check(
                metric.modified() && metric.changed_pixels == 0 && half.active_plane()->raster->pixel(3, 3) == a &&
                    half.active_plane()->raster->pixel(4, 3) == a,
                "successful menu metric dust uses native half-toward-zero at 1.5 pixels without erasing the two-pixel component");
        }
        {
            for (int depth : {32, 64}) {
                auto d = tool_document(9, 9, depth);
                auto& r = *d.active_plane()->raster;
                const Pixel white{65535, 65535, 65535, 65535};
                for (int y = 0; y < 9; ++y)
                    for (int x = 0; x < 9; ++x)
                        r.set_pixel(x, y, white);
                r.set_pixel(4, 4, ink(depth));
                d.active_plane()->common.opacity_mode = 5;
                auto settings = default_filter_tool_settings(FilterToolKind::Dust);
                settings.dust_type = 2;
                settings.size_px = 1;
                BinaryMask mask(9, 9);
                mask.set(4, 4);
                const auto result =
                    apply_filter_tool(d, FilterToolKind::Dust, settings, false, Rect{1, 1, 7, 7}, &mask);
                check(result.changed && d.active_plane()->raster->pixel(4, 4) == (depth == 32 ? Pixel{} : white),
                      "mode5 candidate normalization preserves native 32/64 asymmetry");
                d = tool_document(9, 9, depth);
                auto& hole = *d.active_plane()->raster;
                const auto color = ink(depth);
                for (int y = 0; y < 9; ++y)
                    for (int x = 0; x < 9; ++x)
                        hole.set_pixel(x, y, color);
                hole.set_pixel(4, 4, Pixel{});
                settings.dust_type = 1;
                apply_filter_tool(d, FilterToolKind::Dust, settings, false);
                check(d.active_plane()->raster->pixel(4, 4) == color,
                      "type1 fills enclosed transparency using eligible neighboring color");
            }
        }
        {
            auto d = tool_document(9, 9);
            d.active_plane()->family = 0x12100001;
            const auto color = ink(32);
            d.active_plane()->raster->set_pixel(4, 4, color);
            Plane line;
            line.family = 0x11110002;
            line.raster = Raster(9, 9);
            line.raster->set_pixel(4, 4, Pixel::rgba8(0, 0, 0));
            d.layers[0].planes.push_back(line);
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            check(!apply_filter_tool(d, FilterToolKind::Dust, settings, false).changed &&
                      d.active_plane()->raster->pixel(4, 4) == color,
                  "companion opaque nonwhite blocks Dust seed");
            d.layers[0].planes[1].raster->set_pixel(4, 4, Pixel::rgba8(255, 255, 255));
            check(apply_filter_tool(d, FilterToolKind::Dust, settings, false).changed,
                  "companion opaque white permits Dust seed");
            d.active_plane()->raster->set_pixel(4, 4, color);
            for (auto p : {std::pair{3, 4}, std::pair{5, 4}, std::pair{4, 3}, std::pair{4, 5}})
                d.layers[0].planes[1].raster->set_pixel(p.first, p.second, Pixel::rgba8(0, 0, 0));
            settings.dust_type = 2;
            check(!apply_filter_tool(d, FilterToolKind::Dust, settings, false).changed &&
                      d.active_plane()->raster->pixel(4, 4) == color,
                  "empty companion-filtered neighbor map does not erase seed");
            d.layers[0].common.flags[1] = 0;
            check(!can_apply_filter_tool(d, FilterToolKind::Dust), "hidden owner layer rejects tool");
            d.layers[0].common.flags[1] = 1;
            d.active_plane()->common.resolution = 72;
            check(!can_apply_filter_tool(d, FilterToolKind::Dust),
                  "different plane-common and raster DPI rejects active geometry");
            d.active_plane()->common.resolution = 144;
            d.layers[0].common.resolution = 72;
            check(can_apply_filter_tool(d, FilterToolKind::Blur),
                  "owner and document DPI may differ from the consistent target grid");
        }
        {
            // Native finishes block (0,0) before starting block (1,0).
            // B at (255,255) is visited before A's earlier image row y=254.
            auto d = tool_document(270, 270);
            auto& r = *d.active_plane()->raster;
            const auto a = Pixel::rgba8(220, 30, 40), b = Pixel::rgba8(20, 210, 40), c = Pixel::rgba8(30, 40, 220);
            for (int y = 254; y <= 255; ++y)
                for (int x = 256; x <= 257; ++x)
                    r.set_pixel(x, y, a);
            r.set_pixel(255, 255, b);
            for (int x = 256; x <= 257; ++x) {
                r.set_pixel(x, 253, c);
                r.set_pixel(x, 256, c);
            }
            for (int y = 253; y <= 256; ++y)
                r.set_pixel(258, y, c);
            auto settings = default_filter_tool_settings(FilterToolKind::Dust);
            settings.dust_type = 2;
            settings.size_px = 2;
            apply_filter_tool(d, FilterToolKind::Dust, settings, false, Rect{250, 250, 16, 16});
            check(d.active_plane()->raster->pixel(255, 255) == a && d.active_plane()->raster->pixel(256, 254) == a,
                  "native block-major seed order recolors B before A and rejects merged width3");
        }
        std::cout << checks << " filter tool contracts passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
}
