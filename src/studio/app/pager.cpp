#include "app.hpp"
#include "film_catalog.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cctype>
#include <set>

namespace retas::studio {
namespace {
using ui::Id;
using Box = ui::Rect;
using P = ui::Point;
using namespace std::chrono_literals;
constexpr std::array stages{"film.lo",        "film.key",    "pager.correction", "pager.chief", "pager.direction",
                            "film.inbetween", "pager.cover", "light.title",      "film.bg"};
std::string name_of(const Drawing& d) {
    return ascii_lower(utf8(path_of(d.name).stem()));
}
std::vector<std::string> split(const std::string& input) {
    std::vector<std::string> values;
    for (std::size_t start = 0; start < input.size();) {
        auto end = input.find_first_of(",; \t", start);
        if (end == std::string::npos)
            end = input.size();
        if (end > start)
            values.push_back(ascii_lower(input.substr(start, end - start)));
        start = end + 1;
    }
    return values;
}
std::string suffix(std::string_view stem, bool retake) {
    auto last = stem.find_last_of("0123456789");
    if (last == stem.npos)
        return {};
    stem.remove_prefix(last + 1);
    // A trailing retake marker is orthogonal to the drawing's stage.
    // A2r, A2_sR and A2_ss_r keep their original file and exposure labels.
    if (retake && (stem.ends_with('r') || stem.ends_with('R'))) {
        stem.remove_suffix(1);
        while (!stem.empty() && (stem.back() == '_' || stem.back() == '-' || stem.back() == '.'))
            stem.remove_suffix(1);
    }
    while (!stem.empty() && (stem.front() == '_' || stem.front() == '-' || stem.front() == '.'))
        stem.remove_prefix(1);
    return std::string(stem);
}
std::string number_of(const Drawing& d) {
    // Exposure labels are independent of file names (1.jpg can be A0.5).
    auto text = d.number.find_first_of("0123456789") != std::string::npos ? ascii_lower(d.number) : name_of(d);
    auto last = text.find_last_of("0123456789");
    if (last == text.npos)
        return d.number;
    auto first = text.find_last_not_of("0123456789", last) + 1;
    if (first > 1 && text[first - 1] == '.' && std::isdigit(static_cast<unsigned char>(text[first - 2])))
        first = text.find_last_not_of("0123456789", first - 2) + 1;
    while (first < last && text[first] == '0' && text[first + 1] != '.')
        ++first;
    return text.substr(first, last - first + 1);
}
std::size_t nearest(const std::vector<PagerPage>& pages, DrawingId active, std::size_t frame) {
    std::size_t selected = 0, distance = SIZE_MAX;
    for (std::size_t i = 0; i < pages.size(); ++i) {
        if (pages[i].id != active)
            continue;
        if (!pages[i].place)
            return i;
        auto f = pages[i].place->frame;
        auto delta = f > frame ? f - frame : frame - f;
        if (delta < distance) {
            distance = delta;
            selected = i;
        }
    }
    return selected;
}
std::optional<MotionTrack> selected_column(const App& app, bool light) {
    if (light || app.unbound || !app.project.sheet())
        return {};
    return MotionTrack{app.bank, app.timeline_row()};
}
std::pair<std::size_t, std::size_t> position(const std::vector<PagerLane>& rows, DrawingId id, std::size_t frame,
                                             const FilmDisplay* selected, const PagerPage* alternate,
                                             std::optional<MotionTrack> column, std::uint32_t registration) {
    if (registration)
        for (std::size_t i = 0; i < rows.size(); ++i)
            for (std::size_t j = 0; j < rows[i].frames.size(); ++j)
                if (rows[i].frames[j].id == id && rows[i].frames[j].registration == registration)
                    return {i, j};
    // Painting and the first drag packet must agree on the selected hold,
    // even when its eye is off or another column exposes the same drawing.
    if (column)
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].column == column)
                for (auto j = rows[i].frames.size(); j-- > 0;)
                    if (auto& page = rows[i].frames[j]; page.place && page.place->frame <= frame && page.id == id)
                        return {i, j};
    // The same image can be both an original and a substitution on one or
    // several inbetween holds. Locate by the timeline interval first.
    if (selected && selected->image == id) {
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].stage == FilmStage::Animation || rows[i].stage == FilmStage::Cover)
                for (std::size_t j = 0; j < rows[i].frames.size(); ++j) {
                    auto& page = rows[i].frames[j];
                    if (page.place && page.place->track == selected->track && page.place->frame == selected->first &&
                        page.owner == selected->owner)
                        return {i, j};
                }
    }
    if (alternate && alternate->choice && id == alternate->id)
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].stage == alternate->choice->stage)
                for (std::size_t j = 0; j < rows[i].frames.size(); ++j)
                    if (rows[i].frames[j].owner == alternate->owner && rows[i].frames[j].id == id)
                        return {i, j};

    for (std::size_t i = 0; i < rows.size(); ++i) {
        auto index = nearest(rows[i].frames, id, frame);
        if (!rows[i].frames.empty() && rows[i].frames[index].id == id)
            return {i, index};
    }
    return {};
}
Box centered(P p, Box safe, float w, float h) {
    w = std::min(safe.w, w);
    h = std::min(safe.h, h);
    return {std::clamp(p.x - w * .5f, safe.x, std::max(safe.x, safe.x + safe.w - w)),
            std::clamp(p.y - h * .5f, safe.y, std::max(safe.y, safe.y + safe.h - h)), w, h};
}
struct Strip {
    Box box;
    bool vertical;
    static constexpr float corner = 28;
    static constexpr float minimum = 190;
    float top() const { return 36; }
    float bottom() const { return 34; }
    Box rail() const { return {box.x + 5, box.y + top(), box.w - 10, std::max(1.f, box.h - top() - bottom())}; }
    float extent() const {
        auto area = rail();
        return vertical ? area.h : area.w;
    }
    float cross() const {
        auto area = rail();
        return vertical ? area.w : area.h;
    }
    float pitch() const { return std::max(1.f, extent() / 3.f); }
    float cross_pitch() const { return cross() + 5; }
    P local(P at) const { return vertical ? P{at.y - box.y, at.x - box.x} : P{at.x - box.x, at.y - box.y}; }
    Box grip() const { return {box.x, box.y, box.w - 146, top()}; }
    Box modes() const { return {box.x + box.w - 146, box.y, 70, top()}; }
    Box rotate() const { return {box.x + box.w - 76, box.y, 38, top()}; }
    Box close() const { return {box.x + box.w - 38, box.y, 38, top()}; }
    Box foot(float index, float width) const { return {box.x + index, box.y + box.h - bottom(), width, bottom()}; }
    float cell() const { return std::min(42.f, (box.w - corner) / 4); }
    Box previous() const { return foot(0, cell()); }
    Box next() const { return foot(cell(), cell()); }
    Box through() const { return foot(box.w - corner - cell() * 2, cell()); }
    Box extra() const { return foot(box.w - corner - cell(), cell()); }
    Box resize() const { return foot(box.w - corner, corner); }
    struct Tile {
        Box rect;
        DrawingId id{};
        const FilmOption* choice{};
        ui::Picture image;
    };
    // Preserve the whole cross-axis and the image aspect. The rail, not a
    // fixed set of three slots, clips the ends. Keep swipe travel independent
    // of the aspect so a very wide sheet can still be flipped with one hand.
    std::array<Tile, 5> tiles(App& app, const std::vector<PagerPage>& pages, std::size_t active, float offset = 0,
                              float shift = 0, const FilmOption* replacement = nullptr,
                              bool only_center = false) const {
        std::array<Tile, 5> result{};
        std::array<float, 5> length{};
        const auto area = rail();
        constexpr int middle = 2;
        for (int i = 0; i < 5; ++i) {
            const auto pos = long(active) + (i - middle);
            if ((only_center && i != middle) || pos < 0 || pos >= long(pages.size()))
                continue;
            const auto& page = pages[std::size_t(pos)];
            auto& t = result[i];
            t.choice = replacement && i == middle ? replacement : page.choice ? &*page.choice : nullptr;
            t.id = t.choice ? t.choice->image : page.id;
            t.image = app.preview_hint(t.id, app.appearance.crop_film);
            if (!t.image)
                if (auto it = app.cache.find(t.id); it != app.cache.end())
                    t.image = it->second.picture;
            const auto& base = app.project.drawing(t.id).document->data.base;
            const auto w = std::max(1.f, t.image ? float(t.image->width) : float(base.width()));
            const auto h = std::max(1.f, t.image ? float(t.image->height) : float(base.height()));
            length[i] = cross() * (vertical ? h / w : w / h);
        }
        constexpr float gap = 4;
        const auto adjacent = length[offset < 0 ? middle + 1 : middle - 1];
        const auto distance = adjacent ? (adjacent + length[middle]) * .5f + gap : length[middle] + gap;
        const auto origin = (extent() - length[middle]) * .5f + offset * distance;
        float left = origin, right = origin + length[middle];
        for (int i : {middle, 1, 3, 0, 4}) {
            if (!result[i].id)
                continue;
            auto start = origin;
            if (i < middle)
                start = left -= length[i] + gap;
            if (i > middle) {
                start = right + gap;
                right = start + length[i];
            }
            auto across = (replacement && i != middle ? 0 : shift * cross_pitch());
            result[i].rect = vertical ? Box{area.x + across, area.y + start, area.w, length[i]}
                                      : Box{area.x + start, area.y + across, length[i], area.h};
        }
        return result;
    }
    PageDrag::Button hit(P at, bool light) const {
        if (rotate().contains(at))
            return PageDrag::Rotate;
        if (close().contains(at))
            return PageDrag::Close;
        if (previous().contains(at))
            return PageDrag::Previous;
        if (next().contains(at))
            return PageDrag::Next;
        if (through().contains(at))
            return light ? PageDrag::Through : PageDrag::Single;
        if (extra().contains(at))
            return PageDrag::Extra;
        return PageDrag::None;
    }
};
std::optional<std::size_t> column_of(const Project& p, ScoreBank bank, std::size_t track, const std::string& name) {
    if (!p.sheet())
        return {};
    const auto& slots = layers(p.sheet()->data(), bank);
    auto match = [&](std::size_t i) {
        auto n = decode_native_preference_text(slots[i].name, p.encoding());
        if (auto production = p.production())
            n = production->catalog_track(i, n);
        return ascii_lower(n) == name;
    };
    if (track < slots.size() && match(track))
        return track;
    for (std::size_t i = 0; i < slots.size(); ++i)
        if (match(i))
            return i;
    return {};
}
struct ExposedTrack {
    MotionTrack column;
    std::string group, title;
    DrawingId drawing{};
};
struct ExposedTracks {
    std::shared_ptr<PagerFolders> folders{std::make_shared<PagerFolders>()};
    std::vector<ExposedTrack> tracks;
};
ExposedTracks at_playhead(const App& app, std::size_t frame) {
    ExposedTracks result;
    const auto& p = app.project;
    if (!p.sheet() || frame >= std::size_t(p.frame_count()))
        return result;
    const auto& view = app.workspace_listing();
    auto tabs = film_groups(p, &view, FilmGrouping::Timeline);
    if (!p.clip_file() && std::ranges::none_of(tabs, [](const auto& tab) { return tab.key != "other"; }))
        return result;
    std::set<MotionTrack> seen;
    for (const auto& tab : tabs)
        for (const auto& lane : tab.lanes) {
            if (!lane.column || !seen.insert(*lane.column).second)
                continue;
            const auto [which, row] = *lane.column;
            const auto& columns = layers(p.sheet()->data(), which);
            if (row >= columns.size())
                continue;
            if (tab.key != "other")
                result.folders->emplace(*lane.column, tab.key);
            if (view.paper.contains(lane.node))
                continue;
            const auto id = p.displayed(which, row, frame);
            if (!id || (tab.key == "other" && p.drawing(*id).stationary))
                continue;
            auto label = tab.title;
            if (!lane.path.empty())
                label += " / " + lane.path;
            result.tracks.push_back({*lane.column, std::move(label), lane.title, *id});
        }
    return result;
}

