#include "protocol.hpp"
#include "preferences.hpp"
#include "catalog.hpp"
#include "../strict_json.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <fstream>
#ifdef _WIN32
#include "../../platform/windows_path.hpp"
#endif

namespace retas::studio::sdk {
namespace {
constexpr std::string_view names[] = {"ui",
                                      "commands",
                                      "draw",
                                      "ui.override",
                                      "tools",
                                      "document.read",
                                      "document.write",
                                      "timeline.read",
                                      "timeline.write",
                                      "production.read",
                                      "production.write",
                                      "events",
                                      "services",
                                      "storage",
                                      "filters",
                                      "formats",
                                      "jobs",
                                      "file.read",
                                      "file.write",
                                      "companion",
                                      "protection",
                                      "workspace",
                                      "project.save",
                                      "system.clipboard"};
static_assert((1u << (std::size(names) - 1)) == STAR_SYSTEM_CLIPBOARD);
const std::map<std::string_view, unsigned> kinds{{"command", RETAS_COMMANDS},
                                                 {"button", RETAS_UI},
                                                 {"toggle", RETAS_UI},
                                                 {"slider", RETAS_UI},
                                                 {"dropdown", RETAS_UI},
                                                 {"panel", RETAS_UI},
                                                 {"widget", RETAS_UI},
                                                 {"overlay", RETAS_UI},
                                                 {"cursor", RETAS_UI},
                                                 {"menu", RETAS_UI},
                                                 {"toolbar", RETAS_UI},
                                                 {"shortcut", RETAS_UI},
                                                 {"event", STAR_EVENTS},
                                                 {"input", STAR_TOOLS},
                                                 {"processor", STAR_TOOLS},
                                                 {"ruler", STAR_TOOLS},
                                                 {"output", STAR_TOOLS},
                                                 {"brush", STAR_TOOLS},
                                                 {"selection", STAR_TOOLS},
                                                 {"vector", STAR_TOOLS},
                                                 {"filter", STAR_FILTERS},
                                                 {"generator", STAR_FILTERS},
                                                 {"blend", STAR_FILTERS},
                                                 {"renderer", STAR_FILTERS},
                                                 {"format", STAR_FORMATS},
                                                 {"codec", STAR_FORMATS},
                                                 {"container", STAR_FORMATS},
                                                 {"thumbnail", STAR_FORMATS},
                                                 {"export", STAR_FORMATS},
                                                 {"track", STAR_TIMELINE_READ},
                                                 {"column", STAR_TIMELINE_READ},
                                                 {"interpolation", STAR_TIMELINE_READ},
                                                 {"playback", STAR_TIMELINE_READ},
                                                 {"review", STAR_TIMELINE_READ},
                                                 {"cue", STAR_TIMELINE_READ},
                                                 {"onion", STAR_TIMELINE_READ},
                                                 {"inbetween", STAR_TIMELINE_READ},
                                                 {"resource", STAR_SERVICES},
                                                 {"service", STAR_SERVICES},
                                                 {"check", STAR_SERVICES},
                                                 {"workflow", STAR_SERVICES}};
void parameter(const Json& schema, const Json* value) {
    fields(schema, {"type", "title", "required", "min", "max", "choices", "default"});
    if (schema.contains("title"))
        string(schema.at("title"), 256);
    auto type = string(schema.at("type"));
    const bool numeric = type == "integer" || type == "number";
    require(numeric || type == "boolean" || type == "string", "Unknown parameter type");
    if (schema.contains("required"))
        (void)boolean(schema.at("required"));
    if (schema.contains("min") || schema.contains("max")) {
        require(numeric, "Only numbers have ranges");
        auto lo = schema.contains("min") ? real(schema.at("min")) : -1e9;
        auto hi = schema.contains("max") ? real(schema.at("max")) : 1e9;
        require(lo <= hi, "Invalid range");
    }
    const auto validate = [&](const Json& v) {
        if (type == "boolean")
            (void)boolean(v);
        else if (type == "string")
            (void)string(v, 4096, true);
        else {
            require(type != "integer" || v.is_number_integer(), "Expected an integer");
            (void)real(v, schema.value("min", -1e9), schema.value("max", 1e9));
        }
    };
    if (schema.contains("choices")) {
        const auto& items = schema.at("choices");
        require(items.is_array() && !items.empty() && items.size() <= 256, "Invalid choices");
        for (const auto& item : items)
            validate(item);
        if (value)
            require(std::ranges::find(items, *value) != items.end(), "Unknown choice");
    }
    if (value)
        validate(*value);
}
void ui(Contribution& c, const Json& f, unsigned mask) {
    if (f.contains("args"))
        require(f.at("args").is_object(), "Expected control arguments");
    if (c.kind == "widget" && f.contains("height"))
        real(f.at("height"), 16, 1024);
    if (c.kind == "shortcut" && f.contains("modifiers"))
        number(f.at("modifiers"), 63);
    if (c.replace) {
        require(c.kind == "button" || c.kind == "slider" || c.kind == "dropdown" || c.kind == "toggle" ||
                    c.kind == "widget",
                "Unsupported replacement control");
        require((mask & STAR_UI_OVERRIDE) &&
                    (c.slot == "star.panel.layers.header" || c.slot == "star.panel.layers.footer" ||
                     c.slot == "star.panel.inspector" || c.slot == "star.panel.tools"),
                "Unsupported replacement or missing ui.override");
    }
    if (c.kind == "panel" || c.kind == "cursor" || c.kind == "overlay")
        return;
    if (c.kind == "widget") {
        require(!c.slot.empty(), "Missing widget slot");
        return;
    }
    if (c.kind == "button" && f.contains("settingsPanel")) {
        require(!c.slot.empty() && !c.replace && !f.contains("command") && !f.contains("args"),
                "A settings button needs one additive slot and no command");
        return;
    }
    c.command = identifier(f.at("command"));
    if (c.kind == "toolbar" && c.slot.empty())
        c.slot = "star.panel.tools";
    if (c.kind == "menu" || c.kind == "toolbar")
        return;
    if (c.kind == "shortcut") {
        (void)string(f.at("key"), 64);
        return;
    }
    require(!c.slot.empty(), "Missing control slot");
    if (c.kind == "slider") {
        double lo = real(f.at("min")), hi = real(f.at("max"));
        require(lo < hi, "Invalid slider range");
        real(f.at("value"), lo, hi);
    } else if (c.kind == "dropdown") {
        const auto& items = f.at("items");
        require(items.is_array() && !items.empty() && items.size() <= 256, "Invalid dropdown");
        for (auto& item : items)
            string(item, 256);
        number(f.at("value"), items.size() - 1);
    } else if (c.kind == "toggle")
        boolean(f.at("value"));
}
}  // namespace

std::vector<uint8_t> read_packet_file(const std::filesystem::path& path, size_t limit) {
    // Measure the opened stream. Replacing a directory entry between stat and
    // open must not let the replacement exceed this operation's memory limit.
#ifdef _WIN32
    std::ifstream input(std::filesystem::path(windows_filesystem::api_path(path)), std::ios::binary | std::ios::ate);
#else
    std::ifstream input(path, std::ios::binary | std::ios::ate);
#endif
    auto length = input.tellg();
    require(input && length >= 0, "Cannot read file", RETAS_FAILED);
    require(uint64_t(length) <= limit, "File exceeds operation limit", STAR_LIMIT);
    std::vector<uint8_t> bytes(static_cast<size_t>(length));
    input.seekg(0);
    if (!bytes.empty())
        input.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
    require(input.good() && input.peek() == std::char_traits<char>::eof() && !input.bad(), "File changed while reading",
            RETAS_STALE);
    return bytes;
}
Json parse(std::string_view text, size_t limit) {
    require(!text.empty(), "Empty request");
    require(text.size() <= limit, "JSON limit", STAR_LIMIT);
    exchange::check_integer_tokens(text);
    std::vector<std::set<std::string>> keys;
    size_t count = 0;
    auto j = Json::parse(text.begin(), text.end(), [&](int depth, Json::parse_event_t event, Json& v) {
        using E = Json::parse_event_t;
        require(depth <= 32 && ++count <= 262144, "JSON nesting or element limit", STAR_LIMIT);
        if (event == E::object_start)
            keys.emplace_back();
        else if (event == E::object_end)
            keys.pop_back();
        else if (event == E::key)
            require(keys.back().insert(v.get<std::string>()).second, "Duplicate JSON member");
        return true;
    });
    require(j.is_object(), "Expected JSON object");
    return j;
}
star::Packet copy(const star_packet_v2* in) {
    require(in && in->json && in->length && (!in->bytes || in->data), "Invalid packet");
    require(in->length <= STAR_JSON_LIMIT && in->bytes <= STAR_DATA_LIMIT, "Packet limit", STAR_LIMIT);
    star::Packet packet;
    packet.json.assign(in->json, in->length);
    (void)parse(packet.json);
    if (in->bytes)
        packet.data.assign(in->data, in->data + in->bytes);
    return packet;
}
unsigned grants(const Json& list) {
    require(list.is_array(), "Expected capability array");
    unsigned bits = 0;
    for (const auto& cap : list) {
        auto name = string(cap, 64);
        auto it = std::ranges::find(names, name);
        require(it != std::end(names), "Unknown capability");
        auto bit = 1u << (it - std::begin(names));
        require(!(bits & bit), "Duplicate capability");
        bits |= bit;
    }
    return bits;
}
unsigned grant_list(std::string_view csv) {
    Json list = Json::array();
    while (!csv.empty()) {
        auto n = csv.find(',');
        list.emplace_back(csv.substr(0, n));
        if (n == csv.npos)
            break;
        csv.remove_prefix(n + 1);
        require(!csv.empty(), "Empty grant");
    }
    return grants(list);
}
std::vector<std::string> grant_names(unsigned mask) {
    std::vector<std::string> list;
    for (size_t i = 0; i < std::size(names); ++i)
        if (mask & (1u << i))
            list.emplace_back(names[i]);
    return list;
}
std::vector<std::string> slots() {
    return {"star.panel.tools",         "star.panel.inspector",       "star.panel.layers.header",
            "star.panel.layers.footer", "star.panel.timeline.header", "star.panel.assignments.footer",
            "star.canvas.overlay",      "star.workspace.statusbar"};
}
unsigned phase_grants(std::string_view kind) {
    if (kind == "command" || kind == "service")
        return ~0u;
    return STAR_DOCUMENT_READ | STAR_TIMELINE_READ | STAR_PRODUCTION_READ | STAR_EVENTS;
}
void manifest(PluginInfo& info, const Json& data) {
    info.abi = unsigned(number(data.at("abi"), STAR_ABI_V2, 1));
    info.capabilities = grants(data.at("capabilities"));
    info.manifest = data.dump();
    info.details = package_details(data);
    if (info.abi == RETAS_ABI_V1) {
        require(!(info.capabilities & ~7u), "Unsupported ABI 1 capability");
        return;
    }
    fields(data, {"abi", "id", "title", "version", "library", "capabilities", "contributes", "requires", "settings",
                  "author", "authors", "tags", "conflicts", "description", "installHint", "platforms"});
    if (data.contains("settings"))
        info.preferences = preference_schema(data.at("settings"), info.capabilities);
    require(identifier(data.at("id")) != "star", "Reserved plugin ID");
    string(data.at("title"), 256);
    const auto& entries = data.at("contributes");
    require(entries.is_array() && !entries.empty() && entries.size() <= 512, "Invalid contribution count");
    std::set<std::string> ids, overrides;
    for (const auto& f : entries) {
        Contribution c;
        c.plugin = info.id;
        c.kind = identifier(f.at("kind"));
        c.id = identifier(f.at("id"));
        c.title = string(f.at("title"), 256);
        require(ids.insert(c.id).second && kinds.contains(c.kind), "Duplicate ID or unknown kind");
        c.grant = kinds.at(c.kind);
        if (f.contains("requiresGrants")) {
            require(c.kind == "command", "Additional grants apply only to commands");
            c.grant |= grants(f.at("requiresGrants"));
        }
        require((info.capabilities & c.grant) == c.grant, "Missing contribution grant");
        if (f.contains("version"))
            c.version = unsigned(number(f.at("version"), UINT32_MAX, 1));
        if (f.contains("public"))
            c.published = boolean(f.at("public"));
        if (f.contains("stream")) {
            require(c.kind == "codec" || c.kind == "container", "Only a codec or container can stream");
            c.streaming = boolean(f.at("stream"));
        }
        if (f.contains("slot"))
            c.slot = string(f.at("slot"), 128);
        if (f.contains("replace"))
            c.replace = boolean(f.at("replace"));
        if (c.replace)
            require(c.grant == RETAS_UI && overrides.insert(c.slot).second, "Invalid or competing replacement");
        if (c.kind == "event") {
            c.topic = string(f.at("topic"), 64);
            const std::map<std::string, unsigned> topics{{"production.changed", STAR_PRODUCTION_READ},
                                                         {"production.receipt", STAR_PRODUCTION_READ},
                                                         {"document.changed", STAR_DOCUMENT_READ},
                                                         {"timeline.changed", STAR_TIMELINE_READ},
                                                         {"light.changed", STAR_TIMELINE_READ},
                                                         {"project.navigationChanged", STAR_TIMELINE_READ},
                                                         {"project.selectionChanged", STAR_TIMELINE_READ},
                                                         {"media.changed", STAR_TIMELINE_READ},
                                                         {"film.changed", STAR_TIMELINE_READ},
                                                         {"project.drawingsChanged", STAR_DOCUMENT_READ},
                                                         {"job.finished", STAR_JOBS},
                                                         {"project.focus", STAR_EVENTS},
                                                         {"document.checkpoint", STAR_DOCUMENT_READ},
                                                         {"settings.changed", RETAS_UI}};
            if (c.topic == "settings.changed")
                require(bool(info.preferences), "Missing settings declaration");
            require(topics.contains(c.topic) && (info.capabilities & topics.at(c.topic)), "Missing topic or grant");
        }
        if (f.contains("settingsPanel")) {
            auto page = identifier(f.at("settingsPanel"));
            require(
                c.kind == "button" && info.preferences &&
                    std::ranges::any_of(info.preferences->panels, [&](auto& panel) { return panel.at("id") == page; }),
                "Unknown settings page or unsupported control");
        }
        if (c.grant == RETAS_UI)
            ui(c, f, info.capabilities);
        if (c.grant == RETAS_UI || c.kind == "event")
            require(!c.published, "Private event or UI entry");
        if (c.kind == "command" && f.contains("arguments")) {
            const auto& args = f.at("arguments");
            require(args.is_object() && args.size() <= 128, "Invalid schema");
            for (auto& [key, schema] : args.items()) {
                identifier(key);
                parameter(schema, schema.contains("default") ? &schema.at("default") : nullptr);
            }
        }
        c.descriptor = f.dump();
        info.contributions.emplace_back(std::move(c));
    }
    const auto native = slots();
    for (const auto& c : info.contributions) {
        auto local = [&](const std::string& id, std::string_view kind) {
            auto it = std::ranges::find(info.contributions, id, &Contribution::id);
            return it != info.contributions.end() && it->kind == kind;
        };
        if (!c.command.empty())
            require(local(c.command, "command"), "Missing local command");
        if (!c.slot.empty())
            require(std::ranges::find(native, c.slot) != native.end() || local(c.slot, "panel"), "Unknown UI slot");
    }
}
Json arguments(const Contribution& c, Json input) {
    require(input.is_object(), "Arguments must be an object");
    auto schema = parse(c.descriptor).value("arguments", Json::object());
    for (const auto& [name, _] : input.items())
        require(schema.contains(name), "Unknown argument");
    for (const auto& [name, item] : schema.items()) {
        if (!input.contains(name) && item.contains("default"))
            input[name] = item.at("default");
        if (input.contains(name))
            parameter(item, &input.at(name));
        else
            require(!item.value("required", false), "Missing argument");
    }
    return input;
}
}  // namespace retas::studio::sdk
