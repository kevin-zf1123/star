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
                              {"project.info", STAR_DOCUMENT_READ},
                              {"project.locate", STAR_DOCUMENT_READ},
                              {"project.paper", STAR_TIMELINE_READ},
                              {"project.setPaper", time_edit},
                              {"project.editPicture", doc},
                              {"project.importSheet", time_edit | STAR_FILE_READ},
                              {"project.export", STAR_FILE_WRITE | STAR_JOBS},
                              {"project.updatePin", time_edit | STAR_FILE_READ | doc},
                              {"workspace.get", STAR_WORKSPACE},
                              {"workspace.panels", STAR_WORKSPACE},
                              {"workspace.view", STAR_WORKSPACE},
                              {"workspace.panel", STAR_WORKSPACE},
                              {"workspace.color", STAR_WORKSPACE},
                              {"workspace.profile", STAR_WORKSPACE | STAR_DOCUMENT_READ},
                              {"workspace.setProfile", STAR_WORKSPACE | doc},
                              {"workspace.actions", STAR_WORKSPACE | unsigned(RETAS_COMMANDS)},
                              {"workspace.action", STAR_WORKSPACE | unsigned(RETAS_COMMANDS)},
                              {"workspace.tool", STAR_WORKSPACE | STAR_TOOLS},
                              {"workspace.checks", STAR_WORKSPACE | STAR_DOCUMENT_READ},
                              {"workspace.pickPlane", STAR_WORKSPACE | doc | STAR_TIMELINE_READ},
                              {"workspace.selection", STAR_WORKSPACE | STAR_TIMELINE_READ},
                              {"workspace.playback", STAR_WORKSPACE | STAR_TIMELINE_READ},
                              {"document.families", STAR_DOCUMENT_READ},
                              {"document.guides", STAR_DOCUMENT_READ},
                              {"document.content", STAR_DOCUMENT_READ},
                              {"document.selectionMask", STAR_DOCUMENT_READ},
                              {"document.setContent", doc},
                              {"document.transform", doc},
                              {"document.clipboardInfo", STAR_DOCUMENT_READ},
                              {"document.plane", doc},
                              {"document.group", doc},
                              {"document.clipboard", doc},
                              {"document.guide", doc},
                              {"document.canvas", doc},
                              {"document.protect", doc | STAR_PROTECTION},
                              {"document.filter", doc | STAR_FILTERS},
                              {"filters.list", STAR_FILTERS},
                              {"tools.list", STAR_TOOLS},
                              {"tools.describe", STAR_TOOLS},
                              {"document.gesture", doc | STAR_TOOLS},
                              {"document.erase", doc | STAR_TOOLS},
                              {"document.fill", doc | STAR_TOOLS},
                              {"timeline.mapping", STAR_TIMELINE_READ},
                              {"timeline.report", STAR_TIMELINE_READ},
                              {"timeline.drafts", STAR_TIMELINE_READ},
                              {"timeline.sheet", STAR_TIMELINE_READ},
                              {"timeline.annotations", STAR_TIMELINE_READ},
                              {"timeline.adjacent", STAR_TIMELINE_READ},
                              {"timeline.transcription", STAR_TIMELINE_READ},
                              {"film.get", STAR_TIMELINE_READ},
                              {"film.track", STAR_TIMELINE_READ},
                              {"media.get", STAR_TIMELINE_READ},
                              {"stage.sample", STAR_TIMELINE_READ},
                              {"timeline.map", time_edit},
                              {"timeline.draft", time_edit},
                              {"timeline.writeCells", time_edit},
                              {"timeline.editSheet", time_edit},
                              {"timeline.transcribe", time_edit},
                              {"timeline.annotation", time_edit},
                              {"film.edit", time_edit},
                              {"film.display", time_edit},
                              {"film.assignTrack", time_edit},
                              {"media.update", time_edit},
                              {"media.remove", time_edit},
                              {"timeline.protect", time_edit | STAR_PROTECTION},
                              {"media.protect", time_edit | STAR_PROTECTION},
                              {"film.correction", time_edit | doc},
                              {"timeline.newDraft", time_edit | doc},
                              {"media.add", time_edit | STAR_FILE_READ},
                              {"media.relink", time_edit | STAR_FILE_READ},
                              {"film.import", time_edit | STAR_FILE_READ},
                              {"project.importDrawing", time_edit | doc | STAR_FILE_READ},
                              {"production.metadata", production_edit},
                              {"production.report", STAR_PRODUCTION_READ},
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
                              {"light.list", STAR_TIMELINE_READ},
                              {"light.page", STAR_TIMELINE_READ},
                              {"light.alignment", STAR_TIMELINE_READ},
                              {"light.align", time_edit},
                              {"light.update", time_edit},
                              {"light.replace", time_edit},
                              {"light.move", time_edit},
                              {"light.batch", time_edit},
                              {"light.follow", time_edit},
                              {"light.clear", time_edit},
                              {"light.restore", time_edit},
                              {"light.import", time_edit | STAR_FILE_READ},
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
void Session::pin_replaced(DrawingId previous, DrawingId current) {
    state_->pin_replaced(previous, current);
}
void Session::State::pin_replaced(DrawingId previous, DrawingId current) {
    ++replacements;
    for (auto& rule : follows) {
        if (rule.fixed == previous)
            rule.fixed = current;
        for (auto& [_, row] : rule.placements)
            if (row.key.drawing == previous)
                row.key.drawing = current;
    }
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
                p.media().revision(),
                p.version_revision(),
                p.display_revision(),
                p.paper_alignment(),
                p.drawings().size()};
    next.replacements = replacements;
    if (sheet) {
        const auto& visible = sheet->data().general.visibility;
        for (size_t i = 0; i < std::min<size_t>(7, visible.size()); ++i)
            if (visible[i])
                next.visibility |= 1ULL << i;
    }
    const bool production_timing = timing.sheet != next.sheet || timing.page != next.page ||
                                   timing.state != next.state || timing.mapping != next.mapping;
    if (observed && next != timing) {
        auto notify = [&](const char* topic, unsigned grant) {
            emit(topic, grant, {{"origin", origin(caller)}, {"revision", timing_revision + 1}, {"reset", true}}, {},
                 caller.origin.empty() ? ~0u : caller.grants);
        };
        if (timing.media != next.media)
            notify("media.changed", STAR_TIMELINE_READ);
        if (timing.versions != next.versions || timing.display != next.display ||
            timing.replacements != next.replacements)
            notify("film.changed", STAR_TIMELINE_READ);
        if (timing.drawings != next.drawings || timing.replacements != next.replacements)
            notify("project.drawingsChanged", STAR_DOCUMENT_READ);
    }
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
    if (production_change || production_timing) {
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
    std::erase_if(state_->companions, [this](const auto& item) {
        if (item.second.expires > Clock::now())
            return false;
        state_->forget_follows("companion:" + std::to_string(item.first) + ":");
        return true;
    });
}
void Session::discard(const PluginCaller& owner, std::string_view job) {
    auto& jobs = state_->jobs;
    auto it = jobs.find(std::string(job));
    if (it != jobs.end() && same(it->second->owner, owner))
        jobs.erase(it);
}
void Session::poll(View& v) {
    state_->observe(v.project);
    state_->observe_view(v);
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
    s.forget_follows("companion:" + std::to_string(activation) + ":");
    std::erase_if(s.follows, [&](const auto& f) { return f.caller.activation == activation; });
    s.expire_streams(activation);
    s.companions.erase(activation);
    std::erase_if(s.clipboards, [=](const auto& it) { return it.first.second == activation; });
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
            Json method_grants = Json::object();
            for (auto& m : methods)
                if (caller.has(m.grant) && (!(m.grant & STAR_COMPANION) || caller.activation) &&
                    (!(m.grant & STAR_WORKSPACE) || (v.desktop && v.workbench))) {
                    available.push_back(m.name);
                    method_grants[m.name] = grant_names(m.grant);
                }
            return result(
                {{"abi", 2},
                 {"grants", grant_names(caller.grants)},
                 {"methods", available},
                 {"methodGrants", std::move(method_grants)},
                 {"slots", v.desktop ? slots() : std::vector<std::string>{}},
                 {"settings",
                  {{"schema", 1},
                   {"editor", v.desktop},
                   {"bytes", preference_limit},
                   {"controls",
                    {"toggle", "slider", "number", "text", "select", "segments", "color", "file", "folder"}}}},
                 {"edits", {"layer", "pixels", "effect", "object"}},
                 {"layerActions", {"select",       "lock",         "create",
                                   "delete",       "move",         "duplicate",
                                   "group",        "mask.add",     "mask.toggle",
                                   "mask.invert",  "mask.remove",  "mask.update",
                                   "mask.apply",   "alpha.toggle", "reference.toggle",
                                   "draft.toggle", "convert",      "mergeSame",
                                   "mergeDown",    "transferDown", "monochrome.toggle",
                                   "tone"}},
                 {"planeActions",
                  {"create", "rename", "color", "visible", "opacity", "label", "move", "duplicate", "delete",
                   "mergeDown", "convert", "mergeSame"}},
                 {"lightScopes", {"drawing", "shared"}},
                 {"followModes", {"relative", "fixed", "original", "off"}},
                 {"limits",
                  {{"json", STAR_JSON_LIMIT},
                   {"binary", STAR_DATA_LIMIT},
                   {"rpcBinary", STAR_DATA_LIMIT},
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
        s.observe_view(v);
        auto reply = s.dispatch(v, caller, method, args, packet.data);
        s.observe(v.project, caller);
        s.observe_view(v, caller);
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
        observe_view(v, caller);
        return result(context(v, caller, Json::object()));
    }
    if (method == "events.read")
        return result(event_page(args, caller));
    if (method.starts_with("project.") && method != "project.drawings" && method != "project.importDrawing")
        return project_data(v, caller, method, args);
    if (method.starts_with("workspace.")) {
        require(v.desktop && v.workbench, "No workbench", STAR_UNSUPPORTED);
        if (method != "workspace.get" && method != "workspace.actions" && method != "workspace.panels" &&
            method != "workspace.profile") {
            if (method != "workspace.playback")
                writable(v);
            current(number(args.at("navigationRevision")) == navigation_revision);
            if (method == "workspace.selection") {
                current(number(args.at("selectionRevision")) == selection_stamp &&
                        number(args.at("timingRevision")) == timing_revision);
            }
            if (method == "workspace.pickPlane" || method == "workspace.checks" || args.contains("target"))
                current(p.active_id() && !p.blank() && args.at("target") == target(p, p.active_id()));
        }
        if (method == "workspace.action" && args.contains("timingRevision"))
            current(number(args.at("timingRevision")) == timing_revision);
        require(data.empty() || method == "workspace.setProfile", "Unexpected workspace data");
        auto changed = v.workbench(caller, method, {args.dump(), data});
        if (v.coordinates)
            v.coordinates(v);
        return changed;
    }
    if (method.starts_with("production."))
        return production(v, caller, method, args);
    if (method.starts_with("companion."))
        return companion(v, caller, method, args);
    if (method.starts_with("document.") || method == "object.get" || method == "tools.list" ||
        method == "tools.describe" || method == "filters.list")
        return document(v, caller, method, args, data);
    if (method == "timeline.media" || method == "timeline.preview" || method == "timeline.plan" ||
        method == "timeline.move" || method == "timeline.newDrawing" || method == "project.drawings")
        return sequence(v, caller, method, args);
    if (method.starts_with("light."))
        return light(v, caller, method, args);
    if (method.starts_with("media."))
        return media(v, caller, method, args);
    if (method.starts_with("film.") || method == "project.importDrawing")
        return films(v, caller, method, args);
    if (method.starts_with("timeline.") && method != "timeline.get" && method != "timeline.edit" &&
        method != "timeline.select" && method != "timeline.create" && method != "timeline.history")
        return sheet(v, caller, method, args);
    if (method.starts_with("timeline.") || method.starts_with("stage."))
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
