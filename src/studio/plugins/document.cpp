#include "artwork.hpp"
#include "../../canvas/effect_render.hpp"
#include "../media/spider.hpp"
#include "../media/spider_plugins.hpp"
#include "retas/selection.hpp"
#include "retas/layer_plane.hpp"
#include "retas/layer_move.hpp"
#include "retas/clipboard.hpp"
#include "../../tools/layer_actions.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio::sdk {
namespace {
bool locked(const Layer& l) {
    return l.opaque || l.common.flags[0] || l.appearance.group_locked || !l.common.runtime_operable;
}
bool locked(const Plane& p) {
    return p.opaque || p.common.flags[0] || !p.common.runtime_operable;
}
bool settled(const Document& d) {
    return !d.has_floating_selection() && !d.has_floating_transform() && !d.has_frame_move() &&
           !d.has_vanishing_point_move() && !d.has_text_preview();
}
const Raster& raster(const DocumentData& data) {
    auto* p = data.active_plane();
    require(p && !p->opaque && p->raster && p->raster->can_edit() && p->raster->depth == 32 && !data.encoded_reference,
            "Requires materialized RGBA8 plane", STAR_UNSUPPORTED);
    return *p->raster;
}
size_t length(int w, int h) {
    require(w > 0 && h > 0 && size_t(w) <= STAR_DATA_LIMIT / 4 / size_t(h), "Tile limit", STAR_LIMIT);
    return size_t(w) * size_t(h) * 4;
}
Rect region(const Json& a, int width, int height, int halo = 0) {
    auto x = number(a.at("x"), INT32_MAX), y = number(a.at("y"), INT32_MAX);
    auto w = number(a.at("width"), INT32_MAX, 1), h = number(a.at("height"), INT32_MAX, 1);
    require(x >= unsigned(halo) && y >= unsigned(halo) && width > 0 && height > 0 && x + w + halo <= uint64_t(width) &&
                y + h + halo <= uint64_t(height),
            "Region out of bounds");
    Rect bounds{int(x) - halo, int(y) - halo, int(w + 2 * halo), int(h + 2 * halo)};
    (void)length(bounds.width, bounds.height);
    return bounds;
}
void read_pixels(const Raster& r, Rect b, auto& out) {
    auto n = length(b.width, b.height);
    require(out.size() <= STAR_DATA_LIMIT - n, "Capture limit", STAR_LIMIT);
    out.reserve(out.size() + n);
    for (int y = b.y; y < b.y + b.height; ++y)
        for (int x = b.x; x < b.x + b.width; ++x) {
            const auto p = r.pixel(x, y);
            out.push_back(uint8_t(p.r / 257));
            out.push_back(uint8_t(p.g / 257));
            out.push_back(uint8_t(p.b / 257));
            out.push_back(uint8_t(p.a / 257));
        }
}
Rect read_surface(const DocumentData& data, const Json& item, int halo, std::vector<uint8_t>& out) {
    auto surface = item.value("surface", "plane");
    if (surface == "plane") {
        const auto& r = raster(data);
        auto rect = region(item, r.width, r.height, halo);
        read_pixels(r, rect, out);
        return rect;
    }
    require(surface == "composite", "Unknown pixel surface");
    auto rect = region(item, data.base.width(), data.base.height(), halo);
    auto n = length(rect.width, rect.height);
    require(out.size() <= STAR_DATA_LIMIT - n, "Capture limit", STAR_LIMIT);
    PreviewOptions options;
    options.drawing_plane_inks = true;
    options.drawing_vector_antialias = true;
    auto image = PreviewScene(data, nullptr, {}, options).render_layers(rect);
    auto begin = out.size();
    out.resize(begin + n);
    canvas::effect_rgba(image, std::span(out).subspan(begin, n), {});
    return rect;
}
void replace_pixels(DocumentData& data, Rect b, const std::vector<uint8_t>& input, size_t offset) {
    auto& l = data.layers.at(data.current_layer);
    auto& plane = *data.active_plane();
    require(!l.appearance.lock_alpha, "Alpha is locked", RETAS_DENIED);
    require(!l.appearance.material && !plane.ink && !plane.runtime_text_cache && plane.family == 0x10000001,
            "Only ordinary paint planes accept replacement pixels", STAR_UNSUPPORTED);
    auto n = length(b.width, b.height);
    require(offset <= input.size() && n <= input.size() - offset, "Short pixel block");
    auto* src = input.data() + offset;
    for (int y = b.y; y < b.y + b.height; ++y)
        for (int x = b.x; x < b.x + b.width; ++x, src += 4)
            plane.raster->set_pixel(x, y, Pixel::rgba8(src[0], src[1], src[2], src[3]));
    plane.pixels_changed = plane.raster_modified = true;
}
Json binding(const ProviderObject& object) {
    return {{"id", object.id},         {"owner", object.owner}, {"type", object.type},
            {"schema", object.schema}, {"width", object.width}, {"height", object.height}};
}
void object_edit(DocumentData& data, const Json& op, const PluginCaller& caller, const std::vector<uint8_t>& input) {
    grant(caller, STAR_STORAGE);
    auto& layer = data.layers.at(data.current_layer);
    auto& slot = layer.provider_object;
    const auto action = identifier(op.at("action"));
    if (action == "detach") {
        fields(op, {"op", "action", "id"});
        current(slot && op.at("id") == slot->id);
        require(caller.origin == slot->owner, "Object belongs to another owner", RETAS_DENIED);
        slot.reset();
        return;
    }
    fields(op, {"op", "action", "type", "id", "schema", "value", "offset"});
    require(action == "create" || action == "update", "Invalid object action");
    const auto& r = raster(data);
    require(layer.planes.size() == 1, "Object needs a single paint plane", STAR_UNSUPPORTED);
    Rect rect{0, 0, r.width, r.height};
    auto obj = std::make_shared<ProviderObject>();
    if (action == "create") {
        require(!slot && !op.contains("id"), "Object already bound", STAR_CONFLICT);
        obj->owner = caller.origin;
        obj->id = Production::new_id();
        obj->type = identifier(op.at("type"));
        obj->width = r.width;
        obj->height = r.height;
        read_pixels(r, rect, obj->source);
    } else {
        current(slot && op.at("id") == slot->id && slot->width == r.width && slot->height == r.height);
        require(caller.origin == slot->owner, "Object belongs to another owner", RETAS_DENIED);
        if (op.contains("type"))
            current(op.at("type") == slot->type);
        *obj = *slot;
    }
    obj->schema = uint32_t(number(op.at("schema"), UINT32_MAX, 1));
    obj->value = op.at("value").dump();
    require(obj->value.size() <= 262144, "Object parameter limit", STAR_LIMIT);
    replace_pixels(data, rect, input, number(op.at("offset"), input.size()));
    slot = std::move(obj);
}
void layer_edit(DocumentData& data, const Json& op, NativePreferenceEncoding encoding) {
    fields(op, {"op", "id", "name", "opacity", "visible", "blend", "alphaLocked", "reference", "draft", "clipped",
                "monochrome", "tint", "label", "opacityMode", "offset", "translate"});
    auto id = number(op.at("id"));
    auto it = std::ranges::find_if(data.layers, [&](auto& l) { return l.common.runtime_identity == id; });
    current(it != data.layers.end());
    require(!locked(*it), "Locked layer", RETAS_DENIED);
    require(op.size() > 2, "Empty layer edit");
    if (op.contains("name")) {
        auto name = encode_native_preference_text(string(op.at("name"), 255), encoding);
        require(name.size() <= 255, "Layer name too long");
        it->common.name = std::move(name);
    }
    if (op.contains("opacity"))
        it->common.opacity = int(number(op.at("opacity"), 100));
    if (op.contains("opacityMode"))
        it->common.opacity_mode = int(number(op.at("opacityMode"), 2, 1));
    auto& look = it->appearance;
    if (op.contains("blend")) {
        auto b = number(op.at("blend"), 36);
        require(b <= 26 || b == 36, "Invalid blending mode");
        look.blend = uint8_t(b);
    }
    if (op.contains("alphaLocked")) {
        require(it->current_plane >= 0 && size_t(it->current_plane) < it->planes.size() &&
                    it->planes.at(it->current_plane).raster && it->planes.at(it->current_plane).raster->can_edit(),
                "Alpha locking requires a raster", RETAS_DENIED);
        look.lock_alpha = boolean(op.at("alphaLocked"));
    }
    if (op.contains("reference"))
        look.reference = boolean(op.at("reference"));
    if (op.contains("draft"))
        look.draft = boolean(op.at("draft"));
    if (op.contains("clipped"))
        look.clipped = boolean(op.at("clipped"));
    if (op.contains("monochrome"))
        look.monochrome = boolean(op.at("monochrome"));
    if (op.contains("tint"))
        look.tint = uint32_t(number(op.at("tint"), 0xffffff));
    if (op.contains("label")) {
        if (op.at("label").is_null())
            look.label.reset();
        else
            look.label = uint32_t(number(op.at("label"), 0xffffff));
    }
    if (op.contains("offset") || op.contains("translate")) {
        const bool move = op.contains("translate");
        require(!move || !op.contains("offset"), "Specify an origin or a movement");
        const auto& offset = op.at(move ? "translate" : "offset");
        require(offset.is_array() && offset.size() == 2 && offset[0].is_number_integer() &&
                    offset[1].is_number_integer(),
                "Expected an integer [x,y]");
        const auto x = int(real(offset[0], -1000000, 1000000));
        const auto y = int(real(offset[1], -1000000, 1000000));
        require(!it->provider_object && it->appearance.visible() && layer_move_eligible(*it) &&
                    std::ranges::none_of(it->planes, [](auto& plane) { return plane.opaque || plane.common.flags[0]; }),
                "Layer cannot be moved", RETAS_DENIED);
        if (!move) {
            require(int64_t(x) + it->common.width <= INT32_MAX && int64_t(y) + it->common.height <= INT32_MAX,
                    "Layer extent is out of bounds");
            it->common.x = x;
            it->common.y = y;
        } else if (x || y) {
            // The native operation may grow the backing raster by whole tiles.
            require(move_raster_layers(data, std::array{size_t(it - data.layers.begin())}, x, y),
                    "Unsupported layer movement", STAR_UNSUPPORTED);
        }
    }
    if (op.contains("visible")) {
        it->common.flags[1] = boolean(op.at("visible"));
        it->visibility_modified = true;
    }
}
void effect_edit(DocumentData& data, const Json& op, const Document& doc) {
    auto action = op.value("action", "add");
    auto& stack = data.layers.at(data.current_layer).appearance.effects;
    auto& nodes = stack.nodes;
    if (action == "remove" || action == "move" || action == "duplicate") {
        fields(op, {"op", "action", "index", "to"});
        auto from = number(op.at("index"), nodes.size());
        require(from < nodes.size(), "Unknown effect");
        auto node = nodes.at(from);
        if (action != "duplicate")
            nodes.erase(nodes.begin() + from);
        if (action != "remove")
            nodes.insert(nodes.begin() + number(op.at("to"), nodes.size()), std::move(node));
    } else {
        fields(op, {"op", "action", "index", "name", "parameters", "enabled", "opacity", "stops", "mask", "maskEnabled",
                    "maskInverted"});
        require(action == "add" || action == "update", "Unknown effect action");
        if (action == "add") {
            const auto name = string(op.at("name"), 128);
            auto def = std::ranges::find(fx::catalog(), name, &fx::Definition::key);
            require(def != fx::catalog().end(), "Unknown effect", STAR_UNSUPPORTED);
            auto at = op.contains("index") ? number(op.at("index"), nodes.size()) : nodes.size();
            nodes.insert(nodes.begin() + at, fx::make(def->op));
        }
        auto& node = nodes.at(action == "add" && !op.contains("index") ? nodes.size() - 1 : number(op.at("index")));
        auto& def = fx::describe(node.op);
        if (op.contains("name"))
            current(op.at("name") == def.key);
        if (op.contains("parameters")) {
            auto& pars = op.at("parameters");
            require(pars.is_array() && pars.size() <= def.count, "Invalid effect parameters");
            for (unsigned i = 0; i < pars.size(); ++i) {
                auto& field = def.fields.at(i);
                if (!pars.at(i).is_null())
                    fx::change(node, i, float(real(pars.at(i), field.low, field.high)));
            }
        }
        if (op.contains("enabled"))
            node.enabled = boolean(op.at("enabled"));
        if (op.contains("opacity"))
            node.opacity = float(real(op.at("opacity"), 0, 1));
        if (op.contains("stops")) {
            auto& stops = op.at("stops");
            require(stops.is_array() && stops.size() <= 256, "Invalid effect stops");
            node.stops.clear();
            for (auto& stop : stops) {
                require(stop.is_array() && stop.size() == 2, "Invalid stop");
                node.stops.push_back({float(real(stop.at(0), 0, 1)), uint32_t(number(stop.at(1), 0xffffff))});
            }
        }
        if (op.contains("mask")) {
            if (boolean(op.at("mask")))
                create_filter_mask(node, doc);
            else {
                node.mask.reset();
                node.mask_source.reset();
            }
        }
        if (op.contains("maskEnabled"))
            node.mask_enabled = boolean(op.at("maskEnabled"));
        if (op.contains("maskInverted"))
            node.mask_inverted = boolean(op.at("maskInverted"));
    }
    fx::validate(stack);
}
std::string display(const Bytes& raw, NativePreferenceEncoding encoding) {
    try {
        return decode_native_preference_text(raw, encoding);
    } catch (const std::invalid_argument&) {
        return {};
    }
}
Json describe_layers(const DocumentData& data, NativePreferenceEncoding encoding) {
    auto all = Json::array();
    for (auto& l : data.layers) {
        auto planes = Json::array();
        for (auto& p : l.planes)
            planes.push_back({{"id", p.common.runtime_identity},
                              {"family", p.family},
                              {"color", p.common.color},
                              {"opacity", p.common.opacity},
                              {"opacityMode", p.common.opacity_mode},
                              {"label", p.label ? Json(*p.label) : Json(nullptr)},
                              {"selected", bool(p.common.flags[2])},
                              {"visible", bool(p.common.flags[1])},
                              {"locked", locked(p)},
                              {"name", display(p.common.name, encoding)},
                              {"raster", bool(p.raster)},
                              {"width", p.common.width},
                              {"height", p.common.height},
                              {"depth", p.common.depth}});
        Json item = {{"id", l.common.runtime_identity},
                     {"family", l.family},
                     {"selected", bool(l.common.flags[2])},
                     {"opacityMode", l.common.opacity_mode},
                     {"offset", {l.common.x, l.common.y}},
                     {"clipped", l.appearance.clipped},
                     {"monochrome", l.appearance.monochrome},
                     {"tint", l.appearance.tint},
                     {"label", l.appearance.label ? Json(*l.appearance.label) : Json(nullptr)},
                     {"maskInverted", l.appearance.mask_inverted},
                     {"tone",
                      {{"enabled", l.appearance.tone.enabled},
                       {"shape", unsigned(l.appearance.tone.shape)},
                       {"source", unsigned(l.appearance.tone.source)},
                       {"density", l.appearance.tone.density},
                       {"frequency", l.appearance.tone.frequency},
                       {"degrees", l.appearance.tone.degrees},
                       {"offset", l.appearance.tone.offset}}},
                     {"name", display(l.common.name, encoding)},
                     {"visible", bool(l.common.flags[1])},
                     {"opacity", l.common.opacity},
                     {"locked", locked(l)},
                     {"alphaLocked", l.appearance.lock_alpha},
                     {"reference", l.appearance.reference},
                     {"draft", l.appearance.draft},
                     {"group", l.appearance.group},
                     {"blend", l.appearance.blend},
                     {"mask", bool(l.appearance.mask)},
                     {"maskEnabled", l.appearance.mask_enabled},
                     {"effectStack", effect_list(l)},
                     {"activePlane", l.current_plane},
                     {"planes", std::move(planes)},
                     {"effects", l.appearance.effects.nodes.size()}};
        if (l.provider_object)
            item["object"] = binding(*l.provider_object);
        all.push_back(std::move(item));
    }
    return all;
}
}  // namespace

