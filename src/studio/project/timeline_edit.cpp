#include "cut_io.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/operations.hpp"
#include "../../document/mask_relocation.hpp"
#include "labels.hpp"
#include <algorithm>
#include <limits>

namespace retas::studio {
namespace {
using Point = TimelinePoint;
using Cells = std::vector<ScoreCell>;
void ensure(bool ok, const char* message = "timing.badMove") {
    if (!ok)
        throw std::invalid_argument(message);
}
std::size_t hold_start(const Cells& cells, std::size_t frame) {
    while (frame && !(cells[frame].marker & 9))
        --frame;
    return frame;
}
std::size_t hold_end(const Cells& cells, std::size_t frame) {
    while (frame + 1 < cells.size() && !(cells[frame + 1].marker & 9))
        ++frame;
    return frame;
}
struct Route {
    DrawingId id{};
    std::optional<ScoreBank> bank;
    std::string track, number, name;
    std::int32_t position{};
    explicit Route(const Drawing& d)
        : id(d.id), bank(d.bank), track(d.track), number(d.number), name(d.name), position(d.position) {}
    void set(Drawing& d) const {
        d.bank = bank;
        d.track = track;
        d.number = number;
        d.name = name;
        d.position = position;
    }
};
struct Names {
    std::set<unsigned> taken;
    std::set<std::string> files;
    std::int32_t last{};
    unsigned width{}, next{1};
    void reserve(const std::string& text) {
        if (auto n = drawing_number(text))
            taken.insert(*n);
    }
    void include(const Drawing& d) {
        reserve(d.number);
        files.insert(ascii_lower(d.name));
        last = std::max(last, d.position);
        const auto stem = utf8(path_of(d.name).stem());
        const auto start = stem.find_last_not_of("0123456789") + 1;
        if (start < stem.size() && stem[start] == '0' && stem.size() - start <= 8)
            width = std::max(width, unsigned(stem.size() - start));
    }
    Route allocate(const Drawing& d, ScoreBank bank, const std::string& track) {
        Route out(d);
        out.track = track;
        out.bank = bank;
        auto ext = utf8(path_of(d.name).extension());
        for (;; ++next) {
            ensure(next < 100000000 && last < INT_MAX, "film.need_number");
            if (taken.contains(next))
                continue;
            auto label = std::to_string(next);
            auto file = track + std::string(width > label.size() ? width - label.size() : 0, '0') + label + ext;
            if (!files.insert(ascii_lower(file)).second)
                continue;
            taken.insert(next++);
            out.number = std::move(label);
            out.name = std::move(file);
            out.position = ++last;
            return out;
        }
    }
};
}  // namespace

DrawingId DraftLane::at(std::size_t f) const {
    auto it = keys.upper_bound(f);
    return it == keys.begin() ? 0 : std::prev(it)->second;
}
struct Project::TimingChange final : ScoreAttachment {
    ScoreBank bank{};
    std::vector<DraftLane> before, after;
    std::vector<Route> original, moved;
    std::vector<Drawing> copies;
    std::set<std::size_t> touched;
    std::vector<TimelineSpan> transfers;
    std::optional<std::pair<Binding, DrawingId>> assignment;
    bool was_unlinked{};
};
bool Project::assign_number(const Binding& key, std::size_t f, DrawingId id) {
    // A new number binding belongs to the same undo step as the key that
    // introduced it. An unresolved existing label may need only the binding.
    auto step = std::make_shared<TimingChange>();
    step->bank = key.bank;
    step->touched.insert(key.track);
    step->assignment.emplace(key, id);
    auto [it, inserted] = mappings_.try_emplace(key, id);
    ensure(inserted || !it->second, "film.number_used");
    step->was_unlinked = !inserted;
    it->second = id;
    try {
        const bool same_hold =
            step->was_unlinked && held_label(sheet()->data(), key.bank, key.track, f, encoding()) == key.label;
        const bool changed =
            !same_hold && set_exposure(*sheet(), key.bank, key.track, f, {Mark::Drawing, key.label}, encoding());
        sheet()->attach_edit(step, !changed);
    } catch (...) {
        if (inserted)
            mappings_.erase(it);
        else
            it->second.reset();
        throw;
    }
    ++mapping_generation_;
    ++timing_revision_;
    return true;
}
bool Project::timing_uses(const std::set<DrawingId>& ids) const {
    return std::ranges::any_of(pages_, [&](const Page& page) {
        return page.score->any_attachment([&](const ScoreAttachment& item) {
            const auto* edit = dynamic_cast<const TimingChange*>(&item);
            if (!edit)
                return false;
            if (edit->assignment && ids.contains(edit->assignment->second)) {
                auto override = mappings_.find(edit->assignment->first);
                if (override == mappings_.end() || override->second)
                    return true;
            }
            for (const auto* lanes : {&edit->before, &edit->after})
                for (const auto& lane : *lanes)
                    for (auto [_, id] : lane.keys)
                        if (ids.contains(id))
                            return true;
            for (const auto& copy : edit->copies)
                if (ids.contains(copy.id))
                    return true;
            for (const auto& route : edit->original)
                if (ids.contains(route.id))
                    return true;
            return false;
        });
    });
}
void Project::changed_timing() {
    ++timing_revision_;
    ++light_revision_;
    ++display_epoch_;
}
std::size_t Project::timeline_tracks() const {
    return sheet() ? sheet()->data().derived_layers.size() + drafts_.size() : 0;
}
bool Project::pending_relocations() const {
    return !withdrawn_.empty() || std::ranges::any_of(drawings_, [](const auto& d) { return d.relocating; });
}
bool Project::track_locked(ScoreBank bank, std::size_t row) const {
    if (!sheet() || sheet_locked() || row >= timeline_tracks())
        return true;
    auto count = sheet()->data().derived_layers.size();
    return row < count ? sheet()->protection().locked(bank, row) : drafts_.at(row - count).locked;
}
void Project::lock_sheet(bool on) {
    if (!sheet() || sheet_locked() == on)
        return;
    auto p = sheet()->protection();
    p.sheet = on;
    sheet()->protect(std::move(p));
    changed_timing();
}
void Project::lock_track(ScoreBank bank, std::size_t row, bool on) {
    ensure(sheet() && row < timeline_tracks(), "xsheet.outside");
    ensure(!sheet_locked(), "timing.lockedSheet");
    if (track_locked(bank, row) == on)
        return;
    auto count = sheet()->data().derived_layers.size();
    if (row >= count)
        drafts_.at(row - count).locked = on;
    else {
        auto p = sheet()->protection();
        if (on)
            p.tracks.emplace(bank, row);
        else
            p.tracks.erase({bank, row});
        sheet()->protect(std::move(p));
    }
    changed_timing();
}
namespace {
void validate_lane(std::span<const DraftLane> drafts, const std::string& name) {
    ensure(!name.empty() && name.size() <= 255 && !std::ranges::any_of(name, [](unsigned char c) { return c < 32; }) &&
               drafts.size() < score_max_layers && std::ranges::find(drafts, name, &DraftLane::name) == drafts.end(),
           "timing.draftName");
}
}  // namespace
std::size_t Project::add_draft(std::string name) {
    ensure(sheet() && !sheet_locked(), "timing.lockedSheet");
    validate_lane(drafts_, name);
    auto step = std::make_shared<TimingChange>();
    step->after = drafts_;
    step->after.push_back({std::move(name)});
    step->touched.insert(timeline_tracks());
    commit_timing(std::move(step), {});
    return timeline_tracks() - 1;
}
DrawingId Project::new_draft(std::size_t row, std::size_t frame, std::string name) {
    ensure(sheet() && !sheet_locked(), "timing.lockedSheet");
    const auto first = sheet()->data().derived_layers.size();
    const auto frames = std::size_t(sheet()->data().general.frame_count);
    ensure(frame < frames && row >= first && row <= timeline_tracks() && !drawings_.empty(), "xsheet.outside");
    if (row == timeline_tracks())
        validate_lane(drafts_, name);
    else {
        ensure(!track_locked(ScoreBank::Derived, row), "timing.lockedTrack");
        ensure(!drafts_[row - first].at(frame), "timing.overwrite");
    }
    const auto& base = (active_ ? active() : drawings_.front()).document->data.base;
    auto data = make_document(base.width(), base.height(), 32, base.dpi);
    data.base = base;
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(base, default_application_preferences())};
    // Keep the drawing in a film folder distinct from every formal column.
    // This also lets a later drag promote it through the normal relocation path.
    std::string folder = "STAR_Draft";
    for (unsigned index = 1;
         std::ranges::any_of(sheet()->data().derived_layers,
                             [&](const auto& column) {
                                 return ascii_lower(decode_native_preference_text(column.name, encoding())) ==
                                        ascii_lower(folder);
                             });
         ++index)
        folder = "STAR_Draft" + std::to_string(index);
    Names names;
    for (const auto& d : drawings_)
        if (ascii_lower(d.track) == ascii_lower(folder))
            names.include(d);
    Project scratch;
    scratch.options_ = options_;
    scratch.append(std::move(data), {}, "Draft.dga");
    auto& film = scratch.drawings_.back();
    names.allocate(film, ScoreBank::Derived, folder).set(film);
    const auto id = film.id;
    auto step = std::make_shared<TimingChange>();
    step->bank = ScoreBank::Derived;
    step->after = drafts_;
    if (row == timeline_tracks())
        step->after.push_back({std::move(name)});
    auto& lane = step->after.at(row - first);
    lane.visible = true;
    lane.keys[frame] = id;
    if (frame + 1 < frames)
        lane.keys.try_emplace(frame + 1, 0);
    step->copies.push_back(std::move(film));
    step->touched.insert(row);
    commit_timing(std::move(step), {});
    return id;
}
void Project::show_draft(std::size_t row, bool visible) {
    ensure(sheet() && !sheet_locked(), "timing.lockedSheet");
    auto& lane = drafts_.at(row - sheet()->data().derived_layers.size());
    if (lane.visible != visible) {
        lane.visible = visible;
        changed_timing();
    }
}
void Project::remove_draft(std::size_t row) {
    ensure(sheet() && !track_locked(ScoreBank::Derived, row), "timing.lockedTrack");
    const auto count = sheet()->data().derived_layers.size();
    ensure(row >= count && row < timeline_tracks());
    auto step = std::make_shared<TimingChange>();
    step->after = drafts_;
    step->after.erase(step->after.begin() + (row - count));
    step->touched.insert(row);
    commit_timing(std::move(step), {});
}
bool Project::set_draft(std::size_t row, std::size_t frame, DrawingId id) {
    ensure(sheet() && !track_locked(ScoreBank::Derived, row), "timing.lockedTrack");
    const auto count = sheet()->data().derived_layers.size();
    ensure(row >= count && row < timeline_tracks() && frame < std::size_t(sheet()->data().general.frame_count));
    ensure(!id || !drawing(id).pinned, "film.pinned");
    auto step = std::make_shared<TimingChange>();
    step->after = drafts_;
    step->after[row - count].keys[frame] = id;
    if (step->after == drafts_)
        return false;
    step->touched.insert(row);
    commit_timing(std::move(step), {});
    return true;
}
bool Project::mark_blank(ScoreBank bank, std::size_t row, std::size_t f) {
    ensure(sheet() && !sheet_locked(), "timing.lockedSheet");
    if (row >= sheet()->data().derived_layers.size())
        return set_draft(row, f, 0);
    return set_exposure(*sheet(), bank, row, f, {Mark::Blank, {}}, encoding());
}
bool Project::cancel_exposure(ScoreBank bank, std::size_t row, std::size_t f) {
    ensure(sheet() && !sheet_locked(), "timing.lockedSheet");
    ensure(!track_locked(bank, row), "timing.lockedTrack");
    auto span = timeline_span(bank, {row, f});
    if (!span)
        return false;
    const auto first = span->source.second, limit = first + span->count;
    const auto& rows = layers(sheet()->data(), bank);
    if (row >= rows.size())
        return set_draft(row, first, 0);
    if (production_ && bank == ScoreBank::Derived) {
        const auto progress = production_->progress(sheet()->data(), encoding());
        for (auto at = first; at < limit; ++at)
            if (auto* work = progress.at(row, at); work && work->locked)
                throw std::invalid_argument("work.locked_native_number");
    }
    const auto& cells = rows[row].cells;
    // Keep the next key intact, including another occurrence of this same
    // number. An explicit blank prevents the preceding film from extending.
    std::vector<Cells> patch;
    auto& strip = patch.emplace_back(cells.begin() + first, cells.begin() + limit);
    for (auto& cell : strip) {
        cell.marker &= ~15u;
        cell.label = {};
    }
    strip.front().marker |= 8;
    return sheet()->replace_exposures(bank, row, first, patch);
}
bool Project::draft_only(DrawingId id) const {
    if (!sheet() || !std::ranges::any_of(drafts_, [&](const auto& draft) {
            return std::ranges::any_of(draft.keys, [&](auto& key) { return key.second == id; });
        }))
        return false;
    for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
        auto& rows = layers(sheet()->data(), bank);
        for (std::size_t r = 0; r < rows.size(); ++r)
            for (std::size_t f = 0; f < rows[r].cells.size(); ++f)
                if ((rows[r].cells[f].marker & 1) && resolve(bank, r, f) == id)
                    return false;
    }
    return true;
}

