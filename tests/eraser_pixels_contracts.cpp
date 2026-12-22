#include "retas/eraser_pixels.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include "retas/document.hpp"
#include "retas/fill.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
int checks{};
long fail_after = -1, stop_after_alloc = -1;
std::stop_source* allocation_stop{};
void check(bool result, const char* message) {
    ++checks;
    if (!result)
        throw std::runtime_error(message);
}
retas::Raster opaque(int depth) {
    retas::Raster image(9, 9, depth);
    for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 9; ++x)
            image.set_pixel(x, y, retas::Pixel::rgba8(20, 40, 80, 127));
    return image;
}
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (stop_after_alloc == 0) {
        stop_after_alloc = -1;
        if (allocation_stop)
            allocation_stop->request_stop();
    } else if (stop_after_alloc > 0)
        --stop_after_alloc;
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
        using namespace retas;
        for (const auto [input, expected] : std::array<std::array<double, 2>, 7>{
                 {{0, 0}, {1.99, 1}, {-0.1, 0}, {-1.01, -1}, {-0.999, -1}, {-0.9375, 0}, {-0.937500001, -1}}})
            check(raster_stroke_detail::temp_grid_coordinate(input) == expected,
                  "TempLine floor16 then renderer truncation preserves signed subpixel boundaries");
        check(Pixel{} == Pixel{65535, 65535, 65535, 0},
              "Pixel default exactly represents normal Eraser transparent-white token");
        for (int depth : {32, 64}) {
            RasterStrokeDab dab;
            dab.radius_pixels = 1.5;
            dab.terminal = RasterStrokeTerminal::Blend;
            dab.strength = 0.1;
            auto circle = opaque(depth);
            const auto baseline = circle;
            auto result = eraser_stroke_pixels(circle, {4, 4}, dab);
            check(result.handled && result.changed && result.changed_pixels == 5 && result.dirty == Rect{3, 3, 3, 3},
                  "diameter3 hard-circle erase uses the exact five-pixel cross");
            check(circle.pixel(4, 4) == Pixel{} && circle.pixel(3, 3) == baseline.pixel(3, 3),
                  "covered pixels become transparent white independent of opacity strength and requested Blend");
            const auto tiles = circle.tiles;
            const auto bytes = *tiles.begin()->second;
            result = eraser_stroke_pixels(circle, {4, 4}, dab);
            check(result.handled && !result.changed && !result.changed_pixels && result.dirty == Rect{} &&
                      circle.tiles == tiles && *circle.tiles.begin()->second == bytes,
                  "same erase preserves raw tile identity and bytes without a false dirty result");
            Raster blank(9, 9, depth);
            result = eraser_stroke_pixels(blank, {4, 4}, dab);
            check(!result.changed && blank.tiles.empty(),
                  "erasing absent transparent-white blocks does not allocate persistent backing");
            Raster latent(9, 9, depth);
            latent.set_pixel(4, 4, {0, 0, 0, 0});
            dab.radius_pixels = 0;
            result = eraser_stroke_pixels(latent, {4, 4}, dab);
            check(result.changed && result.changed_pixels == 1 && latent.pixel(4, 4) == Pixel{},
                  "transparent black still changes to the exact transparent-white erase token");
            for (const auto [radius, count] :
                 {std::pair{0.0, 1}, std::pair{1.0, 4}, std::pair{1.5, 5}, std::pair{2.0, 12}, std::pair{2.5, 21}}) {
                auto image = opaque(depth);
                dab.radius_pixels = radius;
                dab.pattern = RasterStrokePattern::Circle;
                check(eraser_stroke_pixels(image, {4, 4}, dab).changed_pixels == std::size_t(count),
                      "integer circle diameter transition matches the native template/span counts");
            }
            auto square = opaque(depth);
            dab.radius_pixels = 1.5;
            dab.pattern = RasterStrokePattern::Square;
            dab.strength = 0;
            result = eraser_stroke_pixels(square, {4, 4}, dab);
            check(result.changed_pixels == 9 && square.pixel(3, 3) == Pixel{},
                  "hard square erases the full three-by-three mask even with zero unused strength");
            auto mask = std::make_shared<BinaryMask>(9, 9);
            mask->set(4, 4);
            mask->set(6, 4);
            RegionSelection region;
            region.state = SelectionLayerState::Mask;
            region.bounds = {4, 4, 3, 1};
            region.origin = {-1, 0};
            region.mask = mask;
            auto selected = opaque(depth);
            const auto selected_before = selected;
            dab.radius_pixels = 3;
            result = eraser_stroke_pixels(selected, {4, 4}, dab, project_selection(region, {0, 0}, 9, 9));
            check(result.changed_pixels == 2 && result.dirty == Rect{3, 4, 3, 1} && selected.pixel(3, 4) == Pixel{} &&
                      selected.pixel(5, 4) == Pixel{} && selected.pixel(4, 4) == selected_before.pixel(4, 4),
                  "translated nonrectangular mask holes gate actual erase writes");
            auto document = make_document(9, 9, depth);
            document.active_plane()->raster = selected;
            const auto reopened = decode_cel(encode_cel(document));
            check(reopened.active_plane()->raster->same_pixels(selected),
                  "normal32/64 Eraser output survives CEL encode/decode including transparent RGB");
            std::stop_source stop;
            stop.request_stop();
            const auto before = selected.tiles;
            result = eraser_stroke_pixels(selected, {4, 4}, dab, {}, stop.get_token());
            check(result.cancelled && !result.changed && !result.changed_pixels && selected.tiles == before,
                  "already-cancelled erase leaves all target tiles untouched");
            auto partial = opaque(depth);
            const auto original = partial;
            std::stop_source late;
            allocation_stop = &late;
            stop_after_alloc = 1;
            result = eraser_stroke_pixels(partial, {4, 4}, dab, {}, late.get_token());
            allocation_stop = nullptr;
            stop_after_alloc = -1;
            check(result.cancelled && !result.changed && !result.changed_pixels && partial.tiles == original.tiles &&
                      partial.same_pixels(original),
                  "cancellation during staged tile allocation cannot publish partially erased rows");
        }
        RasterStrokeDab dab;
        dab.radius_pixels = 2;
        int failures = 0;
        bool completed = false;
        for (long allocation = 0; allocation < 16; ++allocation) {
            auto image = opaque(64);
            const auto before = image;
            fail_after = allocation;
            const auto result = eraser_stroke_pixels(image, {4, 4}, dab);
            fail_after = -1;
            if (!result.handled) {
                ++failures;
                check(!result.changed && !result.changed_pixels && image.tiles == before.tiles &&
                          image.same_pixels(before),
                      "failed Eraser allocation preserves complete target bytes and tile ownership");
            } else {
                check(result.changed, "fault sweep reaches successful erase publication");
                completed = true;
                break;
            }
        }
        check(completed && failures >= 2, "Eraser fault injection covers map and copied tile allocations");
        for (int invalid = 0; invalid < 6; ++invalid) {
            auto image = opaque(32);
            const auto before = image;
            auto options = dab;
            Point point{4, 4};
            if (invalid == 0)
                options.hardness = 99;
            else if (invalid == 1)
                options.antialias = true;
            else if (invalid == 2)
                options.radius_pixels = -1;
            else if (invalid == 3)
                point.x = std::numeric_limits<double>::infinity();
            else if (invalid == 4)
                image.color_order = 9;
            else
                options.pattern = static_cast<RasterStrokePattern>(99);
            const auto result = eraser_stroke_pixels(image, point, options);
            check(!result.handled && !result.changed && image.tiles == before.tiles,
                  "unsupported Eraser packet is rejected without pixel mutation");
        }
        std::cout << checks << " eraser pixel checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        fail_after = -1;
        stop_after_alloc = -1;
        allocation_stop = nullptr;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
