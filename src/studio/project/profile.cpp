#include "retas/studio/profile.hpp"
#include "light_archive.hpp"
#include "retas/archive.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <set>
#include <stdexcept>
#include <tuple>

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
}  // namespace
ProfileSpace inspect_icc(std::span<const std::uint8_t> b) {
    auto word = [&](std::size_t at) {
        return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) |
               b[at + 3];
    };
    auto equals = [&](std::size_t at, const char* text) { return std::memcmp(b.data() + at, text, 4) == 0; };
    require(b.size() >= 132 && word(0) == b.size() && equals(36, "acsp") && (equals(20, "XYZ ") || equals(20, "Lab ")));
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
        if (auto it = root.find("workTimeMs"); it != root.end() && it->is_number_integer() &&
                                               (!it->is_number_unsigned() || it->get<std::uint64_t>() <= INT64_MAX))
            meta.work_time_ms_ = std::max<std::int64_t>(0, it->get<std::int64_t>());
        if (root.contains("timelines"))
            meta.timelines_ = root.at("timelines").get_binary();
        if (auto edits = root.find("pictureEdits"); edits != root.end())
            meta.picture_edits_ = edits->get<std::map<std::string, std::string>>();
        if (root.contains("exposureBindings")) {
            auto& records = root.at("exposureBindings");
            require(records.is_array());
            std::vector<ExposureBinding> bindings;
            for (const auto& row : records) {
                require(row.at("track").is_number_unsigned());
                bindings.push_back({row.at("primary").get<bool>(), row.at("track").get<std::size_t>(),
                                    row.at("name").get<std::string>(), row.at("label").get<std::string>(),
                                    row.at("file").get<std::string>(), row.value("unlinked", false)});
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
// Rename only references in the last saved project. Publishing a file
// operation must not accidentally save pending sheet or light-table edits.
bool ProjectMetadata::remap_files(const std::map<std::string, std::string>& files,
                                  std::span<const ExposureBinding> carried,
                                  const std::map<FilmTrack, FilmTrack>& moved) {
    if (files.empty())
        return false;
    if (!error_.empty())
        throw std::invalid_argument("files.metadata_error");
    if (original_.empty() && carried.empty())
        return false;
    auto root = load_map(original_);
    if (original_.empty())
        root["application"] = "RETAS Studio Rebuild";
    bool changed = light_archive::move_tracks(root, moved);
    auto relocate = [&](std::string& name, bool film) {
        if (film && !name.starts_with("film/"))
            return;
        auto it = files.find(film ? name.substr(5) : name);
        if (it == files.end() || it->second.empty())
            return;
        name = (film ? "film/" : "") + it->second;
        changed = true;
    };
    auto property = [&](Json& item, const char* key, bool film = true) {
        if (auto it = item.find(key); it != item.end() && it->is_string())
            relocate(it->get_ref<std::string&>(), film);
    };
    if (auto rows = root.find("exposureBindings"); rows != root.end())
        for (auto& row : *rows)
            property(row, "file", false);
    for (auto& b : bindings_)
        relocate(b.relative_file, false);
    if (!picture_edits_.empty()) {
        std::map<std::string, std::string> edits;
        for (const auto& [original, working] : picture_edits_) {
            // A discarded source must not claim a new scan with the same name.
            if (auto it = files.find(original); it != files.end() && it->second.empty()) {
                changed = true;
                continue;
            }
            auto from = original, to = working;
            relocate(from, false);
            relocate(to, false);
            if (!from.empty() && !to.empty())
                edits.emplace(std::move(from), std::move(to));
        }
        picture_edits_ = std::move(edits);
        root["pictureEdits"] = picture_edits_;
    }
    // Crossing a folder can change a film's CF06 number. Make the old
    // implicit match explicit, without overriding a saved unlink or binding.
    if (!carried.empty()) {
        auto key = [](const ExposureBinding& b) { return std::tuple{b.primary, b.track, b.name, b.label}; };
        std::set<decltype(key(ExposureBinding{}))> occupied;
        for (const auto& b : bindings_)
            occupied.insert(key(b));
        for (const auto& b : carried) {
            if (!occupied.insert(key(b)).second)
                continue;
            root["exposureBindings"].push_back({{"primary", b.primary},
                                                {"track", b.track},
                                                {"name", b.name},
                                                {"label", b.label},
                                                {"file", b.relative_file}});
            bindings_.push_back(b);
            changed = true;
        }
    }
    if (auto light = root.find("lightTable"); light != root.end())
        if (auto rows = light->find("registrations"); rows != light->end())
            for (auto& row : *rows) {
                property(row, "owner");
                property(row, "film");
            }
    if (auto rows = root.find("filmVersions"); rows != root.end())
        for (auto& row : *rows) {
            property(row, "owner");
            property(row, "image");
        }
    auto tracks = [&](Json& page) {
        if (auto state = page.find("editorTracks"); state != page.end())
            if (auto drafts = state->find("drafts"); drafts != state->end())
                for (auto& lane : *drafts)
                    if (auto cells = lane.find("cells"); cells != lane.end())
                        for (auto& cell : *cells)
                            if (cell.is_array() && cell.size() == 2 && cell[1].is_string())
                                relocate(cell[1].get_ref<std::string&>(), true);
    };
    tracks(root);
    if (auto pages = root.find("inactiveTracks"); pages != root.end())
        for (auto& page : *pages)
            tracks(page);
    if (changed)
        original_ = Json::to_msgpack(root);
    return changed;
}
// Single drawing and sheet saves can finish out of order. Only advance the
// clock. Keep every other field from the last published cut, including
// unknown keys, and reject a conflicting edit by a different writer.
void ProjectMetadata::write_time(const fs::path& output) {
    static std::mutex writers[32];
    const std::lock_guard lock(writers[fs::hash_value(path_) % std::size(writers)]);
    auto disk = read(path_);
    if (!error_.empty() || !disk.error_.empty() || (!original_.empty() && disk.original_.empty()))
        throw std::runtime_error("timing.fileConflict");
    auto map = load_map(disk.original_);
    if (disk.original_ != original_) {
        auto expected = load_map(original_);
        expected["application"] = "RETAS Studio Rebuild";
        expected.erase("workTimeMs");
        map.erase("workTimeMs");
        if (map != expected)
            throw std::runtime_error("timing.fileConflict");
    }
    if (disk.work_time_ms_ >= work_time_ms_) {
        *this = std::move(disk);
        return;
    }
    map["application"] = "RETAS Studio Rebuild";
    map["workTimeMs"] = work_time_ms_;
    auto next = Json::to_msgpack(map);
    Bytes before;
    if (output == path_)
        before.assign(disk.original_.begin(), disk.original_.end());
    storage_detail::write_matching(output, next, before.empty() ? nullptr : &before);
    original_ = std::move(next);
}

void ProjectMetadata::write(const fs::path& file, const ColorProfile& profile) {
    write(file, profile, bindings_);
}
void ProjectMetadata::write(const fs::path& file, const ColorProfile& profile, std::vector<ExposureBinding> bindings,
                            const LightSnapshot* light) {
    validate_profile(profile);
    const bool same = !path_.empty() && fs::absolute(path_).lexically_normal() == fs::absolute(file).lexically_normal();
    if (same && !error_.empty())
        throw std::invalid_argument("Unreadable color metadata. Save a separate copy.");
    if (fs::is_symlink(file))
        throw std::invalid_argument("Choose a regular metadata file");
    auto root = load_map(error_.empty() ? original_ : ICC{});
    root["application"] = "RETAS Studio Rebuild";
    if (work_time_ms_ > 0)
        root["workTimeMs"] = work_time_ms_;
    if (picture_edits_.empty())
        root.erase("pictureEdits");
    else
        root["pictureEdits"] = picture_edits_;
    if (timelines_.empty())
        root.erase("timelines");
    else
        root["timelines"] = Json::binary(timelines_);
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
            if (b.unlinked) {
                require(b.relative_file.empty());
                rows.back()["unlinked"] = true;
            }
        }
    }
    if (light)
        light_archive::put(root, *light);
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
}  // namespace retas::studio
