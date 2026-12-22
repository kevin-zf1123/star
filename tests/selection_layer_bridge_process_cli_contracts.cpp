#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document.hpp"
#include <iostream>
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
std::filesystem::path path(const std::string& s) {
    return test_cli::path(s);
}
struct Run {
    int code{};
    std::string out, error;
};
Run run(const std::string& executable, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(executable, args);
    return {p.code, p.out, p.error};
}
void success(const std::string& exe, const std::string& in, const std::string& out, const test_cli::Arguments& options,
             int which) {
    const auto before = read_file(path(in));
    const auto result = run(exe, test_cli::Arguments{in, out, "selection-to-layer"} + options);
    if (result.code)
        throw std::runtime_error(result.error);
    check(result.error.empty(), "successful actual CLI has no diagnostic");
    const auto json = nlohmann::json::parse(result.out);
    check(json.is_object(), "actual CLI returns one JSON object");
    const auto o = json;
    check(o.at("operation").get<std::string>() == "selection-to-layer" && o.at("performed").get<bool>() &&
              o.at("history_recorded").get<bool>() && o.at("layers").get<int>() == 2 && o.at("index").get<int>() == 1,
          "actual result records one appended selection layer");
    const auto data = decode_cel(read_file(path(out)));
    const auto& l = data.layers.back();
    const auto& r = *l.planes[0].raster;
    check(data.layers.size() == 2 && data.current_layer == 1 && l.family == 0x10008000 && r.width == 257 &&
              r.height == 257 && r.depth == 1 && l.common.opacity == 50,
          "actual CEL/DGA contains canonical selection layer");
    check(data.dga == out.ends_with(".dga") &&
              data.layers[0].planes[0].raster->pixel(120, 100) == Pixel::rgba8(200, 30, 70) &&
              read_file(path(in)) == before,
          "CLI preserves source artwork/input and honors output native format");
    if (which == 0)
        check(r.tiles.size() == 2 && r.tiles.at({0, 0})->at(8191) == 1 && r.tiles.at({1, 0})->at(8160) == 0x80 &&
                  !r.tiles.contains({0, 1}),
              "actual rectangle CLI retains native last-row bits without terminal tile");
    else if (which == 1)
        check(r.tiles.size() == 4 && r.pixel(256, 256).a == 65535 && r.tiles.at({1, 1})->at(0) == 0x80 &&
                  r.tiles.at({1, 1})->at(1) == 0,
              "actual selection-all CLI clips physical edge padding");
    else
        check(r.tiles.empty(), "off-carrier active rectangle still exports empty layer/history");
}
void rejected(const std::string& exe, const std::string& in, const std::string& out,
              const test_cli::Arguments& options) {
    const auto before = read_file(path(in));
    const Bytes sentinel{1, 9, 2, 6};
    write_file_atomic(path(out), sentinel);
    const auto r = run(exe, test_cli::Arguments{in, out, "selection-to-layer"} + options);
    check(r.code != 0 && !r.error.empty(), "invalid actual selection export reports an error");
    check(read_file(path(out)) == sentinel && read_file(path(in)) == before,
          "invalid CLI preserves existing output and source bytes");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "actual process executable supplied");
        test_cli::TemporaryDirectory tmp;
        const auto input = tmp.file("input.cel");
        auto data = make_document(257, 257);
        data.layers[0].planes[0].raster->set_pixel(120, 100, Pixel::rgba8(200, 30, 70));
        data.current_layer = -1;
        data.layers[0].current_plane = -1;
        write_file_atomic(path(input), encode_cel(data));
        const auto output = tmp.file("output.cel");
        const auto exe = test_cli::executable(argv[1]);
        success(exe, input, output, {"--selection", "255", "255", "2", "1"}, 0);
        success(exe, input, tmp.file("all.dga"), {"--selection-all"}, 1);
        success(exe, input, output, {"--selection", "300", "300", "1", "1"}, 2);
        rejected(exe, input, output, {});
        rejected(exe, input, output, {"--selection-all", "--selection", "1", "1", "1", "1"});
        rejected(exe, input, output, {"--selection-all", "--layer", "0"});
        rejected(exe, input, output, {"--selection", "1", "1", "0", "1"});
        rejected(exe, input, tmp.file("wrong.png"), {"--selection-all"});
        std::cout << checks << " selection layer bridge CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
