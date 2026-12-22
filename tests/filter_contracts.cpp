#include "retas/filters.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
retas::Pixel gray(int value, int alpha = 255) {
    return retas::Pixel::rgba8(value, value, value, alpha);
}
void fill(retas::Raster& raster, retas::Pixel value) {
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x)
            raster.set_pixel(x, y, value);
}
}  // namespace

int main() {
    using namespace retas;
    try {
        const std::array commands{FilterCommand::ContrastApply,
                                  FilterCommand::ContrastSetup,
                                  FilterCommand::ToneCurveApply,
                                  FilterCommand::ToneCurveSetup,
                                  FilterCommand::LevelApply,
                                  FilterCommand::LevelSetup,
                                  FilterCommand::Reexecute,
                                  FilterCommand::SharpHard,
                                  FilterCommand::SharpSoft,
                                  FilterCommand::UnsharpMask,
                                  FilterCommand::BlurHard,
                                  FilterCommand::BlurSoft,
                                  FilterCommand::GaussianBlur,
                                  FilterCommand::AutoContrast,
                                  FilterCommand::HsvApply,
                                  FilterCommand::HsvSetup,
                                  FilterCommand::ColorBalanceApply,
                                  FilterCommand::ColorBalanceSetup,
                                  FilterCommand::Dust};
        const std::array expected_ids{40056u, 40057u, 40058u, 40059u, 40060u, 40061u, 40098u, 40102u, 40103u, 40104u,
                                      40105u, 40106u, 40109u, 40110u, 40111u, 40112u, 40113u, 40114u, 40119u};
        for (std::size_t i = 0; i < commands.size(); ++i)
            check(static_cast<std::uint32_t>(commands[i]) == expected_ids[i], "public filter command id drift");
        check(!filter_kind_for_command(FilterCommand::Reexecute), "repeat must use remembered backend state");
        check(filter_kind_for_command(FilterCommand::ContrastApply) == FilterKind::Contrast &&
                  filter_kind_for_command(FilterCommand::ContrastSetup) == FilterKind::Contrast,
              "contrast apply/setup mapping");
        check(is_setup_command(FilterCommand::LevelSetup) && !is_setup_command(FilterCommand::UnsharpMask),
              "settings-only setup classification");
        check(is_interactive_command(FilterCommand::UnsharpMask) &&
                  is_interactive_command(FilterCommand::GaussianBlur) && is_interactive_command(FilterCommand::Dust) &&
                  !is_interactive_command(FilterCommand::SharpSoft),
              "interactive command classification");
        check(canonical_repeat_action(FilterKind::UnsharpMask) == FilterRepeatAction::UnsharpMask &&
                  static_cast<std::uint32_t>(canonical_repeat_action(FilterKind::UnsharpMask)) == 0x13a1 &&
                  static_cast<std::uint32_t>(canonical_repeat_action(FilterKind::GaussianBlur)) == 0x13a2 &&
                  static_cast<std::uint32_t>(canonical_repeat_action(FilterKind::Dust)) == 0x13a0,
              "dialog-first filters remember private direct repeat aliases");
        for (FilterKind kind : {FilterKind::Contrast, FilterKind::ToneCurve, FilterKind::Level,
                                FilterKind::AutoContrast, FilterKind::SharpHard, FilterKind::SharpSoft,
                                FilterKind::UnsharpMask, FilterKind::BlurHard, FilterKind::BlurSoft,
                                FilterKind::GaussianBlur, FilterKind::Hsv, FilterKind::ColorBalance, FilterKind::Dust})
            check(settings_match_filter(kind, default_filter_settings(kind)), "default settings variant mismatch");
        check(std::get<GaussianBlurSettings>(default_filter_settings(FilterKind::GaussianBlur)).size_px == 4,
              "gaussian host default derives two millimeters at 50 dpi");

        for (int depth : {32, 64}) {
            Raster raster(3, 2, depth);
            raster.set_pixel(1, 1, Pixel{0x1234, 0x5678, 0x9abc, 0x4567});
            const Raster before = raster;
            for (FilterKind kind :
                 {FilterKind::Contrast, FilterKind::Level, FilterKind::Hsv, FilterKind::ColorBalance}) {
                auto candidate = before;
                const auto result = apply_filter(candidate, kind, default_filter_settings(kind));
                check(!result.modified() && candidate.same_pixels(before), "neutral point filter changed pixels");
            }
        }

        {
            Raster raster(1, 1);
            raster.set_pixel(0, 0, Pixel::rgba8(64, 128, 192, 77));
            const auto result = apply_filter(raster, FilterKind::Contrast, ContrastSettings{32, 16});
            check(result.modified() && raster.pixel(0, 0) == Pixel::rgba8(58, 144, 229, 77),
                  "host contrast-then-brightness LUT vector");
            Raster word(2, 1, 64);
            word.set_pixel(0, 0, Pixel{65535, 32768, 16384, 40960});
            word.set_pixel(1, 0, Pixel{32768, 65535, 8192, 40960});
            apply_filter(word, FilterKind::Contrast, ContrastSettings{-64, -32});
            check(word.pixel(0, 0).r == 65535 && word.pixel(1, 0).g == 65535 && word.pixel(0, 0).a == 40960,
                  "64-bit contrast preserves host word-LUT terminal entry and alpha");
            Raster matte(2, 1);
            matte.set_pixel(0, 0, Pixel::rgba8(12, 34, 56, 0));
            const auto transparent_payload = matte.pixel(0, 0);
            apply_filter(matte, FilterKind::Contrast, ContrastSettings{20, 20});
            check(matte.pixel(0, 0) == transparent_payload, "normal contrast gates zero-alpha payload");
            Raster coverage(2, 1);
            const auto coverage_result = apply_filter(coverage, FilterKind::Contrast, ContrastSettings{0, 10},
                                                      FilterExecutionOptions{false, true});
            check(coverage_result.changed_pixels == 2 && coverage.pixel(1, 0) == Pixel::rgba8(255, 255, 255, 10),
                  "plane mode 4 remaps coverage and materializes a nonzero LUT default");
        }
        {
            Raster raster(2, 1);
            raster.set_pixel(0, 0, Pixel::rgba8(200, 100, 50, 231));
            raster.set_pixel(1, 0, Pixel::rgba8(200, 100, 50, 0));
            LevelSettings settings;
            settings.channels[0].output_high = 128;
            const auto result = apply_filter(raster, FilterKind::Level, settings);
            check(result.modified() && raster.pixel(0, 0) == Pixel::rgba8(100, 50, 25, 231),
                  "level master table applies after channel table");
            check(raster.pixel(1, 0) == Pixel::rgba8(200, 100, 50, 0), "level preserves zero-matte pixel payload");
        }
        {
            Raster raster(1, 1);
            raster.set_pixel(0, 0, Pixel::rgba8(200, 80, 40, 255));
            ToneCurveSettings settings;
            settings.curves[1].points = {{0, 0}, {255, 128}};
            const auto result = apply_filter(raster, FilterKind::ToneCurve, settings);
            check(result.modified() && raster.pixel(0, 0) == Pixel::rgba8(100, 80, 40, 255),
                  "two-point tone curve and per-channel composition");
            Raster byte_end(1, 1);
            byte_end.set_pixel(0, 0, Pixel::rgba8(255, 255, 255));
            apply_filter(byte_end, FilterKind::ToneCurve, ToneCurveSettings{});
            check(byte_end.pixel(0, 0) == Pixel::rgba8(253, 253, 253),
                  "master and channel default curves preserve host endpoint composition");
            Raster word_end(1, 1, 64);
            word_end.set_pixel(0, 0, Pixel{65535, 65535, 65535, 65535});
            apply_filter(word_end, FilterKind::ToneCurve, ToneCurveSettings{});
            check(word_end.pixel(0, 0) == Pixel{65024, 65024, 65024, 65535},
                  "64-bit tone endpoint uses 0..65536 control-point scaling twice");
            for (int depth : {32, 64}) {
                Raster bezier(1, 1, depth);
                bezier.set_pixel(0, 0, Pixel{65535, 32768, 8192, 49152});
                ToneCurveSettings identity;
                identity.interpolation = 1;
                check(!apply_filter(bezier, FilterKind::ToneCurve, identity).modified(),
                      "two-point Bezier identity uses host endpoint fill");
            }
            Raster half_tie(1, 1);
            half_tie.set_pixel(0, 0, gray(3));
            ToneCurveSettings half_curve;
            half_curve.interpolation = 1;
            half_curve.curves[1].points = {{0, 0}, {254, 127}};
            apply_filter(half_tie, FilterKind::ToneCurve, half_curve);
            check(half_tie.pixel(0, 0) == Pixel::rgba8(1, 3, 3),
                  "Bezier linear sample uses original RT 1.5 to 1 rather than ties-to-even");
            // Static call-site contract: sub_668B10 sign-extends AX for the
            // intercept and samples, then stores the low word without a lower clamp.
            Raster word_tie(1, 1, 64);
            word_tie.set_pixel(0, 0, Pixel{1, 40000, 65535, 45000});
            ToneCurveSettings short_curve;
            short_curve.interpolation = 1;
            short_curve.curves[1].points = {{0, 128}, {254, 255}};
            apply_filter(word_tie, FilterKind::ToneCurve, short_curve);
            check(word_tie.pixel(0, 0) == Pixel{32897, 40000, 65535, 45000},
                  "word Bezier narrows its intercept before the RT half tie and stores unsigned low bits");
            Raster high_curve(4, 1, 64);
            for (int x = 0; x < 3; ++x)
                high_curve.set_pixel(x, 0, Pixel{std::uint16_t(40000 + x * 1000), 12345, 54321, 50000});
            high_curve.set_pixel(3, 0, Pixel{32767, 12345, 54321, 50000});
            short_curve.curves[1].points = {{0, 0}, {128, 255}, {255, 255}};
            apply_filter(high_curve, FilterKind::ToneCurve, short_curve);
            for (int x = 0; x < 3; ++x)
                check(high_curve.pixel(x, 0) == Pixel{std::uint16_t(40000 + x * 1000), 12345, 54321, 50000},
                      "signed sampled x leaves high-half word LUT entries at their initial identity");
            check(high_curve.pixel(3, 0) == Pixel{65535, 12345, 54321, 50000},
                  "sampled Bezier still writes the final nonnegative signed-x entry");
        }
        {
            const std::array<std::pair<FilterKind, int>, 4> filters{{{FilterKind::SharpSoft, 100},
                                                                     {FilterKind::SharpHard, 2},
                                                                     {FilterKind::BlurSoft, 8},
                                                                     {FilterKind::BlurHard, 16}}};
            const std::array<std::array<int, 9>, 4> kernels{{{{1, -12, 1, -12, 144, -12, 1, -12, 1}},
                                                             {{0, -1, 0, -1, 6, -1, 0, -1, 0}},
                                                             {{0, 1, 0, 1, 4, 1, 0, 1, 0}},
                                                             {{1, 2, 1, 2, 4, 2, 1, 2, 1}}}};
            for (std::size_t which = 0; which < filters.size(); ++which) {
                Raster raster(3, 3);
                int sample = 10;
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 3; ++x, sample += 10)
                        raster.set_pixel(x, y, gray(sample, sample + 40));
                int color_sum{}, alpha_sum{};
                sample = 10;
                for (int i = 0; i < 9; ++i, sample += 10) {
                    color_sum += kernels[which][static_cast<std::size_t>(i)] * sample;
                    alpha_sum += kernels[which][static_cast<std::size_t>(i)] * (sample + 40);
                }
                apply_filter(raster, filters[which].first, std::monostate{});
                const auto center = raster.pixel(1, 1);
                const int expected_color = std::clamp(color_sum / filters[which].second, 0, 255);
                const int expected_alpha = std::clamp(alpha_sum / filters[which].second, 0, 255);
                check(center == gray(expected_color, expected_alpha), "fixed convolution coefficient/divisor vector");
            }
        }
        {
            Raster raster(5, 1);
            fill(raster, gray(100));
            raster.set_pixel(2, 0, gray(150, 73));
            auto threshold = raster, sharpen = raster;
            apply_filter(threshold, FilterKind::UnsharpMask, UnsharpMaskSettings{1, 34, 50});
            apply_filter(sharpen, FilterKind::UnsharpMask, UnsharpMaskSettings{1, 33, 50});
            check(threshold.pixel(2, 0) == gray(133, 73), "unsharp equality takes contain halfway branch");
            check(sharpen.pixel(2, 0) == gray(167, 73), "unsharp above threshold takes strength add-back branch");
        }
        {
            Raster raster(9, 9);
            raster.set_pixel(4, 4, Pixel::rgba8(255, 0, 0));
            GaussianBlurSettings settings;
            settings.use_millimeters = false;
            settings.size_px = 2;
            const auto result = apply_filter(raster, FilterKind::GaussianBlur, settings);
            check(result.modified(), "gaussian impulse changes pixels");
            check(raster.pixel(3, 4) == raster.pixel(5, 4) && raster.pixel(4, 3) == raster.pixel(4, 5),
                  "gaussian impulse is symmetric in both passes");
            check(raster.pixel(4, 4) == Pixel::rgba8(255, 141, 141, 112),
                  "host Gaussian convolves straight lanes with divisor384 rather than visible-alpha normalization");
            Raster invisible(3, 3);
            invisible.set_pixel(1, 1, Pixel::rgba8(12, 34, 56, 0));
            apply_filter(invisible, FilterKind::GaussianBlur, settings);
            check(invisible.pixel(1, 1) == Pixel::rgba8(146, 156, 166, 0),
                  "host Gaussian retains and convolves hidden RGB payload");
        }
        {
            GaussianBlurSettings settings;
            settings.use_millimeters = false;
            settings.size_px = 0;
            for (int depth : {32, 64}) {
                const int maximum = depth == 32 ? 255 : 65535, scale = depth == 32 ? 257 : 1;
                Raster near_max(1, 1, depth);
                near_max.set_pixel(0, 0,
                                   Pixel{std::uint16_t((maximum - 1) * scale), std::uint16_t(37 * scale),
                                         std::uint16_t(83 * scale), std::uint16_t((maximum - 1) * scale)});
                const auto result = apply_filter(near_max, FilterKind::GaussianBlur, settings);
                check(result.modified() && near_max.pixel(0, 0) == Pixel{65535, std::uint16_t(37 * scale),
                                                                         std::uint16_t(83 * scale), 65535},
                      "zero-radius host Gaussian still snaps maximum-minus-one lanes");
                for (bool coverage : {false, true}) {
                    Raster zero(1, 1, depth);
                    zero.set_pixel(0, 0, Pixel{0, 0, 0, 0});
                    check(
                        apply_filter(zero, FilterKind::GaussianBlur, settings, FilterExecutionOptions{false, coverage})
                                .modified() &&
                            zero.pixel(0, 0) == Pixel{},
                        "zero-radius raw-zero scratch normalizes transparent black for normal and mode4");
                }
                auto d = make_document(1, 1, depth);
                d.active_plane()->common.opacity_mode = 4;
                const auto source =
                    Pixel{std::uint16_t(12 * scale), std::uint16_t(34 * scale), std::uint16_t(56 * scale), 65535};
                d.active_plane()->raster->set_pixel(0, 0, source);
                settings.size_px = 2;
                apply_filter(d, FilterKind::GaussianBlur, settings);
                const auto alpha = std::uint16_t((((maximum * 255) / 384) * 255 / 384) * scale);
                check(d.active_plane()->raster->pixel(0, 0) == Pixel{source.r, source.g, source.b, alpha},
                      "document menu Gaussian routes mode4 coverage through both host passes");
                settings.size_px = 0;
            }
            auto d = make_document(12, 12);
            auto& layer = d.layers[0];
            layer.common.x = 7;
            layer.common.y = 3;
            auto& first = layer.planes[0];
            first.common.x = 2;
            first.common.y = 4;
            first.raster->set_pixel(3, 4, Pixel::rgba8(255, 0, 0));
            auto sibling = first;
            sibling.raster->set_pixel(4, 4, gray(80));
            layer.planes.push_back(sibling);
            const auto original = *layer.planes[0].raster;
            settings.size_px = 2;
            const auto result = apply_gaussian_filter(d, settings, Rect{11, 7, 1, 1});
            check(result.changed_pixels == 1 && d.active_plane()->raster->pixel(4, 4).a > 0,
                  "document Gaussian maps offset rectangle and reads source halo outside it");
            check(d.active_plane()->raster->pixel(3, 4) == original.pixel(3, 4) &&
                      d.layers[0].planes[1].raster->same_pixels(*sibling.raster),
                  "selected menu Gaussian preserves exterior and unselected visible sibling");
            const auto selected = *d.active_plane()->raster;
            check(!apply_gaussian_filter(d, settings, Rect{-100, -100, 2, 2}).modified() &&
                      d.active_plane()->raster->same_pixels(selected),
                  "empty selection intersection leaves menu Gaussian unchanged");
            d.layers[0].common.flags[1] = 0;
            check(!apply_filter(d, FilterKind::GaussianBlur, settings).modified(), "hidden owner blocks menu Gaussian");
            d.layers[0].common.flags[1] = 1;
            d.active_plane()->common.flags[1] = 0;
            check(!apply_filter(d, FilterKind::GaussianBlur, settings).modified(),
                  "hidden current plane blocks menu Gaussian");
            d.active_plane()->common.flags[1] = 1;
            d.layers[0].planes[1].raster->depth = 1;
            check(apply_filter(d, FilterKind::GaussianBlur, settings).modified(),
                  "unselected unsupported sibling does not block current-plane Gaussian");
            d.layers[0].common.resolution = 72;
            check(apply_gaussian_filter(d, settings, Rect{9, 7, 4, 4}).rejected(),
                  "different owner-plane DPI selection mapping is explicitly rejected");
            d.layers[0].common.resolution = 144;
            d.active_plane()->common.resolution = 72;
            check(apply_gaussian_filter(d, settings, Rect{9, 7, 4, 4}).rejected(),
                  "different plane-common and raster DPI selection mapping is rejected");
            auto physical = make_document(9, 9, 64, 254);
            physical.active_plane()->raster->set_pixel(4, 4, Pixel{0, 0, 0, 65535});
            auto pixels = physical;
            settings.size_mm = .2;
            settings.use_millimeters = true;
            apply_filter(physical, FilterKind::GaussianBlur, settings);
            settings.use_millimeters = false;
            apply_filter(pixels, FilterKind::GaussianBlur, settings);
            check(physical.active_plane()->raster->same_pixels(*pixels.active_plane()->raster),
                  "menu Gaussian equivalent physical and pixel radius paths match");
        }
        {
            GaussianBlurSettings settings;
            settings.use_millimeters = false;
            settings.size_px = 2;
            Raster empty(3, 2, 64);
            check(empty.tiles.empty(), "empty 64-bit Gaussian fixture has no stored tiles");
            const auto result = apply_filter(empty, FilterKind::GaussianBlur, settings);
            check(result.changed_pixels == 6 && empty.pixel(0, 0) == Pixel{65193, 65193, 65193, 0} &&
                      empty.pixel(2, 1) == Pixel{65193, 65193, 65193, 0},
                  "host 64-bit Gaussian processes empty tiles and convolves exterior intermediate halo");
            Raster coverage(3, 2, 64);
            check(!apply_filter(coverage, FilterKind::GaussianBlur, settings, FilterExecutionOptions{false, true})
                       .modified(),
                  "empty mode4 Gaussian retains white RGB and zero coverage");
            Raster asymmetric(2, 2);
            asymmetric.set_pixel(0, 0, gray(0));
            asymmetric.set_pixel(1, 0, gray(17));
            asymmetric.set_pixel(0, 1, gray(83));
            asymmetric.set_pixel(1, 1, gray(254));
            apply_filter(asymmetric, FilterKind::GaussianBlur, settings);
            check(asymmetric.pixel(0, 0) == gray(96, 174) && asymmetric.pixel(1, 0) == gray(116, 174) &&
                      asymmetric.pixel(0, 1) == gray(143, 174) && asymmetric.pixel(1, 1) == gray(201, 174),
                  "native vertical-then-horizontal integer pass order is observable on asymmetric samples");
        }
        {
            Raster raster(1, 1);
            raster.set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 93));
            apply_filter(raster, FilterKind::Hsv, HsvSettings{120, 0, 0});
            check(raster.pixel(0, 0) == Pixel::rgba8(0, 255, 0, 93), "host HSV uses independent degree hue adjustment");
            apply_filter(raster, FilterKind::Hsv, HsvSettings{0, -100, 0});
            check(raster.pixel(0, 0) == Pixel::rgba8(255, 255, 255, 93),
                  "HSV minus 100 saturation reaches grayscale at value");
            apply_filter(raster, FilterKind::Hsv, HsvSettings{0, 0, -100});
            check(raster.pixel(0, 0) == Pixel::rgba8(0, 0, 0, 93), "HSV minus 100 brightness reaches black");
        }
        {
            Raster brighter(1, 1), darker(1, 1);
            brighter.set_pixel(0, 0, Pixel::rgba8(64, 64, 64, 81));
            darker = brighter;
            apply_filter(brighter, FilterKind::ColorBalance, ColorBalanceSettings{100, 0, 0, 1});
            apply_filter(darker, FilterKind::ColorBalance, ColorBalanceSettings{-100, 0, 0, 0});
            check(brighter.pixel(0, 0) == Pixel::rgba8(127, 64, 64, 81),
                  "color balance positive uses square-root exponent");
            check(darker.pixel(0, 0) == Pixel::rgba8(16, 64, 64, 81), "color balance negative uses square exponent");
        }
        {
            Raster raster(2, 2);
            raster.set_pixel(0, 0, gray(10));
            raster.set_pixel(1, 0, gray(10));
            raster.set_pixel(0, 1, gray(200));
            raster.set_pixel(1, 1, gray(200));
            const auto result = apply_filter(raster, FilterKind::AutoContrast, std::monostate{});
            check(result.modified() && raster.pixel(0, 0) == gray(0) && raster.pixel(1, 1) == gray(254),
                  "auto contrast expands recovered active histogram range");
            Raster constant(2, 2);
            fill(constant, gray(42));
            check(!apply_filter(constant, FilterKind::AutoContrast, std::monostate{}).modified(),
                  "auto contrast constant image is a no-op");
            Raster half_scale(2, 2);
            for (int y = 0; y < 2; ++y) {
                half_scale.set_pixel(0, y, gray(0));
                half_scale.set_pixel(1, y, gray(200));
            }
            apply_filter(half_scale, FilterKind::AutoContrast, std::monostate{});
            check(half_scale.pixel(1, 0) == gray(254), "auto contrast uses original RT scale 127.5 to 127");
            // Static scale/store contract from loc_65F00E; this is not a
            // runtime original-filter golden or independent histogram oracle.
            for (const int span : {101, 199, 200, 201}) {
                Raster narrow(2, 2, 64);
                for (int x = 0; x < 4; ++x) {
                    const auto value = std::uint16_t(x < 2 ? 0 : span);
                    narrow.set_pixel(x % 2, x / 2, Pixel{value, value, value, 60000});
                }
                apply_filter(narrow, FilterKind::AutoContrast, std::monostate{});
                const auto expected = std::uint16_t(span < 200 ? 0 : 65534);
                check(narrow.pixel(1, 1) == Pixel{expected, expected, expected, 60000},
                      "word AutoContrast narrows RT scale to signed AX before multiplication and saturation");
            }
        }
        {
            DustSettings settings;
            settings.use_millimeters = false;
            settings.size_px = 1;
            Raster opaque_dot(7, 7);
            opaque_dot.set_pixel(3, 3, gray(0));
            check(apply_filter(opaque_dot, FilterKind::Dust, settings).changed_pixels == 1 &&
                      opaque_dot.pixel(3, 3) == Pixel{},
                  "dust type 0 removes isolated non-transparent component");
            Raster hole(7, 7);
            fill(hole, gray(0));
            hole.set_pixel(3, 3, Pixel{});
            settings.mode = DustMode::Transparent;
            check(apply_filter(hole, FilterKind::Dust, settings).changed_pixels == 1 && hole.pixel(3, 3) == gray(0),
                  "dust type 1 fills isolated transparent component");
            Raster outlier(7, 7);
            fill(outlier, gray(80));
            outlier.set_pixel(3, 3, Pixel::rgba8(255, 0, 0));
            settings.mode = DustMode::ExactColor;
            check(apply_filter(outlier, FilterKind::Dust, settings).changed_pixels == 1 &&
                      outlier.pixel(3, 3) == gray(80),
                  "dust type 2 replaces isolated exact-color component");
            outlier.set_pixel(0, 3, Pixel::rgba8(255, 0, 0));
            apply_filter(outlier, FilterKind::Dust, settings);
            check(outlier.pixel(0, 3) == Pixel::rgba8(255, 0, 0), "dust skips components touching work boundary");
            Raster tie(7, 7);
            fill(tie, gray(0));
            tie.set_pixel(3, 3, Pixel::rgba8(255, 0, 0));
            for (int x : {0, 1, 2, 4, 5, 6})
                tie.set_pixel(x, 3, Pixel::rgba8(0, 0, 255));
            for (int y : {0, 1, 2, 4, 5, 6})
                tie.set_pixel(3, y, Pixel::rgba8(0, 255, 0));
            apply_filter(tie, FilterKind::Dust, settings);
            check(tie.pixel(3, 3) == Pixel::rgba8(0, 255, 0),
                  "dust native-payload ordering resolves equal neighbor counts");
            Raster word_outlier(5, 5, 64);
            fill(word_outlier, Pixel{12000, 22000, 32000, 65535});
            word_outlier.set_pixel(2, 2, Pixel{60000, 1000, 9000, 65535});
            check(apply_filter(word_outlier, FilterKind::Dust, settings).changed_pixels == 1 &&
                      word_outlier.pixel(2, 2) == Pixel{12000, 22000, 32000, 65535},
                  "dust exact-color replacement supports native 64-bit payloads");
            Raster mode5_byte(5, 5);
            fill(mode5_byte, Pixel::rgba8(255, 255, 255));
            mode5_byte.set_pixel(2, 2, Pixel::rgba8(255, 0, 0));
            apply_filter(mode5_byte, FilterKind::Dust, settings, FilterExecutionOptions{true, false});
            check(mode5_byte.pixel(2, 2) == Pixel{},
                  "32-bit mode-5 white neighbors normalize to invalid default payload");
            Raster mode5_word(5, 5, 64);
            fill(mode5_word, Pixel{65535, 65535, 65535, 65535});
            mode5_word.set_pixel(2, 2, Pixel{65535, 0, 0, 65535});
            apply_filter(mode5_word, FilterKind::Dust, settings, FilterExecutionOptions{true, false});
            check(mode5_word.pixel(2, 2) == Pixel{65535, 65535, 65535, 65535},
                  "64-bit neighbor selector retains opaque white as a valid payload");
            Raster mode5_family(5, 5);
            fill(mode5_family, Pixel::rgba8(255, 255, 255));
            mode5_family.set_pixel(2, 2, Pixel{});
            const auto mode5_family_before = mode5_family;
            apply_filter(mode5_family, FilterKind::Dust, settings, FilterExecutionOptions{true, false});
            check(mode5_family.same_pixels(mode5_family_before),
                  "32-bit mode-5 seed equality treats white and transparent as one boundary component");
            Raster extreme_dpi(3, 3, 32, std::numeric_limits<double>::max());
            extreme_dpi.set_pixel(1, 1, gray(0));
            DustSettings extreme_settings;
            extreme_settings.size_mm = 1000.0;
            check(apply_filter(extreme_dpi, FilterKind::Dust, extreme_settings).changed_pixels == 1,
                  "dust clamps non-finite derived millimeter size before integer conversion");
        }
        {
            Raster raster(3, 3);
            fill(raster, gray(80));
            const auto before = raster;
            std::stop_source stop;
            stop.request_stop();
            const auto result = apply_filter(raster, FilterKind::BlurHard, std::monostate{}, stop.get_token());
            check(result.cancelled() && raster.same_pixels(before), "pre-cancel is atomic");
            const auto mismatch = apply_filter(raster, FilterKind::Hsv, ContrastSettings{});
            check(mismatch.rejected() && raster.same_pixels(before), "settings mismatch rejects without mutation");
            Raster malformed(1, 1);
            malformed.tiles[{0, 0}] = std::make_shared<Bytes>(1);
            const auto invalid = apply_filter(malformed, FilterKind::Contrast, ContrastSettings{1, 0});
            check(invalid.rejected() && malformed.tiles.at({0, 0})->size() == 1,
                  "malformed tile rejects without access or mutation");
        }
        {
            auto document = make_document(3, 3);
            document.active_plane()->raster->set_pixel(1, 1, gray(80));
            const auto result = apply_filter(document, FilterKind::Contrast, ContrastSettings{10, 0});
            check(result.modified() && document.active_plane()->pixels_changed,
                  "document wrapper marks raster payload changed");
            auto multi = make_document(3, 3);
            auto second_plane = multi.layers[0].planes[0];
            multi.layers[0].planes[0].raster->set_pixel(1, 1, gray(80));
            second_plane.raster->set_pixel(1, 1, gray(120));
            multi.layers[0].planes.push_back(std::move(second_plane));
            const auto multi_result = apply_filter(multi, FilterKind::Contrast, ContrastSettings{10, 0});
            check(multi_result.changed_pixels == 2 && multi.layers[0].planes[0].raster->pixel(1, 1) != gray(80) &&
                      multi.layers[0].planes[1].raster->pixel(1, 1) != gray(120),
                  "document wrapper atomically filters every visible raster plane in current layer");
            auto hidden = make_document(3, 3);
            second_plane = hidden.layers[0].planes[0];
            second_plane.common.flags[1] = 0;
            second_plane.raster->set_pixel(1, 1, gray(90));
            hidden.layers[0].planes.push_back(second_plane);
            apply_filter(hidden, FilterKind::Contrast, ContrastSettings{10, 0});
            check(hidden.layers[0].planes[1].raster->pixel(1, 1) == gray(90),
                  "generic host driver skips hidden raster planes");
            auto secondary = make_document(3, 3);
            secondary.layers[0].family = 0x10000400;
            secondary.active_plane()->raster->set_pixel(1, 1, gray(80));
            check(!apply_filter(secondary, FilterKind::Contrast, ContrastSettings{10, 0}).modified() &&
                      secondary.active_plane()->raster->pixel(1, 1) == gray(80),
                  "secondary layer makes non-Dust general filter a handled no-op");
            check(!apply_filter(secondary, FilterKind::SharpHard, std::monostate{}).modified(),
                  "0x10000400 preserves fixed-family execute asymmetry");
            secondary.active_plane()->common.opacity_mode = 4;
            DustSettings secondary_dust;
            secondary_dust.use_millimeters = false;
            secondary_dust.size_px = 1;
            check(apply_filter(secondary, FilterKind::Dust, secondary_dust).modified(),
                  "secondary Dust route does not inherit primary mode-4 rejection");
            auto primary_mode4 = make_document(3, 3);
            primary_mode4.active_plane()->common.opacity_mode = 4;
            check(apply_filter(primary_mode4, FilterKind::Dust, secondary_dust).rejected(),
                  "primary mode-4 Dust remains unavailable");
            auto fixed_secondary = make_document(3, 3);
            fixed_secondary.layers[0].family = 0x14002000;
            fixed_secondary.active_plane()->raster->set_pixel(1, 1, gray(0));
            check(apply_filter(fixed_secondary, FilterKind::BlurSoft, std::monostate{}).modified(),
                  "0x14002000 secondary family retains fixed-filter execute path");
            auto vector = make_document(3, 3);
            vector.layers[0].planes[0].raster.reset();
            check(apply_filter(vector, FilterKind::Contrast, ContrastSettings{1, 0}).rejected(),
                  "document wrapper explicitly rejects non-raster target");
            vector = make_document(3, 3);
            vector.layers[0].family = 0x21200000;
            check(apply_filter(vector, FilterKind::Contrast, ContrastSettings{1, 0}).rejected(),
                  "document wrapper rejects vector family even when it carries a preview raster");
        }
        std::cout << checks << " filter checks passed (synthetic host contracts).\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
