#include "cut_io.hpp"
#include "labels.hpp"
#include "retas/score_workflow.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace retas::studio {
namespace {
struct Column {
    std::optional<ScoreBank> bank;
    std::string name;
    std::size_t ordinal{};
    auto operator<=>(const Column&) const = default;
};
struct Registered {
    std::map<DrawingId, std::string> films;
    std::vector<const Drawing*> order;
    std::set<std::string> names;
};
unsigned number(const ScoreNumber& n) {
    return (unsigned(n[0]) << 24) | (unsigned(n[1]) << 16) | (unsigned(n[2]) << 8) | n[3];
}
DocumentData snapshot(const Drawing& drawing) {
    const auto& doc = *drawing.document;
    if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_floating_transform() ||
        doc.has_text_preview() || doc.has_vanishing_point_move())
        throw std::logic_error("session.finish_tool");
    if (drawing.ink_mismatch)
        throw std::invalid_argument("brush.stale");
    if (doc.data.encoded_reference)
        return doc.data.materialize_reference();
    return doc.data;
}
}  // namespace

ImportedAnimation Project::clip_book(ScoreBank current_bank) const {
    ImportedAnimation book;
    book.name = cut_name_;
    book.empty_canvas = empty_canvas_;
    book.color = metadata_.color();
    book.paper = clip_paper_;
    book.work_time_ms = work_time_ms_;
    book.frames_on_paper = frames_on_paper_;
    book.expression = expression_;
    if (has_light_tables() || !working_.empty() || light_modified() || table_opacity_ != 100 ||
        display_ != LightDisplay{}) {
        std::map<DrawingId, std::filesystem::path> names;
        for (const auto& d : drawings_)
            if (!d.pinned)
                names.emplace(d.id, sheet() ? std::to_string(d.id) : "still");
        book.light_table = capture_light(names);
        book.light_changed = light_modified();
    }
    for (const auto& film : drawings_)
        if (!film.pinned && film.loose_parent)
            book.loose.push_back({*film.loose_parent,
                                  {film.clip_name.empty() ? film.number : film.clip_name, snapshot(film),
                                   active_ == film.id, "film/" + std::to_string(film.id)}});
    if (!sheet()) {
        const auto main = [](const Drawing& item) { return !item.pinned && !item.loose_parent; };
        if (!active_ || std::ranges::count_if(drawings_, main) != 1)
            throw std::invalid_argument("clip.invalidDocument");
        book.still = snapshot(*std::ranges::find_if(drawings_, main));
        return book;
    }
    book.selected = current_page_;
    std::map<Column, std::size_t> index;
    std::vector<Registered> registry;
    std::set<DrawingId> registered;
    std::set<std::string> names;
    auto column = [&](const Column& key, const std::string& name, bool visible) {
        auto [found, added] = index.emplace(key, book.tracks.size());
        if (added) {
            if (book.tracks.size() >= score_max_layers)
                throw std::invalid_argument("clip.tooManyTracks");
            auto& track = book.tracks.emplace_back();
            track.name = name.empty() ? "A" : name;
            for (unsigned i = 2; !names.insert(ascii_lower(track.name)).second; ++i)
                track.name = name + " " + std::to_string(i);
            track.visible = visible;
            registry.emplace_back();
        }
        return found->second;
    };
    auto attach = [&](std::size_t t, const Drawing& film) -> const std::string& {
        auto& known = registry[t];
        auto found = known.films.find(film.id);
        if (found != known.films.end())
            return found->second;
        auto& track = book.tracks[t];
        auto label = film.clip_name.empty() ? film.number : film.clip_name;
        for (int k = static_cast<int>(known.order.size()) + 1; label.empty() || !known.names.insert(label).second; ++k)
            label = std::to_string(k);
        if (!film.clip_track.empty() && known.order.empty())
            track.name = film.clip_track;
        known.order.push_back(&film);
        track.stationary = film.stationary && known.order.size() == 1;
        registered.insert(film.id);
        return known.films.emplace(film.id, label).first->second;
    };
    std::vector<int> lengths;
    std::vector<std::map<std::pair<ScoreBank, std::size_t>, std::size_t>> stage_columns(pages_.size());
    for (std::size_t i = 0; i < pages_.size(); ++i) {
        const auto& info = pages_[i].info;
        const auto& data = pages_[i].score->data();
        const auto& g = data.general;
        auto& page = book.timelines.emplace_back();
        page.name = info.name.empty() ? std::to_string(i + 1) : info.name;
        page.fps = timeline_rate(i);
        page.first = info.first;
        page.scene = number(g.scene);
        page.cut = number(g.cut);
        page.guide = g.guide_line;
        const int count = timeline_frames(i);
        lengths.push_back(count);
        page.current = std::clamp(g.current_frame, 0, count - 1);
        auto prepare = [&](std::size_t t) -> std::vector<std::string>& {
            if (page.columns.size() <= t)
                page.columns.resize(t + 1);
            page.columns[t].resize(count);
            return page.columns[t];
        };
        auto preferred = i == current_page_ ? current_bank : info.bank;
        for (auto bank : {preferred, preferred == ScoreBank::Primary ? ScoreBank::Derived : ScoreBank::Primary}) {
            const auto& rows = layers(data, bank);
            std::map<std::string, std::size_t> ordinals;
            for (std::size_t r = 0; r < rows.size(); ++r) {
                const auto& row = rows[r];
                const auto name = decode_native_preference_text(row.name, encoding());
                const auto physical = production_ ? production_->catalog_track(r, name) : name;
                const auto folded = ascii_lower(physical);
                const auto ordinal = ordinals[folded]++;
                const auto populated = std::ranges::any_of(row.cells, [](const auto& cell) { return cell.marker & 1; });
                if (bank != preferred &&
                    (!populated || (rows == layers(data, preferred) &&
                                    std::ranges::none_of(drawings_, [&](const Drawing& d) { return d.bank == bank; }))))
                    continue;
                if (!populated && bank == preferred &&
                    std::ranges::none_of(drawings_,
                                         [&](const Drawing& d) {
                                             return !d.pinned && (!d.bank || d.bank == bank) &&
                                                    ascii_lower(d.track) == folded;
                                         }) &&
                    std::ranges::any_of(
                        layers(data, bank == ScoreBank::Primary ? ScoreBank::Derived : ScoreBank::Primary)[r].cells,
                        [](const auto& cell) { return cell.marker & 1; }))
                    continue;
                const auto t = column({bank, folded, ordinal}, name, row.field != 0);
                stage_columns[i][{bank, r}] = t;
                if (i == current_page_)
                    book.tracks[t].visible = row.field != 0;
                auto& values = prepare(t);
                if (bank == preferred && static_cast<int>(r) == g.current_layer)
                    page.track = static_cast<int>(t);
                std::string held;
                for (int frame = 0; frame < count; ++frame) {
                    if (row.cells[frame].marker & 9) {
                        held.clear();
                        if (auto label = held_label(data, bank, r, frame, encoding())) {
                            const Binding key{bank, r, name, *label};
                            if (auto id = resolve_binding(key))
                                held = attach(t, drawing(*id));
                            else if (!mappings_.contains(key))
                                held = *label;
                        }
                    }
                    values[frame] = held;
                }
            }
        }
        for (const auto& draft : timeline_drafts(i)) {
            auto t = column({{}, draft.name}, draft.name, draft.visible);
            stage_columns[i][{ScoreBank::Derived,
                              data.derived_layers.size() + std::size_t(&draft - timeline_drafts(i).data())}] = t;
            auto& values = prepare(t);
            for (int frame = 0; frame < count; ++frame)
                if (auto id = draft.at(frame))
                    values[frame] = attach(t, drawing(id));
        }
    }
    // Unexposed films are still part of the document. A later cel designation
    // in CSP must be able to select them without recreating their layers.
    for (const auto& d : drawings_) {
        if (d.pinned || d.root_picture() || d.loose_parent || registered.contains(d.id))
            continue;
        const auto bank = d.bank.value_or(current_bank);
        auto t = column({bank, ascii_lower(d.track)}, d.track, true);
        attach(t, d);
    }
    // Exposure order and the folder's filmstrip order can differ. Every
    // pointer here denotes a member of the same immutable drawings_ array.
    for (std::size_t t = 0; t < registry.size(); ++t) {
        auto& known = registry[t];
        std::ranges::sort(known.order);
        auto& films = book.tracks[t].films;
        films.reserve(known.order.size());
        for (const auto* d : known.order)
            films.push_back({known.films.at(d->id), snapshot(*d), active_ == d->id, "film/" + std::to_string(d->id)});
    }
    for (std::size_t i = 0; i < book.timelines.size(); ++i) {
        auto& page = book.timelines[i];
        page.stage = pages_[i].stage;
        std::erase_if(page.stage.nodes, [&](auto& n) {
            if (n.kind == StageKind::Video)
                return !media_.find(n.media);
            if (n.kind != StageKind::Artwork)
                return false;
            auto at = stage_columns[i].find({n.bank, n.row});
            if (at == stage_columns[i].end())
                return true;
            n.row = at->second;
            n.bank = ScoreBank::Derived;
            if (i == current_page_ && n.look.visible)
                book.tracks.at(n.row).visible = *n.look.visible;
            // CLIP permits the same track name in different folders. The
            // working score uses unique aliases, including on empty tracks.
            // Adding the first cel must not make its alias the native title.
            if (i == current_page_ && !n.title.empty())
                book.tracks.at(n.row).name = n.title;
            return false;
        });
        page.columns.resize(book.tracks.size());
        for (std::size_t t = 0; t < book.tracks.size(); ++t) {
            page.columns[t].resize(lengths[i]);
            auto& track = book.tracks[t];
            if (track.stationary && std::ranges::any_of(page.columns[t], [&](const auto& cell) {
                    return cell != track.films.front().name;
                }))
                track.stationary = false;
        }
    }
    return book;
}
}  // namespace retas::studio
