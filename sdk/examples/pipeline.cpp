#include <retas/star_provider.hpp>
#include <nlohmann/json.hpp>
#include <array>
#include <algorithm>

namespace {
using Json = nlohmann::json;
using Pixels = std::vector<uint8_t>;
star::Result reply(const Json& j, Pixels bytes = {}) {
    return {RETAS_OK, {j.dump(), std::move(bytes)}};
}
struct Ink {
    const char* id;
    const char* title;
    std::array<uint8_t, 4> rgba;
    Json item() const { return {{"key", id}, {"title", title}, {"mediaType", "application/x-rgba8"}, {"bytes", 4}}; }
};
constexpr Ink palette[] = {{"key", "Key drawing", {207, 57, 49, 255}},
                           {"between", "Inbetween", {41, 109, 206, 255}},
                           {"done", "Checked", {0, 143, 94, 255}}};
star::Result inks(const Json& a) {
    const std::string revision = "palette.1";
    if (a.contains("revision") && a.at("revision") != revision)
        return {RETAS_STALE, {}};
    if (a.at("operation") == "list") {
        auto query = a.at("query").get<std::string>();
        auto limit = a.at("limit").get<size_t>();
        auto offset = std::stoul(a.value("cursor", "0"));
        auto entries = Json::array();
        Json next = nullptr;
        for (size_t i = offset; i < std::size(palette); ++i) {
            if (std::string(palette[i].title).find(query) == std::string::npos)
                continue;
            if (entries.size() == limit) {
                next = std::to_string(i);
                break;
            }
            entries.push_back(palette[i].item());
        }
        return reply({{"items", entries}, {"revision", revision}, {"next", next}});
    }
    for (const auto& ink : palette)
        if (a.at("key") == ink.id)
            return reply({{"item", ink.item()}, {"revision", revision}}, {ink.rgba.begin(), ink.rgba.end()});
    return {STAR_UNSUPPORTED, {}};
}
struct Pipeline {
    star::Host host;
    explicit Pipeline(const star_host_v2& table) : host(table) {}
    star::Result call(const std::string& method, const Json& arguments) {
        return host.request(Json{{"method", method}, {"params", arguments}}.dump());
    }
    star::Result invoke(star::Packet request) {
        auto params = Json::parse(request.json).at("params");
        auto& id = params.at("id");
        auto& a = params.at("input");
        if (id == "inks")
            return inks(a);
        if (id == "report") {
            auto context = call("project.get", Json::object());
            if (!context)
                return context;
            return call("services.call", {{"session", Json::parse(context.packet.json).at("session")},
                                          {"plugin", "studio.sample.workbench"},
                                          {"id", "stats"},
                                          {"version", 1},
                                          {"input", Json::object()}});
        }
        if (id == "proof") {
            auto steps = Json::array();
            for (auto name : {"opacity", "inspect"}) {
                Json args = Json::object();
                if (std::string(name) == "opacity")
                    args["value"] = a.at("options").value("opacity", 60.);
                steps.push_back({{"command", {{"plugin", "studio.sample.workbench"}, {"id", name}, {"version", 1}}},
                                 {"args", args}});
            }
            return reply({{"steps", steps}});
        }
        if (id != "exposures")
            return {STAR_UNSUPPORTED, {}};
        const auto& ctx = a.at("context");
        if (!ctx.contains("timingRevision"))
            return {RETAS_DENIED, {}};
        auto findings = Json::array();
        auto first = a.at("options").value("first", 0u);
        auto total = ctx.at("frames").get<unsigned>();
        if (first >= total)
            return {RETAS_INVALID, {}};
        auto range = call("timeline.get", {{"session", ctx.at("session")},
                                           {"track", ctx.at("track")},
                                           {"bank", ctx.at("bank")},
                                           {"first", first},
                                           {"count", std::min(512u, total - first)}});
        if (!range)
            return range;
        auto sheet = Json::parse(range.packet.json);
        bool blank = false;
        for (auto& cell : sheet.at("cells")) {
            if (cell.at("drawing").is_null() && !blank) {
                Json location = {{"bank", ctx.at("bank")}, {"track", ctx.at("track")}, {"frame", cell.at("frame")}};
                findings.push_back({{"code", "empty"},
                                    {"severity", "warning"},
                                    {"message", "No drawing in this exposure"},
                                    {"cell", location}});
            }
            blank = cell.at("drawing").is_null();
        }
        return reply({{"findings", findings}});
    }
};
}  // namespace
extern "C" RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* out) {
    return star::load<Pipeline>(host, out);
}
