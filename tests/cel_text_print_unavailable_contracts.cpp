#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include <iostream>
using namespace retas;
int main() {
    try {
        if (text_font_backend_available())
            throw std::runtime_error("disabled font capability is required");
        auto d = make_document(8, 6, 32, 144);
        auto& owner = d.layers[0];
        owner.family = 0x40000800;
        auto& plane = owner.planes[0];
        plane.family = 0x40000004;
        plane.raster.reset();
        TextParameters p;
        p.text = ascii("UI cache");
        plane.specific = encode_text_parameters(p);
        Raster raster(8, 6, 32, 144);
        raster.set_pixel(2, 3, Pixel::rgba8(17, 34, 51));
        plane.runtime_text_cache = std::make_shared<const TextRasterCache>(TextRasterCache{
            plane.specific, plane.common.width, plane.common.height, plane.common.resolution, std::move(raster)});
        if (!text_raster_cache(owner, plane, 144))
            throw std::runtime_error("legacy UI cache fixture must be valid");
        bool unavailable = false;
        try {
            render_cel_text_print_image(d, CelPrintTextFonts::Platform, CelPrintPlaneMode::Color, {});
        } catch (const std::runtime_error& e) {
            unavailable = std::string_view(e.what()).find("unavailable") != std::string_view::npos;
        }
        if (!unavailable)
            throw std::runtime_error("A visible Text plane requires an available font backend");
        auto general = make_document(8, 6);
        general.layers[0].planes[0].common.opacity_mode = 4;
        general.layers[0].planes[0].raster->set_pixel(2, 3, Pixel::rgba8(255, 0, 0, 64));
        const auto gray =
            render_cel_text_print_image(general, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {});
        if (!gray || gray->pixel(2, 3) != Pixel::rgba8(64, 64, 64))
            throw std::runtime_error("explicit General LAYP core needs no font capability");
        for (auto root : {0x22100000u, 0x24400000u, 0x20000200u})
            for (int depth : {32, 64}) {
                const auto vector =
                    decode_cel(retas_test::vector_stored_line_fixture(depth, 0, false, false, true, root));
                const auto expected = root == 0x20000200u ? Pixel::rgba8(0, 0, 255) : Pixel::rgba8(255, 255, 255);
                const auto core =
                    render_cel_text_print_image(vector, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {});
                if (!core || core->pixel(16, 8) != expected)
                    throw std::runtime_error("explicit Line/Temp LAYP core needs no font capability");
            }
        for (auto root : {0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u})
            for (int depth : {32, 64}) {
                const auto vector = decode_cel(root == 0x40004000u   ? retas_test::vector_ruler_render_fixture(depth)
                                               : root == 0x40002000u ? retas_test::vector_shape_render_fixture(depth)
                                                                     : retas_test::vector_paint_fixture(depth, root));
                const auto core =
                    render_cel_text_print_image(vector, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {});
                if (!core || core->pixel(16, 16) != Pixel::rgba8(255, 255, 255))
                    throw std::runtime_error("explicit non-mode4 vector LAYP core needs no font capability");
            }
        for (auto family : {0x40000800u, 0x48040800u}) {
            auto filtered = general;
            auto child = d.layers[0];
            child.family = family;
            filtered.layers.push_back(child);
            const std::array excluded{family};
            for (auto mode : {CelPrintPlaneMode::Color, CelPrintPlaneMode::LayerPalette}) {
                const auto expected =
                    mode == CelPrintPlaneMode::Color ? Pixel::rgba8(255, 191, 191) : Pixel::rgba8(64, 64, 64);
                const auto core = render_cel_text_print_image(filtered, CelPrintTextFonts::None, mode, excluded, {});
                if (!core || core->pixel(2, 3) != expected)
                    throw std::runtime_error("excluded nonempty Text must not require disabled font producer");
            }
        }
        std::cout << "CEL Text print unavailable checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
