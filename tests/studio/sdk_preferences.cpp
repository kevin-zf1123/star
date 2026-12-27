#include "support.hpp"
#include "app.hpp"
#include "config_comparison.hpp"
#include <nlohmann/json.hpp>
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
using Json = nlohmann::json;
using ui::Id;
using ui::Kind;
using ui::Input;
constexpr auto lab = "studio.sample.workbench";
constexpr auto remote = "studio.sample.remote";

struct Exercise {
    App& app;
    fs::path captures;
    bool finished{};
    ui::Scene& scene() { return app.scene(); }
    void layout() {
        app.rebuild = false;
        app.layout();
    }
    void image(std::string name) {
        if (captures.empty())
            return;
        ui::Offscreen screen;
        scene().invalidate();
        auto frame = scene().paint(1);
        app.prepare_frame(frame);
        auto pic = screen.render(frame, 1);
        auto ppm = ascii("P6\n" + std::to_string(pic->width) + " " + std::to_string(pic->height) + "\n255\n");
        for (size_t i = 0; i < pic->rgba.size(); i += 4)
            ppm.insert(ppm.end(), pic->rgba.begin() + i, pic->rgba.begin() + i + 3);
        write_file_atomic(captures / (name + ".ppm"), ppm);
        scene().invalidate();
    }
    Id find(Kind kind, std::string_view text = {}, Id parent = SettingsPluginContent) {
        for (auto id = DynamicStart + 0ull; id < app.dynamic_id; ++id) {
            if (!scene().contains(id))
                continue;
            auto& field = scene().get(id);
            if (field.kind == kind && field.parent == parent &&
                (text.empty() || field.accessible_name == text || field.text == text))
                return id;
        }
        return 0;
    }
    void dispatch(Id id, Input action = Input::Action) {
        if (!id || !scene().contains(id) || !scene().get(id).enabled || !scene().get(id).on_event)
            throw std::runtime_error("Missing or disabled control " + std::to_string(id));
        auto fn = scene().get(id).on_event;
        fn(scene(), id, {action});
        layout();
    }
    void edit(Id field, const std::string& value) {
        require(field && scene().contains(field), "Missing settings text field");
        scene().set_text(field, value);
        dispatch(field, Input::Change);
    }
    void page(const char* title) { dispatch(find(Kind::Button, title, SettingsPluginList)); }
    void open() {
        app.menu_action("EDIT_PREFERENCE");
        layout();
        require(scene().modal() == Dlg && scene().contains(330), "existing environment settings unavailable");
        dispatch(SettingsPlugins);
    }
    Json settings(const std::string& plugin = lab) {
        for (const auto& info : app.plugins.entries())
            if (info.id == plugin)
                return Json::parse(info.settings).at("values");
        throw std::runtime_error("Missing plugin");
    }
    void test() {
        app.preferences_.language = "en";
        app.switch_language("en");
        app.preferences_.history.enabled = true;
        app.preferences_.history.classes = HistoryOptions::all;
        app.configure_history();
        open();
        require(!scene().contains(SettingsPluginContent), "inactive module exposed a panel");
        dispatch(SettingsPluginManager);
        require(app.modal_plugins && !app.modal_settings, "manager entry did not close preferences");
        dispatch(320);
        app.plugins.enable(lab, ~0u);
        app.plugins.enable(remote, ~0u);
        app.plugins.enable("studio.sample.sheet", ~0u);
        app.sdk_poll();
        app.menu_action("EDIT_PLUGIN_MANAGER");
        layout();
        auto entries = app.plugins.entries();
        auto entry = std::ranges::find(entries, lab, &PluginInfo::id);
        require(entry != entries.end(), "no drawing lab");
        dispatch(ModalStart + 4 * size_t(entry - entries.begin()));
        dispatch(PluginManagerSettings);
        require(app.modal_settings && app.sdk_settings_tab && app.sdk_preferred_plugin == lab &&
                    app.sdk_preferred_panel == "ink",
                "manager did not open the selected module");
        auto toggle = [&] { return find(Kind::Canvas, "Adjust pressure"); };
        auto value = [&](const char* label) { return find(Kind::TextField, label); };
        auto slider = [&] { return find(Kind::Slider); };
        require(toggle() && scene().get(toggle()).selected && slider() && scene().get(slider()).value == 2,
                "declared defaults");
        image("pen");
        dispatch(toggle());
        require(!scene().get(slider()).enabled && settings().at("pressureEnabled") == true, "draft leaked to plugin");
        dispatch(toggle());
        auto adjustment = slider();
        scene().set_value(adjustment, 1.36);
        dispatch(adjustment, Input::Change);
        require(scene().get(adjustment).value == 1.25, "slider step did not snap");
        require(!find(Kind::Label, "Fixed color"), "conditional color visible too early");
        dispatch(find(Kind::Button, "Fixed"));
        require(find(Kind::Label, "Fixed color"), "conditional color missing");
        edit(value("Line width"), "7");
        page("Drawing preview");
        edit(value("Label prefix"), "Key A · ");
        auto select = find(Kind::Dropdown);
        scene().set_value(select, 2);
        dispatch(select, Input::Change);
        image("preview");
        dispatch(SettingsEnvironment);
        image("environment");
        require(scene().contains(330) && !scene().contains(SettingsPluginList), "environment tab");
        dispatch(SettingsPlugins);
        require(scene().get(value("Label prefix")).text == "Key A · ", "text draft lost on tab change");
        page("Pen and pressure");
        require(scene().get(value("Line width")).text == "7", "number draft lost on page change");
        edit(value("Line width"), "0");
        page("Drawing preview");
        dispatch(341);
        require(app.modal_settings && app.sdk_preferred_panel == "ink" &&
                    !scene().get(SettingsPluginNotice).text.empty() && settings().at("inkWidth") == 1,
                "invalid hidden page persisted");
        edit(value("Line width"), "7");
        dispatch(SettingsPluginCancel);
        require(!app.modal_settings && settings().at("inkWidth") == 1 && settings().at("prefix") == "",
                "cancel published staged settings");
        auto actions = app.plugins.contributions("button");
        auto chosen = std::ranges::find(actions, "penSettings", &Contribution::id);
        require(chosen != actions.end(), "declarative settings link missing");
        app.sdk_command(*chosen);
        layout();
        require(app.modal_settings && app.sdk_settings_tab && app.sdk_preferred_panel == "ink",
                "one-click settings did not open the requested panel");
        edit(value("Line width"), "7");
        app.interval_edit = "0";
        dispatch(341);
        require(app.modal_settings && !app.sdk_settings_tab && app.settings_page == 3 &&
                    !app.preferences_.plugin_preferences.contains(lab) && settings().at("inkWidth") == 1,
                "rejected native field left a pending plugin write");
        app.interval_edit.reset();
        dispatch(SettingsPlugins);
        edit(value("Line width"), "1");
        dispatch(341);
        require(settings().at("inkWidth") == 1 &&
                    !Preferences::read(app.opts.settings).plugin_preferences.contains(lab),
                "retry published abandoned values");
        open();
        page("Pen and pressure");
        edit(value("Line width"), "13");
        auto normal = app.opts.settings;
        app.opts.settings = normal / "blocked.json";
        refused([&] { (void)app.finish_environment(SettingsChoice::Save); }, "invalid destination saved settings");
        app.opts.settings = normal;
        require(app.modal_settings && !app.preferences_.plugin_preferences.contains(lab) &&
                    settings().at("inkWidth") == 1,
                "disk error published settings");
        dispatch(SettingsPluginCancel);
        auto restore_lab = [&] {
            config::Manager manager;
            manager.origin = config::Origin::Preferences;
            auto comparison = std::make_shared<config::Comparison>();
            manager.comparison = comparison;
            comparison->right = config::capture_values(app, manager.origin);
            comparison->saved = config::persistent_values(app, comparison->right);
            comparison->left = comparison->saved;
            require(comparison->right.preferences.at("pluginSettings").at(lab).at("values").at("inkWidth") == 7,
                    "config export omitted current draft");
            comparison->build(manager, app, config::Kind::Environment);
            auto row = std::ranges::find(manager.rows, lab, &config::Row::title);
            require(row != manager.rows.end() && row->different, "backup does not show changed plugin");
            manager.choose(config::Side::Left, size_t(row - manager.rows.begin()));
            comparison->commit(manager, app);
            layout();
        };
        open();
        page("Pen and pressure");
        edit(value("Line width"), "7");
        restore_lab();
        require(scene().get(value("Line width")).text == "1", "restore failed to replace draft with original");
        dispatch(341);
        require(settings().at("inkWidth") == 1, "restore reapplied obsolete edited value");
        open();
        page("Pen and pressure");
        edit(value("Line width"), "7");
        page("Outbox and commits");
        dispatch(find(Kind::Canvas, "Commit when idle"));
        restore_lab();
        require(!scene().get(find(Kind::Canvas, "Commit when idle")).selected &&
                    settings(remote).at("automatic") == true,
                "selective restore lost another draft or changed live binding");
        page("Pen and pressure");
        require(scene().get(value("Line width")).text == "1", "restored wrong plugin");
        dispatch(SettingsPluginCancel);
        require(settings(remote).at("automatic") == true && settings().at("inkWidth") == 1,
                "restored draft escaped cancel");
        app.menu_action("EDIT_PREFERENCE");
        layout();
        dispatch(3690);
        require(scene().get(3695).kind == Kind::Button && scene().get(41963).kind == Kind::Dropdown,
                "display tab replaced by cursor choice");
        dispatch(3695);
        require(app.settings_page == 7, "cursor to display navigation failed");
        dispatch(SettingsPlugins);
        dispatch(SettingsPluginCancel);
        open();
        page("Pen and pressure");
        edit(value("Line width"), "6");
        dispatch(347);
        require(!app.modal_settings && settings().at("inkWidth") == 6 &&
                    app.temporary_settings.contains(SettingsArea::Environment),
                "session-only settings not published");
        app.preferences_.save(app.opts.settings);
        require(!Preferences::read(app.opts.settings).plugin_preferences.contains(lab),
                "temporary values leaked to disk");
        open();
        page("Pen and pressure");
        edit(value("Line width"), "9");
        app.dismiss_settings();
        layout();
        require(bool(app.settings_prompt), "closing a dirty page skipped the exit prompt");
        dispatch(SettingsDiscard);
        require(!app.modal_settings && settings().at("inkWidth") == 6, "discard lost live temporary values");
        open();
        page("Drawing preview");
        edit(value("Label prefix"), "Review · ");
        page("Outbox and commits");
        auto auto_commit = find(Kind::Canvas, "Commit when idle");
        dispatch(auto_commit);
        require(!scene().get(slider()).enabled, "disabled policy did not update");
        image("delivery");
        dispatch(341);
        auto saved = Preferences::read(app.opts.settings);
        require(!app.modal_settings && settings().at("inkWidth") == 6 && settings().at("prefix") == "Review · " &&
                    settings(remote).at("automatic") == false &&
                    saved.plugin_preferences == app.preferences_.plugin_preferences,
                "multi-plugin save / reopen");
        require(app.sdk_shortcut("SDK/studio.sample.workbench/inspect/1") && app.status.starts_with("Review · "),
                "active helper did not receive saved values");
        app.plugins.disable(lab);
        app.plugins.enable(lab, ~0u);
        require(app.sdk_shortcut("SDK/studio.sample.workbench/inspect/1") && app.status.starts_with("Review · "),
                "re-enabled module lost saved settings");
        open();
        page("Pen and pressure");
        ui::Event down{Input::KeyDown};
        down.key = ui::Key::Down;
        require(app.sdk_preferences_key(down), "keyboard navigation");
        layout();
        require(app.sdk_preferred_panel == "preview", "keyboard selected the wrong panel");
        edit(SettingsPluginSearch, "pressure");
        dispatch(SettingsPluginSearch);
        require(find(Kind::Button, "Pen and pressure", SettingsPluginList) &&
                    !find(Kind::Button, "Drawing preview", SettingsPluginList),
                "page search");
        edit(SettingsPluginSearch, "");
        page("Drawing preview");
        dispatch(SettingsPluginReset);
        dispatch(341);
        require(settings().at("inkWidth") == 6 && settings().at("prefix") == "" &&
                    settings(remote).at("automatic") == false,
                "page reset cleared unrelated settings");
        open();
        page("Pen and pressure");
        edit(value("Line width"), "16");
        app.plugins.disable(lab);
        layout();
        require(!find(Kind::Button, "Pen and pressure", SettingsPluginList), "unloaded page still active");
        dispatch(341);
        app.plugins.enable(lab, ~0u);
        require(settings().at("inkWidth") == 6, "an unloaded draft changed persisted settings");
        app.switch_language("zh-Hans");
        open();
        page("笔触与压感");
        require(value("线宽") && scene().get(value("线宽")).text == "6", "localized settings");
        image("zh");
        auto original = scene().viewport();
        scene().resize(520, 420);
        layout();
        auto compact = find(Kind::Dropdown, "", Dlg);
        require(compact && scene().get(compact).items.size() == 3 && !scene().contains(SettingsPluginList),
                "narrow window settings navigation");
        auto scroll = scene().bounds(SettingsPluginContent);
        ui::Event wheel{Input::Wheel, ui::Device::Mouse};
        wheel.position = {scroll.x + 24, scroll.y + 45};
        wheel.wheel.y = -3;
        scene().dispatch(wheel);
        auto offset = scene().scroll_y(SettingsPluginContent);
        require(offset > 0, "settings wheel did not scroll");
        layout();
        require(scene().scroll_y(SettingsPluginContent) == offset, "scroll offset lost during relayout");
        scene().set_value(compact, 0);
        dispatch(compact, Input::Change);
        require(app.sdk_preferred_panel == "delivery", "compact page switch");
        auto compact2 = find(Kind::Dropdown, "", Dlg);
        scene().set_value(compact2, 1);
        dispatch(compact2, Input::Change);
        require(scene().scroll_y(SettingsPluginContent) == offset, "switching panels lost scroll position");
        image("compact");
        scene().resize(original.w, original.h);
        layout();
        dispatch(SettingsPluginCancel);
        finished = true;
    }
};
}  // namespace
int main(int argc, char** argv) {
    try {
        require(argc == 3 || argc == 4, "Expected worker, plugin folder and optionally a view directory");
        Temporary temp;
        Options opts;
        opts.worker = fs::absolute(argv[1]);
        opts.plugins = fs::absolute(argv[2]);
        opts.settings = temp.path / "settings.json";
        App app(std::move(opts));
        Exercise ex{app, argc == 4 ? fs::path(argv[3]) : fs::path{}};
        ui::Callbacks callbacks;
        ui::WindowOptions options;
        options.width = 1260;
        options.height = 820;
        options.hidden = true;
        callbacks.start = [&](auto& window) {
            app.initialize_window(window);
            app.set_compact(false);
            app.choose_layout(StudioLayout::standard());
            app.load(Project::create(64, 36, 144, 2));
            app.sdk_poll();
        };
        callbacks.layout = [&](auto&) { app.rebuild = true; };
        callbacks.idle = [&](auto& win) {
            app.idle();
            if (ex.finished || app.rebuild || app.paper.empty() || !app.requested.empty() || app.busy())
                return;
            ex.test();
            win.close();
        };
        auto status = ui::run(options, std::move(callbacks));
        require(ex.finished, "preferences window did not finish");
        return status;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
