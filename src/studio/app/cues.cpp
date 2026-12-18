#include "app.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>

namespace retas::studio {
namespace {
using ui::Align;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
constexpr const char* groups[]{"cue.dialogue", "cue.camera", "cue.direction", "cue.audio"};
constexpr const char* names[]{"cue.text", "cue.arrow", "cue.fade_in", "cue.fade_out", "cue.overlap"};
constexpr ScoreMotionKind kinds[]{ScoreMotionKind::Text,
                                  ScoreMotionKind::Arrow,
                                  ScoreMotionKind::FadeIn,
                                  ScoreMotionKind::FadeOut,
                                  ScoreMotionKind::Overlap};
constexpr unsigned lanes[]{16, 1, 2, 4};
constexpr ScoreLane visibility[]{
    ScoreLane::Camera, ScoreLane::KeyAnimation, ScoreLane::Inbetween, ScoreLane::Voice};
std::string native(const Bytes& data, NativePreferenceEncoding enc, bool voice = false) {
    auto end = data.end();
    if (voice) {
        end = data.begin() + std::min<std::size_t>(6, data.size());
        end = std::find(data.begin(), end, 0);
    }
    return decode_native_preference_text({data.begin(), end}, enc);
}
Bytes encode(std::string_view text, NativePreferenceEncoding enc) {
    if (text.find('\0') != text.npos)
        throw std::invalid_argument("cue.encoding");
    try {
        auto b = encode_native_preference_text(std::string(text), enc);
        if (b.size() <= 65535 && decode_native_preference_text(b, enc) == text)
            return b;
    } catch (const std::exception&) {
    }
    throw std::invalid_argument("cue.encoding");
}
std::vector<Bytes> phrases(std::string_view text, NativePreferenceEncoding enc) {
    std::vector<Bytes> values(1);
    // The delimiter advances one cell including an intentionally empty cell.
    // Split long lines on Unicode character boundaries before legacy encoding.
    while (!text.empty()) {
        if (text.front() == '|' || text.front() == '\n' || text.front() == '\r') {
            if (text.starts_with("\r\n"))
                text.remove_prefix(1);
            values.emplace_back();
            text.remove_prefix(1);
            continue;
        }
        if (text.size() > 1 && text.front() == '\\' && (text[1] == '|' || text[1] == '\\'))
            text.remove_prefix(1);
        std::size_t end = 1;
        while (end < text.size() && (std::uint8_t(text[end]) & 0xc0) == 0x80)
            ++end;
        auto bytes = encode(text.substr(0, end), enc);
        if (bytes.size() > 6)
            throw std::invalid_argument("cue.encoding");
        if (values.back().size() + bytes.size() > 6)
            values.emplace_back();
        auto& target = values.back();
        target.insert(target.end(), bytes.begin(), bytes.end());
        text.remove_prefix(end);
    }
    return values;
}
std::size_t kind_of(const ScoreMotionObject& m) {
    return std::ranges::find(kinds, m.kind()) - kinds;
}
bool covers(const ScoreMotionCommon& c, int frame) {
    return frame >= std::min(c.frame0, c.frame1) && frame <= std::max(c.frame0, c.frame1);
}
std::string describe(const ScoreMotionObject& o, NativePreferenceEncoding enc) {
    if (auto* text = std::get_if<ScoreTextAttributes>(&o.attributes)) {
        try {
            return native(text->text, enc);
        } catch (const std::exception&) {
        }
    }
    return tr(names[kind_of(o)]);
}
int position(const std::string& value, int count) {
    int f{};
    auto [p, error] = std::from_chars(value.data(), value.data() + value.size(), f);
    if (error != std::errc() || p != value.data() + value.size() || f < 1 || f > count)
        throw std::invalid_argument("xsheet.outside");
    return f - 1;
}
} // namespace
void App::show_cue(CuePage page, std::optional<std::size_t> item, bool create) {
    if (!project.sheet() || !xview.open || gesture || opening.valid() || motion)
        return;
    auto& s = *project.sheet();
    auto& draft = xview.cue.emplace();
    draft.serial = project_serial;
    draft.generation = s.state_generation();
    draft.page = page;
    draft.frame = std::min(xview.cursor.frame, xview.anchor.frame);
    draft.end = std::max(xview.cursor.frame, xview.anchor.frame);
    draft.first = std::to_string(draft.frame + 1);
    draft.last = std::to_string(draft.end + 1);
    try {
        if (page == CuePage::Camera) {
            auto& entries = s.typed_objects().motion;
            if (!item && !create) {
                for (std::size_t i = 0; i < entries.size(); ++i)
                    if (covers(entries[i].common, int(draft.frame))) {
                        item = i;
                        if (entries[i].common.field6 == 16)
                            break;
                    }
            }
            if (item) {
                const auto& row = entries.at(*item);
                auto& c = row.common;
                draft.index = item;
                draft.kind = unsigned(kind_of(row));
                auto at = std::ranges::find(lanes, c.field6);
                if (at == std::end(lanes))
                    throw std::invalid_argument("cue.unknown");
                draft.lane = unsigned(at - lanes);
                draft.first = std::to_string(std::int64_t(c.frame0) + 1);
                draft.last = std::to_string(std::int64_t(c.frame1) + 1);
                if (auto* text = std::get_if<ScoreTextAttributes>(&row.attributes))
                    draft.text = native(text->text, project.encoding());
                if (auto* arrow = std::get_if<ScoreArrowAttributes>(&row.attributes))
                    draft.width = std::max(0, arrow->field30);
            }
        } else if (page == CuePage::Direction) {
            draft.text = native(s.data().direction, project.encoding());
        } else if (page == CuePage::Dialogue) {
            for (auto f = draft.frame; f <= draft.end; ++f) {
                auto part = native(s.data().voice.at(f), project.encoding(), true);
                if (f != draft.frame)
                    draft.text.push_back('|');
                for (auto ch : part) {
                    if (ch == '|' || ch == '\\')
                        draft.text.push_back('\\');
                    draft.text.push_back(ch);
                }
            }
            if (draft.text.find_first_not_of('|') == std::string::npos)
                draft.text.clear();
        }
    } catch (const std::exception&) {
        draft.error = tr("cue.unknown");
        draft.read_only = true;
    }
    xview.dialog = true;
    xview.drag.reset();
    rebuild = true;
}
void App::edit_cue(bool erase) {
    if (!project.sheet() || !xview.cue)
        return;
    auto& d = *xview.cue;
    auto& sheet = *project.sheet();
    if (d.read_only || d.page == CuePage::Audio)
        return;
    if (project_serial != d.serial || sheet.state_generation() != d.generation) {
        d.error = tr("cue.changed");
        rebuild = true;
        return;
    }
    try {
        const auto& data = sheet.data();
        int first = position(d.first, data.general.frame_count), last = position(d.last, data.general.frame_count);
        if (d.page == CuePage::Dialogue) {
            auto values = erase ? std::vector<Bytes>(1) : phrases(d.text, project.encoding());
            if (last < first || values.size() > data.voice.size() - first)
                throw std::invalid_argument("xsheet.outside");
            if (!erase && values.size() > std::size_t(last - first + 1) && !d.overwrite) {
                for (auto i = std::size_t(last + 1); i < std::size_t(first) + values.size(); ++i)
                    if (data.voice.at(i)[0]) {
                        d.error = tr("cue.overwrite");
                        d.overwrite = true;
                        rebuild = true;
                        return;
                    }
            }
            values.resize(std::max(values.size(), std::size_t(last - first + 1)));
            sheet.write_voice(first, values);
            if (data.general.visibility.size() > 2)
                sheet.set_lane_visible(ScoreLane::Voice, true);
        } else if (d.page == CuePage::Camera) {
            if (erase)
                sheet.edit_motion(d.index, {});
            else {
                if (d.kind >= std::size(kinds) || d.lane >= std::size(lanes))
                    throw std::invalid_argument("cue.unknown");
                ScoreMotionObject obj;
                if (d.index)
                    obj = sheet.typed_objects().motion.at(*d.index);
                auto& c = obj.common;
                bool retarget = !d.index || c.field6 != lanes[d.lane];
                c.kind_flags = std::uint16_t((c.kind_flags & 0x3000) | std::uint16_t(kinds[d.kind]));
                c.frame0 = first;
                c.frame1 = last;
                c.field6 = std::uint16_t(lanes[d.lane]);
                if (retarget) {
                    c.field8 = c.field_c = (d.lane == 1 || d.lane == 2) ? int(xview.cursor.track) : 0;
                    c.x0 = 2;
                    c.x1 = d.lane == 0 ? 190 : 30;
                    c.y0 = 0;
                    c.y1 = 13;
                }
                if (obj.kind() == ScoreMotionKind::Text) {
                    if (d.text.empty())
                        throw std::invalid_argument("cue.required");
                    if (!std::holds_alternative<ScoreTextAttributes>(obj.attributes))
                        obj.attributes = ScoreTextAttributes{0xffffff, 0, 1, 12, {}, {}};
                    std::get<ScoreTextAttributes>(obj.attributes).text = encode(d.text, project.encoding());
                } else if (obj.kind() == ScoreMotionKind::Arrow) {
                    if (!std::holds_alternative<ScoreArrowAttributes>(obj.attributes))
                        obj.attributes = ScoreArrowAttributes{4, 1, 0, {}};
                    std::get<ScoreArrowAttributes>(obj.attributes).field30 = int(d.width);
                } else
                    obj.attributes = std::monostate{};
                sheet.edit_motion(d.index, std::move(obj));
                auto lane = visibility[d.lane];
                if (data.general.visibility.size() > std::size_t(lane))
                    sheet.set_lane_visible(lane, true);
            }
        } else if (d.page == CuePage::Direction) {
            auto note = erase ? Bytes{} : encode(d.text, project.encoding());
            if (note != data.direction)
                sheet.set_direction(std::move(note), data.direction_mode.value_or(0));
        }
        xview.cue.reset();
        xview.dialog = false;
        auto place = xview.cursor;
        place.frame = std::size_t(first);
        focus_cell(place);
        xview.error = tr("cue.saved");
        rebuild = true;
    } catch (const std::exception& e) {
        const std::string_view code = e.what();
        d.error = tr(code.starts_with("cue.") || code == "xsheet.outside" ? code : "cue.failed");
        rebuild = true;
    }
}
void App::cue_columns(ui::Painter& p, ui::Rect b, float step, std::size_t from, std::size_t count) {
    if (!project.sheet())
        return;
    const auto& score = *project.sheet();
    const auto& data = score.data();
    const auto& tracks = project.media().tracks();
    auto palette = ui::palette(scene().theme());
    const float voice = b.w * .34f, camera = b.w * .44f, audio = b.w - voice - camera;
    p.text({b.x, b.y, b.w, 25}, tr("cue.title"), palette.ink, 13, Align::Center);
    p.box({b.x, b.y + 24, b.w, 2}, palette.secondary);
    auto title = [&](float left, float width, const char* key) {
        p.box({b.x + left, b.y + 26, 1, b.h - 26}, palette.edge);
        p.text({b.x + left, b.y + 26, width, 27}, tr(key), palette.ink, 12, Align::Center);
    };
    title(0, voice, "cue.dialogue");
    title(voice, camera, "cue.camera");
    title(voice + camera, audio, "cue.audio");
    const ScoreObjects* objects{};
    try {
        objects = &score.typed_objects();
    } catch (const std::exception&) {
    }
    const auto fps = data.general.fps;
    const auto sound = native_audio();
    std::vector<const ScoreMotionObject*> active(count);
    std::vector<unsigned> extras(count);
    if (objects)
        for (auto& obj : objects->motion) {
            const auto& c = obj.common;
            int first = std::max<int>(int(from), std::min(c.frame0, c.frame1));
            int last = std::min<int>(int(from + count) - 1, std::max(c.frame0, c.frame1));
            for (int f = first; f <= last; ++f) {
                auto& slot = active[f - from];
                if (slot)
                    ++extras[f - from];
                if (!slot || c.frame0 == f)
                    slot = &obj;
            }
        }
    for (std::size_t i = 0; i < count && i + from < data.voice.size(); ++i) {
        auto f = i + from;
        auto y = b.y + 54 + step * i;
        if (data.voice[f][0]) {
            std::string line;
            try {
                line = native(data.voice[f], project.encoding(), true);
            } catch (const std::exception&) {
                line = "…";
            }
            p.text({b.x + 2, y, voice - 4, step}, line, palette.ink, 13, Align::Center);
        }
        if (auto obj = active[i]) {
            auto& c = obj->common;
            const float x = b.x + voice + 4;
            auto color = palette.accent;
            color.a = .15f;
            p.box({x, y + 1, camera - 7, step - 2}, color, 3);
            p.box({x, y, 2, step}, palette.accent);
            bool label = f == std::size_t(std::min(c.frame0, c.frame1)) || !i || active[i - 1] != obj;
            if (label) {
                auto value = describe(*obj, project.encoding());
                if (extras[i])
                    value += "  +" + std::to_string(extras[i]);
                p.text({x + 5, y, camera - 13, step}, value, palette.ink, 12);
            } else if (f == std::size_t(std::max(c.frame0, c.frame1)))
                p.text({x + 5, y, camera - 13, step}, c.frame0 > c.frame1 ? "↑" : "↓", palette.accent, 14);
        }
        unsigned playing = 0, muted = 0;
        for (const auto& clip : tracks) {
            if (!clip.info.audio || !clip.position(f, fps, true))
                continue;
            if (clip.muted || clip.gain <= 0)
                ++muted;
            else
                ++playing;
        }
        if (sound && sound->at(f, fps, true)) {
            p.box({b.x + b.w - audio + 5, y, 3, step}, palette.secondary, 1);
        }
        if (playing || muted) {
            const float x = b.x + b.w - audio + 11;
            auto tint = playing ? palette.accent : palette.secondary;
            p.box({x, y, 3, step}, tint, 1);
            if (playing + muted > 1 || !i || f == xview.cursor.frame || f % fps == 0)
                p.text(
                    {x + 4, y, audio - 16, step}, playing ? std::to_string(playing) : "–", tint, 11, Align::Center);
        }
    }
}
void App::motion_cues(ui::Painter& painter, ui::Rect screen, std::size_t at) {
    auto* s = project.sheet();
    if (!s || at >= s->data().voice.size())
        return;
    const auto& data = s->data();
    auto badge = [&](const std::string& message, bool above) {
        if (message.empty())
            return;
        const auto w = std::min(screen.w - 16, std::max(112.f, float(message.size()) * 9 + 30));
        if (w <= 0)
            return;
        const ui::Rect tag{screen.x + (screen.w - w) / 2, above ? screen.y + 8 : screen.y + screen.h - 42, w, 32};
        painter.box(tag, Color::rgb(0x161c27, .84f), 9);
        painter.text(tag.inset(4), message, Color::rgb(0xffffff), 15, Align::Center);
    };
    if (data.general.visibility.size() > 2 && data.general.visibility[2]) {
        auto f = at;
        while (f && !data.voice[f][0])
            --f;
        if (data.voice[f][0])
            try {
                badge(native(data.voice[f], project.encoding(), true), false);
            } catch (const std::exception&) {
            }
    }
    if (data.general.visibility.size() > 4 && data.general.visibility[4])
        try {
            std::string instructions;
            for (auto& obj : s->typed_objects().motion) {
                if (obj.common.field6 != 16 || !covers(obj.common, int(at)))
                    continue;
                if (!instructions.empty())
                    instructions += "   ·   ";
                instructions += describe(obj, project.encoding());
            }
            badge(instructions, true);
        } catch (const std::exception&) {
        }
}
void App::cue_dialog(ui::Rect screen) {
    if (!xview.cue || !project.sheet()) {
        xview.dialog = false;
        xview.cue.reset();
        return;
    }
    auto& draft = *xview.cue;
    auto& sheet = *project.sheet();
    const auto w = std::min(680.f, screen.w - 24), h = std::min(480.f, screen.h - 24);
    const auto full = w - 48;
    const auto close = [this] {
        xview.cue.reset();
        xview.dialog = false;
        rebuild = true;
    };
    Widget dialog{Dlg, 0, Kind::Modal, {screen.x + (screen.w - w) / 2, screen.y + (screen.h - h) / 2, w, h}, 34};
    dialog.translucent = preferences_.placement != GlassPlacement::Off;
    dialog.radius = 18;
    dialog.on_event = [close](auto&, Id, const auto& event) {
        if (event.type == ui::Input::Dismiss)
            close();
    };
    put(std::move(dialog));
    label(15400, Dlg, {19, 9, w - 200, 32}, tr("cue.title"), 18);
    button(
        15401,
        Dlg,
        {w - 189, 11, 137, 30},
        tr("cue.show"),
        [this] {
            xview.show_cues = !xview.show_cues;
            rebuild = true;
        },
        xview.show_cues);
    icon(15402, Dlg, {w - 46, 10, 32, 32}, Glyph::Close, tr("dialogs.cancel"), close);
    auto segment = (w - 34) / 4;
    for (int i = 0; i < 4; ++i)
        button(
            15403 + i,
            Dlg,
            {17 + i * segment, 51, segment - 4, 35},
            tr(groups[i]),
            [this, i] { show_cue(CuePage(i)); },
            draft.page == CuePage(i));
    constexpr Id group = 15407;
    put({group, Dlg, Kind::Group, {18, 97, w - 23, h - 185}});
    float y = 3;
    const auto apply = [this] { edit_cue(); };
    auto input = [&](Id id, const char* key, std::string CueDraft::* field, ui::Rect r) {
        Widget entry{id, group, Kind::TextField, r, 0, draft.*field};
        entry.enabled = !draft.read_only;
        entry.accessible_name = tr(key);
        entry.on_event = [this, field, apply](auto& tree, Id key, const ui::Event& e) {
            if (!xview.cue)
                return;
            if (e.type == ui::Input::Change) {
                auto& d = *xview.cue;
                d.*field = tree.get(key).text;
                d.error.clear();
                d.overwrite = false;
                if (tree.contains(15419))
                    tree.set_text(15419, "");
            } else if (e.type == ui::Input::Action)
                apply();
        };
        put(std::move(entry));
    };
    if (draft.page == CuePage::Camera) {
        std::vector<std::string> entries{tr("cue.add")};
        if (!draft.read_only)
            for (auto& m : sheet.typed_objects().motion) {
                auto& c = m.common;
                entries.push_back(std::to_string(std::int64_t(c.frame0) + 1) + "–" +
                                  std::to_string(std::int64_t(c.frame1) + 1) + "   " +
                                  describe(m, project.encoding()));
            }
        dropdown(15408,
                 group,
                 {0, y, full, 34},
                 std::move(entries),
                 draft.index && !draft.read_only ? *draft.index + 1 : 0,
                 [this](auto n) {
                     if (n)
                         show_cue(CuePage::Camera, n - 1);
                     else
                         show_cue(CuePage::Camera, {}, true);
                 });
        y += 43;
        std::vector<std::string> kinds;
        for (auto name : names)
            kinds.push_back(tr(name));
        dropdown(15409, group, {0, y, full * .48f, 32}, std::move(kinds), draft.kind, [this](auto i) {
            xview.cue->kind = unsigned(i);
            rebuild = true;
        });
        dropdown(15410,
                 group,
                 {full * .5f, y, full * .5f, 32},
                 {tr("cue.camera"), tr("inspector.key_animation"), tr("inspector.inbetween"), tr("cue.dialogue")},
                 draft.lane,
                 [this](auto i) { xview.cue->lane = unsigned(i); });
        y += 42;
    }
    if (draft.page == CuePage::Camera || draft.page == CuePage::Dialogue) {
        const auto f = full / 2;
        const auto caption = std::min(84.f, f * .46f);
        label(15411, group, {0, y, caption, 34}, tr("cue.first"));
        label(15412, group, {f + 3, y, caption, 34}, tr("cue.last"));
        input(15413, "cue.first", &CueDraft::first, {caption, y, f - caption - 9, 34});
        input(15414, "cue.last", &CueDraft::last, {f + 3 + caption, y, f - 3 - caption, 34});
        y += 43;
    }
    if (draft.page == CuePage::Audio) {
        button(15415, group, {0, y, full, 37}, tr("media.title"), [this, close] {
            close();
            open_media();
        });
        y += 46;
        if (auto& binding = sheet.sound_binding(); binding) {
            label(15416, group, {0, y, full, 29}, tr("cue.bound") + "  " + utf8(binding->path.filename()));
            y += 34;
            button(15417, group, {0, y, full, 32}, tr("cue.bind"), [this, close, path = binding->path] {
                close();
                auto& clips = project.media().tracks();
                auto it = std::ranges::find(clips, path, &MediaClip::file);
                if (it == clips.end())
                    pick_media(path);
                else
                    open_media(it->id);
            });
            y += 40;
        }
        for (auto& clip : project.media().tracks())
            if (clip.info.audio) {
                auto start = std::int64_t(clip.sound_start.value_or(clip.start)) + 1;
                auto text = std::to_string(start) + "   " + clip.name + "   " +
                            (clip.muted ? tr("media.muted") : std::to_string(std::lround(clip.gain * 100)) + "%");
                button(dynamic_id++, group, {0, y, full, 32}, std::move(text), [this, id = clip.id, close] {
                    close();
                    open_media(id);
                });
                y += 39;
            }
    } else if (draft.page != CuePage::Camera || draft.kind == 0) {
        auto text = groups[unsigned(draft.page)];
        label(15415, group, {0, y, full, 23}, tr(text));
        input(15416, text, &CueDraft::text, {0, y + 26, full, 37});
        y += 68;
        if (draft.page == CuePage::Dialogue) {
            label(15417, group, {0, y, full, 27}, tr("cue.split"), 12);
            label(15418, group, {0, y + 27, full, 27}, tr("cue.range"), 12);
            y += 59;
        }
    } else if (draft.kind == 1) {
        label(15416, group, {0, y, full * .37f, 30}, tr("cue.width") + "   " + std::to_string(draft.width));
        slider(15417,
               group,
               {full * .4f, y, full * .6f, 32},
               1,
               std::max(12u, draft.width),
               draft.width,
               [this](auto v) {
                   xview.cue->width = unsigned(std::lround(v));
                   scene().set_text(15416, tr("cue.width") + "   " + std::to_string(xview.cue->width));
               });
        y += 44;
    }
    scene().set_vertical_scroll(group, y, 0);
    label(15419, Dlg, {18, h - 82, w - 36, 29}, draft.error, 12);
    if (draft.page != CuePage::Audio) {
        if (draft.page != CuePage::Camera || draft.index)
            button(
                15420,
                Dlg,
                {17, h - 49, std::min(w * .28f, 115.f), 34},
                tr(draft.page == CuePage::Camera ? "cue.remove" : "cue.clear"),
                [this] { edit_cue(true); },
                false,
                !draft.read_only);
        button(15422,
               Dlg,
               {w - 122, h - 49, 105, 34},
               tr(draft.overwrite ? "cue.replace" : "cue.apply"),
               apply,
               true,
               !draft.read_only);
    }
    button(15421,
           Dlg,
           {w - (draft.page == CuePage::Audio ? 122 : 236), h - 49, 105, 34},
           tr(draft.page == CuePage::Audio ? "cue.close" : "dialogs.cancel"),
           close);
}
} // namespace retas::studio
