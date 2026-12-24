#include "../../platform/publish_file.hpp"
#ifdef __ANDROID__
#include <sys/stat.h>
#endif
#include "files.hpp"
#include "cut_io.hpp"
#include "labels.hpp"
#include "light_archive.hpp"
#include "package.hpp"
#include "publish_directory.hpp"
#include "../media/image_types.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../../document/mask_relocation.hpp"
#include "retas/brush/archive.hpp"
#include <algorithm>
#include <random>
#include <fstream>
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
        ensure(!entry.folder || !utf8(entry.name).starts_with('.'), "files.protected");
        entries.emplace(fs::path{}, entry);
        if (!entry.folder)
            return;
        for (const auto& file : fs::recursive_directory_iterator(path)) {
            const auto child = read_entry(file.path());
            const auto name = lower(child.name);
            ensure((!name.starts_with('.') || name == ".ds_store" || (!child.folder && cut_io::dot_artwork(name))) &&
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
                     TrashFolder* trash, cut_io::DirectoryStage* stage) {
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
            if (stage)
                stage->retain();
            throw std::runtime_error("files.rollback");
        }
        throw;
    }
}
}  // namespace

// The journal is scoped to one completed file command. Only the selected
// members, their sidecars and metadata actually rewritten by the command
// enter the temporary area. Browsing a cut creates no file copies.
class ProjectFiles::History {
    struct State {
        std::vector<Drawing> drawings;
        std::map<DrawingId, fs::path> paths;
        decltype(Project::image_files_) images;
        decltype(Project::sheet_images_) sheets;
        decltype(Project::catalogs_) catalogs;
        decltype(Project::mappings_) mappings;
        TrackRoles roles;
        ProjectMetadata metadata;
        MediaTimeline media;
        DrawingId active{};
        bool saved{};
        explicit State(const Project& p)
            : drawings(p.drawings_), images(p.image_files_), sheets(p.sheet_images_), catalogs(p.catalogs_),
              mappings(p.mappings_), roles(p.track_roles_), metadata(p.metadata_), media(p.media_), active(p.active_),
              saved(p.saved_mappings_ == p.mapping_generation_) {
            for (auto& d : drawings)
                paths.emplace(d.id, d.document->path);
        }
    };
    fs::path root;
    State opposite;
    std::shared_ptr<cut_io::DirectoryStage> temp;
    std::set<fs::path> targets;
    std::vector<DrawingId> live_ids;
    bool forward{true}, metadata_changed{}, media_changed{}, roles_changed{}, mapping_changed{};
    fs::path slot(bool side) const { return temp->root() / (side ? "after" : "before"); }

