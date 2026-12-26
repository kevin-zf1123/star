#include "session.hpp"
#include <algorithm>
namespace retas::studio::sdk {
namespace {
constexpr std::array<std::string_view, 8> axes{"x", "y", "scale", "angle", "opacity", "scaleY", "pivotX", "pivotY"};
constexpr std::array<std::string_view, 3> modes{"hold", "linear", "bezier"};
auto index(const auto& values, const Json& name) {
    const auto it = std::ranges::find(values, string(name, 32));
    require(it != values.end(), "Unknown axis or interpolation");
    return size_t(it - values.begin());
}
void editable_node(const Project& p, const StageNode& node) {
    if (node.kind == StageKind::Artwork)
        require(!p.track_locked(node.bank, node.row), "Locked track", RETAS_DENIED);
    else if (node.kind == StageKind::Video) {
        auto* clip = p.media().find(node.media);
        require(clip && !clip->locked, "Locked or missing media", RETAS_DENIED);
    }
}
void movable(const Project& p, StageId id) {
    const auto& stage = p.stage();
    auto* item = stage.find(id);
    require(item, "Unknown stage node");
    editable_node(p, *item);
    if (!item->group())
        return;
    const auto children = stage.descendants(id);
    std::set<StageId> affected(children.begin(), children.end());
    for (auto& n : stage.nodes)
        if (affected.contains(n.id))
            editable_node(p, n);
}
Json stage_info(const TimelineStage& stage) {
    auto nodes = Json::array();
    for (const auto& node : stage.nodes) {
        auto channels = Json::object();
        for (size_t a = 0; a < axes.size(); ++a) {
            const auto& channel = node.motion.channels[a];
            Json keys = Json::array();
            for (auto& key : channel.keys)
                keys.push_back({{"frame", key.frame},
                                {"value", key.value},
                                {"interpolation", modes.at(size_t(key.interpolation))}});
            channels[std::string(axes[a])] = {{"base", channel.base}, {"keys", std::move(keys)}};
        }
        nodes.push_back({{"id", node.id},
                         {"parent", node.parent},
                         {"name", node.title},
                         {"kind", unsigned(node.kind)},
                         {"enabled", node.enabled},
                         {"track", node.row},
                         {"bank", bank_name(node.bank)},
                         {"channels", std::move(channels)}});
    }
    return nodes;
}
}  // namespace
star::Result Session::State::timeline(View& v, const PluginCaller& c, const std::string& method, const Json& a) {
    auto& p = v.project;
    if (method.starts_with("light.")) {
        if (method == "light.add" || method == "light.remove") {
            writable(v);
            current(number(a.at("revision")) == p.light_revision());
            auto drawing = number(a.at("drawing"), UINT64_MAX, 1);
            (void)p.drawing(drawing);
            const auto kind = identifier(a.at("scope"));
            require(kind == "drawing" || kind == "shared", "Unknown light-table scope");
            auto scope = kind == "drawing" ? ReferenceScope::Drawing : ReferenceScope::Shared;
            if (method == "light.add") {
                fields(a, {"session", "revision", "drawing", "scope"});
                (void)p.reference(std::array<DrawingId, 1>{drawing}, scope);
            } else {
                fields(a, {"session", "revision", "drawing", "scope", "registration"});
                ReferenceKey key{drawing, uint32_t(number(a.at("registration"), UINT32_MAX, 1))};
                current(p.reference_info(key, scope).has_value());
                p.unreference(key, scope);
            }
            refresh(v);
        } else if (method == "light.set") {
            fields(a, {"session", "revision", "opacity"});
            writable(v);
            current(number(a.at("revision")) == p.light_revision());
            if (p.table_opacity(unsigned(number(a.at("opacity"), 100))))
                refresh(v);
        } else
            fields(a, {"session"});
        auto all = Json::array();
        for (auto& ref : p.references())
            all.push_back({{"drawing", ref.id},
                           {"opacity", ref.opacity},
                           {"visible", ref.visible},
                           {"registration", ref.registration},
                           {"scope", ref.scope == ReferenceScope::Drawing ? "drawing" : "shared"},
                           {"tracked", ref.tracked}});
        return result(
            {{"revision", p.light_revision()}, {"opacity", p.table_opacity()}, {"references", std::move(all)}});
    }
    auto* sheet = p.sheet();
    require(sheet, "No timing sheet", STAR_UNSUPPORTED);
    if (method == "stage.get") {
        fields(a, {"session"});
        return result({{"timeline", p.current_timeline()},
                       {"revision", timing_revision},
                       {"nodes", stage_info(p.stage())},
                       {"cursor", cursor()}});
    }
    if (method == "timeline.get") {
        fields(a, {"session", "bank", "track", "first", "count"});
        auto b = bank_of(a.at("bank"));
        const auto& rows = layers(sheet->data(), b);
        auto track = number(a.at("track")), first = number(a.at("first")), count = number(a.at("count"), 512, 1);
        require(track < rows.size() && first < size_t(p.frame_count()) && count <= size_t(p.frame_count()) - first,
                "Range outside sheet");
        auto cells = Json::array(), tracks = Json::array(), pages = Json::array();
        for (size_t i = 0; i < rows.size(); ++i)
            tracks.push_back({{"name", decode_native_preference_text(rows[i].name, p.encoding())},
                              {"locked", p.track_locked(b, i)}});
        for (size_t i = 0; i < p.timeline_count(); ++i)
            pages.push_back(
                {{"name", p.timeline_info(i).name}, {"rate", p.timeline_rate(i)}, {"frames", p.timeline_frames(i)}});
        for (auto f = first; f < first + count; f++) {
            auto mark = exposure(rows.at(track).cells.at(f), p.encoding());
            auto id = p.resolve(b, track, f);
            cells.push_back({{"frame", f},
                             {"mark", unsigned(mark.mark)},
                             {"label", mark.label},
                             {"drawing", id ? Json(*id) : Json(nullptr)}});
        }
        return result({{"revision", timing_revision},
                       {"locked", p.sheet_locked()},
                       {"timeline", p.current_timeline()},
                       {"timelines", std::move(pages)},
                       {"rate", p.frame_rate()},
                       {"frames", p.frame_count()},
                       {"tracks", std::move(tracks)},
                       {"cells", std::move(cells)},
                       {"cursor", cursor()}});
    }
    writable(v);
    if (method == "timeline.select" || method == "timeline.create") {
        const bool create = method == "timeline.create";
        if (create) {
            fields(a, {"session", "revision", "bank", "name", "frames", "fps", "copy"});
            current(number(a.at("revision")) == timing_revision);
            require(!p.sheet_locked() && p.can_add_timeline(), "Cannot add a timeline here", RETAS_DENIED);
            p.remember_timeline(v.bank, v.track, v.frame);
            p.add_timeline(string(a.at("name"), 255), int(number(a.at("frames"), score_max_frames, 4)),
                           int(number(a.at("fps"), UINT16_MAX, 1)), boolean(a.at("copy")), bank_of(a.at("bank")));
        } else
            fields(a, {"session", "timeline"});
        auto page = create ? p.current_timeline() : number(a.at("timeline"), p.timeline_count() - 1);
        if (v.timeline)
            v.timeline(page, create);
        else {
            p.select_timeline(page);
            auto& g = p.sheet()->data().general;
            v.bank = p.timeline_info(page).bank;
            v.frame = std::min(size_t(g.current_frame), size_t(g.frame_count - 1));
            v.track = std::min(size_t(g.current_layer), size_t(g.layer_count - 1));
            p.seek(v.bank, v.track, v.frame);
        }
        current(p.current_timeline() == page);
    } else {
        current(number(a.at("revision")) == timing_revision);
        require(!p.sheet_locked(), "Locked sheet", RETAS_DENIED);
        if (method == "timeline.history") {
            fields(a, {"session", "revision", "timeline", "redo"});
            current(number(a.at("timeline")) == p.current_timeline());
            const auto redo = boolean(a.at("redo"));
            if (p.timing_changes_drawings(redo))
                grant(c, STAR_DOCUMENT_READ | STAR_DOCUMENT_WRITE);
            if (v.timing_history) {
                const auto status = v.timing_history(redo);
                require(status == RETAS_OK, "Another history owns the next step", status);
                if (v.coordinates)
                    v.coordinates(v);
            } else {
                require(p.replay_timing(redo), "Timing history unavailable", RETAS_DENIED);
                if (!v.unbound && v.frame < size_t(p.frame_count()) &&
                    v.track < layers(p.sheet()->data(), v.bank).size())
                    p.seek(v.bank, v.track, v.frame);
            }
        } else if (method == "stage.edit") {
            auto stage = p.stage();
            const auto op = identifier(a.at("op"));
            if (op == "add") {
                fields(a, {"session", "revision", "op", "kind", "name", "width", "height", "track", "bank", "parent"});
                auto kind = identifier(a.at("kind"));
                StageNode n;
                n.title = string(a.at("name"), 255);
                if (a.contains("parent"))
                    n.parent = number(a.at("parent"));
                if (kind == "camera") {
                    n.kind = StageKind::Camera;
                    n.width = int(number(a.at("width"), INT32_MAX, 1));
                    n.height = int(number(a.at("height"), INT32_MAX, 1));
                } else if (kind == "folder")
                    n.kind = StageKind::Folder;
                else if (kind == "artwork") {
                    n.bank = bank_of(a.at("bank"));
                    n.row = number(a.at("track"));
                    require(!p.track_locked(n.bank, n.row), "Locked track", RETAS_DENIED);
                } else
                    throw Error(STAR_UNSUPPORTED, "Unsupported stage node");
                (void)stage.add(std::move(n));
            } else if (op == "move") {
                fields(a, {"session", "revision", "op", "node", "parent", "before"});
                auto id = number(a.at("node"));
                movable(p, id);
                stage.move(std::array<StageId, 1>{id}, number(a.at("parent")), number(a.at("before")));
            } else if (op == "dissolve") {
                fields(a, {"session", "revision", "op", "node"});
                movable(p, number(a.at("node")));
                stage.dissolve(number(a.at("node")));
            } else
                throw Error(STAR_UNSUPPORTED, "Unsupported stage edit");
            stage.validate();
            if (v.stage)
                v.stage(std::move(stage));
            else
                p.set_stage(std::move(stage));
        } else if (method == "stage.key") {
            fields(a, {"session", "revision", "node", "axis", "frame", "value", "interpolation"});
            auto stage = p.stage();
            auto* node = stage.find(number(a.at("node")));
            require(node, "Unknown stage node");
            editable_node(p, *node);
            auto axis = StageAxis(index(axes, a.at("axis")));
            auto mode = Interpolation(index(modes, a.at("interpolation")));
            auto frame = real(a.at("frame"), 0, p.frame_count() - 1);
            if (axis == StageAxis::ScaleY && (node->kind == StageKind::Camera || node->motion.uniform))
                axis = StageAxis::Scale;
            auto value = real(a.at("value"));
            if (axis == StageAxis::Opacity)
                require(value >= 0 && value <= 100, "Invalid opacity");
            if (axis == StageAxis::Scale || axis == StageAxis::ScaleY)
                require(value >= .01 && value <= 100000, "Invalid scale");
            node->value(axis, frame, value, true, mode);
            auto& curve = node->motion[axis];
            if (const auto* existing = curve.find(frame)) {
                auto updated = *existing;
                updated.interpolation = mode;
                curve.set(updated);
            }
            stage.validate();
            if (v.stage)
                v.stage(std::move(stage));
            else
                p.set_stage(std::move(stage));
        } else {
            fields(a, {"session", "revision", "timeline", "bank", "track", "frame", "op", "drawing"});
            current(number(a.at("timeline")) == p.current_timeline());
            auto b = bank_of(a.at("bank"));
            auto t = number(a.at("track")), f = number(a.at("frame"));
            require(t < layers(sheet->data(), b).size() && f < size_t(p.frame_count()), "Cell out of range");
            require(!p.track_locked(b, t), "Locked track", RETAS_DENIED);
            auto op = identifier(a.at("op"));
            require((op == "assign") == a.contains("drawing"), "Expected a drawing only when assigning");
            if (op == "assign")
                p.place_exposure(b, t, f, number(a.at("drawing")));
            else if (op == "remove")
                p.cancel_exposure(b, t, f);
            else if (op == "blank") {
                if (p.production() && b == ScoreBank::Derived) {
                    auto grid = p.production()->progress(sheet->data(), p.encoding());
                    auto& cells = sheet->data().derived_layers.at(t).cells;
                    for (auto i = f; i < size_t(p.frame_count()) && (i == f || !(cells.at(i).marker & 9)); ++i)
                        if (auto* task = grid.at(t, i))
                            require(!task->locked, "Locked number", RETAS_DENIED);
                }
                p.mark_blank(b, t, f);
            } else
                throw Error(RETAS_INVALID, "Unknown exposure operation");
            if (!v.unbound && v.bank == b && v.track == t) {
                if (v.seek)
                    v.seek({b, t, v.frame});
                else
                    p.seek(b, t, v.frame);
            }
        }
    }
    observe(p, c);
    refresh(v);
    return result({{"timeline", p.current_timeline()}, {"revision", timing_revision}, {"cursor", cursor()}});
}
}  // namespace retas::studio::sdk
