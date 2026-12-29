#include "cut_io.hpp"
#include "labels.hpp"
#include "package.hpp"
#include "publish_directory.hpp"
#include "track_folders.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/brush/archive.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using Blob = std::shared_ptr<const Bytes>;
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("timing.fileConflict");
}
fs::path member(const fs::path& root, const fs::path& file) {
    auto path = file.lexically_relative(root);
    require(!path.empty() && !path.has_root_path() && *path.begin() != ".." && path != "." &&
            path.lexically_normal() == path);
    return path;
}
void check_member(const fs::path& root, const fs::path& relative, const Blob& expected) {
    auto file = root;
    for (const auto& dir : relative.parent_path()) {
        file /= dir;
        const auto type = fs::symlink_status(file);
        require(!fs::exists(type) || fs::is_directory(type));
    }
    file /= relative.filename();
    auto mode = fs::symlink_status(file);
    if (!expected)
        require(!fs::exists(mode));
    else
        require(fs::is_regular_file(mode) && fs::file_size(file) == expected->size() && read_file(file) == *expected);
}
struct Patch {
    fs::path location;
    Blob before, after;
};
struct Transaction {
    fs::path root;
    const track_folders::Moves& folders;
    std::vector<Patch> changes;
    std::set<fs::path> paths;
    fs::path original(const fs::path& file) const {
        return root / track_folders::original(member(root, file), folders);
    }
    fs::path catalog(const fs::path& folder) const {
        const auto old = original(folder / "cfinfo.cf6").parent_path();
        return folder / (fs::exists(old) ? cut_io::catalog_file(old).filename() : fs::path("cfinfo.cf6"));
    }
    void put(fs::path file, Blob before, Blob after) {
        auto relative = member(root, file);
        require(paths.insert(relative).second);
        changes.push_back({relative, std::move(before), std::move(after)});
    }
    void commit(const std::shared_ptr<StarPackage>& package, cut_io::DirectoryStage& staging, bool replace_current) {
        const auto prepared = staging.root();
        for (const auto& [name, old] : folders) {
            const auto parent = fs::symlink_status(root / name.parent_path());
            require(!fs::exists(parent) || fs::is_directory(parent));
            if (!old.empty())
                require(old.parent_path() == name.parent_path() && fs::is_directory(fs::symlink_status(root / old)));
            const auto dest = fs::symlink_status(root / name);
            require(!fs::exists(dest) ||
                    (!old.empty() && fs::is_directory(dest) && fs::equivalent(root / old, root / name)));
        }
        for (auto& patch : changes)
            check_member(root, track_folders::original(patch.location, folders), patch.before);
        if (package) {
            std::vector<fs::path> removed;
            // Carry unedited cels, sidecars and unknown members together. The
            // package writer exchanges the archive and its private tree once.
            for (const auto& [name, old] : folders) {
                fs::create_directories(prepared / name);
                if (old.empty())
                    continue;
                removed.push_back(old);
                for (const auto& file : fs::recursive_directory_iterator(root / old)) {
                    require(!file.is_symlink() && (file.is_directory() || file.is_regular_file()));
                    auto dst = name / file.path().lexically_relative(root / old);
                    if (file.is_directory())
                        fs::create_directories(prepared / dst);
                    else if (!paths.contains(dst))
                        fs::copy_file(file.path(), prepared / dst);
                }
            }
            for (const auto& op : changes) {
                if (!op.after) {
                    if (op.before)
                        removed.push_back(op.location);
                    continue;
                }
                auto file = prepared / op.location;
                fs::create_directories(file.parent_path());
                storage_detail::write_new_checked(file, *op.after, {});
            }
            package->publish(prepared, removed, replace_current);
            return;
        }
        // Every new film and index is ready before retiring any original.
        // On a failed write restore only files that still match our write.
        std::vector<const Patch*> applied;
        applied.reserve(changes.size());
        std::vector<const track_folders::Moves::value_type*> moved;
        moved.reserve(folders.size());
        // Use an intermediate sibling for case-only renames on a
        // case-insensitive volume. Never replace a different directory.
        auto move_folder = [&](const fs::path& from, const fs::path& to) {
            if (!fs::exists(root / to)) {
                cut_io::move_new(root / from, root / to);
                return;
            }
            require(fs::equivalent(root / from, root / to));
            const auto temp = prepared / "track-rename";
            cut_io::move_new(root / from, temp);
            try {
                cut_io::move_new(temp, root / to);
            } catch (...) {
                try {
                    cut_io::move_new(temp, root / from);
                } catch (...) {
                    staging.retain();
                    throw fs::filesystem_error("timing.incomplete", prepared,
                                               std::make_error_code(std::errc::io_error));
                }
                throw;
            }
        };
        try {
            for (const auto& folder : folders) {
                const auto& [name, old] = folder;
                if (old.empty()) {
                    fs::create_directories(root / name.parent_path());
                    require(fs::create_directory(root / name));
                } else
                    move_folder(old, name);
                moved.push_back(&folder);
            }
            for (const auto& op : changes)
                if (op.after) {
                    auto file = root / op.location;
                    fs::create_directories(file.parent_path());
                    storage_detail::write_matching(file, *op.after, op.before.get());
                    applied.push_back(&op);
                }
            for (const auto& op : changes)
                if (op.before && !op.after) {
                    auto file = root / op.location, saved = prepared / op.location;
                    fs::create_directories(saved.parent_path());
                    check_member(root, op.location, op.before);
                    fs::rename(file, saved);
                    applied.push_back(&op);
                    check_member(prepared, op.location, op.before);
                }
        } catch (...) {
            bool failed = false;
            for (auto it = applied.rbegin(); it != applied.rend(); ++it)
                try {
                    auto& op = **it;
                    auto file = root / op.location;
                    check_member(root, op.location, op.after);
                    if (!op.after) {
                        auto bytes = read_file(prepared / op.location);
                        storage_detail::write_new_checked(file, bytes, {});
                    } else if (op.before)
                        storage_detail::write_matching(file, *op.before, op.after.get());
                    else
                        fs::remove(file);
                } catch (const std::exception&) {
                    failed = true;
                }
            for (auto it = moved.rbegin(); it != moved.rend(); ++it) {
                const auto& [name, old] = **it;
                try {
                    if (old.empty())
                        require(fs::remove(root / name));
                    else
                        move_folder(name, old);
                } catch (...) {
                    failed = true;
                }
            }
            if (failed) {
                // If a second writer prevents rollback, never clean up a
                // displaced original. Tell the operator where it remains.
                staging.retain();
                throw fs::filesystem_error("timing.incomplete", prepared, std::make_error_code(std::errc::io_error));
            }
            throw;
        }
    }
};
struct Film {
    DrawingKey key;
    fs::path path, target;
    std::optional<std::size_t> old;
    std::optional<NativePreviewOptions> preview;
    std::string label;
    std::int32_t position{};
    Blob original, ink;
    std::optional<DocumentData> data;
    bool reference{}, retired{}, change{};
    std::shared_ptr<const PictureEdit> picture;
};
struct Catalog {
    std::set<std::size_t> erase;
    std::vector<const Film*> add;
    std::map<std::size_t, DrawingId> keep;
};
Blob held(Bytes data) {
    return std::make_shared<const Bytes>(std::move(data));
}
void register_films(CutDelivery& out, const std::vector<Film>& films, NativePreferenceEncoding encoding,
                    Transaction& tx) {
    std::map<fs::path, Catalog> folders;
    for (const auto& d : films) {
        if (d.old && !d.path.empty()) {
            auto& catalog = folders[d.path.parent_path()];
            if (d.change || d.retired)
                catalog.erase.insert(*d.old);
            else
                catalog.keep.emplace(*d.old, d.key.id);
        }
        if (d.change && !d.retired)
            folders[d.target.parent_path()].add.push_back(&d);
    }
    for (auto& [folder, edits] : folders) {
        if (edits.erase.empty() && edits.add.empty())
            continue;
        auto file = tx.catalog(folder);
        auto& old = out.catalogs[folder];
        auto prior = old.empty() ? nullptr : held(old);
        auto data = old.empty() ? CelFolderMetadata{} : decode_cel_folder_metadata(old);
        for (auto i : edits.erase)
            require(i < data.records.size());
        std::size_t index = 0;
        for (std::size_t i = 0; i < data.records.size(); ++i)
            if (!edits.erase.contains(i)) {
                if (auto found = edits.keep.find(i); found != edits.keep.end())
                    out.registrations[found->second] = index;
                if (index != i)
                    data.records[index] = std::move(data.records[i]);
                ++index;
            }
        data.records.resize(index);
        for (auto d : edits.add) {
            CelFolderRecord added;
            added.filename = encode_native_preference_text(utf8(d->target.filename()), encoding);
            added.number = encode_native_preference_text(d->label, encoding);
            added.position = d->position;
            out.registrations[d->key.id] = data.records.size();
            data.records.push_back(std::move(added));
        }
        old = encode_cel_folder_metadata(data);
        tx.put(file, prior, held(old));
    }
    for (const auto& [name, prior] : tx.folders) {
        const auto folder = tx.root / name;
        if (!prior.empty() || out.catalogs.contains(folder))
            continue;
        auto& bytes = out.catalogs[folder];
        bytes = encode_cel_folder_metadata({});
        tx.put(folder / "cfinfo.cf6", {}, held(bytes));
    }
}
}  // namespace

