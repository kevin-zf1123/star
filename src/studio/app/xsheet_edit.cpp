#include "app.hpp"
#include <algorithm>
#include <charconv>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
struct Range {
    std::size_t track, frame, tracks, frames;
    explicit Range(const SheetView& s)
        : track(std::min(s.cursor.track, s.anchor.track)), frame(std::min(s.cursor.frame, s.anchor.frame)),
          tracks(std::max(s.cursor.track, s.anchor.track) - track + 1),
          frames(std::max(s.cursor.frame, s.anchor.frame) - frame + 1) {}
    std::size_t end() const { return frame + frames; }
};
std::size_t integer(const std::string& s, bool zero = false) {
    unsigned n = 0;
    auto [p, e] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (e != std::errc{} || p != s.data() + s.size() || (!zero && !n))
        throw std::invalid_argument(tr(zero ? "xsheet.nonnegative" : "dialogs.enter_a_positive_integer"));
    return n;
}
std::string operation_name(FillMode mode) {
    constexpr const char* keys[]{
        "xsheet.batch", "xsheet.between", "xsheet.repeat", "xsheet.transfer", "xsheet.format", "xsheet.make"};
    return tr(keys[unsigned(mode)]);
}
ExposureBlock block(const Project& project, ScoreBank bank, Range r) {
    return read_exposures(project.sheet()->data(), bank, r.track, r.frame, r.tracks, r.frames, project.encoding());
}
void check_range(const ScoreGeneral& general, Range r) {
    const auto length = std::size_t(general.frame_count), count = std::size_t(general.layer_count);
    if (!r.frames || r.frame >= length || r.frames > length - r.frame || !r.tracks || r.track >= count ||
        r.tracks > count - r.track)
        throw std::out_of_range(tr("xsheet.outside"));
}
DrawingRange drawing_area(const SheetView& x, const ScoreData& s) {
    Range r(x);
    if (x.loop)
        return {x.cursor.bank, 0, 0, std::size_t(s.general.layer_count), std::size_t(s.general.frame_count)};
    return {x.cursor.bank, r.track, r.frame, r.tracks, r.frames};
}
std::string cell_title(const ScoreData& s, ScoreBank bank, const Range& range, NativePreferenceEncoding enc) {
    auto name = [&](std::size_t t) { return decode_native_preference_text(layers(s, bank).at(t).name, enc); };
    auto label = tr(bank == ScoreBank::Primary ? "inspector.key_animation" : "inspector.inbetween");
    label += "  " + name(range.track);
    if (range.tracks > 1)
        label += " – " + name(range.track + range.tracks - 1);
    return label + "   /   " + std::to_string(range.frame + 1) + " – " + std::to_string(range.end()) + " f";
}
} // namespace
void App::sheet_history(bool redo) {
    if (!project.sheet() || motion)
        return;
    auto& s = *project.sheet();
    if (redo ? s.can_redo() : s.can_undo()) {
        bool full_end = range_end == std::size_t(s.data().general.frame_count - 1);
        if(project.pending_relocations() && writing_files()) {
            message(tr("app.wait_for_this_save_to_finish_before_using"));return;
        }
        if(!project.replay_timing(redo))return;
        timeline_selection.clear();
        timeline_anchor.reset();
        auto& meta = s.data().general;
        range_end =
            full_end ? std::size_t(meta.frame_count - 1) : std::min(range_end, std::size_t(meta.frame_count - 1));
        range_begin = std::min(range_begin, range_end);
        std::erase_if(motion_selection.custom,
                      [&](const auto& item) { return item.second >= std::size_t(meta.layer_count); });
        if (motion_selection.custom.empty() && motion_selection.mode == MotionSelection::Mode::Custom)
            motion_selection = {};
        if (xview.open)
            focus_cell(xview.cursor);
        else if(draft_row && *draft_row<project.timeline_tracks())
            seek_timeline(*draft_row,std::min(frame,std::size_t(meta.frame_count-1)));
        else {
            track = std::min(track, std::size_t(meta.layer_count - 1));
            seek(std::min(frame, std::size_t(meta.frame_count - 1)));
        }
        xview.error = tr(redo ? "xsheet.redid" : "xsheet.undid");
        rebuild = true;
    }
}
void App::edit_cells(Mark mark) {
    if (!xview.open || !project.sheet())
        return;
    auto& x = xview;
    auto& s = *project.sheet();
    Range r(x);
    const auto length = std::size_t(s.data().general.frame_count);
    auto value = x.entry;
    if (mark == Mark::Drawing) {
        if (value.empty()) {
            scene().focus(SheetEntry);
            x.error = tr("xsheet.enter_tip");
            if (scene().contains(SheetNotice))
                scene().set_text(SheetNotice, x.error);
            return;
        }
        if (value == "*" || value == "x" || value == "X" || value == "×")
            mark = Mark::Blank;
        else if (value == "|" || value == "｜")
            mark = Mark::Hold;
        else if (value == "○" || value == "/" || value == "\\" || value == "／" || value == "＼")
            mark = Mark::Inbetween;
        else if (value == "●" || value == "-")
            mark = Mark::Reverse;
    }
    if (r.frames == 1 && mark != Mark::Hold)
        r.frames = std::min<std::size_t>(x.step, length - r.frame);
    check_range(s.data().general, r);
    ExposureBlock next(r.tracks, std::vector<Exposure>(r.frames));
    for (auto& column : next)
        column.front() = {mark, mark == Mark::Drawing ? value : ""};
    write_exposures(s, bank, r.track, r.frame, next, project.encoding());
    focus_cell({bank, r.track, std::min(length - 1, r.end())});
    if (r.end() == length)
        x.error = tr("xsheet.end");
}
void App::sheet_clipboard(std::string_view name) {
    auto& x = xview;
    auto& s = *project.sheet();
    Range r(x);
    if (name == "EDIT_SELECTALL") {
        x.anchor = {bank, 0, 0};
        focus_cell(
            {bank, std::size_t(s.data().general.layer_count - 1), std::size_t(s.data().general.frame_count - 1)},
            true,
            false);
        return;
    }
    if (name == "EDIT_PASTE") {
        if (x.clipboard.empty())
            return;
        r.tracks = x.clipboard.size();
        r.frames = x.clipboard.front().size();
        check_range(s.data().general, r);
        write_exposures(s, bank, r.track, r.frame, x.clipboard, project.encoding());
        x.anchor = {bank, r.track, r.frame};
        focus_cell({bank, r.track + r.tracks - 1, r.end() - 1}, true);
        return;
    }
    x.clipboard = block(project, bank, r);
    if (name == "EDIT_CUT")
        edit_cells(Mark::Hold);
    x.error = tr("xsheet.copied") + std::to_string(r.tracks) + " × " + std::to_string(r.frames);
    rebuild = true;
}
void App::sheet_fill(FillMode operation) {
    if (!xview.open || !project.sheet() || xview.adding.valid())
        return;
    auto& x = xview;
    Range r(x);
    const auto& data = project.sheet()->data();
    auto& g = data.general;
    if (operation == FillMode::Inbetweens && bank != ScoreBank::Primary) {
        focus_cell({ScoreBank::Primary, r.track, r.frame});
        r = Range(x);
    }
    const auto total = std::size_t(g.frame_count);
    x.operation = operation;
    x.numbering = preferences_.numbering;
    x.error.clear();
    x.overwrite = false;
    x.cue.reset();
    x.dialog = true;
    x.fields = {};
    x.loop = false;
    const auto current = held_label(data, bank, r.track, r.frame, project.encoding());
    auto end = r.frames == 1 ? total : r.end();
    auto start = std::size_t(1);
    if (current) {
        try {
            start = integer(*current);
        } catch (const std::invalid_argument&) {
        }
    }
    auto& f = x.fields;
    f[0] = std::to_string(r.frame + 1);
    f[1] = std::to_string(end);
    f[2] = std::to_string(start);
    f[3] = std::to_string(start + (end - r.frame - 1) / x.step);
    f[4] = std::to_string(x.step);
    f[5] = "1";
    f[6] = "1";
    if (operation == FillMode::Inbetweens) {
        if (current && r.frames == 1) {
            auto& cells = data.primary_layers.at(r.track).cells;
            auto at = r.frame;
            while (at && !(cells[at].marker & 9))
                --at;
            f[0] = std::to_string(std::min(total, at + x.step) + 1);
        }
        f[1] = "1";
        f[2] = current ? std::to_string(start + 1) : "1";
    }
    if (operation == FillMode::Format) {
        f[0] = std::to_string(g.frame_count);
        f[1] = std::to_string(g.fps);
        f[2] = std::to_string(g.layer_count);
    }
    if ((operation == FillMode::Transfer || operation == FillMode::Drawings) && r.frames == 1 && r.tracks == 1)
        x.loop = true;
    if (operation == FillMode::Drawings) {
        x.vector = !project.active_id() || mode != Mode::PaintMan;
        x.missing = project.missing_in(drawing_area(x, data)).size();
        f[0] = "1920";
        f[1] = "1080";
        f[2] = "144";
    }
    rebuild = true;
}
void App::apply_fill() {
    auto& x = xview;
    auto& s = *project.sheet();
    auto g = s.data().general;
    auto number = [&](int i, bool zero = false) { return integer(x.fields.at(i), zero); };
    Range r(x);
    auto dest = bank;
    auto warn = [&]() {
        x.overwrite = true;
        x.error = tr("xsheet.confirm");
        rebuild = true;
    };
    if (x.operation == FillMode::Drawings) {
        if (x.adding.valid() || cut.job.valid() || writing())
            throw std::logic_error(tr("cut.writing"));
        auto area = drawing_area(x, s.data());
        CutSpec spec;
        if (!project.active_id()) {
            auto w = number(0), h = number(1);
            if (w > INT32_MAX || h > INT32_MAX)
                throw std::invalid_argument(tr("xsheet.outside"));
            spec.width = int(w);
            spec.height = int(h);
            spec.dpi = number(2);
        }
        spec.vector = x.vector;
        x.adding = project.prepare_drawings(area, spec);
        x.dialog = false;
        x.error = tr("xsheet.making");
        rebuild = true;
        return;
    }
    if (x.operation == FillMode::Format) {
        auto frames = number(0), rate = number(1), count = number(2);
        if (frames < 4 || frames > score_max_frames || rate > UINT16_MAX || count > score_max_layers)
            throw std::invalid_argument(tr("cut.range"));
        if ((frames < std::size_t(g.frame_count) || count < std::size_t(g.layer_count)) && !x.overwrite) {
            warn();
            return;
        }
        g.frame_count = int(frames);
        g.layer_count = int(count);
        g.fps = std::uint16_t(rate);
        s.set_general(g);
        range_begin = 0;
        range_end = frames - 1;
        motion_selection = {};
        x.dialog = false;
        focus_cell(x.cursor);
        return;
    }
    ExposureBlock prepared;
    if (x.operation == FillMode::Transfer) {
        dest = ScoreBank::Derived;
        if (x.loop) {
            r.frame = r.track = 0;
            r.frames = g.frame_count;
            r.tracks = g.layer_count;
        }
        const auto before = block(project, dest, r);
        if (!x.overwrite && std::ranges::any_of(before, [](const auto& col) {
                return std::ranges::any_of(col, [](const Exposure& e) { return e.mark != Mark::Hold; });
            })) {
            warn();
            return;
        }
        transcribe_exposures(
            s, r.track, r.frame, r.tracks, r.frames, project.encoding(), x.numbering, project.production());
        if (preferences_.numbering != x.numbering) {
            preferences_.numbering = x.numbering;
            if (!opts.settings.empty() && !settings_error)
                try {
                    preferences_.save(opts.settings);
                } catch (const std::exception& ex) {
                    message(tr(ex.what()));
                }
        }
    } else {
        if (x.operation == FillMode::Sequence) {
            auto first = number(0), last = number(1), a = number(2), b = number(3), hold = number(4),
                 loops = number(5, true), step = number(6);
            if (first > last || std::max(a, b) > 99999999 || hold > score_max_frames || step > 99999999)
                throw std::invalid_argument(tr("xsheet.invalid_range"));
            r.frame = first - 1;
            r.frames = last - r.frame;
            check_range(g, r);
            const auto gap = std::max(a, b) - std::min(a, b);
            if (gap % step)
                throw std::invalid_argument(tr("xsheet.invalid_step"));
            const auto cycle = gap / step + 1;
            if (loops && loops <= r.frames && cycle <= r.frames && hold <= r.frames)
                r.frames = std::min(r.frames, cycle * hold * loops);
            std::vector<Exposure> sequence(r.frames);
            for (std::size_t i = 0; i < r.frames; i += hold) {
                auto offset = ((i / hold) % cycle) * step;
                sequence[i] = {Mark::Drawing, std::to_string(a <= b ? a + offset : a - offset)};
            }
            prepared.assign(r.tracks, sequence);
        } else if (x.operation == FillMode::Inbetweens) {
            auto at = number(0), count = number(1, true), next = number(2), hold = number(4);
            if (count > score_max_frames || hold > score_max_frames || next > 99999999)
                throw std::invalid_argument(tr("xsheet.outside"));
            r.frame = at - 1;
            r.frames = (count + 1) * hold;
            check_range(g, r);
            std::vector<Exposure> values(r.frames);
            for (std::size_t i = 0; i < count; ++i)
                values[i * hold] = {Mark::Inbetween, {}};
            values[count * hold] = {Mark::Drawing, std::to_string(next)};
            prepared.assign(r.tracks, values);
            dest = ScoreBank::Primary;
        } else {
            auto source = block(project, bank, r);
            auto cycles = number(5);
            if (cycles > score_max_frames)
                throw std::invalid_argument(tr("xsheet.outside"));
            r.frame = r.end();
            r.frames *= cycles;
            check_range(g, r);
            for (auto& row : source) {
                auto& result = prepared.emplace_back();
                result.reserve(r.frames);
                for (std::size_t i = 0; i < cycles; ++i)
                    result.insert(result.end(), row.begin(), row.end());
            }
        }
        auto before = block(project, dest, r);
        if (!x.overwrite) {
            for (std::size_t t = 0; t < r.tracks; ++t)
                for (std::size_t i = 0; i < r.frames; ++i)
                    if (before[t][i].mark != Mark::Hold && before[t][i] != prepared[t][i]) {
                        warn();
                        return;
                    }
        }
        write_exposures(s, dest, r.track, r.frame, prepared, project.encoding());
    }
    x.dialog = false;
    const auto at = x.operation == FillMode::Inbetweens ? r.end() - number(4) : r.frame;
    focus_cell({dest, r.track, at});
    if (x.operation != FillMode::Inbetweens) {
        x.anchor = {dest, r.track + r.tracks - 1, r.end() - 1};
    }
    x.error = tr("xsheet.applied") + cell_title(s.data(), dest, r, project.encoding());
    rebuild = true;
}
void App::finish_new_drawings() {
    auto& x = xview;
    if (!x.adding.valid() || x.adding.wait_for(std::chrono::seconds(0)) != std::future_status::ready ||
        scene().captured())
        return;
    try {
        auto count = project.attach_drawings(x.adding.get());
        if (count) {
            const auto visible = project.seek_display(bank, track, frame);
            if (visible)
                mode_change(project.active().document->data.dga ? Mode::Stylos : Mode::PaintMan);
            refresh();
        }
        x.error = tr("xsheet.created") + std::to_string(count);
    } catch (const std::exception& e) {
        x.error = tr(e.what());
    }
    message(x.error);
    rebuild = true;
}
void App::sheet_fill_dialog(Box screen) {
    auto& x = xview;
    auto op = x.operation;
    const bool tall = op == FillMode::Sequence || op == FillMode::Drawings || op == FillMode::Transfer;
    float width = std::min(548.f, screen.w - 24), height = std::min(screen.h - 24, tall ? 426.f : 355.f);
    auto close = [this] {
        xview.dialog = false;
        xview.error.clear();
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - width) / 2, (screen.h - height) * .33f, width, height}, 34};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 18;
    modal.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(modal);
    label(15300, Dlg, {18, 7, width - 70, 37}, operation_name(op), 19);
    icon(15301, Dlg, {width - 48, 10, 32, 32}, Glyph::Close, tr("dialogs.cancel"), close);
    const auto full = width - 42, half = (full - 8) / 2;
    auto error = [this](const TransferError& e) {
        auto& layer = project.sheet()->data().primary_layers.at(e.track);
        return tr(e.what()) + "  " + decode_native_preference_text(layer.name, project.encoding()) + "  ·  " +
               std::to_string(e.frame + 1) + "  ·  " + e.symbol;
    };
    auto run = [this, error] {
        try {
            apply_fill();
        } catch (const TransferError& e) {
            xview.error = error(e);
            if (scene().contains(15306))
                scene().set_text(15306, xview.error);
        } catch (const std::exception& e) {
            xview.error = tr(e.what());
            if (scene().contains(15306))
                scene().set_text(15306, xview.error);
        }
    };
    const Id body = 15302;
    put({body, Dlg, Kind::Group, {17, 49, width - 25, height - 138}});
    auto item = [&](int field, int row, int column, const char* key) {
        auto id = 15320 + Id(field);
        float left = column * (half + 8), top = 68 + row * 47;
        auto label_width = std::min(129.f, half * .6f);
        label(15330 + field, body, {left, top, label_width - 2, 36}, tr(key), 13);
        Widget w{id, body, Kind::TextField, {left + label_width, top, half - label_width, 36}, 0, x.fields[field]};
        w.accessible_name = tr(key);
        w.on_event = [this, field, run](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Change) {
                xview.fields[field] = s.get(id).text;
                if (xview.overwrite) {
                    xview.overwrite = false;
                    xview.error.clear();
                    s.set_text(15306, "");
                    s.set_text(15307, tr("xsheet.apply"));
                }
            }
            if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return && !e.repeat)
                run();
        };
        put(w);
    };
    std::vector<std::string> modes;
    for (int i = 0; i <= int(FillMode::Drawings); ++i)
        modes.push_back(operation_name(FillMode(i)));
    dropdown(15303, body, {0, 1, half, 35}, modes, unsigned(op), [this](auto i) { sheet_fill(FillMode(i)); });
    label(15304,
          body,
          {half + 9, 1, half, 35},
          cell_title(project.sheet()->data(), bank, Range(x), project.encoding()),
          12);
    const char* hints[]{"xsheet.sequence_tip",
                        "xsheet.between_tip",
                        "xsheet.repeat_tip",
                        "xsheet.transfer_tip",
                        "xsheet.format_tip",
                        "xsheet.make_tip"};
    label(15305, body, {0, 39, full, 23}, tr(hints[unsigned(op)]), 12);
    if (op == FillMode::Sequence) {
        item(0, 0, 0, "cut.start");
        item(1, 0, 1, "xsheet.last_frame");
        item(2, 1, 0, "xsheet.first_number");
        item(3, 1, 1, "xsheet.last_number");
        item(4, 2, 0, "cut.hold");
        item(6, 2, 1, "xsheet.increment");
        item(5, 3, 0, "xsheet.cycles");
        label(15308, body, {half + 9, 209, half, 35}, tr("xsheet.zero_repeat"), 12);
    } else if (op == FillMode::Inbetweens) {
        item(0, 0, 0, "cut.start");
        item(1, 0, 1, "xsheet.inbetweens");
        item(4, 1, 0, "cut.hold");
        item(2, 1, 1, "xsheet.next_key");
    } else if (op == FillMode::Repeat)
        item(5, 0, 0, "xsheet.more_cycles");
    else if (op == FillMode::Transfer) {
        dropdown(
            15308, body, {0, 71, full, 37}, {tr("xsheet.selection"), tr("xsheet.entire")}, x.loop, [this](auto n) {
                xview.loop = n != 0;
                xview.overwrite = false;
                xview.error.clear();
                rebuild = true;
            });
        for (unsigned i = 0; i < 2; ++i) {
            auto mode = i ? NumberingOrder::KeyNumber : NumberingOrder::Appearance;
            button(
                15311 + i,
                body,
                {i * (half + 8), 116, half, 34},
                tr(i ? "xsheet.key_order" : "xsheet.film_order"),
                [this, mode] {
                    xview.numbering = mode;
                    xview.overwrite = false;
                    xview.error.clear();
                    rebuild = true;
                },
                x.numbering == mode);
        }
        auto& data = project.sheet()->data();
        Range range(x);
        try {
            auto t = x.loop ? x.cursor.track : range.track;
            auto first = x.loop ? 0 : range.frame;
            auto end = x.loop ? std::size_t(data.general.frame_count) : range.end();
            auto preview = preview_transcription(data, t, 1, project.encoding(), x.numbering, project.production());
            auto& row = data.primary_layers[t];
            auto name = decode_native_preference_text(row.name, project.encoding());
            label(15309, body, {0, 158, full, 23}, name + "  ·  " + tr("xsheet.transfer_hint"), 12);
            const float dx = std::max(36.f, (full - 72.f) / 11);
            float left = 69;
            label(15313, body, {0, 184, 65, 28}, tr("sheet_panels.key"), 12);
            label(15314, body, {0, 215, 65, 28}, tr("sheet_panels.ib"), 12);
            for (auto f = first; f < end && left + dx <= full; ++f) {
                auto& cell = preview.animation[0][f];
                if (cell.mark == Mark::Hold && (row.cells[f].marker & 15) == 0)
                    continue;
                auto k = exposure_marker(row.cells[f], project.encoding());
                auto d = cell.mark == Mark::Drawing ? cell.label : cell.mark == Mark::Blank ? "×" : "│";
                auto span = (k.size() > 3 || d.size() > 3) ? std::max(dx, 68.f) : dx;
                span = std::min(span, full - left);
                label(dynamic_id++, body, {left, 184, span, 28}, k, 14, ui::Align::Center);
                label(dynamic_id++, body, {left, 215, span, 28}, d, 14, ui::Align::Center);
                left += span;
            }
        } catch (const TransferError& ex) {
            x.error = error(ex);
        } catch (const std::exception& ex) {
            x.error = tr(ex.what());
        }
    } else if (op == FillMode::Drawings) {
        dropdown(15308,
                 body,
                 {0, 71, half, 37},
                 {tr("xsheet.selection"), tr("xsheet.current_bank")},
                 x.loop,
                 [this](auto n) {
                     xview.loop = n != 0;
                     xview.missing = project.missing_in(drawing_area(xview, project.sheet()->data())).size();
                     rebuild = true;
                 });
        dropdown(15309,
                 body,
                 {half + 8, 71, half, 37},
                 {tr("dialogs.stylos_vector_dga"), tr("dialogs.paintman_raster_cel")},
                 !x.vector,
                 [this](auto n) { xview.vector = n == 0; });
        label(15314, body, {0, 115, full, 33}, tr("xsheet.will_create") + std::to_string(x.missing), 14);
        if (!project.active_id()) {
            item(0, 2, 0, "dialogs.width_px");
            item(1, 2, 1, "dialogs.height_px");
            item(2, 3, 0, "dialogs.resolution_dpi");
        } else {
            auto& base = project.active().document->data.base;
            label(15315,
                  body,
                  {0, 156, full, 29},
                  std::to_string(base.width()) + " × " + std::to_string(base.height()) + " px   " +
                      std::to_string(int(base.dpi)) + " dpi",
                  14);
        }
    } else {
        item(0, 0, 0, "cut.frames");
        item(1, 0, 1, "cut.fps");
        item(2, 1, 0, "cut.tracks");
    }
    scene().set_vertical_scroll(body, tall ? 255 : 169, 0);
    label(15306, Dlg, {18, height - 87, width - 36, 27}, x.error, 12);
    button(15310, Dlg, {width - 252, height - 51, 103, 37}, tr("dialogs.cancel"), close);
    button(15307,
           Dlg,
           {width - 142, height - 51, 124, 37},
           tr(x.overwrite ? "xsheet.overwrite" : "xsheet.apply"),
           run,
           true,
           op != FillMode::Drawings || x.missing > 0);
}
bool App::sheet_key(const ui::Event& e) {
    if (e.type != ui::Input::KeyDown || xview.drag || !project.has_sheet_view())
        return false;
    auto& x = xview;
    auto name = keys.command(e.key, e.modifiers, "xsheet");
    if (name.empty())
        name = keys.command(e.key, e.modifiers);
    if (scene().contains(SheetImageBox) && !scene().contains(SheetGrid)) {
        if (name == "STUDIO_CANCEL") {
            sheet_display(SheetDisplay::Grid);
            return true;
        }
        if (name == "XS_PAGE_UP" || name == "XS_PAGE_DOWN") {
            const auto current = x.readers[0].page;
            change_sheet_image(0, name == "XS_PAGE_DOWN" ? current + 1 : current ? current - 1 : 0);
            return true;
        }
        if (name.starts_with("XS_") || name.starts_with("EDIT_") || name.starts_with("STUDIO_SHEET_") ||
            (e.key >= ui::Key('0') && e.key <= ui::Key('9') && !e.modifiers))
            return true;
    }
    if(!project.sheet())return false;
    auto& g = project.sheet()->data().general;
    if (name == "EDIT_UNDO" || name == "EDIT_REDO" || name == "STUDIO_SHEET_UNDO" || name == "STUDIO_SHEET_REDO") {
        sheet_history(name == "EDIT_REDO" || name == "STUDIO_SHEET_REDO");
        return true;
    }
    if (name == "EDIT_UNDOANDREDO") {
        sheet_history(project.sheet()->can_redo());
        return true;
    }
    if (name == "EDIT_DESELECT") {
        focus_cell(x.cursor);
        return true;
    }
    if (name == "EDIT_COPY" || name == "EDIT_CUT" || name == "EDIT_PASTE" || name == "EDIT_SELECTALL") {
        sheet_clipboard(name);
        return true;
    }
    if (name == "FILE_SAVE") {
        save_all();
        return true;
    }
    if (name == "STUDIO_CANCEL") {
        if (!x.entry.empty()) {
            x.entry.clear();
            scene().set_text(SheetEntry, "");
        } else
            toggle_sheet();
        return true;
    }
    if (name == "XS_ENTER") {
        edit_cells(Mark::Drawing);
        return true;
    }
    if (name == "XS_CLEAR" || name == "EDIT_CLEAR") {
        if (!x.entry.empty()) {
            auto at = x.entry.size() - 1;
            while (at && (static_cast<unsigned char>(x.entry[at]) & 0xc0) == 0x80)
                --at;
            x.entry.resize(at);
            scene().set_text(SheetEntry, x.entry);
        } else
            edit_cells(Mark::Hold);
        return true;
    }
    if (name == "XS_BLANK" || name == "XS_HOLD" || name == "XS_TICK" || name == "XS_REVERSE") {
        edit_cells(name == "XS_BLANK"  ? Mark::Blank
                   : name == "XS_HOLD" ? Mark::Hold
                   : name == "XS_TICK" ? Mark::Inbetween
                                       : Mark::Reverse);
        return true;
    }
    if (name.starts_with("XS_")) {
        auto a = x.cursor;
        bool extend = name.ends_with("_RANGE");
        if (name.starts_with("XS_UP")) {
            if (a.frame)
                --a.frame;
        } else if (name.starts_with("XS_DOWN"))
            a.frame = std::min(a.frame + 1, std::size_t(g.frame_count - 1));
        else if (name == "XS_HOME")
            a.frame = 0;
        else if (name == "XS_END")
            a.frame = g.frame_count - 1;
        else if (name == "XS_PAGE_UP")
            a.frame -= std::min(a.frame, std::size_t(g.fps));
        else if (name == "XS_PAGE_DOWN")
            a.frame = std::min(a.frame + g.fps, std::size_t(g.frame_count - 1));
        else if (name.starts_with("XS_LEFT") || name.starts_with("XS_RIGHT")) {
            const auto count = std::size_t(g.layer_count);
            auto col = (bank == ScoreBank::Derived ? count : 0) + track;
            if (name.starts_with("XS_LEFT"))
                col = col ? col - 1 : 0;
            else
                col = std::min(col + 1, 2 * count - 1);
            a = {col >= count ? ScoreBank::Derived : ScoreBank::Primary, col % count, frame};
        }
        focus_cell(a, extend);
        return true;
    }
    const auto ch = int(e.key);
    if (!keys.modifiers(e.modifiers) &&
        ((ch >= '0' && ch <= '9') || (!x.entry.empty() && ch >= 'A' && ch <= 'Z'))) {
        if (!x.number_keys)
            x.entry.clear();
        x.number_keys = true;
        if (x.entry.size() < 8)
            x.entry.push_back(char(ch));
        if (scene().contains(SheetEntry))
            scene().set_text(SheetEntry, x.entry);
        return true;
    }
    return false;
}
} // namespace retas::studio
