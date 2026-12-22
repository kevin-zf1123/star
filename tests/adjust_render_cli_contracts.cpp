#include "command_support.hpp"
#include "retas/layer_plane.hpp"
#include "retas/png.hpp"
#include <iostream>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
std::filesystem::path path(const std::string& value) {
    return test_cli::path(value);
}
int run(const std::string& executable, const test_cli::Arguments& args) {
    const auto process = test_cli::invoke(executable, args);
    return process.code;
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "real CLI executable argument");
        test_cli::TemporaryDirectory directory;
        const auto input = directory.file(std::string("调整.cel")), output = directory.file(std::string("输出.png"));
        auto data = make_document(2, 1, 64);
        data.layers[0].planes[0].raster->set_pixel(0, 0, {0x6400, 0x3cff, 0x14ab, 65535});
        LayerCreateOptions options;
        options.family = 0x40000200;
        auto adjustment = make_layer(data.base, options);
        AdjustParameters parameters;
        parameters.kind = FilterKind::Level;
        LevelSettings level;
        level.channels[1].output_low = 255;
        level.channels[1].output_high = 0;
        parameters.settings = level;
        adjustment.planes[0].specific = encode_adjust_parameters(parameters);
        data.layers.push_back(adjustment);
        const auto bytes = encode_cel(data);
        write_file_atomic(path(input), bytes);
        for (bool word : {false, true}) {
            test_cli::Arguments args{input, output, "render"};
            if (word)
                args << "--png16";
            check(run(test_cli::executable(argv[1]), args) == 0, "real CLI renders Adjust CEL");
            Raster expected(2, 1, word ? 64 : 32, data.base.dpi);
            expected.set_pixel(0, 0, Pixel::rgba8(155, 60, 20));
            expected.set_pixel(1, 0, Pixel::rgba8(0, 255, 255, 0));
            check(read_file(path(output)) == encode_png(expected, {PngFilter::None, word}),
                  "actual PNG8/PNG16 matches independently specified mapped pixel and transparent neighbor");
            check(read_file(path(input)) == bytes, "render preserves all original source bytes");
        }
        for (int count : {5, 10}) {
            auto loaded = make_document(2, 1, 64);
            const auto sample = count == 5 ? Pixel::rgba8(12, 96, 128) : Pixel::rgba8(7, 96, 248);
            loaded.active_plane()->raster->set_pixel(0, 0,
                                                     {std::uint16_t((sample.r >> 8) * 256 + 17),
                                                      std::uint16_t((sample.g >> 8) * 256 + 53),
                                                      std::uint16_t((sample.b >> 8) * 256 + 99), 65535});
            ToneCurveSettings tone;
            tone.interpolation = 1;
            const std::vector<ToneCurvePoint> points =
                count == 5 ? std::vector<ToneCurvePoint>{{12, 18}, {48, 220}, {106, 35}, {190, 238}, {244, 61}}
                           : std::vector<ToneCurvePoint>{{7, 230},  {24, 15},   {43, 210}, {67, 40},   {93, 190},
                                                         {121, 20}, {151, 225}, {180, 55}, {216, 205}, {249, 12}};
            for (int c = 1; c < 4; ++c)
                tone.curves[c].points = points;
            AdjustParameters curve;
            curve.kind = FilterKind::ToneCurve;
            curve.settings = tone;
            auto layer = make_layer(loaded.base, options);
            layer.planes[0].specific = encode_adjust_parameters(curve);
            loaded.layers.push_back(layer);
            const auto original = encode_cel(loaded);
            write_file_atomic(path(input), original);
            for (bool word : {false, true}) {
                test_cli::Arguments args{input, output, "render"};
                if (word)
                    args << "--png16";
                check(run(test_cli::executable(argv[1]), args) == 0,
                      "real headless CLI renders loaded5/10-point Bezier at both output precisions");
                Raster expected(2, 1, word ? 64 : 32, loaded.base.dpi);
                expected.set_pixel(0, 0, count == 5 ? Pixel::rgba8(20, 130, 135) : Pixel::rgba8(224, 117, 15));
                const int tail = count == 5 ? 61 : 12;
                expected.set_pixel(1, 0, Pixel::rgba8(tail, tail, tail, 0));
                check(read_file(path(output)) == encode_png(expected, {PngFilter::None, word}),
                      "loaded Bezier PNG8/PNG16 matches independent pixels including mapped transparent white");
                check(read_file(path(input)) == original, "loaded Bezier rendering preserves original CEL bytes");
            }
        }
        const auto prior = read_file(path(output));
        Writer unsupported;
        unsupported.u32(0x100);
        unsupported.section({});
        data.layers[1].planes[0].specific = unsupported.data;
        write_file_atomic(path(input), encode_cel(data));
        check(run(test_cli::executable(argv[1]), {input, output, "render"}) != 0 && read_file(path(output)) == prior,
              "unsafe active helper rejects without replacing prior PNG");
        std::cout << checks << " Adjust CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
