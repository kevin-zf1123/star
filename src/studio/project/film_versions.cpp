#include "retas/studio/project.hpp"
#include "cut_io.hpp"
#include "labels.hpp"
#include "retas/stylos_vector_layer.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace retas::studio {
namespace {
bool single_line(std::string_view name) {
    return name.size() <= 1024 && name.find_first_of("\0\r\n", 0, 3) == name.npos;
}
bool on_track(const Drawing& d, const FilmTrack& t) {
    return !d.pinned && d.bank == t.bank && ascii_lower(d.track) == ascii_lower(t.name);
}
std::optional<FilmTrack> original_column(const TrackRoles& roles, const FilmTrack& track) {
    for (const auto& [source, role] : roles) {
        if (source == track && role.source_column)
            return role.source_column;
        if (role.target == track && role.target_column)
            return role.target_column;
    }
    return {};
}
std::string label_key(const Drawing& d) {
    return animation_alias(d.number).value_or(ascii_lower(d.number));
}
std::optional<DrawingId> counterpart(const Project& p, DrawingId from, const FilmTrack& a, const FilmTrack& b,
                                     std::size_t frame, bool by_number) {
    if (!by_number) {
        const auto first = p.film_column(a), second = p.film_column(b);
        if (!first || !second || frame >= p.frame_count() || p.resolve(first->first, first->second, frame) != from)
            return {};
        return p.resolve(second->first, second->second, frame);
    }
    const auto key = label_key(p.drawing(from));
    if (key.empty())
        return {};
    std::optional<DrawingId> result;
    for (const auto& item : p.drawings())
        if (on_track(item, b) && label_key(item) == key) {
            if (result)
                return {};
            result = item.id;
        }
    return result;
}
}  // namespace
FilmTrack Project::film_track(ScoreBank bank, std::size_t row) const {
    if (!sheet())
        throw std::invalid_argument("work.need_sheet");
    const auto& track = layers(sheet()->data(), bank).at(row);
    auto name = decode_native_preference_text(track.name, encoding());
    if (production_)
        name = production_->catalog_track(row, name);
    FilmTrack id{bank, std::move(name)};
    for (const auto& [source, role] : track_roles_) {
        if (role.source_column == id)
            return source;
        if (role.target && role.target_column == id)
            return *role.target;
    }
    return id;
}
std::optional<std::pair<ScoreBank, std::size_t>> Project::film_column(const FilmTrack& track) const {
    if (!sheet())
        return {};
    const auto key = original_column(track_roles_, track).value_or(track);
    if (!key.bank)
        return {};
    const auto& rows = layers(sheet()->data(), *key.bank);
    const auto name = ascii_lower(key.name);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        auto label = decode_native_preference_text(rows[i].name, encoding());
        if (production_)
            label = production_->catalog_track(i, label);
        if (ascii_lower(label) == name)
            return std::pair{*key.bank, i};
    }
    return {};
}
std::optional<FilmStage> Project::track_stage(const Drawing& d) const {
    if (auto it = track_roles_.find({d.bank, d.track}); it != track_roles_.end())
        return it->second.stage;
    return {};
}
bool Project::assign_track(const FilmTrack& source, std::optional<TrackRole> role) {
    if (!role) {
        if (!track_roles_.erase(source))
            return false;
    } else {
        const auto present = [&](const FilmTrack& t) {
            return !t.name.empty() && single_line(t.name) &&
                   (film_column(t).has_value() ||
                    std::ranges::any_of(drawings_, [&](const auto& d) { return on_track(d, t); }));
        };
        if (!assignable_stage(role->stage) || !present(source) ||
            (role->target && (*role->target == source || !present(*role->target))))
            throw std::invalid_argument("versions.invalid");
        if (role->target && !role->by_number && (!film_column(source) || !film_column(*role->target)))
            throw std::invalid_argument("versions.noColumn");
        role->source_column = original_column(track_roles_, source);
        role->target_column = role->target ? original_column(track_roles_, *role->target) : std::nullopt;
        if (auto it = track_roles_.find(source); it != track_roles_.end() && it->second == *role)
            return false;
        track_roles_.insert_or_assign(source, *role);
    }
    versions_changed();
    return true;
}
std::vector<TrackPair> Project::track_pairs(const FilmTrack& source, const TrackRole& role) const {
    std::vector<TrackPair> pairs;
    if (!role.target || source == role.target)
        return pairs;
    const auto& target = *role.target;
    if (role.by_number) {
        std::map<std::string, DrawingId> sources;
        for (const auto& d : drawings_)
            if (on_track(d, source) && !d.number.empty()) {
                auto [it, unique] = sources.emplace(label_key(d), d.id);
                if (!unique)
                    it->second = 0;
            }
        for (const auto& d : drawings_)
            if (on_track(d, target)) {
                const auto it = sources.find(label_key(d));
                if (it != sources.end() && it->second && d.id != it->second)
                    pairs.push_back({d.id, it->second});
            }
        return pairs;
    }
    const auto a = film_column(source), b = film_column(target);
    if (!a || !b)
        return pairs;
    const auto [source_bank, source_row] = *a;
    const auto [target_bank, target_row] = *b;
    const auto& images = layers(sheet()->data(), source_bank)[source_row].cells;
    const auto& owners = layers(sheet()->data(), target_bank)[target_row].cells;
    for (std::size_t f = 0, end = 0; f < images.size() && f < owners.size(); f = end) {
        end = f + 1;
        while (end < images.size() && end < owners.size() && !((images[end].marker | owners[end].marker) & 9))
            ++end;
        const auto image = resolve(source_bank, source_row, f), owner = resolve(target_bank, target_row, f);
        if (owner && image && owner != image)
            pairs.push_back({*owner, *image, f, end - 1});
    }
    return pairs;
}
std::vector<std::pair<FilmStage, DrawingId>> Project::related_films(DrawingId owner, std::size_t frame) const {
    std::vector<std::pair<FilmStage, DrawingId>> result;
    if (track_roles_.empty() || !owner)
        return result;
    const auto& d = drawing(owner);
    FilmTrack base{d.bank, d.track};
    auto target = owner;
    // A source cel can flip back to the target and to its sibling stages.
    if (auto it = track_roles_.find(base); it != track_roles_.end() && it->second.target) {
        const auto& role = it->second;
        if (auto id = counterpart(*this, owner, base, *role.target, frame, role.by_number); id && *id != owner) {
            target = *id;
            base = *role.target;
            result.emplace_back(track_stage(drawing(target))
                                    .value_or(base.bank == ScoreBank::Primary ? FilmStage::Key : FilmStage::Animation),
                                target);
        }
    }
    for (const auto& [source, role] : track_roles_)
        if (role.target && *role.target == base)
            if (auto image = counterpart(*this, target, base, source, frame, role.by_number);
                image && *image != owner && *image != target)
                result.emplace_back(role.stage, *image);
    return result;
}
const FilmVersion* Project::film_version(std::string_view id) const {
    auto it = std::ranges::find(versions_, id, &FilmVersion::id);
    return it == versions_.end() ? nullptr : &*it;
}
const FilmVersion* Project::main_version(DrawingId owner, FilmStage stage) const {
    for (const auto& record : versions_)
        if (record.owner == owner && record.stage == stage && record.primary)
            return &record;
    return nullptr;
}
void Project::repair_primary(DrawingId owner, FilmStage stage) {
    if (main_version(owner, stage))
        return;
    for (auto& record : versions_)
        if (record.owner == owner && record.stage == stage) {
            record.primary = true;
            break;
        }
}
void Project::versions_changed() {
    ++version_revision_;
    // Publication of assignments and of the immutable image data must be
    // atomic with the other cut metadata, including on a slow autosave.
    ++light_revision_;
}
std::string Project::bind_film(DrawingId owner, DrawingId image, FilmStage stage) {
    if (owner == image || !assignable_stage(stage) || drawing(owner).pinned)
        throw std::invalid_argument("versions.invalid");
    (void)drawing(image);
    for (const auto& record : versions_)
        if (record.owner == owner && record.image == image && record.stage == stage)
            return record.id;
    auto id = Production::new_id();
    versions_.push_back({id, owner, image, stage, !main_version(owner, stage)});
    versions_changed();
    return id;
}
std::string Project::new_correction(DrawingId owner, FilmStage stage) {
    const auto& source = drawing(owner);
    if (!sheet() || source.pinned || !assignable_stage(stage))
        throw std::invalid_argument("versions.invalid");
    // A correction is independently editable. It has its own catalog entry
    // and no exposure of its own, even if a same-number hold already exists.
    const auto bank = ScoreBank::Primary;
    const auto track = source.track.empty() ? std::string("A") : source.track;
    cut_io::component(track);
    constexpr std::array suffixes{"lo", "k", "s", "ss", "e", "d", "r"};
    const std::string suffix = suffixes[unsigned(stage)];
    auto stem = utf8(path_of(source.name).stem());
    if (stem.empty())
        stem = track;
    const auto base = source.document->data.base;
    std::set<std::string> labels, files;
    std::int32_t last{};
    for (const auto& d : drawings_) {
        if (d.pinned || (d.bank && d.bank != bank) || ascii_lower(d.track) != ascii_lower(track))
            continue;
        labels.insert(ascii_lower(d.number));
        files.insert(ascii_lower(d.name));
        last = std::max(last, d.position);
    }
    for (const auto& page : pages_)
        for (const auto& row : page.score->data().primary_layers)
            for (const auto& cell : row.cells)
                if (cell.marker & 1)
                    labels.insert(ascii_lower(exposure(cell, encoding()).label));
    if (last == INT32_MAX)
        throw std::overflow_error("files.catalog_full");
    std::string number, filename;
    for (unsigned i = 1;; ++i) {
        number = suffix + std::to_string(i);
        if (number.size() > ScoreCell{}.label.size())
            throw std::invalid_argument("film.need_number");
        if (!labels.contains(number))
            break;
    }
    for (unsigned i = 1;; ++i) {
        filename = stem + "_" + suffix + (i == 1 ? "" : "_" + std::to_string(i)) + ".dga";
        cut_io::component(filename);
        if (!files.contains(ascii_lower(filename)))
            break;
    }
    auto data = make_document(base.width(), base.height(), 32, base.dpi);
    data.base = base;
    data.dga = true;
    const auto prefs = default_application_preferences();
    data.layers = {make_stylos_vector_drawing_layer(base, prefs)};
    auto& layer = data.layers.front();
    layer.family = 0x24400000;
    layer.common.flags[4] = 1;
    layer.common.color = std::get<std::uint64_t>(prefs.at(stage == FilmStage::Chief       ? "ModifyColor2"
                                                          : stage == FilmStage::Direction ? "ModifyColor3"
                                                                                          : "ModifyColor1"));
    layer.common.opacity = 50;
    append(std::move(data), {}, std::move(filename));
    auto& item = drawings_.back();
    try {
        item.track = track;
        item.number = std::move(number);
        item.bank = bank;
        item.position = last + 1;
        item.pending_registration = true;
        auto& ref = local_[item.id].emplace_back(Reference{owner, 50, false, true, ReferenceScope::Drawing});
        ref.registration = allocate_registration();
        return bind_film(owner, item.id, stage);
    } catch (...) {
        local_.erase(item.id);
        working_.erase(item.id);
        drawings_.pop_back();
        throw;
    }
}
std::string Project::bind_image(DrawingId owner, FilmStage stage, std::string name, std::shared_ptr<const Bytes> cel) {
    if (!cel || cel->empty() || !assignable_stage(stage) || drawing(owner).pinned || name.empty() ||
        !single_line(name) || name.find_first_of("/\\") != name.npos)
        throw std::invalid_argument("versions.invalid");
    auto data = decode_cel(*cel);
    auto id = Production::new_id();
    FilmVersion record{id, owner, 0, stage, !main_version(owner, stage)};
    Version frozen{"version/" + id, 1, std::move(cel)};
    versions_.reserve(versions_.size() + 1);
    append(std::move(data), {}, std::move(name));
    auto& d = drawings_.back();
    d.reference_only = true;
    d.pinned = std::move(frozen);
    record.image = d.id;
    versions_.push_back(std::move(record));
    versions_changed();
    return id;
}
bool Project::edit_version(FilmVersion value) {
    auto it = std::ranges::find(versions_, value.id, &FilmVersion::id);
    if (it == versions_.end())
        return false;
    if (value.owner != it->owner || value.image != it->image || !assignable_stage(value.stage) ||
        !single_line(value.name) || !single_line(value.person))
        throw std::invalid_argument("versions.invalid");
    auto old = it->stage;
    if (old != value.stage) {
        // Reclassification joins the destination without displacing a
        // deliberate choice of primary. Promotion is a separate operation.
        value.primary = !main_version(value.owner, value.stage);
    } else if (it->primary)
        value.primary = true;
    if (value == *it)
        return false;
    if (value.primary)
        for (auto& other : versions_)
            if (other.owner == value.owner && other.stage == value.stage)
                other.primary = false;
    if (old != value.stage)
        for (auto& [_, display] : displays_)
            if (display.version == value.id) {
                display.stage = value.stage;
                ++display_epoch_;
            }
    *it = std::move(value);
    if (old != it->stage)
        repair_primary(it->owner, old);
    versions_changed();
    return true;
}
bool Project::unbind_film(std::string_view id) {
    auto it = std::ranges::find(versions_, id, &FilmVersion::id);
    if (it == versions_.end())
        return false;
    const auto owner = it->owner;
    const auto stage = it->stage;
    if (std::erase_if(displays_, [&](const auto& item) { return item.second.version == id; }))
        ++display_epoch_;
    versions_.erase(it);
    repair_primary(owner, stage);
    // A reference may still be visible in an open view or registered on
    // another light table. Only reachable pins are written with the cut.
    versions_changed();
    return true;
}

