#include "../../platform/publish_file.hpp"
#ifdef __ANDROID__
#include <sys/stat.h>
#endif
#include "files.hpp"
#include "cut_io.hpp"
#include "labels.hpp"
#include "package.hpp"
#include "publish_directory.hpp"
#include "../media/image_types.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/brush/archive.hpp"
#include <algorithm>
#include <random>
#include <set>
#include <tuple>

namespace retas::studio {
namespace {
using Change = ProjectFiles::Change;
using Receipt = ProjectFiles::Receipt;
using Conflict = ProjectFiles::Conflict;
void ensure(bool ok, const char* key = "files.changed") {
    if (!ok)
        throw std::runtime_error(key);
}
std::string lower(const fs::path& p) {
    return ascii_lower(utf8(p));
}
fs::path checked_folder(const fs::path& root, const fs::path& relative) {
    ensure(!root.empty() && root.is_absolute() && !relative.has_root_path(), "files.folder_error");
    auto dir = root;
    for (const auto& part : relative) {
        ensure(cut_io::component(utf8(part)) == part, "files.folder_error");
        dir /= part;
        ensure(fs::is_directory(fs::symlink_status(dir)), "files.folder_error");
    }
    ensure(fs::canonical(dir) == dir, "files.folder_error");
    return dir;
}
bool regular(const fs::path& file) {
    return fs::is_regular_file(fs::symlink_status(file));
}
bool exists_at(const fs::path& file) {
    return fs::symlink_status(file).type() != fs::file_type::not_found;
}
bool managed(const fs::path& name) {
    const auto key = lower(name);
    return key == "cfinfo.cf6" || key.ends_with(".ats.json") || key.ends_with(".retas.msgpack") ||
           key.ends_with(".ink.msgpack") || key.ends_with(".media.msgpack") || key.ends_with(".sxf") ||
           key.ends_with(".xdts") || key.ends_with(".mn6") || key == "retas-studio.msgpack";
}
bool within(const fs::path& file, const fs::path& parent) {
    const auto relative = file.lexically_relative(parent);
    return !relative.empty() && *relative.begin() != "..";
}
fs::path rebase(const fs::path& file, const fs::path& from, const fs::path& to) {
    return file == from ? to : to / file.lexically_relative(from);
}
ProjectFiles::Entry read_entry(const fs::path& file) {
    const auto type = fs::symlink_status(file);
    const bool folder = fs::is_directory(type);
    ensure(folder || fs::is_regular_file(type), "files.source");
    return {file.filename(), folder, folder ? 0 : fs::file_size(file), fs::last_write_time(file)};
}
struct Stage {
    fs::path top;
    explicit Stage(const fs::path& root) {
        std::random_device rng;
        do {
            top = root / (".star-import-" + std::to_string(rng()) + "-" + std::to_string(rng()));
        } while (!fs::create_directory(top));
    }
    ~Stage() {
        std::error_code ec;
        fs::remove_all(top, ec);
    }
    Stage(const Stage&) = delete;
};
struct Existing {
    std::set<std::string> files, labels;
    std::int32_t last{};
    Bytes catalog;
};
std::string number_key(std::string_view text) {
    return animation_alias(text).value_or(std::string(text));
}
// Unbanked images can resolve in either bank. In particular, a drawing
// moved to the cut root belongs to track A alongside its two native banks.
struct FilmNumbers {
    std::map<FilmTrack, std::set<std::string>> groups;
    void add(const Drawing& d) {
        if (d.number.empty() || d.pinned)
            return;
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived})
            if (!d.bank || *d.bank == bank)
                groups[{bank, ascii_lower(d.track)}].insert(number_key(d.number));
    }
    void reserve(const fs::path& root, const fs::path& folder, std::set<std::string>& labels) const {
        const auto target = folder == root ? std::optional<ScoreBank>{} : cut_io::drawing_bank(folder);
        const auto name = folder == root ? "a" : lower(folder.filename());
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived})
            if (!target || *target == bank) {
                const auto it = groups.find({bank, name});
                if (it != groups.end())
                    labels.insert(it->second.begin(), it->second.end());
            }
    }
    bool conflicts(std::optional<ScoreBank> target, const std::string& track, const std::string& label) const {
        if (label.empty())
            return false;
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived})
            if (!target || *target == bank) {
                const auto it = groups.find({bank, ascii_lower(track)});
                if (it != groups.end() && it->second.contains(number_key(label)))
                    return true;
            }
        return false;
    }
};
std::string available_number(const fs::path& original, const Existing& current, NativePreferenceEncoding enc) {
    auto proposed = cel_folder_number(utf8(original), {65001});
    if (!proposed.empty() && !current.labels.contains(number_key(proposed)) &&
        encode_native_preference_text(proposed, enc).size() <= 8)
        return proposed;
    for (std::size_t n = 1;; ++n) {
        auto label = std::to_string(n);
        ensure(label.size() <= 8, "film.need_number");
        if (!current.labels.contains(label))
            return label;
    }
}
void copy_source(const fs::path& source, const fs::path& target) {
    ensure(regular(source), "files.source");
    const auto stamp = fs::last_write_time(source);
    const auto size = fs::file_size(source);
    ensure(fs::copy_file(source, target), "files.write");
    ensure(regular(source) && fs::last_write_time(source) == stamp && fs::file_size(target) == size);
    // Read-only originals must not make the private working copy uneditable.
    std::error_code ec;
    fs::permissions(target, fs::perms::owner_write, fs::perm_options::add, ec);
}
void check_catalog(const fs::path& file, const Bytes& expected) {
    if (expected.empty())
        ensure(!exists_at(file), "files.catalog_conflict");
    else
        ensure(regular(file) && read_file(file) == expected, "files.catalog_conflict");
}
bool same_file(const fs::path& folder, const Conflict& expected) {
    const auto file = folder / expected.existing;
    return regular(file) && fs::file_size(file) == expected.bytes && fs::last_write_time(file) == expected.modified;
}
struct PublishedFile {
#ifdef __ANDROID__
    struct stat identity{};
#endif
    bool installed{};

