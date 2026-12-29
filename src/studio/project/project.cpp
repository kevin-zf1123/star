#include "../../tools/layer_eraser.hpp"
#include "../render/lettering.hpp"
#include "../drawing_planes.hpp"
#include "retas/studio/project.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/operations.hpp"
#include "retas/raster_stroke_session.hpp"
#include "../paths.hpp"
#include "labels.hpp"
#include <algorithm>
#include <set>

namespace retas::studio {
namespace {
DrawingId allocate_id() {
    static std::atomic<DrawingId> next{1};
    auto n = next.load(std::memory_order_relaxed);
    for (;;) {
        if (!n)
            throw std::overflow_error("Drawing identity exhausted");
        if (next.compare_exchange_weak(n, n + 1, std::memory_order_relaxed))
            return n;
    }
}
}  // namespace
void Project::prepare_drawing(DocumentData& data) {
    if (!data.dga)
        return;
    // The general CEL decoder records PaintMan's family registry. Studio
    // also hosts Stylos, whose registry includes Draw and Correction owners.
    // The lock and visibility flags remain the document's own.
    for (auto& layer : data.layers) {
        if (layer.opaque || (layer.family != 0x22100000u && layer.family != 0x24400000u))
            continue;
        layer.common.runtime_operable = true;
        for (auto& plane : layer.planes)
            if (!plane.opaque && (plane.family == 0x21210001u || plane.family == 0x21220001u))
                plane.common.runtime_operable = true;
    }
}
void Project::append(DocumentData data, fs::path path, std::string name) {
    prepare_drawing(data);
    lettering::prepare(data, encoding());
    auto doc = std::make_shared<Document>(std::move(data));
    if (options_.history_depth)
        doc->set_history_limit(*options_.history_depth);
    doc->path = std::move(path);
    ensure_attached_temporary_layers(*doc, 1);
    Drawing item;
    item.document = std::move(doc);
    item.name = std::move(name);
    item.id = allocate_id();
    if (!active_)
        active_ = item.id;
    drawings_.push_back(std::move(item));
}
Project Project::create(int w, int h, double dpi, std::size_t count, bool drawing, OpenOptions options) {
    if (!count)
        throw std::invalid_argument("No drawings");
    Project out;
    out.options_ = options;
    for (std::size_t i = 0; i < count; ++i) {
        auto data = make_document(w, h, 32, dpi);
        if (drawing) {
            data.dga = true;
            data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
        }
        out.append(std::move(data), {}, "A" + std::to_string(i + 1) + (drawing ? ".dga" : ".cel"));
        auto& item = out.drawings_.back();
        item.track = "A";
        item.number = std::to_string(i + 1);
    }
    out.build_sequence_sheet();
    return out;
}
void Project::build_sequence_sheet() {
    if (drawings_.empty() || drawings_.size() > std::size_t(score_max_frames))
        return;
    std::set<std::string> seen;
    const auto& track = drawings_.front().track;
    for (const auto& item : drawings_) {
        if (item.track != track || item.number.empty() || item.number.size() > 8 || !seen.insert(item.number).second)
            return;
    }
    ScoreGeneral g;
    g.frame_count = int(std::max<std::size_t>(4, drawings_.size()));
    g.layer_count = 1;
    g.fps = 24;
    g.frame_display = 8;
    g.guide_line = 6;
    g.page = 144;
    g.settings.resize(6);
    g.visibility.resize(7);
    auto data = ScoreDocument::create(g).data();
    auto& row = data.primary_layers.front();
    row.name = encode_native_preference_text(track, encoding());
    for (std::size_t i = 0; i < drawings_.size(); ++i) {
        auto& cell = row.cells[i];
        cell.marker = 1;
        const auto label = encode_native_preference_text(drawings_[i].number, encoding());
        if (label.size() > cell.label.size())
            return;
        std::copy(label.begin(), label.end(), cell.label.begin());
    }
    if (drawings_.size() < row.cells.size())
        row.cells[drawings_.size()].marker = 8;
    data.derived_layers = data.primary_layers;
    set_sheet(std::move(data));
    if (options_.history_depth)
        sheet()->set_history_limit(*options_.history_depth);
}
const Drawing& Project::drawing(DrawingId id) const {
    auto p = std::ranges::find(drawings_, id, &Drawing::id);
    if (p == drawings_.end())
        throw std::out_of_range("Unknown drawing");
    return *p;
}
DrawingKey Project::key(DrawingId id) const {
    return {id, drawing(id).document->state_generation()};
}
bool Project::current(DrawingKey k) const {
    auto it = std::ranges::find(drawings_, k.id, &Drawing::id);
    return it != drawings_.end() && it->document->state_generation() == k.generation;
}
bool Project::modified() const {
    return pending_relocations() || media_.modified() || saved_mappings_ != mapping_generation_ ||
           timelines_modified() ||
           std::ranges::any_of(drawings_, [](auto& a) { return a.pending_registration || a.document->modified(); });
}
void Project::activate(DrawingId id) {
    (void)drawing(id);
    if (active_ == id) {
        if (blank_)
            ++view_epoch_;
        blank_ = false;
        return;
    }
    if (active_) {
        const auto& old = *active().document;
        if (old.has_frame_move() || old.has_vanishing_point_move() || old.has_floating_transform() ||
            old.has_text_preview())
            throw std::logic_error("Finish the current modal tool before switching drawings");
    }
    // Scrubbing a cut should not retain a decoded, full-resolution copy of
    // every JPEG/PNG. Undo and redo own real edits, including an undone mark.
    if (active_) {
        auto& previous = *std::ranges::find(drawings_, active_, &Drawing::id);
        auto& doc = *previous.document;
        if (previous.picture && previous.picture->scan && !doc.modified() && !doc.can_undo() && !doc.can_redo() &&
            doc.data.active_plane() && doc.data.active_plane()->raster) {
            doc.data.encoded_reference = previous.picture->scan;
            doc.data.active_plane()->raster->tiles.clear();
            previous.picture.reset();
            previous.reference_only = true;
        }
    }
    ++view_epoch_;
    active_ = id;
    blank_ = false;
}
void Project::select_plane(std::size_t layer, std::size_t plane, bool reveal) {
    if (!editable())
        throw std::logic_error("No editable drawing");
    auto& doc = *active().document;
    auto& data = doc.data;
    auto& owner = data.layers.at(layer);
    auto& target = owner.planes.at(plane);
    if (target.opaque || owner.opaque || doc.has_text_preview() || doc.has_frame_move() ||
        doc.has_vanishing_point_move() || doc.has_floating_selection() || doc.has_floating_transform())
        throw std::invalid_argument("Plane selection unavailable");
    const bool change_owner = int(layer) != data.current_layer;
    if (change_owner || owner.current_plane != int(plane))
        ++view_epoch_;
    if (change_owner) {
        for (auto& item : data.layers)
            item.common.flags[2] = 0;
        if (reveal)
            doc.set_visibility(layer, {}, true, false);
    }
    data.current_layer = int(layer);
    owner.common.flags[2] = 1;
    owner.current_plane = int(plane);
    for (auto& child : owner.planes)
        child.common.flags[2] = 0;
    target.common.flags[2] = 1;
    if (reveal)
        doc.set_visibility(layer, plane, true, false);
}
std::optional<DrawingId> Project::neighbor(DrawingId id, int direction, bool wrap) const {
    const auto& source = drawing(id);
    auto i = std::size_t(&source - drawings_.data());
    for (std::size_t n = 1; n < drawings_.size(); ++n) {
        if (!wrap && (direction < 0 ? i == 0 : i + 1 == drawings_.size()))
            break;
        i = direction < 0 ? (i ? i - 1 : drawings_.size() - 1) : (i + 1) % drawings_.size();
        auto& dest = drawings_[i];
        if (source.bank == dest.bank && source.track == dest.track)
            return dest.id;
    }
    return {};
}
std::optional<Placement> Project::locate(DrawingId id, ScoreBank preferred) const {
    if (!sheet())
        return {};
    const auto& d = drawing(id);
    auto bank = d.bank.value_or(preferred);
    const auto& rows = layers(sheet()->data(), bank);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto shown = decode_native_preference_text(rows[i].name, encoding());
        if (ascii_lower(production_ ? production_->catalog_track(i, shown) : shown) != ascii_lower(d.track))
            continue;
        for (std::size_t f = 0; f < rows[i].cells.size(); ++f)
            if ((rows[i].cells[f].marker & 1) && resolve(bank, i, f) == id)
                return Placement{bank, i, f};
    }
    return {};
}
void Project::step(int direction) {
    if (drawings_.empty() || !direction)
        return;
    auto i = std::size_t(&active() - drawings_.data());
    activate(drawings_[direction > 0 ? (i + 1) % drawings_.size() : (i ? i - 1 : drawings_.size() - 1)].id);
}
std::optional<Project::Binding> Project::binding(ScoreBank bank, std::size_t track, std::size_t frame) const {
    if (!sheet())
        return {};
    auto label = held_label(sheet()->data(), bank, track, frame, encoding());
    if (!label)
        return {};
    const auto& layer = layers(sheet()->data(), bank).at(track);
    return Binding{bank, track, decode_native_preference_text(layer.name, encoding()), std::move(*label)};
}
std::optional<DrawingId> Project::manual_mapping(ScoreBank bank, std::size_t track, std::size_t frame) const {
    if (auto b = binding(bank, track, frame)) {
        auto entry = mappings_.find(*b);
        if (entry != mappings_.end())
            return entry->second;
    }
    return {};
}
bool Project::unlinked(ScoreBank bank, std::size_t track, std::size_t frame) const {
    auto key = binding(bank, track, frame);
    if (!key)
        return false;
    auto entry = mappings_.find(*key);
    return entry != mappings_.end() && !entry->second;
}
std::vector<DrawingId> Project::candidates(ScoreBank bank, std::size_t track, std::size_t frame,
                                           bool all_tracks) const {
    std::vector<DrawingId> result;
    const auto b = binding(bank, track, frame);
    if (!b)
        return result;
    const auto name = ascii_lower(production_ ? production_->catalog_track(track, b->name) : b->name),
               label = ascii_lower(b->label);
    const auto numeric = animation_alias(label);
    std::array<std::vector<DrawingId>, 6> ranked;
    for (auto& d : drawings_) {
        if (d.pinned)
            continue;
        const bool same = ascii_lower(d.track) == name && (!d.bank || *d.bank == bank);
        if (!all_tracks && !same)
            continue;
        const bool similar = ascii_lower(d.number) == label;
        const bool normalized = numeric && animation_alias(d.number) == numeric;
        ranked[(same ? 0 : 3) + (similar ? 0 : normalized ? 1 : 2)].push_back(d.id);
    }
    for (auto& group : ranked)
        result.insert(result.end(), group.begin(), group.end());
    return result;
}
void Project::map_exposure(ScoreBank bank, std::size_t track, std::size_t frame, DrawingId picked) {
    if (sheet())
        sheet()->require_unlocked(bank, track);
    auto b = binding(bank, track, frame);
    if (!b)
        throw std::invalid_argument("An empty exposure cannot be mapped");
    if (drawing(picked).pinned)
        throw std::invalid_argument("A pinned reference is not an exposure target");
    if (!mappings_.contains(*b) && resolve(bank, track, frame))
        throw std::invalid_argument("This exposure already resolves to a registered drawing");
    if (auto current = mappings_.find(*b); current != mappings_.end() && current->second == picked)
        return;
    mappings_.insert_or_assign(std::move(*b), picked);
    ++mapping_generation_;
}
void Project::clear_mapping(ScoreBank bank, std::size_t track, std::size_t frame) {
    if (sheet())
        sheet()->require_unlocked(bank, track);
    if (auto b = binding(bank, track, frame))
        mapping_generation_ += mappings_.erase(*b);
}
std::optional<DrawingId> Project::resolve(ScoreBank bank, std::size_t track, std::size_t frame) const {
    auto b = binding(bank, track, frame);
    if (!b)
        return {};
    return resolve_binding(*b);
}
std::optional<DrawingId> Project::resolve_binding(const Binding& key_binding) const {
    if (auto i = mappings_.find(key_binding); i != mappings_.end())
        return i->second;
    return registered_film(key_binding);
}
std::optional<DrawingId> Project::registered_film(const Binding& key_binding) const {
    const auto name =
        ascii_lower(production_ ? production_->catalog_track(key_binding.track, key_binding.name) : key_binding.name);
    const auto& label = key_binding.label;
    const auto bank = key_binding.bank;
    const Drawing* exact = nullptr;
    std::optional<DrawingId> numeric;
    const auto key = bank == ScoreBank::Derived ? animation_alias(label) : std::nullopt;
    bool ambiguous = false;
    for (const auto& d : drawings_) {
        if (ascii_lower(d.track) != name || (d.bank && d.bank != bank) || d.number.empty())
            continue;
        if (d.number == label) {
            // A CF06 can register two images under the same exposure
            // number. Match the first physical entry, independent of filename.
            if (exact && (!exact->registration || !d.registration ||
                          exact->document->path.parent_path() != d.document->path.parent_path()))
                return {};
            if (!exact || *d.registration < *exact->registration)
                exact = &d;
        } else if (key && animation_alias(d.number) == key) {
            if (numeric)
                ambiguous = true;
            numeric = d.id;
        }
    }
    if (exact)
        return exact->id;
    return ambiguous ? std::nullopt : numeric;
}
bool Project::place_exposure(ScoreBank bank, std::size_t track, std::size_t frame, DrawingId picked,
                             std::string label) {
    if (sheet())
        sheet()->require_unlocked(bank, track);
    if (!sheet())
        throw std::logic_error("work.need_sheet");
    const auto& source = drawing(picked);
    if (source.pinned)
        throw std::invalid_argument("film.pinned");
    if (label.empty())
        label = source.number;
    if (label.empty() || label.starts_with("SYMBOL_") || label.find_first_not_of(" \t") == label.npos ||
        std::ranges::any_of(label, [](unsigned char c) { return c < 32 || c == 127; }) ||
        encode_native_preference_text(label, encoding()).size() > 8)
        throw std::invalid_argument("film.need_number");
    const auto& row = layers(sheet()->data(), bank).at(track);
    if (frame >= row.cells.size())
        throw std::out_of_range("xsheet.outside");
    auto name = decode_native_preference_text(row.name, encoding());
    Binding key{bank, track, std::move(name), label};
    auto registered = resolve_binding(key);
    if (registered && *registered != picked)
        throw std::logic_error("film.number_used");
    if (registered && (row.cells[frame].marker & 1) &&
        held_label(sheet()->data(), bank, track, frame, encoding()) == label)
        return false;
    if (production_ && bank == ScoreBank::Derived) {
        auto progress = production_->progress(sheet()->data(), encoding());
        for (auto f = frame; f < row.cells.size() && (f == frame || !(row.cells[f].marker & 9)); ++f)
            if (auto* work = progress.at(track, f); work && work->locked)
                throw std::invalid_argument("work.locked_native_number");
    }
    if (!registered) {
        // Relinking an explicitly disconnected number restores all its
        // occurrences in this one column without manufacturing a key in a hold.
        if (auto it = mappings_.find(key); it != mappings_.end() && !it->second)
            return assign_number(key, frame, picked);
        // A drag explicitly selects a file for this one unambiguous number.
        // Do not redirect an existing exposure elsewhere in the column.
        for (std::size_t f = 0; f < row.cells.size(); ++f)
            if (f != frame && (row.cells[f].marker & 1) &&
                held_label(sheet()->data(), bank, track, f, encoding()) == label)
                throw std::logic_error("film.number_used");
        return assign_number(key, frame, picked);
    }
    return set_exposure(*sheet(), bank, track, frame, {Mark::Drawing, label}, encoding());
}
std::optional<DrawingId> Project::adjacent_exposure(ScoreBank bank, std::size_t track, std::size_t frame, int direction,
                                                    bool wrap) const {
    if (!sheet() || !direction)
        return {};
    const auto& cells = layers(sheet()->data(), bank).at(track).cells;
    if (frame >= cells.size())
        throw std::out_of_range("Unknown exposure");
    for (std::size_t n = 1; n < cells.size(); ++n) {
        if (!wrap && (direction < 0 ? n > frame : n >= cells.size() - frame))
            break;
        const auto f = (frame + (direction < 0 ? cells.size() - n : n)) % cells.size();
        if (!(cells[f].marker & 1))
            continue;
        auto id = resolve(bank, track, f);
        if (id && (blank_ || *id != active_))
            return id;
    }
    return {};
}
ExposureReport Project::exposure_report() const {
    ExposureReport result;
    if (!sheet())
        return result;
    for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
        auto& rows = layers(sheet()->data(), bank);
        for (std::size_t t = 0; t < rows.size(); ++t) {
            std::map<std::string, std::size_t> missing;
            for (std::size_t f = 0; f < rows[t].cells.size(); ++f) {
                if (!(rows[t].cells[f].marker & 1))
                    continue;
                ++result.numbered;
                if (resolve(bank, t, f)) {
                    ++result.resolved;
                    continue;
                }
                auto label = held_label(sheet()->data(), bank, t, f, encoding()).value_or("");
                const auto [it, inserted] = missing.emplace(label, result.missing.size());
                if (inserted)
                    result.missing.push_back(
                        {{bank, t, f}, decode_native_preference_text(rows[t].name, encoding()), label});
                ++result.missing[it->second].occurrences;
            }
        }
    }
    return result;
}
bool Project::seek(ScoreBank bank, std::size_t track, std::size_t frame) {
    auto id = resolve(bank, track, frame);
    if (!sheet())
        return false;
    const bool tracking = follow_ && id && bank == ScoreBank::Derived;
    const auto original = tracking ? original_at(track, frame) : OriginalMatch{};
    if (id)
        activate(*id);
    sheet()->set_cursor(int(frame), int(track));
    if (!id && !blank_)
        ++view_epoch_;
    blank_ = !id;
    if (tracking && (original.id || !production_))
        track_original(original.id);
    return id.has_value();
}
WorkingSheet Project::working_sheet(DrawingId id) const {
    if (!id)
        id = active_;
    auto i = working_.find(id);
    if (i == working_.end())
        return {};
    auto value = i->second;
    auto rows = local_.find(id);
    value.above = rows == local_.end() ? 0 : std::min(value.above, rows->second.size());
    return value;
}
bool Project::set_working_sheet(DrawingId owner, WorkingSheet value) {
    if (!owner || value.opacity > 100 || value.above > (local_.contains(owner) ? local_.at(owner).size() : 0))
        throw std::invalid_argument("light.invalid");
    (void)drawing(owner);
    auto it = working_.find(owner);
    if (value == WorkingSheet{}) {
        if (it == working_.end())
            return false;
        working_.erase(it);
    } else {
        if (it != working_.end() && it->second == value)
            return false;
        working_[owner] = value;
    }
    ++light_revision_;
    return true;
}
std::vector<Reference> Project::light_rows(ReferenceScope scope) const {
    auto list = references(scope);
    if (scope == ReferenceScope::Drawing && active_ && !blank_) {
        auto page = working_sheet();
        Reference self{active_, page.opacity, false, page.visible, scope};
        self.mode = page.half ? PreviewReferenceMode::Halftone : PreviewReferenceMode::Color;
        self.tint = 0xffffff;
        list.insert(list.begin() + page.above, self);
    }
    return list;
}

