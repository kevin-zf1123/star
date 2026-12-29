#include "support.hpp"
#include "app.hpp"
#include "retas/vector_color_metadata.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
#include <thread>

using namespace retas;
using namespace retas::studio;
using Json = nlohmann::json;
namespace {
constexpr auto plugin = "studio.sample.workbench";
struct Exercise {
    App& app;
    Temporary root;
    std::string token;
    bool finished{};
    fs::path probe;
    void layout() {
        app.rebuild = false;
        app.layout();
    }
    Json api(std::string method, Json args = Json::object(), int status = RETAS_OK) {
        if (method != "project.get")
            args["session"] = token;
        auto answer = app.sdk_request({"client:sheet", ~0u}, {Json{{"method", method}, {"params", args}}.dump(), {}});
        if (answer.status != status)
            throw std::runtime_error(method + " " + answer.packet.json);
        return Json::parse(answer.packet.json);
    }
    void init(ui::Window& window) {
        app.opts.settings = root.path / "settings.json";
        app.initialize_window(window);
        app.set_compact(false);
        app.choose_layout(StudioLayout::standard());
        CutSpec spec;
        spec.width = 256;
        spec.height = 144;
        spec.drawings = 15;
        spec.hold = 2;
        spec.frames = 48;
        auto cut = Project::create_cut(spec);
        set_exposure(*cut.sheet(), ScoreBank::Derived, 0, 36, {Mark::Drawing, "3"}, cut.encoding());
        cut.finish_cut(cut.publish_cut(root.path / "test", ScoreBank::Derived, true).get());
        WorkEdits edits;
        edits.person = Person{"alice", "Alice", "#414141"};
        cut.finish_production(cut.save_production_async(edits).get());
        edits.person = Person{"bob", "Bob", "#4141AA"};
        cut.finish_production(cut.save_production_async(edits).get());
        app.load(std::move(cut));
        app.plugins.enable(plugin, ~0u);
        app.sdk_poll();
        token = api("project.get").at("session").get<std::string>();
    }
    void finish() {
        require(app.work_job.valid(), "ATS job missing");
        app.work_job.wait();
        app.finish_work();
        require(app.work_notice.empty(), "ATS failed");
        app.sdk_poll();
        layout();
    }
    void draw(bool cancel) {
        auto paper = app.paper;
        auto& scene = app.scene();
        ui::Event e{ui::Input::Down, ui::Device::Pen, 18};
        e.button = 1;
        e.position = {paper.x + paper.w * .35f, paper.y + paper.h * .44f};
        e.pressure = .7f;
        scene.dispatch(e);
        require(app.gesture && app.sdk_contact, "live provider not routed");
        e.type = ui::Input::Move;
        e.position.x += 20;
        scene.dispatch(e);
        if (cancel) {
            e.type = ui::Input::Cancel;
            scene.dispatch(e);
            require(!app.gesture && !app.sdk_contact, "contact survived cancellation");
            return;
        }
        e.type = ui::Input::Up;
        e.position.x += 20;
        scene.dispatch(e);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (app.releasing()) {
            app.preview_gesture();
            app.drain_input();
            require(std::chrono::steady_clock::now() < deadline, "pen publication timeout");
            std::this_thread::yield();
        }
    }
    void disconnect() {
        const auto samples = app.opts.plugins;
        auto dir = root.path / "providers";
        fs::create_directory(dir);
        auto install = [&](fs::path manifest) {
            auto meta = Json::parse(read_file(manifest));
            fs::copy_file(manifest, dir / manifest.filename());
            auto library = meta.at("library").get<std::string>();
            fs::copy_file(manifest.parent_path() / library, dir / library);
        };
        install(probe / "observer.retas-plugin.json");
        install(samples / "workbench.retas-plugin.json");
        app.plugins.scan(dir);
        app.plugins.enable(plugin, ~0u);
        app.plugins.enable("test.observer", ~0u);
        require(app.sdk_toggle_stage("SDK_TOOL/studio.sample.workbench/pressure/1"), "processor unavailable");
        require(app.sdk_toggle_stage("SDK_TOOL/test.observer/second/1"), "second terminal unavailable");
        app.select_tool(Tool::Pen);
        auto down = [&] {
            layout();
            ui::Event e{ui::Input::Down, ui::Device::Pen, 57};
            e.button = 1;
            e.pressure = .5;
            e.time_ns = 5000;
            auto p = app.paper;
            e.position = {p.x + p.w * .4f, p.y + p.h * .4f};
            app.scene().dispatch(e);
            require(app.sdk_contact && app.gesture, "cross-module pen missing");
            return e;
        };
        auto before = app.project.key(app.project.active_id());
        auto e = down();
        // Exercise the same repeated-stamp timer used by a stationary ink brush.
        app.stationary = App::StationaryBrush{{{0, 0}, 0}, {}, Clock::now()};
        e.type = ui::Input::Move;
        e.position.x += 15;
        e.time_ns = 10000;
        app.scene().dispatch(e);
        app.preview_gesture();
        require(app.stationary && app.stationary->sample.client.x > 1 && app.stationary->axes.time_ns == e.time_ns &&
                    std::abs(app.stationary->sample.pressure - .25) < .001,
                "repeated stamp kept stale pointer data");
        auto submitted = app.submitted_packets;
        app.paint_at_rest(app.stationary->next);
        require(app.submitted_packets == submitted + 1, "stationary stamp missing");
        auto cancelled = [&] {
            return api("services.call",
                       {{"plugin", plugin}, {"id", "stats"}, {"version", 1}, {"input", Json::object()}})
                .at("cancelled")
                .get<int>();
        };
        app.plugins.disable("test.observer");
        require(!app.sdk_contact && !app.gesture && app.project.current(before) && cancelled() == 1,
                "surviving processor did not receive exactly one cancel");
        e.type = ui::Input::Cancel;
        app.scene().dispatch(e);
        app.plugins.enable("test.observer", ~0u);
        require(app.sdk_toggle_stage("SDK_TOOL/test.observer/drop/1"), "disconnect stage unavailable");
        e = down();
        e.type = ui::Input::Move;
        e.position.x += 15;
        app.scene().dispatch(e);
        app.preview_gesture();
        require(!app.sdk_contact && !app.gesture && app.project.current(before) && cancelled() == 2 &&
                    app.sdk_stages.size() == 1 && app.sdk_stages.front().plugin == plugin,
                "failed helper retained the gesture");
        e.type = ui::Input::Cancel;
        app.scene().dispatch(e);
        require(app.sdk_shortcut("SDK/studio.sample.workbench/inspect/1"), "unrelated module failed after disconnect");
        app.plugins.enable("test.observer", ~0u);
        require(app.sdk_toggle_stage("SDK_TOOL/test.observer/slow/1"), "slow stage unavailable");
        layout();
        auto start = Clock::now();
        e.type = ui::Input::Down;
        app.scene().dispatch(e);
        require(Clock::now() - start < std::chrono::seconds(3) && !app.gesture && !app.sdk_contact &&
                    app.project.current(before) && cancelled() == 3,
                "slow processor retained input or published artwork");
        e.type = ui::Input::Cancel;
        app.scene().dispatch(e);
        app.plugins.scan(samples);
        app.plugins.enable(plugin, ~0u);
        layout();
    }
    void binding_form() {
        auto folder = root.path / "remote";
#ifdef _WIN32
        _wputenv_s(L"STAR_REMOTE_OUTBOX", folder.c_str());
#else
        setenv("STAR_REMOTE_OUTBOX", folder.c_str(), 1);
#endif
        constexpr auto module = "studio.sample.remote";
        app.plugins.enable(module, ~0u);
        for (auto& c : app.plugins.contributions("button"))
            if (c.plugin == module && c.id == "bindButton")
                app.sdk_command(c);
        layout();
        require(app.sdk_form && app.sdk_form->fields.size() == 3, "binding form unavailable");
        auto submit = [&] {
            auto id = app.sdk_form->submit;
            auto click = app.scene().get(id).on_event;
            click(app.scene(), id, {ui::Input::Action});
            layout();
        };
        submit();
        require(app.sdk_form && !app.sdk_form->error.empty(), "missing arguments accepted");
        auto edit = [&](const char* key, const char* value) {
            auto id = app.sdk_form->fields.at(key);
            app.scene().set_text(id, value);
            app.scene().get(id).on_event(app.scene(), id, {ui::Input::Change});
        };
        edit("asset", "drawing-A3");
        edit("branch", "artist");
        edit("base", "C17");
        submit();
        require(!app.sdk_form &&
                    api("commands.run",
                        {{"command", {{"plugin", module}, {"id", "status"}, {"version", 1}}}, {"args", Json::object()}})
                            .at("branch") == "artist",
                "binding not applied");
        auto oldOpacity = app.project.active().document->data.layers.front().common.opacity;
        const std::string action = "AUTO_SDK_PROMPT";
        app.keys.actions.push_back({action,
                                    "Prompt then opacity",
                                    {"SDK/studio.sample.remote/bind/1", "SDK/studio.sample.workbench/opacity/1"}});
        app.keys.menu.push_back({action});
        app.keys.shortcuts = ShortcutPosition{4, action};
        app.open_shortcuts(false);
        layout();
        require(app.scene().contains(961) && app.scene().get(961).enabled, "missing automatic action button");
        auto run = app.scene().get(961).on_event;
        run(app.scene(), 961, {ui::Input::Action});
        require(!app.shortcuts_open && !app.sdk_form, "binding manager did not release the modal");
        app.idle();
        layout();
        require(app.sdk_form && app.sdk_form->fields.contains("asset") && app.scene().modal() == Dlg &&
                    app.project.active().document->data.layers.front().common.opacity == oldOpacity,
                "action skipped the required prompt");
        app.dismiss_settings();
        layout();
        std::erase_if(app.keys.menu, [&](const Binding& item) { return item.name == action; });
        app.keys.actions.pop_back();
        app.keys.shortcuts.reset();
        require(app.sdk_shortcut("SDK/studio.sample.remote/bind/1") && app.sdk_form, "missing command prompt");
        app.plugins.disable(module);
        require(!app.sdk_form, "form survived unload");
        layout();
    }
    void proposed_tools() {
        auto& scene = app.scene();
        auto& doc = *app.project.active().document;
        auto command = [&](std::string name) {
            require(app.sdk_toggle_stage("SDK_TOOL/studio.sample.workbench/" + name + "/1"), "choose tool stage");
        };
        command("marquee");
        app.set_view_angle(32);
        app.zoom_at(app.screen_center(), 1.25);
        app.mirror(true);
        layout();
        app.position_paper(scene.bounds(Canvas));
        auto event = [&](ui::Input type, float x, float y) {
            auto paper = app.paper;
            ui::Event e{type, ui::Device::Pen, 22};
            e.button = 1;
            e.pressure = .8;
            e.position = app.paper_transform.map({paper.x + x * paper.w / 256.f, paper.y + y * paper.h / 144.f});
            scene.dispatch(e);
        };
        auto begin = [&] {
            event(ui::Input::Down, 111.5f, 60.5f);
            require(app.sdk_contact && app.sdk_contact->proposal && !app.gesture, "proposal used native brush");
            event(ui::Input::Move, 132.5f, 82.5f);
            app.preview_gesture();
            require(bool(app.sdk_contact), "proposal lost at preview");
        };
        begin();
        require(app.sdk_contact->selection && !doc.region_selection.active(), "selection preview changed the document");
        app.pointer({ui::Input::Blur});
        require(!app.sdk_contact && !doc.region_selection.active(), "blur published a selection");
        event(ui::Input::Cancel, 132.5f, 82.5f);
        begin();
        event(ui::Input::Up, 135.5f, 85.5f);
        require(!app.sdk_contact && doc.region_selection.document_bounds() == Rect{111, 60, 25, 26},
                "selection missed the transformed drawing");
        api("document.selection", {{"op", "clear"}, {"target", api("document.get").at("target")}, {"label", "Clear"}});
        command("chord");
        layout();
        begin();
        require(app.sdk_contact->path.size() == 2, "straight vector preview");
        event(ui::Input::Up, 135.5f, 85.5f);
        require(!app.sdk_contact && vector_line_plane_references(*doc.data.active_plane()).size() == 1,
                "vector tool did not publish exactly one stroke");
        require(app.sdk_history(false) == RETAS_OK && vector_line_plane_references(*doc.data.active_plane()).empty(),
                "undo vector terminal");
        command("marquee");
        layout();
        begin();
        app.plugins.disable(plugin);
        require(!app.sdk_contact && !doc.region_selection.active(), "unload retained the tool contact");
        event(ui::Input::Cancel, 132.5f, 82.5f);
        app.plugins.enable(plugin, ~0u);
        app.reset_view();
        layout();
    }
    void workbench_interfaces() {
        layout();
        auto ctx = api("project.get");
        auto nav = ctx.at("navigationRevision");
        auto state = api("workspace.get");
        auto access =
            app.sdk_request({"client:limited", unsigned(RETAS_COMMANDS)},
                            {Json{{"method", "workspace.actions"}, {"params", {{"session", token}}}}.dump(), {}});
        require(access.status == RETAS_DENIED, "Workspace grant not enforced");
        auto items = api("workspace.actions").at("actions");
        require(std::ranges::any_of(items, [](auto& row) { return row.at("id") == "STUDIO_LIGHT_TABLE"; }),
                "Light table was not discoverable");
        auto restricted = [&](std::string method, Json args) {
            args["session"] = token;
            auto grants = ~unsigned(STAR_PROJECT_SAVE | STAR_SYSTEM_CLIPBOARD);
            return app.sdk_request({"client:limited", grants}, {Json{{"method", method}, {"params", args}}.dump(), {}});
        };
        auto basic = Json::parse(restricted("workspace.actions", Json::object()).packet.json).at("actions");
        for (const auto* id : {"FILE_SAVE", "EDIT_COPY"}) {
            auto named = [&](auto& row) { return row.at("id") == id; };
            require(std::ranges::any_of(items, named) && std::ranges::none_of(basic, named),
                    "Sensitive menu grant was ignored");
            auto call = restricted("workspace.action", {{"id", id}, {"navigationRevision", nav}});
            require(call.status == RETAS_DENIED, "Missing sensitive action grant");
        }
        auto profile = api("workspace.profile");
        auto intent = (profile.at("intent").get<unsigned>() + 1) % 4;
        auto changed = api("workspace.setProfile", {{"navigationRevision", nav}, {"intent", intent}});
        require(changed.at("intent") == intent && unsigned(app.profile.intent) == intent,
                "Color intent was not applied");
        require(restricted("workspace.setProfile", {{"navigationRevision", nav}, {"persist", true}}).status ==
                    RETAS_DENIED,
                "A preview obtained write access");
        api("workspace.setProfile", {{"navigationRevision", nav}, {"space", "working"}}, RETAS_INVALID);
        require(api("workspace.setProfile", {{"navigationRevision", nav}, {"intent", profile.at("intent")}}) == profile,
                "Restoring the workspace profile changed the stored settings");
        api("workspace.action", {{"id", "FILE_QUIT"}, {"navigationRevision", nav}}, STAR_UNSUPPORTED);
        auto view = api("workspace.view",
                        {{"navigationRevision", nav}, {"angle", 30}, {"zoom", 2}, {"pan", {12, 13}}, {"flipX", true}});
        require(view.at("angle") == 30 && view.at("zoom") == 2 && app.flip_x && app.pan.x == 12,
                "Native view did not move");
        api("workspace.view", {{"navigationRevision", nav}, {"reset", true}});
        auto color = api("workspace.color", {{"navigationRevision", nav}, {"slot", 1}, {"rgb", 0x12aabc}});
        require(color.at("colors")[1] == 0x12aabc && app.ink_index == 1, "Color selection");
        api("workspace.color", {{"navigationRevision", nav}, {"slot", 1}, {"rgb", state.at("colors")[1]}});
        api("workspace.color", {{"navigationRevision", nav}, {"slot", state.at("ink")}});
        auto panels = api("workspace.panels").at("panels");
        auto light = std::ranges::find_if(panels, [](auto& row) { return row.at("id") == "light-table"; });
        require(light != panels.end(), "Light table panel missing");
        const auto visible = [&](bool on) {
            api("workspace.panel", {{"navigationRevision", nav}, {"id", "light-table"}, {"op", on ? "show" : "hide"}});
            layout();
            auto rows = api("workspace.panels").at("panels");
            auto at = std::ranges::find_if(rows, [](auto& row) { return row.at("id") == "light-table"; });
            require(at != rows.end() && at->at("visible") == on, "Panel visibility disagreed with the workbench");
        };
        const auto original = app.panels.layout;
        visible(true);
        visible(false);
        app.set_compact(true, false);
        layout();
        visible(true);
        visible(true);
        visible(false);
        visible(false);
        app.set_compact(false, false);
        app.choose_layout(original);
        layout();
        auto range = api("workspace.playback",
                         {{"op", "range"}, {"navigationRevision", nav}, {"first", 2}, {"last", 19}, {"loop", true}});
        require(range.at("range") == Json::array({2, 19}) && range.at("loop") == true, "Playback range not applied");
        api("workspace.playback",
            {{"op", "range"}, {"navigationRevision", nav}, {"first", 0}, {"last", 47}, {"loop", state.at("loop")}});
        auto tool = api("workspace.tool", {{"navigationRevision", nav}, {"id", state.at("tool")}});
        require(tool.at("tool") == state.at("tool"), "Native tool selection");
        api("workspace.pickPlane", {{"navigationRevision", nav},
                                    {"target", api("document.get").at("target")},
                                    {"x", 3},
                                    {"y", 4},
                                    {"light", true}});
        layout();
        auto current = api("document.get").at("target");
        api("workspace.checks", {{"navigationRevision", nav},
                                 {"target", current},
                                 {"planes", Json::array({Json::array({current.at("layer"), current.at("plane")})})}});
        require(app.checked_art().planes.size() == 1, "Layer check did not reach native panel");
        api("workspace.checks", {{"navigationRevision", nav}, {"target", current}});
        require(app.checked_art().empty(), "Stale checked plane");
        auto selection = [&](const Json& cells) {
            auto c = api("project.get");
            api("workspace.selection", {{"navigationRevision", nav},
                                        {"timingRevision", c.at("timingRevision")},
                                        {"selectionRevision", c.at("selectionRevision")},
                                        {"cells", cells}});
        };
        selection(Json::array({Json::array({0, 1}), Json::array({0, 2})}));
        require(app.timeline_selection.size() == 2, "Timeline selection");
        auto selected = api("project.get");
        auto cursor = api("events.read").at("cursor");
        app.timeline_selection = {{0, 5}};
        app.sdk_poll();
        auto events = api("events.read", {{"cursor", cursor}}).at("events");
        require(std::ranges::count_if(events,
                                      [](auto& entry) {
                                          return entry.at("topic") == "project.selectionChanged" &&
                                                 entry.at("origin") == "star";
                                      }) == 1 &&
                    api("project.get").at("navigationRevision") == nav,
                "Selection change required a seek");
        api("workspace.selection",
            {{"navigationRevision", nav},
             {"timingRevision", selected.at("timingRevision")},
             {"selectionRevision", selected.at("selectionRevision")},
             {"cells", Json::array()}},
            RETAS_STALE);
        require(app.timeline_selection.size() == 1, "A stale selection overwrote a native change");
        selection(Json::array());
        auto r = api("light.get");
        auto follow = api(
            "light.batch",
            {{"revision", r.at("revision")},
             {"operations", Json::array({{{"op", "follow"}, {"slot", "previous"}, {"mode", "relative"}, {"offset", -1}},
                                         {{"op", "follow"},
                                          {"slot", "anchor"},
                                          {"mode", "fixed"},
                                          {"drawing", app.project.drawings()[4].id}}})}});
        app.seek(4);
        app.sdk_poll();
        auto local = app.project.references(ReferenceScope::Drawing);
        require(local.size() == 2 &&
                    std::ranges::any_of(local, [&](auto& ref) { return ref.id == app.project.drawings()[1].id; }) &&
                    std::ranges::any_of(local, [&](auto& ref) { return ref.id == app.project.drawings()[4].id; }),
                "Native navigation missed SDK rules");
        api("workspace.view", {{"navigationRevision", nav}, {"angle", 45}}, RETAS_STALE);
        api("light.set", {{"revision", follow.at("revision")}, {"opacity", 42}}, RETAS_STALE);
        api("light.batch", {{"revision", api("light.get").at("revision")},
                            {"operations", Json::array({{{"op", "follow"}, {"slot", "previous"}, {"mode", "off"}},
                                                        {{"op", "follow"}, {"slot", "anchor"}, {"mode", "off"}},
                                                        {{"op", "clear"}, {"all", true}}})}});
        app.seek(0);
        layout();
        auto path = root.path / "reference.png";
        app.project.export_png(app.project.active_id(), path).get();
        auto added =
            api("light.import",
                {{"revision", api("light.get").at("revision")}, {"scope", "drawing"}, {"path", path.string()}});
        auto prior = added.at("drawing").get<DrawingId>();
        auto entry = app.project.references(ReferenceScope::Drawing).front();
        app.choose_reference(entry);
        app.check_light(entry);
        app.subview = prior;
        auto snap = api("project.get");
        auto updated = api("project.updatePin", {{"revision", snap.at("timingRevision")},
                                                 {"timeline", snap.at("timeline")},
                                                 {"drawing", prior},
                                                 {"path", path.string()},
                                                 {"version", 2}});
        const auto next = updated.at("drawing").get<DrawingId>();
        require(next != prior && app.subview == next && app.reference_to_move.drawing == next &&
                    app.checked_lights.contains({ReferenceScope::Drawing, {next, entry.registration}}) &&
                    !app.cache.contains(prior) && !app.requested.contains(prior),
                "Incomplete pin update in the workbench");
        app.subview.reset();
        app.forget_light_checks();
        api("light.clear", {{"scope", "drawing"}, {"revision", api("light.get").at("revision")}});
        layout();
    }
    void test() {
        workbench_interfaces();
        auto& p = app.project;
        auto& scene = app.scene();
        require(app.sdk_toggle_stage("SDK_TOOL/studio.sample.workbench/pressure/1"), "select processor");
        require(app.sdk_toggle_stage("SDK_TOOL/studio.sample.workbench/ink/1"), "select terminal");
        app.select_tool(Tool::Pen);
        layout();
        app.plugins.enable("studio.sample.sheet", ~0u);
        const auto timing = p.sheet()->content_revision();
        app.menu_action("SDK_TIMING/studio.sample.sheet/holds/1");
        layout();
        require(app.sdk_timing && app.sdk_timing->rows.size() >= 15 && scene.modal() == Dlg, "timing provider panel");
        require(app.sdk_timing_seek(1) && app.frame == 2 && p.sheet()->content_revision() == timing,
                "preview changed timing");
        app.dismiss_settings();
        layout();
        require(!app.sdk_timing, "timing inspector not dismissed");
        app.menu_action("SDK_TIMING/studio.sample.sheet/pingpong/1");
        require(app.sdk_timing && app.sdk_timing->rows.size() == 94, "wrong playback list");
        app.sdk_timing->play = true;
        app.sdk_poll();
        require(app.frame == 1 && p.sheet()->content_revision() == timing, "playback did not follow provider");
        p.mark_blank(ScoreBank::Derived, 0, 44);
        require(!app.sdk_timing_seek(0) && !app.sdk_timing, "stale playback survived timing change");
        p.replay_timing(false);
        require(app.sdk_show_timing("SDK_TIMING/studio.sample.sheet/keys/1"), "reopen timing");
        app.plugins.disable("studio.sample.sheet");
        require(!app.sdk_timing, "unloaded timing list stayed active");
        app.seek(0);
        layout();
        auto before = p.key(p.active_id());
        draw(true);
        require(p.current(before), "cancel published artwork");
        draw(false);
        require(!p.current(before) &&
                    vector_line_plane_references(*p.active().document->data.active_plane()).size() == 1,
                "one live line");
        require(app.sdk_history(false) == RETAS_OK, "SDK history");
        require(vector_line_plane_references(*p.active().document->data.active_plane()).empty(), "undo live line");
        proposed_tools();
        binding_form();
        disconnect();
        app.show_panel(Panel::Extension);
        layout();
        auto view = app.panels.target(Panel::Extension);
        require(view && app.panels.layout.panels.at(view).plugin_panel == "lab", "independent extension panel");
        bool clicked = false;
        for (auto& [_, id] : app.panels.controls.at(view)) {
            auto& w = scene.get(id);
            if (w.kind == ui::Kind::Button && w.text == "Inspect drawing") {
                w.on_event(scene, id, {ui::Input::Action});
                clicked = true;
                break;
            }
        }
        require(clicked && app.status.find("256 x 144") != std::string::npos, "extension inspector button");
        app.panels.layout.close(view);
        app.show_panel(Panel::Assignments);
        layout();
        auto tasks = api("production.get");
        auto& list = tasks.at("tasks");
        require(list.size() == 15, "duplicate exposure created extra task");
        auto changes = Json::array();
        for (auto& t : list)
            changes.push_back({{"id", t.at("id")}, {"if", {{"assignee", nullptr}}}, {"set", {{"assignee", "alice"}}}});
        auto patch = [&](std::string key, Json updates) {
            auto r =
                api("production.patch", {{"project", tasks.at("project")}, {"request", key}, {"changes", updates}});
            require(r.at("state") == "pending", "publication expected");
        };
        patch("a1-15", changes);
        finish();
        auto board = app.panels.target(Panel::Assignments);
        auto control = [&](ui::Id local) { return app.panels.control(board, local).value(); };
        auto change = [&](ui::Id local, size_t n) {
            auto id = control(local);
            scene.set_value(id, n);
            scene.get(id).on_event(scene, id, {ui::Input::Change});
            layout();
        };
        auto click = [&](ui::Id local) {
            auto id = control(local);
            require(scene.get(id).enabled, "disabled control");
            scene.get(id).on_event(scene, id, {ui::Input::Action});
            layout();
        };
        change(20209, 2);
        click(20211);
        auto& filter = app.panels.layout.panels.at(board).work;
        require(filter.selected.size() == 15, "native owner filter");
        app.bank = ScoreBank::Derived;
        app.track = 0;
        app.seek(5);
        layout();
        auto held = app.completion_at(0, 5);
        require(held && held->id == app.completion_at(0, 36)->id && held->assignee == "alice", "held task assignment");
        auto id = held->id;
        auto cursor = api("production.get").at("cursor");
        app.mark_complete(true);
        finish();
        require(app.completion_at(0, 36)->complete && api("production.get").at("totals").at("finished") == 1,
                "native completion");
        app.mark_complete(true);
        finish();
        require(!app.completion_at(0, 4)->complete, "native uncheck");
        auto updates = api("events.read", {{"cursor", cursor}}).at("events");
        require(std::ranges::count_if(
                    updates,
                    [](auto& e) { return e.at("topic") == "production.changed" && e.at("origin") == "star"; }) == 2,
                "native event origins");
        std::set<std::string> native_ids;
        for (const auto& e : updates)
            if (e.at("topic") == "production.changed")
                native_ids.insert(e.at("request").get<std::string>());
        require(native_ids.size() == 2 && !native_ids.contains(""), "inverse changes need distinct request IDs");
        // A delayed native reassignment must not overwrite an incoming unassignment.
        change(20215, 3);
        patch("clear", Json::array({{{"id", id}, {"if", {{"assignee", "alice"}}}, {"set", {{"assignee", nullptr}}}}}));
        finish();
        require(filter.selected.empty() && !scene.get(control(20219)).enabled && !app.work_job.valid() &&
                    !app.completion_at(0, 5)->assignee,
                "stale native draft was reduced by the filter");
        change(20209, 0);
        change(20210, 1);
        click(20211);
        change(20215, 3);
        patch("complete", Json::array({{{"id", id}, {"if", {{"complete", false}}}, {"set", {{"complete", true}}}}}));
        finish();
        require(filter.state == 0 && filter.selected.size() == 15, "disjoint update lost a filtered draft");
        click(20219);
        finish();
        require(app.completion_at(0, 5)->assignee == "bob" && app.completion_at(0, 5)->complete,
                "disjoint native edit lost completion");
        app.toggle_sheet();
        layout();
        require(app.xview.open, "sheet must be visible");
        auto seek = api("project.seek", {{"bank", "derived"}, {"track", 0}, {"frame", 3}});
        require(seek == api("project.get") && seek.at("selection").contains("rectangle"),
                "seek returned old selection");
        app.toggle_sheet();
        app.stage_editor.emplace();
        api("stage.key", {{"revision", 0}}, STAR_BUSY);
        app.stage_editor.reset();
        auto parked_write = [&](std::string request, bool conflict) {
            auto original = app.project_serial;
            const auto a3 = app.completion_at(0, 5)->complete;
            patch(request, Json::array({{{"id", id}, {"if", {{"complete", a3}}}, {"set", {{"complete", !a3}}}}}));
            app.open_project(Project::create(40, 30, 144, 1));
            require(app.parked.contains(original) && app.project_serial != original, "did not park the writing cut");
            api("production.status", {{"request", request}}, RETAS_STALE);
            auto& parked = app.parked.at(original);
            parked.work_job.wait();
            if (conflict)
                parked.project.attach_production(parked.project.production_path());
            app.service_parked();
            require(!parked.work_job.valid() && !app.project.production(), "publication moved to focused cut");
            app.focus_project(original);
            app.sdk_poll();
            auto receipt = api("production.status", {{"request", request}});
            require(receipt.at("state") == (conflict ? "failed" : "complete"), "incorrect parked receipt");
            require(app.completion_at(0, 5)->complete != a3, "parked work lost after refocus");
        };
        parked_write("parked-ok", false);
        parked_write("parked-replaced", true);

        app.load(Project::create(16, 10, 144, 1, false));
        app.sdk_poll();
        layout();
        DrawingKey before_filter = app.project.key(app.project.active_id());
        const auto filter_name = "SDK_FILTER/studio.sample.workbench/negative/1";
        auto preview = [&] {
            require(app.sdk_media(filter_name), "open a provider filter");
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!app.sdk_filter_picture(app.project.active_id())) {
                app.sdk_poll();
                require(app.sdk_filter && std::chrono::steady_clock::now() < deadline,
                        "provider filter missing preview");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            require(app.project.current(before_filter), "preview modified drawing");
        };
        app.keys.actions.push_back({"sdk-check", "SDK", {"SDK/studio.sample.workbench/opacity/1"}});
        app.execute_action("sdk-check");
        require(app.project.active().document->data.layers.front().common.opacity == 80,
                "automatic action missed command");
        require(app.sdk_history(false) == RETAS_OK, "automatic action undo");
        app.keys.actions.pop_back();
        before_filter = app.project.key(app.project.active_id());
        app.placeholder = false;
        const auto serial = app.project_serial;
        for (int n = 0; n < 5; ++n) {
            require(app.sdk_media(filter_name), "filter slots exhausted after parking");
            app.open_project(Project::create(32, 32, 144, 1, false));
            require(!app.sdk_filter && app.parked.contains(serial), "filter not discarded before parking");
            app.service_parked();
            app.focus_project(serial);
            app.sdk_poll();
            layout();
        }
        preview();
        app.sdk_finish_filter(false);
        require(app.project.current(before_filter), "discard modified drawing");
        preview();
        app.plugins.disable(plugin);
        app.plugins.enable(plugin, ~0u);
        app.sdk_finish_filter(true);
        require(!app.sdk_filter && app.project.current(before_filter) && !app.project.active().document->can_undo(),
                "reloaded provider applied the previous activation's pixels");
        preview();
        app.sdk_finish_filter(true);
        require(!app.project.current(before_filter) && app.project.active().document->can_undo(),
                "filter did not publish history");
        app.plugins.disable(plugin);
        layout();
        require(!app.sdk_shortcut("SDK/studio.sample.workbench/inspect/1") && app.sdk_stages.empty(),
                "disabled plugin still active");
        app.preferences_.history.enabled = true;
        app.preferences_.history.classes = HistoryOptions::all;
        app.configure_history();
        token = api("project.get").at("session").get<std::string>();
        auto sheet_query = Json{{"track", 0}, {"bank", "derived"}, {"first", 0}, {"count", 2}};
        auto page = api("timeline.get", sheet_query);
        auto changed = api("timeline.edit", {{"revision", page.at("revision")},
                                             {"timeline", 0},
                                             {"track", 0},
                                             {"bank", "derived"},
                                             {"frame", 1},
                                             {"op", "assign"},
                                             {"drawing", app.project.active_id()}});
        auto undo = Json{{"timeline", 0}, {"revision", changed.at("revision")}, {"redo", false}};
        app.timeline_selection = {{0, 1}};
        api("timeline.history", undo);
        require(app.timeline_selection.empty() && app.project.sheet()->can_redo(), "timeline undo missed native state");
        app.sheet_history(true);
        require(!app.project.sheet()->can_redo() && app.project.sheet()->can_undo(), "native redo after SDK undo");
        app.edits.add(EditKind::Panels, {app.project_serial}, [](App&, bool) {});
        undo["revision"] = api("timeline.get", sheet_query).at("revision");
        api("timeline.history", undo, RETAS_DENIED);
        require(app.project.sheet()->can_undo(), "timeline history stepped through panel history");
        app.plugins.scan(probe);
        app.menu_action("EDIT_PLUGIN_MANAGER");
        layout();
        auto press = [&](ui::Id id) {
            require(scene.contains(id) && scene.get(id).enabled, "missing activation control");
            auto click = scene.get(id).on_event;
            click(scene, id, {ui::Input::Action});
            layout();
        };
        press(ModalStart);
        press(PluginManagerEnable);
        require(!app.trust_request && !app.plugins.entries().front().active, "draft enabled a plugin");
        press(PluginManagerApply);
        press(327);
        require(app.trust_request && !app.plugins.entries().front().active &&
                    app.trust_request->mode == PluginMode::SeparateProcess,
                "ABI 2 skipped review or escalated trust");
        press(326);
        require(!app.plugins.entries().front().active, "back activated a plugin");
        press(PluginManagerApply);
        press(327);
        press(327);
        require(app.plugins.entries().front().active &&
                    app.plugins.entries().front().mode == PluginMode::SeparateProcess,
                "reviewed activation was not isolated");
        press(320);
        app.sdk_poll();
        app.show_panel(Panel::Drawing);
        layout();
        auto dropdown = app.plugins.contributions("dropdown").front();
        const auto stored = std::pair{dropdown.plugin, dropdown.id};
        app.sdk_command(dropdown, 1);
        layout();
        require(app.sdk_form && !app.sdk_form->fields.contains("value"), "control value must stay fixed");
        app.dismiss_settings();
        layout();
        require(!app.sdk_values.contains(stored), "cancel changed the selected item");
        app.sdk_command(dropdown, 1);
        layout();
        require(bool(app.sdk_form), "dropdown prompt");
        auto tag = app.sdk_form->fields.at("tag");
        scene.set_text(tag, "test");
        scene.get(tag).on_event(scene, tag, {ui::Input::Change});
        app.sdk_form->values["value"] = "-1";
        app.sdk_submit();
        require(app.sdk_form && !app.sdk_values.contains(stored), "accepted an invalid dropdown index");
        app.sdk_form->values["value"] = "1";
        app.sdk_submit();
        layout();
        require(!app.sdk_form && app.sdk_values.at(stored) == 1, "successful form lost the chosen item");
        require(app.sdk_replace("star.panel.inspector"), "no replacement widget");
        (void)scene.paint();
        layout();
        require(!app.sdk_replace("star.panel.inspector") && app.plugins.entries().front().active &&
                    !app.panels.all(168).empty(),
                "failed widget disabled native inspector");
        const auto key = "SDK/test.observer/ping/1";
        require(std::ranges::find(app.keys.menu, key, &Binding::name) != app.keys.menu.end(),
                "missing provider shortcut");
        app.plugins.disable("test.observer");
        require(std::ranges::find(app.keys.menu, key, &Binding::name) == app.keys.menu.end(),
                "shortcut remained bound after unloading");
        finished = true;
    }
};
}  // namespace
int main(int argc, char** argv) {
    try {
        require(argc == 4, "Expected worker and plugin folder");
        Options options;
        options.worker = fs::absolute(argv[1]);
        options.plugins = fs::absolute(argv[2]);
        App app(std::move(options));
        Exercise ex{app};
        ex.probe = argv[3];
        ui::WindowOptions window;
        window.width = 1440;
        window.height = 960;
        window.hidden = true;
        ui::Callbacks cb;
        cb.start = [&](auto& win) { ex.init(win); };
        cb.layout = [&](auto&) { app.rebuild = true; };
        cb.idle = [&](auto& win) {
            app.idle();
            if (ex.finished || app.rebuild || app.paper.empty() || !app.requested.empty() || app.busy())
                return;
            ex.test();
            win.close();
        };
        auto status = ui::run(window, std::move(cb));
        require(ex.finished, "desktop test did not finish");
        return status;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
