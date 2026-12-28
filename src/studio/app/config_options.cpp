#include "config_comparison.hpp"
#include "plane_pick.hpp"
#include <algorithm>
#include <cstdio>

namespace retas::studio::config {
namespace {
using Area = SettingsArea;
using Path = Json::json_pointer;
const std::map<std::string_view, std::string_view> titles{{"language", "locale.title"},
                                                          {"light", "dialogs.appearance"},
                                                          {"vertical", "dialogs.timeline"},
                                                          {"vsync", "dialogs.vsync"},
                                                          {"floatingDock", "dock.sensitivity"},
                                                          {"suggestMissingDrawings", "dialogs.missing_drawing"},
                                                          {"keepAllPreviews", "dialogs.full_previews"},
                                                          {"savedMinimumLineWidth", "dialogs.dga_minimum_width"},
                                                          {"traceColors", "key_manager.drawing_colors"},
                                                          {"brushUnit", "pen.unit"},
                                                          {"exponentialBrushSize", "pen.exponential"},
                                                          {"undoNonCanvas", "history.enabled"},
                                                          {"undoClasses", "history.classes"},
                                                          {"brushSizeBase", "pen.size_base"},
                                                          {"bridgeDragGaps", "pen.bridge"},
                                                          {"normalizeSutMultiply", "brush.sut_normalize"},
                                                          {"useCanvasWithoutSelection", "area.empty"},
                                                          {"canvasAntialias", "display.line_mode"},
                                                          {"liveAntialias", "pen.antialias"},
                                                          {"paperGuides", "key_manager.show_camera"},
                                                          {"autoShadowBoundary", "shadow.auto_short"},
                                                          {"shadowClickTool", "shadow.clickTool"},
                                                          {"lineSelection", "selection.vectorLines"},
                                                          {"workspaceAppearance", "display.title"},
                                                          {"sheet", "display.sheet"},
                                                          {"paper", "display.custom"},
                                                          {"opacity", "display.opacity"},
                                                          {"glass", "dialogs.glass"},
                                                          {"placement", "dialogs.apply_to"},
                                                          {"frost", "dialogs.frost"},
                                                          {"controlBlur", "glass.controlBlur"},
                                                          {"controlOpacity", "glass.controlOpacity"},
                                                          {"dispersion", "dialogs.index_difference"},
                                                          {"caustic", "dialogs.caustics"},
                                                          {"bevel", "dialogs.edge_radius"},
                                                          {"tension", "glass.tension"},
                                                          {"wavelengths", "glass.spectrum"},
                                                          {"cursors", "cursor.title"},
                                                          {"tiny", "cursor.small"},
                                                          {"direction", "cursor.direction"},
                                                          {"dynamics", "cursor.dynamics"},
                                                          {"hover", "cursor.hover"},
                                                          {"hideDrawing", "cursor.hide"},
                                                          {"nativeTip", "cursor.platform"},
                                                          {"trackpad", "pen.trackpad"},
                                                          {"pan", "pen.pan"},
                                                          {"zoom", "pen.zoom"},
                                                          {"rotate", "pen.rotate"},
                                                          {"swipe", "pen.swipe"},
                                                          {"pressureCurves", "pressure.title"},
                                                          {"tiltCurves", "tilt.title"},
                                                          {"penEraserButtons", "settings.tablet"},
                                                          {"reopen", "session.reopen"},
                                                          {"autosaveOriginals", "session.strategy"},
                                                          {"autosaveEveryStep", "session.each"},
                                                          {"autosaveSeconds", "session.interval"},
                                                          {"copyReferences", "backup.references"},
                                                          {"backgroundFilm", "cache.film"},
                                                          {"backgroundExposures", "cache.frames"},
                                                          {"gpuExposures", "cache.gpu"},
                                                          {"renderCache", "cache.performance"},
                                                          {"filmBytes", "cache.film"},
                                                          {"exposureBytes", "cache.frames"},
                                                          {"thumbnailBytes", "cache.thumbs"},
                                                          {"lookahead", "cache.lookahead"},
                                                          {"directory", "cache.location"},
                                                          {"allTracks", "cache.all_tracks"},
                                                          {"onionExtraLimit", "onion.limit"},
                                                          {"hoverPicker", "hover.title"},
                                                          {"targetLayers", "pickPlane.scope"},
                                                          {"nearest", "pickPlane.mode"},
                                                          {"planeLight", "pickPlane.light"},
                                                          {"omitSelf", "studioTools.omitSelf"},
                                                          {"diameter", "studioTools.radius"},
                                                          {"omitDraft", "studioTools.omitDraft"},
                                                          {"omitLocked", "studioTools.omitLocked"},
                                                          {"omitText", "studioTools.omitText"},
                                                          {"omitPaper", "studioTools.omitPaper"},
                                                          {"omitBalloons", "studioTools.omitBalloon"},
                                                          {"onionSteps", "key_manager.adjacent_exposures"},
                                                          {"showOtherTracks", "track.all"},
                                                          {"otherTrackOpacity", "backup.track_opacity"},
                                                          {"timelineThumbnails", "track.thumbs"},
                                                          {"timelineEditMode", "timeline.enable_timing_edits"},
                                                          {"timelineSolo", "timeline.only_current_track"},
                                                          {"animationNumbering", "backup.numbering"},
                                                          {"lightTable", "light.settings"},
                                                          {"neighbors", "light.how_many"},
                                                          {"startPercent", "light.initial"},
                                                          {"decreasePercent", "light.step"},
                                                          {"clearBeforeRegister", "light.clear_before"},
                                                          {"automaticOpacity", "light.auto_opacity"},
                                                          {"multiply", "light.multiply"},
                                                          {"transparentOverlap", "light.overlap"},
                                                          {"qualityTransform", "light.quality"},
                                                          {"includeOriginal", "light.interleave"},
                                                          {"throughOnFlip", "pager.through_setting"},
                                                          {"paperAlignment", "placement.defaults"},
                                                          {"pickAlignmentLandmarks", "align.pick_four"},
                                                          {"liveRegistration", "align.fast"},
                                                          {"skipAlignmentPreview", "align.skip"},
                                                          {"directHalfInbetween", "align.halfNow"},
                                                          {"inbetweenRatios", "align.presets"},
                                                          {"liquid", "liquid.title"},
                                                          {"pageReturn", "pager.rest"},
                                                          {"stageSuffixes", "backup.suffix"},
                                                          {"singleExposureStage", "versions.single"},
                                                          {"showBackground", "pager.bg"},
                                                          {"subtools", "liquid.mode_select"},
                                                          {"groupOrder", "orb.order"},
                                                          {"childOrder", "key_manager.sub_tool"},
                                                          {"tools", "liquid.tools"},
                                                          {"presets", "liquid.presets"},
                                                          {"touch", "touch.screen"},
                                                          {"fingerTaps", "touch.history"},
                                                          {"pencilDoubleTap", "touch.pencil"},
                                                          {"quickFit", "touch.fit"},
                                                          {"clipboard", "touch.clipboard"},
                                                          {"swipeToDraft", "draft.swipe"},
                                                          {"workspaceSwipe", "touch.workspace"},
                                                          {"draftAction", "draft.policy"},
                                                          {"rapid", "touch.repeat"},
                                                          {"reduceMotion", "touch.reduce"},
                                                          {"favoriteColors", "liquid.favorites"},
                                                          {"slideFill", "fill.slide"},
                                                          {"enabled", "fill.slide"},
                                                          {"overwrite", "fill.over"},
                                                          {"bridge", "fill.close"},
                                                          {"gap", "fill.gap"},
                                                          {"margin", "fill.margin"},
                                                          {"stopLeak", "fill.leak"},
                                                          {"separated", "fill.separated"},
                                                          {"lightLine", "fill.line"},
                                                          {"lightColor", "fill.color"},
                                                          {"print", "key_manager.print_setup"},
                                                          {"landscape", "print.landscape"},
                                                          {"fit", "print.fit"},
                                                          {"frames", "print.frames"},
                                                          {"rows", "print.rows"},
                                                          {"tracks", "print.columns"},
                                                          {"finishExport", "finish.profile"},
                                                          {"format", "finish.type"},
                                                          {"white", "finish.white"},
                                                          {"margins", "finish.margins"},
                                                          {"skipEmpty", "finish.skip_empty"},
                                                          {"exposedOnly", "finish.exposed"},
                                                          {"enabledOnly", "finish.enabled"},
                                                          {"tsf", "finish.core"},
                                                          {"sheetImages", "finish.pages"},
                                                          {"compressed", "finish.rle"},
                                                          {"jpegQuality", "finish.quality"},
                                                          {"vectors", "finish.vector"},
                                                          {"binary", "finish.raster"},
                                                          {"changeMain", "finish.recolor"},
                                                          {"main", "layers.hex"},
                                                          {"join", "finish.join"},
                                                          {"vectorLevel", "backup.vector_width"},
                                                          {"rasterLevel", "backup.raster_width"},
                                                          {"interlaced", "backup.interlaced"},
                                                          {"pal", "backup.pal"},
                                                          {"png16", "backup.png16"},
                                                          {"motionExport", "movie.settings"},
                                                          {"ask", "movie.ask"},
                                                          {"playbackOnly", "movie.range_play"},
                                                          {"timelineSource", "movie.timeline"},
                                                          {"showShadow", "motion.shadow"},
                                                          {"audio", "movie.include_sound"},
                                                          {"video", "movie.include_video"},
                                                          {"folder", "movie.tag_folder"},
                                                          {"layers", "movie.tag_layers"},
                                                          {"lo", "movie.tag_lo"},
                                                          {"base", "movie.filename"},
                                                          {"motionShowShadow", "motion.shadow"},
                                                          {"motionStartAtPlayhead", "motion.playhead"}};
std::string caption(std::string_view name) {
    auto it = titles.find(name);
    return it == titles.end() ? std::string(name) : tr(it->second);
}
Area area_of(std::string_view root, std::string_view field) {
    if (std::ranges::find(tool_preference_fields, root) != tool_preference_fields.end())
        return Area::ToolOptions;
    if (root == "liquid")
        return field == "pageReturn" || field == "stageSuffixes" || field == "showBackground" ? Area::Pager
                                                                                              : Area::Compact;
    if (root == "motionExport")
        return Area::Movie;
    if (root == "finishExport")
        return Area::Finish;
    if (root == "print")
        return Area::Print;
    if (root == "lightTable")
        return Area::Light;
    if (root == "pressureCurves" || root == "tiltCurves" || root == "penEraserButtons")
        return Area::Pressure;
    if (root == "motionShowShadow" || root == "motionStartAtPlayhead")
        return Area::Motion;
    if (root == "showOtherTracks" || root == "otherTrackOpacity" || root == "timelineThumbnails" ||
        root == "timelineEditMode" || root == "timelineSolo" || root == "onionSteps")
        return Area::Timeline;
    return Area::Environment;
}
std::string describe(const std::string& path, const Json& value) {
    if (value.is_null())
        return tr(path == "/savedMinimumLineWidth" ? "dialogs.match_file_otherwise_off" : "backup.absent");
    if (path.starts_with("/paperAlignment/") && value.is_number_integer() && value >= 0 && value < 9)
        return tr(anchor_names[value.get<unsigned>()]);
    if (path == "/light")
        return tr(value.get<bool>() ? "dialogs.light" : "dialogs.dark");
    if (path == "/hoverPicker/targetLayers" && value.is_number_integer() && value >= 0 && value <= 5)
        return plane_pick::scopes().at(value.get<unsigned>());
    if (path == "/hoverPicker/nearest" && value.is_boolean())
        return plane_pick::modes().at(value.get<bool>());
    if (path == "/hoverPicker/diameter" && value.is_number_integer())
        return value.dump() + " px";
    if (path == "/vertical")
        return tr(value.get<bool>() ? "dialogs.vertical" : "dialogs.horizontal");
    if (path == "/canvasAntialias")
        return tr(value.get<bool>() ? "display.smooth" : "display.native");
    if (path == "/autosaveOriginals")
        return tr(value.get<bool>() ? "session.write_named" : "session.local");
    if (path == "/liquid/subtools")
        return tr(value.get<bool>() ? "liquid.presets" : "liquid.tools");
    if (path == "/suggestMissingDrawings")
        return tr(value.get<bool>() ? "dialogs.show_candidates_to_confirm" : "dialogs.leave_blank_and_notify");
    if (path == "/useCanvasWithoutSelection")
        return tr(value.get<bool>() ? "area.full" : "area.none");
    if (path == "/keepAllPreviews")
        return tr(value.get<bool>() ? "dialogs.entire_cut" : "dialogs.current_light_table_neighbors");
    if (value.is_boolean())
        return tr(value.get<bool>() ? "dialogs.on" : "dialogs.off");
    if (value.is_string()) {
        auto& text = value.get_ref<const std::string&>();
        if (text.empty())
            return "—";
        static const std::map<std::string, std::string> labels{{"light", "display.light"},
                                                               {"dark", "display.dark"},
                                                               {"follow", "display.follow"},
                                                               {"custom", "display.custom"},
                                                               {"zh-Hans", "locale.zh"},
                                                               {"en", "locale.en"},
                                                               {"ja", "locale.ja"},
                                                               {"hold", "dock.deliberate"},
                                                               {"instant", "dock.immediate"},
                                                               {"free", "dock.free"},
                                                               {"off", "dialogs.off"},
                                                               {"panels", "dialogs.tools_properties_and_pop_ups"},
                                                               {"overlays", "dialogs.pop_ups_only"},
                                                               {"switch", "draft.activate"},
                                                               {"layer", "draft.layer"},
                                                               {"track", "draft.track"},
                                                               {"draw", "touch.draw"},
                                                               {"pen", "touch.pen_only"},
                                                               {"history", "touch.undo_redo"},
                                                               {"drawings", "touch.prev_next"},
                                                               {"cycle", "touch.use_cycle"},
                                                               {"eraser", "touch.pen_eraser"},
                                                               {"pages", "pager.path"},
                                                               {"stay", "pager.stay"},
                                                               {"direct", "pager.direct"}};
        if (path.ends_with("/directory") || path.ends_with("/base") || path.starts_with("/liquid/stageSuffixes/"))
            return text;
        auto label = labels.find(text);
        return label == labels.end() ? text : tr(label->second);
    }
    if (path == "/workspaceAppearance/paper" || path.ends_with("/main")) {
        char color[16];
        std::snprintf(color, sizeof(color), "#%06X", value.get<unsigned>() & 0xffffff);
        return color;
    }
    if (path == "/lineSelection")
        return tr(value == 0x322   ? "selection.touchLine"
                  : value == 0x324 ? "selection.insideLine"
                                   : "selection.clipLine");
    if (path == "/print/paper")
        return std::array{"A4", "A3", "B4 (JIS)", "Letter"}.at(value.get<unsigned>());
    if (path == "/motionExport/format")
        return std::array{"MP4", "AVI", "MKV"}.at(value.get<unsigned>());
    if (path == "/finishExport/format")
        return std::array{"CEL", "PNG", "BMP", "JPEG", "SGI", "PIC", "TIFF", "TGA", "YUV", "PICT"}.at(
            value.get<unsigned>());
    if (path.ends_with("/vectors"))
        return tr(std::array{"finish.keep", "finish.binary", "finish.smooth"}.at(value.get<unsigned>()));
    if (path == "/cursors/direction")
        return tr(std::array{"cursor.nw", "cursor.ne", "cursor.sw", "cursor.se"}.at(value.get<unsigned>()));
    if (path == "/cursors/dynamics")
        return tr(std::array{"cursor.none", "cursor.bearing", "cursor.dynamic"}.at(value.get<unsigned>()));
    if (path == "/cursors/tiny")
        return tr(std::array{"cursor.none", "cursor.dot", "cursor.lines"}.at(value.get<unsigned>()));
    if (path.starts_with("/cursors/shape/")) {
        const auto n = value.get<unsigned>();
        constexpr std::array styles{"cursor.tool", "cursor.none", "cursor.cross", "cursor.arrow",
                                    "cursor.dot",  "cursor.tiny", "cursor.target"};
        if (n < styles.size())
            return tr(styles[n]);
        constexpr std::array marks{"cursor.tool", "cursor.cross", "cursor.arrow", "cursor.dot", "cursor.tiny"};
        auto text = tr(n < 13 ? "cursor.size" : "cursor.tip");
        if (auto mark = (n - 7) % 6)
            text += " + " + tr(marks.at(mark - 1));
        return text;
    }
    if (path == "/backgroundExposures")
        return tr(std::array{"tasks.off", "tasks.near", "cache.range"}.at(value.get<unsigned>()));
    if (path.ends_with("Bytes"))
        return std::to_string(value.get<std::uint64_t>() / 1048576) + " MiB";
    if (path == "/autosaveSeconds")
        return value.dump() + tr("session.seconds");
    if (value.is_number_float()) {
        char number[32];
        std::snprintf(number, sizeof(number), "%.7g", value.get<double>());
        return number;
    }
    if (value.is_array() && value.empty())
        return "—";
    return value.dump();
}
Json at(const Json& obj, const Path& p) {
    return obj.contains(p) ? obj.at(p) : Json(nullptr);
}
}  // namespace

void Comparison::tool_preferences() {
    auto field = [&](const std::string& path, const std::string& title, const std::string& section) {
        const Path key(path);
        const auto& a = left.preferences.at(key);
        const auto& b = right.preferences.at(key);
        add({Area::ToolOptions, Kind::Tools, section, title, describe(path, a), describe(path, b), a != b},
            {[key](Values& dest, const Values& source) { dest.preferences[key] = source.preferences.at(key); }});
    };
    for (auto name : tool_preference_fields) {
        const auto& value = right.preferences.at(name);
        if (value.is_object()) {
            for (const auto& [key, _] : value.items())
                field("/" + std::string(name) + "/" + key, caption(key), caption(name));
        } else
            field("/" + std::string(name), caption(name), tr("backup.tool_groups"));
    }
}
void Comparison::preferences(const App& app, bool separate_groups) {
    auto add_field = [&](const std::string& path, Area area, std::string section, std::string name) {
        Path key(path);
        const auto a = at(left.preferences, key), b = at(right.preferences, key);
        add({area, Kind::Environment, std::move(section), std::move(name), describe(path, a), describe(path, b),
             a != b},
            {[key, path](Values& to, const Values& from) {
                to.preferences[key] = at(from.preferences, key);
                if (path == "/motionExport/directory")
                    to.preferences["motionExport"]["bookmark"] =
                        from.preferences.at("motionExport").value("bookmark", Bytes{});
            }});
    };
    constexpr std::array groups{"film.lo", "film.key", "film.inbetween", "film.bg"};
    constexpr std::array layers{"key_manager.drawing", "layout.paintman_paint", "finish.normal", "finish.draft",
                                "finish.correct",      "finish.indicate",       "finish.shadow", "finish.selection",
                                "backup.mask",         "finish.text",           "finish.frame",  "backup.shape",
                                "backup.ruler",        "backup.grid",           "backup.guide",  "finish.vanishing"};
    constexpr std::array cursors{"cursor.pen",   "cursor.brush", "cursor.eraser", "cursor.correct",
                                 "cursor.shape", "cursor.fill",  "cursor.view"};
    for (auto& [root, value] : right.preferences.items()) {
        if (root == "application" || root == "backupFolder" || root == "modifierScope" ||
            root == "savedMinimumLineWidth")
            continue;
        if (root == "pluginSettings") {
            // A plugin's version and its values form one record. Restore it
            // independently, preserving absent modules and unrelated preferences.
            const auto& source = left.preferences.at(root);
            std::set<std::string> ids;
            for (const auto& [id, _] : value.items())
                ids.insert(id);
            for (const auto& [id, _] : source.items())
                ids.insert(id);
            for (const auto& id : ids) {
                const auto a = source.value(id, Json(nullptr)), b = value.value(id, Json(nullptr));
                auto summary = [](const Json& row) {
                    if (row.is_null())
                        return tr("backup.absent");
                    auto text = row.dump();
                    if (text.size() <= 256)
                        return text;
                    size_t end = 253;
                    while (end && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80)
                        --end;
                    return text.substr(0, end) + "…";
                };
                add({Area::Environment, Kind::Environment, tr("sdk.preferences"), id, summary(a), summary(b), a != b},
                    {[id](Values& to, const Values& from) {
                        auto& prefs = from.preferences.at("pluginSettings");
                        if (prefs.contains(id))
                            to.preferences["pluginSettings"][id] = prefs.at(id);
                        else
                            to.preferences.at("pluginSettings").erase(id);
                    }});
            }
            continue;
        }
        const auto area = area_of(root, root);
        if (separate_groups && area == Area::ToolOptions)
            continue;
        if (area == Area::Pressure) {
            auto device = [](const Json& record) {
                return ui::TabletModel{record.at("vendor").get<unsigned>(), record.value("product", 0u)};
            };
            std::map<ui::TabletModel, std::array<Json, 2>> records;
            for (auto& raw : left.preferences.at(root))
                records[device(raw)][0] = raw;
            for (auto& raw : right.preferences.at(root))
                records[device(raw)][1] = raw;
            for (const auto& [model, pair] : records) {
                Row row{area, Kind::Environment, caption(root), app.tablet_name(model)};
                row.different = pair[0] != pair[1];
                auto text = [&](unsigned i) {
                    const auto& record = pair[i];
                    if (record.is_null())
                        return tr("key_manager.inherit");
                    if (record.contains("mask"))
                        return tr(std::array{"tablet.native_eraser", "tablet.lower_eraser", "tablet.upper_eraser",
                                             "tablet.both_eraser"}
                                      .at(record.at("mask").get<unsigned>()));
                    std::string result;
                    for (auto& pt : record.at("points")) {
                        const float x = pt.at(0).get<float>(), y = pt.at(1).get<float>();
                        row.curves[i].push_back({x, y});
                        char label[48];
                        std::snprintf(label, sizeof(label), "%.0f%% → %.0f%%", x * 100., y * 100.);
                        if (!result.empty())
                            result += "   ·   ";
                        result += label;
                    }
                    return result;
                };
                row.left = text(0);
                row.right = text(1);
                add(std::move(row), {[root = std::string(root), model, device](Values& to, const Values& from) {
                        auto& dst = to.preferences.at(root);
                        auto& src = from.preferences.at(root);
                        auto match = [&](const Json& entry) { return device(entry) == model; };
                        auto old = std::ranges::find_if(dst, match);
                        auto next = std::ranges::find_if(src, match);
                        if (next != src.end()) {
                            if (old == dst.end())
                                dst.push_back(*next);
                            else
                                *old = *next;
                        } else if (old != dst.end())
                            dst.erase(old);
                    }});
            }
            continue;
        }
        if (!value.is_object()) {
            add_field("/" + root, area, area_title(area), caption(root));
            continue;
        }
        for (auto& [field, entry] : value.items()) {
            if (separate_groups && root == "liquid" && std::ranges::find(group_fields, field) != group_fields.end())
                continue;
            if (field == "bookmark" || field == "background" || field == "name")
                continue;
            const auto path = "/" + root + "/" + field;
            const auto section = caption(root);
            if (root == "finishExport" && field == "profiles") {
                for (std::size_t i = 0; i < entry.size(); ++i) {
                    const auto prefix = path + "/" + std::to_string(i) + "/";
                    const auto group = section + " · " + tr(groups.at(i));
                    for (const auto& [option, val] : entry[i].items()) {
                        if (option == "include") {
                            for (std::size_t j = 0; j < val.size(); ++j)
                                add_field(prefix + option + "/" + std::to_string(j), area, group, tr(layers.at(j)));
                        } else
                            add_field(prefix + option, area, group,
                                      option == "gap" ? tr("finish.gap") : caption(option));
                    }
                }
            } else if (field == "shape" || field == "groups" || field == "stageSuffixes") {
                for (std::size_t i = 0; i < entry.size(); ++i) {
                    auto name = field == "shape"    ? tr(cursors.at(i))
                                : field == "groups" ? tr(groups.at(i))
                                                    : caption(field) + " " + std::to_string(i + 1);
                    add_field(path + "/" + std::to_string(i), area_of(root, field), section, name);
                }
            } else {
                auto title = caption(field);
                if (root == "paperAlignment")
                    title = tr(field == "light" ? "placement.newLight" : field == "image" ? "placement.newImage" :
                               field == "video" ? "placement.newVideo" : "placement.track");
                if (path == "/print/margin")
                    title = tr("print.margin");
                if (path == "/print/paper")
                    title = tr("key_manager.page_setup");
                if (path == "/motionExport/directory")
                    title = tr("movie.location");
                if (path == "/motionExport/format")
                    title = tr("movie.format");
                if (path == "/liquid/rotate")
                    title = tr("touch.rotate");
                add_field(path, area_of(root, field), section, title);
            }
        }
    }
    add_field("/savedMinimumLineWidth", Area::Environment, tr("dialogs.workspace"), tr("dialogs.dga_minimum_width"));
    auto describe_image = [](const Values& values) {
        if (!values.wallpaper)
            return tr("backup.absent");
        return values.image_name + "  " + std::to_string(values.wallpaper->width) + " × " +
               std::to_string(values.wallpaper->height);
    };
    const auto& a = left.wallpaper;
    const auto& b = right.wallpaper;
    const bool same = a == b || (a && b && a->width == b->width && a->height == b->height && a->rgba == b->rgba);
    add({Area::Environment, Kind::Environment, tr("display.title"), tr("display.wallpaper"), describe_image(left),
         describe_image(right), !same || left.image_name != right.image_name},
        {[](Values& to, const Values& from) {
            to.wallpaper = from.wallpaper;
            to.image_name = from.image_name;
        }});
}
}  // namespace retas::studio::config
