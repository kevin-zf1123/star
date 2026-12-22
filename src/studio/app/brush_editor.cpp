#include "retas/brush/cache.hpp"
#include "app.hpp"
#include "../../io/brush/library_data.hpp"
#include <nlohmann/json.hpp>
#include <spiderui/text.hpp>
#include <algorithm>
#include <cmath>
#include <memory>

namespace retas::studio {
namespace {
using Box = ui::Rect;
using brush::Style;
using ui::Id;
using ui::Kind;
using ui::Widget;
constexpr Id list = 3801, body = 3802, preview = 3803, notice = 3804, title = 3805;
// Long material names often only differ in the final brush number.
// Measure in the system font and keep the unabridged name in the tooltip
// and editor. Reuse captions for the lifetime of this inspector width.
std::string brush_caption(BrushEditor& editor, const std::string& name, float width) {
    if (editor.caption_width != width) {
        editor.captions.clear();
        editor.caption_width = width;
    }
    auto [it, added] = editor.captions.try_emplace(name);
    if (!added)
        return it->second;
    auto fits = [&](std::string_view label) { return ui::rasterize_text(label, Widget{}.font_size)->width <= width; };
    if (fits(name))
        return it->second = name;
    std::vector<std::size_t> cut;
    for (std::size_t i = 0; i < name.size(); ++i)
        if ((static_cast<unsigned char>(name[i]) & 0xc0) != 0x80)
            cut.push_back(i);
    const auto n = cut.size();
    cut.push_back(name.size());
    auto make = [&](std::size_t count) {
        return name.substr(0, cut[(count + 1) / 2]) + "…" + name.substr(cut[n - count / 2]);
    };
    std::size_t low = 0, high = n;
    while (low + 1 < high) {
        const auto middle = low + (high - low) / 2;
        if (fits(make(middle)))
            low = middle;
        else
            high = middle;
    }
    return it->second = make(low);
}
const auto& modes() {
    static const auto values = [] {
        std::vector<brush::Composite> result;
        for (unsigned i = 0; i <= unsigned(brush::Composite::Divide); ++i)
            if (brush::supported_composite(i))
                result.push_back(brush::Composite(i));
        return result;
    }();
    return values;
}
void change(BrushEditor& edit) {
    edit.dirty = true;
    edit.confirm_delete = false;
    edit.notice.clear();
    ++edit.preview_request;
}
ui::Picture render_example(Style s, Pixel color, Pixel secondary, double dpi, bool swatch) {
    // Render in a separate scratch plane at a zoom that fits the sample.
    // The tablet trace goes through the same engine, including stored tips.
    constexpr int w = 720, h = 156;
    brush::Stroke stroke;
    stroke.diameter = std::clamp(s.pixels(dpi), swatch ? 6. : 0., h * .4);
    stroke.secondary = secondary;
    stroke.color = color;
    stroke.style = std::make_shared<const Style>(std::move(s));
    stroke.device = brush::ContactSource::Tablet;
    stroke.seed = 1;
    Raster empty(w, h, 32, dpi);
    bool dark = stroke.style->blend == brush::Composite::Erase || stroke.style->blend == brush::Composite::CompareErase;
    if (stroke.style->mix && !dark && !swatch) {
        // A coloured underpainting makes bleed and pigment pickup visible
        // in the editor without sampling the user's current document.
        for (int y = 0; y < h; ++y)
            for (int x = w / 3; x < 2 * w / 3; ++x)
                empty.set_pixel(x, y, x < w / 2 ? Pixel::rgba8(246, 189, 92) : Pixel::rgba8(77, 169, 201));
    }
    if (dark)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                empty.set_pixel(x, y, Pixel::rgba8(37, 42, 52));
    brush::Engine engine(empty, stroke);
    for (std::uint64_t i = 0; i <= 140; ++i) {
        const auto t = i / 140.;
        engine.append({44 + t * (w - 88), h * .5 + 34 * std::sin(6.283185307179586 * t),
                       .12 + .88 * std::sin(t * 3.141592653589793), -32 * t, 16 * t, 180 * t, (1 + i) * 5000000ULL});
    }
    engine.finish();
    auto image = std::make_shared<ui::Image>(w, h);
    image->color_space = 1;
    const auto& r = engine.result();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            auto q = r.pixel(x, y);
            auto* dst = image->rgba.data() + 4 * (y * w + x);
            dst[0] = q.r / 257;
            dst[1] = q.g / 257;
            dst[2] = q.b / 257;
            dst[3] = q.a / 257;
            if (swatch) {
                // A neutral alpha silhouette can be tinted on the shelf or
                // on the split light/dark tool preview without a second job.
                dst[0] = dst[1] = dst[2] = 255;
                if (dark)
                    dst[3] = 255 - dst[3];
            }
        }
    return image;
}
}  // namespace
ui::Picture material_sample(const brush::Style& style) {
    return render_example(style, Pixel::rgba8(43, 49, 60), Pixel::rgba8(100, 137, 207), 144., true);
}
std::vector<std::string> blend_labels() {
    std::vector<std::string> out;
    for (auto mode : modes())
        out.push_back(tr("brush.blend." + std::to_string(unsigned(mode))));
    return out;
}
std::size_t blend_row(brush::Composite c) {
    return std::ranges::find(modes(), c) - modes().begin();
}
brush::Composite blend_value(std::size_t i) {
    return modes().at(i);
}
void App::open_brushes() {
    if (dialog || opening.valid() || gesture || motion)
        return;
    if (!brush_book.ready) {
        message(tr("brush.loading"));
        return;
    }
    close_popup_panel();
    auto* slot = active_tip();
    if (!slot || !slot->options.ink_style) {
        message(tr("brush.no_preset"));
        return;
    }
    brush_editor = std::make_shared<BrushEditor>();
    edit_brush(slot->id);
}
void App::close_brushes() {
    brush_editor.reset();
    rebuild = true;
}
void App::exit_brushes() {
    if (!brush_editor || brush_book.baking.valid())
        return;
    const auto& edit = *brush_editor;
    const auto* slot = keys.slot(edit.id);
    if (!slot || !slot->options.ink_style) {
        close_brushes();
        return;
    }
    const auto& original = *slot->options.ink_style;
    const bool changed =
        edit.dirty && (edit.name != display_title(slot->title) || edit.style.dual != original.dual ||
                       edit.style.tips != original.tips || edit.style.paper != original.paper ||
                       brush::library_data::parameters(edit.style) != brush::library_data::parameters(original));
    request_settings_exit(
        SettingsArea::Brush, changed,
        [this](SettingsChoice choice) {
            if (choice == SettingsChoice::Save) {
                register_brush(false);
                return;
            }
            if (choice == SettingsChoice::Session) {
                const auto& edit = *brush_editor;
                const auto* original = keys.slot(edit.id);
                if (!original || edit.name.empty())
                    throw std::invalid_argument("brush.name_needed");
                edit.style.validate();
                auto preset = original->as_preset();
                temporary_brushes.try_emplace(edit.id, preset);
                if (display_title(preset.title) != edit.name)
                    preset.title = edit.name;
                preset.style = std::make_shared<const brush::Style>(edit.style);
                keys.add_brush(preset, options);
                keys.select(edit.id, options);
                temporary_settings.insert(SettingsArea::Brush);
                message(tr("settings.session_hint"));
            }
            close_brushes();
        },
        !brush_book.protected_file);
}
void App::edit_brush(std::string_view id) {
    auto* slot = keys.slot(id);
    if (!slot || !slot->owns_tip() || !slot->options.ink_style)
        throw std::invalid_argument("brush.no_preset");
    auto& e = *brush_editor;
    e.id = slot->id;
    e.name = display_title(slot->title);
    e.style = *slot->options.ink_style;
    e.node.reset();
    e.dirty = e.confirm_delete = e.drag_node = false;
    e.property_offset = 0;
    e.notice.clear();
    ++e.preview_request;
    rebuild = true;
}
void App::poll_brush_preview() {
    using namespace std::chrono_literals;
    auto& e = *brush_editor;
    if (e.rendering.valid() && e.rendering.wait_for(0s) == std::future_status::ready) {
        try {
            auto image = e.rendering.get();
            if (e.preview_active == e.preview_request)
                e.sample = std::move(image);
        } catch (const std::exception&) {
            e.sample.reset();
            e.notice = tr("brush.preview_error");
            if (scene().contains(notice))
                scene().set_text(notice, e.notice);
        }
        if (scene().contains(preview))
            scene().invalidate(preview);
    }
    if (e.rendering.valid() || e.preview_request == e.preview_active)
        return;
    e.preview_active = e.preview_request;
    const auto rgb = ink_colors[ink_index];
    const auto color = Pixel::rgba8(rgb >> 16, (rgb >> 8) & 255, rgb & 255);
    e.rendering = std::async(std::launch::async, render_example, e.style, color,
                             Pixel::rgba8(ink_colors[1 - ink_index] >> 16, (ink_colors[1 - ink_index] >> 8) & 255,
                                          ink_colors[1 - ink_index] & 255),
                             project.active_id() ? owner_dpi() : 144., false);
}
void App::brush_panel(Box viewport) {
    auto& edit = *brush_editor;
    auto& style = edit.style;
    const auto w = std::min(920.f, viewport.w - 20), h = std::min(655.f, viewport.h - 20);
    const float rail = std::clamp(w * .28f, 127.f, 241.f);
    const auto x = rail + 22, content = w - x - 18;
    const bool short_view = h < 490;
    Widget modal{Dlg, 0, Kind::Modal, {(viewport.w - w) * .5f, (viewport.h - h) * .5f, w, h}, 44};
    settings_modal(std::move(modal), SettingsClose, [this] { exit_brushes(); }, {w - 46, 11, 32, 32});
    label(3810, Dlg, {16, 11, rail - 6, 32}, tr("brush.library"), 17);
    Widget title_field{title, Dlg, Kind::TextField, {x, 11, content - 36, 33}, 0, edit.name};
    title_field.accessible_name = tr("brush.name");
    title_field.on_event = [this](auto& s, Id id, const auto& event) {
        if (event.type == ui::Input::Change) {
            brush_editor->name = s.get(id).text;
            brush_editor->dirty = true;
        }
    };
    put(std::move(title_field));
    put({list, Dlg, Kind::Group, {11, 51, rail, h - 191}});
    float ly = 1;
    for (const auto& slot : keys.subtools)
        if (slot.owns_tip() && slot.options.ink_style) {
            auto name = display_title(slot.title);
            const bool active = slot.id == edit.id;
            button(
                dynamic_id++, list, {2, ly, rail - 16, 32}, brush_caption(edit, name, rail - 24),
                [this, id = slot.id] {
                    auto& edit = *brush_editor;
                    if (edit.id == id)
                        return;
                    if (edit.dirty && edit.notice != tr("brush.unsaved")) {
                        edit.notice = tr("brush.unsaved");
                        scene().set_text(notice, edit.notice);
                        return;
                    }
                    edit.list_offset = scene().scroll_y(list);
                    edit_brush(id);
                },
                active, true, name);
            ly += 35;
        }
    scene().set_vertical_scroll(list, ly, edit.list_offset);
    button(
        3961, Dlg, {14, h - 134, rail - 12, 28}, tr("brush.sut_normalize"),
        [this] {
            preferences_.normalize_sut_multiply = !preferences_.normalize_sut_multiply;
            scene().set_selected(3961, preferences_.normalize_sut_multiply);
            if (!opts.settings.empty() && !settings_error)
                preferences_.save(opts.settings);
        },
        preferences_.normalize_sut_multiply, true, tr("brush.sut_normalize_tip"));
    button(
        3811, Dlg, {14, h - 98, rail - 12, 31}, tr("brush.import"), [this] { import_brushes(); }, false,
        !brush_book.protected_file, tr("brush.filetype"));
    button(
        3812, Dlg, {14, h - 56, rail - 12, 33}, tr("brush.remove"), [this] { remove_brush(); }, edit.confirm_delete,
        !brush_book.initial(edit.id) && !brush_book.protected_file);
    float sample_h = short_view ? 48 : 104;
    Widget example{preview, Dlg, Kind::Canvas, {x, 52, content, sample_h}};
    example.accessible_name = tr("brush.preview");
    example.paint = [this](auto& p, Box b) {
        if (!brush_editor)
            return;
        bool white = ink_colors[ink_index] == 0xffffff;
        p.box(b, ui::Color::rgb(white ? 0x4a505b : 0xf5f6fa), 8);
        if (auto image = brush_editor->sample) {
            auto r = b.inset(2);
            float s = std::min(r.w / image->width, r.h / image->height);
            float ww = s * image->width, hh = s * image->height;
            p.image({r.x + (r.w - ww) * .5f, r.y + (r.h - hh) * .5f, ww, hh}, image);
        }
    };
    put(std::move(example));
    const auto ty = 59 + sample_h;
    const std::string_view tabs[]{"brush.tip",  "brush.water",      "brush.dynamics",     "brush.texture",
                                  "brush.path", "brush.taper",      "brush.tint",         "brush.spray",
                                  "brush.dual", "brush.water_edge", "brush.referenceTab", "brush.eraseTab"};
    auto show_tab = [this](unsigned i) {
        auto& edit = *brush_editor;
        edit.list_offset = scene().scroll_y(list);
        edit.property_offset = 0;
        edit.page = i;
        rebuild = true;
    };
    constexpr auto columns = (std::size(tabs) + 1) / 2;
    const auto step = (content + 4) / columns;
    const bool compact_tabs = step < 84 || short_view;
    if (compact_tabs) {
        std::vector<std::string> names;
        for (auto t : tabs)
            names.push_back(tr(t));
        dropdown(3813, Dlg, {x, ty, content, 29}, std::move(names), edit.page, show_tab);
    } else {
        for (unsigned i = 0; i < std::size(tabs); ++i)
            button(
                i < 7    ? 3813 + i
                : i < 10 ? 3950 + i
                         : 25570 + i,
                Dlg, {x + (i % columns) * step, ty + (i / columns) * 33, step - 4, 29}, tr(tabs[i]),
                [show_tab, i] { show_tab(i); }, edit.page == i);
    }
    const auto top = ty + (compact_tabs ? 38 : 71);
    put({body, Dlg, Kind::Group, {x, top, content, h - top - 85}});
    auto width = content - 15;
    float y = 2;
    brush_fields(brush_editor, edit.page, false, width, y);
    scene().set_vertical_scroll(body, y + 6, edit.property_offset);
    label(notice, Dlg, {x, h - 79, content, 26}, edit.notice.empty() ? brush_book.notice : edit.notice, 12);
    const auto slot = (content - 12) / 4;
    button(3820, Dlg, {x, h - 48, slot, 32}, tr("brush.reset"), [this] {
        auto& edit = *brush_editor;
        if (auto source = brush_book.initial(edit.id)) {
            edit.style = *source->style;
            edit.name = display_title(source->title);
            change(edit);
            rebuild = true;
        } else
            edit_brush(edit.id);
    });
    button(
        3821, Dlg, {x + slot + 4, h - 48, slot, 32}, tr("brush.clone"),
        [this] {
            if (auto slot = keys.slot(brush_editor->id); slot && display_title(slot->title) == brush_editor->name)
                brush_editor->name += " " + tr("brush.copy");
            register_brush(true);
        },
        false, !brush_book.protected_file && !brush_book.baking.valid());
    button(3822, Dlg, {x + 2 * (slot + 4), h - 48, slot, 32}, tr("settings.close"), [this] { exit_brushes(); });
    button(
        3823, Dlg, {x + 3 * (slot + 4), h - 48, slot, 32}, tr("brush.apply"), [this] { register_brush(false); }, true,
        !brush_book.protected_file && !brush_book.baking.valid());
}
}  // namespace retas::studio
