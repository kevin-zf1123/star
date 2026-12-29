// Advanced Time Sheet by richard. See README.md for the desktop editor and license.
#include <retas/star_provider.hpp>
#include <nlohmann/json.hpp>
#include <optional>
#include <utility>

using Json = nlohmann::json;
#ifdef _WIN32
bool focus_editor(const std::string& session, const std::string& project);
bool launch_editor(const Json& connection);
#endif

namespace {
star::Result notice(std::string message) {
    return {RETAS_OK, {Json{{"message", std::move(message)}}.dump(), {}}};
}

struct TimeSheet {
    star::Host host;
    explicit TimeSheet(const star_host_v2& table) : host(table) {}

    star::Result call(const char* method, const Json& params) {
        return host.request(Json{{"method", method}, {"params", params}}.dump());
    }

    star::Result inspect(const Json& context, const Json& settings, bool advance) {
        using Cell = std::pair<uint64_t, uint64_t>;
        const Cell current{context.at("frame"), context.at("track")};
        const auto& active = context.at("task").at("id");
        const auto& role = settings.at("role");
        std::optional<Cell> next, first;
        Json query{{"session", context.at("session")}, {"limit", 500}};
        std::string summary;
        for (;;) {
            auto reply = call("production.get", query);
            if (!reply)
                return reply;
            auto page = Json::parse(reply.packet.json);
            if (page.at("project") != context.at("project"))
                return {RETAS_STALE, {}};
            if (!advance && summary.empty()) {
                auto& t = page.at("totals");
                summary = "ATS   " + t.at("finished").dump() + " / " + t.at("total").dump();
            }
            for (const auto& task : page.at("tasks")) {
                if (!task.at("matched").get<bool>() || task.at("ambiguous").get<bool>())
                    continue;
                if (task.at("id") == active) {
                    if (!advance) {
                        std::string who = "—";
                        for (auto& person : page.at("people"))
                            if (person.at("id") == task.at("assignee"))
                                who = person.at("name").get<std::string>();
                        return notice(summary + "   ·   " + task.at("name").get<std::string>() +
                                      task.at("label").get<std::string>() + "   " + who +
                                      (task.at("complete").get<bool>() ? "   ✓" : "   ○"));
                    }
                    continue;
                }
                if (!advance || task.at("complete").get<bool>() || (role != "all" && role != task.at("role")))
                    continue;
                // Each task has one stable ID. Repeated exposures never turn
                // into extra stops, even when the current frame is a hold.
                Cell position{task.at("first"), task.at("track")};
                if (!first || position < *first)
                    first = position;
                if (position > current && (!next || position < *next))
                    next = position;
            }
            if (page.at("next").is_null() || (!advance && active.is_null()))
                break;
            query["offset"] = page.at("next");
            query["revision"] = page.at("revision");
        }
        if (!advance)
            return notice(summary);
        if (!next && settings.at("wrap").get<bool>())
            next = first;
        if (!next)
            return notice("没有下一张未完成画张 · No further unfinished drawing");
        return call(
            "project.seek",
            {{"session", context.at("session")}, {"bank", "derived"}, {"frame", next->first}, {"track", next->second}});
    }

    star::Result follow(const Json& ctx, const Json& settings, bool enable) {
        auto read = call("light.get", {{"session", ctx.at("session")}});
        if (!read)
            return read;
        auto table = Json::parse(read.packet.json);
        if (table.at("owner") != ctx.at("drawing"))
            return {RETAS_STALE, {}};
        auto changes = Json::array();
        for (auto& rule : table.at("follows"))
            if (rule.at("slot") == "before" || rule.at("slot") == "after")
                changes.push_back(
                    {{"op", "follow"}, {"slot", rule.at("slot")}, {"mode", "off"}, {"removeGenerated", true}});
        if (enable) {
            if (ctx.at("drawing").is_null())
                return notice("请先选择作画张 · Select a drawing first");
            auto& mode = settings.at("followMode");
            int interval = settings.at("interval");
            auto add = [&](const char* slot, int delta, bool fixed) {
                Json row = {{"op", "follow"},
                            {"scope", settings.at("lightScope")},
                            {"slot", slot},
                            {"set", {{"opacity", settings.at("lightOpacity")}}}};
                if (mode == "original")
                    row["mode"] = "original";
                else if (fixed) {
                    row["mode"] = "fixed";
                    row["drawing"] = ctx.at("drawing");
                } else {
                    row["mode"] = "relative";
                    row["offset"] = delta;
                }
                changes.push_back(std::move(row));
            };
            add("before", -interval, mode == "fixedNext");
            if (mode != "original")
                add("after", interval, mode == "previousFixed");
        }
        if (!changes.empty()) {
            auto r = call("light.batch", {{"session", ctx.at("session")},
                                          {"owner", ctx.at("drawing").is_null() ? Json(0) : ctx.at("drawing")},
                                          {"revision", table.at("revision")},
                                          {"operations", std::move(changes)}});
            if (!r)
                return r;
        }
        return notice(enable ? "已应用透光台跟踪 · Tracking active" : "已停止透光台跟踪 · Tracking stopped");
    }

    star::Result invoke(star::Packet packet) {
        auto envelope = Json::parse(packet.json);
        const auto& params = envelope.at("params");
        const auto& settings = params.at("settings").at("values");
        const auto& id = params.at("id");
        auto r = call("project.get", Json::object());
        if (!r)
            return r;
        auto context = Json::parse(r.packet.json);
        if (id == "follow" || id == "unfollow")
            return follow(context, settings, id == "follow");
        Json args{{"session", context.at("session")}};
        bool linked = !context.at("project").is_null();
        if (id == "refresh") {
            if (settings.at("useFile").get<bool>()) {
                auto path = settings.at("path").get<std::string>();
                if (path.empty())
                    return notice("请先在联动设置中选择 .ats.json · Choose an ATS file in Settings");
                args["path"] = path;
            } else if (!linked) {
                return notice("请先在联动设置中指定律表文件 · Choose an ATS file in Settings");
            }
            if (linked && context.at("project") != "")
                args["project"] = context.at("project");
            auto attached = call("production.attach", args);
            if (!attached)
                return attached;
            return notice("已关联并刷新制作进度 · ATS linked and refreshed");
        }
        if (!linked || context.at("project") == "")
            return notice("请先关联带工程 ID 的律表 · Link an ATS with a project ID first");
#ifdef _WIN32
        if (id == "open") {
            args["reuse"] = focus_editor(context.at("session"), context.at("project"));
            args["client"] = "advanced.timesheet";
            auto connection = call("companion.open", args);
            if (!connection)
                return connection;
            auto link = Json::parse(connection.packet.json);
            link["lightScope"] = settings.at("lightScope");
            link["lightOpacity"] = settings.at("lightOpacity");
            if (link.value("existing", false))
                return notice("高级摄影表已打开 · Advanced Time Sheet is open");
            if (!launch_editor(link)) {
                (void)call("companion.close", {{"session", context.at("session")}});
                return notice("无法启动高级摄影表，请检查安装目录 · Cannot start AdvancedTimeSheet.exe");
            }
            return notice("已启动高级摄影表 · Advanced Time Sheet started");
        }
#endif
        if (id == "status" || id == "next")
            return inspect(context, settings, id == "next");
        return {STAR_UNSUPPORTED, {}};
    }
};
}  // namespace

extern "C" RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* output) {
    return star::load<TimeSheet>(host, output);
}
