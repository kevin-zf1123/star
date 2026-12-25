#include "app.hpp"
#include "../drawing_planes.hpp"
#include "../../tools/layer_actions.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <sstream>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
constexpr Id body = 41301;
std::string decimal(double v) {
    char buffer[32];
    auto last = std::to_chars(buffer, buffer + sizeof(buffer), v, std::chars_format::general, 7);
    return {buffer, last.ptr};
}
}  // namespace

std::vector<std::string> area_blend_names() {
    // canvas::Blend and the brush catalogue use different numeric IDs.
    std::vector<std::string> names;
    for (int id : {0, 2, 8, 14, 16, 15, 1, 7, 11, 5, 21, 22, 3, 9, 4, 18, 17, 19, 20})
        names.push_back(tr("brush.blend." + std::to_string(id)));
    return names;
}
bool App::can_fill_area() const {
    if (home.visible || file_view.open || xview.open || motion || free_transform || canvas_size || gesture ||
        helper_drag || !project.editable() || !supports_output(Tool::FillRegion))
        return false;
    auto& doc = *project.active().document;
    return !doc.has_floating_selection() && !doc.has_floating_transform() && !doc.has_text_preview() &&
           !doc.has_frame_move() && !doc.has_vanishing_point_move();
}
void App::fill_area(bool advanced) {
    if (!can_fill_area()) {
        message(tr("studioTools.writable"));
        return;
    }
    AreaFill initial;
    initial.ink = transparent_ink ? 2 : ink_index;
    initial.custom = ink_colors[ink_index];
    if (!advanced) {
        submit_fill(initial, false);
        return;
    }
    fill_dialog = last_fill.value_or(initial);
    auto& data = project.active().document->data;
    if ((painting_mask(Tool::FillRegion) ||
         line_bitmap_scale(data.layers.at(data.current_layer), *data.active_plane())) &&
        fill_dialog->ink != 2)
        fill_dialog->ink = 0;
    fill_dialog->scroll = 0;
    rebuild = true;
}
void App::submit_fill(const AreaFill& choice, bool advanced) {
    if (!can_fill_area())
        return;
    const auto& doc = *project.active().document;
    StrokeOptions edit;
    edit.tool = Tool::FillRegion;
    edit.process = choice.settings;
    edit.selection_fill = true;
    edit.paint_mask = painting_mask(Tool::FillRegion);
    edit.mask_effect = edit.paint_mask ? mask_effect : fx::Target{};
    edit.live_antialias = options.live_antialias;
    edit.color = choice.ink == 2 ? 0 : pack_ink(choice.ink == 3 ? choice.custom : ink_colors.at(choice.ink));
    edit.process.erase = choice.ink == 2;
    if (edit.process.area != AreaRule::Enclosed)
        edit.process.gap = 0;
    if (edit.process.all_layers && edit.process.source == FillSource::Selected) {
        const auto& checks = checked_art();
        edit.targets = std::make_shared<const ArtTargets>(
            checks.empty() ? ArtTargets{} : selected_art(doc.data, checks, ArtUse::Clipboard));
    }
    edit.range_bounds = doc.region_selection.active() ? doc.region_selection.document_bounds()
                                                      : Rect{0, 0, doc.data.base.width(), doc.data.base.height()};
    edit.input_path = std::make_shared<const std::vector<ToolPoint>>(
        std::initializer_list<ToolPoint>{{double(edit.range_bounds.x), double(edit.range_bounds.y), 1}});
    queue_filter(std::move(edit), tr(advanced ? "fillArea.title" : "fillArea.simple"));
}

