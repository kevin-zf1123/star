#include "session.hpp"
#include <algorithm>
namespace retas::studio::sdk {
namespace {
constexpr std::array<std::string_view, 8> axes{"x", "y", "scale", "angle", "opacity", "scaleY", "pivotX", "pivotY"};
constexpr std::array<std::string_view, 3> modes{"hold", "linear", "bezier"};
constexpr std::array<std::string_view, 3> colors{"color", "monotone", "halftone"};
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
                                {"interpolation", modes.at(size_t(key.interpolation))},
                                {"left", key.left},
                                {"right", key.right},
                                {"incoming", key.incoming},
                                {"outgoing", key.outgoing}});
            channels[std::string(axes[a])] = {{"base", channel.base}, {"keys", std::move(keys)}};
        }
        nodes.push_back({{"id", node.id},
                         {"parent", node.parent},
                         {"name", node.title},
                         {"kind", unsigned(node.kind)},
                         {"enabled", node.enabled},
                         {"width", node.width},
                         {"height", node.height},
                         {"media", node.media},
                         {"uniform", node.motion.uniform},
                         {"role", unsigned(node.role)},
                         {"look",
                          {{"visible", node.look.visible ? Json(*node.look.visible) : Json(nullptr)},
                           {"opacity", node.look.opacity},
                           {"tint", node.look.tint ? Json(*node.look.tint) : Json(nullptr)},
                           {"mode", colors.at(size_t(node.look.mode))},
                           {"changes", node.look.changes}}},
                         {"track", node.row},
                         {"bank", bank_name(node.bank)},
                         {"channels", std::move(channels)}});
    }
    return nodes;
}
void set_node(StageNode& n, const Json& a, size_t frames) {
    fields(a,
           {"name", "enabled", "width", "height", "uniform", "visible", "opacity", "tint", "mode", "eye", "changes"});
    if (a.contains("name"))
        n.title = string(a.at("name"), 4096);
    if (a.contains("enabled"))
        n.enabled = boolean(a.at("enabled"));
    if (a.contains("uniform")) {
        n.motion.uniform = boolean(a.at("uniform"));
        require(n.motion.uniform || n.kind != StageKind::Camera, "Camera scale must be uniform");
    }
    if (a.contains("width") || a.contains("height")) {
        require(n.kind == StageKind::Video || n.kind == StageKind::Camera, "Expected a camera or movie");
        n.width = int(number(a.at("width"), INT32_MAX));
        n.height = int(number(a.at("height"), INT32_MAX));
    }
    auto& look = n.look;
    if (a.contains("visible")) {
        if (a.at("visible").is_null())
            look.visible.reset();
        else
            look.visible = boolean(a.at("visible"));
    }
    if (a.contains("opacity"))
        look.opacity = unsigned(number(a.at("opacity"), 100));
    if (a.contains("tint")) {
        if (a.at("tint").is_null())
            look.tint.reset();
        else
            look.tint = unsigned(number(a.at("tint"), 0xffffff));
    }
    if (a.contains("mode"))
        look.mode = PreviewReferenceMode(index(colors, a.at("mode")));
    if (a.contains("changes")) {
        const auto& changes = a.at("changes");
        require(changes.is_array() && changes.size() <= frames + 1, "Invalid visibility changes");
        look.changes.clear();
        for (const auto& row : changes) {
            require(row.is_array() && row.size() == 2 && row.at(1).is_number_integer(), "Invalid visibility key");
            require(look.changes.emplace(unsigned(number(row.at(0), frames)), int(real(row.at(1), -1, 1))).second,
                    "Duplicate visibility key");
        }
    }
    if (a.contains("eye")) {
        auto& r = a.at("eye");
        fields(r, {"first", "end", "visible"});
        auto first = number(r.at("first"), frames - 1);
        look.set_range(unsigned(first), unsigned(number(r.at("end"), frames, first + 1)), boolean(r.at("visible")));
    }
}
void edit_key(StageNode& node, const Json& a, int frames) {
    fields(a, {"session", "revision", "node", "axis", "frame", "value", "interpolation", "op", "incoming", "outgoing",
               "left", "right"});
    auto axis = StageAxis(index(axes, a.at("axis")));
    if (axis == StageAxis::ScaleY && (node.kind == StageKind::Camera || node.motion.uniform))
        axis = StageAxis::Scale;
    auto& curve = node.motion[axis];
    auto op = a.value("op", "set");
    if (op == "remove") {
        fields(a, {"session", "revision", "node", "axis", "op", "frame"});
        current(curve.erase(real(a.at("frame"), 0, frames - 1)));
        return;
    }
    require(op == "base" || op == "set", "Unknown key operation");
    auto value = real(a.at("value"));
    if (axis == StageAxis::Opacity)
        require(value >= 0 && value <= 100, "Invalid opacity");
    if (axis == StageAxis::Scale || axis == StageAxis::ScaleY)
        require(value >= .01 && value <= 100000, "Invalid scale");
    if (op == "base") {
        fields(a, {"session", "revision", "node", "axis", "op", "value"});
        curve.base = value;
        return;
    }
    double frame = real(a.at("frame"), 0, frames - 1);
    auto prior = curve.find(frame);
    auto k = prior ? *prior : MotionKey{frame, value};
    k.value = value;
    if (a.contains("interpolation"))
        k.interpolation = Interpolation(index(modes, a.at("interpolation")));
    if (a.contains("incoming"))
        k.incoming = real(a.at("incoming"));
    if (a.contains("outgoing"))
        k.outgoing = real(a.at("outgoing"));
    if (a.contains("left"))
        k.left = real(a.at("left"), 0, 1);
    if (a.contains("right"))
        k.right = real(a.at("right"), 0, 1);
    curve.set(k);
}
}  // namespace
star::Result Session::State::timeline(View& v, const PluginCaller& c, const std::string& method, const Json& args) {
    auto& p = v.project;
    auto a = args;
    if (method.starts_with("stage.") || method == "timeline.get") {
        if (a.contains("timeline")) {
            current(number(a.at("timeline")) == p.current_timeline());
            a.erase("timeline");
        }
        if (a.contains("revision") && (method == "stage.get" || method == "timeline.get")) {
            current(number(a.at("revision")) == timing_revision);
            a.erase("revision");
        }
    }
    auto* sheet = p.sheet();
    require(sheet, "No timing sheet", STAR_UNSUPPORTED);
    if (method == "stage.sample") {
        fields(a, {"session", "revision", "node", "frame", "camera"});
        if (a.contains("revision"))
            current(number(a.at("revision")) == timing_revision);
        auto* n = p.stage().find(number(a.at("node")));
        auto* base = p.drawing_base();
        require(n && base, "Unknown node or missing paper");
        auto f = real(a.at("frame"), 0, p.frame_count() - 1);
        auto sample =
            p.stage().sample(n, f, base->width(), base->height(), !a.contains("camera") || boolean(a.at("camera")));
        auto values = Json::object();
        for (size_t i = 0; i < axes.size(); ++i)
            values[std::string(axes[i])] = n->motion.channels[i].at(f);
        return result({{"revision", timing_revision},
                       {"channels", values},
                       {"transform", n->transform(f).m},
                       {"inverse", sample.inverse},
                       {"opacity", sample.opacity},
                       {"gate", sample.gate},
                       {"inset", sample.inset}});
    }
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
            tracks.push_back({{"name", p.track_title(b, i)},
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
                fields(a, {"session", "revision", "op", "kind", "name", "width", "height", "track", "bank", "parent",
                           "media"});
                auto kind = identifier(a.at("kind"));
                StageNode n;
                n.title = string(a.at("name"), 255);
                if (a.contains("parent"))
                    n.parent = number(a.at("parent"));
                if (kind == "camera") {
                    n.kind = StageKind::Camera;
                    n.width = int(number(a.at("width"), INT32_MAX, 1));
                    n.height = int(number(a.at("height"), INT32_MAX, 1));
                } else if (kind == "video") {
                    n.kind = StageKind::Video;
                    n.media = number(a.at("media"), UINT64_MAX, 1);
                    auto* video = p.media().find(n.media);
                    require(video && video->info.video() && !video->locked, "Unknown or locked video", RETAS_DENIED);
                } else if (kind == "folder")
                    n.kind = StageKind::Folder;
                else if (kind == "artwork") {
                    n.bank = bank_of(a.at("bank"));
                    n.row = number(a.at("track"));
                    require(!p.track_locked(n.bank, n.row), "Locked track", RETAS_DENIED);
                } else
                    throw Error(STAR_UNSUPPORTED, "Unsupported stage node");
                (void)stage.add(std::move(n));
            } else if (op == "update" || op == "remove") {
                auto id = number(a.at("node"));
                movable(p, id);
                if (op == "remove") {
                    fields(a, {"session", "revision", "op", "node"});
                    require(stage.children(id).empty(), "Dissolve the group before removing it", STAR_CONFLICT);
                    std::erase_if(stage.nodes, [=](auto& n) { return n.id == id; });
                } else {
                    fields(a, {"session", "revision", "op", "node", "set"});
                    set_node(*stage.find(id), a.at("set"), p.frame_count());
                }
            } else if (op == "move" || op == "group") {
                std::vector<StageId> ids;
                require(a.contains("node") != a.contains("nodes"), "Supply a node or nodes");
                if (a.contains("nodes")) {
                    require(a.at("nodes").is_array() && !a.at("nodes").empty() && a.at("nodes").size() <= 512,
                            "Expected 1 to 512 nodes");
                    for (auto& n : a.at("nodes"))
                        ids.push_back(number(n));
                } else
                    ids.push_back(number(a.at("node")));
                for (auto id : ids)
                    movable(p, id);
                if (op == "move") {
                    fields(a, {"session", "revision", "op", "node", "nodes", "parent", "before"});
                    stage.move(ids, number(a.at("parent")), a.contains("before") ? number(a.at("before")) : 0);
                } else {
                    fields(a, {"session", "revision", "op", "node", "nodes", "name", "width", "height"});
                    const bool camera = a.contains("width") || a.contains("height");
                    stage.group(ids, string(a.at("name"), 255), camera ? int(number(a.at("width"), INT32_MAX, 1)) : 0,
                                camera ? int(number(a.at("height"), INT32_MAX, 1)) : 0);
                }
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
            auto stage = p.stage();
            auto id = number(a.at("node"));
            movable(p, id);
            edit_key(*stage.find(id), a, p.frame_count());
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