void track_folders::publish_clip_and_tasks(CutDelivery& out, std::shared_ptr<const Bytes> prior,
                                           std::shared_ptr<const Bytes> updated, const fs::path& tasks,
                                           const Production& before, const Production& after,
                                           const std::shared_ptr<StarPackage>& package) {
    const auto clip = fs::canonical(out.project_file.parent_path()) / out.project_file.filename();
    const auto root = package ? package->root() : clip.parent_path();
    require(fs::equivalent(clip.parent_path(), tasks.parent_path()) && fs::is_regular_file(fs::symlink_status(tasks)));
    auto bytes = held(read_file(tasks));
    auto saved = Production::read(*bytes).merge_tracks(before, after);
    const Moves folders;
    Transaction tx{root, folders};
    tx.put(clip, std::move(prior), std::move(updated));
    tx.put(clip.parent_path() / tasks.filename(), std::move(bytes), held(saved.original()));
    cut_io::DirectoryStage stage(package ? root.parent_path() : root);
    tx.commit(package, stage, false);
    out.saved_production = std::move(saved);
    out.saved_production_path = tasks;
}

std::future<CutDelivery> Project::publish_relocations(std::optional<bool> minimum, std::optional<ColorProfile> colors,
                                                      bool replace_current) const {
    require(!root_.empty() && (sheet_path_.empty() || sheet_path_.parent_path() == root_) && !metadata_.path_.empty() &&
            metadata_.error().empty() && (replace_current || !requires_package_copy()));
    const bool ats_sheet = published_production_ && production_path_ == sheet_path_;
    const bool create = sheet() && !ats_sheet && ascii_lower(utf8(sheet_path_.extension())) != ".sxf";
    if ((!sheet() && !package_ && !edited_pictures()) || (create && !first_sheet_pending() && !package_))
        throw std::invalid_argument("timing.saveCopy");
    CutDelivery out;
    out.timelines = timeline_revision();
    out.working = true;
    out.update_directory = !package_;
    out.package = package_;
    out.project_file = source_;
    out.directory = root_;
    out.sheet = create ? root_ / cut_io::component(cut_name_ + ".sxf") : sheet_path_;
    out.track_folders = track_folders_;
    for (const auto& [dir, bytes] : catalogs_)
        require(out.catalogs.emplace(track_folders::renamed(root_, dir, track_folders_), bytes).second);
    out.sheet_revision = sheet() ? sheet()->content_revision() : 0;
    out.mapping_generation = mapping_generation_;
    out.light = light_version();
    std::map<DrawingId, fs::path> files;
    std::vector<Film> list;
    std::set<std::string> unique;
    std::map<std::string, std::string> renamed;
    auto capture = [&](const Drawing& d, bool retired) {
        auto& doc = *d.document;
        const auto path = track_folders::renamed(root_, doc.path, track_folders_);
        auto dest = path;
        const bool relocated = d.relocating || path.empty();
        if (relocated && !retired)
            dest = root_ / native_directory(d) / cut_io::artwork_name(d.name);
        if (!retired) {
            auto relative = member(root_, dest);
            require(unique.insert(ascii_lower(utf8(relative))).second);
            files.emplace(d.id, relative);
            if (path != doc.path) {
                out.relocated.emplace(d.id, dest);
                renamed.emplace(cut_io::picture_member(member(root_, doc.path)), cut_io::picture_member(relative));
            }
        }
        auto old = d.source_image ? d.source_image : doc.data.original;
        Film item{{d.id, doc.state_generation()},
                  path,
                  dest,
                  d.registration,
                  d.saved_preview,
                  d.number,
                  d.position,
                  std::move(old),
                  d.ink_source,
                  {},
                  d.reference_only || bool(d.picture),
                  retired,
                  relocated,
                  d.picture};
        if (item.picture && !item.picture->file.empty()) {
            const auto target = track_folders::renamed(root_, item.picture->file, track_folders_);
            if (target != item.picture->file) {
                renamed.emplace(cut_io::picture_member(member(root_, item.picture->file)),
                                cut_io::picture_member(member(root_, target)));
                auto copy = std::make_shared<PictureEdit>(*item.picture);
                copy->file = target;
                item.picture = std::move(copy);
            }
        }
        // Without an index, loose images would cease to be films as soon as
        // the first SXF exists. Never register the timing scans as cels.
        if (create && !retired && item.reference && !d.root_picture() && !d.registration && !d.bank &&
            !cut_io::reference_bank(path.parent_path()) &&
            std::ranges::find(sheet_images_, path, &SheetImage::file) == sheet_images_.end())
            item.change = true;
        if (!retired && (relocated || doc.modified() || d.pending_registration)) {
            if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_floating_transform() ||
                doc.has_text_preview() || doc.has_vanishing_point_move())
                throw std::logic_error("session.finish_tool");
            if (d.ink_mismatch)
                throw std::invalid_argument("brush.stale");
            if (!item.reference || (d.picture && doc.modified()))
                item.data = doc.data;
            else
                require(bool(item.original));
            if (relocated)
                out.relocated.emplace(d.id, dest);
            else if (!d.registration && d.pending_registration)
                item.change = true;
        }
        if (retired)
            out.withdrawn.insert(d.id);
        list.push_back(std::move(item));
    };
    for (auto& d : drawings_)
        if (!d.pinned)
            capture(d, false);
    for (auto& [_, d] : withdrawn_)
        capture(d, true);
    out.drawing_count = files.size();
    auto prior_metadata = create || metadata_.original_.empty()
                              ? Blob{}
                              : held(Bytes(metadata_.original_.begin(), metadata_.original_.end()));
    return std::async(
        std::launch::async,
        [out = std::move(out), films = std::move(list), meta = timed_metadata(), minimum, light = capture_light(files),
         create, expected = create ? Blob{} : held(original_sheet_), prior_metadata, bindings = saved_bindings(files),
         timelines = timeline_archive(), settings = colors.value_or(metadata_.color()),
         snapshot = sheet() ? std::optional{sheet()->data()} : std::nullopt, enc = encoding(), ats = production_,
         media = media_, renamed = std::move(renamed), published = published_production_, ats_path = production_path_,
         ats_sheet, replace_current]() mutable {
            if (ats && snapshot)
                ats->check_native_write(*snapshot, enc);
            if (!renamed.empty())
                meta.remap_files(renamed, {}, {});
            Transaction tx{out.directory, out.track_folders};
            if (published) {
                require(ats && snapshot && !ats_path.empty());
                const auto relative = member(out.directory, ats_path);
                require(fs::is_regular_file(fs::symlink_status(ats_path)));
                auto bytes = held(read_file(ats_path));
                auto saved = Production::read(*bytes).merge_tracks(*published, *ats);
                if (!saved.fits(*snapshot, enc))
                    throw std::invalid_argument("work.conflict");
                if (ats_sheet) {
                    // An ATS-only project has no SXF to carry other timing
                    // edits. Do not acknowledge a save that would lose them.
                    auto native = ats->make_sheet(enc);
                    auto check = *snapshot;
                    check.general.current_layer = native.data().general.current_layer;
                    check.general.current_frame = native.data().general.current_frame;
                    if (check != native.data())
                        throw std::invalid_argument("timing.saveCopy");
                    out.sheet_bytes = saved.original();
                }
                tx.put(out.directory / relative, std::move(bytes), held(saved.original()));
                out.saved_production = std::move(saved);
                out.saved_production_path = ats_path;
            }
            cut_io::DirectoryStage stage(out.directory.parent_path());
            cut_io::DirectoryStage scratch(out.directory.parent_path());
            // Two consecutive moves can reuse a just-vacated filename. Pair
            // its former bytes with the final bytes so publication checks and
            // replaces it once, regardless of which drawing was visited first.
            std::map<fs::path, Blob> retiring;
            for (const auto& item : films)
                if (!item.path.empty() && (item.retired || item.path != item.target)) {
                    require(bool(item.original));
                    require(retiring.emplace(item.path, item.original).second);
                    require(retiring.emplace(brush::ink_path(item.path), item.ink).second);
                }
            auto place = [&](const fs::path& file, Blob baseline, Blob bytes, bool moving) {
                if (moving) {
                    auto old = retiring.extract(file);
                    baseline = old.empty() ? nullptr : std::move(old.mapped());
                }
                tx.put(file, std::move(baseline), std::move(bytes));
            };
            for (auto& item : films) {
                if (item.retired)
                    continue;
                const bool moving = item.target != item.path;
                if (item.reference) {
                    if (item.picture && (item.data || moving)) {
                        // Preserve the scan and its CF06 record. Publish the
                        // native CLIP and its relative link in one transaction.
                        const auto source = member(out.directory, item.path);
                        check_member(out.directory, track_folders::original(source, out.track_folders), item.original);
                        auto working = item.picture;
                        if (item.data) {
                            working = cut_io::picture_snapshot(*working, std::move(*item.data), enc, settings);
                            tx.put(working->file, item.picture->bytes, working->bytes);
                            auto& saved = out.saved.emplace_back();
                            saved.key = item.key;
                            saved.path = item.target;
                            saved.picture = working;
                        }
                        if (working->bytes && working->file != item.target) {
                            meta.picture_edits_.erase(cut_io::picture_member(source));
                            meta.picture_edits_[cut_io::picture_member(member(out.directory, item.target))] =
                                cut_io::picture_member(member(out.directory, working->file));
                        }
                    }
                    if (moving)
                        place(item.target, {}, item.original, true);
                    continue;
                }
                if (!item.data)
                    continue;
                auto saved =
                    cut_io::native_snapshot(item.key, std::move(*item.data), item.target, item.preview, minimum);
                place(item.target, item.original, saved.baseline->original, moving);
                if (item.ink || saved.ink || moving)
                    place(brush::ink_path(item.target), item.ink, saved.ink, moving);
                out.saved.push_back(std::move(saved));
            }
            for (auto& [file, prior] : retiring)
                tx.put(file, std::move(prior), {});
            register_films(out, films, enc, tx);
            auto meta_path = meta.path();
            if (create) {
                meta_path = out.sheet;
                meta_path += ".retas.msgpack";
            }
            const auto staged_meta = scratch.root() / meta_path.filename();
            meta.timelines_ = std::move(timelines);
            meta.write(staged_meta, settings, std::move(bindings), &light);
            tx.put(meta_path, prior_metadata, held(read_file(staged_meta)));
            if (snapshot && !ats_sheet) {
                out.sheet_bytes = encode_score(*snapshot);
                tx.put(out.sheet, expected, held(out.sheet_bytes));
            }
            if (media.modified()) {
                if (out.package) {
                    out.media = media.stage(stage.root(), out.sheet, true);
                    for (const auto& path : out.media.removed) {
                        auto file = out.directory / path;
                        if (fs::is_regular_file(fs::symlink_status(file)))
                            tx.put(file, held(read_file(file)), {});
                    }
                } else
                    out.media = media.save(out.sheet);
            }
            tx.commit(out.package, stage, replace_current);
            meta.path_ = meta_path;
            out.metadata = std::move(meta);
            return std::move(out);
        });
}
}  // namespace retas::studio
