#include "app.hpp"
#include "../project/labels.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using ui::Id;
using Box = ui::Rect;
using ui::Kind;
using ui::Widget;
constexpr Id pane = 27805;

std::vector<std::string> role_names() {
    std::vector<std::string> names;
    for (unsigned i = 0; i < film_stage_count; ++i)
        names.push_back(stage_title(FilmStage(i)));
    return names;
}
std::string assignee(const Project& p, const FilmVersion& item) {
    if (!item.person.empty() && p.production())
        for (const auto& who : p.production()->people())
            if (who.id == item.person)
                return who.name;
    return item.name.empty() ? tr("versions.unassigned") : item.name;
}
std::string film_name(const Drawing& drawing) {
    auto type =
        drawing.bank ? stage_title(*drawing.bank == ScoreBank::Derived ? FilmStage::Animation : FilmStage::Key) : "";
    return type.empty() ? drawing.name : type + "  " + drawing.track + "  ·  " + drawing.name;
}
using Source = VersionAssignment::Source;
const Drawing* candidate_film(const Project& project, DrawingId id) {
    const auto films = project.drawings();
    auto found = std::ranges::find(films, id, &Drawing::id);
    return found != films.end() && !found->pinned ? &*found : nullptr;
}
std::string track_caption(const Drawing& d) {
    const auto group = !d.bank ? "cut.other_film" : *d.bank == ScoreBank::Primary ? "film.key" : "film.inbetween";
    return tr(group) + "  ·  " + d.track;
}
std::string role_track(const FilmTrack& t) {
    const auto group = !t.bank ? "cut.other_film" : *t.bank == ScoreBank::Primary ? "film.key" : "film.inbetween";
    return tr(group) + "  ·  " + t.name;
}
DrawingId suggest_film(const Project& p, DrawingId fixed, DrawingId preferred = 0, std::optional<FilmTrack> only = {}) {
    const auto* base = candidate_film(p, fixed);
    int best = -1;
    DrawingId result{};
    for (const auto& d : p.drawings()) {
        if (d.pinned || d.id == fixed || (only && (d.bank != only->bank || d.track != only->name)))
            continue;
        if (preferred == d.id)
            return d.id;
        int score = 0;
        if (base) {
            if (!base->number.empty() && d.number == base->number)
                score += 4;
            if (base->track != d.track)
                score += 2;
            if (base->bank != d.bank)
                ++score;
        }
        if (score > best) {
            best = score;
            result = d.id;
        }
    }
    return result;
}
}  // namespace
void App::assign_track_role(FilmTrack source) {
    if (source.name.empty() || motion || playing || gesture || opening.valid() || dialog || file_view.organizing())
        return;
    auto& edit = revisions.track_edit.emplace();
    edit.source = std::move(source);
    if (auto it = project.track_roles().find(edit.source); it != project.track_roles().end())
        edit.role = it->second;
    else {
        edit.role.stage = edit.source.bank == ScoreBank::Derived ? FilmStage::Animation : FilmStage::Key;
        edit.role.by_number = !project.film_column(edit.source);
    }
    rebuild = true;
}
void App::apply_track_role(bool clear) {
    if (!revisions.track_edit || motion || gesture || opening.valid() || file_view.organizing())
        return;
    auto& edit = *revisions.track_edit;
    try {
        project.assign_track(edit.source, clear ? std::nullopt : std::optional(edit.role));
        auto notice = role_track(edit.source) + "  ·  " + (clear ? tr("roles.cleared") : stage_title(edit.role.stage));
        if (!clear && edit.role.target)
            notice += "  →  " + role_track(*edit.role.target);
        revisions.track_edit.reset();
        if (file_view.open)
            file_view.status = notice;
        if (project.following() && !unbound && project.sheet() && bank == ScoreBank::Derived)
            project.follow_original(true);
        autosave.check_edit = true;
        liquid.pages.tracks.reset();
        refresh_light();
        message(notice);
    } catch (const std::exception& e) {
        if (revisions.track_edit)
            revisions.track_edit->error = tr(e.what());
        else
            message(tr(e.what()));
        rebuild = true;
    }
}
void App::track_role_dialog(Box viewport) {
    auto& edit = *revisions.track_edit;
    const float w = std::min(562.f, viewport.w - 20), h = std::min(460.f, viewport.h - 20);
    auto close = [this] {
        revisions.track_edit.reset();
        rebuild = true;
    };
    Widget panel{Dlg, 0, Kind::Modal, {(viewport.w - w) / 2, (viewport.h - h) / 2, w, h}, 50};
    panel.radius = 16;
    panel.translucent = preferences_.placement != GlassPlacement::Off;
    panel.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(std::move(panel));
    label(28430, Dlg, {16, 8, w - 63, 32}, tr("roles.title") + "  ·  " + role_track(edit.source), 17);
    icon(28431, Dlg, {w - 46, 7, 32, 32}, Glyph::Close, tr("dialogs.cancel"), close);
    const float width = w - 32;
    constexpr std::array roles{FilmStage::Key,       FilmStage::Supervisor, FilmStage::Chief,    FilmStage::Cover,
                               FilmStage::Direction, FilmStage::Layout,     FilmStage::Animation};
    for (unsigned i = 0; i < roles.size(); ++i) {
        const auto stage = roles[i];
        const auto step = (width + 6) / (i < 4 ? 4 : 3);
        button(
            28432 + i, Dlg, {16 + step * (i % 4), 47.f + 38 * (i / 4), step - 6, 32}, stage_title(stage),
            [this, stage] {
                revisions.track_edit->role.stage = stage;
                revisions.track_edit->error.clear();
                rebuild = true;
            },
            edit.role.stage == stage);
    }
    std::vector<FilmTrack> tracks;
    std::vector<std::string> captions{tr("roles.self")};
    auto include = [&](FilmTrack key) {
        if (key.name.empty() || key == edit.source || std::ranges::find(tracks, key) != tracks.end())
            return;
        captions.push_back(role_track(key));
        tracks.push_back(std::move(key));
    };
    if (project.sheet())
        for (auto which : {ScoreBank::Primary, ScoreBank::Derived})
            for (std::size_t i = 0; i < layers(project.sheet()->data(), which).size(); ++i)
                include(project.film_track(which, i));
    for (const auto& d : project.drawings())
        if (!d.pinned)
            include({d.bank, d.track});
    std::size_t selected{};
    if (edit.role.target) {
        include(*edit.role.target);
        selected = 1 + std::size_t(std::ranges::find(tracks, *edit.role.target) - tracks.begin());
    }
    label(28439, Dlg, {16, 127, 98, 32}, tr("roles.target"));
    dropdown(28440, Dlg, {114, 126, width - 98, 34}, std::move(captions), selected,
             [this, tracks = std::move(tracks)](std::size_t i) {
                 auto& v = *revisions.track_edit;
                 v.role.target = i ? std::optional(tracks.at(i - 1)) : std::nullopt;
                 if (!project.film_column(v.source) || (v.role.target && !project.film_column(*v.role.target)))
                     v.role.by_number = true;
                 v.error.clear();
                 rebuild = true;
             });
    const bool linked = edit.role.target.has_value();
    const auto half = (width - 6) / 2;
    for (int i = 0; i < 2; ++i)
        button(
            28441 + i, Dlg, {16 + (half + 6) * i, 169, half, 32}, tr(i ? "roles.number" : "roles.frame"),
            [this, i] {
                revisions.track_edit->role.by_number = i != 0;
                revisions.track_edit->error.clear();
                rebuild = true;
            },
            linked && edit.role.by_number == bool(i),
            linked && (i || (project.film_column(edit.source) && project.film_column(*edit.role.target))));
    const auto pairs = project.track_pairs(edit.source, edit.role);
    const auto hint = !edit.error.empty() ? edit.error
                      : !linked           ? tr("roles.selfHint")
                      : pairs.empty()     ? tr("roles.empty")
                                          : tr("roles.matches") + " " + std::to_string(pairs.size()) + "  ·  " +
                                            role_track(*edit.role.target) + "  ←  " + role_track(edit.source);
    label(28443, Dlg, {16, 206, width, 28}, hint, 12);
    const auto height = std::max(10.f, h - 295);
    constexpr Id body = 28444;
    put({body, Dlg, Kind::Group, {16, 237, width, height}});
    std::size_t count{};
    auto line = [&](std::string text) {
        label(dynamic_id++, body, {6, float(count++ * 27), width - 22, 26}, text, 12);
    };
    if (linked) {
        for (const auto& pair : pairs) {
            const auto prefix =
                edit.role.by_number ? "" : std::to_string(pair.first + 1) + "–" + std::to_string(pair.last + 1) + "   ";
            line(prefix + project.drawing(pair.owner).name + "  ←  " + project.drawing(pair.image).name);
        }
    } else {
        for (const auto& d : project.drawings())
            if (!d.pinned && d.track == edit.source.name && d.bank == edit.source.bank)
                line(d.name + "    ·    " + stage_title(edit.role.stage));
    }
    scene().set_vertical_scroll(body, count * 27, 0, 27);
    button(
        28445, Dlg, {16, h - 46, std::min(120.f, w - 237), 34}, tr("roles.clear"), [this] { apply_track_role(true); },
        false, project.track_roles().contains(edit.source));
    button(28446, Dlg, {w - 210, h - 46, 88, 34}, tr("dialogs.cancel"), close);
    button(28447, Dlg, {w - 114, h - 46, 98, 34}, tr("roles.apply"), [this] { apply_track_role(false); }, true);
}
void paint_version_marks(ui::Painter& p, Box b, const Project& project, DrawingId id, bool source) {
    if (!id || (project.film_versions().empty() && project.track_roles().empty()))
        return;
    std::array<bool, film_stage_count> roles{};
    if (auto role = project.track_stage(project.drawing(id)))
        roles[unsigned(*role)] = true;
    for (const auto& link : project.film_versions())
        if ((source ? link.image : link.owner) == id && assignable_stage(link.stage))
            roles[unsigned(link.stage)] = true;
    auto count = std::ranges::count(roles, true);
    if (!count)
        return;
    float height = (b.h - 4) / count;
    float y = b.y + 2;
    for (unsigned i = 0; i < roles.size(); ++i)
        if (roles[i]) {
            p.box({b.x + 2, y, 3, std::max(1.f, height - 1)}, ui::Color::rgb(stage_color(FilmStage(i))), 1.5f);
            y += height;
        }
}
void App::assign_version_from(DrawingId image, fs::path file) {
    if (motion || gesture || dialog || opening.valid() || file_view.organizing() || revisions.inserting.valid())
        return;
    VersionAssignment draft;
    draft.choose_owner = true;
    if (auto* d = candidate_film(project, image)) {
        draft.image = image;
        if (auto role = project.track_stage(*d))
            draft.stage = *role;
        else if (auto role = film_stage(*d, preferences_.liquid);
                 role == FilmStage::Chief || role == FilmStage::Direction)
            draft.stage = role;
    } else if (!image && !file.empty()) {
        draft.file = std::move(file);
        draft.source = Source::File;
    } else {
        return;
    }
    auto preferred = version_owner();
    if (file_view.open && file_view.split) {
        const auto& other = file_view.pane(!file_view.right);
        if (other.count() == 1)
            for (const auto& film : project.drawings())
                if (!film.pinned && film.document->path == project.root() / other.directory / other.selected) {
                    preferred = film.id;
                    break;
                }
    }
    draft.owner = suggest_film(project, image, preferred);
    if (!draft.owner) {
        message(tr("versions.needOther"));
        return;
    }
    revisions.assignment = std::move(draft);
    rebuild = true;
}
void App::assign_version_at(Placement at, FilmStage stage) {
    if (!project.sheet() || motion || playing || gesture || dialog || opening.valid() || revisions.inserting.valid() ||
        !assignable_stage(stage))
        return;
    const auto& rows = layers(project.sheet()->data(), at.bank);
    if (at.track >= rows.size() || at.frame >= rows[at.track].cells.size())
        return;
    const auto owner = project.resolve(at.bank, at.track, at.frame);
    if (!owner)
        return;
    VersionAssignment draft;
    draft.cell = at;
    draft.owner = *owner;
    draft.stage = stage;
    draft.image = suggest_film(project, *owner);
    if (!draft.image)
        draft.source = Source::Blank;
    revisions.assignment = std::move(draft);
    rebuild = true;
}
void App::apply_version_assignment() {
    if (!revisions.assignment || dialog || motion || playing || gesture || opening.valid() ||
        revisions.inserting.valid() || file_view.organizing())
        return;
    auto& draft = *revisions.assignment;
    try {
        if (draft.cell) {
            auto [which, row, at] = *draft.cell;
            if (!project.sheet() || row >= layers(project.sheet()->data(), which).size() ||
                at >= std::size_t(project.sheet()->data().general.frame_count) ||
                project.resolve(which, row, at) != draft.owner)
                throw std::invalid_argument("timing.stale");
        }
        if (!candidate_film(project, draft.owner))
            throw std::invalid_argument("versions.invalid");
        if (draft.source == Source::File) {
            if (draft.file.empty())
                throw std::invalid_argument("versions.invalid");
            import_version(0, draft.owner, draft.stage, draft.file);
            revisions.assignment.reset();
            message(tr("versions.importing"));
            return;
        }
        const bool blank = draft.source == Source::Blank;
        if (!blank && !candidate_film(project, draft.image))
            throw std::invalid_argument("versions.invalid");
        auto id = blank ? project.new_correction(draft.owner, draft.stage)
                        : project.bind_film(draft.owner, draft.image, draft.stage);
        const auto image = project.film_version(id)->image;
        const auto status = stage_title(draft.stage) + "  ·  " + project.drawing(draft.owner).name + "  ←  " +
                            project.drawing(image).name;
        revisions.assignment.reset();
        autosave.check_edit = true;
        if (blank) {
            if (xview.open)
                toggle_sheet();
            light_hidden = false;
            activate(image);
            if (mode == Mode::PaintMan)
                mode_change(Mode::Stylos);
            refresh_light();
        }
        if (file_view.open)
            file_view.status = status;
        message(status);
    } catch (const std::exception& e) {
        if (revisions.assignment)
            revisions.assignment->error = tr(e.what());
        else
            message(tr(e.what()));
    }
    rebuild = true;
}
void App::version_assignment_dialog(Box viewport) {
    auto& v = *revisions.assignment;
    const float w = std::min(586.f, viewport.w - 18), h = std::min(425.f, viewport.h - 18);
    const auto close = [this] {
        revisions.assignment.reset();
        rebuild = true;
    };
    Widget panel{Dlg, 0, Kind::Modal, {(viewport.w - w) / 2, (viewport.h - h) / 2, w, h}, 50};
    panel.radius = 16;
    panel.translucent = preferences_.placement != GlassPlacement::Off;
    panel.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(std::move(panel));
    auto title = tr("versions.assign");
    if (v.cell)
        title += "  ·  " + tr("versions.frame") + " " + std::to_string(v.cell->frame + 1);
    label(28400, Dlg, {16, 7, w - 65, 34}, title, 17);
    icon(28401, Dlg, {w - 45, 7, 32, 32}, Glyph::Close, tr("dialogs.cancel"), close);
    constexpr Id body = 28402;
    const auto inner = w - 38;
    put({body, Dlg, Kind::Group, {15, 46, w - 29, h - 101}});
    const float cards = std::max(78.f, h - 269);
    auto card = [&](Id id, float x, DrawingId film, const std::string& heading, std::string text) {
        Widget view{id, body, Kind::Canvas, {x, 0, (inner - 10) / 2, cards}};
        if (auto* d = candidate_film(project, film)) {
            text = track_caption(*d) + "  ·  " + d->name;
            request(film, true, true);
        }
        ui::Picture external;
        if (!film && v.source == Source::File) {
            auto found = browser_images.loaded.find({v.file, 0, VersionAssignment::preview_edge});
            if (found != browser_images.loaded.end())
                external = found->second.picture;
        }
        view.accessible_name = view.tip = heading + "  " + text;
        view.paint = [this, heading, text, film, external, owner = v.owner, blank = v.source == Source::Blank && !film,
                      color = stage_color(v.stage)](auto& p, Box b) {
            const auto c = ui::palette(scene().theme());
            p.box(b, c.background, 8, c.edge, 1);
            p.box({b.x + 10, b.y + 10, 7, 7}, ui::Color::rgb(color), 3.5f);
            p.text({b.x + 23, b.y + 2, b.w - 30, 23}, heading, c.secondary, 12);
            const Box area{b.x + 5, b.y + 24, b.w - 10, b.h - 51};
            auto thumb = film ? preview_hint(film) : external;
            if (!thumb && film) {
                auto it = cache.find(film);
                if (it != cache.end() && project.current(it->second.key))
                    thumb = it->second.picture;
            }
            if (thumb) {
                p.image(fit(area, thumb->width, thumb->height), thumb);
            } else if (blank) {
                const auto& base = project.drawing(owner).document->data.base;
                p.box(fit(area, base.width(), base.height()), ui::Color::rgb(0xffffff), 1);
                glyph(p, area, Glyph::Pen, c.secondary, 21);
            } else {
                p.text(area, tr("sheet_panels.preparing_preview"), c.secondary, 12, ui::Align::Center);
            }
            p.text({b.x + 9, b.y + b.h - 26, b.w - 18, 23}, text, c.ink, 13, ui::Align::Center);
        };
        put(std::move(view));
    };
    card(28403, 0, v.owner, tr("versions.target"), tr("versions.needFilm"));
    card(28404, (inner + 10) / 2, v.source == Source::Film ? v.image : 0, stage_title(v.stage),
         v.source == Source::Blank  ? tr("versions.blankDrawing")
         : v.source == Source::File ? utf8(v.file.filename())
                                    : tr("versions.candidate"));
    float y = cards + 9;
    constexpr std::array roles{FilmStage::Supervisor, FilmStage::Chief, FilmStage::Direction};
    const auto width = (inner - 18) / 4;
    for (std::size_t i = 0; i < roles.size(); ++i)
        button(
            28405 + i, body, {i * (width + 6), y, width, 32}, stage_title(roles[i]),
            [this, role = roles[i]] {
                revisions.assignment->stage = role;
                rebuild = true;
            },
            v.stage == roles[i]);
    constexpr std::array others{FilmStage::Layout, FilmStage::Key, FilmStage::Animation, FilmStage::Cover};
    std::vector<std::string> more{tr("versions.other")};
    std::size_t selected{};
    for (auto role : others) {
        if (v.stage == role)
            selected = more.size();
        more.push_back(stage_title(role));
    }
    dropdown(28408, body, {3 * (width + 6), y, width, 32}, std::move(more), selected, [this, others](std::size_t i) {
        if (i)
            revisions.assignment->stage = others.at(i - 1);
        rebuild = true;
    });
    y += 41;
    const bool reverse = v.choose_owner;
    if (reverse) {
        label(28409, body, {2, y, inner, 32}, tr("versions.pickTarget"), 13);
    } else {
        auto change = [this](Source source) {
            revisions.assignment->source = source;
            revisions.assignment->error.clear();
            rebuild = true;
        };
        const auto third = (inner - 12) / 3;
        button(
            28410, body, {0, y, third, 32}, tr("versions.projectFilm"), [change] { change(Source::Film); },
            v.source == Source::Film, v.image != 0);
        button(
            28411, body, {third + 6, y, third, 32}, tr("versions.import"),
            [this, change] {
                if (dialog)
                    return;
                dialog = true;
                window->open_file([this, change, serial = project_serial](std::string path) {
                    dialog = false;
                    if (serial != project_serial || !revisions.assignment || path.empty())
                        return;
                    revisions.assignment->file = path_of(path);
                    change(Source::File);
                });
            },
            v.source == Source::File);
        button(
            28412, body, {2 * (third + 6), y, third, 32}, tr("versions.blankDrawing"),
            [change] { change(Source::Blank); }, v.source == Source::Blank);
    }
    y += 41;
    const auto fixed = reverse ? v.image : v.owner;
    const auto chosen = reverse ? v.owner : v.image;
    if (reverse || v.source == Source::Film) {
        std::vector<FilmTrack> groups;
        std::vector<std::string> tracks, names;
        std::vector<DrawingId> ids;
        std::size_t group{}, member{};
        const auto* current = candidate_film(project, chosen);
        for (const auto& d : project.drawings()) {
            if (d.pinned || d.id == fixed)
                continue;
            FilmTrack key{d.bank, d.track};
            if (std::ranges::find(groups, key) == groups.end()) {
                tracks.push_back(track_caption(d));
                groups.push_back(key);
            }
            if (!current || current->track != d.track || current->bank != d.bank)
                continue;
            if (chosen == d.id) {
                member = ids.size();
                group = std::size_t(std::ranges::find(groups, key) - groups.begin());
            }
            names.push_back(d.number.empty() ? d.name : d.number + "  ·  " + d.name);
            ids.push_back(d.id);
        }
        auto pick = [this, reverse](DrawingId id) {
            auto& edit = *revisions.assignment;
            (reverse ? edit.owner : edit.image) = id;
            edit.error.clear();
            rebuild = true;
        };
        const float left = inner * .39f;
        if (!names.empty()) {
            dropdown(28413, body, {0, y, left - 5, 34}, std::move(tracks), group,
                     [this, groups = std::move(groups), fixed, pick](std::size_t i) {
                         pick(suggest_film(project, fixed, 0, groups.at(i)));
                     });
            dropdown(28414, body, {left + 2, y, inner - left - 2, 34}, std::move(names), member,
                     [pick, ids = std::move(ids)](std::size_t i) { pick(ids.at(i)); });
        }
    } else {
        label(28415, body, {2, y, inner - 4, 34}, v.source == Source::File ? utf8(v.file) : tr("versions.blankHint"),
              13);
    }
    y += 42;
    const bool duplicate =
        v.source == Source::Film && std::ranges::any_of(project.film_versions(), [&](const auto& link) {
            return link.owner == v.owner && link.image == v.image && link.stage == v.stage;
        });
    const auto hint = duplicate                  ? "versions.already"
                      : v.source == Source::File ? "versions.fileTip"
                                                 : "versions.keepExposure";
    label(28416, body, {2, y, inner - 4, 28}, v.error.empty() ? tr(hint) : v.error, 12);
    scene().set_vertical_scroll(body, y + 30, 0);
    button(28417, Dlg, {w - 225, h - 46, 93, 34}, tr("dialogs.cancel"), close);
    button(
        28418, Dlg, {w - 125, h - 46, 110, 34}, tr(v.source == Source::Blank ? "versions.createOpen" : "versions.bind"),
        [this] { apply_version_assignment(); }, true,
        !duplicate && !dialog && !revisions.inserting.valid() && v.owner &&
            (v.source != Source::Film || (v.image && v.image != v.owner)));
}
DrawingId App::version_owner() const {
    if (!project.active_id() || project.blank())
        return 0;
    if (!unbound)
        if (auto* item = project.display_at(bank, track, frame); item && item->image == project.active_id())
            return item->owner;
    if (project.active().pinned) {
        for (const auto& binding : project.film_versions())
            if (binding.image == project.active_id())
                return binding.owner;
        return 0;
    }
    return project.active_id();
}
void App::show_versions(DrawingId owner) {
    if (panels.layout.liquid)
        show_popup_panel(Panel::Versions);
    else
        show_panel(Panel::Versions);
    auto view = panels.layout.liquid ? popup_view : panels.target(Panel::Versions);
    if (view && panels.layout.panels.contains(view)) {
        auto& edit = revisions.views[view];
        edit.focus = owner && owner != version_owner() ? owner : 0;
        panels.layout.panels.at(view).scroll = 0;
        rebuild = true;
    }
}
void App::select_version(Id view, const std::string& id) {
    auto* item = project.film_version(id);
    if (!item)
        return;
    auto& state = revisions.views[view];
    state.selected = id;
    state.editing = state.confirm = state.sources = false;
    state.text.clear();
    rebuild = true;
}
void App::peek_version(Id view, DrawingId owner, DrawingId image, FilmStage stage, const std::string& version) {
    if (gesture || motion || opening.valid() || free_transform || helper_drag || dragging)
        return;
    auto& state = revisions.views[view];
    if (project.sheet() && !unbound && bank == ScoreBank::Derived && project.resolve(bank, track, frame) == owner) {
        switch_display(track, frame, {stage, image, version});
        return;
    }
    if (auto here = project.locate(owner, ScoreBank::Derived); here && here->bank == ScoreBank::Derived) {
        switch_display(here->track, here->frame, {stage, image, version});
        return;
    }
    state.focus = image == owner ? 0 : owner;
    auto& pages = liquid.pages;
    pages.serial = project_serial;
    pages.original_track = project.drawing(owner).track;
    pages.sheet_anchor.reset();
    pager_activate({image,
                    {},
                    false,
                    false,
                    image == owner ? 0 : owner,
                    image == owner ? std::nullopt : std::optional(FilmOption{stage, image, version})});
}
void App::versions_panel(Box area) {
    const auto view = panels.building;
    if (area.w < 154 || area.h < 109)
        return;
    auto& state = revisions.views[view];
    auto current = version_owner();
    auto owner = state.focus ? state.focus : current;
    if (owner && std::ranges::find(project.drawings(), owner, &Drawing::id) == project.drawings().end())
        state.focus = owner = 0;
    auto& ui_state = panels.layout.panels.at(view);
    if (state.owner != owner) {
        state.owner = owner;
        state.selected.clear();
        state.editing = state.confirm = false;
        state.candidate = 0;
        ui_state.scroll = 0;
    }
    if (!revisions.initialized && !revisions.indexing.valid())
        load_version_links();
    const auto width = area.w - 10;
    auto label_name = owner ? film_name(project.drawing(owner)) : tr("versions.needFilm");
    if (state.focus)
        label_name = "●  " + label_name;
    label(27802, PanelScroll, {7, 0, width - 61, 29}, label_name, 12);
    icon(
        27803, PanelScroll, {area.w - 61, 0, 27, 28}, Glyph::Pin, tr("versions.focus"),
        [this, view, owner] {
            auto& v = revisions.views[view];
            v.focus = v.focus ? 0 : owner;
            rebuild = true;
        },
        state.focus != 0, bool(owner), 15);
    icon(
        27804, PanelScroll, {area.w - 32, 0, 28, 28}, Glyph::Reset, tr("versions.restore"),
        [this, owner, view] { peek_version(view, owner, owner, FilmStage::Animation, {}); }, false,
        owner && !motion && owner != project.active_id(), 15);
    std::vector<const FilmVersion*> rows;
    for (const auto& item : project.film_versions())
        if (item.owner == owner)
            rows.push_back(&item);
    auto switch_page = [this, view](bool sources) {
        auto& v = revisions.views[view];
        if (v.sources == sources)
            return;
        v.sources = sources;
        v.wanted.reset();
        if (auto control = panels.control(view, pane); control && scene().contains(*control))
            scene().set_vertical_scroll(*control, 0, 0, 32);
        panels.layout.panels.at(view).scroll = 0;
        rebuild = true;
    };
    button(
        27806, PanelScroll, {5, 30, width * .5f - 2, 28}, tr("versions.bound") + "  " + std::to_string(rows.size()),
        [switch_page] { switch_page(false); }, !state.sources);
    button(
        27807, PanelScroll, {7 + width * .5f, 30, width * .5f - 2, 28}, tr("versions.sources"),
        [switch_page] { switch_page(true); }, state.sources);
    auto w = std::max(136.f, area.w - 22);
    put({pane, PanelScroll, Kind::Group, {5, 63, area.w - 10, area.h - 65}});
    if (state.sources) {
        version_sources(view, {0, 0, w, area.h - 65});
        return;
    }
    state.wanted.reset();
    auto& jobs = revisions;
    const auto safe = owner && !motion && !jobs.inserting.valid();
    float y = 1;
    dropdown(
        27808, pane, {0, y, w * .48f - 2, 30}, role_names(), unsigned(state.role),
        [this, view](auto index) { revisions.views[view].role = FilmStage(index); }, true);
    button(
        27809, pane, {w * .48f + 2, y, w * .52f - 2, 30},
        tr(jobs.inserting.valid() ? "versions.importing" : "versions.file"),
        [this, view] { pick_versions(view, false, true); }, false, safe, tr("versions.fileTip"));
    y += 35;
    std::vector<DrawingId> ids{0};
    std::vector<std::string> titles{tr("versions.candidate")};
    for (const auto& d : project.drawings()) {
        if (d.id == owner || d.pinned)
            continue;
        ids.push_back(d.id);
        titles.push_back(film_name(d));
    }
    auto at = std::ranges::find(ids, state.candidate);
    if (at == ids.end()) {
        state.candidate = 0;
        at = ids.begin();
    }
    dropdown(27810, pane, {0, y, w - 65, 29}, std::move(titles), std::size_t(at - ids.begin()),
             [this, ids, view](auto i) {
                 revisions.views[view].candidate = ids.at(i);
                 rebuild = true;
             });
    button(
        27811, pane, {w - 61, y, 61, 29}, tr("versions.bind"),
        [this, view, owner] {
            auto& v = revisions.views[view];
            auto id = project.bind_film(owner, v.candidate, v.role);
            select_version(view, id);
            v.candidate = 0;
        },
        false, safe && state.candidate);
    y += 37;
    if (!jobs.error.empty()) {
        label(27812, pane, {0, y, w, 32}, tr(jobs.error), 12);
        y += 35;
    }
    if (rows.empty()) {
        label(27813, pane, {2, y, w - 4, 64}, tr("versions.help"), 12);
        y += 69;
    } else {
        std::stable_sort(rows.begin(), rows.end(), [](auto* a, auto* b) { return a->stage < b->stage; });
        auto chosen = std::ranges::find_if(rows, [&](auto* v) { return v->id == state.selected; });
        if (chosen == rows.end()) {
            chosen = std::ranges::find_if(rows, [&](auto* v) { return v->image == project.active_id(); });
            if (chosen == rows.end())
                chosen = std::ranges::find_if(rows, [](auto* v) { return v->primary; });
            if (chosen == rows.end())
                chosen = rows.begin();
            state.selected = (*chosen)->id;
        }
        auto item = **chosen;
        auto pick = [this, view, item](auto update) {
            auto* now = project.film_version(item.id);
            if (!now || now->owner != item.owner)
                return;
            auto value = *now;
            update(value);
            project.edit_version(std::move(value));
            select_version(view, item.id);
        };
        label(27814, pane, {2, y, w - 68, 29}, project.drawing(item.image).name, 12);
        icon(
            27815, pane, {w - 65, y, 31, 29}, Glyph::Eye, tr("versions.show"),
            [this, view, item] { peek_version(view, item.owner, item.image, item.stage, item.id); },
            item.image == project.active_id(), !motion, 17);
        icon(
            27816, pane, {w - 32, y, 31, 29}, Glyph::Remove, tr("versions.unlink"),
            [this, view] {
                auto& v = revisions.views[view];
                v.confirm = !v.confirm;
                rebuild = true;
            },
            state.confirm, safe, 16);
        y += 33;
        if (state.confirm) {
            button(
                27817, pane, {0, y, w - 74, 30}, tr("versions.remove"),
                [this, item, view] {
                    auto& v = revisions.views[view];
                    const bool visible = project.active_id() == item.image;
                    if (visible)
                        peek_version(view, item.owner, item.owner, FilmStage::Animation, {});
                    if (project.unbind_film(item.id)) {
                        clear_exposures();
                        preloaded_at.reset();
                        composition.clear();
                        v.selected.clear();
                        v.confirm = v.editing = false;
                        rebuild = true;
                    }
                },
                false, safe);
            button(27818, pane, {w - 70, y, 70, 30}, tr("dialogs.cancel"), [this, view] {
                revisions.views[view].confirm = false;
                rebuild = true;
            });
            y += 35;
        }
        dropdown(
            27819, pane, {0, y, w * .5f - 2, 29}, role_names(), unsigned(item.stage),
            [pick](auto i) { pick([&](auto& value) { value.stage = FilmStage(i); }); }, true);
        button(
            27820, pane, {w * .5f + 2, y, w * .5f - 2, 29}, tr(item.primary ? "versions.main" : "versions.promote"),
            [pick] { pick([](auto& value) { value.primary = true; }); }, item.primary, safe && !item.primary,
            tr("versions.mainTip"));
        y += 34;
        if (state.editing) {
            Widget name{27821, pane, Kind::TextField, {0, y, w - 70, 30}, 0, state.text};
            name.accessible_name = name.tip = tr("versions.person");
            name.on_event = [this, view](auto& s, Id id, const auto& e) {
                if (e.type == ui::Input::Change)
                    revisions.views[view].text = s.get(id).text;
            };
            put(std::move(name));
            icon(
                27822, pane, {w - 66, y, 31, 30}, Glyph::Check, tr("dialogs.done"),
                [this, pick, view] {
                    pick([&](auto& value) {
                        value.name = revisions.views.at(view).text;
                        value.person.clear();
                    });
                },
                false, safe, 16);
            icon(
                27823, pane, {w - 33, y, 31, 30}, Glyph::Close, tr("dialogs.cancel"),
                [this, view] {
                    revisions.views[view].editing = false;
                    rebuild = true;
                },
                false, true, 15);
        } else {
            std::vector<std::string> people{tr("versions.unassigned")};
            std::vector<Person> persons(1);
            std::size_t selected = 0;
            if (project.production())
                for (const auto& who : project.production()->people()) {
                    if (who.id == item.person)
                        selected = persons.size();
                    people.push_back(who.name);
                    persons.push_back(who);
                }
            if (!selected && !item.name.empty()) {
                selected = persons.size();
                people.push_back(item.name);
                persons.push_back({item.person, item.name});
            }
            dropdown(27824, pane, {0, y, w - 69, 30}, std::move(people), selected, [pick, persons](auto index) {
                const auto& person = persons.at(index);
                pick([&](auto& value) {
                    value.person = person.id;
                    value.name = person.name;
                });
            });
            icon(
                27825, pane, {w - 66, y, 31, 30}, Glyph::Pencil, tr("versions.person"),
                [this, view, item] {
                    auto& v = revisions.views[view];
                    v.editing = true;
                    v.text = item.name;
                    rebuild = true;
                },
                false, safe, 16);
            icon(
                27826, pane, {w - 33, y, 31, 30}, Glyph::Check, tr("versions.done"),
                [pick] { pick([](auto& value) { value.complete = !value.complete; }); }, item.complete, safe, 16);
        }
        y += 37;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& value = *rows[i];
            auto title = project.drawing(value.image).name;
            auto detail = stage_title(value.stage) + "  ·  " + assignee(project, value);
            Widget row{dynamic_id++, pane, Kind::Button, {0, y, w, 48}};
            row.selected = value.id == state.selected;
            row.accessible_name = row.tip = title + " · " + detail;
            auto thumb = preview_hint(value.image);
            row.paint = [this, value, title, detail, thumb, selected = row.selected](auto& p, Box b) {
                auto c = ui::palette(scene().theme());
                auto ink = selected ? c.on_accent : c.ink;
                p.box(b, selected ? c.accent : c.elevated, 6);
                p.box({b.x + 2, b.y + 6, 4, b.h - 12}, ui::Color::rgb(stage_color(value.stage)), 2);
                if (thumb)
                    p.image(fit({b.x + 11, b.y + 5, 42, b.h - 10}, thumb->width, thumb->height), thumb);
                const auto left = thumb ? 60.f : 12.f;
                p.text({b.x + left, b.y + 2, b.w - left - 26, 22}, title, ink, 12, ui::Align::Left);
                p.text({b.x + left, b.y + 24, b.w - left - 26, 20}, detail, selected ? ink : c.secondary, 11,
                       ui::Align::Left);
                if (value.primary)
                    glyph(p, {b.x + b.w - 25, b.y + 1, 23, 22}, Glyph::Pin, ink, 15);
                if (value.complete)
                    glyph(p, {b.x + b.w - 25, b.y + 23, 23, 22}, Glyph::Check, ink, 16);
            };
            row.on_event = [this, view, id = value.id](auto&, Id, const auto& event) {
                if (event.type != ui::Input::Action)
                    return;
                select_version(view, id);
                if (const auto* current = project.film_version(id))
                    peek_version(view, current->owner, current->image, current->stage, current->id);
            };
            put(std::move(row));
            y += 51;
        }
    }
    scroll_panel(pane, y + 1, 38);
}
}  // namespace retas::studio
