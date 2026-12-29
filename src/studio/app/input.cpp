#include "text.hpp"
#include "input.hpp"
#include "../../io/brush/tool_values.hpp"
#include "../../io/brush/library_data.hpp"
#include "workspace.hpp"
#include "StudioInput.hpp"
#include "../strict_json.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>

namespace retas::studio {
namespace {
constexpr std::pair<Tool, std::string_view> tool_codes[] = {
    {Tool::Inspect, "INSP"},   {Tool::Pen, "PEN "},          {Tool::Eraser, "ERAS"},    {Tool::Brush, "BRSH"},
    {Tool::Pencil, "PNCL"},    {Tool::Bucket, "BKT "},       {Tool::Hand, "HAND"},      {Tool::Push, "LPUS"},
    {Tool::Width, "LVOL"},     {Tool::Zoom, "ZOOM"},         {Tool::Rotate, "ROT "},    {Tool::Dropper, "SPUI"},
    {Tool::Join, "JINT"},      {Tool::Smooth, "LSMT"},       {Tool::Line, "LINE"},      {Tool::Curve, "CURV"},
    {Tool::Rectangle, "SLRC"}, {Tool::Move, "LYMV"},         {Tool::LightMove, "LTMV"}, {Tool::SelectLine, "LSEL"},
    {Tool::Shape, "SHAP"},     {Tool::Polyline, "PLLN"},     {Tool::Ink, "CSPB"},       {Tool::Wand, "SLWD"},
    {Tool::Trace, "SLTR"},     {Tool::Object, "SLOB"},       {Tool::Dust, "DUST"},      {Tool::Transform, "TRNS"},
    {Tool::Text, "TEXT"},      {Tool::Mix, "BLND"},          {Tool::Liquify, "LQFY"},   {Tool::FillRegion, "FLRG"},
    {Tool::Gradient, "GRAD"},  {Tool::SelectRegion, "ARSL"}, {Tool::Ruler, "RULR"},     {Tool::Clone, "STMP"},
    {Tool::Dot, "DOTP"},       {Tool::Figure, "FGUR"},       {Tool::Comic, "CMIC"},     {Tool::Effects, "EFLN"},
    {Tool::Redraw, "RDRW"},    {Tool::LayerPick, "LYPK"}};
constexpr unsigned fn[] = {0x1400, 0x1500, 0x1600, 0x1700, 0x1800, 0x1900,
                           0x2000, 0x2100, 0x2200, 0x2300, 0x2400, 0x2500};
unsigned tag(std::string_view code) {
    unsigned n = 0;
    if (code.size() != 4)
        return 0;
    for (unsigned char c : code)
        n = (n << 8) | c;
    return n;
}
unsigned value(const exchange::Json& n) {
    if (!n.is_number_unsigned() || n.get<std::uint64_t>() > std::numeric_limits<unsigned>::max())
        throw std::invalid_argument("Invalid input profile integer");
    return n.get<unsigned>();
}
void field(const exchange::Json& j, const char* key, int& destination) {
    if (!j.contains(key))
        return;
    const auto& n = j.at(key);
    if (!n.is_number_integer() || (n.is_number_unsigned() && n.get<std::uint64_t>() > INT32_MAX) ||
        n.get<std::int64_t>() < 0 || n.get<std::int64_t>() > INT32_MAX)
        throw std::invalid_argument("Invalid tool parameter");
    destination = n.template get<int>();
}
constexpr std::pair<JoinParameter, const char*> join_parameters[] = {
    {JoinParameter::Gap, "gap"}, {JoinParameter::Distance, "distance"}, {JoinParameter::Weight, "weight"}};
void load_corrections(const exchange::Json& presets, JointLineSettings& joint, LineSmoothToolSettings& smooth,
                      StrokeOptions& opts) {
    if (presets.contains("JointLineTool")) {
        const auto& p = presets.at("JointLineTool");
        auto& v = joint;
        opts.join_controls.clear();
        if (auto profiles = p.find("dynamics"); profiles != p.end()) {
            if (!profiles->is_object())
                throw std::invalid_argument("studioTools.incompatible");
            for (auto [channel, name] : join_parameters) {
                auto entry = profiles->find(name);
                if (entry == profiles->end())
                    continue;
                auto d = brush::library_data::decode_dynamics(*entry, true);
                auto unit = [](double value) { return value >= 0 && value <= 1; };
                if ((d.flags & ~240u) || !unit(d.minimum) || !unit(d.tilt_min) || !unit(d.speed_min) ||
                    !unit(d.random_min) || !(d.tilt_max >= 1 && d.tilt_max <= 10))
                    throw std::invalid_argument("studioTools.incompatible");
                for (const auto* graph : {&d.pressure, &d.tilt, &d.speed}) {
                    if (graph->points.size() > 1024 || !std::ranges::is_sorted(graph->points, {}, &Point::x) ||
                        !std::ranges::all_of(graph->points, [&](auto p) { return unit(p.x) && unit(p.y); }))
                        throw std::invalid_argument("studioTools.incompatible");
                }
                opts.join_controls.emplace(channel, std::move(d));
            }
        }
        v.pair_endpoints = p.value("pairs", false);
        v.allow_different = p.value("different", false);
        v.correct_join = p.value("correctJoin", false);
        int scope = 0;
        field(p, "joinScope", scope);
        if (scope > int(JoinScope::Current))
            throw std::invalid_argument("studioTools.incompatible");
        v.scope = JoinScope(scope);
        field(p, "correctionPx", v.correction_px);
        v.correction_mm = p.value("correctionMm", v.correction_mm);
        v.endpoint_weight = p.value("endpointWeight", v.endpoint_weight);
        if (v.correction_px < 1 || v.correction_px > 512 || !(v.correction_mm >= .01 && v.correction_mm <= 50) ||
            !(v.endpoint_weight >= 1 && v.endpoint_weight <= 32))
            throw std::invalid_argument("studioTools.incompatible");
        v.simplify_level = p.value("simplifyLevel", 2);
        if (v.simplify_level < 1 || v.simplify_level > 100)
            throw std::invalid_argument("studioTools.incompatible");
        v.simplify_whole = p.value("simplifyWhole", false);
        v.simplify_corner = p.value("simplifyCorner", true);
        v.gap_mm = p.value("GapMm", v.gap_mm);
        v.line_width_mm = p.value("JointLineWidthMm", v.line_width_mm);
        v.smooth_dist_mm = p.value("SmoothDistMm", v.smooth_dist_mm);
        v.range.pen_width_mm = p.value("PenWidthMm", v.range.pen_width_mm);
        field(p, "PressureOn", v.range.pressure_on);
        field(p, "GapPx", v.gap_px);
        field(p, "JointLineWidthPx", v.line_width_px);
        field(p, "SmoothDistPx", v.smooth_dist_px);
        field(p, "SmoothVectorWidth", v.smooth_vector_width);
        field(p, "GatherVectorEdge", v.gather_vector_edge);
        field(p, "SmoothLine", v.smooth_line);
        field(p, "PenWidthPx", v.range.pen_width_px);
        field(p, "PenType", v.range.pen_type);
        field(p, "SyncViewScale", v.range.sync_view_scale);
    }
    if (presets.contains("LineSmoothTool")) {
        const auto& p = presets.at("LineSmoothTool");
        auto& v = smooth;
        v.pen_width_mm = p.value("PenWidthMm", v.pen_width_mm);
        field(p, "PressureOn", v.pressure_on);
        field(p, "SyncViewScale", v.sync_view_scale);
        field(p, "SmoothLevel", v.smooth_level);
        field(p, "SmoothCorner", v.smooth_corner);
        field(p, "WholeLine", v.whole_line);
        field(p, "PenWidthPx", v.pen_width_px);
        field(p, "PenType", v.pen_type);
    }
    if (presets.contains("LinePushTool")) {
        const auto& p = presets.at("LinePushTool");
        int mode = 0;
        field(p, "LinePushType", mode);
        if (mode <= 3)
            opts.push.mode = LinePushMode(mode);
        field(p, "pinch", opts.push.pinch_level);
        if (opts.push.pinch_level > 100)
            throw std::invalid_argument("studioTools.incompatible");
        opts.push.pressure = p.value("pinchPressure", false);
        opts.push.sync_view_scale = p.value("fixedArea", false);
        opts.push.connect = p.value("joinEnds", false);
        opts.push.add_vertex = p.value("pinchVertex", false);
        opts.push.area_mm = p.value("PushAreaSizeMm", opts.push.area_mm);
        field(p, "PushAreaSizePx", opts.push.area_px);
        field(p, "PushPower", opts.push.power);
    }
    if (presets.contains("LineVolumeTool")) {
        const auto& p = presets.at("LineVolumeTool");
        auto& width = opts.width;
        int sampling{};
        field(p, "sampling", sampling);
        if (sampling > 2)
            throw std::invalid_argument("studioTools.incompatible");
        width.sampling = LineVolumeSettings::Sampling(sampling);
        width.keep_core = p.value("keepCore", false);
        field(p, "transition", width.transition_px);
        width.transition_mm = p.value("transitionMM", width.transition_mm);
        if (width.transition_px > 4096 || !std::isfinite(width.transition_mm) || width.transition_mm < 0)
            throw std::invalid_argument("studioTools.incompatible");
        width.const_mm = p.value("ConstMm", width.const_mm);
        width.add_mm = p.value("AddMm", width.add_mm);
        width.sub_mm = p.value("SubMm", width.sub_mm);
        width.mult = p.value("Mult", width.mult);
        width.div = p.value("Div", width.div);
        width.range.pen_width_mm = p.value("PenWidthMm", width.range.pen_width_mm);
        field(p, "PressureOn", width.range.pressure_on);
        field(p, "SyncViewScale", width.range.sync_view_scale);
        field(p, "Type", opts.width.type);
        field(p, "AddPx", opts.width.add_px);
        field(p, "SubPx", opts.width.sub_px);
        field(p, "ConstPx", opts.width.const_px);
        field(p, "WholeLine", opts.width.whole_line);
        field(p, "PenType", opts.width.range.pen_type);
        field(p, "PenWidthPx", opts.width.range.pen_width_px);
        if (opts.width.type > 4)
            throw std::invalid_argument("Invalid width mode");
    }
}
void load_presets(const exchange::Json& presets, InputProfile& profile, StrokeOptions& opts) {
    auto flag = [](const auto& j, const char* k, bool& dest) {
        if (j.contains(k))
            dest = value(j.at(k)) != 0;
    };
    if (presets.contains("PenTool")) {
        const auto& p = presets.at("PenTool");
        auto& v = opts.pen;
        field(p, "PenWidthPx", v.width_px);
        flag(p, "PressureOn", v.pressure);
        flag(p, "SamplingOn", v.sampling);
        field(p, "SamplingLevel", v.sampling_level);
        flag(p, "MagnetOn", v.magnet);
        field(p, "MagnetPower", v.magnet_power);
        flag(p, "SharpenCorner", v.sharpen_corner);
        flag(p, "DirectDraw", v.direct_draw);
        flag(p, "InOn", v.in_on);
        flag(p, "OutOn", v.out_on);
        v.in_mm = p.value("InLengthMm", v.in_mm);
        v.out_mm = p.value("OutLengthMm", v.out_mm);
        field(p, "InLengthPx", v.in_px);
        field(p, "OutLengthPx", v.out_px);
        v.width_mm = p.value("PenWidthMm", v.width_mm);
    }
    if (presets.contains("PencilTool")) {
        const auto& pencil = presets.at("PencilTool");
        opts.pencil_px = std::clamp(pencil.value("PenWidthPx", 1), 1, 200);
        opts.pencil_mm = std::clamp(pencil.value("PenWidthMm", .1), .01, 20.);
    }
    if (presets.contains("EraserTool")) {
        const auto& p = presets.at("EraserTool");
        auto& v = opts.eraser;
        field(p, "PenWidthPx", v.width_px);
        field(p, "VecEraserType", v.vector_eraser_type);
        field(p, "Pattern", v.pattern_raw);
        flag(p, "PressureOn", v.pressure_on);
        flag(p, "SyncViewScale", v.sync_view_scale);
        v.width_mm = p.value("PenWidthMm", v.width_mm);
    }
    if (presets.contains("LineTool")) {
        const auto& p = presets.at("LineTool");
        auto& v = profile.line;
        field(p, "PenWidthPx", v.pen_width_px);
        field(p, "InOn", v.in_on);
        field(p, "OutOn", v.out_on);
        v.pen_width_mm = p.value("PenWidthMm", v.pen_width_mm);
        v.in_length_mm = p.value("InLengthMm", v.in_length_mm);
        v.out_length_mm = p.value("OutLengthMm", v.out_length_mm);
        field(p, "InLengthPx", v.in_length_px);
        field(p, "OutLengthPx", v.out_length_px);
        field(p, "AngleLock", v.angle_lock);
        field(p, "MagnetOn", v.magnet_on);
        field(p, "MagnetPower", v.magnet_power);
    }
    load_corrections(presets, profile.joint, profile.smooth, opts);
    if (!opts.pen.width_px || !opts.eraser.width_px || opts.eraser.vector_eraser_type > 2)
        throw std::invalid_argument("Invalid pen width or eraser mode");
}
}  // namespace
brush::Preset Subtool::as_preset() const {
    if (!owns_tip() || !options.ink_style)
        throw std::invalid_argument("brush.no_preset");
    // Only a material-shaped gesture is meaningful without a full input
    // profile. Other operations and their parameter banks stay with the slot.
    const auto form = registered() == direct_output(Tool::Ink) ? initial_form() : Form::Brush;
    return {id, title, options.ink_style, eraser_tip(), form, source, initial_style};
}
void Subtool::scale_material(double value) {
    if (owns_tip() || material.empty() || !options.ink_style || !std::isfinite(value) || value <= 0)
        return;
    auto style = std::make_shared<brush::Style>(*options.ink_style);
    material_size = style->size = value;
    options.ink_style = std::move(style);
}
void Subtool::bind_material(const Subtool& source) {
    if (owns_tip() || !source.owns_tip() || !source.options.ink_style)
        throw std::invalid_argument("brush.no_preset");
    if (material != source.id)
        material_size = 0;
    material = source.id;
    options.ink_title = source.title;
    options.ink_style = source.options.ink_style;
    if (material_size > 0)
        scale_material(material_size);
}
Subtool* InputProfile::routed(Tool active, Tool query) {
    auto* item = edit_slot(current(active));
    return item && !item->route.empty() && (active == query || item->target() == query) ? item : nullptr;
}
const ToolRecipe* Subtool::original() const {
    return recipe_id.empty() ? direct_output(tool) : recipe(recipe_id);
}
const ToolRecipe* Subtool::registered() const {
    return registered_output.empty() ? original() : recipe(registered_output);
}
Form Subtool::initial_form() const {
    auto* initial = registered();
    return registered_input.value_or(initial ? initial->input : Form::Brush);
}
const ToolRecipe* Subtool::output() const {
    return route.empty() ? original() : recipe(route);
}
Tool Subtool::target() const {
    auto out = output();
    return out ? out->tool : tool;
}
void Subtool::configure(const ToolRecipe& dest, Form form) {
    const auto* current = output();
    if (!current || !accepts_input(dest, form))
        throw std::invalid_argument("studioTools.incompatible");
    auto& values = options.process;
    if (current->id != dest.id) {
        stored[std::string(current->id)] = values;
        route = original()->id == dest.id ? std::string{} : std::string(dest.id);
        if (auto old = stored.find(dest.id); old != stored.end()) {
            values = old->second;
            stored.erase(old);
        } else
            values = ProcessSettings::from(dest);
    }
    values.input = form;
    values.output = dest.output;
    values.area = dest.area;
    if (line_correction(dest.tool) && dest.tool != Tool::Push) {
        const auto it = std::ranges::find(correction_forms, form);
        if (it == correction_forms.end())
            throw std::invalid_argument("studioTools.incompatible");
        const auto type = int(it - correction_forms.begin());
        if (dest.tool == Tool::Width)
            options.width.range.pen_type = type;
        if (dest.tool == Tool::Join)
            options.joint.range.pen_type = type;
        if (dest.tool == Tool::Smooth)
            options.smooth.pen_type = type;
    }
    if (form == Form::Polygon && values.copies < 3)
        values.copies = 6;
}
void Subtool::register_defaults() {
    registered_output = route;
    registered_input = options.process.input;
    registered_points = options.process.point_input;
    if (owns_tip())
        initial_style = options.ink_style;
    defaults.reset();
    auto copy = std::make_shared<Subtool>(*this);
    copy->source.reset();
    defaults = std::move(copy);
}
void Subtool::restore_defaults(const Subtool& state) {
    const auto ink = initial_style ? initial_style : state.options.ink_style;
    options = state.options;
    if (owns_tip()) {
        options.ink_style = ink;
        options.ink_title = title;
    }
    route = state.route;
    stored = state.stored;
    material = state.material;
    material_size = state.material_size;
    quick = state.quick;
    size_metric = state.size_metric;
}
void Subtool::restore_output() {
    if (auto dest = registered()) {
        configure(*dest, initial_form());
        options.process.point_input = registered_points;
    }
}
Tool InputProfile::target(Tool group, std::string_view override_id) const {
    auto item = slot(override_id.empty() ? current(group) : override_id);
    return item && item->tool == group ? item->target() : group;
}
namespace {
using Json = exchange::Json;
std::string saved_bytes(const Bytes&);
Bytes read_bytes(std::string_view);
Json save_ramp(const RampSettings& ramp) {
    auto curve = [](const std::vector<Point>& pts) {
        Json data = Json::array();
        for (auto p : pts)
            data.push_back({p.x, p.y});
        return data;
    };
    ramp.validate();
    Json nodes = Json::array();
    for (auto& c : ramp.stops)
        nodes.push_back({{"at", c.at},
                         {"ink", unsigned(c.ink)},
                         {"color", c.rgb},
                         {"opacity", c.opacity},
                         {"rate", curve(c.rate)}});
    return {{"nodes", std::move(nodes)},     {"mode", unsigned(ramp.mix)},    {"light", ramp.luminance},
            {"edge", unsigned(ramp.edge)},   {"shape", unsigned(ramp.shape)}, {"dither", ramp.dither},
            {"center", ramp.center},         {"reverse", ramp.reverse},       {"newLayer", ramp.new_layer},
            {"angleStep", ramp.angle_step},  {"black", unsigned(ramp.black)}, {"clear", unsigned(ramp.clear)},
            {"density", curve(ramp.density)}};
}
RampSettings read_ramp(const Json& j, bool linear) {
    auto check = [](bool valid) {
        if (!valid)
            throw std::invalid_argument("gradient.invalid");
    };
    auto curve = [&](const Json& obj) {
        check(obj.is_array() && obj.size() <= 256);
        std::vector<Point> result;
        for (auto& p : obj) {
            check(p.is_array() && p.size() == 2);
            result.push_back({p[0].get<double>(), p[1].get<double>()});
        }
        return result;
    };
    auto as_word = [&](const Json& obj) {
        auto v = value(obj);
        check(v <= 65535);
        return std::uint16_t(v);
    };
    auto enumeration = [&](const Json& obj, unsigned high) {
        auto v = value(obj);
        check(v <= high);
        return v;
    };
    RampSettings r;
    r.mix = RampMix(enumeration(j.at("mode"), 3));
    if (j.contains("light"))
        r.luminance = enumeration(j.at("light"), 4);
    r.shape = RampShape(enumeration(j.at("shape"), 3));
    r.edge = RampEdge(enumeration(j.at("edge"), 3));
    r.black = BoundaryInk(enumeration(j.at("black"), 2));
    r.clear = BoundaryInk(enumeration(j.at("clear"), 2));
    r.center = j.value("center", true);
    r.reverse = j.value("reverse", false);
    r.dither = j.value("dither", false);
    r.new_layer = j.value("newLayer", false);
    r.angle_step = j.value("angleStep", 0.);
    r.density = curve(j.at("density"));
    auto& nodes = j.at("nodes");
    check(nodes.is_array() && nodes.size() <= 1024 && (linear ? nodes.size() >= 2 : nodes.empty()));
    for (const auto& node : nodes) {
        auto& c = r.stops.emplace_back();
        c.at = node.at("at").get<double>();
        c.ink = RampInk(enumeration(node.at("ink"), 2));
        c.opacity = as_word(node.at("opacity"));
        auto& rgb = node.at("color");
        check(rgb.is_array() && rgb.size() == 3);
        for (int k = 0; k < 3; ++k)
            c.rgb[k] = as_word(rgb[k]);
        c.rate = curve(node.at("rate"));
    }
    r.validate();
    return r;
}
// A pre-0.5.41 Bézier preset stored "Curve" for its two-control input.
// Keep that meaning for old settings, including copies and inactive outputs.
constexpr std::string_view quadratic_name = "studioTools.input.Quadratic";
std::string_view saved_form(Form f, const ToolRecipe* dest) {
    return dest && dest->output == Output::Bezier && f == Form::Curve ? quadratic_name : input_name(f);
}
ProcessSettings read_process(const ToolRecipe& desc, const Json& cfg) {
    auto s = ProcessSettings::from(desc);
    const auto integer = [&](const char* name, unsigned initial, unsigned lo, unsigned hi) {
        if (!cfg.contains(name))
            return initial;
        auto v = value(cfg.at(name));
        if (v < lo || v > hi)
            throw std::invalid_argument("Invalid subtool parameter");
        return v;
    };
    if (cfg.contains("input")) {
        auto name = cfg.at("input").get<std::string>();
        if (desc.output == Output::Bezier) {
            if (name == input_name(Form::Curve))
                name = input_name(Form::Cubic);
            else if (name == quadratic_name)
                name = input_name(Form::Curve);
        }
        auto forms = compatible_inputs(desc);
        auto it = std::ranges::find_if(forms, [&](Form f) { return input_name(f) == name; });
        if (it == forms.end())
            throw std::invalid_argument("studioTools.incompatible");
        s.input = *it;
    }
    if (view_operation(desc.output)) {
        s.view.snap = cfg.value("snap", s.view.snap);
        s.view.degrees = integer("degrees", s.view.degrees, 1, 180);
        s.view.reset_on_double = cfg.value("resetOnDouble", s.view.reset_on_double);
        s.view.reset_on_repeat = cfg.value("resetOnRepeat", s.view.reset_on_repeat);
        s.view.reverse = cfg.value("reverse", s.view.reverse);
        s.view.preview = cfg.value("preview", s.view.preview);
        s.view.stride = integer("stride", s.view.stride, 1, 256);
        s.view.pick_under_pointer = cfg.value("pickBelow", s.view.pick_under_pointer);
        s.view.text_size = integer("fontSize", s.view.text_size, 1, 2048);
        if (desc.output == Output::CircularText) {
            auto& arc = s.view.arc;
            arc.radius = integer("radius", arc.radius, 1, 65535);
            arc.start = integer("startAngle", arc.start, 0, 359);
            arc.sweep = integer("sweepAngle", arc.sweep, 1, 360);
            arc.inward = cfg.value("inward", false);
            arc.justify = cfg.value("justify", false);
        }
        s.view.font = cfg.value("font", std::string{});
        if (s.view.font.size() > 1024 || s.view.font.find('\0') != std::string::npos)
            throw std::invalid_argument("studioTools.incompatible");
    }
    if (auto it = cfg.find("gradient"); it != cfg.end() && (desc.tool == Tool::Gradient || contours(desc.output)))
        s.ramp = read_ramp(*it, desc.tool == Tool::Gradient);
    s.diameter = int(integer("size", s.diameter, 1, INT_MAX));
    s.millimeters = cfg.value("sizeMM", s.millimeters);
    if (!std::isfinite(s.millimeters) || s.millimeters <= 0)
        throw std::invalid_argument("Invalid subtool size");
    s.strength = integer("strength", s.strength, 0, 100);
    s.hardness = integer("hardness", s.hardness, 0, 100);
    s.opacity = integer("opacity", s.opacity, 0, 100);
    s.tolerance = integer("tolerance", s.tolerance, 0, 255);
    s.copies = integer("count", s.copies, 1, 65535);
    s.gap = integer("gap", s.gap, 0, INT_MAX);
    s.whole_canvas = cfg.value("wholeCanvas", false);
    s.scope = integer("scope", s.scope, 0, 3);
    s.detail = integer("detail", s.detail, 1, 4);
    s.combine = integer("combine", s.combine, 0, 3);
    s.blend = integer("blend", s.blend, 0, 18);
    s.pressure = cfg.value("pressure", s.pressure);
    s.anti_alias = cfg.value("antialias", s.anti_alias);
    s.dragged_only = cfg.value("draggedOnly", s.dragged_only);
    s.diagonal = cfg.value("diagonal", s.diagonal);
    s.all_layers = cfg.value("allLayers", s.all_layers);
    s.plane_nearest = cfg.value("planeNearest", false);
    s.plane_light = cfg.value("planeLight", s.plane_light);
    s.plane_hidden = cfg.value("planeHidden", false);
    s.source = FillSource(integer("source", unsigned(s.source), 0, 3));
    s.closed = ClosedTarget(integer("closed", unsigned(s.closed), 0, 9));
    s.omit_self = cfg.value("omitCurrent", s.omit_self);
    s.omit_locked = cfg.value("omitLocked", s.omit_locked);
    s.omit_draft = cfg.value("omitDraft", s.omit_draft);
    s.omit_paper = cfg.value("omitPaper", s.omit_paper);
    s.omit_text = cfg.value("omitText", s.omit_text);
    s.image_border = cfg.value("border", s.image_border);
    s.narrow = cfg.value("narrow", s.narrow);
    s.corners = integer("corners", s.corners, 0, 2);
    if (cfg.contains("grow")) {
        auto& n = cfg.at("grow");
        if (!n.is_number_integer() || n < -64 || n > 64)
            throw std::invalid_argument("fill.invalid");
        s.grow = n.get<int>();
    }
    s.contiguous = cfg.value("contiguous", true);
    s.gap_zero = cfg.value("gapZero", false);
    s.grow_zero = cfg.value("growZero", false);
    if (cfg.contains("closedGap"))
        s.dormant_gap = integer("closedGap", 5, 0, 64);
    if (cfg.contains("closedGrow"))
        s.dormant_grow = std::clamp(cfg.at("closedGrow").get<int>(), -64, 64);
    s.color_margin = cfg.value("marginPercent", -1.);
    s.stabilization = integer("stabilization", 0, 0, 1000);
    s.antialias_level = integer("aaLevel", s.antialias_level, 0, 3);
    s.stabilize_speed = cfg.value("stabilizeSpeed", false);
    s.stabilize_adaptive = cfg.value("stabilizeAdaptive", false);
    s.snap_symmetry = cfg.value("snapSymmetry", false);
    s.shape_snap = cfg.value("shapeSnap", true);
    s.snap_lines = cfg.value("snapLines", desc.output == Output::Magnetic);
    s.snap_centers = cfg.value("snapCenters", false);
    s.snap_off = integer("snapOff", 0, 0, 3);
    s.lasso_mode = integer("lassoMode", 0, 0, 1);
    s.snap_radius = std::clamp(cfg.value("snapRadius", 100.), .1, 4096.);
    s.select_move = cfg.value("selectMove", false);
    s.include_centerline = cfg.value("includeCenter", false);
    s.omit_balloons = cfg.value("omitBalloons", false);
    s.use_copy_source = cfg.value("stampSource", s.use_copy_source);
    s.centerline = cfg.value("centerline", false);
    s.erase = cfg.value("erase", false);
    s.point_input = cfg.value("placePoints", true);
    s.intersect_layers = cfg.value("crossLayers", false);
    s.erase_through = cfg.value("eraseThrough", s.erase_through);
    s.erase_scope = EraseScope(integer("eraseScope", unsigned(EraseScope::All), 0, unsigned(EraseScope::All)));
    if (auto it = cfg.find("eraserSurface"); it != cfg.end()) {
        if (!it->is_object())
            throw std::invalid_argument("brush.invalid");
        auto& e = s.eraser_surface;
        e.tip = it->value("tip", std::string{});
        e.paper = it->value("paper", std::string{});
        if (e.tip.size() > 1024 || e.paper.size() > 1024 || e.tip.find('\0') != e.tip.npos ||
            e.paper.find('\0') != e.paper.npos)
            throw std::invalid_argument("brush.invalid");
        auto get = [&](const char* name, auto& target, int low, int high) {
            if (!it->contains(name))
                return;
            auto& v = it->at(name);
            if (!v.is_number_integer() || v < low || v > high)
                throw std::invalid_argument("brush.invalid");
            target = v.get<int>();
        };
        get("opacity", e.opacity, 0, 100);
        get("flow", e.flow, 0, 100);
        get("hardness", e.hardness, 0, 100);
        get("spacing", e.spacing, 1, 200);
        get("thickness", e.thickness, 1, 100);
        get("tipAngle", e.tip_angle, -360, 360);
        get("scale", e.scale, 1, 1000);
        get("strength", e.strength, 0, 100);
        get("mode", e.mode, 0, 9);
        get("angle", e.angle, -360, 360);
        get("brightness", e.brightness, -100, 100);
        get("contrast", e.contrast, -100, 100);
        e.reverse = it->value("reverse", false);
        e.each = it->value("each", false);
        e.stress = it->value("stress", false);
        e.pressure = it->value("pressure", false);
    }
    s.erase_method = integer("eraseMethod", s.erase_method, 0, 2);
    s.automatic = cfg.value("adaptGPU", s.automatic);
    s.gpu = cfg.value("gpu", s.gpu);
    s.parallel = cfg.value("parallel", s.parallel);
    if (auto pen = cfg.find("outline"); pen != cfg.end()) {
        const auto bytes = read_bytes(pen->get_ref<const std::string&>());
        auto data = brush::library_data::decode(Json::from_msgpack(bytes));
        if (data.size() != 1)
            throw std::invalid_argument("brush.invalid");
        s.outline = data.front().style;
    }
    if (auto it = cfg.find("parameters"); it != cfg.end()) {
        s.parameters = {};
        parameters::read(*it, s.parameters);
    }
    return s;
}
Json process_settings(const ProcessSettings& s) {
    Json result = {{"input", input_name(s.input)},
                   {"size", s.diameter},
                   {"sizeMM", s.millimeters},
                   {"strength", s.strength},
                   {"hardness", s.hardness},
                   {"opacity", s.opacity},
                   {"tolerance", s.tolerance},
                   {"count", s.copies},
                   {"wholeCanvas", s.whole_canvas},
                   {"scope", s.scope},
                   {"detail", s.detail},
                   {"gap", s.gap},
                   {"blend", s.blend},
                   {"combine", s.combine},
                   {"pressure", s.pressure},
                   {"antialias", s.anti_alias},
                   {"draggedOnly", s.dragged_only},
                   {"allLayers", s.all_layers},
                   {"planeNearest", s.plane_nearest},
                   {"planeLight", s.plane_light},
                   {"planeHidden", s.plane_hidden},
                   {"source", unsigned(s.source)},
                   {"closed", unsigned(s.closed)},
                   {"omitCurrent", s.omit_self},
                   {"omitLocked", s.omit_locked},
                   {"omitDraft", s.omit_draft},
                   {"omitPaper", s.omit_paper},
                   {"omitText", s.omit_text},
                   {"border", s.image_border},
                   {"narrow", s.narrow},
                   {"grow", s.grow},
                   {"corners", s.corners},
                   {"contiguous", s.contiguous},
                   {"centerline", s.centerline},
                   {"erase", s.erase},
                   {"crossLayers", s.intersect_layers},
                   {"diagonal", s.diagonal},
                   {"gpu", s.gpu},
                   {"parallel", s.parallel},
                   {"adaptGPU", s.automatic}};
    if (s.dormant_gap)
        result["closedGap"] = *s.dormant_gap;
    if (s.dormant_grow)
        result["closedGrow"] = *s.dormant_grow;
    result.update(Json{{"gapZero", s.gap_zero},
                       {"growZero", s.grow_zero},
                       {"marginPercent", s.color_margin},
                       {"stabilization", s.stabilization},
                       {"aaLevel", s.antialias_level},
                       {"stabilizeSpeed", s.stabilize_speed},
                       {"stabilizeAdaptive", s.stabilize_adaptive},
                       {"snapSymmetry", s.snap_symmetry},
                       {"shapeSnap", s.shape_snap},
                       {"snapLines", s.snap_lines},
                       {"snapCenters", s.snap_centers},
                       {"snapOff", s.snap_off},
                       {"lassoMode", s.lasso_mode},
                       {"snapRadius", s.snap_radius},
                       {"selectMove", s.select_move},
                       {"includeCenter", s.include_centerline},
                       {"omitBalloons", s.omit_balloons},
                       {"stampSource", s.use_copy_source}});
    if (s.erase_through || s.output == Output::EraseAll)
        result["eraseThrough"] = s.erase_through;
    if (s.erase_scope != EraseScope::All)
        result["eraseScope"] = unsigned(s.erase_scope);
    if (const auto& e = s.eraser_surface; e != EraserSurface{} || s.output == Output::SoftErase)
        result["eraserSurface"] = {{"tip", e.tip},
                                   {"paper", e.paper},
                                   {"opacity", e.opacity},
                                   {"flow", e.flow},
                                   {"hardness", e.hardness},
                                   {"spacing", e.spacing},
                                   {"thickness", e.thickness},
                                   {"tipAngle", e.tip_angle},
                                   {"scale", e.scale},
                                   {"strength", e.strength},
                                   {"mode", e.mode},
                                   {"angle", e.angle},
                                   {"brightness", e.brightness},
                                   {"contrast", e.contrast},
                                   {"reverse", e.reverse},
                                   {"each", e.each},
                                   {"stress", e.stress},
                                   {"pressure", e.pressure}};
    if (s.erase_method || s.output == Output::ToIntersection)
        result["eraseMethod"] = s.erase_method;
    if (s.output == Output::Bezier && s.input == Form::Curve)
        result["input"] = quadratic_name;
    if (!s.point_input)
        result["placePoints"] = false;
    if (view_operation(s.output))
        result.update(Json{{"degrees", s.view.degrees},
                           {"snap", s.view.snap},
                           {"resetOnDouble", s.view.reset_on_double},
                           {"resetOnRepeat", s.view.reset_on_repeat},
                           {"reverse", s.view.reverse},
                           {"stride", s.view.stride},
                           {"preview", s.view.preview},
                           {"pickBelow", s.view.pick_under_pointer},
                           {"fontSize", s.view.text_size},
                           {"font", s.view.font}});
    if (s.output == Output::CircularText) {
        const auto& arc = s.view.arc;
        result.update(Json{{"radius", arc.radius},
                           {"startAngle", arc.start},
                           {"sweepAngle", arc.sweep},
                           {"inward", arc.inward},
                           {"justify", arc.justify}});
    }
    // Presence distinguishes an explicit set of type defaults from the
    // per-tool defaults (notably balloon fill and cubic curves).
    result["parameters"] = parameters::write(s.parameters);
    if (s.outline) {
        auto encoded = brush::library_data::encode({{"outline", "Outline", s.outline}}, false);
        const auto bytes = Json::to_msgpack(encoded);
        result["outline"] = saved_bytes(Bytes(bytes.begin(), bytes.end()));
    }
    if (!s.ramp.stops.empty() || contours(s.output))
        result["gradient"] = save_ramp(s.ramp);
    return result;
}
void save_corrections(Json& presets, const JointLineSettings& joint, const LineSmoothToolSettings& smooth,
                      const StrokeOptions& options, const Subtool* source = nullptr) {
    auto used = [&](Tool t) {
        return !source || source->target() == t || source->stored.contains(native_output(t)->id);
    };
    auto range = [&](const char* name, const auto& r) {
        presets[name]["PenWidthPx"] = r.pen_width_px;
        presets[name]["PenWidthMm"] = r.pen_width_mm;
        presets[name].update(
            Json{{"PenType", r.pen_type}, {"PressureOn", r.pressure_on}, {"SyncViewScale", r.sync_view_scale}});
    };
    if (used(Tool::Join)) {
        range("JointLineTool", joint.range);
        auto& join = presets["JointLineTool"];
        join.erase("dynamics");
        for (auto [channel, name] : join_parameters)
            if (auto it = options.join_controls.find(channel); it != options.join_controls.end())
                join["dynamics"][name] = brush::library_data::encode_dynamics(it->second);
        presets["JointLineTool"].update(Json{{"pairs", joint.pair_endpoints},
                                             {"different", joint.allow_different},
                                             {"correctJoin", joint.correct_join},
                                             {"joinScope", int(joint.scope)},
                                             {"correctionPx", joint.correction_px},
                                             {"correctionMm", joint.correction_mm},
                                             {"endpointWeight", joint.endpoint_weight},
                                             {"simplifyLevel", joint.simplify_level},
                                             {"simplifyWhole", joint.simplify_whole},
                                             {"simplifyCorner", joint.simplify_corner}});
        presets["JointLineTool"].update(Json{{"GapMm", joint.gap_mm},
                                             {"GapPx", joint.gap_px},
                                             {"JointLineWidthMm", joint.line_width_mm},
                                             {"JointLineWidthPx", joint.line_width_px},
                                             {"GatherVectorEdge", joint.gather_vector_edge},
                                             {"SmoothLine", joint.smooth_line},
                                             {"SmoothVectorWidth", joint.smooth_vector_width},
                                             {"SmoothDistMm", joint.smooth_dist_mm},
                                             {"SmoothDistPx", joint.smooth_dist_px}});
    }
    if (used(Tool::Smooth)) {
        range("LineSmoothTool", smooth);
        presets["LineSmoothTool"].update(Json{{"SmoothLevel", smooth.smooth_level},
                                              {"SmoothCorner", smooth.smooth_corner},
                                              {"WholeLine", smooth.whole_line}});
    }
    if (used(Tool::Width)) {
        range("LineVolumeTool", options.width.range);
        const auto& width = options.width;
        presets["LineVolumeTool"].update(Json{{"sampling", unsigned(width.sampling)},
                                              {"keepCore", width.keep_core},
                                              {"transition", width.transition_px},
                                              {"transitionMM", width.transition_mm}});
        presets["LineVolumeTool"].update(Json{{"Type", width.type},
                                              {"WholeLine", width.whole_line},
                                              {"ConstMm", width.const_mm},
                                              {"ConstPx", width.const_px},
                                              {"AddMm", width.add_mm},
                                              {"SubMm", width.sub_mm},
                                              {"AddPx", width.add_px},
                                              {"SubPx", width.sub_px},
                                              {"Mult", width.mult},
                                              {"Div", width.div}});
    }
    if (used(Tool::Push)) {
        presets["LinePushTool"].update(Json{{"pinch", options.push.pinch_level},
                                            {"pinchPressure", options.push.pressure},
                                            {"pinchVertex", options.push.add_vertex},
                                            {"joinEnds", options.push.connect},
                                            {"fixedArea", options.push.sync_view_scale}});
        presets["LinePushTool"]["PushAreaSizeMm"] = options.push.area_mm;
        presets["LinePushTool"]["PushAreaSizePx"] = options.push.area_px;
        presets["LinePushTool"]["LinePushType"] = int(options.push.mode);
        presets["LinePushTool"]["PushPower"] = options.push.power;
    }
}
bool allowed_output(const Subtool& slot, const ToolRecipe* output) {
    return output && slot.original() &&
           (output->output != Output::NativeTool || output == slot.original() || line_correction(output->tool));
}
std::string saved_bytes(const Bytes& data) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string text;
    text.reserve(data.size() * 2);
    for (auto v : data) {
        text += digits[v >> 4];
        text += digits[v & 15];
    }
    return text;
}
Bytes read_bytes(std::string_view text) {
    if (text.size() % 2 || text.size() > 128u * 1024 * 1024)
        throw std::invalid_argument("brush.invalid");
    Bytes data;
    data.reserve(text.size() / 2);
    while (!text.empty()) {
        unsigned v{};
        auto result = std::from_chars(text.data(), text.data() + 2, v, 16);
        if (result.ec != std::errc{} || result.ptr != text.data() + 2)
            throw std::invalid_argument("brush.invalid");
        data.push_back(static_cast<std::uint8_t>(v));
        text.remove_prefix(2);
    }
    return data;
}
Subtool read_slot(InputProfile& p, const Json& item, const StrokeOptions& opts) {
    auto id = item.at("id").get<std::string>();
    auto type = native_tool(item.at("tool").get<std::string>());
    if (!type || id.empty())
        throw std::invalid_argument("Invalid or duplicate subtool");
    auto settings = opts;
    settings.process = {};
    const auto& config = item.at("settings");
    if (*type == Tool::Pen || (*type == Tool::Eraser && item.value("process", std::string{}) != "direct/ink"))
        load_presets({{*type == Tool::Pen ? "PenTool" : "EraserTool", config}}, p, settings);
    else if (*type == Tool::Pencil)
        load_presets({{"PencilTool", config}}, p, settings);
    else if (*type == Tool::Brush) {
        settings.brush.width_mm = config.value("PenWidthMm", settings.brush.width_mm);
        settings.brush.width_px = config.value("PenWidthPx", settings.brush.width_px);
        settings.brush.pressure_on = config.value("PressureOn", int(settings.brush.pressure_on)) != 0;
    }
    auto route = item.value("process", std::string{});
    if (route.empty() && recipe(id))
        route = id;
    if (!route.empty()) {
        auto* desc = recipe(route);
        if (!desc || (desc->tool != *type && !(*type == Tool::Eraser && route == "direct/ink")))
            throw std::invalid_argument("Invalid subtool process");
        settings.process = read_process(*desc, config);
    } else if (*type >= Tool::Mix)
        throw std::invalid_argument("Missing subtool process");
    Subtool slot{id, item.at("title").get<std::string>(), *type, std::move(settings), route};
    if (auto box = item.find("toolbox"); box != item.end() && box->is_string())
        slot.toolbox = native_tool(box->get<std::string>());
    slot.shelf_group = item.value("shelfGroup", std::string{});
    if (auto unit = item.find("sizeMetric"); unit != item.end())
        slot.size_metric = unit->get<bool>();
    slot.size_locked = item.value("sizeLocked", false);
    if (auto quick = item.find("quick"); quick != item.end() && quick->is_object()) {
        for (auto prop = quick->begin(); prop != quick->end(); ++prop)
            if (prop->is_boolean())
                slot.quick.emplace(prop.key(), prop->get<bool>());
    }
    slot.registered_output = item.value("initialOutput", std::string{});
    if (!slot.registered_output.empty() && !allowed_output(slot, slot.registered()))
        throw std::invalid_argument("studioTools.incompatible");
    slot.registered_points = item.value("initialPoints", true);
    if (auto found = item.find("initialInput"); found != item.end()) {
        auto* desc = slot.registered();
        if (!desc)
            throw std::invalid_argument("studioTools.incompatible");
        slot.registered_input = read_process(*desc, {{"input", *found}}).input;
    }
    if (item.contains("routing")) {
        const auto& saved = item.at("routing");
        slot.material = saved.value("material", std::string{});
        slot.material_size = saved.value("brushSize", 0.);
        if (!std::isfinite(slot.material_size) || slot.material_size < 0 || (!slot.material.empty() && slot.owns_tip()))
            throw std::invalid_argument("studioTools.incompatible");
        if (!slot.material.empty()) {
            slot.options.ink_style.reset();
            slot.options.ink_title.clear();
        }
        auto* active = recipe(saved.at("output").get<std::string>());
        if (!allowed_output(slot, active))
            throw std::invalid_argument("studioTools.incompatible");
        slot.options.process = read_process(*active, saved.at("values"));
        if (active->id != slot.original()->id)
            slot.route = active->id;
        if (auto i = saved.find("profiles"); i != saved.end()) {
            if (!i->is_object())
                throw std::invalid_argument("studioTools.incompatible");
            for (auto it = i->begin(); it != i->end(); ++it) {
                auto* route = recipe(it.key());
                if (!allowed_output(slot, route) || route == active)
                    throw std::invalid_argument("studioTools.incompatible");
                slot.stored.emplace(it.key(), read_process(*route, it.value()));
            }
        }
    }
    auto& state = slot.options;
    // Older profiles stored one legacy range per tool. Import those
    // values once, then keep each copy and each routed output separate.
    state.joint = p.joint;
    state.smooth = p.smooth;
    if (auto it = item.find("corrections"); it != item.end()) {
        if (!it->is_object())
            throw std::invalid_argument("studioTools.incompatible");
        load_corrections(*it, state.joint, state.smooth, state);
    }
    if (line_correction(slot.target())) {
        const auto* desc = slot.output();
        auto input = state.process.input;
        if (!item.contains("routing") && !item.contains("corrections"))
            input = p.native_input(slot.target(), input, opts);
        if (!desc)
            throw std::invalid_argument("studioTools.incompatible");
        slot.configure(*desc, input);
    }
    return slot;
}
void restore_slots(InputProfile& p, const Json& source, const Json& defaults, StrokeOptions& opts) {
    const auto& items = source.contains("subtools") ? source.at("subtools") : defaults.at("subtools");
    if (!items.is_array())
        throw std::invalid_argument("Expected subtools");
    if (auto omitted = source.find("removedDefaults"); omitted != source.end()) {
        for (const auto& row : *omitted)
            if (row.is_string())
                p.removed_defaults.insert(row.get<std::string>());
    }
    for (const auto& item : items) {
        auto& slot = p.subtools.emplace_back(read_slot(p, item, opts));
        if (p.slot(slot.id) != &slot)
            throw std::invalid_argument("Duplicate subtool");
        if (slot.id == "native/join" && slot.title == "@layout.connect_lines")
            slot.title = "@shelf.classicJoin";
        p.removed_defaults.erase(slot.id);
        if (auto record = item.find("registered"); record != item.end()) {
            auto initial = read_slot(p, *record, opts);
            if (initial.tool != slot.tool || initial.recipe_id != slot.recipe_id)
                throw std::invalid_argument("studioTools.incompatible");
            initial.id = slot.id;
            slot.defaults = std::make_shared<const Subtool>(std::move(initial));
        }
        if (auto encoded = item.find("sut"); encoded != item.end() && !slot.owns_tip())
            slot.source = brush::sut::decode_source(read_bytes(encoded->get_ref<const std::string&>()));
        if (item.value("selected", false) || !p.selected.contains(slot.tool))
            p.selected[slot.tool] = slot.id;
    }
    // Join used to have only a family-wide preset. Add missing factory
    // entries without replacing the user's names, dynamics or shortcut IDs.
    if (source.contains("subtools")) {
        InputProfile factory;
        StrokeOptions initial;
        for (const auto& item : defaults.at("subtools")) {
            if (item.at("tool") != "JINT")
                continue;
            auto id = item.at("id").get<std::string>();
            if (p.slot(id) || p.removed_defaults.contains(id))
                continue;
            auto entry = read_slot(factory, item, initial);
            if (id == "native/join" && source.contains("presets") && source.at("presets").contains("JointLineTool"))
                p.init_correction(entry, Tool::Join, opts);
            if (item.value("selected", false) &&
                (!p.selected.contains(Tool::Join) || p.current(Tool::Join) == "native/join"))
                p.selected[Tool::Join] = id;
            p.selected.try_emplace(Tool::Join, id);
            p.subtools.push_back(std::move(entry));
        }
    }
    for (auto& desc : recipes()) {
        if (p.slot(desc.id) || p.removed_defaults.contains(desc.id))
            continue;
        auto settings = opts;
        settings.process = ProcessSettings::from(desc);
        if (desc.tool == Tool::Eraser) {
            settings.eraser.width_px = settings.process.diameter;
            settings.eraser.width_mm = settings.process.millimeters;
            settings.eraser.vector_eraser_type = int(settings.process.erase_method);
        }
        p.subtools.push_back(
            {std::string(desc.id), std::string(desc.title), desc.tool, std::move(settings), std::string(desc.id)});
        p.selected.try_emplace(desc.tool, desc.id);
    }
    // Keep a default slot for each navigation family before exposing the
    // alternate actions. Loading a profile must preserve its active choice.
    for (auto& desc : view_outputs()) {
        // Keep the compact hand ring in its familiar pan / zoom / rotate
        // order. Its additional actions are available through registration.
        if (desc.tool != Tool::Move && desc.tool != Tool::Text && desc.tool != Tool::Dropper)
            continue;
        if (p.slot(desc.id) || p.removed_defaults.contains(desc.id))
            continue;
        StrokeOptions settings;
        settings.process = ProcessSettings::from(desc);
        p.subtools.push_back(
            {std::string(desc.id), std::string(desc.title), desc.tool, std::move(settings), std::string(desc.id)});
        p.selected.try_emplace(desc.tool, desc.id);
    }
    for (auto& [_, id] : p.selected)
        p.project(id, opts);
}
Json slot_data(const Subtool& s) {
    auto& o = s.options;
    if (s.eraser_tip() || s.tool >= Tool::Mix || (s.original() && view_operation(s.original()->output))) {
        if (s.route.empty())
            return process_settings(o.process);
        const auto* base = s.original();
        auto it = s.stored.find(base->id);
        return process_settings(it != s.stored.end() ? it->second : ProcessSettings::from(*base));
    }
    if (s.tool == Tool::Pen) {
        const auto& v = o.pen;
        return {{"PenWidthPx", v.width_px},
                {"PenWidthMm", v.width_mm},
                {"PressureOn", int(v.pressure)},
                {"InOn", int(v.in_on)},
                {"OutOn", int(v.out_on)},
                {"InLengthMm", v.in_mm},
                {"OutLengthMm", v.out_mm},
                {"InLengthPx", v.in_px},
                {"OutLengthPx", v.out_px},
                {"SamplingOn", int(v.sampling)},
                {"SamplingLevel", v.sampling_level},
                {"MagnetOn", int(v.magnet)},
                {"MagnetPower", v.magnet_power},
                {"SharpenCorner", int(v.sharpen_corner)},
                {"DirectDraw", int(v.direct_draw)}};
    }
    if (s.tool == Tool::Eraser) {
        const auto& v = o.eraser;
        return {{"PenWidthPx", v.width_px},
                {"PenWidthMm", v.width_mm},
                {"PressureOn", int(v.pressure_on)},
                {"SyncViewScale", int(v.sync_view_scale)},
                {"VecEraserType", v.vector_eraser_type},
                {"Pattern", v.pattern_raw}};
    }
    if (s.tool == Tool::Pencil)
        return {{"PenWidthPx", o.pencil_px}, {"PenWidthMm", o.pencil_mm}};
    if (s.tool == Tool::Brush)
        return {{"PenWidthMm", o.brush.width_mm},
                {"PenWidthPx", o.brush.width_px},
                {"PressureOn", int(o.brush.pressure_on)}};
    return Json::object();
}
Json slot_record(const Subtool& s) {
    Json row = {{"id", s.id},
                {"title", s.title},
                {"process", s.recipe_id},
                {"tool", tool_code(s.tool)},

                {"settings", slot_data(s)}};
    if (s.toolbox)
        row["toolbox"] = tool_code(*s.toolbox);
    if (s.size_metric)
        row["sizeMetric"] = *s.size_metric;
    if (s.size_locked)
        row["sizeLocked"] = true;
    if (!s.shelf_group.empty())
        row["shelfGroup"] = s.shelf_group;
    if (!s.quick.empty())
        row["quick"] = s.quick;
    Json corrections;
    save_corrections(corrections, s.options.joint, s.options.smooth, s.options, &s);
    if (!corrections.empty())
        row["corrections"] = std::move(corrections);
    if (!s.registered_output.empty())
        row["initialOutput"] = s.registered_output;
    if (!s.registered_points)
        row["initialPoints"] = false;
    if (s.registered_input)
        row["initialInput"] = saved_form(*s.registered_input, s.registered());
    if (auto* output = s.output();
        output && (!s.route.empty() || !s.stored.empty() || s.options.process.parameters != ToolParameters{} ||
                   s.options.process.input != output->input || !s.options.process.point_input ||
                   s.options.process.intersect_layers || s.options.process.erase_scope != EraseScope::All ||
                   s.options.process.erase_through != (output->output == Output::EraseAll) ||
                   s.options.process.eraser_surface != EraserSurface{} || output->output == Output::SoftErase)) {
        auto& routing = row["routing"];
        routing = {{"output", output->id}, {"values", process_settings(s.options.process)}};
        if (!s.material.empty())
            routing["material"] = s.material;
        if (s.material_size > 0)
            routing["brushSize"] = s.material_size;
        for (const auto& [name, settings] : s.stored)
            routing["profiles"][name] = process_settings(settings);
    }
    return row;
}
}  // namespace
InputProfile InputProfile::read(const std::filesystem::path& file, StrokeOptions& options) {
    if (file.empty())
        return decode(std::string(default_input_json), options, false);
    const auto bytes = read_file(file);
    return decode({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, options);
}
InputProfile InputProfile::decode(std::string source, StrokeOptions& options, bool personal) {
    InputProfile p;
    auto opts = options;
    const auto defaults = exchange::parse(default_input_json);
    p.original = std::move(source);
    const auto j = exchange::parse(p.original);
    const bool complete = j.value("editableBindings", false);
    p.imported = j.value("personal", personal);
    p.command_alt = j.value("commandIsAlt", false);
    p.command_control = j.value("commandIsControl", false);
    p.ordinary_digits = j.value("ordinaryDigits", false);
    p.paging_enabled = j.value("pagingEnabled", false);
    if (auto units = j.find("nativeUnits"); units != j.end() && units->is_object())
        for (auto& [code, metric] : units->items())
            if (auto tool = native_tool(code))
                p.native_units[*tool] = metric.get<bool>();
    if (auto locks = j.find("nativeSizeLocks"); locks != j.end() && locks->is_array())
        for (const auto& code : *locks)
            if (code.is_string())
                if (auto tool = native_tool(code.get<std::string>()))
                    p.native_size_locks.insert(*tool);
    auto modifier = [&](const char* key, unsigned fallback) {
        auto n = j.contains(key) ? value(j.at(key)) : defaults.value(key, fallback);
        if (n != 0 && n != 1 && n != 2 && n != 4 && n != 32)
            throw std::invalid_argument("Invalid modifier button");
        return n;
    };
    p.clone_mask = modifier("copyViewModifier", p.command_alt ? 32u : 4u);
    p.float_mask = modifier("floatViewModifier", 2);
    p.select_mask = modifier("selectDrawingModifier", 1);
    p.rotate_mask = modifier("snapRotationModifier", 2);
    p.zoom_out_mask = modifier("zoomOutModifier", 4);
    p.shift_ink_mask = modifier("strokeAlternateModifier", 2);
    p.track_scroll_mask = modifier("scrollTracksModifier", 2);
    p.range_mask = modifier("extendSelectionModifier", 2);
    p.transform_frame_mask = modifier("transformFrameModifier", p.modifiers(ui::Alt));
#ifdef __APPLE__
    const auto primary = p.modifiers(ui::Command);
#else
    const auto primary = p.modifiers(ui::Control);
#endif
    p.transform_points_mask = modifier("transformPointsModifier", primary);
    p.transform_ring_mask = modifier("transformRingModifier", primary);
    auto read = [&](const Json& source, std::vector<Binding>& target) {
        if (!source.is_array())
            throw std::invalid_argument("Expected shortcut lists");
        for (const auto& entry : source) {
            Binding b{entry.at(0).get<std::string>(), value(entry.at(1))};
            if (entry.size() > 2)
                b.modifiers = value(entry.at(2));
            if (entry.size() > 3)
                b.scope = entry.at(3).get<std::string>();
            if (entry.size() > 4)
                b.subtool = entry.at(4).get<std::string>();
            target.push_back(std::move(b));
        }
    };
    read(j.at("commands"), p.menu);
    std::erase_if(p.menu, [](const Binding& b) {
        return b.name == "LIGHTTABLEPALETTE_HIDEALL" || b.name == "LIGHTTABLEPALETTE_SHOWALL";
    });
    read(j.at("tools"), p.tools);
    std::erase_if(p.tools, [](const auto& b) { return !native_tool(b.name) && !palette_binding(b.name); });
    if (personal && j.contains("cycleChoices")) {
        read(j.at("cycleChoices"), p.cycle_choices);
        std::erase_if(p.cycle_choices,
                      [&](const auto& b) { return !b.key || std::ranges::find(p.tools, b) == p.tools.end(); });
    }
    if (auto item = j.find("palette"); item != j.end()) {
        const auto& palette = *item;
        auto load = [&](auto& table, const char* key) {
            if (palette.contains(key))
                palette.at(key).get_to(table);
        };
        load(p.custom_classes, "classes");
        std::erase_if(p.custom_classes,
                      [](const auto& row) { return !row.first.starts_with("#class/") || row.second.empty(); });
        load(p.box_parent, "parent");
        std::erase_if(p.box_parent, [&](const auto& row) {
            return !toolbox_owner(row.first) ||
                   (row.second.starts_with("#class/") && !p.custom_classes.contains(row.second));
        });
        load(p.last_choice, "choice");
        if (palette.contains("symbols"))
            for (auto& [key, value] : palette.at("symbols").items()) {
                ToolSymbol style;
                style.icon = native_tool(value.value("icon", std::string{}));
                if (value.contains("background"))
                    style.background = value.at("background").get<unsigned>() & 0xffffff;
                if (style.icon || style.background)
                    p.tool_symbols.emplace(key, style);
            }
    }
    std::erase_if(p.tools,
                  [&](const auto& b) { return b.name.starts_with("#class/") && !p.custom_classes.contains(b.name); });
    if (auto item = j.find("shortcutView"); item != j.end()) {
        auto& view = p.shortcuts.emplace();
        view.category = std::min(item->value("category", 3u), 4u);
        view.name = item->value("name", std::string{});
        view.subtool = item->value("subtool", std::string{});
        view.scope = item->value("scope", std::string{});
        view.scroll = std::clamp(item->value("scroll", 0.f), 0.f, 1.e7f);
        view.expanded = item->value("expanded", std::set<std::string>{});
        view.collapsed = item->value("collapsed", std::set<std::string>{});
    }
    if (!complete) {
        const auto added = p.menu.size();
        read(defaults.at("workbench"), p.menu);
        for (auto& binding : std::span(p.menu).subspan(added)) {
            if (binding.name != "EDIT_PLUGIN_MANAGER")
                continue;
#ifdef RETAS_MOBILE
            binding.key = binding.modifiers = 0;
#else
#ifdef __APPLE__
            binding.modifiers = p.modifiers(ui::Command | ui::Shift);
#endif
            auto taken = [&](const Binding& other) {
                return &other != &binding && other.scope.empty() && other.key == binding.key &&
                       other.modifiers == binding.modifiers;
            };
            if (std::ranges::any_of(p.menu, taken) || std::ranges::any_of(p.tools, taken))
                binding.key = binding.modifiers = 0;
#endif
        }
        if (p.command_control)
            for (auto& b : p.menu)
                if (b.name == "STUDIO_SHORTCUTS")
                    b.modifiers = 7;
        auto extra = [&](const char* field, const char* name, std::vector<Binding>& dest) {
            auto k = j.value(field, 0u);
            dest.push_back({name, k & 255u, k >> 8});
        };
        extra("pagingChord", "STUDIO_TOGGLE_PAGING", p.menu);
        extra("modifierPanelChord", "STUDIO_MODIFIERS", p.menu);
        extra("lineSelectionChord", "LSEL", p.tools);
        if (personal) {
            for (auto& b : p.menu)
                if (b.name == "STUDIO_INSPECT") {
                    p.tools.push_back({"INSP", b.key, b.modifiers});
                    break;
                }
        }
        std::erase_if(p.menu, [](const auto& b) { return b.name == "STUDIO_INSPECT"; });
    }
    // Retain explicit unbindings while exposing commands added after a saved profile.
    for (auto name : {"LIGHTTABLEPALETTE_ALIGNMENT_MOVECENTER", "CEL_LAYER_DELETE", "CEL_PLANE_DELETE", "CEL_PLANE_NEW",
                      "CEL_LAYER_NEW", "FILE_NEW_CUTFOLDER", "FILE_CLOSE", "FILE_QUIT"})
        if (std::ranges::find(p.menu, name, &Binding::name) == p.menu.end())
            p.menu.push_back({name});
    if (complete)
        for (const auto& entry : defaults.at("workbench")) {
            auto name = entry.at(0).get<std::string>();
            if (name != "STUDIO_INSPECT" && std::ranges::find(p.menu, name, &Binding::name) == p.menu.end()) {
                Binding command{name};
                if (entry.size() > 3)
                    command.scope = entry.at(3).get<std::string>();
                if (name == "POPUP/HOVER_PICKER" || name == "STUDIO_REF_PREV" || name == "STUDIO_REF_NEXT" ||
                    name == "STUDIO_QUICK_DRAFT" || name == "STUDIO_LIGHT_TOGGLE") {
                    const unsigned key = value(entry.at(1)), mods = value(entry.at(2));
                    auto taken = [&](auto& b) { return b.key == key && b.modifiers == mods && b.scope.empty(); };
                    if (!std::ranges::any_of(p.tools, taken) && !std::ranges::any_of(p.menu, taken)) {
                        command.key = key;
                        command.modifiers = mods;
                    }
                }
                p.menu.push_back(std::move(command));
            }
        }
    // Earlier profiles have unassigned rows for both commands. Fill those
    // once from the resource, respecting other shortcuts and user overrides.
    if (complete && !j.value("compactViewBindings", false)) {
        for (const auto& entry : defaults.at("workbench")) {
            const auto name = entry.at(0).get<std::string>();
            if (name != "STUDIO_COMPACT" && name != "STUDIO_TOP_MENU")
                continue;
            auto dest = std::ranges::find(p.menu, name, &Binding::name);
            if (dest == p.menu.end() ||
                std::ranges::any_of(p.menu, [&](const auto& b) { return b.name == name && b.key; }))
                continue;
            const auto key = value(entry.at(1)), mods = value(entry.at(2));
            const std::string scope = entry.size() > 3 ? entry.at(3).get<std::string>() : "";
            dest->scope = scope;
            auto taken = [&](const Binding& b) {
                if (b.key != key || b.modifiers != mods || (!b.scope.empty() && b.scope != scope))
                    return false;
                return scope != "compact" || b.name != "STUDIO_FOCUS";
            };
            if (!std::ranges::any_of(p.menu, taken) && !std::ranges::any_of(p.tools, taken)) {
                dest->key = key;
                dest->modifiers = mods;
            }
        }
    }
    // Old profiles may have only the Command equivalents or an empty
    // target-paste placeholder. Leave custom chords and conflicts alone.
    if (complete && !j.value("planePasteBinding", false)) {
        for (unsigned mask : {1u, 3u}) {
            const std::string name = mask == 1 ? "EDIT_PASTE" : "EDIT_SELECTPASTE";
            auto dest = std::ranges::find(p.menu, name, &Binding::name);
            auto taken = [&](const Binding& b) { return b.key == 86 && b.modifiers == mask && b.scope.empty(); };
            if (dest == p.menu.end() || std::ranges::any_of(p.menu, taken) || std::ranges::any_of(p.tools, taken))
                continue;
            const auto command_mask = p.modifiers(ui::Command) | (mask & p.modifiers(ui::Shift));
            if (dest->key == 86 && dest->modifiers == command_mask && dest->scope.empty())
                p.menu.push_back({name, 86, mask});
            else if (mask == 3 &&
                     !std::ranges::any_of(p.menu, [&](const Binding& b) { return b.name == name && b.key; }))
                *dest = Binding{name, 86, mask};
        }
    }
    // Imported CrossOver maps Command to Alt. Add separately editable macOS
    // equivalents once. An explicit unbinding made in this version survives.
    if (!j.value("nativeMenuBindings", false)) {
        for (const auto& entry : defaults.at("commandEquivalents")) {
            auto name = entry.at(0).get<std::string>();
            auto key = value(entry.at(1)), mods = p.modifiers(ui::Command);
            auto has = [&](const Binding& b) { return b.key == key && b.modifiers == mods && b.scope.empty(); };
            if (std::ranges::any_of(p.menu, has) || std::ranges::any_of(p.tools, has))
                continue;
            auto b = std::ranges::find(p.menu, name, &Binding::name);
            if (b != p.menu.end() && !b->key) {
                b->key = key;
                b->modifiers = mods;
            } else if (!complete || (b != p.menu.end() && b->key == key && b->modifiers == 1))
                p.menu.push_back({name, key, mods});
        }
    }
    for (const auto& entry : defaults.at("pathBindings")) {
        auto name = entry.at(0).get<std::string>();
        if (std::ranges::none_of(p.menu, [&](const Binding& b) { return b.name == name && b.scope == "path"; }))
            p.menu.push_back({name, value(entry.at(1)), value(entry.at(2)), "path"});
    }
    for (const auto& entry : defaults.at("timelineBindings")) {
        auto name = entry.at(0).get<std::string>();
        if (std::ranges::none_of(p.menu, [&](const Binding& b) { return b.name == name && b.scope == "timeline"; }))
            p.menu.push_back({name, value(entry.at(1)), p.modifiers(ui::Alt), "timeline"});
    }
    // Import physical Option shortcuts separately from the CrossOver Alt mapping.
    for (const auto& entry : defaults.at("optionEquivalents")) {
        auto name = entry.at(0).get<std::string>();
        if (std::ranges::find(p.menu, name, &Binding::name) != p.menu.end())
            continue;
        auto key = value(entry.at(1)), mods = p.modifiers(ui::Alt);
        auto taken = [&](const Binding& b) { return b.key == key && b.modifiers == mods && b.scope.empty(); };
        if (std::ranges::any_of(p.menu, taken) || std::ranges::any_of(p.tools, taken))
            p.menu.push_back({name});
        else
            p.menu.push_back({name, key, mods});
    }
    if (!j.value("independentDeletionKeys", false)) {
        // Old profiles encoded Backspace as Delete. Retain their mapping and
        // permit separate bindings for the two physical keys from now on.
        for (const auto& row : defaults.at("selectionKeys")) {
            auto name = row.at(0).get<std::string>();
            auto key = value(row.at(1)), mods = row.at(2) == "command" ? p.modifiers(ui::Command) : 0u;
            auto chord = [&](const Binding& b) { return b.key == key && b.modifiers == mods && b.scope.empty(); };
            if (!std::ranges::any_of(p.menu, chord) && !std::ranges::any_of(p.tools, chord))
                p.menu.push_back({name, key, mods});
        }
    }
    const auto& actions = j.contains("actions") ? j.at("actions") : defaults.at("actions");
    for (auto& entry : actions) {
        AutoAction a{entry.at("id").get<std::string>(), entry.at("title").get<std::string>(),
                     entry.at("steps").get<std::vector<std::string>>()};
        if (!a.id.starts_with("AUTO_") || a.title.empty() ||
            std::ranges::find(p.actions, a.id, &AutoAction::id) != p.actions.end())
            throw std::invalid_argument("Invalid automatic action");
        if (std::ranges::find(p.menu, a.id, &Binding::name) == p.menu.end())
            p.menu.push_back({a.id});
        p.actions.push_back(std::move(a));
    }
    for (auto& t : panel_types()) {
        if (t.kind == Panel::Commands)
            continue;
        auto code = "POPUP/" + std::string(t.key);
        if (std::ranges::find(p.menu, code, &Binding::name) == p.menu.end())
            p.menu.push_back({code});
    }
    if (j.contains("modifierManager")) {
        const auto& block = j.at("modifierManager");
        p.flags = value(block.at("flags"));
        for (auto& r : block.at("rules")) {
            ModifierRule rule{value(r.at(0)), value(r.at(1)), value(r.at(2)), value(r.at(3))};
            if (r.size() > 4)
                rule.subtool = r.at(4).get<std::string>();
            if (r.size() > 5)
                rule.target = r.at(5).get<std::string>();
            if (!rule.mask || rule.mask >= 64 || rule.mask == 16)
                throw std::invalid_argument("Invalid modifier mask");
            p.rules.push_back(std::move(rule));
        }
    }
    if (auto it = j.find("selectionTools"); it != j.end()) {
        auto& t = *it;
        p.wand.create_type = std::clamp(t.value("combine", 0), 0, 3);
        p.wand.color_margin = std::clamp(t.value("tolerance", 0), 0, 255);
        p.wand.close_gap_on = t.value("gap", false);
        p.wand.close_gap_px = std::max(0, t.value("gapPx", p.wand.close_gap_px));
        p.wand.close_gap_mm = std::max(0., t.value("gapMm", p.wand.close_gap_mm));
        p.trace.width_px = std::max(1, t.value("tracePx", p.trace.width_px));
        p.trace.width_mm = std::max(.01, t.value("traceMm", p.trace.width_mm));
        p.trace.pressure_on = t.value("tracePressure", false);
        p.dust.range.pen_width_px = std::max(1, t.value("brushPx", p.dust.range.pen_width_px));
        p.dust.range.pen_width_mm = std::max(.01, t.value("brushMm", p.dust.range.pen_width_mm));
        p.dust.dust_type = std::clamp(t.value("dustMode", 0), 0, 2);
        p.dust.size_px = std::max(1, t.value("dustPx", p.dust.size_px));
        p.dust.size_mm = std::max(.01, t.value("dustMm", p.dust.size_mm));
        p.transform_mode = std::clamp(t.value("transform", 4), 0, 4);
        if (!p.transform_mode && !t.value("transformBox", false))
            p.transform_mode = 4;
        p.vertical_guide = t.value("vertical", false);
    }
    // Earlier factory profiles bound plain Space twice. Only retire the
    // inherited global duplicate, leaving imported shortcuts and explicitly
    // edited bindings alone.
    if (!p.imported && !j.value("scopedPlayback", false) &&
        p.command(ui::Key::Space, 0, "motion") == "STUDIO_PLAY_PAUSE") {
        for (auto& b : p.menu)
            if (b.name == "SCORE_MOTIONCHECK" && b.scope.empty() && b.key == native_key(ui::Key::Space) && !b.modifiers)
                b.key = 0;
    }
    if (j.contains("presets"))
        load_presets(j.at("presets"), p, opts);
    restore_slots(p, j, defaults, opts);
    for (auto& r : p.rules) {
        if (!r.subtool.empty() && (!p.slot(r.subtool) || tool_tag(p.slot(r.subtool)->tool) != r.tool))
            throw std::invalid_argument("Unknown source subtool");
        if (!r.target.empty() && (!p.slot(r.target) || tool_tag(p.slot(r.target)->tool) != r.action))
            throw std::invalid_argument("Unknown target subtool");
    }
    for (auto& [tool, code] : tool_codes)
        if (std::ranges::none_of(p.tools, [&](auto& b) { return b.name == code && b.subtool.empty(); }))
            p.tools.push_back({std::string(code)});
    for (auto& s : p.subtools)
        if (std::ranges::none_of(p.tools, [&](auto& b) { return b.subtool == s.id; }))
            p.tools.push_back({tool_code(s.tool), 0, 0, {}, s.id});
    for (auto& b : p.tools)
        if (!b.subtool.empty() && (!p.slot(b.subtool) || tool_code(p.slot(b.subtool)->tool) != b.name))
            throw std::invalid_argument("Unknown shortcut destination");
    options = std::move(opts);
    return p;
}
ShortcutImport InputProfile::import_stylos(std::span<const std::uint8_t> data, bool command_for_control,
                                           bool preview_conflicts) {
    Reader header(data, Endian::Little);
    if (header.u32() != 0x43524143 || (header.u16() >> 8) > 1 || header.section().u32() != 0x53544c53)
        throw std::invalid_argument("keys.bad_rac");
    // Stylos stores command names, including actions that have no numeric
    // PaintMan registry id. Resolve them directly against this application's
    // menu. Never substitute an unknown action or an auto-action from a file.
    ShortcutImport result;
    std::vector<Binding> commands, groups;
    auto command_table = header.section();
    auto count = command_table.i32();
    command_table.require_count(count, 10);
    for (int i = 0; i < count; ++i) {
        auto row = command_table.section();
        const auto text = row.string();
        std::string name(text.begin(), text.end());
        auto key = row.u16();
        const auto source = row.u16();
        const auto known = std::ranges::any_of(menu, [&](const Binding& b) {
            return b.name == name && b.scope.empty() && !b.name.starts_with("AUTO_") && !b.name.starts_with("STUDIO_");
        });
        if (!known || (source & ~7u)) {
            ++result.unavailable;
            continue;
        }
        if (key >= 'a' && key <= 'z')
            key -= ('a' - 'A');
        unsigned flags = source & 2u;
        if (source & 1)
            flags |= modifiers(command_for_control ? ui::Command : ui::Control);
        if (source & 4)
            flags |= modifiers(ui::Alt);
        commands.push_back({std::move(name), key, flags});
    }
    auto tool_table = header.section();
    auto total = tool_table.i32();
    tool_table.require_count(total, 9);
    for (int i = 0; i < total; ++i) {
        auto row = tool_table.section();
        auto tool = native_tool(row.u32());
        auto key = row.u8();
        if (!tool) {
            ++result.unavailable;
            continue;
        }
        if (key >= 'a' && key <= 'z')
            key -= ('a' - 'A');
        groups.push_back({tool_code(*tool), key});
    }
    auto next = *this;
    auto replace = [&](const auto& imported, auto& dest, auto& count) {
        std::set<std::string> refreshed;
        for (const auto& row : imported) {
            auto conflict = [&](const Binding& old) {
                if (!row.key || !old.scope.empty() || old.key != row.key || old.modifiers != row.modifiers)
                    return false;
                // Preserve direct subtool bindings and unrelated STAR shortcuts.
                if (!old.subtool.empty())
                    return true;
                auto owns = [&](const auto& b) { return old.name == b.name; };
                return std::ranges::none_of(commands, owns) && std::ranges::none_of(groups, owns);
            };
            if (!preview_conflicts &&
                (std::ranges::any_of(next.menu, conflict) || std::ranges::any_of(next.tools, conflict))) {
                ++result.conflicts;
                continue;
            }
            if (refreshed.insert(row.name).second) {
                std::erase_if(dest,
                              [&](auto& b) { return b.name == row.name && b.scope.empty() && b.subtool.empty(); });
            }
            if (std::ranges::find(dest, row) == dest.end()) {
                dest.push_back(row);
                ++count;
            }
        }
    };
    replace(commands, next.menu, result.commands);
    replace(groups, next.tools, result.tools);
    next.imported = true;
    *this = std::move(next);
    return result;
}
std::string InputProfile::encoded(const StrokeOptions& options) const {
    auto p = *this;
    p.store_tools(options);
    auto j = exchange::parse(original);
    j["compactViewBindings"] = true;
    j["planePasteBinding"] = true;
    j["scopedPlayback"] = true;
    j["independentDeletionKeys"] = true;
    j["nativeMenuBindings"] = true;
    j["editableBindings"] = true;
    j["personal"] = imported;
    j["commandIsAlt"] = command_alt;
    j["commandIsControl"] = command_control;
    j["ordinaryDigits"] = ordinary_digits;
    j["pagingEnabled"] = paging_enabled;
    j.erase("nativeUnits");
    for (auto [tool, metric] : native_units)
        j["nativeUnits"][tool_code(tool)] = metric;
    j.erase("nativeSizeLocks");
    for (auto tool : native_size_locks)
        j["nativeSizeLocks"].push_back(tool_code(tool));
    j["copyViewModifier"] = clone_mask;
    j["floatViewModifier"] = float_mask;
    j["selectionTools"] = {{"combine", wand.create_type},
                           {"tolerance", wand.color_margin},
                           {"gap", bool(wand.close_gap_on)},
                           {"gapPx", wand.close_gap_px},
                           {"gapMm", wand.close_gap_mm},
                           {"tracePx", trace.width_px},
                           {"traceMm", trace.width_mm},
                           {"tracePressure", bool(trace.pressure_on)},
                           {"brushPx", dust.range.pen_width_px},
                           {"brushMm", dust.range.pen_width_mm},
                           {"dustMode", dust.dust_type},
                           {"dustPx", dust.size_px},
                           {"dustMm", dust.size_mm},
                           {"transform", transform_mode},
                           {"transformBox", true},
                           {"vertical", vertical_guide}};
    j["selectDrawingModifier"] = select_mask;
    j["snapRotationModifier"] = rotate_mask;
    j["zoomOutModifier"] = zoom_out_mask;
    j["strokeAlternateModifier"] = shift_ink_mask;
    j["scrollTracksModifier"] = track_scroll_mask;
    j["extendSelectionModifier"] = range_mask;
    j["transformFrameModifier"] = transform_frame_mask;
    j["transformPointsModifier"] = transform_points_mask;
    j["transformRingModifier"] = transform_ring_mask;
    for (auto field : {"pagingChord", "modifierPanelChord", "lineSelectionChord", "workbench"})
        j.erase(field);
    auto put = [&](const char* name, const std::vector<Binding>& list) {
        auto& data = j[name];
        data = Json::array();
        for (auto& b : list)
            data.push_back({b.name, b.key, b.modifiers, b.scope, b.subtool});
    };
    put("commands", menu);
    put("tools", tools);
    auto choices = cycle_choices;
    std::erase_if(choices, [&](const auto& b) { return std::ranges::find(tools, b) == tools.end(); });
    if (choices.empty())
        j.erase("cycleChoices");
    else
        put("cycleChoices", choices);
    auto& palette = j["palette"] = Json::object();
    palette["classes"] = custom_classes;
    palette["parent"] = box_parent;
    palette["choice"] = last_choice;
    auto& symbols = palette["symbols"] = Json::object();
    for (const auto& [id, style] : tool_symbols) {
        if (style.icon)
            symbols[id]["icon"] = tool_code(*style.icon);
        if (style.background)
            symbols[id]["background"] = *style.background;
    }
    if (shortcuts)
        j["shortcutView"] = {{"category", shortcuts->category},  {"name", shortcuts->name},
                             {"subtool", shortcuts->subtool},    {"scope", shortcuts->scope},
                             {"scroll", shortcuts->scroll},      {"expanded", shortcuts->expanded},
                             {"collapsed", shortcuts->collapsed}};
    else
        j.erase("shortcutView");
    j["actions"] = Json::array();
    for (auto& action : actions)
        j["actions"].push_back({{"id", action.id}, {"title", action.title}, {"steps", action.steps}});
    auto& block = j["modifierManager"];
    block["flags"] = flags;
    auto& list = block["rules"];
    list = Json::array();
    for (auto& r : rules)
        list.push_back({r.tool, r.layer, r.mask, r.action, r.subtool, r.target});
    auto& presets = j["presets"];
    auto size = [&](const char* key, int px, double mm) {
        presets[key]["PenWidthPx"] = px;
        presets[key]["PenWidthMm"] = mm;
    };
    size("PencilTool", options.pencil_px, options.pencil_mm);
    size("LineTool", line.pen_width_px, line.pen_width_mm);
    save_corrections(presets, joint, smooth, options);
    if (!p.removed_defaults.empty())
        j["removedDefaults"] = p.removed_defaults;
    else
        j.erase("removedDefaults");
    auto& slots = j["subtools"];
    slots = Json::array();
    for (auto& s : p.subtools) {
        auto& row = slots.emplace_back(slot_record(s));
        row["selected"] = p.current(s.tool) == s.id;
        if (s.source && !s.owns_tip())
            row["sut"] = saved_bytes(s.source->records);
        if (s.defaults)
            row["registered"] = slot_record(*s.defaults);
    }
    return j.dump(2) + "\n";
}
void InputProfile::save(const std::filesystem::path& file, const StrokeOptions& options) const {
    if (file.empty())
        throw std::invalid_argument(tr("input.no_input_settings_directory"));
    auto bytes = encoded(options);
    if (file.has_parent_path())
        std::filesystem::create_directories(file.parent_path());
    write_file_atomic(file, {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()});
}
std::string tool_code(Tool t) {
    for (auto& [tool, code] : tool_codes)
        if (t == tool)
            return std::string(code);
    return {};
}
std::optional<Tool> native_tool(std::string_view code) {
    return native_tool(tag(code));
}
std::string_view InputProfile::current(Tool tool) const {
    auto it = selected.find(tool);
    return it == selected.end() ? std::string_view{} : it->second;
}
const Subtool* InputProfile::slot(std::string_view id) const {
    auto it = std::ranges::find(subtools, id, &Subtool::id);
    return it == subtools.end() ? nullptr : &*it;
}
Subtool* InputProfile::edit_slot(std::string_view id) {
    auto it = std::ranges::find(subtools, id, &Subtool::id);
    return it == subtools.end() ? nullptr : &*it;
}
Form InputProfile::native_input(Tool t, Form fallback, const StrokeOptions& o) const {
    const auto index = t == Tool::Width    ? o.width.range.pen_type
                       : t == Tool::Join   ? joint.range.pen_type
                       : t == Tool::Smooth ? smooth.pen_type
                                           : -1;
    return index >= 0 && unsigned(index) < correction_forms.size() ? correction_forms[index] : fallback;
}
void InputProfile::init_correction(Subtool& slot, Tool target, const StrokeOptions& live) const {
    auto& values = slot.options;
    if (target == Tool::Width)
        values.width = live.width;
    if (target == Tool::Push)
        values.push = live.push;
    if (target == Tool::Join) {
        values.joint = joint;
        values.join_controls = live.join_controls;
    }
    if (target == Tool::Smooth)
        values.smooth = smooth;
}
Subtool* InputProfile::ensure_slot(Tool group, const StrokeOptions& o) {
    if (auto* found = edit_slot(current(group)))
        return found;
    const auto* desc = native_output(group);
    if (!desc || group == Tool::Ink)
        return nullptr;
    auto id = std::string(desc->id);
    removed_defaults.erase(id);
    if (slot(id))
        throw std::invalid_argument("studioTools.incompatible");
    StrokeOptions base;
    base.brush = o.brush;
    base.pen = o.pen;
    base.pencil_px = o.pencil_px;
    base.pencil_mm = o.pencil_mm;
    base.eraser = o.eraser;
    base.process = ProcessSettings::from(*desc);
    base.process.input = native_input(group, desc->input, o);
    subtools.push_back({id, std::string(desc->title), group, std::move(base), id});
    init_correction(subtools.back(), group, o);
    subtools.back().size_metric = size_unit(group);
    subtools.back().size_locked = native_size_locks.erase(group) != 0;
    tools.push_back({tool_code(group), 0, 0, {}, id});
    selected[group] = std::move(id);
    return &subtools.back();
}
std::string InputProfile::duplicate_tool(std::string_view source, std::string title) {
    auto original = slot(source);
    if (!original || !original->original() || title.empty())
        throw std::invalid_argument("Invalid subtool copy");
    // The copy keeps its shortcut family, but Reset must recall the
    // combination it was registered with, including a different output.
    auto clone = *original;
    clone.title = std::move(title);
    return append_copy(std::move(clone));
}
std::string InputProfile::append_copy(Subtool clone) {
    if (!clone.original() || !clone.output() || clone.title.empty())
        throw std::invalid_argument("studioTools.incompatible");
    for (std::size_t n = 1;; ++n) {
        auto candidate = std::string(clone.original()->id) + "/" + std::to_string(n);
        if (!slot(candidate)) {
            clone.id = std::move(candidate);
            break;
        }
    }
    clone.registered_output = clone.route;
    clone.registered_input = clone.options.process.input;
    clone.registered_points = clone.options.process.point_input;
    const auto id = clone.id;
    tools.push_back({tool_code(clone.tool), 0, 0, {}, id});
    subtools.push_back(std::move(clone));
    return id;
}
bool InputProfile::remove_subtool(std::string_view value) {
    auto* item = slot(value);
    if (!item)
        return false;
    const std::string id(value);  // value may point into the element being removed.
    if (std::ranges::any_of(subtools, [&](auto& other) { return other.uses_material(id); }))
        return false;
    for (auto& action : actions)
        if (std::ranges::find(action.steps, "BRUSH/" + id) != action.steps.end())
            return false;
    auto type = item->tool;
    const bool active = current(type) == id;
    if (recipe(id) || id == "native/join/smart")
        removed_defaults.insert(id);
    std::erase_if(tools, [&](auto& b) { return b.subtool == id; });
    std::erase_if(rules, [&](auto& r) { return r.subtool == id || r.target == id; });
    std::erase_if(subtools, [&](auto& other) { return other.id == id; });
    if (active) {
        selected.erase(type);
        auto fallback = std::ranges::find(subtools, type, &Subtool::tool);
        if (fallback != subtools.end())
            selected.emplace(type, fallback->id);
    }
    return true;
}
void ToolSize::set(double v) const {
    if (locked || !std::isfinite(v))
        return;
    v = std::clamp(std::round(v / step()) * step(), step(), maximum());
    if (metric)
        *millimeters = v;
    else
        *pixels = int(v);
}
std::string ToolSize::text() const {
    if (!metric)
        return std::to_string(*pixels) + " px";
    char text[64];
    std::snprintf(text, sizeof(text), step_mm < .1 ? "%.2f mm" : "%.1f mm", *millimeters);
    return text;
}
static ToolSize size_binding(Tool tool, StrokeOptions& o, InputProfile& profile, bool metric) {
    if (auto* source = profile.edit_slot(profile.current(o.tool));
        source && line_correction(source->target()) && (tool == source->target() || tool == o.tool)) {
        auto& state = source->options;
        switch (source->target()) {
        case Tool::Join:
            return {&state.joint.range.pen_width_px, &state.joint.range.pen_width_mm, metric, 4096, 512};
        case Tool::Width:
            return {&state.width.range.pen_width_px, &state.width.range.pen_width_mm, metric, 4096, 512};
        case Tool::Smooth:
            return {&state.smooth.pen_width_px, &state.smooth.pen_width_mm, metric, 4096, 512};
        case Tool::Push:
            return {&state.push.area_px, &state.push.area_mm, metric, 2048, 260};
        default:
            break;
        }
    }
    if (auto* slot = profile.routed(o.tool, tool)) {
        auto t = slot->target();
        auto& p = slot->options.process;
        if (t == Tool::Ink || (p.input != Form::Brush && !follows_trace(t) && t != Tool::Figure && t != Tool::Effects &&
                               t != Tool::Comic))
            return {};
        return {&p.diameter, &p.millimeters, metric, 2048, 260};
    }
    if (tool >= Tool::Mix) {
        if (auto s = profile.edit_slot(profile.current(tool));
            s && (s->options.process.input == Form::Brush || follows_trace(tool))) {
            auto& p = s->options.process;
            return {&p.diameter, &p.millimeters, metric, 2048, 260};
        }
        return {};
    }

    switch (tool) {
    case Tool::Pen:
        return {&o.pen.width_px, &o.pen.width_mm, metric, 100, 10, .01};
    case Tool::Eraser:
        return {&o.eraser.width_px, &o.eraser.width_mm, metric};
    case Tool::Brush:
        return {&o.brush.width_px, &o.brush.width_mm, metric};
    case Tool::Pencil:
        return {&o.pencil_px, &o.pencil_mm, metric, 200, 20, .01};
    case Tool::Trace:
        return {&profile.trace.width_px, &profile.trace.width_mm, metric};
    case Tool::Dust:
        return {&profile.dust.range.pen_width_px, &profile.dust.range.pen_width_mm, metric};
    case Tool::Join:
        return {&profile.joint.range.pen_width_px, &profile.joint.range.pen_width_mm, metric};
    case Tool::Smooth:
        return {&profile.smooth.pen_width_px, &profile.smooth.pen_width_mm, metric};
    case Tool::Width:
        return {&o.width.range.pen_width_px, &o.width.range.pen_width_mm, metric};
    case Tool::Push:
        return {&o.push.area_px, &o.push.area_mm, metric, 100, 10};
    case Tool::Line:
    case Tool::Curve:
    case Tool::Shape:
    case Tool::Polyline:
        return {&profile.line.pen_width_px, &profile.line.pen_width_mm, metric};
    default:
        return {};
    }
}
ToolSize tool_size(Tool tool, StrokeOptions& o, InputProfile& profile) {
    const auto group = tool == profile.target(o.tool) ? o.tool : tool;
    auto size = size_binding(tool, o, profile, profile.size_unit(group).value_or(o.physical_width));
    size.locked = profile.size_locked(group);
    return size;
}
bool InputProfile::size_locked(Tool group, std::string_view id) const {
    if (auto* item = slot(id.empty() ? current(group) : id))
        return item->size_locked;
    return native_size_locks.contains(group);
}
void InputProfile::set_size_locked(Tool group, bool locked, std::string_view id) {
    if (auto* item = edit_slot(id.empty() ? current(group) : id)) {
        item->size_locked = locked;
        // A tool that borrows an ink tip can otherwise resize when its source changes.
        if (locked && !item->owns_tip() && !item->material.empty() && item->options.ink_style)
            item->material_size = item->options.ink_style->size;
    } else if (id.empty()) {
        if (locked)
            native_size_locks.insert(group);
        else
            native_size_locks.erase(group);
    }
}
void InputProfile::add_brush(const brush::Preset& item, StrokeOptions& options) {
    if (!item.style || item.id.empty() || item.title.empty())
        throw std::invalid_argument("brush.no_preset");
    auto it = std::ranges::find(subtools, item.id, &Subtool::id);
    if (it != subtools.end() && !it->owns_tip())
        throw std::invalid_argument("brush.duplicate");
    if (it == subtools.end()) {
        auto family = item.eraser_tool ? Tool::Eraser : Tool::Ink;
        subtools.push_back({item.id, item.title, family, {}, item.eraser_tool ? "direct/ink" : ""});
        it = std::prev(subtools.end());
        it->options.process = ProcessSettings::from(*direct_output(Tool::Ink));
        if (item.initial_input != Form::Brush) {
            it->configure(*direct_output(Tool::Ink), item.initial_input);
            it->registered_input = item.initial_input;
        }
        tools.push_back({tool_code(family), 0, 0, {}, item.id});
    }
    it->title = item.title;
    if (item.source)
        it->source = item.source;
    if (item.initial_style)
        it->initial_style = item.initial_style;
    it->options.ink_style = item.style;
    it->options.ink_title = item.title;
    for (auto& slot : subtools)
        if (slot.material == item.id)
            slot.bind_material(*it);
    selected.try_emplace(it->tool, item.id);
    if (current(it->tool) == item.id)
        project(item.id, options);
}
void InputProfile::store_tools(const StrokeOptions& o) {
    for (auto& s : subtools)
        if (current(s.tool) == s.id) {
            if (s.tool == Tool::Ink && s.target() == Tool::Ink && o.ink_style) {
                s.options.ink_style = o.ink_style;
                s.options.ink_title = s.title;
            }
            if (s.tool == Tool::Pen)
                s.options.pen = o.pen;
            if (s.tool == Tool::Pencil) {
                s.options.pencil_px = o.pencil_px;
                s.options.pencil_mm = o.pencil_mm;
            }
            if (s.tool == Tool::Eraser && !s.eraser_tip())
                s.options.eraser = o.eraser;
            if (s.tool == Tool::Brush)
                s.options.brush = o.brush;
        }
}
void InputProfile::project(std::string_view id, StrokeOptions& dest) const {
    if (id.empty())
        return;
    const auto* s = slot(id);
    if (!s)
        throw std::invalid_argument(tr("input.unknown_sub_tool"));
    if (s->output())
        dest.process = s->options.process;
    if (s->tool == Tool::Ink && s->target() == Tool::Ink) {
        dest.ink_style = s->options.ink_style;
        dest.ink_title = s->title;
    }
    if (s->tool == Tool::Pen) {
        auto platform = dest.pen.input_platform;
        dest.pen = s->options.pen;
        dest.pen.input_platform = platform;
    }
    if (s->tool == Tool::Eraser && !s->eraser_tip())
        dest.eraser = s->options.eraser;
    if (s->tool == Tool::Brush)
        dest.brush = s->options.brush;
    if (s->tool == Tool::Pencil) {
        dest.pencil_px = s->options.pencil_px;
        dest.pencil_mm = s->options.pencil_mm;
    }
}
std::optional<bool> InputProfile::size_unit(Tool group, std::string_view id) const {
    if (auto* item = slot(id.empty() ? current(group) : id))
        return item->size_metric;
    if (auto unit = native_units.find(group); unit != native_units.end())
        return unit->second;
    return {};
}
void InputProfile::contact(std::string_view id, StrokeOptions& dest, std::optional<Tool> fallback) const {
    dest.physical_width = size_unit(fallback.value_or(dest.tool), id).value_or(dest.physical_width);
    if (id.empty())
        return;
    const auto* tool = slot(id);
    if (!tool)
        throw std::invalid_argument("input.unknown_sub_tool");
    if (tool->eraser_tip() && tool->route.empty()) {
        dest.process = tool->options.process;
        dest.ink_style = tool->options.ink_style;
        dest.ink_title = tool->title;
        return;
    }
    if (tool->route.empty() && id == current(tool->tool) &&
        (tool->tool == Tool::Pen || tool->tool == Tool::Eraser || tool->tool == Tool::Brush ||
         tool->tool == Tool::Pencil)) {
        // Native controls edit the live options. The saved copy is updated
        // only on a preset change or save, including for shape gestures.
        dest.process = tool->options.process;
        return;
    }
    // Temporary modifier targets must use the named correction, without
    // changing the source pen or the most recent correction in another group.
    if (line_correction(tool->target())) {
        dest.process = tool->options.process;
        dest.width = tool->options.width;
        dest.joint = tool->options.joint;
        dest.join_controls = tool->options.join_controls;
        dest.smooth = tool->options.smooth;
        dest.push = tool->options.push;
        return;
    }
    project(id, dest);
    if (tool->route.empty())
        return;
    const auto& style = tool->options.process;
    auto width = [&](auto& binding) {
        binding.width_px = style.diameter;
        binding.width_mm = style.millimeters;
    };
    // A routed output owns its native width and pressure options. Do not
    // overwrite the settings of whichever pen or eraser is selected elsewhere.
    switch (tool->target()) {
    case Tool::Pen:
        width(dest.pen);
        dest.pen.pressure = style.pressure;
        break;
    case Tool::Pencil:
        dest.pencil_px = style.diameter;
        dest.pencil_mm = style.millimeters;
        break;
    case Tool::Brush:
        width(dest.brush);
        dest.brush.pressure_on = style.pressure;
        break;
    case Tool::Eraser:
        width(dest.eraser);
        dest.eraser.pressure_on = style.pressure;
        dest.eraser.vector_eraser_type = int(style.erase_method);
        dest.eraser.sync_view_scale = false;
        break;
    case Tool::Ink: {
        auto* tip = tool->material.empty() ? slot(current(Tool::Ink)) : tool;
        dest.ink_style = tip ? tip->options.ink_style : nullptr;
        dest.ink_title = tip ? tip->options.ink_title : std::string{};
        break;
    }
    default:
        break;
    }
}
void InputProfile::select(std::string_view id, StrokeOptions& o) {
    const auto* s = slot(id);
    if (!s)
        throw std::invalid_argument(tr("input.unknown_sub_tool"));
    store_tools(o);
    project(id, o);
    selected[s->tool] = s->id;
}
unsigned tool_tag(Tool t) {
    for (auto [tool, code] : tool_codes)
        if (t == tool)
            return tag(code);
    return 0;
}
std::optional<Tool> native_tool(unsigned t) {
    for (auto [tool, code] : tool_codes)
        if (t == tag(code))
            return tool;
    return {};
}
unsigned native_key(ui::Key key) {
    using ui::Key;
    if (key >= Key::F1 && key <= Key::F12)
        return fn[int(key) - int(Key::F1)];
    if (key == Key::Backspace)
        return 8;
    if (key == Key::Delete)
        return 0x900;
    if (key == Key::Left)
        return 0x400;
    if (key == Key::Right)
        return 0x500;
    if (key == Key(','))
        return '<';
    if (key == Key('.'))
        return '>';
    return unsigned(key);
}
unsigned InputProfile::selection_mode(Tool output, unsigned base, unsigned action) const {
    if (!selection_output(output) || !selection_effect(action))
        return base;
    if (action != SelectToggle)
        return action - SelectReplace;
    return base == unsigned(SelectionCombine::Subtract) ? unsigned(SelectionCombine::Add)
                                                        : unsigned(SelectionCombine::Subtract);
}
unsigned InputProfile::modifiers(unsigned f) const {
    unsigned result = 0;
    if (f & ui::Shift)
        result |= 2;
    if (f & ui::Control)
        result |= 1;
    if (f & ui::Command)
        result |= command_alt ? 4u : command_control ? 1u : 32u;
    if (f & ui::Alt)
        result |= command_alt ? 32u : 4u;
    return result;
}
std::string_view InputProfile::command(ui::Key key, unsigned flags, std::string_view scope) const {
    const auto k = native_key(key), mod = modifiers(flags);
    if (k)
        for (auto& b : menu)
            if (b.key == k && b.modifiers == mod && b.scope == scope)
                return b.name;
    return {};
}
std::vector<Binding> InputProfile::match_tools(ui::Key key, unsigned flags) const {
    std::vector<Binding> result;
    if (key != ui::Key::None)
        for (auto& b : tools)
            if (b.key == native_key(key) && b.modifiers == modifiers(flags))
                result.push_back(b);
    return result;
}
bool InputProfile::palette_shortcut(const Binding& b) const {
    return b.subtool.empty() && (palette_binding(b.name) || !box_parent.empty() || native_tool(b.name) == Tool::Pen);
}
bool InputProfile::remember_tool(Tool tool, const std::string& family, const std::string& box,
                                 const std::string& choice) {
    auto& in_family = last_choice[family];
    auto& in_box = last_choice[box];
    const bool preset_changed = in_family != choice || in_box != choice;
    in_family = in_box = choice;
    const auto slot = current(tool);
    bool changed = false;
    for (const auto& b : tools) {
        if (!b.key)
            continue;
        if (palette_shortcut(b)) {
            if (b.name != family && b.name != box && native_tool(b.name) != tool)
                continue;
        } else if (native_tool(b.name) != tool || (!b.subtool.empty() && b.subtool != slot))
            continue;
        auto chord = [&](const Binding& member) {
            return member.key == b.key && member.modifiers == b.modifiers && member.scope == b.scope;
        };
        if (!std::ranges::any_of(tools, [&](const auto& other) { return chord(other) && other != b; }))
            continue;
        // A palette entry can resolve to a named preset on the same chord.
        // Prefer the exact binding regardless of the configured order.
        if (b.subtool.empty() && !slot.empty() && std::ranges::any_of(tools, [&](const Binding& other) {
                return chord(other) && other.subtool == slot && native_tool(other.name) == tool;
            }))
            continue;
        auto last = std::ranges::find_if(cycle_choices, chord);
        if (last == cycle_choices.end())
            cycle_choices.push_back(b);
        else if (*last != b)
            *last = b;
        else if (!b.subtool.empty() || !preset_changed)
            continue;
        changed = true;
    }
    return changed;
}
void InputProfile::inherit(unsigned t, unsigned l, unsigned mask, std::string_view s) {
    std::erase_if(rules,
                  [&](const auto& r) { return r.tool == t && r.layer == l && r.mask == mask && r.subtool == s; });
}
void InputProfile::assign(ModifierRule r) {
    inherit(r.tool, r.layer, r.mask, r.subtool);
    rules.push_back(std::move(r));
}
const ModifierRule* InputProfile::resolve(unsigned tool, unsigned layer, unsigned mask, std::string_view sub) const {
    if (!mask || mask >= 64 || ((mask & 8) && !(flags & 16)))
        return nullptr;
    const auto family = native_tool(tool);
    const bool selection = !tool || (family && selection_output(target(*family, sub)));
    auto lookup = [&](unsigned t, unsigned l, std::string_view s = "") -> const ModifierRule* {
        for (const auto& rule : rules)
            if (rule.tool == t && rule.layer == l && rule.mask == mask && rule.subtool == s &&
                (selection || !selection_effect(rule.action)))
                return &rule;
        return nullptr;
    };
    auto global = lookup(0, 0);
    const auto base = [&](const ModifierRule* r) { return r && r->action == Common ? global : r; };
    auto tool_rule = [&](unsigned owner) {
        auto* rule = lookup(tool, owner);
        if (!rule && tool == tool_tag(Tool::Ink))
            rule = lookup(tool_tag(Tool::Pen), owner);
        return rule;
    };
    auto t = tool ? base(tool_rule(0)) : nullptr;
    auto l = layer ? base(lookup(0, layer)) : nullptr;
    auto follow = [&](const ModifierRule* r) -> const ModifierRule* {
        if (r->action == ToolParent)
            return t ? t : global;
        if (r->action == LayerParent)
            return l ? l : global;
        return base(r);
    };
    if (!sub.empty() && tool) {
        if (layer)
            if (auto r = lookup(tool, layer, sub))
                return follow(r);
        if (auto r = lookup(tool, 0, sub))
            return follow(r);
    }
    if (tool && layer)
        if (auto r = tool_rule(layer))
            return follow(r);
    return l ? l : t ? t : global;
}
std::string InputProfile::modifier_name(unsigned mask) const {
    switch (mask) {
    case 1:
        return tr(command_control ? "input.control_command" : "input.ctrl");
    case 2:
        return tr("input.shift");
    case 4:
#ifdef __APPLE__
        return tr(command_alt ? "input.command" : "input.option");
#else
        return tr(command_alt ? "input.command" : "input.alt");
#endif
    case 8:
        return tr("input.space_2");
    case 16:
        return tr("key_manager.digit");
    case 32:
        return tr(command_alt ? "input.option" : command_control ? "key_manager.unavailable_meta" : "input.command");
    default:
        return tr("dialogs.off");
    }
}
std::string InputProfile::hint(std::string_view message) const {
    // Keep the surrounding sentence translatable, including the order of
    // placeholders. Resolve each displayed chord using the active profile.
    auto text = tr(message);
    std::string result;
    std::string_view rest = text;
    for (;;) {
        auto first = rest.find('{');
        if (first == rest.npos)
            break;
        auto last = rest.find('}', first + 1);
        if (last == rest.npos)
            break;
        auto name = rest.substr(first + 1, last - first - 1);
        result += rest.substr(0, first);
        if (name == "multi")
            result += modifier_name(select_mask);
        else if (name == "float")
            result += modifier_name(float_mask);
        else if (name == "copy")
            result += modifier_name(clone_mask);
        else if (name == "frame")
            result += transform_frame_mask ? modifier_name(transform_frame_mask) : tr("transform.frame_only");
        else if (name == "points")
            result += transform_points_mask ? modifier_name(transform_points_mask) : tr("transform.points");
        else if (name == "ring")
            result += transform_ring_mask ? modifier_name(transform_ring_mask) : tr("transform.ring_scale");
        else
            result += key_for(name);
        rest.remove_prefix(last + 1);
    }
    result += rest;
    return result;
}
std::string InputProfile::describe(unsigned key, unsigned mods) const {
    if (!key)
        return tr("input.unassigned");
    std::string label;
    for (unsigned flag : {1u, 2u, 4u, 8u, 32u})
        if (mods & flag)
            label += (flag == 1 ? tr("input.ctrl") : modifier_name(flag)) + " + ";
    if (key == 9)
        return label + tr("input.tab");
    if (key == 13)
        return label + tr("input.enter");
    if (key == 27)
        return label + tr("input.escape");
    if (key == unsigned(ui::Key::PageUp))
        return label + tr("input.page_up");
    if (key == unsigned(ui::Key::PageDown))
        return label + tr("input.page_down");
    if (key == unsigned(ui::Key::Home))
        return label + tr("input.home");
    if (key == unsigned(ui::Key::End))
        return label + tr("input.end");
    if (key == unsigned(ui::Key::Up))
        return label + "↑";
    if (key == unsigned(ui::Key::Down))
        return label + "↓";
    if (key == '<')
        return label + ",";
    if (key == '>')
        return label + ".";
    if (key == 0x400)
        return label + "←";
    if (key == 0x500)
        return label + "→";
    if (key == 8)
        return label + tr("input.backspace");
    if (key == 0x900)
        return label + tr("input.delete");
    if (key == 32)
        return label + tr("input.space_2");
    if (key >= 33 && key <= 126)
        return label + char(key);
    for (std::size_t i = 0; i < std::size(fn); ++i)
        if (fn[i] == key)
            return label + "F" + std::to_string(i + 1);
    return label + std::to_string(key);
}
std::string InputProfile::shortcut(Tool t) const {
    for (auto& b : tools)
        if (b.key && !b.subtool.empty() && current(t) == b.subtool)
            return describe(b.key, b.modifiers);
    for (auto& b : tools)
        if (b.key && b.subtool.empty() && tag(b.name) == tool_tag(t))
            return describe(b.key, b.modifiers);
    return {};
}
std::string InputProfile::key_for(std::string_view name) const {
    for (auto& b : menu)
        if (b.key && b.name == name)
            return describe(b.key, b.modifiers);
    return tr("input.unassigned");
}
}  // namespace retas::studio
