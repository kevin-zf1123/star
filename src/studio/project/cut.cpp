#include "cut_io.hpp"
#include "package.hpp"
#include "labels.hpp"
#include "retas/score_workflow.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace retas::studio {
namespace {
std::string wire(std::string_view text, NativePreferenceEncoding encoding) {
    auto b = encode_native_preference_text(text, encoding);
    return std::string(b.begin(), b.end());
}
ScoreNumber score_part(std::string_view text) {
    if (text.empty() || text == "0")
        return {};
    auto n = score_cut_number(ascii(text));
    if (n == ScoreNumber{})
        throw std::invalid_argument("Expected scene/cut 1..9999 with an optional letter suffix");
    return n;
}
std::string portable(const fs::path& name) {
    auto s = name.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
} // namespace
bool cut_io::project_archive(const fs::path& path) {
    const auto ext = ascii_lower(utf8(path.extension()));
    return ext == ".star" || ext == ".zip";
}
fs::path cut_io::catalog_file(const fs::path& directory) {
    // The reader accepts mixed-case CF06 names. Reuse the actual spelling
    // even on a case-insensitive volume, since a ZIP preserves that spelling.
    fs::path existing;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (ascii_lower(utf8(entry.path().filename())) != "cfinfo.cf6")
            continue;
        if (!existing.empty() || !fs::is_regular_file(entry.symlink_status()))
            throw std::runtime_error("files.catalog_conflict");
        existing = entry.path();
    }
    return existing.empty() ? directory / "cfinfo.cf6" : existing;
}
fs::path cut_io::component(std::string_view name) {
    if (name.empty() || name.front() == '.' || name.back() == '.' || name.back() == ' ' ||
        name.find_first_of("<>:\"/\\|?*") != name.npos ||
        std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::invalid_argument("Invalid cut, track or drawing name");
    auto stem = ascii_lower(std::string(name.substr(0, name.find('.'))));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        ((stem.starts_with("com") || stem.starts_with("lpt")) && stem.size() == 4 && stem[3] >= '1' &&
         stem[3] <= '9'))
        throw std::invalid_argument("Reserved filename");
    return path_of(name);
}
fs::path cut_io::folder(ScoreBank bank, std::string_view track) {
    return fs::path(bank == ScoreBank::Primary ? "Key Animation" : "Inbetween") / component(track);
}
CelFolderEntry cut_io::registered(std::string_view name,
                                  std::string_view label,
                                  std::int32_t position,
                                  NativePreferenceEncoding enc) {
    return {wire(name, enc), wire(label, enc), position};
}
Project Project::from_animation(ImportedAnimation book,OpenOptions options) {
    if (book.tracks.empty() || book.tracks.size()>score_max_layers || book.fps<=0 || book.fps>UINT16_MAX)
        throw std::invalid_argument("reference.clip_timing");
    const auto count=book.tracks.front().sequence.size();
    if(!count || count>score_max_frames)throw std::invalid_argument("reference.clip_timing");
    ScoreGeneral g;
    g.layer_count=int(book.tracks.size());g.frame_count=int(count);g.fps=std::uint16_t(book.fps);
    g.frame_display=8;g.guide_line=6;g.page=144;g.settings.resize(6);g.visibility.resize(7);
    auto score=ScoreDocument::create(g).data();
    auto& general=score.general;
    general.current_layer=std::clamp(book.track,0,g.layer_count-1);
    general.current_frame=std::clamp(book.current,0,g.frame_count-1);
    auto legal=[&](std::string_view name,bool short_id) {
        if(name.empty() || name.starts_with("SYMBOL_"))return false;
        try {
            cut_io::component(name);
            auto wire=encode_native_preference_text(name,options.encoding);
            return !short_id || wire.size()<=ScoreCell{}.label.size();
        } catch(const std::invalid_argument&){return false;}
          catch(const std::runtime_error&){return false;}
    };
    Project p;
    p.options_=options;
    p.imported_from_=std::move(book.source);
    p.cut_name_=legal(book.name,false)?book.name:utf8(p.imported_from_.stem());
    validate_profile(book.color);
    p.metadata_.color_=std::move(book.color);
    std::set<std::string> assigned;
    for(std::size_t index=0;index<book.tracks.size();++index) {
        auto& track=book.tracks[index];
        if (track.sequence.size()!=count)throw std::invalid_argument("reference.clip_timing");
        auto name=track.name;
        if(!legal(name,false) || !assigned.insert(ascii_lower(name)).second)
            for(std::size_t n=index+1;;++n) {
                name="T"+std::to_string(n);
                if(assigned.insert(ascii_lower(name)).second)break;
            }
        auto& row=score.derived_layers[index];
        score.primary_layers[index].name=row.name=encode_native_preference_text(name,p.encoding());
        row.field=track.visible?1:0;
        std::map<std::string,std::string> mapped;
        std::set<std::string> reserved;
        for(auto& film:track.films)
            if(legal(film.name,true))reserved.insert(ascii_lower(film.name));
        for(auto& label:track.sequence)
            if(legal(label,true))reserved.insert(ascii_lower(label));
        unsigned next=1;
        auto alias=[&](const std::string& value)->std::string {
            if (auto it=mapped.find(value);it!=mapped.end())return it->second;
            auto label=value;
            if(!legal(value,true)) {
                while(!reserved.insert(std::to_string(next)).second)++next;
                label=std::to_string(next++);
                if(!legal(label,true))throw std::invalid_argument("reference.clip_timing");
            }
            return mapped.emplace(value,label).first->second;
        };
        std::set<std::string> names;
        int position=0;
        for(auto& item:track.films) {
            auto label=alias(item.name);
            if(!names.insert(ascii_lower(label)).second)
                throw std::invalid_argument("reference.duplicate_cel");
            auto stem=ascii_lower(label).starts_with(ascii_lower(name))?label:name+label;
            auto file=stem+(item.drawing.dga?".dga":".cel");
            cut_io::component(file);
            p.append(std::move(item.drawing),{},std::move(file));
            auto& drawing=p.drawings_.back();
            drawing.track=name;drawing.bank=ScoreBank::Derived;
            drawing.number=label;drawing.position=++position;
            drawing.document->mark_recovered();
        }
        for(std::size_t f=0;f<count;++f) {
            const auto& cel=track.sequence[f];
            if(f && cel==track.sequence[f-1])continue;
            auto& cell=row.cells[f];
            if(cel.empty()){cell.marker=8;continue;}
            const auto wire=encode_native_preference_text(alias(cel),p.encoding());
            if(wire.empty() || wire.size()>cell.label.size())throw std::invalid_argument("reference.clip_timing");
            cell.marker=1;
            std::copy(wire.begin(),wire.end(),cell.label.begin());
        }
    }
    if(p.drawings_.empty())throw std::invalid_argument("reference.unsupported");
    p.sheet_.emplace(std::move(score));
    if(options.history_depth)p.sheet_->set_history_limit(*options.history_depth);
    const auto& current=p.sheet_->data().general;
    if(auto id=p.resolve(ScoreBank::Derived,current.current_layer,current.current_frame))
        p.activate(*id);
    return p;
}
Project Project::create_cut(const CutSpec& spec, OpenOptions options) {
    cut_io::component(spec.name);
    if (spec.drawings < 1 || spec.hold < 1 || std::int64_t(spec.drawings - 1) * spec.hold >= spec.frames ||
        !std::isfinite(spec.dpi) || spec.dpi <= 0 || spec.width < 1 || spec.height < 1)
        throw std::invalid_argument("Check paper size and fit all drawing starts inside the cut");
    ScoreGeneral g;
    g.layer_count = spec.tracks;
    g.frame_count = spec.frames;
    g.fps = spec.fps;
    g.frame_display = 8;
    g.guide_line = 6;
    g.page = 144;
    g.settings.resize(6);
    g.visibility.resize(7);
    g.scene = score_part(spec.scene);
    g.cut = score_part(spec.cut);
    auto score = ScoreDocument::create(g).data();
    auto& cells = (spec.bank == ScoreBank::Primary ? score.primary_layers : score.derived_layers).front().cells;
    Project out;
    out.cut_name_ = spec.name;
    out.options_ = options;
    for (int i = 0; i < spec.drawings; ++i) {
        auto data = make_document(spec.width, spec.height, 32, spec.dpi);
        if (spec.vector) {
            data.dga = true;
            data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
        }
        auto number = std::to_string(i + 1);
        out.append(std::move(data), {}, "A" + number + (spec.vector ? ".dga" : ".cel"));
        auto& item = out.drawings_.back();
        item.track = "A";
        item.number = number;
        item.bank = spec.bank;
        item.position = i + 1;
        auto& cell = cells.at(std::size_t(i) * spec.hold);
        cell.marker = 1;
        std::copy(number.begin(), number.end(), cell.label.begin());
    }
    out.sheet_.emplace(std::move(score));
    if (options.history_depth)
        out.sheet_->set_history_limit(*options.history_depth);
    return out;
}
DrawingId
Project::add_drawing(ScoreBank bank, std::size_t track, std::size_t frame, std::string number, bool vector) {
    if (!sheet_ || !active_)
        throw std::logic_error("A cut with a paper size is required");
    sheet_->require_unlocked(bank,track);
    const auto& layer = layers(sheet_->data(), bank).at(track);
    const auto track_name = decode_native_preference_text(layer.name, encoding());
    cut_io::component(track_name);
    cut_io::component(number);
    if (frame >= layer.cells.size() || number.starts_with("SYMBOL_") ||
        encode_native_preference_text(number, encoding()).size() > 8)
        throw std::invalid_argument("Invalid frame or SXF drawing number");
    std::int32_t last = 0;
    auto filename = track_name + number + (vector ? ".dga" : ".cel");
    for (const auto& d : drawings_) {
        if (d.pinned || (d.bank && d.bank != bank) || ascii_lower(d.track) != ascii_lower(track_name))
            continue;
        if (ascii_lower(d.name) == ascii_lower(filename) || d.number == number)
            throw std::invalid_argument("Drawing number already registered on this track");
        last = std::max(last, d.position);
    }
    if (last == INT32_MAX)
        throw std::overflow_error("CF06 drawing position overflow");
    const auto& base = active().document->data.base;
    auto data = make_document(base.width(), base.height(), 32, base.dpi);
    data.base = base;
    if (vector) {
        data.dga = true;
        data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    }
    const auto old = active_;
    append(std::move(data), {}, std::move(filename));
    try {
        auto& item = drawings_.back();
        item.track = track_name;
        item.number = number;
        item.bank = bank;
        item.position = last + 1;
        item.pending_registration = true;
        set_exposure(*sheet_, bank, track, frame, {Mark::Drawing, number}, encoding());
    } catch (...) {
        drawings_.pop_back();
        active_ = old;
        throw;
    }
    const auto id = drawings_.back().id;
    clear_mapping(bank, track, frame);
    seek(bank, track, frame);
    return id;
}
std::vector<MissingExposure> Project::missing_in(DrawingRange area) const {
    if (!sheet_)
        throw std::logic_error("No timing sheet");
    auto& rows = layers(sheet_->data(), area.bank);
    const auto size = std::size_t(sheet_->data().general.frame_count);
    if (!area.tracks || !area.frames || area.track >= rows.size() || area.tracks > rows.size() - area.track ||
        area.frame >= size || area.frames > size - area.frame)
        throw std::out_of_range("Invalid drawing range");
    std::vector<MissingExposure> missing;
    for (std::size_t t = area.track; t < area.track + area.tracks; ++t) {
        auto& row = rows[t];
        auto name = decode_native_preference_text(row.name, encoding());
        std::map<std::string, std::size_t> seen;
        for (std::size_t f = area.frame; f < area.frame + area.frames; ++f) {
            if (f != area.frame && !(row.cells[f].marker & 1))
                continue;
            if (auto label = held_label(sheet_->data(), area.bank, t, f, encoding())) {
                if (resolve(area.bank, t, f))
                    continue;
                auto [it, newly] = seen.emplace(*label, missing.size());
                if (newly)
                    missing.push_back({{area.bank, t, f}, name, *label});
                ++missing.at(it->second).occurrences;
            }
        }
    }
    return missing;
}
std::future<NewDrawings> Project::prepare_drawings(DrawingRange area, const CutSpec& spec) const {
    auto targets = missing_in(area);
    std::map<std::string, std::int32_t> last;
    std::set<std::pair<std::string, std::string>> files, labels;
    for (auto& d : drawings_) {
        if (d.pinned || (d.bank && d.bank != area.bank))
            continue;
        auto key = ascii_lower(d.track);
        last[key] = std::max(last[key], d.position);
        files.emplace(key, ascii_lower(d.name));
        labels.emplace(key, d.number);
    }
    std::optional<BaseInfo> base;
    if (active_id())
        base = active().document->data.base;
    NewDrawings batch{sheet_->content_revision(), mapping_generation_, drawings_.size(), {}};
    return std::async(
        std::launch::async,
        [targets = std::move(targets),
         last = std::move(last),
         files = std::move(files),
         labels = std::move(labels),
         batch = std::move(batch),
         base = std::move(base),
         options = options_,
         spec]() mutable {
            Project out;
            out.options_ = options;
            out.drawings_.reserve(targets.size());
            if (!base)
                base = make_document(spec.width, spec.height, 32, spec.dpi).base;
            const auto& paper = *base;
            for (const auto& m : targets) {
                cut_io::component(m.track_name);
                cut_io::component(m.label);
                auto key = ascii_lower(m.track_name);
                auto file = m.track_name + m.label + (spec.vector ? ".dga" : ".cel");
                if (!files.emplace(key, ascii_lower(file)).second || !labels.emplace(key, m.label).second)
                    throw std::invalid_argument("Ambiguous drawing name. Confirm the number manually.");
                auto& position = last[key];
                if (position == INT32_MAX)
                    throw std::overflow_error("CF06 position overflow");
                DocumentData data;
                if (spec.vector) {
                    data.dga = true;
                    data.base = paper;
                    data.layers = {make_stylos_vector_drawing_layer(paper, default_application_preferences())};
                } else {
                    data = make_document(paper.width(), paper.height(), 32, paper.dpi);
                    data.base = paper;
                }
                out.append(std::move(data), {}, std::move(file));
                auto& item = out.drawings_.back();
                item.track = m.track_name;
                item.number = m.label;
                item.bank = m.first.bank;
                item.position = ++position;
                item.pending_registration = true;
            }
            batch.drawings = std::move(out.drawings_);
            return std::move(batch);
        });
}
std::size_t Project::attach_drawings(NewDrawings next) {
    if (!sheet_ || next.revision != sheet_->content_revision() || next.mappings != mapping_generation_ ||
        next.before != drawings_.size())
        throw std::logic_error("Drawing list or exposures changed during creation");
    if (next.drawings.empty())
        return 0;
    const auto size = next.drawings.size();
    if (size > drawings_.max_size() - drawings_.size())
        throw std::length_error("Drawing count overflow");
    drawings_.reserve(drawings_.size() + size);
    if (drawings_.empty()) {
        // Starting from timing alone creates a new working project on first
        // save. Leave the imported sheet at its original location.
        active_ = next.drawings.front().id;
        if (!sheet_->sound_binding() && sheet_->data().sound_reference.empty()) {
            root_.clear();
            sheet_path_.clear();
            original_sheet_.clear();
            catalogs_.clear();
            working_cut_ = false;
        }
    }
    for (auto& d : next.drawings)
        drawings_.emplace_back(std::move(d));
    return size;
}
fs::path Project::native_directory(const Drawing& item) const {
    if (!item.bank)
        return cut_io::component(item.track);
    return cut_io::folder(*item.bank, item.track);
}
fs::path Project::drawing_destination(DrawingId id) const {
    const auto& d = drawing(id);
    if (!d.document->path.empty())
        return d.document->path;
    if (!working_cut_ || root_.empty() || d.reference_only)
        return {};
    auto dir = root_;
    for (const auto& part : native_directory(d)) {
        dir /= part;
        if (fs::is_symlink(dir))
            throw std::runtime_error("Save to a local drawing folder");
        if (!fs::create_directory(dir) && !fs::is_directory(dir))
            throw std::runtime_error("Cannot create drawing folder");
    }
    return dir / cut_io::component(d.name);
}
std::pair<Bytes, std::size_t>
cut_io::append_records(const Bytes& original, const CelFolderIndex& fresh, NativePreferenceEncoding enc) {
    auto raw = original.empty() ? CelFolderMetadata{} : decode_cel_folder_metadata(original);
    auto additions = decode_cel_folder_metadata(save_native_cel_folder_index(fresh, {}, enc));
    const auto index = raw.records.size();
    for (auto& rec : additions.records)
        raw.records.push_back(std::move(rec));
    return {encode_cel_folder_metadata(raw), index};
}
void Project::save_registrations() {
    if (!working_cut_)
        return;
    std::map<fs::path, std::vector<Drawing*>> pending;
    for (auto& d : drawings_) {
        if (!d.pending_registration || d.pinned || d.registration || d.document->path.empty() || d.reference_only)
            continue;
        auto dir = root_ / native_directory(d);
        if (dir == d.document->path.parent_path())
            pending[dir].push_back(&d);
    }
    for (auto& [dir, items] : pending) {
        auto& original = catalogs_[dir];
        CelFolderIndex fresh;
        for (auto d : items)
            fresh.entries.push_back(cut_io::registered(d->name, d->number, d->position, encoding()));
        auto [data, index] = cut_io::append_records(original, fresh, encoding());
        const auto file = cut_io::catalog_file(dir);
        if (package_ && package_->contains(file))
            package_->put(file, data);
        else
            storage_detail::write_matching(file, data, original.empty() ? nullptr : &original);
        original.swap(data);
        for (auto d : items) {
            d->registration = index++;
            d->pending_registration = false;
        }
    }
}
std::vector<ExposureBinding> Project::saved_bindings(const std::map<DrawingId, fs::path>& paths,
                                                       bool selected_only) const {
    std::vector<ExposureBinding> result;
    for (auto& [b, id] : mappings_) {
        if(!id) {
            result.push_back({b.bank==ScoreBank::Primary,b.track,b.name,b.label,{},true});
            continue;
        }
        auto it = paths.find(*id);
        if (selected_only && it == paths.end()) continue;
        if (it == paths.end() || it->second.empty() || it->second.is_absolute() || *it->second.begin() == "..")
            throw std::logic_error("Mapped drawing is outside this cut");
        result.push_back({b.bank == ScoreBank::Primary, b.track, b.name, b.label, portable(it->second)});
    }
    return result;
}
void Project::restore_mappings() {
    if (!sheet_ || metadata_.bindings().empty())
        return;
    std::map<std::string, DrawingId> files;
    for (const auto& d : drawings_)
        if (!d.pinned)
            files.emplace(portable(d.document->path.lexically_relative(root_)), d.id);
    for (auto& b : metadata_.bindings()) {
        auto item = files.find(b.relative_file);
        if (!b.unlinked && item == files.end())
            continue;
        const auto bank = b.primary ? ScoreBank::Primary : ScoreBank::Derived;
        const auto& rows = layers(sheet_->data(), bank);
        if (b.track < rows.size() && decode_native_preference_text(rows[b.track].name, encoding()) == b.name)
            mappings_[Binding{bank, b.track, b.name, b.label}] =
                b.unlinked ? std::nullopt : std::optional{item->second};
    }
}
void Project::save_mappings() {
    if (saved_mappings_ == mapping_generation_ && !light_modified()) return;
    if (package_) throw std::logic_error("Save the packaged project to update its metadata");
    if (sheet_path_.empty() && saved_mappings_!=mapping_generation_)
        throw std::logic_error("Save the timing sheet before saving mappings");
    auto path=metadata_.path();
    if (!sheet_path_.empty()) { path=sheet_path_; path+=".retas.msgpack"; }
    if (path.empty()) return;
    const auto files=light_paths();
    const auto view=capture_light(files);
    metadata_.write(path,metadata_.color(),saved_bindings(files),&view);
    stored_light_=view.version;
    saved_mappings_=mapping_generation_;
}
} // namespace retas::studio
