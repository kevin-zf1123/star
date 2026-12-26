#include "app.hpp"
#include "eraser_options.hpp"
#include <algorithm>
#include <cmath>
#include "retas/native_preference_host.hpp"

namespace retas::studio {
using ui::Align;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
void App::inspector(Box b, bool sheet) {
    const auto w = std::max(176.f, b.w - 24);
    float y = 5;
#ifndef RETAS_MOBILE
    if (sdk_replace("star.panel.inspector")) {
        sdk_controls("star.panel.inspector", InspectorBody, y, b.w);
        scroll_panel(InspectorBody, y + 6);
        return;
    }
#endif
    if (sheet && project.sheet())
        sheet_inspector(w, y);
    else if (sheet) {
        if (project.has_sheet_view()) {
            button(
                14801, InspectorBody, {12, y, w, 34}, tr(xview.open ? "xsheet.to_paper" : "sheet_pages.original"),
                [this] { toggle_sheet(); }, true);
            y += 39;
        }
        label(122, InspectorBody, {12, y, w, 30}, tr("inspector.no_timing_sheet"));
        y += 36;
    } else
        drawing_inspector({0, 0, w + 24, b.h}, y);
#ifndef RETAS_MOBILE
    sdk_controls("star.panel.inspector", InspectorBody, y, b.w);
#endif
    scroll_panel(InspectorBody, y + 6);
}
void App::sheet_inspector(float w, float& y) {
    auto& sheet = *project.sheet();
    const auto& g = sheet.data().general;
    button(
        14801, InspectorBody, {12, y, w, 34}, tr(xview.open ? "xsheet.to_paper" : "xsheet.on_canvas"),
        [this] { toggle_sheet(); }, true);
    y += 39;
    label(122, InspectorBody, {14, y, w, 25},
          std::to_string(g.frame_count) + tr("inspector.frames") + std::to_string(g.fps) + " fps");
    y += 32;
    dropdown(123, InspectorBody, {12, y, w, 30}, {tr("inspector.key_animation"), tr("inspector.inbetween")},
             bank == ScoreBank::Primary ? 0 : 1, [this](auto v) {
                 bank = v ? ScoreBank::Derived : ScoreBank::Primary;
                 seek(frame);
             });
    y += 38;
    std::vector<std::string> names;
    for (const auto& l : layers(sheet.data(), bank)) {
        try {
            names.push_back(decode_native_preference_text(l.name, project.encoding()));
        } catch (...) {
            names.push_back(tr("inspector.track") + std::to_string(names.size() + 1));
        }
    }
    dropdown(124, InspectorBody, {12, y, w, 30}, names, track, [this](auto v) {
        track = v;
        seek(frame);
    });
    y += 42;
    label(125, InspectorBody, {14, y, w, 22},
          tr("inspector.frame") + std::to_string(frame + 1) + tr("inspector.drawing_number"));
    y += 27;
    auto value = exposure_marker(layers(sheet.data(), bank).at(track).cells.at(frame), project.encoding());
    if (value == "│" || value == "×" || value == "○" || value == "●")
        value.clear();
    Widget field{EditCell, InspectorBody, Kind::TextField, {12, y, w - 57, 31}, 0, value};
    if (edit_draft)
        field.text = *edit_draft;
    field.on_event = [this](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            edit_draft = s.get(id).text;
        if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
            sheet_command(0);
    };
    put(field);
    button(126, InspectorBody, {w - 39, y, 51, 31}, tr("inspector.set"), [this] { sheet_command(0); });
    y += 37;
    const std::string marks[]{tr("inspector.hold"), tr("inspector.blank"), "○", "●"};
    for (int i = 0; i < 4; ++i)
        button(127 + i, InspectorBody, {12 + i * (w + 4) / 4, y, (w - 12) / 4, 29}, marks[i],
               [this, i] { sheet_command(i + 1); });
    y += 38;
    button(
        132, InspectorBody, {12, y, w / 2 - 3, 30}, tr("inspector.undo_sheet"), [this] { sheet_command(5); }, false,
        sheet.can_undo());
    button(
        133, InspectorBody, {15 + w / 2, y, w / 2 - 3, 30}, tr("inspector.redo_sheet"), [this] { sheet_command(6); },
        false, sheet.can_redo());
    y += 41;
    button(14802, InspectorBody, {12, y, w / 2 - 3, 31}, tr("cut.add"), [this] { cut_page(CutPage::Add); });
    button(14803, InspectorBody, {15 + w / 2, y, w / 2 - 3, 31}, tr("cut.export"),
           [this] { cut_page(CutPage::Export); });
    y += 36;
    button(134, InspectorBody, {12, y, w, 30}, tr("inspector.save_sxf"), [this] { sheet_file(false); });
    y += 36;
    button(135, InspectorBody, {12, y, w / 2 - 3, 30}, tr("inspector.export_xdts"), [this] { sheet_file(true); });
    button(
        137, InspectorBody, {15 + w / 2, y, w / 2 - 3, 30}, tr("inspector.import_xdts"),
        [this] { import_sheet_file(false); }, false, true, tr("inspector.import_into_this_bank_undo_in_one_step"));
    y += 36;
    button(
        136, InspectorBody, {12, y, w / 2 - 3, 30}, tr("inspector.follow_keys"), [this] { show_original(true); },
        project.following());
    button(138, InspectorBody, {15 + w / 2, y, w / 2 - 3, 30}, tr("inspector.check_links"), [this] {
        report = project.exposure_report();
        report_start = 0;
        modal_report = true;
        rebuild = true;
    });
    y += 36;
    if (project.manual_mapping(bank, track, frame) || project.blank()) {
        const bool mapped = bool(project.manual_mapping(bank, track, frame));
        button(
            152, InspectorBody, {12, y, w, 30},
            mapped ? tr("inspector.review_or_clear_this_mapping") : tr("inspector.choose_a_drawing"),
            [this] { offer_mapping(true); }, mapped,
            held_label(sheet.data(), bank, track, frame, project.encoding()).has_value() &&
                !project.drawings().empty());
        y += 36;
    }
    if (sheet.exchange_source(bank)) {
        button(
            153, InspectorBody, {12, y, w, 30}, tr("inspector.export_fresh_xdts"), [this] { sheet_file(true, false); },
            false, true, tr("inspector.save_timing_without_dialogue_or_camera_data_from"));
        y += 36;
    }
    button(20298, InspectorBody, {12, y, w, 30}, tr("work.title"), [this] {
        close_popup_panel();
        show_panel(Panel::Assignments);
    });
    y += 36;
    button(139, InspectorBody, {12, y, w / 2 - 3, 30}, tr("inspector.link_ats"), [this] { import_sheet_file(true); });
    auto* source = project.production();
    auto work =
        source ? source->assignment(sheet.data(), project.encoding(), track, frame) : std::optional<Assignment>{};
    button(
        140, InspectorBody, {15 + w / 2, y, w / 2 - 3, 30}, tr("inspector.assign_work"),
        [this, work] {
            draft = work;
            modal_assignment = true;
            rebuild = true;
        },
        false, work && !work_job.valid(), tr("inspector.save_a_copy_of_the_ats_assignments"));
    y += 36;
    if (work) {
        std::string name = tr("input.unassigned");
        for (const auto& person : source->people())
            if (person.id == work->assignee)
                name = person.name;
        label(141, InspectorBody, {14, y, w, 25},
              tr("inspector.inbetween_2") + work->label + "  ·  " + name +
                  (work->complete ? tr("inspector.complete") : tr("inspector.in_progress")));
    } else if (source)
        label(141, InspectorBody, {14, y, w, 25}, tr("inspector.no_matching_ats_drawing_at_this_frame"));
    else if (!project.production_notice().empty())
        label(141, InspectorBody, {14, y, w, 25}, tr("inspector.ats_not_linked_check_tracks_and_file_format"));
    if (source || !project.production_notice().empty())
        y += 25;
}
void App::drawing_inspector(Box b, float& y) {
    const auto w = b.w - 24;
    if (!project.active_id() || project.blank()) {
        label(142, InspectorBody, {14, y, w, 28}, tr("inspector.blank_choose_a_drawing"));
        return;
    }
    const auto& active = project.active();
    const auto& doc = *active.document;
    label(142, InspectorBody, {14, y, w, 28}, active.name + (doc.modified() ? "  •" : ""), 15);
    y += 32;
    const auto& d = doc.data;
    label(143, InspectorBody, {14, y, w, 20},
          std::to_string(d.base.width()) + " × " + std::to_string(d.base.height()) + "   " +
              std::to_string(int(d.base.dpi)) + " dpi",
          12);
    y += 32;
    std::vector<std::string> names;
    std::vector<std::pair<int, int>> planes;
    std::size_t current = 0;
    for (std::size_t i = 0; i < d.layers.size(); ++i) {
        auto& layer = d.layers[i];
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            const auto title = plane_title(i, j);
            if (int(i) == d.current_layer && int(j) == layer.current_plane)
                current = planes.size();
            names.push_back(std::to_string(i + 1) + "." + std::to_string(j + 1) + "   " + title);
            planes.emplace_back(int(i), int(j));
        }
    }
    dropdown(144, InspectorBody, {12, y, w, 32}, names, current, [this, planes](auto n) {
        cancel();
        auto [i, j] = planes.at(n);
        select_art_plane(i, j);
    });
    y += 47;
    if (d.current_layer >= 0 && d.layers.at(d.current_layer).family == 0x40001000) {
        label(15721, InspectorBody, {12, y, w, 23}, tr("layers.frame_help"), 12);
        y += 26;
        button(
            15722, InspectorBody, {12, y, w, 30}, tr("layers.new_raster"),
            [this] { layer_command("STUDIO_NEW_RASTER"); }, false, project.editable());
        y += 35;
    }
    button(
        192, InspectorBody, {12, y, w, 30}, tr("inspector.save_all_drawings_sheet"), [this] { save_all(); }, false,
        !dialog && !writing());
    y += 35;
    button(
        168, InspectorBody, {12, y, w, 30}, tr("inspector.export_png"), [this] { export_png(); }, false,
        !exporting.valid(), tr("inspector.export_artwork_without_shadow_guides_selections_references_or"));
    y += 35;
    button(
        167, InspectorBody, {12, y, w, 30}, tr("inspector.add_selection_to_light_table"),
        [this] {
            project.reference(selection);
            selection.clear();
            rebuild = true;
        },
        false, !selection.empty(), keys.hint("inspector.multi_select_drawings_in_the_order_you_want"));
    y += 35;
    for (auto ref : project.references()) {
        const auto& draw = project.drawing(ref.id);
        button(
            dynamic_id++, InspectorBody, {12, y, w, 27}, draw.name + "  " + std::to_string(ref.opacity) + "%  ×",
            [this, ref] {
                project.unreference(ref.key(), ref.scope);
                rebuild = true;
            },
            false, true, tr("inspector.remove_reference"));
        y += 32;
    }
    plugin_controls(RETAS_INSPECTOR, InspectorBody, y, b.w);
}
void App::swatches(float w, float& y) {
    constexpr auto& colors = drawing_colors;
    float step = w / float(colors.size());
    for (std::size_t i = 0; i < colors.size(); ++i) {
        const auto rgb = colors[i];
        const auto packed = pack_ink(rgb);
        Widget swatch{160 + i, PropertyBody, Kind::Button, {12 + i * step, y, step - 3, 27}};
        char value[9];
        std::snprintf(value, sizeof(value), "#%06X", rgb);
        swatch.tip = swatch.accessible_name = value;
        swatch.selected = options.color == packed;
        swatch.paint = [rgb](auto& p, Box r) { p.box(r.inset(3), Color::rgb(rgb), 5, {}, 0, 1); };
        swatch.on_event = [this, rgb](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action) {
                set_color(rgb);
                rebuild = true;
            }
        };
        put(swatch);
    }
    y += 42;
}
void App::size_units(Tool group, float w, float& y) {
    const std::string key(keys.current(group));
    const auto setting = keys.size_unit(group);
    const auto locked = keys.size_locked(group);
    property_key("pen.unit", true, "pen.unit_hint");
    const float pitch = (w + 4) / 3;
    for (int i = 0; i < 3; ++i) {
        auto next = i == 2 ? std::optional<bool>{} : std::optional<bool>{i == 1};
        button(
            i == 2 ? 24892 : 24600 + i, PropertyBody, {12 + i * pitch, y, pitch - 4, 28},
            i == 2 ? tr("pen.inherit") : (i == 1 ? "mm" : "px"),
            [this, group, key, next] {
                if (keys.current(group) != key || keys.size_locked(group) || keys.size_unit(group) == next)
                    return;
                if (auto* slot = keys.edit_slot(key))
                    slot->size_metric = next;
                else if (next)
                    keys.native_units[group] = *next;
                else
                    keys.native_units.erase(group);
                size_steps = {};
                preview_brush_size();
                save_correction_options();
            },
            next == setting, !locked, tr(i == 2 ? "pen.inheritHint" : (i ? "pen.metric" : "pen.pixels")));
    }
    y += 34;
}
void App::tool_options(Tool tool, float w, float& y) {
    if (layer_move_tool() || keys.target(tool) == Tool::LightMove) {
        property_group("placement.title");
        reference_options(w, y);
        if (free_transform && free_transform->lighting())
            return;
        property_group("shelf.methods");
    }
    const auto family = tool;
    tool = routing_controls(family, w, y);
    button(26806, PropertyBody, {12, y, w, 31}, tr("toolIO.title"), [this] { open_tool_manager(); });
    y += 36;
    property_group(line_correction(tool) ? "shelf.correction" : tool == Tool::Ink ? "shelf.brush" : "shelf.render");
    auto* source = keys.edit_slot(keys.current(family));
    if (tool == Tool::Inspect) {
        inspection_panel(w, y);
        return;
    }
    if (tool == Tool::Rectangle || tool == Tool::Wand || tool == Tool::Trace || tool == Tool::SelectRegion ||
        tool == Tool::SelectLine) {
        property_group("shelf.select");
        line_selection_options(w, y);
    }
    const auto* operation = source ? source->output() : native_output(family);
    if (operation && view_operation(operation->output)) {
        if (tool == Tool::Object || tool == Tool::Transform || tool == Tool::SelectLine) {
            selection_options(tool, w, y);
            return;
        }
        if (tool != Tool::Text) {
            view_options(family, *operation, w, y);
            return;
        }
    }
    if (line_correction(tool)) {
        correction_options(tool, w, y, source);
        return;
    }
    if (source && source->eraser_tip() && source->route.empty())
        eraser_controls(*this, *source, w, y);
    if (tool >= Tool::Mix || (tool != Tool::Text && source && !source->route.empty())) {
        process_options(family, w, y);
        return;
    }
    if (tool == Tool::Text) {
        if (operation && operation->output == Output::CircularText)
            arc_options(family, *operation, w, y);
        auto* plane = project.active().document->data.active_plane();
        button(
            21780, PropertyBody, {12, y, w, 30}, tr("type.edit"), [this] { type_at({}, true); }, false,
            plane && plane->family == 0x40000004 && !plane->opaque);
        y += 36;
        label(21781, PropertyBody, {12, y, w, 53}, tr("type.hint"), 12);
        y += 58;
        swatches(w, y);
        return;
    }
    if (tool == Tool::Ink) {
        brush_properties(w, y);
        swatches(w, y);
        return;
    }
    if (tool == Tool::Pen) {
        button(
            3860, PropertyBody, {12, y, w, 29}, tr("brush.library"), [this] { open_brushes(); }, false,
            brush_book.ready);
        y += 35;
    }
    if (tool == Tool::Bucket) {
        property_group("shelf.fill");
        auto save = [this] {
            if (!settings_error && !opts.settings.empty())
                preferences_.save(opts.settings);
            rebuild = true;
        };
        auto option = [&](Id id, const char* key, auto& field) {
            button(
                id, PropertyBody, {12, y, w, 29}, tr(key),
                [save, &field] {
                    field = !field;
                    save();
                },
                bool(field));
            y += 34;
        };
        auto adjust = [&](Id id, const char* key, int& field, int limit) {
            auto title = tr(key);
            label(id, PropertyBody, {14, y, w, 22}, title + std::to_string(field));
            Widget slide{id + 1, PropertyBody, Kind::Slider, {12, y + 21, w, 24}};
            slide.maximum = limit;
            slide.value = field;
            slide.on_event = [this, save, &field, id, title](auto& s, Id control, const auto& event) {
                if (event.type == ui::Input::Change) {
                    field = int(std::lround(s.get(control).value));
                    sync_text(id, title + std::to_string(field));
                    if (!s.captured())
                        save();
                }
                if (event.type == ui::Input::Up)
                    save();
            };
            put(slide);
            y += 48;
        };
        auto& cfg = preferences_.bucket;
        option(20900, "fill.slide", preferences_.slide_fill);
        option(20901, "fill.over", preferences_.fill_over);
        option(20902, "fill.close", cfg.close_gap_on);
        if (cfg.close_gap_on)
            adjust(20903, "fill.gap", cfg.close_gap_distance_px, 200);
        adjust(20905, "fill.margin", cfg.color_margin, 255);
        option(20907, "fill.leak", cfg.stop_if_leaked);
        option(20908, "fill.separated", cfg.fill_separated);
        property_group("shelf.refs");
        option(20909, "fill.line", cfg.use_light_line);
        option(20910, "fill.color", cfg.use_light_color);
        label(20911, PropertyBody, {14, y, w, 24}, tr("fill.tip"), 11);
        y += 29;
    }
    auto size_field = [&](ToolSize size, ui::Id id, std::string caption) {
        label(id, PropertyBody, {12, y, w - 68, 26}, caption + size.text());
        auto change = [this, size, id, caption](double v) {
            if (keys.size_locked(options.tool))
                return;
            size.set(v);
            queue_input_settings();
            preview_brush_size();
            sync_text(id, caption + size.text());
            sync_value(id + 1, size.value());
        };
        button(id + 10000, PropertyBody, {w - 52, y, 30, 24}, "−",
               [this, size, change] { change(next_width(size, false)); }, false, !size.locked);
        button(id + 11000, PropertyBody, {w - 20, y, 30, 24}, "+",
               [this, size, change] { change(next_width(size, true)); }, false, !size.locked);
        size_slider(id + 1, {12, y + 25, w, 24}, size.step(), size.maximum(), size.value(), change);
        y += 56;
    };
    property_group("shelf.render");
    if (auto size = tool_size(tool, options, keys)) {
        size_units(family, w, y);
        size_field(size, 146, tr("inspector.size"));
    }
    if (tool == Tool::Rectangle || tool == Tool::Wand || tool == Tool::Object || tool == Tool::Trace ||
        tool == Tool::Transform || tool == Tool::Dust) {
        selection_options(tool, w, y);
        return;
    }
    if (tool == Tool::Pen || tool == Tool::Eraser || tool == Tool::Brush) {
        bool* pressure_on = tool == Tool::Pen     ? &options.pen.pressure
                            : tool == Tool::Brush ? &options.brush.pressure_on
                                                  : &options.eraser.pressure_on;
        button(
            148, PropertyBody, {12, y, w / 2 - 3, 29}, tr("inspector.pressure"),
            [this, pressure_on] {
                *pressure_on = !*pressure_on;
                rebuild = true;
            },
            *pressure_on);
        if (tool == Tool::Pen)
            button(
                149, PropertyBody, {15 + w / 2, y, w / 2 - 3, 29}, tr("inspector.magnet"),
                [this] {
                    options.pen.magnet = !options.pen.magnet;
                    rebuild = true;
                },
                options.pen.magnet);
        y += 37;
        if (tool == Tool::Pen) {
            property_group("shelf.correction");
            label(150, PropertyBody, {14, y, w, 22},
                  tr("inspector.stabilization") +
                      std::to_string(options.pen.sampling ? options.pen.sampling_level : 0));
            slider(151, PropertyBody, {12, y + 21, w, 23}, 0, 20, options.pen.sampling ? options.pen.sampling_level : 0,
                   [this](auto v) {
                       int level = int(std::round(v));
                       options.pen.sampling = level != 0;
                       options.pen.sampling_level = std::max(1, level);
                       sync_text(150, tr("inspector.stabilization") + std::to_string(level));
                   });
            y += 50;
        }
    }
    if (tool == Tool::Eraser && source)
        eraser_controls(*this, *source, w, y);
    property_group("shelf.ink");
    if (tool == Tool::Pen || tool == Tool::Brush || tool == Tool::Pencil) {
        label(195, PropertyBody, {12, y, w, 22},
              tr("inspector.opacity") + std::to_string(int(std::round(ink_opacity * 100))) + "%");
        slider(196, PropertyBody, {12, y + 21, w, 23}, 0, 100, ink_opacity * 100, [this](auto n) {
            ink_opacity = float(n / 100);
            sync_text(195, tr("inspector.opacity") + std::to_string(int(std::round(n))) + "%");
        });
        y += 49;
    }
    label(154, PropertyBody, {14, y, w, 23}, tr("inspector.drawing_color"));
    y += 26;
    swatches(w, y);
}
}  // namespace retas::studio
