#include "session.hpp"
#include "bridge.hpp"
#include "catalog.hpp"
#include <algorithm>
#include <array>

namespace retas::studio::sdk {
namespace {
// A declared optional dependency leaves its consumer usable even when its
// provider is absent. Calls must still respect the consumer's release range.
bool available(Plugins& plugins, const PluginCaller& caller, const Contribution& offered) {
    if (!caller.activation || caller.activation == offered.activation || offered.kind != "service")
        return true;
    auto entries = plugins.entries();
    auto from = std::ranges::find(entries, caller.activation, &PluginInfo::activation);
    if (from == entries.end())
        return false;
    for (auto& requirement : from->details->requirements) {
        if (requirement.plugin != offered.plugin || (!requirement.service.empty() && requirement.service != offered.id))
            continue;
        auto target = std::ranges::find(entries, offered.activation, &PluginInfo::activation);
        if (target == entries.end() || !requirement.accepts(*target))
            return false;
    }
    return true;
}
}  // namespace
Contribution lookup(View& view, const PluginCaller& caller, const Json& ref, std::string_view kind) {
    require(view.plugins, "No native plugin manager", STAR_UNSUPPORTED);
    auto plugin = identifier(ref.at("plugin")), id = identifier(ref.at("id"));
    auto version = number(ref.at("version"), UINT32_MAX, 1);
    auto active = view.plugins->contributions(kind);
    for (auto& item : active)
        if (item.plugin == plugin && item.id == id && item.version == version) {
            require(item.published || caller.activation == item.activation, "Private contribution", RETAS_DENIED);
            require(item.kind != "event" && item.grant != RETAS_UI, "Reserved host callback", RETAS_DENIED);
            grant(caller, item.grant);
            require(available(*view.plugins, caller, item), "Service outside the declared dependency range",
                    STAR_UNSUPPORTED);
            return item;
        }
    throw Error(STAR_UNSUPPORTED, "Provider or version unavailable");
}
namespace {
constexpr std::array<std::string_view, 7> native{"previous", "next", "undo", "redo", "pen", "eraser", "bucket"};
bool enabled(const View& v, const PluginCaller& c, unsigned op) {
    const auto& p = v.project;
    if (v.busy || v.work.valid() || !p.active_id())
        return false;
    if (op == RETAS_NEXT || op == RETAS_PREVIOUS)
        return true;
    if (!p.editable())
        return false;
    if (op == RETAS_UNDO || op == RETAS_REDO)
        return c.has(STAR_DOCUMENT_READ | STAR_DOCUMENT_WRITE) &&
               (op == RETAS_UNDO ? p.active().document->can_undo() : p.active().document->can_redo());
    return bool(v.command);
}
star::Result run(View& v, const PluginCaller& c, const Json& key, const Json& args) {
    fields(key, {"plugin", "id", "version"});
    require(args.is_object(), "Expected arguments");
    if (key.at("plugin") != "star") {
        auto item = lookup(v, c, key, "command");
        return v.plugins->invoke(item, {args.dump(), {}}, c.grants);
    }
    fields(args, {});
    auto id = identifier(key.at("id"));
    auto it = std::ranges::find(native, id);
    require(it != native.end() && number(key.at("version")) == 1, "Unknown command", STAR_UNSUPPORTED);
    const unsigned op = unsigned(it - native.begin()) + 1;
    require(enabled(v, c, op), "Command unavailable", RETAS_DENIED);
    auto& p = v.project;
    if (op == RETAS_UNDO || op == RETAS_REDO) {
        if (v.history)
            return {v.history(op == RETAS_REDO), {}};
        if (op == RETAS_REDO)
            p.active().document->redo();
        else
            p.active().document->undo();
    } else if (v.command)
        return {v.command(op), {}};
    else {
        p.step(op == RETAS_PREVIOUS ? -1 : 1);
        auto pos = p.locate(p.active_id(), v.bank);
        v.unbound = !pos;
        if (pos) {
            v.bank = pos->bank;
            v.track = pos->track;
            v.frame = pos->frame;
        }
    }
    refresh(v);
    return ok();
}
}  // namespace
Json check_step(View& view, const PluginCaller& caller, const Json& step) {
    fields(step, {"command", "args"});
    const auto& key = step.at("command");
    fields(key, {"plugin", "id", "version"});
    Json args = step.at("args");
    if (key.at("plugin") == "star") {
        fields(args, {});
        auto it = std::ranges::find(native, identifier(key.at("id")));
        require(it != native.end() && number(key.at("version")) == 1, "Unknown command", STAR_UNSUPPORTED);
    } else {
        auto item = lookup(view, caller, key, "command");
        args = arguments(item, std::move(args));
    }
    return {{"command", key}, {"args", std::move(args)}};
}
star::Result Session::State::extension(View& v, const PluginCaller& caller, const std::string& method, const Json& a,
                                       const std::vector<uint8_t>& data) {
    if (method == "extensions.list" || method == "commands.list") {
        const bool commands = method == "commands.list";
        fields(a, {"session", "kind"});
        auto kind = commands ? "command" : a.value("kind", "");
        Json items = Json::array();
        if (commands)
            for (size_t i = 0; i < native.size(); ++i)
                items.push_back({{"plugin", "star"},
                                 {"id", native[i]},
                                 {"version", 1},
                                 {"arguments", Json::object()},
                                 {"enabled", enabled(v, caller, unsigned(i + 1))}});
        if (v.plugins)
            for (auto& item : v.plugins->contributions(kind)) {
                if (!caller.has(item.grant) || (!item.published && item.activation != caller.activation))
                    continue;
                if (!available(*v.plugins, caller, item))
                    continue;
                auto desc = parse(item.descriptor);
                desc["plugin"] = item.plugin;
                desc["version"] = item.version;
                desc["enabled"] = true;
                items.push_back(std::move(desc));
            }
        return result({{"items", std::move(items)}});
    }
    if (method == "extensions.invoke") {
        fields(a, {"session", "plugin", "id", "version", "input"});
        auto item = lookup(v, caller, a);
        require(a.at("input").is_object(), "Invalid provider input");
        return v.plugins->invoke(item, {a.at("input").dump(), data}, caller.grants);
    }
    if (method == "commands.run") {
        fields(a, {"session", "command", "args"});
        return run(v, caller, a.at("command"), a.at("args"));
    }
    if (method == "actions.run") {
        fields(a, {"session", "steps"});
        const auto& steps = a.at("steps");
        require(steps.is_array() && steps.size() <= 256, "Invalid action length");
        size_t index = 0;
        for (const auto& step : steps) {
            auto reply = checked([&] {
                fields(step, {"command", "args"});
                return run(v, caller, step.at("command"), step.at("args"));
            });
            if (!reply)
                return result({{"step", index}, {"error", parse(reply.packet.json)}}, {}, reply.status);
            ++index;
        }
        return result({{"completed", index}});
    }
    throw Error(STAR_UNSUPPORTED, "Unknown action");
}
void Session::State::poll_jobs() {
    for (auto it = jobs.begin(); it != jobs.end();) {
        auto& j = *it->second;
        if (Clock::now() - j.access > std::chrono::seconds(300)) {
            it = jobs.erase(it);
            continue;
        }
        if (!j.ready && ready(j.worker)) {
            auto answer = j.worker.get();
            if (j.image && answer && !j.cancel) {
                answer = checked([&] {
                    const auto header = parse(answer.packet.json);
                    const auto& rect = j.image->edit.at("operations").at(0);
                    require(
                        header.at("format") == "rgba8" && answer.packet.data.size() == j.image->bytes &&
                            (!header.contains("width") || number(header.at("width")) == number(rect.at("width"))) &&
                            (!header.contains("height") || number(header.at("height")) == number(rect.at("height"))) &&
                            (!header.contains("stride") ||
                             number(header.at("stride")) == number(rect.at("width")) * 4) &&
                            (!header.contains("bytes") || number(header.at("bytes")) == j.image->bytes),
                        "Invalid image result");
                    return std::move(answer);
                });
            }
            j.ready = j.cancel ? star::Result{STAR_CANCELLED, {}} : std::move(answer);
            emit("job.finished", STAR_JOBS,
                 {{"job", it->first}, {"status", j.ready->status}, {"origin", j.owner.origin}}, j.owner);
        }
        ++it;
    }
}
star::Result Session::State::job(View& v, const PluginCaller& caller, const std::string& method, const Json& a,
                                 const std::vector<uint8_t>& data) {
    poll_jobs();
    if (method == "job.start") {
        fields(a, {"session", "plugin", "id", "version", "input"});
        require(jobs.size() < 4, "Job limit", STAR_LIMIT);
        auto item = lookup(v, caller, a);
        require(item.kind != "command", "Commands require the editor", RETAS_DENIED);
        require(a.at("input").is_object(), "Invalid job input");
        auto input = star::Packet{a.at("input").dump(), data};
        auto all = v.plugins->entries();
        auto found = std::ranges::find(all, item.plugin, &PluginInfo::id);
        current(found != all.end() && found->activation == item.activation);
        auto executable = v.plugins->executable();
        require(!executable.empty(), "No job helper", STAR_UNSUPPORTED);
        auto j = std::make_unique<PendingJob>();
        j->provider = item.activation;
        j->owner = caller;
        j->access = Clock::now();
        auto id = std::to_string(++next_job);
        j->worker = std::async(std::launch::async,
                               [item, info = *found, input = std::move(input), executable, stop = j->stop.get_token()] {
                                   return checked([&] {
                                       retas_host_v1 empty{};
                                       extension::Remote isolated(executable, info, empty, nullptr, stop);
                                       return isolated.invoke(item, input, 0);
                                   });
                               });
        jobs.emplace(id, std::move(j));
        return result({{"job", id}});
    }
    if (method == "job.poll")
        fields(a, {"session", "job", "metadataOnly"});
    else
        fields(a, {"session", "job"});
    const bool metadata = a.contains("metadataOnly") && boolean(a.at("metadataOnly"));
    auto it = jobs.find(identifier(a.at("job")));
    current(it != jobs.end() && same(it->second->owner, caller));
    auto& j = *it->second;
    if (j.image && method != "job.release")
        grant(caller, j.image->grants);
    j.access = Clock::now();
    if (method == "job.release") {
        require(j.ready.has_value(), "Job is still running", STAR_BUSY);
        jobs.erase(it);
        return ok();
    }
    if (method == "job.cancel" && !j.ready) {
        require(!j.publishing, "Publication has already started", STAR_CONFLICT);
        j.cancel = true;
        j.stop.request_stop();
        j.worker.wait();
        poll_jobs();
    }
    if (!j.ready)
        return result({{"state", "running"}});
    const auto& out = *j.ready;
    return result({{"state", out.status == STAR_CANCELLED ? "cancelled"
                             : out                        ? "complete"
                                                          : "failed"},
                   {"status", out.status},
                   {"bytes", out.packet.data.size()},
                   {"result", parse(out.packet.json)}},
                  metadata ? std::vector<uint8_t>{} : out.packet.data);
}
}  // namespace retas::studio::sdk