PagerLane exposed_lane(const Project& p, const ExposedTrack& item, std::shared_ptr<const PagerFolders> folders) {
    const auto [which, row] = item.column;
    const auto& cells = layers(p.sheet()->data(), which).at(row).cells;
    auto stage = p.track_stage(p.drawing(item.drawing))
                     .value_or(which == ScoreBank::Primary ? FilmStage::Key : FilmStage::Animation);
    PagerLane lane{stage, item.title, {}, item.column, item.group};
    DrawingId prior{};
    for (std::size_t f = 0; f < cells.size(); ++f) {
        if (cells[f].marker & 8)
            prior = 0;
        if (!(cells[f].marker & 1))
            continue;
        const auto image = p.displayed(which, row, f).value_or(0);
        if (std::exchange(prior, image) == image || !image)
            continue;
        auto& page = lane.frames.emplace_back();
        page.id = image;
        page.place = Placement{which, row, f};
        page.folders = folders;
        if (auto* display = p.display_at(which, row, f)) {
            page.owner = display->owner;
            page.choice = FilmOption{display->stage, display->image, display->version};
        }
    }
    return lane;
}
std::optional<PageDrag::Target> stage_target(const Project& p, const PagerLane& row, std::optional<Placement> source,
                                             DrawingId start, std::size_t index) {
    using Target = PageDrag::Target;
    if (row.column && source) {
        const auto [which, track] = *row.column;
        auto film = p.displayed(which, track, source->frame);
        if (!film)
            return {};
        for (std::size_t j = row.frames.size(); j-- > 0;) {
            auto page = row.frames[j];
            if (page.id == *film && page.place && page.place->frame <= source->frame) {
                page.place->frame = source->frame;
                page.select_group = true;
                return Target{j, std::move(page)};
            }
        }
        return {};
    }
    auto id = start;
    auto stage = row.stage;
    const auto from_binding = [&](DrawingId target) -> std::optional<Target> {
        if (!target || !p.main_version(target, stage))
            return {};
        for (std::size_t i = 0; i < row.frames.size(); ++i) {
            auto page = row.frames[i];
            if (page.owner != target || !page.choice || page.choice->stage != stage || !page.choice->main)
                continue;
            if (source)
                page.place = source;
            return Target{i, std::move(page)};
        }
        return {};
    };
    if (auto t = from_binding(start))
        return t;
    for (const auto& [role, id] : p.related_films(start, source ? source->frame : 0)) {
        if (role != stage)
            continue;
        auto i = nearest(row.frames, id, source ? source->frame : 0);
        if (i < row.frames.size() && row.frames[i].id == id) {
            auto page = row.frames[i];
            if (source) {
                page.place = source;
                page.owner = start;
                page.choice = FilmOption{role, id, {}, true};
            }
            return Target{i, std::move(page)};
        }
    }
    if (source && p.sheet()) {
        const auto [bank, track, f] = *source;
        const bool key = stage == FilmStage::Key;
        const bool primary =
            key || stage == FilmStage::Supervisor || stage == FilmStage::Chief || stage == FilmStage::Direction;
        const auto dest = primary ? ScoreBank::Primary : ScoreBank::Derived;
        const auto& columns = layers(p.sheet()->data(), dest);
        if (track >= columns.size() || f >= columns[track].cells.size())
            return {};
        auto requested = p.resolve(dest, track, f);
        if (primary && !requested && bank == ScoreBank::Derived && p.production())
            requested = p.original_at(track, f).id;
        if (requested)
            if (auto t = from_binding(*requested))
                return t;
        if (key || stage == FilmStage::Animation) {
            if (stage == FilmStage::Animation && requested)
                if (auto selected = p.display_at(dest, track, f))
                    requested = selected->image;
            if (requested) {
                auto j = nearest(row.frames, *requested, f);
                if (j < row.frames.size() && row.frames[j].id == *requested) {
                    auto result = row.frames[j];
                    if (p.resolve(dest, track, f) == requested)
                        result.place = Placement{dest, track, f};
                    return Target{j, result};
                }
            }
            // A blank or unassigned Xsheet cell cannot be resolved by
            // guessing that the same number occurs in the other bank.
            return {};
        }
        if (requested)
            id = *requested;
    }
    const auto number = number_of(p.drawing(id));
    if (!number.empty())
        for (std::size_t i = 0; i < row.frames.size(); ++i)
            if (!row.frames[i].owner && number_of(p.drawing(row.frames[i].id)) == number)
                return Target{i, row.frames[i]};
    if (source && stage != FilmStage::Layout)
        return {};
    auto i = std::min(index, row.frames.size() - 1);
    return Target{i, row.frames[i]};
}
}  // namespace

