#include "retas/capacity.hpp"
#include "cut_swf_export.hpp"
#include "retas/cut_folder_swf_export.hpp"
#include "../workflow/batch_path.hpp"
#include <charconv>
#include <iostream>
#include <set>
namespace retas::cli_detail {
namespace {
unsigned integer(const std::string& text) {
    unsigned value{};
    const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
    if (r.ec != std::errc{} || r.ptr != text.data() + text.size())
        throw std::invalid_argument("Invalid SWF channel mask");
    return value;
}
Bytes hex(const std::string& text) {
    if (text.size() % 2 || text.size() > 131070)
        throw std::invalid_argument("Invalid CutFolder resource label hex");
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        throw std::invalid_argument("Invalid hex digit");
    };
    Bytes bytes;
    for (std::size_t i = 0; i < text.size(); i += 2)
        bytes.push_back(std::uint8_t(digit(text[i]) * 16 + digit(text[i + 1])));
    return bytes;
}
void json(std::string_view s) {
    std::cout << '"';
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\')
            std::cout << '\\' << char(c);
        else if (c < 32 || c >= 128)
            std::cout << "\\u00" << hex[c >> 4] << hex[c & 15];
        else
            std::cout << char(c);
    }
    std::cout << '"';
}
}  // namespace
int cut_swf_export(const std::filesystem::path& input, const std::filesystem::path& output,
                   const std::vector<std::string>& arguments, bool package) {
    CutFolderRootLoadSettings settings;
    CutFolderSwfPackageOptions package_options;
    std::optional<unsigned> channels;
    std::size_t labels{};
    std::set<std::string> seen;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const auto& flag = arguments[i];
        const auto next = [&]() -> const std::string& {
            if (++i >= arguments.size())
                throw std::invalid_argument("Missing " + flag + " argument");
            return arguments[i];
        };
        if (flag != "--mn6-label-hex" && flag != "--model-location" && flag != "--cf6-image-extension" &&
            !seen.insert(flag).second)
            throw std::invalid_argument("Repeated CutFolder SWF option");
        if (flag == "--swf-channels") {
            channels = integer(next());
            if (*channels & ~15u)
                throw std::invalid_argument("SWF channels require mask bits1/2/4/8");
        } else if (flag == "--model-root")
            settings.model_root = next();
        else if (package && flag == "--output-model-root")
            package_options.output_model_root = next();
        else if (package &&
                 (flag == "--export-whole" || flag == "--core-retas-score" || flag == "--no-create-no-image-folder" ||
                  flag == "--registed-score" || flag == "--enable-score-layer")) {
            const auto value = integer(next());
            if (value > 1)
                throw std::invalid_argument("SWF package flags require0/1");
            if (flag == "--export-whole")
                package_options.export_whole = bool(value);
            else if (flag == "--core-retas-score")
                package_options.core_retas_score = bool(value);
            else if (flag == "--no-create-no-image-folder")
                package_options.no_create_no_image_folder = bool(value);
            else if (flag == "--registed-score")
                package_options.registed_score = bool(value);
            else
                package_options.enable_score_layer = bool(value);
        } else if (flag == "--model-location") {
            const auto native = next();
            const auto host = next();
            settings.model_locations.push_back({native, host});
        } else if (flag == "--mn6-label-hex") {
            if (labels == 9)
                throw std::invalid_argument("Exactly nine resource labels required");
            settings.category_names[labels++] = hex(next());
        } else if (flag == "--cf6-image-extension") {
            settings.image_extensions.push_back(next());
        } else
            throw std::invalid_argument("Unsupported cut-export-swf option: " + flag);
    }
    if (!channels || settings.model_root.empty() || labels != 9 || output == "-")
        throw std::invalid_argument(
            "CutFolder SWF requires output directory, channel mask, model root and nine resource labels");
    if (package && (package_options.output_model_root.empty() || !seen.contains("--export-whole") ||
                    !seen.contains("--core-retas-score") || !seen.contains("--no-create-no-image-folder")))
        throw std::invalid_argument("SWF package requires output model root and all three explicit0/1 flags");
    const auto path = batch_path_detail::safe_path(input);
    batch_path_detail::safe_path(output);
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path)))
        throw std::invalid_argument("CutFolder SWF metadata must be a direct file");
    auto codecs = default_batch_image_codecs();
    if (settings.image_extensions.empty())
        for (const auto& codec : codecs.formats)
            if (codec.decode)
                for (const auto& ext : codec.extensions)
                    settings.image_extensions.push_back(ext);
    CelFolderBudget budget;
    auto root = CutFolderRoot::load(path, settings, budget);
    MngCatalogOptions options;
    options.image_extensions = settings.image_extensions;
    root.expand_children(0, options, budget);
    std::vector<CutFolderSwfResult> result;
    CutFolderSwfPackageResult packaged;
    if (package) {
        package_options.channels = *channels;
        packaged = export_cut_folder_swf_package(root, output, package_options, std::move(codecs));
        result = std::move(packaged.movies);
    } else
        result = export_cut_folder_swf(root, output, *channels, std::move(codecs));
    root.close();
    std::cout << "{\"operation\":";
    json(package ? "cut-export-swf-package" : "cut-export-swf");
    std::cout << ",\"movies\":[";
    bool first = true;
    for (const auto& r : result) {
        if (!first)
            std::cout << ',';
        first = false;
        std::cout << "{\"channel\":" << r.channel << ",\"source_folder\":";
        json(r.source_folder.string());
        std::cout << ",\"path\":";
        json(r.path.string());
        std::cout << ",\"generated\":" << (r.generated ? "true" : "false")
                  << ",\"filtered\":" << (r.filtered ? "true" : "false") << ",\"bytes\":" << r.bytes
                  << ",\"frames\":" << r.frames << '}';
    }
    std::cout << ']';
    if (package) {
        std::cout << ",\"directory\":";
        json(packaged.directory.string());
        std::cout << ",\"mn6\":";
        json(packaged.archive_path.string());
        std::cout << ",\"mng\":";
        json(packaged.management_path.string());
        std::cout << ",\"scores\":[";
        first = true;
        for (const auto& r : packaged.scores) {
            if (!first)
                std::cout << ',';
            first = false;
            std::cout << "{\"source\":";
            json(r.source.string());
            std::cout << ",\"path\":";
            json(r.path.string());
            std::cout << ",\"tsf_path\":";
            json(r.tsf_path.string());
            std::cout << ",\"load_error\":";
            json(r.load_error);
            std::cout << '}';
        }
        std::cout << ']';
    }
    std::cout << "}\n";
    return 0;
}
}  // namespace retas::cli_detail