std::pair<std::size_t, std::size_t> Project::film_interval(std::size_t track, std::size_t frame,
                                                           DrawingId owner) const {
    constexpr auto bank = ScoreBank::Derived;
    const auto& cells = layers(sheet()->data(), bank).at(track).cells;
    auto first = frame, last = frame;
    // A repeat of the same number on adjacent keyed cells remains one
    // interval. Never jump over a blank or an intervening film.
    while (first) {
        if (!(cells[first].marker & 9)) {
            --first;
            continue;
        }
        if (resolve(bank, track, first - 1) != owner)
            break;
        --first;
    }
    while (last + 1 < cells.size()) {
        if ((cells[last + 1].marker & 9) && resolve(bank, track, last + 1) != owner)
            break;
        ++last;
    }
    return {first, last};
}
void Project::check_displays() const {
    if (displays_.empty())
        return;
    const auto revision = sheet() ? sheet()->content_revision() : 0;
    if (revision == display_sheet_ && display_mappings_ == mapping_generation_)
        return;
    // A sheet edit can invalidate or split a hold. Keep only the same
    // authored start and identity, recomputing its end from live timing.
    std::erase_if(displays_, [&](auto& pair) {
        const auto& row = pair.second;
        return !sheet() || row.track >= sheet()->data().derived_layers.size() ||
               row.first >= sheet()->data().derived_layers[row.track].cells.size() ||
               resolve(ScoreBank::Derived, row.track, row.first) != row.owner ||
               film_interval(row.track, row.first, row.owner).first != row.first;
    });
    for (auto& [_, row] : displays_)
        row.last = film_interval(row.track, row.first, row.owner).second;
    display_sheet_ = revision;
    display_mappings_ = mapping_generation_;
    ++display_epoch_;
}
const FilmDisplay* Project::display_at(ScoreBank bank, std::size_t track, std::size_t frame) const {
    if (bank != ScoreBank::Derived || displays_.empty())
        return nullptr;
    check_displays();
    auto it = displays_.upper_bound({track, frame});
    if (it == displays_.begin())
        return nullptr;
    const auto& row = std::prev(it)->second;
    return row.track == track && frame <= row.last ? &row : nullptr;
}
std::optional<DrawingId> Project::displayed(ScoreBank bank, std::size_t track, std::size_t frame) const {
    if (sheet() && track >= sheet()->data().derived_layers.size()) {
        auto i = track - sheet()->data().derived_layers.size();
        if (i < drafts_.size())
            if (auto id = drafts_[i].at(frame))
                return id;
        return {};
    }
    if (auto* row = display_at(bank, track, frame))
        return row->image;
    return resolve(bank, track, frame);
}
bool Project::display_as(std::size_t track, std::size_t frame, FilmStage stage, DrawingId image, std::string version) {
    constexpr auto bank = ScoreBank::Derived;
    if (!sheet() || !assignable_stage(stage))
        return false;
    const auto owner = resolve(bank, track, frame);
    if (!owner)
        return false;
    check_displays();
    auto [first, last] = film_interval(track, frame, *owner);
    FilmPosition position{track, first};
    if (!image || image == *owner) {
        if (!displays_.erase(position))
            return false;
    } else {
        const auto& d = drawing(image);
        if (!version.empty()) {
            const auto* binding = film_version(version);
            if (!binding || binding->image != image || binding->stage != stage)
                return false;
            if (binding->owner != *owner && binding->owner != resolve(ScoreBank::Primary, track, frame) &&
                !(production_ && original_at(track, frame).id == binding->owner))
                return false;
        } else if (d.pinned)
            return false;
        FilmDisplay next{track, first, last, *owner, image, stage, std::move(version)};
        auto it = displays_.find(position);
        if (it != displays_.end() && it->second == next)
            return false;
        displays_.insert_or_assign(position, std::move(next));
        display_sheet_ = sheet()->content_revision();
        display_mappings_ = mapping_generation_;
    }
    ++display_epoch_;
    return true;
}
bool Project::clear_displays() {
    if (displays_.empty())
        return false;
    displays_.clear();
    ++display_epoch_;
    return true;
}
bool Project::seek_display(ScoreBank bank, std::size_t track, std::size_t frame) {
    auto* shown = display_at(bank, track, frame);
    if (!shown)
        return seek(bank, track, frame);
    activate(shown->image);
    sheet()->set_cursor(int(frame), int(track));
    return true;
}
}  // namespace retas::studio
