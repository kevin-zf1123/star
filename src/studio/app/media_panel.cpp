#include "app.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <climits>

namespace retas::studio {
using ui::Align;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
namespace {
int parse(const std::string& text, bool one_based) {
    std::int64_t value{};
    auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
        value < std::int64_t(INT_MIN) + one_based || value > std::int64_t(INT_MAX) + one_based)
        throw std::invalid_argument("media.bad_frame");
    return int(value - one_based);
}
std::string human(int frame) {
    return std::to_string(std::int64_t(frame) + 1);
}
} // namespace
void App::media_draft(MediaClip item) {
    auto& e = media_editor;
    e.start = human(item.start);
    e.sound = human(item.sound_start.value_or(item.start));
    e.trim = std::to_string(item.trim);
    e.volume = std::to_string(std::lround(item.gain*100));
    e.draft = std::move(item);
    e.notice.clear();
    rebuild = true;
}
void App::open_media(std::uint64_t id) {
    if (!project.sheet() || gesture || opening.valid() || media_editor.importing_file.valid())
        return;
    media_editor = {};
    media_editor.serial = project_serial;
    media_open = rebuild = true;
    auto& tracks = project.media().tracks();
    auto item = project.media().find(id ? id : media_selection);
    if (!item && !tracks.empty())
        item = &tracks.front();
    if (item)
        media_draft(*item);
    else if (!project.media().error().empty())
        media_editor.notice = tr(project.media().error());
}
void App::pick_media(fs::path path, bool relink) {
    if (dialog || !project.sheet() || media_editor.importing_file.valid())
        return;
    if (!media_open)
        open_media();
    if (!media_open)
        return;
    if (path.empty()) {
        dialog = true;
        window->open_file([this, relink](std::string s) {
            dialog = false;
            if (!s.empty() && media_open && project_serial == media_editor.serial)
                pick_media(path_of(s), relink);
        });
        return;
    }
    auto& e = media_editor;
    if (!media_extension(path)) {
        e.notice = tr("media.invalid");
        rebuild = true;
        return;
    }
    e.notice = tr("media.loading");
    rebuild = true;
    auto draft = relink ? e.draft : std::optional<MediaClip>{};
    e.importing_file =
        std::async(std::launch::async, [path = std::move(path), draft, head = motion ? motion_frame : frame] {
            auto info = media::inspect(path);
            if (draft && (draft->info.video() != info.video() || draft->info.audio != info.audio))
                throw std::runtime_error("media.wrong_type");
            MediaClip item = draft.value_or(MediaClip{});
            item.name = utf8(path.filename());
            item.file = fs::absolute(path).lexically_normal();
            item.info = info;
            if (!item.id) {
                item.start = int(head);
                item.embedded = true;
            }
            return item;
        });
}
void App::poll_media() {
    auto& e = media_editor;
    if (!e.importing_file.valid() ||
        e.importing_file.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto item = e.importing_file.get();
        if (!media_open || project_serial != e.serial)
            return;
        if(!item.id&&item.info.audio&&project.sheet()&&project.sheet()->sound_binding()&&
              project.sheet()->sound_binding()->path==item.file){
            item.replaces_sheet_audio=true;
            item.start=0;
        }
        e.importing = !item.id;
        e.relink = bool(item.id);
        media_draft(std::move(item));
    } catch (const std::exception& ex) {
        if (media_open && project_serial == e.serial) {
            e.notice = tr(ex.what());
            rebuild = true;
        }
    }
}
void App::media_change() {
    video_frame.reset();
    pending_video.reset();
    media_error.clear();
    composition.clear();
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    redraw(SubviewImage);
    redraw(TimeStart);
    redraw(20703);
    if (!motion) {
        clear_exposures();
    } else if (media_underlay() &&
               !(clip.frames.empty() ? (exposure_request && exposure_request->bounds.transparent)
                                     : playback_output.transparent)) {
        // Adding a movie behind an opaque running mix requires transparent
        // source pixels. Keep the preset, position and pause state.
        motion_start(playing || motion_autoplay, playing_preset, visible_motion_frame.value_or(motion_frame));
    }
    rebuild = true;
}
void App::apply_media_draft() {
    auto& e = media_editor;
    if (!e.draft || e.serial != project_serial || !project.sheet())
        return;
    try {
        auto item = *e.draft;
        item.start = parse(e.start, true);
        item.trim = parse(e.trim, false);
        if (item.trim < 0 || double(item.trim) / project.sheet()->data().general.fps >= item.info.seconds)
            throw std::runtime_error("media.bad_trim");
        if (item.sound_start)
            item.sound_start = parse(e.sound, true);
        if (item.info.audio) {
            unsigned percent{};
            auto end = e.volume.data()+e.volume.size();
            auto read=std::from_chars(e.volume.data(),end,percent);
            if (read.ec!=std::errc{} || read.ptr!=end || percent>100)
                throw std::invalid_argument("media.bad_gain");
            item.gain=percent/100.;
        }
        auto& timeline = project.media();
        if (item.id) {
            if (!timeline.find(item.id))
                throw std::runtime_error("media.missing");
            timeline.update(item);
            media_selection = item.id;
        } else
            media_selection = timeline.add(item);
        media_open = false;
        media_change();
        if (item.info.video() && item.visible && item.view == MediaView::Subview) {
            show_panel(Panel::Subview);
            auto which = panels.layout.first(Panel::Subview);
            if (which) {
                auto& panel = panels.layout.panels.at(which);
                panel.subview_mode = SubviewMode::Video;
                panel.zoom = 1;
                panel.pan = {};
                panel.subview_index =
                    std::size_t(std::ranges::find(timeline.tracks(), media_selection, &MediaClip::id) -
                                timeline.tracks().begin());
                panels.changed = true;
            }
        }
        message(tr("media.updated"));
    } catch (const std::exception& ex) {
        e.notice = tr(ex.what());
        rebuild = true;
    }
}
void App::media_dialog(Box screen) {
    auto& e = media_editor;
    const auto& tracks = project.media().tracks();
    const float w = std::min(540.f, screen.w - 24), h = std::min(e.draft ? 444.f : 214.f, screen.h - 24);
    const float col = (w - 48) / 2;
    auto close = [this] {
        media_open = false;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) * .5f, (screen.h - h) * .5f, w, h}, 36};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.on_event = [close](auto&, Id, const auto& event) {
        if (event.type == ui::Input::Dismiss)
            close();
    };
    put(std::move(modal));
    label(20710, Dlg, {18, 9, w - 67, 34}, tr("media.title"), 17);
    icon(20711, Dlg, {w - 45, 9, 30, 30}, Glyph::Close, tr("dialogs.cancel"), close);
    const auto ready = !e.importing_file.valid() && !dialog;
    if (!e.draft) {
        label(20712, Dlg, {18, 54, w - 36, 35}, tr("media.empty"), 14, Align::Center);
        label(20713,
              Dlg,
              {18, 96, w - 36, 34},
              e.notice.empty() ? tr("media.no_duplicate") : e.notice,
              12,
              Align::Center);
        button(
            20714,
            Dlg,
            {(w - 215) / 2, h - 64, 215, 36},
            tr("media.import"),
            [this] { pick_media(); },
            true,
            ready && project.media().error().empty());
        return;
    }
    auto& draft = *e.draft;
    std::vector<std::string> items;
    std::size_t selected = 0;
    for (auto& t : tracks) {
        if (t.id == draft.id)
            selected = items.size();
        items.push_back(t.id == draft.id ? draft.name : t.name);
    }
    if (e.importing) {
        selected = items.size();
        items.push_back(draft.name);
    }
    dropdown(20715, Dlg, {18, 49, w - 175, 32}, items, selected, [this](std::size_t i) {
        auto& tracks = project.media().tracks();
        if (i >= tracks.size())
            return;
        media_editor.relink = media_editor.importing = false;
        media_draft(tracks.at(i));
    });
    button(20714, Dlg, {w - 148, 49, 130, 32}, tr("media.import"), [this] { pick_media(); }, false, ready);
    auto field = [&](Id id, float x, float y, float size, std::string key, std::string& value) {
        label(id + 1, Dlg, {x, y, size, 21}, tr(key), 12);
        Widget edit{id, Dlg, Kind::TextField, {x, y + 23, size, 31}, 0, value};
        edit.on_event = [&value](auto& s, Id k, const auto& ev) {
            if (ev.type == ui::Input::Change)
                value = s.get(k).text;
        };
        put(std::move(edit));
    };
    const float unit = (w - 56) / 3;
    field(20716, 18, 91, unit, "media.start", e.start);
    field(20718, 28 + unit, 91, unit, "media.trim", e.trim);
    if (draft.info.audio && draft.sound_start)
        field(20720, 38 + unit * 2, 91, unit, "media.audio_start", e.sound);
    else
        label(20720,
              Dlg,
              {38 + unit * 2, 105, unit, 35},
              std::to_string(std::ceil(draft.info.seconds * 10) / 10)
                      .substr(0, std::to_string(std::ceil(draft.info.seconds * 10) / 10).find('.') + 2) +
                  " s",
              13,
              Align::Center);
    const bool locked = draft.id && draft.embedded && !e.relink && project.media().find(draft.id) &&
                        project.media().find(draft.id)->embedded;
    button(
        20722,
        Dlg,
        {18, 158, col, 31},
        tr("media.embed"),
        [this] {
            media_editor.draft->embedded = true;
            rebuild = true;
        },
        draft.embedded,
        ready);
    button(
        20723,
        Dlg,
        {w / 2 + 6, 158, col, 31},
        tr("media.link"),
        [this, locked] {
            if (locked) {
                pick_media({}, true);
                return;
            }
            media_editor.draft->embedded = false;
            rebuild = true;
        },
        !draft.embedded,
        ready,
        locked ? tr("media.link_again") : "");
    if (draft.info.video()) {
        dropdown(20724,
                 Dlg,
                 {18, 201, col, 31},
                 {tr("media.under"), tr("media.sub"), tr("media.hidden")},
                 !draft.visible                     ? 2
                 : draft.view == MediaView::Subview ? 1
                                                    : 0,
                 [this](std::size_t n) {
                     media_editor.draft->visible = n != 2;
                     if (n != 2)
                         media_editor.draft->view = n ? MediaView::Subview : MediaView::Underlay;
                 });
        label(20725, Dlg, {w / 2 + 6, 201, 60, 31}, tr("media.opacity"), 12);
        slider(20726, Dlg, {w / 2 + 66, 201, col - 106, 31}, 0, 100, 100 * draft.opacity, [this](double a) {
            media_editor.draft->opacity = std::round(a) / 100;
            scene().set_text(20727, std::to_string(int(std::round(a))) + "%");
        });
        label(20727,
              Dlg,
              {w - 60, 201, 42, 31},
              std::to_string(int(std::round(100 * draft.opacity))) + "%",
              12,
              Align::Right);
    }
    if (draft.info.audio) {
        button(
            20728,
            Dlg,
            {18, 244, col, 31},
            tr(draft.muted ? "media.muted" : "media.audible"),
            [this] {
                auto& t = *media_editor.draft;
                t.muted = !t.muted;
                rebuild = true;
            },
            !draft.muted);
        if (draft.info.video())
            button(
                20729,
                Dlg,
                {w / 2 + 6, 244, col, 31},
                tr(draft.sound_start ? "media.unlinked" : "media.linked"),
                [this] {
                    auto& e = media_editor;
                    if (e.draft->sound_start)
                        e.draft->sound_start.reset();
                    else {
                        e.draft->sound_start = e.draft->start;
                        e.sound = e.start;
                    }
                    rebuild = true;
                },
                !draft.sound_start);
        label(20736, Dlg, {18, 283, 84, 31}, tr("media.gain"), 12);
        slider(20737, Dlg, {104, 283, w - 200, 31}, 0, 100, draft.gain*100, [this](double value){
            auto& editor=media_editor;
            auto percent=std::lround(value);
            editor.draft->gain=percent/100.;
            editor.volume=std::to_string(percent);
            scene().set_text(20738,editor.volume);
        });
        Widget gain{20738, Dlg, Kind::TextField, {w-87,283,50,31}, 0, e.volume};
        gain.accessible_name=tr("media.gain");
        gain.on_event=[this](auto& s, Id id, const auto& ev){
            if(ev.type!=ui::Input::Change)return;
            auto& editor=media_editor;
            editor.volume=s.get(id).text;
            unsigned percent{};
            auto end=editor.volume.data()+editor.volume.size();
            auto r=std::from_chars(editor.volume.data(), end, percent);
            if(r.ec==std::errc{} && r.ptr==end && percent<=100) {
                editor.draft->gain=percent/100.;
                s.set_value(20737,percent);
            }
        };
        put(std::move(gain));
        label(20739, Dlg, {w-35,283,18,31}, "%", 12);
    }
    label(20730, Dlg, {18, 318, w - 36, 23}, e.notice.empty() ? tr("media.trim_hint") : e.notice, 12);
    label(20731, Dlg, {18, 343, w - 36, 25}, draft.embedded ? tr("media.no_duplicate") : utf8(draft.file), 11);
    button(
        20732,
        Dlg,
        {18, h - 60, 85, 33},
        tr("media.remove"),
        [this] {
            project.media().remove(media_editor.draft->id);
            media_selection = 0;
            media_open = false;
            media_change();
        },
        false,
        ready && draft.id,
        tr("media.keep_file"));
    button(20733, Dlg, {111, h - 60, 100, 33}, tr("media.relink"), [this] { pick_media({}, true); }, false, ready);
    button(20734, Dlg, {w - 211, h - 60, 86, 33}, tr("dialogs.cancel"), close);
    button(20735, Dlg, {w - 115, h - 60, 97, 33}, tr("media.apply"), [this] { apply_media_draft(); }, true, ready);
}
void App::media_lane(Box b, float label_width, float step, bool portrait) {
    auto& tracks = project.media().tracks();
    if (tracks.empty())
        return;
    auto id = panels.building;
    auto clip = project.media().find(media_selection);
    const auto key = clip ? clip->id : tracks.front().id;
    Widget w{20703, PanelScroll, Kind::Canvas, b};
    w.tip = tr("media.drag");
    auto pitch = [this, id, step, portrait, label_width](Box bounds) {
        auto& panel = panels.layout.panels.at(id);
        return panel.frame_span && panel.shown ? ((portrait ? bounds.h : bounds.w)-label_width)/panel.shown : step;
    };
    w.paint = [this, id, key, pitch, portrait, label_width](ui::Painter& p, Box b) {
        const float step = pitch(b);
        auto* t = project.media().find(key);
        if (!t || !project.sheet())
            return;
        auto& panel = panels.layout.panels.at(id);
        const auto c = ui::palette(scene().theme());
        p.box(b, c.background, 4);
        const auto lanes = t->sound_start ? 2 : 1;
        float cross = (portrait ? b.w : b.h) / lanes;
        auto segment = [&](float at, float size, int row) {
            return portrait ? Box{b.x + row * cross, b.y + at, cross - 1, size}
                            : Box{b.x + at, b.y + row * cross, size, cross - 1};
        };
        for (int i = 0; i < lanes; ++i) {
            const auto start = i ? *t->sound_start : t->start;
            auto frames = std::max(1., std::ceil(t->info.seconds * project.sheet()->data().general.fps) - t->trim);
            auto base = double(panel.page) + panel.pan.x;
            auto label = segment(0, label_width, i);
            glyph(p, label, i || !t->info.video() ? Glyph::Sound : Glyph::Movie, c.secondary, 14);
            auto total = portrait ? b.h : b.w;
            float a = float(std::max(double(label_width), label_width + (start - base) * step));
            float end = float(std::min(double(total), label_width + (start + frames - base) * step));
            if (end > a) {
                auto strip = segment(a, end - a, i);
                p.box(strip,
                      ui::Color::rgb(i || !t->info.video() ? 0x288875 : 0x496ca2,
                                     (i || !t->info.video() ? t->muted : !t->visible) ? .36f : .85f),
                      4);
                auto text = human(start) + "  " + (i ? tr("media.sound") : t->name);
                auto clipped = p.clipped(strip);
                if (portrait)
                    clipped.vertical_text(strip, text, ui::Color::rgb(0xffffff), 11);
                else
                    clipped.text({strip.x + 6, strip.y, strip.w - 6, strip.h}, text, ui::Color::rgb(0xffffff), 11);
            }
            float line = float(label_width + ((motion ? motion_frame : frame) + .5 - base) * step);
            if (line >= label_width && line < total)
                p.box(p.pixel_bounds(segment(line, 1, i)), ui::Color::rgb(0xff7c88));
        }
    };
    w.on_event = [this, key, pitch, portrait, label_width](auto& scene, Id id, const ui::Event& event) {
        using enum ui::Input;
        if (event.type == ui::Input::Cancel || event.type == Blur) {
            media_drag.reset();
            return;
        }
        auto bounds = scene.bounds(id);
        float at = portrait ? event.position.y - bounds.y : event.position.x - bounds.x;
        auto* t = project.media().find(key);
        if (!t)
            return;
        if (event.type == Down) {
            if (at < label_width || motion) {
                open_media(key);
                return;
            }
            bool sound = t->sound_start && (portrait ? event.position.x > bounds.x + bounds.w / 2
                                                     : event.position.y > bounds.y + bounds.h / 2);
            media_drag = MediaDrag{id, key, sound, at, sound ? *t->sound_start : t->start};
            return;
        }
        if (!media_drag || media_drag->control != id || media_drag->id != key)
            return;
        if (event.type != Move && event.type != Up)
            return;
        const float step = pitch(bounds);
        if (!(step>0)) return;
        const auto move = std::round((at - media_drag->axis) / step);
        if (move || media_drag->moved) {
            media_drag->moved = true;
            int value = int(std::clamp(media_drag->start + double(move), double(INT_MIN), double(INT_MAX)));
            MediaClip edit = *t;
            if (media_drag->sound)
                edit.sound_start = value;
            else
                edit.start = value;
            if (project.media().update(std::move(edit))) {
                composition.clear();
                scene.invalidate(id);
                redraw(20703);
            }
        }
        if (event.type == Up) {
            bool moved = media_drag->moved;
            media_drag.reset();
            if (!moved)
                open_media(key);
            else
                media_change();
        }
    };
    put(std::move(w));
}
} // namespace retas::studio
