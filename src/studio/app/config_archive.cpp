#include "config_comparison.hpp"
#include "../project/cut_io.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../../io/brush/library_data.hpp"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <zlib.h>

namespace retas::studio::config {
namespace {
constexpr std::string_view extension = ".starbackup";
constexpr std::uint64_t magic = 0x5354415243464701ull;  // STARCFG, version 1
constexpr std::uint64_t groups_magic = 0x5354415243464702ull;
constexpr std::size_t max_data = 16 * 1024 * 1024;
constexpr std::size_t max_material = 256 * 1024 * 1024;
constexpr std::size_t max_archive = 85 * 1024 * 1024 + max_material;
void check(bool ok) {
    if (!ok)
        throw std::invalid_argument("backup.invalid");
}
std::string timestamp(std::time_t time, bool filename = false) {
    std::tm value{};
#ifdef _WIN32
    localtime_s(&value, &time);
#else
    localtime_r(&time, &value);
#endif
    char text[32]{};
    std::strftime(text, sizeof(text), filename ? "%Y-%m-%d %H-%M-%S" : "%Y-%m-%d %H:%M:%S", &value);
    return text;
}
std::string text(std::span<const std::uint8_t> bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
std::string trimmed(std::string value) {
    auto n = value.find_first_not_of(" \r\n\t");
    if (n == std::string::npos)
        return {};
    return value.substr(n, value.find_last_not_of(" \r\n\t") - n + 1);
}
fs::path destination(const fs::path& folder, const std::string& name) {
    if (name.empty() || name.size() > 195 || name == "." || name == ".." ||
        name.find_first_of("/\\:*?\"<>|") != name.npos ||
        std::ranges::any_of(name, [](unsigned char c) { return c < 32; }))
        throw std::invalid_argument("backup.name_error");
    if (folder.empty() || !folder.is_absolute())
        throw std::invalid_argument("backup.folder_error");
    return folder / cut_io::component(name + std::string(extension));
}
std::string suffix(const fs::path& path) {
    return ascii_lower(utf8(path.extension()));
}
bool legacy(const std::string& ext) {
    return ext == ".rac" || ext == ".skeys" || ext == ".smods" || ext == ".rbackup";
}
std::size_t checked_size(const fs::path& file) {
    check(fs::is_regular_file(fs::symlink_status(file)));
    const auto size = fs::file_size(file);
    check(size > 0 && size <= max_archive);
    return std::size_t(size);
}
bool header(Reader& in, Version& info) {
    const auto format = in.u64();
    check(format == magic || format == groups_magic);
    const auto kind = in.u8();
    check(kind <= unsigned(Kind::Extensions));
    info.kind = Kind(kind);
    check(format == magic || info.kind == Kind::Tools || info.kind == Kind::All);
    const auto time = in.u64();
    check(time > 0 && time <= 253402300799ull);
    info.created = timestamp(std::time_t(time));
    return format == groups_magic;
}
void write_new(const fs::path& path, const Bytes& bytes) {
    if (fs::exists(fs::symlink_status(path)))
        throw std::invalid_argument("backup.exists");
    fs::create_directories(path.parent_path());
    storage_detail::write_new_checked(path, bytes, {});
}
const Version& selected_version(const Manager& m) {
    if (!m.selected || *m.selected >= m.versions.size())
        throw std::invalid_argument("backup.pick");
    const auto& version = m.versions[*m.selected];
    check(version.path.parent_path() == m.folder && fs::is_regular_file(fs::symlink_status(version.path)));
    if (fs::last_write_time(version.path) != version.modified || fs::file_size(version.path) != version.size)
        throw std::invalid_argument("backup.changed");
    return version;
}
bool include_input(Kind kind) {
    return kind == Kind::All || kind == Kind::Shortcuts || kind == Kind::Modifiers || kind == Kind::Tools;
}
void validate_input(const Json& source) {
    const auto& menu = source.at("commands");
    const auto& tools = source.at("tools");
    check(source.value("editableBindings", false) && menu.is_array() && tools.is_array() &&
          menu.size() + tools.size() <= 16384 && source.at("subtools").size() <= 4096 &&
          source.at("modifierManager").at("rules").size() <= 8192 && source.at("actions").size() <= 1024);
    if (auto palette = source.find("palette"); palette != source.end()) {
        check(palette->is_object());
        for (const auto& [key, value] : palette->items())
            check(value.is_object() && value.size() <= 16384);
    }
    for (auto* list : {&menu, &tools})
        for (auto& b : *list)
            check(b.is_array() && b.size() == 5 && b[0].is_string() &&
                  b[0].get_ref<const std::string&>().size() <= 1024 && b[1].is_number_unsigned() &&
                  b[2].is_number_unsigned() && b[2] < 64);
}
// A group backup carries only the palette and cycle preferences. Touch,
// pager and layout settings are independent even on a different device.
Json palette_settings(const Json& liquid) {
    Json groups = Json::object();
    for (auto name : group_fields)
        groups[name] = liquid.at(name);
    auto list = [](const Json& ids) {
        check(ids.is_array() && ids.size() <= 4096);
        for (const auto& id : ids)
            check(id.is_string() && id.get_ref<const std::string&>().size() <= 1024);
    };
    check(groups.at("subtools").is_boolean());
    for (auto field : {"groupOrder", "tools", "presets"})
        list(groups.at(field));
    const auto& children = groups.at("childOrder");
    check(children.is_object() && children.size() <= 4096);
    for (const auto& [name, order] : children.items()) {
        check(!name.empty() && name.size() <= 1024);
        list(order);
    }
    return groups;
}
void check_library(const Json& library) {
    const auto& presets = library.at("presets");
    const auto& images = library.at("assets");
    check(presets.is_array() && presets.size() <= 4096 && images.is_array() && images.size() <= 16384);
    std::uint64_t remaining = max_material;
    for (const auto& image : images) {
        auto dimension = [&](const char* name) {
            const auto& n = image.at(name);
            check(n.is_number_integer() && n > 0 && n <= 65536);
            return n.get<std::uint64_t>();
        };
        const auto channels = image.contains("channels") ? dimension("channels") : 0;
        check(channels == 0 || channels == 1 || channels == 3);
        auto size = dimension("width") * dimension("height") * (1 + channels);
        check(size <= remaining);
        remaining -= size;
    }
}
// Each shared mask is stored once. Keep zlib planes in bounded binary
// sections after the wallpaper instead of expanding them into JSON arrays.
std::vector<Json::binary_t> pack_library(Json& root, const InputProfile& keys) {
    check_materials(keys);
    brush::Library brushes;
    for (const auto& slot : keys.subtools)
        if (slot.owns_tip())
            brushes.push_back(slot.as_preset());
    auto& library = root["brushLibrary"] = brush::library_data::encode(brushes, false);
    check_library(library);
    std::vector<Json::binary_t> planes;
    for (auto& image : library.at("assets"))
        for (auto name : {"pixels", "tones"})
            if (image.contains(name)) {
                planes.emplace_back(std::move(image.at(name).get_binary()));
                image.erase(name);
            }
    return planes;
}
void unpack_library(Json& library, Reader& in, Values& values) {
    check_library(library);
    auto plane = [&] {
        auto data = in.take(in.u32());
        return Json::binary(std::vector<std::uint8_t>(data.begin(), data.end()));
    };
    for (auto& image : library.at("assets")) {
        check(!image.contains("pixels") && !image.contains("tones"));
        image["pixels"] = plane();
        if (image.contains("channels"))
            image["tones"] = plane();
    }
    for (const auto& item : brush::library_data::decode(library)) {
        auto* slot = values.keys.slot(item.id);
        check(slot && slot->owns_tip() && slot->eraser_tip() == item.eraser_tool && slot->title == item.title);
        values.keys.add_brush(item, values.tools);
    }
    check_materials(values.keys);
    capture_brushes(values);
}
}  // namespace

std::string kind_title(Kind kind) {
    constexpr std::array names{
        "backup.all",         "key_manager.settings", "key_manager.keyboard_shortcuts", "key_manager.modifier_keys",
        "backup.tool_groups", "backup.extensions"};
    return tr(names.at(std::size_t(kind)));
}
std::string default_title(Kind kind) {
    return kind_title(kind) + " " + timestamp(std::time(nullptr), true);
}
Version describe_version(const fs::path& path) {
    Version info{path, Kind::All, utf8(path.stem())};
    try {
        info.modified = fs::last_write_time(path);
        info.size = checked_size(path);
        const auto ext = suffix(path);
        if (legacy(ext)) {
            info.kind = ext == ".smods" ? Kind::Modifiers : ext == ".rbackup" ? Kind::All : Kind::Shortcuts;
#ifdef _MSVC_STL_VERSION
            // Microsoft's file clock exposes a UTC conversion instead of to_sys.
            auto time = std::chrono::clock_cast<std::chrono::system_clock>(info.modified);
#else
            auto time = fs::file_time_type::clock::to_sys(info.modified);
#endif
            info.created = timestamp(std::chrono::system_clock::to_time_t(
                std::chrono::time_point_cast<std::chrono::system_clock::duration>(time)));
            info.details = "Stylos " + ext;
        } else {
            std::array<std::uint8_t, 17> prefix{};
            std::ifstream stream(path, std::ios::binary);
            check(bool(stream.read(reinterpret_cast<char*>(prefix.data()), prefix.size())));
            Reader reader(prefix);
            const bool groups = header(reader, info);
            info.details = !groups && info.kind == Kind::Tools ? tr("toolIO.title") : kind_title(info.kind);
        }
    } catch (const std::exception&) {
        info.error = tr("backup.invalid");
    }
    return info;
}

void create_version(const fs::path& path, const Values& values, Kind kind) {
    Json root = Json::object();
    const bool environment = kind == Kind::Environment || kind == Kind::All;
    const bool groups = kind == Kind::Tools || kind == Kind::All;
    if (environment) {
        auto& preferences = root["preferences"] = values.preferences;
        // Folder access is local to the machine that granted it.
        preferences.erase("backupFolder");
        preferences["motionExport"].erase("bookmark");
        auto& appearance = preferences["workspaceAppearance"];
        appearance.erase("background");
        appearance.erase("name");
    }
    if (include_input(kind)) {
        auto input = exchange::parse(values.keys.encoded(values.tools));
        if (kind == Kind::Modifiers) {
            input["commands"] = input["tools"] = input["actions"] = Json::array();
        }
        if (kind == Kind::Shortcuts)
            input["modifierManager"]["rules"] = Json::array();
        if (kind == Kind::Tools) {
            Json scoped = {{"editableBindings", true},
                           {"commands", Json::array()},
                           {"actions", Json::array()},
                           {"modifierManager", {{"flags", 0}, {"rules", Json::array()}}}};
            for (auto field : {"tools", "subtools", "presets", "selectionTools", "removedDefaults", "palette"})
                if (input.contains(field))
                    scoped[field] = std::move(input.at(field));
            for (auto& rule : input.at("modifierManager").at("rules"))
                if (rule.at(0) != 0)
                    scoped["modifierManager"]["rules"].push_back(std::move(rule));
            input = std::move(scoped);
        }
        validate_input(input);
        root["input"] = std::move(input);
    }
    if (kind == Kind::Extensions || kind == Kind::All)
        root["extensions"] = values.extensions;
    std::vector<Json::binary_t> planes;
    if (groups) {
        auto palette = palette_settings(values.preferences.at("liquid"));
        if (kind == Kind::Tools) {
            root["toolGroups"] = std::move(palette);
            for (auto field : tool_preference_fields)
                root["toolOptions"][field] = values.preferences.at(field);
        }
        planes = pack_library(root, values.keys);
    }
    Bytes pixels;
    if (environment && values.wallpaper) {
        const auto& image = *values.wallpaper;
        check(image.width && image.height && image.width <= 4096 && image.height <= 4096 &&
              image.rgba.size() == std::size_t(image.width) * image.height * 4);
        root["wallpaper"] = {{"width", image.width}, {"height", image.height}, {"name", values.image_name}};
        uLongf size = compressBound(image.rgba.size());
        pixels.resize(size);
        check(compress2(pixels.data(), &size, image.rgba.data(), image.rgba.size(), Z_BEST_SPEED) == Z_OK);
        pixels.resize(size);
    }
    const auto json = root.dump();
    check(json.size() <= max_data);
    Writer writer;
    writer.u64(groups ? groups_magic : magic);
    writer.u8(std::uint8_t(kind));
    writer.u64(std::uint64_t(std::time(nullptr)));
    writer.section(ascii(json));
    writer.section(pixels);
    for (const auto& plane : planes)
        writer.section(plane);
    check(writer.data.size() + 4 <= max_archive);
    writer.u32(std::uint32_t(crc32(0, writer.data.data(), uInt(writer.data.size()))));
    write_new(path, writer.data);
}
void read_version(Values& target, Version& info, const fs::path& file, Bytes* verified) {
    const auto size = checked_size(file);
    if (info.path == file && (info.size != size || info.modified != fs::last_write_time(file)))
        throw std::invalid_argument("backup.changed");
    std::ifstream in(file, std::ios::binary);
    Bytes bytes(size);
    check(bool(in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size))) && in.peek() == EOF);
    if (legacy(suffix(file))) {
        import_legacy(target, info, file, bytes);
        return;
    }
    check(size >= 4);
    Reader checksum(std::span<const std::uint8_t>(bytes).last(4));
    check(checksum.u32() == crc32(0, bytes.data(), uInt(size - 4)));
    Reader reader(std::span<const std::uint8_t>(bytes).first(size - 4));
    const bool groups = header(reader, info);
    target.complete_groups = groups;
    const auto json = reader.take(reader.u32());
    const auto image = reader.take(reader.u32());
    check(json.size() <= max_data && (groups || size <= max_archive - max_material));
    auto root = exchange::parse(text(json));
    check(root.is_object());
    if (info.kind == Kind::All || info.kind == Kind::Environment) {
        auto prefs = root.at("preferences");
        check(prefs.value("application", "") == "STAR");
        prefs.erase("backupFolder");
        prefs["motionExport"].erase("bookmark");
        prefs["workspaceAppearance"].erase("background");
        prefs["workspaceAppearance"].erase("name");
        const auto parsed = decode_preferences(prefs);
        check(parsed.page.rows && parsed.page.tracks && parsed.page.margin_mm < 105);
        target.preferences = encode_preferences(parsed);
        target.wallpaper.reset();
        target.image_name.clear();
        if (auto entry = root.find("wallpaper"); entry != root.end()) {
            const auto width = entry->at("width").get<std::uint64_t>();
            const auto height = entry->at("height").get<std::uint64_t>();
            check(width && height && width <= 4096 && height <= 4096 && !image.empty());
            auto picture = std::make_shared<ui::Image>(unsigned(width), unsigned(height));
            uLongf length = picture->rgba.size();
            check(uncompress(picture->rgba.data(), &length, image.data(), image.size()) == Z_OK &&
                  length == picture->rgba.size());
            target.wallpaper = std::move(picture);
            target.image_name = entry->at("name").get<std::string>();
        } else
            check(image.empty());
    } else
        check(image.empty());
    if (include_input(info.kind)) {
        auto& input = root.at("input");
        validate_input(input);
        // Never inherit the currently selected brush while decoding a different library.
        target.tools.ink_style.reset();
        auto decoded = InputProfile::decode(input.dump(), target.tools);
        if (groups && info.kind == Kind::Tools) {
            check(input.at("commands").empty() && input.at("actions").empty() &&
                  std::ranges::none_of(decoded.rules, [](const auto& r) { return !r.tool; }));
            // The regular input loader synthesizes platform menu defaults.
            // They do not belong to a standalone group. Display tool chords
            // using the local keyboard mapping.
            decoded.menu.clear();
            decoded.command_alt = target.keys.command_alt;
            decoded.command_control = target.keys.command_control;
        }
        target.keys = std::move(decoded);
    }
    if (info.kind == Kind::All || info.kind == Kind::Extensions) {
        const auto& items = root.at("extensions");
        check(items.is_object() && items.size() <= 1024);
        target.extensions = items.get<std::map<std::string, bool>>();
    }
    if (groups) {
        if (info.kind == Kind::Tools) {
            target.preferences["liquid"].update(palette_settings(root.at("toolGroups")));
            auto options = target.preferences;
            for (auto field : tool_preference_fields)
                options[field] = root.at("toolOptions").at(field);
            auto normalized = encode_preferences(decode_preferences(options));
            for (auto field : tool_preference_fields)
                target.preferences[field] = std::move(normalized.at(field));
        } else
            (void)palette_settings(root.at("preferences").at("liquid"));
        unpack_library(root.at("brushLibrary"), reader, target);
    } else if ((info.kind == Kind::All || info.kind == Kind::Tools) && root.contains("brushes")) {
        const auto& items = root.at("brushes");
        check(items.is_object() && items.size() <= 4096);
        target.brushes = items.get<std::map<std::string, Json>>();
        for (const auto& [id, brush] : target.brushes) {
            check(!id.empty() && brush.at("name").is_string() && brush.at("parameters").is_object());
            const auto& parameters = brush.at("parameters");
            check(parameters.value("normalized", false) && parameters.contains("size") &&
                  parameters.at("dynamics").is_object() && !parameters.contains("tips") &&
                  !parameters.contains("paper") && !parameters.contains("dual"));
        }
    }
    check(reader.remaining() == 0);
    if (verified)
        *verified = std::move(bytes);
}

