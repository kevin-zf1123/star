#include "session.hpp"
#include <fstream>
#include "../paths.hpp"
#include "../../canvas/raster/native_storage.hpp"

namespace retas::studio::sdk {
namespace {
std::string safe_key(std::string_view id) {
    constexpr char hex[] = "0123456789abcdef";
    std::string value = "id-";
    for (unsigned char ch : id) {
        value += hex[ch >> 4];
        value += hex[ch & 15];
    }
    return value;
}
void directory(const fs::path& dir) {
    if (!fs::exists(dir))
        fs::create_directory(dir);
    require(fs::is_directory(fs::symlink_status(dir)), "Invalid storage directory", RETAS_DENIED);
}
}  // namespace
star::Result Session::State::storage(View& v, const PluginCaller& caller, const std::string& method, const Json& a) {
    const bool write = method == "storage.set";
    if (write)
        fields(a, {"session", "scope", "key", "schema", "value"});
    else
        fields(a, {"session", "scope", "key"});
    const auto& scope = a.at("scope");
    std::vector<std::string> owners;
    if (scope.is_object()) {
        fields(scope, {"kind", "project", "owner"});
        grant(caller, STAR_PRODUCTION_READ);
        auto kind = identifier(scope.at("kind"));
        require(kind == "project" || kind == "task" || kind == "person", "Unbound storage scope", STAR_UNSUPPORTED);
        auto project = string(scope.at("project"), 120);
        auto bound = string(scope.at("owner"), 120);
        auto* prod = v.project.production();
        current(prod && project == prod->project_id());
        if (kind == "project")
            current(bound == project);
        if (kind == "person")
            current(std::ranges::count(prod->people(), bound, &Person::id) == 1);
        if (kind == "task") {
            current(v.project.sheet() != nullptr);
            auto tasks = prod->tasks(v.project.sheet()->data(), v.project.encoding());
            current(std::ranges::count_if(tasks, [&](auto& t) { return t.matched && t.drawing.id == bound; }) == 1);
        }
        owners = {"projects", safe_key(project), kind, safe_key(bound)};
    } else
        require(scope == "session" || scope == "user", "Unbound storage scope", STAR_UNSUPPORTED);
    auto key = identifier(a.at("key"));
    const auto id = std::make_pair(caller.origin, key);
    Json entry;
    if (write) {
        entry = {{"schema", number(a.at("schema"), UINT32_MAX, 1)}, {"value", a.at("value")}};
        require(entry.dump().size() <= 262144, "Storage value too large", STAR_LIMIT);
    }
    if (scope == "session") {
        if (write) {
            if (entry.at("value").is_null())
                memory.erase(id);
            else {
                require(memory.contains(id) || memory.size() < 256, "Session storage limit", STAR_LIMIT);
                memory[id] = entry;
            }
        }
        if (auto it = memory.find(id); it != memory.end())
            return result(it->second);
    } else {
        require(!v.preferences.empty(), "No preferences path", STAR_UNSUPPORTED);
        require(caller.origin.size() <= 120 && key.size() <= 120, "Storage name limit", STAR_LIMIT);
        if (write)
            fs::create_directories(v.preferences);
        auto owner = v.preferences;
        owners.insert(owners.begin(), {"extensions", safe_key(caller.origin)});
        for (const auto& segment : owners) {
            owner /= segment;
            if (!write && fs::symlink_status(owner).type() == fs::file_type::not_found)
                return result({{"value", nullptr}});
            directory(owner);
        }
        auto path = owner / (safe_key(key) + ".json");
        auto type = fs::symlink_status(path).type();
        require(type == fs::file_type::regular || type == fs::file_type::not_found, "Invalid storage entry",
                RETAS_DENIED);
        if (write) {
            if (entry.at("value").is_null())
                fs::remove(path);
            else {
                auto text = entry.dump();
                write_file_atomic(path, {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
                return result(entry);
            }
        } else if (type == fs::file_type::regular) {
            auto bytes = read_packet_file(path, 262144);
            return result(parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()}));
        }
    }
    return result({{"value", nullptr}});
}
star::Result Session::State::files(View& v, const PluginCaller& c, const std::string& method, const Json& a,
                                   const std::vector<uint8_t>&) {
    auto entry = lookup(v, c, a);
    require(entry.grant == STAR_FORMATS, "Expected a format provider");
    auto path = path_of(string(a.at("path")));
    auto options = a.value("options", Json::object());
    require(options.is_object(), "Invalid options");
    const bool decoder = entry.kind == "format" || entry.kind == "codec";
    if (method == "file.probe" || method == "file.thumbnail") {
        require(fs::is_regular_file(fs::symlink_status(path)), "Select a regular file");
        auto size = fs::file_size(path);
        if (method == "file.probe") {
            fields(a, {"session", "plugin", "id", "version", "path", "options"});
            require(decoder || entry.kind == "container", "Expected a reader");
            std::ifstream source(path, std::ios::binary);
            std::vector<uint8_t> head(std::min<uintmax_t>(size, 4096));
            require(source.good() &&
                        (head.empty() || bool(source.read(reinterpret_cast<char*>(head.data()), head.size()))),
                    "Unable to read signature", RETAS_FAILED);
            auto r = v.plugins->invoke(
                entry, result({{"operation", "probe"}, {"size", size}, {"options", options}}, std::move(head)).packet,
                STAR_FORMATS);
            if (!r)
                return r;
            require(r.packet.data.empty(), "Unexpected probe bytes");
            auto info = parse(r.packet.json);
            real(info.at("confidence"), 0, 1);
            return result(info);
        }
        fields(a, {"session", "plugin", "id", "version", "path", "options", "maxWidth", "maxHeight", "metadataOnly"});
        require(entry.kind == "thumbnail", "Expected a thumbnail provider");
        const auto width = number(a.at("maxWidth"), 2048, 1), height = number(a.at("maxHeight"), 2048, 1);
        bool metadata = a.contains("metadataOnly") && boolean(a.at("metadataOnly"));
        auto file = read_packet_file(path, STAR_DATA_LIMIT);
        auto r = v.plugins->invoke(
            entry,
            result({{"operation", "thumbnail"}, {"maxWidth", width}, {"maxHeight", height}, {"options", options}},
                   std::move(file))
                .packet,
            STAR_FORMATS);
        if (!r)
            return r;
        auto info = parse(r.packet.json);
        auto w = number(info.at("width"), width, 1), h = number(info.at("height"), height, 1);
        require(info.at("format") == "rgba8" && r.packet.data.size() == w * h * 4 &&
                    (!info.contains("stride") || number(info.at("stride")) == w * 4),
                "Invalid thumbnail");
        return result({{"width", w}, {"height", h}, {"format", "rgba8"}, {"stride", w * 4}},
                      metadata ? std::vector<uint8_t>{} : std::move(r.packet.data));
    }
    if (method == "file.export")
        fields(a, {"session", "plugin", "id", "version", "path", "options", "surface"});
    else
        fields(a, {"session", "plugin", "id", "version", "path", "options"});
    require(!entry.streaming && (decoder || (method == "file.export" && entry.kind == "export")),
            "Expected an image format provider");
    writable(v);
    auto& p = v.project;
    require(p.active_id() && !p.blank(), "No active drawing", RETAS_DENIED);
    auto key = target(p, p.active_id());
    auto& doc = p.active().document->data;
    auto* plane = doc.active_plane();
    const auto surface = a.value("surface", "plane");
    const bool composite = surface == "composite";
    require(composite || (plane && plane->raster), "Requires a paint plane", STAR_UNSUPPORTED);
    const auto w = composite ? doc.base.width() : plane->raster->width,
               h = composite ? doc.base.height() : plane->raster->height;
    require(w > 0 && h > 0 && uint64_t(w) * h <= STAR_DATA_LIMIT / 4, "Plane too large", STAR_LIMIT);
    auto invoke = [&](std::string op, std::vector<uint8_t> bytes) {
        auto j = Json{{"operation", op}, {"media", "image"}, {"format", "rgba8"},
                      {"width", w},      {"height", h},      {"options", options}};
        return v.plugins->invoke(entry, {j.dump(), std::move(bytes)}, STAR_FORMATS);
    };
    if (method == "file.import") {
        require(fs::is_regular_file(fs::symlink_status(path)), "Select a regular file");
        auto file = read_packet_file(path, STAR_DATA_LIMIT);
        auto probe = invoke("probe", {file.begin(), file.begin() + std::min<size_t>(4096, file.size())});
        if (!probe)
            return probe;
        require(real(parse(probe.packet.json).at("confidence"), 0, 1) > 0, "Unrecognized input", STAR_UNSUPPORTED);
        auto decoded = invoke("decode", std::move(file));
        if (!decoded)
            return decoded;
        auto header = parse(decoded.packet.json);
        require(number(header.at("width")) == unsigned(w) && number(header.at("height")) == unsigned(h) &&
                    header.at("format") == "rgba8" && decoded.packet.data.size() == size_t(w) * h * 4 &&
                    (!header.contains("stride") || number(header.at("stride")) == size_t(w) * 4),
                "Invalid decoded tile");
        auto op = Json{{"op", "pixels"}, {"x", 0}, {"y", 0}, {"width", w}, {"height", h}, {"offset", 0}};
        return document(v, c, "document.edit",
                        {{"target", key}, {"label", entry.title}, {"operations", Json::array({op})}},
                        decoded.packet.data);
    }
    require(fs::symlink_status(path).type() == fs::file_type::not_found, "Destination exists", STAR_CONFLICT);
    auto pixels =
        document(v, c, "document.read",
                 {{"target", key}, {"surface", surface}, {"x", 0}, {"y", 0}, {"width", w}, {"height", h}}, {});
    auto encoded = invoke("encode", std::move(pixels.packet.data));
    if (!encoded)
        return encoded;
    require(!encoded.packet.data.empty(), "Empty encoded file");
    storage_detail::write_new_checked(path, encoded.packet.data, {});
    return result({{"bytes", encoded.packet.data.size()}});
}
}  // namespace retas::studio::sdk
