#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include <iostream>
using namespace retas;
int main() {
    try {
        if (text_font_backend_available())
            throw std::runtime_error("disabled capability required");
        auto d = make_document(8, 6, 32, 144);
        auto& l = d.layers[0];
        l.family = 0x40000800;
        auto& p = l.planes[0];
        p.family = 0x40000004;
        p.raster.reset();
        TextParameters t;
        t.text = ascii("cached");
        p.specific = encode_text_parameters(t);
        Raster r(8, 6, 32, 144);
        r.set_pixel(2, 3, Pixel::rgba8(17, 34, 51));
        p.runtime_text_cache = std::make_shared<const TextRasterCache>(
            TextRasterCache{p.specific, p.common.width, p.common.height, p.common.resolution, std::move(r)});
        if (prepare_light_table_source(d).pixel(2, 3) != Pixel::rgba8(17, 34, 51))
            throw std::runtime_error("legacy source requires no optional font producer");
        int rejected{};
        for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
            try {
                if (quality == LightTableVectorQuality::Normal1)
                    prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform);
                else
                    prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, quality,
                                               {});
            } catch (const std::runtime_error& e) {
                if (std::string(e.what()).find("unavailable") != std::string::npos) {
                    ++rejected;
                    continue;
                }
                throw;
            }
            throw std::runtime_error("platform fonts must reject an unavailable producer in either vector quality");
        }
        if (rejected == 2) {
            std::cout << "4 Text LightTable unavailable checks passed\n";
            return 0;
        }
        throw std::runtime_error("missing unavailable source rejection");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
