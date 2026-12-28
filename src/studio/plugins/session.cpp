#include "session.hpp"
#include "preferences.hpp"
#include "../media/spider.hpp"
#include <algorithm>
#include <utility>

namespace retas::studio::sdk {
namespace {
struct Method {
    std::string_view name;
    unsigned grant;
};
constexpr unsigned doc = STAR_DOCUMENT_READ | STAR_DOCUMENT_WRITE;
constexpr unsigned time_edit = STAR_TIMELINE_READ | STAR_TIMELINE_WRITE;
constexpr unsigned production_edit = STAR_PRODUCTION_READ | STAR_PRODUCTION_WRITE;
constexpr Method methods[] = {{"system.describe", 0},
                              {"project.get", 0},
                              {"project.seek", RETAS_COMMANDS},
                              {"events.read", STAR_EVENTS},
                              {"production.get", STAR_PRODUCTION_READ},
                              {"production.resolve", STAR_PRODUCTION_READ},
                              {"production.attach", production_edit | STAR_FILE_READ},
                              {"companion.open", STAR_COMPANION | STAR_FILE_READ | STAR_PRODUCTION_READ},
                              {"companion.close", STAR_COMPANION},
                              {"production.create", production_edit},
                              {"production.identify", production_edit},
                              {"production.patch", production_edit},
                              {"production.people", production_edit},
                              {"production.status", STAR_PRODUCTION_READ},
                              {"document.snapshot", STAR_DOCUMENT_READ},
                              {"document.get", STAR_DOCUMENT_READ},
                              {"document.read", STAR_DOCUMENT_READ},
                              {"document.edit", doc},
                              {"document.layer", doc},
                              {"document.selection", doc},
                              {"document.vectors", STAR_DOCUMENT_READ},
                              {"document.vector", doc},
                              {"document.capture", STAR_DOCUMENT_READ | STAR_TIMELINE_READ},
                              {"document.stroke", doc},
                              {"document.history", doc},
                              {"object.get", STAR_DOCUMENT_READ | STAR_STORAGE},
                              {"timeline.get", STAR_TIMELINE_READ},
                              {"timeline.media", STAR_TIMELINE_READ},
                              {"timeline.preview", STAR_TIMELINE_READ},
                              {"timeline.plan", STAR_TIMELINE_READ},
                              {"timeline.move", time_edit},
                              {"timeline.newDrawing", time_edit | doc},
                              {"project.drawings", STAR_DOCUMENT_READ},
                              {"timeline.edit", time_edit},
                              {"timeline.select", time_edit},
                              {"timeline.create", time_edit},
                              {"timeline.history", time_edit},
                              {"stage.edit", time_edit},
                              {"light.add", time_edit},
                              {"light.remove", time_edit},
                              {"stage.get", STAR_TIMELINE_READ},
                              {"stage.key", time_edit},
                              {"light.get", STAR_TIMELINE_READ},
                              {"light.set", time_edit},
                              {"commands.list", RETAS_COMMANDS},
                              {"commands.run", RETAS_COMMANDS},
                              {"actions.run", RETAS_COMMANDS},
                              {"extensions.list", 0},
                              {"extensions.invoke", 0},
                              {"services.call", STAR_SERVICES},
                              {"resources.list", STAR_SERVICES},
                              {"resources.read", STAR_SERVICES},
                              {"checks.run", STAR_SERVICES},
                              {"workflow.plan", unsigned(STAR_SERVICES) | RETAS_COMMANDS},
                              {"tools.run", STAR_TOOLS | doc},
                              {"image.start", STAR_JOBS | STAR_FILTERS | STAR_DOCUMENT_READ},
                              {"image.apply", STAR_JOBS | STAR_FILTERS | doc},
                              {"job.start", STAR_JOBS},
                              {"job.poll", STAR_JOBS},
                              {"job.cancel", STAR_JOBS},
                              {"job.release", STAR_JOBS},
                              {"stream.open", STAR_FORMATS},
                              {"stream.read", STAR_FORMATS | STAR_FILE_READ},
                              {"stream.write", STAR_FORMATS | STAR_FILE_WRITE},
                              {"stream.apply", STAR_FORMATS | STAR_FILE_READ | doc},
                              {"stream.close", STAR_FORMATS},
                              {"stream.cancel", STAR_FORMATS},
                              {"file.probe", STAR_FORMATS | STAR_FILE_READ},
                              {"file.thumbnail", STAR_FORMATS | STAR_FILE_READ},
                              {"file.import", STAR_FORMATS | STAR_FILE_READ | doc},
                              {"file.export", STAR_FORMATS | STAR_FILE_WRITE | STAR_DOCUMENT_READ},
                              {"storage.get", STAR_STORAGE},
                              {"storage.set", STAR_STORAGE}};
std::string origin(const PluginCaller& c) {
    return c.origin.empty() ? "star" : c.origin;
}
bool permitted(const JournalEntry& entry, const PluginCaller& caller) {
    return caller.has(STAR_EVENTS | entry.required) &&
           (entry.private_to.origin.empty() || same(entry.private_to, caller));
}
}  // namespace
Session::Session() : state_(std::make_unique<State>()) {
}
Session::~Session() = default;
void Session::focus() {
    state_->focus_change = true;
}
void Session::State::emit(std::string topic, unsigned required, Json body, PluginCaller private_to,
                          unsigned authority) {
    body["seq"] = seq + 1;
    body["topic"] = std::move(topic);
    body["session"] = token;
    events.push_back({seq + 1, required, std::move(body), std::move(private_to), authority, activation_watermark()});
    ++seq;
    if (events.size() > 256)
        events.pop_front();
}
void Session::State::observe(Project& p, const PluginCaller& caller, std::string request) {
    auto* sheet = p.sheet();
    Timing next{sheet,
                sheet ? sheet->content_revision() : 0,
                p.mapping_revision(),
                p.timing_revision(),
                p.current_timeline(),
                p.stage_version(),
                p.media().revision()};
    const bool timing_change = next != timing;
    if (timing_change) {
        timing = next;
        ++timing_revision;
        if (observed)
            emit("timeline.changed", STAR_TIMELINE_READ,
                 {{"origin", origin(caller)}, {"revision", timing_revision}, {"reset", true}}, {},
                 caller.origin.empty() ? ~0u : caller.grants);
    }
    const auto* prod = p.production();
    const bool production_change = bool(prod) != source.has_value() || (prod && !prod->same_source(*source));
    if (production_change || timing_change) {
        ++revision;
        if (observed && (source || prod) && request.empty())
            request = Production::new_id();
        if (observed && (source || prod))
            emit("production.changed", STAR_PRODUCTION_READ,
                 {{"origin", origin(caller)}, {"revision", revision}, {"request", request}, {"reset", true}}, {},
                 caller.origin.empty() ? ~0u : caller.grants);
        source = prod ? std::optional(*prod) : std::nullopt;
    }
    Artwork next_art{};
    next_art.navigation = p.view_epoch();
    next_art.blank = p.blank();
    bool replaced = false;
    if (p.active_id()) {
        const auto& drawing = p.active();
        auto& d = *drawing.document;
        replaced = owner.lock() != drawing.document;
        owner = drawing.document;
        next_art.doc = &d;
        next_art.key = p.key(drawing.id);
        if (auto* plane = d.data.active_plane()) {
            next_art.layer = d.data.layers.at(d.data.current_layer).common.runtime_identity;
            next_art.plane = plane->common.runtime_identity;
        }
        next_art.selection = d.region_selection_generation();
        next_art.mask = d.region_selection.mask ? d.region_selection.mask->mutation_generation() : 0;
    } else
        owner.reset();
    if (focus_change)
        emit("project.focus", STAR_EVENTS, {{"origin", "star"}, {"reset", true}}, {},
             caller.origin.empty() ? ~0u : caller.grants);
    if (next_art != artwork || replaced || focus_change || timing_change) {
        ++view_serial;
        artwork = next_art;
        if (observed)
            emit("document.changed", STAR_DOCUMENT_READ,
                 {{"origin", origin(caller)},
                  {"drawing", p.active_id()},
                  {"generation", next_art.key.generation},
                  {"reset", true}},
                 {}, caller.origin.empty() ? ~0u : caller.grants);
    }
    focus_change = false;
    observed = true;
}
Json Session::State::event_page(const Json& a, const PluginCaller& caller) const {
    fields(a, {"session", "cursor", "limit"});
    Json items = Json::array();
    uint64_t after = seq;
    if (a.contains("cursor")) {
        const auto& at = a.at("cursor");
        current(at.at("epoch") == epoch);
        after = number(at.at("seq"));
        current(after <= seq && seq - after <= events.size());
    }
    auto limit = a.contains("limit") ? number(a.at("limit"), 256, 1) : 100;
    for (const auto& e : events) {
        if (e.seq <= after)
            continue;
        if (permitted(e, caller))
            items.push_back(e.body);
        after = e.seq;
        if (items.size() >= limit)
            break;
    }
    return {{"cursor", {{"epoch", epoch}, {"seq", after}}}, {"events", std::move(items)}, {"more", after < seq}};
}
void Session::State::deliver(View& v) {
    if (!v.plugins || delivering || delivered == seq)
        return;
    auto subscriptions = v.plugins->contributions("event");
    if (subscriptions.empty()) {
        delivered = seq;
        return;
    }
    // A user command is never invoked by an event return. Notifications may query the
    // owner, so do not retain references into the journal across a callback.
    const auto end = seq;
    auto remaining = std::min<uint64_t>(end - delivered, events.size());
    auto entries = v.plugins->entries();
    delivering = true;
    struct Reset {
        bool& b;
        ~Reset() { b = false; }
    } reset{delivering};
    delivered = end - remaining;
    for (size_t n = 0; n < 32 && delivered < end; ++n) {
        auto e = events.at(events.size() - (seq - delivered));
        ++delivered;
        for (const auto& sub : subscriptions) {
            if (sub.activation > e.watermark || sub.topic != e.body.at("topic").get<std::string>())
                continue;
            auto it = std::ranges::find(entries, sub.plugin, &PluginInfo::id);
            if (it == entries.end() || it->activation != sub.activation)
                continue;
            PluginCaller to{"plugin:" + sub.plugin, it->capabilities, sub.activation};
            if (!permitted(e, to))
                continue;
            if (e.private_to.origin.empty() && e.body.value("origin", "") == to.origin)
                continue;
            to.grants &= e.authority;
            if (!e.private_to.origin.empty())
                to.grants &= e.private_to.grants;
            (void)v.plugins->invoke(sub, {e.body.dump(), {}}, to.grants);
        }
    }
}
bool Session::checkpoint(View& v) {
    if (!v.plugins || !v.project.editable())
        return true;
    auto observers = v.plugins->contributions("event");
    std::erase_if(observers, [](auto& c) { return c.topic != "document.checkpoint"; });
    if (observers.empty())
        return true;
    auto& p = v.project;
    auto& s = *state_;
    auto& doc = *p.active().document;
    s.observe(p);
    if (s.checkpoints.size() >= 4 || doc.has_floating_selection() || doc.has_text_preview() || doc.has_frame_move() ||
        doc.has_vanishing_point_move() || doc.has_floating_transform())
        return false;
    media::SpiderInfo info;
    info.name = p.active().name;
    info.encoding = p.encoding();
    SavedCheckpoint entry;
    entry.observers = std::move(observers);
    entry.header = {{"topic", "document.checkpoint"},
                    {"id", Production::new_id()},
                    {"session", s.token},
                    {"drawing", p.active_id()},
                    {"generation", doc.state_generation()},
                    {"cursor", s.cursor()},
                    {"name", info.name},
                    {"format", "spider"}};
    // Bind the provider's asset and branch to this intent synchronously. Later
    // chunks carry only this ID, so a changed binding cannot redirect the bytes.
    auto begin = entry.header;
    begin["phase"] = "begin";
    std::erase_if(entry.observers, [&](const auto& sub) {
        return !v.plugins->invoke(sub, {begin.dump(), {}}, STAR_EVENTS | STAR_DOCUMENT_READ);
    });
    if (entry.observers.empty())
        return false;
    entry.header["phase"] = "chunk";
    // Capture now, before the editor can coalesce another save. This is a save
    // intent with its own snapshot, not an assertion about local disk success.
    entry.encoding = std::async(std::launch::async, [snapshot = share_artwork(doc.data), info = std::move(info)] {
        return media::encode_spider(snapshot, info).bytes;
    });
    s.checkpoints.emplace_back(std::move(entry));
    return true;
}
void Session::State::deliver_checkpoint(View& v) {
    if (checkpoints.empty() || !v.plugins)
        return;
    auto& item = checkpoints.front();
    if (!item.bytes) {
        if (!ready(item.encoding))
            return;
        try {
            item.bytes = item.encoding.get();
        } catch (...) {
            item.header["error"] = "Cannot encode save snapshot";
            item.bytes = std::make_shared<const Bytes>();
        }
    }
    const auto n = std::min<size_t>(1024 * 1024, item.bytes->size() - item.offset);
    auto first = item.bytes->begin() + item.offset;
    item.header["offset"] = item.offset;
    item.header["size"] = item.bytes->size();
    item.header["final"] = item.offset + n == item.bytes->size();
    star::Packet packet{item.header.dump(), {first, first + n}};
    for (const auto& sub : item.observers)
        (void)v.plugins->invoke(sub, packet, STAR_EVENTS | STAR_DOCUMENT_READ);
    item.offset += n;
    if (item.offset == item.bytes->size())
        checkpoints.pop_front();
}
void Session::maintain() {
    state_->poll_jobs();
    state_->expire_streams();
    std::erase_if(state_->companions, [](const auto& item) { return item.second.expires <= Clock::now(); });
}
void Session::discard(const PluginCaller& owner, std::string_view job) {
    auto& jobs = state_->jobs;
    auto it = jobs.find(std::string(job));
    if (it != jobs.end() && same(it->second->owner, owner))
        jobs.erase(it);
}
void Session::poll(View& v) {
    state_->observe(v.project);
    while (!state_->cancelled.empty()) {
        auto next = std::move(state_->cancelled.front());
        state_->cancelled.pop_front();
        next.cancel(v.plugins);
    }
    maintain();
    state_->poll_companions(*this, v);
    state_->deliver(v);
    state_->deliver_checkpoint(v);
}
void Session::unload(uint64_t activation) {
    auto& s = *state_;
    s.expire_streams(activation);
    s.companions.erase(activation);
    std::erase_if(s.jobs, [&](auto& item) {
        return item.second->provider == activation || item.second->owner.activation == activation;
    });
    for (auto it = s.chains.begin(); it != s.chains.end();) {
        auto& stages = it->second.stages;
        if (std::ranges::find(stages, activation, &Contribution::activation) != stages.end() ||
            it->first.ends_with(":" + std::to_string(activation))) {
            s.cancelled.push_back(std::move(it->second));
            it = s.chains.erase(it);
        } else
            ++it;
    }
}
star::Result Session::call(View& v, const PluginCaller& caller, const star::Packet& packet) {
    return checked([&] {
        require(packet.data.size() <= STAR_DATA_LIMIT, "Binary input limit", STAR_LIMIT);
        auto request = parse(packet.json);
        fields(request, {"method", "params"});
        auto method = identifier(request.at("method"));
        const auto& args = request.at("params");
        require(args.is_object(), "Invalid params");
        auto def = std::ranges::find(methods, method, &Method::name);
        require(def != std::end(methods), "Method unavailable", STAR_UNSUPPORTED);
        grant(caller, def->grant);
        auto& s = *state_;
        if (method == "system.describe") {
            fields(args, {});
            Json available = Json::array();
            for (auto& m : methods)
                if (caller.has(m.grant) && (!(m.grant & STAR_COMPANION) || caller.activation))
                    available.push_back(m.name);
            return result(
                {{"abi", 2},
                 {"grants", grant_names(caller.grants)},
                 {"methods", available},
                 {"slots", v.desktop ? slots() : std::vector<std::string>{}},
                 {"settings",
                  {{"schema", 1},
                   {"editor", v.desktop},
                   {"bytes", preference_limit},
                   {"controls",
                    {"toggle", "slider", "number", "text", "select", "segments", "color", "file", "folder"}}}},
                 {"edits", {"layer", "pixels", "effect", "object"}},
                 {"layerActions",
                  {"select", "lock", "create", "delete", "move", "duplicate", "group", "mask.add", "mask.toggle",
                   "mask.invert", "mask.remove", "mask.update", "alpha.toggle", "reference.toggle", "draft.toggle"}},
                 {"limits",
                  {{"json", STAR_JSON_LIMIT},
                   {"binary", STAR_DATA_LIMIT},
                   {"jobs", 4},
                   {"jobTimeout", 300},
                   {"streams", 4},
                   {"streamTimeout", 300},
                   {"publication", 131072},
                   {"events", 256}}}});
        }
        if (method != "project.get")
            current(args.at("session") == s.token);
        s.observe(v.project);
        auto reply = s.dispatch(v, caller, method, args, packet.data);
        s.observe(v.project, caller);
        return reply;
    });
}
star::Result Session::State::dispatch(View& v, const PluginCaller& caller, const std::string& method, const Json& args,
                                      const std::vector<uint8_t>& data) {
    auto& p = v.project;
    if (method == "project.get")
        return result(context(v, caller, args));
    if (method == "project.seek") {
        writable(v);
        if (args.contains("drawing")) {
            fields(args, {"session", "drawing"});
            auto id = number(args.at("drawing"), UINT64_MAX, 1);
            (void)p.drawing(id);
            if (v.activate)
                v.activate(id);
            else
                p.activate(id);
            auto pos = p.locate(id, v.bank);
            v.unbound = !pos;
            if (pos) {
                v.bank = pos->bank;
                v.track = pos->track;
                v.frame = pos->frame;
            }
        } else {
            fields(args, {"session", "bank", "track", "frame"});
            require(p.sheet(), "No sheet", STAR_UNSUPPORTED);
            auto b = bank_of(args.at("bank"));
            auto t = number(args.at("track")), f = number(args.at("frame"));
            require(t < layers(p.sheet()->data(), b).size() && f < size_t(p.frame_count()), "Invalid exposure");
            if (v.seek)
                v.seek({b, t, f});
            else
                p.seek(b, t, f);
            v.bank = b;
            v.track = t;
            v.frame = f;
            v.unbound = false;
        }
        if (v.coordinates)
            v.coordinates(v);
        observe(p, caller);
        return result(context(v, caller, Json::object()));
    }
    if (method == "events.read")
        return result(event_page(args, caller));
    if (method.starts_with("production."))
        return production(v, caller, method, args);
    if (method.starts_with("companion."))
        return companion(v, caller, method, args);
    if (method.starts_with("document.") || method == "object.get")
        return document(v, caller, method, args, data);
    if (method == "timeline.media" || method == "timeline.preview" || method == "timeline.plan" ||
        method == "timeline.move" || method == "timeline.newDrawing" || method == "project.drawings")
        return sequence(v, caller, method, args);
    if (method.starts_with("timeline.") || method.starts_with("light.") || method.starts_with("stage."))
        return timeline(v, caller, method, args);
    if (method.starts_with("image."))
        return image(v, caller, method, args);
    if (method.starts_with("job."))
        return job(v, caller, method, args, data);
    if (method.starts_with("stream."))
        return stream(v, caller, method, args, data);
    if (method.starts_with("file."))
        return files(v, caller, method, args, data);
    if (method.starts_with("storage."))
        return storage(v, caller, method, args);
    if (method == "services.call" || method == "checks.run" || method == "workflow.plan" ||
        method.starts_with("resources."))
        return services(v, caller, method, args, data);
    if (method == "tools.run")
        return tools(v, caller, args);
    return extension(v, caller, method, args, data);
}
}  // namespace retas::studio::sdk
