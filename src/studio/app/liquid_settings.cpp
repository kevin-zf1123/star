#include "app.hpp"
#include <algorithm>

namespace retas::studio {
void App::liquid_settings(ui::Rect v) {
    using ui::Id;
    using ui::Kind;
    using ui::Widget;
    auto& p = preferences_.liquid;
    const float w = std::min(v.w - 24, 550.f), h = std::min(v.h - 24, 492.f);
    auto close = [this] {
        liquid.settings = false;
        rebuild = true;
    };
    Widget pane{Dlg, 0, Kind::Modal, {(v.w - w) / 2, (v.h - h) / 2, w, h}, 30};
    pane.translucent = preferences_.placement != GlassPlacement::Off;
    pane.radius = 20;
    pane.on_event = [close](auto&, auto, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(pane);
    button(14631,Dlg,{w-207,11,146,32},tr("pager.settings"),[this]{open_pager_settings();});
    label(14600, Dlg, {20, 9, w - 70, 38}, tr("liquid.title"), 18);
    icon(14601, Dlg, {w - 49, 10, 33, 33}, Glyph::Close, tr("dialogs.done"), close);
    const float top = (w - 48) / 3;
    button(
        14611,
        Dlg,
        {18, 53, top, 34},
        tr("liquid.tools_tab"),
        [this] {
            liquid.order_tab = liquid.gesture_tab = false;
            rebuild = true;
        },
        !liquid.gesture_tab && !liquid.order_tab);
    button(
        14612,
        Dlg,
        {24 + top, 53, top, 34},
        tr("touch.settings"),
        [this] {
            liquid.gesture_tab = true;
            liquid.order_tab=false;
            rebuild = true;
        },
        liquid.gesture_tab);
    button(14640,Dlg,{30+top*2,53,top,34},tr("orb.order"),[this]{
        liquid.gesture_tab=false;
        liquid.order_tab=true;
        liquid.order_scroll=0;
        rebuild=true;
    },liquid.order_tab);
    if (liquid.order_tab) {
        order_orbs(w,h);
    } else if (liquid.gesture_tab) {
        const auto row = [&](int i,
                             Id id,
                             std::string caption,
                             std::vector<std::string> choices,
                             std::size_t value,
                             std::function<void(std::size_t)> change) {
            auto y = 101 + 44.f * i;
            label(id, Dlg, {19, y, 139, 36}, std::move(caption));
            dropdown(id + 1, Dlg, {161, y, w - 181, 36}, std::move(choices), value, std::move(change),true);
        };
        row(0,
            14613,
            tr("touch.screen"),
            {tr("touch.pen_only"), tr("touch.draw"), tr("touch.off")},
            unsigned(p.touch),
            [this](auto i) {
                touch_policy(TouchPolicy(i));
                rebuild = true;
            });
        row(1,
            14615,
            tr("touch.history"),
            {tr("touch.undo_redo"), tr("touch.prev_next"), tr("dialogs.off")},
            unsigned(p.taps),
            [this](auto i) {
                preferences_.liquid.taps = FingerTaps(i);
                rebuild = true;
            });
        row(2,
            14617,
            tr("touch.pencil"),
            {tr("touch.pen_eraser"), tr("touch.use_cycle"), tr("dialogs.off")},
            unsigned(p.pencil),
            [this](auto i) {
                preferences_.liquid.pencil = PencilTap(i);
                rebuild = true;
            });
        auto toggle = [&](int i, const char* key, bool LiquidSettings::* property) {
            const float pitch = (w - 34) / 2;
            button(
                14620 + i,
                Dlg,
                {18 + (i % 2) * pitch, 237.f + 43 * (i / 2), pitch - 6, 36},
                tr(key),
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
        button(14625, Dlg, {18 + (w - 34) / 2, 323, (w - 34) / 2 - 6, 36}, tr("touch.reset"), [this] {
            reset_view();
        });
        label(14626,
              Dlg,
              {19, h - 121, w - 38, 24},
              tr(p.touch == TouchPolicy::Off ? "touch.recover" : "touch.tip"),
              12);
        label(14627, Dlg, {19, h - 97, w - 38, 24}, tr("liquid.gesture"), 12);
    } else {
        label(14602, Dlg, {20, 98, 135, 32}, tr("liquid.mode_select"));
        dropdown(14603,
                 Dlg,
                 {158, 98, w - 178, 33},
                 {tr("liquid.tools"), tr("liquid.presets")},
                 p.subtools,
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
                dynamic_id++,
                14605,
                {float(i % 2) * pitch, float(i / 2) * 41, pitch - 5, 36},
                text,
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
        while (!desk.orbs.empty())
            desk.close(desk.orbs.begin()->first);
        desk.seed_orbs();
        panels.changed = rebuild = true;
    });
    button(14609,
           Dlg,
           {16 + step, h - 60, step - 6, 40},
           tr(panels.layout.liquid ? "liquid.standard" : "liquid.enter"),
           [this] { set_compact(!panels.layout.liquid); });
    button(
        14610,
        Dlg,
        {16 + 2 * step, h - 60, step - 6, 40},
        tr("dialogs.save_settings"),
        [this, close] {
            if (!opts.settings.empty() && !settings_error) {
                preferences_.save(opts.settings);
                remember_layout();
            }
            close();
        },
        true);
}
} // namespace retas::studio
