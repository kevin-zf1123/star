#include "app.hpp"
#include "rgb_hex.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <cmath>
#include <charconv>
#include <cstdio>
#include <numbers>

namespace retas::studio {
namespace {
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
constexpr auto tau = std::numbers::pi_v<float> * 2;
unsigned rgb(std::uint64_t c) {
    return unsigned(((c >> 8) & 255) << 16 | ((c >> 24) & 255) << 8 | ((c >> 40) & 255));
}
std::string hex(unsigned color) {
    char s[18];
    std::snprintf(s, sizeof(s), "#%06X", color);
    return s;
}
struct HSV {
    float h, s, v;
};
HSV hsv(unsigned rgb, float previous) {
    auto c = Color::rgb(rgb);
    float v = std::max({c.r, c.g, c.b}), d = v - std::min({c.r, c.g, c.b});
    float h = previous;
    if (d > 0) {
        h = (v == c.r ? (c.g - c.b) / d : v == c.g ? 2 + (c.b - c.r) / d : 4 + (c.r - c.g) / d) / 6;
        if (h < 0)
            h += 1;
    }
    return {h, v > 0 ? d / v : 0, v};
}
unsigned color(HSV hsv) {
    auto channel = [&](float offset) {
        auto f = std::fmod(offset + 6 * hsv.h, 6.f);
        return unsigned(std::round(255 * hsv.v * (1 - hsv.s * std::clamp(std::min(f, 4 - f), 0.f, 1.f))));
    };
    return channel(5) << 16 | channel(3) << 8 | channel(1);
}
float hue_at(float x, float y) {
    return std::fmod(std::atan2(y, x) / tau + 1, 1.f);
}
constexpr float half_height = .6581793f;
HSV triangle(float h, float x, float y) {
    const auto chroma = std::clamp((x + .38f) / 1.14f, 0.f, 1.f);
    const auto white = std::clamp((1 - chroma - y / half_height) / 2, 0.f, 1 - chroma);
    const auto value = chroma + white;
    return {h, value > 0 ? chroma / value : 0, value};
}
ui::Picture wheel(float h, bool artwork = true) {
    constexpr int length = 320;
    auto image = std::make_shared<ui::Image>(length, length);
    image->color_space = artwork;
    for (int j = 0; j < length; ++j)
        for (int i = 0; i < length; ++i) {
            const float x = 2 * (i + .5f) / length - 1, y = 2 * (j + .5f) / length - 1;
            auto dist = std::hypot(x, y);
            const bool ring = dist >= .8f && dist < 1;
            if (!ring && (x < -.38f || x > .76f || std::abs(y) > half_height * (.76f - x) / 1.14f))
                continue;
            const auto c = color(ring ? HSV{hue_at(x, y), .99f, 1} : triangle(h, x, y));
            auto p = image->rgba.data() + (j * length + i) * 4;
            p[0] = std::uint8_t(c >> 16);
            p[1] = std::uint8_t(c >> 8);
            p[2] = std::uint8_t(c);
            p[3] = 255;
        }
    return image;
}
void marker(ui::Painter& p, float x, float y) {
    p.box({x - 5, y - 5, 10, 10}, Color::rgb(0, 0), 5, Color::rgb(0x111111), 2.4f);
    p.box({x - 4, y - 4, 8, 8}, Color::rgb(0, 0), 4, Color::rgb(0xffffff), 1.4f);
}
Widget hue_control(Id id, Id parent, Box b, bool artwork, float& last_hue, std::function<unsigned()> read,
                   std::function<void(unsigned, bool)> write, bool show_sample = false) {
    struct Dial {
        ui::Picture image;
        float hue{-1};
        bool ring{};
    };
    auto dial = std::make_shared<Dial>();
    Widget dial_view{id, parent, Kind::Canvas, b};
    dial_view.tip = dial_view.accessible_name = tr("palettes.hue_on_the_ring_saturation_and_value_inside");
    dial_view.paint = [dial, read, &last_hue, artwork, show_sample](ui::Painter& p, Box r) {
        const auto value = read();
        const auto current = hsv(value, last_hue);
        if (!dial->image || current.h != dial->hue) {
            dial->image = wheel(current.h, artwork);
            dial->hue = current.h;
        }
        p.image(r, dial->image);
        const float radius = r.w * .5f, x = r.x + radius, y = r.y + radius;
        marker(p, x + .9f * radius * std::cos(current.h * tau), y + .9f * radius * std::sin(current.h * tau));
        const float t = current.v * current.s;
        marker(p, x + (1.14f * t - .38f) * radius, y + half_height * (1 - t - 2 * (current.v - t)) * radius);
        if (show_sample)
            p.box({r.x, r.y + r.h - 19, 19, 19}, Color::rgb(value), 7, Color::rgb(0xffffff, .6f), 1, artwork);
    };
    dial_view.on_event = [dial, read, write, &last_hue](auto& s, Id id, const ui::Event& e) {
        if (e.type != ui::Input::Down && e.type != ui::Input::Up && !(e.type == ui::Input::Move && s.captured() == id))
            return;
        const auto r = s.bounds(id);
        const auto x = (e.position.x - r.x) * 2 / r.w - 1, y = (e.position.y - r.y) * 2 / r.h - 1;
        if (e.type == ui::Input::Down)
            dial->ring = std::hypot(x, y) > .785f;
        auto current = hsv(read(), last_hue);
        if (dial->ring)
            current.h = last_hue = hue_at(x, y);
        else
            current = triangle(current.h, x, y);
        write(color(current), e.type == ui::Input::Up);
        s.invalidate(id);
    };
    return dial_view;
}
}  // namespace
namespace {
Id channel_id(ColorModel m, unsigned index) {
    return ColorSliders + ui::Id(m) * 32 + index;
}
std::string channel_text(double value) {
    return std::to_string(int(std::round(value)));
}
}  // namespace
void App::set_color(unsigned c, bool remember) {
    color_intent.reset();
    options.color = pack_ink(c);
    ink_colors[ink_index] = c;
    transparent_ink = false;
    hue = hsv(c, hue).h;
    if (remember) {
        std::erase(recent_colors, c);
        recent_colors.insert(recent_colors.begin(), c);
        rebuild = true;
    }
    sync_colors();
}
void App::sync_colors() {
    gradients.clear();
    for (std::size_t m = 0; m < model_names.size(); ++m) {
        auto model = ColorModel(m);
        const auto values = color_values(model);
        for (unsigned i = 0; i < channels(model).size(); ++i) {
            auto id = channel_id(model, i);
            sync_value(id, values[i]);
            sync_text(id + 4, channel_text(values[i]));
            redraw(id);
        }
    }
    sync_text(829, hex(rgb(options.color)));
    redraw(25700);
    redraw(ColorTarget);
    for (int i = 0; i <= 2; ++i)
        redraw(ColorInk + i);
    redraw(PropertyBody);
}
Channels App::color_values(ColorModel m) const {
    if (color_intent && color_intent->first == m)
        return color_intent->second;
    return display.coordinates(m, rgb(options.color), hue * 360);
}
void App::set_channel(ColorModel m, unsigned index, double n, bool remember) {
    auto values = color_values(m);
    auto info = channels(m)[index];
    values[index] = std::clamp(n, info.low, info.high);
    auto c = display.rgb(m, values);
    if (m == ColorModel::HSV || m == ColorModel::HSL)
        hue = float(values[0] / 360);
    else
        hue = hsv(c, hue).h;
    color_intent = {{m, values}};
    options.color = pack_ink(c);
    ink_colors[ink_index] = c;
    transparent_ink = false;
    if (remember) {
        std::erase(recent_colors, c);
        recent_colors.insert(recent_colors.begin(), c);
        rebuild = true;
    }
    sync_colors();
}
void App::select_ink(unsigned slot) {
    if (slot == 2) {
        transparent_ink = true;
        rebuild = true;
        return;
    }
    ink_index = slot;
    set_color(ink_colors.at(slot), false);
    rebuild = true;
}
void App::pick_channel_model(Id view, ColorModel model) {
    panels.layout.panels.at(view).model = model;
    panels.changed = rebuild = true;
}
ui::Picture App::channel_gradient(ColorModel m, unsigned index) {
    auto& entry = gradients[{m, index}];
    if (entry)
        return entry;
    auto img = std::make_shared<ui::Image>(256, 1);
    img->color_space = 1;
    auto values = color_values(m);
    const auto info = channels(m)[index];
    if ((m == ColorModel::HSV || m == ColorModel::HSL) && !index) {
        values[1] = 100;
        values[2] = m == ColorModel::HSV ? 100 : 50;
    }
    for (unsigned i = 0; i < img->width; ++i) {
        values[index] = std::lerp(info.low, info.high, double(i) / (img->width - 1));
        auto c = display.rgb(m, values);
        auto* px = img->rgba.data() + 4 * i;
        px[0] = std::uint8_t(c >> 16);
        px[1] = std::uint8_t(c >> 8);
        px[2] = std::uint8_t(c);
        px[3] = 255;
    }
    return entry = std::move(img);
}
void App::open_light_tint(const Reference& ref) {
    if (!project.active_id() || motion || gesture || helper_drag || cut.visible() || opening.valid())
        return;
    auto current = project.reference_info(ref.key(), ref.scope);
    if (!current)
        return;
    close_popup_panel();
    cut.page = CutPage::LightTint;
    cut.drawing = project.key(project.active_id());
    cut.tint_preview = *current;
    if (current->mode == PreviewReferenceMode::Color)
        cut.tint_preview.mode = PreviewReferenceMode::Monotone;
    cut.plane_color = cut.original_color = pack_ink(current->tint);
    cut.color_page = 0;
    cut.plane_hue = hsv(current->tint, 0).h;
    preview_light_tint();
    rebuild = true;
}
void App::reference_color(Reference& ref) const {
    if (cut.page != CutPage::LightTint || cut.drawing.id != project.active_id() || ref.key() != cut.tint_preview.key() ||
        ref.scope != cut.tint_preview.scope)
        return;
    ref.mode = cut.tint_preview.mode;
    ref.tint = cut.tint_preview.tint;
}
void App::preview_light_tint() {
    // Publish a temporary view only. A checkpoint or another view must
    // never see a colour that the user subsequently cancels.
    cut.tint_preview.tint = rgb(cut.plane_color);
    if (free_transform)
        free_transform->textures.erase(cut.tint_preview.key());
    composition.clear();
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
}
void App::light_tint_dialog(Box viewport) {
    const auto close = [this] {
        cut.page = CutPage::None;
        preview_light_tint();
        refresh_light();
    };
    const auto& ref = cut.tint_preview;
    if (cut.drawing.id != project.active_id() || !project.reference_info(ref.key(), ref.scope)) {
        close();
        return;
    }
    const auto area = liquid.walls.empty() ? viewport : liquid.walls;
    const float w = std::min(478.f, area.w - 20), h = std::min(398.f, area.h - 20);
    Widget modal{Dlg, 0, Kind::Modal, {area.x + area.w - w - 10, area.y + (area.h - h) * .5f, w, h}, 42};
    // Keep paper and ink at their actual brightness while judging a tint.
    modal.plain = true;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = ui::design::radius.dialog;
    modal.on_event = [close](auto&, Id, const ui::Event& event) {
        if (event.type == ui::Input::Dismiss)
            close();
    };
    put(std::move(modal));
    label(15600, Dlg, {16, 9, w - 32, 28}, tr("light.tint") + "  ·  " + project.drawing(ref.id).name, 15);
    const auto half = (w - 38) * .5f;
    for (unsigned i = 0; i < 2; ++i) {
        const auto mode = i ? PreviewReferenceMode::Halftone : PreviewReferenceMode::Monotone;
        button(
            15661 + i, Dlg, {16 + i * (half + 6), 42, half, 31}, tr(i ? "light.half" : "light.mono"),
            [this, mode] {
                cut.tint_preview.mode = mode;
                preview_light_tint();
                rebuild = true;
            },
            ref.mode == mode);
    }
    plane_color_picker({16, 83, w - 32, h - 164});
    label(15606, Dlg, {16, h - 78, w - 32, 24}, tr("light.tintHelp"), 12);
    button(15607, Dlg, {w - 222, h - 47, 96, 36}, tr("dialogs.cancel"), close);
    button(
        15608, Dlg, {w - 117, h - 47, 101, 36}, tr("key_manager.ok"),
        [this, close] {
            auto current = project.reference_info(cut.tint_preview.key(), cut.tint_preview.scope);
            if (current && project.active_id() == cut.drawing.id) {
                reference_color(*current);
                project.configure_reference(*current);
            }
            close();
        },
        true);
}
void App::choose_color(unsigned value, bool artwork, std::function<void(unsigned)> apply) {
    if (choosing_color || !apply)
        return;
    value &= 0xffffff;
    choosing_color = std::make_shared<ChosenColor>(
        ChosenColor{project_serial, value, value, hsv(value, hue).h, artwork, hex(value), std::move(apply)});
    rebuild = true;
}
void App::color_button(Id id, Id parent, Box r, unsigned value, bool artwork, std::function<void(unsigned)> apply,
                       bool enabled) {
    Widget chip{id, parent, Kind::Button, r};
    chip.enabled = enabled;
    chip.plain = true;
    chip.accessible_name = chip.tip = tr("picker.choose") + "  " + hex(value);
    chip.paint = [this, value, artwork](auto& p, Box r) {
        const auto c = ui::palette(scene().theme());
        auto radius = std::max(1.f, std::min(r.w, r.h) * .43f);
        const auto x = r.x + r.w / 2, y = r.y + r.h / 2;
        for (unsigned k = 0; k < 20; ++k) {
            auto a = k * tau / 20;
            const auto ring = .81f * radius, t = .24f * radius;
            p.box({x + ring * std::cos(a) - t, y + ring * std::sin(a) - t, 2 * t, 2 * t},
                  Color::rgb(color({k / 20.f, .85f, 1})), t, {}, 0, artwork);
        }
        auto t = .65f * radius;
        p.box({x - t, y - t, 2 * t, 2 * t}, Color::rgb(value), t, c.edge, 1, artwork);
    };
    chip.on_event = [this, value, artwork, apply = std::move(apply)](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Action)
            choose_color(value, artwork, apply);
    };
    put(std::move(chip));
}
void App::color_chooser(Box v) {
    auto q = choosing_color;
    if (!q || q->session != project_serial) {
        choosing_color.reset();
        return;
    }
    const auto w = std::min(526.f, v.w - 16), h = std::min(350.f, v.h - 16);
    const auto width = w - 32;
    auto close = [this, q](bool accept) {
        if (q != choosing_color)
            return;
        if (accept && !rgb_hex::parse_color(q->text))
            return;
        choosing_color.reset();
        rebuild = true;
        if (accept && q->session == project_serial)
            q->apply(q->value);
    };
    Widget sheet{ColorChooser, 0, Kind::Modal, {v.x + (v.w - w) / 2, v.y + (v.h - h) / 2, w, h}, 1100};
    sheet.radius = 15;
    sheet.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close(false);
    };
    put(std::move(sheet));
    label(ColorChooser + 1, ColorChooser, {16, 8, width - 36, 28}, tr("picker.choose"), 15);
    icon(
        ColorChooser + 2, ColorChooser, {w - 39, 6, 32, 31}, Glyph::Close, tr("dialogs.cancel"),
        [close] { close(false); }, false, true, 17);
    put({ColorPickBody, ColorChooser, Kind::Group, {16, 43, width, h - 101}});
    const auto inner = width - 9;
    bool stacked = inner < 348;
    const float side = std::min(218.f, stacked ? inner : inner * .46f);
    const auto x = stacked ? 0.f : side + 16, y = stacked ? side + 8 : 0.f, span = inner - x;
    auto update = [this, q](unsigned value, bool typed = false) {
        if (q != choosing_color)
            return;
        q->value = value;
        q->hue = hsv(value, q->hue).h;
        if (!typed) {
            q->text = hex(value);
            scene().set_text(ColorPickHex, q->text);
        }
        scene().set_enabled(ColorPickOK, true);
        scene().set_text(ColorPickNotice, "");
        for (unsigned k = 0; k < 3; ++k) {
            auto n = (value >> (16 - 8 * k)) & 255;
            scene().set_value(ColorPickRGB + k, n);
            scene().set_text(ColorPickRGB + k + 3, std::to_string(n));
        }
        scene().invalidate(ColorPickBody);
    };
    put(hue_control(
        ColorPickDial, ColorPickBody, {stacked ? (inner - side) / 2 : 0, 0, side, side}, q->artwork, q->hue,
        [q] { return q->value; }, [update](unsigned n, bool) { update(n); }));
    Widget old{ColorPickOld, ColorPickBody, Kind::Button, {x, y, span * .45f - 5, 34}};
    old.plain = true;
    old.tip = old.accessible_name = tr("layers.restore_ink");
    old.paint = [this, q](auto& painter, Box r) {
        auto edge = ui::palette(scene().theme()).edge;
        painter.box({r.x, r.y, r.w * .5f - 1, r.h}, Color::rgb(q->before), 5, edge, 1, q->artwork);
        painter.box({r.x + r.w * .5f + 1, r.y, r.w * .5f - 1, r.h}, Color::rgb(q->value), 5, edge, 1, q->artwork);
    };
    old.on_event = [q, update](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Action)
            update(q->before);
    };
    put(std::move(old));
    Widget text{ColorPickHex, ColorPickBody, Kind::TextField, {x + span * .45f, y, span * .55f, 34}, 0, q->text};
    text.accessible_name = tr("layers.hex");
    text.on_event = [q, update](auto& s, Id id, const auto& e) {
        if (e.type != ui::Input::Change)
            return;
        q->text = s.get(id).text;
        if (auto v = rgb_hex::parse_color(q->text))
            update(*v, true);
        else {
            s.set_text(ColorPickNotice, tr("layers.bad_hex"));
            s.set_enabled(ColorPickOK, false);
        }
    };
    put(std::move(text));
    for (unsigned i = 0; i < 3; ++i) {
        auto shift = 16 - 8 * i;
        const auto channel = (q->value >> shift) & 255;
        auto top = y + 42 + 34 * i;
        label(ColorPickRGB + 6 + i, ColorPickBody, {x, top, 20, 32}, std::string(1, "RGB"[i]), 13);
        slider(ColorPickRGB + i, ColorPickBody, {x + 22, top, span - 61, 32}, 0, 255, channel,
               [q, shift, update](double v) {
                   update((q->value & ~(255u << shift)) | (unsigned(std::lround(v)) << shift));
               });
        label(ColorPickRGB + i + 3, ColorPickBody, {x + span - 36, top, 36, 32}, std::to_string(channel), 13,
              ui::Align::Right);
    }
    std::vector<unsigned> palette{0, 0xffffff, 0xff0000, 0x00ff00, 0x0000ff, 0xffff00, 0xff00ff, 0x00ffff, 0x008000};
    for (auto rgb : preferences_.trace_palette)
        if (std::ranges::find(palette, rgb) == palette.end())
            palette.push_back(rgb);
    const int cols = std::max(1, int(span / 27));
    const float pitch = span / cols;
    for (std::size_t i = 0; i < palette.size(); ++i) {
        const auto c = palette[i];
        Widget item{dynamic_id++,
                    ColorPickBody,
                    Kind::Button,
                    {x + (i % cols) * pitch, y + 150 + (i / cols) * 29.f, pitch, 28}};
        item.tip = item.accessible_name = hex(c);
        item.plain = true;
        item.paint = [this, q, c](auto& p, Box r) {
            const auto theme = ui::palette(scene().theme());
            p.box(r.inset(2), Color::rgb(c), 5, c == q->value ? theme.accent : theme.edge, c == q->value ? 2 : 1,
                  q->artwork);
        };
        item.on_event = [update, c](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action)
                update(c);
        };
        put(std::move(item));
    }
    auto bottom = y + 152 + 29.f * ((palette.size() + cols - 1) / cols);
    label(ColorPickNotice, ColorPickBody, {0, std::max(bottom, side), inner, 22},
          rgb_hex::parse_color(q->text) ? "" : tr("layers.bad_hex"), 12);
    scene().set_vertical_scroll(ColorPickBody, std::max(bottom, side) + 23, 0, 36);
    float bw = std::min(113.f, (width - 12) / 3);
    button(ColorPickInk, ColorChooser, {16, h - 47, bw, 34}, tr("layers.currentInk"),
           [this, update] { update(ink_colors[ink_index]); });
    button(ColorPickCancel, ColorChooser, {w - 22 - bw * 2, h - 47, bw, 34}, tr("dialogs.cancel"),
           [close] { close(false); });
    button(
        ColorPickOK, ColorChooser, {w - 16 - bw, h - 47, bw, 34}, tr("key_manager.ok"), [close] { close(true); }, true,
        rgb_hex::parse_color(q->text).has_value());
}
void App::plane_color_picker(Box b) {
    constexpr std::size_t per_page = 7;
    const bool library = b.h >= 174;
    if (library)
        b.h -= 37;
    const float side = std::min({b.h, b.w * .44f, 216.f});
    const float x = b.x + side + 15, w = b.w - side - 15;
    const float stride = std::min(40.f, (b.h - 59) / 4);
    auto selection = [this](unsigned value) {
        auto& s = scene();
        const auto& colors = preferences_.trace_colors;
        const auto is_saved = std::ranges::find(colors, value) != colors.end();
        const auto builtin = std::ranges::find(drawing_colors, value) != drawing_colors.end();
        if (s.contains(15631)) {
            s.set_enabled(15631, !builtin);
            s.set_text(15631, tr(is_saved ? "layers.remove_color" : "layers.add_color"));
        }
        for (auto id = 15621; id <= 15627; ++id)
            if (s.contains(id))
                s.invalidate(id);
        for (auto id = 15634; id < 15634 + int(per_page); ++id)
            if (s.contains(id))
                s.invalidate(id);
    };
    auto update = [this, selection](unsigned value, bool from_text = false) {
        cut.plane_color = (cut.plane_color & 0xffff000000000000ull) | (pack_ink(value) & 0x0000ffffffffffffull);
        cut.plane_hue = hsv(value, cut.plane_hue).h;
        auto& s = scene();
        if (!from_text)
            s.set_text(15610, hex(value));
        for (unsigned i = 0; i < 3; ++i) {
            auto n = (value >> (16 - 8 * i)) & 255;
            s.set_value(15612 + i, n);
            s.set_text(15615 + i, std::to_string(n));
        }
        if (cut.page == CutPage::LightTint)
            preview_light_tint();
        s.set_text(15606, tr(cut.page == CutPage::LightTint                                ? "light.tintHelp"
                             : cut.page == CutPage::NewLayer || cut.page == CutPage::Layer ? "layers.paperTip"
                             : cut.page == CutPage::NewPlane                               ? "layers.plane_tip"
                                                                                           : "layers.ink_tip"));
        for (auto key : {15651, 15652, 15653})
            if (s.contains(key))
                s.invalidate(key);
        s.set_enabled(15608, true);
        s.invalidate(15609);
        s.invalidate(15611);
        selection(value);
    };
    put(hue_control(
        15609, Dlg, {b.x, b.y + (b.h - side) * .5f, side, side}, true, cut.plane_hue,
        [this] { return rgb(cut.plane_color); }, [update](unsigned n, bool) { update(n); }));
    const auto value = rgb(cut.plane_color);
    Widget text{15610, Dlg, Kind::TextField, {x, b.y, w * .55f, stride - 3}, 0, hex(value)};
    text.accessible_name = tr("layers.hex");
    text.on_event = [this, update](auto& s, Id id, const ui::Event& e) {
        if (e.type != ui::Input::Change)
            return;
        auto input = std::string_view(s.get(id).text);
        if (input.starts_with("#"))
            input.remove_prefix(1);
        unsigned n{};
        auto [last, ec] = std::from_chars(input.data(), input.data() + input.size(), n, 16);
        if (ec == std::errc{} && last == input.data() + input.size() && input.size() == 6) {
            update(n, true);
        } else {
            s.set_text(15606, tr("layers.bad_hex"));
            s.set_enabled(15608, false);
            if (s.contains(15631))
                s.set_enabled(15631, false);
        }
    };
    put(std::move(text));
    const auto old = rgb(cut.original_color);
    Widget preview{15611, Dlg, Kind::Button, {x + w * .55f + 8, b.y, w * .45f - 8, stride - 3}};
    preview.plain = true;
    preview.tip = tr("layers.restore_ink");
    preview.paint = [this, old](auto& p, Box r) {
        const auto edge = ui::palette(scene().theme()).secondary;
        p.box({r.x, r.y, r.w * .5f - 1, r.h}, Color::rgb(old), 6, edge, 1, 1);
        p.box({r.x + r.w * .5f + 1, r.y, r.w * .5f - 1, r.h}, Color::rgb(rgb(cut.plane_color)), 6, edge, 1, 1);
    };
    preview.on_event = [this, old, update](auto&, Id, const auto& e) {
        if (e.type != ui::Input::Action)
            return;
        update(old);
        cut.plane_color = cut.original_color;
    };
    put(std::move(preview));
    for (unsigned i = 0; i < 3; ++i) {
        const auto channel = (value >> (16 - 8 * i)) & 255;
        const auto y = b.y + stride * (i + 1);
        label(15618 + i, Dlg, {x, y, 21, stride}, std::string(1, channels(ColorModel::RGB)[i].name), 13);
        slider(15612 + i, Dlg, {x + 19, y, w - 58, stride}, 0, 255, channel, [this, i, update](double value) {
            const auto shift = 16 - 8 * i;
            update((rgb(cut.plane_color) & ~(255u << shift)) | (unsigned(std::round(value)) << shift));
        });
        label(15615 + i, Dlg, {x + w - 37, y, 37, stride}, std::to_string(channel), 13, ui::Align::Right);
    }
    const auto y = b.y + 4 * stride;
    const float gap = (w - 2) / drawing_colors.size();
    auto chip = [this, update](Id id, Box r, unsigned c) {
        Widget swatch{id, Dlg, Kind::Button, r};
        swatch.plain = true;
        swatch.tip = swatch.accessible_name = hex(c);
        swatch.paint = [this, c](auto& p, Box r) {
            const auto theme = ui::palette(scene().theme());
            const auto selected = rgb(cut.plane_color) == c;
            p.box(r.inset(1), theme.background, 6, selected ? theme.accent : theme.edge, selected ? 2 : 1);
            p.box(r.inset(4), Color::rgb(c), 4, {}, 0, 1);
        };
        swatch.on_event = [update, c](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action)
                update(c);
        };
        put(std::move(swatch));
    };
    for (unsigned i = 0; i < drawing_colors.size(); ++i)
        chip(15621 + i, {x + gap * i, y, gap - 1, 28}, drawing_colors[i]);
    button(cut.page == CutPage::NewLayer || cut.page == CutPage::Layer ? 15648 : 15604, Dlg, {x, b.y + b.h - 28, w, 28},
           tr(cut.page == CutPage::LightTint ? "light.tintInk" : "layers.use_ink"), [this, update] {
               update(rgb(options.color));
               cut.plane_color = options.color;
           });
    if (!library)
        return;
    const auto& colors = preferences_.trace_colors;
    const auto bottom = b.y + b.h + 6;
    const auto bw = std::min(143.f, b.w * .34f);
    const auto page = cut.color_page = std::min(cut.color_page, colors.empty() ? 0 : (colors.size() - 1) / per_page);
    const auto saved = std::ranges::find(colors, value) != colors.end();
    const auto builtin = std::ranges::find(drawing_colors, value) != drawing_colors.end();
    button(
        15631, Dlg, {b.x, bottom, bw, 31}, tr(saved ? "layers.remove_color" : "layers.add_color"),
        [this] {
            auto prefs = preferences_;
            auto& custom = prefs.trace_colors;
            const auto color = rgb(cut.plane_color);
            if (std::ranges::find(drawing_colors, color) != drawing_colors.end())
                return;
            if (!std::erase(custom, color))
                custom.push_back(color);
            try {
                if (!opts.settings.empty()) {
                    if (settings_error)
                        throw std::runtime_error("layers.store_error");
                    prefs.save_colors(opts.settings);
                }
                preferences_.trace_colors = std::move(custom);
                const auto count = preferences_.trace_colors.size();
                cut.color_page = count ? (count - 1) / per_page : 0;
                rebuild = true;
            } catch (const std::exception&) {
                scene().set_text(15606, tr("layers.store_error"));
            }
        },
        false, !builtin, tr("layers.color_tip"));
    if (colors.empty()) {
        label(15632, Dlg, {b.x + bw + 12, bottom, b.w - bw - 12, 30}, tr("layers.color_tip"), 12);
        return;
    }
    const auto left = b.x + bw + 6;
    const auto pitch = (b.w - bw - 72) / per_page;
    icon(
        15632, Dlg, {left, bottom, 31, 31}, Glyph::Back, tr("layers.color_prev"),
        [this] {
            --cut.color_page;
            rebuild = true;
        },
        false, page > 0);
    icon(
        15633, Dlg, {b.x + b.w - 31, bottom, 31, 31}, Glyph::Forward, tr("layers.color_next"),
        [this] {
            ++cut.color_page;
            rebuild = true;
        },
        false, (page + 1) * per_page < colors.size());
    for (std::size_t i = 0; i < per_page && page * per_page + i < colors.size(); ++i)
        chip(15634 + i, {left + 32 + i * pitch, bottom, pitch - 1, 31}, colors[page * per_page + i]);
}
void App::color_wheel(Box b) {
    // A small wheel has no free corner for the favorite button. Move the
    // circle down until the button and the hue ring have separate targets.
    const float gap = b.w < 198 ? 31.f : 0.f;
    const float bottom = gap && !preferences_.liquid.favorites.empty() ? 32.f : 5.f;
    auto side = std::max(1.f, std::min(b.w - 8, b.h - gap - bottom - 2));
    put(hue_control(
        ColorTarget, PanelScroll, {(b.w - side) * .5f, 2 + gap, side, side}, true, hue, [this] { return rgb(options.color); },
        [this](unsigned n, bool remember) { set_color(n, remember); }, true));
    auto& favorites = preferences_.liquid.favorites;
    bool pinned = std::ranges::find(favorites, ink_colors[ink_index]) != favorites.end();
    const auto view = panels.building;
    icon(
        985, PanelScroll, {b.w - 32, 2, 30, 30}, pinned ? Glyph::Check : Glyph::Add,
        tr(pinned ? "liquid.remove_color" : "liquid.save_color"), [this] { toggle_favorite(); }, pinned, true, 17);
    if (!favorites.empty())
        icon(
            986, PanelScroll, {b.w - 32, b.h - 33, 30, 30}, Glyph::Swatches, tr("liquid.favorites"),
            [this, view] {
                if (scene().modal())
                    close_popup_panel();
                liquid.color_page = 1;
                show_ring(view, last_pointer.value_or(ui::Point{liquid.safe.w / 2, liquid.safe.h / 2}),
                          RingKind::Color);
            },
            false, true, 17);
}
void App::color_channels(Box b) {
    const Id view = panels.building;
    auto model = panels.layout.panels.at(view).model;
    const auto fields = channels(model);
    const auto current = color_values(model);
    const bool note = model == ColorModel::Lab || model == ColorModel::CMYK;
    const float height = std::clamp((b.h - (note ? 47 : 31)) / fields.size(), 23.f, 32.f);
    float w = std::max(b.w, 136.f);
    if (fields.size() * height + (note ? 47 : 31) > b.h)
        w -= 9;
    const auto length = height * fields.size();
    Widget choose{ColorMode, PanelScroll, Kind::Dropdown, {3, 3, 21, length - 2}};
    for (auto t : model_names)
        choose.items.emplace_back(t);
    choose.value = double(model);
    choose.plain = true;
    choose.tip = tr("channels.model_tip");
    choose.on_event = [this, view](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            pick_channel_model(view, ColorModel(unsigned(s.get(id).value)));
    };
    choose.paint = [this, model](ui::Painter& p, Box r) {
        auto c = ui::palette(scene().theme());
        p.box(r, c.elevated, 6, c.edge, .8f);
        p.vertical_text({r.x, r.y, r.w, r.h - 15}, model_names[unsigned(model)], c.ink, 11);
        float x = r.x + r.w / 2, y = r.y + r.h - 9;
        p.line({x - 3, y - 1.5f}, {x, y + 1.5f}, c.secondary, 1.4f);
        p.line({x, y + 1.5f}, {x + 3, y - 1.5f}, c.secondary, 1.4f);
    };
    put(choose);
    for (unsigned i = 0; i < fields.size(); ++i) {
        float y = 2 + height * i;
        auto info = fields[i];
        const auto base = channel_id(model, i);
        label(base + 8, PanelScroll, {26, y, 13, height}, std::string(1, info.name), 11, ui::Align::Center);
        Widget slider{base, PanelScroll, Kind::Slider, {39, y, std::max(20.f, w - 98), height}};
        slider.minimum = info.low;
        slider.maximum = info.high;
        slider.value = current[i];
        slider.plain = true;
        slider.on_event = [this, model, i](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Change || e.type == ui::Input::Up)
                set_channel(model, i, std::round(s.get(id).value),
                            e.type == ui::Input::Up || e.device == ui::Device::Keyboard);
        };
        slider.paint = [this, i, model, info](ui::Painter& p, Box r) {
            const auto c = ui::palette(scene().theme());
            const auto v = std::clamp((color_values(model)[i] - info.low) / (info.high - info.low), 0., 1.);
            const Box strip{r.x + 8, r.y + (r.h - 10) / 2, r.w - 16, 9};
            p.image(strip, channel_gradient(model, i));
            p.box(strip, {0, 0, 0, 0}, 0, c.edge, .65f);
            const float x = strip.x + float(v) * strip.w, y = strip.y + strip.h;
            p.line({x - 3, y + 4}, {x, y + 1}, c.ink, 1.3f);
            p.line({x, y + 1}, {x + 3, y + 4}, c.ink, 1.3f);
        };
        put(std::move(slider));
        Widget input{
            base + 4, PanelScroll, Kind::TextField, {w - 57, y + 1, 39, height - 2}, 0, channel_text(current[i])};
        input.radius = ui::design::radius.row;
        input.font_size = 10.5f;
        input.on_event = [this, model, i](auto& s, Id id, const auto& e) {
            if (!s.contains(id))
                return;
            if (e.type == ui::Input::KeyDown && e.key == ui::Key::Escape) {
                s.set_text(id, channel_text(color_values(model)[i]));
                s.focus(0);
                return;
            }
            if (e.type != ui::Input::Blur && !(e.type == ui::Input::KeyDown && e.key == ui::Key::Return))
                return;
            auto data = s.get(id).text;
            if (data == channel_text(color_values(model)[i]))
                return;
            int n{};
            auto [end, err] = std::from_chars(data.data(), data.data() + data.size(), n);
            if (err != std::errc{} || end != data.data() + data.size()) {
                s.set_text(id, channel_text(color_values(model)[i]));
                return;
            }
            set_channel(model, i, n, true);
        };
        put(std::move(input));
        for (int sign : {1, -1}) {
            Widget step{base + Id(sign == 1 ? 12 : 16),
                        PanelScroll,
                        Kind::Button,
                        {w - 18, sign == 1 ? y : y + height / 2, 17, height / 2}};
            step.tip = tr(sign > 0 ? "channels.stepup" : "channels.stepdown");
            step.plain = true;
            step.paint = [this, sign](ui::Painter& p, Box r) {
                float x = r.x + r.w / 2, y = r.y + r.h / 2;
                auto c = ui::palette(scene().theme()).secondary;
                p.line({x - 3, y + sign * 1.5f}, {x, y - sign * 1.5f}, c, 1.25f);
                p.line({x, y - sign * 1.5f}, {x + 3, y + sign * 1.5f}, c, 1.25f);
            };
            step.on_event = [this, i, model, sign](auto&, Id, const auto& e) {
                if (e.type == ui::Input::Action)
                    set_channel(model, i, std::round(color_values(model)[i]) + sign, true);
            };
            put(std::move(step));
        }
    }
    const float y = length + 5;
    const float chip = (w - 12) / 3;
    for (unsigned i = 0; i < 3; ++i) {
        Widget button{ColorInk + i, PanelScroll, Kind::Button, {5 + i * chip, y, chip - 3, 21}};
        button.plain = true;
        button.tip = tr(i == 0 ? "channels.main" : i == 1 ? "channels.sub" : "channels.clear");
        button.paint = [this, i](ui::Painter& p, Box r) {
            auto theme = ui::palette(scene().theme());
            const bool on = transparent_ink ? i == 2 : i == ink_index;
            auto inner = r.inset(3);
            if (i == 2) {
                auto clip = p.clipped(inner);
                for (int a = 0; a < 3; ++a)
                    for (int j = 0; j * 5 < inner.w; ++j)
                        clip.box({inner.x + j * 5, inner.y + a * 5, 5, 5},
                                 Color::rgb((a + j) % 2 ? 0xffffff : 0x9c9ea1));
            } else
                p.box(inner, Color::rgb(ink_colors[i]), 6, {}, 0, 1);
            p.box(r, Color::rgb(0, 0), 9, on ? theme.accent : theme.edge, on ? 2 : 1);
        };
        button.on_event = [this, i](auto&, auto, const auto& e) {
            if (e.type == ui::Input::Action)
                select_ink(i);
        };
        put(button);
    }
    if (note)
        label(830, PanelScroll, {6, y + 22, w - 10, 17},
              tr(model == ColorModel::Lab  ? "channels.lab"
                 : display.profiled_cmyk() ? "icc.profiled"
                                           : "channels.cmyk"),
              10);
    else if (b.h >= y + 39)
        label(829, PanelScroll, {7, y + 22, w - 13, 17}, hex(rgb(options.color)), 11, ui::Align::Center);
    scroll_panel(PanelScroll, y + (note ? 41 : 25));
}
void App::color_grid(Box b, bool history) {
    constexpr unsigned paints[] = {
        0x10151e, 0x242b35, 0x495262, 0x7a848f, 0xa7b1b8, 0xdbe2e8, 0xf4f1eb, 0xffffff, 0x812235, 0xb8374e, 0xe34c61,
        0xf87d83, 0xffb0b4, 0xfbd3d7, 0xffe6d8, 0xfdf5e9, 0x84401f, 0xc66438, 0xeb8450, 0xf3a365, 0xf9bf81, 0xf2cd98,
        0xffdcba, 0xffefe1, 0x775323, 0x99703a, 0xc49440, 0xedbe51, 0xffd76e, 0xfbe890, 0xffefbb, 0xfffadc, 0x1b4944,
        0x27645a, 0x367963, 0x41997d, 0x72b989, 0x95ceaa, 0xc1e1c9, 0xe2f5dc, 0x213a68, 0x34549f, 0x436fc7, 0x6293f0,
        0x7bb5f3, 0xa0ccfb, 0xc6e3ff, 0xe6f3ff, 0x34284c, 0x503c73, 0x66559d, 0x8970bf, 0xad94d5, 0xcfb3e3, 0xe4d2eb,
        0xf6ecff, 0x571f48, 0x8f3064, 0xbd4981, 0xe7639e, 0xf288b6, 0xfcaecc, 0xffd4dd, 0xffe7ee};
    std::vector<unsigned> saved;
    if (!history) {
        saved = preferences_.liquid.favorites;
        for (auto value : paints)
            if (std::ranges::find(saved, value) == saved.end())
                saved.push_back(value);
    }
    std::span<const unsigned> swatches = history ? recent_colors : saved;
    const float top = history ? 0 : 32;
    if (!history) {
        button(
            20830, PanelScroll, {6, 2, b.w - 12, 28}, tr("reference.replace"), [this] { open_replace(); }, false,
            project.active_id() && !motion && !gesture);
    }
    if (history && swatches.empty()) {
        label(834, PanelScroll, {9, 6, b.w - 18, 22}, tr("palettes.pick_a_color_to_begin"), 11);
        return;
    }
    const auto compact = panels.layout.panels.at(panels.building).compact;
    const int targets = std::max(1, int((b.w - 19) / (compact ? 18 : 23)));
    const int cols = history ? targets : std::min(compact ? 12 : 8, targets);
    const auto step = (b.w - 19) / cols;
    for (std::size_t i = 0; i < swatches.size(); ++i) {
        auto c = swatches[i];
        Widget w{dynamic_id++,
                 PanelScroll,
                 Kind::Button,
                 {8 + float(i % cols) * step, top + 5 + float(i / cols) * step, step - 1, step - 1}};
        w.plain = true;
        w.tip = hex(c);
        w.selected = c == rgb(options.color);
        w.on_event = [this, c](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action)
                set_color(c);
        };
        w.paint = [this, c](auto& p, Box r) {
            p.box(r.inset(rgb(options.color) == c ? 2.4f : 0), Color::rgb(c), 3, {}, 0, 1);
        };
        put(std::move(w));
    }
    scroll_panel(PanelScroll, top + 10 + std::ceil(float(swatches.size()) / cols) * step, step * 2);
}
}  // namespace retas::studio