void App::area_fill_panel(Box screen) {
    const float w = std::min(518.f, screen.w - 20), h = std::min(683.f, screen.h - 20);
    const float left = 4, width = w - 42;
    auto cancel = [this] {
        fill_dialog.reset();
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {screen.x + (screen.w - w) * .5f, screen.y + (screen.h - h) * .5f, w, h}, 30};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 19;
    settings_modal(std::move(modal), 41300, cancel, {w - 44, 8, 32, 32});
    auto& draft = *fill_dialog;
    auto& cfg = draft.settings;
    const bool closed = cfg.area == AreaRule::Enclosed;
    const bool clear = draft.ink == 2;
    const auto& data = project.active().document->data;
    const bool coverage_only =
        painting_mask(Tool::FillRegion) ||
        (data.active_plane() && line_bitmap_scale(data.layers.at(data.current_layer), *data.active_plane()));
    label(41302, Dlg, {18, 8, w - 70, 32}, tr("fillArea.title"), 16);
    put({body, Dlg, Kind::Group, {12, 48, w - 24, h - 106}});
    const auto caption = std::min(139.f, width * .35f);
    float y = 2;
    auto row = [&](std::string name) {
        label(dynamic_id++, body, {left, y, caption - 6, 31}, std::move(name), 12);
        return Box{left + caption, y, width - caption, 31};
    };
    auto toggle = [&](Id id, Box bounds, const char* text, bool ProcessSettings::* field, bool enabled = true) {
        glass_toggle(
            id, body, bounds, tr(text), cfg.*field,
            [this, field] {
                auto& s = fill_dialog->settings;
                s.*field = !(s.*field);
                rebuild = true;
            },
            enabled);
    };
    auto pair = [&](Id id, const char* key, bool ProcessSettings::* a, const char* key2, bool ProcessSettings::* b,
                    bool enable, bool enable2) {
        float col = (width - 15) * .5f;
        if (col < 164) {
            toggle(id, {left, y, width, 30}, key, a, enable);
            y += 34;
            toggle(id + 1, {left, y, width, 30}, key2, b, enable2);
        } else {
            toggle(id, {left, y, col, 30}, key, a, enable);
            toggle(id + 1, {left + col + 15, y, col, 30}, key2, b, enable2);
        }
        y += 35;
    };
    auto divider = [&] {
        Widget rule{dynamic_id++, body, Kind::Canvas, {left, y + 4, width, 1}};
        rule.hit_test = [](auto, auto) { return false; };
        rule.paint = [this](auto& p, Box r) { p.box(r, ui::palette(scene().theme()).edge); };
        put(std::move(rule));
        y += 11;
    };
    auto number = [&](Id id, const char* key, double value, double low, double high, double scale,
                      void (*set)(ProcessSettings&, double), bool enabled = true) {
        auto box = row(tr(key));
        const auto side = std::min(68.f, box.w * .40f);
        auto quantize = [=](double x) { return std::clamp(std::round(x * scale) / scale, low, high); };
        Widget track{id, body, Kind::Slider, {box.x, box.y, box.w - side - 8, box.h}};
        track.minimum = low;
        track.maximum = high;
        track.value = value;
        track.enabled = enabled;
        track.accessible_name = tr(key);
        track.on_event = [this, set, quantize](auto& s, Id source, const auto& ev) {
            if (ev.type != ui::Input::Change || !fill_dialog)
                return;
            auto v = quantize(s.get(source).value);
            set(fill_dialog->settings, v);
            s.set_text(source + 1, decimal(v));
        };
        put(std::move(track));
        Widget input{id + 1, body, Kind::TextField, {box.x + box.w - side, box.y, side, box.h}, 0, decimal(value)};
        input.enabled = enabled;
        input.accessible_name = tr(key);
        input.on_event = [this, id, set, low, high, scale, quantize](auto& s, Id source, const auto& ev) {
            if (!fill_dialog)
                return;
            if (ev.type == ui::Input::Blur) {
                rebuild = true;
                return;
            }
            const bool arrow = ev.type == ui::Input::KeyDown && (ev.key == ui::Key::Up || ev.key == ui::Key::Down);
            if (ev.type != ui::Input::Change && !arrow)
                return;
            std::istringstream stream(s.get(source).text);
            stream.imbue(std::locale::classic());
            double v{};
            if (!(stream >> v) || !stream.eof() || !std::isfinite(v) || v < low || v > high)
                return;
            if (arrow)
                v += (ev.key == ui::Key::Up ? 1. : -1.) / scale;
            v = quantize(v);
            set(fill_dialog->settings, v);
            s.set_value(id, v);
            if (arrow)
                s.set_text(source, decimal(v));
        };
        put(std::move(input));
        y += 37;
    };
    const auto chips = row(tr("fillArea.ink"));
    const char* ink_names[] = {"fillArea.main", "fillArea.secondary", "fillArea.clear", "fillArea.custom"};
    const float step = std::min(chips.w / 4, 60.f);
    for (unsigned i = 0; i < 4; ++i) {
        if (coverage_only && i != 0 && i != 2)
            continue;
        const auto rgb = i < 2 ? ink_colors[i] : draft.custom;
        Widget item{41304 + i, body, Kind::Button, {chips.x + step * (coverage_only ? i / 2 : i), y, step - 4, 32}};
        item.radius = 9;
        item.tip = item.accessible_name = coverage_only && i == 0 ? tr("fillArea.cover") : tr(ink_names[i]);
        item.selected = draft.ink == i;
        item.paint = [this, i, rgb, coverage_only](auto& p, Box r) {
            auto c = ui::palette(scene().theme());
            Box square{r.x + (r.w - 20) * .5f, r.y + (r.h - 20) * .5f, 20, 20};
            if (coverage_only && i == 0) {
                p.box(square, ui::Color::rgb(0x161616), 4, c.edge, 1);
                glyph(p, square, Glyph::Check, ui::Color::rgb(0xffffff), 14);
            } else if (i == 2) {
                for (int j = 0; j < 4; ++j)
                    for (int k = 0; k < 4; ++k)
                        p.box({square.x + k * 5, square.y + j * 5, 5, 5},
                              ui::Color::rgb((j + k) % 2 ? 0xbabec6 : 0xffffff));
                p.box(square, ui::Color::rgb(0, 0), 2, c.edge, 1);
            } else {
                if (i < 2) {
                    auto other = square;
                    other.x += i ? -4.f : 4.f;
                    other.y += i ? -4.f : 4.f;
                    p.box(other, ui::Color::rgb(ink_colors[1 - i]), 3, c.edge, 1, true);
                    square.x += i ? 2.f : -2.f;
                    square.y += i ? 2.f : -2.f;
                }
                p.box(square, ui::Color::rgb(rgb), 4, c.edge, 1, true);
                if (i == 3)
                    glyph(p, {r.x + r.w - 17, r.y + 8, 15, 16}, Glyph::Down, c.ink, 11);
            }
        };
        item.on_event = [this, i](auto&, Id, const auto& e) {
            if (e.type != ui::Input::Action || !fill_dialog)
                return;
            if (i == 3) {
                choose_color(fill_dialog->custom, true, [this](auto color) {
                    if (fill_dialog) {
                        fill_dialog->ink = 3;
                        fill_dialog->custom = color;
                        rebuild = true;
                    }
                });
            } else {
                fill_dialog->ink = i;
                rebuild = true;
            }
        };
        put(std::move(item));
    }
    if (coverage_only && chips.w > step * 2 + 88)
        label(41333, body, {chips.x + step * 2 + 4, y, chips.w - step * 2 - 4, 32}, tr("fillArea.single"), 12);
    y += 39;
    number(41308, "fillArea.opacity", cfg.opacity, 0, 100, 1, [](auto& s, double n) { s.opacity = unsigned(n); });
    dropdown(
        41310, body, row(tr("brush.blend")), area_blend_names(), cfg.blend,
        [this](auto n) { fill_dialog->settings.blend = unsigned(n); }, true, !clear && !coverage_only);
    y += 37;
    toggle(41311, {left, y, width, 30}, "studioTools.aa", &ProcessSettings::anti_alias);
    y += 34;
    divider();
    std::vector<std::string> names;
    for (int i = 0; i < (closed ? 10 : 7); ++i) {
        if (!closed && !(i % 2))
            names.push_back(tr("fillArea.open." + std::to_string(i)));
        else
            names.push_back(tr("studioTools.target." + std::to_string(i)));
    }
    dropdown(41312, body, row(tr("studioTools.target")), std::move(names), unsigned(cfg.closed), [this](auto i) {
        fill_dialog->settings.closed = ClosedTarget(i);
        rebuild = true;
    });
    y += 37;
    number(41313, "fillArea.tolerance", cfg.margin_percent(), 0, 100, 100, [](auto& s, double v) {
        s.color_margin = v;
        s.tolerance = unsigned(std::lround(v * 2.55 + 1e-9));
    });
    number(41315, "fillArea.grow", cfg.grow, -64, 64, 1, [](auto& s, double v) { s.grow = int(v); });
    dropdown(41317, body, row(tr("fillArea.method")),
             {tr("studioTools.square"), tr("studioTools.round"), tr("studioTools.darkest")}, cfg.corners,
             [this](auto n) { fill_dialog->settings.corners = unsigned(n); });
    y += 38;
    glass_toggle(41318, body, {left, y, width, 30}, tr("fillArea.closed"), closed, [this] {
        auto& s = fill_dialog->settings;
        s.area = s.area == AreaRule::Enclosed ? AreaRule::Direct : AreaRule::Enclosed;
        if (s.area == AreaRule::Direct && unsigned(s.closed) > 6)
            s.closed = ClosedTarget::Colors;
        rebuild = true;
    });
    y += 35;
    number(41319, "fillArea.gap", cfg.gap, 0, 64, 1, [](auto& s, double n) { s.gap = unsigned(n); }, closed);
    divider();
    const float half = std::min(164.f, width * .47f);
    glass_toggle(41321, body, {left, y, half, 31}, tr("fillArea.references"), cfg.all_layers, [this] {
        fill_dialog->settings.all_layers = !fill_dialog->settings.all_layers;
        rebuild = true;
    });
    dropdown(
        41322, body, {left + half + 12, y, width - half - 12, 31},
        {tr("studioTools.allSources"), tr("studioTools.references"), tr("studioTools.checked"),
         tr("studioTools.group")},
        unsigned(cfg.source), [this](auto i) { fill_dialog->settings.source = FillSource(i); }, false, cfg.all_layers);
    y += 38;
    const bool multi = cfg.all_layers;
    pair(41323, "studioTools.omitDraft", &ProcessSettings::omit_draft, "studioTools.omitText",
         &ProcessSettings::omit_text, multi, multi);
    pair(41325, "studioTools.omitBalloon", &ProcessSettings::omit_balloons, "studioTools.omitSelf",
         &ProcessSettings::omit_self, multi, multi);
    pair(41327, "studioTools.omitPaper", &ProcessSettings::omit_paper, "studioTools.omitLocked",
         &ProcessSettings::omit_locked, multi, multi);
    pair(41329, "studioTools.border", &ProcessSettings::image_border, "brush.centerLimit", &ProcessSettings::centerline,
         closed, multi);
    scene().set_vertical_scroll(body, y + 2, draft.scroll, 36);
    button(41331, Dlg, {w - 225, h - 48, 96, 33}, tr("dialogs.cancel"), cancel);
    button(
        41332, Dlg, {w - 118, h - 48, 101, 33}, tr("key_manager.ok"),
        [this] {
            if (!fill_dialog || !can_fill_area())
                return;
            submit_fill(*fill_dialog, true);
            last_fill = std::move(fill_dialog);
            fill_dialog.reset();
            rebuild = true;
        },
        true, can_fill_area());
}
}  // namespace retas::studio
