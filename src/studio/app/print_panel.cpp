#include "app.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <charconv>
namespace retas::studio {
namespace {
unsigned number(const std::string& text, bool zero = false) {
    unsigned n{};
    auto [p, err] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (err != std::errc{} || p != text.data() + text.size() || (!zero && !n))
        throw std::invalid_argument("print.dimensions");
    return n;
}
print::Settings page_settings(const auto& editor) {
    auto page = editor.draft;
    page.margin_mm = number(editor.margin, true);
    page.rows = number(editor.rows);
    page.tracks = number(editor.columns);
    if (page.margin_mm >= 105) throw std::invalid_argument("print.margin_error");
    return page;
}
} // namespace
void App::open_print(bool manual) {
    if (gesture || dialog || opening.valid() || printer.prepare.valid())
        return;
    if (!project.sheet() && (!project.active_id() || project.blank()))
        return;
    close_popup_panel();
    printer = {};
    printer.visible = true;
    printer.sheet = project.sheet() && (xview.open || !project.active_id() || project.blank());
    printer.preview = manual;
    printer.draft = preferences_.page;
    printer.rows = std::to_string(printer.draft.rows);
    printer.columns = std::to_string(printer.draft.tracks);
    printer.margin = std::to_string(printer.draft.margin_mm);
    rebuild = true;
}
void App::print_start(bool pdf) {
    if (!printer.visible || printer.prepare.valid() || dialog)
        return;
    try {
        const auto draft = page_settings(printer);
        auto prefs = preferences_;
        prefs.page = draft;
        if (!printer.preview && !pdf)
            apply_preferences(SettingsArea::Print, std::move(prefs),
                              !settings_error && !opts.settings.empty() ? SettingsChoice::Save : SettingsChoice::Session);
        else {
            if (!settings_error && !opts.settings.empty()) prefs.save(opts.settings);
            preferences_.page = draft;
        }
        if (!printer.preview && !pdf) {
            printer.visible = false;
            rebuild = true;
            return;
        }
        if (pdf && printer.file.empty()) {
            dialog = true;
            window->save_file(printer.sheet ? "Timing.pdf" : "Drawing.pdf", [this](std::string path) {
                dialog = false;
                if (!printer.visible || path.empty())
                    return;
                printer.file = path_of(path);
                if (printer.file.extension().empty())
                    printer.file += ".pdf";
                if (printer.file.extension() != ".pdf" && printer.file.extension() != ".PDF") {
                    printer.file.clear();
                    printer.error = tr("print.pdf_name");
                    rebuild = true;
                    return;
                }
                print_start(true);
            });
            return;
        }
        std::optional<ScoreData> sheet;
        std::optional<DocumentData> doc;
        auto name = project.cut_name();
        print::CueLegend legend;
        if (printer.sheet) {
            legend = {tr("cue.dialogue"),
                      tr("cue.camera"),
                      tr("cue.audio"),
                      {tr("cue.text"), tr("cue.arrow"), tr("cue.fade_in"), tr("cue.fade_out"), tr("cue.overlap")},
                      project.media().tracks()};
            if (auto sound = native_audio()) {
                sound->name = utf8(sound->file.filename());
                legend.media.push_back(*sound);
            }
            sheet = project.sheet()->data();
            name += "   " + tr(bank == ScoreBank::Derived ? "inspector.inbetween" : "inspector.key_animation");
        } else
            doc = project.active().document->data;
        auto file = pdf ? printer.file : fs::path{};
        printer.file = file;
        printer.prepare = std::async(std::launch::async,
                                     [file,
                                      draft,
                                      doc = std::move(doc),
                                      sheet = std::move(sheet),
                                      legend = std::move(legend),
                                      name = std::move(name),
                                      bank = bank,
                                      encoding = project.encoding(),
                                      wake = window->waker()] {
                                         struct Done {
                                             std::function<void()> notify;
                                             ~Done() {
                                                 if (notify)
                                                     notify();
                                             }
                                         } done{wake};
                                         auto book = sheet
                                                         ? print::sheet(*sheet, bank, encoding, draft, name, legend)
                                                         : print::drawing(*doc, draft);
                                         if (!file.empty()) {
                                             auto bytes = book.pdf();
                                             storage_detail::write_new_checked(file, bytes, {});
                                             return print::Book{};
                                         }
                                         return book;
                                     });
        printer.visible = false;
        message(tr("print.preparing"));
    } catch (const std::exception& ex) {
        printer.error = tr(ex.what());
        printer.file.clear();
    }
    rebuild = true;
}
void App::poll_print() {
    using namespace std::chrono_literals;
    if (!printer.prepare.valid() || printer.prepare.wait_for(0s) != std::future_status::ready)
        return;
    try {
        auto book = printer.prepare.get();
        if (!printer.file.empty())
            message(tr("print.saved") + utf8(printer.file.filename()));
        else if (!print::present(book))
            message(tr("print.unavailable"));
        else
            message({});
    } catch (const std::exception& ex) {
        message(tr(ex.what()));
    }
    printer.file.clear();
}
void App::print_dialog(ui::Rect canvas) {
    using ui::Id;
    using ui::Kind;
    using ui::Widget;
    auto& editor = printer;
    auto& d = editor.draft;
    const float w = std::min(494.f, canvas.w - 20), h = std::min(339.f, canvas.h - 18);
    auto close = [this] {
        printer.visible = false;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {canvas.x + (canvas.w - w) / 2, canvas.y + (canvas.h - h) / 2, w, h}, 35};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(modal), SettingsClose, [this, close] {
        bool dirty = true;
        try { dirty = page_settings(printer) != preferences_.page; }
        catch (const std::invalid_argument&) { /* Keep invalid fields editable or discardable. */ }
        request_settings_exit(SettingsArea::Print, dirty, [this, close](SettingsChoice choice) {
            if (choice != SettingsChoice::Discard) {
                auto prefs = preferences_;
                try { prefs.page = page_settings(printer); }
                catch (const std::invalid_argument& e) {
                    printer.error = tr(e.what());
                    rebuild = true;
                    return;
                }
                apply_preferences(SettingsArea::Print, std::move(prefs), choice);
            }
            close();
        });
    });
    label(
        21800, Dlg, {18, 10, w - 36, 32}, tr(editor.preview ? "key_manager.print" : "key_manager.page_setup"), 18);
    auto col = (w - 44) / 2;
    button(
        21801,
        Dlg,
        {18, 52, col, 32},
        tr("print.artwork"),
        [this] {
            printer.sheet = false;
            rebuild = true;
        },
        !editor.sheet,
        project.active_id() && !project.blank());
    button(
        21802,
        Dlg,
        {w / 2 + 4, 52, col, 32},
        tr("xsheet.on_canvas"),
        [this] {
            printer.sheet = true;
            rebuild = true;
        },
        editor.sheet,
        bool(project.sheet()));
    dropdown(21803,
             Dlg,
             {18, 96, col, 32},
             {"A4", "A3", "B4 (JIS)", tr("print.letter")},
             std::size_t(d.paper),
             [this](auto n) { printer.draft.paper = print::Paper(n); });
    dropdown(21804,
             Dlg,
             {w / 2 + 4, 96, col, 32},
             {tr("print.portrait"), tr("print.landscape")},
             d.landscape,
             [this](auto n) { printer.draft.landscape = n != 0; });
    auto field = [&](Id id, float x, float w, std::string& value, const char* key) {
        label(id, Dlg, {x, 140, w, 24}, tr(key), 12);
        Widget text{id + 1, Dlg, Kind::TextField, {x, 166, w, 33}, 0, value};
        text.accessible_name = tr(key);
        text.on_event = [&value](auto& scene, Id id, const auto& e) {
            if (e.type == ui::Input::Change)
                value = scene.get(id).text;
        };
        put(std::move(text));
    };
    float unit = (w - 52) / 3;
    field(21805, 18, unit, editor.margin, "print.margin");
    if (editor.sheet) {
        field(21807, 26 + unit, unit, editor.rows, "print.rows");
        field(21809, 34 + 2 * unit, unit, editor.columns, "print.columns");
    } else {
        dropdown(
            21807, Dlg, {26 + unit, 166, unit, 33}, {tr("print.physical"), tr("print.fit")}, d.fit, [this](auto n) {
                printer.draft.fit = n != 0;
            });
        button(
            21809,
            Dlg,
            {34 + unit * 2, 166, unit, 33},
            tr("print.frames"),
            [this] {
                printer.draft.frames = !printer.draft.frames;
                rebuild = true;
            },
            d.frames);
    }
    label(21811,
          Dlg,
          {18, 211, w - 36, 38},
          editor.error.empty() ? tr(editor.sheet ? "print.split" : "print.clean") : editor.error,
          12);
    button(21812, Dlg, {18, h - 54, 123, 34}, tr("print.export"), [this] { print_start(true); });
    button(21813, Dlg, {w - 234, h - 54, 92, 34}, tr("settings.close"), [this]{dismiss_settings();});
    button(
        21814,
        Dlg,
        {w - 132, h - 54, 114, 34},
        tr(editor.preview ? "print.present" : "key_manager.ok"),
        [this] { print_start(false); },
        true);
}
} // namespace retas::studio
