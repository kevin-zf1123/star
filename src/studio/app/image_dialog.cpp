#include "app.hpp"
#include "image_export.hpp"
#include "../project/cut_io.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using Box = ui::Rect;
using still::Format;

constexpr Id Body = 84201;
std::string suggested_name(std::string name, Format format) {
    auto base = path_of(name).stem();
    if (base.empty())
        base = "STAR";
    return utf8(base) + std::string(still::suffix(format));
}
fs::path image_target(fs::path file, Format format) {
    if (!file.has_extension())
        file.replace_extension(still::suffix(format));
    auto ext = utf8(file.extension());
    for (auto& c : ext)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    if (ext != still::suffix(format) && !(format == Format::Jpeg && ext == ".jpeg") &&
        !(format == Format::Tiff && ext == ".tif"))
        throw std::invalid_argument("export.mismatch");
    return file;
}
int number(const std::string& text) {
    if (text.empty())
        return 0;
    int value{};
    auto [at, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || at != text.data() + text.size() || value < 0)
        throw std::invalid_argument("export.dimensions");
    return value;
}
double decimal(std::string text, double fallback) {
    if (text.empty())
        return fallback;
    std::replace(text.begin(), text.end(), ',', '.');
    char* end = nullptr;
    auto x = std::strtod(text.c_str(), &end);
    if (end != text.data() + text.size() || !std::isfinite(x) || x <= 0)
        throw std::invalid_argument("export.dimensions");
    return x;
}
struct Rendered {
    int width{}, height{};
};
}  // namespace

