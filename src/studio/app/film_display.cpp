#include "app.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <charconv>

namespace retas::studio {
namespace {
std::string number(std::string text) {
    auto first = text.find_first_of("0123456789");
    if (first == text.npos)
        return {};
    text.erase(0, first);
    const auto last = text.find_last_of("0123456789");
    if (last + 1 < text.size())
        text.resize(last + 1);
    auto zero = text.find_first_not_of('0');
    if (zero == text.npos)
        return "0";
    return text.substr(zero - (text[zero] == '.' && zero > 0));
}
// An unregistered paint-over can be offered only when the authored track
// and original number match. Physical folders sometimes contain other rows.
bool matches_original(const Drawing& item, const Drawing& original) {
    auto stem = ascii_lower(utf8(path_of(item.name).stem()));
    auto first = stem.find_first_of("0123456789");
    if (first == stem.npos)
        return false;
    auto prefix = first ? stem.substr(0, first) : ascii_lower(item.track);
    while (!prefix.empty() && (prefix.back() == '_' || prefix.back() == '-'))
        prefix.pop_back();
    return prefix == ascii_lower(original.track) && number(stem) == number(original.number);
}
}  // namespace
unsigned stage_color(FilmStage stage) {
    switch (stage) {
    case FilmStage::Supervisor:
        return 0xffd95d;
    case FilmStage::Chief:
        return 0x78dca1;
    case FilmStage::Direction:
        return 0x74b9ff;
    case FilmStage::Cover:
        return 0xf095bc;
    case FilmStage::Layout:
        return 0xe9b2fc;
    case FilmStage::Key:
        return 0xe2e9f7;
    default:
        return 0xb5c7e0;
    }
}
std::vector<FilmOption> App::stage_choices(std::size_t t, std::size_t f) const {
    using enum FilmStage;
    std::vector<FilmOption> result;
    if (!project.sheet())
        return result;
    const auto& data = project.sheet()->data();
    if (t >= data.derived_layers.size() || f >= data.derived_layers[t].cells.size())
        return result;
    const auto owner = project.resolve(ScoreBank::Derived, t, f);
    if (!owner)
        return result;
    auto key = t < data.primary_layers.size() ? project.resolve(ScoreBank::Primary, t, f) : std::nullopt;
    if (!key && project.production())
        key = project.original_at(t, f).id;
    auto add = [&](FilmStage role, DrawingId id, std::string version = {}, bool main = false) {
        if (!id || std::ranges::any_of(result, [&](const auto& v) {
                return v.stage == role && v.image == id && (version.empty() || version == v.version);
            }))
            return;
        result.push_back({role, id, std::move(version), main});
    };
    for (auto target : {*owner, key.value_or(0)})
        if (target)
            for (const auto& binding : project.film_versions())
                if (binding.owner == target)
                    add(binding.stage, binding.image, binding.id, binding.primary);
    for (const auto& [role, image] : project.related_films(*owner, f))
        add(role, image);
    if (key)
        add(project.track_stage(project.drawing(*key)).value_or(Key), *key);
    std::optional<DrawingId> layout;
    for (const auto& d : project.drawings()) {
        if (d.pinned || d.id == owner || d.id == key)
            continue;
        const auto role = project.track_stage(d).value_or(film_stage(d, preferences_.liquid));
        if (role == Layout) {
            if (!layout)
                layout = d.id;
            else
                layout = 0;
        } else if ((role == Supervisor || role == Chief || role == Direction) && key &&
                   matches_original(d, project.drawing(*key)))
            add(role, d.id);
    }
    if (layout && *layout)
        add(Layout, *layout);
    add(project.track_stage(project.drawing(*owner)).value_or(Animation), *owner);
    std::stable_sort(result.begin(), result.end(), [&](const FilmOption& a, const FilmOption& b) {
        if (a.stage != b.stage)
            return a.stage < b.stage;
        if (a.image == *owner || b.image == *owner)
            return a.image == *owner && b.image != *owner;
        return a.main && !b.main;
    });
    return result;
}
void App::toggle_single_stage() {
    auto& on = preferences_.liquid.single_stage;
    on = !on;
    if (!opts.settings.empty() && !settings_error)
        preferences_.save(opts.settings);
    message(tr(on ? "versions.singleOn" : "versions.singleOff"));
    panels.changed = rebuild = true;
}
void App::switch_display(std::size_t row, std::size_t f, const FilmOption& option) {
    if (motion || gesture || helper_drag || dragging || opening.valid() || !project.sheet())
        return;
    const auto& rows = project.sheet()->data().derived_layers;
    if (row >= rows.size() || f >= rows[row].cells.size())
        return;
    const auto base = project.resolve(ScoreBank::Derived, row, f);
    if (!base)
        return;
    if (project.display_as(row, f, option.stage, option.image, option.version)) {
        clear_exposures();
        composition.clear();
        preloaded_at.reset();
    }
    bank = ScoreBank::Derived;
    track = row;
    timeline_selection = {{row, f}};
    timeline_anchor = TimelineCell{row, f};
    seek(f);
    rebuild = true;
}
void App::display_menu(ui::Id control, ui::Point at, std::size_t row, std::size_t f) {
    if (bank != ScoreBank::Derived || motion || !project.sheet())
        return;
    if (row >= project.sheet()->data().derived_layers.size())
        return;
    auto choices = stage_choices(row, f);
    if (choices.empty()) {
        message(tr("pager.noExposure"));
        return;
    }
    const auto owner = project.resolve(bank, row, f).value();
    const auto* current = project.display_at(bank, row, f);
    std::vector<ui::MenuItem> menu;
    for (std::size_t i = 0; i < choices.size(); ++i) {
        const auto& item = choices[i];
        const auto& source = project.drawing(item.image);
        auto title = stage_title(item.stage) + "  ·  " + source.name;
        if (item.main)
            title += "  ★";
        if (auto* v = project.film_version(item.version); v && !v->name.empty())
            title += "  ·  " + v->name;
        bool selected =
            current ? current->image == item.image && current->stage == item.stage && current->version == item.version
                    : owner == item.image;
        menu.push_back({title, std::to_string(i), {}, true, selected});
    }
    menu.push_back({tr("versions.title"), "versions"});
    menu.push_back({tr("versions.single"), "single", {}, true, preferences_.liquid.single_stage});
    menu.push_back({tr("versions.clearAll"), "clear"});
    scene().context_menu(
        control, at, std::move(menu),
        [this, row, f, serial = project_serial, owner, choices = std::move(choices)](std::string_view command) {
            if (serial != project_serial || !project.sheet() || motion || gesture || helper_drag ||
                bank != ScoreBank::Derived || row >= project.sheet()->data().derived_layers.size() ||
                f >= project.sheet()->data().derived_layers[row].cells.size() || project.resolve(bank, row, f) != owner)
                return;
            if (command == "versions") {
                track = row;
                seek(f);
                show_versions(owner);
            } else if (command == "single")
                toggle_single_stage();
            else if (command == "clear") {
                if (project.clear_displays()) {
                    clear_exposures();
                    composition.clear();
                    preloaded_at.reset();
                    if (!unbound)
                        seek(frame);
                    rebuild = true;
                }
            } else {
                std::size_t index{};
                auto [end, ec] = std::from_chars(command.data(), command.data() + command.size(), index);
                if (ec == std::errc{} && end == command.data() + command.size() && index < choices.size())
                    switch_display(row, f, choices[index]);
            }
        });
}
}  // namespace retas::studio
