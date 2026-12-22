#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <iostream>
using namespace retas;
namespace {
int checks{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
}
nlohmann::json run(const std::string& executable, const std::filesystem::path& source,
                   const std::filesystem::path& destination, const std::string& operation,
                   const test_cli::Arguments& extra = {}, bool success = true) {
    test_cli::Arguments args{std::string(source.string()), std::string(destination.string()), operation};
    args += extra;
    const auto p = test_cli::invoke(executable, args);
    if ((p.code == 0) != success)
        throw std::runtime_error(p.error);
    check(true, "geometry CLI expected status");
    if (!success)
        return {};
    const auto j = nlohmann::json::parse(p.out);
    check(j.is_object(), "geometry CLI returnsJSON");
    return j;
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc != 2)
            throw std::invalid_argument("Need process executable");
        test_cli::TemporaryDirectory dir;
        const std::filesystem::path root = dir.path(), input = root / "in.cel", output = root / "out.dga";
        const std::array<std::string, 4> native{"CEL_MIRRER_HORZ", "CEL_MIRRER_VERT", "CEL_ROTATE_LEFT",
                                                "CEL_ROTATE_RIGHT"};
        for (int depth : {1, 2, 8, 16, 24, 32, 64})
            for (int kind = 0; kind < 4; ++kind) {
                auto d = make_document(3, 2, depth);
                auto& r = *d.layers[0].planes[0].raster;
                std::array<std::uint64_t, 6> values{};
                for (int y = 0; y < 2; ++y)
                    for (int x = 0; x < 3; ++x) {
                        const int i = y * 3 + x;
                        values[i] = depth == 1    ? i % 2
                                    : depth == 2  ? (i + 1) % 4
                                    : depth == 8  ? 20 + i
                                    : depth == 16 ? 0xff00 + 10 + i
                                    : depth == 24 ? 0x123400 + i
                                    : depth == 32 ? 0xff123400 + i
                                                  : 0xffff123456780001ull + i;
                        selection_detail::store_raw_pixel(r, x, y, values[i]);
                    }
                // A hidden second root participates; current target validity does not
                // select which roots the public page command transforms.
                d.layers.push_back(d.layers[0]);
                d.layers[1].common.flags[1] = 0;
                d.layers[1].common.x = -1;
                const auto original = encode_cel(d);
                write_file_atomic(input, original);
                auto result = run(test_cli::executable(argv[1]), input, output, native[kind]);
                const auto saved = decode_cel(read_file(output));
                check(saved.dga && saved.layers.size() == 2 && saved.base.width() == (kind >= 2 ? 2 : 3) &&
                          saved.base.height() == (kind >= 2 ? 3 : 2) && result["history_recorded"].get<bool>(),
                      "native public page alias updates complete DGA and history");
                for (int layer = 0; layer < 2; ++layer)
                    for (int y = 0; y < 2; ++y)
                        for (int x = 0; x < 3; ++x) {
                            const int dx = kind == 0   ? 2 - x
                                           : kind == 2 ? y
                                           : kind == 3 ? 1 - y
                                                       : x,
                                      dy = kind == 1   ? 1 - y
                                           : kind == 2 ? 2 - x
                                           : kind == 3 ? x
                                                       : y;
                            const auto value = values[y * 3 + x];
                            check(selection_detail::raw_pixel(*saved.layers[layer].planes[0].raster, dx, dy) ==
                                      (depth == 2 && value == 1 ? 0 : value),
                                  "all-root pixel permutation preserves native raw channel depth");
                        }
                check(read_file(input) == original && !saved.layers[1].common.flags[1],
                      "public command preserves source and hidden flag");
            }
        auto d = make_document(3, 2);
        d.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
        write_file_atomic(input, encode_cel(d));
        for (const auto& alias :
             std::array<std::string, 8>{"mirror-horizontal", "mirror-vertical", "rotate-left", "rotate-right",
                                        "MIRROR_H", "MIRROR_V", "ROTATE_LEFT", "ROTATE_RIGHT"})
            check(run(test_cli::executable(argv[1]), input, output, alias)["operation"].get<std::string>() == alias,
                  "friendly and compatibility aliases preserve reported identity");
        d.current_layer = -1;
        d.layers[0].current_plane = -1;
        write_file_atomic(input, encode_cel(d));
        run(test_cli::executable(argv[1]), input, output, "CEL_ROTATE_RIGHT");
        const auto no_current = decode_cel(read_file(output));
        check(no_current.current_layer == -1 && no_current.layers[0].current_plane == -1 &&
                  no_current.base.width() == 2,
              "whole-page command works without current layer or plane");
        const auto old = read_file(output);
        run(test_cli::executable(argv[1]), input, output, "rotate-right", {"--layer", "0"}, false);
        check(read_file(output) == old, "whole-page command rejects target-specific flags before output replacement");
        d.layers.push_back(d.layers[0]);
        d.layers.back().planes[0].family = 0xdead0001;
        d.layers.back().planes[0].opaque = true;
        d.layers.back().planes[0].opaque_record = Bytes{0xab, 0xcd};
        write_file_atomic(input, encode_cel(d));
        check(decode_cel(read_file(input)).layers.back().planes[0].opaque, "late opaque fixture has valid CEL framing");
        run(test_cli::executable(argv[1]), input, output, "CEL_ROTATE_LEFT", {}, false);
        check(read_file(output) == old, "unsupported later root preserves existing output");
        std::cout << checks << " public page geometry CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Page geometry CLI after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
