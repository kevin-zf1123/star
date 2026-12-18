#include "app.hpp"
#include <algorithm>
#include <charconv>
#include <numbers>
#include <cmath>

namespace retas::studio {
namespace {
using P = ui::Point;
using Box = ui::Rect;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
double ratio(const App::Alignment& a) {
    unsigned n{}, d{};
    auto number = [](const std::string& text, unsigned& value) {
        const auto [it, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
        return ec == std::errc{} && it == text.data() + text.size();
    };
    if (!number(a.numerator, n) || !number(a.denominator, d) || !d || n > d)
        throw std::invalid_argument(tr("align.fraction"));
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
    auto& start = app.project.drawing(a.refs[0]).document->data.base;
    auto& end = app.project.drawing(a.refs[1]).document->data.base;
    const auto w = std::max(start.width(), end.width()), h = std::max(start.height(), end.height());
    auto scale = std::min(r.w / w, r.h / h) * a.zoom;
    return {
        {r.x + (r.w - scale * w) * .5f + a.pan.x, r.y + (r.h - scale * h) * .5f + a.pan.y, w * scale, h * scale},
        scale};
}
} // namespace
std::array<DrawingId, 2> App::alignment_pair() const {
    std::array<DrawingId, 2> pair{};
    if (!project.active_id() || project.blank())
        return pair;
    std::size_t n = 0;
    auto add = [&](DrawingId id) {
        if (n == 2 || !id || id == project.active_id() || pair[0] == id)
            return;
        pair[n++] = id;
    };
    if (checked_owner==project.active_id() && !checked_lights.empty())
        for (const auto& ref : reference_group())
            add(ref.id);
    for (auto ref : project.references())
        add(ref.id);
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
    const bool exactly_two = checked_owner == a.target && checked_lights.size()==2 &&
                             chosen.size()==2 && chosen.front().id != chosen.back().id;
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
        a.previous[i]=project.reference_info(a.refs[i]).value_or(Reference{}).pose;
        if (a.four)
            request(a.refs[i], true);
    }
    if (!a.four)
        alignment_preview();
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
            std::array<ContinuousViewPoint,2> pivots;
            for (unsigned i = 0; i < 2; ++i) {
                const auto& base = project.drawing(a.refs[i]).document->data.base;
                const auto ref=project.reference_info(a.refs[i]).value_or(Reference{});
                pivots[i]=ref.warp.map({base.width()*.5,base.height()*.5});
                auto mid = centered[i].map(pivots[i]);
                centered[i].x = (mid.x - target.width() * .5) / target.dpi;
                centered[i].y = (mid.y - target.height() * .5) / target.dpi;
                centered[i].a *= base.dpi / target.dpi;
                centered[i].b *= base.dpi / target.dpi;
            }
            a.poses = inbetween_poses(centered[0], centered[1], ratio(a));
            for (unsigned i = 0; i < 2; ++i) {
                const auto& base = project.drawing(a.refs[i]).document->data.base;
                auto& p = a.poses[i];
                p.a *= target.dpi / base.dpi;
                p.b *= target.dpi / base.dpi;
                p.x = target.width()*.5+p.x*target.dpi-p.a*pivots[i].x+p.b*pivots[i].y;
                p.y = target.height()*.5+p.y*target.dpi-p.b*pivots[i].x-p.a*pivots[i].y;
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
            auto it = cache.find(id);
            if (it == cache.end() || !it->second.picture || !project.current(it->second.key))
                return;
        }
    auto registered = project.references();
    std::vector<DrawingId> missing;
    for (auto id : a.refs)
        if (std::ranges::find(registered, id, &Reference::id) == registered.end())
            missing.push_back(id);
    if (!missing.empty())
        project.reference(missing,ReferenceScope::Drawing);
    std::array<Reference,2> changes;
    for (int i = 0; i < 2; ++i) {
        changes[i]=project.reference_info(a.refs[i]).value();
        changes[i].pose=a.poses[i];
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
    auto ref=project.reference_info(id,selected_light);
    if(!ref)ref=project.reference_info(id);
    if(ref)transform_lights(*ref,scale,degrees);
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
    std::vector<DrawingId> refs{0};
    std::vector<std::string> titles{tr("align.unselected")};
    for (const auto& ref : project.references()) {
        if (ref.id == a.target)
            continue;
        refs.push_back(ref.id);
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
        15812,
        Dlg,
        {w - 172, h - 53, 154, 34},
        tr(a.four ? "align.pick_four" : "align.start"),
        [this] {
            auto& a = *alignment;
            if (!a.chosen[0] || !a.chosen[1] || a.chosen[0] == a.chosen[1])
                return;
            a.refs = a.chosen;
            prepare_alignment();
        },
        true,
        a.chosen[0] && a.chosen[1]);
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
        auto name = project.drawing(a.refs[i]).name;
        auto x = 18 + i * (half + 8);
        label(15802 + i, Dlg, {x, 48, half, 27}, tr(i ? "align.last" : "align.first") + "  ·  " + name, 13);
    }
    label(15811, Dlg, {18, 80, w - 36, 35}, a.notice.empty() ? tr("align.manual_note") : a.notice, 12);
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned n = i == 2 ? 2 : 1, d = i == 1 ? 2 : 3;
        button(
            15815 + i,
            Dlg,
            {18 + (w - 30) / 3 * i, 124, (w - 30) / 3 - 6, 34},
            std::to_string(n) + " / " + std::to_string(d),
            [this, n, d] {
                alignment->numerator = std::to_string(n);
                alignment->denominator = std::to_string(d);
                alignment_preview();
                commit_alignment();
            },
            a.numerator == std::to_string(n) && a.denominator == std::to_string(d));
    }
    for (unsigned i = 0; i < 2; ++i) {
        Widget entry{
            15820 + Id(i), Dlg, Kind::TextField, {18 + i * 88.f, 178, 65, 32}, 0, i ? a.denominator : a.numerator};
        entry.accessible_name = tr(i ? "align.denominator" : "align.numerator");
        entry.on_event = [this, i](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Change) {
                (i ? alignment->denominator : alignment->numerator) = s.get(id).text;
                alignment_preview();
            }
        };
        put(entry);
    }
    label(15822, Dlg, {85, 178, 19, 32}, "/", 14, ui::Align::Center);
    button(15823, Dlg, {w - 166, 178, 148, 32}, tr("align.exchange"), [this] {
        std::swap(alignment->refs[0], alignment->refs[1]);
        prepare_alignment();
    });
    button(15824, Dlg, {w - 245, h - 47, 103, 32}, tr("dialogs.cancel"), cancel);
    button(
        15812,
        Dlg,
        {w - 134, h - 47, 116, 32},
        tr("xsheet.apply"),
        [this] { commit_alignment(); },
        true,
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
    std::vector<DrawingId> refs;
    std::vector<std::string> names;
    auto add = [&](DrawingId id) {
        if (id == a.target || std::ranges::find(refs, id) != refs.end())
            return;
        refs.push_back(id);
        names.push_back(project.drawing(id).name);
    };
    for (auto r : project.references())
        add(r.id);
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
                15825 + i,
                Dlg,
                {w - 53 - (2 - i) * (ww + 5), 9, ww, 30},
                tr(i ? "align.last" : "align.first"),
                [this, i] {
                    alignment->selected = i;
                    rebuild = true;
                },
                a.selected == i,
                true,
                tr("align.reference"));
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
            auto it = cache.find(a.refs[i]);
            if (it == cache.end() || !it->second.picture || !project.current(it->second.key)) {
                p.text(r, tr("canvas.preparing"), c.secondary, 14, ui::Align::Center);
                continue;
            }
            auto picture = it->second.picture;
            auto pose=a.count==4 ? (a.drag && !preferences_.drag_align ? a.drag->frozen[i] : a.poses[i])
                                 : a.previous[i];
            const auto row=project.reference_info(a.refs[i]).value_or(Reference{});
            const double w=picture->width,h=picture->height;
            const auto src=Homography::translate(row.flip_x?w:0,row.flip_y?h:0) *
                           Homography::scale(row.flip_x?-w:w,row.flip_y?-h:h);
            const auto dest=Homography::translate(v.rect.x,v.rect.y)*Homography::scale(v.scale,v.scale);
            clipped.projected_image(picture,(dest*pose.matrix()*row.warp*src).m,
                                    (i && a.count==4)?.5f:1.f);
        }
        auto mark = [&](ContinuousViewPoint q, const ReferencePose& pose, float radius, Color color) {
            auto at = v.transform(pose).map({float(q.x), float(q.y)});
            clipped.box(
                {at.x - radius, at.y - radius, radius * 2, radius * 2}, color, radius, Color::rgb(0xffffff), 1.5f);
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
        auto it = cache.find(source);
        if (it == cache.end() || !it->second.picture || !project.current(it->second.key))
            return;
        auto xy = vi.transform(a.previous[a.count / 2]).unmap(e.position);
        // Landmark coordinates live in the already-warped reference plane.
        // Sampling validity instead belongs to the unprojected image.
        const auto ref=project.reference_info(source).value_or(Reference{});
        auto raw=ref.warp.inverse().project({xy.x,xy.y});
        if (!raw || raw->x<0 || raw->y<0 || raw->x>=it->second.picture->width || raw->y>=it->second.picture->height)
            return;
        if (a.count % 2 && a.points[a.count - 1].x == xy.x && a.points[a.count - 1].y == xy.y) {
            a.notice = tr("align.distinct");
            rebuild = true;
            return;
        }
        a.notice.clear();
        a.points[a.count++] = {xy.x, xy.y};
        alignment_preview();
        if (a.count == 4 && a.notice.empty() && preferences_.skip_align_preview)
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
    for (unsigned i = 0; i < 3; ++i) {
        constexpr const char* quick[]{"1/3", "1/2", "2/3"};
        button(
            15815 + i,
            Dlg,
            {17 + 51.f * i, y, 47, 33},
            quick[i],
            [this, i] {
                auto& a = *alignment;
                a.numerator = i == 2 ? "2" : "1";
                a.denominator = i == 1 ? "2" : "3";
                alignment_preview();
                rebuild = true;
            },
            a.numerator + "/" + a.denominator == quick[i]);
    }
    for (int i = 0; i < 2; ++i) {
        Widget field{
            15820 + Id(i), Dlg, Kind::TextField, {179 + 71.f * i, y, 52, 33}, 0, i ? a.denominator : a.numerator};
        field.accessible_name = tr(i ? "align.denominator" : "align.numerator");
        field.on_event = [this, i](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Change) {
                (i ? alignment->denominator : alignment->numerator) = s.get(id).text;
                alignment_preview();
            }
        };
        put(field);
    }
    label(15822, Dlg, {232, y, 17, 32}, "/", 14, ui::Align::Center);
    button(
        15813,
        Dlg,
        {w - 134, y, 116, 33},
        tr("align.back"),
        [this] {
            if (alignment->count)
                --alignment->count;
            alignment->notice.clear();
            rebuild = true;
        },
        false,
        a.count > 0);
    button(15814, Dlg, {17, h - 39, 126, 30}, tr("align.reset"), [this, close] {
        dispatch_shortcut("STUDIO_RESET_ALIGNMENT");
        close();
    });
    button(15816 + 8, Dlg, {w - 256, h - 39, 110, 30}, tr("dialogs.cancel"), close);
    button(
        15812,
        Dlg,
        {w - 134, h - 39, 116, 30},
        tr("xsheet.apply"),
        [this] { commit_alignment(); },
        true,
        a.count == 4 && a.notice.empty());
}
} // namespace retas::studio
