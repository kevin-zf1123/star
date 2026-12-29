#include "app.hpp"
#ifndef RETAS_MOBILE
#include "window_profile.hpp"
#endif
#include <cstdlib>
#include <algorithm>
#include "workspace.hpp"
#include <cmath>
#include "../../canvas/raster/native_storage.hpp"
#include "config_values.hpp"

namespace retas::studio {
namespace {
using Json = nlohmann::ordered_json;
Json read_settings(const fs::path& path) {
    if (!fs::exists(path))
        return Json::object();
    if (fs::is_symlink(path) || !fs::is_regular_file(path))
        throw std::invalid_argument("Invalid workspace settings path");
    const auto bytes = read_file(path);
    const auto settings = exchange::parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (!settings.is_object() ||
        (settings.value("application", "") != "STAR" && settings.value("application", "") != "RETAS Studio"))
        throw std::invalid_argument("Choose a STAR settings file");
    return settings;
}
Json encode_ir(const PressureIRSettings& s) {
    return {{"seconds", s.knee},
            {"dBPerSecond", s.slope},
            {"enabled", s.enabled},
            {"logTime", s.log_time},
            {"logAmplitude", s.log_amplitude}};
}
PressureIRSettings decode_ir(const Json& row) {
    PressureIRSettings s;
    s.knee = std::clamp(row.value("seconds", s.knee), .01, 10.);
    s.slope = std::clamp(row.value("dBPerSecond", s.slope), 1., 100.);
    s.enabled = row.value("enabled", s.enabled);
    s.log_time = row.value("logTime", false);
    s.log_amplitude = row.value("logAmplitude", false);
    return s;
}
void write_settings(const fs::path& path, const Json& j) {
    if (path.empty())
        throw std::invalid_argument("No application settings directory");
    auto text = j.dump(2);
    text.push_back('\n');
    if (path.has_parent_path())
        fs::create_directories(path.parent_path());
    write_file_atomic(path, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
}
void validate(const ui::Glass& g) {
    (void)ui::trace(g, 0, g.index);
}
}  // namespace
#ifndef RETAS_MOBILE
ui::WindowPlacement read_window_placement(const fs::path& path) {
    try {
        const auto j = read_settings(path);
        auto where = j.find("mainWindow");
        if (where == j.end() || !where->is_object())
            return {};
        const auto& record = *where;
        auto rect = [](const Json& a) {
            if (!a.is_array() || a.size() != 4 || !std::ranges::all_of(a, [](const Json& n) { return n.is_number(); }))
                return ui::Rect{};
            return ui::Rect{a[0].get<float>(), a[1].get<float>(), a[2].get<float>(), a[3].get<float>()};
        };
        ui::WindowPlacement result;
        result.bounds = rect(record.at("client"));
        result.maximized = record.value("maximized", false);
        if (auto it = record.find("workArea"); it != record.end()) {
            result.work_area = rect(*it);
            result.positioned = true;
            result.display = record.value("display", std::string{});
            result.content_scale = record.value("contentScale", 1.f);
        }
        if (result.valid())
            return result;
    } catch (const std::exception&) {
        // A bad placement is independent of named workspaces and input.
    }
    return {};
}
void save_window_placement(const fs::path& path, const ui::WindowPlacement& state) {
    if (path.empty() || !state.valid())
        return;
    auto j = read_settings(path);
    auto rect = [](ui::Rect r) { return Json::array({r.x, r.y, r.w, r.h}); };
    Json record{{"client", rect(state.bounds)}, {"maximized", state.maximized}};
    if (state.positioned) {
        record["workArea"] = rect(state.work_area);
        record["contentScale"] = state.content_scale;
        record["display"] = state.display;
    }
    if (j.contains("mainWindow") && j.at("mainWindow") == record)
        return;
    j["application"] = "STAR";
    j["mainWindow"] = std::move(record);
    write_settings(path, j);
}
#endif
fs::path Preferences::default_path() {
    fs::path directory;
#ifdef _WIN32
    if (auto* appdata = _wgetenv(L"APPDATA"))
        directory = appdata;
#else
    const auto home = std::getenv("HOME");
#ifdef __APPLE__
    if (home && *home)
        directory = fs::path(home) / "Library" / "Application Support";
#else
    const auto xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg && fs::path(xdg).is_absolute())
        directory = xdg;
    else if (home && *home)
        directory = fs::path(home) / ".config";
#endif
#endif
    if (directory.empty() || !directory.is_absolute())
        return {};
    return directory / "STAR" / "settings.json";
}
void Preferences::adopt_previous(const fs::path& path) {
    // Old input trials used a different directory for every bundle name.
    // Merge independently saved preferences and layouts just once, with a
    // new-file publication. Never replace an existing STAR configuration.
    if (path.empty() || fs::exists(path) || fs::is_symlink(path))
        return;
    const auto target = path.parent_path();
    auto previous = target.parent_path() / "RETAS Studio Rebuild";
    if (!fs::is_directory(fs::symlink_status(previous)) || fs::is_symlink(target))
        return;
    std::vector<fs::path> roots{previous};
    auto trials = previous / "Input Trial";
    if (fs::is_directory(fs::symlink_status(trials))) {
        roots.push_back(trials);
        for (const auto& child : fs::directory_iterator(trials, fs::directory_options::skip_permission_denied))
            if (fs::is_directory(child.symlink_status()) && utf8(child.path().filename()).starts_with("RETAS Studio"))
                roots.push_back(child.path());
    }
    auto sources = [&](const char* name) {
        std::vector<fs::path> files;
        for (auto& dir : roots) {
            auto file = dir / name;
            if (fs::is_regular_file(fs::symlink_status(file)))
                files.push_back(file);
        }
        std::ranges::sort(files, {}, [](auto& path) { return fs::last_write_time(path); });
        return files;
    };
    Json merged = Json::object();
    for (auto& file : sources("settings.json")) {
        try {
            auto j = read_settings(file);
            (void)Preferences::read(file);
            auto layouts = Layouts::read(file);
            for (auto& [key, value] : j.items())
                if (key != "workspaces")
                    merged[key] = value;
            if (j.contains("workspaces") && !layouts.damaged) {
                auto& src = j.at("workspaces");
                auto& dst = merged["workspaces"];
                if (src.contains("session"))
                    dst["session"] = src.at("session");
                if (src.contains("selected"))
                    dst["selected"] = src.at("selected");
                for (auto key : {"base", "autoWrite", "readCommands", "readUnits", "confirmLoad"})
                    if (src.contains(key))
                        dst[key] = src.at(key);
                if (!dst.contains("named"))
                    dst["named"] = Json::object();
                for (auto& [key, value] : src.at("named").items())
                    dst["named"][key] = value;
            }
        } catch (const std::exception&) {
            continue;
        }
    }
    if (merged.empty())
        return;
    fs::create_directories(target);
    auto copy_if_missing = [](const fs::path& from, const fs::path& to) {
        if (!fs::is_regular_file(fs::symlink_status(from)) || fs::symlink_status(to).type() != fs::file_type::not_found)
            return;
        fs::copy_file(from, to, fs::copy_options::skip_existing);
    };
    for (auto file : {"settings.input.json", "settings.brushes.msgpack", "stylos-input.json", "brushes.msgpack",
                      "settings.session.msgpack"}) {
        auto available = sources(file);
        if (available.empty())
            continue;
        const auto& from = available.back();
        const auto destination = target / file;
        if (std::string_view(file) == "settings.session.msgpack") {
            auto members = from;
            members += ".projects";
            if (fs::is_directory(fs::symlink_status(members))) {
                auto parts = destination;
                parts += ".projects";
                if (fs::is_symlink(parts))
                    continue;
                fs::create_directories(parts);
                for (auto& entry : fs::directory_iterator(members)) {
                    auto id = utf8(entry.path().stem());
                    if (entry.path().extension() == ".msgpack" && id.size() == 32 &&
                        id.find_first_not_of("0123456789abcdef") == id.npos)
                        copy_if_missing(entry.path(), parts / entry.path().filename());
                }
            }
        }
        copy_if_missing(from, destination);
    }
    merged["application"] = "STAR";
    auto data = merged.dump(2) + "\n";
    storage_detail::write_new_checked(path, {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()}, {});
}
namespace {
template <class Map> auto tablet_item(const Map& profiles, ui::TabletModel model) {
    if (auto it = profiles.find(model); it != profiles.end())
        return it;
    if (auto it = profiles.find({model.vendor, 0}); it != profiles.end())
        return it;
    return profiles.find({});
}
}  // namespace
unsigned Preferences::side_eraser(ui::TabletModel model) const {
    auto it = tablet_item(eraser_buttons, model);
    return it == eraser_buttons.end() ? 0 : it->second;
}
const brush::PressureCurve& Preferences::response(unsigned vendor, bool tilt, unsigned product) const {
    const auto& curves = tilt ? tilt_curves : pressure_curves;
    if (auto it = tablet_item(curves, {vendor, product}); it != curves.end())
        return it->second;
    static const brush::PressureCurve identity;
    return identity;
}
ui::Point Preferences::tilt(unsigned vendor, float x, float y, unsigned product) const {
    if (!std::isfinite(x) || !std::isfinite(y))
        return {};
    auto raw = std::max(std::abs(x), std::abs(y));
    if (raw == 0)
        return {};
    if (tilt_curves.empty() && raw <= 90)
        return {x, y};
    float mapped = response(vendor, true, product).map(raw / 90.f) * 90.f;
    return {x / raw * mapped, y / raw * mapped};
}
Preferences Preferences::read(const fs::path& path) {
    const auto record = read_settings(path);
    auto result = config::decode_preferences(record);
    // Library locations belong to this machine, not to a portable tool backup.
    auto local = [&](const char* key) {
        if (auto it = record.find(key); it != record.end() && it->is_string()) {
            const auto& text = it->get_ref<const std::string&>();
            if (text.find('\0') == text.npos && path_of(text).is_absolute())
                return path_of(text);
        }
        return fs::path{};
    };
    result.csp_tools = local("cspTools");
    result.csp_materials = local("cspMaterials");
    return result;
}
Preferences config::decode_preferences(const Json& j) {
    Preferences prefs;
    prefs.language = j.value("language", prefs.language);
    if (auto it = j.find("pluginSettings"); it != j.end() && it->is_object()) {
        for (const auto& [id, record] : it->items()) {
            if (!record.is_object() || id.empty() || id.size() > 128 ||
                id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != id.npos)
                continue;
            auto text = record.dump();
            if (text.size() <= 65536)
                prefs.plugin_preferences.emplace(id, std::move(text));
        }
    }
    if (auto it = j.find("backupFolder"); it != j.end() && it->is_string()) {
        const auto& text = it->get_ref<const std::string&>();
        if (text.find('\0') == text.npos && path_of(text).is_absolute())
            prefs.backup_folder = path_of(text);
    }
    for (auto c : j.value("traceColors", std::vector<unsigned>{}))
        if (c <= 0xffffff && std::ranges::find(drawing_colors, c) == drawing_colors.end() &&
            std::ranges::find(prefs.trace_colors, c) == prefs.trace_colors.end())
            prefs.trace_colors.push_back(c);
    if (std::ranges::find(languages, prefs.language) == languages.end())
        prefs.language = "zh-Hans";
    if (j.contains("liquid")) {
        const auto& l = j.at("liquid");
        auto& options = prefs.liquid;
        auto touch = l.value("touch", "pen"), taps = l.value("fingerTaps", "history"),
             pen = l.value("pencilDoubleTap", "eraser");
        options.touch = touch == "off" ? TouchPolicy::Off : touch == "draw" ? TouchPolicy::Draw : TouchPolicy::PenOnly;
        options.taps = taps == "off"        ? FingerTaps::Disabled
                       : taps == "drawings" ? FingerTaps::PreviousNext
                                            : FingerTaps::UndoRedo;
        options.pencil = pen == "off" ? PencilTap::Disabled : pen == "cycle" ? PencilTap::Cycle : PencilTap::PenEraser;
        options.rotate = l.value("rotate", true);
        options.quick_fit = l.value("quickFit", true);
        options.clipboard = l.value("clipboard", true);
        options.draft_swipe = l.value("swipeToDraft", true);
        options.workspace_swipe = l.value("workspaceSwipe", true);
        const auto action = l.value("draftAction", std::string("switch"));
        options.draft = action == "layer"   ? DraftAction::Layer
                        : action == "track" ? DraftAction::Track
                                            : DraftAction::Switch;
        options.rapid = l.value("rapid", false);
        options.reduce_motion = l.value("reduceMotion", false);
        for (auto c : l.value("favoriteColors", std::vector<unsigned>{}))
            if (c <= 0xffffff && std::ranges::find(options.favorites, c) == options.favorites.end())
                options.favorites.push_back(c);
        auto rest = l.value("pageReturn", std::string("path"));
        options.page_return = rest == "direct" ? PageReturn::Direct
                              : rest == "stay" ? PageReturn::Stay
                                               : PageReturn::Sequential;
        options.single_stage = l.value("singleExposureStage", false);
        options.suffixes = l.value("stageSuffixes", options.suffixes);
        options.show_background = l.value("showBackground", false);
        prefs.liquid.subtools = l.value("subtools", false);
        prefs.liquid.group_order = l.value("groupOrder", prefs.liquid.group_order);
        prefs.liquid.child_order = l.value("childOrder", prefs.liquid.child_order);
        prefs.liquid.tools = l.value("tools", prefs.liquid.tools);
        prefs.liquid.presets = l.value("presets", prefs.liquid.presets);
    }
    auto snap = j.value("floatingDock", "hold");
    prefs.snap = snap == "free" ? DockSnap::Free : snap == "instant" ? DockSnap::Immediate : DockSnap::Deliberate;
    prefs.light = j.value("light", prefs.light);
    auto palette = [&](const char* name, std::vector<unsigned>& colors) {
        auto i = j.find(name);
        if (i == j.end() || !i->is_array() || i->size() > 64)
            return;
        std::vector<unsigned> next;
        for (auto& v : *i) {
            if (!v.is_number_unsigned() || v > 0xffffff)
                return;
            next.push_back(v.get<unsigned>());
        }
        colors = std::move(next);
    };
    palette("drawingPlanes", prefs.default_planes);
    palette("drawingSwatches", prefs.trace_palette);
    if (auto it = j.find("workspaceAppearance"); it != j.end() && it->is_object()) {
        auto& style = prefs.appearance;
        auto number = [&](const char* key, unsigned& dest, unsigned low, unsigned high) {
            if (auto field = it->find(key);
                field != it->end() && field->is_number_unsigned() && *field >= low && *field <= high)
                dest = field->get<unsigned>();
        };
        style.system_theme = it->value("systemTheme", false);
        style.lock_orientation = it->value("lockOrientation", false);
        number("darkGlassRGB", style.glass_rgb[0], 0, 0xffffff);
        number("lightGlassRGB", style.glass_rgb[1], 0, 0xffffff);
        number("darkGlassOpacity", style.glass_alpha[0], 0, 100);
        number("lightGlassOpacity", style.glass_alpha[1], 0, 100);
        number("cropX", style.crop_x, 0, 1000);
        number("cropY", style.crop_y, 0, 1000);
        number("cropZoom", style.crop_zoom, 100, 500);
        number("blur", style.blur, 0, 100);
        number("overlay", style.overlay, 0, 0xffffff);
        number("overlayOpacity", style.overlay_opacity, 0, 100);
        number("filmSize", style.film_size, 60, 240);
        number("layerSize", style.layer_size, 60, 240);
        number("timelineSize", style.timeline_size, 60, 240);
        number("gallerySize", style.gallery_size, 60, 240);
        style.crop_film = it->value("cropFilm", false);
        style.crop_timeline = it->value("cropTimeline", false);
        style.crop_layers = it->value("cropLayers", false);
        style.crop_gallery = it->value("cropGallery", false);
        using Tone = WorkspaceAppearance::Sheet;
        if (auto mode = it->find("sheet"); mode != it->end())
            style.sheet = *mode == "light"    ? Tone::Light
                          : *mode == "dark"   ? Tone::Dark
                          : *mode == "custom" ? Tone::Custom
                                              : Tone::Follow;
        if (auto paper = it->find("paper"); paper != it->end() && paper->is_number_unsigned() && *paper <= 0xffffff)
            style.paper = paper->get<unsigned>();
        else if (style.sheet == Tone::Custom)
            style.sheet = Tone::Follow;
        if (auto image = it->find("background");
            image != it->end() && image->is_string() &&
            WorkspaceAppearance::managed_image(image->get_ref<const std::string&>())) {
            style.background = image->get<std::string>();
            if (auto name = it->find("name"); name != it->end() && name->is_string())
                style.name = name->get<std::string>();
        }
        if (auto alpha = it->find("opacity"); alpha != it->end() && alpha->is_number_unsigned() && *alpha <= 100)
            style.opacity = alpha->get<unsigned>();
    }
    prefs.vertical = j.value("vertical", prefs.vertical);
    prefs.vsync = j.value("vsync", prefs.vsync);
    prefs.suggest_mapping = j.value("suggestMissingDrawings", prefs.suggest_mapping);
    if (auto it = j.find("cursors"); it != j.end()) {
        auto& c = prefs.cursors;
        auto values = it->value("shape", std::vector<int>{});
        for (std::size_t i = 0; i < std::min(c.shape.size(), values.size()); ++i)
            if (values[i] >= 0 && unsigned(values[i]) <= unsigned(CursorShape::TipPinpoint))
                c.shape[i] = CursorShape(values[i]);
        c.direction = std::clamp(it->value("direction", 0), 0, 3);
        c.tiny = std::clamp(it->value("tiny", 2), 0, 2);
        c.dynamics = std::clamp(it->value("dynamics", 0), 0, 2);
        c.platform = it->value("nativeTip", true);
        c.hover = it->value("hover", false);
        c.hide_drawing = it->value("hideDrawing", false);
    }
    if (auto it = j.find("trackpad"); it != j.end()) {
        prefs.trackpad_pan = it->value("pan", true);
        prefs.trackpad_zoom = it->value("zoom", true);
        prefs.trackpad_rotate = it->value("rotate", true);
        prefs.trackpad_swipe = it->value("swipe", true);
    }
    if (auto fill = j.find("slideFill"); fill != j.end()) {
        prefs.slide_fill = fill->value("enabled", true);
        prefs.fill_over = fill->value("overwrite", false);
        prefs.bucket.close_gap_on = fill->value("bridge", false);
        prefs.bucket.close_gap_distance_px = std::clamp(fill->value("gap", 5), 0, 200);
        prefs.bucket.color_margin = std::clamp(fill->value("margin", 0), 0, 255);
        prefs.bucket.stop_if_leaked = fill->value("stopLeak", false);
        prefs.bucket.fill_separated = fill->value("separated", false);
        prefs.bucket.use_light_line = fill->value("lightLine", false);
        prefs.bucket.use_light_color = fill->value("lightColor", false);
    }
    if (const auto it = j.find("finishExport"); it != j.end()) {
        auto& o = prefs.finish_export;
        o.format = finish::Format(std::clamp(it->value("format", int(o.format)), 0, int(finish::Format::Pict)));
        o.selected = it->value("groups", o.selected);
        o.white = it->value("white", o.white);
        o.zip = it->value("zip", false);
        o.margins = it->value("margins", o.margins);
        o.skip_empty = it->value("skipEmpty", o.skip_empty);
        o.exposed = it->value("exposedOnly", o.exposed);
        o.enabled = it->value("enabledOnly", o.enabled);
        o.core_sheet = it->value("tsf", o.core_sheet);
        o.sheet_images = it->value("sheetImages", o.sheet_images);
        o.compressed = it->value("compressed", o.compressed);
        o.png16 = it->value("png16", o.png16);
        o.pal = it->value("pal", o.pal);
        o.interlaced = it->value("interlaced", o.interlaced);
        o.jpeg_quality = std::clamp(it->value("jpegQuality", o.jpeg_quality), 0, 100);
        if (auto a = it->find("profiles"); a != it->end() && a->is_array())
            for (std::size_t i = 0; i < std::min(a->size(), o.style.size()); ++i) {
                const auto& row = a->at(i);
                auto& s = o.style[i];
                s.include = row.value("include", s.include);
                s.vectors = finish::VectorMode(std::clamp(row.value("vectors", int(s.vectors)), 0, 2));
                s.vector_level = std::clamp(row.value("vectorLevel", 100), 0, 255);
                s.raster_level = std::clamp(row.value("rasterLevel", 100), 0, 255);
                s.binary_raster = row.value("binary", true);
                s.change_main = row.value("changeMain", false);
                s.main_color = row.value("main", 0u) & 0xffffff;
                s.join = row.value("join", false);
                s.gap_mm = std::max(0., row.value("gap", .5));
            }
    }
    if (auto it = j.find("motionExport"); it != j.end()) {
        auto& m = prefs.video_export;
        m.format = media::MovieFormat(std::clamp(it->value("format", 0), 0, 5));
        m.output.width = unsigned(std::clamp(it->value("width", 0), 0, 65535));
        m.output.height = unsigned(std::clamp(it->value("height", 0), 0, 65535));
        m.output.kbps = unsigned(std::clamp(it->value("kbps", 0), 0, 1000000));
        m.output.encoder = media::Encoder(std::clamp(it->value("encoder", 0), 0, 2));
        m.output.filter = media::ScaleFilter(std::clamp(it->value("resample", 2), 0, 5));
        m.output.quality = unsigned(std::clamp(it->value("quality", 90), 1, 100));
        m.output.lossless = it->value("lossless", false);
        m.ask = it->value("ask", true);
        m.range = it->value("playbackOnly", false);
        m.timeline = it->value("timelineSource", false);
        m.sound = it->value("audio", false);
        m.show_shadow = it->value("showShadow", true);
        m.underlay = it->value("video", false);
        m.folder = it->value("folder", false);
        m.layers = it->value("layers", false);
        m.lo = it->value("lo", false);
        m.base = it->value("base", std::string{});
        m.directory = path_of(it->value("directory", std::string{}));
        m.bookmark = it->value("bookmark", Bytes{});
    }
    prefs.store_references = j.value("copyReferences", false);
    if (auto it = j.find("print"); it != j.end()) {
        auto& p = prefs.page;
        p.paper = print::Paper(std::clamp(it->value("paper", 0), 0, 3));
        p.landscape = it->value("landscape", false);
        p.fit = it->value("fit", true);
        p.frames = it->value("frames", true);
        p.margin_mm = it->value("margin", p.margin_mm);
        p.rows = it->value("rows", p.rows);
        p.tracks = it->value("tracks", p.tracks);
    }
    prefs.reopen = j.value("reopen", true);
    prefs.write_back = j.value("autosaveOriginals", true);
    prefs.every_step = j.value("autosaveEveryStep", false);
    auto seconds = j.value("autosaveSeconds", 60);
    if (seconds >= 0)
        prefs.autosave_seconds = unsigned(seconds);
    prefs.physical_width = j.value("brushUnit", "px") == "mm";
    prefs.exponential_size = j.value("exponentialBrushSize", false);
    prefs.history.enabled = j.value("undoNonCanvas", false);
    prefs.history.classes = j.value("undoClasses", HistoryOptions::all) & HistoryOptions::all;
    if (j.contains("pressureIR"))
        prefs.ir_settings = decode_ir(j.at("pressureIR"));
    if (j.contains("pressureIRDefault"))
        prefs.ir_default = decode_ir(j.at("pressureIRDefault"));
    prefs.brush_size_base =
        std::clamp(j.value("brushSizeBase", 1.20), SizeSteps::minimum_base, SizeSteps::maximum_base);
    auto read_curves = [&](const char* key, auto& target) {
        auto found = j.find(key);
        if (found == j.end())
            return;
        for (const auto& profile : *found) {
            brush::Graph points;
            for (auto& p : profile.at("points"))
                points.points.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
            ui::TabletModel device{profile.at("vendor").get<unsigned>(), profile.value("product", 0u)};
            target.try_emplace(device, std::move(points));
        }
    };
    read_curves("pressureCurves", prefs.pressure_curves);
    read_curves("tiltCurves", prefs.tilt_curves);
    if (auto found = j.find("penEraserButtons"); found != j.end() && found->is_array())
        for (const auto& raw : *found) {
            const auto buttons = raw.value("mask", 0u);
            if (buttons <= 3)
                prefs.eraser_buttons[{raw.at("vendor").get<unsigned>(), raw.value("product", 0u)}] = buttons;
        }
    prefs.bridge_drag_gaps = j.value("bridgeDragGaps", true);
    prefs.normalize_sut_multiply = j.value("normalizeSutMultiply", false);
    prefs.implicit_canvas = j.value("useCanvasWithoutSelection", false);
    prefs.canvas_antialias = j.value("canvasAntialias", true);
    prefs.paper_guides = j.value("paperGuides", true);
    if (auto it = j.find("referenceControls"); it != j.end() && it->is_object()) {
        auto& controls = prefs.reference_controls;
        controls.rotate_drag = it->value("rotateDrag", false);
        controls.click_center = it->value("clickCenter", true);
        controls.keep_ratio = it->value("keepRatio", false);
        controls.touch_move = it->value("touchMove", false);
        controls.touch_scale = it->value("touchScale", false);
        controls.touch_rotate = it->value("touchRotate", false);
    }
    if (auto scope = j.find("modifierScope"); scope != j.end() && scope->is_number_unsigned() && *scope < 6)
        prefs.modifier_scope = scope->get<std::size_t>();
    auto selection = j.value("lineSelection", 0x321u);
    if (selection == 0x322 || selection == 0x324)
        prefs.line_selection = selection;
    prefs.auto_shadow = j.value("autoShadowBoundary", true);
    prefs.shadow_tool = j.value("shadowClickTool", prefs.shadow_tool);
    prefs.live_antialias = j.value("liveAntialias", true);
    prefs.film_cache = j.value("backgroundFilm", true);
    prefs.motion_shadow = j.value("motionShowShadow", true);
    prefs.motion_playhead = j.value("motionStartAtPlayhead", true);
    prefs.gpu_exposures = j.value("gpuExposures", prefs.gpu_exposures);
    prefs.exposure_cache = unsigned(std::clamp(j.value("backgroundExposures", int(prefs.exposure_cache)), 0, 2));
    if (auto it = j.find("renderCache"); it != j.end()) {
        auto& c = prefs.cache_policy;
        const auto bytes = [&](const char* key) {
            if (!it->contains(key))
                return std::uint64_t{};
            const auto& value = it->at(key);
            if (!value.is_number_unsigned())
                throw std::invalid_argument("cache.number");
            return value.get<std::uint64_t>();
        };
        c.film = bytes("filmBytes");
        c.exposures = bytes("exposureBytes");
        c.thumbnails = bytes("thumbnailBytes");
        c.all_tracks = it->value("allTracks", true);
        if (it->contains("lookahead"))
            c.lookahead = unsigned(std::min<std::uint64_t>(bytes("lookahead"), UINT_MAX));
        auto dir = it->value("directory", "");
        if (dir.find('\0') == dir.npos && path_of(dir).is_absolute())
            c.directory = path_of(dir);
    }
    prefs.extra_onions = unsigned(std::clamp(j.value("onionExtraLimit", 3), 3, 5));
    if (auto it = j.find("hoverPicker"); it != j.end() && it->is_object()) {
        auto& pick = prefs.hover;
        pick.scope = unsigned(std::clamp(it->value("targetLayers", 0), 0, 5));
        pick.diameter = unsigned(std::clamp(it->value("diameter", int(pick.diameter)), 1, 2048));
        pick.nearest = it->value("nearest", false);
        pick.light = it->value("planeLight", true);
        pick.omit_self = it->value("omitSelf", false);
        pick.omit_draft = it->value("omitDraft", false);
        pick.omit_locked = it->value("omitLocked", false);
        pick.omit_text = it->value("omitText", false);
        pick.omit_paper = it->value("omitPaper", true);
        pick.omit_balloons = it->value("omitBalloons", false);
    }
    if (j.contains("onionSteps")) {
        const auto selected = j.at("onionSteps").get<std::set<int>>();
        unsigned previous{}, next{};
        prefs.onion_steps.clear();
        for (auto n : selected) {
            if (!n || n == INT_MIN || (n < -5 && previous++ >= 5) || (n > 5 && next++ >= 5))
                continue;
            prefs.onion_steps.insert(n);
        }
    }
    prefs.numbering = j.value("animationNumbering", "appearance") == std::string("keyNumber")
                          ? NumberingOrder::KeyNumber
                          : NumberingOrder::Appearance;
    prefs.all_tracks = j.value("showOtherTracks", true);
    prefs.background_opacity = unsigned(std::clamp(j.value("otherTrackOpacity", 100), 0, 100));
    prefs.timeline_thumbnails = j.value("timelineThumbnails", true);
    prefs.timeline_edits = j.value("timelineEditMode", false);
    prefs.timeline_solo = j.value("timelineSolo", false);
    if (auto it = j.find("lightTable"); it != j.end()) {
        auto& o = prefs.table;
        auto read_value = [&](const char* key, unsigned fallback) {
            return unsigned(std::clamp(it->value(key, int(fallback)), 0, 100));
        };
        o.neighbors = read_value("neighbors", o.neighbors);
        o.initial = read_value("startPercent", o.initial);
        o.decrease = read_value("decreasePercent", o.decrease);
        o.clear = it->value("clearBeforeRegister", false);
        o.automatic = it->value("automaticOpacity", true);
        o.multiply = it->value("multiply", true);
        o.see_through = it->value("transparentOverlap", false);
        o.quality = it->value("qualityTransform", false);
        o.original = it->value("includeOriginal", false);
        o.through_on_flip = it->value("throughOnFlip", false);
    }
    if (auto anchors = j.find("paperAlignment"); anchors != j.end() && anchors->is_object()) {
        auto read_anchor = [&](const char* key, PaperAnchor& anchor) {
            auto value = anchors->find(key);
            if (value != anchors->end() && value->is_number_integer() && *value >= 0 && *value < 9)
                anchor = static_cast<PaperAnchor>(value->get<unsigned>());
        };
        read_anchor("light", prefs.paper_alignment.light);
        read_anchor("video", prefs.paper_alignment.video);
        read_anchor("image", prefs.paper_alignment.image);
        read_anchor("track", prefs.paper_alignment.track);
    }
    prefs.four_point = j.value("pickAlignmentLandmarks", false);
    prefs.drag_align = j.value("liveRegistration", true);
    prefs.skip_align_preview = j.value("skipRegistrationPreview", false);
    prefs.direct_half = j.value("directHalfInbetween", false);
    if (auto it = j.find("inbetweenRatios"); it != j.end() && it->is_array()) {
        std::vector<std::string> ratios;
        for (const auto& entry : *it) {
            if (!entry.is_string())
                continue;
            auto ratio = InbetweenRatios::canonical(entry.get_ref<const std::string&>());
            if (ratio && std::ranges::find(ratios, *ratio) == ratios.end())
                ratios.push_back(*ratio);
            if (ratios.size() == InbetweenRatios::limit)
                break;
        }
        if (!ratios.empty())
            prefs.inbetween.values = std::move(ratios);
    }
    prefs.keep_all_previews = j.value("keepAllPreviews", prefs.keep_all_previews);
    if (j.contains("savedMinimumLineWidth") && !j.at("savedMinimumLineWidth").is_null())
        prefs.saved_minimum_width = j.at("savedMinimumLineWidth").get<bool>();
    if (j.contains("glass")) {
        const auto& object = j.at("glass");
        const auto placement = object.value("placement", "panels");
        if (placement == "off")
            prefs.placement = GlassPlacement::Off;
        else if (placement == "overlays")
            prefs.placement = GlassPlacement::Overlays;
        else if (placement != "panels")
            throw std::invalid_argument("Invalid glass placement");
        auto& g = prefs.glass;
        g.frost = object.value("frost", g.frost);
        g.control_blur = object.value("controlBlur", g.control_blur);
        g.control_opacity = object.value("controlOpacity", g.control_opacity);
        g.dispersion = object.value("dispersion", g.dispersion);
        g.caustic = object.value("caustic", g.caustic);
        g.bevel = object.value("bevel", g.bevel);
        g.tension = object.value("tension", g.tension);
        g.wavelengths = object.value("wavelengths", g.wavelengths);
        validate(g);
    }
    return prefs;
}
int CutWindow::last_tracks(const fs::path& path) {
    try {
        const auto settings = read_settings(path);
        const auto count = settings.value("cutTracks", 1);
        if (count >= 1 && count <= score_max_layers)
            return count;
    } catch (const std::exception&) {
        // An unreadable preference must not prevent creating a cut.
    }
    return 1;
}
void CutWindow::remember_tracks(const fs::path& path, int count) {
    if (path.empty() || count < 1 || count > score_max_layers)
        return;
    auto settings = read_settings(path);
    settings["application"] = "STAR";
    settings["cutTracks"] = count;
    write_settings(path, settings);
}
void Preferences::save_ir(const fs::path& path) const {
    auto settings = read_settings(path);
    settings["application"] = "STAR";
    settings["pressureIR"] = encode_ir(ir_settings);
    settings["pressureIRDefault"] = encode_ir(ir_default);
    write_settings(path, settings);
}
void Preferences::save_colors(const fs::path& path) const {
    auto j = read_settings(path);
    j["application"] = "STAR";
    j["liquid"]["favoriteColors"] = liquid.favorites;
    j["traceColors"] = trace_colors;
    write_settings(path, j);
}
void Preferences::save(const fs::path& path) const {
    if (!held.empty()) {
        auto persistent = *this;
        persistent.held.clear();
        for (const auto& [area, before] : held)
            persistent.restore(area, *before);
        persistent.save(path);
        return;
    }
    if (path.empty())
        throw std::invalid_argument("No application settings directory");
    auto record = config::encode_preferences(*this, read_settings(path));
    record["cspTools"] = utf8(csp_tools);
    record["cspMaterials"] = utf8(csp_materials);
    write_settings(path, record);
}
Json config::encode_preferences(const Preferences& p, Json j) {
    validate(p.glass);
    j["application"] = "STAR";
    j["language"] = p.language;
    j["pluginSettings"] = Json::object();
    for (auto& [id, record] : p.plugin_preferences)
        j["pluginSettings"][id] = Json::parse(record);
    if (!p.backup_folder.empty())
        j["backupFolder"] = utf8(p.backup_folder);
    j["traceColors"] = p.trace_colors;
    auto& l = j["liquid"];
    l["pageReturn"] = p.liquid.page_return == PageReturn::Sequential ? "pages"
                      : p.liquid.page_return == PageReturn::Direct   ? "direct"
                                                                     : "stay";
    l["singleExposureStage"] = p.liquid.single_stage;
    l["stageSuffixes"] = p.liquid.suffixes;
    l["showBackground"] = p.liquid.show_background;
    l["subtools"] = p.liquid.subtools;
    l["groupOrder"] = p.liquid.group_order;
    l["childOrder"] = p.liquid.child_order;
    l["tools"] = p.liquid.tools;
    l["presets"] = p.liquid.presets;
    l["touch"] = p.liquid.touch == TouchPolicy::Off ? "off" : p.liquid.touch == TouchPolicy::Draw ? "draw" : "pen";
    l["fingerTaps"] = p.liquid.taps == FingerTaps::Disabled       ? "off"
                      : p.liquid.taps == FingerTaps::PreviousNext ? "drawings"
                                                                  : "history";
    l["pencilDoubleTap"] = p.liquid.pencil == PencilTap::Disabled ? "off"
                           : p.liquid.pencil == PencilTap::Cycle  ? "cycle"
                                                                  : "eraser";
    l["rotate"] = p.liquid.rotate;
    l["quickFit"] = p.liquid.quick_fit;
    l["clipboard"] = p.liquid.clipboard;
    l["swipeToDraft"] = p.liquid.draft_swipe;
    l["workspaceSwipe"] = p.liquid.workspace_swipe;
    l["draftAction"] = p.liquid.draft == DraftAction::Layer   ? "layer"
                       : p.liquid.draft == DraftAction::Track ? "track"
                                                              : "switch";
    l["rapid"] = p.liquid.rapid;
    l["reduceMotion"] = p.liquid.reduce_motion;
    l["favoriteColors"] = p.liquid.favorites;
    j["floatingDock"] = p.snap == DockSnap::Free ? "free" : p.snap == DockSnap::Immediate ? "instant" : "hold";
    j["light"] = p.light;
    using Tone = WorkspaceAppearance::Sheet;
    j["drawingPlanes"] = p.default_planes;
    j["drawingSwatches"] = p.trace_palette;
    auto& style = j["workspaceAppearance"];
    if (!style.is_object())
        style = Json::object();
    style["sheet"] = p.appearance.sheet == Tone::Light    ? "light"
                     : p.appearance.sheet == Tone::Dark   ? "dark"
                     : p.appearance.sheet == Tone::Custom ? "custom"
                                                          : "follow";
    style["paper"] = p.appearance.paper;
    style["opacity"] = p.appearance.opacity;
    style["systemTheme"] = p.appearance.system_theme;
    style["darkGlassRGB"] = p.appearance.glass_rgb[0];
    style["lightGlassRGB"] = p.appearance.glass_rgb[1];
    style["darkGlassOpacity"] = p.appearance.glass_alpha[0];
    style["lightGlassOpacity"] = p.appearance.glass_alpha[1];
    style["lockOrientation"] = p.appearance.lock_orientation;
    style["cropX"] = p.appearance.crop_x;
    style["cropY"] = p.appearance.crop_y;
    style["cropZoom"] = p.appearance.crop_zoom;
    style["blur"] = p.appearance.blur;
    style["overlay"] = p.appearance.overlay;
    style["overlayOpacity"] = p.appearance.overlay_opacity;
    style["filmSize"] = p.appearance.film_size;
    style["layerSize"] = p.appearance.layer_size;
    style["timelineSize"] = p.appearance.timeline_size;
    style["gallerySize"] = p.appearance.gallery_size;
    style["cropFilm"] = p.appearance.crop_film;
    style["cropTimeline"] = p.appearance.crop_timeline;
    style["cropLayers"] = p.appearance.crop_layers;
    style["cropGallery"] = p.appearance.crop_gallery;
    if (WorkspaceAppearance::managed_image(p.appearance.background)) {
        style["background"] = p.appearance.background;
        style["name"] = p.appearance.name;
    } else {
        style.erase("background");
        style.erase("name");
    }
    j["vertical"] = p.vertical;
    j["vsync"] = p.vsync;
    j["suggestMissingDrawings"] = p.suggest_mapping;
    j["cursors"] = {{"shape", p.cursors.shape},
                    {"tiny", p.cursors.tiny},
                    {"dynamics", p.cursors.dynamics},
                    {"direction", p.cursors.direction},
                    {"nativeTip", p.cursors.platform},
                    {"hover", p.cursors.hover},
                    {"hideDrawing", p.cursors.hide_drawing}};
    j["trackpad"] = {
        {"pan", p.trackpad_pan}, {"zoom", p.trackpad_zoom}, {"rotate", p.trackpad_rotate}, {"swipe", p.trackpad_swipe}};
    j["slideFill"] = {{"enabled", p.slide_fill},
                      {"overwrite", p.fill_over},
                      {"bridge", bool(p.bucket.close_gap_on)},
                      {"gap", p.bucket.close_gap_distance_px},
                      {"margin", p.bucket.color_margin},
                      {"stopLeak", bool(p.bucket.stop_if_leaked)},
                      {"separated", bool(p.bucket.fill_separated)},
                      {"lightLine", bool(p.bucket.use_light_line)},
                      {"lightColor", bool(p.bucket.use_light_color)}};
    const auto& o = p.finish_export;
    j["finishExport"] = {{"format", int(o.format)},
                         {"groups", o.selected},
                         {"white", o.white},
                         {"zip", o.zip},
                         {"margins", o.margins},
                         {"skipEmpty", o.skip_empty},
                         {"exposedOnly", o.exposed},
                         {"enabledOnly", o.enabled},
                         {"tsf", o.core_sheet},
                         {"sheetImages", o.sheet_images},
                         {"compressed", o.compressed},
                         {"png16", o.png16},
                         {"pal", o.pal},
                         {"interlaced", o.interlaced},
                         {"jpegQuality", o.jpeg_quality}};
    for (const auto& s : o.style)
        j["finishExport"]["profiles"].push_back({{"include", s.include},
                                                 {"vectors", int(s.vectors)},
                                                 {"vectorLevel", s.vector_level},
                                                 {"rasterLevel", s.raster_level},
                                                 {"binary", s.binary_raster},
                                                 {"changeMain", s.change_main},
                                                 {"main", s.main_color},
                                                 {"join", s.join},
                                                 {"gap", s.gap_mm}});
    const auto& movie = p.video_export;
    j["motionExport"] = {{"format", int(movie.format)},
                         {"width", movie.output.width},
                         {"height", movie.output.height},
                         {"resample", int(movie.output.filter)},
                         {"kbps", movie.output.kbps},
                         {"encoder", int(movie.output.encoder)},
                         {"quality", movie.output.quality},
                         {"lossless", movie.output.lossless},
                         {"ask", movie.ask},
                         {"playbackOnly", movie.range},
                         {"timelineSource", movie.timeline},
                         {"showShadow", movie.show_shadow},
                         {"audio", movie.sound},
                         {"video", movie.underlay},
                         {"folder", movie.folder},
                         {"layers", movie.layers},
                         {"lo", movie.lo},
                         {"base", movie.base},
                         {"directory", utf8(movie.directory)},
                         {"bookmark", movie.bookmark}};
    j["copyReferences"] = p.store_references;
    j["print"] = {{"paper", int(p.page.paper)}, {"landscape", p.page.landscape}, {"fit", p.page.fit},
                  {"frames", p.page.frames},    {"margin", p.page.margin_mm},    {"rows", p.page.rows},
                  {"tracks", p.page.tracks}};
    j["reopen"] = p.reopen;
    j["autosaveOriginals"] = p.write_back;
    j["autosaveEveryStep"] = p.every_step;
    j["autosaveSeconds"] = p.autosave_seconds;
    j["brushUnit"] = p.physical_width ? "mm" : "px";
    j["exponentialBrushSize"] = p.exponential_size;
    j["undoNonCanvas"] = p.history.enabled;
    j["undoClasses"] = p.history.classes;
    j["brushSizeBase"] = p.brush_size_base;
    j["pressureIR"] = encode_ir(p.ir_settings);
    j["pressureIRDefault"] = encode_ir(p.ir_default);
    auto save_curves = [&](const char* name, const auto& profiles) {
        auto& response = j[name];
        response = Json::array();
        for (const auto& [id, curve] : profiles) {
            Json points = Json::array();
            for (auto q : curve.response.points)
                points.push_back({q.x, q.y});
            response.push_back({{"vendor", id.vendor}, {"points", std::move(points)}});
            if (id.product)
                response.back()["product"] = id.product;
        }
    };
    auto& buttons = j["penEraserButtons"];
    buttons = Json::array();
    for (const auto& [model, mask] : p.eraser_buttons)
        buttons.push_back({{"vendor", model.vendor}, {"product", model.product}, {"mask", mask}});
    save_curves("pressureCurves", p.pressure_curves);
    save_curves("tiltCurves", p.tilt_curves);
    j["bridgeDragGaps"] = p.bridge_drag_gaps;
    j["normalizeSutMultiply"] = p.normalize_sut_multiply;
    j["useCanvasWithoutSelection"] = p.implicit_canvas;
    j["canvasAntialias"] = p.canvas_antialias;
    j["paperGuides"] = p.paper_guides;
    const auto& controls = p.reference_controls;
    j["referenceControls"] = {{"rotateDrag", controls.rotate_drag}, {"clickCenter", controls.click_center},
                              {"keepRatio", controls.keep_ratio},   {"touchMove", controls.touch_move},
                              {"touchScale", controls.touch_scale}, {"touchRotate", controls.touch_rotate}};
    j["modifierScope"] = p.modifier_scope;
    j["lineSelection"] = p.line_selection;
    j["autoShadowBoundary"] = p.auto_shadow;
    j["shadowClickTool"] = p.shadow_tool;
    j["liveAntialias"] = p.live_antialias;
    j["backgroundFilm"] = p.film_cache;
    j["motionShowShadow"] = p.motion_shadow;
    j["motionStartAtPlayhead"] = p.motion_playhead;
    j["gpuExposures"] = p.gpu_exposures;
    j["backgroundExposures"] = p.exposure_cache;
    j["renderCache"] = {{"filmBytes", p.cache_policy.film},
                        {"exposureBytes", p.cache_policy.exposures},
                        {"thumbnailBytes", p.cache_policy.thumbnails},
                        {"directory", utf8(p.cache_policy.directory)},
                        {"lookahead", p.cache_policy.lookahead},
                        {"allTracks", p.cache_policy.all_tracks}};
    j["onionExtraLimit"] = p.extra_onions;
    j["hoverPicker"] = {{"targetLayers", p.hover.scope},
                        {"diameter", p.hover.diameter},
                        {"nearest", p.hover.nearest},
                        {"planeLight", p.hover.light},
                        {"omitSelf", p.hover.omit_self},
                        {"omitDraft", p.hover.omit_draft},
                        {"omitLocked", p.hover.omit_locked},
                        {"omitText", p.hover.omit_text},
                        {"omitPaper", p.hover.omit_paper},
                        {"omitBalloons", p.hover.omit_balloons}};
    j["onionSteps"] = p.onion_steps;
    j["animationNumbering"] = p.numbering == NumberingOrder::KeyNumber ? "keyNumber" : "appearance";
    j["showOtherTracks"] = p.all_tracks;
    j["otherTrackOpacity"] = p.background_opacity;
    j["timelineThumbnails"] = p.timeline_thumbnails;
    j["timelineEditMode"] = p.timeline_edits;
    j["timelineSolo"] = p.timeline_solo;
    j["lightTable"] = {{"neighbors", p.table.neighbors},
                       {"startPercent", p.table.initial},
                       {"decreasePercent", p.table.decrease},
                       {"clearBeforeRegister", p.table.clear},
                       {"automaticOpacity", p.table.automatic},
                       {"multiply", p.table.multiply},
                       {"transparentOverlap", p.table.see_through},
                       {"qualityTransform", p.table.quality},
                       {"includeOriginal", p.table.original},
                       {"throughOnFlip", p.table.through_on_flip}};
    j["paperAlignment"] = {{"light", unsigned(p.paper_alignment.light)}, {"video", unsigned(p.paper_alignment.video)},
                           {"image", unsigned(p.paper_alignment.image)}, {"track", unsigned(p.paper_alignment.track)}};
    j["pickAlignmentLandmarks"] = p.four_point;
    j["liveRegistration"] = p.drag_align;
    j["skipRegistrationPreview"] = p.skip_align_preview;
    j["directHalfInbetween"] = p.direct_half;
    j["inbetweenRatios"] = p.inbetween.values;
    j["keepAllPreviews"] = p.keep_all_previews;
    if (p.saved_minimum_width)
        j["savedMinimumLineWidth"] = *p.saved_minimum_width;
    else
        j.erase("savedMinimumLineWidth");
    auto& material = j["glass"];
    material["placement"] = p.placement == GlassPlacement::Panels     ? "panels"
                            : p.placement == GlassPlacement::Overlays ? "overlays"
                                                                      : "off";
    material["frost"] = p.glass.frost;
    material["controlBlur"] = p.glass.control_blur;
    material["controlOpacity"] = p.glass.control_opacity;
    material["dispersion"] = p.glass.dispersion;
    material["caustic"] = p.glass.caustic;
    material["bevel"] = p.glass.bevel;
    material["tension"] = p.glass.tension;
    material["wavelengths"] = p.glass.wavelengths;
    return j;
}
namespace {
void check(bool ok) {
    if (!ok)
        throw std::invalid_argument("Invalid workspace");
}
ui::Id number(const Json& j) {
    check(j.is_number_unsigned());
    return j.get<ui::Id>();
}
float coordinate(const Json& j) {
    check(j.is_number());
    const auto n = j.get<float>();
    check(std::isfinite(n));
    return n;
}
Json write_bar(const BarItems& entries) {
    auto items = Json::array();
    for (const auto& e : entries) {
        switch (e.kind) {
        case BarKind::Action:
            items.push_back({{"command", e.action}});
            break;
        case BarKind::Tool:
            items.push_back({{"tool", e.action}, {"subtool", e.subtool}});
            break;
        case BarKind::Colors:
            items.push_back({{"colors", e.colors}, {"active", e.active}});
            break;
        case BarKind::Divider:
            items.push_back({{"divider", true}});
            break;
        }
    }
    return items;
}
BarItems read_bar(const Json& entries) {
    check(entries.is_array());
    BarItems items;
    for (auto& source : entries) {
        check(source.is_object());
        BarItem entry;
        if (source.contains("colors")) {
            entry.kind = BarKind::Colors;
            auto& colors = source.at("colors");
            check(colors.is_array() && !colors.empty());
            for (auto& i : colors) {
                check(i.is_number_unsigned() && i.get<std::uint64_t>() <= 0xffffffu);
                entry.colors.push_back(i.get<unsigned>());
            }
            entry.active = source.value("active", std::size_t{});
            check(entry.active < entry.colors.size());
        } else if (source.value("divider", false))
            entry.kind = BarKind::Divider;
        else {
            const bool tool = source.contains("tool");
            entry.kind = tool ? BarKind::Tool : BarKind::Action;
            entry.action = source.at(tool ? "tool" : "command").get<std::string>();
            check(!entry.action.empty());
            if (tool)
                entry.subtool = source.value("subtool", "");
        }
        items.push_back(std::move(entry));
    }
    return items;
}
Json encode_layout(const StudioLayout& layout) {
    const auto& s = layout.dock.state();
    Json nodes = Json::array(), panels = Json::array(), floats = Json::array();
    for (const auto& [id, n] : s.nodes) {
        Json entry{{"id", id},
                   {"fold", n.fold == ui::DockFold::Open    ? "open"
                            : n.fold == ui::DockFold::Icons ? "icons"
                                                            : "hidden"}};
        if (n.split()) {
            entry["axis"] = n.axis == ui::Axis::Horizontal ? "x" : "y";
            entry["first"] = n.first;
            entry["second"] = n.second;
            entry["share"] = n.fraction;
        } else {
            entry["tabs"] = n.tabs;
            entry["active"] = n.active;
        }
        nodes.push_back(std::move(entry));
    }
    for (const auto& f : s.floats) {
        auto b = f.bounds;
        Json floating{{"root", f.root}, {"box", {b.x, b.y, b.w, b.h}}};
        if (f.desktop)
            floating["desktop"] = {f.desktop->x, f.desktop->y};
        floats.push_back(std::move(floating));
    }
    for (const auto& [id, v] : layout.panels) {
        if (!layout.dock.stack(id) && !layout.orbs.contains(id) && !layout.in_main(id))
            continue;
        Json e{{"id", id},
               {"type", panel_type(v.kind).key},
               {"compact", v.compact},
               {"vertical", v.vertical},
               {"sliderLeft", v.slider_left},
               {"allTicks", v.all_ticks},
               {"scroll", v.scroll}};
        if (v.kind == Panel::Extension) {
            e["pluginOwner"] = v.plugin_owner;
            e["pluginPanel"] = v.plugin_panel;
        }
        if (v.kind == Panel::Subtools && !v.toolbox.empty())
            e["pinnedToolbox"] = v.toolbox;
        if (v.kind == Panel::ToolDetail && !v.detail_section.empty())
            e["propertySection"] = v.detail_section;
        if (v.kind == Panel::Properties && v.show_categories)
            e["propertyCategories"] = true;
        if (v.keep_in_focus)
            e["keepInFocus"] = true;
        if (v.kind == Panel::Document && v.independent_document)
            e["independentDocument"] = true;
        if (auto it = layout.orbs.find(id); it != layout.orbs.end()) {
            const auto& ball = it->second;
            e["orb"] = {{"relative", {ball.relative.x, ball.relative.y}},
                        {"radius", ball.radius},
                        {"open", ball.open},
                        {"edge", int(ball.edge)}};
            if (ball.role != OrbRole::Panel)
                e["orb"]["role"] = unsigned(ball.role);
            if (ball.attached)
                e["orb"]["parent"] = ball.attached;
            if (ball.pager_vertical)
                e["orb"]["verticalPager"] = true;
            if (layout.standard_pager == id)
                e["orb"]["standardPager"] = true;
            if (ball.panel_size.x > 0 && ball.panel_size.y > 0)
                e["orb"]["panelSize"] = {ball.panel_size.x, ball.panel_size.y};
            if (!ball.tool_group.empty() && v.kind == Panel::Tools)
                e["orb"]["toolGroup"] = ball.tool_group;
        }
        if (v.kind == Panel::LightTable) {
            e["controlsOpen"] = v.light_expanded;
            e["foldLocal"] = v.light_folded[0];
            e["foldShared"] = v.light_folded[1];
        }
        if (v.kind == Panel::Filmstrip) {
            if (!v.film_category.empty())
                e["filmCategory"] = v.film_category;
            if (v.reverse_films)
                e["filmReverse"] = true;
        }
        if (v.kind == Panel::Timing) {
            e["timeZoom"] = v.zoom;
            e["span"] = v.frame_span;
            e["visiblePlayback"] = v.play_visible;
        }
        if (v.kind == Panel::Channels)
            e["model"] = model_names[unsigned(v.model)];
        if (v.kind == Panel::Subview) {
            e["imageId"] = v.image_id;
            e["syncScroll"] = v.sync_view;
            e["includeSubfolders"] = v.include_subfolders;
            e["allProjects"] = v.all_projects;
            e["rotation"] = v.rotation;
            e["mirrorX"] = v.mirror_x;
            e["mirrorY"] = v.mirror_y;
            e["content"] = unsigned(v.subview_mode);
            e["pickColor"] = v.pick_color;
            e["registerColor"] = v.register_color;
            e["zoom"] = v.zoom;
            e["pan"] = {v.pan.x, v.pan.y};
        }
        panels.push_back(std::move(e));
    }
    auto bars = Json{{"showSelection", layout.bars.show_selection}};
    if (layout.bars.main)
        bars["main"] = write_bar(*layout.bars.main);
    if (layout.bars.selection)
        bars["selection"] = write_bar(*layout.bars.selection);
    if (layout.metric)
        bars["brushUnit"] = *layout.metric ? "mm" : "px";
    return {{"root", s.root},
            {"commandBars", std::move(bars)},
            {"nodes", std::move(nodes)},
            {"floats", std::move(floats)},
            {"panels", std::move(panels)},
            {"mainTabs", layout.main_tabs},
            {"frontDocument", layout.front_document},
            {"rulers", layout.rulers},
            {"tabs", layout.tabs},
            {"touchShortcutsConfigured", true},
            {"modifierOrbConfigured", true},
            {"lightOrbConfigured", true},
            {"independentFlippers", true},
            {"compactPagerSize", {layout.compact_pager_size.x, layout.compact_pager_size.y}},
            {"liquid", layout.liquid}};
}
StudioLayout decode_layout(const Json& j) {
    StudioLayout layout;
    ui::DockState state;
    state.nodes.clear();
    state.root = number(j.at("root"));
    layout.liquid = j.value("liquid", false);
    if (auto it = j.find("commandBars"); it != j.end()) {
        check(it->is_object());
        layout.bars.show_selection = it->value("showSelection", true);
        if (it->contains("main"))
            layout.bars.main = read_bar(it->at("main"));
        if (it->contains("selection"))
            layout.bars.selection = read_bar(it->at("selection"));
        if (it->contains("brushUnit")) {
            const auto unit = it->at("brushUnit").get<std::string>();
            check(unit == "mm" || unit == "px");
            layout.metric = unit == "mm";
        }
    }
    if (auto item = j.find("compactPagerSize"); item != j.end()) {
        check(item->is_array() && item->size() == 2);
        layout.compact_pager_size = {coordinate(item->at(0)), coordinate(item->at(1))};
        check(layout.compact_pager_size.x > 0 && layout.compact_pager_size.y > 0);
    }
    layout.rulers = j.value("rulers", true);
    layout.tabs = j.value("tabs", true);
    check(j.at("nodes").is_array() && j.at("panels").is_array() && j.at("floats").is_array());
    for (const auto& e : j.at("nodes")) {
        ui::DockNode n;
        auto fold = e.at("fold").get<std::string>();
        if (fold == "icons")
            n.fold = ui::DockFold::Icons;
        else if (fold == "hidden")
            n.fold = ui::DockFold::Hidden;
        else
            check(fold == "open");
        if (e.contains("axis")) {
            auto axis = e.at("axis").get<std::string>();
            check((axis == "x" || axis == "y") && !e.contains("tabs"));
            n.axis = axis == "x" ? ui::Axis::Horizontal : ui::Axis::Vertical;
            n.first = number(e.at("first"));
            n.second = number(e.at("second"));
            check(n.first && n.second);
            n.fraction = coordinate(e.at("share"));
        } else {
            check(e.at("tabs").is_array());
            for (auto& v : e.at("tabs"))
                n.tabs.push_back(number(v));
            n.active = number(e.at("active"));
        }
        check(state.nodes.emplace(number(e.at("id")), std::move(n)).second);
    }
    for (const auto& f : j.at("floats")) {
        auto& b = f.at("box");
        check(b.is_array() && b.size() == 4);
        ui::DockFloat frame{
            number(f.at("root")), {coordinate(b[0]), coordinate(b[1]), coordinate(b[2]), coordinate(b[3])}, {}};
        if (f.contains("desktop")) {
            const auto& origin = f.at("desktop");
            check(origin.is_array() && origin.size() == 2);
            frame.desktop = ui::Point{coordinate(origin[0]), coordinate(origin[1])};
        }
        state.floats.push_back(frame);
    }
    for (const auto& p : j.at("panels")) {
        auto type = p.at("type").get<std::string>();
        auto known = panel_types(true);
        auto it = std::ranges::find_if(known, [&](const auto& t) { return type == t.key; });
        check(it != known.end());
        PanelView view{it->kind};
        if (view.kind == Panel::Extension) {
            view.plugin_owner = p.value("pluginOwner", "");
            view.plugin_panel = p.value("pluginPanel", "");
            check(view.plugin_owner.size() <= 128 && view.plugin_panel.size() <= 128);
        }
        view.keep_in_focus = p.value("keepInFocus", false);
        view.independent_document = view.kind == Panel::Document && p.value("independentDocument", false);
        view.compact = p.value("compact", false);
        view.vertical = p.value("vertical", false);
        view.slider_left = p.value("sliderLeft", false);
        view.all_ticks = p.value("allTicks", false);
        view.scroll = coordinate(p.at("scroll"));
        check(view.scroll >= 0);
        // Only an explicit pin suppresses following the active tool.
        if (view.kind == Panel::Subtools)
            view.toolbox = p.value("pinnedToolbox", "");
        if (view.kind == Panel::ToolDetail)
            view.detail_section = p.value("propertySection", "");
        if (view.kind == Panel::Properties)
            view.show_categories = p.value("propertyCategories", false);
        if (view.kind == Panel::LightTable) {
            view.light_expanded = p.value("controlsOpen", true);
            view.light_folded = {p.value("foldLocal", false), p.value("foldShared", false)};
        }
        if (view.kind == Panel::Filmstrip) {
            view.film_category = p.value("filmCategory", "");
            view.reverse_films = p.value("filmReverse", false);
        }
        if (view.kind == Panel::Timing) {
            view.frame_span = p.value("span", std::size_t{});
            view.play_visible = p.value("visiblePlayback", false);
            view.zoom = p.value("timeZoom", 1.);
            check(std::isfinite(view.zoom) && view.zoom > 0);
        }
        if (view.kind == Panel::Channels) {
            auto model = p.value("model", "HSV");
            auto it = std::ranges::find(model_names, model);
            check(it != model_names.end());
            view.model = ColorModel(it - model_names.begin());
        }
        if (view.kind == Panel::Subview) {
            view.image_id = p.value("imageId", std::uint64_t{});
            view.sync_view = p.value("syncScroll", false);
            view.include_subfolders = p.value("includeSubfolders", true);
            view.all_projects = p.value("allProjects", false);
            view.rotation = std::remainder(p.value("rotation", 0.), 360.);
            check(std::isfinite(view.rotation));
            view.mirror_x = p.value("mirrorX", false);
            view.mirror_y = p.value("mirrorY", false);
            auto sub = p.value("content", 0u);
            check(sub <= unsigned(SubviewMode::Video));
            view.subview_mode = SubviewMode(sub);
            view.pick_color = p.value("pickColor", false);
            view.register_color = p.value("registerColor", false);
            view.zoom = p.value("zoom", 1.);
            check(std::isfinite(view.zoom) && view.zoom > 0);
            if (p.contains("pan")) {
                auto& pan = p.at("pan");
                check(pan.is_array() && pan.size() == 2);
                view.pan = {coordinate(pan[0]), coordinate(pan[1])};
            }
        }
        if (p.contains("orb")) {
            const auto& b = p.at("orb");
            auto& relative = b.at("relative");
            auto edge = number(b.at("edge"));
            check(edge >= unsigned(ui::DockEdge::Left) && edge <= unsigned(ui::DockEdge::Below));
            OrbPlacement ball{{coordinate(relative.at(0)), coordinate(relative.at(1))},
                              coordinate(b.at("radius")),
                              ui::DockEdge(edge),
                              b.value("open", false)};
            const auto role = b.value("role", 0u);
            check(role <= unsigned(OrbRole::Draft));
            ball.role = OrbRole(role);
            ball.attached = b.contains("parent") ? number(b.at("parent")) : 0;
            ball.pager_vertical = b.value("verticalPager", false);
            if (b.value("standardPager", false)) {
                check(!layout.standard_pager && ball.pager() && !ball.attached);
                layout.standard_pager = number(p.at("id"));
            }
            check(ball.role == OrbRole::Panel ||
                  (ball.pager() ? view.kind == Panel::Timing : view.kind == Panel::Commands));
            if (b.contains("panelSize")) {
                const auto& size = b.at("panelSize");
                check(size.is_array() && size.size() == 2);
                ball.panel_size = {coordinate(size[0]), coordinate(size[1])};
                check(ball.panel_size.x > 0 && ball.panel_size.y > 0);
            }
            if (view.kind == Panel::Tools)
                ball.tool_group = b.value("toolGroup", "");
            check(ball.radius > 0 && ball.relative.x >= 0 && ball.relative.x <= 1 && ball.relative.y >= 0 &&
                  ball.relative.y <= 1);
            check(number(p.at("id")) != 0);
            layout.orbs.emplace(number(p.at("id")), ball);
        }
        check(layout.panels.emplace(number(p.at("id")), view).second);
    }
    std::size_t count{};
    for (auto& [id, n] : state.nodes)
        for (auto v : n.tabs) {
            check(layout.panels.contains(v) && !layout.orbs.contains(v));
            ++count;
        }
    if (auto tabs = j.find("mainTabs"); tabs != j.end()) {
        check(tabs->is_array() && tabs->size() <= layout.panels.size());
        std::set<ui::Id> used;
        for (const auto& [_, n] : state.nodes)
            used.insert(n.tabs.begin(), n.tabs.end());
        for (const auto& tab : *tabs) {
            auto id = number(tab);
            check(id && layout.panels.contains(id) && layout.panels.at(id).kind == Panel::Document &&
                  !layout.orbs.contains(id) && used.insert(id).second);
            layout.main_tabs.push_back(id);
        }
        layout.front_document = number(j.at("frontDocument"));
        check(layout.in_main(layout.front_document));
    }
    check(layout.panels.size() == count + layout.orbs.size() + layout.main_tabs.size());
    for (const auto& [id, orb] : layout.orbs)
        if (orb.attached)
            check(orb.pager() && orb.attached != id && layout.orbs.contains(orb.attached) &&
                  !layout.orbs.at(orb.attached).pager() &&
                  layout.panels.at(orb.attached).kind ==
                      (orb.role == OrbRole::LightPager ? Panel::LightTable : Panel::Timing));
    if (!j.value("independentFlippers", false) &&
        std::ranges::any_of(layout.orbs, [](auto& item) { return item.second.pager(); }) &&
        std::ranges::none_of(layout.orbs, [&](auto& item) {
            return !item.second.pager() && layout.panels.at(item.first).kind == Panel::Timing;
        }))
        layout.orb(Panel::Timing, {{.905f, .91f}, 32});
    // Introduce the shortcuts once for older compact layouts. A saved
    // workspace in which the user removed this orb keeps that choice.
    if (!layout.orbs.empty() && !j.value("lightOrbConfigured", false) &&
        std::ranges::none_of(layout.orbs,
                             [&](auto& entry) { return layout.panels.at(entry.first).kind == Panel::LightTable; })) {
        constexpr ui::Point slots[] = {{.94f, .46f}, {.06f, .46f}, {.94f, .68f}, {.06f, .27f}};
        auto clearance = [&](ui::Point p) {
            float nearest = 2;
            for (const auto& [_, orb] : layout.orbs)
                nearest = std::min(nearest, std::hypot(orb.relative.x - p.x, orb.relative.y - p.y));
            return nearest;
        };
        layout.orb(Panel::LightTable, {*std::ranges::max_element(slots, {}, clearance), 30});
    }
    if (!layout.orbs.empty()) {
        for (auto role : {OrbRole::ColorPick, OrbRole::Playback, OrbRole::Modifiers}) {
            if (j.value(role == OrbRole::Modifiers ? "modifierOrbConfigured" : "touchShortcutsConfigured", false) ||
                std::ranges::any_of(layout.orbs, [&](const auto& item) { return item.second.role == role; }))
                continue;
            const auto anchor = role == OrbRole::Modifiers   ? ui::Point{.063f, .51f}
                                : role == OrbRole::ColorPick ? ui::Point{.06f, .25f}
                                                             : ui::Point{.94f, .74f};
            const std::array slots{anchor, ui::Point{anchor.x, .52f}, ui::Point{anchor.x, .34f},
                                   ui::Point{anchor.x, .65f}, ui::Point{1 - anchor.x, anchor.y}};
            auto clearance = [&](ui::Point p) {
                float nearest = 2;
                for (auto& [_, orb] : layout.orbs)
                    nearest = std::min(nearest, std::hypot(orb.relative.x - p.x, orb.relative.y - p.y));
                return nearest;
            };
            auto pos = clearance(anchor) > .1f ? anchor : *std::ranges::max_element(slots, {}, clearance);
            layout.orbs.at(layout.orb(Panel::Commands, {pos, role == OrbRole::Modifiers ? 30.f : 26.f})).role = role;
        }
    }
    if (layout.liquid)
        layout.seed_orbs();
    layout.dock.restore(std::move(state));
    if (!developer_panels()) {
        // A saved debug layout can also contain useful production panels.
        // Close only its diagnostic views after validating the whole tree.
        std::vector<ui::Id> hidden;
        for (auto& [id, view] : layout.panels)
            if (view.kind == Panel::PressureIR)
                hidden.push_back(id);
        for (auto id : hidden)
            layout.close(id);
    }
    layout.orient_timelines();
    return layout;
}
}  // namespace
Layouts Layouts::read(const fs::path& path) {
    Layouts layouts;
    const auto j = read_settings(path);
    if (!j.contains("workspaces"))
        return layouts;
    const auto& block = j.at("workspaces");
    if (!block.is_object() || !block.contains("named") || !block.at("named").is_object()) {
        layouts.damaged = true;
        return layouts;
    }
    for (const auto& [name, value] : block.at("named").items())
        try {
            check(!name.empty());
            layouts.named.emplace(name, decode_layout(value));
        } catch (const std::exception&) {
            layouts.damaged = true;
        }
    try {
        layouts.automatic = block.value("autoWrite", true);
        layouts.read_options = {block.value("readCommands", true), block.value("readUnits", true),
                                block.value("confirmLoad", false)};
        if (block.contains("session"))
            layouts.session = decode_layout(block.at("session"));
        if (block.contains("base"))
            layouts.base = decode_layout(block.at("base"));
        auto selected = block.value("selected", "");
        // Older files can contain a separate, newer session and an older
        // named snapshot. Preserve both without overwriting the latter.
        if (layouts.named.contains(selected) &&
            (!layouts.session || block.at("session") == block.at("named").at(selected))) {
            layouts.selected = selected;
            if (!layouts.session)
                layouts.session = layouts.named.at(selected);
        } else if (layouts.session)
            layouts.base = layouts.session;
    } catch (const std::exception&) {
        layouts.damaged = true;
    }
    return layouts;
}
void Layouts::capture(StudioLayout layout, bool force) {
    if (!force && !automatic && session)
        return;
    // A field skipped during load still belongs to the target workspace.
    // Preserve it until the user edits that property or explicitly updates.
    if (!force && inherited_bars && layout.bars == *inherited_bars && session)
        layout.bars = session->bars;
    else
        inherited_bars.reset();
    if (!force && inherited_unit && layout.metric == inherited_unit && session)
        layout.metric = session->metric;
    else
        inherited_unit.reset();
    if (selected.empty())
        base = layout;
    else
        named.at(selected) = layout;
    session = std::move(layout);
}
void Layouts::save(const fs::path& path) const {
    auto j = read_settings(path);
    j["application"] = "STAR";
    Json named_layouts = Json::object();
    for (auto& [name, layout] : named)
        named_layouts[name] = encode_layout(layout);
    auto& block = j["workspaces"];
    block = {{"selected", selected},
             {"named", std::move(named_layouts)},
             {"autoWrite", automatic},
             {"readCommands", read_options.bars},
             {"readUnits", read_options.units},
             {"confirmLoad", read_options.confirm}};
    if (base && !selected.empty())
        block["base"] = encode_layout(*base);
    if (session)
        block["session"] = encode_layout(*session);
    write_settings(path, j);
}
}  // namespace retas::studio
