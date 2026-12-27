#include "config_comparison.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio::config {
namespace {
using ui::Id;
using ui::Input;
using ui::Rect;
using ui::Widget;
using Type = ui::Kind;
using Handle = std::shared_ptr<Manager>;
using Task = std::function<void(Manager&)>;

void run(App& app, const Handle& model, Task fn) {
    if (app.configuration != model)
        return;
    try {
        fn(*model);
    } catch (const std::exception& ex) {
        model->notice = tr(ex.what());
    }
    app.rebuild = true;
}
auto command(App& app, Handle state, Task fn) {
    return [&app, state, fn = std::move(fn)] { run(app, state, fn); };
}
void text_field(App& app, Id id, Rect box, std::string label, std::string Manager::* value,
                std::function<void()> accept) {
    const auto m = app.configuration;
    Widget w{id, Panel, Type::TextField, box, 0, m.get()->*value};
    w.tip = w.accessible_name = std::move(label);
    w.on_event = [m, value, accept](auto& scene, Id id, const ui::Event& ev) {
        if (ev.type == Input::Change)
            m.get()->*value = scene.get(id).text;
        if (ev.type == Input::KeyDown && ev.key == ui::Key::Return && !ev.repeat)
            accept();
    };
    app.put(std::move(w));
}
void location(App& app, const Handle& m, bool folder, bool import) {
    if (app.dialog)
        return;
    app.dialog = true;
    auto picked = [&app, m, folder, import](std::string result) {
        app.dialog = false;
        if (result.empty())
            return;
        run(app, m, [&](Manager& state) {
            auto path = fs::absolute(path_of(result));
            if (folder) {
                if (!fs::is_directory(path))
                    throw std::invalid_argument("backup.folder_error");
                auto next = app.preferences_;
                next.backup_folder = path;
                if (!app.opts.settings.empty() && !app.settings_error)
                    next.save(app.opts.settings);
                app.preferences_.backup_folder = state.folder = path;
                state.refresh();
                state.notice.clear();
            } else if (import)
                state.import_file(app, path);
            else {
                state.export_file(path);
                state.notice = tr("dialogs.exported") + utf8(path.filename());
            }
        });
    };
    if (folder)
        app.window->open_folder(std::move(picked));
    else if (import)
        app.window->open_file(std::move(picked));
    else
        app.window->save_file(utf8(m->versions.at(*m->selected).path.filename()), std::move(picked));
}
void filter(App& app, const Handle& m, Rect box) {
    std::vector<std::string> labels;
    for (auto k : {Kind::All, Kind::Environment, Kind::Shortcuts, Kind::Modifiers, Kind::Tools, Kind::Extensions})
        labels.push_back(kind_title(k));
    app.dropdown(Filter, Panel, box, labels, std::size_t(m->kind), [&app, m](std::size_t i) {
        m->kind = Kind(i);
        if (!m->comparison)
            m->selected.reset();
        m->deleting = false;
        m->scroll = 0;
        m->notice.clear();
        app.rebuild = true;
    });
}
void catalog(App& app, const Handle& m, float w, float h) {
    const float x = 18, width = w - 36;
    const bool small = w < 625;
    const float titleWidth = small ? 0 : 99;
    const auto scope = std::min(186.f, width * .32f);
    const float action = std::min(125.f, width * .25f);
    const float top = 49;
    app.button(Location, Panel, {x, top, action, 32}, tr("backup.location"),
               [&app, m] { location(app, m, true, false); });
    Widget path{app.dynamic_id++,
                Panel,
                Type::Label,
                {x + action + 9, top, width - action - 9, 32},
                0,
                m->folder.empty() ? tr("backup.folder_error") : utf8(m->folder)};
    path.tip = path.text;
    path.font_size = ui::design::type.caption.size;
    app.put(std::move(path));
    const auto create = command(app, m, [&app](Manager& v) { v.capture(app); });
    auto kind = m->kind;
    const bool domain =
        m->origin == Origin::Menu || (m->origin == Origin::Preferences && kind == Kind::Environment) ||
        (m->origin == Origin::Input && (kind == Kind::Shortcuts || kind == Kind::Modifiers || kind == Kind::Tools));
    if (!small)
        app.label(app.dynamic_id++, Panel, {x, 90, titleWidth - 4, 32}, tr("backup.name"));
    text_field(app, Title, {x + titleWidth, 90, width - titleWidth - scope - action - 14, 32}, tr("backup.name"),
               &Manager::title, domain ? create : std::function<void()>{[] {}});
    filter(app, m, {x + width - scope - action - 7, 90, scope, 32});
    app.button(Capture, Panel, {x + width - action, 90, action, 32}, tr("backup.create"), create, true,
               domain && !m->folder.empty(), tr(kind == Kind::Tools ? "backup.tools_hint" : "backup.create_hint"));
    const auto footer = h - (small ? 130 : 92);
    const float list_h = std::max(24.f, footer - 163);
    const float inner = width - 14, a = inner * .43f, b = inner * .70f;
    app.label(app.dynamic_id++, Panel, {x + 10, 128, a - 12, 27}, tr("backup.name"), 12);
    app.label(app.dynamic_id++, Panel, {x + a, 128, b - a - 4, 27}, tr("backup.contents"), 12);
    app.label(app.dynamic_id++, Panel, {x + b, 128, inner - b, 27}, tr("backup.date"), 12);
    app.put({List, Panel, Type::Panel, {x, 156, width, list_h}});
    auto preview = command(app, m, [&app](Manager& v) { v.preview(app); });
    float y = 4;
    for (std::size_t i = 0; i < m->versions.size(); ++i) {
        auto& item = m->versions[i];
        if (kind != Kind::All && item.kind != kind)
            continue;
        Widget w{RowStart + i, List, Type::Button, {3, y, inner, 39}};
        w.plain = true;
        w.selected = m->selected == i;
        w.tip = w.accessible_name =
            item.title + "  ·  " + (item.error.empty() ? item.details : item.error) + "  ·  " + item.created;
        w.paint = [&app, item, a, b, on = w.selected](auto& p, Rect r) {
            auto c = ui::palette(app.scene().theme());
            const auto ink = on ? c.on_accent : c.ink;
            p.text({r.x + 8, r.y, a - 12, r.h}, item.title, ink, 13);
            p.text({r.x + a, r.y, b - a - 7, r.h}, item.error.empty() ? item.details : item.error, ink, 12);
            p.text({r.x + b, r.y, r.w - b - 7, r.h}, item.created, on ? ink : c.secondary, 12);
        };
        w.on_event = [&app, m, i, preview](auto& scene, Id, const ui::Event& ev) {
            if (ev.type != Input::Action || ev.button > 1)
                return;
            const auto now = Clock::now();
            const bool twice =
                ev.clicks == 2 || (!ev.clicks && ev.device != ui::Device::Keyboard && m->selected == i &&
                                   m->last_device == ev.device && now - m->last_click <= ui::TapOptions{}.duration &&
                                   std::hypot(ev.position.x - m->last_point.x, ev.position.y - m->last_point.y) <=
                                       ui::TapOptions{}.travel);
            m->scroll = scene.scroll_y(List);
            m->deleting = false;
            m->notice.clear();
            m->selected = i;
            m->last_click = now;
            m->last_device = ev.device;
            m->last_point = ev.position;
            if (twice)
                preview();
            else
                app.rebuild = true;
        };
        app.put(std::move(w));
        y += 41;
    }
    if (y == 4)
        app.label(app.dynamic_id++, List, {5, 0, width - 10, list_h}, tr("backup.empty"), 13, ui::Align::Center);
    app.scene().set_vertical_scroll(List, y, m->scroll, 41);
    const auto* item = m->selected ? &m->versions.at(*m->selected) : nullptr;
    const bool native = item && ascii_lower(utf8(item->path.extension())) == ".starbackup";
    auto hint = m->notice.empty() ? tr("backup.list_hint") : m->notice;
    if (m->deleting && item)
        hint = tr("backup.delete_hint") + item->title;
    app.label(Notice, Panel, {x, footer, width, 30}, hint, 12);
    const float step = (width + 6) / (small ? 3 : 5);
    auto rect = [&](int i) {
        return Rect{x + (small ? i % 3 : i) * step, footer + 34 + (small && i >= 3 ? 38 : 0), step - 6, 32};
    };
    if (m->deleting) {
        app.button(CancelDelete, Panel, rect(0), tr("dialogs.cancel"),
                   command(app, m, [](auto& v) { v.deleting = false; }));
        app.button(ConfirmDelete, Panel, rect(1), tr("backup.confirm_delete"),
                   command(app, m, [](auto& v) { v.delete_selected(); }), false, native);
        return;
    }
    app.button(Preview, Panel, rect(0), tr("backup.preview"), preview, item && item->error.empty(),
               item && item->error.empty());
    app.button(
        Import, Panel, rect(1), tr("backup.import"), [&app, m] { location(app, m, false, true); }, false,
        !m->folder.empty(), tr("backup.import_hint"));
    app.button(
        Export, Panel, rect(2), tr("backup.export"), [&app, m] { location(app, m, false, false); }, false,
        item && item->error.empty());
    app.icon(Rename, Panel, rect(3), Glyph::RenameItem, tr("backup.rename") + " · " + tr("backup.rename_hint"),
             command(app, m, [](auto& v) { v.rename_selected(); }), false, native);
    app.button(Remove, Panel, rect(4), tr("backup.delete"), command(app, m, [](auto& v) { v.deleting = true; }), false,
               native);
}
// Show coverage and source colour directly, including textures with the
// same dimensions. Only the open detail view needs these reduced images.
ui::Picture mask_picture(const brush::Mask& mask) {
    const auto scale = std::min(1., 320. / std::max(mask.width, mask.height));
    const auto w = std::max(1u, unsigned(mask.width * scale));
    const auto h = std::max(1u, unsigned(mask.height * scale));
    auto result = std::make_shared<ui::Image>(w, h);
    const auto channels = mask.color_channels();
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) {
            const auto src = std::size_t(y * mask.height / h) * mask.width + x * mask.width / w;
            const auto alpha = mask.pixels.at(src);
            auto* dest = &result->rgba[4 * (y * w + x)];
            for (unsigned c = 0; c < 3; ++c) {
                const unsigned tone = channels == 3 ? mask.tones.at(src * 3 + c) : channels ? mask.tones.at(src) : 0;
                dest[c] = std::uint8_t(255 - alpha * (255 - tone) / 255);
            }
            dest[3] = 255;
        }
    return result;
}
void show_material(App& app, const Subtool& slot, const Row& row, float x, float& y, float width) {
    auto style = slot.options.ink_style;
    if (row.title == tr("backup.dual"))
        style = style->dual;
    if (!style)
        return;
    std::vector<brush::Image> masks;
    if (row.title == tr("backup.paper")) {
        if (style->paper)
            masks.push_back(style->paper);
    } else if (row.title == tr("backup.tips") || row.title == tr("backup.dual") || row.area == SettingsArea::Input)
        masks = style->tips;
    if (masks.empty())
        return;
    const auto columns = std::min<std::size_t>(masks.size(), width >= 230 ? 3 : 2);
    const auto cell = width / columns;
    const auto height = std::min(cell, 138.f);
    // Cap the number of thumbnails for a multi-tip brush on small screens.
    auto n = std::min<std::size_t>(masks.size(), 24);
    for (std::size_t i = 0; i < n; ++i) {
        Widget preview{app.dynamic_id++,
                       DetailBody,
                       Type::Canvas,
                       {x + cell * (i % columns), y + (height + 5) * (i / columns), cell - 5, height}};
        preview.paint = [image = mask_picture(*masks[i])](auto& painter, Rect r) {
            painter.box(r, ui::Color::rgb(0xffffff), 6);
            painter.image(fit(r.inset(5), image->width, image->height), image);
        };
        app.put(std::move(preview));
    }
    y += ((n + columns - 1) / columns) * (height + 5) + 4;
}
void detail_panel(App& app, const Handle& m, Rect screen) {
    const auto& row = m->rows.at(*m->detail);
    const float w = std::min(785.f, screen.w - 36), h = std::min(440.f, screen.h - 36);
    Widget dlg{Detail, 0, Type::Modal, {(screen.w - w) * .5f, (screen.h - h) * .5f, w, h}, 94};
    auto close = [&app, m] {
        m->detail.reset();
        app.rebuild = true;
    };
    app.settings_modal(std::move(dlg), DetailClose, close);
    app.label(app.dynamic_id++, Detail, {18, 7, w - 70, 32}, row.title, 16);
    const float col = (w - 53) * .5f;
    app.put({DetailBody, Detail, Type::Group, {12, 52, w - 24, h - 118}});
    float height{};
    for (auto side : {Side::Left, Side::Right}) {
        const bool left = side == Side::Left;
        auto text = left ? row.left : row.right;
        float x = left ? 5 : col + 13, y = 4;
        const auto& change = m->comparison->changes.at(*m->detail);
        if (!change.slot.empty()) {
            const auto& snapshot = left ? m->comparison->left : m->comparison->right;
            if (auto* slot = snapshot.keys.slot(change.slot); slot && slot->owns_tip() && slot->options.ink_style)
                show_material(app, *slot, row, x, y, col - 6);
        }
        auto& curve = row.curves[left ? 0 : 1];
        if (!curve.empty()) {
            Widget graph{app.dynamic_id++, DetailBody, Type::Canvas, {x, y, col - 10, 163}};
            graph.paint = [&app, points = curve](auto& p, Rect r) {
                const auto c = ui::palette(app.scene().theme());
                p.box(r, c.background, 7);
                auto at = [r = r.inset(8)](ui::Point pt) {
                    return ui::Point{r.x + pt.x * r.w, r.y + (1 - pt.y) * r.h};
                };
                p.line(at({0, 0}), at({1, 1}), c.secondary);
                for (std::size_t i = 0; i < points.size(); ++i) {
                    const auto pt = at(points[i]);
                    if (i)
                        p.line(at(points[i - 1]), pt, c.accent, 2);
                    p.box({pt.x - 3, pt.y - 3, 6, 6}, c.ink, 3);
                }
            };
            app.put(std::move(graph));
            y += 171;
        }
        auto cap = std::size_t(std::max(9.f, col / 7.7f));
        while (!text.empty() && y < 20000) {
            std::size_t count = 0, width = 0;
            while (count < text.size() && width < cap) {
                auto ch = static_cast<unsigned char>(text[count++]);
                if (ch >= 0x80 && ch < 0xc0)
                    continue;
                width += ch >= 0x80 ? 2 : 1;
            }
            while (count < text.size() && (static_cast<unsigned char>(text[count]) & 0xc0) == 0x80)
                ++count;
            app.label(app.dynamic_id++, DetailBody, {x, y, col - 8, 22}, text.substr(0, count), 12);
            text.erase(0, count);
            y += 22;
        }
        if (row.title == tr("display.wallpaper")) {
            auto picture = left ? m->comparison->left.wallpaper : m->comparison->right.wallpaper;
            if (picture) {
                Widget image{app.dynamic_id++, DetailBody, Type::Canvas, {x, y, col - 10, 208}};
                image.paint = [picture](auto& painter, Rect r) {
                    painter.image(fit(r, picture->width, picture->height), picture);
                };
                app.put(std::move(image));
                y += 214;
            }
        }
        height = std::max(height, y);
        app.button(
            app.dynamic_id++, Detail, {x + 12, h - 53, col - 4, 34},
            tr(m->session() ? (left ? "settings.revert" : "top.save")
                            : (left ? "backup.use_left" : "backup.use_right")),
            [m, side, close] {
                m->choose(side, *m->detail);
                close();
            },
            row.selected == side, row.available && row.different);
    }
    app.scene().set_vertical_scroll(DetailBody, height, 0, 28);
}
void comparison_panel(App& app, const Handle& m, float w, float h) {
    const float left = 16, width = w - 32;
    const bool small = w < 675;
    const float scope = std::min(170.f, width * .28f), differences = std::min(123.f, width * .24f);
    const float go = small ? 55 : 78;
    auto search = command(app, m, [](auto& v) {
        v.filter = v.query;
        v.scroll = 0;
    });
    filter(app, m, {left, 50, scope, 32});
    text_field(app, Query, {left + scope + 7, 50, width - scope - differences - go - 21, 32}, tr("backup.find"),
               &Manager::query, search);
    app.button(Find, Panel, {w - left - differences - go - 7, 50, go, 32}, tr("toolIO.find"), search);
    app.button(Differences, Panel, {w - left - differences, 50, differences, 32}, tr("backup.differences"),
               command(app, m,
                       [](auto& v) {
                           v.differences = !v.differences;
                           v.scroll = 0;
                       }),
               m->differences);
    const bool issues = !m->conflicts.empty();
    const float total = width - 14, name = std::min(268.f, total * .323f), col = (total - name - 8) / 2;
    const float end = h - 85, warning = issues ? (small ? 91 : 66) : 0;
    const float list_h = std::max(28.f, end - 128 - warning);
    const float list_y = 127;
    auto choose = [&app, m](Side side, std::optional<std::size_t> index = {}) {
        m->scroll = app.scene().scroll_y(Body);
        run(app, m, [&](auto& c) { c.choose(side, index); });
    };
    app.label(app.dynamic_id++, Panel, {left + 6, 88, name - 8, 34}, tr("backup.setting"), 13);
    for (auto side : {Side::Left, Side::Right}) {
        const bool first = side == Side::Left;
        auto source =
            tr(m->session() ? (first ? "backup.saved" : "backup.live") : (first ? "backup.version" : "backup.current"));
        auto all = tr(first ? "backup.all_left" : "backup.all_right");
        const auto text = small ? all : source + "    ·    " + all;
        const bool chosen = m->picked && std::ranges::none_of(m->rows, [&](const auto& row) {
                                return row.different && row.available && row.selected != side;
                            });
        app.button(
            first ? Left : Right, Panel, {left + 3 + name + (first ? 0 : col + 8), 89, col, 31}, text,
            [choose, side] { choose(side); }, chosen, true, source + "  ·  " + tr("backup.select_hint"));
    }
    app.put({Body, Panel, Type::Panel, {left, list_y, width, list_h}});
    float y = 3;
    const auto shown = m->visible();
    for (auto i : shown) {
        auto& item = m->rows[i];
        const auto id = RowStart + i * 3;
        Widget title{id, Body, Type::Button, {3, y, name - 4, 46}};
        title.tip = title.accessible_name = item.section + "  /  " + item.title;
        title.plain = true;
        title.paint = [&app, section = item.section, title = item.title, warning = item.conflict,
                       bad = !item.available](auto& p, Rect r) {
            auto c = ui::palette(app.scene().theme());
            auto label = warning ? tr("backup.conflict") + " · " + section : bad ? tr("backup.missing") : section;
            p.text({r.x + 7, r.y + 1, r.w - 11, 19}, label,
                   warning || bad ? ui::design::colors(app.scene().theme()).warning : c.secondary,
                   ui::design::type.micro);
            p.text({r.x + 7, r.y + 19, r.w - 11, 24}, title, c.ink, 13);
        };
        title.on_event = [&app, m, i](auto& scene, Id, const ui::Event& ev) {
            if (ev.type == Input::Action) {
                m->scroll = scene.scroll_y(Body);
                m->detail = i;
                app.rebuild = true;
            }
        };
        app.put(std::move(title));
        for (auto side : {Side::Left, Side::Right}) {
            const bool first = side == Side::Left;
            auto text = first ? item.left : item.right;
            Widget cell{id + (first ? 1 : 2), Body, Type::Button, {3 + name + (first ? 0 : col + 8), y + 2, col, 42}};
            cell.selected = item.selected == side;
            cell.enabled = item.available && item.different;
            cell.tip = cell.accessible_name = item.title + "  ·  " + text;
            cell.paint = [&app, text, selected = cell.selected, enabled = cell.enabled](auto& p, Rect r) {
                auto c = ui::palette(app.scene().theme());
                auto ink = selected ? c.on_accent : enabled ? c.ink : c.secondary;
                if (selected)
                    glyph(p, {r.x + 4, r.y, 22, r.h}, Glyph::Check, ink, 16);
                const float gap = selected ? 28 : 10;
                p.clipped(r).text({r.x + gap, r.y, r.w - gap - 7, r.h}, text, ink, 13);
            };
            cell.on_event = [choose, side, i](auto&, Id, const ui::Event& ev) {
                if (ev.type == Input::Action)
                    choose(side, i);
            };
            app.put(std::move(cell));
        }
        y += 48;
    }
    if (shown.empty())
        app.label(app.dynamic_id++, Body, {6, 0, width - 12, list_h},
                  tr(m->filter.empty() && m->differences ? "backup.identical" : "backup.no_match"), 13,
                  ui::Align::Center);
    app.scene().set_vertical_scroll(Body, y, m->scroll, 48);
    if (issues) {
        auto& c = m->conflicts.at(m->conflict);
        const auto top = end - warning + 3;
        const float next = std::min(width * .24f, 108.f);
        const auto counter = std::to_string(m->conflict + 1) + "/" + std::to_string(m->conflicts.size());
        Widget note{ConflictText,
                    Panel,
                    Type::Label,
                    {left, top, width - 3, 24},
                    0,
                    tr("backup.conflict") + " " + counter + "   " + c.caption};
        note.tip = note.text;
        app.put(std::move(note));
        auto choices = c.solutions;
        choices.insert(choices.begin(), tr("backup.choose_solution"));
        app.dropdown(ConflictChoice, Panel, {left, top + 26, width - next - 7, 31}, choices, c.solution,
                     [&app, m](auto n) {
                         m->scroll = app.scene().scroll_y(Body);
                         run(app, m, [n](auto& v) { v.resolve(n); });
                     });
        app.button(ConflictNext, Panel, {w - left - next, top + 26, next, 31}, tr("backup.next_conflict"),
                   command(app, m, [](auto& v) { v.conflict = (v.conflict + 1) % v.conflicts.size(); }), false,
                   m->conflicts.size() > 1);
    }
    auto subtitle = m->session()                ? "backup.session_hint"
                    : m->origin == Origin::Menu ? "backup.hint"
                                                : "backup.draft_hint";
    app.label(Notice, Panel, {left, end + 1, width, 25}, m->notice.empty() ? tr(subtitle) : m->notice, 12);
    const float slot = std::min(112.f, width * .235f);
    if (!m->session())
        app.button(Back, Panel, {left, h - 50, slot, 34}, tr("dialogs.back"),
                   command(app, m, [](auto& v) { v.back(); }));
    const float start = left + (m->session() ? 0 : slot + 7);
    auto count = std::to_string(m->picked) + " / " +
                 std::to_string(std::ranges::count_if(m->rows, [](auto& row) { return row.different; }));
    app.label(Status, Panel, {start, h - 50, std::max(16.f, w - left - 2 * slot - 15 - start), 34},
              (small ? std::string{} : tr("backup.selected")) + count, 13);
    app.button(
        Clear, Panel, {w - left - 2 * slot - 7, h - 50, slot, 34}, tr("backup.clear"),
        [choose] { choose(Side::Unset); }, false, m->picked != 0);
    app.button(Apply, Panel, {w - left - slot, h - 50, slot, 34}, tr("xsheet.apply"),
               command(app, m, [&app](auto& v) { v.apply(app); }), m->ready(), m->ready());
}
}  // namespace

void Manager::panel(App& app, Rect screen) {
    auto self = app.configuration;
    const auto w = std::min(screen.w - 20, comparison ? 990.f : 840.f),
               h = std::min(screen.h - 20, comparison ? 685.f : 574.f);
    Widget panel{Panel, 0, Type::Modal, {(screen.w - w) / 2, (screen.h - h) / 2, w, h}, 90};
    panel.radius = ui::design::radius.dialog;
    auto close = [&app, self] {
        if (app.dialog)
            return;
        if (self->deleting)
            self->deleting = false;
        else
            app.configuration.reset();
        app.rebuild = true;
    };
    app.settings_modal(std::move(panel), Close, close);
    auto title =
        comparison ? session() ? tr("settings.session") : tr("backup.preview") + "  ·  " + caption : tr("backup.title");
    app.label(app.dynamic_id++, Panel, {18, 7, w - 76, 34}, title, 17);
    if (comparison)
        comparison_panel(app, self, w, h);
    else
        catalog(app, self, w, h);
    if (detail && comparison)
        detail_panel(app, self, screen);
}
}  // namespace retas::studio::config
