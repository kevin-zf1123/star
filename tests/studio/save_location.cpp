#include "app.hpp"
#include "support.hpp"
#include "retas/brush/dga.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace retas;
using namespace retas::studio;
using namespace std::chrono_literals;
namespace {
using ui::Device;
using ui::Input;
using ui::Point;
using ui::Kind;
constexpr auto bank = ScoreBank::Derived;

struct Fixture {
    Temporary scratch;
    fs::path folder, archive;
    explicit Fixture(const fs::path& sample) {
        auto path = scratch.path / "shared";
        fs::create_directories(path);
        folder = fs::canonical(path) / (sample.empty() ? fs::path("take") : sample.stem());
        archive = folder;
        archive += ".zip";
        if (sample.empty()) {
            CutSpec spec;
            spec.frames = 12;
            spec.drawings = 3;
            spec.tracks = 1;
            spec.width = 320;
            spec.height = 180;
            auto p = Project::create_cut(spec);
            p.finish_cut(p.publish_cut(archive, bank, true).get());
        } else {
            // Exercise a received archive only through isolated copies.
            require(sample.extension() == ".zip" && !sample.stem().empty() && sample.stem() != "." &&
                        sample.stem() != "..",
                    "invalid ZIP test input");
            fs::copy_file(sample, archive);
        }
        auto p = Project::open(archive);
        require(p.packed(), "fixture is not a project archive");
        fs::copy(p.root(), folder, fs::copy_options::recursive);
    }
};
struct BlockReplace {
    fs::path file;
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit BlockReplace(const fs::path& target) : file(target) {
        // A reader may allow ordinary reads and writes but deny replacement.
        handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
        require(handle != INVALID_HANDLE_VALUE, "cannot hold test reader");
    }
    ~BlockReplace() {
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
    }
#else
    fs::perms prior{};
    explicit BlockReplace(const fs::path& target) : file(target.parent_path()) {
        prior = fs::status(file).permissions();
        fs::permissions(file, fs::perms::owner_read | fs::perms::owner_exec);
    }
    ~BlockReplace() {
        std::error_code ec;
        fs::permissions(file, prior, ec);
    }
#endif
};
auto lines(const DocumentData& data) {
    const auto& layer = data.layers.at(data.current_layer);
    return brush::drawing_strokes(layer, std::size_t(layer.current_plane));
}
struct Test {
    App& app;
    Fixture& cases;
    auto& scene() { return app.scene(); }
    void pump(auto predicate) {
        auto until = Clock::now() + 35s;
        do {
            app.idle();
            if (Clock::now() > until)
                throw std::runtime_error("event loop timed out: " + app.status);
            std::this_thread::yield();
        } while (!predicate());
    }
    void settle() {
        pump([&] {
            return !app.home.locating.valid() && !app.opening.valid() && !app.busy() && !app.releasing() &&
                   !app.group_job.valid() && !app.rebuild && app.requested.empty() && !app.recovery_pending() &&
                   app.deferred.empty();
        });
        scene().paint();
    }
    void pointer(Input type, Point pt) {
        ui::Event e{type, Device::Pen, 7};
        e.position = pt;
        e.pressure = .65f;
        e.button = 1;
        scene().dispatch(e);
    }
    void recent(const fs::path& file) {
        if (!app.home.visible)
            app.show_home();
        settle();
        auto row = std::ranges::find(app.home.recent, file, &RecentProject::path);
        require(row != app.home.recent.end(), "recent project disappeared");
        const auto box = scene().bounds(21011);
        auto point = Point{box.x + box.w / 2, box.y + 40 + 94.f * (row - app.home.recent.begin())};
        auto button = scene().hit(point);
        require(button && scene().get(button).kind == Kind::Button, "missing recent button");
        const bool packed = file.extension() == ".zip";
        auto title = scene().get(button).accessible_name;
        require(title.find(packed ? ".zip" : tr("save.folder")) != title.npos, "ambiguous project tile");
        pointer(Input::Down, point);
        pointer(Input::Up, point);
        settle();
        require(!app.home.visible && app.project.packed() == packed &&
                    fs::equivalent(app.project.source_path(), file) && fs::equivalent(app.write_destination(), file),
                "recent list opened the wrong project");
        require(app.caption().find(packed ? ".zip" : tr("save.folder")) != std::string::npos,
                "caption hid the actual destination");
        auto film = std::ranges::find_if(app.project.drawings(), [](auto& d) {
            return !d.reference_only && d.document && d.document->data.dga && d.bank == bank && d.track == "A" &&
                   d.number == "1";
        });
        require(film != app.project.drawings().end(), "expected an editable A1");
        app.activate(film->id);
        app.choose_tool(Tool::Pen, "pen/thin");
        settle();
        require(app.project.active_id() == film->id, "wrong active drawing");
    }
    void reopen_positions() {
        auto jump = [&](const fs::path& path, std::size_t frame) {
            app.open(path);
            settle();
            require(!app.home.visible && fs::equivalent(app.project.source_path(), path), "position test open");
            app.seek(frame);
            settle();
            auto target = app.project.active().name;
            require(!app.project.blank() && !app.project.modified(), "cursor move dirtied an open project");
            app.close_session();
            settle();
            app.home.flush();
            require(app.home.visible && !app.home.read_error, "position was not saved after closing a project");
            return target;
        };
        auto folder = jump(cases.folder, 8);
        auto packed = jump(cases.archive, 1);
        require(folder != packed, "test needs distinct holds");
        // A fresh home has no shared runtime drawing identifiers. Extraction
        // roots also change on every open of a .zip.
#ifdef __APPLE__
        if (utf8(cases.folder).starts_with("/private/var/")) {
            auto alias = path_of(utf8(cases.folder).substr(8));
            require(alias != cases.folder && fs::equivalent(alias, cases.folder), "missing macOS path alias");
            app.open_recent(alias);
            settle();
            require(!app.home.visible && app.frame == 8 && app.project.active().name == folder,
                    "private and public spellings opened different films");
            app.close_session();
            settle();
            app.home.flush();
        }
#endif
        app.home = Home{};
        app.home.start(app.opts.settings, {});
        app.home.flush();
        auto check = [&](auto path, std::size_t frame, const auto& name, bool recent) {
            if (recent)
                app.open_recent(path);
            else
                app.open(path);
            settle();
            require(!app.unbound && app.frame == frame && app.track == 0 && app.bank == bank &&
                        app.project.active().name == name && !app.project.modified() &&
                        app.project.resolve(bank, 0, frame) == app.project.active_id(),
                    "reopen lost the last drawing or position inside its hold");
            app.close_session();
            settle();
            app.home.flush();
        };
        require(app.home.recent.size() == 2, "opening and closing introduced duplicate paths");
        check(cases.folder, 8, folder, true);
        check(cases.archive, 1, packed, false);
        check(cases.archive, 1, packed, true);
        check(cases.folder, 8, folder, false);
        auto row = std::ranges::find(app.home.recent, cases.folder, &RecentProject::path);
        require(row != app.home.recent.end() && row->drawing, "missing active drawing record");
        // Open a second copy in memory to simulate an external edit without
        // publishing over the fixture that exercises archive saves below.
        {
            auto changed = Project::open(cases.folder);
            auto id = changed.resolve(bank, 0, 8);
            require(id && changed.drawing(*id).name == folder, "missing retiming fixture");
            set_exposure(*changed.sheet(), bank, 0, 2, {Mark::Drawing, "1"}, changed.encoding());
            set_exposure(*changed.sheet(), bank, 0, 10, {Mark::Drawing, "3"}, changed.encoding());
            auto moved = app.home.restore_drawing(changed);
            require(moved && !moved->unbound && moved->frame == 10 && changed.active_id() == id,
                    "retiming opened the new occupant of the saved frame");
            changed.mark_blank(bank, 0, 10);
            auto cells = changed.sheet()->data().derived_layers;
            auto unplaced = app.home.restore_drawing(changed);
            require(unplaced && unplaced->unbound && unplaced->frame == 8 && changed.active_id() == id &&
                        changed.sheet()->data().derived_layers == cells,
                    "unplaced film changed the sheet");
            auto draft = changed.add_draft("Rough");
            changed.set_draft(draft, 7, *id);
            auto prior = *row->drawing;
            row->drawing->draft = draft;
            row->drawing->unbound = true;
            auto recovery = app.home.restore_drawing(changed);
            require(recovery && recovery->draft == draft && recovery->frame == 8 && recovery->unbound &&
                        changed.active_id() == id && changed.sheet()->data().derived_layers == cells,
                    "restoring a draft selected a published track");
            row->drawing = std::move(prior);
        }
        row->drawing->member = "../gone.dga";
        app.open_recent(cases.folder);
        settle();
        require(!app.project.blank() && app.frame == 0 && !app.project.modified(), "missing member did not fall back");
        app.close_session();
        settle();
        std::cout << "Independent folder and ZIP positions restored through File and Recent" << std::endl;
    }
    void draw(float y) {
        const auto count = lines(app.project.active().document->data).size();
        auto sheet = app.paper;
        auto point = [&](float x) { return Point{sheet.x + sheet.w * x, sheet.y + sheet.h * y}; };
        require(scene().hit(point(.27f)) == Canvas, "pen missed canvas");
        pointer(Input::Down, point(.27f));
        pointer(Input::Move, point(.36f));
        pointer(Input::Move, point(.54f));
        pointer(Input::Up, point(.62f));
        settle();
        require(lines(app.project.active().document->data).size() == count + 1, "stroke did not commit");
    }
    void run(bool synthetic) {
        if (synthetic)
            reopen_positions();
        recent(cases.folder);
        const auto paper = app.project.active().document->path;
        const auto untouched = read_file(cases.archive);
        auto initial = read_file(paper);
        draw(.29f);
        app.menu_action("FILE_SAVE");
        settle();
        auto folder_saved = read_file(paper);
        require(initial != folder_saved && untouched == read_file(cases.archive) &&
                    lines(decode_cel(folder_saved)) == lines(app.project.active().document->data),
                "saving the directory changed its ZIP sibling or failed to publish the DGA");
        std::cout << "Directory from Recent: " << initial.size() << " to " << folder_saved.size()
                  << " bytes, sibling ZIP untouched" << std::endl;
        draw(.41f);
        auto expected = lines(app.project.active().document->data);
        {
            BlockReplace block(paper);
            app.menu_action("FILE_SAVE");
            settle();
            require(read_file(paper) == folder_saved && app.project.modified(),
                    "failed replacement damaged the original");
            std::cout << "Write refused: " << app.save_error << ", " << app.recovery_notice() << std::endl;
            require(!app.save_error.empty() && app.recovery == ProjectSession::Recovery::Local &&
                        scene().contains(18440) && app.save_target == paper,
                    "write error or session recovery lost");
            auto session = SessionArchive::read(app.session_path());
            require(session.recovered && lines(session.project.active().document->data) == expected,
                    "the latest drawing was missing from local recovery");
            app.message("another tool");
            require(scene().contains(18440), "the next operation erased a write failure");
        }
        auto choose = [&](ui::Id id) {
            require(scene().contains(id) && scene().get(id).enabled, "missing recovery action");
            auto action = scene().get(id).on_event;
            action(scene(), id, {Input::Action});
            settle();
        };
        require(scene().contains(SaveBackup) && scene().contains(SaveElsewhere) && scene().contains(SaveForce),
                "overwrite refusal did not offer a backup, separate save and replacement");
        choose(SaveForce);
        require(scene().contains(SaveConfirmed) && read_file(paper) == folder_saved, "force wrote before confirmation");
        choose(SaveBack);
        choose(SaveRetry);
        folder_saved = read_file(paper);
        require(lines(decode_cel(folder_saved)) == expected && app.save_error.empty() && !scene().contains(18440),
                "retry did not clear the warning or save both strokes");
        recent(cases.archive);
        const auto in_archive = app.project.active_id();
        require(lines(app.project.active().document->data) == lines(decode_cel(initial)),
                "opened folder contents instead of the archive");
        draw(.57f);
        auto packed_saved = lines(app.project.active().document->data);
        app.menu_action("FILE_SAVE");
        settle();
        auto check = Project::open(cases.archive);
        auto id = check.resolve(bank, 0, 0);
        if (!id)
            id = in_archive;
        require(lines(check.drawing(*id).document->data) == packed_saved && read_file(paper) == folder_saved &&
                    read_file(cases.archive) != untouched,
                "saving the ZIP changed the sibling directory or failed to publish");
        recent(cases.folder);
        require(lines(app.project.active().document->data) == expected, "switching back selected the wrong document");
        std::cout << "Archive from Recent: " << packed_saved.size() << " lines, directory " << expected.size()
                  << " lines. Recovery and retry passed." << std::endl;
    }
};
}  // namespace
int main(int argc, char** argv) try {
    if (argc != 2 && argc != 3)
        return 2;
    Fixture cases(argc == 3 ? fs::absolute(argv[2]) : fs::path{});
    Options options;
    options.worker = fs::absolute(argv[1]);
    options.settings = cases.scratch.path / "settings.json";
    {
        Home seeder;
        seeder.start(options.settings, {});
        seeder.remember({cases.folder, "same"});
        seeder.remember({cases.archive, "same"});
        seeder.flush();
    }
    App app(options);
    ui::Callbacks callbacks;
    callbacks.start = [&](auto& w) {
        app.initialize_window(w);
        app.show_home();
    };
    callbacks.layout = [&](auto&) { app.rebuild = true; };
    bool running{};
    callbacks.idle = [&](auto& w) {
        app.idle();
        if (running || !app.home.ready || !app.brush_book.ready || translations().pending() || app.rebuild)
            return;
        running = true;
        Test{app, cases}.run(argc == 2);
        w.close();
    };
    ui::WindowOptions window;
    window.hidden = true;
    window.width = 1366;
    window.height = 925;
    return ui::run(window, std::move(callbacks));
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
