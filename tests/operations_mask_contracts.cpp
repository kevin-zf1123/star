#include "retas/operations.hpp"
#include "retas/fill.hpp"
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
const auto ink = retas::Pixel::rgba8(170, 40, 90), other = retas::Pixel::rgba8(20, 80, 210);
std::optional<retas::RasterSelection> selection(bool empty = false) {
    // Carrier (3,2) maps to target (2,3); the target and selection owners
    // deliberately have distinct, nonzero origins.
    auto bits = std::make_shared<retas::BinaryMask>(9, 8);
    if (!empty) {
        bits->set(3, 2);
        bits->set(4, 2);
        bits->set(3, 3);
        bits->set(5, 4);
    }
    retas::RegionSelection region{retas::SelectionLayerState::Mask, {3, 2, 3, 3}, {10, -4}, bits, {9, 8}};
    return retas::project_selection(region, {11, -5}, 8, 8);
}
bool selected(int x, int y) {
    return (y == 3 && (x == 2 || x == 3)) || (x == 2 && y == 4) || (x == 4 && y == 5);
}
void verify(const retas::Raster& raster, retas::Pixel inside, retas::Pixel outside, const char* message) {
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            check(raster.pixel(x, y) == (selected(x, y) ? inside : outside), message);
}
void mask_consumers() {
    {
        retas::Raster fine(4, 1, 64);
        retas::PaintOptions brush;
        brush.radius = .5;
        brush.color = ink;
        retas::paint_segment(fine, {.2, .5}, {3, .5}, brush);
        check(fine.pixel(2, 0) == ink && !fine.pixel(3, 0).a,
              "fractional segment retains multiply-then-divide endpoints");
        retas::Raster soft(2, 1, 64);
        brush.radius = 1;
        brush.hardness = 1 - 1. / 2048;
        retas::paint_segment(soft, {.5 + 1. / 4096, .5}, {.5 + 1. / 4096, .5}, brush);
        check(soft.pixel(1, 0).a > 32767, "narrow brush falloff uses the requested hardness");
        const auto before = soft.tiles;
        bool invalid{};
        try {
            retas::paint_segment(soft, {std::numeric_limits<double>::infinity(), 0}, {0, 0}, brush);
        } catch (const std::invalid_argument&) {
            invalid = true;
        }
        check(invalid && soft.tiles == before, "invalid geometry refuses before publication");
        retas::fill_region(soft, 0, 0, other, INT32_MAX);
        check(soft.pixel(1, 0) == other, "full color range tolerance is widened before scaling");
    }
    for (int depth : {32, 64}) {
        const auto mask = selection();
        retas::Raster image(8, 8, depth);
        retas::PaintOptions brush;
        brush.radius = 20;
        brush.color = ink;
        retas::paint_segment(image, {4, 4}, {4, 4}, brush, mask);
        verify(image, ink, {}, "paint observes translated bits, holes, and pixels outside bounds");
        retas::fill_rectangle(image, {0, 0, 8, 8}, other);
        brush.eraser = true;
        retas::paint_segment(image, {4, 4}, {4, 4}, brush, mask);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(selected(x, y) ? image.pixel(x, y).a == 0 : image.pixel(x, y) == other,
                      "eraser preserves unselected colors and alpha");
        retas::fill_rectangle(image, {0, 0, 8, 8}, other);
        retas::fill_rectangle(image, {0, 0, 8, 8}, {}, mask);
        verify(image, {}, other, "clear writes transparent white only at selected bits");
        retas::fill_rectangle(image, {0, 0, 8, 8}, ink, mask);
        verify(image, ink, other, "solid fill observes holes and offset");
        retas::map_pixels(image, [](retas::Pixel) { return other; }, mask);
        verify(image, other, other, "mapping visits selected pixels");
        retas::map_pixels(image, [](retas::Pixel) { return ink; }, mask);
        verify(image, ink, other, "mapping preserves unselected pixels in present tiles");
        image = retas::Raster(8, 8, depth);
        retas::fill_region(image, 2, 3, ink, 0, mask);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(image.pixel(x, y) == (selected(x, y) && x != 4 ? ink : retas::Pixel{}),
                      "flood cannot traverse holes or jump to disconnected selected pixels");
        const auto before = image;
        retas::fill_region(image, 3, 4, other, 0, mask);
        check(image.same_pixels(before), "flood seed in mask hole is rejected");
    }
}
void empty_and_compatibility() {
    retas::Raster image(8, 8);
    const auto empty = selection(true);
    retas::PaintOptions brush;
    brush.radius = 20;
    brush.color = ink;
    retas::paint_segment(image, {4, 4}, {4, 4}, brush, empty);
    retas::fill_rectangle(image, {0, 0, 8, 8}, ink, empty);
    retas::fill_region(image, 2, 3, ink, 0, empty);
    check(image.tiles.empty(), "active zero-bit mask is not absence of selection and creates no tiles");
    retas::fill_rectangle(image, {0, 0, 8, 8}, other);
    const auto before = image;
    retas::map_pixels(image, [](retas::Pixel) { return ink; }, empty);
    check(image.same_pixels(before), "empty mask denies mapping on existing tiles");
    image = retas::Raster(8, 8);
    retas::paint_segment(image, {4, 4}, {4, 4}, brush);
    check(image.pixel(0, 0) == ink && image.pixel(7, 7) == ink, "absent selection permits the full brush footprint");
    retas::map_pixels(image, [](retas::Pixel) { return other; });
    check(image.pixel(7, 7) == other, "absent selection permits mapping");
    retas::fill_region(image, 0, 0, ink);
    check(image.pixel(7, 7) == ink, "absent selection permits flood traversal");
    const std::optional<retas::Rect> rect = retas::Rect{1, 1, 2, 2};
    retas::fill_rectangle(image, {0, 0, 8, 8}, other, rect);
    retas::paint_segment(image, {4, 4}, {4, 4}, brush, rect);
    retas::map_pixels(image, [](retas::Pixel) { return other; }, rect);
    retas::fill_region(image, 1, 1, ink, 0, rect);
    check(image.pixel(1, 1) == ink && image.pixel(0, 0) == ink, "legacy optional rectangle callers remain accepted");
    retas::fill_rectangle(image, {0, 0, 8, 8}, other, retas::Rect{1, 1, 1, 1});
    check(image.pixel(1, 1) == other && image.pixel(2, 1) == ink, "direct rectangle converts to raster coverage");
    const auto unchanged = image;
    retas::fill_rectangle(image, {std::numeric_limits<int>::max(), 0, 20, 8}, other);
    retas::fill_rectangle(image, {0, 0, -1, 8}, other);
    check(image.same_pixels(unchanged), "out-of-range and negative rectangles do not overflow or write");
    std::stop_source stop;
    stop.request_stop();
    bool cancelled = false;
    try {
        retas::fill_region(image, 0, 0, other, 0, {}, stop.get_token());
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    check(cancelled && image.same_pixels(unchanged), "pre-cancelled flood leaves pixels unchanged");
}
}  // namespace
int main() {
    try {
        mask_consumers();
        empty_and_compatibility();
        std::cout << "PASS " << checks << " operation mask contracts\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
