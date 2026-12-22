#include "app.hpp"
#include "rgb_hex.hpp"
#include "../media/image.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/png.hpp"
#include <algorithm>
#include <cmath>
#include <random>

namespace retas::studio {
namespace {
using Tone = WorkspaceAppearance::Sheet;
using ui::Color;
using Box = ui::Rect;
constexpr std::string_view prefix = "STAR-Background-";

using rgb_hex::hex;
using rgb_hex::parse_color;
float luminance(Color c) {
    auto linear = [](float v) { return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); };
    return .2126f * linear(c.r) + .7152f * linear(c.g) + .0722f * linear(c.b);
}
Color mix(Color a, Color b, float fraction) {
    return {std::lerp(a.r, b.r, fraction), std::lerp(a.g, b.g, fraction), std::lerp(a.b, b.b, fraction)};
}
Color readable(Color paper, Color preferred) {
    const auto light = luminance(paper);
    const auto ink = Color::rgb(light > .179f ? 0 : 0xffffff);
    for (int i = 0; i < 10; ++i) {
        auto color = mix(preferred, ink, i * .1f);
        auto level = luminance(color);
        if ((std::max(light, level) + .05f) / (std::min(light, level) + .05f) >= 4.5f)
            return color;
    }
    return ink;
}
Bytes workspace_png(const ui::Image& image) {
    Raster raster(int(image.width), int(image.height));
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width;) {
            auto row = raster.writable_row8(x, y);
            const auto count = std::min(row.count, raster.width - x);
            auto src = image.rgba.data() + 4 * (std::size_t(y) * image.width + x);
            for (int i = 0; i < count; ++i, src += 4) {
                row.r[i] = src[0];
                row.g[i] = src[1];
                row.b[i] = src[2];
                row.a[i] = src[3];
            }
            x += count;
        }
    return encode_png(raster, {PngFilter::Sub});
}
}  // namespace

