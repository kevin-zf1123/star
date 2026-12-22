#include "support.hpp"
#include "display.hpp"
#include "display_source.hpp"
#include "retas/studio/project.hpp"
#include <iostream>
#include <cmath>
#include <zlib.h>
#include <nlohmann/json.hpp>

using namespace retas;
using namespace retas::studio;

int main() {
    try {
        auto red = color_coordinates(ColorModel::Lab, 0xff0000);
        require(std::round(red[0]) == 54 && std::round(red[1]) == 81 && std::round(red[2]) == 70, "D50 Lab red");
        require(color_coordinates(ColorModel::CMYK, 0) == Channels{0, 0, 0, 100}, "black ink");
        require(color_coordinates(ColorModel::HSV, 0x888888, 153)[0] == 153, "hue retained without chroma");
        for (auto m : {ColorModel::HSV, ColorModel::HSL, ColorModel::RGB, ColorModel::Lab, ColorModel::CMYK}) {
            for (unsigned r = 0; r < 256; r += 15)
                for (unsigned g = 0; g < 256; g += 15)
                    for (unsigned b = 0; b < 256; b += 15) {
                        auto c = r << 16 | g << 8 | b;
                        require(color_rgb(m, color_coordinates(m, c)) == c, "RGB color changed during round trip");
                    }
        }
        bool clipped = false;
        color_rgb(ColorModel::Lab, {64, 127, -128}, &clipped);
        require(clipped, "color outside sRGB");
        refused([] { inspect_icc(ICC{1, 2, 3}); }, "truncated ICC data");
        Temporary tmp;
        auto base = tmp.path / "A1.dga";
        auto p = Project::create(360, 192, 144, 1, true);
        p.save(p.active_id(), base);
        auto original = read_file(base);
        auto loaded = Project::open(base);
        auto metadata = loaded.metadata().path();
        ColorProfile config;
        config.compensate_black = false;
        config.intent = RenderingIntent::Perceptual;
#ifdef __APPLE__
        auto srgb = stock_profile(StockProfile::SRGB), p3 = stock_profile(StockProfile::DisplayP3),
             press = stock_profile(StockProfile::GenericCMYK);
        std::cout << icc_name(srgb) << " / " << icc_name(p3) << " / " << icc_name(press) << '\n';
        require(inspect_icc(srgb) == ProfileSpace::RGB && inspect_icc(press) == ProfileSpace::CMYK,
                "RGB and CMYK profiles");
        auto corrupt = srgb;
        corrupt[36] = 0;
        refused([&] { inspect_icc(corrupt); }, "ICC signature");
        config.working = press;
        refused([&] { validate_profile(config); }, "CMYK working space for RGB data");
        config.working = srgb;
        DisplayColors view;
        view.reset(config, p3);
        std::vector<std::uint8_t> pixels{255, 0, 0, 255, 64, 124, 223, 81};
        auto shown = view.convert(pixels);
        require(shown.size() == 8 && shown[3] == 255 && shown[7] == 81 && shown[0] < 255 && shown[1] > 0 &&
                    shown[2] > 0,
                "sRGB to Display P3 with alpha");
        auto lab = view.coordinates(ColorModel::Lab, 0xff0000, 0);
        auto rgb = view.rgb(ColorModel::Lab, lab);
        std::cout << "Lab from ColorSync = " << lab[0] << ", " << lab[1] << ", " << lab[2] << " back to " << std::hex
                  << rgb << std::dec << '\n';
        for (auto color : {0x000000u, 0x808080u, 0xffffffu, 0x00ff00u, 0x0000ffu}) {
            auto actual = view.coordinates(ColorModel::Lab, color, 0),
                 expected = color_coordinates(ColorModel::Lab, color);
            for (int c = 0; c < 3; ++c)
                require(std::round(actual[c]) == std::round(expected[c]), "shown Lab channel differs from sRGB to D50");
            std::cout << std::hex << color << std::dec << " ColorSync L*a*b* = " << actual[0] << ", " << actual[1]
                      << ", " << actual[2] << " sRGB = " << expected[0] << ", " << expected[1] << ", " << expected[2]
                      << '\n';
        }
        require(std::round(lab[0]) == 54 && std::round(lab[1]) == 81 && std::round(lab[2]) == 70, "profiled D50 red");
        config.proof = press;
        view.reset(config, p3);
        auto unproofed = view.convert(pixels);
        require(unproofed == shown && view.profiled_cmyk(), "assign proof without activating");
        const auto ink = view.coordinates(ColorModel::CMYK, 0xff0000, 0);
        std::cout << "CMYK from ColorSync = " << ink[0] << ", " << ink[1] << ", " << ink[2] << ", " << ink[3] << '\n';
        require(ink[1] > ink[0] && ink[2] > ink[0], "CMYK sliders use proof ICC");
        config.preview = true;
        view.reset(config, p3);
        auto proof = view.convert(pixels);
        require(proof != shown && proof[3] == 255 && proof[7] == 81, "soft proof changed colors but retained alpha");
        require(view.convert(pixels, true) == shown, "proof applied to window controls");
        namespace ui = spiderui;
        auto source = std::make_shared<ui::Image>(2, 1);
        source->rgba = pixels;
        source->color_space = 1;
        ui::Frame frame;
        frame.viewport = {0, 0, 2, 1};
        ui::Painter painter(frame, frame.viewport);
        painter.image(frame.viewport, source);
        painter.transformed_image(frame.viewport, source, {}, {1, 1, 1, 1}, ui::Sampling::Linear, gallery_source);
        painter.image(frame.viewport, source);
        painter.box(frame.viewport, ui::Color{pixels[0] / 255.f, pixels[1] / 255.f, pixels[2] / 255.f, 1}, 0, {}, 0, 1);
        view.present(frame);
        require(frame.draws[1].color_space == gallery_source && frame.draws[1].image->rgba == shown &&
                    frame.draws[1].image != frame.draws[0].image,
                "image proof leaked into gallery");
        auto swatch = frame.draws.back().fill;
        // Compare the same sample dimensions. ColorSync may dither the
        // last bit differently between a strip and a single pixel.
        auto well = view.convert(std::span(pixels).first(4));
        require(std::lround(swatch.r * 255) == well[0] && std::lround(swatch.g * 255) == well[1] &&
                    std::lround(swatch.b * 255) == well[2] && std::abs(int(well[0]) - proof[0]) <= 1 &&
                    std::abs(int(well[1]) - proof[1]) <= 1 && std::abs(int(well[2]) - proof[2]) <= 1,
                "drawing swatch missed color proof");
        frame.draws.pop_back();
        require(frame.draws.front().image == frame.draws.back().image && frame.draws[0].image->rgba == proof &&
                    source->rgba == pixels,
                "managed surface identity or source modification");
        // The same immutable source can be shown by two projects under
        // separate soft-proof settings, even in a single native window.
        DisplayColors second;
        config.preview = false;
        second.reset(config, p3);
        config.preview = true;
        frame.draws.clear();
        frame.damage = {frame.viewport};
        painter.image(frame.viewport, source);
        painter.transformed_image(frame.viewport, source, {}, {1, 1, 1, 1}, ui::Sampling::Linear, 91);
        view.present(frame, [&](auto id) -> DisplayColors& {
            require(id == 91, "wrong project used to color a passive canvas");
            return second;
        });
        require(frame.draws[0].image->rgba == proof && frame.draws[1].image->rgba == shown &&
                    frame.draws[0].image != frame.draws[1].image && source->rgba == pixels,
                "mixed working spaces shared a converted texture");
        std::weak_ptr<const ui::Image> projected = frame.draws.front().image;
        frame.draws.clear();
        frame.damage = {{0, 0, 1, 1}};
        view.present(frame);
        require(!projected.expired(), "partial paint dropped a live non-damaged texture");
        frame.damage = {frame.viewport};
        view.present(frame);
        require(projected.expired() && source->rgba == pixels, "detached display copy kept alive by the film cache");
        DisplayColors unmanaged;
        painter.transformed_image(frame.viewport, source, {}, {1, 1, 1, 1}, ui::Sampling::Linear, 91);
        unmanaged.present(frame, [&](auto) -> DisplayColors& { return second; });
        require(frame.draws[0].image->rgba == shown, "unprofiled main canvas disabled passive color management");
        auto film = std::make_shared<ui::Image>(320, 256);
        film->color_space = 1;
        frame.draws.clear();
        painter.image(frame.viewport, film);
        painter.image(frame.viewport, film);
        view.present(frame, {}, true);
        auto cube = frame.draws[0].color_cube;
        require(cube && frame.draws[1].color_cube == cube && frame.draws[0].image == film,
                "playback did not reuse its working and proof profiles");
        auto size = cube->width / 8;
        require(size > 1 && 255 % (size - 1) == 0, "display LUT endpoints");
        auto step = 255 / (size - 1);
        for (unsigned b : {0u, 7u, 8u, size - 1})
            for (unsigned g : {0u, size - 1})
                for (unsigned r : {0u, 12u, size - 1}) {
                    std::array<std::uint8_t, 4> value{std::uint8_t(step * r), std::uint8_t(step * g),
                                                      std::uint8_t(step * b), 255};
                    auto exact = view.convert(value);
                    auto k = 4 * ((b / 8 * size + g) * cube->width + b % 8 * size + r);
                    for (unsigned c = 0; c < 3; ++c)
                        require(std::abs(int(cube->rgba.at(k + c)) - int(exact[c])) <= 1,
                                "playback proof differs from color profile");
                }
        config.preview = false;
        view.reset(config, p3);
        frame.draws.clear();
        painter.image(frame.viewport, film);
        view.present(frame, {}, true);
        require(frame.draws[0].color_cube && frame.draws[0].color_cube != cube,
                "proof profile change kept old movie LUT");
        config.preview = true;
#endif
        loaded.save_profile(metadata, config);
        require(read_file(base) == original, "profile assignment modified native DGA");
        auto reopened = Project::open(base);
        require(reopened.metadata().color() == config && reopened.metadata().error().empty(),
                "embedded ICC data across reopen");
#ifdef __APPLE__
        auto png = tmp.path / "profiled.png";
        reopened.export_png(reopened.active_id(), png).get();
        auto bytes = read_file(png);
        Reader pull(bytes);
        pull.take(8);
        bool tagged = false;
        while (pull.remaining()) {
            auto size = pull.u32();
            auto type = pull.u32();
            auto value = pull.take(size);
            pull.u32();
            if (type != 0x69434350u)
                continue;
            const auto off = std::size_t(std::ranges::find(value, 0) - value.begin()) + 2;
            require(off < value.size() && value[off - 1] == 0, "compressed ICC chunk");
            ICC result(config.working.size());
            uLongf count = result.size();
            require(uncompress(result.data(), &count, value.data() + off, uLong(value.size() - off)) == Z_OK &&
                        count == result.size() && result == config.working,
                    "PNG must carry the working ICC only");
            tagged = true;
        }
        require(tagged, "missing working ICC in PNG");
#endif
        auto old = read_file(metadata);
        auto root = nlohmann::ordered_json::from_msgpack(old);
        root["other"] = "keep";
        write_file_atomic(metadata, nlohmann::ordered_json::to_msgpack(root));
        refused([&] { loaded.save_profile(metadata, {}); }, "silent overwrite after external edit");
        reopened = Project::open(base);
        reopened.save_profile(metadata, {});
        require(nlohmann::ordered_json::from_msgpack(read_file(metadata)).at("other") == "keep",
                "unrelated metadata overwritten");
        write_file_atomic(metadata, ascii("bad"));
        reopened = Project::open(base);
        require(!reopened.metadata().error().empty() && reopened.editable(), "corrupt profile blocks editing");
        refused([&] { reopened.save_profile(metadata, {}); }, "overwriting unreadable metadata");
        std::cout << "Color models, preview and project metadata passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