std::optional<TimelineSpan> Project::timeline_span(ScoreBank bank, TimelinePoint point) const {
    if (!sheet() || point.first >= timeline_tracks() ||
        point.second >= std::size_t(sheet()->data().general.frame_count))
        return {};
    const auto& rows = layers(sheet()->data(), bank);
    auto [row, frame] = point;
    DrawingId id{};
    std::size_t end{};
    if (row < rows.size()) {
        const auto& cells = rows[row].cells;
        frame = hold_start(cells, frame);
        if (!(cells[frame].marker & 1))
            return {};
        end = hold_end(cells, frame) + 1;
        id = resolve(bank, row, frame).value_or(0);
    } else {
        const auto& keys = drafts_[row - rows.size()].keys;
        const auto next = keys.upper_bound(frame);
        if (next == keys.begin() || !(id = std::prev(next)->second))
            return {};
        frame = std::prev(next)->first;
        end = std::size_t(sheet()->data().general.frame_count);
        if (next != keys.end())
            end = std::min(end, next->first);
    }
    return TimelineSpan{{row, frame}, {row, frame}, end - frame, id};
}

TimelineMove Project::plan_resize(ScoreBank bank, TimelinePoint point, TimelineEdge edge, std::size_t frame) const {
    ensure(sheet() && !sheet_locked(), "timing.lockedSheet");
    const auto row = point.first;
    ensure(!track_locked(bank, row), "timing.lockedTrack");
    ensure(frame < std::size_t(sheet()->data().general.frame_count), "timing.outside");
    auto span = timeline_span(bank, point);
    ensure(bool(span), "timing.needFilm");
    const auto start = span->source.second, end = start + span->count;
    TimelineMove plan{bank, false, false, {}, sheet()->content_revision(), mapping_generation_, timing_revision_, edge};
    const auto first = edge == TimelineEdge::First ? std::min(frame, end - 1) : start;
    const auto limit = edge == TimelineEdge::Last ? std::max(frame + 1, start + 1) : end;
    if (first == start && limit == end)
        return plan;
    span->target.second = first;
    span->count = limit - first;
    plan.spans.push_back(*span);
    // Only the newly occupied strip can overwrite another hold. A held
    // cell just inside that strip may have its key far to the left.
    const auto from = first < start ? first : end, to = first < start ? start : limit;
    if (from >= to)
        return plan;
    const auto& rows = layers(sheet()->data(), bank);
    if (row < rows.size()) {
        const auto& cells = rows[row].cells;
        plan.overwrite =
            (cells[hold_start(cells, from)].marker & 1) != 0 ||
            std::any_of(cells.begin() + from, cells.begin() + to, [](const auto& c) { return c.marker & 7; });
    } else {
        const auto& lane = drafts_[row - rows.size()];
        plan.overwrite = lane.at(from) || std::any_of(lane.keys.lower_bound(from), lane.keys.lower_bound(to),
                                                      [](const auto& key) { return key.second != 0; });
    }
    return plan;
}

