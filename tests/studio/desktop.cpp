#include "support.hpp"
#include <algorithm>
#include <cmath>
#include <thread>
#include "app.hpp"
#include "retas/vector_color_metadata.hpp"
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
struct Exercise {
    App& app;
    Temporary temp;
    int stage{-6};
    std::vector<int> lines;
    DrawingId first{};
    void click(ui::Id id) {
        auto& s = app.scene();
        if (!s.contains(id))
            throw std::runtime_error("missing control " + std::to_string(id));
        for (auto [_, host] : app.panels.scrolls) {
            bool inside = false;
            for (auto parent = s.get(id).parent; parent; parent = s.get(parent).parent)
                if (parent == host)
                    inside = true;
            if (!inside)
                continue;
            auto item = s.bounds(id), area = s.bounds(host);
            if (item.y >= area.y && item.y + item.h <= area.y + area.h)
                continue;
            ui::Event wheel{ui::Input::Wheel};
            wheel.position = {area.x + area.w / 2, area.y + area.h / 2};
            wheel.wheel.y = (area.y + area.h / 2 - item.y - item.h / 2) / 30;
            s.dispatch(wheel);
        }
        auto b = s.bounds(id);
        ui::Event e{ui::Input::Down};
        e.position = {b.x + b.w / 2, b.y + b.h / 2};
        if (s.hit(e.position) != id || !s.get(id).enabled)
            throw std::runtime_error("inaccessible control " + std::to_string(id));
        s.dispatch(e);
        e.type = ui::Input::Up;
        s.dispatch(e);
    }
    void key(ui::Key key) {
        ui::Event e{ui::Input::KeyDown, ui::Device::Keyboard};
        e.key = key;
        app.scene().dispatch(e);
    }
    void stroke(float y, bool cancel = false) {
        auto& s = app.scene();
        const auto paper = app.paper;
        ui::Event e{ui::Input::Down, ui::Device::Pen, 7};
        e.pressure = .35f;
        e.position = {paper.x + paper.w * .25f, paper.y + paper.h * y};
        s.dispatch(e);
        for (int n = 1; n <= 8; ++n) {
            e.type = ui::Input::Move;
            e.position.x += paper.w / 24;
            e.pressure = .25f + .075f * n;
            s.dispatch(e);
        }
        if (cancel) {
            s.dispatch({ui::Input::WindowBlur});
            require(!app.gesture && !s.captured(), "blur did not cancel contact");
            s.dispatch({ui::Input::WindowFocus});
        } else {
            e.type = ui::Input::Up;
            s.dispatch(e);
            const auto start = std::chrono::steady_clock::now();
            while (app.releasing()) {
                app.preview_gesture();
                app.drain_input();
                require(std::chrono::steady_clock::now() - start < std::chrono::seconds(30),
                        "pen release not published");
                std::this_thread::yield();
            }
        }
    }
    auto ids() const { return vector_line_plane_references(*app.project.active().document->data.active_plane()); }
    void inspect() {
        auto& s = app.scene();
        const auto generation = app.project.key(first);
        const auto before = app.cache.at(first).pixels;
        const auto strokes = ids();
        ui::Event c{ui::Input::KeyDown, ui::Device::Keyboard};
        c.key = ui::Key('C');
        c.modifiers = ui::Command;
        require(!app.keyboard(c), "inspection intercepted copy");
        c.modifiers = 0;
        require(app.keyboard(c) && app.options.tool == Tool::Inspect, "inspection shortcut");
        app.layout();
        require(app.inspection && app.inspection->lines.size() == 2 && s.contains(717), "missing DGA data");
        click(703);
        app.layout();
        require(app.inspection->stroke == 1, "inspect next line");
        ui::Event point{ui::Input::Down, ui::Device::Eraser, 9};
        point.position = {app.paper.x + app.paper.w * .41f, app.paper.y + app.paper.h * .32f};
        point.button = 1;
        point.pressure = .7f;
        s.dispatch(point);
        require(app.gesture && app.effective_tool == Tool::Eraser, "tablet eraser did not take the contact");
        point.type = ui::Input::Cancel;
        s.dispatch(point);
        require(!app.gesture && !s.captured() && app.options.tool == Tool::Inspect && app.project.current(generation) &&
                    ids() == strokes,
                "cancelled eraser contact changed the inspection target");
        point.type = ui::Input::Down;
        point.device = ui::Device::Pen;
        s.dispatch(point);
        require(!app.gesture, "inspection pen tap started a drawing stroke");
        point.type = ui::Input::Up;
        s.dispatch(point);
        app.layout();
        const auto& inspected = *app.inspection;
        require(inspected.segment() && inspected.lines[inspected.stroke].line == lines.front() && s.contains(722),
                "pick a pressure stroke under the stylus");
        if (inspected.segment()->width.size() > 1) {
            const auto index = inspected.width;
            click(index ? 719 : 720);
            app.layout();
            require(inspected.width != index, "width node navigation");
        }
        require(app.project.current(generation) && app.cache.at(first).pixels == before && ids() == strokes,
                "read-only inspection changed native data or preview");
    }
    void start(ui::Window& win) {
        app.opts.settings = temp.path / "settings.json";
        app.initialize_window(win);
        app.load(Project::create(320, 180, 144, 5, true));
        first = app.project.active_id();
        const auto last = app.project.drawings().back().id;
        app.request(last, false, true);
        app.activate(last);
    }
    void tick(ui::Window& win) {
        app.idle();
        if (!app.requested.empty() || !app.saving.empty() || app.checking.valid() || app.rebuild ||
            app.prepared.size() != app.project.drawings().size())
            return;
        if (app.project.active_id() && !app.cache.at(app.project.active_id()).picture)
            throw std::runtime_error("missing desktop preview: " + app.status);
        auto& s = app.scene();
        switch (stage) {
        case -6:
            if (app.paper.empty())
                return;
            require(app.project.active_id() == app.project.drawings().back().id &&
                        app.cache.at(app.project.active_id()).pixels.size() == 320 * 180,
                    "switching to a pending thumbnail needs a full preview");
            app.activate(first);
            break;
        case -5: {
            const auto usage = app.preview_usage();
            // The five 320x180 samples fit at native size. Which additional
            // downsampled images are resident depends on which rows have painted.
            std::size_t thumbnail_bytes = 5 * 320 * 180 * 4;
            for (const auto& [_, entry] : app.cache) {
                require(entry.thumb && entry.thumb->width == 320 && entry.thumb->height == 180,
                        "thumbnail lost resolution for a small drawing");
                for (const auto& [variant, image] : entry.sizes) {
                    require(image && image->width <= variant.second && image->height <= variant.second,
                            "oversized preview in a smaller film cell");
                    thumbnail_bytes += std::size_t(image->width) * image->height * 4;
                }
            }
            require(usage.full == 2 && usage.thumbnails == 5 && !usage.errors &&
                        usage.full_bytes == 2 * 320 * 180 * 8 && usage.thumbnail_bytes == thumbnail_bytes,
                    "light table, thumbnail or preview byte accounting");
            click(Progress);
            break;
        }
        case -4:
            require(s.get(738).kind == ui::Kind::Label && s.get(733).text.find("921600 B") != std::string::npos,
                    "explicit preview target with pinned pictures");
            click(742);
            app.opts.cache_bytes.reset();
            break;
        case -3:
            click(Progress);
            break;
        case -2:
            click(738);
            key(ui::Key::Down);
            key(ui::Key::Return);
            require(app.preferences_.keep_all_previews, "enable full cut residency");
            break;
        case -1:
            require(app.preview_usage().full == 5 && s.get(733).text.find("2304000 B") != std::string::npos,
                    "recreate full images after eviction and update the panel");
            click(738);
            key(ui::Key::Up);
            key(ui::Key::Return);
            require(!app.preferences_.keep_all_previews, "restore exposure-based preview residency");
            click(742);
            break;
        case 0: {
            if (app.paper.empty())
                return;
            require(app.references().size() == 1, "preview trimming must keep the next onion skin");
            require(!app.cache.at(app.project.drawings().back().id).picture &&
                        app.cache.at(app.project.drawings().back().id).thumb,
                    "reclaim unpinned full previews while retaining thumbnails");
            require(s.get(Tools).translucent && s.get(Inspector).translucent, "studio glass panels by default");
            const auto glass = s.glass();
            require(glass.frost == 2.5f && glass.dispersion == .128f && glass.caustic == 0 && glass.bevel == 16,
                    "studio material defaults");
            app.options.pen.pressure = true;
            stroke(.32f);
            lines = ids();
            require(lines.size() == 1, "first pen");
            stroke(.6f);
            require(ids().size() == 2, "rapid successive stroke before worker response");
            stroke(.78f, true);
            require(ids().size() == 2, "cancelled stroke committed");
            break;
        }
        case 1:
            inspect();
            click(202);
            require(app.project.active_id() != first, "next drawing");
            break;
        case 2:
            require(app.inspection && app.inspection->lines.empty() && !app.inspection->segment(),
                    "empty drawing retained another drawing's geometry");
            require(app.references().size() == 2, "reload evicted adjacent previews");
            click(201);
            require(app.project.active_id() == first, "previous drawing");
            break;
        case 3:
            require(app.inspection && app.inspection->lines.size() == 2, "inspection after switching back");
            click(105);
            require(ids() == lines, "desktop undo");
            break;
        case 4:
            require(app.inspection && app.inspection->lines.size() == 1 &&
                        app.inspection->drawing == app.project.key(first),
                    "outdated inspection after undo");
            app.queue_save(first, temp.path / "lesson.dga");
            break;
        case 5: {
            auto reopened = Project::open(temp.path / "lesson.dga");
            require(vector_line_plane_references(*reopened.active().document->data.active_plane()) == lines,
                    "desktop reopen");
            app.project.reference(std::array{app.project.drawings().back().id});
            click(121);
            break;
        }
        case 6:
            app.select_tool(Tool::Eraser);
            click(128);
            require(!app.project.editable(), "blank accepted editing");
            break;
        case 7:
            require(app.cache.at(app.project.drawings().back().id).picture && app.references().empty(),
                    "blank should hide the light table without evicting its pinned drawings");
            app.project.unreference(app.project.drawings().back().id);
            require(app.command(RETAS_REDO) == RETAS_DENIED, "blank redid a different drawing");
            click(132);
            require(app.project.editable() && ids() == lines, "sheet undo mutated artwork");
            require(app.options.tool == Tool::Eraser, "restore tool on a valid exposure");
            app.resolve_tool();
            require(app.options.tool == Tool::Eraser, "tool changed when resolving the current layer");
            break;
        case 8:
            s.set_text(EditCell, "317");
            click(126);
            break;
        case 9:
            require(s.modal() && app.modal_mapping && app.project.blank(),
                    "unresolved must prompt without silently binding");
            click(569);
            break;
        case 10:
            click(138);
            break;
        case 11:
            require(app.report.missing.size() == 1 && app.report.missing.front().label == "317",
                    "unmatched drawing report");
            click(ModalStart);
            break;
        case 12:
            require(app.frame == 0 && app.project.blank(), "report did not select missing exposure");
            require(s.modal() && app.modal_mapping, "report offers manual mapping");
            click(570);
            break;
        case 13:
            require(app.project.editable() && app.project.manual_mapping(app.bank, 0, 0) == first,
                    "confirmed selection missing");
            click(152);
            break;
        case 14:
            click(568);
            break;
        case 15:
            require(app.project.blank() && !app.modal_mapping, "cleared mapping reopened the modal");
            click(132);
            break;
        case 16:
            click(115);
            break;
        case 17:
            require(app.vertical && s.bounds(Timeline).h > s.bounds(Timeline).w, "vertical strip");
            // A vertical timeline can leave room only for the settings,
            // workspace and compact buttons. The menu keeps Extensions.
            if (s.contains(108))
                click(108);
            else
                app.menu_action("EDIT_PLUGIN_MANAGER");
            require(app.modal_plugins, "extension manager did not open");
            break;
        case 18:
            click(ModalStart);
            app.layout();
            click(PluginManagerEnable);
            app.layout();
            click(PluginManagerApply);
            app.layout();
            click(327);
            app.layout();
            click(327);
            break;
        case 19:
            require(app.plugins.controls().size() == 4, "enable extension");
            click(321);
            break;
        case 20:
            for (ui::Id id = ModalStart;; ++id) {
                require(s.contains(id), "extension control list");
                if (s.get(id).text == "Draw guide") {
                    click(id);
                    break;
                }
            }
            require(ids().size() == 2, "extension pen");
            break;
        case 21:
            click(551);
            break;
        case 22:
            click(PluginManagerEnable);
            app.layout();
            click(PluginManagerApply);
            app.layout();
            click(327);
            break;
        case 23:
            require(app.plugins.controls().empty(), "extension unload");
            click(320);
            break;
        case 24: {
            auto path = temp.path / "lesson.ats.json";
            write_file_atomic(path, ascii(R"({"Version":1,"Name":"Test","Frames":4,"Fps":24,"People":[],
              "Layers":[{"Name":"A","Genga":[],"Douga":[{"Key":0,"Value":"1"}],
                "DrawingAt":[{"Key":0,"Value":"d"}],
                "Drawings":[{"Key":"d","Value":{"Id":"d","Label":"1","Assignee":null,"Complete":false}}],
                "SplitSegments":[],"References":[]} ]})"));
            app.load(Project::open(path));
            break;
        }
        case 25:
            click(140);
            break;
        case 26:
            click(525);
            key(ui::Key::Down);
            key(ui::Key::Return);
            require(app.draft && app.draft->complete, "assignment dropdown");
            click(527);
            break;
        case 27:
            require(!s.modal() && !app.draft, "assignment cancellation");
            click(109);
            break;
        case 28:
            click(337);
            key(ui::Key::Down);
            key(ui::Key::Return);
            click(348);
            key(ui::Key::Down);
            key(ui::Key::Return);
            click(3695);
            break;
        case 29:
            require(s.contains(3696) && s.get(338).enabled, "line preview and frost in display settings");
            s.focus(338);
            key(ui::Key::Home);
            click(341);
            break;
        case 30: {
            auto stored = Preferences::read(app.opts.settings);
            require(!stored.suggest_mapping && stored.saved_minimum_width == false && stored.glass.frost == 0 &&
                        stored.glass.dispersion == .128f && stored.vertical,
                    "retained workspace and optical preferences");

            app.load(Project::create(320, 180, 144, 2, true));
            app.check_references(temp.path / "lesson.dga");
            break;
        }
        case 31: {
            const auto refs = app.project.references();
            require(refs.size() == 1 && app.project.drawing(refs[0].id).pinned->revision == 1,
                    "external pin not attached");
            write_file_atomic(temp.path / "lesson.dga", encode_cel(app.project.active().document->data));
            app.check_references();
            break;
        }
        case 32: {
            const auto& ref = app.project.drawing(app.project.references().at(0).id);
            require(ref.pinned->revision == 1 && ref.available && ref.available->revision == 2,
                    "external reference updated without confirmation");
            require(vector_line_plane_references(*ref.document->data.active_plane()) == lines,
                    "old pinned line was lost");
            click(181);
            break;
        }
        case 33:
            click(ModalStart + 3);
            break;
        case 34: {
            const auto& ref = app.project.drawing(app.project.references().at(0).id);
            require(ref.pinned->revision == 2 && !ref.available &&
                        vector_line_plane_references(*ref.document->data.active_plane()).empty(),
                    "pinned image replacement did not reach the current revision");
            click(587);
            const auto prior = s.viewport();
            s.resize(944, 402);
            app.layout();
            if (!s.contains(120))
                throw std::runtime_error("drawing tab inaccessible after a compact resize");
            if (!s.get(120).selected) {
                click(120);
                app.layout();
            }
            const auto title = s.bounds(120);
            const auto exposure_offset = app.panels.layout.panels.at(app.panels.layout.first(Panel::Exposure)).scroll;
            ui::Event wheel{ui::Input::Wheel};
            wheel.position = {title.x + 12, title.y + 75};
            wheel.wheel.y = -20;
            s.dispatch(wheel);
            const auto scrolled = s.scroll_y(InspectorBody);
            const auto content_height = scrolled + s.bounds(InspectorBody).h;
            require(scrolled > 0 && s.bounds(120) == title &&
                        s.bounds(168).y + 30 <= s.bounds(Inspector).y + s.bounds(Inspector).h,
                    "scrolling the drawing panel should expose export and retain tab headers");
            click(121);
            app.layout();
            require(s.scroll_y(InspectorBody) == exposure_offset, "sheet panel must have its own scroll position");
            click(120);
            app.layout();
            require(s.scroll_y(InspectorBody) == scrolled, "return to drawing inspector offset");
            s.resize(prior.w, prior.h * 2);
            app.layout();
            // Expanding the window can leave the docked inspector shorter
            // than its controls. Its own viewport determines the last offset.
            const auto bottom = std::max(0.f, content_height - s.bounds(InspectorBody).h);
            require(bottom < scrolled && std::abs(s.scroll_y(InspectorBody) - bottom) < .01f,
                    "expanded inspector did not clamp its scroll offset to its own viewport");
            s.resize(prior.w, prior.h);
            app.layout();
            std::cout << "Desktop pen, inspect, blur, switch, undo, async save, DGA reopen, blank, report, plugin, "
                         "ATS and "
                         "pinned versions passed on "
                      << win.driver() << '\n';
            win.close();
            return;
        }
        }
        ++stage;
    }
};
}  // namespace
int main(int argc, char** argv) {
    try {
        require(argc == 3 || argc == 4, "worker and example extension directory required");
        Options options;
        options.cache_bytes = 0;
        options.worker = fs::absolute(argv[1]);
        options.plugins = fs::absolute(argv[2]);
        App app(std::move(options));
        Exercise exercise{app};
        ui::WindowOptions w;
        w.width = 1280;
        w.height = 828;
        w.hidden = true;
        if (argc == 4)
            w.backend = ui::Backend::Vulkan;
        ui::Callbacks cb;
        cb.start = [&](auto& win) { exercise.start(win); };
        cb.layout = [&](auto&) { app.rebuild = true; };
        cb.idle = [&](auto& win) {
            try {
                exercise.tick(win);
            } catch (const std::exception& e) {
                std::cerr << "Stage " << exercise.stage << " " << app.status << '\n';
                throw;
            }
        };
        return ui::run(w, std::move(cb));
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
