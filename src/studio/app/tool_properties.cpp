#include "./app.hpp"
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Color;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
constexpr Id list_body = 26800, tabs = 26804, help = 26809;
constexpr Id section_base = 26830;
constexpr float eye_width = 31;
std::string property_caption(const Widget& field) {
    if (!field.accessible_name.empty())
        return field.accessible_name;
    if (!field.text.empty())
        return field.text;
    if (field.value >= 0 && std::size_t(field.value) < field.items.size())
        return field.items[std::size_t(field.value)];
    return field.tip;
}
}  // namespace
struct App::PropertyList {
    struct Row {
        std::string group, key, tip;
        bool quick{};
        float y{}, end{};
        std::vector<Widget> items;
    };
    std::string group = "shelf.render", key, tip;
    bool pin{true};
    std::vector<Row> rows;
    bool details{};
    float left{}, bottom{};
    bool categories{};
};
void App::property_group(std::string_view name) {
    if (building_properties) {
        building_properties->group = name;
        building_properties->key.clear();
        building_properties->pin = true;
        building_properties->tip.clear();
    }
}
void App::property_key(std::string_view key, bool quick, std::string_view tip) {
    if (!building_properties)
        return;
    building_properties->key = key;
    building_properties->pin = quick;
    building_properties->tip = tip;
}
bool App::detailed_properties() const {
    return building_properties && building_properties->details;
}
bool App::collect_property(Widget& widget) {
    if (!building_properties || widget.parent != PropertyBody)
        return false;
    auto& book = *building_properties;
    auto b = widget.bounds;
    auto key = std::exchange(book.key, {});
    auto& rows = book.rows;
    // A property is a logical row. A numeric value, its buttons and the
    // slider below it are one setting. Never separate the label from it.
    // Multiple exclusion buttons share a single visible parameter in CSP.
    bool same = (key.starts_with("native/") || key == "quickAlign" || key == "brush.size" ||
                 key == "toolParam.ObjectSelectable" || key == "toolParam.ObjectOperationAtBlank2") &&
                !rows.empty() && rows.back().key == book.group + "/" + key;
    if (!rows.empty() && rows.back().group == book.group && key.empty()) {
        const auto& row = rows.back();
        const bool caption = row.items.size() == 1 && row.items.front().kind == Kind::Label;
        same = b.y < row.end || (caption && b.y <= row.end + 3 && widget.kind != Kind::Label);
    }
    if (!same) {
        if (key.empty())
            key = std::to_string(widget.id);
        const auto quick = book.group == "shelf.methods" ? (widget.id == 25980 || widget.id == 25512) : book.pin;
        rows.push_back({book.group, book.group + "/" + key, std::exchange(book.tip, {}), quick, b.y, b.y + b.h, {}});
        book.pin = true;
    }
    auto& row = rows.back();
    row.end = std::max(row.end, b.y + b.h);
    row.y = std::min(row.y, b.y);
    row.items.push_back(std::move(widget));
    return true;
}
void App::display_property_rows(PropertyList& list, float w, float& y, Id view) {
    auto& panel = panels.layout.panels.at(view);
    const auto tool = options.tool;
    const auto current = std::string(keys.current(tool));
    const auto* slot = keys.slot(current);
    const auto owner = tool_code(tool) + "/" + current + "/" + std::to_string(unsigned(keys.target(tool)));
    if (panel.property_owner != owner) {
        panel.property_owner = owner;
        panel.scroll = panel.category_scroll = 0;
        panel.curve_node.reset();
    }
    std::vector<std::string> groups{""}, titles{tr("shelf.all")};
    for (const auto& row : list.rows)
        if (std::ranges::find(groups, row.group) == groups.end()) {
            groups.push_back(row.group);
            titles.push_back(tr(row.group));
        }
    const auto selected = std::ranges::find(groups, panel.detail_section);
    const std::size_t index = selected == groups.end() ? 0 : std::size_t(selected - groups.begin());
    if (list.details) {
        auto choose = [this, view, groups](std::size_t i) {
            auto& state = panels.layout.panels.at(view);
            state.detail_section = groups.at(i);
            panels.scrolls.erase(view);
            state.scroll = 0;
            panels.changed = rebuild = true;
        };
        if (list.left == 0) {
            dropdown(26803, PropertyBody, {6, y, w - 12, 30}, std::move(titles), index, choose, true);
            y += 35;
        } else {
            const float height = std::max(8.f, list.bottom - y);
            Widget rail{tabs, PropertyBody, Kind::Group, {3, y, list.left - 6, height}};
            rail.paint = [this](auto& p, Box b) {
                auto c = ui::palette(scene().theme());
                p.box(b, c.background, 6);
            };
            put(std::move(rail));
            constexpr float step = 31;
            for (std::size_t i = 0; i < groups.size(); ++i) {
                Widget item{section_base + i, tabs, Kind::Button, {3, 3 + i * step, list.left - 19, step - 1}};
                item.accessible_name = item.text = item.tip = titles[i];
                item.plain = true;
                item.selected = i == index;
                item.font_size = ui::design::type.caption.size;
                item.align = ui::Align::Left;
                item.radius = ui::design::radius.item;
                item.on_event = [choose, i](auto&, Id, const auto& e) {
                    if (e.type == ui::Input::Action)
                        choose(i);
                };
                put(std::move(item));
            }
            scene().set_vertical_scroll(*panels.control(view, tabs), groups.size() * step + 6, panel.category_scroll);
        }
    }
    const auto width = w - list.left;
    const bool explain = list.details && list.bottom - y >= 268;
    const float tip_h = explain ? 59 : 0;
    const auto hint = std::make_shared<std::string>(tr("detail.hint"));
    if (explain) {
        Widget info{help, PropertyBody, Kind::Group, {list.left + 5, list.bottom - tip_h + 4, width - 11, tip_h - 6}};
        info.paint = [this, hint](auto& p, Box b) {
            const auto c = ui::palette(scene().theme());
            p.box(b, c.background, 5);
            glyph(p, {b.x + 8, b.y + 7, 18, 18}, Glyph::Info, c.accent, 15);
            const auto sep = hint->find('\n');
            if (sep == std::string::npos) {
                p.text({b.x + 30, b.y, b.w - 37, b.h}, *hint, c.secondary, 12);
            } else {
                p.text({b.x + 30, b.y + 4, b.w - 36, 21}, hint->substr(0, sep), c.ink, 12);
                p.text({b.x + 10, b.y + 25, b.w - 18, 23}, hint->substr(sep + 1), c.secondary, 11);
            }
        };
        put(std::move(info));
    }
    put({list_body, PropertyBody, Kind::Group, {list.left, y, width, std::max(8.f, list.bottom - tip_h - y)}});
    float pos = 3;
    unsigned eye = 0;
    std::string last_group;
    for (auto& row : list.rows) {
        bool visible = row.quick;
        if (slot) {
            if (slot->route.empty() && slot->source && slot->source->visible)
                if (auto id = property_parameter(row.key))
                    visible = std::ranges::find(*slot->source->visible, *id) != slot->source->visible->end();
            if (auto it = slot->quick.find(row.key); it != slot->quick.end())
                visible = it->second;
        }
        const auto number = eye++;
        if (list.details ? (index && row.group != groups[index]) : !visible)
            continue;
        if (((list.details && !index) || (!list.details && list.categories)) && last_group != row.group) {
            last_group = row.group;
            const auto title = tr(row.group);
            Widget divider{dynamic_id++, list_body, Kind::Label, {6, pos, width - 18, 23}};
            divider.paint = [this, title](auto& p, Box b) {
                const auto c = ui::palette(scene().theme());
                p.box(b, c.elevated, 4);
                p.text({b.x + 7, b.y, b.w - 12, b.h}, title, c.ink, 12);
            };
            put(std::move(divider));
            pos += 27;
        }
        const float height = std::max(24.f, row.end - row.y);
        const auto name = property_caption(row.items.front());
        if (list.details) {
            auto label = tr(visible ? "shelf.pinHide" : "shelf.pinShow");
            if (!name.empty())
                label += "  ·  " + name;
            icon(
                26900 + number, list_body, {3, pos + std::max(0.f, (height - 30) * .5f), 29, std::min(30.f, height)},
                visible ? Glyph::Eye : Glyph::EyeOff, label,
                [this, tool, current, k = row.key, visible] {
                    if (options.tool != tool || keys.current(tool) != current || gesture || helper_drag)
                        return;
                    auto* item = current.empty() ? keys.ensure_slot(tool, options) : keys.edit_slot(current);
                    if (!item)
                        return;
                    item->quick[k] = !visible;
                    queue_input_settings();
                    rebuild = true;
                },
                visible, true, 14);
        }
        for (auto& field : row.items) {
            field.parent = list_body;
            field.bounds.x += list.details ? eye_width : 0;
            field.bounds.y += pos - row.y;
            if (field.accessible_name.empty() && field.kind != Kind::Label)
                field.accessible_name = name;
            if (explain) {
                const auto description = !row.tip.empty()                          ? tr(row.tip)
                                         : !field.tip.empty() && field.tip != name ? field.tip
                                                                                   : tr("detail.eyeHint");
                if (field.tip.empty())
                    field.tip = description;
                auto caption = name.empty() ? tr(row.group) : name;
                field.on_event = [this, view, hint, text = caption + "\n" + description,
                                  callback = std::move(field.on_event)](auto& scene, Id id, const ui::Event& e) {
                    if ((e.type == ui::Input::Enter || e.type == ui::Input::Down || e.type == ui::Input::Focus) &&
                        *hint != text) {
                        *hint = text;
                        if (auto footer = panels.control(view, help); footer && scene.contains(*footer))
                            scene.invalidate(*footer);
                    }
                    if (callback)
                        callback(scene, id, e);
                };
            }
            put(std::move(field));
        }
        pos += height + 5;
    }
    if (pos == 3)
        label(26807, list_body, {8, pos, width - 18, 32}, tr("shelf.noPins"), 12);
    scroll_panel(list_body, pos + 7);
}
void App::properties(Box b) {
    const auto view = panels.building;
    auto& state = panels.layout.panels.at(view);
    const bool detail = state.kind == Panel::ToolDetail;
    float top = 5;
    if (!project.active_id() ||
        (project.blank() &&
         !((layer_move_tool() || keys.target(options.tool) == Tool::LightMove) && can_move_reference()))) {
        button(26801, PropertyBody, {6, top, b.w - 12, 32}, tr("shelf.manage"), [this] { open_shelf(); });
        label(145, PropertyBody, {10, top + 37, b.w - 20, 24}, tr("commands.blank_exposure"));
        return;
    }
    const auto& box = tool_family(options.tool);
    const auto choices = orb_choices(box, true);
    const auto active = std::string(keys.current(options.tool));
    const auto* slot = keys.slot(active);
    std::vector<std::string> names;
    std::size_t selected{};
    for (auto& item : choices) {
        if (item.tool == options.tool && item.slot == active)
            selected = names.size();
        auto name = item.title;
        for (auto& binding : keys.tools)
            if (!item.slot.empty() && item.slot == binding.subtool && binding.key)
                name += "    " + keys.describe(binding.key, binding.modifiers);
        names.push_back(std::move(name));
    }
    if (!detail) {
        icon(
            26801, PropertyBody, {4, top, 30, 30}, box.icon, tr("shelf.title"), [this] { open_shelf(); }, false, true,
            17);
        if (!names.empty())
            dropdown(
                190, PropertyBody, {37, top, std::max(28.f, b.w - 109), 30}, std::move(names), selected,
                [this, choices](auto i) {
                    auto& item = choices.at(i);
                    if (tool_choice(item.tool, item.slot))
                        choose_tool(item.tool, item.slot);
                    else
                        open_slot_editor(item);
                },
                true);
        else
            label(145, PropertyBody, {37, top, b.w - 109, 30}, tool_name(options.tool));
        icon(
            191, PropertyBody, {b.w - 69, top, 30, 30}, Glyph::Keyboard, tr("inspector.sub_tool_shortcuts"),
            [this] { open_shortcuts(); }, false, true, 16);
        icon(
            25807, PropertyBody, {b.w - 36, top, 30, 30}, Glyph::Wrench, tr("shelf.details"),
            [this] { open_shelf(true); }, false, true, 17);
    } else {
        const auto name = slot ? display_title(slot->title) : tool_name(options.tool);
        const bool compact = panels.layout.orbs.contains(view);
        label(26810, PropertyBody, {12, top, b.w - (compact ? 52 : 24), 29}, name, 14);
        if (compact)
            icon(26811, PropertyBody, {b.w - 35, top, 30, 29}, Glyph::Close, tr("settings.close"), [this, view] {
                panels.layout.orbs.at(view).open = false;
                rebuild = panels.changed = true;
            });
    }
    top += 36;
    if (slot && ((slot->options.ink_style && slot->target() == Tool::Ink) || slot->options.process.outline) &&
        b.h > 252 && !state.compact) {
        const float height = detail ? std::clamp(b.h * .145f, 54.f, 104.f) : 51.f;
        Widget sample{26808, PropertyBody, detail ? Kind::Canvas : Kind::Button, {6, top, b.w - 12, height}};
        sample.tip = sample.accessible_name = tr(detail ? "brush.preview" : "shelf.details");
        sample.paint = [this, active](auto& p, Box b) {
            p.box(b, Color::rgb(0xe8e9eb), 5);
            p.box({b.x + b.w * .5f, b.y, b.w * .5f, b.h}, Color::rgb(0x81858c), 4);
            if (auto* item = keys.slot(active))
                if (auto picture = shelf_picture(*item))
                    p.transformed_image(fit(b.inset(3), picture->width, picture->height), picture, {},
                                        Color::rgb(0x2b313c));
        };
        if (!detail)
            sample.on_event = [this](auto&, Id, const auto& e) {
                if (e.type == ui::Input::Action)
                    open_shelf(true);
            };
        put(std::move(sample));
        top += height + 6;
    }
    PropertyList book;
    book.details = detail;
    book.bottom = b.h;
    book.categories = state.show_categories;
    if (detail && b.h - top >= 171) {
        book.bottom -= 39;
        property_defaults(view, {4, book.bottom + 3, b.w - 8, 32});
    }
    book.left = detail && b.w >= 438 ? std::clamp(b.w * .275f, 124.f, 160.f) : 0;
    float y = 0;
    const auto width = std::max(110.f, b.w - book.left - 24 - (detail ? eye_width : 0));
    building_properties = &book;
    try {
        property_group("shelf.methods");
        tool_options(options.tool, width, y);
        tool_parameters(width, y);
    } catch (...) {
        building_properties = nullptr;
        throw;
    }
    building_properties = nullptr;
    display_property_rows(book, b.w, top, view);
}
void App::property_defaults(Id view, Box b) {
    const bool categories = std::ranges::any_of(panels.layout.panels, [](const auto& row) {
        return row.second.kind == Panel::Properties && row.second.show_categories;
    });
    const auto width = std::min(b.w * .34f, 142.f);
    button(
        26812, PropertyBody, {b.x, b.y, width, b.h}, tr("detail.categories"),
        [this, categories] {
            for (auto& [_, v] : panels.layout.panels)
                if (v.kind == Panel::Properties)
                    v.show_categories = !categories;
            panels.changed = rebuild = true;
        },
        categories);
    const bool editable = !input_error && !gesture && !helper_drag &&
                          (native_output(options.tool) || !keys.current(options.tool).empty());
    const auto extra = b.w >= 285 ? 70.f : 36.f;
    const auto pitch = (b.w - width - 8 - extra) * .5f;
    auto control = [&](Id id, float x, Glyph glyph, const char* label, bool save) {
        auto use = [this, save] { reset_subtool(save); };
        if (pitch >= 109)
            button(id, PropertyBody, {x, b.y, pitch - 3, b.h}, tr(label), use, false, editable);
        else
            icon(id, PropertyBody, {x, b.y, pitch - 3, b.h}, glyph, tr(label), use, false, editable, 16);
    };
    control(26814, b.x + width + 4, Glyph::Reset, "detail.restore", false);
    control(26815, b.x + width + 4 + pitch, Glyph::Save, "detail.register", true);
    if (b.w >= 285)
        icon(26813, PropertyBody, {b.x + b.w - 67, b.y, 31, b.h}, Glyph::Sliders, tr("shelf.quick"),
             [this] { show_panel(Panel::Properties); });
    icon(
        26816, PropertyBody, {b.x + b.w - 32, b.y, 31, b.h}, Glyph::ExportOut, tr("shelf.export"),
        [this] { export_subtool({options.tool, std::string(keys.current(options.tool)), {}}); }, false,
        editable && !dialog && !brush_book.exporting.valid(), 16);
}
}  // namespace retas::studio
