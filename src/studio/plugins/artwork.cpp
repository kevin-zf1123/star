#include "artwork.hpp"
#include "../../tools/layer_actions.hpp"
#include "retas/layer_plane.hpp"
#include "retas/brush/dga.hpp"
#include "retas/brush/engine.hpp"
#include "retas/selection_tools.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <bit>

namespace retas::studio::sdk {
namespace {
double fraction(uint32_t bits) {
    return double(std::bit_cast<float>(bits));
}
std::vector<brush::NativeStroke> paths(const DocumentData& d) {
    const auto& l = d.layers.at(d.current_layer);
    require(d.dga && !d.active_plane()->raster && !l.opaque && !d.active_plane()->opaque, "Expected a DGA vector plane",
            STAR_UNSUPPORTED);
    return brush::drawing_strokes(l, size_t(l.current_plane));
}
void move(int32_t& value, int64_t delta) {
    const int64_t updated = value + delta;
    require(updated >= INT32_MIN && updated <= INT32_MAX, "Vector coordinate overflow");
    value = int32_t(updated);
}
using Point = std::array<int32_t, 2>;
Point vector_point(const Json& value) {
    require(value.is_array() && value.size() == 2, "Expected a vector point [x,y]");
    auto grid = [](const Json& v) { return int32_t(std::llround(real(v, -1000000, 1000000) * 16)); };
    return {grid(value[0]), grid(value[1])};
}
void edit_spans(brush::NativeStroke& line, const Json& edits) {
    require(edits.is_array() && !edits.empty() && edits.size() <= 4096 && !line.spans.empty(),
            "Expected 1 to 4096 span edits");
    std::set<size_t> touched;
    std::map<int, Point> vertices;
    size_t keys{};
    for (auto& change : edits) {
        fields(change, {"index", "start", "end", "control", "widths"});
        auto index = number(change.at("index"), line.spans.size() - 1);
        require(change.size() > 1 && touched.emplace(index).second, "Empty or repeated span edit");
        auto& span = line.spans.at(index);
        auto assign = [&](std::string_view field, int vertex) {
            if (!change.contains(field))
                return;
            auto point = vector_point(change.at(field));
            auto [it, fresh] = vertices.emplace(vertex, point);
            require(fresh || it->second == point, "Conflicting positions for a shared vertex");
        };
        assign("start", span.vertex_a);
        assign("end", span.vertex_b);
        if (change.contains("control")) {
            auto [x, y] = vector_point(change.at("control"));
            span.control_x = x;
            span.control_y = y;
            span.linear = false;
        }
        if (change.contains("widths")) {
            auto& widths = change.at("widths");
            require(widths.is_array() && widths.size() >= 2, "Expected a width curve");
            keys += widths.size();
            require(keys <= 16384, "Too many width keys", STAR_LIMIT);
            span.fixed_width = false;
            span.width.clear();
            float previous = -1;
            for (auto& key : widths) {
                require(key.is_array() && key.size() == 2, "Expected [parameter,scale]");
                float t = float(real(key[0], 0, 1)), scale = float(real(key[1], 0, 1000));
                require(t > previous, "Width parameters must increase");
                span.width.push_back({-1, std::bit_cast<uint32_t>(t), std::bit_cast<uint32_t>(scale)});
                previous = t;
            }
        }
    }
    // Adjacent spans can refer to one vertex. Publish the same absolute position at both ends.
    for (auto& span : line.spans) {
        if (auto it = vertices.find(span.vertex_a); it != vertices.end()) {
            span.x0 = it->second[0];
            span.y0 = it->second[1];
        }
        if (auto it = vertices.find(span.vertex_b); it != vertices.end()) {
            span.x1 = it->second[0];
            span.y1 = it->second[1];
        }
    }
}
}  // namespace
std::vector<uint32_t> layer_types(const Document& d) {
    auto families = new_layer_families(d);
    for (auto f : layer_choices(d.data))
        if (std::ranges::find(families, f) == families.end())
            families.push_back(f);
    return families;
}
Json group_list(const DocumentData& data) {
    auto groups = Json::array();
    for (auto& g : data.groups)
        groups.push_back({{"id", g.id},
                          {"parent", g.parent},
                          {"name", g.name},
                          {"visible", g.visible},
                          {"opacity", g.opacity},
                          {"locked", g.locked},
                          {"label", g.label ? Json(*g.label) : Json(nullptr)},
                          {"mask", bool(g.mask)},
                          {"maskEnabled", g.mask_enabled},
                          {"maskInverted", g.mask_inverted},
                          {"collapsed", g.collapsed},
                          {"clipped", g.clipped},
                          {"gap", g.gap},
                          {"blend", g.blend}});
    return groups;
}
Json effect_list(const Layer& l) {
    Json list = Json::array();
    for (auto& node : l.appearance.effects.nodes) {
        auto& desc = fx::describe(node.op);
        Json values = Json::array();
        for (size_t i = 0; i < desc.count; i++)
            values.push_back(node.p.at(i));
        auto stops = Json::array();
        for (const auto& s : node.stops)
            stops.push_back({s.position, s.color});
        list.push_back({{"name", desc.key},
                        {"mask", bool(node.mask)},
                        {"maskEnabled", node.mask_enabled},
                        {"maskInverted", node.mask_inverted},
                        {"stops", std::move(stops)},
                        {"enabled", node.enabled},
                        {"opacity", node.opacity},
                        {"parameters", std::move(values)}});
    }
    return list;
}
Json vector_paths(const DocumentData& d, const Json& a) {
    fields(a, {"session", "target", "offset", "limit"});
    const auto all = paths(d);
    auto offset = a.contains("offset") ? number(a.at("offset"), all.size()) : 0;
    auto limit = a.contains("limit") ? number(a.at("limit"), 256, 1) : 32;
    const auto end = std::min<uint64_t>(all.size(), offset + limit);
    auto lines = Json::array();
    size_t budget = 0;
    for (auto i = offset; i < end; i++) {
        auto& line = all.at(i);
        auto spans = Json::array();
        for (auto& s : line.spans) {
            budget += 1 + s.width.size();
            require(budget <= 16384, "Reduce vector page size", STAR_LIMIT);
            auto widths = Json::array();
            for (auto& key : s.width)
                widths.push_back({fraction(key.parameter_bits), fraction(key.scale_bits)});
            spans.push_back({{"linear", s.linear},
                             {"start", {s.x0 / 16., s.y0 / 16.}},
                             {"control", {s.control_x / 16., s.control_y / 16.}},
                             {"end", {s.x1 / 16., s.y1 / 16.}},
                             {"widths", std::move(widths)}});
        }
        lines.push_back({{"line", line.line},
                         {"width", fraction(line.half_width_bits) / 8.},
                         {"color", line.color},
                         {"spans", std::move(spans)}});
    }
    return {{"lines", std::move(lines)}, {"total", all.size()}, {"next", end < all.size() ? Json(end) : Json(nullptr)}};
}
void edit_vector(Document& doc, const Json& a) {
    fields(a, {"session", "target", "line", "width", "dx", "dy", "spans", "label"});
    auto& d = doc.data;
    auto& l = d.layers.at(d.current_layer);
    require(!l.appearance.lock_alpha && l.appearance.visible() && l.common.flags[1] &&
                d.active_plane()->common.flags[1],
            "Locked or hidden line art", RETAS_DENIED);
    const auto id = int(number(a.at("line"), INT32_MAX));
    auto lines = paths(d);
    auto it = std::ranges::find(lines, id, &brush::NativeStroke::line);
    current(it != lines.end());
    if (a.contains("spans")) {
        require(!a.contains("dx") && !a.contains("dy"), "Choose absolute span edits or a line translation");
        edit_spans(*it, a.at("spans"));
    }
    int64_t dx = a.contains("dx") ? std::llround(real(a.at("dx"), -1000000, 1000000) * 16) : 0;
    int64_t dy = a.contains("dy") ? std::llround(real(a.at("dy"), -1000000, 1000000) * 16) : 0;
    if (a.contains("width"))
        it->half_width_bits = std::bit_cast<uint32_t>(float(real(a.at("width"), .01, 1000) * 8));
    for (auto& span : it->spans) {
        move(span.x0, dx);
        move(span.x1, dx);
        move(span.control_x, dx);
        move(span.y0, dy);
        move(span.y1, dy);
        move(span.control_y, dy);
    }
    require(brush::replace_path(doc, id, *it, string(a.at("label"), 256)), "Cannot edit this vector path",
            RETAS_DENIED);
}
void select_region(Document& d, const Json& a, std::span<const uint8_t> bytes) {
    auto op = identifier(a.at("op"));
    auto label = string(a.at("label"), 256);
    const int width = d.data.base.width(), height = d.data.base.height();
    const std::array<int, 2> size{width, height};
    require(op == "mask" || bytes.empty(), "Unexpected selection data");
    if (op == "mask" || op == "ellipse" || op == "box") {
        auto mode = a.contains("combine") ? SelectionCombine(number(a.at("combine"), 3)) : SelectionCombine::Replace;
        auto& current = d.region_selection;
        if (op == "mask") {
            fields(a, {"session", "target", "op", "label", "x", "y", "width", "height", "combine"});
            auto x = number(a.at("x"), width), y = number(a.at("y"), height);
            auto w = number(a.at("width"), width - x, 1), h = number(a.at("height"), height - y, 1);
            require(w * h == bytes.size(), "Expected one mask byte per pixel");
            const auto carrier = selection_carrier_size(current, width, height);
            auto dx = int64_t(x) - current.origin[0], dy = int64_t(y) - current.origin[1];
            require(dx >= 0 && dy >= 0 && dx + int64_t(w) <= carrier[0] && dy + int64_t(h) <= carrier[1],
                    "Selection tile outside of carrier");
            BinaryMask mask(carrier[0], carrier[1]);
            for (size_t i = 0; i < bytes.size(); ++i)
                if (bytes[i])
                    mask.set(int(dx) + int(i % w), int(dy) + int(i / w));
            d.select_region(
                combine_selection_mask(current, mode, width, height, {int(dx), int(dy), int(w), int(h)}, mask), label);
        } else {
            fields(a, {"session", "target", "op", "label", "center", "radii", "angle", "combine"});
            auto point = [](const Json& xy, double minimum) {
                require(xy.is_array() && xy.size() == 2, "Expected [x,y]");
                return retas::Point{real(xy[0], minimum, 1000000), real(xy[1], minimum, 1000000)};
            };
            SelectRectSettings cfg;
            cfg.shape_type = op == "ellipse";
            auto shape = selection_shape_mask(cfg, point(a.at("center"), -1000000), point(a.at("radii"), .0625),
                                              a.contains("angle") ? float(real(a.at("angle"), -36000, 36000)) : 0.f,
                                              current, width, height, d.data.base.dpi);
            require(bool(shape.mask), "No selection coverage");
            d.select_region(combine_selection_mask(current, mode, width, height, shape.bounds, *shape.mask), label);
        }
    } else if (op == "move") {
        fields(a, {"session", "target", "op", "label", "dx", "dy"});
        require(d.region_selection.active(), "No selection", RETAS_DENIED);
        auto delta = [](const Json& n) {
            require(n.is_number_integer(), "Expected a selection offset");
            return int(real(n, -1000000, 1000000));
        };
        d.select_region(move_selection(d.region_selection, width, height, delta(a.at("dx")), delta(a.at("dy"))), label);
    } else if (op == "rectangle") {
        fields(a, {"session", "target", "op", "label", "x", "y", "width", "height"});
        auto x = number(a.at("x"), width), y = number(a.at("y"), height);
        auto w = number(a.at("width"), size_t(width) - x, 1), h = number(a.at("height"), size_t(height) - y, 1);
        d.select_region(rectangle_selection({int(x), int(y), int(w), int(h)}, {}, size), label);
    } else if (op == "expand" || op == "shrink") {
        fields(a, {"session", "target", "op", "label", "radius"});
        require(d.morph_region_selection(op == "expand" ? SelectionMorphology::Expand : SelectionMorphology::Shrink,
                                         int(number(a.at("radius"), 4096)), label),
                "No region", RETAS_DENIED);
    } else if (op == "color") {
        fields(a, {"session", "target", "op", "label", "mode", "rgba", "additive", "minimumWidth"});
        auto& rgba = a.at("rgba");
        require(rgba.is_array() && rgba.size() == 4, "Expected RGBA8");
        auto color = Pixel::rgba8(unsigned(number(rgba[0], 255)), unsigned(number(rgba[1], 255)),
                                  unsigned(number(rgba[2], 255)), unsigned(number(rgba[3], 255)));
        require(d.select_color(SelectionColorCommand(number(a.at("mode"), 3)), color, label,
                               a.contains("additive") && boolean(a.at("additive")),
                               a.contains("minimumWidth") && boolean(a.at("minimumWidth"))),
                "Cannot select this color", RETAS_DENIED);
    } else {
        fields(a, {"session", "target", "op", "label"});
        if (op == "clear")
            d.select_region(cleared_selection({}, size), label);
        else if (op == "all")
            d.select_region(full_selection(width, height), label);
        else if (op == "toLayer")
            require(!d.data.unrestored_external_content && d.selection_to_layer(label), "No selection", RETAS_DENIED);
        else if (op == "fromLayer")
            require(d.layer_to_selection(label), "Cannot select layer", RETAS_DENIED);
        else if (op == "addLayer" || op == "subtractLayer")
            require(d.combine_selection_layer(op == "subtractLayer", label), "No layer selection", RETAS_DENIED);
        else if (op == "invert")
            require(d.invert_region_selection(label), "Empty selection", RETAS_DENIED);
        else
            throw Error(STAR_UNSUPPORTED, "Unknown selection operation");
    }
}
void edit_layer_list(Project& p, Document& d, const Json& a) {
    auto op = identifier(a.at("op"));
    auto& data = d.data;
    const auto i = size_t(data.current_layer);
    const auto& l = data.layers.at(i);
    if (op == "select") {
        fields(a, {"session", "target", "op", "layer", "plane"});
        auto layer = number(a.at("layer")), plane = number(a.at("plane"));
        auto it = std::ranges::find_if(data.layers, [&](auto& item) { return item.common.runtime_identity == layer; });
        current(it != data.layers.end());
        auto pl = std::ranges::find_if(it->planes, [&](auto& item) { return item.common.runtime_identity == plane; });
        current(pl != it->planes.end());
        p.select_plane(it - data.layers.begin(), pl - it->planes.begin(), false);
        return;
    }
    require(!l.opaque && !l.appearance.group_locked && !data.unrestored_external_content, "Layer unavailable",
            RETAS_DENIED);
    if (op == "lock") {
        fields(a, {"session", "target", "op", "value"});
        if (bool(l.common.flags[0]) != boolean(a.at("value")))
            require(edit_layer(d, LayerAction::Lock), "Cannot lock layer", RETAS_DENIED);
        return;
    }
    require(!l.common.flags[0], "Layer is locked", RETAS_DENIED);
    if (op == "create") {
        fields(a, {"session", "target", "op", "name", "family", "gap", "depth", "color"});
        LayerCreateOptions settings;
        if (a.contains("family")) {
            settings.family = uint32_t(number(a.at("family"), UINT32_MAX));
            auto choices = layer_types(d);
            require(std::ranges::find(choices, settings.family) != choices.end(), "Incompatible layer type",
                    STAR_UNSUPPORTED);
        }
        if (a.contains("depth"))
            settings.depth = int(number(a.at("depth"), 64, 1));
        if (a.contains("color"))
            settings.color = number(a.at("color"));
        settings.name = encode_native_preference_text(string(a.at("name"), 255), p.encoding());
        require(settings.name.size() <= 255, "Layer name too long");
        auto above = l.family == 0x40001000 || settings.family == 0x10040000 || correction_layer(settings.family);
        auto gap = a.contains("gap") ? number(a.at("gap"), data.layers.size()) : (above ? i : i + 1);
        auto native = layer_choices(data);
        auto drawing = settings.family != 0x10000100 && std::ranges::find(native, settings.family) != native.end();
        auto next =
            drawing ? create_drawing_layer(data, settings.family, settings.name) : make_layer(data.base, settings);
        if (drawing && a.contains("color"))
            next.common.color = settings.color;
        d.insert_layer(gap, std::move(next), "@layers.new");
    } else if (op == "convert" || op == "mergeSame") {
        ElementConvertOptions how;
        require(std::ranges::none_of(
                    data.layers,
                    [](const auto& row) {
                        return row.common.flags[0] || row.appearance.group_locked || row.provider_object ||
                               std::ranges::any_of(row.planes, [](const auto& pl) { return bool(pl.common.flags[0]); });
                    }),
                "Protected content", RETAS_DENIED);
        if (op == "convert") {
            fields(a, {"session", "target", "op", "family", "name", "keep", "depth"});
            how.family = uint32_t(number(a.at("family"), UINT32_MAX));
            if (a.contains("name"))
                how.name = encode_native_preference_text(string(a.at("name"), 255), p.encoding());
            how.keep_source = a.contains("keep") && boolean(a.at("keep"));
            if (a.contains("depth"))
                how.depth = int(number(a.at("depth"), 64, 1));
            auto choices = convert_layer_families(data);
            require(std::ranges::find(choices, how.family) != choices.end(), "Incompatible layer", STAR_UNSUPPORTED);
        } else
            fields(a, {"session", "target", "op"});
        require(
            d.edit_layer_plane(op == "convert" ? LayerPlaneOperation::ConvertLayer : LayerPlaneOperation::MergeLayers,
                               how, "@layers.change"),
            "Layer conversion unavailable", STAR_UNSUPPORTED);
    } else if (op == "tone") {
        fields(a, {"session", "target", "op", "set"});
        auto tone = l.appearance.tone;
        auto& set = a.at("set");
        fields(set, {"enabled", "shape", "source", "frequency", "density", "degrees", "offset"});
        if (set.contains("enabled"))
            tone.enabled = boolean(set.at("enabled"));
        if (set.contains("shape"))
            tone.shape = ScreenTone::Shape(number(set.at("shape"), 3));
        if (set.contains("source"))
            tone.source = ScreenTone::Source(number(set.at("source"), 2));
        if (set.contains("frequency"))
            tone.frequency = unsigned(number(set.at("frequency"), 240, 1));
        if (set.contains("density"))
            tone.density = unsigned(number(set.at("density"), 100));
        if (set.contains("degrees"))
            tone.degrees = unsigned(number(set.at("degrees"), 179));
        if (set.contains("offset")) {
            auto& xy = set.at("offset");
            require(xy.is_array() && xy.size() == 2 && xy[0].is_number_integer() && xy[1].is_number_integer(),
                    "Invalid tone offset");
            tone.offset = {int(real(xy[0], -1000000, 1000000)), int(real(xy[1], -1000000, 1000000))};
        }
        if (tone != l.appearance.tone)
            require(set_layer_tone(d, tone), "Unavailable tone", RETAS_DENIED);
    } else if (op == "delete") {
        fields(a, {"session", "target", "op"});
        require(data.layers.size() > 1 &&
                    std::ranges::none_of(l.planes, [](auto& child) { return child.common.flags[0] != 0; }),
                "Last or locked layer", RETAS_DENIED);
        require(d.delete_layers({i}, "@layers.delete"), "Cannot delete layer", RETAS_DENIED);
    } else if (op == "move" || op == "duplicate") {
        fields(a, {"session", "target", "op", "parent", "gap"});
        auto parent = number(a.at("parent"));
        if (parent) {
            auto dest = std::ranges::find(data.groups, parent, &LayerGroup::id);
            require(dest != data.groups.end() && !dest->locked, "Invalid or locked folder", RETAS_DENIED);
        }
        move_layer_entry(d, 0, i, parent, number(a.at("gap"), data.layers.size() + data.groups.size()),
                         op == "duplicate");
    } else if (op == "group") {
        fields(a, {"session", "target", "op", "name"});
        (void)create_folder(d, string(a.at("name"), 255));
    } else {
        fields(a, {"session", "target", "op"});
        static const std::map<std::string, LayerAction> actions{
            {"mask.add", LayerAction::AddMask},           {"mask.toggle", LayerAction::EnableMask},
            {"mask.invert", LayerAction::InvertMask},     {"mask.remove", LayerAction::DropMask},
            {"mask.apply", LayerAction::ApplyMask},       {"mergeDown", LayerAction::MergeDown},
            {"transferDown", LayerAction::TransferDown},  {"monochrome.toggle", LayerAction::Monochrome},
            {"mask.update", LayerAction::UpdateMask},     {"alpha.toggle", LayerAction::LockAlpha},
            {"reference.toggle", LayerAction::Reference}, {"draft.toggle", LayerAction::Draft}};
        require(actions.contains(op), "Unknown layer operation", STAR_UNSUPPORTED);
        auto action = actions.at(op);
        require(can_edit_layer(d, action) && edit_layer(d, action), "Layer operation unavailable", RETAS_DENIED);
    }
}
}  // namespace retas::studio::sdk
