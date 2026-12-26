#include "artwork.hpp"
#include "../../tools/layer_actions.hpp"
#include "retas/layer_plane.hpp"
#include "retas/brush/dga.hpp"
#include "retas/brush/engine.hpp"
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
}  // namespace
Json group_list(const DocumentData& data) {
    auto groups = Json::array();
    for (auto& g : data.groups)
        groups.push_back({{"id", g.id},
                          {"parent", g.parent},
                          {"name", g.name},
                          {"visible", g.visible},
                          {"opacity", g.opacity},
                          {"locked", g.locked},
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
        list.push_back({{"name", desc.key},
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
    fields(a, {"session", "target", "line", "width", "dx", "dy", "label"});
    auto& d = doc.data;
    auto& l = d.layers.at(d.current_layer);
    require(!l.appearance.lock_alpha && l.appearance.visible() && l.common.flags[1] &&
                d.active_plane()->common.flags[1],
            "Locked or hidden line art", RETAS_DENIED);
    const auto id = int(number(a.at("line"), INT32_MAX));
    auto lines = paths(d);
    auto it = std::ranges::find(lines, id, &brush::NativeStroke::line);
    current(it != lines.end());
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
void select_region(Document& d, const Json& a) {
    auto op = identifier(a.at("op"));
    auto label = string(a.at("label"), 256);
    const int width = d.data.base.width(), height = d.data.base.height();
    const std::array<int, 2> size{width, height};
    if (op == "rectangle") {
        fields(a, {"session", "target", "op", "label", "x", "y", "width", "height"});
        auto x = number(a.at("x"), width), y = number(a.at("y"), height);
        auto w = number(a.at("width"), size_t(width) - x, 1), h = number(a.at("height"), size_t(height) - y, 1);
        d.select_region(rectangle_selection({int(x), int(y), int(w), int(h)}, {}, size), label);
    } else {
        fields(a, {"session", "target", "op", "label"});
        if (op == "clear")
            d.select_region(cleared_selection({}, size), label);
        else if (op == "all")
            d.select_region(full_selection(width, height), label);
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
        fields(a, {"session", "target", "op", "name"});
        LayerCreateOptions settings;
        settings.name = encode_native_preference_text(string(a.at("name"), 255), p.encoding());
        require(settings.name.size() <= 255, "Layer name too long");
        d.insert_layer(l.family == 0x40001000 ? i : i + 1, make_layer(data.base, settings), "@layers.new_raster");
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
            {"mask.update", LayerAction::UpdateMask},     {"alpha.toggle", LayerAction::LockAlpha},
            {"reference.toggle", LayerAction::Reference}, {"draft.toggle", LayerAction::Draft}};
        require(actions.contains(op), "Unknown layer operation", STAR_UNSUPPORTED);
        auto action = actions.at(op);
        require(can_edit_layer(d, action) && edit_layer(d, action), "Layer operation unavailable", RETAS_DENIED);
    }
}
}  // namespace retas::studio::sdk
