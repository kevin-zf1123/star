#include "retas/pencil_stroke.hpp"
#include "retas/raster_stroke_session.hpp"
#include "retas/document.hpp"
#include "retas/fill.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool result, const char* message) {
    ++checks;
    if (!result)
        throw std::runtime_error(message);
}
retas::RasterStrokeTargetContext target() {
    retas::RasterStrokeTargetContext result;
    result.plane_family = 0x10000001u;
    return result;
}
}  // namespace

int main() {
    try {
        using namespace retas;
        const auto red = Pixel::rgba8(255, 0, 0);
        const auto config = configure_pencil_stroke(target());
        check(config.radius16 == 8 && config.radius_pixels == 0.5 && config.pattern_raw == 0 &&
                  config.pattern == RasterStrokePattern::Square && config.hardness == 100 && config.interval == 25 &&
                  config.spacing_factor == 0.25 && config.operation_mode == 2,
              "active Pencil uses its fixed half-pixel square radius and mode2 packet");
        check(!config.pressure_on && !config.pressure_on_opacity && !config.pressure_off_copy_mode &&
                  !config.sampling_enabled && config.sampling_level == 0 && !config.fade_step &&
                  !config.stationary_repeat && !config.mask_enabled && !config.circle_antialias &&
                  !config.subpixel_coordinates && config.writeback == RasterStrokeWriteback::Base &&
                  config.terminal == RasterStrokeTerminal::Base,
              "Pencil clears Brush pressure/copy/sampling/AA features and selects Base");
        const auto blue = Pixel::rgba8(0, 0, 255), transmit_seed = Pixel::rgba8(255, 255, 255, 1);
        check(resolve_pencil_seed_color(red, red) == transmit_seed, "same packed RGBA selects native transmit seed");
        check(resolve_pencil_seed_color(red, red, blue, true) == blue,
              "raw0x10 bypass skips same-color test then fixed color wins");
        check(resolve_pencil_seed_color(red, blue, blue) == blue, "fixed plane color overrides unequal current color");
        check(resolve_pencil_seed_color(red, red, blue) == transmit_seed,
              "transmit sentinel precedes fixed plane color");
        {
            const auto p = resolve_pencil_raster_color(red, Pixel{}, 64, false, false, blue);
            check(p.seed == blue && p.writeback == red,
                  "Pencil fixed preview seed does not replace final selected color");
        }
        check(resolve_pencil_seed_color({0x1234, 0x5678, 0x9abc, 0xdef0}, {0x12ff, 0x5600, 0x9a01, 0xde10}) ==
                  transmit_seed,
              "64-bit equality compares high bytes of all four channels");
        check(resolve_pencil_seed_color(red, Pixel::rgba8(255, 0, 0, 254)) == red,
              "different packed alpha prevents same-color transmit");
        check(resolve_pencil_seed_color(Pixel{65535, 65535, 65535, 0}, blue, red, true) == transmit_seed,
              "literal transmit sentinel survives bypass and precedes fixed color");
        for (auto alpha : {std::uint16_t(1), std::uint16_t(65535)}) {
            check(resolve_pencil_raster_color({65535, 65535, 65535, alpha}, {0, 0, 0, 0}, 1, false, false, {}, true)
                          .writeback == Pixel{},
                  "one-bit Pencil exact white is transmit even with Shift and nonzero alpha");
            check(resolve_pencil_raster_color({65534, 65535, 65535, alpha}, {0, 0, 0, 0}, 1, false, false, {}, true)
                          .writeback == Pixel::rgba8(0, 0, 0),
                  "one-bit palette white comparison uses exact WORD channels");
        }
        {
            const auto green = resolve_pencil_raster_color(Pixel::rgba8(0, 255, 0, 0), Pixel{}, 64, true, false);
            check(green.writeback == Pixel{38443, 38443, 38443, 65535},
                  "AlphaOnly Pencil converts picked RGB to fixed-point luminance and ignores picked alpha");
            check(resolve_pencil_raster_color(Pixel::rgba8(0, 255, 0), Pixel::rgba8(1, 2, 3, 150), 32, true, false)
                          .writeback == Pixel::rgba8(0, 0, 0),
                  "AlphaOnly same gray-to-alpha comparison selects black erase color");
        }
        auto physical = target();
        physical.physical_width = true;
        physical.owner_dpi = 288;
        physical.target_sampling_basis = 1.25f;
        const auto scaled = configure_pencil_stroke(physical);
        check(scaled.radius16 == 8 && scaled.radius_pixels == 0.5 && scaled.target_sampling_basis == 1.25f,
              "Pencil has no provider width or physical-unit width conversion");
        for (auto event : {RasterStrokeEvent::Begin, RasterStrokeEvent::Move, RasterStrokeEvent::Release})
            for (double pressure : {0.0, 0.2, 1.0})
                check(raster_stroke_sample_strength(config, event, pressure) == 1,
                      "Pencil begin/move/release remain literal strength1");
        for (int depth : {32, 64}) {
            Raster source(16, 16, depth);
            source.set_pixel(14, 14, {1234, 2345, 3456, 4567});
            RasterStrokeSession click(source, config, red);
            click.begin({4, 5}, 0.2);
            const auto output = click.finish({4, 5}, 0);
            int painted = 0;
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                    if (click.raster().pixel(x, y) != source.pixel(x, y))
                        ++painted;
            check(output.handled && output.changed && painted == 1 && click.raster().pixel(4, 5) == red &&
                      click.dirty() == Rect{4, 5, 1, 1},
                  "fixed Pencil emits exactly one square pixel for a click at either editable depth");
            RasterStrokeSession light(source, config, red), heavy(source, config, red);
            light.begin({2, 3}, 0.1);
            light.append({8, 3}, 0.2);
            light.finish({10, 3}, 0);
            heavy.begin({2, 3}, 1);
            heavy.append({8, 3}, 1);
            heavy.finish({10, 3}, 1);
            check(light.raster().same_pixels(heavy.raster()),
                  "identical Pencil path has identical pixels at different tablet pressures");
            for (int x = 2; x <= 10; ++x)
                check(light.raster().pixel(x, 3) == red && !light.raster().pixel(x, 2).a &&
                          !light.raster().pixel(x, 4).a,
                      "Pencil mode2 line writes each one-pixel grid position without widening");
            Raster same(16, 16, depth);
            same.set_pixel(4, 5, red);
            RasterStrokeSession direct_same(same, config, red);
            direct_same.begin({4, 5});
            direct_same.finish({4, 5});
            check(!direct_same.changed() && direct_same.raster().same_pixels(same),
                  "same resolved DirectColor is a kernel no-op, without claiming Pencil transmit-adapter semantics");
            auto mask = std::make_shared<BinaryMask>(16, 16);
            mask->set(3, 3);
            mask->set(7, 3);
            RegionSelection region;
            region.state = SelectionLayerState::Mask;
            region.bounds = {3, 3, 5, 1};
            region.mask = mask;
            RasterStrokeSession selected(source, config, red, project_selection(region, {0, 0}, 16, 16));
            selected.begin({2, 3});
            selected.append({10, 3});
            selected.finish({10, 3});
            check(selected.raster().pixel(3, 3) == red && selected.raster().pixel(7, 3) == red &&
                      !selected.raster().pixel(5, 3).a && selected.dirty() == Rect{3, 3, 5, 1},
                  "Pencil consumes nonrectangular frozen selection holes");
            auto document = make_document(16, 16, depth);
            document.active_plane()->raster = light.raster();
            const auto reopened = decode_cel(encode_cel(document));
            check(reopened.active_plane()->raster->same_pixels(light.raster()),
                  "Pencil direct-color output and untouched pixels survive CEL encode/decode at32/64bit");
            light.cancel();
            check(light.raster().same_pixels(source) && !light.changed(),
                  "Pencil session cancellation restores its captured source");
        }
        for (int condition = 0; condition < 8; ++condition) {
            auto blocked = target();
            switch (condition) {
            case 0:
                blocked.target_present = false;
                break;
            case 1:
                blocked.host_state_40c = true;
                break;
            case 2:
                blocked.layer_state_28 = false;
                break;
            case 3:
                blocked.layer_state_1c = false;
                break;
            case 4:
                blocked.layer_state_20 = true;
                break;
            case 5:
                blocked.layer_vslot50_flags = 0x40000000;
                break;
            case 6:
                blocked.plane_state_28 = false;
                break;
            case 7:
                blocked.plane_state_20 = true;
                break;
            }
            bool rejected = false;
            try {
                (void)configure_pencil_stroke(blocked);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "Pencil helper rejects native guard failures");
        }
        for (int depth : {1, 2, 8, 16, 24}) {
            RasterStrokeSession packed(Raster(16, 16, depth), config, red);
            packed.begin({3, 4});
            check(packed.finish({3, 4}).handled && packed.changed(),
                  "Pencil fixed packet writes canonical low-depth raster targets");
        }
        {
            auto mainline = target();
            mainline.plane_family = 0x11110001;
            const auto packet = configure_pencil_stroke(mainline);
            check(packet.operation_mode == 0, "gradation mainline uses the Pencil mask producer");
            RasterStrokeSession line(Raster(24, 16, 8), packet, Pixel::rgba8(77, 10, 20));
            line.begin({3, 8});
            check(line.finish({20, 8}).handled && line.changed(),
                  "mainline Pencil materializes a native Circle1x line mask");
            bool ink = false;
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 24; ++x)
                    if (line.raster().pixel(x, y).a) {
                        ink = true;
                        check(line.raster().pixel(x, y).a == 178 * 257,
                              "gradation mainline writes inverse selected red instead of selected alpha");
                    }
            check(ink, "gradation mainline has actual pixel output");
        }
        auto wrong_order = Raster(16, 16);
        wrong_order.color_order = 9;
        bool rejected = false;
        try {
            RasterStrokeSession invalid(wrong_order, config, red);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "session gate rejects unimplemented Pencil color ordering");
        std::cout << checks << " pencil stroke checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
