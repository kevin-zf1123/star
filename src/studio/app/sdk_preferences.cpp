#include "app.hpp"
#include "plugin_store.hpp"
#ifndef RETAS_MOBILE
#include "../plugins/preferences.hpp"
#include "plugin_text.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>

namespace retas::studio {
namespace {
using sdk::Json;
using ui::Id;
using ui::Kind;
using ui::Rect;
using ui::Widget;
using PageKey = std::pair<std::string, std::string>;

std::string text_of(const Json& value) {
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_number_float()) {
        char text[64];
        auto n = std::snprintf(text, sizeof(text), "%.12g", value.get<double>());
        if (n > 0 && n < int(sizeof(text)))
            return std::string(text, n);
    }
    return value.dump();
}
std::string lowered(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = char(c + 32);
    return s;
}
std::string color_text(unsigned rgb) {
    char out[8];
    std::snprintf(out, sizeof(out), "#%06X", rgb & 0xffffffu);
    return out;
}
struct Draft {
    uint64_t activation;
    std::shared_ptr<const sdk::PreferenceSchema> schema;
    Json initial, values;
    std::map<std::string, std::string> text;
    std::set<std::string> invalid;
    bool changed() const { return !invalid.empty() || values != initial; }
    bool available(const std::string& key) const {
        const auto& ux = schema->items.at(key).at("ux");
        return sdk::preference_condition(ux, "visibleWhen", values) &&
               sdk::preference_condition(ux, "enabledWhen", values);
    }
    void set(const std::string& key, Json value) {
        sdk::validate_preference(schema->items.at(key), value);
        text.erase(key);
        invalid.erase(key);
        values[key] = std::move(value);
        // Hiding an unfinished field preserves its last valid value. A hidden
        // typo must not trap the user in an invisible validation error.
        for (auto it = invalid.begin(); it != invalid.end();) {
            if (available(*it)) {
                ++it;
                continue;
            }
            text.erase(*it);
            it = invalid.erase(it);
        }
    }
    void edit(const std::string& key, const std::string& raw) {
        auto& field = schema->items.at(key);
        try {
            Json value = raw;
            if (field.at("type") != "string") {
                auto parsed = sdk::parse("{\"value\":" + raw + "}", 128);
                sdk::fields(parsed, {"value"});
                value = parsed.at("value");
            }
            set(key, std::move(value));
        } catch (const std::exception&) {
            invalid.insert(key);
        }
        text[key] = raw;
    }
};
struct Page {
    PageKey id;
    std::string title, owner;
    std::shared_ptr<Draft> draft;
    size_t index;
    float top{};
};
std::string localized(const Json& object, std::string_view key, const std::string& language) {
    return object.contains(key) ? sdk::preference_text(object.at(key), language) : std::string{};
}
std::string value_hint(const Json& field, const std::string& language) {
    auto& ux = field.at("ux");
    std::string result = localized(ux, "placeholder", language);
    if (field.contains("min") || field.contains("max")) {
        if (!result.empty())
            result += "  ·  ";
        result += field.contains("min") ? text_of(field.at("min")) : "…";
        result += " – ";
        result += field.contains("max") ? text_of(field.at("max")) : "…";
    }
    if (field.contains("step"))
        result += "  ·  " + tr("sdk.step") + text_of(field.at("step"));
    return result;
}
}  // namespace

