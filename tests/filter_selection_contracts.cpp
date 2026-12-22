#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
constexpr std::array kinds{FilterKind::Contrast,     FilterKind::ToneCurve, FilterKind::Level,
                           FilterKind::AutoContrast, FilterKind::SharpHard, FilterKind::SharpSoft,
                           FilterKind::UnsharpMask,  FilterKind::BlurHard,  FilterKind::BlurSoft,
                           FilterKind::GaussianBlur, FilterKind::Hsv,       FilterKind::ColorBalance,
                           FilterKind::Dust};
FilterSettings parameters(FilterKind kind) {
    switch (kind) {
    case FilterKind::Contrast:
        return ContrastSettings{24, 12};
    case FilterKind::ToneCurve: {
        ToneCurveSettings value;
        value.interpolation = 1;
        value.curves[0].points = {{0, 20}, {255, 230}};
        return value;
    }
    case FilterKind::Level: {
        LevelSettings value;
        value.channels[0].output_low = 20;
        return value;
    }
    case FilterKind::UnsharpMask:
        return UnsharpMaskSettings{1, 0, 100};
    case FilterKind::GaussianBlur: {
        GaussianBlurSettings value;
        value.use_millimeters = false;
        value.size_px = 1;
        return value;
    }
    case FilterKind::Hsv:
        return HsvSettings{40, 20, 10};
    case FilterKind::ColorBalance:
        return ColorBalanceSettings{30, -20, 15, 0};
    case FilterKind::Dust: {
        DustSettings value;
        value.mode = DustMode::ExactColor;
        value.use_millimeters = false;
        value.size_px = 1;
        return value;
    }
    default:
        return default_filter_settings(kind);
    }
}
Raster source(int depth, FilterKind kind) {
    Raster image(9, 9, depth, 100);
    for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 9; ++x)
            image.set_pixel(x, y, Pixel::rgba8(20 + x * 15, 25 + y * 17, 35 + (x + y) * 6, 180));
    if (kind == FilterKind::Dust) {
        image = Raster(9, 9, depth, 100);
        for (int y = 0; y < 9; ++y)
            for (int x = 0; x < 9; ++x)
                image.set_pixel(x, y, Pixel::rgba8(40, 100, 60));
    }
    image.set_pixel(4, 4, Pixel::rgba8(230, 210, 190));
    return image;
}
RasterSelection coverage(std::shared_ptr<BinaryMask> mask, std::array<int, 2> origin = {}) {
    const auto width = mask->width(), height = mask->height();
    return project_selection({SelectionLayerState::Mask, {0, 0, width, height}, origin, std::move(mask)}, {}, 9, 9)
        .value();
}
void matrix() {
    for (int depth : {32, 64})
        for (auto kind : kinds)
            for (bool masked : {false, true}) {
                auto original = source(depth, kind), full = original;
                const auto settings = parameters(kind);
                const auto complete = apply_filter(full, kind, settings);
                check(!complete.rejected(), "whole-source reference executes");
                auto mask = std::make_shared<BinaryMask>(9, 9);
                for (int y = 2; y < 7; ++y)
                    for (int x = 2; x < 7; ++x)
                        if ((x + y) % 3)
                            mask->set(x, y);
                auto local = original;
                const Rect bounds{2, 2, 5, 5};
                const auto gate =
                    masked ? std::optional<RasterSelection>(coverage(mask)) : std::optional<RasterSelection>{};
                const auto result = apply_filter_region(local, kind, settings, bounds, {}, {}, gate);
                check(!result.rejected() && !result.cancelled(), "selected execution succeeds");
                std::size_t changed{};
                for (int y = 0; y < 9; ++y)
                    for (int x = 0; x < 9; ++x) {
                        const bool inside = x >= 2 && x < 7 && y >= 2 && y < 7 && (!gate || gate->contains(x, y));
                        const auto expected = inside ? full.pixel(x, y) : original.pixel(x, y);
                        check(local.pixel(x, y) == expected,
                              "selected result retains full source response and leaves outside pixels unchanged");
                        changed += expected != original.pixel(x, y);
                    }
                check(result.changed_pixels == changed &&
                          result.modified() == (changed != 0 || kind == FilterKind::Dust),
                      "result counts selected changes separately from native Dust worker success");
                auto empty = std::make_shared<BinaryMask>(9, 9);
                auto unchanged = original;
                const auto before = unchanged.tiles;
                const auto no_write = apply_filter_region(unchanged, kind, settings, bounds, {}, {}, coverage(empty));
                check(no_write.modified() == (kind == FilterKind::Dust) && no_write.changed_pixels == 0 &&
                          unchanged.tiles == before,
                      "empty mask preserves backing while a completed Dust scan still reports success");
            }
}
void document_targets() {
    for (int depth : {32, 64}) {
        auto document = make_document(20, 20, depth, 100);
        auto& layer = document.layers[0];
        layer.common.x = 5;
        layer.common.y = 3;
        layer.planes[0].raster = source(depth, FilterKind::Contrast);
        layer.planes.push_back(layer.planes[0]);
        layer.planes[1].common.x = 100;
        layer.planes[1].common.y = -70;
        const auto original = document;
        auto mask = std::make_shared<BinaryMask>(9, 9);
        mask->set(4, 4);
        const auto gate = coverage(mask);
        const auto result =
            apply_filter_region(document, FilterKind::Contrast, ContrastSettings{24, 12}, Rect{8, 6, 3, 3}, {}, gate);
        check(result.modified() && result.changed_pixels == 2,
              "document selection reaches every eligible sibling in owner coordinates");
        for (const auto& plane : document.layers[0].planes)
            for (int y = 0; y < 9; ++y)
                for (int x = 0; x < 9; ++x)
                    check((plane.raster->pixel(x, y) != original.layers[0].planes[0].raster->pixel(x, y)) ==
                              (x == 4 && y == 4),
                          "child metadata origin does not offset selected writes");
        auto mismatch = original;
        mismatch.layers[0].planes[1].common.resolution = 200;
        mismatch.layers[0].planes[1].raster->resolution = 200;
        const auto before = encode_cel(mismatch);
        check(apply_filter_region(mismatch, FilterKind::Contrast, ContrastSettings{24, 12}, Rect{8, 6, 3, 3}, {}, gate)
                      .rejected() &&
                  encode_cel(mismatch) == before,
              "later mixed-DPI target rejection rolls back earlier selected target");
        mismatch = original;
        mismatch.layers[0].planes[1].raster = Raster(9, 9, 16, 100);
        const auto malformed = encode_cel(mismatch);
        check(apply_filter_region(mismatch, FilterKind::Contrast, ContrastSettings{24, 12}, Rect{8, 6, 3, 3})
                      .rejected() &&
                  encode_cel(mismatch) == malformed,
              "later unsupported target does not publish earlier edits");
        std::stop_source stop;
        stop.request_stop();
        auto cancelled = original;
        check(apply_filter_region(cancelled, FilterKind::Contrast, ContrastSettings{24, 12}, Rect{8, 6, 3, 3},
                                  stop.get_token())
                      .cancelled() &&
                  encode_cel(cancelled) == encode_cel(original),
              "cancelled selected document edit remains atomic");
    }
}
void native_ordering() {
    for (int depth : {32, 64}) {
        Raster histogram(2, 2, depth, 100);
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
                histogram.set_pixel(x, y, y == 0 ? Pixel::rgba8(10, 10, 10) : Pixel::rgba8(200, 200, 200));
        auto full = histogram;
        apply_filter(full, FilterKind::AutoContrast, std::monostate{});
        check(apply_filter_region(histogram, FilterKind::AutoContrast, std::monostate{}, Rect{0, 1, 1, 1}).modified() &&
                  histogram.pixel(0, 1) == full.pixel(0, 1) && histogram.pixel(0, 0) == Pixel::rgba8(10, 10, 10),
              "AutoContrast uses unselected extrema in the whole-source histogram");
        Raster impulse(5, 5, depth, 100);
        impulse.set_pixel(1, 2, Pixel::rgba8(200, 120, 60));
        auto blurred = impulse;
        check(apply_filter_region(blurred, FilterKind::BlurSoft, std::monostate{}, Rect{2, 2, 1, 1}).modified() &&
                  blurred.pixel(2, 2).a && blurred.pixel(1, 2) == impulse.pixel(1, 2),
              "unselected impulse contributes to selected convolution output");
        Raster dust(9, 9, depth, 100);
        dust.set_pixel(2, 4, Pixel::rgba8(100, 120, 140));
        auto edge = dust;
        DustSettings settings;
        settings.use_millimeters = false;
        settings.size_px = 1;
        check(apply_filter_region(edge, FilterKind::Dust, settings, Rect{2, 2, 5, 5}).modified() &&
                  edge.same_pixels(dust),
              "successful Dust retains complete components touching the work ROI edge");
        check(apply_filter_region(dust, FilterKind::Dust, settings, Rect{1, 1, 7, 7}).modified() && !dust.pixel(2, 4).a,
              "Dust removes a strictly interior component");
        Raster partial(9, 9, depth, 100);
        const auto red = Pixel::rgba8(200, 20, 30), blue = Pixel::rgba8(10, 20, 200);
        for (int y = 0; y < 9; ++y)
            for (int x = 0; x < 9; ++x)
                partial.set_pixel(x, y, blue);
        for (auto point : {std::pair{4, 4}, std::pair{3, 4}, std::pair{5, 4}, std::pair{4, 3}, std::pair{4, 5}})
            partial.set_pixel(point.first, point.second, red);
        auto center = std::make_shared<BinaryMask>(9, 9);
        center->set(4, 4);
        settings.mode = DustMode::ExactColor;
        settings.size_px = 5;
        check(apply_filter_region(partial, FilterKind::Dust, settings, Rect{1, 1, 7, 7}, {}, {}, coverage(center))
                      .modified() &&
                  partial.pixel(4, 4) == red,
              "successful Dust chooses neighbors after component mask cleanup, so excluded red arms remain neighbors");
        settings.mode = DustMode::Opaque;
        settings.size_px = 1;
        const auto oversized =
            apply_filter_region(partial, FilterKind::Dust, settings, Rect{1, 1, 7, 7}, {}, {}, coverage(center));
        check(oversized.modified() && oversized.changed_pixels == 0 && partial.pixel(4, 4) == red,
              "successful mask cleanup cannot turn an oversized full component into a removable speck");
        Raster latent(260, 2, depth, 100);
        latent.set_pixel(258, 0, {1234, 2345, 3456, 0});
        latent.set_pixel(1, 0, Pixel::rgba8(80, 90, 100));
        const auto outside = latent.tiles.at({1, 0});
        check(
            apply_filter_region(latent, FilterKind::Contrast, ContrastSettings{24, 12}, Rect{0, 0, 3, 2}).modified() &&
                latent.tiles.at({1, 0}) == outside,
            "selected merge retains physical transparent backing outside selection");
    }
}
}  // namespace
int main() {
    try {
        matrix();
        document_targets();
        native_ordering();
        std::cout << checks << " filter selection checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
