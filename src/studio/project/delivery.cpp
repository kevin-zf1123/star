#include "retas/brush/archive.hpp"
#include "package.hpp"
#include "cut_io.hpp"
#include "plugin_objects.hpp"
#include "files.hpp"
#include "labels.hpp"
#include "retas/cut_folder_root.hpp"
#include "../../io/project/cut_folder_export_storage.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <set>
#include "publish_directory.hpp"
#include "track_folders.hpp"

namespace retas::studio {
namespace {
struct Entry {
    DrawingKey key;
    fs::path relative;
    std::string number;
    std::optional<std::size_t> ordinal;
    std::int32_t position{};
    std::optional<NativePreviewOptions> preview;
    std::shared_ptr<const Bytes> original;
    std::shared_ptr<const Bytes> ink;
    bool register_entry{};
    std::optional<DocumentData> data;
    std::shared_ptr<const PictureEdit> picture;
    fs::path working;
};
Bytes score_id(const ScoreNumber& n) {
    const auto value = unsigned(n[0]) << 24 | unsigned(n[1]) << 16 | unsigned(n[2]) << 8 | n[3];
    if (!value)
        return {};
    auto text = ascii(std::to_string(value));
    for (unsigned i = 4; i < 7 && n[i] >= 'A' && n[i] <= 'Z'; ++i)
        text.push_back(n[i]);
    return text;
}
}  // namespace
Bytes cut_io::new_root(const BaseInfo& base, const ScoreGeneral& general, NativePreferenceEncoding enc,
                       std::uint16_t kind) {
    // File resource names follow the native project directory vocabulary.
    std::array<Bytes, 9> labels{};
    constexpr std::string_view names[]{"Layout", "Key Animation", "Inbetween", "Background", "Color",
                                       "Camera", "Sound",         "Reference", "Other"};
    for (std::size_t i = 0; i < labels.size(); ++i)
        labels[i] = ascii(names[i]);
    auto archive = make_mn6_archive(kind, labels);
    auto& info = archive.info;
    info.text_1c = score_id(general.scene);
    info.text_28 = score_id(general.cut);
    info.field_38 = general.frame_count;
    auto& paper = info.base;
    const auto bits = [](double v) { return std::bit_cast<std::uint64_t>(v); };
    paper.flags = base.flags;
    paper.frame_mode = base.frame_mode;
    paper.scale_bits = bits(base.scale);
    paper.dpi_bits = bits(base.dpi);
    paper.dialog_dpi_bits = bits(base.dialog_dpi);
    for (std::size_t i = 0; i < base.lengths.size(); ++i) {
        auto& x = base.lengths[i];
        paper.lengths[i] = {bits(x.value), std::uint32_t(x.unit), bits(x.reference)};
    }
    return cut_folder_detail::encode_runtime_mn6(archive, {}, enc, {});
}
namespace {
void put(const fs::path& file, const Bytes& data) {
    storage_detail::write_new_checked(file, data, {});
}
}  // namespace
bool Project::requires_package_copy() const {
    return package_ && package_->detached();
}
std::vector<fs::path> Project::export_paths(const FilmSelection* selected) const {
    std::vector<fs::path> result;
    for (const auto& d : drawings_)
        if (!d.pinned && (!selected || selected->contains({d.bank, d.track})))
            result.push_back(native_directory(d) / cut_io::artwork_name(d.name));
    return result;
}
std::future<CutDelivery> Project::replace_container(ScoreBank bank, std::optional<bool> minimum,
                                                    std::optional<ColorProfile> colors) const {
    if (spider_file() && !sheet())
        return publish_spider(source_, true, std::move(colors), false, true);
    if (clip_file())
        return publish_clip(source_, bank, true, std::move(colors), false, true);
    if (!package_ || source_ != package_->path())
        throw std::invalid_argument("save.invalidTarget");
    return write_cut(source_, bank, true, minimum, std::move(colors), nullptr, {}, true);
}
std::future<CutDelivery> Project::publish_cut(const fs::path& output, ScoreBank bank, bool working,
                                              std::optional<bool> minimum, std::optional<ColorProfile> colors,
                                              std::span<const fs::path> names) const {
    return write_cut(output, bank, working, minimum, std::move(colors), nullptr, names);
}
std::future<CutDelivery> Project::export_tracks(const fs::path& output, ScoreBank bank, const FilmSelection& selected,
                                                std::optional<bool> minimum, std::optional<ColorProfile> colors,
                                                std::span<const fs::path> names) const {
    if (selected.empty())
        throw std::invalid_argument("cut.select_one");
    return write_cut(output, bank, false, minimum, std::move(colors), &selected, names);
}
std::future<CutDelivery> Project::write_cut(const fs::path& output, ScoreBank bank, bool working,
                                            std::optional<bool> minimum, std::optional<ColorProfile> colors,
                                            const FilmSelection* selected, std::span<const fs::path> names,
                                            bool replace_current) const {
    if (working)
        check_flattened_target(drawings_);
    if (working && !names.empty())
        throw std::invalid_argument("files.invalid_name");
    const bool packed = cut_io::project_archive(output);
    const auto address = fs::canonical(fs::absolute(output).parent_path()) / cut_io::component(utf8(output.filename()));
    // An imported scan package has a real source before it has an SXF.
    // Write the first electronic sheet and its other timelines together.
    if (working && address == source_ &&
        (edited_pictures() || first_sheet_pending() ||
         (package_ && (!sheet() || ascii_lower(utf8(sheet_path_.extension())) != ".sxf"))))
        return publish_relocations(minimum, std::move(colors), replace_current);
    if (!sheet())
        throw std::logic_error("A timing sheet is required");
    if (working && (pending_relocations() || ((timeline_count() > 1 || changed_timeline_settings()) && !package_)) &&
        !root_.empty() && !sheet_path_.empty() &&
        (address == source_ || address == root_ || fs::equivalent(address, source_)))
        return publish_relocations(minimum, std::move(colors), replace_current);
    const bool updating = working && package_ && address == source_;
    if (working && !updating &&
        (!root_.empty() || !sheet_path_.empty() || sheet()->sound_binding() ||
         !sheet()->data().sound_reference.empty()))
        throw std::logic_error("This project already has a source. Export a separate cut.");
    if (!updating && fs::symlink_status(address).type() != fs::file_type::not_found)
        throw std::invalid_argument("This cut already exists. Choose a different name.");
    if (updating && requires_package_copy() && !replace_current)
        throw std::invalid_argument("star.changed");
    const auto name = updating ? cut_name_ : utf8(packed ? output.stem() : output.filename());
    cut_io::component(name);
    if (updating && !metadata_.error().empty())
        throw std::logic_error("Unreadable color metadata. Save a separate copy.");
    auto package = updating ? package_ : packed ? StarPackage::create(address) : nullptr;
    const auto dest = package ? package->root() : address;
    std::map<DrawingId, fs::path> files;
    std::vector<Entry> entries;
    std::set<std::string> unique;
    auto paper = empty_canvas_;
    FilmSelection unmatched;
    if (selected)
        unmatched = *selected;
    for (const auto& d : drawings_) {
        if (d.pinned || (d.root_picture() && !updating))
            continue;
        if (selected) {
            const FilmTrack track{d.bank, d.track};
            if (!selected->contains(track))
                continue;
            unmatched.erase(track);
        }
        const auto& doc = *d.document;
        if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_floating_transform() ||
            doc.has_text_preview() || doc.has_vanishing_point_move())
            throw std::logic_error("Finish the active tool before publishing a cut");
        if (!paper || (!d.reference_only && d.id == active_))
            paper = doc.data.base;
        auto path = updating && package->contains(doc.path) ? doc.path.lexically_relative(root_)
                                                            : native_directory(d) / cut_io::artwork_name(d.name);
        if (!names.empty()) {
            if (entries.size() >= names.size())
                throw std::invalid_argument("files.changed");
            const auto& chosen = names[entries.size()];
            if (chosen.parent_path() != path.parent_path() || chosen.extension() != path.extension() ||
                cut_io::artwork_name(utf8(chosen.filename())) != chosen.filename() ||
                ProjectFiles::protected_name(chosen.filename()))
                throw std::invalid_argument("files.invalid_name");
            path = chosen;
        }
        if (updating && d.ink_mismatch && doc.modified())
            throw std::runtime_error("brush.stale");
        if (!unique.insert(ascii_lower(utf8(path))).second)
            throw std::invalid_argument("Two drawings have the same destination filename");
        files.emplace(d.id, path);
        Entry entry{key(d.id), path, d.number, d.registration, d.position, d.saved_preview};
        entry.register_entry = !updating || d.pending_registration || !package->contains(doc.path);
        entry.ink = d.ink_source;
        if (d.reference_only || d.picture) {
            if (d.picture && !updating && (d.picture->bytes || doc.modified())) {
                entry.picture = d.picture;
                entry.working = path;
                entry.working.replace_extension(d.picture->file.extension());
                if (!unique.insert(ascii_lower(utf8(entry.working))).second)
                    throw std::invalid_argument("files.invalid_name");
                if (doc.modified())
                    entry.data = doc.data;
            }
            if (!d.source_image || (working && !updating))
                throw std::invalid_argument("Missing source image");
            entry.original = d.source_image;
        } else if (updating && !doc.modified() && doc.data.original && package->contains(doc.path))
            entry.original = doc.data.original;
        else if (!working && !doc.modified() && doc.data.original && (!minimum || !doc.data.dga))
            entry.original = doc.data.original;
        else
            entry.data = doc.data;
        entries.emplace_back(std::move(entry));
    }
    if (!unmatched.empty())
        throw std::invalid_argument("cut.track_missing");
    if (!names.empty() && names.size() != entries.size())
        throw std::invalid_argument("files.changed");
    // Loose timing pages have no CF06 record. Preserve the source folder
    // on export, without copying images that already travel with a film.
    std::vector<std::pair<fs::path, fs::path>> pages;
    if (!updating) {
        for (const auto& image : sheet_images_) {
            const auto relative = image.file.lexically_relative(root_);
            if (std::ranges::any_of(drawings_, [&](auto& drawing) { return drawing.document->path == image.file; }))
                continue;
            if (relative.empty() || relative.has_root_path() || !unique.insert(ascii_lower(utf8(relative))).second)
                throw std::runtime_error("star.name");
            for (const auto& part : relative)
                cut_io::component(utf8(part));
            pages.emplace_back(image.file, relative);
        }
    }
    if (!paper)
        throw std::logic_error("A cut must contain a drawing");
    auto snapshot = sheet()->data();
    auto sound = sheet()->sound_binding();
    if (!sound && !snapshot.sound_reference.empty())
        throw std::invalid_argument("Cannot relocate an unresolved SXF audio reference");
    const auto* original = sheet()->exchange_source(bank);
    std::optional<XdtsSource> source;
    if (original)
        source = *original;
    CutDelivery result;
    result.timelines = timeline_revision();
    if (updating)
        result.catalogs = catalogs_;
    result.working = working;
    result.package = std::move(package);
    result.project_file = address;
    result.directory = dest;
    result.sheet = updating ? sheet_path_ : dest / path_of(name + ".sxf");
    if (!working && !packed)
        result.xdts = dest / path_of(name + ".xdts");
    result.sheet_revision = sheet()->content_revision();
    result.light = light_version();
    result.mapping_generation = mapping_generation_;
    result.drawing_count = entries.size();
    result.missing_labels = exposure_report().missing.size();
    auto settings = colors.value_or(metadata_.color());
    return std::async(
        std::launch::async,
        [result = std::move(result), updating, media = media_, assignments = production_,
         assignment_path = production_path_, pages = std::move(pages), source_package = package_,
         entries = std::move(entries), snapshot = std::move(snapshot), settings = std::move(settings),
         meta = timed_metadata(), timelines = selected ? std::vector<std::uint8_t>{} : timeline_archive(),
         selected_only = selected != nullptr, light = capture_light(files, selected != nullptr),
         bindings = saved_bindings(files, selected != nullptr), paper = std::move(*paper), native = native_root_,
         source = std::move(source), sound = std::move(sound), enc = encoding(), bank, name, minimum,
         replace_current]() mutable {
            cut_io::DirectoryStage stage(result.directory.parent_path());
            const auto root = stage.root();
            if (assignments && !result.package)
                assignments->check_native_write(snapshot, enc);
            // Retain the source package while the background writer reads its private directory.
            (void)source_package;
            for (const auto& [file, relative] : pages) {
                if (!fs::is_regular_file(fs::symlink_status(file)))
                    throw std::runtime_error("reference.missing");
                fs::create_directories((root / relative).parent_path());
                fs::copy_file(file, root / relative);
            }
            std::map<fs::path, std::vector<const Entry*>> folders;
            if (!updating) {
                for (const auto* dir : {"Key Animation", "Inbetween", "BG", "Layout"})
                    fs::create_directories(root / dir);
                // A partial delivery keeps the entire SXF. Do not synthesize
                // empty CF06 records from the omitted sheet columns.
                if (!selected_only) {
                    for (auto b : {ScoreBank::Primary, ScoreBank::Derived})
                        for (const auto& l : layers(snapshot, b)) {
                            if (l.name.empty())
                                continue;
                            auto dir = cut_io::folder(b, decode_native_preference_text(l.name, enc));
                            folders.try_emplace(dir);
                        }
                }
            }
            for (auto& item : entries)
                if (item.register_entry)
                    folders[item.relative.parent_path()].push_back(&item);
            for (auto& [dir, list] : folders) {
                fs::create_directories(root / dir);
                // Registration order breaks duplicate-number ties. Display order
                // is the independent CF06 position, so preserve both.
                std::stable_sort(list.begin(), list.end(), [](auto a, auto b) {
                    return a->ordinal.value_or(SIZE_MAX) < b->ordinal.value_or(SIZE_MAX);
                });
                CelFolderIndex index;
                for (auto entry : list)
                    index.entries.push_back(
                        cut_io::registered(utf8(entry->relative.filename()), entry->number, entry->position, enc));
                const auto catalog = result.directory / dir;
                auto [bytes, first] = cut_io::append_records(result.catalogs[catalog], index, enc);
                put(root / dir / "cfinfo.cf6", bytes);
                if (result.working) {
                    for (auto entry : list)
                        result.registrations[entry->key.id] = first++;
                    result.catalogs[catalog] = std::move(bytes);
                }
            }
            if (!updating)
                meta.picture_edits_.clear();
            for (auto& entry : entries) {
                if (entry.picture) {
                    if (entry.data)
                        entry.picture = cut_io::picture_snapshot(*entry.picture, std::move(*entry.data), enc, settings);
                    put(root / entry.working, *entry.picture->bytes);
                    meta.picture_edits_[cut_io::picture_member(entry.relative)] = cut_io::picture_member(entry.working);
                }
                if (entry.original) {
                    if (updating && !entry.register_entry)
                        continue;
                    put(root / entry.relative, *entry.original);
                    if (entry.ink)
                        put(brush::ink_path(root / entry.relative), *entry.ink);
                } else {
                    fs::create_directories((root / entry.relative).parent_path());
                    auto saved = cut_io::native_snapshot(entry.key, std::move(*entry.data),
                                                         result.directory / entry.relative, entry.preview, minimum);
                    put(root / entry.relative, *saved.baseline->original);
                    if (updating && entry.ink && !saved.ink)
                        saved.ink = std::make_shared<const Bytes>(brush::encode_ink(*saved.baseline, true));
                    if (saved.ink)
                        put(brush::ink_path(root / entry.relative), *saved.ink);
                    if (result.working)
                        result.saved.push_back(std::move(saved));
                }
            }
            // Imported cuts may name the MN6 and SXF differently.
            // An in-place save keeps the original management file.
            if (!updating || !std::ranges::any_of(fs::directory_iterator(result.directory), [](const auto& f) {
                    return f.is_regular_file() && ascii_lower(utf8(f.path().extension())) == ".mn6";
                })) {
                const auto mn6 = root / path_of(name + ".mn6");
                if (native && decode_mn6_archive(*native).info.kind == 1)
                    put(mn6, *native);
                else
                    put(mn6, cut_io::new_root(paper, snapshot.general, enc));
            }
            if (sound && (!updating || !result.package->contains(sound->path))) {
                auto file = path_of("sound" + utf8(sound->path.extension()));
                if (read_score_sound_metadata(sound->path) != sound->metadata)
                    throw std::runtime_error("SXF audio has changed since opening");
                put(root / file, read_file(sound->path));
                snapshot.sound_reference = score_sound_relative_reference(root / result.sheet.filename(), root / file);
            }
            if (assignments) {
                auto file = result.sheet.filename();
                file.replace_extension(".ats.json");
                if (updating && result.package->contains(assignment_path))
                    file = assignment_path.lexically_relative(result.directory);
                fs::create_directories((root / file).parent_path());
                put(root / file, assignments->original());
                if (result.working && !updating) {
                    result.saved_production = assignments;
                    result.saved_production_path = result.directory / file;
                }
            }
            result.sheet_bytes = encode_score(snapshot);
            put(root / result.sheet.filename(), result.sheet_bytes);
            if (!result.working && !result.package) {
                ScoreDocument sheet(std::move(snapshot));
                auto written = export_xdts(sheet, bank, enc, source ? &*source : nullptr, name);
                put(root / result.xdts.filename(), written);
            }
            auto filename = result.sheet.filename();
            filename += ".retas.msgpack";
            meta.timelines_ = std::move(timelines);
            meta.write(root / filename, settings, std::move(bindings), &light);
            result.media = media.stage(root, result.sheet, updating);
            if (result.package)
                result.package->publish(root, result.media.removed, replace_current);
            else
                stage.commit(result.directory);
            if (result.working)
                result.metadata = ProjectMetadata::read(result.directory / filename);
            return std::move(result);
        });
}
void Project::finish_cut(CutDelivery result) {
    if (result.psd_bytes) {
        if (!result.working || result.saved.size() != 1 || result.project_file != imported_from_ || !psd_bytes_)
            throw std::logic_error("save.invalidTarget");
        auto saved = result.saved.front().key;
        drawing(saved.id).document->accept_saved_snapshot(saved.generation, {}, {});
        psd_bytes_ = std::move(result.psd_bytes);
        return;
    }
    if (result.clip_bytes || result.spider) {
        finish_clip(std::move(result));
        return;
    }
    const bool updating =
        (package_ && result.package == package_) || (result.update_directory && !package_ && result.directory == root_);
    if (!result.working || (!sheet() && !(updating && result.sheet.empty())) ||
        (!updating && (!root_.empty() || !sheet_path_.empty())))
        throw std::logic_error("Only the first working save can be attached");
    for (const auto& d : result.saved)
        (void)drawing(d.key.id);
    accept_timelines(result.timelines, result.sheet);
    package_ = std::move(result.package);
    clip_bytes_.reset();
    spider_.reset();
    clip_layout_.reset();
    clip_copy_required_ = false;
    imported_from_.clear();
    if (!result.update_directory)
        source_ = package_ ? package_->path() : result.directory;
    root_ = std::move(result.directory);
    sheet_path_ = std::move(result.sheet);
    original_sheet_ = std::move(result.sheet_bytes);
    if (result.saved_production) {
        production_ = std::move(result.saved_production);
        production_path_ = std::move(result.saved_production_path);
        published_production_.reset();
        production_notice_.clear();
    }
    if (!sheet_path_.empty())
        cut_name_ = utf8(sheet_path_.stem());
    catalogs_ = std::move(result.catalogs);
    if (!result.update_directory)
        working_cut_ = true;
    if (!result.media.file.empty())
        media_.finish(std::move(result.media));
    metadata_ = std::move(result.metadata);
    stored_light_ = std::move(result.light);
    saved_mappings_ = result.mapping_generation;
    for (auto& d : result.saved)
        finish_save(std::move(d));
    for (auto id : result.withdrawn)
        withdrawn_.erase(id);
    auto rebase = [&](const fs::path& path) { return track_folders::renamed(root_, path, result.track_folders); };
    for (auto& path : image_files_)
        path = rebase(path);
    for (auto& page : sheet_images_)
        page.file = rebase(page.file);
    for (auto& item : drawings_) {
        item.watched_file = rebase(item.watched_file);
        if (item.picture && rebase(item.picture->file) != item.picture->file) {
            auto picture = std::make_shared<PictureEdit>(*item.picture);
            picture->file = rebase(picture->file);
            item.picture = std::move(picture);
        }
        if (auto pos = result.relocated.find(item.id); pos != result.relocated.end()) {
            item.document->path = pos->second;
            item.relocating = false;
            item.pending_registration = false;
        }
        if (auto it = result.registrations.find(item.id); it != result.registrations.end()) {
            item.registration = it->second;
            item.pending_registration = false;
        }
    }
    if (!updating || result.track_folders == track_folders_)
        track_folders_.clear();
}
}  // namespace retas::studio
