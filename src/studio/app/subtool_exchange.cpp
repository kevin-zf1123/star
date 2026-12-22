#include "app.hpp"
#include "eraser_options.hpp"
#include "../../tools/tool_parameters.hpp"
#include "../../io/brush/sut_catalog.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <utility>

namespace retas::studio {
std::optional<unsigned> property_parameter(std::string_view key) {
    auto slash = key.find('/');
    if (slash == key.npos)
        return std::nullopt;
    auto group = key.substr(0, slash);
    key.remove_prefix(slash + 1);
    if (key.starts_with("toolParam.")) {
        key.remove_prefix(10);
        for (const auto& spec : parameters::fields())
            if (spec.wire == key && spec.pin)
                return spec.pin;
        return std::nullopt;
    }
    if (key.starts_with("native/")) {
        key.remove_prefix(7);
        unsigned code{};
        if (auto parsed = std::from_chars(key.data(), key.data() + key.size(), code);
            parsed.ec == std::errc{} && parsed.ptr == key.data() + key.size())
            return code;
    }
    static constexpr std::pair<std::string_view, unsigned> ids[]{{"brush.opacity", 10},
                                                                 {"brush.aa", 20},
                                                                 {"brush.blend", 30},
                                                                 {"25486", 30},
                                                                 {"brush.stabilization", 40},
                                                                 {"brush.speed_control", 41},
                                                                 {"brush.adaptive", 42},
                                                                 {"brush.size", 1000},
                                                                 {"brush.second_size", 51000},
                                                                 {"brush.fixed", 1002},
                                                                 {"studioTools.radius", 1000},
                                                                 {"brush.flow", 1020},
                                                                 {"brush.hardness", 1030},
                                                                 {"brush.thickness", 1040},
                                                                 {"brush.angle", 1042},
                                                                 {"brush.interval", 1050},
                                                                 {"brush.texture", 1060},
                                                                 {"brush.texture_strength", 1061},
                                                                 {"brush.spray", 1131},
                                                                 {"brush.mix", 1101},
                                                                 {"brush.flick", 1241},
                                                                 {"brush.snap", 1250},
                                                                 {"25483", 3000},
                                                                 {"selection.combine", 3000},
                                                                 {"studioTools.target", 5300},
                                                                 {"25541", 5300},
                                                                 {"studioTools.contiguous", 5200},
                                                                 {"studioTools.tolerance", 5120},
                                                                 {"25546", 5120},
                                                                 {"studioTools.hole", 5101},
                                                                 {"studioTools.grow", 5111},
                                                                 {"25543", 5111},
                                                                 {"25545", 5112},
                                                                 {"studioTools.layer", 5001},
                                                                 {"25540", 5001},
                                                                 {"studioTools.aa", 5130},
                                                                 {"studioTools.omitSelf", 5012},
                                                                 {"studioTools.omitPaper", 5012},
                                                                 {"studioTools.omitLocked", 5012},
                                                                 {"studioTools.omitDraft", 5012},
                                                                 {"studioTools.omitText", 5012},
                                                                 {"studioTools.omitBalloon", 5012},
                                                                 {"placement.drag", 10001},
                                                                 {"placement.click", 10002},
                                                                 {"touch", 10000},
                                                                 {"brush.centerLimit", 5020},
                                                                 {"studioTools.includeCenter", 5021},
                                                                 {"studioTools.narrow", 5102},
                                                                 {"studioTools.snapLasso", 3700},
                                                                 {"studioTools.snapRadius", 3701},
                                                                 {"studioTools.snapCenter", 3702},
                                                                 {"studioTools.lassoInput", 3600},
                                                                 {"studioTools.shiftImage", 3001},
                                                                 {"studioTools.symmetry", 5131},
                                                                 {"studioTools.snapShape", 3220},
                                                                 {"studioTools.stampAdjust", 1500},
                                                                 {"studioTools.stampSet", 1510}};
    for (auto [name, id] : ids)
        if (key == name) {
            if (group.starts_with("detail.dual") && id < 50000)
                return id + 50000;
            return id;
        }
    return std::nullopt;
}
namespace {
using NativeTool = brush::sut::RegisteredTool;
std::shared_ptr<const brush::Style> drawing_style(Tool type, const StrokeOptions& o) {
    auto s = std::make_shared<brush::Style>();
    auto set_width = [&](double px, double mm) {
        s->unit = o.physical_width ? 2 : 0;
        s->size = o.physical_width ? mm : px;
    };
    bool pressure = false;
    if (type == Tool::Pen) {
        const auto& p = o.pen;
        set_width(p.width_px, p.width_mm);
        pressure = p.pressure;
        s->stabilization = p.sampling ? p.sampling_level : 0;
        s->sharpen = p.sharpen_corner;
        s->vector_magnet = p.magnet;
        s->magnet_power = std::clamp(p.magnet_power * .2, 0., 1.);
        s->start = p.in_on;
        s->end = p.out_on;
        s->start_length = o.physical_width ? p.in_mm : p.in_px;
        s->end_length = o.physical_width ? p.out_mm : p.out_px;
        s->start_unit = s->end_unit = s->unit;
        if (s->start || s->end)
            s->taper[1001] = 0;
    } else if (type == Tool::Brush) {
        set_width(o.brush.width_px, o.brush.width_mm);
        pressure = o.brush.pressure_on;
    } else if (type == Tool::Eraser) {
        set_width(o.eraser.width_px, o.eraser.width_mm);
        pressure = o.eraser.pressure_on;
        s->blend = brush::Composite::Erase;
        s->fixed_size = o.eraser.sync_view_scale;
        s->vector_erase = true;
        s->erase_mode = o.eraser.vector_eraser_type == 2 ? 1 : o.eraser.vector_eraser_type == 1 ? 2 : 0;
        if (o.process.output == Output::HardErase)
            s->aa = 0;
        s->erase_all = o.process.erase_through;
        s->erase_intersections_all = o.process.intersect_layers;
    } else {
        set_width(o.pencil_px, o.pencil_mm);
        s->aa = 0;
        s->minimum_pixel = true;
    }
    if (pressure) {
        auto& d = s->control(brush::Channel::Size);
        d.flags = 16;
        d.minimum = 0.;
        d.pressure.points = {{0., 0.}, {1., 1.}};
    }
    return s;
}
NativeTool convert(const Subtool& slot, const StrokeOptions& resolved, const InputProfile& keys) {
    auto* output = slot.output();
    if (!output)
        throw std::invalid_argument("brush.sut_processor");
    NativeTool dest{slot.id, display_title(slot.title), output, slot.options.process};
    if (slot.route.empty())
        dest.source = slot.source;
    const auto tool = slot.target();
    auto& s = dest.settings;
    if (tool == Tool::Ink) {
        if (!resolved.ink_style)
            throw std::invalid_argument("brush.no_preset");
        dest.style = resolved.ink_style;
        dest.initial_style = slot.initial_style;
        if (!slot.owns_tip()) {
            if (auto* base = keys.slot(slot.material))
                dest.source = base->source;
        }
    } else if (tool == Tool::Mix) {
        dest.style = mixing_style(s);
    } else if (tool == Tool::Eraser && s.eraser_surface.active()) {
        auto active = resolved;
        active.tool = Tool::Eraser;
        active.process = s;
        apply_eraser_tip(keys, active);
        dest.style = active.ink_style;
    } else if (tool == Tool::Pen || tool == Tool::Pencil || tool == Tool::Brush || tool == Tool::Eraser) {
        dest.style = drawing_style(tool, resolved);
    } else if (tool == Tool::Join)
        dest.correction = resolved.joint;
    else if (tool == Tool::Push)
        dest.correction = resolved.push;
    else if (tool == Tool::Smooth)
        dest.correction = resolved.smooth;
    else if (tool == Tool::Width)
        dest.correction = resolved.width;
    else if (tool == Tool::Rectangle || tool == Tool::Trace || tool == Tool::Wand) {
        s.combine = keys.wand.create_type;
        s.select_move = keys.wand.move_image;
        s.tolerance = keys.wand.color_margin;
        s.gap = keys.wand.close_gap_on ? keys.wand.close_gap_px : 0;
        if (!keys.wand.close_gap_on)
            s.dormant_gap = keys.wand.close_gap_px;
        if (tool == Tool::Trace) {
            s.diameter = keys.trace.width_px;
            s.pressure = keys.trace.pressure_on;
        }
    } else if (tool == Tool::Bucket) {
        const auto& b = resolved.fill.active_bucket();
        s.gap = b.close_gap_on ? b.close_gap_distance_px : 0;
        if (!b.close_gap_on)
            s.dormant_gap = b.close_gap_distance_px;
        s.tolerance = b.color_margin;
        s.contiguous = !b.fill_separated;
    } else if (tool == Tool::Line || tool == Tool::Polyline || tool == Tool::Shape || tool == Tool::Curve) {
        s.diameter = keys.line.pen_width_px;
    }
    for (const auto& [name, shown] : slot.quick)
        if (auto id = property_parameter(name))
            dest.pin_changes[*id] = shown;
    return dest;
}
}  // namespace
brush::sut::RegisteredTool App::exchange_subtool(const OrbTool& item) {
    // Resolve the palette selection now. A delayed save dialog must never
    // export whichever material is active when the picker returns.
    keys.store_tools(options);
    auto* slot = item.slot.empty() ? keys.ensure_slot(item.tool, options) : keys.edit_slot(item.slot);
    if (!slot)
        throw std::invalid_argument("brush.sut_processor");
    auto live = options;
    keys.contact(slot->id, live);
    if (slot->owns_tip() && slot->target() == Tool::Ink)
        live.ink_style = slot->options.ink_style;
    auto dest = convert(*slot, live, keys);
    if (!item.title.empty())
        dest.title = item.title;
    if (slot->defaults && slot->defaults->output() == slot->output()) {
        auto initial = slot->defaults->options;
        initial.physical_width = slot->defaults->size_metric.value_or(options.physical_width);
        if (slot->owns_tip())
            initial.ink_style = slot->initial_style;
        if (slot->target() != Tool::Ink || initial.ink_style)
            dest.initial = std::make_shared<const NativeTool>(convert(*slot->defaults, initial, keys));
    }
    return dest;
}
void App::export_subtool(const OrbTool& item) {
    if (dialog || brush_book.exporting.valid() || gesture || helper_drag)
        return;
    try {
        auto data = exchange_subtool(item);
        auto name = data.title;
        for (auto& c : name)
            if (static_cast<unsigned char>(c) < 32 || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos)
                c = '_';
        if (name.empty() || name == "." || name == "..")
            name = "STAR";
        const auto dpi = project.active_id() ? owner_dpi() : 200.;
        dialog = true;
        window->save_file(name + ".sut", [this, data = std::move(data), dpi](std::string chosen) {
            dialog = false;
            if (chosen.empty())
                return;
            try {
                auto path = path_of(chosen);
                if (ascii_lower(utf8(path.extension())) != ".sut") {
                    path += ".sut";
                    if (fs::exists(path))
                        throw std::invalid_argument("brush.sut_conflict");
                }
                brush_book.exporting = std::async(
                    std::launch::async, [data = std::move(data), path, dpi, catalog = brush_book.installed]() mutable {
                        if (catalog && data.style && !data.source && data.id.starts_with("csp-"))
                            brush::sut::recover_materials(data, *catalog, dpi);
                        auto bytes = brush::sut::encode(data, dpi);
                        if (fs::is_symlink(path))
                            throw std::invalid_argument("brush.sut_conflict");
                        write_file_atomic(path, bytes);
                        return path;
                    });
            } catch (const std::exception& e) {
                message(tr(e.what()));
            }
            rebuild = true;
        });
    } catch (const std::exception& e) {
        dialog = false;
        message(tr(e.what()));
    }
}
void App::reset_subtool(bool register_current) {
    if (gesture || helper_drag || input_error)
        return;
    keys.store_tools(options);
    auto* slot = keys.ensure_slot(options.tool, options);
    if (!slot || (slot->owns_tip() && (!slot->options.ink_style || brush_book.protected_file)))
        return;
    if (register_current) {
        slot->register_defaults();
    } else {
        auto saved = slot->defaults;
        if (saved) {
            slot->restore_defaults(*saved);
        } else {
            StrokeOptions fresh;
            auto factory = InputProfile::read({}, fresh);
            auto* initial = factory.slot(slot->id);
            if (!initial)
                initial = factory.slot(slot->recipe_id);
            if (initial && initial->tool == slot->tool && initial->owns_tip() == slot->owns_tip())
                slot->restore_defaults(*initial);
            else if (auto* output = slot->registered()) {
                slot->route = slot->registered_output;
                slot->stored.clear();
                slot->quick.clear();
                slot->size_metric.reset();
                if (!slot->owns_tip()) {
                    slot->options = fresh;
                    slot->options.process = ProcessSettings::from(*output);
                }
                slot->restore_output();
            }
        }
        if (slot->owns_tip()) {
            if (slot->initial_style)
                slot->options.ink_style = slot->initial_style;
            else if (auto* item = brush_book.initial(slot->id))
                slot->options.ink_style = item->style;
            slot->options.ink_title = slot->title;
        } else if (!slot->material.empty()) {
            if (auto* tip = keys.slot(slot->material))
                slot->bind_material(*tip);
        }
        cancel_helpers();
        keys.project(slot->id, options);
    }
    if (slot->owns_tip())
        write_brush_override(slot->as_preset());
    queue_input_settings();
    rebuild = cursor_dirty = true;
    message(tr(register_current ? "detail.registered" : "detail.restored"));
}
}  // namespace retas::studio