bool Project::resize_film(const TimelineMove& input, bool replace) {
    ensure(input.spans.size() == 1 && !input.copy);
    const auto& request = input.spans.front();
    const auto [row, first] = request.target;
    const auto length = std::size_t(sheet()->data().general.frame_count);
    ensure(row == request.source.first && first < length && request.count && request.count <= length - first);
    const auto limit = first + request.count;
    const auto plan =
        plan_resize(input.bank, request.source, *input.edge, *input.edge == TimelineEdge::First ? first : limit - 1);
    if (plan.spans.empty() || (plan.overwrite && !replace))
        return false;
    const auto& span = plan.spans.front();
    ensure(span.source == request.source && span.target == request.target && span.count == request.count &&
               span.drawing == request.drawing,
           "timing.stale");
    const auto original = timeline_span(plan.bank, span.source).value();
    const auto start = span.source.second, end = start + original.count;
    auto step = std::make_shared<TimingChange>();
    step->bank = plan.bank;
    step->touched.insert(row);
    step->after = drafts_;
    const auto& rows = layers(sheet()->data(), plan.bank);
    if (row >= rows.size()) {
        auto& lane = step->after.at(row - rows.size());
        auto& keys = lane.keys;
        if (first != start) {
            keys.erase(keys.lower_bound(std::min(first, start)), keys.upper_bound(std::max(first, start)));
            if (start < first)
                keys[start] = 0;
            keys[first] = span.drawing;
        } else if (limit < end) {
            keys[limit] = 0;
        } else {
            const auto suffix = lane.at(limit);
            keys.erase(keys.lower_bound(end), keys.lower_bound(limit));
            if (limit < length)
                keys.try_emplace(limit, suffix);
        }
        commit_timing(std::move(step), {});
        return true;
    }

    const auto& cells = rows[row].cells;
    const auto lo = first != start ? std::min(first, start) : std::min(limit, end);
    const auto hi = first != start ? std::max(first, start) + 1 : std::min(length, std::max(limit, end) + 1);
    // Publish a single row patch. Preserve physical frame metadata, including
    // the upper marker bits and each cell's opaque suffix, on the destination.
    std::vector<Cells> patch;
    auto& values = patch.emplace_back(cells.begin() + lo, cells.begin() + hi);
    const auto set = [&](std::size_t f, unsigned mark, const ScoreCell* key = nullptr) {
        auto& cell = values.at(f - lo);
        cell.marker = (cell.marker & ~15u) | mark;
        cell.label = key ? key->label : ScoreCell{}.label;
    };
    if (first != start) {
        for (auto f = lo; f < hi; ++f)
            set(f, 0);
        if (start < first)
            set(start, 8);
        set(first, 1, &cells[start]);
    } else if (limit < end) {
        for (auto f = limit; f < end; ++f)
            set(f, f == limit ? 8 : 0);
    } else {
        for (auto f = end; f < limit; ++f)
            set(f, 0);
        if (limit < length && !(cells[limit].marker & 9)) {
            const auto& suffix = cells[hold_start(cells, limit)];
            if (suffix.marker & 1)
                set(limit, 1, &suffix);
            else
                set(limit, 8);
        }
    }
    if (production_ && plan.bank == ScoreBank::Derived) {
        auto grid = production_->progress(sheet()->data(), encoding());
        const auto touched_end = first != start ? std::max(first, start) : std::max(limit, end);
        for (auto f = lo; f < hi; ++f)
            if (auto* work = grid.at(row, f); work && work->locked && (f < touched_end || values[f - lo] != cells[f]))
                throw std::invalid_argument("work.locked_native_number");
    }
    check_displays();
    if (first != start && plan.bank == ScoreBank::Derived && span.drawing)
        step->transfers.push_back(span);
    step->before = drafts_;
    if (!sheet()->replace_exposures(plan.bank, row, lo, patch))
        return false;
    sheet()->attach_edit(step, false);
    apply_timing(*step, true);
    return true;
}
TimelineMove Project::plan_move(ScoreBank bank, const std::set<TimelinePoint>& selection, TimelinePoint origin,
                                TimelinePoint target, bool copy) const {
    ensure(sheet() && !sheet_locked(), "timing.lockedSheet");
    auto& rows = layers(sheet()->data(), bank);
    const auto native = rows.size(), length = std::size_t(sheet()->data().general.frame_count);
    const auto height = timeline_tracks();
    ensure(origin.first < height && target.first < height && origin.second < length && target.second < length);
    TimelineMove plan{bank, copy, false, {}, sheet()->content_revision(), mapping_generation_, timing_revision_, {}};
    const auto dx = long(target.second) - long(origin.second), dy = long(target.first) - long(origin.first);
    if (!dx && !dy)
        return plan;
    auto block = [&](TimelinePoint point) -> std::optional<TimelineSpan> {
        auto [row, f] = point;
        ensure(row < height && f < length);
        auto original = timeline_span(bank, point);
        if (!original)
            return {};
        const auto begin = original->source.second, end = begin + original->count - 1;
        const auto id = original->drawing;
        const auto dest = long(row) + dy, at = long(begin) + dx;
        ensure(dest >= 0 && dest < long(height) && at >= 0 && long(end) + dx < long(length), "timing.outside");
        ensure(!track_locked(bank, std::size_t(dest)) && (copy || !track_locked(bank, row)), "timing.lockedTrack");
        ensure(id || (!copy && dest == long(row)), "timing.needFilm");
        return TimelineSpan{{row, begin}, {std::size_t(dest), std::size_t(at)}, end - begin + 1, id};
    };
    auto over = block(origin);
    ensure(bool(over), "timing.needFilm");
    auto in = selection.lower_bound(over->source);
    const bool grouped =
        in != selection.end() && in->first == origin.first && in->second < over->source.second + over->count;
    std::set<TimelinePoint> moved;
    if (grouped) {
        for (auto it = selection.begin(); it != selection.end();) {
            auto piece = block(*it);
            if (!piece) {
                ++it;
                continue;
            }
            plan.spans.push_back(*piece);
            it = selection.lower_bound({piece->source.first, piece->source.second + piece->count});
        }
    } else
        plan.spans.push_back(*over);
    if (!copy)
        for (const auto& part : plan.spans)
            for (std::size_t i = 0; i < part.count; ++i)
                moved.emplace(part.source.first, part.source.second + i);
    for (const auto& piece : plan.spans) {
        auto [row, at] = piece.target;
        if (row < native) {
            auto holding = bool(rows[row].cells[hold_start(rows[row].cells, at)].marker & 1);
            for (std::size_t n = 0; n < piece.count; ++n) {
                auto mark = rows[row].cells[at + n].marker;
                if (mark & 9)
                    holding = bool(mark & 1);
                if ((holding || (mark & 6)) && !moved.contains({row, at + n}))
                    plan.overwrite = true;
            }
        } else
            for (std::size_t n = 0; n < piece.count; ++n)
                if (drafts_[row - native].at(at + n) && !moved.contains({row, at + n}))
                    plan.overwrite = true;
    }
    return plan;
}
void Project::mark_location(Drawing& d) {
    const auto& old = d.document->path;
    d.relocating = !old.empty() &&
                   (utf8(old.filename()) != d.name || (d.bank && old.parent_path().filename() != path_of(d.track)));
    d.pending_registration = d.relocating || old.empty();
}
void Project::apply_timing(const TimingChange& change, bool forward) {
    if (change.assignment) {
        const auto& [key, id] = *change.assignment;
        if (forward) {
            if (std::ranges::find(drawings_, id, &Drawing::id) != drawings_.end()) {
                auto [it, added] = mappings_.try_emplace(key, id);
                if (added)
                    ++mapping_generation_;
                else if (change.was_unlinked && !it->second) {
                    it->second = id;
                    ++mapping_generation_;
                }
            }
        } else if (auto it = mappings_.find(key); it != mappings_.end() && it->second == id) {
            if (change.was_unlinked)
                it->second.reset();
            else
                mappings_.erase(it);
            ++mapping_generation_;
        }
        ++timing_revision_;
        return;
    }
    auto next = forward ? change.after : change.before;
    for (auto& draft : next) {
        auto previous = std::ranges::find(drafts_, draft.name, &DraftLane::name);
        if (previous != drafts_.end()) {
            draft.locked = previous->locked;
            draft.visible = previous->visible;
        }
    }
    const auto& from = forward ? change.original : change.moved;
    const auto& to = forward ? change.moved : change.original;
    auto address = [](const auto& d) { return MaskRelocation::Address{d.bank ? int(*d.bank) : -1, d.track, d.name}; };
    if (!from.empty()) {
        MaskRelocation links;
        for (std::size_t i = 0; i < from.size(); ++i)
            links.moves.emplace(address(from[i]), address(to[i]));
        std::set<Document*> seen;
        auto prepare = [&](const Drawing& d) {
            if (!d.pinned && !d.reference_only && seen.insert(d.document.get()).second)
                links.prepare(*d.document);
        };
        for (const auto& d : drawings_)
            prepare(d);
        for (const auto& d : change.copies)
            prepare(d);
        links.apply();
    }
    for (const auto& location : to) {
        auto& d = const_cast<Drawing&>(drawing(location.id));
        location.set(d);
        mark_location(d);
    }
    std::set<MaskRelocation::Address> mask_inputs;
    if (!forward && !change.copies.empty()) {
        for (const auto& d : drawings_)
            if (d.document && !d.pinned)
                visit_mask_sources(d.document->data, [&](const MaskSource& link) {
                    if (link.kind == MaskSource::Kind::Drawing)
                        mask_inputs.insert({link.bank, link.track, link.drawing});
                });
    }
    for (const auto& added : change.copies) {
        auto it = std::ranges::find(drawings_, added.id, &Drawing::id);
        if (forward) {
            if (it != drawings_.end())
                continue;
            if (auto removed = withdrawn_.extract(added.id); !removed.empty()) {
                drawings_.push_back(std::move(removed.mapped()));
            } else {
                drawings_.push_back(added);
                auto& d = drawings_.back();
                d.document->path.clear();
                d.registration.reset();
                d.pending_registration = true;
                d.relocating = !root_.empty() && !sheet_path_.empty();
            }
        } else if (it != drawings_.end()) {
            // Undo must not discard subsequent artwork or break a reference
            // made on another panel since this independent copy was created.
            if (it->document->modified() || local_.contains(it->id) || mask_inputs.contains(address(*it)) ||
                std::ranges::any_of(versions_, [&](auto& v) { return v.owner == it->id || v.image == it->id; }) ||
                std::ranges::any_of(manual_, [&](auto& r) { return r.id == it->id; }) ||
                std::ranges::any_of(local_, [&](auto& item) {
                    return std::ranges::any_of(item.second, [&](auto& r) { return r.id == it->id; });
                }))
                continue;
            if (!it->document->path.empty())
                withdrawn_.insert_or_assign(it->id, *it);
            if (active_ == it->id)
                active_ = 0;
            drawings_.erase(it);
        }
    }
    if (!active_ && !drawings_.empty())
        active_ = drawings_.front().id;
    if (!change.moved.empty() || !change.copies.empty())
        ++mapping_generation_;
    drafts_.swap(next);
    // Stage choices are view state. Carry only those whose actual film
    // moved, leaving decisions made since the edit intact on undo/redo.
    if (!displays_.empty()) {
        decltype(displays_) carried;
        for (const auto& span : change.transfers) {
            auto origin = forward ? span.source : span.target;
            auto dest = forward ? span.target : span.source;
            auto it = displays_.find(origin);
            if (it == displays_.end() || it->second.owner != span.drawing ||
                resolve(ScoreBank::Derived, dest.first, dest.second) != span.drawing)
                continue;
            auto node = displays_.extract(it);
            node.key() = dest;
            node.mapped().track = dest.first;
            node.mapped().first = dest.second;
            node.mapped().last = dest.second + span.count - 1;
            carried.insert(std::move(node));
        }
        for (const auto& [at, _] : carried)
            displays_.erase(at);
        displays_.merge(carried);
        check_displays();
    }
    changed_timing();
}
void Project::commit_timing(std::shared_ptr<TimingChange> step, std::optional<std::vector<ScoreLayer>> native) {
    step->before = drafts_;
    check_displays();
    drawings_.reserve(drawings_.size() + step->copies.size());
    bool changed = false;
    if (native) {
        const auto& current = layers(sheet()->data(), step->bank);
        auto first = current.size(), last = std::size_t{}, from = std::size_t(sheet()->data().general.frame_count),
             to = std::size_t{};
        for (auto row : step->touched)
            if (row < current.size()) {
                const auto& next = native->at(row).cells;
                for (std::size_t f = 0; f < next.size(); ++f)
                    if (next[f] != current[row].cells[f]) {
                        first = std::min(first, row);
                        last = std::max(last, row);
                        from = std::min(from, f);
                        to = std::max(to, f);
                    }
            }
        if (first < current.size()) {
            std::vector<Cells> patch;
            for (auto row = first; row <= last; ++row) {
                const auto& cells = native->at(row).cells;
                patch.emplace_back(cells.begin() + from, cells.begin() + to + 1);
            }
            changed = sheet()->replace_exposures(step->bank, first, from, patch);
        }
    }
    sheet()->attach_edit(step, !changed);
    apply_timing(*step, true);
}
bool Project::timing_changes_drawings(bool redo) const {
    if (!sheet() || !(redo ? sheet()->can_redo() : sheet()->can_undo()))
        return false;
    auto step = std::dynamic_pointer_cast<const TimingChange>(sheet()->attachment(redo));
    return step && (!step->original.empty() || !step->moved.empty() || !step->copies.empty());
}
bool Project::replay_timing(bool redo) {
    if (!sheet() || !(redo ? sheet()->can_redo() : sheet()->can_undo()))
        return false;
    auto step = std::dynamic_pointer_cast<const TimingChange>(sheet()->attachment(redo));
    if (step) {
        for (auto t : step->touched)
            if (t < timeline_tracks())
                ensure(!track_locked(step->bank, t), "timing.lockedTrack");
        drawings_.reserve(drawings_.size() + step->copies.size());
    }
    if (redo)
        sheet()->redo();
    else
        sheet()->undo();
    if (step)
        apply_timing(*step, redo);
    return true;
}