struct App::ImageExport {
    std::shared_ptr<const still::Source> source;
    still::Options options;
    std::array<std::string, 8> values{"", "", "", "", "100", "", "", ""};
    std::string filename, error, details;
    fs::path directory;
    std::uint64_t serial{}, generation{1}, launched{};
    bool preview{true}, pixels{}, pending{true};
    ui::Picture picture;
    std::shared_ptr<Rendered> rendering;
    std::stop_source cancel;
    void changed() {
        cancel.request_stop();
        ++generation;
        pending = preview;
        error.clear();
        if (!preview) {
            picture.reset();
            details.clear();
        }
    }
    still::Options read() const {
        auto current = options;
        for (unsigned i = 0; i < 4; ++i)
            current.crop[i] = number(values[i]);
        current.dpi = decimal(values[7], 0.);
        if (pixels) {
            current.width = number(values[5]);
            current.height = number(values[6]);
        } else
            current.scale = decimal(values[4], 100.);
        return current;
    }
};
void App::export_action(std::string_view name) {
    if (home.visible || dialog || opening.valid() || exporting.valid() || gesture || image_export)
        return;
    close_popup_panel();
    using media::MovieFormat;
    if (name == "series")
        return open_finish();
    if (name == "video")
        return open_movie(false, false,
                          media::animation(preferences_.video_export.format) ? MovieFormat::Mp4
                                                                             : preferences_.video_export.format);
    if (name == "gif" || name == "apng" || name == "webp")
        return open_movie(false, false,
                          name == "gif"    ? MovieFormat::Gif
                          : name == "apng" ? MovieFormat::APng
                                           : MovieFormat::WebP);
    if (name == "project")
        return cut_page(CutPage::Export);
    if (name == "clip")
        return cut_page(CutPage::ClipExport);
    if (name.starts_with("timing/"))
        return export_timeline(name.substr(7));
    if (name == "toonz")
        return export_timeline(name);
    if (name == "psd" || name == "dga")
        return export_interchange(name);
    if (name != "jpg" && name != "tiff" && name != "png" && name != "tga" && name != "still")
        return;
    if (motion)
        leave_motion();
    try {
        auto state = std::make_shared<ImageExport>();
        state->source = std::make_shared<still::Source>(still::Source::capture(project));
        state->serial = project_serial;
        state->options.format = name == "jpg"    ? Format::Jpeg
                                : name == "tiff" ? Format::Tiff
                                : name == "tga"  ? Format::Tga
                                                 : Format::Png;
        state->options.binary = name == "tga";
        state->filename = suggested_name(project.active().name, state->options.format);
        auto dpi = state->source->drawing.base.dpi;
        if (dpi > 0)
            state->values[7] = std::to_string(int(std::lround(dpi)));
        playing = false;
        image_export = state;
        rebuild = true;
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::poll_image_export() {
    using namespace std::chrono_literals;
    auto state = image_export;
    if (image_preview_work.valid()) {
        if (image_preview_work.wait_for(0ms) != std::future_status::ready)
            return;
        const bool fresh = state && state->rendering && state->launched == state->generation;
        try {
            auto image = image_preview_work.get();
            if (fresh) {
                state->picture = std::move(image);
                state->details =
                    std::to_string(state->rendering->width) + " × " + std::to_string(state->rendering->height) + " px";
            }
        } catch (const std::exception& e) {
            if (fresh) {
                state->error = tr(e.what());
                state->picture.reset();
                state->details.clear();
            }
        }
        if (state)
            state->rendering.reset();
        rebuild = true;
    }
    if (!state || !state->pending || !state->preview)
        return;
    state->pending = false;
    try {
        auto options = state->read();
        state->cancel = std::stop_source{};
        state->launched = state->generation;
        state->rendering = std::make_shared<Rendered>();
        image_preview_work = std::async(std::launch::async,
                                        [source = state->source, options, info = state->rendering,
                                         stop = state->cancel.get_token(), wake = window->waker()]() -> ui::Picture {
                                            try {
                                                auto out = still::process(*source, options, stop);
                                                info->width = out.width;
                                                info->height = out.height;
                                                const auto ratio = std::min(1., 840. / std::max(out.width, out.height));
                                                int w = std::max(1, int(std::lround(out.width * ratio))),
                                                    h = std::max(1, int(std::lround(out.height * ratio)));
                                                auto image = std::make_shared<ui::Image>(w, h);
                                                auto rgba = ratio == 1
                                                                ? std::move(out.rgba)
                                                                : media::resize_rgba(out.rgba, out.width, out.height, w,
                                                                                     h, media::ScaleFilter::Area, stop);
                                                std::copy(rgba.begin(), rgba.end(), image->rgba.begin());
                                                if (wake)
                                                    wake();
                                                return image;
                                            } catch (...) {
                                                if (wake)
                                                    wake();
                                                throw;
                                            }
                                        });
    } catch (const std::exception& e) {
        state->error = tr(e.what());
        state->rendering.reset();
        state->picture.reset();
        state->details.clear();
        rebuild = true;
    }
}
void App::publish_image() {
    auto state = image_export;
    if (!state || state->serial != project_serial || dialog || exporting.valid())
        return;
    try {
        auto options = state->read();
        auto filename = image_target(cut_io::component(state->filename), options.format);
        auto submit = [this, state, options](std::string file) {
            dialog = false;
            if (state != image_export || state->serial != project_serial || file.empty())
                return;
            try {
                auto target = image_target(path_of(file), options.format);
                state->cancel.request_stop();
                exporting =
                    std::async(std::launch::async, [target, source = state->source, options, wake = window->waker()] {
                        try {
                            still::write(target, *source, options);
                        } catch (...) {
                            if (wake)
                                wake();
                            throw;
                        }
                        if (wake)
                            wake();
                    });
                image_export.reset();
                message(tr("export.write") + " · " + utf8(target.filename()), false);
            } catch (const std::exception& e) {
                state->error = tr(e.what());
            }
            rebuild = true;
        };
        if (!state->directory.empty())
            submit(utf8(state->directory / filename));
        else {
            dialog = true;
            window->save_file(utf8(filename), std::move(submit));
        }
    } catch (const std::exception& e) {
        dialog = false;
        state->error = tr(e.what());
        rebuild = true;
    }
}

void App::image_export_panel(Box screen) {
    auto state = image_export;
    auto& d = *state;
    still::Options& o = d.options;
    const float w = std::min(858.f, screen.w - 20), h = std::min(751.f, screen.h - 20);
    const bool wide = w >= 705;
    const float preview_w = wide ? std::min(335.f, w * .386f) : 0.f;
    auto close = [this, state] {
        if (!dialog) {
            state->cancel.request_stop();
            image_export.reset();
            rebuild = true;
        }
    };
    Widget sheet{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, (screen.h - h) / 2, w, h}, 32};
    sheet.radius = 18;
    sheet.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(sheet), 84200, close, {w - 46, 9, 31, 31});
    label(84202, Dlg, {19, 10, w - 78, 31}, tr("export.title"), 18);
    float scroll = scene().contains(Body) ? scene().scroll_y(Body) : 0;
    put({Body, Dlg, Kind::Group, {14, 50, w - 23 - preview_w, h - 118}});
    const float inner = w - 37 - preview_w;
    const float left = std::min(125.f, inner * .35f);
    const float field = inner - left;
    float y = 1;
    auto changed = [this, state] {
        state->changed();
        rebuild = true;
    };
    auto toggle = [&, this](Id id, Id parent, Box box, const char* name, bool& value) {
        glass_toggle(id, parent, box, tr(name), value, [p = &value, changed] {
            *p = !*p;
            changed();
        });
    };
    auto preview_body = wide ? Dlg : Body;
    auto preview_x = wide ? w - preview_w + 2 : 0;
    auto preview_y = wide ? 50.f : 0.f;
    auto preview_width = wide ? preview_w - 18 : inner;
    toggle(84203, preview_body, {preview_x, preview_y, preview_width, 30}, "export.preview", d.preview);
    if (d.preview) {
        const float height = wide ? std::min(h - 240, 400.f) : 165.f;
        Widget preview{84204, preview_body, Kind::Canvas, {preview_x, preview_y + 37, preview_width, height}};
        preview.paint = [this, state](auto& p, Box b) {
            auto colors = ui::palette(scene().theme());
            p.control(b, colors.elevated, 11);
            auto image = state->picture;
            if (!image)
                return;
            auto r = b.inset(6);
            const auto scale = std::min(r.w / image->width, r.h / image->height);
            const auto width = scale * image->width, height = scale * image->height;
            Box rect{b.x + (b.w - width) * .5f, b.y + (b.h - height) * .5f, width, height};
            p.box(rect, ui::Color::rgb(0xd4d4d4));
            for (float j = 0; j < height; j += 12)
                for (float i = 0; i < width; i += 12)
                    if ((int(i / 12) + int(j / 12)) % 2)
                        p.box({rect.x + i, rect.y + j, std::min(12.f, width - i), std::min(12.f, height - j)},
                              ui::Color::rgb(0xf2f2f2));
            p.image(rect, image);
        };
        put(std::move(preview));
        label(84205, preview_body, {preview_x, preview_y + height + 42, preview_width, 26},
              (d.pending || d.rendering ? "…  " : "") + d.details, 13, ui::Align::Center);
        if (!wide)
            y = height + 75;
    } else if (!wide)
        y = 37;
    auto caption = [&](const char* title) { label(dynamic_id++, Body, {1, y, left - 8, 31}, tr(title), 13); };
    auto row = [&]() {
        Box value{left, y, field, 31};
        y += 39;
        return value;
    };
    auto edit = [&](Id id, Box box, std::string& input, const char* tip, bool update = true) {
        Widget e{id, Body, Kind::TextField, box, 0, input};
        e.tip = e.accessible_name = tr(tip);
        e.on_event = [changed, dst = &input, update](auto& scene, Id id, const ui::Event& e) {
            if (e.type != ui::Input::Change)
                return;
            *dst = scene.get(id).text;
            if (update)
                changed();
        };
        put(std::move(e));
    };
    auto adjust = [&](Id id, const char* name, unsigned& current, int lo, int hi) {
        caption(name);
        auto box = row();
        box.w -= 55;
        slider(id, Body, box, lo, hi, current, [changed, dst = &current](double value) {
            *dst = unsigned(std::lround(value));
            changed();
        });
        label(id + 1, Body, {inner - 52, box.y, 51, 31}, std::to_string(current), 13, ui::Align::Right);
    };
    caption("export.format");
    dropdown(84206, Body, row(), {"PNG", "JPEG", "TIFF", "TGA", "BMP", "WebP", "SGI", "PIC"}, unsigned(o.format),
             [state, changed](auto n) {
                 auto& o = state->options;
                 o.format = Format(n);
                 state->filename = suggested_name(state->filename, o.format);
                 changed();
             });
    caption("export.file");
    edit(84207, row(), d.filename, "export.file", false);
    caption("export.folder");
    auto folder = row();
    folder.w -= 38;
    button(
        84208, Body, folder, d.directory.empty() ? tr("movie.ask") : utf8(d.directory),
        [this, state] {
            if (dialog)
                return;
            dialog = true;
            window->open_folder([this, state](std::string name) {
                dialog = false;
                if (!name.empty() && image_export == state) {
                    state->directory = path_of(name);
                    state->error.clear();
                }
                rebuild = true;
            });
        },
        false, true, tr("export.pick"));
    icon(84209, Body, {inner - 32, folder.y, 32, 31}, Glyph::Reset, tr("movie.ask"), [state, this] {
        state->directory.clear();
        rebuild = true;
    });
    if (o.format == Format::Jpeg || o.format == Format::WebP) {
        adjust(84210, "export.quality", o.quality, 1, 100);
        if (o.format == Format::WebP)
            toggle(84212, Body, row(), "export.lossless", o.lossless);
    } else if (o.format == Format::Png || o.format == Format::Tiff)
        adjust(84213, "export.compression", o.compression, 0, 9);
    else if (o.format == Format::Tga)
        toggle(84215, Body, row(), "export.rle", o.rle);
    caption("export.scope");
    dropdown(84216, Body, row(),
             {tr("export.canvas"), tr("export.selection"), tr("export.content"), tr("export.layer"), tr("export.base"),
              tr("export.drawing"), tr("export.action")},
             unsigned(o.area), [state, changed](auto n) {
                 state->options.area = still::Region(n);
                 changed();
             });
    caption("export.crop");
    auto crop = row();
    const auto cw = (crop.w + 4) / 4;
    for (unsigned i = 0; i < 4; ++i) {
        auto name = std::array{"export.left", "export.top", "export.right", "export.bottom"}[i];
        auto x = crop.x + cw * i;
        label(dynamic_id++, Body, {x, crop.y, cw * .27f, 31}, tr(name), 11);
        edit(84217 + i, {x + cw * .27f, crop.y, cw * .73f - 4, 31}, d.values[i], name);
    }
    auto pair = [&](Id id, const char* a, bool& x, const char* b, bool& z) {
        auto width = (inner - 12) / 2;
        toggle(id, Body, {0, y, width, 31}, a, x);
        toggle(id + 1, Body, {width + 12, y, width, 31}, b, z);
        y += 39;
    };
    pair(84221, "export.draft", o.draft, "export.text", o.lettering);
    pair(84223, "export.frame", o.frame, "export.shadow", o.shadow);
    if (o.format == Format::Tga) {
        toggle(84225, Body, {0, y, inner, 31}, "export.binary", o.binary);
        y += 39;
        if (o.binary) {
            adjust(84226, "export.vector", o.vector_level, 1, 100);
            adjust(84228, "export.raster", o.raster_level, 1, 100);
            toggle(84230, Body, row(), "export.join", o.join);
        }
    }
    caption("export.color");
    dropdown(84231, Body, row(), {"RGB", tr("export.gray"), tr("export.mono")}, unsigned(o.color),
             [state, changed](auto n) {
                 state->options.color = still::Color(n);
                 changed();
             });
    if (o.color == still::Color::Mono)
        adjust(84232, "export.mono", o.threshold, 1, 255);
    caption("export.icc");
    std::vector<std::string> spaces{tr("export.source"), "sRGB"};
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    spaces.insert(spaces.end(), {"Display P3", "Adobe RGB", "Rec. 709", "Rec. 2020"});
#endif
    dropdown(84234, Body, row(), std::move(spaces), o.profile, [state, changed](auto n) {
        state->options.profile = unsigned(n);
        changed();
    });
    const bool icc =
        o.format == Format::Png || o.format == Format::Jpeg || o.format == Format::Tiff || o.format == Format::WebP;
    const bool alpha = o.format != Format::Jpeg && o.format != Format::Pic;
    if (icc && alpha)
        pair(84235, "export.embed", o.embed, "export.alpha", o.alpha);
    else if (icc)
        toggle(84235, Body, row(), "export.embed", o.embed);
    else if (alpha)
        toggle(84236, Body, row(), "export.alpha", o.alpha);
    caption("export.size");
    dropdown(84237, Body, row(), {tr("export.zoom"), tr("export.dots")}, d.pixels ? 1 : 0, [state, changed](auto n) {
        state->pixels = n != 0;
        changed();
    });
    if (d.pixels) {
        caption("export.size");
        auto rect = row();
        const auto half = (rect.w - 28) / 2;
        edit(84238, {rect.x, rect.y, half, 31}, d.values[5], "export.width");
        label(dynamic_id++, Body, {rect.x + half, rect.y, 28, 31}, "×", 13, ui::Align::Center);
        edit(84239, {rect.x + half + 28, rect.y, half, 31}, d.values[6], "export.height");
    } else {
        caption("export.zoom");
        edit(84240, row(), d.values[4], "export.zoom");
    }
    caption("export.dpi");
    edit(84241, row(), d.values[7], "export.dpi");
    caption("export.scaleMode");
    dropdown(
        84242, Body, row(),
        {tr("export.nearest"), tr("export.linear"), tr("export.cubic"), tr("export.area"), "Lanczos 3", "Mitchell"},
        unsigned(o.sampler), [state, changed](auto n) {
            state->options.sampler = media::ScaleFilter(n);
            changed();
        });
    scene().set_vertical_scroll(Body, y + 4, scroll, 32);
    label(84243, Dlg, {15, h - 56, std::max(0.f, w - 253), 34}, d.error, 12);
    button(84244, Dlg, {w - 233, h - 56, 95, 35}, tr("dialogs.cancel"), close);
    button(
        84245, Dlg, {w - 128, h - 56, 111, 35}, tr("export.write"), [this] { publish_image(); }, true,
        !dialog && !exporting.valid());
}
}  // namespace retas::studio
