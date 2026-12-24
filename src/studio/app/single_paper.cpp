#include "app.hpp"
#include "rgb_hex.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Rect;
using ui::Widget;
constexpr Id presets = 30300, preset_name = 30301, size_menu = 30302, unit_menu = 30303, preview = 30304;
constexpr Id paper_hex = 30305, dpi_menu = 30306, expression_menu = 30307;
constexpr Id add_preset = 30308, delete_preset = 30309, import_presets = 30310, export_preset = 30311;
constexpr Id swap_size = 30312, show_paper = 30313, template_menu = 30314, profile_menu = 30315;
constexpr Id rgb_start = 30320, swatch_start = 30330;
constexpr int unit_codes[]{0, 1, 2, 3, 5};
constexpr int resolutions[]{72, 144, 300, 350, 600, 1200};
struct Size {
    const char* name;
    unsigned w, h;
    bool mm{};
    std::string title() const {
        auto n = std::string_view(name).starts_with("paper.") ? tr(name) : std::string(name);
        return n + "  " + std::to_string(w) + " × " + std::to_string(h) + (mm ? " mm" : " px");
    }
};
constexpr Size screens[]{{"paper.square", 1000, 1000},
                         {"SVGA", 800, 600},
                         {"XGA", 1024, 768},
                         {"WXGA+", 1440, 900},
                         {"SXGA", 1280, 1024},
                         {"WSXGA+", 1680, 1050},
                         {"UXGA", 1600, 1200},
                         {"FHD", 1920, 1080},
                         {"WUXGA", 1920, 1200},
                         {"4K", 3840, 2160},
                         {"paper.postcard", 100, 148, true},
                         {"paper.stamp", 370, 320},
                         {"paper.animation_stamp", 320, 270},
                         {"paper.animation_stamp2", 640, 540}};
constexpr Size sheets[]{{"B4", 257, 364, true},
                        {"B5", 182, 257, true},
                        {"B6", 128, 182, true},
                        {"A4", 210, 297, true},
                        {"A5", 148, 210, true},
                        {"A6", 105, 148, true},
                        {"paper.b5_square", 182, 182, true},
                        {"paper.a5_square", 148, 148, true},
                        {"paper.postcard", 100, 148, true},
                        {"A3", 297, 420, true}};
double per_inch(int unit, double dpi) {
    switch (unit) {
    case 0:
        return dpi;
    case 1:
        return 2.54;
    case 2:
        return 25.4;
    case 3:
        return 1;
    case 5:
        return 72;
    default:
        throw std::invalid_argument("paper.positive");
    }
}
void change_unit(PaperPreset& preset, int unit) {
    if (!unit) {
        const auto page = preset.spec();
        preset.width = page.width;
        preset.height = page.height;
        preset.unit = 0;
        return;
    }
    const auto factor = per_inch(unit, preset.dpi) / per_inch(preset.unit, preset.dpi);
    preset.width *= factor;
    preset.height *= factor;
    preset.unit = unit;
}
void paint_preview(ui::Painter& painter, Rect b, const ui::Palette& colors, const CutWindow& cut) {
    painter.box(b, colors.background, 10, colors.edge, 1);
    CutSpec page;
    try {
        page = cut.single_preset().spec();
    } catch (const std::exception&) {
        painter.text(b.inset(4), "—", colors.secondary, 14, ui::Align::Center);
        return;
    }
    auto area = b.inset(9);
    area.h -= 21;
    auto sheet = fit(area, static_cast<float>(page.width), static_cast<float>(page.height));
    if (page.paper.rgb) {
        painter.box(sheet, ui::Color::rgb(*page.paper.rgb), 0, colors.edge, 1);
    } else {
        auto clip = painter.clipped(sheet);
        for (int y = 0; y * 8 < sheet.h; ++y)
            for (int x = 0; x * 8 < sheet.w; ++x)
                clip.box({sheet.x + x * 8, sheet.y + y * 8, 8, 8}, ui::Color::rgb((x + y) & 1 ? 0xcccccc : 0xf3f3f3));
    }
    const auto pixels = std::to_string(page.width) + " × " + std::to_string(page.height);
    painter.text({b.x + 2, b.y + b.h - 25, b.w - 4, 22}, pixels + (b.w > 115 ? " px" : ""), colors.ink,
                 b.w < 106 ? 10 : 12, ui::Align::Center);
}
}  // namespace