std::string stage_title(FilmStage stage) {
    return tr(stages.at(unsigned(stage)));
}
FilmStage film_stage(const Drawing& item, const LiquidSettings& prefs) {
    const auto folder = item.document->path.parent_path();
    bool lo = false;
    for (auto name : {utf8(folder.filename()), utf8(folder.parent_path().filename()), item.track}) {
        name = ascii_lower(name);
        if (name == "bg" || name == "-bg" || name == "background" || name == "背景")
            return FilmStage::Background;
        if (name == "layout" || name == "-lo" || name == "_lo" || name == "lo" || name == "レイアウト")
            lo = true;
    }
    const auto stem = name_of(item);
    for (bool retake : {false, true}) {
        const auto token = suffix(stem, retake);
        if (token.empty() || token == "r")
            break;
        for (unsigned n = 0; n < prefs.suffixes.size(); ++n)
            for (const auto& value : split(prefs.suffixes[n]))
                if (token == value)
                    return FilmStage(unsigned(FilmStage::Supervisor) + n);
        if (!stem.ends_with('r'))
            break;
    }
    if (lo)
        return FilmStage::Layout;
    return item.bank == ScoreBank::Primary ? FilmStage::Key : FilmStage::Animation;
}
std::shared_ptr<const std::vector<PagerLane>> App::pager_lanes(bool light) {
    using Lanes = std::vector<PagerLane>;
    if (!project.active_id())
        return std::make_shared<const Lanes>();
    auto& state = liquid.pages;
    if (light) {
        if (paging_source && !light_refs.empty() && *paging_source != project.active_id() &&
            (*paging_source != state.owner || state.light_pages.empty())) {
            std::set<ReferenceKey> ids;
            std::vector<PagerPage> frames;
            for (auto row : light_refs)
                if (ids.insert(row).second) {
                    auto& page = frames.emplace_back(PagerPage{row.drawing, {}, row.drawing != *paging_source});
                    page.registration = row.registration;
                }
            return std::make_shared<const Lanes>(Lanes{{FilmStage::Table, {}, std::move(frames)}});
        }
        if (state.serial == project_serial && paging_source == state.owner && !state.light_pages.empty() &&
            std::ranges::find(state.light_pages, project.active_id(), &PagerPage::id) != state.light_pages.end() &&
            state.owner != project.active_id())
            return std::make_shared<const Lanes>(Lanes{{FilmStage::Table, {}, state.light_pages}});
        std::vector<PagerPage> list;
        auto cur = project.active_id();
        std::vector<PagerPage> right;
        const auto prev = adjacent(-1);
        for (auto& ref : project.references()) {
            if (ref.id == cur)
                continue;
            auto& film = project.drawing(ref.id);
            bool prior = ref.id == prev || (film.track == project.active().track &&
                                            film.bank == project.active().bank && &film < &project.active());
            auto& page = (prior ? list : right).emplace_back(PagerPage{ref.id, {}, true});
            page.registration = ref.registration;
        }
        list.push_back(
            {cur, unbound ? std::nullopt : std::optional(Placement{bank, track, frame}), false, project.blank()});
        list.insert(list.end(), right.begin(), right.end());
        return std::make_shared<const Lanes>(Lanes{{FilmStage::Table, {}, std::move(list)}});
    }
    std::array<std::vector<PagerPage>, film_stage_count> groups;
    auto current_id = project.active_id();
    if (!unbound)
        if (auto* item = project.display_at(bank, track, frame); item && item->image == current_id)
            current_id = item->owner;
    const auto& current = project.drawing(current_id);
    const auto anchor = state.serial == project_serial && state.track_anchor == current.id;
    auto name = anchor && !state.original_track.empty() ? state.original_track : current.track;
    const auto match = ascii_lower(name);
    std::optional<std::size_t> column;
    if (project.sheet()) {
        if (!unbound)
            column = track;
        else if (anchor && state.sheet_anchor)
            column = state.sheet_anchor->track;
        else
            column = column_of(project, current.bank.value_or(bank), track, match);
    }
    PagerKey key{project_serial,
                 project.sheet() ? project.sheet()->content_revision() : 0,
                 project.mapping_revision(),
                 project.version_revision(),
                 project.display_revision(),
                 project.drawings().size(),
                 name,
                 preferences_.liquid.suffixes,
                 column,
                 unbound ? current.bank : std::optional{bank},
                 project.current_timeline(),
                 project.stage_version(),
                 stage_epoch,
                 frame};
    if (state.tracks && state.tracks_key == key)
        return state.tracks;
    std::set<DrawingId> exposed;
    std::map<DrawingId, FilmStage> classification;
    std::set<std::string> names{match};
    FilmTrack group{current.bank, current.track};
    if (auto it = project.track_roles().find(group); it != project.track_roles().end() && it->second.target)
        group = *it->second.target;
    FilmSelection related{group};
    for (const auto& [source, role] : project.track_roles())
        if (role.target == group)
            related.insert(source);
    if (auto sheet = project.sheet(); sheet && column) {
        for (auto b : {ScoreBank::Primary, ScoreBank::Derived}) {
            const auto& rows = layers(sheet->data(), b);
            if (*column >= rows.size())
                continue;
            auto n = decode_native_preference_text(rows[*column].name, project.encoding());
            if (auto ats = project.production())
                n = ats->catalog_track(*column, n);
            names.insert(ascii_lower(n));
        }
    }
    for (const auto& item : project.drawings()) {
        if (item.pinned)
            continue;
        auto stage = project.track_stage(item).value_or(film_stage(item, preferences_.liquid));
        if (stage == FilmStage::Background ||
            (stage != FilmStage::Layout && item.id != current.id && !names.contains(ascii_lower(item.track)) &&
             !related.contains({item.bank, item.track})))
            continue;
        classification.emplace(item.id, stage);
    }
    // Pair the banks by Xsheet column. A drawing's registered number, its
    // physical folder and the label in the other bank can all be different.
    if (auto sheet = project.sheet(); sheet && column) {
        for (auto b : {ScoreBank::Primary, ScoreBank::Derived}) {
            const auto& rows = layers(sheet->data(), b);
            if (*column >= rows.size())
                continue;
            const auto& cells = rows[*column].cells;
            DrawingId prior{};
            for (std::size_t f = 0; f < cells.size(); ++f) {
                if (cells[f].marker & 8)
                    prior = 0;
                if (!(cells[f].marker & 1))
                    continue;
                auto id = project.resolve(b, *column, f);
                if (!id) {
                    prior = 0;
                    continue;
                }
                auto stage = classification.find(*id);
                if (stage == classification.end()) {
                    const auto& page = project.drawing(*id);
                    if (page.pinned)
                        continue;
                    auto type = project.track_stage(page).value_or(film_stage(page, preferences_.liquid));
                    if (type == FilmStage::Background)
                        continue;
                    stage = classification.emplace(*id, type).first;
                }
                if (prior == *id)
                    continue;
                prior = *id;
                auto& lane = groups[unsigned(stage->second)];
                if (!project.drawing(*id).bank && b == ScoreBank::Primary)
                    continue;
                PagerPage page{*id, Placement{b, *column, f}};
                if (auto shown = project.display_at(b, *column, f)) {
                    page.owner = *id;
                    page.id = shown->image;
                    page.choice = FilmOption{shown->stage, shown->image, shown->version};
                }
                lane.push_back(std::move(page));
                exposed.insert(*id);
            }
        }
    }
    for (const auto& item : project.drawings())
        if (classification.contains(item.id) && !exposed.contains(item.id))
            groups[unsigned(classification.at(item.id))].push_back({item.id, {}});
    // A linked stage follows the target's exposures. In particular, a
    // number-matched original may have no key on its own sheet column.
    if (project.sheet() && !project.track_roles().empty()) {
        const auto row = project.film_column(group);
        for (const auto& [source, role] : project.track_roles()) {
            if (role.target != group)
                continue;
            const auto pairs = project.track_pairs(source, role);
            std::vector<PagerPage> linked;
            std::set<DrawingId> matched;
            auto append = [&](const TrackPair& pair, std::optional<Placement> at) {
                linked.push_back(
                    {pair.image, at, false, false, pair.owner, FilmOption{role.stage, pair.image, {}, true}});
                matched.insert(pair.image);
            };
            if (row && role.by_number) {
                std::map<DrawingId, TrackPair> by_owner;
                for (const auto& pair : pairs)
                    by_owner.emplace(pair.owner, pair);
                const auto& cells = layers(project.sheet()->data(), row->first)[row->second].cells;
                for (std::size_t f = 0; f < cells.size(); ++f)
                    if (cells[f].marker & 1) {
                        const auto id = project.resolve(row->first, row->second, f);
                        if (auto it = by_owner.find(id.value_or(0)); it != by_owner.end())
                            append(it->second, Placement{row->first, row->second, f});
                    }
            }
            for (const auto& pair : pairs) {
                if (row && !role.by_number)
                    append(pair, Placement{row->first, row->second, pair.first});
                else if (!matched.contains(pair.image))
                    append(pair, {});
            }
            auto& lane = groups[unsigned(role.stage)];
            std::erase_if(lane, [&](const auto& page) { return matched.contains(page.id); });
            lane.insert(lane.begin(), linked.begin(), linked.end());
        }
    }
    // A preferred revision is an additional stage of this film, not a
    // replacement registration or an extra page on the animation track.
    for (const auto& version : project.film_versions()) {
        if (!version.primary || !classification.contains(version.owner))
            continue;
        auto& source = groups[unsigned(classification.at(version.owner))];
        auto owner = std::ranges::find_if(
            source, [&](auto& page) { return page.id == version.owner || page.owner == version.owner; });
        auto where = owner != source.end() ? owner->place : std::nullopt;
        auto& lane = groups[unsigned(version.stage)];
        if (version.stage == classification.at(version.owner))
            continue;
        lane.push_back({version.image, where, false, false, version.owner,
                        FilmOption{version.stage, version.image, version.id, true}});
    }
    if (!project.film_versions().empty())
        for (auto& pages : groups)
            std::stable_sort(pages.begin(), pages.end(), [](const auto& a, const auto& b) {
                return (a.place ? a.place->frame : SIZE_MAX) < (b.place ? b.place->frame : SIZE_MAX);
            });
    std::vector<PagerLane> active;
    auto direct = at_playhead(*this, frame);
    if (!direct.tracks.empty()) {
        // Manual role links and designated corrections remain separate
        // destinations. The other tracks are identified by their actual
        // workspace folder and column, including repeated names like A.
        std::set<DrawingId> listed;
        // A cross-axis step visits a folder once even when several of its
        // tracks expose artwork. The header still lists every eligible track.
        std::map<std::string, std::size_t> representative;
        // A workspace eye can suggest a landing in another folder. It
        // cannot replace the current folder's selected column.
        const auto selected = selected_column(*this, false);
        const auto* focused = workspace_listing().tree.track(bank, timeline_row());
        auto priority = [&](const ExposedTrack& item) {
            return std::tuple{selected ? item.column == *selected : item.drawing == current_id,
                              item.column == stage_options().last_opened, focused && item.title == focused->title,
                              item.drawing == current_id};
        };
        std::vector<const ExposedTrack*> choices;
        for (const auto& item : direct.tracks) {
            listed.insert(item.drawing);
            if (auto f = direct.folders->find(item.column); f != direct.folders->end()) {
                auto [slot, fresh] = representative.try_emplace(f->second, choices.size());
                if (!fresh) {
                    auto& prior = choices[slot->second];
                    if (priority(*prior) < priority(item))
                        prior = &item;
                    continue;
                }
            }
            choices.push_back(&item);
        }
        for (const auto* item : choices) {
            auto row = exposed_lane(project, *item, direct.folders);
            for (const auto& page : row.frames)
                listed.insert(page.id);
            if (!row.frames.empty())
                active.push_back(std::move(row));
        }
        for (auto& group : groups)
            std::erase_if(group, [&](const auto& page) {
                if (page.choice && (page.choice->main || !page.choice->version.empty()))
                    return false;
                if (page.id == current.id && !listed.contains(page.id))
                    return false;
                if (listed.contains(page.id) || page.place)
                    return true;
                return !project.track_stage(project.drawing(page.id)).has_value();
            });
    }
    for (std::size_t i = 0; i < groups.size(); ++i)
        if (!groups[i].empty())
            active.push_back({FilmStage(i), name, std::move(groups[i])});
    state.tracks_key = std::move(key);
    state.tracks = std::make_shared<const Lanes>(std::move(active));
    return state.tracks;
}
std::optional<DrawingId> App::background_plate() const {
    if (!preferences_.liquid.show_background || !project.active_id() || motion || in_light_page())
        return {};
    std::optional<DrawingId> single, matching;
    std::size_t count = 0;
    const auto n = std::to_string(frame + 1);
    for (auto& d : project.drawings()) {
        if (d.id == project.active_id() || d.pinned || film_stage(d, preferences_.liquid) != FilmStage::Background)
            continue;
        if (d.id == liquid.pages.background)
            return d.id;
        // CLIP layout and BG folders already follow their own sheet
        // visibility. Auto-picking them here would also reveal hidden BGs.
        if (d.stationary)
            continue;
        ++count;
        single = d.id;
        if (number_of(d) == n)
            matching = d.id;
    }
    return matching ? matching : count == 1 ? single : std::nullopt;
}
void App::toggle_background() {
    auto& on = preferences_.liquid.show_background;
    on = !on;
    if (on) {
        if (auto id = background_plate())
            request(*id, true);
        else
            message(tr("pager.bg_missing"));
    }
    composition.clear();
    rebuild = true;
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
}

