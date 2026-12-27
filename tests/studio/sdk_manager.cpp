#include "support.hpp"
#include "plugin_store.hpp"
#include "config_comparison.hpp"
#include "retas/document.hpp"
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
using ui::Id;
using ui::Input;
using sdk::Json;
constexpr auto lab = "studio.sample.workbench";
constexpr auto review = "studio.sample.pipeline";

// Keep the real desktop scene and modal callbacks. The test supplies paths in
// place of the platform file picker so all writes stay under its private root.
struct Dialogs final : ui::Window {
    ui::Window& owner;
    std::vector<ui::PickedPhoto> files;
    std::string destination, folder;
    explicit Dialogs(ui::Window& w) : owner(w) {}
    ui::Scene& scene() override { return owner.scene(); }
    bool set_vsync(bool value) override { return owner.set_vsync(value); }
    bool vsync() const override { return owner.vsync(); }
    float scale() const override { return owner.scale(); }
    std::string_view driver() const override { return owner.driver(); }
    void close() override { owner.close(); }
    void set_title(std::string_view text) override { owner.set_title(text); }
    void open_file(std::function<void(std::string)> fn) override { fn({}); }
    void open_files(ui::PhotoSelection fn) override { fn(std::exchange(files, {})); }
    void open_folder(std::function<void(std::string)> fn) override { fn(std::exchange(folder, {})); }
    void save_file(std::string_view, std::function<void(std::string)> fn) override {
        fn(std::exchange(destination, {}));
    }
    void request_capture(std::function<void(ui::Picture)> fn) override { owner.request_capture(std::move(fn)); }
    void on_shutdown(std::function<void()> fn) override { owner.on_shutdown(std::move(fn)); }
};
struct Exercise {
    App& app;
    fs::path home, source, legacy, captures;
    std::unique_ptr<Dialogs> dialogs;
    bool finished{};
    ui::Scene& scene() { return app.scene(); }
    auto& manager() {
        require(bool(app.extension_manager), "no plugin manager");
        return *app.extension_manager;
    }
    auto& change(const std::string& key) { return manager().plan.rows.at(key); }
    Id row(const std::string& key) {
        auto& all = manager().plan.rows;
        auto at = all.find(key);
        require(at != all.end(), "row missing");
        return ModalStart + 4 * std::distance(all.begin(), at);
    }
    PluginInfo info(std::string_view key) {
        for (auto& p : app.plugins.entries())
            if (p.id == key)
                return p;
        throw std::runtime_error("missing module");
    }
    void layout() {
        app.rebuild = false;
        app.layout();
    }
    void picture(const std::string& name) {
        if (captures.empty())
            return;
        ui::Offscreen screen;
        scene().invalidate();
        auto f = scene().paint(1);
        app.prepare_frame(f);
        auto pic = screen.render(f, 1);
        auto bytes = ascii("P6\n" + std::to_string(pic->width) + " " + std::to_string(pic->height) + "\n255\n");
        for (size_t i = 0; i < pic->rgba.size(); i += 4)
            bytes.insert(bytes.end(), pic->rgba.begin() + i, pic->rgba.begin() + i + 3);
        write_file_atomic(captures / (name + ".ppm"), bytes);
        scene().invalidate();
    }
    void press(Id id, Input input = Input::Action) {
        if (!scene().contains(id) || !scene().get(id).enabled || !scene().get(id).on_event)
            throw std::runtime_error("Missing manager control " + std::to_string(id) + " · " + manager().notice);
        auto fn = scene().get(id).on_event;
        fn(scene(), id, {input});
        layout();
    }
    void click(Id id, unsigned button = 1, unsigned clicks = 1) {
        if (!scene().contains(id))
            throw std::runtime_error("missing clickable manager control " + std::to_string(id));
        auto box = scene().bounds(id);
        ui::Event e{Input::Down, ui::Device::Mouse, 1};
        e.button = button;
        e.clicks = clicks;
        e.position = {box.x + box.w / 2, box.y + box.h / 2};
        if (scene().hit(e.position) != id)
            throw std::runtime_error("occluded control " + std::to_string(id) + " hit " +
                                     std::to_string(scene().hit(e.position)));
        scene().dispatch(e);
        e.type = Input::Up;
        e.clicks = 1;  // Some desktop backends report the count only on press.
        scene().dispatch(e);
        if (!scene().popup())
            layout();
    }
    void close_manager() {
        click(320);
        if (scene().contains(PluginManagerDiscard))
            click(PluginManagerDiscard);
    }
    void switch_plugin(const std::string& id) {
        click(row(id));
        click(PluginManagerEnable);
    }
    void finish_io() {
        auto& m = manager();
        require(m.busy(), "no plugin file operation started");
        require(!app.close_requested() && app.modal_plugins, "quit during plugin I/O");
        if (m.reading.valid())
            m.reading.wait();
        if (m.writing.valid())
            m.writing.wait();
        app.sdk_manager_update();
        layout();
        require(!manager().busy(), "file operation did not complete");
    }
    void import(std::initializer_list<fs::path> files) {
        for (auto& p : files)
            dialogs->files.push_back({utf8(p), {}});
        click(PluginManagerImport);
        finish_io();
    }
    void backup(Id control, const fs::path& path) {
        dialogs->destination = utf8(path);
        if (control != PluginManagerBackupAll)
            click(PluginManagerBackup);
        click(control);
        finish_io();
        if (!fs::is_regular_file(path))
            throw std::runtime_error("Backup failed · " + manager().notice);
    }
    void open() {
        app.menu_action("EDIT_PLUGIN_MANAGER");
        layout();
        require(app.modal_plugins && scene().modal() == Dlg, "manager not open");
    }
    void apply(unsigned approvals) {
        click(PluginManagerApply);
        require(manager().review, "review missing");
        click(327);
        for (unsigned n = 0; n < approvals; ++n) {
            require(app.trust_request.has_value(), "a new plugin was not reviewed");
            click(327);
        }
        if (manager().pending() || app.trust_request)
            throw std::runtime_error("apply failed · " + manager().notice);
    }
    void cold_home() {
        require(!app.project_serial && app.home.visible && scene().contains(HomePlugins), "home requires a project");
        picture("manager-startup");
        ui::Event key{Input::KeyDown, ui::Device::Keyboard};
        key.key = ui::Key('J');
#ifdef __APPLE__
        key.modifiers = ui::Command | ui::Shift;
#else
        key.modifiers = ui::Control | ui::Shift;
#endif
        require(app.claims_shortcut(key.key, key.modifiers) && app.keyboard(key),
                "factory plugin shortcut unavailable on startup");
        layout();
        require(scene().contains(PluginManagerList) && scene().get(319).enabled &&
                    !scene().get(PluginManagerRemove).enabled,
                "empty catalog did not allow rescan or allowed deletion");
        click(319);
        click(320);
        require(app.home.visible && !app.project_serial, "manager launch changed home state");
    }
    void home_actions() {
        auto editor = app.menu_contents();
        auto before = app.project.key(app.project.active_id());
        app.show_home();
        layout();
        picture("manager-home");
        auto menu = app.menu_contents();
        require(menu.size() == editor.size(), "home hid workspace menu headings");
        std::map<std::string, bool> enabled;
        auto visit = [&](auto&& walk, const auto& items) -> void {
            for (auto& item : items) {
                if (!item.action.empty())
                    enabled[item.action] = item.enabled;
                walk(walk, item.children);
            }
        };
        visit(visit, menu);
        for (auto action :
             {"FILE_SAVE", "EDIT_CUT", "FX/stack", "EXPORT/png", "RECORD/enable", "STUDIO_LAYOUT", "VIEW_WHOLE"})
            require(enabled.contains(action) && !enabled.at(action), "home removed or enabled a document command");
        require(enabled.at("EDIT_PLUGIN_MANAGER") && enabled.at("FILE_OPEN_CEL") && enabled.at("EDIT_PREFERENCE"),
                "home disabled global actions");
        require(!app.dispatch_shortcut("VIEW_REVERSE_HORZ"), "home routed a hidden canvas shortcut");
        auto count = app.panels.layout.panels.size();
        app.menu_action("ADD/layers");
        require(app.panels.layout.panels.size() == count, "disabled menu dispatched");
        click(HomePlugins);
        require(app.modal_plugins, "home did not open the manager");
        click(320);
        auto current = app.keys.menu;
        auto key = ui::Key('J');
        auto mods = ui::Command | ui::Shift;
        auto chord = app.keys.modifiers(mods);
        std::erase_if(app.keys.menu, [&](const auto& b) {
            return b.name == "EDIT_PLUGIN_MANAGER" || (b.key == native_key(key) && b.modifiers == chord);
        });
        app.keys.menu.push_back({"EDIT_PLUGIN_MANAGER", native_key(key), chord});
        ui::Event event{Input::KeyDown, ui::Device::Keyboard};
        event.key = key;
        event.modifiers = mods;
        require(app.claims_shortcut(key, mods) && app.keyboard(event), "home did not route the configured chord");
        layout();
        require(app.modal_plugins && scene().contains(PluginManagerList), "chord missed manager on home");
        click(320);
        app.keys.menu = std::move(current);
        app.continue_project();
        layout();
        require(!app.home.visible && app.project.current(before), "manager changed the background project");
    }
    Id filter_choice(Id group, const std::string& value) {
        for (auto id = static_cast<Id>(DynamicStart); id < app.dynamic_id; ++id)
            if (scene().contains(id)) {
                auto& w = scene().get(id);
                if (w.parent == group && w.accessible_name == value)
                    return id;
            }
        throw std::runtime_error("missing filter choice " + value);
    }
    void personal_labels(const fs::path& profile) {
        const std::string tag = "原画 / Cleanup, A+B #单集";
        const auto before = info(lab);
        click(row(lab));
        click(PluginManagerTags);
        scene().set_text(PluginManagerTagEntry, tag);
        press(PluginManagerTagEntry, Input::Change);
        click(PluginManagerTagAdd);
        picture("manager-tags");
        click(PluginManagerTagSave);
        require(change(lab).labels().back() == tag && !sdk::read_profile(profile).tags.contains(lab),
                "tag was split or persisted before apply");
        click(PluginManagerUndo);
        require(change(lab).labels() == before.details->tags, "tag undo");
        click(PluginManagerTags);
        scene().set_text(PluginManagerTagEntry, tag);
        press(PluginManagerTagEntry, Input::Change);
        click(PluginManagerTagAdd);
        click(PluginManagerTagSave);
        apply(0);
        require(sdk::read_profile(profile).tags.at(lab).back() == tag && info(lab).activation == before.activation &&
                    info(lab).fingerprint == before.fingerprint,
                "tags invalidated code or failed to persist");
        click(PluginManagerFilter);
        auto choose = filter_choice(PluginManagerIncludeTags, tag);
        press(choose);
        press(filter_choice(PluginManagerIncludeAuthors, "STAR SDK"));
        click(PluginManagerFilterOK);
        require(scene().contains(row(lab)) && !scene().contains(row(review)), "include group did not default to AND");
        click(PluginManagerFilter);
        scene().set_value(PluginManagerInclude, 1);
        press(PluginManagerInclude, Input::Change);
        click(PluginManagerFilterOK);
        require(scene().contains(row(review)), "OR must span tags and authors");
        click(PluginManagerFilter);
        press(filter_choice(PluginManagerExcludeTags, tag));
        click(PluginManagerFilterOK);
        require(!scene().contains(row(lab)) && scene().contains(row(review)),
                "exclude group did not remove matching row");
        require(manager().selected.empty() && !scene().get(PluginManagerRemove).enabled,
                "filter silently selected a different plugin for removal");
        click(PluginManagerReset);
        click(row(lab), 1, 2);
        require(app.modal_settings && app.sdk_settings_tab && app.sdk_preferred_plugin == lab,
                "double click did not open the selected settings page");
        press(SettingsPluginCancel);
        open();
        click(PluginManagerVerify);
        finish_io();
        require(manager().notice == tr("plugins.verified"), "verified package rejected");
        switch_plugin(review);
        click(row(lab) + 1);
        click(PluginManagerSettings);
        require(app.modal_settings && !app.modal_plugins, "settings did not suspend manager");
        press(SettingsEnvironment);
        app.open_pressure();
        layout();
        app.idle();
        require(app.calibration && manager().pending(), "pressure calibration discarded a suspended draft");
        app.close_pressure(false, false);
        layout();
        press(SettingsPlugins);
        press(SettingsPluginCancel);
        require(app.modal_plugins && manager().pending() && manager().marked.contains(lab) && !change(review).enabled,
                "closing preferences lost the marked rows or outstanding changes");
        close_manager();
        open();
        click(row(lab));
    }
    void test() {
        app.preferences_.language = "zh-Hans";
        app.switch_language("zh-Hans");
        home_actions();
        auto root = app.opts.plugins, profile = app.opts.settings;
        const auto a = home / "绘制模块.zip", b = home / "pipeline.zip", broken = home / "damaged.zip";
        Plugins source_plugins({});
        source_plugins.scan(source);
        for (auto& entry : source_plugins.entries())
            if (entry.id == lab || entry.id == review)
                write_file_atomic(entry.id == lab ? a : b, *sdk::installed_package(entry).original);
        write_file_atomic(broken, ascii("damaged archive"));
        open();
        picture("manager-empty");
        import({a, b});
        require(manager().plan.rows.size() == 2 && app.plugins.entries().empty(), "multi-select was not staged");
        click(PluginManagerCheckAll);
        click(PluginManagerEnable);
        require(change(lab).enabled && change(review).enabled, "batch activation");
        click(320);
        require(scene().contains(PluginManagerDiscard) && manager().pending(), "dirty close skipped confirmation");
        picture("manager-discard");
        click(PluginManagerContinue);
        require(change(review).enabled, "continue editing lost staged changes");
        close_manager();
        require(!app.modal_plugins && fs::is_empty(root), "cancel wrote installation files");
        open();
        std::shared_ptr<void> lease = std::make_shared<int>(1);
        std::weak_ptr<void> held = lease;
        app.drop_file({utf8(a), {}, 0, lease, ui::DroppedFile::Phase::File, 2, 0});
        lease.reset();
        require(!held.expired() && !manager().busy(), "partial drop lost its temporary file or started early");
        app.drop_file({utf8(b), {}, 0, {}, ui::DroppedFile::Phase::File, 2, 1});
        finish_io();
        require(held.expired() && manager().plan.rows.size() == 2, "drop did not release its files");
        switch_plugin(review);
        require(change(lab).enabled && change(review).enabled && !app.trust_request, "cascade changed a live plugin");
        click(row(review));
        picture("manager-staged");
        auto header = PluginManagerHeader + size_t(sdk::SortColumn::Tags);
        click(header);
        require(manager().filter.sort == sdk::SortColumn::Tags && !manager().filter.reverse,
                "table header did not sort");
        click(header);
        require(manager().filter.reverse, "repeated header click did not reverse");
        click(PluginManagerHeader);
        float original_width = scene().bounds(PluginManagerHeader).w;
        auto handle = scene().bounds(PluginManagerDivider);
        ui::Event resize{Input::Down, ui::Device::Mouse, 99};
        resize.position = {handle.x + handle.w / 2, handle.y + handle.h / 2};
        resize.button = 1;
        scene().dispatch(resize);
        resize.position.x += 42;
        resize.type = Input::Move;
        scene().dispatch(resize);
        resize.type = Input::Up;
        scene().dispatch(resize);
        layout();
        require(scene().bounds(PluginManagerHeader).w > original_width + 36 && scene().contains(PluginManagerScrollX),
                "column grip did not open space for long labels");
        manager().column_widths = {};
        layout();
        click(row(lab), 3);
        require(scene().popup() == row(lab), "secondary click did not open row options");
        picture("manager-context");
        ui::Event enter{Input::KeyDown, ui::Device::Keyboard};
        enter.key = ui::Key::Return;
        scene().dispatch(enter);
        layout();
        require(manager().filter.dependency == lab && manager().plan.list(manager().filter).size() == 2,
                "context dependency filter");
        click(PluginManagerFilter);
        picture("manager-filter");
        require(scene().get(PluginManagerRelated).items.size() == 2, "dependency filter lists unavailable providers");
        scene().set_value(PluginManagerRelated, 0);
        press(PluginManagerRelated, Input::Change);
        click(PluginManagerFilterCancel);
        require(manager().filter.dependency == lab, "cancel published filter edits");
        click(PluginManagerReset);
        click(PluginManagerFilter);
        scene().set_text(PluginManagerSearch, "Drawing lab");
        press(PluginManagerSearch, Input::Change);
        click(PluginManagerFilterOK);
        require(!scene().contains(row(review)) && scene().contains(row(lab)), "manager search");
        click(PluginManagerApply);
        picture("manager-review");
        click(327);
        picture("manager-access");
        require(app.trust_request && app.trust_request->id == lab, "provider was not reviewed first");
        click(327);
        require(app.trust_request && app.trust_request->id == review, "filtered change not reviewed");
        require(!app.close_requested() && !app.trust_request && manager().plan.approvals.empty(),
                "quit did not unwind the approval");
        layout();
        require(fs::is_empty(root) && app.plugins.entries().empty(), "partial approval installed code");
        apply(2);
        auto original = info(lab);
        require(original.active && info(review).active && !original.archive_id.empty(), "batch activate missing");
        require(sdk::read_profile(profile).directory.empty(), "sibling path was made absolute");
        click(PluginManagerReset);
        click(row(lab));
        picture("manager-active");
        personal_labels(profile);
        auto viewport = scene().viewport();
        scene().resize(520, 420);
        layout();
        picture("manager-small");
        require(scene().contains(PluginManagerBackupAll) && scene().contains(PluginManagerScrollX),
                "narrow list did not make all columns accessible");
        click(PluginManagerDetailOpen);
        picture("manager-small-detail");
        require(scene().contains(PluginManagerBackupOne), "compact backup actions");
        click(PluginManagerDetailsBack);
        scene().resize(480, 360);
        app.switch_language("en");
        layout();
        click(PluginManagerCheckAll);
        require(scene().bounds(PluginManagerList).h >= 2 * manager().row_height, "actions obscured selectable rows");
        ui::Event wheel{Input::Wheel, ui::Device::Mouse};
        auto bar = scene().bounds(PluginManagerActions);
        wheel.position = {bar.x + 18, bar.y + 17};
        wheel.wheel.y = -4;
        scene().dispatch(wheel);
        require(scene().scroll_y(PluginManagerActions) > 0, "overflowing toolbar did not scroll");
        picture("manager-minimum");
        click(PluginManagerCheckAll);
        app.switch_language("zh-Hans");
        scene().resize(viewport.w, viewport.h);
        layout();
        auto other = home / "alternate";
        fs::create_directories(other);
        dialogs->folder = utf8(other);
        click(PluginManagerFolder);
        click(311);
        require(manager().path_changed && info(lab).activation == original.activation,
                "folder preview unloaded a live plugin");
        close_manager();
        open();
        require(info(lab).activation == original.activation && manager().plan.directory == fs::canonical(root),
                "cancel changed folder");
        click(row(lab));
        auto config = home / "selection.json", all = home / "all.zip", single = home / "single.zip",
             config_all = home / "all.json";
        auto set_width = [&](int width) {
            auto record = Json{{"version", 1}, {"values", {{"inkWidth", width}}}}.dump();
            app.preferences_.plugin_preferences[lab] = record;
            app.preferences_.save(profile);
            app.plugins.configure(app.preferences_.plugin_preferences);
        };
        auto width = [&] { return Json::parse(info(lab).settings).at("values").at("inkWidth").get<int>(); };
        set_width(12);
        backup(PluginManagerConfigOne, config);
        backup(PluginManagerBackupAll, all);
        backup(PluginManagerBackupOne, single);
        backup(PluginManagerConfigAll, config_all);
        require(sdk::inspect_import(config).size() == 1 && sdk::inspect_import(config_all).size() == 2,
                "configuration backup scope");
        require(sdk::inspect_import(single).front().tags == sdk::inspect_import(config).front().tags &&
                    sdk::inspect_import(config).front().tags == change(lab).tags,
                "backups lost personal tags");
        require(sdk::inspect_import(single).front().package->info.archive_id == original.archive_id &&
                    sdk::inspect_import(all).size() == 2,
                "full backup scope");
        set_width(7);
        close_manager();
        open();
        import({config});
        click(PluginManagerDetailOpen);
        press(PluginManagerRestoreSettings);
        click(PluginManagerDetailsBack);
        apply(0);
        require(width() == 7, "unchecked configuration overwrite");
        import({config_all});
        require(!scene().get(PluginManagerSelectedRestore).enabled, "empty selection enabled a restrictive restore");
        click(row(review) + 1);
        click(PluginManagerSelectedRestore);
        require(change(lab).skip && !change(review).skip, "selection didn't exclude the unmarked settings");
        apply(0);
        require(width() == 7 && info(lab).activation == original.activation,
                "unchecked plugin changed during selective restore");
        import({config});
        apply(0);
        require(width() == 12, "selected settings not restored");
        {
            Options options;
            options.worker = app.opts.worker;
            options.settings = profile;
            options.plugins = root;
            options.discovered_plugins = true;
            App restarted(std::move(options));
            auto entries = restarted.plugins.entries();
            require(entries.size() == 2 && std::ranges::all_of(entries, [](auto& p) { return p.active; }),
                    "startup did not restore enabled set");
            require(restarted.preferences_.plugin_preferences.at(lab) == app.preferences_.plugin_preferences.at(lab),
                    "restart lost restored settings");
        }
        click(row(lab));
        click(PluginManagerDetailOpen);
        scene().set_value(PluginManagerTrust, 1);
        press(PluginManagerTrust, Input::Change);
        click(PluginManagerDetailsBack);
        click(PluginManagerApply);
        click(327);
        require(app.trust_request && app.trust_request->mode == PluginMode::TrustedInProcess,
                "in-process elevation was not reviewed");
        click(326);
        close_manager();
        open();
        require(info(lab).mode == PluginMode::SeparateProcess, "cancel elevated trust");
        click(PluginManagerCheckAll);
        click(PluginManagerDisable);
        apply(0);
        require(!info(lab).active && !info(review).active && sdk::read_profile(profile).enabled.empty(),
                "disable not saved");
        close_manager();
        app.opts.settings.clear();
        open();
        click(row(review));
        click(PluginManagerTags);
        scene().set_text(PluginManagerTagEntry, "本次会话");
        press(PluginManagerTagEntry, Input::Change);
        click(PluginManagerTagAdd);
        click(PluginManagerTagSave);
        apply(0);
        close_manager();
        open();
        require(change(review).labels().back() == "本次会话", "session-only label did not survive reopening");
        click(row(review));
        auto session_config = home / "temporary.json";
        backup(PluginManagerConfigOne, session_config);
        require(sdk::inspect_import(session_config).front().tags == change(review).tags, "backup lost session tags");
        close_manager();
        app.opts.settings = profile;
        open();
        require(!change(review).tags, "session-only tag leaked into the disk profile");
        import({all, broken});
        auto issues = manager().plan.evaluate().issues;
        require(issues.size() == 1 && manager().selected == issues.begin()->first,
                "damaged import was silently ignored");
        click(PluginManagerApply);
        picture("manager-damaged");
        press(PluginManagerSkip);
        click(PluginManagerDetailsBack);
        click(row(lab));
        click(PluginManagerDetailOpen);
        press(PluginManagerKeep);
        click(PluginManagerDetailsBack);
        click(PluginManagerCheckAll);
        click(PluginManagerEnable);
        require(!change(lab).enabled && manager().plan.evaluate().issues.contains(review),
                "explicit disabled choice overridden by batch");
        click(PluginManagerRemove);
        require(change(lab).use_local && !change(lab).removed && !change(review).removed && !change(review).incoming &&
                    app.plugins.entries().size() == 2,
                "batch removal uninstalled a protected or incoming local package");
        close_manager();
        open();
        import({all});
        click(row(lab) + 1);
        click(PluginManagerSelectedRestore);
        require(!change(review).enabled && change(review).skip,
                "unmarked enabled state did not revert to the installed state");
        apply(1);
        require(info(lab).active && !info(review).active, "selective full restore");
        click(row(lab));
        press(PluginManagerRemove);
        require(manager().pending() && fs::exists(original.library), "uninstall eagerly deleted module");
        press(PluginManagerUndo);
        require(!manager().pending(), "undo removal");
        press(PluginManagerRemove);
        apply(0);
        require(!fs::exists(original.library) && app.plugins.entries().size() == 1, "uninstall left a managed module");
        import({all});
        apply(2);
        require(info(lab).active && info(review).active && width() == 12, "restore after removal");
        require(change(lab).tags == sdk::inspect_import(config).front().tags, "restore missed personal labels");
        auto before = info(lab);
        fs::copy(root, other, fs::copy_options::recursive);
        dialogs->folder = utf8(other);
        click(PluginManagerFolder);
        click(311);
        switch_plugin(lab);
        click(PluginManagerApply);
        click(327);
        require(app.trust_request && app.trust_request->id == lab, "an explicit new folder inherited consent");
        click(326);
        close_manager();
        require(info(lab).activation == before.activation, "aborted folder change recreated module");
        open();
        require(!app.close_requested() && !app.modal_plugins, "window close bypassed plugin manager");
        layout();
        open();
        dialogs->folder = utf8(legacy);
        click(PluginManagerFolder);
        click(311);
        constexpr auto guide = "studio.sample.guides";
        require(manager().path_changed && manager().plan.rows.contains(guide), "legacy catalog missing");
        switch_plugin(guide);
        apply(1);
        require(app.plugins.controls().size() == 4 && info(guide).mode == PluginMode::SeparateProcess,
                "ABI 1 controls missing after reviewed activation");
        switch_plugin(guide);
        apply(0);
        require(app.plugins.controls().empty() && !info(guide).active, "legacy activation survived disable");
        click(320);
        auto native_restore = [&] {
            config::Manager m;
            m.origin = config::Origin::Menu;
            m.comparison = std::make_shared<config::Comparison>();
            auto& c = *m.comparison;
            c.right = config::capture_values(app, m.origin);
            c.saved = config::persistent_values(app, c.right);
            c.left = c.saved;
            c.left.extensions[guide] = true;
            c.build(m, app, config::Kind::Extensions);
            require(m.rows.size() == 1 && m.rows.front().different, "native backup comparison omitted extension");
            m.choose(config::Side::Left, 0);
            c.commit(m, app);
            layout();
            require(app.modal_plugins && change(guide).enabled && !info(guide).active, "native backup bypassed review");
        };
        native_restore();
        close_manager();
        require(!info(guide).active && sdk::read_profile(profile).enabled.empty(),
                "cancelled native restore granted access");
        native_restore();
        apply(1);
        require(info(guide).active && sdk::read_profile(profile).directory == fs::canonical(legacy),
                "native restored consent or directory was not persisted");
        click(320);
        finished = true;
    }
};
}  // namespace
int main(int argc, char** argv) {
    try {
        require(argc == 4 || argc == 5, "Expected worker, providers, ABI 1 modules and optional screenshot directory");
        Temporary temp;
        Options opts;
        opts.worker = fs::absolute(argv[1]);
        opts.plugins = temp.path / "plugins";
        opts.settings = temp.path / "settings.json";
        opts.discovered_plugins = true;
        fs::create_directory(opts.plugins);
        App app(std::move(opts));
        Exercise ex{app, temp.path, fs::absolute(argv[2]), fs::absolute(argv[3]),
                    argc == 5 ? fs::path(argv[4]) : fs::path{}};
        ui::Callbacks callbacks;
        ui::WindowOptions options;
        options.width = 1260;
        options.height = 820;
        options.hidden = true;
        callbacks.start = [&](auto& window) {
            ex.dialogs = std::make_unique<Dialogs>(window);
            app.initialize_window(*ex.dialogs);
            app.set_compact(false);
            app.choose_layout(StudioLayout::standard());
            app.show_home();
        };
        callbacks.layout = [&](auto&) { app.rebuild = true; };
        callbacks.idle = [&](auto& win) {
            app.idle();
            if (!app.project_serial && !app.rebuild && app.home.visible) {
                ex.cold_home();
                app.load(Project::create(64, 36, 144, 2));
                app.sdk_poll();
                return;
            }
            if (ex.finished || app.rebuild || app.paper.empty() || !app.requested.empty() || app.busy())
                return;
            ex.test();
            win.close();
        };
        auto status = ui::run(options, std::move(callbacks));
        require(ex.finished, "manager UI exercise did not finish");
        return status;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