    // Copy through an isolated tree and compare bytes, not just mtimes.
    // This also detects a file added to a directory after the operation.
    static bool equal_files(const fs::path& a, const fs::path& b) {
        if (fs::file_size(a) != fs::file_size(b))
            return false;
        std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
        std::array<char, 32768> left, right;
        if (!x || !y)
            return false;
        do {
            x.read(left.data(), left.size());
            y.read(right.data(), right.size());
            if (x.gcount() != y.gcount() || !std::equal(left.begin(), left.begin() + x.gcount(), right.begin()))
                return false;
        } while (x && y);
        return x.eof() && y.eof() && !x.bad() && !y.bad();
    }
    static void copy(const fs::path& from, const fs::path& to) {
        if (!exists_at(from))
            return;
        fs::create_directories(to.parent_path());
        FileTree(from).copy_to(to);
    }
    static void compare(const fs::path& a, const fs::path& b) {
        ensure(exists_at(a) == exists_at(b), "files.history_changed");
        if (!exists_at(a))
            return;
        const auto x = FileTree(a), y = FileTree(b);
        ensure(x.entries.size() == y.entries.size(), "files.history_changed");
        for (const auto& [name, entry] : x.entries) {
            const auto it = y.entries.find(name);
            ensure(it != y.entries.end() && it->second.folder == entry.folder, "files.history_changed");
            if (!entry.folder)
                ensure(equal_files(name.empty() ? a : a / name, name.empty() ? b : b / name), "files.history_changed");
        }
    }
    void validate(const fs::path& relative) const {
        ensure(!relative.empty() && !relative.is_absolute() && relative != "." &&
                   relative.lexically_normal() == relative && *relative.begin() != "..",
               "files.protected");
        auto current = root;
        for (const auto& element : relative.parent_path()) {
            current /= element;
            ensure(fs::is_directory(fs::symlink_status(current)), "files.history_changed");
        }
    }

public:
    explicit History(const Project& p) : root(p.root_), opposite(p) {}
    void capture(std::vector<fs::path> absolute) {
        temp = std::make_shared<cut_io::DirectoryStage>(fs::temp_directory_path());
        fs::permissions(temp->root(), fs::perms::owner_all, fs::perm_options::replace);
        for (const auto& file : absolute)
            if (!file.empty())
                targets.insert(file.lexically_relative(root));
        for (auto it = targets.begin(); it != targets.end();) {
            bool nested = false;
            for (auto parent = it->parent_path(); !parent.empty() && parent != parent.parent_path();
                 parent = parent.parent_path())
                if (targets.contains(parent)) {
                    nested = true;
                    break;
                }
            if (nested)
                it = targets.erase(it);
            else
                ++it;
        }
        fs::create_directory(slot(false));
        fs::create_directory(slot(true));
        for (const auto& path : targets) {
            validate(path);
            copy(root / path, slot(false) / path);
        }
    }
    void seal(const Project& p) {
        if (!temp)
            capture({});
        for (const auto& path : targets)
            copy(root / path, slot(true) / path);
        for (const auto& d : p.drawings_)
            live_ids.push_back(d.id);
        metadata_changed = !p.metadata_.path().empty() && targets.contains(p.metadata_.path().lexically_relative(root));
        media_changed = p.media_.all_tracks() != opposite.media.all_tracks();
        roles_changed = p.track_roles_ != opposite.roles;
        mapping_changed = p.mappings_ != opposite.mappings;
    }
    void exchange(Project& p) {
        ensure(p.root_ == root && temp && !p.requires_package_copy(), "files.history_changed");
        ensure(std::ranges::equal(p.drawings_, live_ids, {}, &Drawing::id), "files.history_changed");
        MaskRelocation masks;
        std::vector<DrawingId> restored;
        for (const auto& item : opposite.drawings) {
            restored.push_back(item.id);
            auto found = std::ranges::find(p.drawings_, item.id, &Drawing::id);
            if (found == p.drawings_.end())
                continue;
            ensure(found->document == item.document, "files.history_changed");
            MaskRelocation::Address a{found->bank ? int(*found->bank) : -1, found->track, found->name};
            MaskRelocation::Address b{item.bank ? int(*item.bank) : -1, item.track, item.name};
            if (a != b)
                masks.moves.emplace(std::move(a), std::move(b));
        }
        for (auto& d : p.drawings_) {
            if (!opposite.paths.contains(d.id))
                ensure(!d.document->modified(), "files.history_changed");
            if (!masks.moves.empty() && !d.pinned && !d.reference_only)
                masks.prepare(*d.document);
        }
        if (!masks.moves.empty())
            for (auto& [_, d] : p.withdrawn_)
                masks.prepare(*d.document);
        State current(p);
        auto from = slot(forward), to = slot(!forward);
        if (!targets.empty()) {
            for (auto& path : targets) {
                validate(path);
                compare(root / path, from / path);
            }
            cut_io::DirectoryStage stage(root);
            std::vector<fs::path> removed;
            std::vector<std::pair<fs::path, fs::path>> moves, install;
            for (auto& path : targets) {
                auto incoming = stage.root() / path;
                if (exists_at(to / path)) {
                    copy(to / path, incoming);
                    install.emplace_back(incoming, root / path);
                }
                if (exists_at(from / path)) {
                    removed.push_back(path);
                    if (!p.package_)
                        moves.emplace_back(root / path, stage.root() / ("old-" + std::to_string(moves.size()) + "-" +
                                                                        Production::new_id()));
                }
            }
            for (const auto& path : targets) {
                validate(path);
                compare(root / path, from / path);
            }
            if (p.package_)
                p.package_->publish(stage.root(), removed);
            else {
                moves.insert(moves.end(), install.begin(), install.end());
                transfer_native(moves, {}, nullptr, &stage);
            }
        }
        masks.apply();
        for (auto& item : opposite.drawings)
            item.document->path.swap(opposite.paths.at(item.id));
        p.drawings_.swap(opposite.drawings);
        p.image_files_.swap(opposite.images);
        p.sheet_images_.swap(opposite.sheets);
        p.catalogs_.swap(opposite.catalogs);
        if (mapping_changed)
            p.mappings_.swap(opposite.mappings);
        if (roles_changed) {
            p.track_roles_.swap(opposite.roles);
            ++p.version_revision_;
        }
        if (metadata_changed)
            p.metadata_ = std::move(opposite.metadata);
        if (media_changed) {
            const auto previous = p.media_.view_revision_;
            p.media_ = std::move(opposite.media);
            p.media_.view_revision_ = previous + 1;
        }
        if (std::ranges::find(p.drawings_, p.active_, &Drawing::id) == p.drawings_.end()) {
            p.active_ = opposite.active;
            p.blank_ = !p.active_;
        }
        ++p.mapping_generation_;
        if (opposite.saved)
            p.saved_mappings_ = p.mapping_generation_;
        p.check_displays();
        live_ids.swap(restored);
        opposite = std::move(current);
        forward = !forward;
    }
};
std::shared_ptr<ProjectFiles::History> ProjectFiles::start_history(const Project& p) {
    return std::make_shared<History>(p);
}
void ProjectFiles::seal_history(History& h, const Project& p) {
    h.seal(p);
}
void ProjectFiles::replay(History& h, Project& p) {
    h.exchange(p);
}