void App::reveal_pager_track(MotionTrack selected, const PagerFolders& groups, std::optional<Placement> origin) {
    auto& state = stage_display[project.current_timeline()];
    const auto& list = workspace_listing();
    std::map<MotionTrack, bool> next;
    if (const auto target = groups.find(selected); target != groups.end()) {
        for (const auto& [lane, folder] : groups) {
            auto* node = list.tree.track(lane.first, lane.second);
            if (!node)
                continue;
            next[lane] = folder == target->second;
        }
    }
    // A direct flipper choice wins over an earlier eye setting. Root
    // artwork, including registration marks and camera guides, is untouched.
    if (const auto* n = list.tree.track(selected.first, selected.second); n && !list.paper.contains(n->id))
        next[selected] = true;
    auto range = origin ? project.timeline_span(origin->bank, {origin->track, origin->frame}) : std::nullopt;
    if (origin && !range)
        return;
    for (auto [key, show] : next) {
        auto& look = state.pager_eyes[key];
        if (range)
            look.set_range(unsigned(range->source.second), unsigned(range->source.second + range->count), show);
        else {
            look.visible = show;
            look.changes.clear();
        }
    }
    state.last_opened = selected;
    ++stage_epoch;
    invalidate_tracks(false);
    rebuild = true;
}
void App::pager_activate(const PagerPage& p) {
    const auto initial = MotionTrack{bank, timeline_row()};
    if (!p.id || !project.active_id() || opening.valid() || motion || gesture || helper_drag || dragging)
        return;
    if (std::ranges::find(project.drawings(), p.id, &Drawing::id) == project.drawings().end())
        return;
    auto& state = liquid.pages;
    draft_row.reset();
    if (p.reference) {
        // Retain the original table across a sequence of editable reference
        // drawings. Its references need not be registered on those drawings.
        paging_source = state.owner;
        light_refs.clear();
        for (const auto& page : state.light_pages)
            light_refs.emplace_back(page.id, page.registration);
        auto at = std::ranges::find(light_refs, ReferenceKey{p.id, p.registration});
        light_index = at == light_refs.end() ? 0 : std::size_t(at - light_refs.begin());
    } else {
        paging_source.reset();
        light_refs.clear();
    }
    bool bound = false;
    state.alternate.reset();
    if (p.place && project.sheet()) {
        auto at = *p.place;
        if (at.track < layers(project.sheet()->data(), at.bank).size() &&
            at.frame < std::size_t(project.sheet()->data().general.frame_count)) {
            if (p.apply_choice && p.choice && at.bank == ScoreBank::Derived &&
                project.resolve(at.bank, at.track, at.frame) == p.owner) {
                if (project.display_as(at.track, at.frame, p.choice->stage, p.id, p.choice->version)) {
                    clear_exposures();
                    preloaded_at.reset();
                }
            }
            if (p.blank || project.displayed(at.bank, at.track, at.frame) == p.id) {
                bank = at.bank;
                track = at.track;
                frame = at.frame;
                project.seek_display(bank, track, frame);
                state.sheet_anchor = at;
                bound = true;
            } else if (p.owner && p.choice) {
                state.sheet_anchor = at;
                state.alternate = p;
                frame = at.frame;
            }
        }
    } else if (p.owner && p.choice)
        state.alternate = p;
    if (!bound)
        project.activate(p.id);
    if (!p.reference && project.sheet()) {
        if (p.restore_eyes) {
            stage_display[project.current_timeline()].pager_eyes = *p.restore_eyes;
            stage_display[project.current_timeline()].last_opened = p.restore_opened;
            ++stage_epoch;
            invalidate_tracks(false);
        } else if (bound && p.place && !p.blank && !p.apply_choice &&
                   (initial != MotionTrack{p.place->bank, p.place->track} || p.scope || p.select_group)) {
            const auto destination = MotionTrack{p.place->bank, p.place->track};
            if (p.folders)
                reveal_pager_track(destination, *p.folders, p.scope);
            else if (!stage_options().pager_eyes.empty() || !stage_shown(destination) ||
                     (project.active_id() && !project.blank() && !track_appearances().empty()))
                reveal_pager_track(destination, {}, p.scope);
        }
    }
    unbound = !bound;
    playing = false;
    if (!p.reference) {
        state.track_anchor = p.id;
        timeline_selection.clear();
        timeline_anchor.reset();
    }
    // A pen down can follow this touch in the same input batch, before
    // layout or paint gets a chance to update the hit transform.
    position_paper(canvas_view);
    resolve_tool();
    composition.clear();
    refresh();
    for (const auto& [_, widget] : state.handles)
        if (scene().contains(widget))
            scene().invalidate(widget);
}
float PagerMotion::remaining(Clock::time_point now) const {
    if (duration.count() <= 0)
        return 0;
    const auto u = std::clamp(std::chrono::duration<float>(now - start) / duration, 0.f, 1.f);
    return (1 - u) * (1 - u) * (1 + 2 * u);
}

void App::pager_tick(Clock::time_point now) {
    auto& state = liquid.pages;
    if (state.serial != project_serial || home.visible || motion || opening.valid() || xview.open || file_view.open) {
        state.back.clear();
        state.pending.reset();
        state.drag.reset();
        state.slides.clear();
        return;
    }
    auto invalidate = [&](Id view) {
        auto found = state.handles.find(view);
        if (found != state.handles.end() && scene().contains(found->second))
            scene().invalidate(found->second);
    };
    std::erase_if(state.slides, [&](const auto& it) {
        invalidate(it.first);
        return !it.second.remaining(now) || !state.handles.contains(it.first);
    });
    std::erase_if(state.reverse_return, [&](Id view) { return !state.handles.contains(view); });
    if (gesture || dragging || helper_drag || releasing())
        return;
    if (state.pending) {
        auto next = *std::exchange(state.pending, {});
        pager_activate(next);
    }
    if (state.drag && state.drag->finish) {
        auto hold = std::move(*state.drag);
        state.drag.reset();
        const bool spring = hold.return_on_release && hold.index != hold.start_index;
        if (hold.keep_page && paging_source && project.active_id() && !project.active().reference_only &&
            panels.layout.orbs.contains(hold.view) && panels.layout.orbs.at(hold.view).role == OrbRole::LightPager) {
            const auto id = project.active_id();
            paging_source.reset();
            light_refs.clear();
            state.light_pages.clear();
            state.owner = 0;
            composition.clear();
            activate(id);
            position_paper(canvas_view);
        }
        if (!preferences_.liquid.reduce_motion && (hold.offset != 0 || hold.across != 0)) {
            state.slides[hold.view] = {hold.offset, hold.across, now, 130ms, std::move(hold.targets)};
            invalidate(hold.view);
        }
        if (spring) {
            // The interval is defined by where the pen stopped and where it
            // started. Changes in direction during the drag do not add pages.
            state.returning = hold.view;
            state.return_step = hold.index > hold.start_index ? -1.f : 1.f;
            state.back.push_back(hold.origin);
            if (state.policy == PageReturn::Sequential) {
                const auto& frames = hold.lanes->at(hold.start_row).frames;
                for (auto i = long(hold.start_index) - long(state.return_step); i != long(hold.index);
                     i -= long(state.return_step))
                    state.back.push_back(frames.at(std::size_t(i)));
            }
            state.next = now;
        }
        rebuild = true;
    }
    if (!state.back.empty() && now >= state.next) {
        const auto view = state.returning;
        auto page = state.back.back();
        state.back.pop_back();
        const int rate = project.sheet() ? project.sheet()->data().general.fps : 0;
        const auto step = std::chrono::microseconds(1000000 / std::clamp(rate > 0 ? rate : 24, 8, 60));
        if (!preferences_.liquid.reduce_motion && state.policy == PageReturn::Sequential) {
            auto& move = state.slides[view];
            const auto offset = move.along * move.remaining(now);
            move = {state.return_step + offset, 0, now, step, {}};
        } else
            state.slides.erase(view);
        pager_activate(page);
        invalidate(view);
        state.next = now + step;
    }
}

