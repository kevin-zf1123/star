#include "app.hpp"
#include <algorithm>

namespace retas::studio {
void App::liquid_settings(ui::Rect v) {
    using ui::Id;
    using ui::Kind;
    using ui::Widget;
    if (!compact_edit) {
        compact_edit = preferences_;
        preferences_.protect(SettingsArea::Compact, preferences_);
    }
    auto& p = preferences_.liquid;
    const float w = std::min(v.w - 24, 550.f), h = std::min(v.h - 24, liquid.gesture_tab ? 645.f : 492.f);
    auto finish = [this](SettingsChoice choice) {
        if (choice == SettingsChoice::Discard) {
            preferences_.restore(SettingsArea::Compact, *compact_edit);
            if (!temporary_settings.contains(SettingsArea::Compact))
                preferences_.held.erase(SettingsArea::Compact);
            touch_policy(preferences_.liquid.touch);
        } else {
            apply_preferences(SettingsArea::Compact, preferences_, choice);
            if (choice == SettingsChoice::Save)
                remember_layout();
        }
        compact_edit.reset();
        liquid.settings = false;
        rebuild = true;
    };
    auto exit = [this, finish](bool switch_mode) {
        request_settings_exit(SettingsArea::Compact, !preferences_.same_compact(*compact_edit),
                              [this, finish, switch_mode](SettingsChoice choice) {
                                  finish(choice);
                                  if (switch_mode)
                                      set_compact(!panels.layout.liquid);
                              });
    };
    Widget pane{Dlg, 0, Kind::Modal, {(v.w - w) / 2, (v.h - h) / 2, w, h}, 30};
    pane.translucent = preferences_.placement != GlassPlacement::Off;
    pane.radius = 20;
    settings_modal(std::move(pane), 14601, [exit] { exit(false); }, {w - 49, 10, 33, 33});
    button(14631, Dlg, {w - 207, 11, 146, 32}, tr("pager.settings"), [this] { open_pager_settings(); });
    label(14600, Dlg, {20, 9, w - 70, 38}, tr("liquid.title"), 18);
    const float top = (w - 48) / 3;
    button(
        14611, Dlg, {18, 53, top, 34}, tr("liquid.tools_tab"),
        [this] {
            liquid.order_tab = liquid.gesture_tab = false;
            rebuild = true;
        },
        !liquid.gesture_tab && !liquid.order_tab);
#ifdef __ANDROID__
    const auto gestures = tr("touch.stylus_settings");
    const auto pen_tap = tr("touch.stylus_button");
#else
    const auto gestures = tr("touch.settings");
    const auto pen_tap = tr("touch.pencil");
#endif
    button(
        14612, Dlg, {24 + top, 53, top, 34}, gestures,
        [this] {
            liquid.gesture_tab = true;
            liquid.order_tab = false;
            rebuild = true;
        },
        liquid.gesture_tab);
    button(
        14640, Dlg, {30 + top * 2, 53, top, 34}, tr("orb.order"),
        [this] {
            liquid.gesture_tab = false;
            liquid.order_tab = true;
            liquid.order_scroll = 0;
            rebuild = true;
        },
        liquid.order_tab);
    if (liquid.order_tab) {
        order_orbs(w, h);
    } else if (liquid.gesture_tab) {
        constexpr Id body = 14654;
        put({body, Dlg, Kind::Group, {0, 93, w, h - 161}});
        const auto row = [&](int i, Id id, std::string caption, std::vector<std::string> choices, std::size_t value,
                             std::function<void(std::size_t)> change) {
            auto y = 4 + 44.f * i;
            label(id, body, {19, y, 139, 36}, std::move(caption));
            dropdown(id + 1, body, {161, y, w - 181, 36}, std::move(choices), value, std::move(change), true);
        };
        row(0, 14613, tr("touch.screen"), {tr("touch.pen_only"), tr("touch.draw"), tr("touch.off")}, unsigned(p.touch),
            [this](auto i) {
                touch_policy(TouchPolicy(i));
                rebuild = true;
            });
        row(1, 14615, tr("touch.history"), {tr("touch.undo_redo"), tr("touch.prev_next"), tr("dialogs.off")},
            unsigned(p.taps), [this](auto i) {
                preferences_.liquid.taps = FingerTaps(i);
                rebuild = true;
            });
        row(2, 14617, pen_tap, {tr("touch.pen_eraser"), tr("touch.use_cycle"), tr("dialogs.off")}, unsigned(p.pencil),
            [this](auto i) {
                preferences_.liquid.pencil = PencilTap(i);
                rebuild = true;
            });
        row(3, 14650, tr("draft.policy"), {tr("draft.activate"), tr("draft.layer"), tr("draft.track")},
            unsigned(p.draft), [this](auto i) {
                preferences_.liquid.draft = DraftAction(i);
                rebuild = true;
            });
        auto toggle = [&](int i, const char* key, bool LiquidSettings::* property) {
            const float pitch = (w - 34) / 2;
            button(
                14620 + i, body, {18 + (i % 2) * pitch, 178.f + 43 * (i / 2), pitch - 6, 36}, tr(key),
                [this, property] {
                    auto& setting = preferences_.liquid.*property;
                    setting = !setting;
                    rebuild = true;
                },
                p.*property);
        };
        toggle(0, "touch.rotate", &LiquidSettings::rotate);
        toggle(1, "touch.fit", &LiquidSettings::quick_fit);
        toggle(2, "touch.clipboard", &LiquidSettings::clipboard);
        toggle(3, "touch.repeat", &LiquidSettings::rapid);
        toggle(4, "touch.reduce", &LiquidSettings::reduce_motion);
        button(14625, body, {18 + (w - 34) / 2, 264, (w - 34) / 2 - 6, 36}, tr("touch.reset"),
               [this] { reset_view(); });
        label(14652, body, {19, 307, w - 114, 34}, tr("draft.swipe"), 13);
        glass_toggle(
            14653, body, {w - 84, 307, 62, 34}, "", p.draft_swipe,
            [this] {
                preferences_.liquid.draft_swipe = !preferences_.liquid.draft_swipe;
                rebuild = true;
            },
            true, tr("draft.swipe"));
        label(14655, body, {19, 350, w - 114, 34}, tr("touch.workspace"), 13);
        glass_toggle(
            14656, body, {w - 84, 350, 62, 34}, "", p.workspace_swipe,
            [this] {
                preferences_.liquid.workspace_swipe = !preferences_.liquid.workspace_swipe;
                rebuild = true;
            },
            p.touch != TouchPolicy::Off, tr("touch.workspace"));
        label(14626, body, {19, 389, w - 38, 24}, tr(p.touch == TouchPolicy::Off ? "touch.recover" : "touch.tip"), 12);
        label(14627, body, {19, 413, w - 38, 24}, tr("liquid.gesture"), 12);
#ifdef RETAS_IPAD
        label(14657, body, {19, 437, w - 38, 24}, tr("touch.ipadMultitasking"), 12);
#endif
        scene().set_vertical_scroll(body, 466, liquid.gesture_scroll, 42);
    } else {
        label(14602, Dlg, {20, 98, 135, 32}, tr("liquid.mode_select"));
        dropdown(14603, Dlg, {158, 98, w - 178, 33}, {tr("liquid.tools"), tr("liquid.presets")}, p.subtools,
                 [this](auto i) {
                     preferences_.liquid.subtools = i != 0;
                     rebuild = true;
                 });
        label(14604, Dlg, {20, 137, w - 40, 25}, tr("liquid.step_title"), 12);
        put({14605, Dlg, Kind::Group, {16, 164, w - 32, h - 293}});
        auto& selected = p.subtools ? p.presets : p.tools;
        std::vector<std::pair<std::string, std::string>> choices;
        if (p.subtools) {
            for (auto& s : keys.subtools)
                choices.emplace_back(s.id, display_title(s.title));
        } else {
            for (unsigned n = 0; n <= unsigned(Tool::Last); ++n)
                choices.emplace_back(tool_code(Tool(n)), tool_name(Tool(n)));
        }
        const auto pitch = (w - 44) / 2;
        for (std::size_t i = 0; i < choices.size(); ++i) {
            auto [key, text] = choices[i];
            auto at = std::ranges::find(selected, key);
            if (at != selected.end())
                text = std::to_string(at - selected.begin() + 1) + "     " + text;
            button(
                dynamic_id++, 14605, {float(i % 2) * pitch, float(i / 2) * 41, pitch - 5, 36}, text,
                [this, key] {
                    auto& p = preferences_.liquid;
                    auto& list = p.subtools ? p.presets : p.tools;
                    if (!std::erase(list, key))
                        list.push_back(key);
                    rebuild = true;
                },
                at != selected.end());
        }
        scene().set_vertical_scroll(14605, float((choices.size() + 1) / 2) * 41, 0, 41);
        label(14606, Dlg, {19, h - 121, w - 38, 24}, tr("liquid.intro"), 12);
        label(14607, Dlg, {19, h - 97, w - 38, 24}, tr("liquid.gesture"), 12);
    }
    float step = (w - 32) / 3;
    button(14608, Dlg, {16, h - 60, step - 6, 40}, tr("liquid.reset"), [this] {
        auto& desk = panels.layout;
        for (auto it = desk.orbs.begin(); it != desk.orbs.end();) {
            const auto id = (it++)->first;
            if (id != desk.standard_pager)
                desk.close(id);
        }
        desk.compact_pager_size = StudioLayout::default_pager_size;
        desk.seed_orbs();
        panels.changed = rebuild = true;
    });
    button(14609, Dlg, {16 + step, h - 60, step - 6, 40}, tr(panels.layout.liquid ? "liquid.standard" : "liquid.enter"),
           [exit] { exit(true); });
    button(
        14610, Dlg, {16 + 2 * step, h - 60, step - 6, 40}, tr("dialogs.save_settings"),
        [this, finish] {
            finish(!opts.settings.empty() && !settings_error ? SettingsChoice::Save : SettingsChoice::Session);
        },
        true);
}
}  // namespace retas::studio
