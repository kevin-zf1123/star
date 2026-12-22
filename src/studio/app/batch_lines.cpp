#include "app.hpp"
#include "../../tools/brush/vector_ink.hpp"
#include "retas/line_volume.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_line_smooth.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace retas::studio {
namespace {
using Target = LineBatch::Target;
using Thickness = LineBatch::Thickness;
unsigned rgb(std::uint64_t c) {
    return unsigned(((c >> 8) & 255) << 16 | ((c >> 24) & 255) << 8 | ((c >> 40) & 255));
}
std::string hex(unsigned color) {
    char buf[10];
    std::snprintf(buf, sizeof(buf), "#%06X", color);
    return buf;
}
unsigned ink(std::string_view text) {
    if (text.starts_with('#'))
        text.remove_prefix(1);
    unsigned value{};
    const auto [end, err] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (text.size() != 6 || end != text.data() + text.size() || err != std::errc{})
        throw std::invalid_argument("layers.bad_hex");
    return value;
}
bool editable_line(const Plane& plane) {
    return !plane.common.flags[0] && !plane.opaque &&
           (plane.family == 0x21210001 || plane.family == 0x11210001 || plane.family == 0x21220001 ||
            plane.family == 0x11220001 || plane.family == 0x11240001);
}
bool matches(const Plane& plane, std::size_t i, std::size_t j, const LineBatch& settings) {
    const bool main = plane.family == 0x21210001 || plane.family == 0x11210001;
    const bool trace = plane.family == 0x21220001 || plane.family == 0x11220001;
    if (plane.family == 0x11240001)
        return settings.target == Target::All ||
               (settings.target == Target::Position && i == settings.layer && j == settings.plane) ||
               (settings.target == Target::Color && rgb(plane.common.color) == ink(settings.source));
    if (!main && !trace)
        return false;
    switch (settings.target) {
    case Target::Main:
        return main;
    case Target::Trace:
        return trace;
    case Target::Color:
        return rgb(plane.common.color) == ink(settings.source);
    case Target::Position:
        return i == settings.layer && j == settings.plane;
    case Target::All:
        return true;
    }
    return false;
}
LineVolumeSettings volume(const LineBatch& settings, double dpi) {
    auto text = settings.value.c_str();
    char* end = nullptr;
    const auto amount = std::strtod(text, &end);
    if (text == end || *end || !std::isfinite(amount) || amount <= 0 || !std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("batch.invalid_width");
    LineVolumeSettings result;
    result.whole_line = 1;
    if (settings.type == Thickness::Scale) {
        result.type = 2;
        result.mult = amount / 100.;
    } else {
        result.type = settings.type == Thickness::Constant ? 4 : settings.type == Thickness::Add ? 0 : 1;
        result.add_mm = result.sub_mm = result.const_mm = settings.metric ? amount : amount * 25.4 / dpi;
    }
    return result;
}
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("batch.cancelled");
}
}  // namespace
std::size_t prepare_lines(Document& doc, const LineBatch& options, const std::string& label, std::stop_token stop) {
    poll(stop);
    if (!options.edits_ink() && !options.visibility)
        throw std::invalid_argument("batch.need_step");
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_text_preview() ||
        doc.has_frame_move() || doc.has_vanishing_point_move())
        throw std::runtime_error("finish.active_tool");
    auto data = doc.data;
    const auto target = options.color ? pack_ink(ink(options.destination)) : 0;
    const auto width = options.width ? volume(options, data.base.dpi) : LineVolumeSettings{};
    std::size_t changed{};
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        poll(stop);
        const auto& old = doc.data.layers[i];
        if (old.opaque || old.common.flags[0] || (!old.common.flags[1] && !options.visibility))
            continue;
        const bool vector = old.family == 0x22100000 || (options.corrections && old.family == 0x24400000);
        const bool raster = old.family == 0x12000200 || (options.corrections && old.family == 0x14002000);
        if (!vector && !raster)
            continue;
        std::vector<std::size_t> indices;
        std::vector<std::size_t> visibility;
        for (std::size_t j = 0; j < old.planes.size(); ++j) {
            const auto& p = old.planes[j];
            const bool editable = editable_line(p);
            const bool selected = editable && matches(p, i, j, options);
            if (options.visibility && editable && selected != options.except && bool(p.common.flags[1]) != options.show)
                visibility.push_back(j);
            if (options.edits_ink() && old.common.flags[1] && p.common.flags[1] && selected)
                indices.push_back(j);
            else if (options.edits_ink())
                data.layers[i].planes[j].common.flags[1] = 0;
        }
        auto restore = [&] {
            auto& layer = data.layers[i];
            layer.current_plane = old.current_plane;
            for (std::size_t j = 0; j < layer.planes.size(); ++j)
                layer.planes[j].common.flags = old.planes[j].common.flags;
            // Use the original plane colors and visibility for both filters.
            // A hidden plane must still be reachable by the Show operation.
            for (auto j : visibility) {
                auto& p = layer.planes[j];
                p.common.flags[1] = options.show;
                p.visibility_modified = true;
                ++changed;
            }
        };
        if (indices.empty()) {
            restore();
            continue;
        }
        data.current_layer = int(i);
        data.layers[i].current_plane = int(indices.front());
        const bool vector_lines =
            vector && std::ranges::any_of(indices, [&](auto j) {
                return !old.planes[j].raster && !vector_line_plane_references(old.planes[j]).empty();
            });
        bool rewritten = false;
        if (options.width && (vector_lines || (raster && width.type <= 1))) {
            auto result = apply_line_volume(data, width, true, {}, {}, {}, stop, LineEditCaller::Batch);
            poll(stop);
            if (!result.handled)
                throw std::runtime_error(result.error);
            rewritten |= vector ? old.specific != data.layers[i].specific : result.changed_pixels != 0;
        }
        if (options.smooth && vector_lines) {
            auto result = apply_batch_vector_line_smooth(data, i, int(options.smoothing), options.corners, stop);
            poll(stop);
            if (!result.handled)
                throw std::runtime_error(result.error);
            rewritten |= result.storage_changed;
        }
        restore();
        for (auto j : indices) {
            auto& owner = data.layers[i];
            auto& plane = owner.planes[j];
            bool touched = rewritten;
            if (options.color && plane.common.color != target) {
                if (!plane.raster)
                    set_vector_plane_line_color(owner, j, target);
                else
                    plane.common.color = target;
                touched = true;
            }
            if (touched && !std::ranges::binary_search(visibility, j))
                ++changed;
        }
    }
    if (!changed)
        return 0;
    data.current_layer = doc.data.current_layer;
    // Synchronize the native curve and the editable material attachment
    // before publishing a single history item for this drawing.
    if (options.edits_ink())
        brush::synchronize_vectors(data);
    for (std::size_t i = 0; options.edits_ink() && i < data.layers.size(); ++i) {
        auto& layer = data.layers[i];
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            const auto& previous = doc.data.layers[i].planes[j];
            if (!previous.ink || !previous.ink->vector)
                continue;
            auto& p = layer.planes[j];
            if (!p.ink || p.ink->strokes.size() != previous.ink->strokes.size() ||
                !brush::vector_ink::matches(layer, j, *p.ink))
                throw std::runtime_error("brush.stale");
            if (previous.common.color == p.common.color)
                continue;
            const auto color = p.common.color;
            auto next = std::make_shared<brush::InkLayer>(*p.ink);
            for (auto& stroke : next->strokes) {
                auto copy = std::make_shared<brush::Stroke>(*stroke);
                copy->color = {std::uint16_t(color), std::uint16_t(color >> 16), std::uint16_t(color >> 32), 65535};
                stroke = std::move(copy);
            }
            brush::vector_ink::update(*next);
            p.ink = std::move(next);
        }
    }
    poll(stop);
    doc.transact(label, [&](auto& current) { std::swap(current, data); }, HistorySelection::RestoreSnapshot, stop);
    return changed;
}
void App::open_batch(bool lines) {
    if (!batch.job.valid() && !batch.ready) {
        batch.line_mode = lines;
        batch.recording = false;
        if (lines && project.active_id() && !project.blank()) {
            const auto& d = project.active().document->data;
            if (d.active_plane()) {
                batch.lines.layer = std::size_t(d.current_layer);
                batch.lines.plane = std::size_t(d.layers[d.current_layer].current_plane);
                batch.lines.source = hex(rgb(d.active_plane()->common.color));
            }
        }
    }
    if (panels.layout.liquid)
        show_popup_panel(Panel::Batch);
    else
        show_panel(Panel::Batch);
}
void App::batch_lines_panel(float w, float& y) {
    auto& cfg = batch.lines;
    const float x = 8, half = (w - 6) * .5f;
    auto change = [this] {
        batch.change();
        rebuild = true;
    };
    auto option = [&](ui::Id id, const char* key, bool& flag) {
        button(
            id, PanelScroll, {x, y, w, 29}, tr(key),
            [&flag, change] {
                flag = !flag;
                change();
            },
            flag);
        y += 34;
    };
    auto text = [&](ui::Id id, ui::Rect box, std::string& value, std::string title) {
        ui::Widget input{id, PanelScroll, ui::Kind::TextField, box, 0, value};
        input.accessible_name = title;
        input.on_event = [&value](auto& s, auto id, const auto& e) {
            if (e.type == ui::Input::Change)
                value = s.get(id).text;
            if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                s.focus(0);
        };
        put(std::move(input));
    };
    auto row = [&](ui::Id id, const char* name, std::string& value) {
        label(id, PanelScroll, {x, y, 48, 32}, tr(name), 12);
        text(id + 1, {x + 48, y, w - 146, 32}, value, tr(name));
        unsigned initial = rgb(options.color);
        try {
            initial = ink(value);
        } catch (const std::invalid_argument&) {
        }
        color_button(dynamic_id++, PanelScroll, {x + w - 96, y, 32, 32}, initial, true, [&value, change](unsigned v) {
            value = hex(v);
            change();
        });
        ui::Widget sample{id + 2, PanelScroll, ui::Kind::Button, {x + w - 60, y, 60, 32}};
        sample.tip = sample.accessible_name = tr("finish.current_ink");
        sample.paint = [this, &value](auto& p, ui::Rect b) {
            const auto theme = ui::palette(scene().theme());
            auto c = theme.background;
            try {
                c = ui::Color::rgb(ink(value));
            } catch (const std::invalid_argument&) {
            }
            p.box({b.x + 3, b.y + 3, b.w - 29, b.h - 6}, c, 5, theme.edge, 1, 1);
            glyph(p, {b.x + b.w - 25, b.y + 3, 23, b.h - 6}, Glyph::Dropper, theme.ink, 16);
        };
        sample.on_event = [this, &value, change](auto&, auto, const auto& e) {
            if (e.type == ui::Input::Action) {
                value = hex(rgb(options.color));
                change();
            }
        };
        put(std::move(sample));
        y += 37;
        float pitch = w / drawing_colors.size();
        for (unsigned i = 0; i < drawing_colors.size(); ++i) {
            auto c = drawing_colors[i];
            ui::Widget swatch{id + 3 + i, PanelScroll, ui::Kind::Button, {x + pitch * i, y, pitch - 1, 26}};
            swatch.plain = true;
            swatch.accessible_name = swatch.tip = hex(c);
            swatch.paint = [this, c](auto& p, ui::Rect b) {
                p.box(b.inset(2), ui::Color::rgb(c), 5, ui::palette(scene().theme()).edge, 1, 1);
            };
            swatch.on_event = [&value, c, change](auto&, auto, const auto& e) {
                if (e.type == ui::Input::Action) {
                    value = hex(c);
                    change();
                }
            };
            put(std::move(swatch));
        }
        y += 31;
    };
    label(23902, PanelScroll, {x, y, w, 24}, tr("batch.target"), 12);
    y += 25;
    auto position = tr("batch.same_plane") + "  " + std::to_string(cfg.layer + 1) + "." + std::to_string(cfg.plane + 1);
    dropdown(23903, PanelScroll, {x, y, w, 31},
             {tr("batch.main"), tr("batch.trace"), tr("batch.match"), tr("batch.all_lines"), position},
             std::size_t(cfg.target), [this, change](auto n) {
                 auto& c = batch.lines;
                 c.target = Target(n);
                 if (c.target == Target::Position && project.active_id() && !project.blank()) {
                     auto& d = project.active().document->data;
                     if (d.active_plane()) {
                         c.layer = std::size_t(d.current_layer);
                         c.plane = std::size_t(d.layers[d.current_layer].current_plane);
                     }
                 }
                 change();
             });
    y += 37;
    if (cfg.target == Target::Color)
        row(23920, "batch.from", cfg.source);
    option(23904, "batch.corrections", cfg.corrections);
    option(23916, "batch.visibility", cfg.visibility);
    if (cfg.visibility) {
        const bool stack = w < 266;
        const float width = stack ? w : half;
        switch_row(23940, PanelScroll, {x, y, width, 31},
                   {{23940, tr("batch.show"),
                     [&cfg, change] {
                         cfg.show = true;
                         change();
                     }},
                    {23941, tr("batch.hide"),
                     [&cfg, change] {
                         cfg.show = false;
                         change();
                     }}},
                   !cfg.show, active_view);
        if (stack)
            y += 36;
        switch_row(23942, PanelScroll, {stack ? x : x + half + 6, y, width, 31},
                   {{23942, tr("batch.corresponding"),
                     [&cfg, change] {
                         cfg.except = false;
                         change();
                     }},
                    {23943, tr("batch.except"),
                     [&cfg, change] {
                         cfg.except = true;
                         change();
                     }}},
                   cfg.except, active_view);
        y += 38;
    }
    option(23905, "batch.adjust_width", cfg.width);
    if (cfg.width) {
        dropdown(23906, PanelScroll, {x, y, w, 31},
                 {tr("batch.thicken"), tr("batch.thin"), tr("batch.scale"), tr("batch.constant")},
                 std::size_t(cfg.type), [&cfg, change](auto n) {
                     cfg.type = Thickness(n);
                     cfg.value = cfg.type == Thickness::Scale ? "120" : cfg.metric ? "0.1" : "1";
                     change();
                 });
        y += 36;
        text(23907, {x, y, half, 31}, cfg.value, tr("finish.width"));
        if (cfg.type == Thickness::Scale)
            label(23908, PanelScroll, {x + half + 6, y, half, 31}, "%");
        else
            dropdown(23908, PanelScroll, {x + half + 6, y, half, 31}, {"px", "mm"}, cfg.metric, [&cfg, change](auto i) {
                cfg.metric = i;
                change();
            });
        y += 39;
    }
    option(23909, "batch.recolor", cfg.color);
    if (cfg.color)
        row(23930, "batch.to", cfg.destination);
    option(23910, "batch.smooth", cfg.smooth);
    if (cfg.smooth) {
        label(23911, PanelScroll, {x, y, 34, 28}, std::to_string(cfg.smoothing), 13);
        slider(23912, PanelScroll, {x + 36, y, w - 36, 28}, 0, 20, cfg.smoothing, [this](double v) {
            batch.lines.smoothing = unsigned(std::lround(v));
            sync_text(23911, std::to_string(batch.lines.smoothing));
        });
        y += 35;
        option(23913, "batch.corners", cfg.corners);
    }
    button(
        21940, PanelScroll, {x, y, w, 34}, tr("batch.preview"), [this] { batch_start(); }, true,
        (cfg.edits_ink() || cfg.visibility) && !project.drawings().empty() && !motion && !gesture);
    y += 41;
    label(23914, PanelScroll, {x, y, w, 42}, tr("batch.line_hint"), 12);
    y += 47;
    scroll_panel(PanelScroll, y);
}
}  // namespace retas::studio
