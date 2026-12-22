#include "retas/document.hpp"
#include <iostream>
template <typename Char> int inspect(int argc, Char** argv) {
    if ((argc != 2 && argc != 4) ||
        (argc == 4 && std::filesystem::path(argv[2]) != "--canonical" && std::filesystem::path(argv[2]) != "--exact")) {
        std::cerr << "Usage: paintman_inspect <file.cel> [--canonical output.cel | --exact output.cel]\n";
        return 2;
    }
    try {
        auto bytes = retas::read_file(std::filesystem::path(argv[1]));
        auto d = retas::decode_cel(bytes);
        std::size_t planes = 0, rasters = 0, tiles = 0;
        for (const auto& l : d.layers)
            for (const auto& p : l.planes) {
                ++planes;
                if (p.raster) {
                    ++rasters;
                    tiles += p.raster->tiles.size();
                }
            }
        std::cout << "{\"width\":" << d.base.width() << ",\"height\":" << d.base.height()
                  << ",\"layers\":" << d.layers.size() << ",\"planes\":" << planes << ",\"raster_planes\":" << rasters
                  << ",\"tiles\":" << tiles << ",\"layer_details\":[";
        for (std::size_t i = 0; i < d.layers.size(); ++i) {
            const auto& layer = d.layers[i];
            if (i)
                std::cout << ',';
            std::cout << "{\"family\":" << layer.family << ",\"opacity\":" << layer.common.opacity
                      << ",\"visible\":" << layer.common.flags[1] << ",\"current_plane\":" << layer.current_plane
                      << ",\"planes\":[";
            for (std::size_t j = 0; j < layer.planes.size(); ++j) {
                const auto& plane = layer.planes[j];
                if (j)
                    std::cout << ',';
                std::cout << "{\"family\":" << plane.family << ",\"depth\":" << plane.common.depth
                          << ",\"opacity\":" << plane.common.opacity
                          << ",\"opacity_mode\":" << plane.common.opacity_mode
                          << ",\"visible\":" << plane.common.flags[1]
                          << ",\"tiles\":" << (plane.raster ? plane.raster->tiles.size() : 0) << '}';
            }
            std::cout << "]}";
        }
        std::cout << "]}\n";
        if (argc == 4) {
            auto policy = std::filesystem::path(argv[2]) == "--exact" ? retas::SavePolicy::ExactRaw
                                                                      : retas::SavePolicy::LegacyCanonical;
            retas::write_file_atomic(std::filesystem::path(argv[3]), retas::encode_cel(d, policy, true));
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    return inspect(argc, argv);
}
#else
int main(int argc, char** argv) {
    return inspect(argc, argv);
}
#endif
