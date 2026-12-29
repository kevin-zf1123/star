#include "artwork.hpp"
#include "../project/transform_art.hpp"
#include "../render/lettering.hpp"
#include "../render/text_layout.hpp"
#include "../../io/brush/tool_values.hpp"
#include "retas/frame_move.hpp"
#include "retas/vanishing_point_move.hpp"
#include "retas/selection_tools.hpp"
#include <cmath>

namespace retas::studio::sdk {
namespace {
constexpr unsigned origin = 0x40001008, camera = 0x40002008, vanishing = 0x40000080;
int coord(const Json& n) {
    require(n.is_number_integer(), "Expected an integer coordinate");
    return int(real(n, -1000000, 1000000));
}
std::array<int, 2> point(const Json& xy) {
    require(xy.is_array() && xy.size() == 2, "Expected [x,y]");
    return {coord(xy[0]), coord(xy[1])};
}
FrameLength pixels(double n, double dpi) {
    return {n, 0, dpi};
}
FrameTarget where(const DocumentData& d) {
    return {size_t(d.current_layer), size_t(d.layers.at(d.current_layer).current_plane)};
}
Bytes encode(const Json& text, NativePreferenceEncoding encoding, size_t limit) {
    auto value = string(text, limit);
    auto bytes = encode_native_preference_text(value, encoding);
    require(bytes.size() <= limit && decode_native_preference_text(bytes, encoding) == value, "Unrepresentable text");
    return bytes;
}
Json describe_text(const Plane& plane, NativePreferenceEncoding encoding) {
    auto t = decode_text_parameters(plane.specific);
    auto layout = lettering::layout_of(t);
    Json arc = nullptr;
    if (auto& a = plane.arc; a)
        arc = {{"radius", a->radius},
               {"start", a->start},
               {"sweep", a->sweep},
               {"inward", a->inward},
               {"justify", a->justify}};
    auto font = lettering::decode(t.font_name, encoding);
    auto type = parameters::write(layout.options, recipe("view/text"), Form::Point);
    return {{"kind", "text"},
            {"text", lettering::decode(t.text, encoding)},
            {"font", font},
            {"size", t.font_size},
            {"color", t.text_color},
            {"anchor", t.text_anchor},
            {"line", bool(t.line_enabled)},
            {"lineAnchor", t.line_anchor},
            {"lineColor", t.line_color},
            {"width", layout.width},
            {"height", layout.height},
            {"reading", layout.reading},
            {"style", Json(type)},
            {"arc", std::move(arc)}};
}
void publish_text(Project& p, Document& doc, const Json& a, const std::string& label) {
    fields(a, {"session", "target", "kind", "op", "label", "text", "font", "size", "color", "anchor", "line",
               "lineAnchor", "lineColor", "width", "height", "reading", "style", "arc"});
    auto op = identifier(a.at("op"));
    using lettering::Publish;
    require(op == "create" || op == "append" || op == "indication" || op == "update" || op == "bake",
            "Unknown text operation");
    auto& d = doc.data;
    auto& active = *d.active_plane();
    auto& layer = d.layers.at(d.current_layer);
    const bool editing = op == "update";
    require(!editing || active.family == lettering::plane, "No text on this plane", STAR_UNSUPPORTED);
    if (op == "bake")
        require(!layer.appearance.lock_alpha && layer.appearance.visible() && !layer.provider_object,
                "Cannot bake on a locked plane", RETAS_DENIED);
    if (op == "append")
        require(layer.family == lettering::normal || layer.family == lettering::indication, "No active text layer",
                STAR_UNSUPPORTED);
    auto t = editing ? decode_text_parameters(active.specific) : TextParameters{};
    auto layout = lettering::layout_of(t);
    if (!editing || a.contains("text"))
        t.text = encode(a.at("text"), p.encoding(), 65535);
    if (a.contains("style")) {
        auto& fields = a.at("style");
        require(fields.is_object(), "Expected text properties");
        auto allowed = parameters::write(layout.options, recipe("view/text"), Form::Point);
        for (const auto& [key, _] : fields.items())
            require(allowed.contains(key), "Unknown text property");
        auto prior = layout.options;
        parameters::read(nlohmann::ordered_json(fields), layout.options);
        if (prior.font_family != layout.options.font_family)
            t.font_name = encode(layout.options.font_family, p.encoding(), 255);
        if (prior.font_size != layout.options.font_size)
            t.font_size = std::max(1, int(std::lround(layout.options.font_size)));
    }
    if (a.contains("font"))
        t.font_name = encode(a.at("font"), p.encoding(), 255);
    if (a.contains("size")) {
        layout.options.font_size = real(a.at("size"), 1, 2048);
        t.font_size = std::max(1, int(std::lround(layout.options.font_size)));
    } else if (!editing && !a.contains("style"))
        layout.options.font_size = t.font_size;
    layout.options.font_family = lettering::decode(t.font_name, p.encoding());
    if (a.contains("color"))
        t.text_color = uint32_t(number(a.at("color"), 0xffffff));
    if (a.contains("lineColor"))
        t.line_color = uint32_t(number(a.at("lineColor"), 0xffffff));
    if (a.contains("anchor"))
        t.text_anchor = point(a.at("anchor"));
    if (a.contains("lineAnchor"))
        t.line_anchor = point(a.at("lineAnchor"));
    if (a.contains("line"))
        t.line_enabled = boolean(a.at("line"));
    if (a.contains("width"))
        layout.width = int(number(a.at("width"), 1000000));
    if (a.contains("height"))
        layout.height = int(number(a.at("height"), 1000000));
    if (a.contains("reading"))
        layout.reading = string(a.at("reading"), 65535, true);
    auto arc = editing ? active.arc : std::optional<TextArc>{};
    if (a.contains("arc")) {
        auto& value = a.at("arc");
        if (value.is_null())
            arc.reset();
        else {
            fields(value, {"radius", "start", "sweep", "inward", "justify"});
            if (!arc)
                arc.emplace();
            if (value.contains("radius"))
                arc->radius = unsigned(number(value.at("radius"), 65535, 1));
            if (value.contains("start"))
                arc->start = unsigned(number(value.at("start"), 359));
            if (value.contains("sweep"))
                arc->sweep = unsigned(number(value.at("sweep"), 360, 1));
            if (value.contains("inward"))
                arc->inward = boolean(value.at("inward"));
            if (value.contains("justify"))
                arc->justify = boolean(value.at("justify"));
        }
    }
    lettering::set_layout(t, layout);
    const auto mode = editing        ? Publish::Edit
                      : op == "bake" ? Publish::Bake
                      : op == "indication" || (op == "append" && layer.family == lettering::indication)
                          ? Publish::Indication
                          : Publish::Create;
    lettering::publish(doc, p.encoding(), std::move(t), arc, mode, op == "append", label);
}
}  // namespace

Json plane_content(const Project& p, const Document& doc) {
    auto& d = doc.data;
    auto& pl = *d.active_plane();
    require(!pl.opaque && !d.layers.at(d.current_layer).opaque, "Opaque content", STAR_UNSUPPORTED);
    const auto target = where(d);
    if (pl.family == 0x40000010)
        return adjustment_content(pl);
    if (pl.family == lettering::plane)
        return describe_text(pl, p.encoding());
    if (pl.family == camera || pl.family == origin) {
        auto q = frame_parameters(d, target);
        auto corners = Json::array();
        for (auto c : frame_geometry(d, target).corners)
            corners.push_back({c.x, c.y});
        return {{"kind", "frame"},
                {"origin", pl.family == origin},
                {"position", {q.point.x, q.point.y}},
                {"scale", q.scale},
                {"angle", q.angle},
                {"corners", std::move(corners)}};
    }
    if (pl.family == vanishing) {
        auto values = vanishing_point_parameters(d, {target.layer, target.plane});
        auto positions = vanishing_point_pixels(values, d.base.dpi);
        auto points = Json::array();
        for (size_t i = 0; i < positions.size(); ++i)
            points.push_back(
                {{"position", {positions[i].x, positions[i].y}}, {"selected", bool(values.points[i].selected)}});
        return {{"kind", "perspective"},
                {"angleStep", values.angle_step},
                {"color", values.color},
                {"opacity", values.opacity},
                {"points", std::move(points)}};
    }
    return {{"kind", pl.raster ? "raster" : "other"}, {"family", pl.family}};
}
void set_content(Project& p, Document& doc, const Json& a) {
    auto kind = identifier(a.at("kind"));
    auto label = a.contains("label") ? string(a.at("label"), 256) : "@layers.change";
    auto& d = doc.data;
    const auto type = d.active_plane()->family;
    if (kind == "text")
        return publish_text(p, doc, a, label);
    // Begin/Cancel can dirty a native frame. Only exchange a finished edit.
    const auto target = where(d);
    if (kind == "frame") {
        fields(a, {"session", "target", "kind", "position", "scale", "angle", "preset", "label"});
        require(type == camera || type == origin, "Expected a frame plane", STAR_UNSUPPORTED);
        require(type == camera || (!a.contains("scale") && !a.contains("angle")), "Origin frame only translates");
        auto packet = frame_settings(d, target);
        if (a.contains("position")) {
            auto [x, y] = point(a.at("position"));
            packet.position = {pixels(x, d.base.dpi), pixels(y, d.base.dpi)};
        }
        if (a.contains("scale"))
            packet.scale = real(a.at("scale"), .01, 100000);
        if (a.contains("angle"))
            packet.angle = real(a.at("angle"), -36000, 36000);
        auto staged = doc;
        staged.begin_frame_move(target);
        if (a.contains("preset")) {
            fields(a, {"session", "target", "kind", "preset", "label"});
            staged.apply_frame_preset(FramePreset(number(a.at("preset"), 4)));
        } else {
            require(a.contains("position") || a.contains("scale") || a.contains("angle"), "Empty frame edit");
            staged.apply_frame_settings(packet);
        }
        staged.accept_frame_move(label);
        std::swap(staged, doc);
    } else if (kind == "perspective") {
        fields(a, {"session", "target", "kind", "angleStep", "color", "opacity", "points", "label"});
        require(type == vanishing, "Expected a vanishing point plane", STAR_UNSUPPORTED);
        auto at = VanishingPointTarget{target.layer, target.plane};
        auto values = vanishing_point_parameters(d, at);
        if (a.contains("color"))
            values.color = uint32_t(number(a.at("color"), 0xffffff));
        if (a.contains("opacity"))
            values.opacity = int(number(a.at("opacity"), 100));
        if (a.contains("angleStep")) {
            auto step = number(a.at("angleStep"));
            require(step == 1 || step == 5 || step == 10 || step == 15 || step == 30, "Invalid angle step");
            values.angle_step = int(step);
        }
        if (a.contains("points")) {
            auto& points = a.at("points");
            require(points.is_array() && points.size() <= 10, "Choose at most ten vanishing points");
            values.points.clear();
            for (auto& pt : points) {
                fields(pt, {"position", "selected"});
                auto [x, y] = point(pt.at("position"));
                values.points.push_back({pixels(x, d.base.dpi), pixels(y, d.base.dpi),
                                         pt.contains("selected") && boolean(pt.at("selected"))});
            }
        }
        auto staged = doc;
        staged.begin_vanishing_point_move(at);
        staged.apply_vanishing_point_parameters(values);
        staged.accept_vanishing_point_move(label);
        std::swap(staged, doc);
    } else
        throw Error(STAR_UNSUPPORTED, "Unsupported plane content");
}
void transform_art(Document& doc, const Json& a) {
    fields(a, {"session", "target", "matrix", "whole", "duplicate", "planes", "label"});
    auto& d = doc.data;
    ArtChecks checks;
    if (a.contains("planes")) {
        auto& list = a.at("planes");
        require(list.is_array() && !list.empty() && list.size() <= 4096, "Expected layer and plane pairs");
        for (auto& entry : list) {
            require(entry.is_array() && entry.size() == 2 &&
                        checks.planes.emplace(number(entry[0]), number(entry[1])).second,
                    "Invalid or repeated target");
        }
    }
    auto targets = selected_art(d, checks, ArtUse::Transform);
    size_t count{};
    for (auto& [layer, planes] : targets) {
        auto& owner = d.layers.at(layer);
        require(!owner.provider_object && owner.common.runtime_operable, "Protected layer", RETAS_DENIED);
        for (auto i : planes)
            require(owner.planes.at(i).common.runtime_operable, "Protected plane", RETAS_DENIED);
        count += planes.size();
    }
    require(count == (checks.empty() ? 1 : checks.planes.size()), "Missing, hidden or locked targets", RETAS_DENIED);
    auto& m = a.at("matrix");
    require(m.is_array() && m.size() == 9, "Expected a 3 by 3 homography");
    Homography matrix;
    for (size_t i = 0; i < 9; ++i)
        matrix.m[i] = real(m[i], -1000000, 1000000);
    (void)matrix.inverse();
    const bool whole = a.contains("whole") && boolean(a.at("whole"));
    auto area = whole ? full_selection(d.base.width(), d.base.height()) : doc.region_selection;
    require(area.active(), "Select an area or use whole", RETAS_DENIED);
    for (auto p : TransformBox::outline(area)) {
        const auto q = matrix.project(p);
        require(q && std::abs(q->x) <= 1e6 && std::abs(q->y) <= 1e6, "Invalid transformed extent");
    }
    const auto label = a.contains("label") ? string(a.at("label"), 256) : "@transform";
    auto transformed = transform_checked_art(d, area, doc.region_selection, matrix, targets, whole, {},
                                             a.contains("duplicate") && boolean(a.at("duplicate")));
    publish_transform(doc, std::move(transformed), label);
}
}  // namespace retas::studio::sdk
