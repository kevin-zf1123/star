#include "app.hpp"
#include "eraser_options.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
// Seamless, self-contained sources, also available without imported presets.
brush::Image paper(unsigned kind) {
    constexpr unsigned n = 128;
    auto mask = std::make_shared<brush::Mask>();
    mask->width = mask->height = n;
    mask->pixels.resize(n * n);
    std::uint32_t seed = 0x72453723;
    std::array<double, n * n> noise{};
    for (auto& v : noise) {
        seed = 1664525u * seed + 1013904223u;
        v = double(seed >> 8) / 16777215. - .5;
    }
    auto tap = [&](unsigned x, unsigned y) { return noise[(y % n) * n + (x % n)]; };
    for (unsigned y = 0; y < n; ++y)
        for (unsigned x = 0; x < n; ++x) {
            auto grain = tap(x, y);
            if (kind == 1) {
                const auto near = tap(x - 1, y) + tap(x + 1, y) + tap(x, y - 1) + tap(x, y + 1);
                grain = .53 * grain + .42 * near + .39 * tap(x / 4, y / 4);
            } else if (kind == 2) {
                const auto wave = [](int p) { return std::cos(p * std::numbers::pi / 4.); };
                grain = .22 * grain + .29 * wave(x) + .17 * wave(y) + .18 * wave(x) * wave(y);
            }
            mask->pixels[y * n + x] = std::uint8_t(std::clamp(std::lround(153 + 192 * grain), 0L, 255L));
        }
    return mask;
}
const auto& stocks() {
    static const std::array<PaperSource, 3> items{{{"@fine", "eraser.fine", paper(0)},
                                                   {"@rough", "eraser.rough", paper(1)},
                                                   {"@cloth", "eraser.cloth", paper(2)}}};
    return items;
}
brush::Image paper_for(const InputProfile& keys, std::string_view id) {
    if (id.empty())
        return {};
    for (auto& p : stocks())
        if (p.id == id)
            return p.image;
    auto* slot = keys.slot(id);
    if (slot && slot->owns_tip() && slot->options.ink_style && slot->options.ink_style->paper)
        return slot->options.ink_style->paper;
    throw std::invalid_argument("eraser.missing");
}
}  // namespace
std::vector<PaperSource> paper_sources(const InputProfile& keys) {
    std::vector<PaperSource> sources{{"", tr("eraser.noPaper"), {}}};
    for (const auto& item : stocks())
        sources.push_back({item.id, tr(item.title), item.image});
    for (const auto& s : keys.subtools)
        if (s.owns_tip() && s.options.ink_style && s.options.ink_style->paper)
            sources.push_back({s.id, display_title(s.title), s.options.ink_style->paper});
    return sources;
}
void apply_eraser_tip(const InputProfile& keys, StrokeOptions& o) {
    const auto& e = o.process.eraser_surface;
    if (o.tool != Tool::Eraser || !e.active() || o.paint_mask)
        return;
    auto tip = std::make_shared<brush::Style>();
    if (!e.tip.empty() && e.tip != "round") {
        auto* source = keys.slot(e.tip);
        if (!source || !source->owns_tip() || !source->options.ink_style || source->options.ink_style->tips.empty())
            throw std::invalid_argument("eraser.missing");
        auto& stamp = *source->options.ink_style;
        tip->tips = stamp.tips;
        tip->pattern_order = stamp.pattern_order;
        tip->rotation_source = stamp.rotation_source;
        tip->rotation_random = stamp.rotation_random;
    }
    tip->size = o.physical_width ? o.eraser.width_mm : o.eraser.width_px;
    tip->unit = o.physical_width ? 2 : 0;
    tip->blend = brush::Composite::Erase;
    tip->tip_color = false;
    tip->flow = e.flow * .01;
    tip->opacity = e.opacity * .01;
    tip->hardness = e.hardness * .01;
    tip->spacing = 0;
    tip->interval = e.spacing * .01;
    tip->angle = e.tip_angle;
    tip->thickness = e.thickness * .01;
    tip->paper = paper_for(keys, e.paper);
    tip->texture_scale = e.scale * .01;
    tip->texture_strength = e.strength * .01;
    tip->texture_mode = int(e.mode);
    tip->texture_angle = e.angle;
    tip->texture_reverse = e.reverse;
    tip->texture_each = e.each;
    tip->texture_stress = e.stress;
    tip->texture_brightness = e.brightness * .01;
    tip->texture_contrast = e.contrast * .01;
    auto pressure = [&](brush::Channel channel) {
        auto& curve = tip->control(channel);
        curve.flags = 16;
        curve.pressure.points = {{0, 0}, {1, 1}};
    };
    if (o.eraser.pressure_on)
        pressure(brush::Channel::Size);
    if (e.pressure)
        pressure(brush::Channel::Texture);
    tip->erase_all = o.process.erase_through;
    tip->erase_scope = o.process.erase_scope;
    tip->vector_erase = true;
    tip->erase_mode = o.eraser.vector_eraser_type == 2 ? 1 : o.eraser.vector_eraser_type == 1 ? 2 : 0;
    tip->erase_intersections_all = o.process.intersect_layers;
    tip->validate();
    o.ink_style = std::move(tip);
    o.ink_title = "@eraser.raster";
    o.tool = Tool::Ink;
}
void eraser_controls(App& a, const Subtool& slot, float w, float& y) {
    const auto key = slot.id;
    const bool material = slot.eraser_tip() && slot.route.empty();
    const bool routed = !slot.route.empty();
    if (material && !slot.options.ink_style)
        return;
    const auto& cfg = slot.options.process;
    auto tip = slot.options.ink_style;
    const bool through = material ? tip->erase_all : cfg.erase_through;
    auto set = [&a, key, material](auto update) {
        if (auto* s = a.keys.edit_slot(key)) {
            if (material) {
                if (a.active_tip() != s)
                    return;
                a.update_brush([&](brush::Style& style) { update(style); });
            } else {
                update(s->options.process);
                a.queue_input_settings();
                a.rebuild = true;
            }
        }
    };
    auto choice = [&](ui::Id id, const char* title, std::vector<std::string> labels, unsigned selected, auto fn) {
        a.property_key(title);
        a.label(id + 500, PropertyBody, {13, y, w, 23}, tr(title), 12);
        a.dropdown(id, PropertyBody, {12, y + 24, w, 31}, std::move(labels), selected, fn, true);
        y += 60;
    };
    auto toggle = [&](ui::Id id, const char* title, bool enabled, auto action) {
        a.property_key(title);
        a.button(id, PropertyBody, {12, y, w, 31}, tr(title), action, enabled);
        y += 36;
    };
    a.property_group("shelf.erase");
    toggle(28001, "brush.eraseStack", through, [set, through] {
        set([through](auto& s) {
            if constexpr (requires { s.erase_through; })
                s.erase_through = !through;
            else
                s.erase_all = !through;
        });
    });
    if (through) {
        choice(25494, "brush.eraseScope", {tr("brush.eraseLayer"), tr("brush.eraseGroup"), tr("brush.eraseAll")},
               unsigned(material ? tip->erase_scope : cfg.erase_scope), [set](auto n) {
                   if (n <= unsigned(EraseScope::All))
                       set([n](auto& s) { s.erase_scope = EraseScope(n); });
               });
    }
    if (a.project.active().document->data.dga || through || material) {
        const unsigned method = material ? (!tip->vector_erase     ? 0
                                            : tip->erase_mode == 1 ? 2
                                            : tip->erase_mode == 2 ? 1
                                                                   : 0)
                                : routed ? cfg.erase_method
                                         : unsigned(a.options.eraser.vector_eraser_type);
        choice(174, "brush.eraseMethod",
               {tr("inspector.erase_touched_portion"), tr("inspector.erase_whole_line"),
                tr("inspector.erase_to_intersection")},
               method, [&a, key, routed, material, set](auto n) {
                   if (n > 2)
                       return;
                   if (!material && !routed) {
                       a.options.eraser.vector_eraser_type = int(n);
                       if (auto* item = a.keys.edit_slot(key))
                           item->options.eraser.vector_eraser_type = int(n);
                   }
                   set([n](auto& s) {
                       if constexpr (requires { s.erase_method; })
                           s.erase_method = unsigned(n);
                       else {
                           s.vector_erase = true;
                           s.erase_mode = n == 2 ? 1 : n == 1 ? 2 : 0;
                       }
                   });
               });
        if (method == 2)
            toggle(25573, "brush.eraseRefer", material ? tip->erase_intersections_all : cfg.intersect_layers, [set] {
                set([](auto& s) {
                    if constexpr (requires { s.intersect_layers; })
                        s.intersect_layers = !s.intersect_layers;
                    else
                        s.erase_intersections_all = !s.erase_intersections_all;
                });
            });
    }
    if (material)
        return;
    const auto& surface = cfg.eraser_surface;
    auto change = [&a, key](auto update) {
        if (auto* s = a.keys.edit_slot(key)) {
            update(s->options.process.eraser_surface);
            a.queue_input_settings();
            a.rebuild = true;
        }
    };
    auto asset = [&](ui::Id id, const char* title, auto member) {
        std::vector<std::string> values, labels;
        const auto& active = surface.*member;
        unsigned chosen{};
        auto add = [&](std::string value, std::string text) {
            if (value == active)
                chosen = unsigned(values.size());
            values.push_back(std::move(value));
            labels.push_back(std::move(text));
        };
        if (member == &EraserSurface::tip) {
            add("", tr("eraser.native"));
            add("round", tr("eraser.round"));
            for (auto& s : a.keys.subtools)
                if (s.owns_tip() && s.options.ink_style && !s.options.ink_style->tips.empty())
                    add(s.id, display_title(s.title));
        } else
            for (auto& item : paper_sources(a.keys))
                add(item.id, item.title);
        if (!active.empty() && !chosen)
            add(active, tr("eraser.missing"));
        choice(id, title, std::move(labels), chosen, [change, member, values = std::move(values)](auto n) {
            if (n < values.size())
                change([&](auto& dest) {
                    dest.*member = values[n];
                    if (member == &EraserSurface::paper && !dest.paper.empty() && dest.tip.empty())
                        dest.tip = "round";
                    if (member == &EraserSurface::tip && dest.tip.empty())
                        dest.paper.clear();
                });
        });
    };
    auto value = [&](ui::Id id, const char* title, auto member, int lo, int hi, const char* suffix) {
        a.property_key(title);
        a.label(id + 500, PropertyBody, {13, y, w, 23}, tr(title) + "   " + std::to_string(surface.*member) + suffix,
                12);
        a.slider(id, PropertyBody, {12, y + 22, w, 25}, lo, hi, surface.*member,
                 [change, member](double v) { change([&](auto& s) { s.*member = int(std::lround(v)); }); });
        y += 50;
    };
    auto flag = [&](ui::Id id, const char* title, bool EraserSurface::* member) {
        toggle(id, title, surface.*member,
               [change, member] { change([member](auto& s) { s.*member = !(s.*member); }); });
    };
    a.property_group("eraser.raster");
    asset(28002, "eraser.tip", &EraserSurface::tip);
    asset(28003, "brush.texture", &EraserSurface::paper);
    if (!surface.active())
        return;
    value(28004, "brush.opacity", &EraserSurface::opacity, 0, 100, "%");
    value(28005, "brush.flow", &EraserSurface::flow, 0, 100, "%");
    value(28006, "brush.hardness", &EraserSurface::hardness, 0, 100, "%");
    value(28007, "brush.interval", &EraserSurface::spacing, 1, 200, "%");
    value(28008, "brush.thickness", &EraserSurface::thickness, 1, 100, "%");
    value(28009, "brush.angle", &EraserSurface::tip_angle, -360, 360, "°");
    if (surface.paper.empty())
        return;
    a.property_group("brush.texture");
    value(28010, "brush.texture_strength", &EraserSurface::strength, 0, 100, "%");
    flag(28011, "eraser.pressure", &EraserSurface::pressure);
    value(28012, "brush.scale", &EraserSurface::scale, 1, 1000, "%");
    value(28013, "brush.texture_angle", &EraserSurface::angle, -360, 360, "°");
    choice(28014, "brush.texture_mode",
           {tr("brush.standard"), tr("brush.blend.2"), tr("brush.subtract"), tr("brush.compare"), tr("brush.outline"),
            tr("brush.blend.14"), tr("brush.blend.9"), tr("brush.blend.3"), tr("brush.blend.20"), tr("brush.height")},
           surface.mode, [change](auto i) {
               if (i < 10)
                   change([i](auto& s) { s.mode = unsigned(i); });
           });
    value(28015, "brush.brightness", &EraserSurface::brightness, -100, 100, "%");
    value(28016, "brush.contrast", &EraserSurface::contrast, -100, 100, "%");
    flag(28017, "brush.reverse", &EraserSurface::reverse);
    flag(28018, "brush.each", &EraserSurface::each);
    flag(28019, "brush.stress", &EraserSurface::stress);
}
}  // namespace retas::studio
