#include "app.hpp"
#include "rgb_hex.hpp"
#include "../media/preview_image.hpp"
#include <SDL3/SDL_video.h>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
using Box = ui::Rect;
using ui::Widget;
using ui::Kind;
using ui::Color;

unsigned fraction(float x) {
    return unsigned(std::lround(std::clamp(x, 0.f, 1.f) * 1000));
}
Box crop_area(Box whole, Box screen, const WorkspaceAppearance& style) {
    auto box = fit(whole, screen.w, screen.h);
    const float scale = 100.f / style.crop_zoom;
    box.w *= scale;
    box.h *= scale;
    box.x = whole.x + (whole.w - box.w) * style.crop_x / 1000.f;
    box.y = whole.y + (whole.h - box.h) * style.crop_y / 1000.f;
    return box;
}
}  // namespace
ui::Rect WorkspaceAppearance::placement(Box target, const ui::Image& image) const {
    const auto aspect = float(image.width) / image.height;
    const float zoom = crop_zoom / 100.f;
    const float w = std::max(target.w, target.h * aspect) * zoom, h = std::max(target.h, target.w / aspect) * zoom;
    return {target.x + (target.w - w) * crop_x / 1000.f, target.y + (target.h - h) * crop_y / 1000.f, w, h};
}
void App::canvas_orientation(std::optional<int> quarter) {
    if (appearance.lock_orientation && !quarter)
        return;
    if (!appearance.lock_orientation)
        orientation_start.reset();
    else if (!orientation_start)
        orientation_start = quarter;
    const int next = orientation_start ? (*quarter - *orientation_start + 4) % 4 : 0;
    if (next == orientation_turns)
        return;
    const int steps = (next - orientation_turns + 4) % 4;
    auto turn = [steps](ui::Point& p) {
        for (int i = 0; i < steps; ++i)
            p = {-p.y, p.x};
    };
    turn(pan);
    for (auto& [_, view] : documents)
        turn(view.pan);
    for (auto& [_, session] : parked)
        turn(session.pan);
    orientation_turns = next;
    rebuild = cursor_dirty = true;
    scene().invalidate();
}
void App::poll_display() {
    if (appearance.system_theme) {
        const auto theme = SDL_GetSystemTheme();
        const auto desired = theme == SDL_SYSTEM_THEME_LIGHT ? ui::Theme::Light : ui::Theme::Dark;
        if (theme != SDL_SYSTEM_THEME_UNKNOWN && scene().theme() != desired) {
            scene().set_theme(desired);
            rebuild = true;
        }
    }
    scene().set_glass_tint(preferences_.placement == GlassPlacement::Off
                               ? std::nullopt
                               : std::optional{appearance.glass_tint(scene().theme())});
#ifdef RETAS_MOBILE
    window->hold_rotation_frame(appearance.lock_orientation);
    if (appearance.lock_orientation || orientation_start) {
        // Quarter turns are measured in screen coordinates, clockwise.
        std::optional<int> q;
        switch (SDL_GetCurrentDisplayOrientation(SDL_GetPrimaryDisplay())) {
        case SDL_ORIENTATION_PORTRAIT:
            q = 0;
            break;
        case SDL_ORIENTATION_LANDSCAPE_FLIPPED:
            q = 1;
            break;
        case SDL_ORIENTATION_PORTRAIT_FLIPPED:
            q = 2;
            break;
        case SDL_ORIENTATION_LANDSCAPE:
            q = 3;
            break;
        default:
            break;
        }
        canvas_orientation(q);
    }
#endif
}
void App::poll_blur() {
    using namespace std::chrono_literals;
    if (background_blur.valid()) {
        if (background_blur.wait_for(0s) != std::future_status::ready)
            return;
        auto result = background_blur.get();
        if (result.original == wallpaper.image && result.radius == appearance.blur) {
            blurred = std::move(result);
            scene().invalidate();
        }
    }
    if (!wallpaper.image || !appearance.blur) {
        blurred = {};
        return;
    }
    if (blurred.original == wallpaper.image && blurred.radius == appearance.blur)
        return;
    background_blur =
        std::async(std::launch::async, [p = wallpaper.image, amount = appearance.blur, wake = window->waker()] {
            BlurImage result{p, {}, amount};
            try {
                result.result = media::blur_image(p, amount);
            } catch (const std::exception&) {
                result.result = p;
            }
            if (wake)
                wake();
            return result;
        });
}
void App::finish_backdrop(bool keep) {
    if (!backdrop_edit)
        return;
    if (keep && backdrop_edit->hex && !rgb_hex::parse_color(*backdrop_edit->hex)) {
        scene().focus(BackdropColor);
        message(tr("display.bad_color"));
        return;
    }
    if (!keep)
        appearance = backdrop_edit->before;
    backdrop_edit.reset();
    scene().invalidate();
    rebuild = true;
}
void App::edit_backdrop(Box v) {
    if (!wallpaper.image) {
        finish_backdrop(false);
        return;
    }
    const float w = std::min(760.f, v.w - 24), h = std::min(630.f, v.h - 24);
    Widget sheet{Dlg, 0, Kind::Modal, {(v.w - w) / 2, (v.h - h) / 2, w, h}, 20};
    sheet.radius = 16;
    auto close = [this] { finish_backdrop(false); };
    settings_modal(std::move(sheet), BackdropClose, close);
    label(dynamic_id++, Dlg, {18, 8, w - 75, 34}, tr("display.adjust"), 16);
    const float inner = w - 45, height = std::clamp(h - 329, 140.f, 315.f);
    put({BackdropPanel, Dlg, Kind::Group, {16, 47, w - 22, h - 109}});
    const auto side = inner * .37f;
    Widget whole{BackdropCrop, BackdropPanel, Kind::Canvas, {0, 0, side, height}};
    whole.accessible_name = tr("display.cropHint");
    whole.paint = [this, v](auto& p, Box b) {
        const auto colors = ui::palette(scene().theme());
        p.box(b, colors.background, 7);
        const auto image = fit(b.inset(5), wallpaper.image->width, wallpaper.image->height);
        const auto crop = crop_area(image, v, appearance);
        p.image(image, wallpaper.image);
        const auto dim = Color::rgb(0, .54f);
        p.box({image.x, image.y, image.w, crop.y - image.y}, dim);
        p.box({image.x, crop.y + crop.h, image.w, image.y + image.h - crop.y - crop.h}, dim);
        p.box({image.x, crop.y, crop.x - image.x, crop.h}, dim);
        p.box({crop.x + crop.w, crop.y, image.x + image.w - crop.x - crop.w, crop.h}, dim);
        p.box(crop, {0, 0, 0, 0}, 1, Color::rgb(0xffffff), 2);
        p.box(crop.inset(1), {0, 0, 0, 0}, 1, colors.accent, 1);
    };
    auto drag = [this, v](auto& scene, ui::Id id, const ui::Event& e) {
        using enum ui::Input;
        if (!backdrop_edit || !wallpaper.image)
            return;
        auto& state = *backdrop_edit;
        const auto area = scene.bounds(id).inset(5);
        const bool source = id == BackdropCrop;
        const auto image = source ? fit(area, wallpaper.image->width, wallpaper.image->height) : fit(area, v.w, v.h);
        const auto target = source ? crop_area(image, v, appearance) : appearance.placement(image, *wallpaper.image);
        if (e.type == Down) {
            scene.claim_drag();
            state.drag = e.position;
            state.start = {appearance.crop_x / 1000.f, appearance.crop_y / 1000.f};
            if (source && !target.contains(e.position)) {
                if (image.w > target.w)
                    state.start.x = (e.position.x - image.x - target.w * .5f) / (image.w - target.w);
                if (image.h > target.h)
                    state.start.y = (e.position.y - image.y - target.h * .5f) / (image.h - target.h);
            }
        }
        if (e.type == Wheel || e.type == Magnify) {
            const double factor = e.type == Wheel ? std::exp(e.wheel.y * .1) : e.wheel.y;
            appearance.crop_zoom = unsigned(std::lround(std::clamp(appearance.crop_zoom * factor, 100., 500.)));
            scene.set_value(BackdropZoom, appearance.crop_zoom);
            scene.invalidate();
        } else if (state.drag && (e.type == Move || e.type == Down || e.type == Up)) {
            if (std::abs(image.w - target.w) > .01f)
                appearance.crop_x = fraction(state.start.x + (e.position.x - state.drag->x) / (image.w - target.w));
            if (std::abs(image.h - target.h) > .01f)
                appearance.crop_y = fraction(state.start.y + (e.position.y - state.drag->y) / (image.h - target.h));
            scene.invalidate();
        }
        if (e.type == Up || e.type == Cancel || e.type == Blur)
            state.drag.reset();
    };
    whole.on_event = drag;
    put(std::move(whole));
    Widget preview{BackdropMain, BackdropPanel, Kind::Canvas, {side + 9, 0, inner - side - 9, height}};
    preview.accessible_name = tr("display.previewCrop");
    preview.paint = [this, v](auto& p, Box b) {
        p.box(b, ui::palette(scene().theme()).background, 7);
        paint_background(p, fit(b.inset(5), v.w, v.h));
    };
    preview.on_event = drag;
    put(std::move(preview));
    float y = height + 4;
    label(dynamic_id++, BackdropPanel, {1, y, inner, 24}, tr("display.cropHint"), 12);
    y += 29;
    auto adjust = [&](ui::Id id, const char* title, unsigned WorkspaceAppearance::* field, unsigned low,
                      unsigned high) {
        const float caption = std::min(132.f, inner * .33f);
        label(dynamic_id++, BackdropPanel, {0, y, caption, 30}, tr(title), 13);
        slider(id, BackdropPanel, {caption, y, inner - caption - 62, 30}, low, high, appearance.*field,
               [this, field](double value) {
                   appearance.*field = unsigned(std::lround(value));
                   scene().invalidate();
               });
        Widget value{dynamic_id++, BackdropPanel, Kind::Canvas, {inner - 60, y, 60, 30}};
        value.paint = [this, field](auto& p, Box b) {
            p.text(b, std::to_string(appearance.*field) + "%", ui::palette(scene().theme()).ink, 13, ui::Align::Right);
        };
        put(std::move(value));
        y += 35;
    };
    adjust(BackdropZoom, "display.zoomImage", &WorkspaceAppearance::crop_zoom, 100, 500);
    adjust(BackdropBlur, "display.blur", &WorkspaceAppearance::blur, 0, 100);
    adjust(BackdropTint, "display.tintOpacity", &WorkspaceAppearance::overlay_opacity, 0, 100);
    const float label_w = std::min(130.f, inner * .32f);
    label(dynamic_id++, BackdropPanel, {0, y, label_w, 32}, tr("display.tintColor"), 13);
    Widget hex{BackdropColor,
               BackdropPanel,
               Kind::TextField,
               {label_w, y, 105, 32},
               0,
               backdrop_edit->hex.value_or(rgb_hex::hex(appearance.overlay))};
    hex.on_event = [this](auto& scene, ui::Id id, const ui::Event& e) {
        if (e.type != ui::Input::Change || !backdrop_edit)
            return;
        backdrop_edit->hex = scene.get(id).text;
        auto value = rgb_hex::parse_color(*backdrop_edit->hex);
        if (value)
            appearance.overlay = *value;
        scene.set_text(BackdropError, value ? "" : tr("display.bad_color"));
        scene.invalidate();
    };
    put(std::move(hex));
    const std::array tones{0u, 0xffffffu, 0x26364bu, 0xfde5c7u, ink_colors[ink_index] & 0xffffffu};
    color_button(ColorPickOverlay, BackdropPanel, {label_w + 108, y, 32, 32}, appearance.overlay, false,
                 [this](unsigned c) {
                     if (!backdrop_edit)
                         return;
                     appearance.overlay = c;
                     backdrop_edit->hex.reset();
                     scene().invalidate();
                 });
    const float pitch = std::max(1.f, inner - label_w - 144) / tones.size();
    for (std::size_t i = 0; i < tones.size(); ++i) {
        Widget color{
            dynamic_id++, BackdropPanel, Kind::Button, {label_w + 144 + i * pitch, y, std::max(1.f, pitch - 2), 32}};
        color.tip = color.accessible_name = rgb_hex::hex(tones[i]);
        color.paint = [this, rgb = tones[i]](auto& p, Box b) {
            p.box(b.inset(3), Color::rgb(rgb), 5, ui::palette(scene().theme()).edge, 1);
        };
        color.on_event = [this, rgb = tones[i]](auto& scene, ui::Id, const ui::Event& e) {
            if (e.type != ui::Input::Action || !backdrop_edit)
                return;
            appearance.overlay = rgb;
            backdrop_edit->hex.reset();
            scene.set_text(BackdropColor, rgb_hex::hex(rgb));
            scene.set_text(BackdropError, "");
            scene.invalidate();
        };
        put(std::move(color));
    }
    label(BackdropError, BackdropPanel, {0, y + 33, inner, 22},
          backdrop_edit->hex && !rgb_hex::parse_color(*backdrop_edit->hex) ? tr("display.bad_color") : "", 12);
    scene().set_vertical_scroll(BackdropPanel, y + 57, 0, 38);
    const float third = std::min(132.f, (w - 42) / 3);
    button(BackdropReset, Dlg, {14, h - 48, third, 34}, tr("dialogs.reset"), [this] {
        appearance.crop_x = appearance.crop_y = 500;
        appearance.crop_zoom = 100;
        appearance.blur = appearance.overlay = appearance.overlay_opacity = 0;
        backdrop_edit->hex.reset();
        rebuild = true;
        scene().invalidate();
    });
    button(BackdropCancel, Dlg, {w - 21 - third * 2, h - 48, third, 34}, tr("dialogs.cancel"), close);
    button(
        BackdropAccept, Dlg, {w - 14 - third, h - 48, third, 34}, tr("dialogs.done"), [this] { finish_backdrop(true); },
        true);
}
}  // namespace retas::studio

