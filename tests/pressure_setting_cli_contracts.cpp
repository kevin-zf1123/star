#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/pressure_setting.hpp"
#include "retas/document.hpp"
#include <iostream>
namespace {
using namespace retas;
int checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
std::filesystem::path native(const std::string& path) {
    const auto b = path;
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(b.data()), std::size_t(b.size())));
}
struct Run {
    int code;
    std::string out, error;
};
Run run(const std::string& exe, const std::string& in, const std::string& out, const test_cli::Arguments& args = {}) {
    const auto p = test_cli::invoke(exe, test_cli::Arguments{in, out, "pressure-setting"} + args);
    return {p.code, p.out, p.error};
}
nlohmann::json success(const std::string& exe, const std::string& in, const std::string& out,
                       const test_cli::Arguments& args = {}) {
    auto r = run(exe, in, out, args);
    if (r.code)
        throw std::runtime_error(r.error);
    check(r.error.empty(), "pressure CLI has no diagnostics on success");
    const auto json = nlohmann::json::parse(r.out);
    check(json.is_object() && json["operation"].get<std::string>() == "pressure-setting",
          "pressure CLI returns its actual operation");
    return json;
}
void rejected(const std::string& exe, const std::string& in, const std::string& out, const test_cli::Arguments& args) {
    const auto before = read_file(native(out));
    const auto r = run(exe, in, out, args);
    check(r.code != 0 && !r.error.empty() && read_file(native(out)) == before,
          "rejected pressure CLI preserves existing output");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "CLI test receives process path");
        const auto exe = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temp;
        const auto file = temp.file("pressure.bin"), out = temp.file("output.bin"), pff = temp.file("raw.pff"),
                   root = temp.file("native-圧力");
        auto json = success(exe, "-", file);
        check(read_file(native(file)) == encode_pressure_setting(PressureSetting{}) && json["count"].get<int>() == 2,
              "CLI creates native identity pressure file");
        json = success(exe, file, "-", {"--sample", "0", "--sample", "0.5", "--sample", "1", "--dump-table"});
        const auto samples = json["samples"];
        check(samples.size() == 3 && samples[0].get<double>() == 0 && samples[1].get<double>() == 127.0 / 255 &&
                  samples[2].get<double>() == 1 && json["table"].size() == 256,
              "CLI consumes table with native quantization");
        json = success(exe, file, "-", {"--input-source", "mouse", "--sample", "-1", "--sample", "2"});
        check(json["samples"][0].get<double>() == 1 && json["samples"][1].get<double>() == 1,
              "CLI mouse bypass is explicit");
        PressureSetting raw;
        raw.count = -17;
        raw.points[2] = {INT32_MIN, INT32_MAX};
        for (unsigned i = 0; i < 256; ++i)
            raw.table[i] = std::uint8_t(255 - i);
        auto bytes = encode_pressure_setting(raw);
        bytes.push_back(0xee);
        write_file_atomic(native(file), bytes);
        json = success(exe, file, out, {"--sample", "0.5"});
        check(read_file(native(out)) == encode_pressure_setting(raw) && read_file(native(file)) == bytes &&
                  json["samples"][0].get<double>() == 128.0 / 255,
              "CLI import/export preserves raw count, inactive slots and custom LUT without rebuild");
        rejected(exe, file, out, {"--rebuild"});
        const test_cli::Arguments points{"--point", "100", "0", "--point", "200", "255"};
        success(exe, file, out, points);
        const auto edited = decode_pressure_setting(read_file(native(out)));
        check(edited.count == 2 && edited.points[2] == raw.points[2] && edited.table[100] == 2 &&
                  edited.table[150] == 129,
              "CLI point editing rebuilds native slope bug while preserving inactive slots");
        success(exe, out, pff, {"--output-kind", "pff"});
        auto records = decode_preference_archive(read_file(native(pff)));
        check(records.size() == 3 && records[1].label == ascii("CtrlPoint%d1") &&
                  records[1].payload == Bytes{0, 0, 0, 100, 0, 0, 0, 0},
              "CLI exports exact typed PFF keys and BE point payload");
        records.push_back({ascii("opaque"), Bytes{8, 9}});
        records.push_back({ascii("CtrlPoint%d4"), Bytes{7}});
        write_file_atomic(native(pff), encode_preference_archive(records));
        const auto pff_out = temp.file("copy.pff");
        success(exe, pff, pff_out, {"--input-kind", "pff", "--output-kind", "pff"});
        check(decode_preference_archive(read_file(native(pff_out))) == records,
              "raw PFF copy preserves unshadowed unknown and inactive fields");
        success(exe, pff, root, {"--input-kind", "pff", "--output-kind", "native", "--pref-code-page", "1252"});
        check(std::filesystem::exists(native(root) / "Data" / "PressureSetting" / "pref.pff"),
              "actual native CLI targets correct owner tree");
        auto host = NativePreferenceHost::open(native(root), "Data\\PressureSetting", 2, {1252});
        host->append({ascii("unknown"), Bytes{11}});
        host->close();
        success(exe, pff, root, {"--input-kind", "pff", "--output-kind", "native", "--pref-code-page", "1252"});
        auto reader = NativePreferenceHost::open(native(root), "Data\\PressureSetting", 1, {1252});
        check(reader->lookup(ascii("unknown"), 1).status == PrefLookupStatus::Found,
              "native CLI Close preserves old unknown records");
        reader->close();
        success(exe, root, file, {"--input-kind", "native", "--pref-code-page", "1252"});
        auto native_value = decode_pressure_setting(read_file(native(file)));
        check(native_value.points[0] == edited.points[0] && native_value.points[1] == edited.points[1] &&
                  native_value.table == edited.table && native_value.points[2] == PressureControlPoint{},
              "native CLI loads active points and reconstructs LUT; fresh inactive slots remain defaults");
        for (const test_cli::Arguments bad :
             {test_cli::Arguments{"--point", "1", "1"},
              test_cli::Arguments{"--point", "0", "0", "--point", "256", "255"}, test_cli::Arguments{"--sample", "1.1"},
              test_cli::Arguments{"--sample", "nan"}, test_cli::Arguments{"--input-kind", "wrong"},
              test_cli::Arguments{"--output-kind", "none"}, test_cli::Arguments{"--pref-code-page", "1252"},
              test_cli::Arguments{"--rebuild", "--rebuild"}, test_cli::Arguments{"--unknown"}})
            rejected(exe, file, out, bad);
        const auto missing = temp.file("must-not-create");
        const auto fail = run(exe, "-", missing, {"--output-kind", "native", "--sample", "2"});
        check(fail.code != 0 && !std::filesystem::exists(native(missing)),
              "invalid sample is checked before native output directory creation");
        rejected(exe, root, out, {"--input-kind", "native", "--pref-code-page", "0"});
        write_file_atomic(native(file), Bytes(291));
        rejected(exe, file, out, {});
        std::cout << checks << " pressure CLI checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "pressure CLI after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
