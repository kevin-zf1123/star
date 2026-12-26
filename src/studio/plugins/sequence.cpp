#include "session.hpp"
#include <algorithm>

namespace retas::studio::sdk {
namespace {
Json cues(const Project& p, size_t first, size_t count) {
    auto media = Json::array(), notes = Json::array(), dialogue = Json::array();
    const auto& sheet = *p.sheet();
    for (const auto& clip : p.media().tracks()) {
        require(media.size() < 1024, "Too many media tracks", STAR_LIMIT);
        // Deliberately omit playback_file, including any device-specific locator.
        media.push_back({{"id", clip.id},
                         {"name", clip.name},
                         {"audio", clip.info.audio},
                         {"video", clip.info.video()},
                         {"width", clip.info.width},
                         {"height", clip.info.height},
                         {"seconds", clip.info.seconds},
                         {"start", clip.start},
                         {"soundStart", clip.sound_start.value_or(clip.start)},
                         {"trim", clip.trim},
                         {"trimFraction", clip.trim_fraction},
                         {"duration", clip.duration},
                         {"gain", clip.gain},
                         {"visible", clip.visible},
                         {"muted", clip.muted},
                         {"locked", clip.locked}});
    }
    const auto& data = sheet.data();
    for (auto i = first; i < first + count && i < data.voice.size(); ++i) {
        const auto& voice = data.voice[i];
        auto end = std::find(voice.begin(), voice.begin() + std::min<size_t>(6, voice.size()), 0);
        if (end != voice.begin())
            dialogue.push_back(
                {{"frame", i}, {"text", decode_native_preference_text({voice.begin(), end}, p.encoding())}});
    }
    for (const auto& row : sheet.typed_objects().motion) {
        auto& box = row.common;
        if (std::max(box.frame0, box.frame1) < int(first) || std::min(box.frame0, box.frame1) >= int(first + count))
            continue;
        require(notes.size() < 2048, "Too many sheet annotations", STAR_LIMIT);
        Json entry = {
            {"first", box.frame0}, {"last", box.frame1}, {"lane", box.field6}, {"kind", unsigned(row.kind())}};
        if (const auto* text = std::get_if<ScoreTextAttributes>(&row.attributes))
            entry["text"] = decode_native_preference_text(text->text, p.encoding());
        notes.push_back(std::move(entry));
    }
    return {{"tracks", std::move(media)},
            {"sheetAudio", !data.sound_reference.empty() || bool(sheet.sound_binding())},
            {"direction", decode_native_preference_text(data.direction, p.encoding())},
            {"dialogue", std::move(dialogue)},
            {"annotations", std::move(notes)}};
}
void verify_preview(std::string_view kind, const Json& result, const Json& cells, size_t first) {
    const auto count = cells.size();
    auto frame = [&](const Json& j) { return number(j, first + count - 1, first); };
    if (kind == "playback") {
        fields(result, {"frames"});
        const auto& list = result.at("frames");
        require(list.is_array() && !list.empty() && list.size() <= 4096, "Invalid playback length");
        for (auto& f : list)
            (void)frame(f);
    } else if (kind == "interpolation") {
        fields(result, {"values"});
        const auto& values = result.at("values");
        require(values.is_array() && values.size() == count, "Missing curve samples");
        for (auto& value : values)
            real(value);
    } else if (kind == "onion" || kind == "inbetween") {
        const bool onion = kind == "onion";
        std::string_view name = onion ? "references" : "proposals";
        fields(result, {name});
        const auto& entries = result.at(name);
        require(entries.is_array() && entries.size() <= (onion ? 32 : count), "Invalid suggestion count");
        std::set<uint64_t> used;
        for (auto& entry : entries) {
            const auto f = frame(entry.at("frame"));
            require(used.insert(f).second, "Duplicate suggested frame");
            if (onion) {
                fields(entry, {"frame", "opacity"});
                real(entry.at("opacity"), 0, 1);
                require(!cells.at(f - first).at("drawing").is_null(), "Reference is blank");
            } else {
                fields(entry, {"frame", "drawing"});
                const auto drawing = number(entry.at("drawing"), UINT64_MAX, 1);
                require(std::ranges::any_of(cells, [&](const auto& cell) { return cell.at("drawing") == drawing; }),
                        "Suggestion needs a drawing from this range");
            }
        }
    } else {
        fields(result, {"markers"});
        const auto& markers = result.at("markers");
        require(markers.is_array() && markers.size() <= 2048, "Invalid annotation list");
        for (auto& m : markers) {
            fields(m, {"frame", "last", "label", "rgba"});
            auto f = frame(m.at("frame"));
            if (m.contains("last"))
                require(frame(m.at("last")) >= f, "Reversed annotation");
            string(m.at("label"), 256);
            if (m.contains("rgba"))
                number(m.at("rgba"), UINT32_MAX);
        }
    }
}
TimelineMove proposed_move(const Project& p, const Json& a, ScoreBank b) {
    auto op = identifier(a.at("op"));
    auto count = layers(p.sheet()->data(), b).size();
    auto point = [&](const Json& j) -> TimelinePoint {
        require(j.is_array() && j.size() == 2 && count, "Expected [track,frame]");
        return {number(j.at(0), count - 1), number(j.at(1), p.frame_count() - 1)};
    };
    const auto origin = point(a.at("origin"));
    require(!p.sheet_locked() && !p.track_locked(b, origin.first), "Sheet or track locked", RETAS_DENIED);
    try {
        if (op == "resize") {
            fields(a, {"session", "revision", "timeline", "bank", "op", "origin", "edge", "frame", "replace"});
            auto edge = identifier(a.at("edge"));
            require(edge == "first" || edge == "last", "Unknown edge");
            return p.plan_resize(b, origin, edge == "first" ? TimelineEdge::First : TimelineEdge::Last,
                                 number(a.at("frame"), p.frame_count() - 1));
        }
        fields(a, {"session", "revision", "timeline", "bank", "op", "origin", "target", "cells", "replace"});
        require(op == "copy" || op == "move", "Unknown timing operation");
        auto target = point(a.at("target"));
        require(!p.track_locked(b, target.first), "Locked destination", RETAS_DENIED);
        std::set<TimelinePoint> points{origin};
        if (a.contains("cells")) {
            const auto& list = a.at("cells");
            require(list.is_array() && list.size() <= 512, "Too many selected cells");
            for (auto& item : list)
                points.insert(point(item));
        }
        auto plan = p.plan_move(b, points, origin, target, op == "copy");
        for (auto& span : plan.spans)
            require(span.target.first < count, "Only authored tracks are supported");
        return plan;
    } catch (const Error&) {
        throw;
    } catch (const std::exception&) {
        throw Error(RETAS_DENIED, "Unavailable timing range");
    }
}
}  // namespace

star::Result Session::State::sequence(View& v, const PluginCaller& c, const std::string& method, const Json& a) {
    auto& p = v.project;
    if (method == "project.drawings") {
        fields(a, {"session", "offset", "limit", "revision"});
        std::vector<CatalogEntry> entries;
        for (auto& d : p.drawings())
            entries.push_back({p.key(d.id), d.name, d.track, d.number, d.bank, d.reference_only});
        if (catalog != entries) {
            catalog = std::move(entries);
            ++catalog_revision;
        }
        auto off = a.contains("offset") ? number(a.at("offset"), catalog.size()) : 0;
        auto limit = a.contains("limit") ? number(a.at("limit"), 512, 1) : 128;
        if (off || a.contains("revision"))
            current(number(a.at("revision")) == catalog_revision);
        auto list = Json::array();
        for (; off < catalog.size() && list.size() < limit; ++off) {
            auto& d = catalog[off];
            list.push_back({{"drawing", d.key.id},
                            {"generation", d.key.generation},
                            {"name", d.name},
                            {"track", d.track},
                            {"number", d.number},
                            {"bank", d.bank ? Json(bank_name(*d.bank)) : Json(nullptr)},
                            {"reference", d.reference}});
        }
        return result({{"drawings", std::move(list)},
                       {"revision", catalog_revision},
                       {"next", off < catalog.size() ? Json(off) : Json(nullptr)}});
    }
    auto* sheet = p.sheet();
    require(sheet && p.frame_count() > 0, "No timing sheet", STAR_UNSUPPORTED);
    if (method == "timeline.media" || method == "timeline.preview") {
        auto first = number(a.at("first"), p.frame_count() - 1), count = number(a.at("count"), 512, 1);
        require(count <= size_t(p.frame_count()) - first, "Invalid preview range");
        if (method == "timeline.media") {
            fields(a, {"session", "first", "count"});
            auto out = cues(p, first, count);
            out["timeline"] = p.current_timeline();
            out["revision"] = timing_revision;
            out["rate"] = p.frame_rate();
            return result(out);
        }
        fields(a, {"session", "plugin", "id", "version", "timeline", "revision", "bank", "track", "first", "count",
                   "options"});
        current(number(a.at("timeline")) == p.current_timeline() && number(a.at("revision")) == timing_revision);
        auto item = lookup(v, c, a);
        require(item.grant == STAR_TIMELINE_READ, "Expected a timing provider");
        auto options = a.value("options", Json::object());
        require(options.is_object(), "Invalid preview options");
        auto page =
            parse(timeline(v, c, "timeline.get",
                           {{"bank", a.at("bank")}, {"track", a.at("track")}, {"first", first}, {"count", count}})
                      .packet.json);
        page.erase("cursor");
        page["first"] = first;
        page["bank"] = a.at("bank");
        page["track"] = a.at("track");
        page["options"] = std::move(options);
        if (item.kind == "cue")
            page["media"] = cues(p, first, count);
        auto answer = v.plugins->invoke(item, result(page).packet, STAR_TIMELINE_READ);
        if (!answer)
            return answer;
        current(number(a.at("revision")) == timing_revision);
        require(answer.packet.data.empty(), "Unexpected timing data");
        auto output = parse(answer.packet.json);
        verify_preview(item.kind, output, page.at("cells"), first);
        return result({{"revision", timing_revision},
                       {"timeline", p.current_timeline()},
                       {"kind", item.kind},
                       {"preview", std::move(output)}});
    }
    current(number(a.at("timeline")) == p.current_timeline() && number(a.at("revision")) == timing_revision);
    auto b = bank_of(a.at("bank"));
    if (method == "timeline.newDrawing") {
        fields(a, {"session", "timeline", "revision", "bank", "track", "frame", "number", "vector"});
        writable(v);
        auto t = number(a.at("track")), f = number(a.at("frame"), p.frame_count() - 1);
        const auto& rows = layers(sheet->data(), b);
        require(t < rows.size(), "Unknown track");
        require(!p.sheet_locked() && !p.track_locked(b, t), "Locked sheet or track", RETAS_DENIED);
        require(!held_label(sheet->data(), b, t, f, p.encoding()) && !(rows[t].cells.at(f).marker & 7),
                "Choose an empty exposure", STAR_CONFLICT);
        auto id = p.add_drawing(b, t, f, string(a.at("number"), 32), boolean(a.at("vector")));
        if (v.seek)
            v.seek({b, t, f});
        v.track = t;
        v.bank = b;
        v.frame = f;
        v.unbound = false;
        observe(p, c);
        refresh(v);
        return result({{"drawing", id}, {"revision", timing_revision}, {"timeline", p.current_timeline()}});
    }
    auto plan = proposed_move(p, a, b);
    auto spans = Json::array();
    for (auto& span : plan.spans)
        spans.push_back(
            {{"source", span.source}, {"target", span.target}, {"count", span.count}, {"drawing", span.drawing}});
    if (method == "timeline.move") {
        writable(v);
        if (plan.copy || std::ranges::any_of(plan.spans, [](auto& s) { return s.source.first != s.target.first; }))
            grant(c, STAR_DOCUMENT_READ | STAR_DOCUMENT_WRITE);
        auto replace = a.contains("replace") && boolean(a.at("replace"));
        require(!plan.overwrite || replace, "Destination is occupied", STAR_CONFLICT);
        if (!plan.spans.empty()) {
            require(p.move_films(plan, replace), "Move declined", RETAS_DENIED);
            if (!v.unbound && v.track < layers(p.sheet()->data(), v.bank).size() && v.frame < size_t(p.frame_count())) {
                if (v.seek)
                    v.seek({v.bank, v.track, v.frame});
                else
                    p.seek(v.bank, v.track, v.frame);
            }
            observe(p, c);
            refresh(v);
        }
    }
    return result({{"revision", timing_revision},
                   {"timeline", p.current_timeline()},
                   {"overwrite", plan.overwrite},
                   {"spans", std::move(spans)}});
}
}  // namespace retas::studio::sdk
