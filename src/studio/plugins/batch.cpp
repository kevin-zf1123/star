#include "session.hpp"
#include "preferences.hpp"
#include "../paths.hpp"
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <sstream>
#include <iostream>
#include <thread>

namespace retas::studio::sdk {
namespace {
volatile std::sig_atomic_t stopped = 0;
void stop(int) {
    stopped = 1;
}
fs::path binary_folder(const char* raw) {
    auto program = path_of(raw);
    if (program.has_parent_path())
        return fs::canonical(program).parent_path();
    auto path = std::getenv("PATH");
    if (path) {
#ifdef _WIN32
        constexpr char separator = ';';
        if (!program.has_extension())
            program += ".exe";
#else
        constexpr char separator = ':';
#endif
        std::istringstream entries(path);
        std::string root;
        while (std::getline(entries, root, separator)) {
            auto file = path_of(root) / program;
            if (!root.empty() && fs::is_regular_file(file))
                return fs::canonical(file).parent_path();
        }
    }
    return fs::absolute(program).parent_path();
}
int run(int argc, char** argv) {
    EndpointOptions endpoint;
    auto token = take_token();
    fs::path project_path, plugins_path, state_path, settings_path,
        helper = binary_folder(argv[0]) /
#ifdef _WIN32
                 "retas_extension_host.exe";
#else
                 "retas_extension_host";
#endif
    std::vector<std::string> enable;
    bool demo = false, check = false;
    unsigned plugin_grants = 0;
    for (int i = 1; i < argc; i++) {
        std::string_view option = argv[i];
        auto value = [&]() -> std::string {
            require(++i < argc, "Missing option value");
            return argv[i];
        };
        if (option == "--sdk-port") {
            auto s = value();
            auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), endpoint.port);
            require(ec == std::errc() && end == s.data() + s.size() && endpoint.port && endpoint.port <= 65535,
                    "Invalid port");
        } else if (option == "--sdk-grants")
            endpoint.grants = grant_list(value());
        else if (option == "--project")
            project_path = path_of(value());
        else if (option == "--sdk-state")
            state_path = path_of(value());
        else if (option == "--settings")
            settings_path = path_of(value());
        else if (option == "--plugins")
            plugins_path = path_of(value());
        else if (option == "--enable-plugin")
            enable.push_back(value());
        else if (option == "--plugin-grants")
            plugin_grants = grant_list(value());
        else if (option == "--helper")
            helper = path_of(value());
        else if (option == "--demo")
            demo = true;
        else if (option == "--check")
            check = true;
        else if (option == "--help") {
            std::cout
                << "star_sdk_host (--project path | --demo) --sdk-grants list [--sdk-port N] "
                   "[--plugins path --enable-plugin id --plugin-grants list] [--sdk-state directory] [--settings profile.json]\n"
                   "star_sdk_host --plugins path --check\n";
            return 0;
        } else
            throw std::invalid_argument("Unknown option");
    }
    if (check) {
        require(!plugins_path.empty(), "Specify --plugins");
        Plugins catalog({});
        catalog.scan(plugins_path);
        auto all = Json::array();
        for (auto& entry : catalog.entries())
            all.push_back(parse(entry.manifest));
        std::cout << all.dump(2) << '\n';
        return 0;
    }
    require(demo == project_path.empty(), "Specify --demo or --project");
    require(endpoint.grants, "Specify --sdk-grants");
    CutSpec spec;
    spec.width = 128;
    spec.height = 96;
    spec.frames = 48;
    spec.drawings = 15;
    spec.hold = 2;
    auto project = demo ? Project::create_cut(spec) : Project::open(project_path);
    if (demo)
        set_exposure(*project.sheet(), ScoreBank::Derived, 0, 36, {Mark::Drawing, "3"}, project.encoding());
    std::future<WrittenProduction> work;
    Session session;
    View view{project, work};
    view.preferences = state_path;
    if (project.sheet()) {
        const auto& g = project.sheet()->data().general;
        view.track = g.current_layer;
        view.frame = g.current_frame;
    }
    auto call = [&](const PluginCaller& caller, const star::Packet& packet) {
        return session.call(view, caller, packet);
    };
    Plugins plugins({{}, {}, {}, call, [&](uint64_t activation) { session.unload(activation); }}, helper);
    view.plugins = &plugins;
    if (!settings_path.empty()) {
        constexpr size_t limit = 32 * 1024 * 1024;
        auto bytes = read_packet_file(settings_path, limit);
        auto profile = parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, limit);
        require(profile.value("application", "") == "STAR", "Expected a STAR profile");
        if (profile.contains("pluginSettings"))
            plugins.configure(preference_records(profile.at("pluginSettings")));
    }
    if (!plugins_path.empty())
        plugins.scan(plugins_path);
    for (auto& id : enable)
        plugins.enable(id, plugin_grants);
    const auto finish = [&] {
        if (!work.valid())
            return;
        try {
            project.finish_production(work.get());
            session.published(project);
        } catch (const std::exception& ex) {
            session.published(project, ex.what());
        }
    };
    session.poll(view);
    if (endpoint.port) {
        endpoint.token = std::move(token);
        Endpoint server(std::move(endpoint));
        std::signal(SIGINT, stop);
        std::signal(SIGTERM, stop);
        std::cout << "ready" << std::endl;
        while (!stopped) {
            if (ready(work))
                finish();
            session.poll(view);
            server.poll(call);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
    } else {
        // Standard input is a trusted local batch script. Each line is independent.
        // Let a script address its own session without hardcoding a runtime token.
        PluginCaller caller{"client:batch", endpoint.grants};
        const auto context = parse(call(caller, {R"({"method":"project.get","params":{}})", {}}).packet.json);
        std::string line;
        while (std::getline(std::cin, line)) {
            auto response = checked([&] {
                auto request = parse(line);
                auto& args = request.at("params");
                if (args.is_object() && !args.contains("session") && request.at("method") != "system.describe")
                    args["session"] = context.at("session");
                return call(caller, {request.dump(), {}});
            });
            finish();
            session.poll(view);
            auto out = Json{{"status", response.status}, {"result", parse(response.packet.json)}};
            if (!response.packet.data.empty())
                out["bytes"] = response.packet.data.size();
            std::cout << out.dump() << std::endl;
        }
    }
    finish();
    return 0;
}
}  // namespace
}  // namespace retas::studio::sdk
int main(int argc, char** argv) {
    try {
        return retas::studio::sdk::run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
