#include "retas/studio/profile.hpp"
#include "light_archive.hpp"
#include "retas/archive.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace retas::studio {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;
void require(bool value) {
    if (!value)
        throw std::invalid_argument("Invalid ICC profile or project color metadata");
}
Json load_map(const ICC& bytes) {
    if (bytes.empty())
        return Json::object();
    auto root = Json::from_msgpack(bytes);
    require(root.is_object() && root.value("application", "") == "RETAS Studio Rebuild");
    return root;
}
ICC blob(const Json& obj, const char* name) {
    if (!obj.contains(name))
        return {};
    auto& item = obj.at(name);
    require(item.is_binary());
    auto& data = item.get_binary();
    return {data.begin(), data.end()};
}
constexpr std::array<std::string_view, 4> names{"relative", "perceptual", "saturation", "absolute"};
} // namespace
ProfileSpace inspect_icc(std::span<const std::uint8_t> b) {
    auto word = [&](std::size_t at) {
        return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) |
               b[at + 3];
    };
    auto equals = [&](std::size_t at, const char* text) { return std::memcmp(b.data() + at, text, 4) == 0; };
    require(b.size() >= 132 && word(0) == b.size() && equals(36, "acsp") &&
            (equals(20, "XYZ ") || equals(20, "Lab ")));
    const auto count = word(128);
    require(count <= (b.size() - 132) / 12);
    for (std::size_t i = 0; i < count; ++i) {
        auto offset = word(136 + 12 * i), length = word(140 + 12 * i);
        require(offset <= b.size() && length <= b.size() - offset);
    }
    if (equals(16, "RGB "))
        return ProfileSpace::RGB;
    if (equals(16, "CMYK"))
        return ProfileSpace::CMYK;
    if (equals(16, "GRAY"))
        return ProfileSpace::Gray;
    throw std::invalid_argument("ICC color space must be RGB, CMYK or gray");
}
void validate_profile(const ColorProfile& config) {
    if (!config.working.empty())
        require(inspect_icc(config.working) == ProfileSpace::RGB);
    if (!config.proof.empty())
        inspect_icc(config.proof);
    require(!config.preview || !config.proof.empty());
    require(unsigned(config.intent) < names.size());
}
ProjectMetadata ProjectMetadata::read(const fs::path& file) {
    ProjectMetadata meta;
    meta.path_ = file;
    try {
        if (fs::is_symlink(file))
            throw std::invalid_argument("Color metadata is a symbolic link");
        if (!fs::exists(file))
            return meta;
        require(fs::is_regular_file(file));
        const auto bytes = read_file(file);
        require(!bytes.empty());
        meta.original_.assign(bytes.begin(), bytes.end());
        auto root = load_map(meta.original_);
        if (root.contains("exposureBindings")) {
            auto& records = root.at("exposureBindings");
            require(records.is_array());
            std::vector<ExposureBinding> bindings;
            for (const auto& row : records) {
                require(row.at("track").is_number_unsigned());
                bindings.push_back({row.at("primary").get<bool>(),
                                    row.at("track").get<std::size_t>(),
                                    row.at("name").get<std::string>(),
                                    row.at("label").get<std::string>(),
                                    row.at("file").get<std::string>(),
                                    row.value("unlinked",false)});
                require(!bindings.back().unlinked || bindings.back().relative_file.empty());
            }
            meta.bindings_ = std::move(bindings);
        }
        if (!root.contains("color"))
            return meta;
        auto& color = root.at("color");
        require(color.is_object());
        auto name = color.value("intent", "relative");
        auto it = std::ranges::find(names, name);
        require(it != names.end());
        ColorProfile settings;
        settings.intent = RenderingIntent(it - names.begin());
        settings.compensate_black = color.value("blackPointCompensation", true);
        settings.preview = color.value("softProof", false);
        settings.working = blob(color, "workingICC");
        settings.proof = blob(color, "proofICC");
        validate_profile(settings);
        meta.color_ = std::move(settings);
    } catch (const std::exception& e) {
        meta.error_ = e.what();
    }
    return meta;
}
void ProjectMetadata::write(const fs::path& file, const ColorProfile& profile) {
    write(file, profile, bindings_);
}
void ProjectMetadata::write(const fs::path& file,
                            const ColorProfile& profile,
                            std::vector<ExposureBinding> bindings,
                            const LightSnapshot* light) {
    validate_profile(profile);
    const bool same =
        !path_.empty() && fs::absolute(path_).lexically_normal() == fs::absolute(file).lexically_normal();
    if (same && !error_.empty())
        throw std::invalid_argument("Unreadable color metadata. Save a separate copy.");
    if (fs::is_symlink(file))
        throw std::invalid_argument("Choose a regular metadata file");
    auto root = load_map(error_.empty() ? original_ : ICC{});
    root["application"] = "RETAS Studio Rebuild";
    auto& color = root["color"];
    color["workingICC"] = Json::binary(profile.working);
    color["proofICC"] = Json::binary(profile.proof);
    color["intent"] = names.at(unsigned(profile.intent));
    color["blackPointCompensation"] = profile.compensate_black;
    color["softProof"] = profile.preview;
    if (!bindings.empty() || root.contains("exposureBindings")) {
        auto& rows = root["exposureBindings"];
        rows = Json::array();
        for (const auto& b : bindings) {
            rows.push_back({{"primary", b.primary},
                            {"track", b.track},
                            {"name", b.name},
                            {"label", b.label},
                            {"file", b.relative_file}});
            if(b.unlinked) {
                require(b.relative_file.empty());
                rows.back()["unlinked"]=true;
            }
        }
    }
    if (light) light_archive::put(root,*light);
    auto serialized = Json::to_msgpack(root);
    auto saved = profile;
    auto destination = fs::absolute(file).lexically_normal();
    Bytes expected;
    if (same)
        expected.assign(original_.begin(), original_.end());
    storage_detail::write_matching(destination, serialized, expected.empty() ? nullptr : &expected);
    bindings_.swap(bindings);
    path_.swap(destination);
    original_.swap(serialized);
    color_ = std::move(saved);
    error_.clear();
}
} // namespace retas::studio
