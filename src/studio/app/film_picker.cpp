#include "app.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using ui::Align;
using ui::Id;
using ui::Kind;
using ui::Rect;
using ui::Widget;
constexpr std::array<std::optional<ScoreBank>, 3> groups{ScoreBank::Primary, ScoreBank::Derived, std::nullopt};
constexpr std::array group_titles{"inspector.key_animation", "inspector.inbetween", "cut.other_film"};

std::string count_text(std::pair<std::size_t, std::size_t> counts) {
    return std::to_string(counts.first) + tr("cut.tracks_count") + "  ·  " + std::to_string(counts.second) +
           tr("previews.drawings");
}
}  // namespace

void FilmPicker::collect(const Project& project) {
    counts.clear();
    for (const auto& d : project.drawings()) {
        if (d.pinned)
            continue;
        const auto slot = std::ranges::find(groups, d.bank) - groups.begin();
        ++counts[d.track][slot];
    }
}

std::pair<std::size_t, std::size_t> FilmPicker::totals(const FilmSelection* filter) const {
    std::size_t tracks = 0, drawings = 0;
    for (const auto& [name, sizes] : counts)
        for (std::size_t i = 0; i < groups.size(); ++i) {
            if (!sizes[i] || (filter && !filter->contains({groups[i], name})))
                continue;
            ++tracks;
            drawings += sizes[i];
        }
    return {tracks, drawings};
}

void App::film_filter(Id parent, Rect row) {
    auto& films = cut.films;
    const auto* filter = films.selection ? &*films.selection : nullptr;
    const auto counts = films.totals(filter);
    const float action = std::min(141.f, row.w * .34f);
    const float reset = filter ? 39 : 0;
    label(24822, parent, {row.x, row.y, row.w - action - reset - 5, row.h},
          tr(filter ? "cut.selected" : "cut.all_film") + "   " + count_text(counts), 13);
    if (filter)
        icon(24823, parent, {row.x + row.w - action - reset, row.y, 34, row.h}, Glyph::Reset, tr("cut.all_film"),
             [this] {
                 cut.films.selection.reset();
                 rebuild = true;
             });
    button(
        24824, parent, {row.x + row.w - action, row.y, action, row.h}, tr("cut.choose_tracks"),
        [this] {
            auto& f = cut.films;
            f.draft.clear();
            if (f.selection)
                f.draft = *f.selection;
            else
                for (const auto& [name, sizes] : f.counts)
                    for (std::size_t n = 0; n < groups.size(); ++n)
                        if (sizes[n])
                            f.draft.insert({groups[n], name});
            f.open = true;
            rebuild = true;
        },
        bool(filter), !films.counts.empty(), tr("cut.selected_help"));
}