struct App::PreferencePages {
    std::map<std::string, std::shared_ptr<Draft>> drafts;
    std::vector<Page> pages;
    std::map<PageKey, float> scroll;
    PageKey shown;
    float list_scroll{};
    bool reveal{true}, focus_search{};
    std::string query, filter, notice, invalid_key;
    void select(App& app, const PageKey& key) {
        app.sdk_preferred_plugin = key.first;
        app.sdk_preferred_panel = key.second;
        reveal = app.rebuild = true;
        notice.clear();
        invalid_key.clear();
    }
    std::string error(const std::string& language) const {
        for (auto& [id, draft] : drafts)
            if (!draft->invalid.empty()) {
                const auto& field = draft->schema->items.at(*draft->invalid.begin());
                return tr("sdk.invalid_value") + "  " + localized(field, "title", language);
            }
        return notice;
    }
};
void App::sdk_open_preferences(std::string plugin) {
    if (!plugin.empty()) {
        sdk_preferred_plugin = std::move(plugin);
        sdk_preferred_panel.clear();
    }
    if (modal_plugins && extension_manager && extension_manager->pending())
        extension_manager->suspended = true;
    else
        extension_manager.reset();
    modal_plugins = false;
    sdk_settings_tab = modal_settings = rebuild = true;
}
void App::sdk_close_preferences() {
    sdk_preferences.reset();
    sdk_settings_tab = false;
    if (extension_manager && extension_manager->suspended) {
        extension_manager->suspended = false;
        modal_plugins = true;
    }
}
void App::sdk_drop_preferences(uint64_t activation) {
    if (!sdk_preferences)
        return;
    std::erase_if(sdk_preferences->drafts, [&](const auto& item) { return item.second->activation == activation; });
    std::erase_if(sdk_preferences->pages, [&](const auto& item) { return item.draft->activation == activation; });
}
void App::sdk_preferences_scrolled() {
    if (!sdk_preferences || !window)
        return;
    auto& state = *sdk_preferences;
    if (scene().contains(SettingsPluginList))
        state.list_scroll = scene().scroll_y(SettingsPluginList);
    if (scene().contains(SettingsPluginContent))
        state.scroll[state.shown] = scene().scroll_y(SettingsPluginContent);
}
bool App::sdk_preferences_key(const ui::Event& e) {
    if (!sdk_preferences || scene().modal() != Dlg || scene().popup() || e.type != ui::Input::KeyDown ||
        (e.key != ui::Key::Up && e.key != ui::Key::Down))
        return false;
    if (auto focus = scene().focused(); focus && scene().contains(focus)) {
        auto& w = scene().get(focus);
        if (w.kind == Kind::TextField || w.kind == Kind::Dropdown || w.kind == Kind::Slider)
            return false;
    }
    auto& state = *sdk_preferences;
    auto at = std::ranges::find(state.pages, state.shown, &Page::id);
    if (at == state.pages.end())
        return false;
    if (e.key == ui::Key::Up && at != state.pages.begin())
        --at;
    if (e.key == ui::Key::Down && std::next(at) != state.pages.end())
        ++at;
    state.select(*this, at->id);
    return true;
}
bool App::sdk_preferences_dirty() const {
    if (!sdk_preferences)
        return false;
    return std::ranges::any_of(sdk_preferences->drafts, [](const auto& pair) { return pair.second->changed(); });
}
bool App::sdk_collect_preferences(PluginPreferences& result) {
    if (!sdk_preferences)
        return true;
    auto& state = *sdk_preferences;
    auto next = result;
    for (auto& [id, draft] : state.drafts) {
        if (!draft->changed())
            continue;
        if (draft->invalid.empty()) {
            try {
                if (draft->values == draft->schema->defaults)
                    next.erase(id);
                else
                    next[id] = draft->schema->encode(draft->values);
                continue;
            } catch (const sdk::Error&) {
                state.notice = tr("sdk.settings_limit");
            }
        }
        state.filter.clear();
        state.query.clear();
        sdk_settings_tab = rebuild = state.reveal = true;
        sdk_preferred_plugin = id;
        sdk_preferred_panel.clear();
        if (!draft->invalid.empty()) {
            state.invalid_key = *draft->invalid.begin();
            for (auto& panel : draft->schema->panels)
                for (auto& part : panel.at("sections"))
                    for (auto& field : part.at("items"))
                        if (field.at("key") == state.invalid_key)
                            sdk_preferred_panel = panel.at("id").get<std::string>();
        }
        return false;
    }
    result = std::move(next);
    return true;
}