bool Project::move_films(const TimelineMove& input, bool replace) {
    if (input.spans.empty())
        return false;
    ensure(sheet() && sheet()->content_revision() == input.sheet && mapping_generation_ == input.mappings &&
               input.timeline == timing_revision_,
           "timing.stale");
    if (input.edge)
        return resize_film(input, replace);
    std::set<TimelinePoint> selected;
    for (const auto& p : input.spans)
        selected.insert(p.source);
    auto plan = plan_move(input.bank, selected, input.spans.front().source, input.spans.front().target, input.copy);
    if (plan.overwrite && !replace)
        return false;
    auto step = std::make_shared<TimingChange>();
    step->bank = input.bank;
    const auto& rows = layers(sheet()->data(), input.bank);
    const auto n = rows.size(), length = std::size_t(sheet()->data().general.frame_count);
    auto physical = [&](std::size_t row) {
        auto name = decode_native_preference_text(rows[row].name, encoding());
        if (production_)
            name = production_->catalog_track(row, name);
        (void)cut_io::component(name);
        return name;
    };
    std::map<DrawingId, std::size_t> uses, departures;
    std::set<DrawingId> migrating;
    for (auto& span : plan.spans) {
        if (!plan.copy)
            step->touched.insert(span.source.first);
        step->touched.insert(span.target.first);
        if (span.target.first < n && span.drawing) {
            const auto& d = drawing(span.drawing);
            if (span.source.first != span.target.first &&
                (d.bank != input.bank || d.track != physical(span.target.first))) {
                migrating.insert(d.id);
                if (!plan.copy)
                    ++departures[d.id];
            }
        }
    }
    if (!migrating.empty()) {
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
            const auto& table = layers(sheet()->data(), bank);
            for (std::size_t row = 0; row < table.size(); ++row)
                for (std::size_t f = 0; f < table[row].cells.size(); ++f)
                    if (table[row].cells[f].marker & 1) {
                        auto id = resolve(bank, row, f);
                        if (id && migrating.contains(*id))
                            ++uses[*id];
                    }
        }
        for (const auto& draft : drafts_)
            for (auto [_, id] : draft.keys)
                if (migrating.contains(id))
                    ++uses[id];
    }
    // The numbering pool includes unexposed films and unresolved handwritten
    // labels. Reserve all destinations before changing any source identity.
    std::map<std::string, Names> numbers;
    auto catalog = [&](const std::string& name) -> Names& {
        auto [slot, first] = numbers.try_emplace(ascii_lower(name));
        auto& pool = slot->second;
        if (first) {
            for (auto& item : drawings_)
                if (!item.pinned && (!item.bank || item.bank == input.bank) && ascii_lower(item.track) == slot->first)
                    pool.include(item);
            for (std::size_t row = 0; row < n; ++row) {
                if (rows[row].name.empty() || ascii_lower(physical(row)) != slot->first)
                    continue;
                for (const auto& cell : rows[row].cells)
                    if (cell.marker & 1)
                        pool.reserve(exposure(cell, encoding()).label);
            }
            for (auto& [binding, id] : mappings_)
                if (binding.bank == input.bank && binding.track < n &&
                    ascii_lower(physical(binding.track)) == slot->first)
                    pool.reserve(binding.label);
        }
        return pool;
    };
    auto rewritten = rows;
    step->after = drafts_;
    // Split a destination hold at its right boundary before writing. Its
    // unselected suffix must keep showing the previous destination image.
    for (auto& span : plan.spans) {
        const auto [row, pos] = span.target;
        const auto end = pos + span.count;
        if (end >= length)
            continue;
        if (row >= n)
            step->after[row - n].keys[end] = drafts_[row - n].at(end);
        else if (!(rows[row].cells[end].marker & 9)) {
            const auto& previous = rows[row].cells[hold_start(rows[row].cells, end)];
            auto& cell = rewritten[row].cells[end];
            cell.marker = (cell.marker & ~15u) | ((previous.marker & 1) ? 1 : 8);
            cell.label = previous.label;
        }
    }
    auto clear_draft = [&](std::size_t row, std::size_t at, std::size_t count) {
        auto& keys = step->after.at(row - n).keys;
        keys.erase(keys.lower_bound(at), keys.lower_bound(at + count));
    };
    if (!plan.copy)
        for (const auto& span : plan.spans) {
            const auto [row, pos] = span.source;
            if (row >= n) {
                clear_draft(row, pos, span.count);
                step->after[row - n].keys[pos] = 0;
            } else
                for (std::size_t f = pos; f < pos + span.count; ++f) {
                    auto& cell = rewritten[row].cells[f];
                    cell.marker = (cell.marker & ~15u) | (f == pos ? 8 : 0);
                    cell.label = {};
                }
        }
    std::map<std::pair<DrawingId, std::string>, Route> destinations;
    std::set<DrawingId> relocated;
    Project scratch;
    scratch.options_ = options_;
    for (const auto& span : plan.spans) {
        auto [from, offset] = span.source;
        auto [row, pos] = span.target;
        auto id = span.drawing;
        std::string label;
        if (id) {
            const auto& d = drawing(id);
            const auto target = row < n ? physical(row) : d.track;
            const bool different = row < n && (d.bank != input.bank || d.track != target) && row != from;
            if (different || plan.copy) {
                if (row >= n)
                    ensure(d.bank.has_value(), "timing.needFilm");
                const auto bank = row < n ? input.bank : *d.bank;
                auto key = std::pair{id, target};
                auto prior = destinations.find(key);
                if (prior == destinations.end()) {
                    auto route = catalog(target).allocate(d, bank, target);
                    if (!plan.copy && departures[id] && uses[id] == departures[id] && relocated.insert(id).second) {
                        step->original.emplace_back(d);
                        step->moved.push_back(route);
                    } else {
                        scratch.append(d.document->data, {}, route.name);
                        auto& copy = scratch.drawings_.back();
                        route.id = copy.id;
                        route.set(copy);
                        copy.reference_only = d.reference_only;
                        copy.source_image = d.source_image;
                        copy.ink_source = d.ink_source;
                        copy.saved_preview = d.saved_preview;
                        copy.pending_registration = true;
                        step->copies.push_back(std::move(copy));
                    }
                    prior = destinations.emplace(key, std::move(route)).first;
                }
                id = prior->second.id;
                label = prior->second.number;
            } else if (from >= n)
                label = d.number;
        }
        if (row >= n) {
            clear_draft(row, pos, span.count);
            step->after[row - n].keys[pos] = id;
            continue;
        }
        if (!plan.copy && input.bank == ScoreBank::Derived && from < n && id && id == span.drawing)
            step->transfers.push_back(span);
        auto& dest = rewritten[row].cells;
        for (std::size_t i = 0; i < span.count; ++i) {
            auto& cell = dest[pos + i];
            if (from < n) {
                const auto& old = rows[from].cells[offset + i];
                cell.marker = (cell.marker & ~15u) | (old.marker & 15);
                cell.label = old.label;
            } else {
                cell.marker = (cell.marker & ~15u) | (i ? 0 : 1);
                cell.label = {};
            }
        }
        if (!label.empty()) {
            auto bytes = encode_native_preference_text(label, encoding());
            ensure(bytes.size() <= 8, "film.need_number");
            dest[pos].label = {};
            std::copy(bytes.begin(), bytes.end(), dest[pos].label.begin());
        } else
            ensure(from < n, "film.need_number");
    }
    if (production_ && input.bank == ScoreBank::Derived) {
        auto grid = production_->progress(sheet()->data(), encoding());
        for (auto row : step->touched)
            if (row < n)
                for (std::size_t f = 0; f < length; ++f)
                    if (rows[row].cells[f] != rewritten[row].cells[f])
                        if (auto* assignment = grid.at(row, f); assignment && assignment->locked)
                            throw std::invalid_argument("work.locked_native_number");
    }
    commit_timing(std::move(step), std::move(rewritten));
    return true;
}
}  // namespace retas::studio