void Project::align_new_reference(Reference& ref, DrawingId owner) const {
    if (!owner || owner == ref.id)
        return;
    const auto& page = drawing(owner).document->data.base;
    const auto& paper = drawing(ref.id).document->data.base;
    const auto offset = paper_offset(paper_alignment_.light, page.width(), page.height(), paper.width(), paper.height());
    ref.pose.x = offset[0];
    ref.pose.y = offset[1];
}
std::uint32_t Project::allocate_registration() {
    if (next_registration_ >= 0x80000000u)
        throw std::length_error("light.invalid");
    return next_registration_++;
}
std::vector<Reference> Project::reference(std::span<const DrawingId> ids, ReferenceScope scope, DrawingId owner) {
    const bool local = scope == ReferenceScope::Drawing;
    if (owner)
        (void)drawing(owner);
    else if (!blank_)
        owner = active_;
    if (local && !owner)
        throw std::logic_error("light.need_drawing");
    auto& entries = local ? local_[owner] : manual_;
    std::vector<Reference> added;
    added.reserve(ids.size());
    bool pair = ids.size() == 2 && ids[0] != ids[1];
    if (pair) {
        const auto& a = drawing(ids[0]);
        const auto& b = drawing(ids[1]);
        pair = a.track == b.track && a.bank == ScoreBank::Primary && b.bank == a.bank && drawing_number(a.number) &&
               drawing_number(b.number) && drawing_number(a.number) != drawing_number(b.number) &&
               !std::ranges::any_of(references_for(owner), [&](auto r) { return r.id == a.id || r.id == b.id; });
    }
    for (auto id : ids) {
        const auto& d = drawing(id);
        if (local && id == owner)
            throw std::invalid_argument("light.same");
        unsigned opacity = 100;
        if (pair)
            opacity =
                drawing_number(d.number) < drawing_number(drawing(ids[0] == id ? ids[1] : ids[0]).number) ? 30 : 50;
        auto& row = added.emplace_back(Reference{id, opacity, false, true, scope});
        row.registration = allocate_registration();
        align_new_reference(row, owner);
    }
    if (!added.empty()) {
        entries.insert(entries.end(), added.begin(), added.end());
        ++light_revision_;
    }
    return added;
}
Reference* Project::find_reference(ReferenceKey id, std::optional<ReferenceScope> scope, DrawingId owner) {
    if (!owner)
        owner = active_;
    auto find = [&](auto& list) -> Reference* {
        auto it = std::ranges::find_if(list, [=](const Reference& row) { return row.matches(id); });
        return it == list.end() ? nullptr : &*it;
    };
    if (scope != ReferenceScope::Shared && local_.contains(owner))
        if (auto* ref = find(local_.at(owner)))
            return ref;
    return scope == ReferenceScope::Drawing ? nullptr : find(manual_);
}
bool Project::set_reference_opacity(ReferenceKey id, unsigned percent, std::optional<ReferenceScope> scope) {
    if (percent > 100)
        throw std::out_of_range("Reference opacity must be between 0 and 100");
    auto* ref = find_reference(id, scope);
    if (!ref || ref->opacity == percent)
        return false;
    ref->opacity = percent;
    if (ref->tracked)
        ref->follow_opacity_override = true;
    ++light_revision_;
    return true;
}
bool Project::set_reference_visible(ReferenceKey id, bool visible, ReferenceScope scope) {
    auto* ref = find_reference(id, scope);
    if (!ref || ref->visible == visible)
        return false;
    ref->visible = visible;
    ++light_revision_;
    return true;
}
bool Project::table_opacity(unsigned n) {
    if (n > 100)
        throw std::out_of_range("Reference opacity must be between 0 and 100");
    if (n == table_opacity_)
        return false;
    table_opacity_ = n;
    ++light_revision_;
    return true;
}
std::optional<Reference> Project::reference_info(ReferenceKey id, std::optional<ReferenceScope> scope,
                                                 DrawingId owner) const {
    const auto& list = scope ? references(*scope, owner) : owner ? references_for(owner) : references();
    auto it = std::ranges::find_if(list, [=](const Reference& row) { return row.matches(id); });
    if (it == list.end())
        return {};
    return *it;
}
bool Project::configure_references(std::span<const Reference> values, DrawingId owner) {
    std::vector<Reference*> rows;
    rows.reserve(values.size());
    for (const auto& next : values) {
        auto* row = find_reference(next.key(), next.scope, owner);
        if (!row || std::ranges::find(rows, row) != rows.end() || next.opacity > 100 || next.tint > 0xffffff ||
            next.mode > PreviewReferenceMode::Halftone)
            throw std::invalid_argument("light.invalid");
        (void)next.pose.inverse();
        (void)next.matrix().inverse();
        rows.push_back(row);
    }
    bool changed = false;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        changed |= *rows[i] != values[i];
        const auto registration = rows[i]->registration;
        *rows[i] = values[i];
        rows[i]->registration = registration;
    }
    if (changed)
        ++light_revision_;
    return changed;
}
bool Project::configure_reference(const Reference& next, DrawingId owner) {
    auto* row = find_reference(next.key(), next.scope, owner);
    if (!row || *row == next)
        return false;
    return configure_references(std::span(&next, 1), owner);
}
bool Project::replace_reference(ReferenceKey from, DrawingId to, ReferenceScope scope, DrawingId owner) {
    auto* entry = find_reference(from, scope, owner);
    if (!entry || from.drawing == to)
        return false;
    auto& before = drawing(from.drawing);
    auto& after = drawing(to);
    if (before.bank != after.bank || before.track != after.track || after.pinned || to == (owner ? owner : active_))
        throw std::invalid_argument("light.invalid");
    entry->id = to;
    entry->tracked = false;
    ++light_revision_;
    return true;
}
void Project::clear_references(std::optional<ReferenceScope> scope, DrawingId owner) {
    if (!owner)
        owner = active_;
    const bool local = scope != ReferenceScope::Shared && local_.contains(owner);
    const bool shared = scope != ReferenceScope::Drawing && !manual_.empty();
    if (!local && !shared)
        return;
    if (shared)
        manual_.clear();
    if (local)
        local_.erase(owner);
    if (auto it = working_.find(owner); local && it != working_.end()) {
        it->second.above = 0;
        if (it->second == WorkingSheet{})
            working_.erase(it);
    }
    ++light_revision_;
}
bool Project::has_light_tables() const {
    return follow_ || !manual_.empty() ||
           std::ranges::any_of(local_, [](const auto& row) { return !row.second.empty(); });
}
bool Project::clear_all_references() {
    if (!has_light_tables())
        return false;
    auto& last = cleared_tables_.emplace(ClearedTables{});
    last.working = working_;
    last.shared.swap(manual_);
    last.local.swap(local_);
    for (auto& [_, page] : working_)
        page.above = 0;
    std::erase_if(working_, [](const auto& entry) { return entry.second == WorkingSheet{}; });
    last.following = std::exchange(follow_, false);
    last.mappings = mapping_generation_;
    last.revision = ++light_revision_;
    return true;
}
bool Project::can_restore_references() const {
    // A later registration or file deletion must never be overwritten by
    // restoring a stale list of drawing IDs.
    return cleared_tables_ && cleared_tables_->revision == light_revision_ &&
           cleared_tables_->mappings == mapping_generation_;
}
bool Project::restore_cleared_references() {
    if (!can_restore_references())
        return false;
    manual_.swap(cleared_tables_->shared);
    local_.swap(cleared_tables_->local);
    working_.swap(cleared_tables_->working);
    follow_ = cleared_tables_->following;
    cleared_tables_.reset();
    ++light_revision_;
    return true;
}
bool Project::move_reference(ReferenceKey id, ReferenceScope from, ReferenceScope to, std::size_t gap, bool above,
                             DrawingId owner) {
    if (owner)
        (void)drawing(owner);
    else if (!blank_)
        owner = active_;
    if ((from == ReferenceScope::Drawing || to == ReferenceScope::Drawing) && !owner)
        throw std::invalid_argument("light.need_drawing");
    if (to == ReferenceScope::Drawing && owner == id.drawing)
        throw std::invalid_argument("light.same");
    auto source = references(from, owner);
    auto it = std::ranges::find_if(source, [=](const Reference& r) { return r.matches(id); });
    if (it == source.end())
        throw std::invalid_argument("light.invalid");
    const auto index = std::size_t(it - source.begin());
    auto moved = *it;
    auto sheet = working_sheet(owner);
    const auto was_above = from == ReferenceScope::Drawing && index < sheet.above;
    const auto now_above = to == ReferenceScope::Drawing && (gap < sheet.above || (above && gap == sheet.above));
    sheet.above = sheet.above - was_above + now_above;
    if (from == to) {
        if (gap > source.size())
            throw std::invalid_argument("light.invalid");
        if (gap == index || gap == index + 1)
            return was_above != now_above && set_working_sheet(owner, sheet);
        source.erase(it);
        source.insert(source.begin() + (gap > index ? gap - 1 : gap), moved);
        (from == ReferenceScope::Shared ? manual_ : local_.at(owner)).swap(source);
    } else {
        auto target = references(to, owner);
        if (gap > target.size())
            throw std::invalid_argument("light.invalid");
        moved.scope = to;
        moved.tracked = false;
        target.insert(target.begin() + gap, moved);
        source.erase(it);
        // All allocation and input validation precede either publication.
        auto& local = local_[owner];
        local.swap(to == ReferenceScope::Drawing ? target : source);
        manual_.swap(to == ReferenceScope::Shared ? target : source);
    }
    if (was_above != now_above)
        set_working_sheet(owner, sheet);
    ++light_revision_;
    return true;
}
void Project::unreference(ReferenceKey id, std::optional<ReferenceScope> scope, DrawingId owner) {
    if (!owner)
        owner = active_;
    auto* ref = find_reference(id, scope, owner);
    if (!ref)
        return;
    auto& list = ref->scope == ReferenceScope::Drawing ? local_.at(owner) : manual_;
    if (ref->scope == ReferenceScope::Drawing) {
        auto sheet = working_sheet(owner);
        if (std::size_t(ref - list.data()) < sheet.above) {
            --sheet.above;
            set_working_sheet(owner, sheet);
        }
    }
    list.erase(list.begin() + (ref - list.data()));
    ++light_revision_;
}
DrawingId Project::insert_reference(Version version, DocumentData data, std::string name, DrawingId owner,
                                    ReferenceScope scope, std::size_t gap, unsigned opacity, bool above) {
    if (!version.drawing || version.asset.empty() || !version.revision || opacity > 100 || name.empty())
        throw std::invalid_argument("light.invalid");
    (void)drawing(owner);
    auto& list = scope == ReferenceScope::Drawing ? local_[owner] : manual_;
    if (gap > list.size())
        throw std::invalid_argument("light.invalid");
    auto found = std::ranges::find_if(drawings_, [&](const Drawing& d) {
        return d.pinned && d.pinned->asset == version.asset && d.pinned->drawing &&
               *d.pinned->drawing == *version.drawing;
    });
    DrawingId id{};
    list.reserve(list.size() + 1);
    if (found == drawings_.end()) {
        append(std::move(data), {}, std::move(name));
        auto& d = drawings_.back();
        d.reference_only = true;
        d.pinned = std::move(version);
        id = d.id;
    } else
        id = found->id;
    Reference added{id, opacity, false, true, scope};
    added.registration = allocate_registration();
    align_new_reference(added, owner);
    auto sheet = working_sheet(owner);
    list.insert(list.begin() + gap, added);
    if (scope == ReferenceScope::Drawing && (gap < sheet.above || (gap == sheet.above && above))) {
        ++sheet.above;
        set_working_sheet(owner, sheet);
    }
    ++light_revision_;
    return id;
}
DrawingId Project::pin(Version version, fs::path local_source) {
    if (!version.revision || !version.drawing || version.asset.empty())
        throw std::invalid_argument("Missing reference revision");
    for (const auto& d : drawings_)
        if (d.pinned && d.pinned->asset == version.asset) {
            const auto current = d.id;
            reference(std::span(&current, 1));
            return current;
        }
    auto data = decode_cel(*version.drawing);
    auto name = local_source.empty() ? version.asset : utf8(local_source.filename());
    auto path = local_source.empty() ? fs::path{} : fs::absolute(local_source).lexically_normal();
    manual_.reserve(manual_.size() + 1);
    append(std::move(data), {}, std::move(name));
    auto& d = drawings_.back();
    d.reference_only = true;
    d.pinned = std::move(version);
    d.watched_file = std::move(path);
    manual_.push_back({d.id, 100, false});
    manual_.back().registration = allocate_registration();
    align_new_reference(manual_.back(), active_);
    ++light_revision_;
    return d.id;
}
bool Project::notify_version(DrawingId id, Version version) {
    auto it = std::ranges::find(drawings_, id, &Drawing::id);
    if (it == drawings_.end())
        return false;
    if (!it->pinned || !version.drawing || version.asset != it->pinned->asset)
        throw std::invalid_argument("Wrong reference asset");
    if (version.revision <= it->pinned->revision || (it->available && version.revision <= it->available->revision))
        return false;
    it->available = std::move(version);
    return true;
}
DrawingId Project::update_pin(DrawingId id) {
    auto it = std::ranges::find(drawings_, id, &Drawing::id);
    if (it == drawings_.end() || !it->pinned || !it->available)
        throw std::logic_error("No new reference revision");
    auto next = std::make_shared<Document>(decode_cel(*it->available->drawing));
    if (next->data.dga != it->document->data.dga)
        throw std::invalid_argument("Reference changed drawing type");
    const auto key = allocate_id();
    it->document = std::move(next);
    it->pinned = std::move(it->available);
    it->available.reset();
    it->id = key;
    for (auto& ref : manual_)
        if (ref.id == id)
            ref.id = key;
    for (auto& [owner, list] : local_)
        for (auto& r : list)
            if (r.id == id)
                r.id = key;
    for (auto& binding : versions_)
        if (binding.image == id) {
            binding.image = key;
            ++version_revision_;
        }
    for (auto& [_, display] : displays_)
        if (display.image == id) {
            display.image = key;
            ++display_epoch_;
        }
    if (auto node = working_.extract(id); !node.empty()) {
        node.key() = key;
        working_.insert(std::move(node));
    }
    if (auto node = local_.extract(id); !node.empty()) {
        node.key() = key;
        local_.insert(std::move(node));
    }
    ++light_revision_;
    if (active_ == id)
        active_ = key;
    return key;
}
void Project::set_original_opacity(std::optional<unsigned> percent) {
    if (percent && *percent > 100)
        throw std::out_of_range("Reference opacity must be between 0 and 100");
    if (original_opacity_ == percent)
        return;
    original_opacity_ = percent;
    if (!percent)
        return;
    bool changed = false;
    for (auto& [_, rows] : local_)
        for (auto& ref : rows)
            if (ref.tracked && !ref.follow_opacity_override && ref.opacity != *percent) {
                ref.opacity = *percent;
                changed = true;
            }
    if (changed)
        ++light_revision_;
}
void Project::track_original(std::optional<DrawingId> original) {
    if (!active_ || blank_)
        return;
    auto& list = local_[active_];
    auto tracked = std::ranges::find_if(list, &Reference::tracked);
    if (original && tracked != list.end() && tracked->id == original)
        return;
    auto previous = tracked != list.end()
                        ? *tracked
                        : Reference{0, original_opacity_.value_or(100), true, true, ReferenceScope::Drawing};
    if (!original || *original == active_ || std::ranges::find(list, *original, &Reference::id) != list.end()) {
        if (tracked != list.end())
            unreference(tracked->key(), ReferenceScope::Drawing);
        return;
    }
    previous.id = *original;
    if (tracked != list.end())
        *tracked = previous;
    else {
        previous.registration = allocate_registration();
        align_new_reference(previous, active_);
        list.insert(list.begin() + working_sheet().above, previous);
    }
    ++light_revision_;
}
void Project::follow_original(bool on) {
    if (follow_ != on)
        ++light_revision_;
    follow_ = on;
    if (!on) {
        for (auto& [id, list] : local_) {
            auto sheet = working_sheet(id);
            sheet.above -= std::ranges::count_if(std::span(list).first(sheet.above), &Reference::tracked);
            std::erase_if(list, [](const Reference& ref) { return ref.tracked; });
            set_working_sheet(id, sheet);
        }
        return;
    }
    if (!sheet() || !active_ || blank_)
        return;
    const auto& g = sheet()->data().general;
    if (resolve(ScoreBank::Derived, g.current_layer, g.current_frame) == active_) {
        const auto match = original_at(g.current_layer, g.current_frame);
        if (match.id || !production_)
            track_original(match.id);
    }
}
std::vector<Reference> Project::references(ReferenceScope scope, DrawingId owner) const {
    if (scope == ReferenceScope::Shared)
        return manual_;
    if (!owner && !blank_)
        owner = active_;
    if (owner && local_.contains(owner))
        return local_.at(owner);
    return {};
}
std::vector<Reference> Project::references() const {
    // Commands and navigation prefer explicitly registered sheets. Canvas
    // compositing uses references_for() directly to respect panel order.
    auto refs = references_for(blank_ ? 0 : active_);
    if (auto it = std::ranges::find_if(refs, &Reference::tracked); it != refs.end())
        std::rotate(it, std::next(it), refs.end());
    return refs;
}
std::vector<Reference> Project::references_for(DrawingId owner) const {
    std::vector<Reference> result;
    auto add = [&](const Reference& ref) {
        // A background follow request must not darken an explicitly placed
        // original. Every manual placement, including repeated ones, draws.
        if (ref.visible && !(ref.tracked && std::ranges::any_of(manual_, [&](const Reference& r) {
                                 return r.visible && r.id == ref.id;
                             })))
            result.push_back(ref);
    };
    const auto it = local_.find(owner);
    const auto local = it == local_.end() ? std::span<const Reference>{} : std::span<const Reference>{it->second};
    for (auto& ref : local)
        add(ref);
    for (auto& ref : manual_)
        add(ref);
    return result;
}
Homography Project::paging_transform(DrawingId owner, std::uint32_t registration) const {
    if (!owner || !active_ || active_ == owner || blank_)
        return {};
    // Use the same local-before-shared priority as references_for(). The
    // table belongs to the starting drawing, even while editing another one.
    auto lookup = [&](const auto& list) -> const Reference* {
        auto it = std::ranges::find_if(list, [&](const auto& ref) {
            return ref.matches({active_, registration}) && ref.visible;
        });
        return it == list.end() ? nullptr : &*it;
    };
    const auto local = local_.find(owner);
    const auto* ref = local == local_.end() ? nullptr : lookup(local->second);
    if (!ref)
        ref = lookup(manual_);
    if (!ref)
        return {};
    const auto& base = active().document->data.base;
    return ref->matrix() * Homography::translate(ref->flip_x ? base.width() : 0, ref->flip_y ? base.height() : 0) *
           Homography::scale(ref->flip_x ? -1 : 1, ref->flip_y ? -1 : 1);
}
std::vector<Reference> Project::paging_references(DrawingId owner, unsigned owner_opacity,
                                                   std::uint32_t registration) const {
    if (!display_.show_all || display_.hidden || !active_ || blank_ || !owner)
        return {};
    auto rows = references_for(owner);
    // The preview and its live stroke tiles are composited in active-cel
    // pixels. Placing the result on the table cancels this inverse exactly.
    const auto to_current = paging_transform(owner, registration).inverse();
    auto picked = std::ranges::find_if(rows, [&](const auto& ref) { return ref.matches({active_, registration}); });
    if (picked != rows.end())
        rows.erase(picked);
    if (active_ != owner && std::ranges::find(rows, owner, &Reference::id) == rows.end())
        rows.push_back({owner, std::min(100u, owner_opacity)});
    for (auto& r : rows)
        r = r.transformed(to_current);
    return rows;
}
bool Project::stroke(DrawingKey target, const StylosPenSettings& settings, std::uint64_t color,
                     std::span<const VectorBrushStrokeSample> points, const VectorBrushStrokeView& view) {
    if (!editable() || active_ != target.id || !current(target))
        throw std::logic_error("Stale pen target");
    auto& doc = *active().document;
    if (!doc.data.dga)
        throw std::invalid_argument("The vector pen requires a DGA drawing");
    if (auto* p = doc.data.active_plane(); p && fixed_vector_ink(*p))
        color = p->common.color;
    return execute_stylos_pen(doc, settings, color, points, view);
}
bool Project::erase(DrawingKey target, const EraserSettings& settings, std::span<const VectorBrushStrokeSample> points,
                    const VectorEraserStrokeView& view) {
    if (!editable() || active_ != target.id || !current(target))
        throw std::logic_error("Stale eraser target");
    auto& doc = *active().document;
    std::vector<VectorEraserStrokeSample> samples;
    for (auto p : points)
        samples.push_back({p.client, p.pressure});
    auto r = doc.data.dga
                 ? erase_drawing(doc, settings, samples, view, stylos_vector_eraser_targets(doc.data), {}, false)
                 : execute_vector_eraser_stroke(doc, settings, samples, view);
    if (!r.handled || !r.error.empty())
        throw std::runtime_error(r.error.empty() ? "Unsupported eraser target" : r.error);
    return r.performed;
}
bool Project::bucket(DrawingKey target, Point point, Pixel color, const FillSettings& settings, Rect* local_damage,
                     std::stop_token stop) {
    if (local_damage)
        *local_damage = {};
    if (!editable() || active_ != target.id || !current(target))
        throw std::logic_error("Stale bucket target");
    auto& doc = *active().document;
    auto candidate = doc.data;
    auto* plane = candidate.active_plane();
    if (!plane)
        throw std::invalid_argument("Select a paint plane");
    const auto& owner = candidate.layers.at(candidate.current_layer);
    const Point seed{point.x - owner.common.x, point.y - owner.common.y};
    auto r = plane->raster
                 ? fill_document(candidate, seed, color, settings, raster_selection(doc, owner, *plane->raster), stop)
                 : fill_vector_document(candidate, seed, color, settings, doc.region_selection, stop);
    if (!r.handled || !r.error.empty())
        throw std::runtime_error(r.error.empty() ? "Unsupported bucket target" : r.error);
    if (r.cancelled || (!r.changed && !r.storage_changed && !r.performed))
        return false;
    if (local_damage)
        *local_damage = r.dirty;
    doc.transact("Bucket", [&](DocumentData& data) { data = std::move(candidate); }, HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::studio
