#include "app.hpp"
#include "../project/file_rename.hpp"
#include <algorithm>
#include <cmath>
#include <utility>
namespace retas::studio {
namespace {
using NameMode = RenameRules::Mode;
using Numbers = RenameRules::Numbers;
using ui::Id;
using ui::Kind;
using ui::Widget;
using ui::Rect;
constexpr float row_height = 30;
std::string rename_status(const RenamePreview& p) {
    if (!p.error.empty())
        return tr(p.error);
    auto result = p.conflicts ? tr("files.rename_conflicts") + std::to_string(p.conflicts)
                  : p.changed ? tr("files.rename_count") + std::to_string(p.changed)
                              : tr("files.no_changes");
    if (p.protected_count)
        result += "  ·  " + tr("files.skipped") + std::to_string(p.protected_count);
    return result;
}
}  // namespace

void App::rename_files() {
    auto& v = file_view;
    auto& pane = v.current();
    if (!v.open || v.modal() || !v.pending.empty() || !pane.rows || pane.dirty || !pane.count())
        return;
    auto& d = v.rename.emplace(FileView::Rename{});
    d.folder = pane.directory;
    d.external = pane.external();
    d.names = pane.selection();
    d.rows = pane.rows;
    if (d.names.size() == 1) {
        auto it = std::ranges::find(*d.rows, *d.names.begin(), &ProjectFiles::Entry::name);
        if (it != d.rows->end())
            d.rules.match = d.rules.text = utf8(it->folder ? it->name : it->name.stem());
    }
    d.refresh();
    if (d.preview.rows.empty()) {
        v.status = tr(d.preview.error.empty() ? "files.protected" : d.preview.error);
        v.rename.reset();
    } else
        v.editor = FileView::Editor::Rename;
    rebuild = true;
}
FileView::Rename* App::pending_rename() {
    return export_rename ? &*export_rename : file_view.rename ? &*file_view.rename : nullptr;
}
void App::edit_export_names() {
    try {
        FileView::Rename draft;
        draft.encoding = project.encoding();
        if (finishing.visible) {
            static_cast<ExportNames&>(draft) = finishing.names;
            draft.outputs = finish::Plan::output_paths(project, finishing.draft, draft.core);
            finishing.error.clear();
        } else if (cut.page == CutPage::Export && cut.films.format != FilmPicker::clip_format) {
            static_cast<ExportNames&>(draft) = cut.films.names;
            draft.outputs = project.export_paths(cut.films.selection ? &*cut.films.selection : nullptr);
            cut.error.clear();
        }
        if (draft.outputs.empty())
            throw std::invalid_argument("finish.no_drawings");
        if (draft.outputs.size() == 1)
            draft.active = draft.outputs.front();
        draft.refresh();
        export_rename = std::move(draft);
    } catch (const std::exception& e) {
        (finishing.visible ? finishing.error : cut.error) = tr(e.what());
    }
    rebuild = true;
}
void App::apply_rename() {
    if (!export_rename) {
        confirm_file_edit();
        return;
    }
    if (!export_rename->ready())
        return;
    (finishing.visible ? finishing.names : cut.films.names) = std::move(static_cast<ExportNames&>(*export_rename));
    export_rename.reset();
    rebuild = true;
}
void App::rename_editor(Rect screen) {
    auto& d = *pending_rename();
    const auto& r = d.rules;
    const bool format = r.mode == NameMode::Format;
    const bool numeric = format || r.numbers != Numbers::Keep;
    const bool sequence = format || r.numbers == Numbers::Sequence;
    const auto w = std::min(650.f, std::max(160.f, screen.w - 24));
    const bool slim = w < 432;
    const auto h = std::min(screen.h - 18, d.output() ? 660.f : d.count() == 1 ? 472.f : 580.f);
    const float gap = 9, margin = slim ? 11 : 19, width = w - 2 * margin;
    float top = (screen.h - h) / 2;
#ifdef RETAS_MOBILE
    top = std::min(top, liquid.safe.y + 8);
#endif
    auto close = [this] {
        if (export_rename)
            export_rename.reset();
        else
            file_view.rename.reset();
        file_view.editor = FileView::Editor::None;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, top, w, h}, 32};
    modal.radius = 15;
    modal.on_event = [this, close](auto&, Id, const ui::Event& e) {
        if (e.type == ui::Input::Dismiss || (e.type == ui::Input::KeyDown && e.key == ui::Key::Escape))
            close();
        else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
            apply_rename();
    };
    put(std::move(modal));
    auto title = d.output()       ? tr("export.names") + "  ·  " + std::to_string(d.count())
                 : d.count() == 1 ? tr("files.rename")
                                  : tr("files.batch_name") + "  ·  " + std::to_string(d.count());
    label(dynamic_id++, Dlg, {margin, 9, w - (d.output() ? 130 : 69), 29}, title, 17);
    if (d.output())
        icon(RenameReset, Dlg, {w - margin - 65, 8, 30, 30}, Glyph::Reset, tr("export.reset"), [this] {
            if (!export_rename)
                return;
            auto& draft = *export_rename;
            static_cast<ExportNames&>(draft) = {};
            draft.active.reset();
            draft.refresh();
            rebuild = true;
        });
    icon(FileCancel, Dlg, {w - margin - 28, 8, 30, 30}, Glyph::Close, tr("dialogs.cancel"), close);
    const auto reserved = d.output() ? 39.f : 0.f;
    const float available = std::max(48.f, h - 144 - reserved);
    const float form_height =
        std::min(available * .68f, 98.f + (numeric ? 58 : 0) + (format ? 0 : 38) + (numeric && !format ? 58 : 0));
    put({RenameFields, Dlg, Kind::Group, {margin, 44, width, form_height}});
    const float space = width - 12, half = (space - gap) * .5f;
    float y = 0;
    auto changed = [this](bool layout) {
        auto& d = *pending_rename();
        d.refresh();
        if (layout) {
            rebuild = true;
            return;
        }
        scene().set_text(RenameStatus, rename_status(d.preview));
        scene().set_enabled(FileConfirm, d.ready());
        scene().invalidate(RenamePreviewRows);
        if (d.active && !d.individual.contains(*d.active) && scene().contains(RenameIndividual)) {
            auto it =
                std::ranges::find_if(d.preview.rows, [&](const auto& row) { return row.entry.name == *d.active; });
            if (it != d.preview.rows.end())
                scene().set_text(RenameIndividual, utf8(it->name.stem()));
        }
    };
    auto field = [&](Id id, float x, float size, const char* label_key, std::string RenameRules::* member) {
        auto caption = tr(label_key);
        label(dynamic_id++, RenameFields, {x, y, size, 19}, caption, 12);
        Widget field{id, RenameFields, Kind::TextField, {x, y + 20, size, 31}, 0, r.*member};
        field.accessible_name = caption;
        field.on_event = [this, member, changed, close](auto& scene, Id id, const ui::Event& e) {
            if (e.type == ui::Input::Change && pending_rename()) {
                pending_rename()->rules.*member = scene.get(id).text;
                changed(false);
            } else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Escape)
                close();
            else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                apply_rename();
        };
        put(std::move(field));
    };
    auto select = [&](Id id, Rect box, std::initializer_list<const char*> names, std::size_t choice, auto set) {
        std::vector<std::string> labels;
        for (auto name : names)
            labels.push_back(tr(name));
        dropdown(
            id, RenameFields, box, std::move(labels), choice,
            [this, changed, set](std::size_t i) {
                if (!pending_rename())
                    return;
                set(pending_rename()->rules, i);
                changed(true);
            },
            true);
    };
    select(RenameMode, {0, y, half, 31}, {"files.replace_text", "files.add_text", "files.format"}, std::size_t(r.mode),
           [](RenameRules& v, auto i) { v.mode = NameMode(i); });
    if (r.mode == NameMode::Replace)
        label(dynamic_id++, RenameFields, {half + gap, y, half, 31}, tr("files.keep_ext"), 11);
    else
        select(RenamePosition, {half + gap, y, half, 31}, {"files.after", "files.before"}, r.before,
               [](RenameRules& v, auto i) { v.before = i; });
    y += 36;
    if (r.mode == NameMode::Replace) {
        field(RenameMatch, 0, half, "files.find_text", &RenameRules::match);
        field(RenameText, half + gap, half, "files.replace_with", &RenameRules::text);
    } else
        field(RenameText, 0, space, format ? "files.format_name" : "files.add_text", &RenameRules::text);
    y += 59;
    if (!format) {
        select(RenameNumbers, {0, y, numeric ? half : space, 31},
               {"files.keep_numbers", "files.offset", "files.replace_number", "files.sequence"}, std::size_t(r.numbers),
               [](RenameRules& v, auto n) { v.numbers = Numbers(n); });
        if (numeric)
            select(RenameRun, {half + gap, y, half, 31}, {"files.last_digits", "files.first_digits"}, r.first_run,
                   [](RenameRules& v, auto i) { v.first_run = i; });
        y += 38;
    }
    if (numeric) {
        const auto item = sequence ? (space - gap * 2) / 3 : half;
        field(RenameStart, 0, item,
              sequence                       ? "files.start"
              : r.numbers == Numbers::Offset ? "files.delta"
                                             : "files.new_number",
              &RenameRules::start);
        if (sequence)
            field(RenameStep, item + gap, item, "files.step", &RenameRules::step);
        field(RenameDigits, space - item, item, "files.digits", &RenameRules::digits);
        y += 58;
        if (!format) {
            field(RenameFrom, 0, half, "files.from", &RenameRules::lower);
            field(RenameTo, half + gap, half, "files.until", &RenameRules::upper);
            y += 58;
        }
    }
    scene().set_vertical_scroll(RenameFields, y + 2, 0);
    float py = 44 + form_height;
    const float column = width * .5f;
    label(dynamic_id++, Dlg, {margin + 6, py, column - 8, 24}, tr("files.original_name"), 12);
    label(dynamic_id++, Dlg, {margin + column + 13, py, column - 20, 24}, tr("files.new_name"), 12);
    py += 24;
    const float viewport = std::max(12.f, h - py - 82 - reserved);
    const float height = std::max(viewport, row_height * d.count());
    put({RenameScroll, Dlg, Kind::Group, {margin, py, width, viewport}});
    scene().set_vertical_scroll(RenameScroll, height, d.scroll, row_height);
    Widget preview{RenamePreviewRows, RenameScroll, Kind::Canvas, {0, 0, width - 12, height}};
    preview.accessible_name = tr("files.new_name");
    preview.paint = [this, column](ui::Painter& p, Rect b) {
        if (!pending_rename())
            return;
        const auto& rows = pending_rename()->preview.rows;
        const auto c = ui::palette(scene().theme());
        p.box(b, c.background, 7);
        const auto viewport = scene().bounds(RenameScroll);
        auto first = std::size_t(std::max(0.f, (viewport.y - b.y) / row_height));
        for (auto i = first; i < rows.size(); ++i) {
            const auto y = b.y + row_height * i;
            if (y >= viewport.y + viewport.h)
                break;
            const auto& row = rows[i];
            if (pending_rename()->active == row.entry.name)
                p.box({b.x + 1, y, b.w - 2, row_height}, c.hover, 3, c.accent, 1);
            else if (i & 1)
                p.box({b.x + 1, y, b.w - 2, row_height}, c.panel, 3);
            auto color = !row.error.empty() ? ui::Color::rgb(0xe96269) : row.changed() ? c.accent : c.secondary;
            p.text({b.x + 7, y, column - 23, row_height}, utf8(row.entry.name), c.ink, 12);
            glyph(p, {b.x + column - 12, y, 22, row_height}, row.error.empty() ? Glyph::Forward : Glyph::Info, color,
                  13);
            p.text({b.x + column + 14, y, b.w - column - 20, row_height},
                   row.error.empty() ? utf8(row.name) : tr(row.error), color, 12);
        }
    };
    if (d.output()) {
        preview.on_event = [this](auto& scene, Id id, const ui::Event& e) {
            if (e.type != ui::Input::Up || !export_rename || !scene.bounds(RenameScroll).contains(e.position))
                return;
            auto& draft = *export_rename;
            const auto y = e.position.y - scene.bounds(id).y;
            if (y < 0 || y >= row_height * draft.preview.rows.size())
                return;
            draft.active = draft.preview.rows[std::size_t(y / row_height)].entry.name;
            draft.scroll = scene.scroll_y(RenameScroll);
            draft.focus = true;
            rebuild = true;
        };
        const auto selected =
            std::ranges::find_if(d.preview.rows, [&](const auto& row) { return d.active == row.entry.name; });
        if (selected == d.preview.rows.end()) {
            label(dynamic_id++, Dlg, {margin, h - 115, width, 31}, tr("export.pick_name"), 12);
        } else {
            auto it = d.individual.find(*d.active);
            auto current = it == d.individual.end() ? utf8(selected->name.stem()) : it->second;
            const float lead = std::min(96.f, width * .23f);
            label(dynamic_id++, Dlg, {margin, h - 115, lead, 31}, tr("export.one"), 12);
            Widget input{RenameIndividual, Dlg, Kind::TextField, {margin + lead, h - 115, width - lead - 81, 31}, 0,
                         current};
            input.accessible_name = tr("export.one");
            input.on_event = [this, changed, close](auto& s, Id id, const ui::Event& e) {
                if (!export_rename || !export_rename->active)
                    return;
                if (e.type == ui::Input::Change) {
                    export_rename->individual[*export_rename->active] = s.get(id).text;
                    changed(false);
                    s.set_enabled(RenameClearIndividual, true);
                } else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Escape)
                    close();
                else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                    s.focus(0);
            };
            put(std::move(input));
            label(dynamic_id++, Dlg, {w - margin - 75, h - 115, 44, 31}, utf8(d.active->extension()), 12);
            icon(
                RenameClearIndividual, Dlg, {w - margin - 30, h - 115, 30, 31}, Glyph::Reset, tr("export.auto"),
                [this, changed] {
                    if (!export_rename || !export_rename->active)
                        return;
                    export_rename->individual.erase(*export_rename->active);
                    changed(true);
                },
                false, it != d.individual.end());
        }
    }
    put(std::move(preview));
    label(RenameStatus, Dlg, {margin, h - 79, width, 25}, rename_status(d.preview), 12);
    button(FileSkip, Dlg, {margin, h - 47, half, 33}, tr("dialogs.cancel"), close);
    button(
        FileConfirm, Dlg, {margin + half + gap, h - 47, width - half - gap, 33},
        tr(d.output() ? "export.apply" : "files.rename"), [this] { apply_rename(); }, true, d.ready());
    if (std::exchange(d.focus, false))
        scene().focus(d.active && scene().contains(RenameIndividual)  ? RenameIndividual
                      : d.count() == 1 || r.mode != NameMode::Replace ? RenameText
                                                                      : RenameMatch);
}
}  // namespace retas::studio