bool ProjectFiles::protected_name(const fs::path& name) {
    return managed(name) || (utf8(name).starts_with('.') && !cut_io::dot_artwork(utf8(name)));
}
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
            if (name == "__MACOSX" || file.is_symlink() ||
                (utf8(name).starts_with('.') && !(file.is_regular_file() && cut_io::dot_artwork(utf8(name)))))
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
    ensure(available(p) && p.sheet(), "files.need_sheet");
    ensure(!item.empty() && !item.has_root_path() && item.lexically_normal() == item && item != "." &&
               *item.begin() != ".." && !item.filename().empty(),
           "files.folder_error");
    for (const auto& part : item.parent_path())
        ensure(cut_io::component(utf8(part)) == part, "files.folder_error");
    ensure(cut_io::artwork_name(utf8(item.filename())) == item.filename(), "files.folder_error");
    ensure(!p.sheet_locked(), "timing.lockedSheet");
    const auto source = p.root_ / item;
    const auto& sheet = p.sheet()->data();
    SheetLinks result;
    result.revision = p.sheet()->content_revision();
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
                          if (request.history)
                              request.history->capture({file});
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
    if (request.action == Action::Unlink)
        return unlink(p, std::move(request));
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
    for (auto& item : p.media().all_tracks())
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
            if (request.history)
                request.history->capture({catalog});
            if (package)
                package->put(catalog, *result.catalog);
            else
                storage_detail::write_matching(catalog, *result.catalog,
                                               current.catalog.empty() ? nullptr : &current.catalog);
            return result;
        }
        const bool directory = !request.folder.empty();
        const auto name =
            directory ? cut_io::component(request.folder) : cut_io::artwork_name(utf8(request.source.filename()));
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
                alternative = cut_io::artwork_name(base + " (" + std::to_string(n) + ")" +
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
            if (request.history)
                request.history->capture({dest});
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
            auto imported = Project::read_input(incoming, options, {}, Project::InputKind::TrackFile);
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
        if (request.history)
            request.history->capture(
                {dest, ink ? brush::ink_path(dest) : fs::path{}, result.catalog ? catalog : fs::path{}});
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
namespace {
// A selection is always made in one pane. Resolve a descendant against the
// original roots just once so shifted names and swaps cannot cascade.
struct BatchPaths {
    fs::path parent;
    std::map<fs::path, std::size_t> slots;
    std::optional<std::size_t> find(const fs::path& file) const {
        if (file.empty())
            return {};
        auto rel = file.lexically_relative(parent);
        if (rel.empty())
            return {};
        auto it = slots.find(*rel.begin());
        if (it == slots.end())
            return {};
        return it->second;
    }
};
struct FileBatch {
    fs::path root, folder;
    BatchPaths paths;
    std::map<fs::path, Drawing> films;
    std::set<fs::path> working_images;
    std::map<fs::path, std::shared_ptr<const Bytes>> originals;
    std::map<fs::path, Bytes> catalogs;
    FilmNumbers occupied;
    Existing target;
    std::map<std::string, std::string> renamed;
    std::map<FilmTrack, FilmTrack> moved_tracks;
    std::optional<TrackRoles> moved_roles;
    std::map<fs::path, fs::path> media_links;
    fs::path manifest;
    Bytes media_bytes;
    std::vector<ExposureBinding> saved_links;
    ProjectMetadata metadata;
};
std::string portable_name(const fs::path& path) {
    const auto u = path.generic_u8string();
    return std::string(u.begin(), u.end());
}
void validate_relative(const fs::path& name, bool file = false) {
    ensure(!name.has_root_path() && name.lexically_normal() == name && (name.empty() || *name.begin() != ".."),
           "files.folder_error");
    for (const auto& component : file ? name.parent_path() : name)
        ensure(cut_io::component(utf8(component)) == component, "files.folder_error");
    if (file)
        ensure(cut_io::artwork_name(utf8(name.filename())) == name.filename(), "files.folder_error");
}
}  // namespace

std::future<ProjectFiles::Receipt> ProjectFiles::organize(Project& p, Change request) {
    ensure(available(p), "files.need_project");
    const bool remove = request.action == Action::Trash;
    const bool copy = request.action == Action::Copy;
    const bool rename = request.action == Action::Rename;
    if (request.items.empty())
        request.items.push_back({request.item, {}, request.expected});
    FileBatch batch;
    const auto root = batch.root = p.root_;
    validate_relative(request.directory);
    const auto folder = batch.folder = request.directory.empty() ? root : root / request.directory;
    const auto parent = request.items.front().from.parent_path();
    batch.paths.parent = parent.empty() ? root : root / parent;
    if (rename)
        ensure(request.directory == parent, "files.folder_error");
    if (!remove && !copy && !rename)
        ensure(request.directory != parent, "files.into_self");
    for (std::size_t i = 0; i < request.items.size(); ++i) {
        auto& item = request.items[i];
        validate_relative(item.from, true);
        ensure(!item.from.empty() && item.from.parent_path() == parent && !item.from.filename().empty(),
               "files.folder_error");
        const auto leaf = item.from.filename();
        ensure(!protected_name(leaf) && (!p.working_cut_ || item.from != "Inbetween"), "files.protected");
        ensure(batch.paths.slots.emplace(leaf, i).second, "files.duplicate");
        if (rename) {
            validate_relative(item.to, true);
            ensure(item.to.parent_path() == parent && !item.to.filename().empty() &&
                       !protected_name(item.to.filename()),
                   "files.protected");
        } else
            item.to = remove ? fs::path{} : request.directory / leaf;
        ensure(remove || !within(folder, root / item.from), "files.into_self");
    }
    auto affected = [&](const fs::path& path) { return batch.paths.find(path).has_value(); };
    ensure(!affected(p.sheet_path_) && !affected(p.production_path_) && !affected(p.metadata_.path()) &&
               !affected(p.source_),
           "files.protected");
    if (!copy) {
        // Embedded members have fixed Media/clip-N paths. Ordinary links
        // into the open cut can follow a move, even on inactive timelines.
        const auto& media = p.media();
        auto relocated = [&](const MediaClip& track) -> std::optional<fs::path> {
            const auto slot = batch.paths.find(track.file);
            if (!slot)
                return {};
            ensure(!remove && !track.embedded && !p.packed(), "files.referenced");
            const auto& item = request.items[*slot];
            return rebase(track.file, root / item.from, root / item.to);
        };
        for (const auto& track : media.all_tracks())
            (void)relocated(track);
        for (const auto& track : media.saved_)
            if (auto path = relocated(track))
                batch.media_links.emplace(track.file, std::move(*path));
        if (!batch.media_links.empty()) {
            ensure(!media.original_.empty() && !media.manifest_.empty() && !affected(media.manifest_) &&
                       within(media.manifest_, root),
                   "files.referenced");
            batch.media_bytes = media.original_;
            batch.manifest = media.manifest_;
        }
        for (const auto& page : p.pages_)
            if (page.score->sound_binding())
                ensure(!affected(page.score->sound_binding()->path), "files.referenced");
    }
    // All project and artwork access happens on the UI thread. The worker
    // checks immutable bytes and directory stamps immediately before publish.
    std::set<DrawingId> changing;
    std::set<std::tuple<int, std::string, std::string>> addresses;
    std::map<std::pair<ScoreBank, std::string>, std::set<std::string>> affected_numbers;
    for (const auto& d : p.drawings_) {
        const auto& path = d.document->path;
        if (remove)
            ensure(!affected(d.watched_file), "files.referenced");
        if (path.empty() && !d.pinned && d.bank && !d.track.empty()) {
            const auto intended = root / p.native_directory(d) / path_of(d.name);
            ensure(!affected(intended), "files.referenced");
            if (intended.parent_path() == folder)
                batch.target.files.insert(lower(intended.filename()));
        }
        if (d.picture && d.picture->bytes && !copy) {
            if (auto hit = batch.paths.find(d.picture->file)) {
                ensure(!remove, "files.referenced");
                const auto& change = request.items[*hit];
                auto dest = rebase(d.picture->file, root / change.from, root / change.to);
                ensure(lower(dest.extension()) == lower(d.picture->file.extension()), "files.invalid_name");
                batch.renamed.emplace(portable_name(d.picture->file.lexically_relative(root)),
                                      portable_name(dest.lexically_relative(root)));
                batch.originals.emplace(d.picture->file, d.picture->bytes);
                batch.working_images.insert(d.picture->file);
            }
        }
        auto found = batch.paths.find(path);
        if (!remove && path.parent_path() == folder && (copy || !found)) {
            batch.target.files.insert(ascii_lower(d.name));
            batch.target.labels.insert(number_key(d.number));
            batch.target.last = std::max(batch.target.last, d.position);
        }
        if (!remove && (!found || copy))
            batch.occupied.add(d);
        if (!found)
            continue;
        // Move the durable bytes, then redirect the same live Document.
        // Neither an open tab nor unsaved paint requires a forced save.
        ensure(!d.pinned && !d.relocating && !d.ink_mismatch, "files.referenced");
        if (remove || copy)
            ensure(!d.pending_registration && !d.document->modified() && !p.pending_relocations() &&
                       (!remove || p.active_ != d.id || p.blank_),
                   "files.referenced");
        batch.films.emplace(path, d);
        batch.originals.emplace(path, d.source_image ? d.source_image : d.document->data.original);
        if (remove && d.picture && d.picture->bytes)
            batch.renamed.emplace(portable_name(path.lexically_relative(root)), std::string{});
        if (!d.reference_only && !d.picture)
            batch.originals.emplace(brush::ink_path(path), d.ink_source);
        if (copy)
            continue;
        addresses.emplace(d.bank ? int(*d.bank) : -1, d.track, d.name);
        const auto& item = request.items[*found];
        const auto source = root / item.from;
        if (!remove) {
            auto dest = rebase(path, source, root / item.to);
            if (source != path) {
                const auto directory = dest.parent_path();
                FilmTrack before{d.bank, d.track};
                FilmTrack after{cut_io::drawing_bank(directory), utf8(directory.filename())};
                if (before != after)
                    batch.moved_tracks.emplace(std::move(before), std::move(after));
            }
            const auto& base = p.sheet_path_.empty() ? p.metadata_.path() : p.sheet_path_;
            if (!base.empty())
                batch.renamed.emplace(portable_name(path.lexically_relative(base.parent_path())),
                                      portable_name(dest.lexically_relative(base.parent_path())));
            // File names and sheet labels are independent. Keep the catalog
            // slot, live identity and even an explicit cross-bank binding.
            if (rename && source == path)
                continue;
        }
        changing.insert(d.id);
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived})
            if (!d.bank || d.bank == bank)
                affected_numbers[{bank, ascii_lower(d.track)}].insert(bank == ScoreBank::Derived ? number_key(d.number)
                                                                                                 : d.number);
    }
    if (!remove)
        batch.occupied.reserve(root, folder, batch.target.labels);
    if (remove && !addresses.empty())
        for (const auto& d : p.drawings_)
            if (d.document)
                visit_mask_sources(d.document->data, [&](const MaskSource& mask) {
                    if (mask.kind == MaskSource::Kind::Drawing)
                        ensure(!addresses.contains({mask.bank, mask.track, mask.drawing}), "files.referenced");
                });
    if (remove && !changing.empty()) {
        auto clear = [&](DrawingId id) { ensure(!changing.contains(id), "files.referenced"); };
        for (const auto& [_, id] : p.mappings_)
            if (id)
                clear(*id);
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
        for (std::size_t i = 0; i < p.timeline_count(); ++i)
            for (const auto& lane : p.timeline_drafts(i))
                for (auto [_, id] : lane.keys)
                    clear(id);
        ensure(!p.timing_uses(changing), "files.referenced");
    }
    std::map<Project::Binding, DrawingId> carried;
    if (!changing.empty() && p.sheet()) {
        auto matches = [&](const Project& sheets) {
            std::map<Project::Binding, DrawingId> links;
            for (const auto& page : sheets.pages_) {
                const auto& score = page.score->data();
                for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
                    const auto& rows = layers(score, bank);
                    for (std::size_t row = 0; row < rows.size(); ++row) {
                        const auto title = decode_native_preference_text(rows[row].name, p.encoding());
                        auto name = title;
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
                                const auto label = held_label(score, bank, row, f, p.encoding());
                                if (!label ||
                                    !matches->second.contains(bank == ScoreBank::Derived ? number_key(*label)
                                                                                         : *label) ||
                                    !checked.insert(*label).second)
                                    continue;
                                Project::Binding key{bank, row, title, *label};
                                const auto id = p.registered_film(key);
                                if (id && changing.contains(*id))
                                    links.emplace(std::move(key), *id);
                            }
                    }
                }
            }
            return links;
        };
        carried = matches(p);
        if (remove) {
            for (const auto& [key, id] : carried)
                ensure(p.mappings_.contains(key), "files.referenced");
            carried.clear();
        } else if (!p.metadata_.path().empty() && !p.original_sheet_.empty()) {
            // The file operation is durable immediately. Rebase the last
            // published sheet separately from any pending timing edits.
            const auto save_links = [&](const auto& old) {
                for (auto& [key, id] : old) {
                    const auto path = portable_name(p.drawing(id).document->path.lexically_relative(p.root_));
                    batch.saved_links.push_back(
                        {key.bank == ScoreBank::Primary, key.track, key.name, key.label, batch.renamed.at(path)});
                }
            };
            if (lower(p.sheet_path_.extension()) == ".sxf" &&
                (p.page_generation_ != p.saved_pages_ ||
                 std::ranges::any_of(p.pages_, [](const auto& page) { return page.score->modified(); }))) {
                Project stored;
                stored.set_sheet(decode_score(p.original_sheet_));
                stored.restore_timelines(p.metadata_.timelines_);
                save_links(matches(stored));
            } else {
                save_links(carried);
            }
        }
    }
    for (const auto& [dir, bytes] : p.catalogs_) {
        if (dir == batch.paths.parent || affected(dir))
            batch.catalogs.emplace(dir, bytes);
        if (!remove && dir == folder)
            batch.target.catalog = bytes;
    }
    for (const auto& track : p.media().all_tracks())
        if (track.file.parent_path() == folder)
            batch.target.files.insert(lower(track.file.filename()));
    if (!batch.renamed.empty())
        batch.metadata = p.metadata_;
    if (!batch.moved_tracks.empty() && !p.track_roles_.empty()) {
        auto roles = p.track_roles_;
        if (light_archive::move_tracks(roles, batch.moved_tracks))
            batch.moved_roles = std::move(roles);
    }
    return std::async(std::launch::async, [remove, copy, rename, root, folder, request = std::move(request),
                                           carried = std::move(carried), batch = std::move(batch), package = p.package_,
                                           options = p.options_]() mutable {
        Receipt result;
        result.root = root;
        result.action = request.action;
        result.carried = std::move(carried);
        result.moved_roles = std::move(batch.moved_roles);
        result.items = std::move(request.items);
        auto& items = result.items;
        const auto parent = batch.paths.parent;
        const auto enc = options.encoding;
        auto& target = batch.target;
        auto& occupied = batch.occupied;
        auto& catalogs = batch.catalogs;
        auto& originals = batch.originals;
        std::vector<FileTree> trees;
        std::set<fs::path> accompanying;
        auto validate = [&](bool prepare) {
            ensure(checked_folder(root, items.front().from.parent_path()) == parent);
            std::set<fs::path> files;
            for (const auto& child : fs::directory_iterator(parent))
                files.insert(child.path().filename());
            for (std::size_t i = 0; i < items.size(); ++i) {
                auto& item = items[i];
                ensure(files.contains(item.from.filename()), "files.source");
                const auto from = root / item.from;
                FileTree tree(from);
                const auto& entry = tree.entries.at(fs::path{});
                ensure(!item.expected || *item.expected == entry);
                if (rename && !entry.folder)
                    ensure(item.from.extension() == item.to.extension(), "files.extension");
                if (rename && entry.folder)
                    ensure(!utf8(item.to.filename()).starts_with('.'), "files.protected");
                const auto ink = brush::ink_path(from);
                if (!entry.folder && exists_at(ink)) {
                    ensure(regular(ink) && (lower(from.extension()) == ".dga" || lower(from.extension()) == ".cel"),
                           "files.referenced");
                    if (prepare)
                        accompanying.insert(from);
                    else
                        ensure(accompanying.contains(from));
                } else
                    ensure(!accompanying.contains(from));
                if (prepare)
                    trees.push_back(std::move(tree));
                else
                    ensure(tree.entries == trees[i].entries);
            }
            for (const auto& [path, bytes] : originals) {
                if (!bytes)
                    ensure(!exists_at(path));
                else
                    ensure(regular(path) && fs::file_size(path) == bytes->size() && read_file(path) == *bytes);
            }
            for (const auto& [dir, bytes] : catalogs)
                check_catalog(cut_io::catalog_file(dir), bytes);
            if (!catalogs.contains(parent))
                check_catalog(cut_io::catalog_file(parent), {});
            if (remove)
                return;
            ensure(checked_folder(root, request.directory) == folder);
            check_catalog(cut_io::catalog_file(folder), batch.target.catalog);
            auto used = target.files;
            std::set<fs::path> vacated;
            if (rename)
                for (const auto& item : items) {
                    vacated.insert(item.from.filename());
                    if (accompanying.contains(root / item.from))
                        vacated.insert(brush::ink_path(item.from.filename()));
                }
            for (const auto& child : fs::directory_iterator(folder)) {
                const auto leaf = child.path().filename();
                if (!vacated.contains(leaf))
                    used.insert(lower(leaf));
            }
            auto taken = [&](const fs::path& name) {
                return used.contains(lower(name)) || used.contains(lower(brush::ink_path(name)));
            };
            for (std::size_t i = 0; i < items.size(); ++i) {
                auto& item = items[i];
                auto name = item.to.filename();
                if (copy && prepare && taken(name)) {
                    const auto directory = trees[i].entries.at(fs::path{}).folder;
                    const auto base = utf8(directory ? name : name.stem());
                    const auto ext = directory ? std::string{} : utf8(name.extension());
                    for (std::size_t n = 2; taken(name); ++n)
                        name = cut_io::artwork_name(base + " (" + std::to_string(n) + ")" + ext);
                    item.to = request.directory / name;
                }
                ensure(!taken(name), "files.duplicate");
                used.insert(lower(name));
                if (accompanying.contains(root / item.from))
                    used.insert(lower(brush::ink_path(name)));
            }
        };
        validate(true);
        result.previous = items.front().from;
        result.relative = items.front().to;
        result.folder = trees.front().entries.at(fs::path{}).folder;
        std::vector<CatalogUpdate> updates;
        if (!batch.media_links.empty()) {
            // Change only the published link fields. Saving the live list
            // here would prematurely commit pending trims, gain or opacity.
            auto metadata = exchange::Json::from_msgpack(batch.media_bytes);
            for (auto& row : metadata.at("media")) {
                if (row.at("embed").get<bool>())
                    continue;
                auto source = path_of(row.at("file").get<std::string>());
                if (auto it = batch.media_links.find(source); it != batch.media_links.end()) {
                    row["file"] = utf8(it->second);
                    if (row.at("name") == utf8(source.filename()))
                        row["name"] = utf8(it->second.filename());
                }
            }
            const auto data = exchange::Json::to_msgpack(metadata);
            result.media_manifest.emplace(data.begin(), data.end());
            check_catalog(batch.manifest, batch.media_bytes);
            updates.push_back({batch.manifest, std::move(batch.media_bytes), *result.media_manifest});
        }
        auto record_change = [&](fs::path file, const Bytes& before, Bytes after) {
            if (before == after)
                return;
            result.catalogs.insert_or_assign(file.parent_path(), after);
            updates.push_back({std::move(file), before, std::move(after)});
        };
        std::map<fs::path, Bytes> suffixes;
        const auto& old_source = catalogs[parent];
        auto source_catalog = old_source.empty() ? CelFolderMetadata{} : decode_cel_folder_metadata(old_source);
        std::set<std::string> renamable;
        if (!copy) {
            for (const auto& item : items) {
                auto it = batch.films.find(root / item.from);
                if (it == batch.films.end() || !it->second.registration)
                    continue;
                const auto& d = it->second;
                auto slot = *d.registration;
                auto& record = source_catalog.records.at(slot);
                const auto parsed = cut_io::catalog_name(
                    {reinterpret_cast<const char*>(record.filename.data()), record.filename.size()}, parent, enc);
                ensure(ascii_lower(parsed.file) == lower(item.from.filename()) && text(record.number, enc) == d.number,
                       "files.catalog_conflict");
                if (rename) {
                    record.filename = encode_native_preference_text(utf8(item.to.filename()), enc);
                    renamable.insert(lower(item.to.filename()));
                } else {
                    suffixes.emplace(root / item.from, record.suffix);
                    result.erased_slots.insert(slot);
                }
            }
            for (auto it = result.erased_slots.rbegin(); it != result.erased_slots.rend(); ++it)
                source_catalog.records.erase(source_catalog.records.begin() + *it);
            if (!renamable.empty()) {
                std::set<std::string> names;
                for (const auto& row : source_catalog.records) {
                    const auto key = ascii_lower(text(row.filename, enc));
                    ensure(names.insert(key).second || !renamable.contains(key), "files.catalog_conflict");
                }
            }
        }
        auto next = target;
        if (rename)
            next.catalog = old_source.empty() ? Bytes{} : encode_cel_folder_metadata(source_catalog);
        else if (!result.erased_slots.empty())
            record_change(cut_io::catalog_file(parent), old_source, encode_cel_folder_metadata(source_catalog));
        auto saved_metadata = batch.metadata.original_;
        if (batch.metadata.remap_files(batch.renamed, batch.saved_links, batch.moved_tracks)) {
            result.metadata = std::move(batch.metadata);
            const auto& meta = *result.metadata;
            updates.push_back({meta.path(), Bytes(saved_metadata.begin(), saved_metadata.end()),
                               Bytes(meta.original_.begin(), meta.original_.end())});
        }
        std::map<fs::path, Existing> nested;
        auto register_one = [&](Existing& current, Drawing& d, const fs::path& leaf, bool keep,
                                const fs::path& original) {
            Receipt change;
            register_film(change, current, d, leaf, enc, keep);
            if (change.catalog) {
                if (auto suffix = suffixes.find(original); suffix != suffixes.end() && !suffix->second.empty()) {
                    auto raw = decode_cel_folder_metadata(*change.catalog);
                    raw.records.at(change.registration).suffix = suffix->second;
                    change.catalog = encode_cel_folder_metadata(raw);
                }
                current.catalog = std::move(*change.catalog);
            }
            current.labels.insert(number_key(d.number));
            current.last = std::max(current.last, d.position);
        };
        if (!remove) {
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto from = root / items[i].from, to = root / items[i].to;
                for (const auto& [path, info] : trees[i].entries) {
                    if (info.folder)
                        continue;
                    const auto source = path.empty() ? from : from / path;
                    // The original scan owns the exposure and CF06 slot.
                    // Moving its working CLIP must not register a second cel.
                    if (batch.working_images.contains(source))
                        continue;
                    const auto dest = path.empty() ? to : to / path;
                    const auto dir = dest.parent_path();
                    const auto bank = dir == root ? std::optional<ScoreBank>{} : cut_io::drawing_bank(dir);
                    const bool in_bank = dir != root && (bank || cut_io::reference_bank(dir));
                    const auto found = batch.films.find(source);
                    const bool film = found != batch.films.end();
                    const bool image = media::image_extension(source);
                    const bool native = lower(source.extension()) == ".dga" || lower(source.extension()) == ".cel";
                    if (copy && (image || native))
                        result.images.push_back(dest);
                    if (!film && !(image && (in_bank || (path.empty() && !next.catalog.empty()))) && !(copy && native))
                        continue;
                    if (!path.empty() && film && !copy) {
                        auto d = found->second;
                        const auto track = utf8(dir.filename());
                        if (d.bank != bank || d.track != track)
                            ensure(!occupied.conflicts(bank, track, d.number), "film.number_used");
                        d.bank = bank;
                        d.track = track;
                        occupied.add(d);
                        if (!in_bank && d.reference_only && !d.registration) {
                            const auto parent = source.parent_path();
                            auto [it, first] = nested.try_emplace(parent);
                            if (first) {
                                it->second.catalog = catalogs[parent];
                                check_catalog(cut_io::catalog_file(parent), it->second.catalog);
                            }
                            register_one(it->second, d, info.name, true, source);
                            result.relinked.emplace(d.id, std::move(d));
                        }
                        continue;
                    }
                    Drawing moved;
                    if (film && !copy)
                        moved = found->second;
                    else {
                        auto opened = Project::read_input(source, options, {}, Project::InputKind::TrackFile);
                        ensure(opened.drawings().size() == 1, "files.source");
                        moved = opened.drawings().front();
                        moved.document->path = dest;
                        if (!path.empty() && film) {
                            moved.registration = found->second.registration;
                            moved.position = found->second.position;
                            moved.number = found->second.number;
                        }
                    }
                    moved.name = utf8(dest.filename());
                    moved.track = dir == root ? "A" : utf8(dir.filename());
                    moved.bank = bank;
                    if (path.empty()) {
                        if (rename && film && moved.registration) {
                            // In-place filename changes do not recycle CF06 slots.
                            result.relinked.emplace(moved.id, std::move(moved));
                            continue;
                        }
                        moved.registration.reset();
                        moved.position = 0;
                        if (in_bank || film || !next.catalog.empty())
                            register_one(next, moved, dest.filename(), film && !copy, source);
                    }
                    if (!rename || !film)
                        ensure(!occupied.conflicts(moved.bank, moved.track, moved.number), "film.number_used");
                    occupied.add(moved);
                    if (film && !copy)
                        result.relinked.emplace(moved.id, std::move(moved));
                    else
                        result.discovered.push_back(std::move(moved));
                }
                if (copy)
                    for (const auto& [path, bytes] : catalogs)
                        if (within(path, from))
                            result.catalogs.emplace(rebase(path, from, to), bytes);
            }
            if (next.catalog != target.catalog)
                record_change(cut_io::catalog_file(folder), target.catalog, std::move(next.catalog));
            for (auto& [dir, updated] : nested) {
                auto& item = items.at(*batch.paths.find(dir));
                record_change(rebase(cut_io::catalog_file(dir), root / item.from, root / item.to), catalogs.at(dir),
                              std::move(updated.catalog));
            }
        }
        std::optional<TrashFolder> trash;
        fs::path bin;
        if (remove) {
            trash.emplace(package ? package->path().parent_path() : root);
            bin = trash->folder / (package ? package->path().filename() : root.filename());
            result.recovery = items.size() == 1 ? bin / items.front().from : bin / items.front().from.parent_path();
        }
        cut_io::DirectoryStage stage(root);
        std::vector<fs::path> retired;
        using Relocation = std::pair<fs::path, fs::path>;
        std::vector<Relocation> moves, install;
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            const auto from = root / item.from;
            const auto dest = remove ? bin / item.from : root / item.to;
            const auto staged = package ? (remove ? dest : stage.root() / item.to) : stage.root() / std::to_string(i);
            const bool ink = accompanying.contains(from);
            if (remove)
                fs::create_directories(dest.parent_path());
            if (package || copy) {
                fs::create_directories(staged.parent_path());
                trees[i].copy_to(staged);
                if (ink)
                    copy_source(brush::ink_path(from), brush::ink_path(staged));
            }
            if (!copy) {
                retired.push_back(item.from);
                if (ink)
                    retired.push_back(brush::ink_path(item.from));
            }
            if (!package) {
                if (!copy) {
                    moves.emplace_back(from, staged);
                    if (ink)
                        moves.emplace_back(brush::ink_path(from), brush::ink_path(staged));
                }
                install.emplace_back(staged, dest);
                if (ink)
                    install.emplace_back(brush::ink_path(staged), brush::ink_path(dest));
            }
        }
        if (package)
            for (const auto& update : updates) {
                auto file = stage.root() / update.file.lexically_relative(root);
                fs::create_directories(file.parent_path());
                write_file_atomic(file, update.after);
            }
        validate(false);
        if (request.history) {
            std::vector<fs::path> paths;
            for (const auto& item : items) {
                if (!copy)
                    paths.push_back(root / item.from);
                if (!remove)
                    paths.push_back(root / item.to);
                if (accompanying.contains(root / item.from)) {
                    if (!copy)
                        paths.push_back(brush::ink_path(root / item.from));
                    if (!remove)
                        paths.push_back(brush::ink_path(root / item.to));
                }
            }
            for (const auto& update : updates)
                paths.push_back(update.file);
            request.history->capture(std::move(paths));
        }
        if (result.metadata)
            for (auto& update : updates)
                if (update.file == result.metadata->path())
                    check_catalog(update.file, update.before);
        if (package)
            package->publish(stage.root(), retired);
        else {
            // Vacate all old names before installing any new ones. The same
            // reverse-order journal handles swaps, offsets and case-only edits.
            moves.insert(moves.end(), install.begin(), install.end());
            transfer_native(moves, updates, trash ? &*trash : nullptr, &stage);
        }
        if (trash) {
            const auto& item = items.size() > 1 || !accompanying.empty() ? trash->folder : result.recovery;
            if (request.history || (request.recycle && request.recycle(item)))
                result.recovery.clear();
            else
                trash->keep = true;
        }
        return result;
    });
}
void ProjectFiles::finish_organization(Project& p, Receipt& result) {
    const bool remove = result.action == Action::Trash;
    const bool copy = result.action == Action::Copy;
    const auto before = p.drawings_.size();
    BatchPaths paths;
    paths.parent = p.root_ / result.previous.parent_path();
    if (result.previous.parent_path().empty())
        paths.parent = p.root_;
    if (!copy)
        for (std::size_t i = 0; i < result.items.size(); ++i)
            paths.slots.emplace(result.items[i].from.filename(), i);
    auto target = [&](const fs::path& file) -> std::optional<fs::path> {
        auto found = paths.find(file);
        if (!found)
            return {};
        const auto& item = result.items[*found];
        return remove ? fs::path{} : rebase(file, p.root_ / item.from, p.root_ / item.to);
    };
    if (!remove && !copy) {
        MaskRelocation masks;
        for (const auto& d : p.drawings_) {
            auto dest = target(d.document->path);
            if (!dest)
                continue;
            const auto dir = dest->parent_path();
            const auto bank = dir == p.root_ ? std::optional<ScoreBank>{} : cut_io::drawing_bank(dir);
            const MaskRelocation::Address before{d.bank ? int(*d.bank) : -1, d.track, d.name};
            const auto update = result.relinked.find(d.id);
            const MaskRelocation::Address after{bank ? int(*bank) : -1, dir == p.root_ ? "A" : utf8(dir.filename()),
                                                update == result.relinked.end() ? d.name : update->second.name};
            if (before != after)
                masks.moves.emplace(before, after);
        }
        if (!masks.moves.empty()) {
            for (const auto& d : p.drawings_)
                if (!d.pinned && !d.reference_only)
                    masks.prepare(*d.document);
            for (const auto& [_, d] : p.withdrawn_)
                masks.prepare(*d.document);
            masks.apply();
        }
        for (auto& [key, id] : result.carried)
            p.mappings_.try_emplace(key, id);
        auto& media = p.media();
        auto rebase_links = [&](auto& tracks) {
            bool changed = false;
            for (auto& clip : tracks) {
                if (clip.embedded)
                    continue;
                if (auto path = target(clip.file)) {
                    if (clip.name == utf8(clip.file.filename()))
                        clip.name = utf8(path->filename());
                    clip.file = std::move(*path);
                    changed = true;
                }
            }
            return changed;
        };
        if (result.media_manifest) {
            media.original_ = std::move(*result.media_manifest);
            rebase_links(media.saved_);
        }
        if (rebase_links(media.tracks_))
            media.refresh();
    }
    if (remove) {
        std::erase_if(p.drawings_, [&](const Drawing& d) { return paths.find(d.document->path).has_value(); });
        if (p.active_ && std::ranges::find(p.drawings_, p.active_, &Drawing::id) == p.drawings_.end())
            p.active_ = p.drawings_.empty() ? DrawingId{} : p.drawings_.front().id;
    }
    bool moved_film = false;
    for (auto& d : p.drawings_) {
        if (auto updated = target(d.watched_file))
            d.watched_file = std::move(*updated);
        if (d.picture) {
            auto next = target(d.picture->file);
            if (!d.picture->bytes)
                if (auto move = target(d.document->path))
                    next = move->replace_extension(d.picture->file.extension());
            if (next) {
                auto picture = std::make_shared<PictureEdit>(*d.picture);
                picture->file = std::move(*next);
                d.picture = std::move(picture);
            }
        }
        auto& file = d.document->path;
        if (d.registration && file.parent_path() == paths.parent && !result.erased_slots.empty())
            *d.registration -= std::size_t(
                std::distance(result.erased_slots.begin(), result.erased_slots.lower_bound(*d.registration)));
        auto dest = target(file);
        if (!dest)
            continue;
        moved_film = true;
        file = std::move(*dest);
        if (auto relocated = result.relinked.find(d.id); relocated != result.relinked.end()) {
            const auto& update = relocated->second;
            d.name = update.name;
            d.registration = update.registration;
            d.number = update.number;
            d.position = update.position;
            if (d.registration)
                d.pending_registration = false;
        }
        d.bank = file.parent_path() == p.root_ ? std::optional<ScoreBank>{} : cut_io::drawing_bank(file.parent_path());
        d.track = file.parent_path() == p.root_ ? "A" : utf8(file.parent_path().filename());
    }
    for (auto& d : result.discovered) {
        if (!p.active_)
            p.active_ = d.id;
        p.drawings_.push_back(std::move(d));
    }
    std::erase_if(p.catalogs_, [&](const auto& pair) {
        auto dest = target(pair.first);
        if (!dest)
            return false;
        if (!remove)
            result.catalogs.emplace(*dest, pair.second);
        return true;
    });
    for (auto& [path, bytes] : result.catalogs)
        p.catalogs_[path] = std::move(bytes);
    if (result.metadata)
        p.metadata_ = std::move(*result.metadata);
    if (result.moved_roles) {
        p.track_roles_ = std::move(*result.moved_roles);
        ++p.version_revision_;
    }
    std::erase_if(p.image_files_, [&](const fs::path& file) {
        auto dest = target(file);
        if (!dest)
            return false;
        if (!remove)
            result.images.push_back(*dest);
        return true;
    });
    std::erase_if(p.sheet_images_, [&](const auto& page) { return paths.find(page.file).has_value(); });
    for (const auto& path : result.images)
        p.note_file(path);
    if (before != p.drawings_.size() || moved_film) {
        const bool saved = p.mapping_generation_ == p.saved_mappings_;
        ++p.mapping_generation_;
        if (saved)
            p.saved_mappings_ = p.mapping_generation_;
        p.check_displays();
    }
}
void ProjectFiles::finish(Project& p, Receipt result) {
    ensure(p.root_ == result.root && !result.conflict);
    if (result.action == Action::Unlink) {
        ensure(result.metadata && result.links && p.sheet() &&
                   result.links->revision == p.sheet()->content_revision() &&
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