void App::single_paper_controls(Id body, float w) {
    auto& form = cut.paper;
    const auto caption = std::min(98.f, w * .21f);
    const bool slim = w < 425;
    auto change = [this](bool size) {
        auto& form = cut.paper;
        form.preset = 0;
        form.remove_pending = false;
        if (size)
            form.standard = 0;
        if (scene().contains(presets))
            scene().set_value(presets, 0);
        if (size && scene().contains(size_menu))
            scene().set_value(size_menu, 0);
        if (scene().contains(preview))
            scene().invalidate(preview);
        cut.error.clear();
        if (scene().contains(15905))
            scene().set_text(15905, {});
    };
    auto run = [this](auto fn) {
        try {
            fn();
        } catch (const std::exception& e) {
            cut.error = tr(e.what());
            message(cut.error);
        }
        rebuild = true;
    };
    auto edit = [this, body](Id id, Rect r, const std::string& value, std::string title, auto update,
                             bool enabled = true) {
        Widget input{id, body, Kind::TextField, r, 0, value};
        input.accessible_name = std::move(title);
        input.enabled = enabled;
        input.on_event = [update](auto& s, Id key, const ui::Event& e) {
            if (e.type == ui::Input::Change)
                update(s.get(key).text);
            else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                s.focus(0);
        };
        put(std::move(input));
    };
    const float action = slim ? 32.f : 40.f;
    label(30342, body, {0, 44, caption - 3, 35}, tr("paper.preset"), 12);
    std::vector<std::string> names{tr("paper.custom")};
    for (auto& preset : screens)
        names.push_back(preset.title());
    for (const auto& p : form.saved)
        names.push_back(p.name);
    dropdown(presets, body, {caption, 44, w - caption - 2 * action - 4, 35}, std::move(names), form.preset,
             [this, run](std::size_t n) {
                 run([&] {
                     auto& form = cut.paper;
                     if (n > std::size(screens)) {
                         const auto& saved = form.saved.at(n - std::size(screens) - 1);
                         cut.apply_paper(saved);
                         form.name = saved.name;
                         auto name = path_of(cut.fields[0]);
                         auto ext = ascii_lower(utf8(name.extension()));
                         if (ext == ".clip" || ext == ".spider" || ext == ".cel" || ext == ".dga")
                             cut.fields[0] = utf8(name.replace_extension());
                     } else if (n) {
                         auto preset = screens[n - 1];
                         form.unit = preset.mm ? 2 : 0;
                         form.standard = preset.mm ? 9 : 0;
                         cut.fields[3] = std::to_string(preset.w);
                         cut.fields[4] = std::to_string(preset.h);
                         form.name.clear();
                     }
                     form.preset = n;
                     form.remove_pending = false;
                     cut.error.clear();
                 });
             });
    auto save_as = [this] {
        auto p = cut.single_preset();
        if (p.name.empty())
            p.name = cut.fields[0];
        p.spec();
        return p;
    };
    auto store = [this](std::vector<PaperPreset> list) {
        PaperForm::write(PaperForm::path(opts.settings), list);
        cut.paper.saved = std::move(list);
        cut.paper.remove_pending = false;
        cut.error.clear();
    };
    icon(import_presets, body, {w - 2 * action, 44, action, 35}, Glyph::ImportIn, tr("paper.import"), [this, store, run] {
        if (dialog)
            return;
        dialog = true;
        window->open_file([this, store, run](std::string name) {
            dialog = false;
            if (name.empty() || cut.page != CutPage::Single)
                return;
            run([&] {
                auto added = PaperForm::read(path_of(name));
                if (added.empty())
                    throw std::invalid_argument("paper.bad_preset");
                auto list = cut.paper.saved;
                for (auto& source : added) {
                    auto base = source.name;
                    for (int suffix = 2; std::ranges::find(list, source.name, &PaperPreset::name) != list.end();
                         ++suffix)
                        source.name = base + " " + std::to_string(suffix);
                    list.push_back(std::move(source));
                }
                const auto first = cut.paper.saved.size();
                store(std::move(list));
                auto& item = cut.paper.saved[first];
                cut.apply_paper(item);
                cut.paper.name = item.name;
                cut.paper.preset = 1 + std::size(screens) + first;
            });
        });
    });
    icon(export_preset, body, {w - action, 44, action, 35}, Glyph::ExportOut, tr("paper.export"), [this, save_as, run] {
        if (dialog)
            return;
        run([&] {
            auto saved = save_as();
            dialog = true;
            window->save_file("STAR-paper.json", [this, saved = std::move(saved), run](std::string path) {
                dialog = false;
                if (!path.empty())
                    run([&] { PaperForm::write(path_of(path), std::span(&saved, 1)); });
            });
        });
    });
    label(30343, body, {0, 87, caption - 3, 35}, tr("paper.name"), 12);
    const float save_width = slim ? 52.f : 89.f;
    const float remove_width = form.remove_pending ? (slim ? 63.f : 92.f) : action;
    edit(preset_name, {caption, 87, w - caption - remove_width - save_width - 11, 35}, form.name, tr("paper.name"),
         [this](const auto& text) { cut.paper.name = text; });
    button(add_preset, body, {w - remove_width - save_width - 4, 87, save_width, 35}, tr("paper.register"),
           [this, store, save_as, run] {
               run([&] {
                   auto p = save_as();
                   auto list = cut.paper.saved;
                   if (std::ranges::find(list, p.name, &PaperPreset::name) != list.end())
                       throw std::invalid_argument("paper.name_used");
                   list.push_back(std::move(p));
                   store(std::move(list));
                   cut.paper.name = cut.paper.saved.back().name;
                   cut.paper.preset = std::size(screens) + cut.paper.saved.size();
               });
           });
    auto remove = [this, run, store] {
        run([&] {
            auto& form = cut.paper;
            if (!form.remove_pending) {
                form.remove_pending = true;
                return;
            }
            auto list = form.saved;
            auto position = form.preset - std::size(screens) - 1;
            if (position >= list.size())
                return;
            list.erase(list.begin() + std::ptrdiff_t(position));
            store(std::move(list));
            form.name.clear();
            form.preset = 0;
        });
    };
    Rect discard{w - remove_width, 87, remove_width, 35};
    if (form.remove_pending)
        button(delete_preset, body, discard, tr("paper.delete_confirm"), remove, true);
    else
        icon(delete_preset, body, discard, Glyph::Remove, tr("paper.delete"), remove, false,
             form.preset > std::size(screens));

    const float unit_width = slim ? 65.f : 95.f;
    const float unit_label = slim ? 0.f : 57.f;
    const float turn = slim ? 32.f : 40.f;
    label(30344, body, {0, 130, caption - 3, 35}, tr("paper.size"), 12);
    names = {tr("paper.custom")};
    for (auto& sheet : sheets)
        names.push_back(sheet.title());
    dropdown(size_menu, body, {caption, 130, w - caption - unit_width - unit_label - turn - 11, 35}, std::move(names),
             form.standard, [this, run, change](std::size_t n) {
                 run([&] {
                     change(false);
                     cut.paper.standard = n;
                     if (!n)
                         return;
                     auto size = sheets[n - 1];
                     cut.fields[3] = std::to_string(size.w);
                     cut.fields[4] = std::to_string(size.h);
                     auto preset = cut.single_preset();
                     preset.unit = 2;
                     if (cut.paper.unit)
                         change_unit(preset, cut.paper.unit);
                     cut.apply_paper(preset);
                     cut.paper.standard = n;
                 });
             });
    icon(swap_size, body, {w - unit_width - unit_label - turn - 6, 130, turn, 35}, Glyph::Orientation, tr("paper.swap"),
         [this, change] {
             std::swap(cut.fields[3], cut.fields[4]);
             change(false);
             rebuild = true;
         });
    if (!slim)
        label(30345, body, {w - unit_width - unit_label, 130, unit_label - 3, 35}, tr("paper.unit"), 12);
    auto unit = std::ranges::find(unit_codes, form.unit) - std::begin(unit_codes);
    dropdown(unit_menu, body, {w - unit_width, 130, unit_width, 35}, {"px", "cm", "mm", "in", "pt"}, unit,
             [this, run, change](auto n) {
                 run([&] {
                     auto p = cut.single_preset();
                     change_unit(p, unit_codes[n]);
                     auto old = cut.paper.standard;
                     cut.apply_paper(p);
                     change(false);
                     cut.paper.standard = cut.paper.unit ? old : 0;
                 });
             });

    const float pane = std::min(215.f, w * .345f);
    const float fields = w - pane - 11;
    const float dpi_width = slim ? 64.f : 100.f;
    for (unsigned i = 0; i < 3; ++i) {
        const char* keys[]{"paper.width", "paper.height", "paper.dpi"};
        const auto title = tr(keys[i]);
        const float y = 175 + 44 * i;
        label(15923 + i, body, {0, y, caption - 4, 35}, title, 12);
        edit(15943 + i, {caption, y, fields - caption - (i == 2 ? dpi_width + 4 : 0), 35}, cut.fields[i + 3], title,
             [this, change, i](const auto& text) {
                 cut.fields[3 + i] = text;
                 change(i != 2);
                 if (i == 2)
                     scene().set_value(dpi_menu, 0);
             });
    }
    names = {"dpi"};
    std::size_t selected = 0;
    for (auto dpi : resolutions) {
        if (!slim && std::to_string(dpi) == cut.fields[5])
            selected = names.size();
        names.push_back(std::to_string(dpi) + " dpi");
    }
    dropdown(dpi_menu, body, {fields - dpi_width, 263, dpi_width, 35}, std::move(names), selected,
             [this, change](auto i) {
                 if (i) {
                     cut.fields[5] = std::to_string(resolutions[i - 1]);
                     change(false);
                 }
                 rebuild = true;
             });
    Widget canvas{preview, body, Kind::Canvas, {w - pane, 175, pane, 123}};
    canvas.hit_test = [](auto, auto) { return false; };
    canvas.paint = [this](auto& painter, Rect b) { paint_preview(painter, b, ui::palette(scene().theme()), cut); };
    put(std::move(canvas));
    const float half = (w - 10) / 2;
    const float label_width = slim ? 0 : 88;
    if (!slim) {
        label(30346, body, {0, 308, label_width - 4, 35}, tr("paper.layer"), 12);
        label(30347, body, {half + 10, 308, label_width - 4, 35}, tr("paper.expression"), 12);
    }
    dropdown(15907, body, {label_width, 308, half - label_width, 35}, {tr("layers.vector"), tr("layers.raster")},
             !cut.vector, [this, change](auto n) {
                 cut.vector = !n;
                 auto name = path_of(cut.fields[0]);
                 const auto ext = ascii_lower(utf8(name.extension()));
                 if (ext == ".dga" || ext == ".cel")
                     cut.fields[0] = utf8(name.replace_extension());
                 change(false);
                 rebuild = true;
             });
    dropdown(expression_menu, body, {half + 10 + label_width, 308, half - label_width, 35},
             {tr("paper.color"), tr("paper.gray"), tr("paper.mono")}, unsigned(form.expression),
             [this, change](auto n) {
                 cut.paper.expression = ExpressionColor(n);
                 change(false);
             });

    const float toggle = slim ? 78.f : 110.f;
    const auto editor = slim ? 85.f : 113.f;
    button(
        show_paper, body, {0, 352, toggle, 35}, tr("paper.tint"),
        [this, change] {
            cut.paper.paper = !cut.paper.paper;
            change(false);
            rebuild = true;
        },
        form.paper);
    const auto rgb = rgb_hex::parse_color(form.hex).value_or(0xffffff);
    auto set_rgb = [this, change](unsigned value, bool field) {
        change(false);
        if (field) {
            cut.paper.hex = rgb_hex::hex(value);
            scene().set_text(paper_hex, cut.paper.hex);
        }
        for (unsigned i = 0; i < 3; ++i)
            scene().set_value(rgb_start + i, (value >> (16 - i * 8)) & 255);
        for (unsigned i = 0; i < 7 && scene().contains(swatch_start + i); ++i)
            scene().invalidate(swatch_start + i);
    };
    edit(
        paper_hex, {toggle + 6, 352, editor, 35}, form.hex, tr("paper.tint"),
        [this, change, set_rgb](const auto& text) {
            cut.paper.hex = text;
            change(false);
            if (auto value = rgb_hex::parse_color(text))
                set_rgb(*value, false);
        },
        form.paper);
    const unsigned colors[]{0xffffff, 0xfff8e8, 0xeaf5ff, 0xffeeee, 0xcccccc, 0x808080, 0x333333};
    color_button(
        ColorPickPaper, body, {toggle + editor + 10, 352, 34, 35}, rgb, true,
        [set_rgb](unsigned value) { set_rgb(value, true); }, form.paper);
    auto x0 = toggle + editor + 49;
    const auto shown = std::min(unsigned(std::max(0.f, w - x0) / 29), unsigned(std::size(colors)));
    for (unsigned i = 0; i < shown; ++i) {
        float step = (w - x0) / shown;
        Widget chip{swatch_start + i, body, Kind::Button, {x0 + step * i, 352, step - 3, 35}};
        chip.plain = true;
        chip.enabled = form.paper;
        chip.accessible_name = chip.tip = rgb_hex::hex(colors[i]);
        chip.paint = [this, value = colors[i]](auto& p, Rect b) {
            auto c = ui::palette(scene().theme());
            const bool selected = rgb_hex::parse_color(cut.paper.hex) == value;
            p.box(b.inset(3), ui::Color::rgb(value, cut.paper.paper ? 1.f : .35f), 6, selected ? c.accent : c.edge,
                  selected ? 2 : 1, 1);
        };
        chip.on_event = [value = colors[i], set_rgb](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action)
                set_rgb(value, true);
        };
        put(std::move(chip));
    }
    for (unsigned i = 0; i < 3; ++i) {
        const float y = 394 + 29 * i;
        const auto shift = 16 - 8 * i;
        label(30350 + i, body, {5, y, 25, 26}, std::string(1, "RGB"[i]), 12);
        slider(rgb_start + i, body, {29, y, w - 32, 26}, 0, 255, (rgb >> shift) & 255,
               [this, set_rgb, shift](double value) {
                   if (cut.paper.paper) {
                       const auto previous = rgb_hex::parse_color(cut.paper.hex).value_or(0xffffff);
                       set_rgb((previous & ~(255u << shift)) | (unsigned(std::lround(value)) << shift), true);
                   }
               });
        scene().set_enabled(rgb_start + i, form.paper);
    }
    label(30353, body, {0, 486, caption - 3, 35}, tr("paper.template"), 12);
    dropdown(template_menu, body, {caption, 486, w - caption, 35},
             {tr("paper.blank"), tr("paper.sketch"), tr("paper.lines")}, unsigned(form.layers), [this, change](auto n) {
                 cut.paper.layers = PaperTemplate(n);
                 change(false);
             });
    label(30354, body, {0, 529, caption - 3, 35}, tr("paper.profile"), 12);
    names = {tr("icc.srgb")};
    std::vector<StockProfile> profiles;
    selected = 0;
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    for (auto value : {StockProfile::SRGB, StockProfile::DisplayP3, StockProfile::AdobeRGB, StockProfile::Rec709,
                       StockProfile::Rec2020}) {
        try {
            auto stock = stock_profile(value);
            if (form.profile == stock)
                selected = names.size();
            names.push_back(icc_name(stock));
            profiles.push_back(value);
        } catch (const std::exception&) {
        }
    }
#endif
    if (!form.profile.empty() && !selected) {
        selected = names.size();
        names.push_back(icc_name(form.profile));
    }
    dropdown(profile_menu, body, {caption, 529, w - caption - 44, 35}, std::move(names), selected,
             [this, run, change, profiles](std::size_t index) {
                 if (index > profiles.size())
                     return;
                 run([&] {
                     cut.paper.profile = index ? stock_profile(profiles.at(index - 1)) : ICC{};
                     change(false);
                 });
             });
    icon(30316, body, {w - 37, 529, 37, 35}, Glyph::Folder, tr("icc.pick"), [this, run, change] {
        if (dialog)
            return;
        dialog = true;
        window->open_file([this, run, change](std::string file) {
            dialog = false;
            if (file.empty() || cut.page != CutPage::Single)
                return;
            run([&] {
                auto bytes = read_file(path_of(file));
                if (inspect_icc(bytes) != ProfileSpace::RGB)
                    throw std::invalid_argument("icc.working_only");
                cut.paper.profile.assign(bytes.begin(), bytes.end());
                change(false);
            });
        });
    });
}
}  // namespace retas::studio
