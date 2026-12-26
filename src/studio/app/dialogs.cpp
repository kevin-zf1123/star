#include "app.hpp"
#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <cstdio>
#include <locale>
#include <sstream>
namespace retas::studio {
using Box = ui::Rect;
using ui::Id;
using ui::Kind;
using ui::Widget;
namespace {
Box center(Box v, float width, float height) {
    const auto w = std::min(width, v.w - 24), h = std::min(height, v.h - 24);
    return {(v.w - w) / 2, (v.h - h) / 2, w, h};
}
std::string base_text(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(2);
    out << std::fixed << value;
    return out.str();
}
std::string size_example(const Preferences& p) {
    if (!p.exponential_size)
        return tr("pen.common_steps_hint");
    SizeSteps sample;
    auto value = p.physical_width ? .25 : 10.;
    std::string text = tr("pen.size_example");
    for (int i = 0; i < 4; ++i) {
        if (i)
            text += " → ";
        text += p.physical_width ? base_text(value) : std::to_string(int(value));
        value =
            sample.next({}, value, p.brush_size_base, p.physical_width ? .01 : 1., p.physical_width ? 10. : 100., true);
    }
    return text + (p.physical_width ? " mm" : " px");
}
}  // namespace
void App::sheet_command(int cmd) {
    auto* sheet = project.sheet();
    if (!sheet || gesture)
        return;
    if (cmd == 5 || cmd == 6) {
        sheet_history(cmd == 6);
        return;
    }
    {
        const Mark marks[]{Mark::Drawing, Mark::Hold, Mark::Blank, Mark::Inbetween, Mark::Reverse};
        Exposure e{marks[cmd], cmd == 0 ? scene().get(EditCell).text : ""};
        set_exposure(*sheet, bank, track, frame, e, project.encoding());
    }
    seek(frame);
    message(sheet->modified() ? tr("dialogs.timing_updated_drawing_history_is_separate")
                              : tr("dialogs.timing_sheet_restored"));
}
void App::sheet_file(bool exchange, bool preserve_template) {
    if (motion)
        leave_motion();
    if (!project.sheet())
        return;
    dialog = true;
    playing = false;
    window->save_file(exchange ? "cut.xdts" : "cut.sxf", [this, exchange, preserve_template](std::string path) {
        dialog = false;
        if (path.empty())
            return;
        try {
            if (exchange) {
                project.export_sheet(path_of(path), bank, preserve_template);
                message(tr("dialogs.exported") + path);
            } else
                queue_sheet(path_of(path), false);
            rebuild = true;
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    });
}
void App::choose_plugins() {
    dialog = true;
    window->open_folder([this](std::string path) {
        dialog = false;
        if (path.empty())
            return;
        try {
            plugins.scan(path_of(path));
            opts.plugins = path_of(path);
            plugin_start = 0;
            message(tr("dialogs.scan_complete_enable_extensions_individually"));
            rebuild = true;
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    });
}
void App::extension_panel(Box v) {
    if (trust_request) {
        const auto item = *trust_request;
        const bool isolated = item.mode == PluginMode::SeparateProcess;
        auto bounds = center(v, 514, item.abi == STAR_ABI_V2 ? 334 : 232);
        auto back = [this] {
            trust_request.reset();
            rebuild = true;
        };
        Widget panel{Dlg, 0, Kind::Modal, bounds, 22};
        panel.translucent = preferences_.placement != GlassPlacement::Off;
        settings_modal(std::move(panel), SettingsClose, back);
        label(322, Dlg, {22, 15, bounds.w - 44, 37},
              tr(isolated ? "dialogs.extensions" : "dialogs.trust_and_run_inside_the_editor"), 19);
        label(323, Dlg, {22, 58, bounds.w - 44, 24}, item.title + "  ·  " + item.id);
        label(324, Dlg, {22, 93, bounds.w - 44, 22},
              tr(isolated ? "dialogs.separate_processes_can_still_read_and_write_local"
                          : "dialogs.this_extension_can_access_editor_memory_a_crash"),
              12);
        label(325, Dlg, {22, 119, bounds.w - 44, 22},
              tr(isolated ? "sdk.grants" : "dialogs.applies_to_this_session_only_separate_processes_are"), 12);
#ifndef RETAS_MOBILE
        if (item.abi == STAR_ABI_V2) {
            auto list = sdk::grant_names(item.capabilities);
            std::string line;
            unsigned row = 0;
            for (auto& name : list) {
                if (line.size() + name.size() > 55) {
                    label(dynamic_id++, Dlg, {22, 146.f + row++ * 19, bounds.w - 44, 19}, line, 11);
                    line.clear();
                }
                line += name + "   ";
            }
            label(dynamic_id++, Dlg, {22, 146.f + row * 19, bounds.w - 44, 19}, line, 11);
        }
#endif
        button(326, Dlg, {bounds.w - 291, bounds.h - 59, 108, 35}, tr("dialogs.back"), back, true);
        button(327, Dlg, {bounds.w - 171, bounds.h - 59, 147, 35},
               tr(isolated ? "dialogs.isolate" : "dialogs.trust_enable"), [this, item, back] {
                   plugins.enable(item.id, item.capabilities, item.mode);
                   back();
               });
        return;
    }
    auto all = plugins.entries();
    auto bounds = center(v, 546, 242 + std::min<float>(all.size(), 6) * 48);
    auto close = [this] {
        modal_plugins = false;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, bounds, 20};
    modal.radius = 15;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    const float w = bounds.w;
    settings_modal(std::move(modal), SettingsClose, close, {w - 44, 15, 32, 32});
    label(310, Dlg, {22, 14, w - 146, 35}, tr("dialogs.extensions"), 19);
    button(311, Dlg, {w - 138, 15, 87, 32}, tr("dialogs.choose_folder"), [this] { choose_plugins(); });
    label(312, Dlg, {23, 55, w - 46, 22},
          opts.plugins.empty() ? tr("dialogs.no_extension_folder_selected") : utf8(opts.plugins), 12);
    label(313, Dlg, {23, 83, w - 46, 24}, tr("dialogs.separate_processes_can_still_read_and_write_local"), 13);
    auto rows = std::max(1, int((bounds.h - 205) / 48));
    if (plugin_start >= all.size())
        plugin_start = 0;
    for (std::size_t n = 0; n < std::size_t(rows) && plugin_start + n < all.size(); ++n) {
        auto& p = all[plugin_start + n];
        float y = 117 + n * 48;
        std::string caps;
        if (p.capabilities & RETAS_UI)
            caps += tr("dialogs.controls");
        if (p.capabilities & RETAS_COMMANDS)
            caps += tr("dialogs.commands");
        if (p.capabilities & RETAS_DRAW)
            caps += tr("dialogs.drawing_access");
#ifndef RETAS_MOBILE
        if (p.abi == STAR_ABI_V2) {
            caps.clear();
            for (auto& name : sdk::grant_names(p.capabilities))
                caps += name + "  ";
        }
#endif
        auto title = p.title;
        if (p.active)
            title += p.mode == PluginMode::SeparateProcess ? tr("dialogs.separate_process")
                                                           : tr("dialogs.trusted_in_process");
        label(ModalStart + 4 * n, Dlg, {23, y, w - (p.active ? 132 : 242), 24}, title, 14);
        Widget description{ModalStart + 4 * n + 1, Dlg, Kind::Label, {23, y + 23, w - (p.active ? 132 : 242), 17}, 0,
                           p.id + "   ·   " + caps};
        description.tip = description.accessible_name = description.text;
        description.font_size = 11;
        put(std::move(description));
        button(
            ModalStart + 4 * n + 2, Dlg, {w - 122, y + 3, 100, 33},
            p.active ? tr("dialogs.disable") : tr("dialogs.isolate"),
            [this, p] {
                if (p.active)
                    plugins.disable(p.id);
                else if (p.abi == STAR_ABI_V2) {
                    trust_request = p;
                    trust_request->mode = PluginMode::SeparateProcess;
                } else
                    plugins.enable(p.id, p.capabilities);
                rebuild = true;
            },
            p.active);
        if (!p.active)
            button(ModalStart + 4 * n + 3, Dlg, {w - 215, y + 3, 86, 33}, tr("dialogs.in_process"), [this, p] {
                trust_request = p;
                trust_request->mode = PluginMode::TrustedInProcess;
                rebuild = true;
            });
    }
    if (all.empty())
        label(316, Dlg, {24, 121, w - 48, 31}, tr("dialogs.no_valid_retas_plugin_json_found_here"));
    if (all.size() > std::size_t(rows)) {
        button(
            317, Dlg, {23, bounds.h - 53, 59, 32}, tr("dialogs.previous"),
            [this, rows] {
                plugin_start -= rows;
                rebuild = true;
            },
            false, plugin_start >= std::size_t(rows));
        button(
            318, Dlg, {90, bounds.h - 53, 59, 32}, tr("dialogs.next"),
            [this, rows] {
                plugin_start += rows;
                rebuild = true;
            },
            false, plugin_start + rows < all.size());
    }
    button(
        321, Dlg, {159, bounds.h - 53, 87, 32}, tr("dialogs.controls_2"),
        [this] {
            modal_controls = true;
            control_start = 0;
            rebuild = true;
        },
        false, !plugins.controls().empty());
    button(
        319, Dlg, {w - 188, bounds.h - 53, 78, 32}, tr("dialogs.rescan"),
        [this] {
            plugins.scan(opts.plugins);
            plugin_start = 0;
            rebuild = true;
        },
        false, !opts.plugins.empty(), tr("dialogs.rescanning_unloads_active_extensions"));
    button(320, Dlg, {w - 102, bounds.h - 53, 78, 32}, tr("dialogs.done"), close, true);
}
void App::pen_reports_page(Box r) {
    const auto& stroke = pen_reports.at(pen_report);
    if (r.w >= 440)
        label(3761, Dlg, {22, 59, r.w - 330, 29}, tr("pen.last_four"), 14);
    button(
        24801, Dlg, {r.w - 297, 59, 131, 29}, tr("pen.export_csv"),
        [this] {
            if (dialog)
                return;
            auto data = pen_summary_csv();
            dialog = true;
            window->save_file("STAR-pen.csv", [this, data = std::move(data)](std::string path) {
                dialog = false;
                if (path.empty())
                    return;
                try {
                    auto file = path_of(path);
                    if (file.extension() != ".csv" && file.extension() != ".CSV")
                        file += ".csv";
                    write_file_atomic(file, ascii(data));
                    message(tr("dialogs.exported") + utf8(file));
                } catch (const std::exception& error) {
                    message(tr(error.what()));
                }
                rebuild = true;
            });
        },
        false, pen_reports.front().events != 0, tr("pen.csv_tip"));
    button(3762, Dlg, {r.w - 161, 59, 139, 29}, tr("pen.return_settings"), [this] {
        show_pen_reports = false;
        rebuild = true;
    });
    auto number = [](double value) {
        char text[48];
        std::snprintf(text, sizeof(text), "%.2f", value);
        return std::string(text);
    };
    const float tab_width = (r.w - 38) / float(pen_reports.size());
    for (std::size_t i = 0; i < pen_reports.size(); ++i) {
        auto& record = pen_reports[i];
        const auto hz = record.native_batches ? record.native_hz() : record.event_hz();
        auto rate = hz ? number(hz) + " Hz" : "—";
        button(
            3763 + i, Dlg, {22 + float(i) * tab_width, 96, tab_width - 6, 32}, std::to_string(i + 1) + "   " + rate,
            [this, i] {
                pen_report = i;
                rebuild = true;
            },
            pen_report == i, record.events != 0);
    }
    auto source = stroke.vendor ? tablet_name({stroke.vendor, stroke.product}) : tr("pen.stylus");
    source += "   ·   " + tr(stroke.fullscreen ? "pen.fullscreen" : "pen.windowed");
    source += "   ·   " + tr(stroke.compact ? "pen.compact" : stroke.focused ? "pen.focused" : "pen.panels");
    if (stroke.hz())
        source += "   ·   " + tr("pen.timestamp_rate") + " " + number(stroke.hz()) + " Hz";
    label(3767, Dlg, {22, 132, r.w - 44, 28}, source, 13);
    constexpr Id report = 38010;
    const unsigned columns = r.w < 540 ? 2 : 4;
    const float width = (r.w - 48) / columns;
    put({report, Dlg, Kind::Group, {22, 159, r.w - 34, std::max(40.f, r.h - 220)}});
    auto metric = [&](unsigned index, const char* name, std::string value) {
        const float x = width * (index % columns);
        const float y = 41.f * (index / columns);
        label(3770 + 2 * index, report, {x, y, width - 4, 20}, tr(name), 12);
        label(3771 + 2 * index, report, {x, y + 18, width - 4, 22}, std::move(value), 14);
    };
    auto pair = [](auto a, auto b) { return std::to_string(a) + " / " + std::to_string(b); };
    auto ms = [&](double value) { return number(value) + " ms"; };
    metric(0, "pen.dispatched", pair(stroke.events, stroke.count));
    metric(1, "pen.queue", pair(stroke.original, stroke.consumed));
    metric(2, "pen.midpoints", pair(stroke.inserted, stroke.timers));
    metric(3, "pen.gaps", stroke.raw_packets ? std::to_string(stroke.skipped) : "—");
    metric(4, "pen.interval", stroke.count > 1 ? ms(double(stroke.widest) / 1e6) : "—");
    metric(5, "pen.delivery", stroke.timed_delivery ? ms(stroke.max_input_age) : "—");
    metric(6, "pen.wait", ms(stroke.max_queue));
    metric(7, "pen.compute", ms(stroke.max_stamp));
    metric(8, "pen.frames", std::to_string(stroke.presentations));
    metric(9, "pen.frame_gap", stroke.presentations > 1 ? ms(stroke.max_gap) : "—");
    metric(10, "pen.submit", stroke.presentations ? ms(stroke.max_submit) : "—");
    metric(11, "pen.drawable", stroke.max_drawable > 0 ? ms(stroke.max_drawable) : "—");
    metric(12, "pen.stabilizer", stroke.stabilization >= 0 ? std::to_string(stroke.stabilization) : "—");
    metric(13, "pen.first_frame", stroke.ink_frames ? ms(stroke.first_ink_ms) : "—");
    metric(14, "pen.max_ink", stroke.ink_frames ? ms(stroke.max_ink_ms) : "—");
    metric(15, "pen.ink_frames", std::to_string(stroke.ink_frames));
    auto hz = [&](double rate) { return rate ? number(rate) + " Hz" : "—"; };
    metric(16, "pen.nativeRate", hz(stroke.native_hz()));
    metric(17, "pen.batchRate", hz(stroke.batch_hz()));
    metric(18, "pen.history",
           stroke.native_batches ? pair(stroke.native_samples - stroke.native_batches, stroke.native_samples) : "—");
    metric(19, "pen.presentationRate", hz(stroke.frame_hz()));
    const float footer = 41.f * (20 / columns);
    label(3768, report, {0, footer, r.w - 47, 21}, tr(stroke.native_batches ? "pen.batchNote" : "pen.info"), 12);
    label(3769, report, {0, footer + 21, r.w - 47, 20}, tr("pen.source_note"), 12);
    scene().set_vertical_scroll(report, footer + 43, 0, 41);
}
bool App::apply_autosave_interval() {
    if (!interval_edit)
        return true;
    auto& text = *interval_edit;
    unsigned interval{};
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), interval);
    if (error != std::errc{} || end != text.data() + text.size() || !interval || interval > INT_MAX) {
        message(tr("session.invalidInterval"));
        if (scene().contains(3669))
            scene().set_text(3669, tr("session.invalidInterval"));
        return false;
    }
    preferences_.every_step = false;
    preferences_.autosave_seconds = interval;
    autosave.due = Clock::now() + std::chrono::seconds(interval);
    interval_edit.reset();
    return true;
}
void App::preferences(Box v) {
    begin_environment();
    if (backdrop_edit) {
        edit_backdrop(v);
        return;
    }
    auto r = center(v, 672,
                    settings_page == 7                        ? 602.f
                    : settings_page == 8                      ? 509.f
                    : settings_page == 5                      ? 570.f
                    : settings_page == 2                      ? (show_pen_reports ? 474.f : 512.f)
                    : settings_page == 0                      ? 473.f
                                                              : 425.f);
    Widget modal{Dlg, 0, Kind::Modal, r, 20};
    modal.radius = 16;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(modal), SettingsClose, [this] { exit_environment(); }, {r.w - 43, 15, 32, 32});
    icon(
        config::Open, Dlg, {r.w - 79, 15, 32, 32}, Glyph::History, tr("backup.title"),
        [this] { open_configuration(config::Origin::Preferences); }, false, !background_job.valid());
    if (!temporary_settings.empty())
        icon(
            config::Manage, Dlg, {r.w - 115, 15, 32, 32}, Glyph::Sliders, tr("settings.session"),
            [this] { exit_environment([this] { open_configuration(config::Origin::Session); }); }, true);
    const float gap = 5;
    unsigned tab_index = 0;
    const auto tab = [&](ui::Id id, unsigned page, const char* key) {
        float w = (r.w - (temporary_settings.empty() ? 104 : 140) + gap) / 8;
        button(
            id, Dlg, {20 + tab_index++ * w, 15, w - gap, 32}, tr(key),
            [this, page] {
                show_pen_reports = false;
                settings_page = page;
                rebuild = true;
            },
            settings_page == page);
    };
    tab(330, 0, "dialogs.workspace");
    tab(3695, 7, "display.title");
    tab(3650, 2, "pen.settings");
    tab(3690, 4, "cursor.title");
    tab(3680, 5, "light.title");
    tab(3670, 6, "cache.performance");
    tab(3660, 3, "session.tab");
    tab(38900, 8, "history.tab");
    if (settings_page == 0) {
        const auto selected = std::ranges::find(languages, preferences_.language) - languages.begin();
        dropdown(3541, Dlg, {r.w - 158, 61, 137, 31}, {tr("locale.zh"), tr("locale.ja"), tr("locale.en")}, selected,
                 [this](auto i) { switch_language(std::string(languages.at(i))); });
    }
    const auto right = [r](int row) { return Box{170, 61 + 41.f * row, r.w - 192, 31}; };
    const auto caption = [&](int row, std::string text) {
        label(350 + row, Dlg, {22, 61 + 41.f * row, 143, 31}, std::move(text));
    };
    if (settings_page == 0) {
        caption(0, tr("dialogs.appearance"));
        dropdown(332, Dlg, {170, 61, r.w - 336, 31},
                 {tr("dialogs.dark"), tr("dialogs.light"), tr("display.systemTheme")},
                 appearance.system_theme              ? 2
                 : scene().theme() == ui::Theme::Dark ? 0
                                                      : 1,
                 [this](auto i) {
                     appearance.system_theme = i == 2;
                     if (!appearance.system_theme)
                         scene().set_theme(i ? ui::Theme::Light : ui::Theme::Dark);
                     poll_display();
                     rebuild = true;
                 });
        caption(1, tr("dialogs.timeline"));
        dropdown(334, Dlg, right(1), {tr("dialogs.horizontal"), tr("dialogs.vertical")}, vertical, [this](auto i) {
            if (bool(i) == vertical)
                return;
            if (!environment_edit->layout)
                environment_edit->layout = panels.layout;
            if (bool(i) == environment_edit->vertical) {
                panels.layout = *environment_edit->layout;
                vertical = bool(i);
                panels.changed = true;
            } else
                change_timeline(bool(i));
            rebuild = true;
        });
        caption(2, tr("dialogs.vsync"));
        button(
            336, Dlg, right(2), window->vsync() ? tr("dialogs.on") : tr("dialogs.off"),
            [this] {
                if (!window->set_vsync(!window->vsync()))
                    message(tr("dialogs.the_current_driver_does_not_support_this_presentation"));
                rebuild = true;
            },
            window->vsync());
        caption(3, tr("dialogs.missing_drawing"));
        dropdown(337, Dlg, right(3), {tr("dialogs.show_candidates_to_confirm"), tr("dialogs.leave_blank_and_notify")},
                 !preferences_.suggest_mapping, [this](auto i) { preferences_.suggest_mapping = !i; });
        caption(4, tr("dialogs.full_previews"));
        dropdown(339, Dlg, right(4), {tr("dialogs.current_light_table_neighbors"), tr("dialogs.entire_cut")},
                 preferences_.keep_all_previews, [this](auto i) { keep_previews(bool(i)); });
        caption(5, tr("dialogs.dga_minimum_width"));
        const auto saved = preferences_.saved_minimum_width;
        dropdown(348, Dlg, right(5), {tr("dialogs.match_file_otherwise_off"), tr("dialogs.off"), tr("dialogs.on")},
                 saved ? (*saved ? 2 : 1) : 0,
                 [this](auto i) { preferences_.saved_minimum_width = i ? std::optional<bool>(i == 2) : std::nullopt; });
        caption(6, tr("dock.sensitivity"));
        dropdown(3552, Dlg, right(6), {tr("dock.deliberate"), tr("dock.immediate"), tr("dock.free")},
                 unsigned(preferences_.snap), [this](auto i) { preferences_.snap = DockSnap(i); });
        caption(7, tr("area.empty"));
        dropdown(3556, Dlg, right(7), {tr("area.none"), tr("area.full")}, preferences_.implicit_canvas, [this](auto n) {
            preferences_.implicit_canvas = bool(n);
            rebuild = true;
        });
    } else if (settings_page == 8) {
        history_settings(r);
    } else if (settings_page == 7) {
        constexpr Id body = 24810;
        const auto content = r.w - 54;
        put({body, Dlg, Kind::Group, {22, 57, r.w - 31, r.h - 126}});
        const auto col = std::min(171.f, content * .40f);
        auto heading = [&](float y, const std::string& name) {
            label(dynamic_id++, body, {0, y, col - 6, 32}, name, 13);
        };
        auto field = [&](float y) { return Box{col, y, content - col, 32}; };
        float lines = 0;
#ifdef RETAS_MOBILE
        label(dynamic_id++, body, {0, 0, content - 78, 34}, tr("display.lockOrientation"), 14);
        glass_toggle(
            LockOrientation, body, {content - 68, 0, 68, 34}, "", appearance.lock_orientation,
            [this] {
                appearance.lock_orientation = !appearance.lock_orientation;
                poll_display();
                rebuild = true;
            },
            true, tr("display.lockOrientation"));
        label(dynamic_id++, body, {0, 35, content, 24}, tr("display.lockHint"), 12);
        lines = 63;
#endif
        heading(lines, tr("display.line_mode"));
        dropdown(3696, body, field(lines), {tr("display.native"), tr("display.smooth")}, preferences_.canvas_antialias,
                 [this](auto i) { set_canvas_antialias(i != 0); });
        label(3697, body, {0, lines + 34, content, 24}, tr("display.preview_only"), 12);
        heading(lines + 62, tr("shadow.auto_short"));
        dropdown(3698, body, field(lines + 62), {tr("dialogs.off"), tr("dialogs.on")}, preferences_.auto_shadow,
                 [this](auto i) {
                     if (bool(i) != preferences_.auto_shadow)
                         toggle_shadow_sync();
                 });
        label(3699, body, {0, lines + 96, content, 24}, tr("shadow.auto"), 12);
        heading(lines + 124, tr("shadow.clickTool"));
        std::vector<std::string> labels{tr("dialogs.off"), tool_name(Tool::Bucket)};
        std::vector<std::string> choices{"", tool_code(Tool::Bucket)};
        for (const auto& slot : keys.subtools) {
            switch (slot.target()) {
            case Tool::Inspect:
            case Tool::Push:
            case Tool::Width:
            case Tool::Smooth:
            case Tool::Redraw:
            case Tool::LightMove:
            case Tool::Move:
            case Tool::Transform:
                continue;
            default:
                break;
            }
            choices.push_back(slot.id);
            labels.push_back(tool_name(slot.tool) + " · " + display_title(slot.title));
        }
        auto selection = std::ranges::find(choices, preferences_.shadow_tool);
        if (selection == choices.end()) {
            labels.push_back(tr("shadow.unavailable"));
            choices.push_back(preferences_.shadow_tool);
            selection = std::prev(choices.end());
        }
        const auto choice = std::size_t(selection - choices.begin());
        dropdown(
            15728, body, field(lines + 124), std::move(labels), choice,
            [this, choices = std::move(choices)](auto n) { preferences_.shadow_tool = choices.at(n); }, true);
        Widget sample{3780, body, Kind::Canvas, {0, lines + 163, content, 101}};
        sample.paint = [this](ui::Painter& p, Box box) {
            auto palette = ui::palette(scene().theme());
            paint_background(p, box);
            auto it = cache.find(project.active_id());
            if (it == cache.end() || !it->second.picture || project.blank()) {
                if (!wallpaper.image)
                    p.text(box, tr("display.empty"), palette.secondary, 13, ui::Align::Center);
                return;
            }
            auto image = it->second.picture;
            auto stage = fit(box.inset(5), image->width, image->height);
            p.image(stage, image);
            if (wallpaper.image)
                p.box({box.x + 5, box.y + 5, 123, 26}, palette.background, 6);
            p.text({box.x + 10, box.y + 6, 112, 24},
                   tr(preferences_.canvas_antialias ? "display.smooth" : "display.native"), palette.ink, 12);
        };
        put(std::move(sample));
        const float glass_top = workspace_appearance_controls(body, lines + 273, content) + 5;
        label(24816, body, {0, glass_top, content - 108, 30}, tr("dialogs.glass"), 16);
        heading(glass_top + 40, tr("dialogs.apply_to"));
        dropdown(343, body, field(glass_top + 40),
                 {tr("dialogs.tools_properties_and_pop_ups"), tr("dialogs.pop_ups_only"), tr("dialogs.off")},
                 std::size_t(preferences_.placement), [this](auto i) {
                     preferences_.placement = GlassPlacement(i);
                     rebuild = true;
                 });
        const auto option = [&](int row, Id id, std::string name, float ui::Glass::* member, double low, double high,
                                double step) {
            auto describe = [name, member, step](const ui::Glass& material) {
                char text[64];
                std::snprintf(text, sizeof(text), step < .01 ? "%.3f" : step < .1 ? "%.2f" : "%.1f", material.*member);
                if (member == &ui::Glass::control_opacity)
                    return name + "    " + std::to_string(std::lround(material.*member * 100)) + "%";
                return name + "    " + text +
                       (member == &ui::Glass::frost || member == &ui::Glass::bevel || member == &ui::Glass::control_blur
                            ? " pt"
                            : "");
            };
            const auto y = glass_top + 40 + 40 * row;
            label(24810 + row, body, {0, y, col - 6, 32}, describe(scene().glass()));
            Widget control{id, body, Kind::Slider, field(y)};
            control.minimum = low;
            control.maximum = high;
            control.value = scene().glass().*member;
            control.accessible_name = name;
            control.on_event = [row, member, step, describe](auto& scene, Id id, const ui::Event& event) {
                if (event.type != ui::Input::Change)
                    return;
                auto material = scene.glass();
                material.*member = float(std::round(scene.get(id).value / step) * step);
                scene.set_glass(material);
                scene.set_value(id, material.*member);
                scene.set_text(24810 + row, describe(material));
            };
            put(std::move(control));
        };
        option(1, 338, tr("dialogs.frost"), &ui::Glass::frost, 0, 20, .1);
        option(2, 340, tr("dialogs.index_difference"), &ui::Glass::dispersion, 0, .25, .001);
        option(3, 344, tr("dialogs.caustics"), &ui::Glass::caustic, 0, 2, .01);
        option(4, 345, tr("dialogs.edge_radius"), &ui::Glass::bevel, 1, scene().glass().thickness, .1);
        option(5, 28854, tr("glass.tension"), &ui::Glass::tension, 0, 1, .01);
        option(7, 39830, tr("glass.controlBlur"), &ui::Glass::control_blur, 0, 20, .1);
        option(8, 39831, tr("glass.controlOpacity"), &ui::Glass::control_opacity, 0, 1, .01);
        heading(glass_top + 280, tr("glass.spectrum"));
        const auto count = scene().glass().wavelengths;
        dropdown(28855, body, field(glass_top + 280), {tr("glass.fast"), tr("glass.balanced"), tr("glass.realistic")},
                 count == 15  ? 2
                 : count == 5 ? 1
                              : 0,
                 [this](std::size_t index) {
                     auto material = scene().glass();
                     material.wavelengths = index == 2 ? 15 : index == 1 ? 5 : 3;
                     scene().set_glass(material);
                 });
        button(346, body, {content - 104, glass_top, 104, 31}, tr("dialogs.reset"), [this] {
            const Preferences defaults;
            scene().set_glass(defaults.glass);
            appearance.glass_rgb = defaults.appearance.glass_rgb;
            appearance.glass_alpha = defaults.appearance.glass_alpha;
            glass_edit = {};
            preferences_.placement = defaults.placement;
            rebuild = true;
        });
        scene().set_vertical_scroll(body, display_details(body, glass_top + 400, content), display_scroll, 40);
    } else if (settings_page == 6) {
        performance_controls(r);
    } else if (settings_page == 5) {
        alignment_settings(r);
    } else if (settings_page == 4) {
        auto& c = preferences_.cursors;
        caption(0, tr("cursor.group"));
        dropdown(3691, Dlg, right(0),
                 {tr("cursor.pen"), tr("cursor.brush"), tr("cursor.eraser"), tr("cursor.correct"), tr("cursor.shape"),
                  tr("cursor.fill"), tr("cursor.view")},
                 cursor_group, [this](auto i) {
                     cursor_group = i;
                     rebuild = true;
                 });
        caption(1, tr("cursor.style"));
        std::vector<std::string> names;
        for (auto k : {"tool", "none", "cross", "arrow", "dot", "tiny", "target"})
            names.push_back(tr("cursor." + std::string(k)));
        for (auto k : {"size", "tip"}) {
            auto base = tr("cursor." + std::string(k));
            names.push_back(base);
            for (auto mark : {"tool", "cross", "arrow", "dot", "tiny"})
                names.push_back(base + " + " + tr("cursor." + std::string(mark)));
        }
        dropdown(3692, Dlg, right(1), std::move(names), std::size_t(c.shape[cursor_group]), [this](auto i) {
            preferences_.cursors.shape[cursor_group] = CursorShape(i);
            cursor_dirty = true;
        });
        caption(2, tr("cursor.direction"));
        auto side = right(2);
#ifndef RETAS_MOBILE
        side.w = (side.w - 6) / 2;
        dropdown(3698, Dlg, {side.x + side.w + 6, side.y, side.w, side.h}, {tr("cursor.local"), tr("cursor.platform")},
                 c.platform, [this](auto i) {
                     preferences_.cursors.platform = bool(i);
                     cursor_dirty = true;
                 });
#endif
        dropdown(3693, Dlg, side, {tr("cursor.nw"), tr("cursor.ne"), tr("cursor.sw"), tr("cursor.se")}, c.direction,
                 [this](auto i) { preferences_.cursors.direction = unsigned(i); });
        caption(3, tr("cursor.small"));
        dropdown(3694, Dlg, right(3), {tr("cursor.none"), tr("cursor.dot"), tr("cursor.lines")}, c.tiny,
                 [this](auto i) { preferences_.cursors.tiny = unsigned(i); });
        caption(4, tr("cursor.dynamics"));
        dropdown(3695, Dlg, right(4), {tr("cursor.none"), tr("cursor.bearing"), tr("cursor.dynamic")}, c.dynamics,
                 [this](auto i) { preferences_.cursors.dynamics = unsigned(i); });
        caption(5, tr("cursor.hover"));
        dropdown(3696, Dlg, right(5), {tr("dialogs.off"), tr("dialogs.on")}, c.hover,
                 [this](auto i) { preferences_.cursors.hover = i; });
        caption(6, tr("cursor.hide"));
        dropdown(3697, Dlg, right(6), {tr("dialogs.off"), tr("dialogs.on")}, c.hide_drawing,
                 [this](auto i) { preferences_.cursors.hide_drawing = i; });
    } else if (settings_page == 3) {
        button(23630, Dlg, {22, 310, r.w - 44, 32}, tr("movie.settings"), [this] {
            open_movie(true);
            if (movie_dialog.visible)
                modal_settings = false;
        });
        caption(0, tr("session.interval"));
        constexpr std::array<unsigned, 6> seconds{0, 15, 30, 60, 120, 300};
        std::vector<std::string> names{tr("dialogs.off")};
        for (std::size_t i = 1; i < seconds.size(); ++i)
            names.push_back(std::to_string(seconds[i]) + tr("session.seconds"));
        names.push_back(tr("session.custom"));
        names.push_back(tr("session.each"));
        auto field = right(0);
        const bool each = preferences_.every_step;
        const auto current = std::ranges::find(seconds, preferences_.autosave_seconds);
        const auto selection = each            ? seconds.size() + 1
                               : interval_edit ? seconds.size()
                                               : std::size_t(current - seconds.begin());
        const auto edit_width = std::min(125.f, field.w * .42f);
        dropdown(
            3661, Dlg, {field.x, field.y, field.w - edit_width - 7, field.h}, std::move(names), selection,
            [this, seconds](std::size_t i) {
                auto& prefs = preferences_;
                interval_edit.reset();
                prefs.every_step = (i == seconds.size() + 1);
                if (i < seconds.size())
                    prefs.autosave_seconds = seconds[i];
                else if (i == seconds.size())
                    interval_edit = std::to_string(prefs.autosave_seconds ? prefs.autosave_seconds : 60);
                autosave.observed.reset();
                autosave.check_edit = true;
                autosave.due = Clock::now() + std::chrono::seconds(prefs.every_step ? 60 : prefs.autosave_seconds);
                rebuild = true;
            },
            true);
        Widget input{
            3667,
            Dlg,
            Kind::TextField,
            {field.x + field.w - edit_width, field.y, edit_width - 31, field.h},
            0,
            interval_edit.value_or(preferences_.autosave_seconds ? std::to_string(preferences_.autosave_seconds) : "")};
        input.accessible_name = tr("session.custom");
        input.tip = tr("session.customTip");
        input.enabled = !each;
        input.on_event = [this](auto& s, Id id, const auto& event) {
            if (event.type == ui::Input::Change) {
                interval_edit = s.get(id).text;
                if (s.contains(3661))
                    s.set_value(3661, 6);
                if (s.contains(3669))
                    s.set_text(3669, "");
            }
            if (event.type == ui::Input::Action && apply_autosave_interval())
                rebuild = true;
        };
        put(std::move(input));
        label(3668, Dlg, {field.x + field.w - 29, field.y, 30, field.h}, tr("session.seconds"), 12);
        label(3669, Dlg, {237, 265, r.w - 255, 33}, each ? tr("session.coalesce") : tr("session.customTip"), 11);
        caption(1, tr("session.strategy"));
        dropdown(3662, Dlg, right(1), {tr("session.local"), tr("session.write_named")}, preferences_.write_back,
                 [this](auto i) {
                     preferences_.write_back = i;
                     autosave.captured = {};
                 });
        caption(2, tr("session.reopen"));
        dropdown(3663, Dlg, right(2), {tr("dialogs.off"), tr("dialogs.on")}, preferences_.reopen,
                 [this](auto i) { preferences_.reopen = i; });
        label(3664, Dlg, {22, 193, r.w - 44, 28}, tr("session.hint"), 12);
        label(3665, Dlg, {22, 222, r.w - 44, 28}, tr("session.hint2"), 12);
        button(
            3666, Dlg, {22, 269, 200, 31}, tr("session.restore"),
            [this] { exit_environment([this] { restore_session(); }); }, false,
            parked.empty() && !project.modified() && !project.light_modified() && !writing() &&
                !session_path().empty() && fs::is_regular_file(session_path()));
    } else if (settings_page == 2 && show_pen_reports) {
        pen_reports_page(r);
    } else if (settings_page == 2) {
        constexpr Id body = 37930, mode = 37931, scale = 37932, field = 37933, example = 37934;
        put({body, Dlg, Kind::Group, {0, 54, r.w - 6, r.h - 118}});
        const auto indent = std::min(170.f, r.w * .33f);
        auto box = [r, indent](float y) { return Box{indent, y, r.w - indent - 22, 31}; };
        auto caption = [&](Id id, float y, const char* key) { label(id, body, {22, y, indent - 28, 31}, tr(key), 13); };
        caption(350, 5, "pen.unit");
        dropdown(3651, body, box(5), {tr("pen.pixels"), tr("pen.metric")}, options.physical_width, [this](auto i) {
            options.physical_width = preferences_.physical_width = bool(i);
            panels.changed = true;
            rebuild = true;
        });
        caption(37935, 46, "pen.size_steps");
        dropdown(mode, body, box(46), {tr("pen.common_steps"), tr("pen.exponential")}, preferences_.exponential_size,
                 [this](auto i) {
                     preferences_.exponential_size = i != 0;
                     size_steps = {};
                     rebuild = true;
                 });
        caption(37936, 87, "pen.size_base");
        auto set_base = [this](double value) {
            auto& p = preferences_;
            p.brush_size_base =
                std::clamp(std::round(value * 100) / 100., SizeSteps::minimum_base, SizeSteps::maximum_base);
            p.exponential_size = true;
            size_steps = {};
            scene().set_value(mode, 1);
            scene().set_value(scale, p.brush_size_base);
            scene().set_text(field, base_text(p.brush_size_base));
            scene().set_text(example, size_example(p));
        };
        auto bar = box(87);
        bar.w -= 80;
        slider(scale, body, bar, SizeSteps::minimum_base, SizeSteps::maximum_base, preferences_.brush_size_base,
               set_base);
        Widget input{field, body, Kind::TextField, {r.w - 94, 87, 72, 31}, 0, base_text(preferences_.brush_size_base)};
        input.accessible_name = tr("pen.size_base");
        input.tip = tr("pen.size_base_hint");
        input.on_event = [this, set_base](auto& s, Id id, const auto& event) {
            if (!s.contains(id) ||
                (event.type != ui::Input::Blur && !(event.type == ui::Input::KeyDown && event.key == ui::Key::Return)))
                return;
            const auto text = s.get(id).text;
            auto prior = base_text(preferences_.brush_size_base);
            if (text == prior)
                return;
            std::istringstream stream(text);
            stream.imbue(std::locale::classic());
            double value;
            if (stream >> value && stream.eof() && std::isfinite(value) && value >= SizeSteps::minimum_base &&
                value <= SizeSteps::maximum_base)
                set_base(value);
            else {
                s.set_text(id, prior);
                message(tr("pen.size_base_hint"));
            }
        };
        put(std::move(input));
        label(example, body, {22, 120, r.w - 44, 24}, size_example(preferences_), 12);
        caption(351, 148, "pen.antialias");
        dropdown(3652, body, box(148), {tr("dialogs.off"), tr("dialogs.on")}, preferences_.live_antialias,
                 [this](auto i) {
                     preferences_.live_antialias = bool(i);
                     options.live_antialias = preferences_.canvas_antialias && preferences_.live_antialias;
                     rebuild = true;
                 });
        button(3659, body, {r.w - 267, 187, 118, 31}, tr("pressure.title"), [this] { open_pressure(); });
        button(3755, body, {r.w - 142, 187, 120, 31}, tr("tilt.title"), [this] { open_pressure(true); });
        label(3653, body, {22, 188, r.w - 301, 30}, tr("pen.unit_hint"), 12);
        if (project.active_id() && !project.blank()) {
            const auto dpi = owner_dpi();
            auto size = tool_size(Tool::Pen, options, keys);
            char measure[128];
            std::snprintf(measure, sizeof(measure), "%.1f dpi   ·   %s   ≈   %.2f px", dpi, size.text().c_str(),
                          size.at_dpi(dpi));
            label(3654, body, {22, 222, r.w - 44, 28}, tool_name(Tool::Pen) + "    " + measure, 13);
        }
        label(3655, body, {22, 253, r.w - 210, 24}, tr("pen.rate"), 12);
        button(
            3658, body, {r.w - 182, 249, 160, 31}, tr("pen.bridge"),
            [this] {
                preferences_.bridge_drag_gaps = !preferences_.bridge_drag_gaps;
                rebuild = true;
            },
            preferences_.bridge_drag_gaps, true, tr("pen.bridge_help"));
        label(3656, body, {22, 285, r.w - 208, 28}, pen_reports.front().describe(), 13);
        button(
            3760, body, {r.w - 182, 286, 160, 31}, tr("pen.report"),
            [this] {
                show_pen_reports = true;
                pen_report = 0;
                rebuild = true;
            },
            false, pen_reports.front().events != 0);
        label(3657, body, {22, 324, r.w - 44, 24}, tr("pen.trackpad"), 12);
        auto toggle = [&](unsigned i, const char* key, bool* setting) {
            const auto w = (r.w - 44) / 4;
            button(
                3720 + i, body, {22 + i * w, 353, w - 4, 32}, tr(key),
                [this, setting] {
                    *setting = !*setting;
                    rebuild = true;
                },
                *setting);
        };
        toggle(0, "pen.pan", &preferences_.trackpad_pan);
        toggle(1, "pen.zoom", &preferences_.trackpad_zoom);
        toggle(2, "pen.rotate", &preferences_.trackpad_rotate);
        toggle(3, "pen.swipe", &preferences_.trackpad_swipe);
        scene().set_vertical_scroll(body, 391, 0, 36);
    }
    button(3551, Dlg, {20, r.h - 56, (r.w - 264) * .48f, 34}, tr("liquid.title"),
           [this] { exit_environment([this] { liquid.settings = true; }); });
    button(3550, Dlg, {22 + (r.w - 264) * .49f, r.h - 56, (r.w - 264) * .51f, 34}, tr("icc.settings"),
           [this] { exit_environment([this] { open_color_panel(); }); });
    button(
        347, Dlg, {r.w - 224, r.h - 56, 91, 34}, tr("dialogs.this_session"),
        [this] { finish_environment(SettingsChoice::Session); }, false, !background_job.valid());
    button(
        341, Dlg, {r.w - 126, r.h - 56, 104, 34}, tr("dialogs.save_settings"),
        [this] { finish_environment(SettingsChoice::Save); }, true,
        !opts.settings.empty() && !settings_error && !background_job.valid());
}
void App::new_dialog() {
    cut_page(CutPage::Create);
}
bool App::close_requested() {
    if (image_chooser) {
        if (!dialog)
            close_image_chooser();
        return false;
    }
    if (brush_book.picker) {
        brush_book.picker.reset();
        rebuild = true;
        return false;
    }
    if (settings_prompt || configuration ||
        (window && scene().modal() == Dlg &&
         (shortcuts_open || modal_settings || liquid.settings || liquid.pager_settings || calibration || light_editor ||
          brush_editor || modal_color || printer.visible || finishing.visible || movie_dialog.visible || image_export ||
          motion_options || timing_options || modal_previews))) {
        dismiss_settings();
        return false;
    }
    if (releasing()) {
        deferred.emplace_back([this] {
            if (close_requested())
                window->close();
        });
        return false;
    }
    if (gesture) {
        message(tr("save.liftBeforeClose"));
        return false;
    }
    poll_input_settings(true);
    if (masks.busy()) {
        message(tr("matte.busy"));
        return false;
    }
    if (brush_book.dirty || brush_book.saving.valid() || brush_book.importer_busy() || brush_book.exporting.valid()) {
        brush_book.save();
        brush_book.quit = true;
        return false;
    }
    if (file_view.writing.valid() || !file_view.pending.empty()) {
        message(tr("files.in_progress"));
        return false;
    }
    if (finish_job.writing.valid()) {
        message(tr("finish.quit"));
        if (home.visible)
            continue_project();
        show_panel(Panel::Tasks);
        return false;
    }
    if (movies.busy()) {
        message(tr("movie.quit"));
        if (!home.visible)
            show_panel(Panel::Tasks);
        else
            continue_project();
        return false;
    }
    if (has_background_writes()) {
        message(tr("dialogs.wait_for_the_background_save_before_closing"));
        return false;
    }
    if (cut.job.valid() || xview.adding.valid()) {
        message(tr("cut.writing"));
        return false;
    }
    if (batch.job.valid() || batch.ready) {
        message(tr("batch.wait"));
        show_panel(Panel::Batch);
        return false;
    }
    chart_save_drafts();
    if (printer.prepare.valid()) {
        message(tr("print.preparing"));
        return false;
    }
    if (exporting.valid()) {
        message(tr("dialogs.wait_for_the_background_save_before_closing"));
        return false;
    }
    if (autosave.job.valid()) {
        autosave.quit = autosave.again = true;
        return false;
    }
    if (!saving.empty() || autosave.score.valid() || autosave.media.valid() || work_job.valid() || opening.valid()) {
        message(tr("dialogs.wait_for_the_background_save_before_closing"));
        return false;
    }
    if (dialog)
        return false;
    const bool art =
        project.modified() || std::ranges::any_of(parked, [](auto& pair) { return pair.second.project.modified(); });
    const bool light = project.light_modified() ||
                       std::ranges::any_of(parked, [](auto& pair) { return pair.second.project.light_modified(); });
    if (!art && !light) {
        remember_layout();
        return !preferences_.reopen || !checkpoint(true, true);
    }
    // Saving a named cut's changed references also matters when the next
    // launch starts fresh. A disabled or failed autosave must leave a choice.
    if (!art && preferences_.write_back && preferences_.auto_enabled() && checkpoint(true, true))
        return false;
    if (scene().contains(Dlg))
        return false;
    if (motion)
        leave_motion();
    cancel();
    playing = false;
    auto r = center(scene().viewport(), 518, 164);
    Widget w{Dlg, 0, Kind::Modal, r, 25};
    w.on_event = [](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            s.remove(id);
    };
    put(w);
    label(501, Dlg, {22, 17, 470, 33},
          tr(!art             ? "pager.unsaved"
             : parked.empty() ? "dialogs.unsaved_drawings_or_timing"
                              : "views.quit_all"),
          18);
    label(502, Dlg, {22, 54, r.w - 44, 28}, tr("session.close_hint"), 12);
    button(
        505, Dlg, {15, 98, (r.w - 44) / 3, 36}, tr("session.keep"),
        [this] {
            scene().remove(Dlg);
            if (!checkpoint(true, true))
                message(tr("session.unavailable"));
        },
        true, !session_path().empty() && !autosave.suspended);
    button(503, Dlg, {22 + (r.w - 44) / 3, 98, (r.w - 44) / 3, 36}, tr("dialogs.discard_close"), [this] {
        scene().remove(Dlg);
        remember_layout();
        if (!checkpoint(true, true, true))
            window->close();
    });
    button(
        504, Dlg, {29 + 2 * (r.w - 44) / 3, 98, (r.w - 44) / 3, 36}, tr("dialogs.keep_editing"),
        [this] { scene().remove(Dlg); }, true);
    return false;
}
}  // namespace retas::studio
