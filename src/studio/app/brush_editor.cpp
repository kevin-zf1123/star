#include "retas/brush/cache.hpp"
#include "../../tools/brush/taper.hpp"
#include "app.hpp"
#include "../../io/brush/library_data.hpp"
#include <nlohmann/json.hpp>
#include "eraser_options.hpp"
#include <spiderui/text.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <locale>

namespace retas::studio {
namespace {
using Box = ui::Rect;
using brush::Style;
using ui::Id;
using ui::Kind;
using ui::Widget;
constexpr Id list = 3801, body = 3802, preview = 3803, notice = 3804, title = 3805, graph = 3806;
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
    auto fits = [&](std::string_view label) {
        return ui::rasterize_text(label, Widget{}.font_size)->width <= width;
    };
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
std::string number(double v) {
    char t[48];
    std::snprintf(t, sizeof(t), "%.5g", v);
    return t;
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
std::string unit_name(const Style& s) {
    constexpr std::string_view u[]{"px", "cm", "mm", "in", "pc", "pt", "Q", "pt", "pt"};
    return std::string(u[s.unit]);
}
void driver_toggle(brush::Dynamics& d, unsigned flag) {
    d.flags ^= flag;
    auto& path = flag == 16 ? d.pressure : flag == 32 ? d.tilt : d.speed;
    if (flag != 128 && path.points.empty())
        path.points = {{0, 0}, {1, 1}};
}
auto& response(BrushEditor& e) {
    auto& d = e.style.dynamics.at(e.driver);
    return e.input == 0 ? d.pressure : e.input == 1 ? d.tilt : d.speed;
}
double& minimum(BrushEditor& e) {
    auto& d = e.style.dynamics.at(e.driver);
    return e.input == 0 ? d.minimum : e.input == 1 ? d.tilt_min : e.input == 2 ? d.speed_min : d.random_min;
}
void change(BrushEditor& edit) {
    edit.dirty = true;
    edit.confirm_delete = false;
    edit.notice.clear();
    ++edit.preview_request;
}
ui::Picture render_example(Style s, Pixel color, Pixel secondary, double dpi) {
    // Render in a separate scratch plane at a zoom that fits the sample.
    // The tablet trace goes through the same engine, including stored tips.
    constexpr int w = 720, h = 156;
    brush::Stroke stroke;
    const auto scale = std::min(1., h * .4 / s.pixels(dpi));
    stroke.diameter = s.pixels(dpi) * scale;
    stroke.secondary = secondary;
    stroke.color = color;
    stroke.style = std::make_shared<const Style>(std::move(s));
    stroke.device = brush::ContactSource::Tablet;
    stroke.seed = 1;
    Raster empty(w, h, 32, dpi);
    bool dark =
        stroke.style->blend == brush::Composite::Erase || stroke.style->blend == brush::Composite::CompareErase;
    if (stroke.style->mix && !dark) {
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
        engine.append({44 + t * (w - 88),
                       h * .5 + 34 * std::sin(6.283185307179586 * t),
                       .12 + .88 * std::sin(t * 3.141592653589793),
                       -32 * t,
                       16 * t,
                       180 * t,
                       (1 + i) * 5000000ULL});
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
        }
    return image;
}
} // namespace
ui::Picture material_sample(const brush::Style& style) {
    return render_example(style,Pixel::rgba8(43,49,60),Pixel::rgba8(100,137,207),144.);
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
void App::brush_properties(float w, float& y) {
    auto* current=active_tip();
    if (!current || !current->options.ink_style) {
        label(3860, PropertyBody, {12, y, w, 32}, tr("brush.loading"));
        y += 38;
        return;
    }
    auto& style = *current->options.ink_style;
    button(
        3860,
        PropertyBody,
        {12, y, w, 31},
        tr("brush.library"),
        [this] { open_brushes(); },
        false,
        brush_book.ready);
    y += 37;
    auto field = [&](unsigned id,
                     std::string key,
                     double Style::* member,
                     double factor,
                     double lo,
                     double hi,
                     const std::string& unit) {
        auto cap = [=](double v) { return key + "  " + number(v) + unit; };
        const auto val = style.*member * factor;
        label(id, PropertyBody, {12, y, w - 61, 23}, cap(val), 13);
        auto set = [=, this](double v) {
            auto value = std::clamp(v, lo, hi);
            update_brush([&](Style& s) { s.*member = value / factor; }, false);
            sync_text(id, cap(value));
            sync_value(id + 1, value);
        };
        const auto step = lo > 0 ? lo : 1.;
        button(id + 2, PropertyBody, {w - 48, y, 27, 23}, "−", [=, this] {
            if(auto* slot=active_tip();slot && slot->options.ink_style)set(slot->options.ink_style.get()->*member * factor - step);
        });
        button(id + 3, PropertyBody, {w - 18, y, 27, 23}, "+", [=, this] {
            if(auto* slot=active_tip();slot && slot->options.ink_style)set(slot->options.ink_style.get()->*member * factor + step);
        });
        slider(id + 1, PropertyBody, {12, y + 22, w, 22}, lo, hi, val, [set, step](double v) {
            set(std::round(v / step) * step);
        });
        y += 50;
    };
    auto scale = style.pixels(owner_dpi()) / style.size;
    field(3861,
          tr("brush.size"),
          &Style::size,
          1,
          style.unit ? .01 : .1,
          std::max(style.size, 500 / scale),
          " " + unit_name(style));
    property_group("shelf.ink");
    field(3865, tr("brush.opacity"), &Style::opacity, 100, 0, 100, "%");
    field(3869, tr("brush.flow"), &Style::flow, 100, 0, 100, "%");
    property_group("shelf.brush");
    auto left = std::max(1.f, (w - 6) / 2);
    button(
        3873,
        PropertyBody,
        {12, y, left, 28},
        tr("brush.pressure"),
        [this] { update_brush([](Style& s) { driver_toggle(s.control(brush::Channel::Size), 16); }); },
        style.control(brush::Channel::Size).flags & 16);
    button(
        3874,
        PropertyBody,
        {18 + left, y, left, 28},
        tr("brush.mix"),
        [this] { update_brush([](Style& s) { s.mix = !s.mix; }); },
        style.mix);
    y += 36;
    property_group("shelf.ink");
    dropdown(3875, PropertyBody, {12, y, w, 29}, blend_labels(), blend_row(style.blend), [this](auto i) {
        update_brush([&](Style& s) { s.blend = blend_value(i); });
    },true);
    y += 35;
    property_group("shelf.correction");
    label(
        3876, PropertyBody, {12, y, w, 22}, tr("brush.stabilization") + "  " + std::to_string(style.stabilization));
    slider(3877,
           PropertyBody,
           {12, y + 21, w, 22},
           0,
           std::max(100, style.stabilization),
           style.stabilization,
           [this](auto v) {
               auto n = int(std::round(v));
               update_brush([&](Style& s) { s.stabilization = n; }, false);
               sync_text(3876, tr("brush.stabilization") + "  " + std::to_string(n));
           });
    y += 52;
}
void App::open_brushes() {
    if (dialog || opening.valid() || gesture || motion)
        return;
    if (!brush_book.ready) {
        message(tr("brush.loading"));
        return;
    }
    close_popup_panel();
    auto* slot=active_tip();
    if(!slot || !slot->options.ink_style){message(tr("brush.no_preset"));return;}
    brush_editor.emplace();
    edit_brush(slot->id);
}
void App::close_brushes() {
    brush_editor.reset();
    rebuild = true;
}
void App::exit_brushes() {
    if (!brush_editor || brush_book.baking.valid()) return;
    const auto& edit = *brush_editor;
    const auto* slot = keys.slot(edit.id);
    if (!slot || !slot->options.ink_style) { close_brushes(); return; }
    const auto& original = *slot->options.ink_style;
    const bool changed = edit.dirty && (edit.name != display_title(slot->title) || edit.style.dual != original.dual ||
        edit.style.tips != original.tips || edit.style.paper != original.paper ||
        brush::library_data::parameters(edit.style) != brush::library_data::parameters(original));
    request_settings_exit(SettingsArea::Brush, changed, [this](SettingsChoice choice) {
        if (choice == SettingsChoice::Save) { register_brush(false); return; }
        if (choice == SettingsChoice::Session) {
            const auto& edit = *brush_editor;
            const auto* original = keys.slot(edit.id);
            if (!original || edit.name.empty()) throw std::invalid_argument("brush.name_needed");
            edit.style.validate();
            auto preset = original->as_preset();
            temporary_brushes.try_emplace(edit.id, preset);
            if (display_title(preset.title) != edit.name) preset.title = edit.name;
            preset.style = std::make_shared<const brush::Style>(edit.style);
            keys.add_brush(preset, options);
            keys.select(edit.id, options);
            temporary_settings.insert(SettingsArea::Brush);
            message(tr("settings.session_hint"));
        }
        close_brushes();
    }, !brush_book.protected_file);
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
    e.rendering = std::async(std::launch::async,
                             render_example,
                             e.style,
                             color,
                             Pixel::rgba8(ink_colors[1 - ink_index] >> 16,
                                          (ink_colors[1 - ink_index] >> 8) & 255,
                                          ink_colors[1 - ink_index] & 255),
                             project.active_id() ? owner_dpi() : 144.);
}
void App::brush_panel(Box viewport) {
    auto& edit = *brush_editor;
    auto& style = edit.style;
    const auto w = std::min(920.f, viewport.w - 20), h = std::min(655.f, viewport.h - 20);
    const float rail = std::clamp(w * .28f, 127.f, 241.f);
    const auto x = rail + 22, content = w - x - 18;
    const bool narrow = w < 650, short_view = h < 490;
    Widget modal{Dlg, 0, Kind::Modal, {(viewport.w - w) * .5f, (viewport.h - h) * .5f, w, h}, 44};
    settings_modal(std::move(modal), SettingsClose, [this] { exit_brushes(); }, {w-46,11,32,32});
    label(3810, Dlg, {16, 11, rail - 6, 32}, tr("brush.library"), 17);
    Widget title_field{title, Dlg, Kind::TextField, {x, 11, content-36, 33}, 0, edit.name};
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
                dynamic_id++,
                list,
                {2, ly, rail - 16, 32},
                brush_caption(edit, name, rail - 24),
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
                active,
                true,
                name);
            ly += 35;
        }
    scene().set_vertical_scroll(list, ly, edit.list_offset);
    button(
        3961,
        Dlg,
        {14, h - 134, rail - 12, 28},
        tr("brush.sut_normalize"),
        [this] {
            preferences_.normalize_sut_multiply = !preferences_.normalize_sut_multiply;
            scene().set_selected(3961, preferences_.normalize_sut_multiply);
            if (!opts.settings.empty() && !settings_error)
                preferences_.save(opts.settings);
        },
        preferences_.normalize_sut_multiply,
        true,
        tr("brush.sut_normalize_tip"));
    button(
        3811,
        Dlg,
        {14, h - 98, rail - 12, 31},
        tr("brush.import"),
        [this] { import_brushes(); },
        false,
        !brush_book.protected_file,
        tr("brush.filetype"));
    button(
        3812,
        Dlg,
        {14, h - 56, rail - 12, 33},
        tr("brush.remove"),
        [this] { remove_brush(); },
        edit.confirm_delete,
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
    const std::string_view tabs[]{"brush.tip",
                                  "brush.water",
                                  "brush.dynamics",
                                  "brush.texture",
                                  "brush.path",
                                  "brush.taper",
                                  "brush.tint",
                                  "brush.spray",
                                  "brush.dual",
                                  "brush.water_edge",
                                  "brush.referenceTab",
                                  "brush.eraseTab"};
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
                i < 7 ? 3813 + i : i<10?3950+i:25570+i,
                Dlg,
                {x + (i % columns) * step, ty + (i / columns) * 33, step - 4, 29},
                tr(tabs[i]),
                [show_tab, i] { show_tab(i); },
                edit.page == i);
    }
    const auto top = ty + (compact_tabs ? 38 : 71);
    put({body, Dlg, Kind::Group, {x, top, content, h - top - 85}});
    auto width = content - 15;
    const auto label_width = width * (narrow ? .4f : .31f), field = width - label_width;
    float y = 2;
    Id id = 3880;
    auto caption = [&](std::string_view name) {
        label(id++, body, {0, y, label_width - 5, 29}, tr(name), narrow ? 11 : 13);
    };
    auto refresh = [this] {
        auto& edit = *brush_editor;
        edit.list_offset = scene().scroll_y(list);
        edit.property_offset = scene().scroll_y(body);
        change(edit);
        rebuild = true;
    };
    auto control = [&](std::string_view key,
                       double value,
                       double low,
                       double high,
                       double step,
                       std::function<void(double)> set) {
        caption(key);
        auto field_id = id++, slide_id = id++;
        auto numeric = std::min(82.f, field * .42f);
        auto slide = field - numeric - 7;
        Widget value_field{
            field_id, body, Kind::TextField, {label_width + slide + 7, y, numeric, 29}, 0, number(value)};
        value_field.accessible_name = tr(key);
        value_field.on_event = [this, set, low, high, slide_id](auto& s, Id id, const auto& ev) {
            if (ev.type != ui::Input::Change)
                return;
            const auto& str = s.get(id).text;
            double v{};
            std::istringstream number(str);
            number.imbue(std::locale::classic());
            if (!(number >> v) || !number.eof() || !std::isfinite(v) || v < low || v > high)
                return;
            set(v);
            change(*brush_editor);
            s.set_value(slide_id, v);
        };
        put(std::move(value_field));
        slider(slide_id,
               body,
               {label_width, y, slide, 29},
               low,
               high,
               value,
               [this, set, step, field_id, low, high](auto v) {
                   const auto next = std::clamp(std::round(v / step) * step, low, high);
                   set(next);
                   change(*brush_editor);
                   scene().set_text(field_id, number(next));
               });
        y += 35;
    };
    auto number_field = [&](std::string_view key,
                            double Style::* member,
                            double lo = 0,
                            double hi = 100,
                            double factor = 100,
                            double spacing = 1) {
        auto v = style.*member * factor;
        control(key, v, std::min(lo, v), std::max(hi, v), spacing, [this, member, factor](double n) {
            brush_editor->style.*member = n / factor;
        });
    };
    auto toggle = [&](std::string_view key, bool Style::* member) {
        caption(key);
        dropdown(id++,
                 body,
                 {label_width, y, field, 29},
                 {tr("dialogs.off"), tr("dialogs.on")},
                 style.*member,
                 [this, member, refresh](auto i) {
                     brush_editor->style.*member = bool(i);
                     refresh();
                 });
        y += 35;
    };
    auto choose = [&](std::string_view key,
                      std::vector<std::string> names,
                      std::size_t current,
                      std::function<void(std::size_t)> set) {
        caption(key);
        dropdown(id++, body, {label_width, y, field, 29}, std::move(names), current, [set, refresh](auto n) {
            set(n);
            refresh();
        },true);
        y += 35;
    };
    auto hint = [&](std::string text) {
        label(id++, body, {0, y, width, 28}, std::move(text), 12);
        y += 32;
    };
    const auto dpi = project.active_id() ? owner_dpi() : 144.;
    constexpr std::array<const char*, 9> units{"px", "cm", "mm", "in", "pc", "pt", "Q", "pt (TeX)", "pt (Didot)"};
    auto length = [&](std::string_view key, double Style::* member, int Style::* unit) {
        number_field(key, member, 0, 1000, 1, .01);
        choose("pen.unit", {units.begin(), units.end()}, style.*unit, [this, dpi, member, unit](auto i) {
            auto& current = brush_editor->style;
            Style from, to;
            from.size = current.*member;
            from.unit = current.*unit;
            to.unit = int(i);
            to.size = 1;
            current.*member = from.pixels(dpi) / to.pixels(dpi);
            current.*unit = int(i);
        });
    };
    if (edit.page == 0) {
        const auto zoom =
            project.active_id() && !paper.empty() ? paper.w / project.active().document->data.base.width() : 1.;
        choose("pen.unit", {units.begin(), units.end()}, style.unit, [this, dpi, zoom](auto i) {
            auto& s = brush_editor->style;
            const auto size = s.pixels(dpi, zoom);
            s.unit = int(i);
            s.size = 1;
            s.size = size / s.pixels(dpi, zoom);
        });
        number_field(
            "brush.size", &Style::size, .01, 2000 * style.size / style.pixels(dpi), 1, style.unit ? .01 : .1);
        number_field("brush.hardness", &Style::hardness);
        number_field("brush.thickness", &Style::thickness, 1);
        number_field("brush.angle", &Style::angle, -360, 360, 1);
        auto source = style.rotation_source;
        choose("brush.direction",
               {tr("brush.constant"), tr("brush.tilt"), tr("brush.rotation"), tr("brush.stroke")},
               source & 16   ? 1
               : source & 32 ? 2
               : source & 64 ? 3
                             : 0,
               [this](auto n) {
                   auto& src = brush_editor->style.rotation_source;
                   src = (src & ~112u) | (n ? 8u << n : 0);
               });
        choose("brush.aa",
               {tr("brush.off"), tr("brush.light"), tr("brush.medium"), tr("brush.strong")},
               style.aa,
               [this](auto i) { brush_editor->style.aa = int(i); });
        toggle("brush.fixed", &Style::fixed_size);
        toggle("brush.minimum_pixel", &Style::minimum_pixel);
        toggle("brush.vertical", &Style::vertical);
        choose("brush.random",
               {tr("dialogs.off"), tr("dialogs.on")},
               bool(style.rotation_source & 128),
               [this](auto i) {
                   auto& source = brush_editor->style.rotation_source;
                   source = (source & ~128u) | (i ? 128u : 0u);
               });
        if (style.rotation_source & 128)
            number_field("brush.angle_jitter", &Style::rotation_random);
        if (!style.tips.empty()) {
            if (style.colored_tips()) {
                toggle("brush.tip_color", &Style::tip_color);
                hint(tr("brush.tip_color_tip"));
            }
            toggle("brush.ribbon", &Style::ribbon);
            choose("brush.tip_order",
                   {tr("brush.repeat"),
                    tr("brush.pingpong"),
                    tr("brush.hold_last"),
                    tr("brush.random"),
                    tr("brush.once"),
                    tr("brush.shuffle")},
                   style.pattern_order,
                   [this](auto i) { brush_editor->style.pattern_order = unsigned(i); });
            auto mirror = [&](std::string_view key, unsigned Style::* member) {
                choose(key,
                       {tr("dialogs.off"), tr("dialogs.on"), tr("brush.random"), tr("brush.turn_flip")},
                       style.*member,
                       [this, member](auto i) { brush_editor->style.*member = unsigned(i); });
            };
            mirror("brush.mirror_x", &Style::mirror_x);
            mirror("brush.mirror_y", &Style::mirror_y);
        }
        const auto stats=brush::tip_cache_stats(style);
        auto estimate=tr("brush.cacheInfo")+std::to_string(stats.entries)+"  ·  "+
                      number(double(stats.bytes)/1048576.)+" MiB";
        if(stats.hits+stats.misses)
            estimate+="  ·  "+tr("brush.hitRatio")+
                      std::to_string(std::lround(100.*double(stats.hits)/(stats.hits+stats.misses)))+"%";
        label(25551,body,{0,y,width,25},estimate,12);y+=28;
        const bool active=brush_book.baking.valid();
        button(25552,body,{0,y,(width-5)/2,31},tr(active?"brush.cacheWorking":"brush.cacheBuild"),[this,dpi] {
            if(!brush_editor || brush_book.baking.valid())return;
            auto& e=*brush_editor;
            e.property_offset=scene().scroll_y(body);
            brush_book.baking_id=e.id;brush_book.baking_revision=e.preview_request;
            brush_book.baking=std::async(std::launch::async,[style=e.style,dpi]()mutable{
                brush::bake_tip_cache(style,dpi);
                return std::move(style);
            });
            rebuild=true;
        },false,!active && !brush_book.protected_file,tr("brush.cacheTip"));
        button(25553,body,{(width+5)/2,y,(width-5)/2,31},tr("brush.cacheClear"),[this] {
            auto& e=*brush_editor;
            e.property_offset=scene().scroll_y(body);
            brush::clear_tip_cache(e.style);
            change(e);e.notice=tr("brush.cacheCleared");
            rebuild=true;
        },false,!active && !brush_book.protected_file);
        y+=36;
        hint(style.missing_tip    ? tr("brush.source_missing")
             : style.tips.empty() ? tr("brush.procedural")
                                  : tr("brush.tips") + std::to_string(style.tips.size()));
    } else if (edit.page == 1) {
        choose("brush.blend", blend_labels(), blend_row(style.blend), [this](auto n) {
            brush_editor->style.blend = blend_value(n);
        });
        number_field("brush.opacity", &Style::opacity);
        number_field("brush.flow", &Style::flow);
        toggle("brush.darken", &Style::darken_overlap);
        toggle("brush.mix", &Style::mix);
        if (style.mix) {
            choose("brush.mix_type",
                   {tr("brush.mix_paint"), tr("brush.mix_bleed"), tr("brush.mix_glaze")},
                   style.water_mode,
                   [this](auto i) { brush_editor->style.water_mode = int(i); });
            number_field("brush.ink", &Style::ink);
            if (style.water_mode != 2)
                number_field("brush.ink_density", &Style::ink_density);
            number_field("brush.extension", &Style::extension);
            choose("brush.mix_space",
                   {tr("brush.standard"), tr("brush.perceived")},
                   style.color_mix,
                   [this](auto i) { brush_editor->style.color_mix = int(i); });
            if (style.color_mix == 1)
                choose("brush.luminance",
                       {tr("brush.off"),
                        tr("brush.light"),
                        tr("brush.medium"),
                        tr("brush.strong"),
                        tr("brush.maximum")},
                       style.luminance,
                       [this](auto i) { brush_editor->style.luminance = int(i); });
            if (style.water_mode == 1) {
                choose("brush.width_mode",
                       {tr("brush.auto"), tr("brush.constant")},
                       style.blur_fixed,
                       [this](auto i) { brush_editor->style.blur_fixed = bool(i); });
                if (style.blur_fixed)
                    length("brush.blur", &Style::blur, &Style::blur_unit);
                choose("brush.blur_quality",
                       {tr("brush.standard"), tr("brush.high")},
                       style.blur_quality,
                       [this](auto i) { brush_editor->style.blur_quality = bool(i); });
            }
        }
        toggle("brush.continuous", &Style::continuous);
        if (style.continuous&&!style.timed())hint(tr("brush.timer_unavailable"));
    } else if (edit.page == 2) {
        choose("brush.driver",
               {tr("brush.size"),
                tr("brush.flow"),
                tr("brush.opacity"),
                tr("brush.thickness"),
                tr("brush.interval"),
                tr("brush.ink"),
                tr("brush.ink_density"),
                tr("brush.texture_strength"),
                tr("brush.blur"),
                tr("brush.secondary"),
                tr("brush.hue"),
                tr("brush.saturation"),
                tr("brush.value"),
                tr("brush.particle"),
                tr("brush.count")},
               edit.driver,
               [this](auto i) {
                   brush_editor->driver = unsigned(i);
                   brush_editor->node.reset();
               });
        choose("brush.input",
               {tr("brush.pressure"), tr("brush.tilt"), tr("brush.speed"), tr("brush.random")},
               edit.input,
               [this](auto i) {
                   brush_editor->input = unsigned(i);
                   brush_editor->node.reset();
               });
        auto flag = 16u << edit.input;
        auto& effect = style.dynamics.at(edit.driver);
        choose("brush.enabled",
               {tr("dialogs.off"), tr("dialogs.on")},
               bool(effect.flags & flag),
               [this, flag](auto i) {
                   auto& e = *brush_editor;
                   auto& d = e.style.dynamics.at(e.driver);
                   if (bool(d.flags & flag) != bool(i))
                       driver_toggle(d, flag);
               });
        control("brush.floor", minimum(edit) * 100, 0, 100, 1, [this](double value) {
            minimum(*brush_editor) = value / 100;
        });
        if (edit.input != 3) {
            Widget chart{graph, body, Kind::Canvas, {0, y, width, 164}};
            chart.accessible_name = tr("brush.dynamics");
            chart.paint = [this](auto& p, Box b) {
                if (!brush_editor)
                    return;
                auto theme = ui::palette(scene().theme());
                p.box(b, theme.background, 8, theme.edge, 1);
                b = b.inset(12);
                auto& g = response(*brush_editor);
                auto point = [&](double u, double v) {
                    return ui::Point{float(b.x + b.w * u), float(b.y + b.h * (1 - v))};
                };
                for (double f : {.25, .50, .75}) {
                    p.line(point(f, 0), point(f, 1), theme.edge);
                    p.line(point(0, f), point(1, f), theme.edge);
                }
                auto at = [&](double t) { return point(t, g.points.empty() ? t : g.value(t)); };
                auto from = at(0);
                for (int j = 1; j <= int(b.w); ++j) {
                    auto target = at(double(j) / int(b.w));
                    p.line(from, target, theme.accent, 2);
                    from = target;
                }
                for (auto k : g.points) {
                    auto q = point(k.x, k.y);
                    p.box({q.x - 4, q.y - 4, 8, 8}, theme.ink, 4);
                }
            };
            chart.on_event = [this](auto& s, Id id, const auto& ev) {
                auto& edit = *brush_editor;
                if (ev.type == ui::Input::Up || ev.type == ui::Input::Cancel) {
                    edit.drag_node = false;
                    return;
                }
                if (ev.type != ui::Input::Down && !(ev.type == ui::Input::Move && edit.drag_node))
                    return;
                auto b = s.bounds(id).inset(12);
                Point cp{std::clamp(double(ev.position.x - b.x) / b.w, 0., 1.),
                         std::clamp(1. - (ev.position.y - b.y) / b.h, 0., 1.)};
                auto& points = response(edit).points;
                if (points.size() < 2)
                    points = {{0, 0}, {1, 1}};
                if (ev.type == ui::Input::Down) {
                    auto distance = [&](Point q) { return std::hypot((q.x - cp.x) * b.w, (q.y - cp.y) * b.h); };
                    auto it = std::ranges::min_element(points, {}, distance);
                    if (distance(*it) > 13) {
                        it = std::ranges::find_if(points, [&](Point q) { return q.x >= cp.x; });
                        if (it == points.begin())
                            ++it;
                        it = points.insert(it, cp);
                    } else if (ev.clicks >= 2 && it != points.begin() && std::next(it) != points.end()) {
                        points.erase(it);
                        edit.node.reset();
                        edit.drag_node = false;
                        change(edit);
                        s.invalidate(id);
                        return;
                    }
                    edit.node = std::size_t(it - points.begin());
                    edit.drag_node = true;
                }
                if (!edit.node || *edit.node >= points.size())
                    return;
                auto n = *edit.node;
                if (!n || n + 1 == points.size())
                    cp.x = points[n].x;
                else
                    cp.x = std::max(points[n - 1].x, std::min(cp.x, points[n + 1].x));
                points[n] = cp;
                change(edit);
                s.invalidate(id);
            };
            put(std::move(chart));
            y += 170;
            hint(tr("brush.graph_help"));
        }
    } else if (edit.page == 3) {
        auto sources=paper_sources(keys);
        auto current=std::ranges::find(sources,style.paper,&PaperSource::image);
        auto selected=std::size_t(current-sources.begin());
        if(current==sources.end())sources.push_back({{},tr("eraser.embedded"),style.paper});
        std::vector<std::string> titles;
        for(auto& source:sources)titles.push_back(source.title);
        choose("brush.texture",std::move(titles),selected,[this,sources=std::move(sources)](auto n){
            auto& s=brush_editor->style;
            if(!s.paper && n && !s.texture_strength){s.texture_strength=.75;s.texture_mode=1;}
            s.paper=sources.at(n).image;
        });
        if (style.paper) {
            hint(std::to_string(style.paper->width) + " × " + std::to_string(style.paper->height));
            number_field("brush.scale", &Style::texture_scale, 1, 1000);
            number_field("brush.texture_angle", &Style::texture_angle, -360, 360, 1);
            choose("brush.texture_mode",
                   {tr("brush.standard"),
                    tr("brush.blend.2"),
                    tr("brush.subtract"),
                    tr("brush.compare"),
                    tr("brush.outline"),
                    tr("brush.blend.14"),
                    tr("brush.blend.9"),
                    tr("brush.blend.3"),
                    tr("brush.blend.20"),
                    tr("brush.height")},
                   style.texture_mode,
                   [this](auto i) { brush_editor->style.texture_mode = int(i); });
            number_field("brush.texture_strength", &Style::texture_strength);
            number_field("brush.brightness", &Style::texture_brightness, -100, 100);
            number_field("brush.contrast", &Style::texture_contrast, -100, 100);
            toggle("brush.reverse", &Style::texture_reverse);
            toggle("brush.each", &Style::texture_each);
            toggle("brush.stress", &Style::texture_stress);
        } else
            hint(tr("brush.no_paper"));
    } else if (edit.page == 4) {
        control(
            "brush.stabilization", style.stabilization, 0, std::max(100, style.stabilization), 1, [this](auto n) {
                brush_editor->style.stabilization = int(std::round(n));
            });
        toggle("brush.speed_control", &Style::stabilize_by_speed);
        if (style.stabilize_by_speed)
            choose("brush.stabilizer_mode",
                   {tr("brush.displacement"), tr("brush.directional_speed")},
                   unsigned(style.adaptive_window),
                   [this](auto i) { brush_editor->style.adaptive_window = i != 0; });
        toggle("brush.measure_speed", &Style::adjust_velocity);
        control("brush.flick", style.flick, 0, std::max(10, style.flick), 1, [this](auto n) {
            brush_editor->style.flick = int(std::round(n));
        });
        toggle("brush.sharpen", &Style::sharpen);
        toggle("brush.correct", &Style::correct);
        if (style.correct) {
            control("brush.correct_level", style.correction, 0, std::max(100, style.correction), 1, [this](auto n) {
                brush_editor->style.correction = int(std::round(n));
            });
            toggle("brush.correct_speed", &Style::correct_speed);
            toggle("brush.correct_view", &Style::correct_view);
            toggle("brush.correct_bezier", &Style::correct_bezier);
            hint(tr("brush.correct_help"));
        }
        choose("brush.spacing",
               {tr("brush.manual"), tr("brush.loose"), tr("brush.medium"), tr("brush.dense")},
               style.spacing,
               [this](auto n) { brush_editor->style.spacing = int(n); });
        number_field("brush.interval", &Style::interval, .01, 500, 100, .1);
        toggle("brush.adjust_flow", &Style::adjust_flow);
        toggle("brush.minimum_pixel", &Style::minimum_pixel);
    } else if (edit.page == 5) {
        choose("brush.taper_type",
               {tr("brush.taper_length"), tr("brush.taper_ratio"), tr("brush.taper_fade")},
               style.taper_type,
               [this](auto i) { brush_editor->style.taper_type = int(i); });
        if (style.taper_type != 2) {
            toggle("brush.taper_speed", &Style::taper_speed);
            toggle("brush.taper_in", &Style::start);
            if (style.start) {
                if (style.taper_type == 1)
                    number_field("brush.taper_in_ratio", &Style::start_ratio);
                else
                    length("brush.taper_in_length", &Style::start_length, &Style::start_unit);
            }
        }
        toggle("brush.taper_out", &Style::end);
        if (style.end) {
            if (style.taper_type == 1)
                number_field("brush.taper_out_ratio", &Style::end_ratio);
            else
                length("brush.taper_out_length", &Style::end_length, &Style::end_unit);
        }
        constexpr std::pair<int, const char*> targets[] = {{1001, "brush.size"},
                                                           {1011, "brush.opacity"},
                                                           {1021, "brush.flow"},
                                                           {1041, "brush.interval"},
                                                           {1051, "brush.thickness"},
                                                           {112, "brush.texture_strength"},
                                                           {1082, "brush.ink"},
                                                           {1084, "brush.ink_density"},
                                                           {1093, "brush.blur"},
                                                           {1100, "brush.secondary"},
                                                           {1104, "brush.hue"},
                                                           {1106, "brush.saturation"},
                                                           {1108, "brush.value"},
                                                           {1132, "brush.particle"},
                                                           {1134, "brush.count"}};
        std::vector<std::string> choices;
        for (auto [code, name] : targets)
            choices.push_back((style.taper.contains(code) ? "✓  " : "") + tr(name));
        choose("brush.taper_target", std::move(choices), edit.taper_target, [this](auto n) {
            brush_editor->taper_target = unsigned(n);
        });
        const auto target = targets[edit.taper_target].first;
        choose("brush.enabled",
               {tr("dialogs.off"), tr("dialogs.on")},
               style.taper.contains(target),
               [this, target](auto n) {
                   auto& values = brush_editor->style.taper;
                   if (n)
                       values.try_emplace(target, 0);
                   else
                       values.erase(target);
               });
        if (auto k = style.taper.find(target); k != style.taper.end()) {
            control("brush.taper_min", 100 * k->second, 0, 100, 1, [this, target](double value) {
                brush_editor->style.taper[target] = value / 100.;
            });
        }
        if (!narrow)
            hint(tr("brush.taper_help"));
    } else if (edit.page == 6) {
        choose("brush.tint_target",
               {tr("brush.both_colors"), tr("brush.primary_color"), tr("brush.secondary_color")},
               style.color_target,
               [this](auto i) { brush_editor->style.color_target = int(i); });
        toggle("brush.vary_dab", &Style::vary_color);
        if (style.vary_color) {
            number_field("brush.hue", &Style::hue, -360, 360, 1);
            number_field("brush.saturation", &Style::saturation, -100, 100);
            number_field("brush.value", &Style::value, -100, 100);
            number_field("brush.secondary", &Style::secondary);
        }
        toggle("brush.vary_stroke", &Style::vary_stroke);
        if (style.vary_stroke) {
            number_field("brush.hue", &Style::stroke_hue, 0, 360, 1);
            number_field("brush.saturation", &Style::stroke_saturation);
            number_field("brush.value", &Style::stroke_value);
            number_field("brush.secondary", &Style::stroke_secondary);
        }
    } else if (edit.page == 7) {
        toggle("brush.spray", &Style::spray);
        if (style.spray) {
            length("brush.particle", &Style::particle_size, &Style::particle_unit);
            toggle("brush.sync_particle", &Style::particle_sync);
            if (!style.points.empty())
                toggle("brush.scatter_fixed", &Style::fixed_particles);
            if (!style.fixed_particles) {
                number_field("brush.count", &Style::particles, 1, 100, 1);
                number_field("brush.bias", &Style::bias, -100, 100);
            }
            number_field("brush.particle_angle", &Style::particle_rotation, -360, 360, 1);
            const unsigned dir = style.particle_direction;
            choose("brush.direction",
                   {tr("brush.constant"), tr("brush.tip"), tr("brush.stroke"), tr("brush.radial")},
                   dir & 256   ? 1
                   : dir & 64  ? 2
                   : dir & 512 ? 3
                               : 0,
                   [this](auto i) {
                       auto& flags = brush_editor->style.particle_direction;
                       flags = (flags & ~(256u | 64u | 512u)) | (i == 1 ? 256u : i == 2 ? 64u : i == 3 ? 512u : 0u);
                   });
            choose("brush.random", {tr("dialogs.off"), tr("dialogs.on")}, bool(dir & 128), [this](auto i) {
                auto& flags = brush_editor->style.particle_direction;
                flags = (flags & ~128u) | (i ? 128u : 0u);
            });
            if (dir & 128)
                number_field("brush.angle_jitter", &Style::particle_random);
        }
    } else if (edit.page == 8) {
        auto set_second = [this](const Style& other) {
            auto& s = brush_editor->style;
            auto next = std::make_shared<Style>(other);
            next->dual.reset();
            next->dual_enabled = next->edge = false;
            s.dual = std::move(next);
            s.link_size = s.size;
            s.link_unit = s.unit;
        };
        choose("brush.dual", {tr("dialogs.off"), tr("dialogs.on")}, style.dual_enabled, [this, set_second](auto n) {
            auto& s = brush_editor->style;
            if (n && !s.dual)
                set_second(s);
            s.dual_enabled = bool(n);
            if (n)
                s.edge = false;
        });
        if (style.dual_enabled && style.dual) {
            std::vector<std::string> names{tr("brush.second_current")};
            std::vector<std::shared_ptr<const Style>> items;
            for (const auto& slot : keys.subtools)
                if (slot.owns_tip() && slot.options.ink_style) {
                    names.push_back(display_title(slot.title));
                    items.push_back(slot.options.ink_style);
                }
            choose("brush.second_tip", std::move(names), 0, [set_second, items = std::move(items)](std::size_t i) {
                if (i)
                    set_second(*items.at(i - 1));
            });
            choose("brush.dual_mode",
                   {tr("brush.standard"),
                    tr("brush.blend.2"),
                    tr("brush.blend.12"),
                    tr("brush.subtract"),
                    tr("brush.blend.1"),
                    tr("brush.blend.7"),
                    tr("brush.blend.8"),
                    tr("brush.blend.14"),
                    tr("brush.blend.9"),
                    tr("brush.blend.3"),
                    tr("brush.blend.4"),
                    tr("brush.blend.20"),
                    tr("brush.height_linear")},
                   style.dual_mode,
                   [this](auto i) { brush_editor->style.dual_mode = int(i); });
            toggle("brush.dual_rgb", &Style::dual_rgb);
            choose("brush.link_size", {tr("dialogs.off"), tr("dialogs.on")}, style.dual_link, [this](auto n) {
                auto& s = brush_editor->style;
                s.dual_link = bool(n);
                s.link_size = s.size;
                s.link_unit = s.unit;
            });
            auto second = [this](auto mutate) {
                auto& parent = brush_editor->style;
                auto s = std::make_shared<Style>(*parent.dual);
                mutate(*s);
                parent.dual = std::move(s);
            };
            auto& tip = *style.dual;
            auto effective = tip.pixels(dpi);
            if (style.dual_link && style.link_size > 0) {
                auto linked = Style{};
                linked.unit = style.link_unit;
                linked.size = style.link_size;
                effective *= style.pixels(dpi) / linked.pixels(dpi);
            }
            const auto shown = effective * tip.size / tip.pixels(dpi);
            const auto factor = tip.size / shown;
            control("brush.second_size",
                    shown,
                    std::min(.01, shown),
                    std::max(shown, 500.),
                    .01,
                    [second, factor](double n) { second([&](Style& s) { s.size = n * factor; }); });
            choose("pen.unit", {units.begin(), units.end()}, tip.unit, [second, dpi](auto i) {
                second([&](Style& s) {
                    auto size = s.pixels(dpi);
                    s.unit = int(i);
                    s.size = 1;
                    s.size = size / s.pixels(dpi);
                });
            });
            choose("brush.continuous", {tr("dialogs.off"), tr("dialogs.on")}, tip.continuous,
                   [second](auto n){ second([&](Style& s) {s.continuous=bool(n);}); });
            if (tip.colored_tips())
                choose("brush.tip_color", {tr("dialogs.off"), tr("dialogs.on")}, tip.tip_color, [second](auto n) {
                    second([&](Style& s) { s.tip_color = bool(n); });
                });
            if(!tip.tips.empty())choose("brush.ribbon",{tr("dialogs.off"),tr("dialogs.on")},tip.ribbon,
                   [second](auto n){ second([&](Style& s) {s.ribbon=bool(n);}); });
            control("brush.flow", tip.flow * 100, 0, 100, 1, [second](double n) {
                second([&](Style& s) { s.flow = n / 100; });
            });
            control("brush.hardness", tip.hardness * 100, 0, 100, 1, [second](double n) {
                second([&](Style& s) { s.hardness = n / 100; });
            });
            control("brush.thickness",
                    tip.thickness * 100,
                    1,
                    std::max(100., tip.thickness * 100),
                    1,
                    [second](double n) { second([&](Style& s) { s.thickness = n / 100; }); });
            control("brush.angle", tip.angle, -360, 360, 1, [second](double n) {
                second([&](Style& s) { s.angle = n; });
            });
            choose("brush.spacing",
                   {tr("brush.manual"), tr("brush.loose"), tr("brush.medium"), tr("brush.dense")},
                   tip.spacing,
                   [second](auto n) { second([&](Style& s) { s.spacing = int(n); }); });
            if (!tip.spacing)
                control("brush.interval",
                        tip.interval * 100,
                        .01,
                        std::max(500., tip.interval * 100),
                        .1,
                        [second](double n) { second([&](Style& s) { s.interval = n / 100; }); });
        }
    } else if(edit.page==10) {
        toggle("brush.snapMenu",&Style::snap);
        toggle("brush.snapLines",&Style::vector_magnet);
        if(style.vector_magnet)number_field("brush.snapDistance",&Style::magnet_power,0,100,100,1);
        toggle("brush.referenceInk",&Style::limit_reference);
        if(style.limit_reference) {
            toggle("brush.centerLimit",&Style::reference_center);
            number_field("studioTools.tolerance",&Style::reference_tolerance,0,100,100,.1);
            toggle("brush.adjustBound",&Style::expand_reference);
            if(style.expand_reference) {
                const double range=256./brush::pixels_in(1,style.reference_unit,dpi);
                number_field("studioTools.grow",&Style::reference_growth,-range,range,1,style.reference_unit?.01:1);
                choose("pen.unit",{units.begin(),units.end()},style.reference_unit,[this,dpi](auto i) {
                    auto& s=brush_editor->style;
                    s.reference_growth=brush::pixels_in(s.reference_growth,s.reference_unit,dpi)/brush::pixels_in(1,int(i),dpi);
                    s.reference_unit=int(i);
                });
                choose("brush.boundShape",{tr("studioTools.square"),tr("studioTools.round"),tr("studioTools.darkest")},
                       style.reference_method,[this](auto i){brush_editor->style.reference_method=int(i);});
            }
            hint(tr("brush.boundHelp"));
        }
    } else if(edit.page==11) {
        bool erase=style.blend==brush::Composite::Erase || style.blend==brush::Composite::CompareErase;
        choose("brush.eraseTab",{tr("dialogs.off"),tr("brush.blend.27"),tr("brush.blend.35")},
               !erase?0:style.blend==brush::Composite::Erase?1:2,[this](auto n){
            auto& s=brush_editor->style;
            s.blend=n==0?brush::Composite::Normal:n==1?brush::Composite::Erase:brush::Composite::CompareErase;
        });
        if(erase) {
            toggle("brush.eraseStack",&Style::erase_all);
            if(style.erase_all)
                choose("brush.eraseScope",{tr("brush.eraseLayer"),tr("brush.eraseGroup"),tr("brush.eraseAll")},
                       unsigned(style.erase_scope),[this](auto n){brush_editor->style.erase_scope=EraseScope(n);});
            if(!style.erase_all)toggle("brush.eraseVector",&Style::vector_erase);
            if(style.vector_erase || style.erase_all) {
                choose("brush.eraseMethod",{tr("inspector.erase_touched_portion"),
                       tr("inspector.erase_to_intersection"),tr("inspector.erase_whole_line")},
                       style.vector_erase?style.erase_mode:0,[this](auto n){
                           auto& s=brush_editor->style;
                           s.vector_erase=true;
                           s.erase_mode=int(n);
                       });
                if(style.vector_erase && style.erase_mode==1)toggle("brush.eraseRefer",&Style::erase_intersections_all);
            } else hint(tr("brush.eraseFallback"));
        }
    } else {
        choose("brush.water_edge", {tr("dialogs.off"), tr("dialogs.on")}, style.edge, [this](auto n) {
            auto& s = brush_editor->style;
            s.edge = bool(n);
            if (n)
                s.dual_enabled = false;
        });
        if (style.edge) {
            choose("brush.edge_mode", {tr("brush.standard"), tr("brush.vivid")}, style.edge_mode, [this](auto n) {
                brush_editor->style.edge_mode = int(n);
            });
            length("brush.edge_radius", &Style::edge_radius, &Style::edge_unit);
            if (style.edge_mode) {
                number_field("brush.edge_strength", &Style::edge_strength, 1);
                number_field("brush.vividness", &Style::vividness);
            } else {
                number_field("brush.edge_opacity", &Style::edge_opacity);
                number_field("brush.edge_darkness", &Style::edge_darkness, -100, 100);
            }
            toggle("brush.edge_finish", &Style::edge_after);
            if (style.edge_after && !style.edge_mode)
                length("brush.edge_soft", &Style::edge_blur, &Style::edge_blur_unit);
        }
    }
    if ((edit.page == 8 || edit.page == 9) && !narrow)
        hint(tr("brush.separate"));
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
        3821,
        Dlg,
        {x + slot + 4, h - 48, slot, 32},
        tr("brush.clone"),
        [this] {
            if (auto slot = keys.slot(brush_editor->id); slot && display_title(slot->title) == brush_editor->name)
                brush_editor->name += " " + tr("brush.copy");
            register_brush(true);
        },
        false,
        !brush_book.protected_file && !brush_book.baking.valid());
    button(3822, Dlg, {x + 2 * (slot + 4), h - 48, slot, 32}, tr("settings.close"), [this] { exit_brushes(); });
    button(
        3823,
        Dlg,
        {x + 3 * (slot + 4), h - 48, slot, 32},
        tr("brush.apply"),
        [this] { register_brush(false); },
        true,
        !brush_book.protected_file && !brush_book.baking.valid());
}
} // namespace retas::studio
