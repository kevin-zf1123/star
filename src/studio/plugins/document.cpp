#include "artwork.hpp"
#include "../../canvas/effect_render.hpp"
#include "../media/spider.hpp"
#include "../media/spider_plugins.hpp"
#include "retas/selection.hpp"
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
    fields(op, {"op", "id", "name", "opacity", "visible"});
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
    if (op.contains("visible")) {
        it->common.flags[1] = boolean(op.at("visible"));
        it->visibility_modified = true;
    }
}
void effect_edit(DocumentData& data, const Json& op) {
    fields(op, {"op", "name", "parameters"});
    const auto name = string(op.at("name"), 128);
    auto def = std::ranges::find(fx::catalog(), name, &fx::Definition::key);
    require(def != fx::catalog().end(), "Unknown effect", STAR_UNSUPPORTED);
    auto node = fx::make(def->op);
    const auto& parameters = op.at("parameters");
    require(parameters.is_array() && parameters.size() <= def->count, "Invalid effect parameters");
    for (unsigned i = 0; i < parameters.size(); i++) {
        const auto& field = def->fields.at(i);
        fx::change(node, i, float(real(parameters.at(i), field.low, field.high)));
    }
    auto& stack = data.layers.at(data.current_layer).appearance.effects;
    stack.nodes.emplace_back(std::move(node));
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
                              {"visible", bool(p.common.flags[1])},
                              {"locked", locked(p)},
                              {"name", display(p.common.name, encoding)},
                              {"raster", bool(p.raster)},
                              {"width", p.common.width},
                              {"height", p.common.height},
                              {"depth", p.common.depth}});
        Json item = {{"id", l.common.runtime_identity},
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
    if (method == "document.vectors")
        return result(vector_paths(data, a));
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
    if (method == "document.layer") {
        edit_layer_list(p, d, a);
    } else if (method == "document.selection") {
        select_region(d, a);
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
                effect_edit(draft, op);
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
