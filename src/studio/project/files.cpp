#include "../../platform/publish_file.hpp"
#ifdef __ANDROID__
#include <sys/stat.h>
#endif
#include "files.hpp"
#include "cut_io.hpp"
#include "labels.hpp"
#include "package.hpp"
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
           key.ends_with(".mn6") || key == "retas-studio.msgpack";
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
    return cut_io::catalog_text({reinterpret_cast<const char*>(bytes.data()),bytes.size()},enc);
}
void register_film(
    Receipt& result, Existing& current, Drawing& drawing, const fs::path& original, NativePreferenceEncoding enc) {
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
    drawing.number = available_number(original, current, enc);
    add_record(result, current, drawing, enc);
}
} // namespace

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
            if (file.is_directory())
                rows.push_back({name, true});
            else if (file.is_regular_file())
                rows.push_back({name, false, file.file_size()});
        }
        std::ranges::sort(rows, [](auto& a, auto& b) {
            if (a.folder != b.folder)
                return a.folder;
            return number_less(utf8(a.name), utf8(b.name));
        });
        return rows;
    });
}

std::future<ProjectFiles::Receipt> ProjectFiles::write(Project& p, Change request) {
    ensure(!p.requires_package_copy(), "star.changed");
    std::optional<Drawing> edited;
    if (request.drawing) {
        edited = p.drawing(request.drawing);
        ensure(!edited->pinned, "film.pinned");
        ensure(can_number(p, *edited), "files.need_project");
        const auto& label = request.number;
        ensure(!label.empty() && !label.starts_with("SYMBOL_") &&
                   label.find_first_not_of(" \t") != std::string::npos &&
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
    return std::async(
        std::launch::async,
        [request = std::move(request),
         current = std::move(current),
         root = p.root_,
         package = p.package_,
         options = p.options_,
         edited = std::move(edited),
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
                    auto name=cut_io::catalog_name({reinterpret_cast<const char*>(record.filename.data()),
                                                    record.filename.size()},folder,enc);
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
                    storage_detail::write_matching(
                        catalog, *result.catalog, current.catalog.empty() ? nullptr : &current.catalog);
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
                return occupied.contains(lower(leaf)) || current.files.contains(lower(leaf)) ||
                       exists_at(folder / leaf) || occupied.contains(lower(brush::ink_path(leaf)));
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
                                         !current.files.contains(lower(existing)) &&
                                         !fs::equivalent(file, request.source);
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
            const bool track =
                folder != root && (bank || cut_io::reference_bank(folder) || !current.catalog.empty());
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
                        storage_detail::write_matching(
                            catalog, *result.catalog, current.catalog.empty() ? nullptr : &current.catalog);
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
void ProjectFiles::finish(Project& p, Receipt result) {
    ensure(p.root_ == result.root && !result.conflict);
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
} // namespace retas::studio
