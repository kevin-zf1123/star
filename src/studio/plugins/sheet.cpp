#include "session.hpp"
#include <algorithm>

namespace retas::studio::sdk {
namespace {
Bytes native(const Project& p, const Json& value, size_t bytes = 65535, bool empty = false) {
    auto text = string(value, 65535, empty);
    auto out = encode_native_preference_text(text, p.encoding());
    require(out.size() <= bytes && decode_native_preference_text(out, p.encoding()) == text,
            "Text does not fit the native sheet encoding");
    return out;
}
Json optional_id(std::optional<DrawingId> id) {
    return id ? Json(*id) : Json(nullptr);
}

void require_range(const Project& p, ScoreBank b, size_t track, size_t first, size_t count) {
    require(!p.track_locked(b, track), "Protected track", RETAS_DENIED);
    const auto& data = p.sheet()->data();
    auto& cells = layers(data, b).at(track).cells;
    require(first < cells.size() && count && count <= cells.size() - first, "Invalid exposure range");
    if (!p.production() || b != ScoreBank::Derived)
        return;
    const auto grid = p.production()->progress(data, p.encoding());
    // A write also changes the holds up to the next authored key.
    for (size_t f = first; f < cells.size() && (f < first + count || !(cells[f].marker & 9)); ++f)
        if (auto task = grid.at(track, f))
            require(!task->locked, "Protected number", RETAS_DENIED);
}
Exposure cell(const Json& a) {
    fields(a, {"mark", "label"});
    auto m = number(a.at("mark"), 8);
    require(m == 0 || m == 1 || m == 2 || m == 4 || m == 8, "Invalid exposure mark");
    Exposure e{Mark(m), a.contains("label") ? string(a.at("label"), 128, true) : ""};
    require((m == 1) == !e.label.empty(), "Only numbered exposures take a label");
    return e;
}
void edit_sheet(Project& p, const PluginCaller& caller, const Json& a) {
    auto& doc = *p.sheet();
    auto op = identifier(a.at("op"));
    auto g = doc.data().general;
    auto track = [&] { return number(a.at("track"), g.layer_count - 1); };
    auto require_resize = [&] {
        require(!p.production(), "Change sheet structure before linking production", STAR_CONFLICT);
        require(doc.protection().tracks.empty() && p.draft_tracks().empty(), "Protected or draft tracks", RETAS_DENIED);
    };
    if (op == "voice") {
        fields(a, {"session", "revision", "timeline", "op", "first", "values"});
        auto first = number(a.at("first"), g.frame_count - 1);
        const auto& values = a.at("values");
        require(values.is_array() && !values.empty() && values.size() <= size_t(g.frame_count) - first,
                "Invalid voice range");
        std::vector<Bytes> labels;
        for (const auto& value : values)
            labels.push_back(native(p, value, 6, true));
        doc.write_voice(first, labels);
    } else if (op == "direction") {
        fields(a, {"session", "revision", "timeline", "op", "text", "mode"});
        doc.set_direction(native(p, a.at("text"), 65535, true), a.contains("mode")
                                                                    ? int(number(a.at("mode"), INT32_MAX))
                                                                    : doc.data().direction_mode.value_or(0));
    } else if (op == "lane") {
        fields(a, {"session", "revision", "timeline", "op", "lane", "visible"});
        doc.set_lane_visible(ScoreLane(number(a.at("lane"), 6)), boolean(a.at("visible")));
    } else if (op == "rename") {
        fields(a, {"session", "revision", "timeline", "op", "track", "name", "bank"});
        auto t = track();
        require(!p.track_locked(ScoreBank::Primary, t) && !p.track_locked(ScoreBank::Derived, t), "Protected track",
                RETAS_DENIED);
        if (p.production())
            grant(caller, STAR_PRODUCTION_READ | STAR_PRODUCTION_WRITE);
        p.rename_track(a.contains("bank") ? bank_of(a.at("bank")) : ScoreBank::Derived, t, string(a.at("name"), 255));
    } else if (op == "track.append") {
        fields(a, {"session", "revision", "timeline", "op", "bank", "name", "parent"});
        if (p.production())
            grant(caller, STAR_PRODUCTION_READ | STAR_PRODUCTION_WRITE);
        p.add_track(a.contains("bank") ? bank_of(a.at("bank")) : ScoreBank::Derived, string(a.at("name"), 255),
                    a.contains("parent") ? number(a.at("parent")) : 0);
    } else if (op == "format") {
        fields(a,
               {"session", "revision", "timeline", "op", "frames", "tracks", "fps", "guide", "page", "frameDisplay"});
        if (a.contains("frames"))
            g.frame_count = int(number(a.at("frames"), score_max_frames, 4));
        if (a.contains("tracks"))
            g.layer_count = int(number(a.at("tracks"), score_max_layers, 1));
        if (a.contains("fps"))
            g.fps = uint16_t(number(a.at("fps"), UINT16_MAX, 1));
        if (a.contains("guide"))
            g.guide_line = uint16_t(number(a.at("guide"), UINT16_MAX));
        if (a.contains("page"))
            g.page = uint16_t(number(a.at("page"), UINT16_MAX));
        if (a.contains("frameDisplay"))
            g.frame_display = uint16_t(number(a.at("frameDisplay"), UINT16_MAX));
        const auto& old = doc.data().general;
        if (g.layer_count != old.layer_count || g.frame_count != old.frame_count || g.fps != old.fps)
            require_resize();
        for (auto& n : p.stage().nodes)
            if (n.kind == StageKind::Artwork)
                require(n.row < size_t(g.layer_count), "Stage refers to a removed track", STAR_CONFLICT);
        doc.set_general(std::move(g));
    } else if (op == "frames.insert" || op == "frames.remove") {
        fields(a, {"session", "revision", "timeline", "op", "first", "count", "adjustMotion"});
        require_resize();
        const bool insert = op == "frames.insert";
        auto f = number(a.at("first"), g.frame_count - (insert ? 0 : 1));
        auto count = number(a.at("count"), score_max_frames, 1);
        bool adjust = a.contains("adjustMotion") && boolean(a.at("adjustMotion"));
        require(insert ? count <= size_t(score_max_frames - g.frame_count)
                       : count <= std::min<size_t>(g.frame_count - 4, g.frame_count - f),
                "Invalid frame range");
        if (insert)
            doc.insert_frames(int(f), count, adjust);
        else
            doc.delete_frames(int(f), count, adjust);
    } else if (op == "track.insert" || op == "track.remove" || op == "track.order") {
        require_resize();
        require(std::ranges::none_of(p.stage().nodes, [](auto& n) { return n.kind == StageKind::Artwork; }),
                "Unlink stage tracks before restructuring the sheet", STAR_CONFLICT);
        if (op == "track.insert") {
            fields(a, {"session", "revision", "timeline", "op", "track", "name"});
            require(doc.insert_layer(int(number(a.at("track"), g.layer_count)), native(p, a.at("name"))), "Track limit",
                    STAR_LIMIT);
        } else if (op == "track.remove") {
            fields(a, {"session", "revision", "timeline", "op", "track"});
            require(doc.delete_layer(track()), "Cannot remove this track", STAR_CONFLICT);
        } else {
            fields(a, {"session", "revision", "timeline", "op", "order"});
            const auto& order = a.at("order");
            require(order.is_array() && order.size() == size_t(g.layer_count), "Invalid track order");
            std::vector<size_t> next;
            std::set<size_t> seen;
            for (auto& t : order) {
                auto i = number(t, g.layer_count - 1);
                require(seen.insert(i).second, "Duplicate track");
                next.push_back(i);
            }
            doc.order_layers(next);
        }
    } else if (op == "autoInput") {
        fields(a, {"session", "revision", "timeline", "op", "bank", "track", "lastTrack", "first", "last", "start",
                   "end", "spacing", "repeats"});
        const auto b = bank_of(a.at("bank"));
        auto t = track(), last = number(a.at("lastTrack"), g.layer_count - 1, t);
        auto f = number(a.at("first"), g.frame_count - 1), end = number(a.at("last"), g.frame_count - 1, f);
        for (auto i = t; i <= last; ++i)
            require_range(p, b, i, f, end - f + 1);
        doc.auto_input(b, int(t), int(last), int(f), int(end), int(number(a.at("start"), INT32_MAX)),
                       int(number(a.at("end"), INT32_MAX)), int(number(a.at("spacing"), score_max_frames, 1)),
                       int(number(a.at("repeats"), score_max_frames)));
    } else
        throw Error(STAR_UNSUPPORTED, "Unknown sheet edit");
}

Json annotations(const Project& p, const Json& a) {
    const auto& objs = p.sheet()->typed_objects();
    auto start = a.contains("offset") ? number(a.at("offset"), objs.motion.size() + objs.pencils.size()) : 0;
    auto count = a.contains("limit") ? number(a.at("limit"), 256, 1) : 128;
    Json rows = Json::array();
    const size_t end = std::min<size_t>(start + count, objs.motion.size() + objs.pencils.size());
    for (size_t i = start; i < end; ++i) {
        if (i < objs.motion.size()) {
            const auto& note = objs.motion.at(i);
            auto& b = note.common;
            Json item = {{"index", i},
                         {"type", "motion"},
                         {"kind", unsigned(note.kind())},
                         {"lane", b.field6},
                         {"track", b.field8},
                         {"first", b.frame0},
                         {"last", b.frame1},
                         {"box", {b.x0, b.y0, b.x1, b.y1}}};
            if (auto t = std::get_if<ScoreTextAttributes>(&note.attributes))
                item["text"] = decode_native_preference_text(t->text, p.encoding());
            if (auto arrow = std::get_if<ScoreArrowAttributes>(&note.attributes))
                item["width"] = arrow->field30;
            rows.push_back(std::move(item));
        } else {
            auto& pen = objs.pencils.at(i - objs.motion.size());
            auto points = Json::array();
            require(pen.points.size() <= 32768, "Pencil path too long", STAR_LIMIT);
            for (auto pt : pen.points)
                points.push_back({pt.x, pt.y});
            rows.push_back({{"type", "pencil"},
                            {"index", i - objs.motion.size()},
                            {"width", pen.stroke_width},
                            {"mode", pen.mode},
                            {"color", pen.color},
                            {"points", std::move(points)}});
        }
    }
    return {{"items", std::move(rows)},
            {"next", end == objs.motion.size() + objs.pencils.size() ? Json(nullptr) : Json(end)}};
}
void annotation(Project& p, const Json& a) {
    auto& doc = *p.sheet();
    auto op = identifier(a.at("op"));
    auto coordinate = [](const Json& x) {
        require(x.is_number_integer(), "Expected an integer coordinate");
        return int(real(x, INT16_MIN, INT16_MAX));
    };
    if (op == "draw" || op == "erase") {
        fields(a, {"session", "revision", "timeline", "op", "points", "mode", "width", "height", "color"});
        auto& points = a.at("points");
        require(points.is_array() && !points.empty() && points.size() <= 32768, "Invalid pencil path");
        ScorePencilObject pen;
        pen.mode = uint16_t(number(a.at("mode"), UINT16_MAX));
        pen.stroke_width = int(number(a.at("width"), 1024, 1));
        for (auto& point : points) {
            require(point.is_array() && point.size() == 2, "Invalid pencil point");
            pen.points.push_back({coordinate(point[0]), coordinate(point[1])});
        }
        if (op == "erase")
            doc.erase_pencil(pen.mode, pen.points, pen.stroke_width, int(number(a.at("height"), 1024, 1)));
        else {
            pen.color = uint32_t(number(a.at("color"), UINT32_MAX));
            doc.add_pencil(std::move(pen));
        }
        return;
    }
    auto index = a.contains("index") ? std::optional<size_t>(number(a.at("index"))) : std::nullopt;
    if (op == "remove") {
        fields(a, {"session", "revision", "timeline", "op", "index"});
        require(index.has_value(), "Expected an annotation index");
        doc.edit_motion(index, {});
        return;
    }
    require(op == "set", "Unknown annotation action");
    fields(a, {"session", "revision", "timeline", "op", "index", "kind", "lane", "first", "last", "track", "box",
               "text", "width"});
    auto obj = index ? doc.typed_objects().motion.at(*index) : ScoreMotionObject{};
    auto& b = obj.common;
    auto kind = number(a.at("kind"), 16);
    require(kind == 1 || kind == 2 || kind == 4 || kind == 8 || kind == 16, "Unknown annotation kind");
    b.kind_flags = uint16_t((b.kind_flags & 0x3000) | kind);
    b.frame0 = int(number(a.at("first"), p.frame_count() - 1));
    b.frame1 = int(number(a.at("last"), p.frame_count() - 1));
    b.field6 = uint16_t(number(a.at("lane"), 16));
    require(b.field6 == 1 || b.field6 == 2 || b.field6 == 4 || b.field6 == 16, "Unknown annotation lane");
    if (a.contains("track"))
        b.field8 = b.field_c = int(number(a.at("track"), doc.data().general.layer_count - 1));
    if (a.contains("box")) {
        const auto& rect = a.at("box");
        require(rect.is_array() && rect.size() == 4, "Invalid annotation box");
        b.x0 = coordinate(rect[0]);
        b.y0 = coordinate(rect[1]);
        b.x1 = coordinate(rect[2]);
        b.y1 = coordinate(rect[3]);
    } else if (!index) {
        b.x0 = 2;
        b.x1 = b.field6 == 16 ? 190 : 30;
        b.y1 = 13;
    }
    if (kind == 2) {
        if (!std::holds_alternative<ScoreTextAttributes>(obj.attributes))
            obj.attributes = ScoreTextAttributes{0xffffff, 0, 1, 12, {}, {}};
        std::get<ScoreTextAttributes>(obj.attributes).text = native(p, a.at("text"));
    } else if (kind == 1) {
        if (!std::holds_alternative<ScoreArrowAttributes>(obj.attributes))
            obj.attributes = ScoreArrowAttributes{4, 1, 0, {}};
        if (a.contains("width"))
            std::get<ScoreArrowAttributes>(obj.attributes).field30 = int(number(a.at("width"), 1024, 1));
    } else
        obj.attributes = std::monostate{};
    doc.edit_motion(index, std::move(obj));
}
}  // namespace

star::Result Session::State::sheet(View& v, const PluginCaller& caller, const std::string& method, const Json& a) {
    auto& p = v.project;
    auto* doc = p.sheet();
    require(doc && p.frame_count() > 0, "No timing sheet", STAR_UNSUPPORTED);
    auto& data = doc->data();
    const auto tracks = data.derived_layers.size(), frames = size_t(p.frame_count());
    const auto frame = [&] { return number(a.at("frame"), frames - 1); };
    const auto track = [&] { return number(a.at("track"), tracks - 1); };
    const auto bank = [&] { return bank_of(a.at("bank")); };
    auto out = Json::object();
    auto reply = [&] {
        out["timeline"] = p.current_timeline();
        out["revision"] = timing_revision;
        out["cursor"] = cursor();
        return result(out);
    };
    if (a.contains("revision"))
        current(number(a.at("revision")) == timing_revision);
    if (a.contains("timeline"))
        current(number(a.at("timeline")) == p.current_timeline());
    if (method == "timeline.sheet") {
        fields(a, {"session", "timeline", "revision"});
        auto& g = data.general;
        out = {{"tracks", tracks},
               {"frames", frames},
               {"fps", g.fps},
               {"guide", g.guide_line},
               {"page", g.page},
               {"frameDisplay", g.frame_display},
               {"visibility", g.visibility},
               {"locked", p.sheet_locked()},
               {"direction", decode_native_preference_text(data.direction, p.encoding())},
               {"mode", data.direction_mode.value_or(0)},
               {"undo", doc->can_undo()},
               {"redo", doc->can_redo()}};
        return reply();
    }
    if (method == "timeline.annotations") {
        fields(a, {"session", "timeline", "revision", "offset", "limit"});
        if (a.contains("offset"))
            current(a.contains("revision"));
        out = annotations(p, a);
        return reply();
    }
    if (method == "timeline.drafts") {
        fields(a, {"session", "timeline", "revision", "track"});
        auto list = Json::array();
        size_t i = tracks;
        for (const auto& lane : p.draft_tracks()) {
            Json item = {{"track", i},
                         {"name", lane.name},
                         {"locked", lane.locked},
                         {"visible", lane.visible},
                         {"count", lane.keys.size()}};
            if (a.contains("track") && i == number(a.at("track"))) {
                auto keys = Json::array();
                for (auto [f, id] : lane.keys)
                    keys.push_back({{"frame", f}, {"drawing", id ? Json(id) : Json(nullptr)}});
                item["keys"] = std::move(keys);
            }
            list.push_back(std::move(item));
            ++i;
        }
        if (a.contains("track"))
            (void)number(a.at("track"), i - 1, tracks);
        out["drafts"] = std::move(list);
        return reply();
    }
    if (method == "timeline.report") {
        fields(a, {"session", "timeline", "revision", "offset", "limit"});
        auto report = p.exposure_report();
        out = {{"numbered", report.numbered}, {"resolved", report.resolved}, {"total", report.missing.size()}};
        size_t first = a.contains("offset") ? number(a.at("offset"), report.missing.size()) : 0;
        if (first)
            current(a.contains("revision"));
        size_t last = std::min<size_t>(report.missing.size(),
                                       first + (a.contains("limit") ? number(a.at("limit"), 512, 1) : 128));
        auto list = Json::array();
        for (size_t i = first; i < last; ++i) {
            auto& m = report.missing.at(i);
            list.push_back({{"bank", bank_name(m.first.bank)},
                            {"track", m.first.track},
                            {"frame", m.first.frame},
                            {"name", m.track_name},
                            {"label", m.label},
                            {"uses", m.occurrences}});
        }
        out["missing"] = std::move(list);
        out["next"] = last == report.missing.size() ? Json(nullptr) : Json(last);
        return reply();
    }
    if (method == "timeline.mapping" || method == "timeline.adjacent") {
        fields(a, {"session", "revision", "timeline", "bank", "track", "frame", "allTracks"});
        auto b = bank();
        auto t = track(), f = frame();
        auto key = p.resolve(b, t, f);
        auto original = p.original_at(t, f);
        static constexpr std::array<std::string_view, 5> matches{"ready", "noKey", "notFound", "multiple", "duplicate"};
        out = {{"drawing", optional_id(key)},
               {"displayed", optional_id(p.displayed(b, t, f))},
               {"binding", optional_id(p.manual_mapping(b, t, f))},
               {"unlinked", p.unlinked(b, t, f)},
               {"original", optional_id(original.id)},
               {"originalStatus", matches.at(size_t(original.status))}};
        if (method == "timeline.mapping") {
            auto options = p.candidates(b, t, f, a.contains("allTracks") && boolean(a.at("allTracks")));
            require(options.size() <= 32768, "Too many matching drawings", STAR_LIMIT);
            out["candidates"] = std::move(options);
        } else {
            auto neighbor = [&](int step) -> Json {
                for (auto pos = int64_t(f) + step; pos >= 0 && pos < int64_t(frames); pos += step) {
                    if (!(layers(data, b).at(t).cells.at(pos).marker & 1))
                        continue;
                    auto id = p.resolve(b, t, size_t(pos));
                    if (id && id != key)
                        return {{"drawing", *id}, {"frame", pos}};
                }
                return nullptr;
            };
            out["previous"] = neighbor(-1);
            out["next"] = neighbor(1);
        }
        return reply();
    }
    if (method == "timeline.transcription" || method == "timeline.transcribe") {
        fields(a, {"session", "revision", "timeline", "track", "frame", "tracks", "frames", "order"});
        auto t = track(), f = frame(), w = number(a.at("tracks"), tracks - t, 1),
             h = number(a.at("frames"), frames - f, 1);
        auto order = a.value("order", "appearance");
        require(order == "appearance" || order == "keyNumber", "Invalid numbering order");
        auto kind = order == "appearance" ? NumberingOrder::Appearance : NumberingOrder::KeyNumber;
        if (method == "timeline.transcription") {
            require(w * h <= 8192, "Transcription window too large", STAR_LIMIT);
            auto preview = preview_transcription(data, t, w, p.encoding(), kind, p.production());
            auto columns = Json::array();
            for (size_t x = 0; x < w; ++x) {
                auto values = Json::array();
                for (size_t y = f; y < f + h; ++y) {
                    auto& value = preview.animation.at(x).at(y);
                    values.push_back({{"mark", unsigned(value.mark)},
                                      {"label", value.label},
                                      {"origin", preview.origins.at(x).at(y)}});
                }
                columns.push_back(std::move(values));
            }
            out["columns"] = std::move(columns);
            return reply();
        }
        writable(v);
        current(a.contains("revision") && a.contains("timeline"));
        for (auto i = t; i < t + w; ++i)
            require_range(p, ScoreBank::Derived, i, f, h);
        transcribe_exposures(*doc, t, f, w, h, p.encoding(), kind, p.production());
    } else {
        writable(v);
        current(a.contains("revision") && a.contains("timeline"));
        if (method == "timeline.protect") {
            fields(a, {"session", "revision", "timeline", "bank", "track", "locked"});
            auto on = boolean(a.at("locked"));
            if (a.contains("track")) {
                require(!p.sheet_locked(), "Protected sheet", RETAS_DENIED);
                p.lock_track(bank(), number(a.at("track"), p.timeline_tracks() - 1), on);
            } else {
                require(!a.contains("bank"), "A bank needs a track");
                p.lock_sheet(on);
            }
            observe(p, caller);
            refresh(v);
            return reply();
        }
        require(!p.sheet_locked(), "Protected sheet", RETAS_DENIED);
        if (method == "timeline.map") {
            fields(a, {"session", "revision", "timeline", "bank", "track", "frame", "drawing"});
            auto b = bank();
            auto t = track(), f = frame();
            require_range(p, b, t, f, 1);
            if (a.at("drawing").is_null())
                p.clear_mapping(b, t, f);
            else
                p.map_exposure(b, t, f, number(a.at("drawing"), UINT64_MAX, 1));
        } else if (method == "timeline.writeCells") {
            fields(a, {"session", "revision", "timeline", "bank", "track", "frame", "columns"});
            auto b = bank();
            auto t = track(), f = frame();
            auto& cols = a.at("columns");
            require(cols.is_array() && !cols.empty() && cols.size() <= tracks - t, "Invalid sheet rectangle");
            const auto count = cols.front().size();
            require(count > 0 && count <= frames - f && count * cols.size() <= 16384, "Invalid sheet range");
            ExposureBlock block;
            for (auto& col : cols) {
                require(col.is_array() && col.size() == count, "Ragged sheet rectangle");
                require_range(p, b, t + block.size(), f, count);
                auto& items = block.emplace_back();
                for (auto& value : col)
                    items.push_back(cell(value));
            }
            write_exposures(*doc, b, t, f, block, p.encoding());
        } else if (method == "timeline.editSheet") {
            edit_sheet(p, caller, a);
        } else if (method == "timeline.annotation") {
            annotation(p, a);
        } else if (method == "timeline.newDraft") {
            fields(a, {"session", "revision", "timeline", "track", "frame", "name"});
            auto t = number(a.at("track"), p.timeline_tracks(), tracks);
            require(t == p.timeline_tracks() || !p.track_locked(ScoreBank::Derived, t), "Protected draft",
                    RETAS_DENIED);
            out["drawing"] = p.new_draft(t, frame(), a.contains("name") ? string(a.at("name"), 255) : "");
        } else if (method == "timeline.draft") {
            auto op = identifier(a.at("op"));
            if (op == "add") {
                fields(a, {"session", "revision", "timeline", "op", "name"});
                out["track"] = p.add_draft(string(a.at("name"), 255));
            } else {
                auto t = number(a.at("track"), p.timeline_tracks() - 1, tracks);
                require(!p.track_locked(ScoreBank::Derived, t), "Protected draft", RETAS_DENIED);
                if (op == "remove") {
                    fields(a, {"session", "revision", "timeline", "op", "track"});
                    p.remove_draft(t);
                } else if (op == "show") {
                    fields(a, {"session", "revision", "timeline", "op", "track", "visible"});
                    p.show_draft(t, boolean(a.at("visible")));
                } else if (op == "set") {
                    fields(a, {"session", "revision", "timeline", "op", "track", "frame", "drawing"});
                    p.set_draft(t, frame(), a.at("drawing").is_null() ? 0 : number(a.at("drawing"), UINT64_MAX, 1));
                } else if (op == "removeKey") {
                    fields(a, {"session", "revision", "timeline", "op", "track", "frame"});
                    p.cancel_exposure(ScoreBank::Derived, t, frame());
                } else
                    throw Error(RETAS_INVALID, "Unknown draft edit");
            }
        } else
            throw Error(STAR_UNSUPPORTED, "Unknown timeline method");
    }
    if (!v.unbound && method != "timeline.draft" && method != "timeline.newDraft" && method != "timeline.annotation") {
        v.track = std::min(v.track, layers(doc->data(), v.bank).size() - 1);
        v.frame = std::min(v.frame, size_t(p.frame_count() - 1));
        if (v.seek)
            v.seek({v.bank, v.track, v.frame});
        else
            p.seek(v.bank, v.track, v.frame);
    }
    observe(p, caller);
    refresh(v);
    return reply();
}
}  // namespace retas::studio::sdk