void App::pager_input(Id view, const ui::Event& e) {
    using enum ui::Input;
    auto& state = liquid.pages;
    auto& desk = panels.layout;
    if (!desk.orbs.contains(view) || !state.handles.contains(view))
        return;
    const auto id = state.handles.at(view);
    auto& orb = desk.orbs.at(view);
    const bool light = orb.role == OrbRole::LightPager;
    const auto now = Clock::now();
    if (e.type == Down) {
        if (gesture || helper_drag || dragging || motion || opening.valid() || free_transform || state.drag)
            return;
        state.back.clear();
        state.pending.reset();
        state.slides.erase(view);
        state.serial = project_serial;
        state.policy = state.return_mode(view, preferences_.liquid.page_return);
        auto& drag = state.drag.emplace();
        drag.view = view;
        drag.serial = project_serial;
        drag.press = e.position;
        drag.began = now;
        drag.initial_box = scene().bounds(id);
        drag.vertical = orb.pager_vertical;
        const Strip strip{drag.initial_box, drag.vertical};
        if (strip.resize().contains(e.position) || strip.grip().contains(e.position)) {
            drag.axis = strip.resize().contains(e.position) ? PageDrag::Resize : PageDrag::Move;
            drag.moving_box = drag.initial_box;
            show_pager_snap(0);
            return;
        }
        if (!strip.rail().contains(e.position)) {
            drag.axis = PageDrag::Control;
            drag.button = strip.hit(e.position, light);
            if (drag.button == PageDrag::Rotate || drag.button == PageDrag::Close || drag.button == PageDrag::None)
                return;
        }
        drag.lanes = pager_lanes(light);
        if (drag.lanes->empty())
            return;
        const auto* shown = light || unbound ? nullptr : project.display_at(bank, track, frame);
        const auto [row, index] = position(*drag.lanes, project.active_id(), frame, shown,
                                           !light && state.alternate ? &*state.alternate : nullptr,
                                           selected_column(*this, light), light ? light_registration() : 0);
        drag.row = drag.start_row = row;
        drag.index = drag.start_index = index;
        const auto& lane = drag.lanes->at(row);
        if (light) {
            // A cel selected on the timeline starts its own table, even if
            // the preceding flip included the same cel as a reference.
            state.owner = paging_source.value_or(project.active_id());
            state.light_pages = lane.frames;
        } else {
            if (!unbound)
                state.sheet_anchor = Placement{bank, track, frame};
            else if (state.track_anchor != project.active_id())
                state.sheet_anchor = lane.frames[index].place;
            state.track_anchor = project.active_id();
            state.original_track = lane.track;
        }
        drag.origin = {project.active_id(), unbound ? std::nullopt : std::optional(Placement{bank, track, frame}),
                       light && project.active_id() != state.owner, project.blank()};
        if (light)
            drag.origin.registration = light_registration();
        if (!light && unbound && state.alternate && state.alternate->id == project.active_id())
            drag.origin = *state.alternate;
        if (!light) {
            drag.origin.restore_eyes =
                std::make_shared<const std::map<MotionTrack, StageLook>>(stage_options().pager_eyes);
            drag.origin.restore_opened = stage_options().last_opened;
        }
        if (!light && !lane.column && !unbound && bank == ScoreBank::Derived && project.sheet() && !project.blank() &&
            (lane.stage == FilmStage::Animation || lane.stage == FilmStage::Cover) &&
            preferences_.liquid.single_stage) {
            drag.single = true;
            drag.origin.owner = shown ? shown->owner : project.active_id();
            drag.origin.choice = shown ? FilmOption{shown->stage, shown->image, shown->version}
                                       : FilmOption{lane.stage, project.active_id()};
        }
        const auto tiles = strip.tiles(*this, lane.frames, index);
        for (int i = 0; i < int(tiles.size()); ++i)
            if (tiles[i].id && tiles[i].rect.contains(e.position)) {
                drag.pressed_slot = i - 2;
                drag.dragged = tiles[i].id;
                break;
            }
        return;
    }
    if (!state.drag || state.drag->view != view || state.drag->finish)
        return;
    auto& drag = *state.drag;
    if (e.type == Cancel || e.type == Blur || state.serial != project_serial) {
        if (drag.origin.id && state.serial == project_serial &&
            (drag.row != drag.start_row || drag.index != drag.start_index || drag.level != drag.first_level)) {
            drag.origin.apply_choice = drag.single && drag.axis == PageDrag::Lane;
            state.pending = drag.origin;
        }
        show_pager_snap(0);
        state.drag.reset();
        clear_film_drop();
        rebuild = true;
        return;
    }
    if (e.type != Move && e.type != Up)
        return;
    const bool up = e.type == Up;
    const Strip strip{drag.initial_box, drag.vertical};
    const auto from = strip.local(drag.press), to = strip.local(e.position);
    const float dx = to.x - from.x, dy = to.y - from.y;
    const auto travel = std::hypot(dx, dy);
    const auto threshold = ui::TapOptions{}.travel;
    if (drag.axis == PageDrag::Resize) {
        const auto safe = liquid.free;
        auto next = strip.box;
        auto size = [](float wanted, float limit) {
            return std::clamp(wanted, std::min(limit, Strip::minimum), limit);
        };
        next.w = size(next.w + e.position.x - drag.press.x, safe.x + safe.w - next.x);
        next.h = size(next.h + e.position.y - drag.press.y, safe.y + safe.h - next.y);
        if (!std::isfinite(next.w) || !std::isfinite(next.h) || next.empty())
            return;
        drag.moving_box = next;
        if (desk.liquid)
            compact_pressure(view, next);
        scene().set_bounds(id, next);
        const Strip local{{0, 0, next.w, next.h}, drag.vertical};
        auto place = [&](Id key, Box b) {
            auto found = liquid.switches.find({view, key});
            if (found != liquid.switches.end() && scene().contains(found->second->widget))
                scene().set_bounds(found->second->widget, b);
        };
        place(14512, local.modes());
        place(light ? 14515 : 14514, local.through().inset(1));
        if (!light)
            place(14516, local.extra().inset(1));
        if (up) {
            orb.panel_size = drag.vertical ? P{next.h, next.w} : P{next.w, next.h};
            if (desk.liquid)
                desk.compact_pager_size = orb.panel_size;
            if (!orb.attached)
                orb.relative = {std::clamp((next.x + next.w * .5f - safe.x) / safe.w, 0.f, 1.f),
                                std::clamp((next.y + next.h * .5f - safe.y) / safe.h, 0.f, 1.f)};
            state.drag.reset();
            panels.changed = rebuild = true;
        }
        return;
    }
    if (drag.axis == PageDrag::Move) {
        auto center = P{strip.box.x + strip.box.w / 2 + e.position.x - drag.press.x,
                        strip.box.y + strip.box.h / 2 + e.position.y - drag.press.y};
        auto next = centered(center, liquid.free, strip.box.w, strip.box.h);
        drag.moving_box = next;
        if (desk.liquid)
            compact_pressure(view, next);
        scene().set_bounds(id, next);
        const auto nearby = desk.liquid && travel > threshold ? pager_snap(view, e.position, next) : 0;
        show_pager_snap(nearby);
        scene().invalidate(id);
        if (up) {
            if (travel > threshold)
                finish_timing_drag(view, {next.x + next.w * .5f, next.y + next.h * .5f}, drag.vertical, nearby);
            else
                open_pager_settings();
            state.drag.reset();
            rebuild = true;
        }
        return;
    }
    if (drag.axis == PageDrag::Control) {
        if (!up)
            return;
        const auto hit = travel <= threshold ? strip.hit(e.position, light) : PageDrag::None;
        if (drag.button != hit || hit == PageDrag::None) {
            state.drag.reset();
            return;
        }
        if (hit != PageDrag::Previous && hit != PageDrag::Next) {
            state.drag.reset();
            if (hit == PageDrag::Rotate)
                orb.pager_vertical = !orb.pager_vertical;
            else if (hit == PageDrag::Close) {
                // Keep strips that have a reopen control in the workspace.
                liquid.active = orb.attached;
                if (orb.attached || view == desk.standard_pager)
                    orb.open = false;
                else {
                    liquid.floating.forget(view);
                    desk.close(view);
                }
                state.handles.erase(view);
                state.slides.erase(view);
            } else if (hit == PageDrag::Through)
                toggle_page_others();
            else if (hit == PageDrag::Single)
                toggle_single_stage();
            else if (light)
                register_neighbors();
            else
                toggle_background();
            panels.changed = rebuild = true;
            return;
        }
    }
    if (!drag.lanes || drag.lanes->empty()) {
        if (up)
            state.drag.reset();
        return;
    }
    if (drag.axis == PageDrag::Pending && travel > threshold)
        drag.axis = std::abs(dx) >= std::abs(dy) ? PageDrag::Page : PageDrag::Lane;
    auto page = [&](std::size_t row, std::size_t index, const PagerPage& next) {
        if (row == drag.row && index == drag.index)
            return;
        drag.row = row;
        drag.index = index;
        if (gesture || dragging || helper_drag || releasing())
            state.pending = next;
        else
            pager_activate(next);
    };
    auto step = [&](long relative) {
        auto& frames = drag.lanes->at(drag.start_row).frames;
        const auto at = std::size_t(std::clamp<long>(long(drag.start_index) + relative, 0, long(frames.size() - 1)));
        page(drag.start_row, at, at == drag.start_index ? drag.origin : frames[at]);
    };
    auto rubber = [](float over) { return over / (1.f + 4 * std::abs(over)); };
    if ((drag.axis == PageDrag::Pending || drag.axis == PageDrag::Control) && up) {
        if (drag.button == PageDrag::Previous)
            step(-1);
        else if (drag.button == PageDrag::Next)
            step(1);
        else if (drag.pressed_slot)
            step(drag.pressed_slot);
        else if (light && drag.lanes->front().frames.size() == 1)
            register_neighbors();
        drag.offset = float(long(drag.index) - long(drag.start_index));
    } else if (drag.axis == PageDrag::Page) {
        auto amount = dx / strip.pitch();
        long n = std::lround(-amount);
        if (up && !n && now - drag.began < ui::TapOptions{}.duration && std::abs(dx) > threshold)
            n = dx < 0 ? 1 : -1;
        step(n);
        drag.offset = amount + float(long(drag.index) - long(drag.start_index));
        if (long(drag.index) != long(drag.start_index) + n)
            drag.offset = rubber(drag.offset);
    } else if (drag.axis == PageDrag::Lane && drag.single) {
        if (drag.levels.empty()) {
            const auto source = *drag.origin.place;
            for (const auto& option : stage_choices(source.track, source.frame)) {
                if (!drag.levels.empty() && option.stage == drag.levels.back().stage)
                    continue;
                if (option.stage == drag.origin.choice->stage) {
                    drag.first_level = drag.level = drag.levels.size();
                    drag.levels.push_back(*drag.origin.choice);
                } else
                    drag.levels.push_back(option);
            }
        }
        if (!drag.levels.empty()) {
            const auto distance = dy / strip.cross_pitch();
            auto n = std::lround(-distance);
            if (up && !n && now - drag.began < ui::TapOptions{}.duration && std::abs(dy) > threshold)
                n = dy < 0 ? 1 : -1;
            const auto target =
                std::size_t(std::clamp<long>(long(drag.first_level) + n, 0, long(drag.levels.size() - 1)));
            if (drag.level != target) {
                drag.level = target;
                const auto& option = drag.levels[target];
                auto next = drag.origin;
                next.id = option.image;
                next.choice = option;
                next.apply_choice = true;
                if (gesture || dragging || helper_drag || releasing())
                    state.pending = next;
                else
                    pager_activate(next);
            }
            drag.across = distance + float(long(drag.level) - long(drag.first_level));
            if (long(drag.level) != long(drag.first_level) + n)
                drag.across = rubber(drag.across);
        }
    } else if (drag.axis == PageDrag::Lane && !light) {
        if (drag.targets.empty()) {
            // Freeze the correspondence during this swipe. Changing the
            // displayed bank must not move the time anchor to an earlier key.
            for (const auto& lane : *drag.lanes)
                drag.targets.push_back(stage_target(project, lane, state.sheet_anchor,
                                                    drag.origin.owner ? drag.origin.owner : drag.origin.id,
                                                    drag.start_index));
            if (preferences_.liquid.single_stage)
                for (auto& target : drag.targets)
                    if (target)
                        target->page.scope = state.sheet_anchor;
            drag.targets[drag.start_row] = PageDrag::Target{drag.start_index, drag.origin};
        }
        const auto distance = dy / strip.cross_pitch();
        auto n = std::lround(-distance);
        if (up && !n && now - drag.began < ui::TapOptions{}.duration && std::abs(dy) > threshold)
            n = dy < 0 ? 1 : -1;
        auto row = std::size_t(std::clamp<long>(long(drag.start_row) + n, 0, long(drag.targets.size() - 1)));
        if (const auto& dest = drag.targets[row])
            page(row, dest->index, dest->page);
        else if (up)
            message(tr("pager.noExposure"));
        drag.across = distance + float(long(drag.row) - long(drag.start_row));
        if (long(drag.row) != long(drag.start_row) + n)
            drag.across = rubber(drag.across);
    }
    scene().invalidate(id);
    if (!light && drag.dragged && !strip.box.contains(e.position) && !gesture && !drag.drew) {
        auto hit = scene().hit(e.position, e.surface);
        bool over_light = false;
        for (; hit; hit = scene().get(hit).parent)
            if (light_drop_targets.contains(hit)) {
                over_light = true;
                break;
            }
        if (over_light && drag.dragged != drag.origin.id) {
            if (up) {
                auto original = drag.origin;
                const auto source = drag.dragged;
                state.drag.reset();
                pager_activate(original);
                move_film(source, e, true);
                return;
            }
            move_film(drag.dragged, e, false);
        } else
            clear_film_drop();
    } else if (film_drop)
        clear_film_drop();
    if (!up)
        return;
    drag.finish = true;
    const bool slow = drag.drew || now - drag.began >= ui::TapOptions{}.duration;
    drag.keep_page = state.policy == PageReturn::Stay && drag.index != drag.start_index;
    drag.return_on_release = drag.axis == PageDrag::Page && slow && state.policy != PageReturn::Stay;
    pager_tick(now);
}
ui::Rect App::pager_bounds(Id view) const {
    auto box = pager_home(view);
    const auto offset = liquid.windows.displacement(view);
    box.x += offset.x;
    box.y += offset.y;
    return box;
}
ui::Rect App::pager_home(Id view) const {
    const auto& desk = panels.layout;
    const auto& placement = desk.orbs.at(view);
    const bool vertical = placement.pager_vertical;
    const auto size = placement.panel_size == P{} ? StudioLayout::default_pager_size : placement.panel_size;
    const float length = std::max(Strip::minimum, size.x);
    const float depth = std::max(Strip::minimum, size.y);
    auto middle = orb_point(liquid.free, placement);
    if (placement.attached && desk.orbs.contains(placement.attached)) {
        const auto parent = displayed_orb(placement.attached);
        const auto at = orb_point(liquid.free, parent);
        const float y = at.y < liquid.free.y + liquid.free.h / 2 ? 1.f : -1.f;
        const float x = at.x < liquid.free.x + liquid.free.w / 2 ? 1.f : -1.f;
        float reach = parent.radius;
        for (auto r : satellite_bounds(liquid.free, parent, 2, {}, &desk, &liquid, placement.attached))
            reach = std::max(reach, (r.x + r.w * .5f - at.x) * x + r.w * .5f);
        const float extent = std::max(length, depth);
        middle = {at.x + x * (reach + extent * .5f + 9), at.y + y * 46.f};
        // Both orientations stay clear of the parent and its satellites.
        const auto anchor = centered(middle, liquid.free, extent, extent);
        middle = {anchor.x + anchor.w / 2, anchor.y + anchor.h / 2};
    }
    return centered(middle, liquid.free, vertical ? depth : length, vertical ? length : depth);
}
void App::pager_control(Id view, int& z) {
    const auto& placement = panels.layout.orbs.at(view);
    const bool light = placement.role == OrbRole::LightPager;
    const bool vertical = placement.pager_vertical;
    const auto& drag = liquid.pages.drag;
    const auto keep = liquid.pages.return_mode(view, preferences_.liquid.page_return) == PageReturn::Stay;
    static constexpr auto yellow = ui::Color::rgb(0xffce36);
    const auto box = drag && drag->view == view && (drag->axis == PageDrag::Move || drag->axis == PageDrag::Resize)
                         ? drag->moving_box
                         : pager_bounds(view);
    auto data = pager_lanes(light);
    auto id = Id(light ? 14511 : 14510);
    if (scene().contains(id))
        id = dynamic_id++;
    liquid.pages.handles[view] = id;
    ui::Widget w{id, 0, ui::Kind::Canvas, box, z++};
    w.independent_touch = true;
    w.tip = tr("pager.motion_hint");
    w.accessible_name = tr(light ? "pager.light" : "pager.track");
    w.on_event = [this, view](auto&, Id, const auto& event) { pager_input(view, event); };
    w.paint = [this, view, light, vertical, data, keep](auto& p, Box b) {
        auto c = ui::palette(scene().theme());
        auto surface = c.panel;
        if (preferences_.placement == GlassPlacement::Off)
            p.box(b, surface, 18);
        else {
            surface.a = .76f;
            p.glass(b, surface, 18, scene().glass());
        }
        Strip strip{b, vertical};
        auto& state = liquid.pages;
        auto* held = state.drag && state.drag->view == view ? &*state.drag : nullptr;
        const auto& rows = held && held->lanes ? *held->lanes : *data;
        const auto* shown = light || unbound ? nullptr : project.display_at(bank, track, frame);
        auto [row, index] =
            position(rows, project.active_id(), frame, shown, !light && state.alternate ? &*state.alternate : nullptr,
                     selected_column(*this, light), light ? light_registration() : 0);
        if (held && held->lanes) {
            row = held->row;
            index = held->index;
        }
        auto grip = strip.grip();
        const auto text = rows.empty()               ? tr(light ? "pager.light" : "pager.track")
                          : !rows[row].group.empty() ? rows[row].group
                                                     : stage_title(shown ? shown->stage : rows[row].stage);
        const bool moving = held && held->axis == PageDrag::Move;
        const Box handle{grip.x + 7, grip.y + 5, grip.w - 10, grip.h - 10};
        p.box(handle, moving ? c.accent : ui::Color::rgb(0x8093a5, .20f), 10);
        glyph(p, {handle.x + 1, handle.y, 23, handle.h}, Glyph::Drag, moving ? c.on_accent : c.ink, 16);
        if (handle.w > 67)
            p.text({handle.x + 23, handle.y, handle.w - 26, handle.h},
                   text +
                       (rows.empty() || light || (vertical && rows[row].group.empty()) ? "" : " · " + rows[row].track),
                   moving ? c.on_accent : c.ink, vertical ? 10 : 12, ui::Align::Left);
        glyph(p, strip.rotate(), Glyph::Orientation, c.ink, 18);
        glyph(p, strip.close(), Glyph::Collapse, c.secondary, 16);
        const auto grip_ink = held && held->axis == PageDrag::Resize ? c.accent : c.secondary;
        for (float n : {6, 11, 16})
            p.line({b.x + b.w - 7 - n, b.y + b.h - 7}, {b.x + b.w - 7, b.y + b.h - 7 - n}, grip_ink, 1.6f);
        auto snap = [&] {
            if (!moving || !state.snap_target || !panels.layout.panels.contains(state.snap_target))
                return;
            const bool onto_light = panels.layout.panels.at(state.snap_target).kind == Panel::LightTable;
            auto ink = onto_light ? ui::Color::rgb(0xffa07b) : c.accent;
            auto hint = strip.rail().inset(4);
            hint.y += hint.h * .5f - 15;
            hint.h = 30;
            p.box(hint, ink, 15);
            p.text(hint, tr(onto_light ? "pager.attach_tip" : "pager.track_tip"), ui::Color::rgb(0x142033), 12,
                   ui::Align::Center);
        };
        if (rows.empty()) {
            p.text(strip.rail().inset(6), tr(light ? "pager.drop_here" : "pager.track"), c.secondary, 12,
                   ui::Align::Center);
            snap();
            return;
        }
        const auto& line = rows.at(row).frames;
        float offset = 0, across = 0;
        const std::vector<std::optional<PageDrag::Target>>* targets = nullptr;
        if (held && held->lanes) {
            offset = held->offset;
            across = held->across;
            targets = &held->targets;
        } else if (auto at = state.slides.find(view); at != state.slides.end()) {
            const auto weight = at->second.remaining(Clock::now());
            offset = at->second.along * weight;
            across = at->second.across * weight;
            targets = &at->second.targets;
        }
        auto clip = p.clipped(strip.rail());
        const auto accent = light ? ui::Color::rgb(0xf17960) : c.accent;
        const auto lights = paging_source ? project.references_for(*paging_source) : project.references();
        auto draw_row = [&](std::size_t lane, std::size_t active, float shift, const FilmOption* flip = nullptr) {
            const auto& pages = rows[lane].frames;
            const bool single = held && held->single && !held->levels.empty();
            auto replacement = flip ? flip : single ? &held->levels[held->level] : nullptr;
            const auto tiles = strip.tiles(*this, pages, active, offset, shift, replacement, flip != nullptr);
            for (int i = 0; i < int(tiles.size()); ++i) {
                const auto& [rect, page_id, choice, image] = tiles[i];
                const auto visible = rect.clipped(strip.rail());
                if (!page_id || visible.empty())
                    continue;
                const auto d = i - 2;
                const auto& film = project.drawing(page_id);
                const bool current = !d && row == lane;
                auto tone = choice && choice->stage != FilmStage::Animation ? ui::Color::rgb(stage_color(choice->stage))
                            : current                                       ? accent
                                                                            : c.edge;
                if (current && keep)
                    tone = yellow;
                clip.box(rect, c.background);
                if (image && image->width && image->height) {
                    const auto dim = std::min(1.f, std::abs(d + offset) + std::abs(shift));
                    clip.image(rect, image, 1 - .39f * dim);
                }
                clip.box(rect, ui::Color::rgb(0, 0), 1, tone, current && keep ? 3 : current || choice ? 2 : 1);
                if (visible.w >= 9 && visible.h >= 10 &&
                    std::ranges::find(lights, page_id, &Reference::id) != lights.end()) {
                    const auto size = std::min({17.f, visible.w - 2, visible.h - 3});
                    light_table_badge(clip, {visible.x + 1, visible.y + 2, size, size});
                }
                if (visible.w < 30 || visible.h < 23)
                    continue;
                auto code = film.number.empty() ? utf8(path_of(film.name).stem()) : film.number;
                auto width = std::min(visible.w - 6, std::max(24.f, 9 + 7.f * code.size()));
                const auto tag = Box{visible.x + visible.w - width - 3, visible.y + visible.h - 19, width, 16};
                const bool special = choice && choice->stage != FilmStage::Animation;
                clip.box(tag, special || current ? tone : ui::Color::rgb(0x1b2230, .76f), 5);
                clip.text(tag, code,
                          (special || (current && keep)) ? ui::Color::rgb(0x17202b)
                          : current                      ? (light ? ui::Color::rgb(0x26110c) : c.on_accent)
                                                         : ui::Color::rgb(0xffffff),
                          11, ui::Align::Center);
            }
        };
        draw_row(row, index, across);
        if (across && held && held->single && !held->levels.empty()) {
            const long other = long(held->level) + (across < 0 ? 1 : -1);
            if (other >= 0 && other < long(held->levels.size()))
                draw_row(row, index, across + (across < 0 ? 1.f : -1.f), &held->levels[std::size_t(other)]);
        }
        if (across && targets && targets->size() == rows.size()) {
            const long other = long(row) + (across < 0 ? 1 : -1);
            if (other >= 0 && other < long(rows.size()) && targets->at(other))
                draw_row(std::size_t(other), targets->at(other)->index, across + (across < 0 ? 1.f : -1.f));
        }
        glyph(p, strip.previous(), vertical ? Glyph::Up : Glyph::Back, index ? c.ink : c.edge, 15);
        glyph(p, strip.next(), vertical ? Glyph::Down : Glyph::Forward, index + 1 < line.size() ? c.ink : c.edge, 15);
        const auto counter = std::to_string(index + 1) + " / " + std::to_string(line.size());
        const auto width = b.w - strip.cell() * 4 - Strip::corner;
        if (vertical || width < 60) {
            const auto area = strip.rail();
            Box marker{area.x + 3, area.y + area.h - 20, std::min(72.f, area.w - 6), 18};
            p.box(marker, ui::Color::rgb(0x1b2230, .8f), 5);
            p.text(marker, counter, ui::Color::rgb(0xffffff), 10, ui::Align::Center);
        } else {
            p.text(strip.foot(2 * strip.cell(), width), counter, c.ink, 12, ui::Align::Center);
        }
        if (light)
            glyph(p, strip.extra(), Glyph::Add, c.ink, 17);
        snap();
    };
    put(std::move(w));
    if (light)
        light_drop_targets[id] = {view, ReferenceScope::Drawing};
    const auto a = scene().contains(14512) ? dynamic_id++ : Id{14512};
    const auto b = scene().contains(14513) ? dynamic_id++ : Id{14513};
    const Strip local{{0, 0, box.w, box.h}, vertical};
    auto mode = [&](bool table, Id segment, Glyph icon) {
        auto name = tr(table ? "pager.light" : "pager.track");
        if (table == light && keep)
            name += " · " + tr("pager.keepOn");
        auto tip = table == light ? tr(keep ? "pager.resumeReturn" : "pager.keep") : name;
        return SwitchChoice{segment,
                            name,
                            [this, view, table, light] {
                                if (table != light) {
                                    switch_pager(view);
                                    return;
                                }
                                auto& state = liquid.pages;
                                if (!state.reverse_return.erase(view))
                                    state.reverse_return.insert(view);
                                if (state.drag && state.drag->view == view)
                                    state.policy = state.return_mode(view, preferences_.liquid.page_return);
                                if (state.returning == view)
                                    state.back.clear();
                                state.slides.erase(view);
                                rebuild = true;
                            },
                            icon,
                            true,
                            tip};
    };
    std::optional<SwitchTint> tint;
    if (keep)
        tint = SwitchTint{yellow, ui::Color::rgb(0x17202b)};
    switch_row(14512, id, local.modes(), {mode(false, a, Glyph::Timeline), mode(true, b, Glyph::Light)}, light ? 1 : 0,
               view, tint);
    if (!light)
        glass_toggle(
            14516, id, local.extra().inset(1), tr("film.bg"), preferences_.liquid.show_background,
            [this] { toggle_background(); }, true, tr("pager.bg"), view, Glyph::Photo);
    const auto label = tr(light ? "pager.through" : "versions.single");
    glass_toggle(
        light ? 14515 : 14514, id, local.through().inset(1), label,
        light ? project.light_display().show_all : preferences_.liquid.single_stage,
        [this, light] {
            if (light)
                toggle_page_others();
            else
                toggle_single_stage();
        },
        true, tr(light ? "pager.through_hint" : "versions.singleOn"), view, light ? Glyph::Layers : Glyph::File);
}
void App::open_pager_settings() {
    liquid.pages.selected_track = 0;
    liquid.pages.track_draft.reset();
    liquid.pages.suffix_fields = preferences_.liquid.suffixes;
    liquid.pages.policy = preferences_.liquid.page_return;
    liquid.pages.notice.clear();
    liquid.pages.show_background_draft = preferences_.liquid.show_background;
    liquid.pages.background_draft = liquid.pages.background;
    liquid.pager_settings = rebuild = true;
}
void App::pager_settings(Box area) {
    auto& state = liquid.pages;
    const auto w = std::min(502.f, area.w - 18), h = std::min(429.f, area.h - 14);
    auto close = [this] {
        liquid.pager_settings = false;
        rebuild = true;
    };
    ui::Widget modal{Dlg, 0, ui::Kind::Modal, centered({area.x + area.w / 2, area.y + area.h / 2}, area, w, h), 45};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 18;
    auto finish = [this, close](SettingsChoice choice) {
        if (choice == SettingsChoice::Discard) {
            close();
            return;
        }
        std::set<std::string> seen;
        auto& draft = liquid.pages;
        for (auto& field : draft.suffix_fields)
            for (auto& item : split(field))
                if (item.find_first_of("/\\") != std::string::npos || !seen.insert(item).second) {
                    draft.notice = tr("pager.bad_suffix");
                    rebuild = true;
                    return;
                }
        auto next = preferences_;
        next.liquid.suffixes = draft.suffix_fields;
        if (draft.policy != preferences_.liquid.page_return)
            draft.reverse_return.clear();
        next.liquid.page_return = draft.policy;
        next.liquid.show_background = draft.show_background_draft;
        const bool refresh = draft.background != draft.background_draft ||
                             preferences_.liquid.show_background != draft.show_background_draft;
        if (choice == SettingsChoice::Session && !temporary_settings.contains(SettingsArea::Pager))
            temporary_plate = std::pair{project_serial, draft.background};
        apply_preferences(SettingsArea::Pager, std::move(next), choice);
        if (choice == SettingsChoice::Save)
            temporary_plate.reset();
        draft.background = draft.background_draft;
        if (refresh) {
            if (auto id = background_plate())
                request(*id, true);
            composition.clear();
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
        }
        panels.changed = true;
        close();
        if (draft.track_draft) {
            const auto choice = *draft.track_draft;
            draft.track_draft.reset();
            draft.tracks.reset();
            draft.original_track.clear();
            draft.sheet_anchor.reset();
            draft.alternate.reset();
            draft.back.clear();
            draft.pending.reset();
            draft.track_anchor = 0;
            paging_source.reset();
            light_refs.clear();
            if (choice.folders && choice.id && choice.place && project.sheet()) {
                pager_activate(choice);
            } else if (choice.place && project.sheet()) {
                bank = choice.place->bank;
                track = choice.place->track;
                seek(choice.place->frame);
            } else if (choice.id)
                activate(choice.id);
        }
    };
    settings_modal(std::move(modal), SettingsClose, [this, finish] {
        const auto& edit = liquid.pages;
        const auto& p = preferences_.liquid;
        request_settings_exit(SettingsArea::Pager,
                              edit.track_draft.has_value() || edit.suffix_fields != p.suffixes ||
                                  edit.policy != p.page_return || edit.background != edit.background_draft ||
                                  edit.show_background_draft != p.show_background,
                              finish);
    });
    label(25200, Dlg, {20, 9, w - 38, 31}, tr("pager.settings"), 17);
    label(25201, Dlg, {20, 50, 145, 34}, tr("pager.rest"), 13);
    dropdown(25202, Dlg, {166, 50, w - 186, 34}, {tr("pager.path"), tr("pager.direct"), tr("pager.stay")},
             unsigned(state.policy), [this](auto i) { liquid.pages.policy = PageReturn(i); });
    for (unsigned i = 0; i < 3; ++i) {
        auto y = 95 + 41.f * i;
        label(25203 + i, Dlg, {20, y, 136, 32}, tr(stages[2 + i]), 13);
        ui::Widget field{25206 + i, Dlg, ui::Kind::TextField, {166, y, w - 186, 32}, 0, state.suffix_fields[i]};
        field.on_event = [this, i](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Change)
                liquid.pages.suffix_fields[i] = s.get(id).text;
        };
        put(std::move(field));
    }
    std::vector<std::string> names{tr("pager.bg_auto")};
    std::vector<DrawingId> ids{0};
    std::size_t selected = 0;
    for (auto& d : project.drawings())
        if (film_stage(d, preferences_.liquid) == FilmStage::Background) {
            if (state.background_draft == d.id)
                selected = ids.size();
            ids.push_back(d.id);
            names.push_back(d.name);
        }
    glass_toggle(
        25209, Dlg, {20, 222, 52, 33}, tr("pager.bg"), state.show_background_draft,
        [this] {
            auto& draft = liquid.pages.show_background_draft;
            draft = !draft;
            rebuild = true;
        },
        true, {}, 0, Glyph::Photo);
    dropdown(25210, Dlg, {81, 222, w - 101, 33}, std::move(names), selected, [this, ids](auto n) {
        liquid.pages.background_draft = ids.at(n);
        liquid.pages.show_background_draft = true;
        rebuild = true;
    });
    std::vector<std::string> track_names{tr("pager.currentTrack")};
    std::vector<PagerPage> destinations(1);
    const auto exposed = at_playhead(*this, frame);
    if (!exposed.tracks.empty()) {
        for (const auto& row : exposed.tracks) {
            track_names.push_back(row.group + " / " + row.title);
            auto& page = destinations.emplace_back();
            page.id = row.drawing;
            page.place = Placement{row.column.first, row.column.second, frame};
            page.folders = exposed.folders;
            page.select_group = true;
            if (preferences_.liquid.single_stage && !unbound)
                page.scope = Placement{bank, track, frame};
        }
    } else if (project.sheet()) {
        for (auto which : {ScoreBank::Derived, ScoreBank::Primary}) {
            const auto& list = layers(project.sheet()->data(), which);
            for (std::size_t i = 0; i < list.size(); ++i) {
                const auto track_id = project.film_track(which, i);
                auto title = stage_title(which == ScoreBank::Primary ? FilmStage::Key : FilmStage::Animation) + " · " +
                             track_id.name;
                track_names.push_back(std::move(title));
                destinations.push_back({0, Placement{which, i, frame}});
            }
        }
    } else {
        FilmSelection seen;
        for (const auto& item : project.drawings()) {
            if (item.pinned || item.reference_only || item.track.empty() ||
                !seen.insert({item.bank, item.track}).second)
                continue;
            track_names.push_back(stage_title(film_stage(item, preferences_.liquid)) + " · " + item.track);
            destinations.push_back({item.id});
        }
    }
    if (destinations.size() > 1) {
        label(25215, Dlg, {20, 263, 137, 33}, tr("pager.pickTrack"), 13);
        dropdown(
            25216, Dlg, {166, 263, w - 186, 33}, std::move(track_names), state.selected_track,
            [this, choices = std::move(destinations)](auto i) {
                auto& draft = liquid.pages;
                draft.selected_track = i;
                if (i)
                    draft.track_draft = choices.at(i);
                else
                    draft.track_draft.reset();
            },
            true);
    } else if (h >= 393)
        label(25211, Dlg, {18, 260, w - 36, 56}, tr("pager.motion_hint"), 12);
    if (h >= 403 || !state.notice.empty())
        label(25212, Dlg, {18, h - 107, w - 36, 48}, state.notice.empty() ? tr("pager.hint") : state.notice, 12);
    button(25213, Dlg, {w - 224, h - 51, 94, 34}, tr("settings.close"), [this] { dismiss_settings(); });
    button(
        25214, Dlg, {w - 120, h - 51, 102, 34}, tr("dialogs.done"),
        [this, finish] {
            finish(!opts.settings.empty() && !settings_error ? SettingsChoice::Save : SettingsChoice::Session);
        },
        true);
}
}  // namespace retas::studio
