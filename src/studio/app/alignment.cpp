#include "app.hpp"
#include "plane_pick.hpp"
#include <algorithm>
#include <charconv>
#include <numbers>
#include <cmath>
#include <numeric>

namespace retas::studio {
namespace {
using P = ui::Point;
using Box = ui::Rect;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
bool fraction(std::string_view text, unsigned& numerator, unsigned& denominator) {
    if (text.size() > 48)
        return false;
    auto split = text.find('/');
    if (split == text.npos)
        return false;
    auto number = [](std::string_view part, unsigned& value) {
        while (!part.empty() && part.front() == ' ')
            part.remove_prefix(1);
        while (!part.empty() && part.back() == ' ')
            part.remove_suffix(1);
        if (part.empty())
            return false;
        auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), value);
        return error == std::errc{} && end == part.data() + part.size();
    };
    return number(text.substr(0, split), numerator) && number(text.substr(split + 1), denominator) && denominator &&
           denominator <= 10000 && numerator <= denominator;
}
double ratio(const App::Alignment& a) {
    unsigned n{}, d{};
    if (!fraction(a.numerator + "/" + a.denominator, n, d))
        throw std::invalid_argument(tr("align.invalidRatio"));
    return double(n) / d;
}
struct View {
    Box rect;
    double scale{};
    ui::Affine transform(const ReferencePose& pose) const {
        return {{float(scale * pose.a), float(scale * pose.b)},
                {float(-scale * pose.b), float(scale * pose.a)},
                {float(rect.x + scale * pose.x), float(rect.y + scale * pose.y)}};
    }
};
View view(const App& app, Box r) {
    auto& a = *app.alignment;
    auto& start = app.project.drawing(a.refs[0].drawing).document->data.base;
    auto& end = app.project.drawing(a.refs[1].drawing).document->data.base;
    const auto w = std::max(start.width(), end.width()), h = std::max(start.height(), end.height());
    auto scale = std::min(r.w / w, r.h / h) * a.zoom;
    return {{r.x + (r.w - scale * w) * .5f + a.pan.x, r.y + (r.h - scale * h) * .5f + a.pan.y, w * scale, h * scale},
            scale};
}
}  // namespace
std::optional<std::string> InbetweenRatios::canonical(std::string_view value) {
    unsigned n{}, d{};
    if (!fraction(value, n, d))
        return {};
    const auto common = std::gcd(n, d);
    return std::to_string(n / common) + "/" + std::to_string(d / common);
}
std::array<ReferenceKey, 2> App::alignment_pair() const {
    std::array<ReferenceKey, 2> pair{};
    if (!project.active_id() || project.blank())
        return pair;
    std::size_t n = 0;
    auto add = [&](ReferenceKey id) {
        if (n == 2 || !id || id.drawing == project.active_id() || pair[0] == id ||
            (!id.registration && pair[0].drawing == id.drawing))
            return;
        pair[n++] = id;
    };
    if (checked_owner == project.active_id() && !checked_lights.empty())
        for (const auto& ref : reference_group())
            add(ref.key());
    for (auto ref : project.references())
        add(ref.key());
    for (auto d : {-1, 1})
        if (auto id = adjacent(d))
            add(*id);
    return pair;
}
void App::start_alignment() {
    if (dialog || gesture || opening.valid() || motion || !project.active_id() || project.blank())
        return;
    cancel_transform();
    const auto pair = alignment_pair();
    if (!pair[1]) {
        modal_references = true;
        rebuild = true;
        message(tr("align.two"));
        return;
    }
    auto& a = alignment.emplace(Alignment{});
    a.refs = pair;
    a.target = project.active_id();
    a.four = preferences_.four_point;
    auto refs = project.references();
    auto chosen = reference_group();
    const bool exactly_two = checked_owner == a.target && checked_lights.size() == 2 && chosen.size() == 2 &&
                             chosen.front().key() != chosen.back().key();
    a.choosing = !exactly_two && std::ranges::count_if(refs, [&](auto r) { return r.id != a.target; }) > 2;
    if (!a.choosing)
        prepare_alignment();
    modal_references = false;
    close_popup_panel();
    playing = false;
    rebuild = true;
}
void App::prepare_alignment() {
    auto& a = *alignment;
    a.choosing = false;
    a.count = 0;
    a.notice.clear();
    a.drag.reset();
    for (unsigned i = 0; i < 2; ++i) {
        a.previous[i] = project.reference_info(a.refs[i]).value_or(Reference{}).pose;
        if (a.four)
            request(a.refs[i].drawing, true);
    }
    if (preferences_.direct_half) {
        a.numerator = "1";
        a.denominator = "2";
    }
    if (!a.four) {
        alignment_preview();
        if (preferences_.direct_half && a.notice.empty())
            commit_alignment();
    }
    rebuild = true;
}
void App::alignment_preview() {
    if (!alignment || !alignment->ready())
        return;
    auto& a = *alignment;
    try {
        if (a.four)
            a.poses = align_references(a.points, ratio(a));
        else {
            const auto& target = project.active().document->data.base;
            auto centered = a.previous;
            std::array<ContinuousViewPoint, 2> pivots;
            for (unsigned i = 0; i < 2; ++i) {
                const auto& base = project.drawing(a.refs[i].drawing).document->data.base;
                const auto ref = project.reference_info(a.refs[i]).value_or(Reference{});
                pivots[i] = ref.warp.map({base.width() * .5, base.height() * .5});
                auto mid = centered[i].map(pivots[i]);
                centered[i].x = (mid.x - target.width() * .5) / target.dpi;
                centered[i].y = (mid.y - target.height() * .5) / target.dpi;
                centered[i].a *= base.dpi / target.dpi;
                centered[i].b *= base.dpi / target.dpi;
            }
            a.poses = inbetween_poses(centered[0], centered[1], ratio(a));
            for (unsigned i = 0; i < 2; ++i) {
                const auto& base = project.drawing(a.refs[i].drawing).document->data.base;
                auto& p = a.poses[i];
                p.a *= target.dpi / base.dpi;
                p.b *= target.dpi / base.dpi;
                p.x = target.width() * .5 + p.x * target.dpi - p.a * pivots[i].x + p.b * pivots[i].y;
                p.y = target.height() * .5 + p.y * target.dpi - p.b * pivots[i].x - p.a * pivots[i].y;
                (void)p.inverse();
            }
        }
        a.notice.clear();
    } catch (const std::exception& e) {
        a.notice = tr(e.what());
    }
    if (scene().contains(15810))
        scene().invalidate(15810);
    if (scene().contains(15811))
        scene().set_text(15811, a.notice.empty() ? tr(a.four ? "align.drag" : "align.manual_note") : a.notice);
    if (scene().contains(15812))
        scene().set_enabled(15812, a.notice.empty());
}
void App::commit_alignment() {
    if (!alignment || !alignment->ready() || !alignment->notice.empty() || alignment->drag ||
        alignment->target != project.active_id())
        return;
    auto& a = *alignment;
    if (a.four)
        for (auto id : a.refs) {
            auto it = cache.find(id.drawing);
            if (it == cache.end() || !it->second.picture || !project.current(it->second.key))
                return;
        }
    std::vector<DrawingId> missing;
    for (auto id : a.refs)
        if (!project.reference_info(id)) {
            if (id.registration)
                throw std::invalid_argument("light.invalid");
            missing.push_back(id.drawing);
        }
    if (!missing.empty())
        project.reference(missing, ReferenceScope::Drawing);
    std::array<Reference, 2> changes;
    for (int i = 0; i < 2; ++i) {
        changes[i] = project.reference_info(a.refs[i]).value();
        changes[i].pose = a.poses[i];
    }
    project.configure_references(changes);
    composition.clear();
    light_hidden = false;
    alignment.reset();
    rebuild = true;
    message(tr("align.done"));
}
void App::reference_linear(DrawingId id, double scale, double degrees) {
    if (!std::isfinite(scale) || scale <= 0 || !std::isfinite(degrees) || !project.active_id())
        throw std::invalid_argument(tr("align.bad_pose"));
    auto ref = project.reference_info(id, selected_light);
    if (!ref)
        ref = project.reference_info(id);
    if (ref)
        transform_lights(*ref, scale, degrees);
}
void App::alignment_choices(Box screen) {
    auto& a = *alignment;
    const auto w = std::min(504.f, screen.w - 24), h = 258.f;
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) * .5f, (screen.h - h) * .5f, w, h}, 42};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    auto cancel = [this] {
        alignment.reset();
        rebuild = true;
    };
    modal.on_event = [cancel](auto&, auto, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            cancel();
    };
    put(modal);
    label(15800, Dlg, {18, 8, w - 42, 35}, tr("align.choose"), 17);
    label(15811, Dlg, {18, 44, w - 36, 30}, tr("align.choose_hint"), 13);
    std::vector<ReferenceKey> refs{ReferenceKey{}};
    std::vector<std::string> titles{tr("align.unselected")};
    for (const auto& ref : project.references()) {
        if (ref.id == a.target)
            continue;
        refs.push_back(ref.key());
        titles.push_back(std::to_string(refs.size() - 1) + "  ·  " + project.drawing(ref.id).name);
    }
    for (unsigned i = 0; i < 2; ++i) {
        const float y = 82 + i * 48;
        label(15802 + i, Dlg, {18, y, 87, 34}, tr(i ? "align.last" : "align.first"));
        auto index = std::ranges::find(refs, a.chosen[i]) - refs.begin();
        dropdown(15804 + i, Dlg, {110, y, w - 128, 34}, titles, index, [this, i, refs](auto n) {
            auto& pair = alignment->chosen;
            pair[i] = refs.at(n);
            if (pair[i] && pair[i] == pair[1 - i]) {
                pair[1 - i] = 0;
                scene().set_value(15804 + 1 - i, 0);
            }
            scene().set_enabled(15812, pair[0] && pair[1]);
        });
    }
    button(15824, Dlg, {18, h - 53, 104, 34}, tr("dialogs.cancel"), cancel);
    button(
        15812, Dlg, {w - 172, h - 53, 154, 34}, tr(a.four ? "align.pick_four" : "align.start"),
        [this] {
            auto& a = *alignment;
            if (!a.chosen[0] || !a.chosen[1] || a.chosen[0] == a.chosen[1])
                return;
            a.refs = a.chosen;
            prepare_alignment();
        },
        true, a.chosen[0] && a.chosen[1]);
}
void App::apply_paper_alignment() {
    const auto settings = preferences_.paper_alignment;
    if (project.paper_alignment().track != settings.track) {
        clear_exposures();
        stage_cache = workspace_cache = {};
        preloaded_at.reset();
        visible_previews_dirty = true;
    }
    project.set_paper_alignment(settings);
    for (auto& [_, entry] : parked)
        entry.project.set_paper_alignment(settings);
    composition.clear();
    scene().invalidate();
}
void App::alignment_settings(Box box) {
    constexpr Id body = 28840;
    const auto w = box.w - 54;
    put({body, SettingsBody, Kind::Group, {22, 57, box.w - 31, box.h - 126}});
    const float label_width = std::min(178.f, w * .46f);
    auto field = [&](float y, const char* key) {
        label(dynamic_id++, body, {0, y, label_width - 6, 32}, tr(key), 13);
        return Box{label_width, y, w - label_width, 32};
    };
    dropdown(3688, body, field(0, "align.pick_four"), {tr("dialogs.off"), tr("dialogs.on")}, preferences_.four_point,
             [this](auto n) {
                 preferences_.four_point = n != 0;
                 rebuild = true;
             });
    dropdown(3681, body, field(38, "align.fast"), {tr("align.guides"), tr("align.live")}, preferences_.drag_align,
             [this](auto n) { preferences_.drag_align = n != 0; });
    dropdown(3682, body, field(76, "align.skip"), {tr("dialogs.off"), tr("dialogs.on")},
             preferences_.skip_align_preview, [this](auto n) { preferences_.skip_align_preview = n != 0; });
    scene().set_enabled(3681, preferences_.four_point);
    scene().set_enabled(3682, preferences_.four_point && !preferences_.direct_half);
    label(3683, body, {0, 112, w - 68, 34}, tr("align.halfNow"), 13);
    glass_toggle(
        3689, body, {w - 61, 112, 60, 34}, "", preferences_.direct_half,
        [this] {
            preferences_.direct_half = !preferences_.direct_half;
            rebuild = true;
        },
        true, tr("align.halfNow"));
    auto& values = preferences_.inbetween.values;
    ratio_index = std::min(ratio_index, values.size() - 1);
    auto select = [this](std::size_t index) {
        ratio_index = index;
        ratio_edit.clear();
        ratio_message.clear();
        rebuild = true;
    };
    dropdown(28841, body, field(154, "align.presets"), values, ratio_index, select);
    const float pitch = std::min(40.f, (w - 83) / 6);
    const float width = w - 6 * pitch;
    Widget input{28842,
                 body,
                 Kind::TextField,
                 {0, 195, width - 4, 34},
                 0,
                 ratio_edit.empty() ? values[ratio_index] : ratio_edit};
    input.accessible_name = tr("align.presets");
    input.on_event = [this](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            ratio_edit = s.get(id).text;
    };
    put(std::move(input));
    auto slot = [=](unsigned n) { return Box{width + n * pitch, 195, pitch - 3, 34}; };
    auto store = [this, select](bool replace) {
        auto& list = preferences_.inbetween.values;
        auto parsed = InbetweenRatios::canonical(scene().get(28842).text);
        if (!parsed) {
            ratio_message = "align.invalidRatio";
            rebuild = true;
            return;
        }
        auto it = std::ranges::find(list, *parsed);
        if (it != list.end()) {
            select(std::size_t(it - list.begin()));
            ratio_message = "align.duplicate";
        } else if (replace) {
            list.at(ratio_index) = *parsed;
            select(ratio_index);
        } else if (list.size() < InbetweenRatios::limit) {
            list.push_back(*parsed);
            select(list.size() - 1);
        }
    };
    icon(
        28843, body, slot(0), Glyph::Add, tr("align.addRatio"), [store] { store(false); }, false,
        values.size() < InbetweenRatios::limit);
    icon(28844, body, slot(1), Glyph::Check, tr("align.updateRatio"), [store] { store(true); });
    auto move = [this, select](int step) {
        auto& list = preferences_.inbetween.values;
        const auto next = std::size_t(std::ptrdiff_t(ratio_index) + step);
        if (next >= list.size())
            return;
        std::swap(list[next], list[ratio_index]);
        select(next);
    };
    icon(28845, body, slot(2), Glyph::Up, tr("align.earlier"), [move] { move(-1); }, false, ratio_index > 0);
    icon(
        28846, body, slot(3), Glyph::Down, tr("align.later"), [move] { move(1); }, false,
        ratio_index + 1 < values.size());
    icon(
        28847, body, slot(4), Glyph::Remove, tr("align.deleteRatio"),
        [this, select] {
            auto& list = preferences_.inbetween.values;
            if (list.size() > 1)
                list.erase(list.begin() + ratio_index);
            select(std::min(ratio_index, list.size() - 1));
        },
        false, values.size() > 1);
    icon(28848, body, slot(5), Glyph::Reset, tr("align.defaults"), [this, select] {
        preferences_.inbetween = {};
        select(0);
    });
    label(28849, body, {0, 232, w, 28}, tr(ratio_message.empty() ? "align.quickNote" : ratio_message), 12);
    dropdown(3687, body, field(264, "onion.limit"), {"3", "4", "5"}, preferences_.extra_onions - 3,
             [this](auto n) { preferences_.extra_onions = unsigned(n) + 3; });
    label(28850, body, {0, 304, w, 27}, tr(preferences_.four_point ? "align.note" : "align.manual_note"), 12);
    button(3684, body, {0, 339, w, 32}, tr("light.title"),
           [this] { exit_environment([this] { show_panel(Panel::LightTable); }); });
    button(
        3685, body, {0, 379, (w - 6) / 2, 32}, tr("align.start"),
        [this] { exit_environment([this] { start_alignment(); }); }, false, bool(alignment_pair()[1]));
    button(3686, body, {(w + 6) / 2, 379, (w - 6) / 2, 32}, tr("tasks.title"),
           [this] { exit_environment([this] { show_panel(Panel::Tasks); }); });
    auto& pick = preferences_.hover;
    label(39840, body, {0, 424, w, 26}, tr("hover.title"), 14);
    dropdown(39841, body, field(454, "pickPlane.scope"), plane_pick::scopes(), pick.scope, [this](auto n) {
        preferences_.hover.scope = unsigned(n);
        rebuild = true;
    });
    dropdown(39842, body, field(492, "pickPlane.mode"), plane_pick::modes(), pick.nearest,
             [this](auto n) { preferences_.hover.nearest = n != 0; });
    const int per_line = w >= 540 ? 2 : 1;
    const auto pitch_x = (w + 16) / per_line;
    const float column = pitch_x - 16;
    auto flag = [&](Id id, unsigned index, const char* key, bool HoverOptions::*member, bool enabled = true) {
        const float x = (index % per_line) * pitch_x, y = 568 + (index / per_line) * 38;
        glass_toggle(id, body, {x, y, column, 30}, tr(key), pick.*member,
                     [this, member] {
                         auto& value = preferences_.hover.*member;
                         value = !value;
                         rebuild = true;
                     }, enabled, tr(key));
    };
    auto size = field(530, "studioTools.radius");
    size.w = std::max(36.f, size.w - 64);
    slider(39832, body, size, 0, 11, std::log2(pick.diameter), [this](double value) {
        preferences_.hover.diameter = unsigned(std::lround(std::exp2(value)));
        scene().set_text(39833, std::to_string(preferences_.hover.diameter) + " px");
    });
    label(39833, body, {w - 64, 530, 64, 32}, std::to_string(pick.diameter) + " px", 12, ui::Align::Right);
    flag(39843, 0, "pickPlane.light", &HoverOptions::light);
    flag(39844, 1, "studioTools.omitSelf", &HoverOptions::omit_self, pick.scope != 0);
    flag(39834, 2, "studioTools.omitDraft", &HoverOptions::omit_draft);
    flag(39835, 3, "studioTools.omitLocked", &HoverOptions::omit_locked);
    flag(39836, 4, "studioTools.omitText", &HoverOptions::omit_text);
    flag(39837, 5, "studioTools.omitPaper", &HoverOptions::omit_paper);
    flag(39838, 6, "studioTools.omitBalloon", &HoverOptions::omit_balloons);
    const float placement = 574 + ((7 + per_line - 1) / per_line) * 38;
    label(39849, body, {0, placement, w, 26}, tr("placement.defaults"), 14);
    constexpr std::array names{"placement.newLight", "placement.newVideo", "placement.newImage", "placement.track"};
    constexpr std::array members{&PaperAlignment::light, &PaperAlignment::video, &PaperAlignment::image,
                                 &PaperAlignment::track};
    const int columns = w >= 540 ? 4 : w >= 260 ? 2 : 1;
    const float col = w / columns, side = std::min(102.f, col - 4);
    for (int i = 0; i < 4; ++i) {
        const float x = (i % columns) * col, y = placement + 29 + (i / columns) * (side + 40);
        const auto title = tr(names[i]);
        const auto member = members[i];
        label(39850 + 10 * i, body, {x, y, col, 25}, title, 12, ui::Align::Center);
        anchor_grid(39851 + 10 * i, body, {x + (col - side) / 2, y + 27, side, side},
                    preferences_.paper_alignment.*member, title, [this, member](PaperAnchor anchor) {
                        preferences_.paper_alignment.*member = anchor;
                        rebuild = true;
                    });
    }
    scene().set_vertical_scroll(body, placement + 36 + (4 / columns) * (side + 40), registration_scroll, 38);
}
void App::alignment_ratios(Box row, bool quick) {
    const auto& a = *alignment;
    const auto& list = preferences_.inbetween.values;
    const auto selected = InbetweenRatios::canonical(a.numerator + "/" + a.denominator);
    auto choose = [this](std::size_t index, bool apply) {
        auto& active = *alignment;
        const auto& value = preferences_.inbetween.values.at(index);
        auto slash = value.find('/');
        active.numerator = value.substr(0, slash);
        active.denominator = value.substr(slash + 1);
        alignment_preview();
        if (apply)
            commit_alignment();
        rebuild = true;
    };
    const auto count = quick ? std::min<std::size_t>(3, list.size()) : 0;
    const float width = std::min(row.w / (count + 1), 103.f);
    for (std::size_t i = 0; i < count; ++i) {
        button(
            15815 + i, Dlg, {row.x, row.y, width - 4, row.h}, list[i], [choose, i, four = a.four] { choose(i, !four); },
            selected == list[i]);
        row.x += width;
        row.w -= width;
    }
    std::vector<std::string> choices{tr("align.custom")};
    choices.insert(choices.end(), list.begin(), list.end());
    const auto it = std::ranges::find(choices, selected.value_or(""));
    const auto index = it == choices.end() ? 0 : std::size_t(it - choices.begin());
    dropdown(15827, Dlg, row, std::move(choices), index, [choose](std::size_t n) {
        if (n)
            choose(n - 1, false);
    });
}
void App::current_alignment(Box screen) {
    auto& a = *alignment;
    const auto w = std::min(540.f, screen.w - 24), h = 274.f;
    auto cancel = [this] {
        alignment.reset();
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) * .5f, (screen.h - h) * .5f, w, h}, 42};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 17;
    modal.on_event = [cancel](auto&, auto, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            cancel();
    };
    put(modal);
    label(15800, Dlg, {18, 10, w - 52, 32}, tr("align.start"), 17);
    icon(15801, Dlg, {w - 44, 10, 30, 30}, Glyph::Close, tr("dialogs.cancel"), cancel);
    const float half = (w - 44) * .5f;
    for (unsigned i = 0; i < 2; ++i) {
        auto name = project.drawing(a.refs[i].drawing).name;
        auto x = 18 + i * (half + 8);
        label(15802 + i, Dlg, {x, 48, half, 27}, tr(i ? "align.last" : "align.first") + "  ·  " + name, 13);
    }
    label(15811, Dlg, {18, 80, w - 36, 35}, a.notice.empty() ? tr("align.manual_note") : a.notice, 12);
    alignment_ratios({18, 124, w - 36, 34}, true);
    const auto pitch = std::min(88.f, (w - 123) / 2);
    for (unsigned i = 0; i < 2; ++i) {
        Widget entry{15820 + Id(i),
                     Dlg,
                     Kind::TextField,
                     {18 + i * pitch, 178, pitch - 19, 32},
                     0,
                     i ? a.denominator : a.numerator};
        entry.accessible_name = tr(i ? "align.denominator" : "align.numerator");
        entry.on_event = [this, i](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Change) {
                (i ? alignment->denominator : alignment->numerator) = s.get(id).text;
                alignment_preview();
            }
        };
        put(entry);
    }
    label(15822, Dlg, {pitch - 1, 178, 19, 32}, "/", 14, ui::Align::Center);
    button(15823, Dlg, {18 + 2 * pitch, 178, w - 36 - 2 * pitch, 32}, tr("align.exchange"), [this] {
        std::swap(alignment->refs[0], alignment->refs[1]);
        prepare_alignment();
    });
    button(15824, Dlg, {w - 245, h - 47, 103, 32}, tr("dialogs.cancel"), cancel);
    button(
        15812, Dlg, {w - 134, h - 47, 116, 32}, tr("xsheet.apply"), [this] { commit_alignment(); }, true,
        a.notice.empty());
}
void App::alignment_dialog(Box screen) {
    if (!alignment)
        return;
    if (alignment->choosing) {
        alignment_choices(screen);
        return;
    }
    if (!alignment->four) {
        current_alignment(screen);
        return;
    }
    auto& a = *alignment;
    const auto w = std::min(950.f, screen.w - 24), h = std::min(720.f, screen.h - 24);
    auto close = [this] {
        alignment.reset();
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, (screen.h - h) / 2, w, h}, 42};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 18;
    modal.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(modal);
    label(15800, Dlg, {18, 7, w - 64, 37}, tr("align.start"), 18);
    icon(15801, Dlg, {w - 47, 9, 32, 32}, Glyph::Close, tr("dialogs.cancel"), close);
    std::vector<ReferenceKey> refs;
    std::vector<std::string> names;
    auto add = [&](ReferenceKey id) {
        if (id.drawing == a.target || std::ranges::find(refs, id) != refs.end() ||
            (!id.registration && std::ranges::find(refs, id.drawing, &ReferenceKey::drawing) != refs.end()))
            return;
        refs.push_back(id);
        names.push_back(std::to_string(refs.size()) + " · " + project.drawing(id.drawing).name);
    };
    for (auto r : project.references())
        add(r.key());
    for (auto id : a.refs)
        add(id);
    // When a pair was explicitly chosen, keep both selectors scoped to the
    // light table. Adjacent fallbacks are still available with fewer references.
    if (refs.size() <= 2)
        for (auto& drawing : project.drawings())
            add(drawing.id);
    if (a.count == 4) {
        const auto ww = std::min(116.f, (w - 84.f) / 4);
        for (unsigned i = 0; i < 2; ++i)
            button(
                15825 + i, Dlg, {w - 53 - (2 - i) * (ww + 5), 9, ww, 30}, tr(i ? "align.last" : "align.first"),
                [this, i] {
                    alignment->selected = i;
                    rebuild = true;
                },
                a.selected == i, true, tr("align.reference"));
    }
    auto width = (w - 42) / 2;
    for (int index = 0; index < 2; ++index) {
        auto x = 17 + index * (width + 8);
        label(15802 + index, Dlg, {x, 48, 66, 33}, tr(index ? "align.last" : "align.first"));
        auto selected = std::ranges::find(refs, a.refs[index]) - refs.begin();
        dropdown(15804 + index, Dlg, {x + 68, 48, width - 68, 34}, names, selected, [this, index, refs](auto item) {
            auto& a = *alignment;
            if (a.refs[1 - index] == refs[item])
                std::swap(a.refs[0], a.refs[1]);
            else
                a.refs[index] = refs[item];
            prepare_alignment();
        });
    }
    Widget canvas{15810, Dlg, Kind::Canvas, {16, 91, w - 32, h - 206}};
    canvas.accessible_name = tr("align.start");
    canvas.paint = [this](auto& p, Box r) {
        if (!alignment)
            return;
        auto& a = *alignment;
        auto c = ui::palette(scene().theme());
        p.box(r, c.background, 9);
        auto v = view(*this, r.inset(8));
        if (v.rect.empty())
            return;
        p.box(v.rect, Color::rgb(0xffffff));
        auto clipped = p.clipped(v.rect.clipped(r.inset(8)));
        for (unsigned i = 0; i < 2; ++i) {
            if (a.count < 4 && a.count / 2 != i)
                continue;
            auto it = cache.find(a.refs[i].drawing);
            if (it == cache.end() || !it->second.picture || !project.current(it->second.key)) {
                p.text(r, tr("canvas.preparing"), c.secondary, 14, ui::Align::Center);
                continue;
            }
            auto picture = it->second.picture;
            auto pose =
                a.count == 4 ? (a.drag && !preferences_.drag_align ? a.drag->frozen[i] : a.poses[i]) : a.previous[i];
            const auto row = project.reference_info(a.refs[i]).value_or(Reference{});
            const double w = picture->width, h = picture->height;
            const auto src = Homography::translate(row.flip_x ? w : 0, row.flip_y ? h : 0) *
                             Homography::scale(row.flip_x ? -w : w, row.flip_y ? -h : h);
            const auto dest = Homography::translate(v.rect.x, v.rect.y) * Homography::scale(v.scale, v.scale);
            clipped.projected_image(picture, (dest * pose.matrix() * row.warp * src).m,
                                    (i && a.count == 4) ? .5f : 1.f);
        }
        auto mark = [&](ContinuousViewPoint q, const ReferencePose& pose, float radius, Color color) {
            auto at = v.transform(pose).map({float(q.x), float(q.y)});
            clipped.box({at.x - radius, at.y - radius, radius * 2, radius * 2}, color, radius, Color::rgb(0xffffff),
                        1.5f);
        };
        auto layer = a.count == 4 ? a.selected : unsigned(a.count / 2);
        if (a.drag) {
            for (unsigned i = 0; i < 2; ++i)
                mark(a.points[2 * i + a.drag->point % 2], a.drag->frozen[i], 5, Color::rgb(0xff8080, .55f));
        }
        for (auto j = 2 * layer; j < std::min<std::size_t>(a.count, 2 * layer + 2); ++j)
            mark(a.points[j], a.count == 4 ? a.poses[layer] : a.previous[layer], 6, Color::rgb(0xeb3a39));
    };
    canvas.on_event = [this](auto& s, Id id, const auto& e) {
        using enum ui::Input;
        if (!alignment)
            return;
        auto& a = *alignment;
        auto vi = view(*this, s.bounds(id).inset(8));
        if (e.type == Wheel && !a.drag) {
            auto at = vi.transform({}).unmap(e.position);
            a.zoom = std::clamp(a.zoom * float(std::exp(e.wheel.y * .1)), .1f, 64.f);
            auto next = view(*this, s.bounds(id).inset(8)).transform({}).map(at);
            a.pan.x += e.position.x - next.x;
            a.pan.y += e.position.y - next.y;
            s.invalidate(id);
            return;
        }
        if (e.type == Down && e.button == 2)
            a.panning = e.position;
        if (a.panning) {
            a.pan.x += e.position.x - a.panning->x;
            a.pan.y += e.position.y - a.panning->y;
            a.panning = e.position;
            if (e.type == Up || e.type == Cancel)
                a.panning.reset();
            s.invalidate(id);
            return;
        }
        if (a.count == 4) {
            if (e.type == Down) {
                if (e.clicks >= 2) {
                    commit_alignment();
                    return;
                }
                const auto transform = vi.transform(a.poses[a.selected]);
                float best = e.device == ui::Device::Touch ? 22.f : 14.f;
                for (unsigned j = a.selected * 2; j < a.selected * 2 + 2; ++j) {
                    auto q = a.points[j];
                    auto pos = transform.map({float(q.x), float(q.y)});
                    auto distance = std::hypot(e.position.x - pos.x, e.position.y - pos.y);
                    if (distance > best)
                        continue;
                    best = distance;
                    a.drag = Alignment::Drag{j, e.position, q, a.poses};
                }
            } else if (a.drag && (e.type == Move || e.type == Up || e.type == Cancel)) {
                auto d = *a.drag;
                if (e.type == Cancel) {
                    a.points[d.point] = d.source;
                    a.drag.reset();
                    alignment_preview();
                    return;
                }
                // The correction is always in the source frame at down.
                // Neither quantization nor the last displayed pose feeds back.
                auto inverse = vi.transform(d.frozen[d.point / 2]);
                auto start = inverse.unmap(d.start), at = inverse.unmap(e.position);
                const ContinuousViewPoint next{d.source.x + double(at.x - start.x),
                                               d.source.y + double(at.y - start.y)};
                a.points[d.point] = next;
                if (e.type == Up)
                    a.drag.reset();
                alignment_preview();
                if (!a.notice.empty()) {
                    a.points[d.point] = d.source;
                    if (e.type == Up)
                        alignment_preview();
                }
            }
            return;
        }
        if (e.type != Up || !vi.rect.contains(e.position))
            return;
        auto source = a.refs.at(a.count / 2);
        auto it = cache.find(source.drawing);
        if (it == cache.end() || !it->second.picture || !project.current(it->second.key))
            return;
        auto xy = vi.transform(a.previous[a.count / 2]).unmap(e.position);
        // Landmark coordinates live in the already-warped reference plane.
        // Sampling validity instead belongs to the unprojected image.
        const auto ref = project.reference_info(source).value_or(Reference{});
        auto raw = ref.warp.inverse().project({xy.x, xy.y});
        if (!raw || raw->x < 0 || raw->y < 0 || raw->x >= it->second.picture->width ||
            raw->y >= it->second.picture->height)
            return;
        if (a.count % 2 && a.points[a.count - 1].x == xy.x && a.points[a.count - 1].y == xy.y) {
            a.notice = tr("align.distinct");
            rebuild = true;
            return;
        }
        a.notice.clear();
        a.points[a.count++] = {xy.x, xy.y};
        alignment_preview();
        if (a.count == 4 && a.notice.empty() && (preferences_.skip_align_preview || preferences_.direct_half))
            commit_alignment();
        rebuild = true;
    };
    put(canvas);
    auto hint = a.notice.empty() ? tr(a.count == 4  ? "align.drag"
                                      : a.count < 2 ? "align.pick_first"
                                                    : "align.pick_last")
                                 : a.notice;
    if (a.count < 4)
        hint += "   " + std::to_string(a.count + 1) + " / 4";
    label(15811, Dlg, {18, h - 111, w - 36, 30}, hint, 13);
    const float y = h - 76;
    const auto back_width = std::min(116.f, w * .23f);
    const auto available = w - 40 - back_width;
    const auto pitch = std::min(71.f, (available - 80) * .5f);
    const float left = w - 22 - back_width - 2 * pitch;
    if (preferences_.direct_half) {
        label(15827, Dlg, {17, y, available, 33}, tr("align.presets") + "   1/2", 14);
    } else {
        alignment_ratios({17, y, left - 22, 33}, left > 250);
        for (int i = 0; i < 2; ++i) {
            Widget field{15820 + Id(i),
                         Dlg,
                         Kind::TextField,
                         {left + pitch * i, y, pitch - 14, 33},
                         0,
                         i ? a.denominator : a.numerator};
            field.accessible_name = tr(i ? "align.denominator" : "align.numerator");
            field.on_event = [this, i](auto& s, Id id, const auto& e) {
                if (e.type == ui::Input::Change) {
                    (i ? alignment->denominator : alignment->numerator) = s.get(id).text;
                    alignment_preview();
                }
            };
            put(field);
        }
        label(15822, Dlg, {left + pitch - 14, y, 14, 32}, "/", 14, ui::Align::Center);
    }
    button(
        15813, Dlg, {w - 18 - back_width, y, back_width, 33}, tr("align.back"),
        [this] {
            if (alignment->count)
                --alignment->count;
            alignment->notice.clear();
            rebuild = true;
        },
        false, a.count > 0);
    const auto cell = std::min(121.f, (w - 34) / 3);
    button(15814, Dlg, {17, h - 39, cell - 4, 30}, tr("align.reset"), [this, close] {
        dispatch_shortcut("STUDIO_RESET_ALIGNMENT");
        close();
    });
    button(15816 + 8, Dlg, {w - 17 - 2 * cell, h - 39, cell - 4, 30}, tr("dialogs.cancel"), close);
    button(
        15812, Dlg, {w - 17 - cell, h - 39, cell, 30}, tr("xsheet.apply"), [this] { commit_alignment(); }, true,
        a.count == 4 && a.notice.empty());
}
}  // namespace retas::studio
