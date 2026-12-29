#include "artwork.hpp"
#include "../../io/brush/tool_values.hpp"
#include "retas/filters.hpp"
#include "retas/adjust_plane.hpp"
#include "retas/studio/gesture.hpp"
#include "retas/layer_plane.hpp"
#include <cmath>

namespace retas::studio::sdk {
namespace {
constexpr std::array<std::string_view, 13> ordinary{"contrast",  "toneCurve", "level",    "autoContrast", "sharpHard",
                                                    "sharpSoft", "unsharp",   "blurHard", "blurSoft",     "gaussian",
                                                    "hsv",       "balance",   "dust"};
int integer(const Json& n, int low, int high) {
    require(n.is_number_integer(), "Expected an integer");
    return int(real(n, low, high));
}
void set_process(ProcessSettings& s, const Json& a) {
    fields(a, {"strength",  "hardness",     "opacity",     "tolerance",   "copies",     "gap",       "blend",
               "pressure",  "antiAlias",    "allLayers",   "wholeCanvas", "source",     "diagonal",  "automatic",
               "combine",   "detail",       "input",       "omitSelf",    "omitLocked", "omitDraft", "omitText",
               "omitPaper", "omitBalloons", "colorMargin", "draggedOnly"});
    auto n = [&](const char* k, unsigned& field, unsigned max) {
        if (a.contains(k))
            field = unsigned(number(a.at(k), max));
    };
    auto b = [&](const char* k, bool& field) {
        if (a.contains(k))
            field = boolean(a.at(k));
    };
    n("strength", s.strength, 100);
    n("hardness", s.hardness, 100);
    n("opacity", s.opacity, 100);
    n("tolerance", s.tolerance, 255);
    n("gap", s.gap, 256);
    if (a.contains("copies"))
        s.copies = unsigned(number(a.at("copies"), 64, 1));
    n("blend", s.blend, 26);
    n("combine", s.combine, 3);
    n("detail", s.detail, 100);
    b("pressure", s.pressure);
    b("antiAlias", s.anti_alias);
    b("allLayers", s.all_layers);
    b("wholeCanvas", s.whole_canvas);
    b("diagonal", s.diagonal);
    b("automatic", s.automatic);
    b("omitSelf", s.omit_self);
    b("omitLocked", s.omit_locked);
    b("omitDraft", s.omit_draft);
    b("omitText", s.omit_text);
    b("omitPaper", s.omit_paper);
    b("omitBalloons", s.omit_balloons);
    b("draggedOnly", s.dragged_only);
    if (a.contains("colorMargin"))
        s.color_margin = real(a.at("colorMargin"), 0, 100);
    if (a.contains("source"))
        s.source = FillSource(number(a.at("source"), 3));
    if (a.contains("input"))
        s.input = Form(number(a.at("input"), unsigned(Form::Cubic)));
}
bool supports(const ToolRecipe& r) {
    return !view_operation(r.output) && r.output != Output::PickPlane && r.tool != Tool::LayerPick &&
           r.tool != Tool::Ruler && r.tool != Tool::Inspect && r.tool != Tool::Object && r.tool != Tool::Text &&
           r.tool != Tool::Hand && r.tool != Tool::Zoom && r.tool != Tool::Rotate && r.tool != Tool::LightMove &&
           r.tool != Tool::Move && r.tool != Tool::Transform && r.tool != Tool::Dropper && r.tool != Tool::Clone;
}
}  // namespace
Json tool_fields(const ToolParameters& values, const ToolRecipe& preset, Form form) {
    auto out = parameters::write(values, &preset, form);
    if (out.contains("IncludeFillColor")) {
        auto& list = out.at("IncludeFillColor");
        list = nlohmann::ordered_json::array();
        for (auto& edge : values.boundary_colors) {
            const auto& c = edge.color.channels;
            list.push_back({c[0], c[1], c[2], edge.disabled});
        }
    }
    // Empty native strings and disabled measurements are omitted on disk,
    // but they are still editable through the same parameter schema.
    for (auto& field : parameters::fields()) {
        if (!field.applies(preset, form))
            continue;
        if (auto* member = std::get_if<std::string ToolParameters::*>(&field.member))
            out[field.wire] = values.*(*member);
        else if (auto* member = std::get_if<ToolMeasure ToolParameters::*>(&field.member)) {
            const auto& value = values.*(*member);
            out[field.wire] = value.value;
            out[std::string(field.wire) + "Unit"] = value.unit;
        }
    }
    return Json(out);
}
void apply_settings(ToolParameters& values, const ToolRecipe& preset, Form form, const Json& updates) {
    require(updates.is_object(), "Expected native settings");
    auto allowed = tool_fields(values, preset, form);
    for (const auto& [key, value] : updates.items()) {
        require(allowed.contains(key), "Unknown or inapplicable tool property");
        allowed[key] = value;
    }
    // Measurement units are paired fields in the native reader.
    parameters::read(nlohmann::ordered_json(allowed), values);
}
Json describe_tool(const Json& a) {
    fields(a, {"session", "recipe", "input", "settings"});
    auto* preset = recipe(string(a.at("recipe"), 255));
    require(preset, "Missing tool recipe", STAR_UNSUPPORTED);
    auto form = a.contains("input") ? Form(number(a.at("input"), unsigned(Form::Cubic))) : preset->input;
    require(accepts_input(*preset, form), "Incompatible input");
    auto options = ProcessSettings::from(*preset).parameters;
    if (a.contains("settings"))
        apply_settings(options, *preset, form, a.at("settings"));
    Json items = Json::array();
    for (auto& field : parameters::fields())
        if (field.applies(*preset, form)) {
            Json desc = {{"key", field.wire},
                         {"enabled", field.enabled(options)},
                         {"visible", field.visible(options)},
                         {"min", field.lo},
                         {"max", field.hi},
                         {"step", field.step}};
            if (field.choices)
                desc["choices"] = field.choices;
            items.push_back(std::move(desc));
        }
    return {{"recipe", preset->id},
            {"input", unsigned(form)},
            {"gesture", supports(*preset)},
            {"settings", tool_fields(options, *preset, form)},
            {"fields", std::move(items)}};
}
Json native_tools() {
    auto tools = Json::array(), brushes = Json::array();
    for (const auto& r : recipes()) {
        auto inputs = Json::array();
        for (auto f : compatible_inputs(r))
            inputs.push_back(unsigned(f));
        tools.push_back({{"id", r.id},
                         {"title", r.title},
                         {"input", unsigned(r.input)},
                         {"inputs", std::move(inputs)},
                         {"output", unsigned(r.output)},
                         {"width", r.size},
                         {"strength", r.power},
                         {"gesture", supports(r)}});
    }
    for (const auto& b : brush::builtins())
        brushes.push_back({{"id", b.id}, {"title", b.title}, {"eraser", b.eraser_tool}});
    return {{"recipes", std::move(tools)}, {"brushes", std::move(brushes)}};
}
Json native_filters() {
    auto effects = Json::array();
    for (auto& def : fx::catalog()) {
        auto params = Json::array();
        for (size_t i = 0; i < def.count; ++i) {
            const auto& f = def.fields.at(i);
            params.push_back(
                {{"name", f.label}, {"low", f.low}, {"high", f.high}, {"step", f.step}, {"default", f.initial}});
        }
        effects.push_back({{"name", def.key}, {"parameters", std::move(params)}, {"group", unsigned(def.group)}});
    }
    return {{"filters", ordinary}, {"effects", std::move(effects)}, {"maxEffects", fx::max_nodes}};
}

void paint(Project& p, const std::string& method, const Json& a) {
    auto& doc = *p.active().document;
    const auto key = p.key(p.active_id());
    require(!doc.data.unrestored_external_content, "Unrestored artwork", RETAS_DENIED);
    if (method == "document.fill") {
        fields(a, {"session", "target", "x", "y", "rgba", "gap", "margin", "stopIfLeaked", "separated"});
        const auto& rgba = a.at("rgba");
        require(rgba.is_array() && rgba.size() == 4, "Expected RGBA8");
        auto pixel = Pixel::rgba8(unsigned(number(rgba[0], 255)), unsigned(number(rgba[1], 255)),
                                  unsigned(number(rgba[2], 255)), unsigned(number(rgba[3], 255)));
        Point pt{real(a.at("x"), 0, doc.data.base.width() - 1), real(a.at("y"), 0, doc.data.base.height() - 1)};
        FillSettings settings;
        auto& fill = settings.bucket_banks[0];
        if (a.contains("gap")) {
            fill.close_gap_distance_px = int(number(a.at("gap"), 99));
            fill.close_gap_on = fill.close_gap_distance_px > 0;
        }
        if (a.contains("margin"))
            fill.color_margin = int(number(a.at("margin"), 100));
        if (a.contains("stopIfLeaked"))
            fill.stop_if_leaked = boolean(a.at("stopIfLeaked"));
        if (a.contains("separated"))
            fill.fill_separated = boolean(a.at("separated"));
        p.bucket(key, pt, pixel, settings);
        return;
    }
    auto& path = a.at("points");
    require(path.is_array() && !path.empty() && path.size() <= 8192, "Expected 1 to 8192 points");
    std::vector<VectorBrushStrokeSample> samples;
    auto input = std::make_shared<std::vector<ToolPoint>>();
    for (const auto& point : path) {
        require(point.is_array() && (point.size() == 2 || point.size() == 3), "Expected [x,y,pressure?]");
        auto x = real(point[0], -1000000, 1000000), y = real(point[1], -1000000, 1000000);
        double pressure = point.size() == 3 ? real(point[2], 0, 1) : 1;
        samples.push_back({{x, y}, pressure});
        input->push_back({x, y, pressure});
    }
    StrokeOptions style;
    style.pen.input_platform = desktop_input_platform;
    if (method == "document.erase") {
        fields(a, {"session", "target", "points", "width", "mode", "pressure", "pattern"});
        style.eraser.width_px = integer(a.at("width"), 1, 1000);
        if (a.contains("pressure"))
            style.eraser.pressure_on = boolean(a.at("pressure"));
        if (a.contains("pattern"))
            style.eraser.pattern_raw = integer(a.at("pattern"), 0, 2);
        if (a.contains("mode"))
            style.eraser.vector_eraser_type = integer(a.at("mode"), 0, 2);
        if (!doc.data.active_plane()->raster) {
            p.erase(key, style.eraser, samples);
            return;
        }
        style.tool = Tool::Eraser;
        style.process.output = Output::Erase;
    } else {
        fields(a, {"session", "target", "points", "width", "color", "secondary", "recipe", "brush", "parameters",
                   "mask", "settings"});
        require(a.contains("recipe") != a.contains("brush"), "Choose a recipe or brush");
        if (a.contains("color"))
            style.color = number(a.at("color"));
        if (a.contains("secondary"))
            style.secondary_color = number(a.at("secondary"));
        if (a.contains("mask"))
            style.paint_mask = boolean(a.at("mask"));
        if (a.contains("recipe")) {
            auto id = string(a.at("recipe"), 255);
            auto list = recipes();
            auto it = std::ranges::find(list, id, &ToolRecipe::id);
            require(it != list.end() && supports(*it), "Recipe requires a live editor gesture", STAR_UNSUPPORTED);
            style.tool = it->tool;
            style.process = ProcessSettings::from(*it);
            style.ink_title = it->title;
            if (a.contains("parameters"))
                set_process(style.process, a.at("parameters"));
            require(accepts_input(*it, style.process.input), "Incompatible input");
            if (a.contains("settings"))
                apply_settings(style.process.parameters, *it, style.process.input, a.at("settings"));
            if (a.contains("width"))
                style.process.diameter = integer(a.at("width"), 1, 1000);
            style.eraser.width_px = style.process.diameter;
            auto form = style.process.input;
            if (form != Form::Brush && form != Form::Flood && form != Form::Point)
                require(samples.size() >= 2, "Path needs at least two points");
            if (!style.paint_mask && (form != Form::Brush || !(style.tool == Tool::Eraser || style.tool == Tool::Mix ||
                                                               style.tool == Tool::Liquify || style.tool == Tool::Dot)))
                style.input_path = input;
        } else {
            auto id = string(a.at("brush"), 255);
            auto library = brush::builtins();
            auto it = std::ranges::find(library, id, &brush::Preset::id);
            require(it != library.end() && it->style, "Unknown brush", STAR_UNSUPPORTED);
            style.tool = Tool::Ink;
            auto pen = std::make_shared<brush::Style>(*it->style);
            if (a.contains("width"))
                pen->size = real(a.at("width"), .1, 1000);
            style.ink_style = std::move(pen);
            style.ink_title = it->title;
            require(!a.contains("parameters") && !a.contains("settings"), "Unexpected brush parameters");
        }
    }
    Gesture g(p, style, samples.front());
    if (!style.input_path)
        for (size_t i = 1; i + 1 < samples.size(); ++i)
            g.feed(samples[i]);
    g.finish(samples.back());
}

namespace {
FilterSettings filter_settings(FilterKind kind, const Json& args) {
    switch (kind) {
    case FilterKind::Contrast:
        fields(args, {"contrast", "brightness"});
        return ContrastSettings{integer(args.at("contrast"), -100, 100), integer(args.at("brightness"), -100, 100)};
    case FilterKind::UnsharpMask:
        fields(args, {"range", "contain", "strength"});
        return UnsharpMaskSettings{integer(args.at("range"), 1, 255), integer(args.at("contain"), 0, 255),
                                   integer(args.at("strength"), 0, 1000)};
    case FilterKind::AutoContrast:
        fields(args, {});
        return {};
    case FilterKind::Hsv:
        fields(args, {"hue", "saturation", "brightness"});
        return HsvSettings{real(args.at("hue"), -360, 360), real(args.at("saturation"), -100, 100),
                           real(args.at("brightness"), -100, 100)};
    case FilterKind::ColorBalance:
        fields(args, {"red", "green", "blue", "keepLuminosity"});
        return ColorBalanceSettings{real(args.at("red"), -100, 100), real(args.at("green"), -100, 100),
                                    real(args.at("blue"), -100, 100),
                                    int(args.contains("keepLuminosity") && boolean(args.at("keepLuminosity")))};
    case FilterKind::GaussianBlur:
        fields(args, {"pixels", "mm"});
        return GaussianBlurSettings{args.contains("mm") ? real(args.at("mm"), .001, 1000) : 2.,
                                    integer(args.at("pixels"), 1, 1000), args.contains("mm")};
    case FilterKind::Dust:
        fields(args, {"mode", "pixels", "mm"});
        return DustSettings{DustMode(number(args.at("mode"), 2)),
                            args.contains("mm") ? real(args.at("mm"), .001, 1000) : .5,
                            integer(args.at("pixels"), 1, 1000), args.contains("mm")};
    case FilterKind::Level: {
        fields(args, {"channels"});
        auto& channels = args.at("channels");
        require(channels.is_array() && !channels.empty() && channels.size() <= 4, "Expected 1 to 4 level channels");
        LevelSettings settings;
        for (size_t i = 0; i < channels.size(); ++i) {
            auto& n = channels.at(i);
            require(n.is_array() && n.size() == 5, "Expected [low,high,gamma,outputLow,outputHigh]");
            settings.channels[i] = {integer(n[1], 0, 255), integer(n[0], 0, 255), integer(n[4], 0, 255),
                                    integer(n[3], 0, 255), real(n[2], .001, 1000)};
        }
        return settings;
    }
    case FilterKind::ToneCurve: {
        fields(args, {"interpolation", "curves"});
        auto& curves = args.at("curves");
        require(curves.is_array() && !curves.empty() && curves.size() <= 4, "Expected 1 to 4 tone curves");
        ToneCurveSettings settings;
        settings.interpolation = int(number(args.at("interpolation"), 1));
        for (size_t i = 0; i < curves.size(); ++i) {
            auto& points = curves.at(i);
            require(points.is_array() && points.size() >= 2 && points.size() <= 32, "Invalid curve");
            auto& list = settings.curves[i].points;
            list.clear();
            for (auto& pt : points) {
                require(pt.is_array() && pt.size() == 2, "Expected an [x,y] curve point");
                list.push_back({integer(pt[0], 0, 255), integer(pt[1], 0, 255)});
            }
        }
        return settings;
    }
    default:
        fields(args, {});
        return {};
    }
}
Json describe_settings(const FilterSettings& params) {
    Json out = Json::object();
    std::visit(
        [&](auto& s) {
            using T = std::decay_t<decltype(s)>;
            if constexpr (std::is_same_v<T, ContrastSettings>)
                out = {{"contrast", s.contrast}, {"brightness", s.brightness}};
            if constexpr (std::is_same_v<T, LevelSettings>) {
                out["channels"] = Json::array();
                for (auto& row : s.channels)
                    out["channels"].push_back({row.low, row.high, row.gamma, row.output_low, row.output_high});
            }
            if constexpr (std::is_same_v<T, ToneCurveSettings>) {
                out["interpolation"] = s.interpolation;
                out["curves"] = Json::array();
                for (auto& row : s.curves) {
                    auto list = Json::array();
                    for (auto pt : row.points)
                        list.push_back({pt.x, pt.y});
                    out["curves"].push_back(std::move(list));
                }
            }
            if constexpr (std::is_same_v<T, HsvSettings>)
                out = {{"hue", s.hue}, {"saturation", s.saturation}, {"brightness", s.brightness}};
            if constexpr (std::is_same_v<T, ColorBalanceSettings>)
                out = {
                    {"red", s.red}, {"green", s.green}, {"blue", s.blue}, {"keepLuminosity", bool(s.keep_luminosity)}};
            if constexpr (std::is_same_v<T, UnsharpMaskSettings>)
                out = {{"range", s.range}, {"contain", s.contain}, {"strength", s.strength}};
            if constexpr (std::is_same_v<T, GaussianBlurSettings> || std::is_same_v<T, DustSettings>) {
                out["pixels"] = s.size_px;
                if (s.use_millimeters)
                    out["mm"] = s.size_mm;
            }
            if constexpr (std::is_same_v<T, DustSettings>)
                out["mode"] = unsigned(s.mode);
        },
        params);
    return out;
}
}  // namespace
Json adjustment_content(const Plane& plane) {
    auto parameters = decode_adjust_parameters(plane.specific);
    auto helper = parameters.parameterless_kind;
    return {{"kind", "adjustment"},
            {"name", helper ? Json(nullptr) : Json(ordinary.at(size_t(parameters.kind)))},
            {"helper", helper},
            {"editable", editable_adjust_plane(plane)},
            {"parameters", describe_settings(parameters.settings)}};
}
void filter(Document& d, const Json& a) {
    fields(a, {"session", "target", "name", "parameters", "label", "op"});
    auto name = identifier(a.at("name"));
    auto label = a.contains("label") ? string(a.at("label"), 256) : name;
    auto& args = a.at("parameters");
    auto called = std::ranges::find(ordinary, name);
    require(called != ordinary.end(), "Unknown filter", STAR_UNSUPPORTED);
    auto kind = FilterKind(called - ordinary.begin());
    auto settings = filter_settings(kind, args);
    auto op = a.contains("op") ? identifier(a.at("op")) : "apply";
    if (op == "insert" || op == "update" || op == "execute" || op == "accept") {
        auto& owner = d.data.layers.at(d.data.current_layer);
        require(owner.family == 0x40000200 && !std::holds_alternative<std::monostate>(settings),
                "Select a configurable adjustment layer", STAR_UNSUPPORTED);
        AdjustParameters params{kind, std::move(settings)};
        if (op == "insert") {
            auto plane = make_plane(owner, 0x40000010, {}, owner.common.color, params);
            d.insert_plane(d.data.current_layer, owner.planes.size(), std::move(plane), label);
        } else if (op == "update") {
            require(d.set_adjust_parameters(d.data.current_layer, owner.current_plane, params, label),
                    "No adjustment change", STAR_UNSUPPORTED);
        } else if (op == "accept") {
            require(d.accept_adjust_settings(d.data.current_layer, owner.current_plane, params, label),
                    "No adjustment change", STAR_UNSUPPORTED);
        } else {
            auto outcome = d.execute_adjust_filter(params, AdjustFilterExecution::Direct, {}, label);
            require(outcome.applied(), outcome.error.empty() ? "Adjustment unavailable" : outcome.error,
                    STAR_UNSUPPORTED);
        }
        return;
    }
    require(op == "apply", "Unknown filter operation");
    DustFilterResult result;
    switch (kind) {
    case FilterKind::Contrast:
        result = d.apply_contrast_filter(std::get<ContrastSettings>(settings), {}, label);
        break;
    case FilterKind::UnsharpMask:
        result = d.apply_unsharp_filter(std::get<UnsharpMaskSettings>(settings), {}, label);
        break;
    case FilterKind::Hsv:
        result = d.apply_hsv_filter(std::get<HsvSettings>(settings), {}, label);
        break;
    case FilterKind::ColorBalance:
        result = d.apply_color_balance_filter(std::get<ColorBalanceSettings>(settings), {}, label);
        break;
    case FilterKind::GaussianBlur:
        result = d.apply_gaussian_filter(std::get<GaussianBlurSettings>(settings), {}, label);
        break;
    case FilterKind::Dust:
        result = d.apply_dust_filter(std::get<DustSettings>(settings), {}, label);
        break;
    case FilterKind::Level:
        result = d.apply_level_filter(std::get<LevelSettings>(settings), {}, label);
        break;
    case FilterKind::ToneCurve:
        result = d.apply_tone_curve_filter(std::get<ToneCurveSettings>(settings), {}, label);
        break;
    case FilterKind::AutoContrast:
        result = d.apply_auto_contrast_filter({}, label);
        break;
    default:
        result = d.apply_fixed_convolution_filter(kind, {}, label);
        break;
    }
    require(result.applied(), result.error.empty() ? "Filter not applicable" : result.error, STAR_UNSUPPORTED);
}
}  // namespace retas::studio::sdk
