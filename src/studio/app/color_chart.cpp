#include "app.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../strict_json.hpp"
#include <algorithm>
#include <cstdio>
namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
unsigned color(Pixel p) {
    return ((p.r >> 8) << 16) | ((p.g >> 8) << 8) | (p.b >> 8);
}
std::string display_chip(const ColorChartItem& item) {
    try {
        return decode_color_chart_name(item.name);
    } catch (const std::exception&) {
        return {};
    }
}
fs::path drafts(const Options& opts) {
    return opts.settings.parent_path() / "ColorCharts" / "drafts.msgpack";
}
}  // namespace
ColorChartDocument& Charts::current() {
    if (open.empty()) {
        open.push_back(std::make_shared<ColorChartDocument>());
        active = 0;
    }
    return *open.at(active);
}
void Charts::select(ColorChartPosition item) {
    index = item;
    name = display_chip(current().data.at(item));
    notice.clear();
}
void App::chart_read_drafts() {
    if (charts.initialized || opts.settings.empty() || opts.demo || !opts.capture.empty())
        return;
    charts.initialized = true;
    auto file = drafts(opts);
    try {
        if (fs::is_symlink(file.parent_path()) || fs::is_symlink(file))
            throw std::runtime_error("chart.recovery_error");
        if (!fs::is_regular_file(file))
            return;
        auto bytes = read_file(file);
        auto records = exchange::Json::from_msgpack(bytes);
        if (!records.is_array())
            throw std::runtime_error("chart.recovery_error");
        std::vector<std::shared_ptr<ColorChartDocument>> restored;
        for (auto& record : records) {
            auto& data = record.get_binary();
            auto chart = std::make_shared<ColorChartDocument>(decode_rcc(data));
            chart->mark_extracted();
            restored.push_back(std::move(chart));
        }
        charts.open = std::move(restored);
        charts.original = std::move(bytes);
        if (!charts.open.empty())
            charts.select({});
    } catch (const std::exception&) {
        message(tr("chart.recovery_error"));
    }
}
void App::chart_save_drafts() {
    if (!charts.initialized || opts.settings.empty() || opts.demo || !opts.capture.empty())
        return;
    auto file = drafts(opts);
    if (fs::is_symlink(file.parent_path()) || fs::is_symlink(file))
        throw std::runtime_error(tr("chart.recovery_error"));
    auto records = exchange::Json::array();
    for (auto& doc : charts.open)
        if (doc->modified()) {
            auto raw = encode_rcc(doc->data, ColorChartSavePolicy::SafeCanonical);
            records.push_back(exchange::Json::binary(std::vector<std::uint8_t>(raw.begin(), raw.end())));
        }
    if (records.empty() && charts.original.empty())
        return;
    auto encoded = exchange::Json::to_msgpack(records);
    Bytes bytes(encoded.begin(), encoded.end());
    if (bytes == charts.original)
        return;
    fs::create_directories(file.parent_path());
    storage_detail::write_matching(file, bytes, charts.original.empty() ? nullptr : &charts.original);
    charts.original = std::move(bytes);
}
void App::chart_file(bool save, fs::path file) {
    chart_read_drafts();
    if (dialog)
        return;
    if (file.empty()) {
        dialog = true;
        auto callback = [this, save](std::string value) {
            dialog = false;
            if (value.empty())
                return;
            try {
                chart_file(save, path_of(value));
            } catch (const std::exception& e) {
                message(tr(e.what()));
            }
        };
        if (save)
            window->save_file(charts.current().path.empty() ? "Colors.rcc" : utf8(charts.current().path.filename()),
                              std::move(callback));
        else
            window->open_file(std::move(callback));
        return;
    }
    if (save) {
        if (file.extension().empty())
            file += ".rcc";
        auto& chart = charts.current();
        auto format = color_chart_format_from_path(file);
        const bool same = chart.path == file && chart.data.original;
        if (fs::is_symlink(file) || (fs::exists(file) && (!same || read_file(file) != *chart.data.original)))
            throw std::runtime_error(tr("chart.changed"));
        chart.save(file, format, ColorChartSavePolicy::SafeCanonical);
        charts.notice = tr("chart.saved");
        chart_save_drafts();
    } else {
        auto open = std::ranges::find_if(charts.open, [&](auto& v) { return v->path == file; });
        if (open == charts.open.end()) {
            auto item = std::make_shared<ColorChartDocument>(load_color_chart(file));
            charts.open.push_back(std::move(item));
            charts.active = charts.open.size() - 1;
        } else
            charts.active = std::size_t(open - charts.open.begin());
        charts.select({});
        if (home.visible)
            show_popup_panel(Panel::Chart);
        else if (!panels.layout.first(Panel::Chart))
            show_panel(Panel::Chart);
    }
    rebuild = true;
}
void App::chart_close() {
    if (charts.current().modified()) {
        charts.notice = tr("chart.save_first");
        rebuild = true;
        return;
    }
    charts.open.erase(charts.open.begin() + charts.active);
    charts.active = charts.open.empty() ? 0 : std::min(charts.active, charts.open.size() - 1);
    charts.select({});
    rebuild = true;
}
void App::chart_register() {
    auto v = ink_colors[ink_index];
    auto old = charts.current().data.at(charts.index);
    if (display_chip(old) != charts.name)
        old.name = encode_color_chart_name(charts.name);
    old.color = Pixel::rgba8(v >> 16, (v >> 8) & 255, v & 255, transparent_ink ? 0 : 255);
    charts.current().set_item(charts.index, std::move(old), tr("chart.register"));
    chart_save_drafts();
    charts.select(charts.index);
    rebuild = true;
}
void App::chart_extract() {
    if (project.blank() || !project.active_id())
        return;
    auto result = extract_color_chart(project.active().document->data);
    if (!result) {
        message(tr("chart.no_colors"));
        return;
    }
    charts.open.push_back(std::make_shared<ColorChartDocument>(std::move(*result)));
    charts.active = charts.open.size() - 1;
    charts.select({});
    chart_save_drafts();
    rebuild = true;
}
void App::chart_panel(ui::Rect area) {
    chart_read_drafts();
    auto& doc = charts.current();
    const float w = std::max(100.f, area.w - 22);
    float y = 4;
    auto add = [&](int i, Glyph mark, const char* key, auto action, bool enabled = true) {
        float step = std::min(35.f, w / 7);
        icon(21901 + i, PanelScroll, {7 + i * step, y, step - 2, 29}, mark, tr(key), action, false, enabled, 16);
    };
    add(0, Glyph::New, "chart.new", [this] {
        charts.open.push_back(std::make_shared<ColorChartDocument>());
        charts.active = charts.open.size() - 1;
        charts.select({});
        rebuild = true;
    });
    add(1, Glyph::Folder, "chart.open", [this] { chart_file(false); });
    add(2, Glyph::SaveAs, "chart.save", [this] { chart_file(true); });
    add(
        3, Glyph::Undo, "chart.undo",
        [this] {
            charts.current().undo();
            charts.select(charts.index);
            chart_save_drafts();
            rebuild = true;
        },
        doc.can_undo());
    add(
        4, Glyph::Redo, "chart.redo",
        [this] {
            charts.current().redo();
            charts.select(charts.index);
            chart_save_drafts();
            rebuild = true;
        },
        doc.can_redo());
    add(5, Glyph::Swatches, "chart.extract", [this] { chart_extract(); }, project.active_id() && !project.blank());
    add(6, Glyph::Close, "chart.close", [this] { chart_close(); });
    y += 33;
    std::vector<std::string> items;
    for (auto& chart : charts.open)
        items.push_back((chart->path.empty() ? tr("chart.title") + " " + std::to_string(items.size() + 1)
                                             : utf8(chart->path.filename())) +
                        (chart->modified() ? "  •" : ""));
    dropdown(21908, PanelScroll, {8, y, w - 69, 28}, items, charts.active, [this](auto i) {
        charts.active = i;
        charts.select({});
        rebuild = true;
    });
    std::vector<std::string> pages;
    for (std::size_t i = 0; i < color_chart_page_count; ++i)
        pages.push_back(std::to_string(i + 1));
    dropdown(21909, PanelScroll, {w - 56, y, 64, 28}, pages, charts.index.page, [this](auto n) {
        charts.select({n, charts.index.item});
        rebuild = true;
    });
    y += 34;
    const auto& item = doc.data.at(charts.index);
    char text[16];
    std::snprintf(text, sizeof text, "#%06X", color(item.color));
    Widget name{21910, PanelScroll, Kind::TextField, {8, y, w - 82, 29}, 0, charts.name};
    name.accessible_name = tr("chart.name");
    name.on_event = [this](auto& scene, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            charts.name = scene.get(id).text;
        if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return) {
            charts.current().rename(charts.index, encode_color_chart_name(charts.name), tr("chart.name"));
            chart_save_drafts();
            rebuild = true;
        }
    };
    put(std::move(name));
    label(21911, PanelScroll, {w - 69, y, 77, 29}, text, 12, ui::Align::Center);
    y += 34;
    button(21912, PanelScroll, {8, y, w * .52f - 2, 28}, tr("chart.register"), [this] { chart_register(); });
    button(21913, PanelScroll, {10 + w * .52f, y, w * .48f - 2, 28}, tr("chart.rename"), [this] {
        charts.current().rename(charts.index, encode_color_chart_name(charts.name), tr("chart.name"));
        chart_save_drafts();
        rebuild = true;
    });
    y += 34;
    button(
        21914, PanelScroll, {8, y, w, 28}, tr("reference.replace"),
        [this] {
            auto from = charts.current().data.at(charts.index).color;
            open_replace();
            if (replacement) {
                auto& rule = replacement->rules.at(0);
                rule.destination = rule.source;
                rule.source = from;
                replace_select(0);
            }
        },
        false, project.active_id() && !project.blank() && !motion);
    y += 34;
    if (!charts.notice.empty()) {
        label(21915, PanelScroll, {8, y, w, 25}, charts.notice, 12);
        y += 30;
    }
    auto cols = w >= 348 ? 16 : 8;
    float step = w / cols;
    for (std::size_t i = 0; i < color_chart_items_per_page; ++i) {
        ColorChartPosition at{charts.index.page, i};
        const auto& swatch = doc.data.at(at);
        Widget box{
            22000 + i, PanelScroll, Kind::Button, {8 + (i % cols) * step, y + (i / cols) * step, step - 1, step - 1}};
        auto c = color(swatch.color);
        box.tip = box.accessible_name = std::to_string(i + 1) + "  " + display_chip(swatch);
        bool selected = i == charts.index.item;
        box.plain = true;
        box.context_menu = true;
        box.paint = [c, selected, a = swatch.color.a](ui::Painter& p, ui::Rect r) {
            if (a != 65535) {
                float step = r.w * .25f;
                for (int x = 0; x < 4; ++x)
                    for (int y = 0; y < 4; ++y)
                        p.box({r.x + step * x, r.y + step * y, step, step},
                              ui::Color::rgb((x ^ y) & 1 ? 0xbebebe : 0xffffff));
            }
            p.box(r, ui::Color::rgb(c, float(a) / 65535), 2);
            if (selected) {
                p.box(r.inset(1), {0, 0, 0, 0}, 2, ui::Color::rgb(0), 2);
                p.box(r.inset(2), {0, 0, 0, 0}, 1, ui::Color::rgb(0xffffff), 1);
            }
        };
        box.on_event = [this, at](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Context) {
                s.context_menu(id, e.position,
                               {{tr("chart.register"), "set"},
                                {tr("key_manager.copy"), "copy"},
                                {tr("drawing_tools.paste"), "paste", "", bool(charts.copied)},
                                {tr("chart.clear"), "clear"}},
                               [this, at](auto key) {
                                   charts.select(at);
                                   auto& d = charts.current();
                                   if (key == "set")
                                       chart_register();
                                   if (key == "copy")
                                       charts.copied = d.data.at(at);
                                   if (key == "paste" && charts.copied)
                                       d.set_item(at, *charts.copied, tr("drawing_tools.paste"));
                                   if (key == "clear")
                                       d.set_item(at, {}, tr("chart.clear"));
                                   charts.select(at);
                                   chart_save_drafts();
                                   rebuild = true;
                               });
                return;
            }
            if (e.type != ui::Input::Action)
                return;
            charts.select(at);
            auto item = charts.current().data.at(at);
            set_color(color(item.color));
            transparent_ink = item.color.a == 0;
            rebuild = true;
        };
        put(std::move(box));
    }
    scroll_panel(PanelScroll, y + step * (color_chart_items_per_page / cols) + 5, step * 2);
}
}  // namespace retas::studio