namespace retas::studio {
float App::display_details(ui::Id body, float y, float width) {
    float col = std::min(142.f, width * .31f);
    for (unsigned i = 0; i < 2; ++i) {
        const auto id = DarkGlassRGB + i;
        label(dynamic_id++, body, {0, y, col, 32}, tr(i ? "glass.lightTint" : "glass.darkTint"), 13);
        ui::Widget rgb{id,
                       body,
                       ui::Kind::TextField,
                       {col, y, 90, 32},
                       0,
                       glass_edit[i].value_or(rgb_hex::hex(appearance.glass_rgb[i]))};
        rgb.accessible_name = tr(i ? "glass.lightTint" : "glass.darkTint");
        rgb.on_event = [this, i](auto& s, ui::Id id, const auto& e) {
            if (e.type != ui::Input::Change)
                return;
            glass_edit[i] = s.get(id).text;
            if (auto value = rgb_hex::parse_color(*glass_edit[i]))
                appearance.glass_rgb[i] = *value;
            const bool invalid =
                std::ranges::any_of(glass_edit, [](auto& field) { return field && !rgb_hex::parse_color(*field); });
            s.set_text(GlassError, tr(invalid ? "display.bad_color" : "glass.tintHint"));
            poll_display();
            s.invalidate();
        };
        put(std::move(rgb));
        color_button(ColorPickDark + i, body, {col + 94, y, 32, 32}, appearance.glass_rgb[i], false,
                     [this, i](unsigned value) {
                         appearance.glass_rgb[i] = value;
                         glass_edit[i].reset();
                         poll_display();
                         scene().invalidate();
                     });
        const auto max = std::max(8.f, width - col - 133);
        constexpr unsigned swatches[]{0xffffff, WorkspaceAppearance::light_material.rgb, 0xe3eeff, 0xffefd7,
                                      0x556985, WorkspaceAppearance::dark_material.rgb,  0};
        const auto pitch = std::min(38.f, max / 8);
        for (unsigned k = 0; k < 8; ++k) {
            const auto color = k < 7 ? swatches[k] : ink_colors[ink_index] & 0xffffffu;
            ui::Widget swatch{dynamic_id++, body, ui::Kind::Button, {col + 130 + k * pitch, y, pitch, 32}};
            swatch.accessible_name = swatch.tip = rgb_hex::hex(color);
            swatch.on_event = [this, i, color, id](auto& s, ui::Id, const auto& e) {
                if (e.type != ui::Input::Action)
                    return;
                appearance.glass_rgb[i] = color;
                glass_edit[i].reset();
                s.set_text(id, rgb_hex::hex(color));
                s.set_text(GlassError, tr("glass.tintHint"));
                poll_display();
                s.invalidate();
            };
            swatch.paint = [this, color, i](auto& p, ui::Rect r) {
                auto c = ui::palette(scene().theme());
                p.box(r.inset(2), ui::Color::rgb(color), 4, appearance.glass_rgb[i] == color ? c.accent : c.edge, 1.5f);
            };
            put(std::move(swatch));
        }
        y += 35;
        auto caption = i ? tr("glass.lightAlpha") : tr("glass.darkAlpha");
        label(dynamic_id++, body, {0, y, col, 31}, caption, 12);
        const auto number = dynamic_id++;
        slider(DarkGlassAlpha + i, body, {col, y, width - col - 62, 31}, 0, 100, appearance.glass_alpha[i],
               [this, i, number](double n) {
                   appearance.glass_alpha[i] = unsigned(std::lround(n));
                   scene().set_text(number, std::to_string(appearance.glass_alpha[i]) + "%");
                   poll_display();
                   scene().invalidate();
               });
        label(number, body, {width - 60, y, 60, 31}, std::to_string(appearance.glass_alpha[i]) + "%", 12,
              ui::Align::Right);
        y += 37;
    }
    label(GlassError, body, {0, y, width, 26}, tr("glass.tintHint"), 12);
    y += 34;
    label(dynamic_id++, body, {0, y, width, 30}, tr("display.thumbnailTitle"), 16);
    y += 36;
    auto preview = [&](ui::Id id, const char* title, unsigned WorkspaceAppearance::* size,
                       bool WorkspaceAppearance::* crop) {
        auto text = [this, title, size] { return tr(title) + "  " + std::to_string(appearance.*size) + "%"; };
        const float button_width = std::min(122.f, width * .29f);
        const auto info = dynamic_id++;
        label(info, body, {0, y, col, 30}, text(), 12);
        slider(id, body, {col, y, width - col - button_width - 8, 30}, 60, 240, appearance.*size,
               [this, size, info, text](double n) {
                   appearance.*size = unsigned(std::lround(n));
                   scene().set_text(info, text());
                   if (size == &WorkspaceAppearance::gallery_size)
                       for (auto& [_, view] : browsers)
                           view.tile = 0;
                   rebuild = true;
               });
        button(
            id + 1, body, {width - button_width, y, button_width, 30}, tr("display.contentOnly"),
            [this, crop] {
                appearance.*crop = !(appearance.*crop);
                rebuild = true;
            },
            appearance.*crop, true, tr("display.cropContentHint"));
        y += 36;
    };
    preview(FilmPreviewSize, "display.filmSize", &WorkspaceAppearance::film_size, &WorkspaceAppearance::crop_film);
    preview(LayerPreviewSize, "display.layerSize", &WorkspaceAppearance::layer_size, &WorkspaceAppearance::crop_layers);
    preview(TimelinePreviewSize, "dialogs.timeline", &WorkspaceAppearance::timeline_size,
            &WorkspaceAppearance::crop_timeline);
    preview(GalleryPreviewSize, "display.gallerySize", &WorkspaceAppearance::gallery_size,
            &WorkspaceAppearance::crop_gallery);
    label(dynamic_id++, body, {0, y, width, 25}, tr("browser.location"), 13);
    y += 26;
    const bool allowed = !opts.settings.empty() && !gallery.task.valid();
    auto place = gallery.library.available() ? utf8(gallery.library.root()) : tr("browser.chooseHome");
    button(BrowserHome, body, {0, y, width, 32}, place, [this] { pick_library_root(true); }, false, allowed, place);
    y += 37;
    auto half = (width - 6) * .5f;
    button(
        BrowserResetHome, body, {0, y, half, 32}, tr("browser.defaultHome"),
        [this] {
            if (!gallery.settings.empty())
                gallery.request({GalleryView::Location, 0, 0, gallery.settings});
        },
        false, allowed);
    button(
        dynamic_id++, body, {half + 6, y, half, 32}, tr("browser.switchHome"), [this] { pick_library_root(false); },
        false, allowed);
    y += 37;
    label(dynamic_id++, body, {0, y, width, 26}, tr("browser.homeHint"), 11);
    y += 29;
    return y + 5;
}
}  // namespace retas::studio