void Manager::refresh(fs::path select) {
    deleting = false;
    notice.clear();
    last_click = {};
    versions.clear();
    selected.reset();
    scroll = 0;
    if (folder.empty() || !fs::exists(folder))
        return;
    for (const auto& entry : fs::directory_iterator(folder, fs::directory_options::skip_permission_denied)) {
        auto ext = suffix(entry.path());
        if ((ext == extension || legacy(ext)) && fs::is_regular_file(entry.symlink_status()))
            versions.push_back(describe_version(entry.path()));
    }
    std::ranges::sort(versions, [](const auto& a, const auto& b) {
        return a.created == b.created ? a.title < b.title : a.created > b.created;
    });
    for (std::size_t i = 0; i < versions.size(); ++i)
        if (versions[i].path == select) {
            selected = i;
            break;
        }
}
void Manager::capture(App& app) {
    if ((kind == Kind::All || kind == Kind::Tools) &&
        (app.brush_book.loading.valid() || app.brush_book.importer_busy()))
        throw std::runtime_error("brush.loading");
    const auto name = trimmed(title);
    const auto base = name.empty() ? default_title(kind) : name;
    auto file = destination(folder, base);
    if (name.empty())
        for (unsigned n = 2; fs::exists(fs::symlink_status(file)); ++n)
            file = destination(folder, base + " (" + std::to_string(n) + ")");
    create_version(file, capture_values(app, origin), kind);
    title.clear();
    refresh(file);
    notice = tr("backup.created") + utf8(file.stem());
}
void Manager::import_file(App& app, const fs::path& path) {
    auto values = capture_values(app, Origin::Menu);
    Version entry;
    Bytes original;
    read_version(values, entry, path, &original);
    auto name = trimmed(title);
    auto file = destination(folder, name.empty() ? utf8(path.stem()) : name);
    if (legacy(suffix(path)))
        create_version(file, values, entry.kind);
    else
        write_new(file, original);
    title.clear();
    kind = Kind::All;
    refresh(file);
    notice = tr("backup.imported") + utf8(file.stem());
}
void Manager::export_file(const fs::path& path) const {
    const auto& version = selected_version(*this);
    check(version.error.empty());
    auto out = path;
    if (suffix(out) != suffix(version.path))
        out += version.path.extension();
    const auto bytes = read_file(version.path);
    (void)selected_version(*this);
    write_new(out, bytes);
}
void Manager::rename_selected() {
    const auto& version = selected_version(*this);
    check(suffix(version.path) == extension);
    auto file = destination(folder, trimmed(title));
    if (file == version.path)
        return;
    if (fs::exists(fs::symlink_status(file)))
        throw std::invalid_argument("backup.exists");
    fs::rename(version.path, file);
    title.clear();
    refresh(file);
}
void Manager::delete_selected() {
    const auto& version = selected_version(*this);
    check(deleting && suffix(version.path) == extension);
    if (!fs::remove(version.path))
        throw std::runtime_error("backup.invalid");
    refresh();
}
}  // namespace retas::studio::config
