#include "session.hpp"
#include "../paths.hpp"

namespace retas::studio::sdk {
namespace {
// A production companion can navigate and match drawings. It cannot use
// commands.run, start other extensions, edit exposure timing or pick files.
constexpr std::string_view operations[] = {
    "project.get",  "project.drawings", "project.seek", "production.get", "production.resolve", "production.attach",
    "timeline.get", "light.get",        "light.list",   "light.page",     "light.alignment",    "light.align",
    "light.set",    "light.add",        "light.remove", "light.update",   "light.move",         "light.replace",
    "light.follow", "light.batch",      "light.clear",  "light.restore"};
constexpr std::string_view optional[] = {"events.read",       "light.import",        "production.patch",
                                         "production.people", "production.metadata", "production.status"};
constexpr unsigned delegated = unsigned(RETAS_COMMANDS) | STAR_DOCUMENT_READ | STAR_TIMELINE_READ |
                               STAR_TIMELINE_WRITE | STAR_FILE_READ | STAR_PRODUCTION_READ | STAR_PRODUCTION_WRITE |
                               STAR_EVENTS;
}  // namespace

star::Result Session::State::companion(View& v, const PluginCaller& caller, const std::string& method,
                                       const Json& args) {
    require(caller.activation && v.plugins, "Companions require an active plugin", RETAS_DENIED);
    auto entries = v.plugins->entries();
    auto owner = std::ranges::find(entries, caller.activation, &PluginInfo::activation);
    require(owner != entries.end() && owner->active && caller.origin == "plugin:" + owner->id &&
                !(caller.grants & ~owner->capabilities),
            "Invalid companion owner", RETAS_DENIED);
    if (method == "companion.close") {
        fields(args, {"session"});
        forget_follows("companion:" + std::to_string(caller.activation) + ":");
        companions.erase(caller.activation);
        return ok();
    }
    fields(args, {"session", "client", "reuse", "operations"});
    writable(v);
    auto& p = v.project;
    require(!p.packed() && !p.package_member(), "Use a loose ATS file outside a package", STAR_UNSUPPORTED);
    require(source && !source->project_id().empty() && !p.production_path().empty(), "Attach an identified ATS first",
            STAR_UNSUPPORTED);
    require(companions.contains(caller.activation) || companions.size() < 4, "Companion limit reached", STAR_LIMIT);
    auto client = identifier(args.at("client"));
    std::set<std::string> extra;
    if (args.contains("operations")) {
        const auto& requested = args.at("operations");
        require(requested.is_array() && requested.size() <= std::size(optional), "Invalid companion methods");
        for (auto& item : requested) {
            const auto method = identifier(item);
            require(std::ranges::find(optional, method) != std::end(optional) && extra.insert(method).second,
                    "Invalid companion method", RETAS_DENIED);
        }
    }
    if (args.contains("reuse") && boolean(args.at("reuse"))) {
        auto it = companions.find(caller.activation);
        if (it != companions.end() && it->second.client == client && it->second.project == source->project_id() &&
            it->second.path == p.production_path() && it->second.extra == extra && it->second.expires > Clock::now())
            return result({{"existing", true}});
    }
    auto secret = Production::new_id() + Production::new_id();
    auto server = std::make_unique<Endpoint>(EndpointOptions{0, caller.grants & delegated, secret});
    auto response = result({{"port", server->port()},
                            {"token", secret},
                            {"session", token},
                            {"project", source->project_id()},
                            {"path", utf8(p.production_path())},
                            {"sheet", utf8(p.sheet_path())}});
    // Reopening revokes the previous credential, even for the same client.
    forget_follows("companion:" + std::to_string(caller.activation) + ":");
    companions.insert_or_assign(caller.activation,
                                Companion{client, source->project_id(), p.production_path(), std::move(server),
                                          Clock::now() + std::chrono::seconds(60), std::move(extra)});
    return response;
}

void Session::State::poll_companions(Session& session, View& v) {
    if (companions.empty())
        return;
    std::erase_if(companions, [&](const auto& entry) {
        const auto& peer = entry.second;
        if (source && peer.project == source->project_id() && peer.path == v.project.production_path())
            return false;
        forget_follows("companion:" + std::to_string(entry.first) + ":");
        return true;
    });
    for (auto& [activation, peer] : companions) {
        peer.endpoint->poll([&](const PluginCaller& client, const star::Packet& packet) {
            return checked([&]() -> star::Result {
                require(client.origin == "client:" + peer.client, "Unexpected companion client", RETAS_DENIED);
                auto request = parse(packet.json);
                auto method = identifier(request.at("method"));
                // Separate caller identity from CLI clients and plugin grants. The
                // allowlist below also prevents reentrant unload or endpoint creation.
                PluginCaller child{"companion:" + std::to_string(activation) + ":" + peer.client, client.grants};
                peer.expires = Clock::now() + std::chrono::minutes(15);
                if (method == "system.describe") {
                    auto reply = session.call(v, child, packet);
                    if (!reply)
                        return reply;
                    auto info = parse(reply.packet.json);
                    auto& methods = info.at("methods");
                    for (auto it = methods.begin(); it != methods.end();) {
                        auto name = it->get<std::string>();
                        if (name != "system.describe" && !peer.extra.contains(name) &&
                            std::ranges::find(operations, name) == std::end(operations)) {
                            info.at("methodGrants").erase(name);
                            it = methods.erase(it);
                        } else
                            ++it;
                    }
                    return result(std::move(info));
                }
                require(peer.extra.contains(method) || std::ranges::find(operations, method) != std::end(operations),
                        "Not a companion method", RETAS_DENIED);
                if (method == "production.attach") {
                    auto& params = request.at("params");
                    fields(params, {"session", "path", "project"});
                    require(!params.contains("path") || path_of(string(params.at("path"))) == peer.path,
                            "The companion cannot switch the attached ATS", RETAS_DENIED);
                    current(!params.contains("project") || params.at("project") == peer.project);
                    params.erase("path");
                    params["project"] = peer.project;
                    return session.call(v, child, {request.dump(), {}});
                }
                return session.call(v, child, packet);
            });
        });
    }
}
}  // namespace retas::studio::sdk
