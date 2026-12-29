#include "./app.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using ui::Input;
using ui::Key;
using ui::Rect;
constexpr Id target_picker = 29500, center_picker = 29517, fit_picker = 29519, numeric_base = 29530;
std::array<double, 5> numbers(const ReferenceValues& v) {
    return {v.scale_x, v.scale_y, v.angle, v.center.x, v.center.y};
}
std::string number_text(double value) {
    char buffer[64];
    auto [end, error] =
        std::to_chars(buffer, buffer + sizeof(buffer), std::abs(value) < .05 ? 0. : value, std::chars_format::fixed, 1);
    if (error != std::errc{})
        return {};
    if (end - buffer > 2 && end[-1] == '0' && end[-2] == '.')
        end -= 2;
    return {buffer, end};
}
double slider_position(std::size_t index, double value) {
    return index < 2 ? std::log2(std::clamp(value, 1., 3200.) / 100.) : value;
}
}  // namespace
void App::sync_reference_values() {
    if (!free_transform || !free_transform->lighting())
        return;
    const auto values = numbers(reference_values(*free_transform));
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto id = numeric_base + 4 * i;
        if (i < 3)
            sync_value(id + 1, slider_position(i, values[i]));
        sync_text(id + 2, number_text(values[i]));
    }
    sync_value(center_picker, free_transform->center_choice);
    sync_value(fit_picker, free_transform->fit_choice);
}
ReferenceControls App::reference_input() const {
    auto cfg = preferences_.reference_controls;
    const auto* tool = keys.slot(keys.current(options.tool));
    if (tool && tool->target() == Tool::LightMove) {
        const auto& p = tool->options.process.parameters;
        cfg.rotate_drag = bool(p.light_drag);
        cfg.click_center = bool(p.light_click);
        cfg.touch_move = p.light_touch & 1;
        cfg.touch_scale = p.light_touch & 2;
        cfg.touch_rotate = p.light_touch & 4;
    }
    return cfg;
}
void App::anchor_grid(Id first, Id parent, Rect box, std::optional<PaperAnchor> selected, std::string_view title,
                      std::function<void(PaperAnchor)> choose) {
    const float step = std::min(box.w, box.h) / 3;
    for (unsigned i = 0; i < 9; ++i) {
        const auto anchor = static_cast<PaperAnchor>(i);
        const unsigned col = i % 3, row = i / 3;
        Widget cell{first + i, parent, Kind::Button, {box.x + col * step, box.y + row * step, step, step}};
        cell.tip = cell.accessible_name = std::string(title) + " · " + tr(anchor_names[i]);
        cell.plain = true;
        cell.selected = selected == anchor;
        cell.radius = 6;
        cell.paint = [this, row, col, on = cell.selected](ui::Painter& p, Rect b) {
            const auto c = ui::palette(scene().theme());
            const auto ink = on ? c.on_accent : c.ink;
            const float x = b.x + b.w / 2, y = b.y + b.h / 2, r = b.w * .22f;
            auto line = ink;
            line.a = .55f;
            if (col)
                p.line({b.x, y}, {x - r, y}, line, 1);
            if (col != 2)
                p.line({x + r, y}, {b.x + b.w, y}, line, 1);
            if (row)
                p.line({x, b.y}, {x, y - r}, line, 1);
            if (row != 2)
                p.line({x, y + r}, {x, b.y + b.h}, line, 1);
            p.box({x - r, y - r, r * 2, r * 2}, on ? ink : ui::Color{0, 0, 0, 0}, 2, ink, 1.5f);
        };
        cell.on_event = [choose, anchor](auto&, Id, const ui::Event& e) {
            if (e.type == Input::Action)
                choose(anchor);
        };
        if (parent == PropertyBody)
            property_key("quickAlign");
        put(std::move(cell));
    }
}
void App::reference_options(float w, float& y) {
    const bool layer_mode = layer_move_tool();
    auto targets = placement_targets();
    if (layer_mode)
        std::erase_if(targets, [](const auto& t) { return t.first.kind == ReferenceTarget::Kind::LightTable; });
    if (targets.empty())
        return;
    const auto* state = free_transform && free_transform->lighting() ? &*free_transform : nullptr;
    const auto selected = state && state->placement ? state->placement->target : ReferenceTarget{};
    std::vector<std::string> names;
    std::size_t index{};
    const auto& data = project.active().document->data;
    const bool ordinary = layer_mode && !project.blank() && std::ranges::none_of(targets, [&](const auto& row) {
                              const auto& t = row.first;
                              return t.kind == ReferenceTarget::Kind::Image && t.id == project.active_id() &&
                                     t.layer == std::size_t(data.current_layer);
                          });
    if (ordinary)
        names.push_back(tr("placement.layer"));
    for (const auto& [target, name] : targets) {
        if (state && selected == target)
            index = names.size();
        names.push_back(name);
    }
    constexpr float left = 12;
    property_key("target");
    dropdown(target_picker, PropertyBody, {left, y, w, 30}, std::move(names), index,
             [this, targets, ordinary](std::size_t choice) {
                 if (!choice && ordinary) {
                     cancel_transform();
                     media_selection = 0;
                     return;
                 }
                 const auto i = choice - std::size_t(ordinary);
                 if (i < targets.size())
                     begin_transform(true, targets[i].first);
             });
    y += 35;
    if (!state || !transform_current())
        return;
    const auto cfg = reference_input();
    auto set = [this](bool ReferenceControls::* field, bool value) {
        if (keys.target(options.tool) == Tool::LightMove && field != &ReferenceControls::keep_ratio) {
            auto next = reference_input();
            next.*field = value;
            if (auto* item = keys.ensure_slot(options.tool, options)) {
                auto& p = item->options.process.parameters;
                p.light_drag = next.rotate_drag;
                p.light_click = next.click_center;
                p.light_touch = int(next.touch_move) | int(next.touch_scale) << 1 | int(next.touch_rotate) << 2;
                options.process = item->options.process;
                queue_input_settings();
                rebuild = true;
                return;
            }
        }
        preferences_.reference_controls.*field = value;
        if (!opts.settings.empty() && !settings_error && opts.capture.empty() && !opts.startup_check)
            preferences_.save(opts.settings);
        rebuild = true;
    };
    const float caption = std::min(48.f, w * .23f);
    auto pair = [&](Id id, const char* title, const char* first, const char* second, bool ReferenceControls::* field) {
        property_key(title);
        const auto width = (w - caption - 4) / 2;
        const bool on = cfg.*field;
        label(id, PropertyBody, {left, y, caption, 29}, tr(title), 12);
        button(
            id + 1, PropertyBody, {left + caption, y, width, 29}, tr(first), [set, field] { set(field, false); }, !on);
        button(
            id + 2, PropertyBody, {left + caption + width + 4, y, width, 29}, tr(second),
            [set, field] { set(field, true); }, on);
        y += 34;
    };
    pair(29501, "placement.drag", "placement.move", "placement.rotate", &ReferenceControls::rotate_drag);
    pair(29504, "placement.click", "placement.none", "placement.moveCenter", &ReferenceControls::click_center);
    property_key("touch");
    label(29507, PropertyBody, {left, y, caption, 29}, tr("placement.touch"), 12);
    const auto touch_w = (w - caption) / 3;
    constexpr std::array touch_fields{&ReferenceControls::touch_move, &ReferenceControls::touch_scale,
                                      &ReferenceControls::touch_rotate};
    constexpr std::array touch_titles{"placement.move", "placement.scale", "placement.rotate"};
    constexpr std::array touch_icons{Glyph::Pan, Glyph::Zoom, Glyph::Rotate};
    for (std::size_t i = 0; i < 3; ++i) {
        const bool on = cfg.*touch_fields[i];
        const auto run = [set, field = touch_fields[i], on] { set(field, !on); };
        const Rect b{left + caption + touch_w * i, y, touch_w - 3, 29};
        if (touch_w < 61)
            icon(29508 + i, PropertyBody, b, touch_icons[i], tr(touch_titles[i]), run, on, true, 16);
        else
            button(29508 + i, PropertyBody, b, tr(touch_titles[i]), run, on);
    }
    y += 36;
    property_key("state");
    constexpr std::array actions{Glyph::Reset, Glyph::LeftFlip, Glyph::UpFlip};
    constexpr std::array tips{"transform.reset", "key_manager.flip_horizontally", "key_manager.flip_vertically"};
    for (std::size_t i = 0; i < 3; ++i)
        icon(
            29511 + i, PropertyBody, {left + i * (w + 4) / 3, y, (w - 8) / 3, 30}, actions[i], tr(tips[i]),
            [this, i] {
                if (i)
                    change_reference(i == 1 ? ReferenceChange::FlipX : ReferenceChange::FlipY, 0);
                else
                    reset_reference_transform();
            },
            i == 1 ? state->flip_horizontal : i == 2 && state->flip_vertical, true, 17);
    y += 35;
    property_key("quickAlign", true, tr("placement.alignHint"));
    const float side = std::min(w, 96.f);
    if (w < 182) {
        label(29550, PropertyBody, {left, y, w, 25}, tr("placement.quickAlign"), 12);
        y += 25;
    } else {
        label(29550, PropertyBody, {left, y + side / 2 - 23, w - side - 3, 23}, tr("placement.quickAlign"), 12);
        property_key("quickAlign");
        label(29551, PropertyBody, {left, y + side / 2, w - side - 3, 23}, "100% · 0°", 11);
    }
    anchor_grid(29552, PropertyBody, {left + (w - side) * (w < 182 ? .5f : 1.f), y, side, side}, state->aligned_to,
                tr("placement.alignHint"), [this](auto anchor) { align_reference(anchor); });
    y += side + 6;
    const auto label_width = std::min(82.f, w * .40f);
    property_key("center");
    label(center_picker - 1, PropertyBody, {left, y, label_width, 30}, tr("placement.center"), 12);
    dropdown(center_picker, PropertyBody, {left + label_width, y, w - label_width, 30},
             {tr("placement.free"), tr("placement.materialCenter"), tr("placement.canvasCenter"),
              tr("placement.topLeft"), tr("placement.top"), tr("placement.topRight"), tr("placement.left"),
              tr("placement.right"), tr("placement.bottomLeft"), tr("placement.bottom"), tr("placement.bottomRight")},
             state->center_choice, [this](auto i) { change_reference(ReferenceChange::Center, i); });
    y += 35;
    property_key("ratio");
    label(29514, PropertyBody, {left, y, w * .49f, 28}, tr("placement.percent"), 12);
    button(
        29515, PropertyBody, {left + w * .5f, y, w * .5f, 28}, tr("placement.ratio"),
        [set, linked = cfg.keep_ratio] { set(&ReferenceControls::keep_ratio, !linked); }, cfg.keep_ratio);
    y += 33;
    constexpr std::array fields{ReferenceChange::ScaleX, ReferenceChange::ScaleY, ReferenceChange::Angle,
                                ReferenceChange::PositionX, ReferenceChange::PositionY};
    constexpr std::array captions{"placement.horizontal", "placement.vertical", "placement.angle", "placement.x",
                                  "placement.y"};
    const auto values = numbers(reference_values(*state));
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto id = numeric_base + i * 4;
        const auto caption_text = tr(captions[i]);
        const auto field = fields[i];
        const auto position = i >= 3;
        const auto row_w = position ? (w - 6) / 2 : w;
        const auto x = left + (i == 4 ? row_w + 6 : 0.f);
        const auto text_w = position ? std::min(25.f, row_w * .28f) : std::min(48.f, row_w * .25f);
        const auto entry_w = position ? row_w - text_w : std::min(67.f, row_w * .34f);
        if (i != 4)
            property_key(captions[i]);
        label(id, PropertyBody, {x, y, text_w, 28}, caption_text, 12);
        if (!position) {
            Widget bar{
                id + 1, PropertyBody, Kind::Slider, {x + text_w, y, std::max(5.f, row_w - text_w - entry_w - 6), 28}};
            bar.minimum = i < 2 ? std::log2(.01) : -180.;
            bar.maximum = i < 2 ? 5. : 180.;
            bar.value = slider_position(i, values[i]);
            bar.tip = bar.accessible_name = caption_text;
            bar.on_event = [this, i, field](auto& scene, Id id, const ui::Event& e) {
                if (!free_transform || !free_transform->lighting())
                    return;
                if (e.type == Input::Change) {
                    const auto n = scene.get(id).value;
                    const auto value = std::round((i < 2 ? 100 * std::exp2(n) : n) * 10.) / 10.;
                    change_reference(field, value, !scene.captured());
                } else if ((e.type == Input::Up || e.type == Input::Cancel || e.type == Input::Blur) &&
                           free_transform->adjusting) {
                    finish_reference_transform();
                }
            };
            put(std::move(bar));
        }
        Widget entry{id + 2, PropertyBody,          Kind::TextField, {x + row_w - entry_w, y, entry_w, 28},
                     0,      number_text(values[i])};
        entry.tip = entry.accessible_name = caption_text;
        entry.on_event = [this, i, field](auto& scene, Id id, const ui::Event& e) {
            if (!free_transform || !free_transform->lighting() || !scene.contains(id) ||
                (e.type != Input::Blur &&
                 !(e.type == Input::KeyDown && (e.key == Key::Return || e.key == Key::Up || e.key == Key::Down))))
                return;
            auto text = scene.get(id).text;
            const auto old = numbers(reference_values(*free_transform))[i];
            const bool stepping = e.type == Input::KeyDown && e.key != Key::Return;
            const bool changed = text != number_text(old);
            if (!stepping && !changed)
                return;
            double value = old;
            std::istringstream input(text);
            input.imbue(std::locale::classic());
            if (changed && (!(input >> value) || !input.eof() || !std::isfinite(value))) {
                scene.set_text(id, number_text(old));
                message(tr("align.bad_pose"));
                return;
            }
            if (stepping)
                value += (e.key == Key::Up ? 1. : -1.) * (i == 2 ? .1 : 1.);
            if ((i < 2 && (value < .01 || value > 100000)) || std::abs(value) > 10000000) {
                scene.set_text(id, number_text(old));
                message(tr("align.bad_pose"));
                return;
            }
            change_reference(field, value);
            if (e.type == Input::KeyDown && !stepping)
                scene.focus(0);
        };
        put(std::move(entry));
        if (i != 3)
            y += 33;
    }
    property_key("fit");
    label(fit_picker - 1, PropertyBody, {left, y, label_width, 30}, tr("placement.adjust"), 12);
    dropdown(fit_picker, PropertyBody, {left + label_width, y, w - label_width, 30},
             {tr("placement.free"), tr("placement.canvasCenter"), tr("placement.fit"), tr("placement.cover"),
              tr("placement.width"), tr("placement.height"), tr("placement.stretch"), tr("placement.crop")},
             state->fit_choice, [this](auto i) { change_reference(ReferenceChange::Fit, i); });
    y += 35;
}
}  // namespace retas::studio
