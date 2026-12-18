#include "app.hpp"
#include "../render/lettering.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>
namespace retas::studio {
namespace {
const auto& commands() {
    static const auto values = [] {
        std::vector<int> kinds{11, 21, 23, 28, 29, 30, 31};
        for (int n = 3; n <= 35; ++n)
            if (batch_operation_kind(n) && std::ranges::find(kinds, n) == kinds.end())
                kinds.push_back(n);
        return kinds;
    }();
    return values;
}
std::string operation(int n) {
    return tr("batch.command." + std::to_string(n));
}
BatchItemSlot make_step(int code) {
    if (code == 23) {
        ConsecutiveFillItem fill;
        fill.layers[0].check = 1;
        fill.rows.clear();
        return {code, true, 1, 0, std::move(fill)};
    }
    auto task = default_batch_operation(code);
    return {code, true, 1, 0, std::move(task)};
}
} // namespace
BatchList* BatchPanel::recipe() {
    if (list >= archive.set.lists.size() || !archive.set.lists[list].list)
        return nullptr;
    return &*archive.set.lists[list].list;
}
void BatchPanel::change() {
    recording = false;
    notice.clear();
    ready.reset();
}
void BatchPanel::reset() {
    archive = {};
    list = 0;
    selected = 1;
    BatchList result;
    result.name = "STAR";
    result.items = {{1, true, 1, 0, BatchInputItem{}}, {2, true, 1, 0, BatchOutputItem{}}};
    archive.set.lists.push_back({0, std::move(result)});
    change();
}
std::vector<DrawingId> App::chosen_range(unsigned scope) const {
    std::set<DrawingId> found;
    if (scope == 0) {
        if (project.editable())
            found.insert(project.active_id());
    } else if (scope == 1 && project.sheet()) {
        auto resolve = [&](auto b, auto t, auto f) {
            if (auto id = t>=layers(project.sheet()->data(),b).size()?project.displayed(b,t,f):project.resolve(b, t, f))
                found.insert(*id);
        };
        if (!timeline_selection.empty())
            for (auto [t, f] : timeline_selection)
                resolve(bank, t, f);
        else if (xview.open && xview.cursor.bank == xview.anchor.bank) {
            auto a = xview.anchor, b = xview.cursor;
            for (auto r = std::min(a.track, b.track); r <= std::max(a.track, b.track); ++r)
                for (auto f = std::min(a.frame, b.frame); f <= std::max(a.frame, b.frame); ++f)
                    resolve(a.bank, r, f);
        }
    } else if (scope == 2 && project.sheet()) {
        const auto& rows = layers(project.sheet()->data(), bank);
        if (track < rows.size())
            for (std::size_t f = 0; f < rows[track].cells.size(); ++f)
                if (auto id = project.resolve(bank, track, f))
                    found.insert(*id);
    } else if (scope == 3) {
        for (auto& d : project.drawings())
            if (!d.reference_only)
                found.insert(d.id);
    } else if (scope == 4) {
        for (auto id : selection)
            if (std::ranges::find(project.drawings(), id, &Drawing::id) != project.drawings().end())
                found.insert(id);
    } else if (scope == 5 && project.sheet()) {
        const auto& rows = layers(project.sheet()->data(), bank);
        if (track < rows.size()) {
            auto name = decode_native_preference_text(rows[track].name, project.encoding());
            if (bank == ScoreBank::Derived && project.production())
                name = project.production()->catalog_track(track, name);
            for (auto& d : project.drawings())
                if (d.bank == bank && d.track == name)
                    found.insert(d.id);
        }
    }
    return {found.begin(), found.end()};
}
void App::batch_file(bool save, fs::path dir) {
    if (batch.job.valid() || dialog)
        return;
    if (dir.empty()) {
        dialog = true;
        window->open_folder([this, save](auto name) {
            dialog = false;
            if (name.empty())
                return;
            auto chosen = path_of(name);
            try {
                batch_file(save, save ? chosen / "BatchSet" : chosen);
            } catch (const std::exception& e) {
                message(tr(e.what()));
            }
        });
        return;
    }
    if (save) {
        save_batch_set_directory(dir, batch.archive, SavePolicy::LegacyCanonical);
        batch.notice = tr("batch.saved");
    } else {
        auto archive = load_batch_set_directory(dir);
        auto first = std::ranges::find_if(archive.set.lists,
                                          [](auto& slot) { return slot.list && slot.list->items.size() >= 2; });
        if (first == archive.set.lists.end())
            throw std::invalid_argument(tr("batch.invalid"));
        batch.list = std::size_t(first - archive.set.lists.begin());
        batch.archive = std::move(archive);
        batch.selected = 1;
        batch.change();
        batch.notice = tr("batch.imported");
    }
    rebuild = true;
}
bool App::record_fill(ui::Point at) {
    if (!batch.recording || batch.job.valid())
        return false;
    auto recipe = batch.recipe();
    if (!recipe || batch.selected >= recipe->items.size())
        return false;
    auto* item = std::get_if<ConsecutiveFillItem>(&recipe->items.at(batch.selected).value);
    if (!item || !project.editable())
        return false;
    auto& base = project.active().document->data.base;
    if (!(at.x >= 0 && at.y >= 0 && at.x < base.width() && at.y < base.height()))
        return true;
    item->current_row = int(item->rows.size());
    item->rows.emplace_back();
    record_consecutive_fill_point(*item, int(at.x), int(at.y), options.color);
    batch.ready.reset();
    batch.notice =
        std::to_string(item->rows.size()) + " · " + std::to_string(int(at.x)) + ", " + std::to_string(int(at.y));
    rebuild = true;
    return true;
}
void App::batch_start() {
    if (batch.job.valid() || gesture || releasing() || project.drawings().empty() || motion || opening.valid())
        return;
    auto* list = batch.recipe();
    if (!batch.line_mode && (!list || list->items.size() < 3))
        return;
    auto ids = chosen_range(batch.scope);
    if (ids.empty()) {
        message(tr("replace.select"));
        return;
    }
    std::vector<BatchRevision> work;
    std::size_t protected_drawings{};
    for (auto id : ids) {
        auto& drawing = project.drawing(id);
        auto& doc = *drawing.document;
        if (batch.line_mode && (drawing.pinned || drawing.reference_only)) {
            ++protected_drawings;
            continue;
        }
        if (drawing.reference_only || drawing.pinned || drawing.ink_mismatch)
            throw std::runtime_error(tr("replace.read_only"));
        if (!batch.line_mode)
            for (auto& owner : doc.data.layers)
                for (auto& p : owner.planes)
                    if (p.ink)
                        throw std::invalid_argument(tr("batch.ink"));
        work.push_back({project.key(id), drawing.document, doc.data.original, doc.path, doc});
    }
    if (work.empty()) {
        batch.notice=tr("batch.no_editable");
        message(batch.notice);
        rebuild=true;
        return;
    }
    BatchSetRuntime runtime;
    runtime.fill.bucket = options.fill;
    runtime.operation.use_millimeters = options.physical_width;
    runtime.text_encoding = project.encoding();
    runtime.settings_provider = [](auto, auto, const BatchItemSlot& item) { return std::optional{item}; };
    batch.change();
    batch.project = project_serial;
    batch.cancel = std::stop_source{};
    batch.progress = std::make_shared<std::atomic_size_t>(0);
    batch.total = work.size();
    batch.job = std::async(std::launch::async,
                           [work = std::move(work),
                            runtime = std::move(runtime),
                            index = batch.list,
                            lines = batch.line_mode ? std::optional{batch.lines} : std::nullopt,
                            protected_drawings,
                            history = tr("batch.lines"),
                            recipe = batch.archive.set,
                            stop = batch.cancel.get_token(),
                            progress = batch.progress]() mutable {
                               BatchPreview result;
                               result.protected_drawings=protected_drawings;
                               for (auto& copy : work) {
                                   if (stop.stop_requested())
                                       throw std::runtime_error("batch.cancelled");
                                   auto generation = copy.prepared.state_generation();
                                   if (lines) {
                                       auto count=prepare_lines(copy.prepared,*lines,history,stop);
                                       if (count) {
                                           result.planes+=count;
                                           result.edits.push_back(std::move(copy));
                                       } else ++result.skipped;
                                       ++*progress;
                                       continue;
                                   }
                                   // Ignore all saved input/output paths. Only the explicit open
                                   // drawing selection is available to this in-memory recipe.
                                   auto done =
                                       execute_batch_set_current(copy.prepared, recipe, index, runtime, stop);
                                   if (done.cancelled)
                                       throw std::runtime_error("batch.cancelled");
                                   if (!done.completed || !done.error.empty())
                                       throw std::runtime_error(done.error.empty() ? "batch.failed" : done.error);
                                   if (copy.prepared.state_generation() != generation)
                                       result.edits.push_back(std::move(copy));
                                   else
                                       ++result.skipped;
                                   ++*progress;
                               }
                               return result;
                           });
    batch.notice = tr("batch.running");
    rebuild = true;
}
void App::poll_batch() {
    if (batch.recording && (!panels.layout.first(Panel::Batch) || panels.all(21960).empty()))
        batch.recording = false;
    if (batch.ready && batch.project != project_serial)
        batch.change();
    if (!batch.job.valid() || batch.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto result = batch.job.get();
        if (batch.project != project_serial || batch.cancel.stop_requested())
            throw std::runtime_error("batch.cancelled");
        batch.notice =
            tr("batch.modified") + std::to_string(result.edits.size()) + " / " + std::to_string(batch.total);
        if (result.protected_drawings)
            batch.notice+=" · "+tr("batch.protected")+std::to_string(result.protected_drawings);
        if (!result.edits.empty())
            batch.ready = std::move(result);
    } catch (const std::exception& e) {
        batch.notice = tr(e.what());
    }
    message(batch.notice);
    rebuild = true;
}
void App::batch_apply() {
    if (!batch.ready || gesture || releasing() || motion || busy() || opening.valid())
        return;
    auto& edits = batch.ready->edits;
    for (auto& edit : edits) {
        if (batch.project != project_serial || !project.current(edit.key) ||
            project.drawing(edit.key.id).document != edit.target || edit.target->path != edit.path ||
            edit.target->data.original != edit.saved || project.drawing(edit.key.id).reference_only ||
            project.drawing(edit.key.id).pinned) {
            batch.change();
            message(tr("batch.stale"));
            rebuild = true;
            return;
        }
    }
    static_assert(std::is_nothrow_swappable_v<Document>);
    for (auto& edit : edits)
        std::swap(*edit.target, edit.prepared);
    auto n = edits.size();
    batch.change();
    batch.notice = tr("batch.applied") + std::to_string(n);
    prepared.clear();
    clear_exposures();
    resolve_tool();
    refresh();
    message(batch.notice);
}
void App::batch_panel(ui::Rect area) {
    if (batch.archive.set.lists.empty())
        batch.reset();
    auto list = batch.recipe();
    float y = 4, w = std::max(200.f, area.w - 17), half = (w - 5) * .5f;
    const bool busy = batch.job.valid();
    auto mode = [this](bool lines) {
        if(batch.job.valid()||batch.ready)return;
        batch.line_mode=lines;
        batch.change();
        rebuild=true;
    };
    button(23900,PanelScroll,{8,y,half,30},tr("batch.lines_tab"),[mode]{mode(true);},
           batch.line_mode,!busy&&!batch.ready);
    button(23901,PanelScroll,{14+half,y,half,30},tr("batch.recipe"),[mode]{mode(false);},
           !batch.line_mode,!busy&&!batch.ready);
    y+=36;
    if (!batch.line_mode) {
    icon(
        21930,
        PanelScroll,
        {8, y, 31, 30},
        Glyph::New,
        tr("batch.new"),
        [this] {
            batch.reset();
            rebuild = true;
        },
        false,
        !busy);
    icon(
        21931,
        PanelScroll,
        {41, y, 31, 30},
        Glyph::Folder,
        tr("batch.load"),
        [this] { batch_file(false); },
        false,
        !busy);
    icon(
        21932,
        PanelScroll,
        {74, y, 31, 30},
        Glyph::SaveAs,
        tr("batch.save"),
        [this] { batch_file(true); },
        false,
        !busy && list);
    std::vector<std::string> names;
    for (auto& item : batch.archive.set.lists)
        names.push_back(item.list && !item.list->name.empty() ? item.list->name : std::to_string(names.size() + 1));
    dropdown(21933, PanelScroll, {108, y, w - 100, 30}, names, batch.list, [this](auto n) {
        if (!batch.job.valid()) {
            batch.list = n;
            batch.selected = 1;
            batch.change();
        }
        rebuild = true;
    });
    y += 37;
    }
    dropdown(21934,
             PanelScroll,
             {8, y, w, 30},
             {tr("batch.current"), tr("batch.selected"), tr("batch.track"), tr("batch.project"),
              tr("batch.film_selection"),tr("batch.full_track")},
             batch.scope,
             [this](auto n) {
                 if (!batch.job.valid() && !batch.ready) {
                     batch.scope = unsigned(n);
                     batch.change();
                 }
                 rebuild = true;
             });
    y += 36;
    label(21935, PanelScroll, {8, y, w, 24}, batch.notice.empty() ? tr("batch.hint") : batch.notice, 12);
    y += 30;
    if (!batch.line_mode && (!list || list->items.size() < 2)) {
        scroll_panel(PanelScroll, y);
        return;
    }
    if (busy || batch.ready) {
        if (batch.ready)
            button(
                21936,
                PanelScroll,
                {8, y, half, 31},
                tr("batch.apply"),
                [this] { batch_apply(); },
                true,
                !this->busy());
        button(21937, PanelScroll, {13 + half, y, half, 31}, tr("dialogs.cancel"), [this] {
            if (batch.job.valid())
                batch.cancel.request_stop();
            else {
                batch.change();
                rebuild = true;
            }
        });
        y += 40;
        if (batch.ready && batch.line_mode) {
            label(23915,PanelScroll,{8,y,w,25},tr("batch.plane_count")+std::to_string(batch.ready->planes),12);
            y+=29;
        }
        if (batch.ready)
            for (auto& rev : batch.ready->edits) {
                if (!project.current(rev.key))
                    continue;
                label(dynamic_id++, PanelScroll, {9, y, w, 24}, project.drawing(rev.key.id).name, 12);
                y += 25;
            }
        scroll_panel(PanelScroll, y);
        return;
    }
    if (batch.line_mode) {
        batch_lines_panel(w,y);
        return;
    }
    std::vector<std::string> ops;
    for (int n : commands())
        ops.push_back(operation(n));
    dropdown(21938, PanelScroll, {8, y, w - 39, 31}, ops, batch.add, [this](auto n) { batch.add = n; });
    icon(21939, PanelScroll, {w - 25, y, 33, 31}, Glyph::Add, tr("batch.add"), [this] {
        auto& items = batch.recipe()->items;
        auto pos = items.size() - 1;
        items.insert(items.begin() + pos, make_step(commands().at(batch.add)));
        batch.selected = pos;
        batch.change();
        rebuild = true;
    });
    y += 37;
    auto& items = list->items;
    button(
        21940,
        PanelScroll,
        {8, y, w, 32},
        tr("batch.preview"),
        [this] { batch_start(); },
        true,
        items.size() > 2 && project.active_id() && !motion && !gesture);
    y += 42;
    for (std::size_t i = 1; i + 1 < items.size(); ++i) {
        auto& src = items[i];
        std::string label = std::to_string(i) + "   " + operation(src.kind);
        button(
            dynamic_id++,
            PanelScroll,
            {8, y, w - 100, 30},
            label,
            [this, i] {
                batch.selected = i;
                batch.change();
                rebuild = true;
            },
            i == batch.selected,
            true);
        for (int k = 0; k < 3; ++k)
            icon(
                dynamic_id++,
                PanelScroll,
                {w - 88 + k * 33, y, 30, 30},
                k == 0   ? Glyph::Up
                : k == 1 ? Glyph::Down
                         : Glyph::Remove,
                tr(k == 0   ? "layers.up"
                   : k == 1 ? "layers.down"
                            : "batch.remove"),
                [this, i, k] {
                    auto& list = batch.recipe()->items;
                    if (k == 2) {
                        list.erase(list.begin() + i);
                        batch.selected = std::max<std::size_t>(1, std::min(i, list.size() - 2));
                    } else {
                        batch.selected = k ? i + 1 : i - 1;
                        std::swap(list[i], list[batch.selected]);
                    }
                    batch.change();
                    rebuild = true;
                },
                false,
                k == 2 || (k == 0 ? i > 1 : i + 2 < items.size()),
                15);
        y += 34;
    }
    if (batch.selected && batch.selected + 1 < items.size()) {
        auto& current = items[batch.selected];
        if (auto fill = std::get_if<ConsecutiveFillItem>(&current.value)) {
            button(
                21960,
                PanelScroll,
                {8, y, w, 31},
                tr(batch.recording ? "batch.finish_record" : "batch.record"),
                [this] {
                    batch.recording = !batch.recording;
                    rebuild = true;
                },
                batch.recording);
            y += 35;
            for (std::size_t i = 0; i < fill->rows.size(); ++i) {
                auto& r = fill->rows[i];
                if (!r.done)
                    continue;
                label(dynamic_id++,
                      PanelScroll,
                      {10, y, w - 40, 28},
                      std::to_string(i + 1) + "    (" + std::to_string(r.x) + ", " + std::to_string(r.y) + ")");
                icon(dynamic_id++, PanelScroll, {w - 22, y, 28, 27}, Glyph::Remove, tr("batch.remove"), [this, i] {
                    auto& op = std::get<ConsecutiveFillItem>(batch.recipe()->items.at(batch.selected).value);
                    op.rows.erase(op.rows.begin() + i);
                    op.current_row = 0;
                    rebuild = true;
                });
                y += 30;
            }
        } else if (auto op = std::get_if<BatchOperationItem>(&current.value)) {
            auto index = batch.selected;
            auto cfg = [this, index]() -> BatchOperationItem& {
                return std::get<BatchOperationItem>(batch.recipe()->items.at(index).value);
            };
            button(
                21961,
                PanelScroll,
                {8, y, w, 30},
                tr("batch.enabled"),
                [this, cfg] {
                    cfg().common.selected = !cfg().common.selected;
                    rebuild = true;
                },
                op->common.selected);
            y += 37;
            for (std::size_t i = 0; i < op->common.layers.size(); ++i) {
                auto& layer = op->common.layers[i];
                if (!layer.select)
                    continue;
                auto key = "batch.layer." + std::to_string(i);
                button(
                    dynamic_id++,
                    PanelScroll,
                    {8, y, w, 28},
                    tr(key),
                    [this, i, cfg] {
                        auto& v = cfg().common.layers.at(i).check;
                        v = !v;
                        rebuild = true;
                    },
                    layer.check);
                y += 32;
            }
            std::size_t parameter{};
            for (auto& record : op->parameters) {
                auto i = parameter++;
                if (record.payload.size() != 4)
                    continue;
                std::string raw(record.label.begin(), record.label.end());
                if (raw == "ListSize" || raw == "DelColumns" || raw == "AddColumns" || raw.starts_with("CtrlCount"))
                    continue;
                auto key = "batch.field." + raw;
                auto caption = tr(key);
                label(dynamic_id++, PanelScroll, {8, y, w - 79, 28}, caption == key ? raw : caption, 12);
                ui::Widget field{dynamic_id++,
                                 PanelScroll,
                                 ui::Kind::TextField,
                                 {w - 66, y, 73, 28},
                                 0,
                                 std::to_string(read_pref_i32(record.payload))};
                field.on_event = [this, cfg, i](auto& s, auto id, const auto& e) {
                    if (e.type != ui::Input::Change)
                        return;
                    auto text = s.get(id).text;
                    int n{};
                    auto [last, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
                    if (ec == std::errc{} && last == text.data() + text.size())
                        cfg().parameters.at(i).payload = pref_i32_payload(n);
                };
                put(std::move(field));
                y += 32;
            }
        }
    }
    scroll_panel(PanelScroll, y + 6);
}
} // namespace retas::studio
