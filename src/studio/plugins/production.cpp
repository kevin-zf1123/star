#include "session.hpp"
#include "../paths.hpp"
#include <algorithm>

namespace retas::studio::sdk {
namespace {
Json assignment(const std::optional<std::string>& person) {
    return person ? Json(*person) : Json(nullptr);
}
Json resolve(const Project& p, ScoreBank bank, size_t track, size_t frame, const AssignmentGrid* grid = nullptr) {
    auto* source = p.production();
    Json out = {{"state", "unmatched"}, {"id", nullptr}};
    if (!source || !p.sheet() || bank != ScoreBank::Derived)
        return out;
    const auto& data = p.sheet()->data();
    require(track < data.derived_layers.size() && frame < size_t(p.frame_count()), "Invalid cell");
    if (!held_label(data, bank, track, frame, p.encoding()))
        out["state"] = "blank";
    else if (grid) {
        if (auto* a = grid->at(track, frame))
            return {{"state", "matched"}, {"id", a->id}};
    } else if (auto a = source->assignment(data, p.encoding(), track, frame))
        return {{"state", "matched"}, {"id", a->id}};
    return out;
}
Json task_info(const DrawingTask& t) {
    const auto& a = t.drawing;
    return {{"id", a.id},
            {"label", a.label},
            {"track", t.track},
            {"name", t.name},
            {"first", t.first},
            {"uses", t.uses},
            {"starts", t.starts},
            {"matched", t.matched},
            {"role", t.role == DrawingRole::Key         ? "key"
                     : t.role == DrawingRole::Inbetween ? "inbetween"
                                                        : "unknown"},
            {"nativeLabel", a.native_label},
            {"origin", a.origin},
            {"sources", t.sources},
            {"redraw", t.redraw},
            {"assignee", assignment(a.assignee)},
            {"complete", a.complete},
            {"locked", a.locked},
            {"ambiguous", a.ambiguous}};
}
Json totals_info(const WorkTotals& totals) {
    return {{"keys", totals.keys},     {"between", totals.between},   {"unknown", totals.unknown},
            {"redraw", totals.redraw}, {"finished", totals.finished}, {"unassigned", totals.unassigned},
            {"total", totals.total()}};
}
void patch(const Project& p, const Json& changes, WorkEdits& edits) {
    require(changes.is_array() && !changes.empty() && changes.size() <= 500, "Expected 1 to 500 changes");
    auto* source = p.production();
    const auto tasks = source->tasks(p.sheet()->data(), p.encoding());
    std::map<std::string, const DrawingTask*> by_id;
    for (auto& t : tasks)
        if (t.matched)
            by_id.emplace(t.drawing.id, &t);
    std::set<std::string> seen;
    for (auto& item : changes) {
        fields(item, {"id", "if", "set"});
        auto id = string(item.at("id"));
        require(seen.insert(id).second, "Duplicate task");
        current(by_id.contains(id));
        auto& a = by_id.at(id)->drawing;
        auto& before = item.at("if");
        auto& next = item.at("set");
        fields(before, {"assignee", "complete"});
        fields(next, {"assignee", "complete"});
        require(!next.empty() && before.size() == next.size(), "Invalid field set");
        TaskChange change;
        for (auto& [key, value] : next.items()) {
            const auto& expected = before.at(key);
            Json actual;
            if (key == "complete") {
                boolean(expected);
                boolean(value);
                actual = a.complete;
            } else {
                if (!expected.is_null())
                    string(expected);
                if (!value.is_null()) {
                    auto person = string(value);
                    require(std::ranges::find(source->people(), person, &Person::id) != source->people().end(),
                            "Unknown assignee");
                }
                actual = assignment(a.assignee);
            }
            if (actual == value)
                continue;
            if (actual != expected)
                throw Error(STAR_CONFLICT, "Task was changed", {{"id", id}, {"field", key}, {"current", actual}});
            if (key == "complete")
                change.complete = boolean(value);
            else
                change.assignee = value.is_null() ? "" : string(value);
        }
        if (change.assignee || change.complete)
            edits.changes.emplace(id, std::move(change));
    }
}
}  // namespace
Json Session::State::context(View& v, const PluginCaller& c, const Json& args) {
    fields(args, {"session", "offset", "limit", "selectionRevision"});
    if (args.contains("session"))
        current(args.at("session") == token);
    Json out = {{"session", token}};
    if (c.has(STAR_EVENTS | STAR_TIMELINE_READ) && c.origin.starts_with("companion:"))
        out["origin"] = c.origin;
    auto& p = v.project;
    if (c.has(STAR_WORKSPACE))
        out["navigationRevision"] = navigation_revision;
    if (c.grants & (STAR_DOCUMENT_READ | STAR_TIMELINE_READ | STAR_PRODUCTION_READ | RETAS_COMMANDS)) {
        out["drawing"] = p.active_id() && !p.blank() ? Json(p.active_id()) : Json(nullptr);
        out["blank"] = p.blank();
    }
    if (c.grants & (STAR_TIMELINE_READ | STAR_PRODUCTION_READ)) {
        out["timeline"] = p.current_timeline();
        if (c.has(STAR_TIMELINE_READ)) {
            out["timingRevision"] = timing_revision;
            out["navigationRevision"] = navigation_revision;
            out["lightRevision"] = light_revision;
            out["frames"] = p.sheet() ? p.frame_count() : 0;
        }
        out["bank"] = bank_name(v.bank);
        out["track"] = v.track;
        out["frame"] = v.frame;
        out["unbound"] = v.unbound;
        auto offset = args.contains("offset") ? number(args.at("offset"), selection.size()) : 0;
        auto limit = args.contains("limit") ? number(args.at("limit"), 512, 1) : 512;
        if (offset || args.contains("selectionRevision")) {
            current(args.at("session") == token && number(args.at("selectionRevision")) == selection_stamp);
        }
        out["selectionRevision"] = selection_stamp;
        out["next"] = nullptr;
        if (rectangle)
            out["selection"] = {{"rectangle", *rectangle}};
        else {
            Json cells = Json::array();
            auto it = std::next(selection.begin(), offset);
            for (; it != selection.end() && cells.size() < limit; ++it)
                cells.push_back({it->first, it->second});
            if (it != selection.end())
                out["next"] = offset + cells.size();
            out["selection"] = {{"cells", std::move(cells)}};
        }
    }
    if (c.has(STAR_PRODUCTION_READ)) {
        out["project"] = source ? Json(source->project_id()) : Json(nullptr);
        out["task"] = {{"state", "unmatched"}, {"id", nullptr}};
        if (source && p.sheet() && v.bank == ScoreBank::Derived && v.track < p.sheet()->data().derived_layers.size() &&
            v.frame < size_t(p.frame_count())) {
            if (!v.unbound && (p.blank() || p.resolve(v.bank, v.track, v.frame) == p.active_id())) {
                auto cell = resolve(p, v.bank, v.track, v.frame);
                if (!p.blank() || cell.at("state") == "blank")
                    out["task"] = std::move(cell);
            } else if (v.unbound && p.active_id()) {
                std::set<std::string> ids;
                for (const auto& t : source->tasks(p.sheet()->data(), p.encoding())) {
                    for (const auto first : t.starts)
                        if (p.resolve(v.bank, t.track, first) == p.active_id())
                            ids.insert(t.drawing.id);
                    if (ids.size() > 1) {
                        out["task"]["state"] = "ambiguous";
                        break;
                    }
                }
            }
        }
    }
    return out;
}
void Session::published(Project& p, const std::string& error) {
    auto& s = *state_;
    if (!s.pending) {
        s.observe(p);
        return;
    }
    auto completed = std::move(*s.pending);
    s.pending.reset();
    if (error.empty())
        s.observe(p, completed.caller, completed.id);
    else
        s.observe(p);
    int status = error.empty()              ? RETAS_OK
                 : error == "work.conflict" ? int(STAR_CONFLICT)
                 : error == "work.changed"  ? RETAS_STALE
                                            : RETAS_FAILED;
    completed.result = {{"request", completed.id},
                        {"state", error.empty() ? "complete" : "failed"},
                        {"status", status},
                        {"revision", s.revision}};
    if (!error.empty())
        completed.result["message"] = error.substr(0, 512);
    auto event = completed.result;
    event["origin"] = completed.caller.origin;
    s.emit("production.receipt", STAR_PRODUCTION_READ, std::move(event), completed.caller);
    s.receipts.push_back(std::move(completed));
    if (s.receipts.size() > 128)
        s.receipts.pop_front();
}
star::Result Session::State::production(View& v, const PluginCaller& caller, const std::string& method,
                                        const Json& args) {
    auto& p = v.project;
    auto* sheet = p.sheet();
    auto* prod = p.production();
    if (method == "production.status") {
        fields(args, {"session", "request"});
        auto id = identifier(args.at("request"));
        if (pending && same(pending->caller, caller) && pending->id == id)
            return result(pending->result);
        for (auto& r : receipts)
            if (same(r.caller, caller) && r.id == id)
                return result(r.result);
        throw Error(RETAS_STALE, "Unknown production receipt");
    }
    require(sheet, "Project has no sheet", STAR_UNSUPPORTED);
    if (method == "production.report") {
        fields(args, {"session", "revision", "track"});
        require(prod, "No attached ATS", STAR_UNSUPPORTED);
        if (args.contains("revision"))
            current(number(args.at("revision")) == revision);
        auto report = WorkReport::make(prod->tasks(sheet->data(), p.encoding()));
        auto rows = Json::array();
        for (const auto& track : report.tracks)
            rows.push_back(
                {{"name", track.track}, {"totals", totals_info(track.totals)}, {"assignments", track.assignments}});
        Json out = {{"project", prod->project_id()}, {"revision", revision},
                    {"author", prod->author()},      {"note", prod->note()},
                    {"tracks", std::move(rows)},     {"totals", totals_info(report.totals)}};
        if (args.contains("track")) {
            auto t = number(args.at("track"));
            require(t < sheet->data().derived_layers.size(), "Unknown track");
            const auto hints = prod->transfer_hints(t);
            out["transfer"] = {{"mouth", hints.mouth},      {"fixed", hints.fixed},
                               {"fixedAt", hints.fixed_at}, {"split", hints.split},
                               {"manual", hints.manual},    {"tail", hints.tail ? Json(*hints.tail) : Json(nullptr)}};
        }
        return result(out);
    }
    if (method == "production.get") {
        fields(args, {"session", "offset", "limit", "revision"});
        require(prod, "No attached ATS", STAR_UNSUPPORTED);
        auto offset = args.contains("offset") ? number(args.at("offset")) : 0;
        auto limit = args.contains("limit") ? number(args.at("limit"), 500, 1) : 100;
        if (offset || args.contains("revision"))
            current(number(args.at("revision")) == revision);
        const auto tasks = prod->tasks(sheet->data(), p.encoding());
        require(offset <= tasks.size(), "Invalid task offset");
        const auto totals = WorkReport::make(tasks).totals;
        Json list = Json::array(), people = Json::array();
        for (const auto& person : prod->people())
            people.push_back({{"id", person.id}, {"name", person.name}, {"color", person.color}});
        const auto end = std::min<uint64_t>(offset + limit, tasks.size());
        for (auto i = offset; i < end; ++i)
            list.push_back(task_info(tasks.at(i)));
        return result({{"project", prod->project_id()},
                       {"revision", revision},
                       {"cursor", cursor()},
                       {"people", people},
                       {"tasks", std::move(list)},
                       {"note", prod->note()},
                       {"total", tasks.size()},
                       {"next", end < tasks.size() ? Json(end) : Json(nullptr)},
                       {"totals", totals_info(totals)}});
    }
    if (method == "production.resolve") {
        fields(args, {"session", "revision", "timeline", "bank", "cells"});
        require(prod, "No attached ATS", STAR_UNSUPPORTED);
        current(number(args.at("revision")) == revision && number(args.at("timeline")) == p.current_timeline());
        auto b = bank_of(args.at("bank"));
        auto& cells = args.at("cells");
        require(cells.is_array() && !cells.empty() && cells.size() <= 512, "Invalid cell count");
        auto grid = prod->progress(sheet->data(), p.encoding());
        auto resolved = Json::array();
        for (auto& cell : cells) {
            fields(cell, {"track", "frame"});
            auto t = number(cell.at("track")), f = number(cell.at("frame"));
            require(t < layers(sheet->data(), b).size() && f < size_t(p.frame_count()), "Cell out of bounds");
            resolved.push_back(resolve(p, b, t, f, &grid));
        }
        return result({{"cells", std::move(resolved)}, {"revision", revision}});
    }
    if (method == "production.attach") {
        fields(args, {"session", "path", "project"});
        writable(v);
        auto path = args.contains("path") ? path_of(string(args.at("path"))) : p.production_path();
        require(!path.empty(), "No attached ATS", STAR_UNSUPPORTED);
        require(fs::is_regular_file(fs::symlink_status(path)), "Expected a regular ATS file");
        auto expected = args.contains("project") ? string(args.at("project")) : std::string{};
        if (!args.contains("path")) {
            require(prod && !prod->project_id().empty(), "Identify the attached ATS before refreshing", STAR_CONFLICT);
            current(expected.empty() || expected == prod->project_id());
            expected = prod->project_id();
        }
        p.attach_production(path, expected);
        observe(p, caller);
        if (v.attached)
            v.attached();
        refresh(v);
        return result({{"project", p.production()->project_id()}, {"revision", revision}});
    }
    auto request = identifier(args.at("request"));
    auto intent = method + args.dump();
    require(intent.size() <= 131072, "Production request too large", STAR_LIMIT);
    auto duplicate = [&](const Receipt& r) { return same(r.caller, caller) && r.id == request; };
    auto prior = [&](const Receipt& r) {
        require(r.intent == intent, "Request ID already used", STAR_CONFLICT);
        return result(r.result);
    };
    if (pending && duplicate(*pending))
        return prior(*pending);
    for (auto& r : receipts)
        if (duplicate(r))
            return prior(r);
    writable(v);
    require(!pending, "Publication outstanding", STAR_BUSY);
    WorkEdits edits;
    fs::path output;
    if (method == "production.create") {
        fields(args, {"session", "request", "path"});
        require(!prod, "Production already attached", STAR_CONFLICT);
        if (args.contains("path")) {
            grant(caller, STAR_FILE_WRITE);
            output = path_of(string(args.at("path")));
        }
    } else {
        require(prod, "No attached ATS", STAR_UNSUPPORTED);
        if (method == "production.identify") {
            fields(args, {"session", "request", "revision"});
            current(number(args.at("revision")) == revision);
            require(prod->project_id().empty(), "Project ID already set", STAR_CONFLICT);
            edits.initial_project_id = Production::new_id();
        } else {
            current(!prod->project_id().empty() && args.at("project") == prod->project_id());
            if (method == "production.patch") {
                fields(args, {"session", "request", "project", "changes"});
                patch(p, args.at("changes"), edits);
            } else if (method == "production.metadata") {
                fields(args, {"session", "request", "project", "revision", "note", "mouth"});
                current(number(args.at("revision")) == revision);
                if (args.contains("note"))
                    edits.note = string(args.at("note"), 65535, true);
                if (args.contains("mouth")) {
                    auto& rows = args.at("mouth");
                    require(rows.is_array() && rows.size() <= sheet->data().derived_layers.size(),
                            "Invalid track count");
                    for (const auto& item : rows) {
                        fields(item, {"track", "enabled"});
                        auto t = number(item.at("track"));
                        require(t < sheet->data().derived_layers.size() &&
                                    edits.mouth_layers.emplace(t, boolean(item.at("enabled"))).second,
                                "Unknown or duplicate track");
                    }
                }
                require(edits.note || !edits.mouth_layers.empty(), "Empty production edit");
            } else if (method == "production.people") {
                fields(args, {"session", "request", "project", "revision", "person", "remove"});
                current(number(args.at("revision")) == revision);
                require(args.contains("person") != args.contains("remove"), "Specify person or remove");
                if (args.contains("person")) {
                    const auto& person = args.at("person");
                    fields(person, {"id", "name", "color"});
                    edits.person =
                        Person{string(person.at("id")), string(person.at("name")), string(person.at("color"), 7)};
                } else
                    edits.remove_person = string(args.at("remove"));
            } else
                throw Error(STAR_UNSUPPORTED, "Unknown production method");
        }
    }
    Receipt receipt{
        caller, request, std::move(intent), {{"state", "pending"}, {"status", RETAS_OK}, {"request", request}}};
    if (method == "production.patch" && edits.changes.empty()) {
        receipt.result["state"] = "complete";
        receipt.result["revision"] = revision;
        receipts.emplace_back(std::move(receipt));
        if (receipts.size() > 128)
            receipts.pop_front();
        return result(receipts.back().result);
    }
    v.work = p.save_production_async(std::move(edits), std::move(output));
    pending.emplace(std::move(receipt));
    return result(pending->result);
}
}  // namespace retas::studio::sdk