void App::sdk_preferences_panel(Rect bounds) {
    if (!sdk_preferences)
        sdk_preferences = std::make_shared<PreferencePages>();
    auto state = sdk_preferences;
    auto lang = preferences_.language;
    auto title = [&](const Json& j) { return localized(j, "title", lang); };
    const float w = bounds.w, h = bounds.h;
    const float side = std::clamp(w * .28f, 132.f, 224.f);
    const bool narrow = w < 600;
    const auto area_height = std::max(52.f, h - 153);
    Widget backdrop{dynamic_id++, Dlg, Kind::Canvas, {10, 54, w - 20, std::max(1.f, h - 137)}};
    backdrop.hit_test = [](auto, auto) { return false; };
    backdrop.paint = [this, side, narrow](ui::Painter& painter, Rect box) {
        auto palette = ui::palette(scene().theme());
        auto fill = palette.panel;
        fill.a = .97f;
        auto border = palette.edge;
        border.a = .52f;
        painter.box(box, fill, 11, border, 1);
        if (!narrow) {
            auto x = box.x + side + 15;
            painter.line({x, box.y + 13}, {x, box.y + box.h - 13}, border);
        }
    };
    put(std::move(backdrop));
    state->pages.clear();
    for (auto& info : plugins.entries()) {
        if (!info.active || !info.preferences)
            continue;
        auto& draft = state->drafts[info.id];
        if (!draft || draft->activation != info.activation) {
            auto stored = preferences_.plugin_preferences.find(info.id);
            auto values = info.preferences->resolve(stored == preferences_.plugin_preferences.end() ? std::string_view{}
                                                                                                    : stored->second);
            draft = std::make_shared<Draft>(Draft{info.activation, info.preferences, values, values});
        }
        size_t index = 0;
        for (auto& panel : info.preferences->panels) {
            auto name = title(panel);
            const auto owner =
                info.preferences->title.is_null() ? info.title : sdk::preference_text(info.preferences->title, lang);
            auto text = owner + " " + info.title + " " + info.id + " " + name;
            for (auto& section : panel.at("sections")) {
                text += ' ' + title(section);
                for (auto& item : section.at("items"))
                    text += ' ' + title(item) + ' ' + item.at("key").get<std::string>();
            }
            if (state->filter.empty() || lowered(text).contains(state->filter))
                state->pages.push_back({{info.id, panel.at("id").get<std::string>()}, name, owner, draft, index});
            ++index;
        }
    }
    auto selected = std::ranges::find(state->pages, PageKey{sdk_preferred_plugin, sdk_preferred_panel}, &Page::id);
    if (selected == state->pages.end()) {
        selected = std::ranges::find_if(state->pages, [&](auto& p) { return p.id.first == sdk_preferred_plugin; });
        if (selected == state->pages.end())
            selected = state->pages.begin();
        if (selected != state->pages.end() && state->filter.empty()) {
            sdk_preferred_plugin = selected->id.first;
            sdk_preferred_panel = selected->id.second;
        }
    }
    auto manager = [this] {
        exit_environment([this] {
            modal_plugins = true;
            rebuild = true;
        });
    };
    button(SettingsPluginManager, Dlg, {18, h - 54, side - 4, 33}, tr("dialogs.extensions"), manager);
    const float button_size = std::min(114.f, (w - side - 50) / 3);
    button(
        SettingsPluginCancel, Dlg, {w - 32 - button_size * 3, h - 54, button_size, 33}, tr("dialogs.cancel"),
        [this] { finish_environment(SettingsChoice::Discard); }, false, !background_job.valid());
    button(
        347, Dlg, {w - 25 - button_size * 2, h - 54, button_size, 33}, tr("dialogs.this_session"),
        [this] { finish_environment(SettingsChoice::Session); }, false, !background_job.valid());
    button(
        341, Dlg, {w - 18 - button_size, h - 54, button_size, 33}, tr("dialogs.save_settings"),
        [this] { finish_environment(SettingsChoice::Save); }, true,
        !opts.settings.empty() && !settings_error && !background_job.valid());
    label(SettingsPluginNotice, Dlg, {20, h - 83, w - 40, 24}, state->error(lang), 12);
    if (state->drafts.empty()) {
        label(dynamic_id++, Dlg, {20, h * .4f, w - 40, 29}, tr("sdk.empty"), 16, ui::Align::Center);
        label(dynamic_id++, Dlg, {20, h * .4f + 34, w - 40, 24}, tr("sdk.empty_hint"), 13, ui::Align::Center);
        return;
    }
    const float query_width = narrow ? w - 40 : side;
    auto filter = [this, state] {
        if (sdk_preferences != state)
            return;
        state->filter = lowered(state->query);
        state->reveal = rebuild = true;
    };
    Widget search{SettingsPluginSearch, Dlg, Kind::TextField, {19, 62, query_width - 59, 30}, 0, state->query};
    search.accessible_name = search.tip = tr("sdk.search_hint");
    search.on_event = [this, state, filter](auto& tree, Id id, const ui::Event& e) {
        if (sdk_preferences != state || !tree.contains(id))
            return;
        if (e.type == ui::Input::Change) {
            state->query = tree.get(id).text;
            state->focus_search = tree.focused() == id;
            filter();
        } else if (e.type == ui::Input::Action)
            filter();
    };
    put(std::move(search));
    if (std::exchange(state->focus_search, false))
        scene().focus(SettingsPluginSearch);
    button(dynamic_id++, Dlg, {19 + query_width - 54, 62, 52, 30}, tr("sdk.search"), filter);
    if (selected == state->pages.end()) {
        label(dynamic_id++, Dlg, {side + 18, 119, w - side - 38, 26}, tr("sdk.no_results"), 13);
        return;
    }
    state->shown = selected->id;
    const float left = narrow ? 20 : side + 39;
    const float top = narrow ? 141 : 59;
    if (narrow) {
        std::vector<std::string> names;
        for (auto& p : state->pages)
            names.push_back(p.owner + "  ·  " + p.title);
        dropdown(dynamic_id++, Dlg, {20, 101, w - 40, 31}, std::move(names), size_t(selected - state->pages.begin()),
                 [this, state](size_t n) {
                     if (sdk_preferences == state && n < state->pages.size())
                         state->select(*this, state->pages[n].id);
                 });
    } else {
        const auto height = area_height - 40;
        put({SettingsPluginList, Dlg, Kind::Group, {18, 102, side + 3, height}});
        std::string previous;
        float y = 0;
        for (auto& page : state->pages) {
            if (page.id.first != previous) {
                previous = page.id.first;
                label(dynamic_id++, SettingsPluginList, {4, y, side - 16, 25}, page.owner, 12);
                y += 27;
            }
            page.top = y;
            auto key = page.id;
            button(
                dynamic_id++, SettingsPluginList, {0, y, side - 9, 32}, page.title,
                [this, state, key] {
                    if (sdk_preferences == state)
                        state->select(*this, key);
                },
                key == state->shown, true, page.id.first + " / " + page.id.second);
            y += 37;
        }
        if (state->reveal) {
            if (selected->top < state->list_scroll)
                state->list_scroll = std::max(0.f, selected->top - 27);
            if (selected->top + 34 > state->list_scroll + height)
                state->list_scroll = selected->top + 34 - height;
        }
        scene().set_vertical_scroll(SettingsPluginList, y, state->list_scroll, 36);
    }
    state->reveal = false;
    auto draft = selected->draft;
    const auto& page = draft->schema->panels.at(selected->index);
    const auto& parts = page.at("sections");
    const auto view = std::max(20.f, h - top - 90);
    const auto width = w - left - 32;
    put({SettingsPluginContent, Dlg, Kind::Group, {left, top, width + 16, view}});
    constexpr auto body = SettingsPluginContent;
    label(dynamic_id++, body, {0, 0, width - 118, 33}, selected->title, 18);
    button(SettingsPluginReset, body, {width - 110, 0, 110, 30}, tr("sdk.reset_page"),
           [this, state, draft, index = selected->index] {
               if (sdk_preferences != state)
                   return;
               for (auto& section : draft->schema->panels.at(index).at("sections"))
                   for (auto& field : section.at("items"))
                       draft->set(sdk::identifier(field.at("key")), field.at("default"));
               state->notice.clear();
               rebuild = true;
           });
    float y = 40;
    const auto description = localized(page, "description", lang);
    auto note_lines = [&](const std::string& message, bool enabled) {
        for (auto& line : help_lines(message, width - 4)) {
            Widget detail{dynamic_id++, body, Kind::Label, {0, y, width, 20}, 0, line};
            detail.tip = message;
            detail.font_size = 12;
            detail.enabled = enabled;
            put(std::move(detail));
            y += 20;
        }
    };
    if (!description.empty()) {
        note_lines(description, true);
        y += 10;
    }
    float seek = -1;
    for (const auto& section : parts) {
        bool began = false;
        for (const auto& field : section.at("items")) {
            const auto key = sdk::identifier(field.at("key"));
            const auto& ux = field.at("ux");
            if (!sdk::preference_condition(ux, "visibleWhen", draft->values))
                continue;
            if (!began) {
                if (section.contains("title")) {
                    label(dynamic_id++, body, {0, y, width, 25}, title(section), 14);
                    y += 30;
                }
                began = true;
            }
            if (state->invalid_key == key)
                seek = y - 8;
            const auto enabled = draft->available(key);
            auto control = sdk::identifier(ux.at("control"));
            auto name = title(field);
            auto value = draft->values.at(key);
            auto help = localized(ux, "help", lang);
            auto hint = value_hint(field, lang);
            auto unit = localized(ux, "unit", lang);
            float label_width = std::min(173.f, width * .38f);
            float start = control == "toggle" ? width - 55 : label_width;
            float span = width - start;
            const auto id = dynamic_id++;
            auto update = [this, state, draft, key](Json v) {
                if (sdk_preferences != state || !draft->available(key))
                    return;
                try {
                    draft->set(key, std::move(v));
                    state->notice.clear();
                } catch (const std::exception&) {
                    state->notice = tr("sdk.invalid_value");
                }
                rebuild = true;
            };
            Widget caption{dynamic_id++, body, Kind::Label, {0, y, start - 8, 32}, 0, name};
            caption.enabled = enabled;
            caption.tip = help.empty() ? name : help;
            caption.font_size = 13;
            put(std::move(caption));
            if (control == "toggle") {
                glass_toggle(
                    id, body, {start, y, span, 32}, "", value.get<bool>(),
                    [update, on = value.get<bool>()] { update(!on); }, enabled, name);
            } else if (control == "select" || control == "segments") {
                std::vector<std::string> labels;
                auto choices = field.at("choices");
                size_t at = 0;
                for (auto& row : choices) {
                    if (value == row.at("value"))
                        at = labels.size();
                    labels.push_back(title(row));
                }
                auto pick = [update, choices](size_t i) {
                    if (i < choices.size())
                        update(choices.at(i).at("value"));
                };
                if (control == "segments" && span >= labels.size() * 62) {
                    auto part = (span + 4) / labels.size();
                    for (size_t n = 0; n < labels.size(); ++n)
                        button(
                            n ? dynamic_id++ : id, body, {start + part * n, y, part - 4, 32}, labels[n],
                            [pick, n] { pick(n); }, at == n, enabled, name);
                } else
                    dropdown(id, body, {start, y, span, 32}, std::move(labels), at, pick, true, enabled);
            } else if (control == "color") {
                auto color = value.get<std::string>();
                color_button(
                    id, body, {width - 44, y, 44, 32}, unsigned(std::stoul(color.substr(1), nullptr, 16)), false,
                    [update](unsigned rgb) { update(color_text(rgb)); }, enabled);
                label(dynamic_id++, body, {start, y, span - 56, 32}, color, 13, ui::Align::Right);
            } else {
                float suffix = unit.empty() ? 0 : 48;
                if (!unit.empty())
                    label(dynamic_id++, body, {width - 42, y, 42, 32}, unit, 12);
                float x = start, available = span - suffix;
                auto entry = control == "slider" ? dynamic_id++ : id;
                if (control == "slider") {
                    auto lo = field.at("min").get<double>(), hi = field.at("max").get<double>();
                    double step = field.value("step", field.at("type") == "integer" ? 1. : 0.);
                    auto numeric = value.get<double>();
                    auto bar = std::max(35.f, available - 80);
                    slider(
                        id, body, {start, y, bar, 32}, lo, hi, numeric,
                        [this, draft, state, key, entry, id, lo, hi, step,
                         integer = field.at("type") == "integer"](double n) {
                            if (sdk_preferences != state || !draft->available(key))
                                return;
                            if (step)
                                n = std::clamp(lo + std::round((n - lo) / step) * step, lo, hi);
                            Json result = integer ? Json(int64_t(std::llround(n))) : Json(n);
                            draft->set(key, result);
                            auto& s = scene();
                            if (s.contains(entry))
                                s.set_text(entry, text_of(result));
                            if (s.contains(id))
                                s.set_value(id, n);
                            if (s.contains(SettingsPluginNotice))
                                s.set_text(SettingsPluginNotice, state->error(preferences_.language));
                        },
                        enabled);
                    x += bar + 8;
                    available -= bar + 8;
                }
                if (control == "file" || control == "folder") {
                    available -= 39;
                    icon(
                        dynamic_id++, body, {width - 33, y, 33, 32}, Glyph::Folder, name,
                        [this, update, folder = control == "folder"] {
                            if (dialog)
                                return;
                            dialog = true;
                            auto pick = [this, update](std::string path) {
                                dialog = false;
                                if (!path.empty())
                                    update(std::move(path));
                            };
                            if (folder)
                                window->open_folder(std::move(pick));
                            else
                                window->open_file(std::move(pick));
                        },
                        false, enabled);
                }
                auto current = draft->text.contains(key) ? draft->text.at(key) : text_of(value);
                Widget input{entry, body, Kind::TextField, {x, y, std::max(20.f, available), 32}, 0, current};
                input.accessible_name = name;
                input.enabled = enabled;
                input.tip = hint.empty() ? name : hint;
                input.on_event = [this, draft, state, key, enabled, id, entry](auto& tree, Id field,
                                                                               const ui::Event& event) {
                    if (!enabled || sdk_preferences != state || !tree.contains(field))
                        return;
                    if (event.type == ui::Input::Change) {
                        draft->edit(key, tree.get(field).text);
                        state->notice.clear();
                        if (tree.contains(SettingsPluginNotice))
                            tree.set_text(SettingsPluginNotice, state->error(preferences_.language));
                        if (id != entry && !draft->invalid.contains(key) && tree.contains(id))
                            tree.set_value(id, draft->values.at(key).get<double>());
                    }
                    if (event.type == ui::Input::Action)
                        rebuild = true;
                };
                put(std::move(input));
            }
            y += 37;
            auto note = help.empty() ? hint : help;
            if (!note.empty()) {
                note_lines(note, enabled);
                y += 4;
            }
            y += 8;
        }
        if (began)
            y += 8;
    }
    scene().set_vertical_scroll(body, y, seek >= 0 ? seek : state->scroll[state->shown], 36);
    state->invalid_key.clear();
}
}  // namespace retas::studio
#endif
