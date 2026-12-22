#include "app.hpp"
#include <algorithm>
#include <charconv>
#include <cstdio>

namespace retas::studio {
namespace {
using ui::Align;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
Pixel ink(unsigned c) {
    return Pixel::rgba8(c >> 16, (c >> 8) & 255, c & 255);
}
std::string code(Pixel p) {
    char text[12];
    std::snprintf(text, sizeof(text), "#%02X%02X%02X%02X", p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8);
    std::string s = text;
    if (p.a == 65535)
        s.resize(7);
    return s;
}
Pixel parse(std::string_view s) {
    if (s.starts_with("#"))
        s.remove_prefix(1);
    unsigned n;
    auto [last, err] = std::from_chars(s.data(), s.data() + s.size(), n, 16);
    if ((s.size() != 6 && s.size() != 8) || err != std::errc{} || last != s.data() + s.size())
        throw std::invalid_argument("replace.invalid");
    if (s.size() == 6)
        return ink(n);
    return Pixel::rgba8(n >> 24, (n >> 16) & 255, (n >> 8) & 255, n & 255);
}
void sync(App::Replacement& data) {
    auto& rule = data.rules.at(data.rule);
    if (code(rule.source) != data.source)
        rule.source = parse(data.source);
    if (code(rule.destination) != data.destination)
        rule.destination = parse(data.destination);
}
void validate(const ColorReplaceRules& rules) {
    std::set<Pixel> seen;
    for (auto& r : rules)
        if (r.done) {
            if (r.source == r.destination || !seen.insert(r.source).second)
                throw std::invalid_argument("replace.duplicate");
        }
    if (seen.empty())
        throw std::invalid_argument("replace.no_rules");
}
}  // namespace
void App::open_replace() {
    if (gesture || motion || !project.active_id() || opening.valid())
        return;
    close_popup_panel();
    auto& d = replacement.emplace(Replacement{});
    d.rules.push_back({ink(ink_colors[ink_index]), ink(ink_colors[1 - ink_index]), 1});
    replace_select(0);
}
void App::replace_select(std::size_t index) {
    auto& d = *replacement;
    d.rule = index;
    auto& rule = d.rules.at(index);
    d.source = code(rule.source);
    d.destination = code(rule.destination);
    d.preview.reset();
    d.notice.clear();
    rebuild = true;
}
void App::replace_file(bool save) {
    if (dialog || !replacement || replacement->job.valid())
        return;
    auto& e = *replacement;
    if (save) {
        try {
            sync(e);
            validate(e.rules);
        } catch (const std::exception& ex) {
            e.notice = tr(ex.what());
            rebuild = true;
            return;
        }
    }
    dialog = true;
    auto callback = [this, save](std::string path) {
        dialog = false;
        if (!replacement || path.empty())
            return;
        auto& e = *replacement;
        try {
            if (save) {
                auto file = path_of(path);
                if (file.extension().empty())
                    file += ".src";
                write_file_atomic(file, encode_color_replace_src(e.rules));
                e.notice = tr("replace.saved");
            } else {
                auto rules = decode_color_replace(read_file(path_of(path)));
                if (rules.empty())
                    throw std::invalid_argument("replace.no_rules");
                e.rules = std::move(rules);
                auto it = std::ranges::find_if(e.rules, [](auto& r) { return r.done; });
                replace_select(it == e.rules.end() ? 0 : std::size_t(it - e.rules.begin()));
            }
        } catch (const std::exception& ex) {
            e.notice = tr(ex.what());
        }
        rebuild = true;
    };
    if (save)
        window->save_file("STAR.src", std::move(callback));
    else
        window->open_file(std::move(callback));
}
void App::replace_preview() {
    auto& d = *replacement;
    if (d.job.valid() || !project.active_id())
        return;
    d.preview.reset();
    d.drawings.clear();
    try {
        sync(d);
        validate(d.rules);
        auto ids = chosen_range(d.selected ? 1u : 0u);
        std::vector<std::shared_ptr<Document>> targets;
        for (auto id : ids) {
            auto& drawing = project.drawing(id);
            if (drawing.reference_only || drawing.pinned)
                throw std::runtime_error("replace.read_only");
            d.drawings.push_back(id);
            targets.push_back(drawing.document);
        }
        if (targets.empty())
            throw std::invalid_argument("replace.select");
        d.cancel = std::stop_source{};
        auto transaction = std::make_unique<ColorReplaceTransaction>(targets, d.rules, tr("reference.replace"));
        d.job = std::async(std::launch::async, [task = std::move(transaction), stop = d.cancel.get_token()]() mutable {
            task->execute(stop);
            return std::move(task);
        });
        d.notice = tr("replace.searching");
    } catch (const std::exception& e) {
        d.notice = tr(e.what());
    }
    rebuild = true;
}
void App::poll_replace() {
    if (!replacement)
        return;
    auto& d = *replacement;
    if (!d.job.valid() || d.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        d.preview = d.job.get();
        std::uint64_t pixels = 0, metadata = 0, files = 0;
        for (auto& r : d.preview->results()) {
            files += r.modified();
            pixels += r.changed_pixels;
            metadata += r.metadata_records_changed;
        }
        d.notice = std::to_string(files) + " / " + std::to_string(d.drawings.size()) + " " + tr("replace.drawings") +
                   "   ·   " + std::to_string(pixels) + " px   ·   " + std::to_string(metadata) + " " +
                   tr("replace.records");
        if (!files)
            d.preview.reset();
    } catch (const std::exception& e) {
        d.notice = tr(e.what());
    }
    if (d.canceled)
        replacement.reset();
    rebuild = true;
}
void App::publish_replacement() {
    auto& d = *replacement;
    if (!d.preview || d.job.valid())
        return;
    try {
        d.preview->publish();
        for (auto id : d.drawings) {
            if (frames)
                frames->observe(project.key(id));
            prepared.erase(id);
            cache.erase(id);
            request(id, id == project.active_id(), id != project.active_id());
        }
        message(d.notice);
        replacement.reset();
        composition.clear();
        clear_exposures();
        refresh();
    } catch (const std::exception& e) {
        d.notice = tr(e.what());
        d.preview.reset();
        rebuild = true;
    }
}
void App::replace_dialog(Box screen) {
    auto& e = *replacement;
    auto close = [this] {
        if (replacement && replacement->job.valid()) {
            replacement->cancel.request_stop();
            replacement->canceled = true;
        } else
            replacement.reset();
        rebuild = true;
    };
    const bool ready = !e.job.valid();
    float w = std::min(560.f, screen.w - 28), h = std::min(455.f, screen.h - 24), half = (w - 48) / 2;
    Widget panel{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, (screen.h - h) / 2, w, h}, 39};
    panel.translucent = preferences_.placement != GlassPlacement::Off;
    panel.on_event = [close](auto&, Id, const auto& event) {
        if (event.type == ui::Input::Dismiss)
            close();
    };
    put(panel);
    label(20840, Dlg, {18, 10, w - 56, 32}, tr("reference.replace"), 17);
    icon(20841, Dlg, {w - 47, 10, 31, 31}, Glyph::Close, tr("dialogs.cancel"), close);
    auto reset = [this] {
        auto& e = *replacement;
        e.notice.clear();
        e.preview.reset();
        rebuild = true;
    };
    auto guarded = [this](std::function<void()> fn) {
        try {
            sync(*replacement);
            fn();
        } catch (const std::exception& e) {
            replacement->notice = tr(e.what());
            rebuild = true;
        }
    };
    Widget body{20842, Dlg, Kind::Group, {0, 47, w, h - 112}};
    body.enabled = ready;
    put(body);
    button(
        20843, 20842, {18, 5, half, 32}, tr("replace.active"),
        [this, reset] {
            replacement->selected = false;
            reset();
        },
        !e.selected);
    button(
        20844, 20842, {w / 2 + 6, 5, half, 32}, tr("replace.selected"),
        [this, reset] {
            replacement->selected = true;
            reset();
        },
        e.selected);
    std::vector<std::string> items;
    for (auto& r : e.rules)
        items.push_back(std::string(r.done ? "✓  " : "–  ") + code(r.source) + " → " + code(r.destination));
    dropdown(20845, 20842, {18, 49, w - 156, 30}, items, e.rule,
             [this, guarded](auto n) { guarded([this, n] { replace_select(n); }); });
    icon(
        20846, 20842, {w - 131, 49, 32, 30}, Glyph::Check, tr("replace.enable"),
        [this, guarded] {
            guarded([this] {
                auto& d = *replacement;
                auto& r = d.rules.at(d.rule);
                r.done = !r.done;
                replace_select(d.rule);
            });
        },
        bool(e.rules[e.rule].done));
    icon(20847, 20842, {w - 94, 49, 32, 30}, Glyph::Add, tr("replace.more"), [this, guarded] {
        guarded([this] {
            auto& rules = replacement->rules;
            rules.push_back({ink(ink_colors[ink_index]), ink(ink_colors[1 - ink_index]), 1});
            replace_select(rules.size() - 1);
        });
    });
    icon(
        20848, 20842, {w - 56, 49, 32, 30}, Glyph::Remove, tr("replace.less"),
        [this] {
            auto& d = *replacement;
            d.rules.erase(d.rules.begin() + d.rule);
            replace_select(std::min(d.rule, d.rules.size() - 1));
        },
        false, e.rules.size() > 1);
    for (unsigned i = 0; i < 2; ++i) {
        auto id = 20850 + 5 * i;
        float x = i ? w / 2 + 6 : 18;
        label(id, 20842, {x, 91, half, 21}, tr(i ? "replace.to" : "replace.from"), 12);
        auto& text = i ? e.destination : e.source;
        Widget edit{id + 1, 20842, Kind::TextField, {x, 116, half - 44, 32}, 0, text};
        edit.on_event = [this, i, id](auto& s, Id field, const auto& event) {
            if (event.type == ui::Input::Change) {
                auto& d = *replacement;
                (i ? d.destination : d.source) = s.get(field).text;
                d.preview.reset();
                d.notice.clear();
                s.set_enabled(20868, false);
                s.set_text(20863, "");
                s.invalidate(id + 2);
            }
        };
        put(edit);
        Widget preview{id + 2, 20842, Kind::Button, {x + half - 37, 116, 37, 32}};
        preview.paint = [this, i](auto& p, Box r) {
            if (!replacement)
                return;
            try {
                auto c = parse(i ? replacement->destination : replacement->source);
                p.box(r, ui::Color::rgb((c.r >> 8) << 16 | (c.g >> 8) << 8 | (c.b >> 8), c.a / 65535.f), 6,
                      ui::palette(scene().theme()).edge, 1, 1);
            } catch (...) {
                p.text(r, "?", ui::palette(scene().theme()).ink, 15, Align::Center);
            }
        };
        preview.tip = preview.accessible_name = tr("picker.choose");
        preview.on_event = [this, i, reset](auto&, Id, const auto& ev) {
            if (!replacement || ev.type != ui::Input::Action)
                return;
            Pixel prior = ink(ink_colors[ink_index]);
            try {
                prior = parse(i ? replacement->destination : replacement->source);
            } catch (const std::exception&) {
            }
            choose_color((prior.r >> 8) << 16 | (prior.g >> 8) << 8 | (prior.b >> 8), true,
                         [this, i, prior, reset](unsigned color) {
                             if (!replacement)
                                 return;
                             auto result = ink(color);
                             result.a = prior.a;
                             (i ? replacement->destination : replacement->source) = code(result);
                             reset();
                         });
        };
        put(preview);
        auto assign = [this, i, reset](unsigned rgb) {
            auto& d = *replacement;
            (i ? d.destination : d.source) = code(ink(rgb));
            reset();
        };
        button(id + 3, 20842, {x, 156, half, 28}, tr("layers.use_ink"),
               [this, assign] { assign(ink_colors[ink_index]); });
        auto colors = recent_colors;
        for (auto c : preferences_.liquid.favorites)
            if (std::ranges::find(colors, c) == colors.end())
                colors.push_back(c);
        if (!colors.empty()) {
            float side = 24;
            for (std::size_t k = 0; k < colors.size() && side * (k + 1) <= half; ++k) {
                Widget swatch{dynamic_id++, 20842, Kind::Button, {x + side * k, 191, side - 2, 23}};
                swatch.plain = true;
                swatch.tip = code(ink(colors[k]));
                swatch.paint = [color = colors[k]](auto& p, Box r) {
                    p.box(r.inset(1), ui::Color::rgb(color), 4, ui::Color::rgb(0x888888), 1, 1);
                };
                swatch.on_event = [assign, color = colors[k]](auto&, Id, const auto& input) {
                    if (input.type == ui::Input::Action)
                        assign(color);
                };
                put(swatch);
            }
        }
    }
    label(20860, 20842, {18, 219, w - 39, 23}, tr("replace.exact"), 11);
    button(20861, 20842, {18, 248, half, 29}, tr("replace.open"), [this] { replace_file(false); });
    button(20862, 20842, {w / 2 + 6, 248, half, 29}, tr("replace.save"), [this] { replace_file(true); });
    label(20863, Dlg, {18, h - 91, w - 36, 28}, e.notice.empty() ? tr("replace.preview_hint") : e.notice, 12);
    scene().set_bounds(20842, {0, 47, w, h - 141});
    scene().set_vertical_scroll(20842, 282, 0);
    button(20866, Dlg, {18, h - 52, 98, 34}, tr("dialogs.cancel"), close);
    button(20867, Dlg, {w - 256, h - 52, 106, 34}, tr("replace.find"), [this] { replace_preview(); }, false, ready);
    button(
        20868, Dlg, {w - 141, h - 52, 122, 34}, tr("replace.apply"), [this] { publish_replacement(); }, true,
        ready && bool(e.preview));
}
}  // namespace retas::studio
