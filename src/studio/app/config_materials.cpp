#include "config_comparison.hpp"
#include "eraser_options.hpp"
#include "../../io/brush/library_data.hpp"
#include <algorithm>
#include <cstdio>

namespace retas::studio::config {
namespace {
using Area = SettingsArea;
std::string label(std::string_view key) {
    std::string text = "brush." + std::string(key);
    auto found = tr(text);
    if (found != text)
        return found;
    std::string words;
    for (char c : key) {
        if (c >= 'A' && c <= 'Z') {
            words += ' ';
            c += 'a' - 'A';
        }
        words += c;
    }
    return words;
}
std::string value(const Json& v) {
    if (v.is_null())
        return tr("backup.absent");
    if (v.is_boolean())
        return tr(v.get<bool>() ? "dialogs.on" : "dialogs.off");
    if (v.is_string())
        return display_title(v.get_ref<const std::string&>());
    if (v.is_number_float()) {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%.7g", v.get<double>());
        return buf;
    }
    return v.dump();
}
Json options(const brush::Preset& p) {
    return {{"name", p.title}, {"parameters", brush::library_data::parameters(*p.style)}};
}
brush::Preset build(const brush::Preset& base, const Json& fields) {
    auto preset = base;
    preset.title = fields.at("name").get<std::string>();
    if (preset.title.empty())
        throw std::invalid_argument("brush.name_needed");
    preset.style = brush::library_data::with_parameters(*preset.style, fields.at("parameters"));
    return preset;
}
bool same_image(const brush::Image& a, const brush::Image& b) {
    return a == b ||
           (a && b && a->width == b->width && a->height == b->height && a->pixels == b->pixels && a->tones == b->tones);
}
bool same_tips(const brush::Style& a, const brush::Style& b) {
    return a.missing_tip == b.missing_tip && a.tips.empty() == b.tips.empty() &&
           std::ranges::equal(a.tip_list(), b.tip_list(), same_image);
}
bool same_dual(const brush::Style& a, const brush::Style& b) {
    return a.dual == b.dual ||
           (a.dual && b.dual && same_tips(*a.dual, *b.dual) && same_image(a.dual->paper, b.dual->paper) &&
            brush::library_data::parameters(*a.dual) == brush::library_data::parameters(*b.dual));
}
std::string dimensions(const brush::Image& image) {
    if (!image)
        return tr("backup.absent");
    return std::to_string(image->width) + " × " + std::to_string(image->height) + " px";
}
std::string tips(const brush::Style& style) {
    if (style.missing_tip)
        return tr("backup.missing_tip");
    if (style.tips.empty())
        return tr("backup.absent");
    std::string text;
    for (const auto& tip : style.tips) {
        if (!text.empty())
            text += "  ·  ";
        text += dimensions(tip);
    }
    return text;
}
void compare_material(Comparison& comparison, const std::string& section, const std::string& id, const brush::Style& a,
                      const brush::Style& b) {
    auto part = [&](const char* name, auto describe, auto copy) {
        comparison.add({Area::Brush, Kind::Tools, section, tr(name), describe(a), describe(b), true},
                       {[id, copy](Values& dest, const Values& source) {
                            auto* slot = dest.keys.edit_slot(id);
                            auto* from = source.keys.slot(id);
                            if (!slot || !from || !slot->options.ink_style || !from->options.ink_style)
                                throw std::invalid_argument("backup.dependency");
                            auto style = std::make_shared<brush::Style>(*slot->options.ink_style);
                            copy(*style, *from->options.ink_style);
                            slot->options.ink_style = std::move(style);
                        },
                        {},
                        id});
    };
    if (!same_tips(a, b))
        part("backup.tips", tips, [](auto& to, const auto& from) {
            to.tips = from.tips;
            to.parked_tips = from.parked_tips;
            to.missing_tip = from.missing_tip;
        });
    if (!same_image(a.paper, b.paper))
        part(
            "backup.paper", [](auto& s) { return dimensions(s.paper); },
            [](auto& to, auto& from) { to.paper = from.paper; });
    if (!same_dual(a, b))
        part(
            "backup.dual",
            [](auto& s) {
                return s.dual ? tr("brush.size") + " " + value(s.dual->size) + "  ·  " + tips(*s.dual)
                              : tr("backup.absent");
            },
            [](auto& to, auto& from) { to.dual = from.dual; });
}
std::string profile_name(const ICC& bytes, bool proof) {
    if (bytes.empty())
        return tr(proof ? "icc.none" : "icc.srgb");
    return icc_name(bytes);
}
}  // namespace

void check_materials(const InputProfile& keys) {
    auto material = [&](const std::string& id) -> const brush::Style& {
        auto* slot = keys.slot(id);
        if (!slot || !slot->owns_tip() || !slot->options.ink_style)
            throw std::invalid_argument("backup.dependency");
        return *slot->options.ink_style;
    };
    std::optional<std::vector<PaperSource>> papers;
    auto surface = [&](const EraserSurface& e) {
        if (!e.tip.empty() && e.tip != "round" && material(e.tip).tips.empty())
            throw std::invalid_argument("backup.dependency");
        if (!e.paper.empty()) {
            if (!papers)
                papers = paper_sources(keys);
            if (std::ranges::find(*papers, e.paper, &PaperSource::id) == papers->end())
                throw std::invalid_argument("backup.dependency");
        }
    };
    for (const auto& slot : keys.subtools) {
        if (slot.owns_tip() && !slot.options.ink_style)
            throw std::invalid_argument("brush.no_preset");
        if (!slot.material.empty())
            material(slot.material);
        surface(slot.options.process.eraser_surface);
        for (const auto& [_, stored] : slot.stored)
            surface(stored.eraser_surface);
    }
}
void capture_brushes(Values& values) {
    values.brushes.clear();
    for (auto& s : values.keys.subtools) {
        if (!s.owns_tip() || !s.options.ink_style)
            continue;
        values.brushes.insert_or_assign(s.id, options(s.as_preset()));
    }
}
void Comparison::brush_options() {
    for (const auto& [id, data] : left.brushes) {
        auto current = right.brushes.find(id);
        if (current == right.brushes.end()) {
            if (left.complete_groups && left.keys.slot(id) && !right.keys.slot(id))
                continue;  // A new slot includes its complete brush, in a single selectable row.
            add({Area::Brush, Kind::Tools, tr("brush.library"), id, value(data.at("name")), tr("backup.missing"), true,
                 false},
                {});
            continue;
        }
        const auto& other = current->second;
        auto section = tr("brush.library") + " · " + value(other.at("name"));
        if (left.complete_groups) {
            auto* source = left.keys.slot(id);
            auto* dest = right.keys.slot(id);
            if (source && dest && source->options.ink_style && dest->options.ink_style)
                compare_material(*this, section, id, *source->options.ink_style, *dest->options.ink_style);
        }
        if (other == data)
            continue;
        auto field = [&](const Json::json_pointer& path, std::string title) {
            const auto a = data.contains(path) ? data.at(path) : Json(nullptr);
            const auto b = other.contains(path) ? other.at(path) : Json(nullptr);
            if (a == b)
                return;
            add({Area::Brush, Kind::Tools, section, std::move(title), value(a), value(b), true},
                {[id, path](Values& to, const Values& from) {
                     auto& dest = to.brushes.at(id);
                     auto& source = from.brushes.at(id);
                     if (source.contains(path))
                         dest[path] = source.at(path);
                     else {
                         const auto parent = path.parent_pointer();
                         dest.at(parent).erase(path.back());
                     }
                 },
                 {},
                 id});
        };
        field(Json::json_pointer("/name"), tr("brush.name"));
        auto& original = data.at("parameters");
        auto& now = other.at("parameters");
        std::set<std::string> names;
        for (auto* params : {&original, &now})
            for (auto& [key, _] : params->items())
                names.insert(key);
        for (auto& name : names) {
            if (name == "normalized")
                continue;
            auto path = Json::json_pointer("/parameters") / name;
            if (name == "dynamics") {
                for (auto& [channel, _] : now.at(name).items())
                    field(path / channel, label(channel) + " · " + tr("cursor.dynamics"));
            } else
                field(path, label(name));
        }
    }
}
void merge_brushes(Values& values, const Values& previous) {
    // Apply a selected parameter to the chosen material, preserving any
    // unselected parts of the same brush and its dependent tool routes.
    for (const auto& [id, data] : values.brushes) {
        auto* slot = values.keys.slot(id);
        auto* old = previous.keys.slot(id);
        if (!slot || !slot->owns_tip() || !slot->options.ink_style)
            throw std::invalid_argument("backup.dependency");
        auto before = previous.brushes.find(id);
        if (before == previous.brushes.end())
            continue;  // A newly restored slot already has its complete material.
        if (data != before->second || !old || slot->options.ink_style != old->options.ink_style)
            values.keys.add_brush(build(slot->as_preset(), data), values.tools);
    }
}
void store_brushes(App& app, const InputProfile& next, const InputProfile& previous) {
    auto& book = app.brush_book;
    auto entries = book.edited;
    bool changed = false;
    for (const auto& old : previous.subtools) {
        if (!old.owns_tip() || next.slot(old.id))
            continue;
        if (!book.factory.empty() && old.id == book.factory.front().id)
            throw std::invalid_argument("shelf.locked");
        changed |= std::erase_if(entries, [&](const auto& item) { return item.id == old.id; }) != 0;
    }
    for (const auto& item : next.subtools) {
        if (!item.owns_tip() || !item.options.ink_style)
            continue;
        auto* old = previous.slot(item.id);
        if (old && old->title == item.title && old->options.ink_style == item.options.ink_style &&
            old->initial_form() == item.initial_form())
            continue;
        auto preset = item.as_preset();
        auto found = std::ranges::find(entries, item.id, &brush::Preset::id);
        if (found == entries.end())
            entries.push_back(std::move(preset));
        else
            *found = std::move(preset);
        changed = true;
    }
    if (!changed)
        return;
    if (!book.ready || book.protected_file || book.path.empty() || fs::is_symlink(book.path))
        throw std::runtime_error("brush.write_failed");
    if (book.saving.valid())
        book.saving.get();
    brush::save_library(book.path, entries);
    book.edited = std::move(entries);
    book.dirty = false;
}

void Comparison::project_options(App& app) {
    auto toggle = [](bool value) { return tr(value ? "dialogs.on" : "dialogs.off"); };
    if (left.timeline && right.timeline) {
        const auto& before = *left.timeline;
        const auto& current = *right.timeline;
        auto option = [&](const char* name, auto field, auto display) {
            if (before.*field == current.*field)
                return;
            add({Area::Timeline, Kind::Environment, area_title(Area::Timeline), tr(name), display(before.*field),
                 display(current.*field), true},
                {[field](Values& to, const Values& from) { (*to.timeline).*field = (*from.timeline).*field; }});
        };
        auto color = [](unsigned n) {
            char text[16];
            std::snprintf(text, sizeof(text), "#%06X", n & 0xffffff);
            return std::string(text);
        };
        option("timeline.number_every_frame", &App::TimingView::all_ticks, toggle);
        option("timeline.vertical_slider_on_left", &App::TimingView::slider_left, toggle);
        option("timeline.visible", &App::TimingView::visible, toggle);
        option("timeline.span", &App::TimingView::span,
               [](auto n) { return n ? std::to_string(n) : tr("dialogs.off"); });
        if (before.project == current.project) {
            option("timeline.tint_onion_skins", &App::TimingView::tint, toggle);
            option("timeline.use_current_color_for_previous", &App::TimingView::earlier, color);
            option("timeline.use_current_color_for_next", &App::TimingView::later, color);
        }
    }
    for (auto& [serial, a] : left.playback) {
        auto* owner = app.session(serial);
        if (!owner || !right.playback.contains(serial))
            continue;
        auto& b = right.playback.at(serial);
        const auto section = area_title(Area::Motion) + " · " + app.project_label(*owner);
        auto field = [&](const char* name, auto member, auto describe) {
            if (a.*member == b.*member)
                return;
            add({Area::Motion, Kind::Environment, section, tr(name), describe(a.*member), describe(b.*member), true},
                {[serial, member](Values& to, const Values& from) {
                    to.playback.at(serial).*member = from.playback.at(serial).*member;
                }});
        };
        field("motion.loop", &PlaybackSettings::loop, toggle);
        field("timeline.visible", &PlaybackSettings::visible, toggle);
        auto range = [](const PlaybackSettings& p) {
            return std::to_string(p.first + 1) + " – " + std::to_string(p.last + 1);
        };
        if (a.first != b.first || a.last != b.last)
            add({Area::Motion, Kind::Environment, section, tr("motion.playback_range"), range(a), range(b), true},
                {[serial](Values& to, const Values& from) {
                    to.playback.at(serial).first = from.playback.at(serial).first;
                    to.playback.at(serial).last = from.playback.at(serial).last;
                }});
        auto mode = [](const PlaybackSettings& p) {
            if (p.mode != MotionSelection::Mode::Custom)
                return tr(
                    std::array{"xsheet.on_canvas", "motion.keys", "motion.inbetweens", "motion.both", "motion.solo"}.at(
                        unsigned(p.mode)));
            std::string text;
            for (auto [bank, index] : p.custom)
                text += tr(bank == ScoreBank::Primary ? "motion.key" : "motion.inbetween") + std::to_string(index + 1) +
                        "  ";
            return text;
        };
        if (a.mode != b.mode || a.custom != b.custom)
            add({Area::Motion, Kind::Environment, section, tr("timeline.playback_range_tracks"), mode(a), mode(b),
                 true},
                {[serial](Values& to, const Values& from) {
                    to.playback.at(serial).mode = from.playback.at(serial).mode;
                    to.playback.at(serial).custom = from.playback.at(serial).custom;
                }});
    }
    for (auto& [serial, a] : left.colors) {
        auto* owner = app.session(serial);
        if (!owner || !right.colors.contains(serial))
            continue;
        auto& b = right.colors.at(serial);
        const auto section = tr("icc.settings") + " · " + app.project_label(*owner);
        auto field = [&](std::string_view title, auto member, auto describe) {
            if (a.*member == b.*member)
                return;
            add({Area::Color, Kind::Environment, section, tr(title), describe(a.*member), describe(b.*member), true},
                {[serial, member](Values& to, const Values& from) {
                    to.colors.at(serial).*member = from.colors.at(serial).*member;
                }});
        };
        field("icc.working", &ColorProfile::working, [](auto& bytes) { return profile_name(bytes, false); });
        field("icc.proof", &ColorProfile::proof, [](auto& bytes) { return profile_name(bytes, true); });
        field("icc.render", &ColorProfile::intent, [](auto intent) {
            return tr(
                std::array{"icc.relative", "icc.perceptual", "icc.saturation", "icc.absolute"}.at(unsigned(intent)));
        });
        field("icc.bpc", &ColorProfile::compensate_black, toggle);
        field("icc.preview", &ColorProfile::preview, toggle);
    }
    if (left.plate != right.plate) {
        const auto title = [&app](std::optional<DrawingId> image) {
            if (image && *image) {
                const auto& list = app.project.drawings();
                auto row = std::ranges::find(list, *image, &Drawing::id);
                if (row != list.end())
                    return row->name;
            }
            return tr("pager.bg_auto");
        };
        add({Area::Pager, Kind::Environment, tr("pager.settings"), tr("pager.bg"), title(left.plate),
             title(right.plate), true},
            {[](Values& to, const Values& from) { to.plate = from.plate; }});
    }
}
void store_colors(App& app, const Values& live, const Values& disk, const Values& saved) {
    for (const auto& [serial, value] : live.colors) {
        validate_profile(value);
        validate_profile(disk.colors.at(serial));
    }
    for (const auto& [serial, value] : live.colors) {
        auto* state = app.session(serial);
        if (!state)
            continue;
        const auto& prior = disk.colors.at(serial);
        if (prior != saved.colors.at(serial))
            state->save_color_settings(prior);
        if (state == &app)
            app.apply_color_profile(value);
        else
            state->profile = value;
        if (value == prior)
            state->temporary_color.reset();
        else
            state->temporary_color = prior;
    }
}
}  // namespace retas::studio::config