    void publish(const fs::path& file, const fs::path& target) {
#ifdef __ANDROID__
        ensure(::lstat(file.c_str(), &identity) == 0 && S_ISREG(identity.st_mode), "files.write");
        if (storage_detail::publish_new_file(file.c_str(), target.c_str()))
            throw std::runtime_error(errno == EEXIST ? "files.changed" : "files.write");
#else
        std::error_code ec;
        fs::create_hard_link(file, target, ec);
        if (ec == std::errc::file_exists)
            throw std::runtime_error("files.changed");
        if (ec)
            ensure(fs::copy_file(file, target, fs::copy_options::none), "files.write");
#endif
        installed = true;
    }

    void rollback([[maybe_unused]] const fs::path& prepared, const fs::path& target) const {
        if (!installed)
            return;
        std::error_code ec;
#ifdef __ANDROID__
        // Publication consumed the stage. Only remove the exact inode we moved.
        struct stat current{};
        if (::lstat(target.c_str(), &current) == 0 && current.st_dev == identity.st_dev &&
            current.st_ino == identity.st_ino)
            fs::remove(target, ec);
#else
        if (fs::equivalent(prepared, target, ec))
            fs::remove(target, ec);
#endif
    }
};
void add_record(Receipt& result, const Existing& current, Drawing& drawing, NativePreferenceEncoding enc) {
    ensure(current.last < INT32_MAX, "files.catalog_full");
    drawing.position = current.last + 1;
    CelFolderIndex rows;
    rows.entries.push_back(cut_io::registered(drawing.name, drawing.number, drawing.position, enc));
    auto [data, slot] = cut_io::append_records(current.catalog, rows, enc);
    result.catalog = std::move(data);
    result.registration = slot;
    drawing.registration = slot;
}
std::string text(const Bytes& bytes, NativePreferenceEncoding enc) {
    return cut_io::catalog_text({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, enc);
}
void register_film(Receipt& result, Existing& current, Drawing& drawing, const fs::path& original,
                   NativePreferenceEncoding enc, bool keep_number = false) {
    if (!current.catalog.empty()) {
        // A production catalog can already name a drawing which was missing
        // from the received folder. Fill that slot without adding a duplicate.
        auto raw = decode_cel_folder_metadata(current.catalog);
        bool found = false;
        for (std::size_t i = 0; i < raw.records.size(); ++i) {
            const auto& record = raw.records[i];
            auto label = text(record.number, enc);
            current.labels.insert(number_key(label));
            current.last = std::max(current.last, record.position);
            if (ascii_lower(text(record.filename, enc)) != ascii_lower(drawing.name))
                continue;
            ensure(!found, "files.catalog_conflict");
            drawing.registration = i;
            drawing.number = std::move(label);
            drawing.position = record.position;
            found = true;
        }
        if (found)
            return;
    }
    if (!keep_number || drawing.number.empty() || current.labels.contains(number_key(drawing.number)))
        drawing.number = available_number(original, current, enc);
    add_record(result, current, drawing, enc);
}
// A deleted item must stay recoverable even when its only copy was inside
// an archive. Keep its relative path together with any ink sidecar.
struct TrashFolder {
    fs::path folder;
    bool keep{}, created_bin{};
    explicit TrashFolder(const fs::path& parent) {
        auto bin = parent / ".STAR-Trash";
        created_bin = fs::create_directory(bin);
        if (!created_bin)
            ensure(fs::is_directory(fs::symlink_status(bin)) && fs::canonical(bin) == bin, "files.folder_error");
        std::random_device random;
        do {
            folder = bin / ("STAR-" + std::to_string(random()) + "-" + std::to_string(random()));
        } while (!fs::create_directory(folder));
    }
    ~TrashFolder() {
        std::error_code ec;
        if (!keep) {
            fs::remove_all(folder, ec);
            if (created_bin)
                fs::remove(folder.parent_path(), ec);
        }
    }
};
struct FileTree {
    fs::path path;
    std::map<fs::path, ProjectFiles::Entry> entries;
    explicit FileTree(fs::path source) : path(std::move(source)) {
        const auto entry = read_entry(path);
        entries.emplace(fs::path{}, entry);
        if (!entry.folder)
            return;
        for (const auto& file : fs::recursive_directory_iterator(path)) {
            const auto child = read_entry(file.path());
            const auto name = lower(child.name);
            ensure((!name.starts_with('.') || name == ".ds_store") &&
                       (child.folder || !managed(child.name) || name == "cfinfo.cf6" || name.ends_with(".ink.msgpack")),
                   "files.protected");
            entries.emplace(file.path().lexically_relative(path), child);
        }
    }
    void copy_to(const fs::path& dest) const {
        for (const auto& [relative, entry] : entries) {
            const auto target = relative.empty() ? dest : dest / relative;
            if (entry.folder)
                ensure(fs::create_directory(target), "files.write");
            else
                copy_source(relative.empty() ? path : path / relative, target);
        }
    }
};
struct CatalogUpdate {
    fs::path file;
    Bytes before, after;
    void restore() const {
        if (before.empty()) {
            check_catalog(file, after);
            ensure(fs::remove(file));
        } else
            storage_detail::write_matching(file, before, &after);
    }
};
void transfer_native(const std::vector<std::pair<fs::path, fs::path>>& paths, const std::vector<CatalogUpdate>& updates,
                     TrashFolder* trash) {
    std::size_t moved = 0, written = 0;
    try {
        for (const auto& [from, to] : paths) {
            cut_io::move_new(from, to);
            ++moved;
        }
        for (const auto& op : updates) {
            storage_detail::write_matching(op.file, op.after, op.before.empty() ? nullptr : &op.before);
            ++written;
        }
    } catch (...) {
        bool failed = false;
        while (written)
            try {
                updates[--written].restore();
            } catch (...) {
                failed = true;
            }
        while (moved)
            try {
                const auto& [from, to] = paths[--moved];
                cut_io::move_new(to, from);
            } catch (...) {
                failed = true;
            }
        if (failed) {
            if (trash)
                trash->keep = true;
            throw std::runtime_error("files.rollback");
        }
        throw;
    }
}
}  // namespace