void App::film_picker(Rect viewport) {
    auto& films = cut.films;
    const float width = std::min(608.f, viewport.w - 22);
    const float height = std::min({viewport.h - 22, 584.f, 212.f + 44.f * films.counts.size()});
    const auto close = [this] {
        cut.films.open = false;
        cut.films.draft.clear();
        rebuild = true;
    };
    Widget panel{Dlg, 0, Kind::Modal, {(viewport.w - width) / 2, (viewport.h - height) / 2, width, height}, 50};
    panel.radius = 18;
    panel.translucent = preferences_.placement != GlassPlacement::Off;
    panel.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(std::move(panel));
    label(24831, Dlg, {18, 10, width - 72, 33}, tr("cut.choose_tracks"), 18);
    icon(24832, Dlg, {width - 47, 8, 34, 34}, Glyph::Close, tr("dialogs.cancel"), close);
    label(24833, Dlg, {18, 44, width - 32, 22}, tr("cut.selected_help"), 12);
    const float third = (width - 48) / 3;
    button(24834, Dlg, {16, 74, third, 33}, tr("cut.all_film"), [this] {
        for (const auto& [name, sizes] : cut.films.counts)
            for (std::size_t n = 0; n < groups.size(); ++n)
                if (sizes[n])
                    cut.films.draft.insert({groups[n], name});
        rebuild = true;
    });
    button(
        24835, Dlg, {24 + third, 74, third, 33}, tr("cut.current_film"),
        [this] {
            const auto& d = project.active();
            cut.films.draft = {{d.bank, d.track}};
            rebuild = true;
        },
        false, project.active_id() && !project.active().pinned);
    button(24836, Dlg, {32 + 2 * third, 74, third, 33}, tr("cut.clear_film"), [this] {
        cut.films.draft.clear();
        rebuild = true;
    });
    const bool other = std::ranges::any_of(films.counts, [](const auto& pair) { return pair.second[2] != 0; });
    const auto cols = other ? 3u : 2u;
    const float space = width - 50, name_width = std::max(90.f, space * .25f);
    const float step = (space - name_width) / (cols + 1);
    constexpr Id body = 24837;
    label(24838, Dlg, {21, 113, name_width - 5, 28}, tr("cut.film_name"), 12);
    for (unsigned n = 0; n < cols; ++n)
        label(24840 + n, Dlg, {16 + name_width + n * step, 113, step - 6, 28}, tr(group_titles[n]), 12, Align::Center);
    label(24843, Dlg, {16 + name_width + cols * step, 113, step - 6, 28}, tr("cut.pair_title"), 12, Align::Center);
    put({body, Dlg, Kind::Group, {16, 145, width - 32, height - 206}});
    float y = 0;
    Id id = 27000;
    for (const auto& [name, sizes] : films.counts) {
        Widget title{id, body, Kind::Label, {5, y, name_width - 9, 38}, 0, name};
        title.tip = name;
        put(std::move(title));
        for (unsigned n = 0; n < cols; ++n) {
            Rect box{name_width + n * step, y, step - 6, 37};
            if (!sizes[n]) {
                label(id + 1 + n, body, box, "—", 13, Align::Center);
                continue;
            }
            const FilmTrack key{groups[n], name};
            auto text = std::to_string(sizes[n]) + tr("previews.drawings");
            const auto selected = films.draft.contains(key);
            Widget pick{id + 1 + n, body, Kind::Button, box, 0, (selected ? "✓  " : "") + text};
            pick.accessible_name = pick.tip = name + " · " + tr(group_titles[n]) + " · " + text;
            pick.selected = selected;
            pick.on_event = [this, key](auto&, Id, const ui::Event& e) {
                if (e.type != ui::Input::Action)
                    return;
                auto& chosen = cut.films.draft;
                if (!chosen.erase(key))
                    chosen.insert(key);
                rebuild = true;
            };
            put(std::move(pick));
        }
        const FilmTrack key{ScoreBank::Primary, name}, inbetween{ScoreBank::Derived, name};
        const bool both = films.draft.contains(key) && films.draft.contains(inbetween);
        button(
            id + 4, body, {name_width + cols * step, y, step - 6, 37}, tr(both ? "cut.unpair" : "cut.pair"),
            [this, key, inbetween, both] {
                auto& chosen = cut.films.draft;
                if (both) {
                    chosen.erase(key);
                    chosen.erase(inbetween);
                } else {
                    chosen.insert(key);
                    chosen.insert(inbetween);
                }
                rebuild = true;
            },
            false, sizes[0] && sizes[1], name + " · " + tr("cut.pair_title"));
        y += 44;
        id += 5;
    }
    scene().set_vertical_scroll(body, y, films.scroll, 44);
    const auto total = films.totals(&films.draft);
    label(24844, Dlg, {18, height - 50, width - 244, 36}, total.second ? count_text(total) : tr("cut.select_one"), 13);
    button(24845, Dlg, {width - 222, height - 50, 94, 36}, tr("dialogs.cancel"), close);
    button(
        24846, Dlg, {width - 120, height - 50, 103, 36}, tr("dialogs.done"),
        [this, close] {
            auto& f = cut.films;
            if (f.draft.size() == f.totals(nullptr).first)
                f.selection.reset();
            else
                f.selection = std::move(f.draft);
            close();
        },
        true, total.second != 0);
}
}  // namespace retas::studio
