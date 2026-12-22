#include "app.hpp"
#include "../render/lettering.hpp"
#include "retas/brush/archive.hpp"
#include "retas/clipboard.hpp"
#include "retas/file_workflow.hpp"
#include "retas/layer_plane.hpp"
#include <algorithm>
#include <charconv>
#include <sstream>
#include <locale>
#include <cmath>
namespace retas::studio {
namespace {
int integer(const std::string& s) {
    int n{};
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (ec != std::errc{} || end != s.data() + s.size())
        throw std::invalid_argument(tr("type.integer"));
    return n;
}
double point_size(const std::string& text) {
    std::istringstream input(text);
    input.imbue(std::locale::classic());
    double size{};
    if (!(input >> size) || !input.eof() || !(size >= .1 && size <= 2048))
        throw std::invalid_argument("type.dimensions");
    return size;
}
std::string points(double size) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << size;
    return out.str();
}
using Option = std::pair<bool, unsigned>;
std::vector<Option> destinations(const DocumentData& data, const SelectionCopyPacket& packet) {
    auto choices = convert_paste_candidates(data, packet);
    std::vector<Option> out;
    for (auto k : choices.layers)
        out.emplace_back(true, k);
    for (auto k : choices.planes)
        out.emplace_back(false, k);
    return out;
}
std::string title(Option choice) {
    const auto [layer, kind] = choice;
    auto group = tr(layer ? "layers.new" : "layers.plane") + " · ";
    switch (kind) {
    case 0x10000100:
    case 0x10000001:
        return group + tr("layers.raster");
    case 0x18004000:
        return group + tr("key_manager.show_guides");
    case 0x11210001:
    case 0x11110002:
        return group + tr("layers.main");
    case 0x11220001:
    case 0x11110001:
        return group + tr("layers.trace");
    default:
        return group + std::to_string(kind);
    }
}
std::uint32_t word(std::uint64_t ink) {
    return unsigned((ink >> 8) & 255) | unsigned((ink >> 24) & 255) << 8 | unsigned((ink >> 40) & 255) << 16;
}
void revert(const Drawing& drawing, bool single, NativePreferenceEncoding enc) {
    auto& doc = *drawing.document;
    const auto saved = doc.data.original_content;
    if (!saved || !saved->original)
        throw std::invalid_argument(tr("paper.no_source"));
    Document next = doc;
    auto source = *saved;
    if (drawing.ink_source && !drawing.ink_mismatch && !brush::attach_ink(source, *drawing.ink_source))
        throw std::invalid_argument(tr("brush.stale"));
    lettering::prepare(source, enc);
    auto& data = next.data;
    auto label = tr(single ? "key_manager.revert_layer" : "key_manager.revert");
    if (single) {
        auto& layer = data.layers.at(data.current_layer);
        auto from = std::ranges::find_if(
            source.layers, [&](auto& item) { return item.common.runtime_identity == layer.common.runtime_identity; });
        if (from == source.layers.end() || layer.family != from->family || layer.opaque || layer.common.flags[0] ||
            std::ranges::any_of(layer.planes, [](auto& p) { return p.common.flags[0] != 0; }))
            throw std::invalid_argument(tr("paper.no_layer"));
        if (next.region_selection.active()) {
            if (std::ranges::any_of(layer.planes, [](auto& p) { return bool(p.ink); }))
                throw std::invalid_argument(tr("paper.full_ink"));
            for (auto& owner : data.layers)
                owner.common.flags[2] = &owner == &layer;
            if (!revert_raster_selection(next, source, saved_raster_bindings(*saved, true), false))
                throw std::invalid_argument(tr("paper.no_pixels"));
        } else {
            auto before = data;
            int selected = layer.common.flags[2];
            layer = *from;
            layer.common.flags[2] = selected;
            next.commit(std::move(before), label);
        }
    } else {
        auto before = std::move(data);
        data = std::move(source);
        data.original_content = saved;
        next.commit(std::move(before), label);
        next.set_region_selection(cleared_selection());
        next.mark_saved(next.path, saved->original, saved);
    }
    std::swap(doc, next);
}
}  // namespace
void App::type_at(ui::Point pos, bool edit_existing) {
    if (!project.editable() || motion)
        return;
    auto& doc = *project.active().document;
    const auto& data = doc.data;
    const auto& layer = data.layers.at(data.current_layer);
    auto p = data.active_plane();
    bool existing = p && p->family == lettering::plane && !p->opaque && !p->common.flags[0] && !layer.common.flags[0];
    if (edit_existing && !existing)
        return;
    TextParameters t;
    const bool from_tool = keys.target(options.tool) == Tool::Text;
    auto config = from_tool ? process_for(Tool::Text) : ProcessSettings{};
    if (existing) {
        t = decode_text_parameters(p->specific);
        if (!edit_existing && config.parameters.text_insert != 0) {
            auto raster = text_raster_cache(layer, *p, data.base.dpi);
            const int px = int(pos.x - layer.common.x), py = int(pos.y - layer.common.y);
            edit_existing =
                raster && px >= 0 && py >= 0 && px < raster->width && py < raster->height && raster->pixel(px, py).a;
        }
    }
    cut_page(CutPage::Type);
    if (cut.page != CutPage::Type)
        return;
    cut.edit_text = edit_existing;
    if (edit_existing)
        cut.text_layout = lettering::layout_of(t);
    const bool use_tool = from_tool && (!edit_existing || config.parameters.text_apply);
    if (use_tool)
        cut.text_layout.options = config.parameters;
    auto& format = cut.text_layout.options;
    cut.fields[8] = cut.text_layout.reading;
    cut.fields[9] = std::to_string(cut.text_layout.width);
    cut.fields[10] = std::to_string(cut.text_layout.height);
    cut.point = {int(std::lround(pos.x)), int(std::lround(pos.y))};
    cut.circular = edit_existing ? p->arc.has_value() : view_config.output == Output::CircularText;
    cut.arc = edit_existing ? p->arc.value_or(TextArc{}) : view_config.view.arc;
    cut.fields[5] = std::to_string(cut.arc.radius);
    cut.fields[6] = std::to_string(cut.arc.start);
    cut.fields[7] = std::to_string(cut.arc.sweep);
    if (edit_existing) {
        cut.fields[0] = lettering::decode(t.text, project.encoding());
        cut.fields[1] = use_tool && !format.font_family.empty() ? format.font_family
                                                                : lettering::decode(t.font_name, project.encoding());
        cut.fields[2] =
            points(use_tool || std::lround(format.font_size) == t.font_size ? format.font_size : double(t.font_size));
        cut.line = bool(t.line_enabled);
        cut.use_ink = use_tool;
        cut.fields[3] = std::to_string(t.text_anchor[0]);
        cut.fields[4] = std::to_string(t.text_anchor[1]);
    } else {
        const auto* style = (view_config.output == Output::PlaceText || cut.circular) ? &view_config.view : nullptr;
        cut.fields[1] = !format.font_family.empty()     ? format.font_family
                        : style && !style->font.empty() ? style->font
                        : !format.font_name.empty()     ? format.font_name
                                                        : "Arial";
        double pt = format.font_size;
        if (style && style->text_size != std::max(1l, std::lround(pt)))
            pt = style->text_size;
        cut.fields[2] = points(pt);
        cut.fields[3] = std::to_string(cut.point[0]);
        cut.fields[4] = std::to_string(cut.point[1]);
    }
}
void App::apply_paper_action() {
    try {
        if (!project.editable() || project.active_id() != cut.drawing.id || !project.current(cut.drawing))
            throw std::invalid_argument(tr("drawing_tools.the_drawing_changed_operation_canceled"));
        auto& doc = *project.active().document;
        auto& data = doc.data;
        if (cut.page == CutPage::Revert) {
            if (writing())
                throw std::invalid_argument(tr("cut.writing"));
            revert(project.active(), bool(cut.selected), project.encoding());
        } else if (cut.page == CutPage::Convert) {
            if (!clipboard)
                throw std::invalid_argument(tr("drawing_tools.copy_something_in_studio_first"));
            auto choices = destinations(data, *clipboard);
            if (cut.selected >= choices.size())
                throw std::invalid_argument(tr("drawing_tools.operation_unavailable_on_this_plane"));
            auto [new_layer, family] = choices.at(cut.selected);
            auto next = doc;
            auto name = encode_native_preference_text(cut.fields[0], project.encoding());
            if (!next.convert_paste(*clipboard, ConvertPasteOptions{new_layer, false, family, std::move(name)},
                                    tr("key_manager.convert_paste")))
                throw std::invalid_argument(tr("drawing_tools.operation_unavailable_on_this_plane"));
            if (next.has_floating_selection())
                next.finalize_floating_selection();
            std::swap(doc, next);
        } else if (cut.page == CutPage::Type) {
            if (cut.fields[0].empty())
                throw std::invalid_argument(tr("type.empty"));
            auto& owner = data.layers.at(data.current_layer);
            auto t = cut.edit_text ? decode_text_parameters(data.active_plane()->specific) : TextParameters{};
            t.text = encode_native_preference_text(cut.fields[0], project.encoding());
            t.font_name = encode_native_preference_text(cut.fields[1], project.encoding());
            auto& layout = cut.text_layout;
            auto& format = layout.options;
            format.font_size = point_size(cut.fields[2]);
            format.font_family = cut.fields[1];
            layout.reading = cut.fields[8];
            layout.width = integer(cut.fields[9].empty() ? "0" : cut.fields[9]);
            layout.height = integer(cut.fields[10].empty() ? "0" : cut.fields[10]);
            t.font_size = std::max(1, int(std::lround(format.font_size)));
            if (cut.use_ink) {
                const auto color = format.text_source == 2   ? format.text_color.rgba()
                                   : format.text_source == 1 ? pack_ink(ink_colors[1 - ink_index])
                                                             : options.color;
                t.text_color = word(color);
            }
            lettering::set_layout(t, layout);
            t.text_anchor = {integer(cut.fields[3]), integer(cut.fields[4])};
            std::optional<TextArc> arc;
            if (cut.circular) {
                auto& a = arc.emplace(cut.arc);
                a.radius = integer(cut.fields[5]);
                a.start = integer(cut.fields[6]);
                a.sweep = integer(cut.fields[7]);
                if (!a.valid())
                    throw std::invalid_argument("pattern.arcInvalid");
            }
            auto name = t.text.size() <= 255 ? t.text : Bytes{};
            if (cut.edit_text) {
                auto& plane = *data.active_plane();
                if (plane.family != lettering::plane || plane.common.flags[0] || owner.common.flags[0])
                    throw std::invalid_argument(tr("paper.no_layer"));
                auto raster = lettering::render(t, plane.common, data.base, project.encoding(), arc);
                doc.set_text_layout(data.current_layer, owner.current_plane, encode_text_parameters(t), std::move(name),
                                    std::move(raster), arc, tr("type.edit"));
            } else {
                Layer text;
                text.family = cut.selected == 1 ? lettering::indication : lettering::normal;
                auto& c = text.common;
                c.width = data.base.width();
                c.height = data.base.height();
                c.depth = 32;
                c.resolution = data.base.dpi;
                c.name = name;
                c.flags[2] = 1;
                Plane p;
                p.family = lettering::plane;
                p.common = c;
                p.common.runtime_identity = next_element_identity();
                p.specific = encode_text_parameters(t);
                p.arc = arc;
                if (cut.selected == 2) {
                    auto* target = data.active_plane();
                    if (!target || !target->raster || !target->raster->can_edit() || target->ink ||
                        target->common.flags[0] || owner.common.flags[0] || !target->common.flags[1] ||
                        !owner.common.flags[1] || target->raster->resolution != data.base.dpi)
                        throw std::invalid_argument(tr("selection.require_raster"));
                    auto before = data;
                    auto& dst = *target->raster;
                    auto lowered = t;
                    lowered.text_anchor[0] -= owner.common.x;
                    lowered.text_anchor[1] -= owner.common.y;
                    auto local = lettering::render(lowered, target->common, data.base, project.encoding(), arc);
                    try {
                        bake_text_raster(dst, local, target->common.opacity_mode == 4);
                        target->pixels_changed = true;
                        doc.commit(std::move(before), tr("type.bake"), HistorySelection::PreserveCurrent);
                    } catch (...) {
                        data = std::move(before);
                        throw;
                    }
                } else {
                    const bool together = format.text_insert == 1 && owner.family == text.family &&
                                          owner.common.flags[1] && !owner.common.flags[0] && !owner.opaque;
                    if (together) {
                        c.width = owner.common.width;
                        c.height = owner.common.height;
                        c.resolution = owner.common.resolution;
                        t.text_anchor[0] -= owner.common.x;
                        t.text_anchor[1] -= owner.common.y;
                        p.common.width = c.width;
                        p.common.height = c.height;
                        p.common.resolution = c.resolution;
                        p.specific = encode_text_parameters(t);
                    }
                    auto raster = lettering::render(t, c, data.base, project.encoding(), arc);
                    auto cache = std::make_shared<TextRasterCache>(
                        TextRasterCache{p.specific, c.width, c.height, c.resolution, std::move(raster)});
                    cache->arc = arc;
                    p.runtime_text_cache = std::move(cache);
                    if (together)
                        doc.insert_plane(data.current_layer, owner.planes.size(), std::move(p), tr("key_manager.text"));
                    else {
                        text.planes.push_back(std::move(p));
                        auto at = std::size_t(data.current_layer) + (owner.family == 0x40001000 ? 0 : 1);
                        doc.insert_layer(at, std::move(text), tr("key_manager.text"));
                    }
                }
            }
        } else
            return;
        cut.page = CutPage::None;
        resolve_tool();
        refresh();
    } catch (const std::exception& e) {
        cut.error = tr(e.what());
        rebuild = true;
    }
}
void App::paper_action_dialog(ui::Rect view) {
    using ui::Id;
    using ui::Kind;
    using ui::Widget;
    if (!project.editable() || !project.current(cut.drawing) || cut.drawing.id != project.active_id()) {
        cut.page = CutPage::None;
        return;
    }
    const bool type = cut.page == CutPage::Type, paste = cut.page == CutPage::Convert;
    auto& doc = *project.active().document;
    const float w = std::min(480.f, view.w - 24), h = std::min(type    ? (cut.circular ? 542.f : 553.f)
                                                               : paste ? 260.f
                                                                       : 222.f,
                                                               view.h - 20);
    auto close = [this] {
        cut.page = CutPage::None;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {view.x + (view.w - w) / 2, view.y + (view.h - h) / 2, w, h}, 34};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.on_event = [close](auto&, auto, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(modal);
    auto key = type           ? (cut.edit_text ? "type.edit" : "key_manager.text")
               : paste        ? "key_manager.convert_paste"
               : cut.selected ? "key_manager.revert_layer"
                              : "key_manager.revert";
    label(21700, Dlg, {19, 12, w - 40, 31}, tr(key), 18);
    const Id form = type ? 25960 : Dlg;
    if (type)
        put({form, Dlg, Kind::Group, {0, 46, w, std::max(24.f, h - 136)}});
    auto field = [&](unsigned i, const char* key, ui::Rect b) {
        Id index = i >= 8 ? (Id{1} << 45) + i * 2 : i < 5 ? 21701 + i * 2 : 25961 + (i - 5) * 2;
        if (type)
            b.y -= 46;
        label(index, form, {b.x, b.y, b.w, 20}, tr(key), 12);
        Widget input{index + 1, form, Kind::TextField, {b.x, b.y + 22, b.w, 33}, 0, cut.fields[i]};
        input.accessible_name = tr(key);
        input.on_event = [this, i](auto& scene, Id id, const auto& e) {
            if (e.type == ui::Input::Change)
                cut.fields[i] = scene.get(id).text;
        };
        put(std::move(input));
    };
    bool enabled = true;
    if (type) {
        field(0, "key_manager.text", {20, 50, w - 40, 60});
        field(1, "type.font", {20, 115, w - 144, 60});
        field(2, "type.points", {w - 114, 115, 94, 60});
        field(3, cut.circular ? "pattern.centerX" : "type.x", {20, 180, (w - 52) / 2, 60});
        field(4, cut.circular ? "pattern.centerY" : "type.y", {w / 2 + 6, 180, (w - 52) / 2, 60});
        if (cut.edit_text)
            button(
                21712, form, {20, 202, w - 40, 31}, tr("type.use_ink"),
                [this] {
                    cut.use_ink = !cut.use_ink;
                    rebuild = true;
                },
                cut.use_ink);
        else
            dropdown(21712, form, {20, 202, w - 40, 31}, {tr("type.editable"), tr("type.note"), tr("type.bake")},
                     cut.selected, [this](auto i) { cut.selected = i; });
        button(
            25967, form, {20, 241, w - 40, 32}, tr("pattern.circle"),
            [this] {
                cut.circular = !cut.circular;
                cut.error.clear();
                rebuild = true;
            },
            cut.circular);
        if (cut.circular) {
            const auto third = (w - 56) / 3;
            field(5, "pattern.radius", {20, 327, third, 60});
            field(6, "pattern.start", {28 + third, 327, third, 60});
            field(7, "pattern.sweep", {36 + 2 * third, 327, third, 60});
            button(
                25968, form, {20, 344, (w - 48) * .58f, 31}, tr(cut.arc.inward ? "pattern.inward" : "pattern.outward"),
                [this] {
                    cut.arc.inward = !cut.arc.inward;
                    rebuild = true;
                },
                cut.arc.inward);
            button(
                25969, form, {28 + (w - 48) * .58f, 344, (w - 48) * .42f, 31}, tr("pattern.justify"),
                [this] {
                    cut.arc.justify = !cut.arc.justify;
                    rebuild = true;
                },
                cut.arc.justify);
            label(25970, form, {20, 379, w - 40, 25}, tr("pattern.arcNote"), 12);
        } else {
            field(8, "type.reading", {20, 328, w - 40, 60});
            field(9, "type.frameWidth", {20, 392, (w - 52) * .5f, 60});
            field(10, "type.frameHeight", {w * .5f + 6, 392, (w - 52) * .5f, 60});
        }
        scene().set_vertical_scroll(form, cut.circular ? 405.f : 414.f, 0);
    } else if (paste) {
        auto dl = clipboard ? destinations(doc.data, *clipboard) : std::vector<Option>{};
        std::vector<std::string> names;
        for (auto v : dl)
            names.push_back(title(v));
        enabled = !names.empty();
        if (enabled)
            dropdown(21712, Dlg, {20, 55, w - 40, 33}, std::move(names), cut.selected,
                     [this](auto i) { cut.selected = i; });
        else
            label(21712, Dlg, {20, 55, w - 40, 33}, tr("drawing_tools.operation_unavailable_on_this_plane"));
        field(0, "layers.name", {20, 97, w - 40, 60});
    } else {
        auto target = cut.selected ? layer_title(doc.data.current_layer) : project.active().name;
        label(21712, Dlg, {20, 58, w - 40, 25}, target, 16);
        label(21713, Dlg, {20, 87, w - 40, 38},
              tr(cut.selected && doc.region_selection.active() ? "paper.revert_selection" : "paper.revert"), 12);
    }
    label(21714, Dlg, {20, h - 89, w - 40, 29}, cut.error, 12);
    button(21715, Dlg, {w - 221, h - 50, 91, 33}, tr("dialogs.cancel"), close);
    button(
        21716, Dlg, {w - 120, h - 50, 100, 33}, tr("key_manager.ok"), [this] { apply_paper_action(); }, true, enabled);
}
}  // namespace retas::studio
