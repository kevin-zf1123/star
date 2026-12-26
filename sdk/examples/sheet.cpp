#include <retas/star_provider.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <set>

namespace {
using Json = nlohmann::json;
star::Result reply(const Json& j) {
    return {RETAS_OK, {j.dump(), {}}};
}
struct Sheet {
    star::Host host;
    explicit Sheet(const star_host_v2& table) : host(table) {}
    star::Result editor(const std::string& method, const Json& params) {
        return host.request(Json{{"method", method}, {"params", params}}.dump());
    }
    star::Result command(const std::string& id) {
        auto r = editor("project.get", Json::object());
        if (!r)
            return r;
        auto ctx = Json::parse(r.packet.json);
        auto f = ctx.at("frame").get<size_t>(), total = ctx.at("frames").get<size_t>();
        if (f >= total || ctx.at("unbound") == true)
            return {STAR_UNSUPPORTED, {}};
        Json query = {{"session", ctx.at("session")}, {"bank", ctx.at("bank")}, {"track", ctx.at("track")}};
        auto where = query;
        query["first"] = f;
        query["count"] = std::min<size_t>(512, total - f);
        auto read = editor("timeline.get", query);
        if (!read)
            return read;
        auto page = Json::parse(read.packet.json);
        const auto& cells = page.at("cells");
        if (id == "next") {
            for (auto& cell : cells)
                if (cell.at("frame") != f && (cell.at("mark") == 1 || cell.at("mark") == 8)) {
                    where["frame"] = cell.at("frame");
                    return editor("project.seek", where);
                }
            return reply({{"message", "No further exposure in this range"}});
        }
        const auto& at = cells.front();
        std::string text = at.at("mark") == 1           ? "Drawing " + at.at("label").get<std::string>()
                           : at.at("mark") == 8         ? "Explicit blank"
                           : at.at("drawing").is_null() ? "Empty"
                                                        : "Hold";
        return reply({{"message", "Frame " + std::to_string(f + 1) + " · " + text}, {"cell", at}});
    }
    star::Result invoke(star::Packet request) {
        auto params = Json::parse(request.json).at("params");
        auto id = params.at("id").get<std::string>();
        if (params.at("kind") == "command")
            return command(id);
        auto& page = params.at("input");
        auto& cells = page.at("cells");
        if (!cells.is_array() || cells.empty() || cells.size() > 512)
            return {RETAS_INVALID, {}};
        Json list = Json::array();
        if (id == "pingpong") {
            for (auto& cell : cells)
                list.push_back(cell.at("frame"));
            for (size_t i = cells.size() - 1; i > 1; --i)
                list.push_back(cells.at(i - 1).at("frame"));
            return reply({{"frames", list}});
        }
        if (id == "ease") {
            for (size_t i = 0; i < cells.size(); ++i) {
                const auto t = double(i) / std::max<size_t>(1, cells.size() - 1);
                list.push_back(t * t * (3. - 2. * t));
            }
            return reply({{"values", list}});
        }
        if (id == "ghosts") {
            auto focus = page.at("options").value("focus", page.at("first").get<size_t>());
            std::set<uint64_t> seen;
            for (auto& cell : cells)
                if (cell.at("frame") == focus && !cell.at("drawing").is_null())
                    seen.insert(cell.at("drawing").get<uint64_t>());
            std::vector<std::pair<size_t, size_t>> closest;
            for (size_t i = 0; i < cells.size(); ++i) {
                auto f = cells.at(i).at("frame").get<size_t>();
                closest.emplace_back(f > focus ? f - focus : focus - f, i);
            }
            std::sort(closest.begin(), closest.end());
            for (auto [distance, i] : closest) {
                auto& cell = cells.at(i);
                if (list.size() == 4)
                    break;
                if (!cell.at("drawing").is_null() && seen.insert(cell.at("drawing").get<uint64_t>()).second)
                    list.push_back({{"frame", cell.at("frame")}, {"opacity", .6 / (1. + distance)}});
            }
            return reply({{"references", list}});
        }
        if (id == "fill") {
            Json last;
            for (auto& cell : cells) {
                if (!cell.at("drawing").is_null())
                    last = cell.at("drawing");
                else if (!last.is_null() && cell.at("mark") == 8)
                    list.push_back({{"frame", cell.at("frame")}, {"drawing", last}});
            }
            return reply({{"proposals", list}});
        }
        if (id == "dialogue") {
            auto& media = page.at("media");
            for (auto& line : media.at("dialogue"))
                list.push_back({{"frame", line.at("frame")}, {"label", line.at("text")}});
            for (auto& track : media.at("tracks")) {
                auto f = track.at("soundStart").get<int>();
                if (track.at("audio") == true && f >= cells.front().at("frame").get<int>() &&
                    f <= cells.back().at("frame").get<int>())
                    list.push_back(
                        {{"frame", f},
                         {"label", track.at("name").get<std::string>().empty() ? "Audio"
                                                                               : track.at("name").get<std::string>()}});
            }
        } else {
            for (size_t i = 0; i < cells.size(); ++i) {
                const auto& cell = cells.at(i);
                if (id == "empty" && cell.at("drawing").is_null() && (!i || !cells.at(i - 1).at("drawing").is_null()))
                    list.push_back({{"frame", cell.at("frame")}, {"label", "No drawing"}, {"rgba", 0xf79a47ffu}});
                if (cell.at("mark") != 1)
                    continue;
                if (id == "keys")
                    list.push_back({{"frame", cell.at("frame")}, {"label", cell.at("label")}});
                if (id == "holds") {
                    auto end = i + 1;
                    while (end < cells.size() && cells.at(end).at("mark") != 1 && cells.at(end).at("mark") != 8)
                        ++end;
                    list.push_back({{"frame", cell.at("frame")},
                                    {"last", cells.at(end - 1).at("frame")},
                                    {"label", std::to_string(end - i) + " f"}});
                }
            }
        }
        return reply({{"markers", list}});
    }
};
}  // namespace
extern "C" RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* out) {
    return star::load<Sheet>(host, out);
}
