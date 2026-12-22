#include "pressure_workflow.hpp"
#include "retas/pressure_setting.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include "number.hpp"
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>

namespace retas::cli_detail {
namespace {
Bytes read(const std::filesystem::path& path, bool external) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw std::runtime_error("Cannot open pressure input");
    if (external) {
        Bytes bytes(292);
        if (!stream.read(reinterpret_cast<char*>(bytes.data()), 292))
            throw std::runtime_error("Short pressure file");
        return bytes;
    }
    stream.seekg(0, std::ios::end);
    const auto size = stream.tellg();
    if (size < 0 || std::uint64_t(size) > preference_archive_max_bytes)
        throw std::length_error("Pressure PFF input exceeds limit");
    Bytes bytes(static_cast<std::size_t>(size));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
        throw std::runtime_error("Short pressure PFF");
    return bytes;
}
}  // namespace
int pressure_workflow(const std::filesystem::path& input, const std::filesystem::path& output,
                      const std::vector<std::string>& args) {
    std::string input_kind = "file", output_kind = output == "-" ? "none" : "file";
    NativePreferenceEncoding encoding;
    PressureInputSource source = PressureInputSource::Tablet;
    std::vector<PressureControlPoint> points;
    std::vector<double> samples;
    bool rebuild{}, dump{};
    std::set<std::string> seen;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto& flag = args[i];
        const auto next = [&]() -> const std::string& {
            if (++i == args.size())
                throw std::invalid_argument("Missing pressure option value");
            return args[i];
        };
        if (flag != "--point" && flag != "--sample" && !seen.insert(flag).second)
            throw std::invalid_argument("Repeated pressure option");
        if (flag == "--input-kind")
            input_kind = next();
        else if (flag == "--output-kind")
            output_kind = next();
        else if (flag == "--pref-code-page")
            encoding.code_page = number<std::uint32_t>(next());
        else if (flag == "--input-source") {
            const auto& value = next();
            if (value == "mouse")
                source = PressureInputSource::Mouse;
            else if (value != "tablet")
                throw std::invalid_argument("Pressure input source expects tablet or mouse");
        } else if (flag == "--point") {
            if (points.size() == 4)
                throw std::length_error("At most four pressure points");
            const auto x = number<std::int32_t>(next()), y = number<std::int32_t>(next());
            points.push_back({x, y});
        } else if (flag == "--sample") {
            const auto p = number<double>(next());
            if (!std::isfinite(p))
                throw std::invalid_argument("Pressure CLI sample must be finite");
            samples.push_back(p);
        } else if (flag == "--rebuild")
            rebuild = true;
        else if (flag == "--dump-table")
            dump = true;
        else
            throw std::invalid_argument("Unknown pressure option");
    }
    const auto kind = [](const auto& s) { return s == "file" || s == "pff" || s == "native"; };
    if (!kind(input_kind) || (!kind(output_kind) && output_kind != "none"))
        throw std::invalid_argument("Pressure kind expects file, pff or native; output also permits none");
    if ((output == "-") != (output_kind == "none"))
        throw std::invalid_argument("Pressure output '-' requires kind none");
    if (seen.contains("--pref-code-page") && input_kind != "native" && output_kind != "native")
        throw std::invalid_argument("Pressure code page requires a native preference route");
    if (input_kind == "native" || output_kind == "native")
        (void)encode_native_preference_text("Data", encoding);
    PressureSetting setting;
    PrefArchive old;
    if (input != "-") {
        if (input_kind == "native")
            setting = load_native_pressure_setting(input, {}, encoding);
        else if (input_kind == "pff") {
            old = decode_preference_archive(read(input, false));
            setting = load_pressure_setting_preferences(old);
        } else
            setting = decode_pressure_setting(read(input, true));
    }
    if (!points.empty()) {
        setting.count = int(points.size());
        std::copy(points.begin(), points.end(), setting.points.begin());
        rebuild = true;
    }
    if (rebuild)
        setting = rebuild_pressure_setting(std::move(setting));
    for (auto& sample : samples)
        sample = remap_pressure(setting, sample, source);
    // Finish every conversion and sample before the first output side effect.
    if (output_kind == "native")
        save_native_pressure_setting(output, setting, encoding);
    else if (output_kind == "pff")
        write_file_atomic(output, encode_preference_archive(store_pressure_setting_preferences(setting, old)));
    else if (output_kind == "file")
        write_file_atomic(output, encode_pressure_setting(setting));
    std::cout << "{\"operation\":\"pressure-setting\",\"count\":" << setting.count << ",\"points\":[";
    for (unsigned i = 0; i < 4; ++i) {
        if (i)
            std::cout << ',';
        std::cout << '[' << setting.points[i].x << ',' << setting.points[i].y << ']';
    }
    std::cout << "],\"samples\":[" << std::setprecision(17);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (i)
            std::cout << ',';
        std::cout << samples[i];
    }
    std::cout << ']';
    if (dump) {
        std::cout << ",\"table\":[";
        for (unsigned i = 0; i < 256; ++i) {
            if (i)
                std::cout << ',';
            std::cout << unsigned(setting.table[i]);
        }
        std::cout << ']';
    }
    std::cout << "}\n";
    return 0;
}
}  // namespace retas::cli_detail
