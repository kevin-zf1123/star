#pragma once
#include "support.hpp"
#include "retas/studio/sdk.hpp"
#include "retas/studio/session.hpp"
#include "../../src/studio/media/spider.hpp"
#include "../../src/studio/plugins/protocol.hpp"
#include "retas/vector_color_metadata.hpp"
#include <iostream>
#include <thread>

using namespace retas;
using namespace retas::studio;
using Json = nlohmann::json;
namespace {
constexpr auto sample = "studio.sample.workbench";
Json ref(std::string id) {
    return {{"plugin", sample}, {"id", id}, {"version", 1}};
}
struct Fixture {
    Project project;
    std::future<WrittenProduction> work;
    sdk::Session session;
    Plugins plugins;
    sdk::View view;
    PluginCaller caller{"client:fixture", ~0u};
    std::string token;
    Fixture(Project p, const fs::path& folder, const fs::path& host, PluginMode mode = PluginMode::SeparateProcess)
        : project(std::move(p)),
          plugins({{},
                   {},
                   {},
                   [this](const auto& c, const auto& packet) { return session.call(view, c, packet); },
                   [this](uint64_t n) { session.unload(n); }},
                  host),
          view{project, work, &plugins} {
        plugins.scan(folder);
        refused([&] { plugins.enable(sample, RETAS_COMMANDS, mode); }, "insufficient permissions");
        plugins.enable(sample, ~0u, mode);
        token = get("project.get").at("session").get<std::string>();
        session.poll(view);
    }
    star::Result call(std::string method, Json args = Json::object(), std::vector<uint8_t> data = {},
                      int expected = RETAS_OK) {
        if (method != "project.get" && method != "system.describe")
            args["session"] = token;
        auto r = session.call(view, caller, {Json{{"method", method}, {"params", args}}.dump(), std::move(data)});
        if (r.status != expected)
            throw std::runtime_error(method + " returned " + std::to_string(r.status) + " instead of " +
                                     std::to_string(expected) + " " + r.packet.json);
        return r;
    }
    Json get(std::string method, Json args = Json::object(), int status = RETAS_OK) {
        return Json::parse(call(method, std::move(args), {}, status).packet.json);
    }
    Json target() { return get("document.get").at("target"); }
    Json command(std::string name, Json args = Json::object(), int status = RETAS_OK) {
        return get("commands.run", {{"command", ref(name)}, {"args", args}}, status);
    }
    Json stats() {
        auto query = ref("stats");
        query["input"] = Json::object();
        return get("extensions.invoke", query);
    }
    void wait() {
        require(work.valid(), "missing pending publication");
        project.finish_production(work.get());
        session.published(project);
        session.poll(view);
    }
};
}  // namespace