bool ProjectFiles::available(const Project& p) {
    return !p.root().empty() && (p.packed() || p.source_path() == p.root() || !p.sheet_path().empty());
}
bool ProjectFiles::can_number(const Project& p, const Drawing& d) {
    if (d.pinned)
        return false;
    if (d.document->path.empty())
        return p.sheet() != nullptr;
    const auto relative = d.document->path.lexically_relative(p.root());
    return available(p) && !relative.empty() && *relative.begin() != "..";
}
std::future<std::vector<ProjectFiles::Entry>> ProjectFiles::list(const Project& p, fs::path folder) {
    ensure(available(p), "files.need_project");
    return std::async(std::launch::async, [folder = std::move(folder), root = p.root_, owner = p.package_] {
        (void)owner;
        std::vector<Entry> rows;
        for (auto& file : fs::directory_iterator(checked_folder(root, folder))) {
            auto name = file.path().filename();
            if (utf8(name).starts_with('.') || name == "__MACOSX" || file.is_symlink())
                continue;
            if (file.is_directory() || file.is_regular_file())
                rows.push_back(read_entry(file.path()));
        }
        std::ranges::sort(rows, [](auto& a, auto& b) {
            if (a.folder != b.folder)
                return a.folder;
            return number_less(utf8(a.name), utf8(b.name));
        });
        return rows;
    });
}