bool WorkspaceAppearance::managed_image(std::string_view name) {
    if (!name.starts_with(prefix) || !name.ends_with(".png") || name.size() > 64)
        return false;
    name.remove_prefix(prefix.size());
    name.remove_suffix(4);
    auto split = name.find('-');
    return split > 0 && split != name.npos && split + 1 < name.size() &&
           name.substr(0, split).find_first_not_of("0123456789") == name.npos &&
           name.substr(split + 1).find_first_not_of("0123456789") == name.npos;
}
void App::load_background(fs::path path, bool restoring) {
    if (path.empty() || background_job.valid())
        return;
    background_error.clear();
    auto wake = window->waker();
    background_job = std::async(std::launch::async, [file = std::move(path), restoring, wake] {
        try {
            if (restoring && !fs::is_regular_file(fs::symlink_status(file)))
                throw std::runtime_error("reference.missing");
            auto picture = media::thumbnail(file, 4096).picture;
            if (!picture || !picture->width || !picture->height || picture->width > 4096 || picture->height > 4096 ||
                picture->rgba.size() != std::size_t(picture->width) * picture->height * 4)
                throw std::runtime_error("reference.unsupported");
            BackgroundImage result{picture};
            if (!restoring) {
                // Keep a display-sized copy. Mobile file pickers can revoke
                // the original path as soon as this session ends.
                result.name = utf8(file.filename());
                result.png = workspace_png(*picture);
            }
            if (wake)
                wake();
            return result;
        } catch (...) {
            if (wake)
                wake();
            throw;
        }
    });
    rebuild = true;
}
void App::poll_background() {
    using namespace std::chrono_literals;
    if (!background_job.valid() || background_job.wait_for(0s) != std::future_status::ready)
        return;
    try {
        auto next = background_job.get();
        if (!next.png.empty()) {
            appearance.name = next.name;
            appearance.crop_x = appearance.crop_y = 500;
            appearance.crop_zoom = 100;
            appearance.background.clear();
        } else if (environment_edit && !environment_edit->wallpaper.image) {
            // Finishing the ordinary startup load is not an edit.
            environment_edit->wallpaper = next;
        }
        wallpaper = std::move(next);
        background_error.clear();
    } catch (const std::exception&) {
        background_error = tr("display.image_failed");
        message(background_error);
    }
    scene().invalidate();
    rebuild = true;
}
void App::paint_background(ui::Painter& p, Box b, float strength) const {
    p.box(b, ui::palette(window->scene().theme()).background);
    const auto& image = wallpaper.image;
    if (!image || !appearance.opacity || b.empty())
        return;
    auto picture = appearance.blur && image == blurred.original && blurred.result ? blurred.result : image;
    p.clipped(b).image(appearance.placement(b, *image), picture, strength * appearance.opacity / 100.f);
    if (appearance.overlay_opacity)
        p.box(b, Color::rgb(appearance.overlay, strength * appearance.overlay_opacity / 100.f));
}
App::BackgroundImage App::background_image(ui::Picture image, std::string name) {
    BackgroundImage result{image};
    if (image) {
        result.png = workspace_png(*image);
        result.name = std::move(name);
    }
    return result;
}
void App::publish_preferences(Preferences& next, const BackgroundImage& background) {
    const auto folder = fs::absolute(opts.settings).parent_path();
    fs::path created;
    if (!background.png.empty()) {
        std::random_device random;
        next.appearance.background =
            std::string(prefix) + std::to_string(random()) + "-" + std::to_string(random()) + ".png";
        fs::create_directories(folder);
        created = folder / path_of(next.appearance.background);
        storage_detail::write_new_checked(created, background.png, {});
    }
    // Install the new asset first. A failed settings write leaves the old
    // configuration and its background usable together.
    try {
        next.save(opts.settings);
    } catch (...) {
        std::error_code ec;
        if (!created.empty())
            fs::remove(created, ec);
        throw;
    }
}
void App::discard_background(const std::string& name) const {
    if (WorkspaceAppearance::managed_image(name)) {
        std::error_code ec;
        const auto file = fs::absolute(opts.settings).parent_path() / path_of(name);
        if (fs::is_regular_file(fs::symlink_status(file, ec)))
            fs::remove(file, ec);
    }
}
void App::save_display_preferences() {
    auto next = preferences_;
    next.held.erase(SettingsArea::Environment);
    next.appearance = appearance;
    publish_preferences(next, wallpaper);
    if (preferences_.appearance.background != next.appearance.background)
        discard_background(preferences_.appearance.background);
    preferences_.appearance = appearance = std::move(next.appearance);
    preferences_.held.erase(SettingsArea::Environment);
    Bytes{}.swap(wallpaper.png);
}
ui::Theme App::sheet_theme() const {
    switch (appearance.sheet) {
    case Tone::Light:
        return ui::Theme::Light;
    case Tone::Dark:
        return ui::Theme::Dark;
    case Tone::Custom:
        return luminance(Color::rgb(appearance.paper)) > .179f ? ui::Theme::Light : ui::Theme::Dark;
    default:
        return window->scene().theme();
    }
}
ui::Palette App::sheet_colors() const {
    const auto theme = sheet_theme();
    auto c = ui::palette(theme);
    if (appearance.sheet != Tone::Custom)
        return c;
    const auto color = Color::rgb(appearance.paper);
    const auto shade = Color::rgb(theme == ui::Theme::Light ? 0xffffff : 0);
    c.background = color;
    c.ink = readable(color, c.ink);
    c.accent = readable(color, c.accent);
    c.on_accent = readable(c.accent, c.on_accent);
    c.secondary = readable(color, mix(color, c.ink, .7f));
    c.edge = mix(color, c.ink, .27f);
    c.panel = mix(color, luminance(color) > .86f || luminance(color) < .035f ? c.ink : shade, .055f);
    c.elevated = mix(color, shade, .24f);
    c.hover = mix(color, c.accent, .17f);
    return c;
}
bool App::valid_paper_color(std::string_view text) {
    return parse_color(text).has_value();
}
bool App::valid_sheet_color() {
    for (std::size_t i = 0; i < glass_edit.size(); ++i)
        if (glass_edit[i] && !valid_paper_color(*glass_edit[i])) {
            if (scene().contains(DarkGlassRGB + i))
                scene().focus(DarkGlassRGB + i);
            message(tr("display.bad_color"));
            return false;
        }
    if (appearance.sheet != Tone::Custom || !paper_edit || valid_paper_color(*paper_edit))
        return true;
    if (scene().contains(SheetHex))
        scene().focus(SheetHex);
    message(tr("display.bad_color"));
    return false;
}
float App::workspace_appearance_controls(ui::Id body, float y, float width) {
    const bool loading = background_job.valid();
    const auto col = std::min(171.f, width * .4f);
    const auto field = width - col;
#ifdef RETAS_MOBILE
    button(
        LockOrientation, body, {0, y, width, 32}, tr("display.lockOrientation"),
        [this] {
            appearance.lock_orientation = !appearance.lock_orientation;
            poll_display();
            rebuild = true;
        },
        appearance.lock_orientation, true, tr("display.lockHint"));
    y += 38;
#endif
    label(dynamic_id++, body, {0, y, col - 4, 32}, tr("display.wallpaper"), 13);
    button(
        ChooseBackdrop, body, {col, y, field - 76, 32}, tr(loading ? "display.loading" : "display.choose"),
        [this] {
            if (dialog || background_job.valid())
                return;
            dialog = true;
            window->open_file([this](std::string file) {
                dialog = false;
                if (!file.empty())
                    load_background(fs::absolute(path_of(file)));
            });
        },
        false, !loading, appearance.name);
    icon(
        BackdropAdjust, body, {width - 71, y, 33, 32}, Glyph::Sliders, tr("display.adjust"),
        [this] {
            backdrop_edit.emplace(BackdropEdit{appearance});
            rebuild = true;
        },
        false, !loading && bool(wallpaper.image));
    icon(
        ClearBackdrop, body, {width - 33, y, 33, 32}, Glyph::Remove, tr("display.clear"),
        [this] {
            wallpaper = {};
            appearance.background.clear();
            appearance.name.clear();
            background_error.clear();
            scene().invalidate();
            rebuild = true;
        },
        false, !loading && (wallpaper.image || !appearance.background.empty() || !background_error.empty()));
    y += 38;
    const auto caption = [this] { return tr("display.opacity") + "  " + std::to_string(appearance.opacity) + "%"; };
    label(BackdropInfo, body, {0, y, col - 4, 30}, caption(), 12);
    slider(BackdropOpacity, body, {col, y, field, 30}, 0, 100, appearance.opacity, [this, caption](double value) {
        appearance.opacity = unsigned(std::lround(value));
        scene().set_text(BackdropInfo, caption());
        scene().invalidate();
    });
    if (!appearance.name.empty() || !background_error.empty()) {
        y += 32;
        ui::Widget info{dynamic_id++,      body, ui::Kind::Label,
                        {0, y, width, 20}, 0,    background_error.empty() ? appearance.name : background_error};
        info.tip = info.text;
        info.font_size = 11;
        put(std::move(info));
        y -= 10;
    }
    y += 36;
    label(dynamic_id++, body, {0, y, col - 4, 32}, tr("display.sheet"), 13);
    dropdown(SheetTone, body, {col, y, field, 32},
             {tr("display.follow"), tr("display.light"), tr("display.dark"), tr("display.custom")},
             std::size_t(appearance.sheet), [this](std::size_t i) {
                 appearance.sheet = Tone(i);
                 paper_edit.reset();
                 rebuild = true;
             });
    y += 38;
    if (appearance.sheet != Tone::Custom)
        return y;
    // The swatch, hex field and three component sliders edit the same RGB
    // value. None of these controls changes the active drawing ink.
    auto update = [this](unsigned rgb, bool from_field) {
        appearance.paper = rgb;
        if (!from_field) {
            paper_edit.reset();
            scene().set_text(SheetHex, hex(rgb));
        }
        for (unsigned i = 0; i < 3; ++i)
            scene().set_value(SheetRed + i, (rgb >> (16 - 8 * i)) & 255);
        scene().set_text(SheetColorError, "");
        scene().invalidate();
    };
    color_button(ColorPickSheet, body, {std::max(0.f, col - 38), y, 33, 32}, appearance.paper, false,
                 [update](unsigned value) { update(value, false); });
    ui::Widget preview{SheetPaperPreview, body, ui::Kind::Canvas, {0, y, std::max(1.f, col - 42), 32}};
    preview.paint = [this](auto& p, Box r) {
        auto c = sheet_colors();
        p.box(r, c.background, 5, c.edge, 1);
        p.box({r.x + r.w * .5f, r.y + 2, 1, r.h - 4}, c.edge);
        p.text({r.x, r.y, r.w * .5f, r.h}, "A", c.ink, 13, ui::Align::Center);
        p.text({r.x + r.w * .5f, r.y, r.w * .5f, r.h}, "12", c.accent, 13, ui::Align::Center);
    };
    put(std::move(preview));
    const float swatch = std::min(78.f, field * .33f);
    ui::Widget entry{SheetHex,
                     body,
                     ui::Kind::TextField,
                     {col, y, field - swatch - 5, 32},
                     0,
                     paper_edit.value_or(hex(appearance.paper))};
    entry.accessible_name = tr("display.hex");
    entry.on_event = [this, update](auto& s, auto id, const auto& e) {
        if (e.type != ui::Input::Change)
            return;
        paper_edit = s.get(id).text;
        if (auto value = parse_color(*paper_edit))
            update(*value, true);
        else
            s.set_text(SheetColorError, tr("display.bad_color"));
    };
    put(std::move(entry));
    const std::array<unsigned, 9> presets{appearance.paper, 0xffffff, 0xfff8e8,
                                          0xe3f0ff,         0xe1f4e7, 0xf8e4eb,
                                          0x252932,         0x0e182c, ink_colors[ink_index] & 0xffffffu};
    ui::Widget swatches{SheetSwatches, body, ui::Kind::Dropdown, {width - swatch, y, swatch, 32}};
    swatches.swatch_only = true;
    swatches.accessible_name = tr("display.sheet");
    for (auto value : presets) {
        swatches.items.push_back(hex(value));
        swatches.swatches.push_back(Color::rgb(value));
    }
    swatches.items.back() = tr("layers.currentInk");
    swatches.on_event = [presets, update](auto& s, auto id, const auto& e) {
        if (e.type == ui::Input::Change)
            update(presets.at(std::size_t(s.get(id).value)), false);
    };
    put(std::move(swatches));
    y += 37;
    const bool stacked = width < 360;
    const auto span = stacked ? width : width / 3;
    for (unsigned i = 0; i < 3; ++i) {
        const float x = stacked ? 0.f : i * span;
        const auto shift = 16 - 8 * i;
        label(dynamic_id++, body, {x, y, 20, 29}, std::string(1, "RGB"[i]), 12);
        slider(SheetRed + i, body, {x + 19, y, span - 26, 29}, 0, 255, (appearance.paper >> shift) & 255,
               [this, update, shift](double value) {
                   update((appearance.paper & ~(255u << shift)) | (unsigned(std::lround(value)) << shift), false);
               });
        if (stacked)
            y += 32;
    }
    if (!stacked)
        y += 32;
    label(SheetColorError, body, {0, y, width, 22},
          paper_edit && !parse_color(*paper_edit) ? tr("display.bad_color") : "", 12);
    return y + 25;
}
}  // namespace retas::studio
