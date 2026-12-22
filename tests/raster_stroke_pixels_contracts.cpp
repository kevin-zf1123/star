#include "retas/raster_stroke_pixels.hpp"
#include "retas/fill.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
}  // namespace
int main() {
    try {
        using namespace retas;
        using T = RasterStrokeTerminal;
        auto mix = [](Pixel d, Pixel s, int depth, T mode, unsigned w) {
            return raster_stroke_mix_pixel(d, s, depth, mode, std::uint16_t(w));
        };
        const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255);
        for (int depth : {32, 64}) {
            const unsigned n = depth == 32 ? 255 : 65535;
            check(mix(blue, red, depth, T::Base, 0) == red, "Base ignores independent weight");
            auto transparent = red;
            transparent.a = 0;
            check(mix(blue, transparent, depth, T::Blend, n) == blue, "zero-alpha Blend is no-op");
            check(mix(transparent, blue, depth, T::Blend, 0) == blue, "transparent destination copies source");
            check(mix(red, blue, depth, T::Blend, 0) == blue, "opaque source copies despite zero weight");
            auto half = Pixel::rgba8(255, 0, 0, 128);
            check(mix(blue, half, depth, T::Blend, 0) == mix(blue, half, depth, T::Blend, n),
                  "Blend ignores weight at partial alpha");
            check(mix(blue, red, depth, T::WeightCopy, n) == red, "full WeightCopy copies all channels");
            check(mix(blue, red, depth, T::WeightCopy, 0) == blue, "zero WeightCopy preserves all channels");
            check(mix(blue, Pixel::rgba8(0, 255, 255), depth, T::AlphaCopy, n) == Pixel::rgba8(0, 0, 255, 0),
                  "AlphaCopy uses source red and retains destination RGB");
            check(mix(blue, Pixel::rgba8(0, 255, 255), depth, T::AlphaBlend, n) == blue,
                  "zero source red is AlphaBlend no-op");
            check(mix(Pixel::rgba8(1, 2, 3, 0), red, depth, T::AlphaBlend, 0) == Pixel::rgba8(1, 2, 3),
                  "AlphaBlend changes alpha only and ignores independent weight");
        }
        check(mix(Pixel::rgba8(0, 0, 255), Pixel::rgba8(255, 0, 0, 128), 32, T::Blend, 0) == Pixel::rgba8(128, 0, 127),
              "opaque-destination complement arithmetic golden");
        check(mix(Pixel::rgba8(0, 0, 255, 128), Pixel::rgba8(255, 0, 0, 128), 32, T::Blend, 0) ==
                  Pixel::rgba8(170, 0, 85, 192),
              "partial-alpha floating branch golden");
        check(mix(Pixel::rgba8(200, 200, 200, 200), Pixel::rgba8(20, 20, 20, 20), 32, T::WeightCopy, 128) ==
                  Pixel::rgba8(110, 110, 110, 110),
              "32-bit negative deltas truncate toward zero");
        check(mix(Pixel::rgba8(1, 2, 3, 200), Pixel::rgba8(9, 9, 9, 20), 32, T::AlphaWeightCopy, 255) ==
                  Pixel::rgba8(1, 2, 3, 21),
              "AlphaWeightCopy full negative weight preserves unsigned wrap, unlike WeightCopy");
        check(mix({60000, 60000, 60000, 60000}, {1000, 1000, 1000, 1000}, 64, T::WeightCopy, 1000) ==
                  Pixel{59100, 59100, 59100, 59100},
              "64-bit negative delta multiply-high golden");
        check(mix({0, 0, 0, 65535}, {0, 0, 0, 0}, 64, T::AlphaWeightCopy, 32768).a == 32768,
              "64-bit alpha negative delta wrap golden");
        check(mix({1, 2, 3, 4}, {12345, 23456, 34567, 45678}, 64, T::Base, 0) == Pixel{12345, 23456, 34567, 45678},
              "terminal preserves true 16-bit precision");

        RasterStrokeDab dab;
        dab.radius_pixels = 1.5;
        Raster circle(9, 9);
        {
            Raster one(1, 1, 32);
            auto giant = dab;
            giant.antialias = true;
            giant.radius_pixels = 0x1p27;
            const auto inside = raster_stroke_pixels(one, {0x1p27 - 2, 0}, giant, red);
            check(inside.handled && inside.changed && one.pixel(0, 0) == red,
                  "AA radius32 square exceeds uint64 without losing coverage");
            const auto outside = raster_stroke_pixels(one, {0x1p27 - 2, 0x1p27 - 2}, giant, blue);
            check(outside.handled && !outside.changed && one.pixel(0, 0) == red,
                  "wide AA squared distance excludes a distant corner");
        }
        auto result = raster_stroke_pixels(circle, {4, 4}, dab, red);
        check(result.changed && result.changed_pixels == 5 && result.dirty == Rect{3, 3, 3, 3},
              "diameter3 uses native cross template and actual dirty bounds");
        check(circle.pixel(3, 3).a == 0 && circle.pixel(4, 3) == red, "circle template excludes corners");
        result = raster_stroke_pixels(circle, {4, 4}, dab, red);
        check(!result.changed && result.changed_pixels == 0 && result.dirty == Rect{},
              "same-valued dab creates no dirty/history candidate");
        for (auto [radius, count] : {std::pair{0.0, 1}, std::pair{1.0, 4}, std::pair{2.0, 12}, std::pair{2.5, 21}}) {
            Raster image(9, 9);
            dab.radius_pixels = radius;
            check(raster_stroke_pixels(image, {4, 4}, dab, red).changed_pixels == std::size_t(count),
                  "integer circle diameter transition golden");
        }
        dab.radius_pixels = 1.5;
        dab.pattern = RasterStrokePattern::Square;
        Raster square(9, 9);
        check(raster_stroke_pixels(square, {4, 4}, dab, red).changed_pixels == 9,
              "square includes all diameter3 pixels");
        auto mask = std::make_shared<BinaryMask>(9, 9);
        mask->set(4, 4);
        mask->set(6, 4);
        RegionSelection region;
        region.state = SelectionLayerState::Mask;
        region.bounds = {4, 4, 3, 1};
        region.origin = {-1, 0};
        region.mask = mask;
        auto selection = project_selection(region, {0, 0}, 9, 9);
        Raster selected(9, 9);
        dab.radius_pixels = 3;
        result = raster_stroke_pixels(selected, {4, 4}, dab, red, selection);
        check(result.changed_pixels == 2 && result.dirty == Rect{3, 4, 3, 1},
              "translated immutable mask gates final writes");
        check(selected.pixel(4, 4).a == 0 && selected.pixel(3, 4) == red && selected.pixel(5, 4) == red,
              "mask holes are preserved inside dirty bounding box");
        Raster cancelled = selected;
        std::stop_source stop;
        stop.request_stop();
        result = raster_stroke_pixels(selected, {4, 4}, dab, blue, {}, stop.get_token());
        check(result.cancelled && !result.changed && result.changed_pixels == 0 && selected.same_pixels(cancelled),
              "cancellation leaves target unchanged");
        dab.radius_pixels = std::numeric_limits<double>::infinity();
        result = raster_stroke_pixels(selected, {4, 4}, dab, blue);
        check(!result.handled && !result.error.empty() && selected.same_pixels(cancelled),
              "invalid geometry fails atomically");

        dab = {};
        dab.radius_pixels = 0.5;
        dab.antialias = true;
        Raster aa(5, 5, 64);
        result = raster_stroke_pixels(aa, {2, 2}, dab, red);
        check(result.changed_pixels == 4 && aa.pixel(2, 2).a == 21845 && aa.pixel(1, 1).a == 21845,
              "half-pixel circle has four 3-of-9 AA pixels");
        for (int depth : {32, 64}) {
            Raster weighted(3, 3, depth);
            weighted.set_pixel(1, 1, Pixel::rgba8(0, 0, 0, 0));
            auto aa_weight = dab;
            aa_weight.terminal = T::WeightCopy;
            raster_stroke_pixels(weighted, {1, 1}, aa_weight, Pixel::rgba8(255, 255, 255));
            const auto expected = depth == 32 ? Pixel::rgba8(85, 85, 85, 28) : Pixel{21845, 21845, 21845, 7281};
            check(weighted.pixel(1, 1) == expected,
                  "AA run scales both source alpha and WeightCopy weight before terminal dispatch");
            Raster gaussian(3, 3, depth);
            gaussian.set_pixel(1, 1, Pixel::rgba8(0, 0, 0, 0));
            aa_weight.hardness = 0;
            raster_stroke_pixels(gaussian, {1, 1}, aa_weight, Pixel::rgba8(255, 255, 255));
            const auto soft_expected = depth == 32 ? Pixel::rgba8(5, 5, 5, 1) : Pixel{1285, 1285, 1285, 428};
            check(gaussian.pixel(1, 1) == soft_expected,
                  "Gaussian consumes AA-scaled independent weight while source alpha remains geometry-only");
        }
        dab.radius_pixels = 0;
        check(!raster_stroke_pixels(aa, {2, 2}, dab, blue).changed, "zero-radius AA native no-op");
        dab = {};
        dab.radius_pixels = 0.25;
        dab.hardness = 0;
        dab.terminal = T::WeightCopy;
        Raster soft(3, 3);
        soft.set_pixel(1, 1, Pixel::rgba8(0, 0, 0, 0));
        result = raster_stroke_pixels(soft, {1, 1}, dab, Pixel::rgba8(255, 255, 255));
        check(result.changed && soft.pixel(1, 1) == Pixel::rgba8(7, 7, 7, 7),
              "Gaussian size1 upper-clamp scale yields center weight7");
        dab.radius_pixels = 8;
        Raster wide(20, 20);
        wide.set_pixel(10, 10, Pixel::rgba8(0, 0, 0, 0));
        raster_stroke_pixels(wide, {10, 10}, dab, Pixel::rgba8(255, 255, 255));
        check(wide.pixel(10, 10) == Pixel::rgba8(127, 127, 127, 127), "Gaussian size17 clamps scale to one");
        dab.terminal = T::Base;
        raster_stroke_pixels(wide, {10, 10}, dab, red);
        check(wide.pixel(10, 10) == red, "Base does not consume Gaussian hardness weight");
        dab = {};
        dab.radius_pixels = 0.25;
        dab.strength = 0.5;
        Raster precision(3, 3, 64);
        raster_stroke_pixels(precision, {1, 1}, dab, {12345, 23456, 34567, 45678});
        check(precision.pixel(1, 1) == Pixel::rgba8(48, 91, 135, 89),
              "host source reduces to high bytes and truncates strength before 64-bit normalization");
        dab.strength = 0;
        dab.terminal = T::Blend;
        check(!raster_stroke_pixels(precision, {1, 1}, dab, red).changed,
              "transparent Blend does not create a dirty change");
        for (const Raster* image : {&selected, &aa, &precision}) {
            const auto bytes = encode_offscreen(*image);
            Reader reader(bytes);
            const auto restored = decode_offscreen(reader);
            check(restored.depth == image->depth && restored.same_pixels(*image),
                  "32/64-bit dabs and mask holes survive offscreen save/reload");
        }
        for (int depth : {1, 2, 8, 16, 24}) {
            Raster packed(3, 3, depth);
            dab = {};
            dab.pattern = RasterStrokePattern::Square;
            dab.radius_pixels = .5;
            const auto out = raster_stroke_pixels(packed, {1, 1}, dab, Pixel::rgba8(70, 140, 210, 128));
            const auto expected = depth <= 2    ? Pixel{0, 0, 0, 65535}
                                  : depth == 8  ? Pixel{0, 0, 0, 32896}
                                  : depth == 16 ? Pixel::rgba8(150, 150, 150)
                                                : Pixel::rgba8(70, 140, 210);
            check(out.handled && out.changed_pixels == 1 && raster_stroke_surface_pixel(packed, 1, 1) == expected,
                  "native packed coverage and RGB/gray destination writers");
            check(!raster_stroke_pixels(packed, {1, 1}, dab, Pixel::rgba8(70, 140, 210, 128)).changed,
                  "same packed output produces no damage");
            const auto bytes = encode_offscreen(packed);
            Reader input(bytes);
            const auto restored = decode_offscreen(input);
            check(raster_stroke_surface_pixel(restored, 1, 1) == expected,
                  "packed stroke survives offscreen save/reopen");
            if (depth <= 2) {
                dab.strength = 0;
                check(raster_stroke_pixels(packed, {2, 1}, dab, Pixel{0, 0, 0, 1}).changed,
                      "binary destination tests original alpha WORD before pressure strength");
            }
            if (depth == 8) {
                dab.terminal = T::Blend;
                raster_stroke_pixels(packed, {1, 1}, dab, Pixel::rgba8(0, 0, 0, 128));
                check(raster_stroke_surface_pixel(packed, 1, 1).a == 191 * 257,
                      "8-bit Blend uses floor complement accumulation");
            }
        }
        bool threw = false;
        try {
            mix(red, blue, 32, T::Base, 256);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        check(threw, "terminal rejects oversized byte weight");
        {
            Raster source(512, 4);
            source.set_pixel(1, 1, Pixel::rgba8(255, 255, 255));
            check(raster_stroke_surface_pixel(source, 300, 1) == Pixel{0, 0, 0, 0},
                  "guarded source read returns black/alpha0 for a sparse block");
            RasterStrokeReferenceMask from_missing{source, raster_stroke_surface_pixel(source, 300, 1), false, true};
            RasterStrokeReferenceMask from_white{source, raster_stroke_surface_pixel(source, 1, 1), false, true};
            check(!from_missing.allows(1, 1) && !from_white.allows(300, 1),
                  "white-key mask does not equate missing source blocks with opaque white");
        }
        {
            Raster packed(4, 1, 2);
            packed.tiles[{0, 0}] = std::make_shared<Bytes>(packed.tile_bytes(), 0);
            (*packed.tiles.begin()->second)[0] = 0x40;
            RasterStrokeDab clear;
            clear.radius_pixels = .5;
            clear.pattern = RasterStrokePattern::Square;
            const auto result = raster_stroke_pixels(packed, {0, 0}, clear, Pixel{});
            check(result.changed && (*packed.tiles.begin()->second)[0] == 0,
                  "clearing transparent2-bit code1 still writes the native code0 storage value");
        }
        std::cout << checks << " raster stroke pixel checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
