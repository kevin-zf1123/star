#include "./app.hpp"
#include "../../tools/process_geometry.hpp"
#include "./eraser_options.hpp"
#include "retas/brush/cache.hpp"
#include "../../tools/brush/taper.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <locale>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace retas::studio {
namespace {
using brush::Style;
using ui::Id;
using ui::Widget;
using ui::Kind;
using Box = ui::Rect;
constexpr Id library_list = 3801, library_body = 3802;
constexpr Id property_base = Id{1} << 43;
std::string number(double v) {
    char t[48];
    std::snprintf(t, sizeof(t), "%.5g", v);
    return t;
}

void driver_toggle(brush::Dynamics& d, unsigned flag, bool diameter = false) {
    d.flags ^= flag;
    auto& path = flag == 16 ? d.pressure : flag == 32 ? d.tilt : d.speed;
    if (diameter && flag == 32 && (d.flags & flag) && path.points.empty()) {
        // Tilt curves use altitude: a flat pen is on the left, upright on the right.
        path.points = {{0, 1}, {1, 0}};
        if (d.tilt_min == 0 && d.tilt_max == 1) {
            d.tilt_min = 1;
            d.tilt_max = 1.5;
        }
    }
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

void copy_shape(Style& dst, const Style& src) {
    // Brush shape presets replace the nib, stroke, texture and spray. The
    // active tool keeps its own size, ink, color dynamics and stabilization.
    dst.tips = src.tips;
    dst.parked_tips = src.parked_tips;
    dst.missing_tip = src.missing_tip;
    dst.tip_color = src.tip_color;
    dst.cache = src.cache;
    dst.hardness = src.hardness;
    dst.thickness = src.thickness;
    dst.vertical = src.vertical;
    dst.angle = src.angle;
    dst.rotation_source = src.rotation_source;
    dst.rotation_random = src.rotation_random;
    dst.mirror_x = src.mirror_x;
    dst.mirror_y = src.mirror_y;
    dst.flow = src.flow;
    dst.adjust_flow = src.adjust_flow;
    dst.interval = src.interval;
    dst.spacing = src.spacing;
    dst.continuous = src.continuous;
    dst.ribbon = src.ribbon;
    dst.pattern_order = src.pattern_order;
    dst.darken_overlap = src.darken_overlap;
    dst.paper = src.paper;
    dst.texture_mode = src.texture_mode;
    dst.texture_scale = src.texture_scale;
    dst.texture_angle = src.texture_angle;
    dst.texture_strength = src.texture_strength;
    dst.texture_brightness = src.texture_brightness;
    dst.texture_contrast = src.texture_contrast;
    dst.texture_each = src.texture_each;
    dst.texture_reverse = src.texture_reverse;
    dst.texture_stress = src.texture_stress;
    dst.spray = src.spray;
    dst.particle_sync = src.particle_sync;
    dst.fixed_particles = src.fixed_particles;
    dst.particle_size = src.particle_size;
    dst.particles = src.particles;
    dst.bias = src.bias;
    dst.particle_rotation = src.particle_rotation;
    dst.particle_random = src.particle_random;
    dst.particle_unit = src.particle_unit;
    dst.particle_direction = src.particle_direction;
    dst.points = src.points;
    for (auto ch : {brush::Channel::Thickness, brush::Channel::Flow, brush::Channel::Interval, brush::Channel::Texture,
                    brush::Channel::Particle, brush::Channel::ParticleCount})
        dst.control(ch) = src.control(ch);
}
std::string brush_help(std::string_view key) {
    if (key == "brush.stabilization" || key == "brush.speed_control")
        return "detail.stabilityHint";
    if (key == "brush.dual" || key == "brush.dual_mode" || key == "brush.dual_rgb")
        return "detail.dualHint";
    if (key == "brush.link_size" || key == "brush.second_size")
        return "detail.linkHint";
    if (key == "brush.interval" || key == "brush.spacing")
        return "detail.spacingHint";
    if (key == "brush.tilt_max")
        return "brush.tilt_max_help";
    if (key == "brush.driver" || key == "brush.input" || key == "brush.floor")
        return "detail.dynamicsHint";
    if (key == "brush.flow" || key == "brush.adjust_flow")
        return "detail.flowHint";
    if (key == "brush.size" || key == "brush.fixed")
        return "detail.sizeHint";
    if (key == "brush.tip" || key == "detail.shape")
        return "detail.shapeHint";
    if (key == "brush.angle" || key == "brush.direction" || key == "brush.angle_jitter")
        return "detail.directionHint";
    if (key == "brush.spray" || key == "brush.particle" || key == "brush.count")
        return "detail.sprayHint";
    if (key.starts_with("brush.texture"))
        return "detail.textureHint";
    if (key == "brush.quality")
        return "detail.qualityHint";
    if (key == "brush.flick")
        return "detail.flickHint";
    return {};
}
}  // namespace

void App::brush_properties(float width, float& y) {
    auto* slot = keys.slot(keys.current(options.tool));
    const bool contour = slot && outline_pen(slot->target(), slot->options.process.output);
    auto* active = contour ? slot : active_tip();
    if (!active || (!contour && !active->options.ink_style)) {
        label(3860, PropertyBody, {12, y, width, 32}, tr("brush.loading"));
        y += 38;
        return;
    }
    auto& view = panels.layout.panels.at(panels.building);
    auto make_model = [&](const Style& s) {
        auto model = std::make_shared<BrushEditor>();
        model->id = active->id;
        model->style = s;
        model->input = view.dynamic_input;
        model->driver = view.dynamic_channel;
        model->taper_target = view.taper_target;
        return model;
    };
    auto first = make_model(contour ? outline_setting(active->options.process) : *active->options.ink_style);
    if (!contour) {
        property_group("shelf.brush");
        button(
            3860, PropertyBody, {12, y, width, 31}, tr("brush.library"), [this] { open_brushes(); }, false,
            brush_book.ready);
        y += 36;
    }
    // A single field definition supplies both the live inspector and the
    // library's private draft. The secondary nib has its own channel data.
    for (unsigned page : {0, 1, 6, 7, 4, 3, 2, 8})
        brush_fields(first, page, false, width, y);
    if (first->style.dual_enabled && first->style.dual) {
        auto second = make_model(*first->style.dual);
        for (unsigned page : {0, 7, 4, 3, 2})
            brush_fields(second, page, true, width, y);
    } else {
        Id disabled = property_base + 40000;
        for (const auto name : {"detail.dualTip", "detail.dualSpray", "detail.dualStroke", "detail.dualTexture"}) {
            property_group(name);
            property_key("enableDual", false, "detail.dualHint");
            button(disabled++, PropertyBody, {12, y, width, 30}, tr("detail.enableDual"),
                   [this, contour, id = active->id] {
                       auto enable = [](Style& s) {
                           if (!s.dual) {
                               auto next = std::make_shared<Style>(s);
                               next->dual_enabled = next->edge = false;
                               s.dual = std::move(next);
                               s.link_size = s.size;
                               s.link_unit = s.unit;
                           }
                           s.dual_enabled = true;
                           s.edge = false;
                       };
                       if (contour) {
                           auto* slot = keys.edit_slot(id);
                           if (!slot || keys.current(options.tool) != id || gesture || helper_drag)
                               return;
                           auto pen = outline_setting(slot->options.process);
                           enable(pen);
                           store_outline(slot->options.process, std::move(pen),
                                         project.active_id() ? owner_dpi() : 200.);
                           options.process = slot->options.process;
                           queue_input_settings();
                           rebuild = true;
                       } else
                           update_brush(enable);
                   });
            y += 35;
        }
    }
    for (unsigned page : {9, 11, 5, 10})
        brush_fields(first, page, false, width, y);
    property_group("shelf.ink");
}

void App::brush_fields(const std::shared_ptr<BrushEditor>& model, unsigned page, bool secondary, float width,
                       float& y) {
    auto& edit = *model;
    auto& style = edit.style;
    const Id view = panels.building;
    const bool live = view != 0;
    const auto body = live ? Id(PropertyBody) : library_body;
    const bool narrow = width < 380;
    const auto left = live ? 12.f : 0.f;
    const auto label_width = std::clamp(width * (narrow ? .43f : .34f), 46.f, 165.f);
    const auto field = std::max(45.f, width - label_width);
    Id id = live ? property_base + (secondary ? 16000 : 0) + page * 512 : 3880;
    const Id graph = live ? id + 500 : 3806;
    constexpr std::array pages{"brush.size",       "shelf.ink",        "brush.dynamics",     "brush.texture",
                               "shelf.correction", "brush.taper",      "brush.tint",         "brush.spray",
                               "detail.dualShape", "brush.water_edge", "brush.referenceTab", "brush.eraseTab"};
    if (live && !edit.join)
        property_group(secondary ? (page == 0   ? "detail.dualTip"
                                    : page == 7 ? "detail.dualSpray"
                                    : page == 4 ? "detail.dualStroke"
                                    : page == 3 ? "detail.dualTexture"
                                                : "detail.dualDynamics")
                                 : pages.at(page));
    // Live updates are published as immutable styles. A drag never mutates
    // either a stroke already on the canvas or the original of a copied tool.
    auto pull = [this, view, model, secondary] {
        if (!view)
            return;
        auto* item = keys.slot(model->id);
        if (model->join) {
            const auto& controls = item ? item->options.join_controls : options.join_controls;
            if (auto it = controls.find(*model->join); it != controls.end())
                model->style.control(brush::Channel::Size) = it->second;
            return;
        }
        if (item && outline_pen(item->target(), item->options.process.output)) {
            auto root = outline_setting(item->options.process);
            if (!secondary)
                model->style = std::move(root);
            else if (root.dual)
                model->style = *root.dual;
        } else if (item && item->options.ink_style) {
            const auto& root = item->options.ink_style;
            if (!secondary)
                model->style = *root;
            else if (root->dual)
                model->style = *root->dual;
        }
    };
    auto publish = [this, model, view, secondary](bool layout) {
        if (!view) {
            if (brush_editor != model)
                return;
            if (layout) {
                model->list_offset = scene().scroll_y(library_list);
                model->property_offset = scene().scroll_y(library_body);
            }
            model->dirty = true;
            model->confirm_delete = false;
            model->notice.clear();
            ++model->preview_request;
            rebuild |= layout;
            return;
        }
        if (!panels.layout.panels.contains(view) || gesture || helper_drag)
            return;
        const auto* item = keys.slot(keys.current(options.tool));
        if (model->join) {
            if ((item ? item->id != model->id || item->target() != Tool::Join
                      : !model->id.empty() || options.tool != Tool::Join))
                return;
            auto* slot = item ? keys.edit_slot(model->id) : nullptr;
            auto& controls = slot ? slot->options.join_controls : options.join_controls;
            controls[*model->join] = model->style.control(brush::Channel::Size);
            queue_input_settings();
            rebuild |= layout;
            return;
        }
        if (!item || item->id != model->id)
            return;
        if (outline_pen(item->target(), item->options.process.output)) {
            auto* slot = keys.edit_slot(item->id);
            if (!slot)
                return;
            auto pen = outline_setting(slot->options.process);
            if (secondary)
                pen.dual = std::make_shared<const Style>(model->style);
            else
                pen = model->style;
            store_outline(slot->options.process, std::move(pen), project.active_id() ? owner_dpi() : 200.);
            options.process = slot->options.process;
            queue_input_settings();
            rebuild |= layout;
            cursor_dirty = true;
            redraw(26808);
            return;
        }
        if (!item->owns_tip() || item->target() != Tool::Ink)
            return;
        update_brush(
            [&](Style& target) {
                if (secondary)
                    target.dual = std::make_shared<const Style>(model->style);
                else
                    target = model->style;
            },
            layout);
        redraw(26808);
    };
    std::map<std::string, unsigned, std::less<>> occurrences;
    auto begin = [&](std::string_view key) {
        if (!live)
            return;
        auto identity = std::string(key);
        if (edit.join)
            identity = "jointDynamics/" + std::to_string(unsigned(*edit.join)) + "/" + identity;
        const auto index = occurrences[identity]++;
        if (index)
            identity += "/" + std::to_string(index);
        const bool quick =
            !secondary && page != 8 &&
            (key == "brush.size" || key == "brush.opacity" || key == "brush.aa" || key == "brush.hardness" ||
             key == "brush.stabilization" || key == "brush.flick" || key == "brush.flow" || key == "brush.mix" ||
             key == "brush.blend" || key == "brush.pressure");
        property_key(identity, edit.join || quick, brush_help(key));
    };
    auto caption = [&](std::string_view name) {
        begin(name);
        label(id++, body, {left, y, label_width - 4, 29}, tr(name), narrow ? 11 : 13);
    };
    const auto* owner = keys.slot(model->id);
    const bool main_size = !secondary && !edit.join && page == 0 && owner;
    const bool size_locked = main_size && owner->size_locked;
    auto control = [&](std::string_view key, double value, double low, double high, double step,
                       std::function<void(double)> set) {
        caption(key);
        auto field_id = id++, slide_id = id++;
        const auto numeric = std::min(77.f, std::max(43.f, field * .32f));
        const bool diameter = main_size && key == "brush.size";
        const bool locked = diameter && size_locked;
        const float slide = std::max(0.f, field - numeric - 7);
        Widget entry{field_id, body, Kind::TextField, {left + width - numeric, y, numeric, 29}, 0, number(value)};
        entry.enabled = !locked;
        entry.accessible_name = tr(key);
        entry.on_event = [this, set, low, high, slide_id, step, publish, pull, live, diameter, model](auto& s, Id id, const auto& ev) {
            if (diameter && keys.size_locked(options.tool, model->id))
                return;
            const bool arrow = ev.type == ui::Input::KeyDown && (ev.key == ui::Key::Up || ev.key == ui::Key::Down);
            if (ev.type != ui::Input::Change && ev.type != ui::Input::Blur && !arrow)
                return;
            const auto slider = live ? panels.all(slide_id) : std::vector<Id>{slide_id};
            if (slider.empty() || !s.contains(slider.front()) || !s.contains(id))
                return;
            const auto previous = s.get(slider.front()).value;
            if (ev.type == ui::Input::Blur) {
                s.set_text(id, number(previous));
                return;
            }
            double v{};
            std::istringstream input(s.get(id).text);
            input.imbue(std::locale::classic());
            if (arrow)
                v = std::clamp(previous + (ev.key == ui::Key::Up ? step : -step), low, high);
            else if (!(input >> v) || !input.eof() || !std::isfinite(v) || v < low || v > high)
                return;
            pull();
            set(v);
            publish(false);
            if (arrow)
                s.set_text(id, number(v));
            for (auto fid : slider)
                if (s.contains(fid))
                    s.set_value(fid, v);
        };
        put(std::move(entry));
        // Keep the size caption, numeric field, slider and lock pinned as one property.
        if (live && diameter)
            property_key(key);
        auto bar = diameter ? ui::Rect{left, y + 31, width - 34, 26} : ui::Rect{left + label_width, y, slide, 29};
        slider(slide_id, body, bar, low, high, value,
               [this, set, step, field_id, low, high, publish, pull, live, diameter, model](auto v) {
                   if (diameter && keys.size_locked(options.tool, model->id))
                       return;
                   const auto next = std::clamp(std::round(v / step) * step, low, high);
                   pull();
                   set(next);
                   publish(false);
                   if (live)
                       sync_text(field_id, number(next));
                   else
                       scene().set_text(field_id, number(next));
               }, !locked);
        if (diameter)
            put(size_lock_button(live ? SizeLock : LibrarySizeLock, body, {left + width - 30, y + 31, 30, 28}, model->id));
        y += diameter ? 61 : 35;
    };
    auto number_field = [&](std::string_view key, double Style::* member, double lo = 0, double hi = 100,
                            double factor = 100, double spacing = 1) {
        const auto v = style.*member * factor;
        control(key, v, std::min(lo, v), std::max(hi, v), spacing,
                [model, member, factor](double n) { model->style.*member = n / factor; });
    };
    auto choose = [&](std::string_view key, std::vector<std::string> names, std::size_t current,
                      std::function<void(std::size_t)> set) {
        caption(key);
        const bool navigation = key == "brush.driver" || key == "brush.input" || key == "brush.taper_target";
        const bool size_unit = main_size && key == "pen.unit";
        dropdown(
            id++, body, {left + label_width, y, field, 29}, std::move(names), current,
            [this, view, model, set, publish, pull, navigation, size_unit](auto n) {
                if (size_unit && keys.size_locked(options.tool, model->id))
                    return;
                pull();
                set(n);
                if (!navigation) {
                    publish(true);
                    return;
                }
                if (view) {
                    auto& pane = panels.layout.panels.at(view);
                    if (model->join)
                        pane.join_axis = model->input;
                    else {
                        pane.dynamic_channel = model->driver;
                        pane.dynamic_input = model->input;
                        pane.taper_target = model->taper_target;
                    }
                }
                rebuild = true;
            },
            true, !(size_unit && size_locked));
        y += 35;
    };
    auto toggle = [&](std::string_view key, bool Style::* member) {
        choose(key, {tr("dialogs.off"), tr("dialogs.on")}, style.*member,
               [model, member](auto i) { model->style.*member = bool(i); });
    };
    auto hint = [&](std::string text) {
        if (live)
            property_key("info/" + std::to_string(id), false);
        label(id++, body, {left, y, width, 28}, std::move(text), 12);
        y += 32;
    };
    auto shape_sources = [&](bool tips_only) {
        std::vector<std::string> names{tr("brush.second_current"), tr("detail.round")};
        std::vector<std::shared_ptr<const Style>> candidates;
        for (const auto& item : keys.subtools)
            if (item.owns_tip() && item.options.ink_style && (!tips_only || !item.options.ink_style->tips.empty())) {
                names.push_back(display_title(item.title));
                candidates.push_back(item.options.ink_style);
            }
        choose(tips_only ? "brush.tip" : "detail.shape", std::move(names), 0,
               [model, tips_only, candidates = std::move(candidates)](std::size_t n) {
                   if (!n)
                       return;
                   auto& target = model->style;
                   const auto source = n == 1 ? std::make_shared<const Style>() : candidates.at(n - 2);
                   if (tips_only) {
                       target.tips = source->tips;
                       target.parked_tips = source->parked_tips;
                       target.missing_tip = source->missing_tip;
                       target.tip_color = source->tip_color;
                       target.cache = source->cache;
                       if (target.tips.empty())
                           target.ribbon = false;
                   } else
                       copy_shape(target, *source);
               });
    };
    const auto dpi = project.active_id() ? owner_dpi() : 144.;
    constexpr std::array<const char*, 9> units{"px", "cm", "mm", "in", "pc", "pt", "Q", "pt (TeX)", "pt (Didot)"};
    auto length = [&](std::string_view key, double Style::* member, int Style::* unit) {
        number_field(key, member, member == &Style::particle_size ? .01 : 0, 1000, 1, .01);
        choose("pen.unit", {units.begin(), units.end()}, style.*unit, [model, dpi, member, unit](auto i) {
            auto& current = model->style;
            Style from, to;
            from.size = current.*member;
            from.unit = current.*unit;
            to.unit = int(i);
            to.size = 1;
            current.*member = from.pixels(dpi) / to.pixels(dpi);
            current.*unit = int(i);
        });
    };
    if (page == 0) {
        if (!secondary) {
            const auto zoom =
                project.active_id() && !paper.empty() ? paper.w / project.active().document->data.base.width() : 1.;
            choose("pen.unit", {units.begin(), units.end()}, style.unit, [model, dpi, zoom](auto i) {
                auto& s = model->style;
                const auto size = s.pixels(dpi, zoom);
                s.unit = int(i);
                s.size = 1;
                s.size = size / s.pixels(dpi, zoom);
            });
            number_field("brush.size", &Style::size, .01, 2000 * style.size / style.pixels(dpi), 1,
                         style.unit ? .01 : .1);

            if (live) {
                choose("brush.pressure", {tr("dialogs.off"), tr("dialogs.on")},
                       bool(style.control(brush::Channel::Size).flags & 16), [model](auto i) {
                           auto& d = model->style.control(brush::Channel::Size);
                           if (bool(d.flags & 16) != bool(i))
                               driver_toggle(d, 16);
                       });
                toggle("brush.fixed", &Style::fixed_size);
                toggle("brush.minimum_pixel", &Style::minimum_pixel);
                property_group("brush.aa");
                choose("brush.aa", {tr("brush.off"), tr("brush.light"), tr("brush.medium"), tr("brush.strong")},
                       style.aa, [model](auto i) { model->style.aa = int(i); });
                choose("brush.quality",
                       {tr("brush.quality.high"), tr("brush.quality.medium"), tr("brush.quality.low"),
                        tr("brush.quality.auto")},
                       style.quality, [model](auto i) { model->style.quality = int(i); });
                property_group("detail.shape");
                shape_sources(false);
                property_group("brush.tip");
            }
        }
        if (live) {
            if (!style.tip_list().empty())
                choose("brush.tipMode", {tr("detail.round"), tr("brush.materialTip")}, !style.tips.empty(),
                       [model](auto i) { model->style.pattern_enabled(i != 0); });
            shape_sources(true);
        }
        number_field("brush.hardness", &Style::hardness);
        number_field("brush.thickness", &Style::thickness, 1);
        number_field("brush.angle", &Style::angle, -360, 360, 1);
        auto source = style.rotation_source;
        choose("brush.direction", {tr("brush.constant"), tr("brush.tilt"), tr("brush.rotation"), tr("brush.stroke")},
               source & 16   ? 1
               : source & 32 ? 2
               : source & 64 ? 3
                             : 0,
               [model](auto n) {
                   auto& src = model->style.rotation_source;
                   src = (src & ~112u) | (n ? 8u << n : 0);
               });
        if (!live) {
            choose("brush.aa", {tr("brush.off"), tr("brush.light"), tr("brush.medium"), tr("brush.strong")}, style.aa,
                   [model](auto i) { model->style.aa = int(i); });
            toggle("brush.fixed", &Style::fixed_size);
            toggle("brush.minimum_pixel", &Style::minimum_pixel);
        }
        toggle("brush.vertical", &Style::vertical);
        choose("brush.random", {tr("dialogs.off"), tr("dialogs.on")}, bool(style.rotation_source & 128),
               [model](auto i) {
                   auto& source = model->style.rotation_source;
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
                   {tr("brush.repeat"), tr("brush.pingpong"), tr("brush.hold_last"), tr("brush.random"),
                    tr("brush.once"), tr("brush.shuffle")},
                   style.pattern_order, [model](auto i) { model->style.pattern_order = unsigned(i); });
            auto mirror = [&](std::string_view key, unsigned Style::* member) {
                choose(key, {tr("dialogs.off"), tr("dialogs.on"), tr("brush.random"), tr("brush.turn_flip")},
                       style.*member, [model, member](auto i) { model->style.*member = unsigned(i); });
            };
            mirror("brush.mirror_x", &Style::mirror_x);
            mirror("brush.mirror_y", &Style::mirror_y);
        }
        if (live) {
            number_field("brush.flow", &Style::flow);
            toggle("brush.adjust_flow", &Style::adjust_flow);
            return;
        }
        const auto stats = brush::tip_cache_stats(style);
        auto estimate = tr("brush.cacheInfo") + std::to_string(stats.entries) + "  ·  " +
                        number(double(stats.bytes) / 1048576.) + " MiB";
        if (stats.hits + stats.misses)
            estimate += "  ·  " + tr("brush.hitRatio") +
                        std::to_string(std::lround(100. * double(stats.hits) / (stats.hits + stats.misses))) + "%";
        label(25551, body, {0, y, width, 25}, estimate, 12);
        y += 28;
        const bool active = brush_book.baking.valid();
        button(
            25552, body, {0, y, (width - 5) / 2, 31}, tr(active ? "brush.cacheWorking" : "brush.cacheBuild"),
            [this, model, dpi] {
                if (brush_editor != model || brush_book.baking.valid())
                    return;
                auto& e = *model;
                e.property_offset = scene().scroll_y(library_body);
                brush_book.baking_id = e.id;
                brush_book.baking_revision = e.preview_request;
                brush_book.baking = std::async(std::launch::async, [style = e.style, dpi]() mutable {
                    brush::bake_tip_cache(style, dpi);
                    return std::move(style);
                });
                rebuild = true;
            },
            false, !active && !brush_book.protected_file, tr("brush.cacheTip"));
        button(
            25553, body, {(width + 5) / 2, y, (width - 5) / 2, 31}, tr("brush.cacheClear"),
            [this, model, publish] {
                auto& e = *model;
                e.property_offset = scene().scroll_y(library_body);
                brush::clear_tip_cache(e.style);
                publish(true);
                e.notice = tr("brush.cacheCleared");
                rebuild = true;
            },
            false, !active && !brush_book.protected_file);
        y += 36;
        hint(style.missing_tip    ? tr("brush.source_missing")
             : style.tips.empty() ? tr("brush.procedural")
                                  : tr("brush.tips") + std::to_string(style.tips.size()));
    } else if (page == 1) {
        choose("brush.blend", blend_labels(), blend_row(style.blend),
               [model](auto n) { model->style.blend = blend_value(n); });
        number_field("brush.opacity", &Style::opacity);
        if (!live) {
            number_field("brush.flow", &Style::flow);
            toggle("brush.darken", &Style::darken_overlap);
        }
        toggle("brush.mix", &Style::mix);
        if (style.mix) {
            choose("brush.mix_type", {tr("brush.mix_paint"), tr("brush.mix_bleed"), tr("brush.mix_glaze")},
                   style.water_mode, [model](auto i) { model->style.water_mode = int(i); });
            number_field("brush.ink", &Style::ink);
            if (style.water_mode != 2)
                number_field("brush.ink_density", &Style::ink_density);
            number_field("brush.extension", &Style::extension);
            choose("brush.mix_space", {tr("brush.standard"), tr("brush.perceived")}, style.color_mix,
                   [model](auto i) { model->style.color_mix = int(i); });
            if (style.color_mix == 1)
                choose(
                    "brush.luminance",
                    {tr("brush.off"), tr("brush.light"), tr("brush.medium"), tr("brush.strong"), tr("brush.maximum")},
                    style.luminance, [model](auto i) { model->style.luminance = int(i); });
            if (style.water_mode == 1) {
                choose("brush.width_mode", {tr("brush.auto"), tr("brush.constant")}, style.blur_fixed,
                       [model](auto i) { model->style.blur_fixed = bool(i); });
                if (style.blur_fixed)
                    length("brush.blur", &Style::blur, &Style::blur_unit);
                choose("brush.blur_quality", {tr("brush.standard"), tr("brush.high")}, style.blur_quality,
                       [model](auto i) { model->style.blur_quality = bool(i); });
            }
        }
        if (!live)
            toggle("brush.continuous", &Style::continuous);
        if (!live && style.continuous && !style.timed())
            hint(tr("brush.timer_unavailable"));
    } else if (page == 2) {
        if (!edit.join)
            choose("brush.driver",
                   {tr("brush.size"), tr("brush.flow"), tr("brush.opacity"), tr("brush.thickness"),
                    tr("brush.interval"), tr("brush.ink"), tr("brush.ink_density"), tr("brush.texture_strength"),
                    tr("brush.blur"), tr("brush.secondary"), tr("brush.hue"), tr("brush.saturation"), tr("brush.value"),
                    tr("brush.particle"), tr("brush.count")},
                   edit.driver, [model](auto i) {
                       model->driver = unsigned(i);
                       model->node.reset();
                   });
        choose("brush.input", {tr("brush.pressure"), tr("brush.tilt"), tr("brush.speed"), tr("brush.random")},
               edit.input, [model](auto i) {
                   model->input = unsigned(i);
                   model->node.reset();
               });
        auto flag = 16u << edit.input;
        auto& effect = style.dynamics.at(edit.driver);
        choose("brush.enabled", {tr("dialogs.off"), tr("dialogs.on")}, bool(effect.flags & flag),
               [model, flag](auto i) {
                   auto& e = *model;
                   auto& d = e.style.dynamics.at(e.driver);
                   if (bool(d.flags & flag) != bool(i))
                       driver_toggle(d, flag, e.driver == unsigned(brush::Channel::Size));
               });
        control("brush.floor", minimum(edit) * 100, 0, 100, 1,
                [model](double value) { minimum(*model) = value / 100; });
        if (edit.input == 1) {
            const double maximum = effect.tilt_max * 100;
            control("brush.tilt_max", maximum, std::min(100., maximum), std::max(1000., maximum), 1,
                    [model](double value) { model->style.dynamics.at(model->driver).tilt_max = value / 100; });
        }
        if (edit.input != 3) {
            begin("brush.dynamics");
            Widget chart{graph, body, Kind::Canvas, {left, y, width, 164}};
            chart.accessible_name = tr("brush.dynamics");
            chart.paint = [this, model](auto& p, Box b) {
                if (!model)
                    return;
                auto theme = ui::palette(scene().theme());
                p.box(b, theme.background, 8, theme.edge, 1);
                b = b.inset(12);
                auto& g = response(*model);
                auto point = [&](double u, double v) {
                    return ui::Point{float(b.x + b.w * u), float(b.y + b.h * (1 - v))};
                };
                for (double f : {.25, .50, .75}) {
                    p.line(point(f, 0), point(f, 1), theme.edge);
                    p.line(point(0, f), point(1, f), theme.edge);
                }
                auto at = [&](double t) {
                    const bool angled = model->input == 1 && model->driver == unsigned(brush::Channel::Size);
                    return point(t, g.points.empty() ? (angled ? 1 - t : t) : g.value(t));
                };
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
            chart.on_event = [model, publish, pull](auto& s, Id id, const auto& ev) {
                pull();
                auto& edit = *model;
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
                if (points.size() < 2 && edit.input == 1 && edit.driver == unsigned(brush::Channel::Size))
                    points = {{0, 1}, {1, 0}};
                else if (points.size() < 2)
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
                        publish(false);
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
                publish(false);
                s.invalidate(id);
            };
            put(std::move(chart));
            y += 170;
            if (edit.input == 1)
                hint(tr("brush.tilt_axis"));
            hint(tr("brush.graph_help"));
        }
    } else if (page == 3) {
        auto sources = paper_sources(keys);
        auto current = std::ranges::find(sources, style.paper, &PaperSource::image);
        auto selected = std::size_t(current - sources.begin());
        if (current == sources.end())
            sources.push_back({{}, tr("eraser.embedded"), style.paper});
        std::vector<std::string> titles;
        for (auto& source : sources)
            titles.push_back(source.title);
        choose("brush.texture", std::move(titles), selected, [model, sources = std::move(sources)](auto n) {
            auto& s = model->style;
            if (!s.paper && n && !s.texture_strength) {
                s.texture_strength = .75;
                s.texture_mode = 1;
            }
            s.paper = sources.at(n).image;
        });
        if (style.paper) {
            hint(std::to_string(style.paper->width) + " × " + std::to_string(style.paper->height));
            number_field("brush.scale", &Style::texture_scale, 1, 1000);
            number_field("brush.texture_angle", &Style::texture_angle, -360, 360, 1);
            choose("brush.texture_mode",
                   {tr("brush.standard"), tr("brush.blend.2"), tr("brush.subtract"), tr("brush.compare"),
                    tr("brush.outline"), tr("brush.blend.14"), tr("brush.blend.9"), tr("brush.blend.3"),
                    tr("brush.blend.20"), tr("brush.height")},
                   style.texture_mode, [model](auto i) { model->style.texture_mode = int(i); });
            number_field("brush.texture_strength", &Style::texture_strength);
            number_field("brush.brightness", &Style::texture_brightness, -100, 100);
            number_field("brush.contrast", &Style::texture_contrast, -100, 100);
            toggle("brush.reverse", &Style::texture_reverse);
            toggle("brush.each", &Style::texture_each);
            toggle("brush.stress", &Style::texture_stress);
        } else
            hint(tr("brush.no_paper"));
    } else if (page == 4) {
        if (!secondary) {
            control("brush.stabilization", style.stabilization, 0, std::max(100, style.stabilization), 1,
                    [model](auto n) { model->style.stabilization = int(std::round(n)); });
            toggle("brush.speed_control", &Style::stabilize_by_speed);
            if (style.stabilize_by_speed)
                choose("brush.stabilizer_mode", {tr("brush.displacement"), tr("brush.directional_speed")},
                       unsigned(style.adaptive_window), [model](auto i) { model->style.adaptive_window = i != 0; });
            toggle("brush.measure_speed", &Style::adjust_velocity);
            control("brush.flick", style.flick, 0, std::max(10, style.flick), 1,
                    [model](auto n) { model->style.flick = int(std::round(n)); });
            toggle("brush.sharpen", &Style::sharpen);
            toggle("brush.correct", &Style::correct);
            if (style.correct) {
                control("brush.correct_level", style.correction, 0, std::max(100, style.correction), 1,
                        [model](auto n) { model->style.correction = int(std::round(n)); });
                toggle("brush.correct_speed", &Style::correct_speed);
                toggle("brush.correct_view", &Style::correct_view);
                toggle("brush.correct_bezier", &Style::correct_bezier);
                hint(tr("brush.correct_help"));
            }
            if (live)
                property_group("brush.path");
        }
        choose("brush.spacing", {tr("brush.manual"), tr("brush.loose"), tr("brush.medium"), tr("brush.dense")},
               style.spacing, [model](auto n) { model->style.spacing = int(n); });
        number_field("brush.interval", &Style::interval, .01, 500, 100, .1);
        if (!live) {
            toggle("brush.adjust_flow", &Style::adjust_flow);
            toggle("brush.minimum_pixel", &Style::minimum_pixel);
        } else {
            toggle("brush.continuous", &Style::continuous);
            toggle("brush.darken", &Style::darken_overlap);
            if (style.continuous && !style.timed())
                hint(tr("brush.timer_unavailable"));
        }
    } else if (page == 5) {
        choose("brush.taper_type", {tr("brush.taper_length"), tr("brush.taper_ratio"), tr("brush.taper_fade")},
               style.taper_type, [model](auto i) { model->style.taper_type = int(i); });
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
        constexpr std::pair<int, const char*> targets[] = {
            {1001, "brush.size"},      {1011, "brush.opacity"},     {1021, "brush.flow"},
            {1041, "brush.interval"},  {1051, "brush.thickness"},   {112, "brush.texture_strength"},
            {1082, "brush.ink"},       {1084, "brush.ink_density"}, {1093, "brush.blur"},
            {1100, "brush.secondary"}, {1104, "brush.hue"},         {1106, "brush.saturation"},
            {1108, "brush.value"},     {1132, "brush.particle"},    {1134, "brush.count"}};
        std::vector<std::string> choices;
        for (auto [code, name] : targets)
            choices.push_back((style.taper.contains(code) ? "✓  " : "") + tr(name));
        choose("brush.taper_target", std::move(choices), edit.taper_target,
               [model](auto n) { model->taper_target = unsigned(n); });
        const auto target = targets[edit.taper_target].first;
        choose("brush.enabled", {tr("dialogs.off"), tr("dialogs.on")}, style.taper.contains(target),
               [model, target](auto n) {
                   auto& values = model->style.taper;
                   if (n)
                       values.try_emplace(target, 0);
                   else
                       values.erase(target);
               });
        if (auto k = style.taper.find(target); k != style.taper.end()) {
            control("brush.taper_min", 100 * k->second, 0, 100, 1,
                    [model, target](double value) { model->style.taper[target] = value / 100.; });
        }
        if (!narrow)
            hint(tr("brush.taper_help"));
    } else if (page == 6) {
        choose("brush.tint_target", {tr("brush.both_colors"), tr("brush.primary_color"), tr("brush.secondary_color")},
               style.color_target, [model](auto i) { model->style.color_target = int(i); });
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
    } else if (page == 7) {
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
            choose("brush.direction", {tr("brush.constant"), tr("brush.tip"), tr("brush.stroke"), tr("brush.radial")},
                   dir & 256   ? 1
                   : dir & 64  ? 2
                   : dir & 512 ? 3
                               : 0,
                   [model](auto i) {
                       auto& flags = model->style.particle_direction;
                       flags = (flags & ~(256u | 64u | 512u)) | (i == 1 ? 256u : i == 2 ? 64u : i == 3 ? 512u : 0u);
                   });
            choose("brush.random", {tr("dialogs.off"), tr("dialogs.on")}, bool(dir & 128), [model](auto i) {
                auto& flags = model->style.particle_direction;
                flags = (flags & ~128u) | (i ? 128u : 0u);
            });
            if (dir & 128)
                number_field("brush.angle_jitter", &Style::particle_random);
        }
    } else if (page == 8) {
        auto set_second = [model](const Style& other) {
            auto& s = model->style;
            auto next = std::make_shared<Style>(other);
            next->dual.reset();
            next->dual_enabled = next->edge = false;
            s.dual = std::move(next);
            s.link_size = s.size;
            s.link_unit = s.unit;
        };
        choose("brush.dual", {tr("dialogs.off"), tr("dialogs.on")}, style.dual_enabled, [model, set_second](auto n) {
            auto& s = model->style;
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
            choose("brush.second_tip", std::move(names), 0,
                   [set_second, model, live, items = std::move(items)](std::size_t i) {
                       if (!i)
                           return;
                       if (!live) {
                           set_second(*items.at(i - 1));
                           return;
                       }
                       auto next = std::make_shared<Style>(*model->style.dual);
                       copy_shape(*next, *items.at(i - 1));
                       model->style.dual = std::move(next);
                   });
            choose("brush.dual_mode",
                   {tr("brush.standard"), tr("brush.blend.2"), tr("brush.blend.12"), tr("brush.subtract"),
                    tr("brush.blend.1"), tr("brush.blend.7"), tr("brush.blend.8"), tr("brush.blend.14"),
                    tr("brush.blend.9"), tr("brush.blend.3"), tr("brush.blend.4"), tr("brush.blend.20"),
                    tr("brush.height_linear")},
                   style.dual_mode, [model](auto i) { model->style.dual_mode = int(i); });
            toggle("brush.dual_rgb", &Style::dual_rgb);
            choose("brush.link_size", {tr("dialogs.off"), tr("dialogs.on")}, style.dual_link, [model](auto n) {
                auto& s = model->style;
                s.dual_link = bool(n);
                s.link_size = s.size;
                s.link_unit = s.unit;
            });
            auto second = [model](auto mutate) {
                auto& parent = model->style;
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
            control("brush.second_size", shown, std::min(.01, shown), std::max(shown, 500.), .01,
                    [second, factor](double n) { second([&](Style& s) { s.size = n * factor; }); });
            choose("pen.unit", {units.begin(), units.end()}, tip.unit, [second, dpi](auto i) {
                second([&](Style& s) {
                    auto size = s.pixels(dpi);
                    s.unit = int(i);
                    s.size = 1;
                    s.size = size / s.pixels(dpi);
                });
            });
            if (live) {
                choose("brush.aa", {tr("brush.off"), tr("brush.light"), tr("brush.medium"), tr("brush.strong")}, tip.aa,
                       [second](auto i) { second([&](Style& s) { s.aa = int(i); }); });
                return;
            }
            choose("brush.continuous", {tr("dialogs.off"), tr("dialogs.on")}, tip.continuous,
                   [second](auto n) { second([&](Style& s) { s.continuous = bool(n); }); });
            if (tip.colored_tips())
                choose("brush.tip_color", {tr("dialogs.off"), tr("dialogs.on")}, tip.tip_color,
                       [second](auto n) { second([&](Style& s) { s.tip_color = bool(n); }); });
            if (!tip.tips.empty())
                choose("brush.ribbon", {tr("dialogs.off"), tr("dialogs.on")}, tip.ribbon,
                       [second](auto n) { second([&](Style& s) { s.ribbon = bool(n); }); });
            control("brush.flow", tip.flow * 100, 0, 100, 1,
                    [second](double n) { second([&](Style& s) { s.flow = n / 100; }); });
            control("brush.hardness", tip.hardness * 100, 0, 100, 1,
                    [second](double n) { second([&](Style& s) { s.hardness = n / 100; }); });
            control("brush.thickness", tip.thickness * 100, 1, std::max(100., tip.thickness * 100), 1,
                    [second](double n) { second([&](Style& s) { s.thickness = n / 100; }); });
            control("brush.angle", tip.angle, -360, 360, 1,
                    [second](double n) { second([&](Style& s) { s.angle = n; }); });
            choose("brush.spacing", {tr("brush.manual"), tr("brush.loose"), tr("brush.medium"), tr("brush.dense")},
                   tip.spacing, [second](auto n) { second([&](Style& s) { s.spacing = int(n); }); });
            if (!tip.spacing)
                control("brush.interval", tip.interval * 100, .01, std::max(500., tip.interval * 100), .1,
                        [second](double n) { second([&](Style& s) { s.interval = n / 100; }); });
        }
    } else if (page == 10) {
        toggle("brush.snapMenu", &Style::snap);
        toggle("brush.snapLines", &Style::vector_magnet);
        if (style.vector_magnet)
            number_field("brush.snapDistance", &Style::magnet_power, 0, 100, 100, 1);
        toggle("brush.referenceInk", &Style::limit_reference);
        if (style.limit_reference) {
            toggle("brush.centerLimit", &Style::reference_center);
            number_field("studioTools.tolerance", &Style::reference_tolerance, 0, 100, 100, .1);
            toggle("brush.adjustBound", &Style::expand_reference);
            if (style.expand_reference) {
                const double range = 256. / brush::pixels_in(1, style.reference_unit, dpi);
                number_field("studioTools.grow", &Style::reference_growth, -range, range, 1,
                             style.reference_unit ? .01 : 1);
                choose("pen.unit", {units.begin(), units.end()}, style.reference_unit, [model, dpi](auto i) {
                    auto& s = model->style;
                    s.reference_growth =
                        brush::pixels_in(s.reference_growth, s.reference_unit, dpi) / brush::pixels_in(1, int(i), dpi);
                    s.reference_unit = int(i);
                });
                choose("brush.boundShape",
                       {tr("studioTools.square"), tr("studioTools.round"), tr("studioTools.darkest")},
                       style.reference_method, [model](auto i) { model->style.reference_method = int(i); });
            }
            hint(tr("brush.boundHelp"));
        }
    } else if (page == 11) {
        bool erase = style.blend == brush::Composite::Erase || style.blend == brush::Composite::CompareErase;
        choose("brush.eraseTab", {tr("dialogs.off"), tr("brush.blend.27"), tr("brush.blend.35")},
               !erase                                   ? 0
               : style.blend == brush::Composite::Erase ? 1
                                                        : 2,
               [model](auto n) {
                   auto& s = model->style;
                   s.blend = n == 0   ? brush::Composite::Normal
                             : n == 1 ? brush::Composite::Erase
                                      : brush::Composite::CompareErase;
               });
        if (erase) {
            toggle("brush.eraseStack", &Style::erase_all);
            if (style.erase_all)
                choose("brush.eraseScope", {tr("brush.eraseLayer"), tr("brush.eraseGroup"), tr("brush.eraseAll")},
                       unsigned(style.erase_scope), [model](auto n) { model->style.erase_scope = EraseScope(n); });
            if (!style.erase_all)
                toggle("brush.eraseVector", &Style::vector_erase);
            if (style.vector_erase || style.erase_all) {
                choose("brush.eraseMethod",
                       {tr("inspector.erase_touched_portion"), tr("inspector.erase_to_intersection"),
                        tr("inspector.erase_whole_line")},
                       style.vector_erase ? style.erase_mode : 0, [model](auto n) {
                           auto& s = model->style;
                           s.vector_erase = true;
                           s.erase_mode = int(n);
                       });
                if (style.vector_erase && style.erase_mode == 1)
                    toggle("brush.eraseRefer", &Style::erase_intersections_all);
            } else
                hint(tr("brush.eraseFallback"));
        }
    } else {
        choose("brush.water_edge", {tr("dialogs.off"), tr("dialogs.on")}, style.edge, [model](auto n) {
            auto& s = model->style;
            s.edge = bool(n);
            if (n)
                s.dual_enabled = false;
        });
        if (style.edge) {
            choose("brush.edge_mode", {tr("brush.standard"), tr("brush.vivid")}, style.edge_mode,
                   [model](auto n) { model->style.edge_mode = int(n); });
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
    if (!live && (page == 8 || page == 9) && !narrow)
        hint(tr("brush.separate"));
}
}  // namespace retas::studio
