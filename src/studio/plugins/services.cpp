#include "session.hpp"
#include <algorithm>

namespace retas::studio::sdk {
namespace {
std::string media_type(const Json& field) {
    auto mime = string(field, 128);
    auto slash = mime.find('/');
    require(slash != mime.npos && slash && slash + 1 < mime.size() && mime.find('/', slash + 1) == mime.npos,
            "Expected a media type");
    identifier(mime.substr(0, slash));
    auto type = mime.substr(slash + 1);
    std::replace(type.begin(), type.end(), '+', '.');
    identifier(type);
    return mime;
}
void asset(const Json& entry) {
    fields(entry, {"key", "title", "mediaType", "bytes"});
    identifier(entry.at("key"));
    string(entry.at("title"), 256);
    media_type(entry.at("mediaType"));
    number(entry.at("bytes"), STAR_DATA_LIMIT);
}
star::Result resources(View& v, const PluginCaller& caller, bool list, const Json& a) {
    auto item = lookup(v, caller, a, "resource");
    Json input;
    if (list) {
        fields(a, {"session", "plugin", "id", "version", "query", "limit", "cursor", "revision"});
        input = {{"operation", "list"},
                 {"query", a.contains("query") ? string(a.at("query"), 256, true) : ""},
                 {"limit", a.contains("limit") ? number(a.at("limit"), 128, 1) : 32}};
        if (a.contains("cursor")) {
            input["cursor"] = string(a.at("cursor"), 512);
            input["revision"] = identifier(a.at("revision"));
        } else if (a.contains("revision"))
            input["revision"] = identifier(a.at("revision"));
    } else {
        fields(a, {"session", "plugin", "id", "version", "key", "revision", "metadataOnly"});
        input = {{"operation", "read"}, {"key", identifier(a.at("key"))}, {"revision", identifier(a.at("revision"))}};
    }
    auto answer = v.plugins->invoke(item, result(input).packet, STAR_SERVICES);
    if (!answer)
        return answer;
    auto out = parse(answer.packet.json);
    identifier(out.at("revision"));
    if (input.contains("revision"))
        current(out.at("revision") == input.at("revision"));
    if (list) {
        fields(out, {"items", "revision", "next"});
        require(answer.packet.data.empty(), "Unexpected resource data");
        const auto& items = out.at("items");
        require(items.is_array() && items.size() <= number(input.at("limit")), "Resource page too long");
        std::set<std::string> keys;
        for (auto& entry : items) {
            asset(entry);
            require(keys.insert(identifier(entry.at("key"))).second, "Duplicate resource");
        }
        if (!out.at("next").is_null()) {
            string(out.at("next"), 512);
            require(!items.empty() && (!input.contains("cursor") || out.at("next") != input.at("cursor")),
                    "Empty or repeated page");
        }
    } else {
        fields(out, {"revision", "item"});
        const auto& entry = out.at("item");
        asset(entry);
        current(entry.at("key") == input.at("key"));
        require(number(entry.at("bytes")) == answer.packet.data.size(), "Incorrect asset length");
        if (a.contains("metadataOnly") && boolean(a.at("metadataOnly")))
            answer.packet.data.clear();
    }
    return answer;
}
}  // namespace
star::Result Session::State::services(View& v, const PluginCaller& caller, const std::string& method, const Json& a,
                                      const std::vector<uint8_t>& data) {
    if (method == "services.call") {
        fields(a, {"session", "plugin", "id", "version", "input"});
        auto item = lookup(v, caller, a, "service");
        require(a.at("input").is_object(), "Expected a service object");
        return v.plugins->invoke(item, {a.at("input").dump(), data}, caller.grants);
    }
    require(data.empty(), "Unexpected service bytes");
    if (method.starts_with("resources."))
        return resources(v, caller, method == "resources.list", a);
    fields(a, {"session", "plugin", "id", "version", "options"});
    const bool workflow = method == "workflow.plan";
    auto item = lookup(v, caller, a, workflow ? "workflow" : "check");
    auto options = a.value("options", Json::object());
    require(options.is_object(), "Expected local options");
    auto all = v.plugins->entries();
    auto found = std::ranges::find(all, item.plugin, &PluginInfo::id);
    current(found != all.end() && found->activation == item.activation);
    PluginCaller reader{"plugin:" + item.plugin, found->capabilities & caller.grants & phase_grants(item.kind),
                        item.activation};
    auto ctx = context(v, reader, Json::object());
    auto answer =
        v.plugins->invoke(item, result({{"context", ctx}, {"options", options}}).packet, reader.grants | STAR_SERVICES);
    if (!answer)
        return answer;
    require(answer.packet.data.empty(), "Unexpected service reply data");
    auto out = parse(answer.packet.json);
    if (workflow) {
        fields(out, {"steps"});
        auto& steps = out.at("steps");
        require(steps.is_array() && steps.size() <= 256, "Invalid workflow length");
        for (auto& step : steps)
            step = check_step(v, caller, step);
    } else {
        fields(out, {"findings"});
        auto& findings = out.at("findings");
        require(findings.is_array() && findings.size() <= 1024, "Too many findings");
        for (auto& f : findings) {
            fields(f, {"code", "severity", "message", "drawing", "cell"});
            auto severity = identifier(f.at("severity"));
            require(severity == "info" || severity == "warning" || severity == "error", "Invalid severity");
            identifier(f.at("code"));
            string(f.at("message"), 1024);
            if (f.contains("drawing")) {
                grant(reader, STAR_DOCUMENT_READ);
                (void)v.project.drawing(number(f.at("drawing"), UINT64_MAX, 1));
            }
            if (f.contains("cell")) {
                grant(reader, STAR_TIMELINE_READ);
                const auto& cell = f.at("cell");
                fields(cell, {"bank", "track", "frame"});
                require(v.project.sheet() && number(cell.at("frame")) < size_t(v.project.frame_count()) &&
                            number(cell.at("track")) <
                                layers(v.project.sheet()->data(), bank_of(cell.at("bank"))).size(),
                        "Invalid issue location");
            }
        }
    }
    return result(out);
}
}  // namespace retas::studio::sdk