ProjectFiles::SheetLinks ProjectFiles::sheet_links(const Project& p, const fs::path& item) {
    ensure(available(p) && p.sheet_, "files.need_sheet");
    ensure(!item.empty() && !item.has_root_path() && item.lexically_normal() == item && item != "." &&
               *item.begin() != ".." && !item.filename().empty(),
           "files.folder_error");
    for (const auto& part : item)
        ensure(cut_io::component(utf8(part)) == part, "files.folder_error");
    ensure(!p.sheet_locked(), "timing.lockedSheet");
    const auto source = p.root_ / item;
    const auto& sheet = p.sheet_->data();
    SheetLinks result;
    result.revision = p.sheet_->content_revision();
    result.mappings = p.mapping_generation_;
    result.timing = p.timing_revision_;
    std::set<DrawingId> selected, linked;
    FilmNumbers candidates;
    for (const auto& d : p.drawings_) {
        if (d.pinned || d.document->path.empty() || !within(d.document->path, source))
            continue;
        ensure(!d.relocating, "files.referenced");
        selected.insert(d.id);
        candidates.add(d);
    }
    if (selected.empty())
        return result;
    std::set<Project::Binding> removed;
    std::set<std::pair<ScoreBank, std::size_t>> manual_columns;
    // A manual choice can point outside the numbered drawing's own bank,
    // and may still exist after its last visible exposure was edited.
    for (const auto& [key, target] : p.mappings_)
        if (target && selected.contains(*target)) {
            if (key.track < layers(sheet, key.bank).size())
                ensure(!p.track_locked(key.bank, key.track), "timing.lockedTrack");
            removed.insert(key);
            manual_columns.emplace(key.bank, key.track);
            linked.insert(*target);
        }
    std::optional<AssignmentGrid> progress;
    if (p.production_)
        progress = p.production_->progress(sheet, p.encoding());
    for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
        const auto& rows = layers(sheet, bank);
        for (std::size_t row = 0; row < rows.size(); ++row) {
            const auto name = decode_native_preference_text(rows[row].name, p.encoding());
            const auto track = p.production_ ? p.production_->catalog_track(row, name) : name;
            const auto group = candidates.groups.find({bank, ascii_lower(track)});
            if (group == candidates.groups.end() && !manual_columns.contains({bank, row}))
                continue;
            const auto& cells = rows[row].cells;
            std::set<std::string> checked;
            bool held = false;
            for (std::size_t f = 0; f < cells.size(); ++f) {
                if (cells[f].marker & 1) {
                    const auto label = held_label(sheet, bank, row, f, p.encoding());
                    held = false;
                    if (!label)
                        continue;
                    const Project::Binding key{bank, row, name, *label};
                    if (group != candidates.groups.end() && group->second.contains(number_key(*label)) &&
                        checked.insert(*label).second) {
                        const auto target = p.resolve_binding(key);
                        if (target && selected.contains(*target)) {
                            removed.insert(key);
                            linked.insert(*target);
                        }
                    }
                    held = removed.contains(key);
                    if (held) {
                        ensure(!p.track_locked(bank, row), "timing.lockedTrack");
                        ++result.exposures;
                    }
                } else if (cells[f].marker & 8)
                    held = false;
                if (held && bank == ScoreBank::Derived && progress)
                    if (auto task = progress->at(row, f); task && task->locked)
                        throw std::invalid_argument("files.locked");
            }
        }
    }
    result.films = linked.size();
    for (const auto& key : removed)
        result.numbers.push_back({key.bank == ScoreBank::Primary, key.track, key.name, key.label, {}, true});
    return result;
}
std::future<ProjectFiles::Receipt> ProjectFiles::unlink(Project& p, Change request) {
    auto links = sheet_links(p, request.item);
    ensure(!links.numbers.empty(), "files.no_links");
    ensure(!request.links || *request.links == links, "timing.stale");
    ensure(!p.metadata_.path().empty() && p.metadata_.error().empty(), "files.metadata_error");
    // Change only the selected bindings in the last durable metadata. Other
    // unsaved edits, including work on the sheet, remain in the live session.
    std::set<Project::Binding> keys;
    for (const auto& link : links.numbers)
        keys.insert({link.primary ? ScoreBank::Primary : ScoreBank::Derived, link.track, link.name, link.label});
    auto bindings = p.metadata_.bindings();
    std::erase_if(bindings, [&](const auto& b) {
        return keys.contains({b.primary ? ScoreBank::Primary : ScoreBank::Derived, b.track, b.name, b.label});
    });
    bindings.insert(bindings.end(), links.numbers.begin(), links.numbers.end());
    return std::async(std::launch::async,
                      [root = p.root_, package = p.package_, meta = p.metadata_, links = std::move(links),
                       request = std::move(request), bindings = std::move(bindings)]() mutable {
                          auto dir = checked_folder(root, request.item.parent_path());
                          const auto entry = read_entry(dir / request.item.filename());
                          ensure(!request.expected || entry == *request.expected);
                          Receipt result;
                          result.action = Action::Unlink;
                          result.root = root;
                          result.relative = request.item;
                          result.folder = entry.folder;
                          result.links = std::move(links);
                          auto file = meta.path();
                          if (package)
                              package->write_profile(file, meta, meta.color(), std::move(bindings));
                          else
                              meta.write(file, meta.color(), std::move(bindings));
                          result.metadata = std::move(meta);
                          return result;
                      });
}
std::future<ProjectFiles::Receipt> ProjectFiles::write(Project& p, Change request) {
    ensure(!p.requires_package_copy(), "star.changed");
    if(request.action==Action::Unlink)return unlink(p,std::move(request));
    if (request.action != Action::Add)
        return organize(p, std::move(request));
    std::optional<Drawing> edited;
    if (request.drawing) {
        edited = p.drawing(request.drawing);
        ensure(!edited->pinned, "film.pinned");
        ensure(can_number(p, *edited), "files.need_project");
        const auto& label = request.number;
        ensure(!label.empty() && !label.starts_with("SYMBOL_") && label.find_first_not_of(" \t") != std::string::npos &&
                   std::ranges::none_of(label, [](unsigned char c) { return c < 32 || c == 127; }) &&
                   encode_native_preference_text(label, p.encoding()).size() <= ScoreCell{}.label.size(),
               "film.need_number");
        if (!edited->document->path.empty())
            request.directory = edited->document->path.parent_path().lexically_relative(p.root_);
        if (request.directory == ".")
            request.directory.clear();
    } else
        ensure(available(p), "files.need_project");
    auto dir = request.directory.empty() ? p.root_ : p.root_ / request.directory;
    Existing current;
    if (auto found = p.catalogs_.find(dir); found != p.catalogs_.end())
        current.catalog = found->second;
    for (auto& d : p.drawings_) {
        if (d.pinned)
            continue;
        const auto& path = d.document->path;
        if (path.empty() && !p.root_.empty() && !d.reference_only && d.bank && !d.track.empty()) {
            if (p.root_ / p.native_directory(d) != dir)
                continue;
        } else if (path.parent_path() != dir)
            continue;
        current.files.insert(ascii_lower(d.name));
        current.labels.insert(number_key(d.number));
        current.last = std::max(current.last, d.position);
    }
    for (auto& item : p.media().tracks())
        if (item.file.parent_path() == dir)
            current.files.insert(lower(item.file.filename()));
    const auto original_path = edited ? edited->document->path : fs::path{};
    return std::async(std::launch::async, [request = std::move(request), current = std::move(current), root = p.root_,
                                           package = p.package_, options = p.options_, edited = std::move(edited),
                                           original_path]() mutable {
        Receipt result;
        result.root = root;
        const auto enc = options.encoding;
        if (edited) {
            result.relabel = edited->id;
            result.number = request.number;
            if (original_path.empty())
                return result;
        }
        auto folder = checked_folder(root, request.directory);
        if (edited) {
            const auto catalog = cut_io::catalog_file(folder);
            ensure(regular(original_path), "files.source");
            result.relative = original_path.lexically_relative(root);
            check_catalog(catalog, current.catalog);
            if (edited->registration) {
                result.registration = *edited->registration;
                auto raw = decode_cel_folder_metadata(current.catalog);
                auto& record = raw.records.at(result.registration);
                auto name = cut_io::catalog_name(
                    {reinterpret_cast<const char*>(record.filename.data()), record.filename.size()}, folder, enc);
                ensure(ascii_lower(name.file) == lower(original_path.filename()) &&
                           text(record.number, enc) == edited->number,
                       "files.catalog_conflict");
                record.number = encode_native_preference_text(result.number, enc);
                result.catalog = encode_cel_folder_metadata(raw);
            } else {
                edited->number = result.number;
                add_record(result, current, *edited, enc);
            }
            if (package)
                package->put(catalog, *result.catalog);
            else
                storage_detail::write_matching(catalog, *result.catalog,
                                               current.catalog.empty() ? nullptr : &current.catalog);
            return result;
        }
        const bool directory = !request.folder.empty();
        const auto name =
            directory ? cut_io::component(request.folder) : cut_io::component(utf8(request.source.filename()));
        if (!directory)
            ensure(regular(request.source), "files.source");
        auto chosen = name;
        std::map<std::string, fs::path> occupied;
        for (auto& file : fs::directory_iterator(folder))
            occupied.emplace(lower(file.path().filename()), file.path().filename());
        auto occupied_name = [&](const fs::path& leaf) {
            return occupied.contains(lower(leaf)) || current.files.contains(lower(leaf)) || exists_at(folder / leaf) ||
                   occupied.contains(lower(brush::ink_path(leaf)));
        };
        if (occupied_name(chosen)) {
            auto it = occupied.find(lower(name));
            auto existing = it == occupied.end() ? name : it->second;
            auto file = folder / existing;
            auto alternative = name;
            for (std::size_t n = 2; occupied_name(alternative); ++n) {
                auto base = directory ? utf8(name) : utf8(name.stem());
                alternative = cut_io::component(base + " (" + std::to_string(n) + ")" +
                                                (directory ? "" : utf8(name.extension())));
            }
            const bool replaceable = !directory && !managed(existing) && regular(file) &&
                                     !current.files.contains(lower(existing)) && !fs::equivalent(file, request.source);
            Conflict clash{existing, alternative, replaceable};
            if (replaceable) {
                clash.bytes = fs::file_size(file);
                clash.modified = fs::last_write_time(file);
            }
            if (request.choice == Choice::Ask || !request.conflict || request.conflict->existing != existing ||
                (request.choice == Choice::KeepBoth && request.conflict->alternative != alternative) ||
                (request.choice == Choice::Replace &&
                 (!request.conflict->replaceable || !replaceable || !same_file(folder, *request.conflict)))) {
                result.conflict = std::move(clash);
                return result;
            }
            result.replaced = request.choice == Choice::Replace;
            chosen = result.replaced ? existing : alternative;
        } else if (request.choice == Choice::Replace)
            throw std::runtime_error("files.changed");
        result.relative = request.directory / chosen;
        const auto dest = folder / chosen;
        if (directory) {
            result.folder = true;
            if (package) {
                Stage stage(root);
                fs::create_directories(stage.top / result.relative);
                package->publish(stage.top);
            } else
                ensure(fs::create_directory(dest), "files.changed");
            return result;
        }
        // Timing and production metadata have their own import workflows.
        // Copying a second sheet to the root can make the archive ambiguous.
        ensure(!managed(chosen), "files.managed");
        const auto ext = lower(chosen.extension());
        const bool native = ext == ".dga" || ext == ".cel";
        const auto bank = folder == root ? std::optional<ScoreBank>{} : cut_io::drawing_bank(folder);
        const bool track = folder != root && (bank || cut_io::reference_bank(folder) || !current.catalog.empty());
        const auto catalog = track ? cut_io::catalog_file(folder) : fs::path{};
        Stage stage(root);
        const auto incoming = stage.top / result.relative;
        fs::create_directories(incoming.parent_path());
        copy_source(request.source, incoming);
        const bool ink = native && regular(brush::ink_path(request.source));
        if (ink)
            copy_source(brush::ink_path(request.source), brush::ink_path(incoming));
        if (native || (track && media::image_extension(chosen))) {
            auto imported = Project::open(incoming, options);
            ensure(imported.drawings_.size() == 1, "files.source");
            auto& d = imported.drawings_.front();
            d.track = folder == root ? "A" : utf8(folder.filename());
            d.bank = bank;
            d.document->path = dest;
            if (track) {
                check_catalog(catalog, current.catalog);
                register_film(result, current, d, name, enc);
                if (result.catalog)
                    write_file_atomic(incoming.parent_path() / catalog.filename(), *result.catalog);
            }
            result.added = std::move(d);
        }
        ensure(checked_folder(root, request.directory) == folder);
        if (result.replaced)
            ensure(same_file(folder, *request.conflict));
        else
            ensure(!exists_at(dest) && (!ink || !exists_at(brush::ink_path(dest))));
        if (package) {
            package->publish(stage.top);
        } else if (result.replaced) {
            // Live documents and managed files never enter this path.
            fs::rename(incoming, dest);
        } else {
            PublishedFile drawing, side;
            try {
                if (ink)
                    side.publish(brush::ink_path(incoming), brush::ink_path(dest));
                drawing.publish(incoming, dest);
                if (result.catalog)
                    storage_detail::write_matching(catalog, *result.catalog,
                                                   current.catalog.empty() ? nullptr : &current.catalog);
            } catch (...) {
                drawing.rollback(incoming, dest);
                if (ink)
                    side.rollback(brush::ink_path(incoming), brush::ink_path(dest));
                throw;
            }
        }
        return result;
    });
}
std::future<ProjectFiles::Receipt> ProjectFiles::organize(Project& p, Change request) {
    ensure(available(p) && !request.item.empty() && !request.item.has_root_path() &&
               request.item.lexically_normal() == request.item && *request.item.begin() != ".." &&
               !request.directory.has_root_path() && request.directory.lexically_normal() == request.directory &&
               (request.directory.empty() || *request.directory.begin() != ".."),
           "files.folder_error");
    const auto leaf = request.item.filename();
    ensure(cut_io::component(utf8(leaf)) == leaf && !managed(leaf), "files.protected");
    const auto root = p.root_, from = root / request.item;
    const bool remove = request.action == Action::Trash;
    const auto folder = request.directory.empty() ? root : root / request.directory;
    ensure(remove || (!within(folder, from) && folder != from.parent_path()), "files.into_self");
    auto affected = [&](const fs::path& path) { return !path.empty() && within(path, from); };
    ensure(!affected(p.sheet_path_) && !affected(p.production_path_) && !affected(p.metadata_.path()) &&
               !affected(p.source_),
           "files.protected");
    for (const auto& track : p.media().tracks())
        ensure(!affected(track.file), "files.referenced");
    if (p.sheet_ && p.sheet_->sound_binding())
        ensure(!affected(p.sheet_->sound_binding()->path), "files.referenced");
    ensure(!p.working_cut_ || request.item != "Inbetween", "files.protected");
    // Snapshot immutable original bytes on the session thread. The writer
    // never dereferences a live Document or mutates it off the UI thread.
    std::map<fs::path, std::shared_ptr<const Bytes>> originals;
    std::set<DrawingId> changing;
    std::set<std::tuple<int, std::string, std::string>> addresses;
    std::map<std::pair<ScoreBank, std::string>, std::set<std::string>> affected_numbers;
    std::optional<Drawing> film;
    std::map<fs::path, Drawing> loose;
    FilmNumbers occupied;
    Existing target;
    for (const auto& d : p.drawings_) {
        const auto& path = d.document->path;
        ensure(!affected(d.watched_file), "files.referenced");
        if (!remove && path.parent_path() == folder) {
            target.files.insert(ascii_lower(d.name));
            target.labels.insert(number_key(d.number));
            target.last = std::max(target.last, d.position);
        }
        if (path.empty() && !d.pinned && d.bank && !d.track.empty())
            ensure(!affected(root / p.native_directory(d) / path_of(d.name)), "files.referenced");
        if (!affected(path)) {
            if (!remove)
                occupied.add(d);
            continue;
        }
        ensure(!d.pinned && !d.pending_registration && !d.relocating && !d.document->modified() && !d.ink_mismatch &&
                   !p.pending_relocations() && (!remove || p.active_ != d.id || p.blank_),
               "files.referenced");
        changing.insert(d.id);
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived})
            if (!d.bank || d.bank == bank)
                affected_numbers[{bank, ascii_lower(d.track)}].insert(bank == ScoreBank::Derived ? number_key(d.number)
                                                                                                 : d.number);
        addresses.emplace(d.bank ? int(*d.bank) : -1, d.track, d.name);
        originals.emplace(path, d.source_image ? d.source_image : d.document->data.original);
        if (!d.reference_only)
            originals.emplace(brush::ink_path(path), d.ink_source);
        if (path == from)
            film = d;
        else if (d.reference_only && !d.registration)
            loose.emplace(path, d);
    }
    if (!remove)
        occupied.reserve(root, folder, target.labels);
    if (!changing.empty()) {
        auto clear = [&](DrawingId id) { ensure(!changing.contains(id), "files.referenced"); };
        for (const auto& [_, id] : p.mappings_)
            if(id)clear(*id);
        for (const auto& item : p.versions_) {
            clear(item.owner);
            clear(item.image);
        }
        for (const auto& item : p.manual_)
            clear(item.id);
        for (const auto& [owner, list] : p.local_) {
            clear(owner);
            for (const auto& item : list)
                clear(item.id);
        }
        for (const auto& lane : p.drafts_)
            for (auto [_, id] : lane.keys)
                clear(id);
        for (const auto& d : p.drawings_)
            for (const auto& layer : d.document->data.layers)
                if (auto& mask = layer.appearance.mask_source; mask && mask->kind == MaskSource::Kind::Drawing)
                    ensure(!addresses.contains({mask->bank, mask->track, mask->drawing}), "files.referenced");
        if (!remove && !film)
            for (const auto& d : p.drawings_)
                if (changing.contains(d.id)) {
                    const auto dest = rebase(d.document->path, from, folder / leaf).parent_path();
                    const auto bank = cut_io::drawing_bank(dest);
                    const auto track = utf8(dest.filename());
                    if (d.bank != bank || d.track != track)
                        ensure(!occupied.conflicts(bank, track, d.number), "film.number_used");
                }
        if (p.sheet_) {
            ensure(!p.timing_uses(changing), "files.referenced");
            for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
                const auto& rows = layers(p.sheet_->data(), bank);
                for (std::size_t row = 0; row < rows.size(); ++row) {
                    auto name = decode_native_preference_text(rows[row].name, p.encoding());
                    if (p.production_)
                        name = p.production_->catalog_track(row, name);
                    const auto matches = affected_numbers.find({bank, ascii_lower(name)});
                    if (matches == affected_numbers.end())
                        continue;
                    // Only resolve a matching number once per column. A large
                    // sheet can expose the same drawing thousands of times.
                    std::set<std::string> checked;
                    for (std::size_t f = 0; f < rows[row].cells.size(); ++f)
                        if (rows[row].cells[f].marker & 1) {
                            const auto label = held_label(p.sheet_->data(), bank, row, f, p.encoding());
                            if (label &&
                                matches->second.contains(bank == ScoreBank::Derived ? number_key(*label) : *label) &&
                                checked.insert(*label).second)
                                clear(p.resolve(bank, row, f).value_or(0));
                        }
                }
            }
        }
    }
    std::map<fs::path, Bytes> catalogs;
    for (const auto& [dir, bytes] : p.catalogs_) {
        if (dir == from.parent_path() || affected(dir))
            catalogs.emplace(dir, bytes);
        if (!remove && dir == folder)
            target.catalog = bytes;
    }
    return std::async(std::launch::async, [root, from, leaf, folder, remove, request = std::move(request),
                                           package = p.package_, options = p.options_, target = std::move(target),
                                           catalogs = std::move(catalogs), originals = std::move(originals),
                                           film = std::move(film), loose = std::move(loose),
                                           occupied = std::move(occupied)]() mutable {
        Receipt result;
        result.root = root;
        result.action = request.action;
        result.previous = request.item;
        result.relative = remove ? fs::path{} : request.directory / leaf;
        auto validate_folders = [&] {
            ensure(checked_folder(root, request.item.parent_path()) == from.parent_path());
            // Require the spelling actually listed by the filesystem. A
            // differently cased alias must not bypass the live-film checks.
            ensure(std::ranges::any_of(fs::directory_iterator(from.parent_path()),
                                       [&](const auto& item) { return item.path().filename() == leaf; }),
                   "files.source");
            if (!remove) {
                ensure(checked_folder(root, request.directory) == folder);
                ensure(!exists_at(folder / leaf) && !target.files.contains(lower(leaf)) &&
                           !exists_at(brush::ink_path(folder / leaf)),
                       "files.duplicate");
                for (const auto& child : fs::directory_iterator(folder))
                    ensure(lower(child.path().filename()) != lower(leaf), "files.duplicate");
            }
        };
        validate_folders();
        FileTree tree(from);
        const auto& entry = tree.entries.at(fs::path{});
        ensure(!request.expected || *request.expected == entry);
        result.folder = entry.folder;
        for (const auto& [path, bytes] : originals) {
            if (!bytes)
                ensure(!exists_at(path));
            else
                ensure(regular(path) && fs::file_size(path) == bytes->size() && read_file(path) == *bytes);
        }
        const auto enc = options.encoding;
        std::vector<CatalogUpdate> updates;
        for (const auto& [path, bytes] : catalogs)
            check_catalog(cut_io::catalog_file(path), bytes);
        if (!entry.folder && !catalogs.contains(from.parent_path()))
            check_catalog(cut_io::catalog_file(from.parent_path()), {});
        std::optional<CelFolderRecord> record;
        if (film && film->registration) {
            const auto& bytes = catalogs.at(from.parent_path());
            auto raw = decode_cel_folder_metadata(bytes);
            auto slot = *film->registration;
            record = raw.records.at(slot);
            const auto parsed =
                cut_io::catalog_name({reinterpret_cast<const char*>(record->filename.data()), record->filename.size()},
                                     from.parent_path(), enc);
            ensure(ascii_lower(parsed.file) == lower(leaf) && text(record->number, enc) == film->number,
                   "files.catalog_conflict");
            raw.records.erase(raw.records.begin() + slot);
            result.erased_slot = slot;
            updates.push_back({cut_io::catalog_file(from.parent_path()), bytes, encode_cel_folder_metadata(raw)});
        }
        if (!remove) {
            std::map<fs::path, Existing> loose_catalogs;
            // Images that enter a drawing bank become available immediately,
            // just as they would be discovered on reopening the project.
            for (const auto& [relative, item] : tree.entries) {
                if (item.folder)
                    continue;
                auto source = relative.empty() ? from : from / relative;
                auto dest = rebase(source, from, folder / leaf);
                auto dir = dest.parent_path();
                const auto bank = dir == root ? std::optional<ScoreBank>{} : cut_io::drawing_bank(dir);
                const bool in_bank = dir != root && (bank || cut_io::reference_bank(dir));
                if (!relative.empty() && originals.contains(source)) {
                    auto entry = loose.find(source);
                    if (in_bank || entry == loose.end())
                        continue;
                    // A loose image is discovered by its bank directory.
                    // After moving outside the bank it needs a CF06 entry
                    // to remain a film when the project is opened again.
                    auto parent = source.parent_path();
                    auto [it, first] = loose_catalogs.try_emplace(parent);
                    if (first) {
                        it->second.catalog = catalogs[parent];
                        check_catalog(cut_io::catalog_file(parent), it->second.catalog);
                    }
                    Receipt change;
                    auto& d = entry->second;
                    register_film(change, it->second, d, item.name, enc, true);
                    if (change.catalog)
                        it->second.catalog = std::move(*change.catalog);
                    result.relinked.emplace(d.id, std::move(d));
                    continue;
                }
                if (!film &&
                    (!media::image_extension(source) || !(in_bank || (relative.empty() && !target.catalog.empty()))))
                    continue;
                Drawing moved;
                if (film)
                    moved = *film;
                else {
                    auto opened = Project::open(source, options);
                    ensure(opened.drawings_.size() == 1, "files.source");
                    moved = std::move(opened.drawings_.front());
                    moved.document->path = dest;
                }
                moved.track = dir == root ? "A" : utf8(dir.filename());
                moved.bank = bank;
                moved.registration.reset();
                moved.position = 0;
                if (relative.empty() && (in_bank || film || !target.catalog.empty())) {
                    auto catalog = cut_io::catalog_file(dir);
                    check_catalog(catalog, target.catalog);
                    Receipt change;
                    register_film(change, target, moved, leaf, enc, bool(film));
                    if (change.catalog) {
                        if (record) {
                            auto raw = decode_cel_folder_metadata(*change.catalog);
                            raw.records.at(change.registration).suffix = record->suffix;
                            change.catalog = encode_cel_folder_metadata(raw);
                        }
                        updates.push_back({catalog, target.catalog, std::move(*change.catalog)});
                    }
                }
                ensure(!occupied.conflicts(moved.bank, moved.track, moved.number), "film.number_used");
                if (film)
                    result.relinked.emplace(moved.id, std::move(moved));
                else
                    result.discovered.push_back(std::move(moved));
            }
            for (auto& [dir, updated] : loose_catalogs)
                if (updated.catalog != catalogs.at(dir))
                    updates.push_back({rebase(cut_io::catalog_file(dir), from, folder / leaf), catalogs.at(dir),
                                       std::move(updated.catalog)});
        }
        for (const auto& change : updates)
            result.catalogs.emplace(change.file.parent_path(), change.after);
        std::optional<TrashFolder> trash;
        if (remove) {
            trash.emplace(package ? package->path().parent_path() : root);
            result.recovery = trash->folder / (package ? package->path().filename() : root.filename()) / request.item;
            fs::create_directories(result.recovery.parent_path());
        }
        const auto destination = remove ? result.recovery : root / result.relative;
        const bool ink = !result.folder && exists_at(brush::ink_path(from));
        if (ink)
            ensure(regular(brush::ink_path(from)) && film && film->ink_source, "files.referenced");
        if (package) {
            Stage stage(root);
            fs::create_directories(stage.top / request.item.parent_path());
            auto output = remove ? destination : stage.top / result.relative;
            fs::create_directories(output.parent_path());
            tree.copy_to(output);
            std::vector<fs::path> retired{request.item};
            if (ink) {
                copy_source(brush::ink_path(from), brush::ink_path(output));
                retired.push_back(brush::ink_path(request.item));
            }
            for (const auto& op : updates) {
                auto file = stage.top / op.file.lexically_relative(root);
                fs::create_directories(file.parent_path());
                write_file_atomic(file, op.after);
            }
            validate_folders();
            ensure(FileTree(from).entries == tree.entries);
            package->publish(stage.top, retired);
        } else {
            std::vector<std::pair<fs::path, fs::path>> paths{{from, destination}};
            if (ink)
                paths.emplace_back(brush::ink_path(from), brush::ink_path(destination));
            validate_folders();
            ensure(FileTree(from).entries == tree.entries);
            transfer_native(paths, updates, trash ? &*trash : nullptr);
        }
        if (trash) {
            // A native trash service may be unavailable on a remote volume.
            // Keep the project-local recovery copy if the system declines it.
            const auto& item = ink ? trash->folder : result.recovery;
            if (request.recycle && request.recycle(item))
                result.recovery.clear();
            else
                trash->keep = true;
        }
        return result;
    });
}
void ProjectFiles::finish_organization(Project& p, Receipt& result) {
    const auto from = p.root_ / result.previous, to = p.root_ / result.relative;
    const bool remove = result.action == Action::Trash;
    const auto before = p.drawings_.size();
    if (remove) {
        std::erase_if(p.drawings_, [&](const Drawing& d) { return within(d.document->path, from); });
        if(p.active_ && std::ranges::find(p.drawings_,p.active_,&Drawing::id)==p.drawings_.end())
            p.active_=p.drawings_.empty()?DrawingId{}:p.drawings_.front().id;
    }
    bool moved_film = false;
    for (auto& d : p.drawings_) {
        auto& file = d.document->path;
        if (result.erased_slot && file.parent_path() == from.parent_path() && d.registration &&
            *d.registration > *result.erased_slot)
            --*d.registration;
        if (!within(file, from))
            continue;
        moved_film = true;
        file = rebase(file, from, to);
        if (auto relocated = result.relinked.find(d.id); relocated != result.relinked.end()) {
            const auto& update = relocated->second;
            d.registration = update.registration;
            d.number = update.number;
            d.position = update.position;
        }
        d.bank = file.parent_path() == p.root_ ? std::optional<ScoreBank>{} : cut_io::drawing_bank(file.parent_path());
        d.track = file.parent_path() == p.root_ ? "A" : utf8(file.parent_path().filename());
    }
    for (auto& d : result.discovered)
        p.drawings_.push_back(std::move(d));
    std::erase_if(p.catalogs_, [&](const auto& pair) {
        if (!within(pair.first, from))
            return false;
        if (!remove)
            result.catalogs.emplace(rebase(pair.first, from, to), pair.second);
        return true;
    });
    for (auto& [path, bytes] : result.catalogs)
        p.catalogs_[path] = std::move(bytes);
    std::vector<fs::path> moved;
    std::erase_if(p.image_files_, [&](const fs::path& file) {
        if (!within(file, from))
            return false;
        if (!remove)
            moved.push_back(rebase(file, from, to));
        return true;
    });
    std::erase_if(p.sheet_images_, [&](const auto& page) { return within(page.file, from); });
    for (const auto& file : moved)
        p.note_file(file);
    if (before != p.drawings_.size() || moved_film) {
        const bool saved = p.mapping_generation_ == p.saved_mappings_;
        ++p.mapping_generation_;
        if (saved)
            p.saved_mappings_ = p.mapping_generation_;
    }
}
void ProjectFiles::finish(Project& p, Receipt result) {
    ensure(p.root_ == result.root && !result.conflict);
    if (result.action == Action::Unlink) {
        ensure(result.metadata && result.links && p.sheet_ && result.links->revision == p.sheet_->content_revision() &&
                   result.links->mappings == p.mapping_generation_ && result.links->timing == p.timing_revision_,
               "timing.stale");
        const bool saved = p.mapping_generation_ == p.saved_mappings_;
        for (const auto& link : result.links->numbers) {
            Project::Binding key{link.primary ? ScoreBank::Primary : ScoreBank::Derived, link.track, link.name,
                                 link.label};
            p.mappings_.insert_or_assign(std::move(key), std::nullopt);
        }
        p.metadata_ = std::move(*result.metadata);
        ++p.mapping_generation_;
        if (saved)
            p.saved_mappings_ = p.mapping_generation_;
        p.check_displays();
        return;
    }
    if (result.action != Action::Add) {
        finish_organization(p, result);
        return;
    }
    const auto path = p.root_ / result.relative;
    if (result.catalog)
        p.catalogs_[path.parent_path()] = std::move(*result.catalog);
    const bool mappings_saved = p.mapping_generation_ == p.saved_mappings_;
    const auto notify = [&] {
        // Re-resolve exposures without changing the user's explicit bindings.
        ++p.mapping_generation_;
        if (mappings_saved)
            p.saved_mappings_ = p.mapping_generation_;
    };
    if (result.relabel) {
        auto it = std::ranges::find(p.drawings_, result.relabel, &Drawing::id);
        ensure(it != p.drawings_.end());
        it->number = std::move(result.number);
        notify();
        if (!result.relative.empty()) {
            it->registration = result.registration;
            it->pending_registration = false;
        }
        return;
    }
    if (result.folder)
        return;
    if (result.added) {
        if (!p.active_)
            p.active_ = result.added->id;
        p.drawings_.push_back(std::move(*result.added));
        notify();
    }
    p.note_file(path);
}
}  // namespace retas::studio