Json Session::State::target(const Project& p, DrawingId id) const {
    const auto& d = *p.drawing(id).document;
    auto* plane = d.data.active_plane();
    require(plane, "No active plane", RETAS_DENIED);
    auto& l = d.data.layers.at(d.data.current_layer);
    return {{"session", token},
            {"drawing", id},
            {"generation", d.state_generation()},
            {"layer", l.common.runtime_identity},
            {"plane", plane->common.runtime_identity},
            {"selection", view_serial},
            {"region", d.region_selection_generation()},
            {"mask", d.region_selection.mask ? d.region_selection.mask->mutation_generation() : 0}};
}
star::Result Session::State::document(View& v, const PluginCaller& c, const std::string& method, const Json& a,
                                      const std::vector<uint8_t>& bytes) {
    auto& p = v.project;
    if (method == "tools.describe")
        return result(describe_tool(a));
    if (method == "tools.list" || method == "filters.list") {
        fields(a, {"session"});
        return result(method == "tools.list" ? native_tools() : native_filters());
    }
    if (method == "document.clipboardInfo") {
        fields(a, {"session"});
        auto it = clipboards.find({c.origin, c.activation});
        if (it == clipboards.end() || !it->second || !it->second->layers)
            return result({{"available", false}});
        auto rect = it->second->capture_frame;
        return result({{"available", true},
                       {"layers", it->second->layers->size()},
                       {"bounds", {rect.x, rect.y, rect.width, rect.height}}});
    }
    if (method == "document.capture") {
        fields(a, {"session", "timeline", "revision", "sources"});
        require(p.sheet(), "No timing sheet", STAR_UNSUPPORTED);
        current(number(a.at("timeline")) == p.current_timeline() && number(a.at("revision")) == timing_revision);
        auto& inputs = a.at("sources");
        require(inputs.is_array() && !inputs.empty() && inputs.size() <= 8, "Invalid capture list");
        std::vector<uint8_t> data;
        auto info = Json::array();
        for (const auto& item : inputs) {
            fields(item, {"bank", "track", "frame", "x", "y", "width", "height", "halo", "surface"});
            auto b = bank_of(item.at("bank"));
            auto row = number(item.at("track")), f = number(item.at("frame"));
            require(row < layers(p.sheet()->data(), b).size() && f < size_t(p.frame_count()), "Cell out of bounds");
            auto id = p.resolve(b, row, f);
            require(id.has_value(), "Blank or unresolved source", RETAS_DENIED);
            auto& source = *p.drawing(*id).document;
            require(settled(source), "Uncommitted source", STAR_BUSY);
            auto offset = data.size();
            auto rect = read_surface(source.data, item, int(number(item.at("halo"), 4096)), data);
            info.push_back({{"target", target(p, *id)},
                            {"offset", offset},
                            {"surface", item.value("surface", "plane")},
                            {"bytes", data.size() - offset},
                            {"width", rect.width},
                            {"height", rect.height}});
        }
        return result({{"timeline", p.current_timeline()}, {"revision", timing_revision}, {"sources", std::move(info)}},
                      std::move(data));
    }
    require(p.active_id() && !p.blank(), "No active drawing", RETAS_DENIED);
    auto& d = *p.active().document;
    auto& data = d.data;
    auto* plane = data.active_plane();
    bool editable =
        p.editable() && plane && settled(d) && !locked(*plane) && !locked(data.layers.at(data.current_layer));
    if (method == "document.get") {
        fields(a, {"session"});
        const auto b = d.region_selection.document_bounds();
        return result(
            {{"target", plane ? target(p, p.active_id()) : Json(nullptr)},
             {"width", data.base.width()},
             {"height", data.base.height()},
             {"dga", bool(data.dga)},
             {"editable", editable && !v.busy},
             {"layers", describe_layers(data, p.encoding())},
             {"groups", group_list(data)},
             {"selection", {{"active", d.region_selection.active()}, {"bounds", {b.x, b.y, b.width, b.height}}}},
             {"cursor", cursor()},
             {"canUndo", d.can_undo()},
             {"canRedo", d.can_redo()}});
    }
    current(a.at("target") == target(p, p.active_id()));
    const auto& layer = data.layers.at(data.current_layer);
    if (method == "document.families") {
        fields(a, {"session", "target"});
        return result({{"layers", layer_types(d)},
                       {"planes", new_plane_families(layer)},
                       {"convertLayers", convert_layer_families(data)},
                       {"convertPlanes", convert_plane_families(layer)}});
    }
    if (method == "document.content") {
        fields(a, {"session", "target"});
        require(plane, "No active plane", STAR_UNSUPPORTED);
        return result(plane_content(p, d));
    }
    if (method == "document.guides") {
        fields(a, {"session", "target"});
        return result(guide_state(d));
    }
    if (method == "document.vectors")
        return result(vector_paths(data, a));
    if (method == "document.selectionMask") {
        fields(a, {"session", "target", "x", "y", "width", "height"});
        auto area = region(a, data.base.width(), data.base.height(), 0);
        const auto size = size_t(area.width) * area.height;
        require(size <= STAR_DATA_LIMIT, "Selection mask too large", STAR_LIMIT);
        std::vector<uint8_t> mask(size);
        for (int y = 0; y < area.height; ++y)
            for (int x = 0; x < area.width; ++x)
                mask[size_t(y) * area.width + x] = d.region_selection.coverage_document(area.x + x, area.y + y);
        return result({{"format", "mask8"}, {"stride", area.width}, {"width", area.width}, {"height", area.height}},
                      std::move(mask));
    }
    if (method == "document.read") {
        fields(a, {"session", "target", "x", "y", "width", "height", "surface"});
        std::vector<uint8_t> out;
        auto rect = read_surface(data, a, 0, out);
        return result({{"width", rect.width}, {"height", rect.height}, {"format", "rgba8"}, {"stride", rect.width * 4}},
                      std::move(out));
    }
    if (method == "document.snapshot") {
        fields(a, {"session", "target"});
        require(settled(d), "Pending gesture", STAR_BUSY);
        media::SpiderInfo info;
        info.encoding = p.encoding();
        info.name = p.active().name;
        const auto encoded = media::encode_spider(share_artwork(data), info);
        require(encoded.bytes->size() <= STAR_DATA_LIMIT, "Snapshot too large", STAR_LIMIT);
        return result({{"format", "spider"}, {"target", a.at("target")}},
                      {encoded.bytes->begin(), encoded.bytes->end()});
    }
    if (method == "object.get") {
        fields(a, {"session", "target"});
        auto object = layer.provider_object;
        require(object && object->owner == c.origin, "Object unavailable", RETAS_DENIED);
        auto value = binding(*object);
        value["value"] = parse("{\"value\":" + object->value + "}").at("value");
        return result(value, {object->source.begin(), object->source.end()});
    }
    writable(v);
    require(p.editable() && settled(d), "Drawing unavailable", RETAS_DENIED);
    if (method == "document.setContent" || method == "document.transform") {
        require(editable && !data.unrestored_external_content, "Protected plane", RETAS_DENIED);
        if (method == "document.transform")
            transform_art(d, a);
        else
            set_content(p, d, a);
    } else if (method == "document.plane")
        edit_plane(p, d, a);
    else if (method == "document.group")
        edit_group(d, a);
    else if (method == "document.protect")
        protect_art(d, a);
    else if (method == "document.guide")
        guide_edit(d, a);
    else if (method == "document.canvas") {
        require(editable && !data.unrestored_external_content, "Drawing unavailable", RETAS_DENIED);
        require(!p.clip_file() || p.drawings().size() == 1, "Resize all CLIP frames together", STAR_CONFLICT);
        edit_canvas(d, a);
    } else if (method == "document.clipboard") {
        require(editable || a.at("op") == "copy", "Locked target", RETAS_DENIED);
        clipboard(d, c, a);
    } else if (method == "document.gesture" || method == "document.erase" || method == "document.fill" ||
               method == "document.filter") {
        require(editable && !layer.provider_object && !layer.appearance.lock_alpha && layer.appearance.visible() &&
                    layer.common.flags[1] && plane->common.flags[1],
                "Locked or hidden target", RETAS_DENIED);
        if (method == "document.filter")
            filter(d, a);
        else
            paint(p, method, a);
    } else if (method == "document.layer") {
        edit_layer_list(p, d, a);
    } else if (method == "document.selection") {
        select_region(d, a, bytes);
    } else if (method == "document.vector") {
        require(editable, "Locked target", RETAS_DENIED);
        edit_vector(d, a);
    } else if (method == "document.history") {
        fields(a, {"session", "target", "redo"});
        const bool redo = boolean(a.at("redo"));
        require(redo ? d.can_redo() : d.can_undo(), "No drawing history", RETAS_DENIED);
        if (v.history) {
            const int status = v.history(redo);
            require(status == RETAS_OK, "Another history owns the next step", status);
        } else if (redo)
            d.redo();
        else
            d.undo();
    } else if (method == "document.stroke") {
        fields(a, {"session", "target", "points", "color", "width"});
        require(editable, "Locked target", RETAS_DENIED);
        require(!layer.appearance.lock_alpha, "Alpha is locked", RETAS_DENIED);
        require(data.dga, "The native pen requires DGA", STAR_UNSUPPORTED);
        auto& points = a.at("points");
        require(points.is_array() && !points.empty() && points.size() <= 8192, "Invalid gesture length");
        std::vector<VectorBrushStrokeSample> samples;
        for (const auto& point : points) {
            require(point.is_array() && point.size() == 3, "Invalid sample");
            samples.push_back(
                {{real(point[0], -1000000, 1000000), real(point[1], -1000000, 1000000)}, real(point[2], 0, 1)});
        }
        StylosPenSettings pen;
        pen.width_px = int(std::round(real(a.at("width"), 1, 100)));
        require(p.stroke(p.key(p.active_id()), pen, number(a.at("color")), samples), "Stroke did not publish",
                RETAS_FAILED);
    } else {
        fields(a, {"session", "target", "label", "operations", "inputs"});
        require(editable, "Locked target", RETAS_DENIED);
        auto label = string(a.at("label"), 256);
        if (a.contains("inputs")) {
            grant(c, STAR_TIMELINE_READ);
            auto& inputs = a.at("inputs");
            current(number(inputs.at("timeline")) == p.current_timeline() &&
                    number(inputs.at("revision")) == timing_revision);
            auto& sources = inputs.at("sources");
            require(sources.is_array() && !sources.empty() && sources.size() <= 8, "Invalid sources");
            for (auto& input : sources) {
                const auto& key = input.at("target");
                auto id = number(key.at("drawing"));
                current(p.current({id, number(key.at("generation"))}) && key == target(p, id));
            }
        }
        const auto& operations = a.at("operations");
        require(operations.is_array() && !operations.empty() && operations.size() <= 256, "Invalid edit batch");
        auto draft = data;
        bool restore = false;
        size_t written = 0;
        for (auto& op : operations) {
            auto kind = identifier(op.at("op"));
            if (kind == "layer") {
                layer_edit(draft, op, p.encoding());
                restore = true;
            } else if (kind == "pixels") {
                fields(op, {"op", "x", "y", "width", "height", "offset"});
                require(!layer.provider_object, "Detach the object before painting its fallback", RETAS_DENIED);
                const auto& paint = raster(draft);
                auto b = region(op, paint.width, paint.height);
                written += length(b.width, b.height);
                require(written <= STAR_DATA_LIMIT, "Edit byte budget", STAR_LIMIT);
                replace_pixels(draft, b, bytes, number(op.at("offset"), bytes.size()));
            } else if (kind == "effect") {
                grant(c, STAR_FILTERS);
                effect_edit(draft, op, d);
            } else if (kind == "object") {
                require(p.supports_plugin_objects(), "Object persistence requires a compatible Spider drawing",
                        STAR_UNSUPPORTED);
                require(operations.size() == 1, "Object replacement is a single edit");
                object_edit(draft, op, c, bytes);
                require(media::spider::valid_object_table(draft), "Object storage limit", STAR_LIMIT);
            } else
                throw Error(STAR_UNSUPPORTED, "Unknown drawing operation");
        }
        draft.preview.clear();
        std::swap(data, draft);
        try {
            d.commit(std::move(draft), label,
                     restore ? HistorySelection::RestoreSnapshot : HistorySelection::PreserveCurrent);
        } catch (...) {
            std::swap(data, draft);
            throw;
        }
    }
    observe(p, c);
    refresh(v);
    return result({{"target", data.active_plane() ? target(p, p.active_id()) : Json(nullptr)}, {"cursor", cursor()}});
}
}  // namespace retas::studio::sdk
