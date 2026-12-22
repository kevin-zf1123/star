#include "local_files.hpp"
#include "cut_io.hpp"
#include "labels.hpp"
#include "publish_directory.hpp"
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <algorithm>
#include <system_error>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace retas::studio {
namespace {
using Action = ProjectFiles::Action;
using Change = ProjectFiles::Change;
using Entry = ProjectFiles::Entry;
using Item = ProjectFiles::Item;
using Receipt = ProjectFiles::Receipt;
using Guard = LocalFiles::Guard;

void check(bool good, const char* reason = "files.changed") {
    if (!good)
        throw std::runtime_error(reason);
}
void directory(const fs::path& folder) {
    check(folder.is_absolute() && folder.lexically_normal() == folder && fs::is_directory(fs::symlink_status(folder)) &&
              fs::canonical(folder) == folder,
          "files.folder_error");
}
void path(const fs::path& item) {
    check(item.is_absolute() && item.lexically_normal() == item && item.has_filename() && item.filename() != "." &&
              item.filename() != "..",
          "files.folder_error");
    directory(item.parent_path());
}
bool within(const fs::path& file, const fs::path& parent) {
    auto relative = file.lexically_relative(parent);
    return !relative.empty() && *relative.begin() != "..";
}
void writable(const fs::path& item, const Guard& protected_paths) {
    path(item);
    for (const auto& p : protected_paths)
        if (!p.empty() && (within(item, p) || within(p, item)))
            throw std::runtime_error("files.open_project");
}
Entry entry(const fs::path& file) {
    auto type = fs::symlink_status(file);
    bool folder = fs::is_directory(type);
    check(folder || fs::is_regular_file(type), "files.source");
    return {file.filename(), folder, folder ? 0 : fs::file_size(file), fs::last_write_time(file)};
}
bool occupied(const fs::path& file) {
    return fs::symlink_status(file).type() != fs::file_type::not_found;
}
using Tree = std::map<fs::path, Entry>;
struct FileIdentity {
    std::uintmax_t device{}, number{};
    bool operator==(const FileIdentity&) const = default;
};
FileIdentity identity(const fs::path& file) {
#ifdef _WIN32
    auto handle =
        CreateFileW(file.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    check(handle != INVALID_HANDLE_VALUE);
    BY_HANDLE_FILE_INFORMATION info{};
    auto valid = GetFileInformationByHandle(handle, &info);
    CloseHandle(handle);
    check(valid && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT));
    return {info.dwVolumeSerialNumber, (std::uintmax_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow};
#else
    struct stat info{};
    check(!::lstat(file.c_str(), &info) && (S_ISREG(info.st_mode) || S_ISDIR(info.st_mode)));
    return {std::uintmax_t(info.st_dev), std::uintmax_t(info.st_ino)};
#endif
}
Tree inspect(const fs::path& file) {
    Tree tree;
    const auto root = entry(file);
    tree.emplace(fs::path{}, root);
    if (root.folder)
        for (const auto& child : fs::recursive_directory_iterator(file))
            tree.emplace(child.path().lexically_relative(file), entry(child.path()));
    return tree;
}
bool unchanged(const Tree& files, const Tree& original) {
    // Adding a child and undoing that action advances its parent's timestamp.
    // Require the same entire tree and exact file times before removing a copy.
    return std::ranges::equal(files, original, [](const auto& a, const auto& b) {
        return a.first == b.first && ((a.second.folder && b.second.folder) || a.second == b.second);
    });
}
void copy(const fs::path& from, const fs::path& to, const Tree& expected) {
    for (const auto& [relative, value] : expected) {
        const auto src = relative.empty() ? from : from / relative;
        const auto dst = relative.empty() ? to : to / relative;
        check(entry(src) == value);
        if (value.folder)
            check(fs::create_directory(dst), "files.write");
        else
            check(fs::copy_file(src, dst), "files.write");
    }
    check(inspect(from) == expected);
}
// Always vacate all source names first. This also handles case-only renames
// and overlapping sequences. Never replace an item that arrived since scan.
void transfer(std::span<const Item> files) {
    check(!files.empty());
    const auto parent = files.front().from.parent_path();
    cut_io::DirectoryStage stage(parent);
    std::vector<fs::path> slots;
    std::set<fs::path> unique;
    for (const auto& item : files) {
        check(item.from.parent_path() == parent && unique.insert(item.from).second);
        path(item.from);
        path(item.to);
        check(item.expected && entry(item.from) == *item.expected);
        if (item.expected->folder)
            check(!within(item.to.parent_path(), item.from), "files.folder_error");
        slots.push_back(stage.root() / std::to_string(slots.size()));
    }
    std::size_t taken{}, installed{};
    try {
        for (; taken < files.size(); ++taken) {
            const auto& item = files[taken];
            check(entry(item.from) == *item.expected);
            cut_io::move_new(item.from, slots[taken]);
        }
        for (; installed < files.size(); ++installed) {
            const auto& to = files[installed].to;
            check(!occupied(to), "files.duplicate");
            cut_io::move_new(slots[installed], to);
        }
    } catch (...) {
        bool failed = false;
        auto recover = [&](const auto& from, const auto& to) {
            try {
                cut_io::move_new(from, to);
            } catch (...) {
                failed = true;
            }
        };
        while (installed) {
            --installed;
            recover(files[installed].to, slots[installed]);
        }
        while (taken) {
            --taken;
            recover(slots[taken], files[taken].from);
        }
        if (failed) {
            stage.retain();
            throw std::runtime_error("files.rollback");
        }
        throw;
    }
}
std::shared_ptr<cut_io::DirectoryStage> temporary(const fs::path& parent) {
    auto result = std::make_shared<cut_io::DirectoryStage>(parent);
#ifndef _WIN32
    fs::permissions(result->root(), fs::perms::owner_all, fs::perm_options::replace);
#endif
    return result;
}
std::shared_ptr<cut_io::DirectoryStage> session_bin(const fs::path& parent) {
    std::error_code ec;
    auto temp = fs::temp_directory_path(ec);
    if (!ec)
        temp = fs::canonical(temp, ec);
#ifdef _WIN32
    const bool same_device = !ec && temp.root_name() == parent.root_name();
#else
    struct stat from{}, to{};
    const bool same_device =
        !ec && !::stat(temp.c_str(), &from) && !::stat(parent.c_str(), &to) && from.st_dev == to.st_dev;
#endif
    return temporary(same_device && !within(temp, parent) ? temp : parent);
}
fs::path alternative(const fs::path& original, bool folder, const std::set<std::string>& planned) {
    const auto stem = utf8(folder ? original.filename() : original.stem());
    const auto ext = folder ? std::string{} : utf8(original.extension());
    for (unsigned n = 2; n <= 100000; ++n) {
        auto name = stem + " (" + std::to_string(n) + ")" + ext;
        auto other = original.parent_path() / cut_io::component(name);
        if (!planned.contains(ascii_lower(name)) && !occupied(other))
            return other;
    }
    throw std::runtime_error("files.duplicate");
}
}  // namespace

class LocalFileHistory {
public:
    // A unique, same-volume staging directory keeps the original resource
    // forks, file IDs and permissions alive until undo is no longer possible.
    std::shared_ptr<cut_io::DirectoryStage> bin;
    std::shared_ptr<void> access;
    std::vector<Item> next;
    std::vector<FileIdentity> objects;
    std::vector<Tree> contents;
    bool additions{};
};

std::future<std::vector<Entry>> LocalFiles::list(fs::path dir, std::shared_ptr<void> access) {
    return std::async(std::launch::async, [dir = std::move(dir), access = std::move(access)] {
        (void)access;
        directory(dir);
        std::vector<Entry> rows;
        for (const auto& child : fs::directory_iterator(dir)) {
            const auto name = utf8(child.path().filename());
            if (name.starts_with('.') && !cut_io::dot_artwork(name))
                continue;
            std::error_code ec;
            const auto type = child.symlink_status(ec);
            if (ec || (!fs::is_directory(type) && !fs::is_regular_file(type)))
                continue;
            try {
                rows.push_back(entry(child.path()));
            } catch (const fs::filesystem_error&) {
                // A file can disappear while its parent is enumerated.
            }
        }
        std::ranges::sort(rows, [](const auto& a, const auto& b) {
            return a.folder != b.folder ? a.folder : number_less(utf8(a.name), utf8(b.name));
        });
        return rows;
    });
}
std::future<Receipt> LocalFiles::write(Change change, Guard protected_paths, bool history) {
    return std::async(std::launch::async, [c = std::move(change), guard = std::move(protected_paths),
                                           history]() mutable {
        Receipt result;
        result.action = c.action;
        const bool folder = c.action == Action::Add && !c.folder.empty();
        const bool rename = c.action == Action::Rename;
        const bool remove = c.action == Action::Trash;
        const bool copy_files = c.action == Action::Copy || (c.action == Action::Add && !folder);
        check(!c.drawing && c.action != Action::Unlink && handles(c), "files.folder_error");
        if (!remove)
            directory(c.directory);
        if (folder) {
            check(c.source.empty() && c.items.empty() && c.folder.size() <= 255, "files.invalid_name");
            c.items.push_back({{}, c.directory / cut_io::component(c.folder)});
        } else if (c.action == Action::Add) {
            check(c.items.empty() && c.source.is_absolute() && c.source.has_filename());
            c.source = fs::canonical(c.source.parent_path()) / c.source.filename();
            path(c.source);
            c.items.push_back({c.source, {}, entry(c.source)});
        }
        check(!c.items.empty(), "files.source");
        auto journal = std::make_shared<LocalFileHistory>();
        journal->access = c.lease;
        journal->additions = folder || copy_files;
        std::set<std::string> used;
        std::vector<Tree> sources;
        const auto source_parent = c.items.front().from.parent_path();
        if (remove) {
            directory(source_parent);
            if (history) {
                journal->bin = session_bin(source_parent);
            } else {
                const auto trash = source_parent / ".STAR-Trash";
                if (!fs::create_directory(trash))
                    directory(trash);
                journal->bin = temporary(trash);
            }
        }
        for (auto& item : c.items) {
            if (!folder) {
                path(item.from);
                check(item.from.parent_path() == source_parent && item.expected && entry(item.from) == *item.expected);
                if (!copy_files)
                    writable(item.from, guard);
                if (remove) {
                    item.to = journal->bin->root() / item.from.filename();
                } else if (rename) {
                    check(c.directory == source_parent && item.to.parent_path() == c.directory &&
                              item.from != item.to &&
                              (item.expected->folder || item.to.extension() == item.from.extension()) &&
                              cut_io::artwork_name(utf8(item.to.filename())) == item.to.filename(),
                          "files.invalid_name");
                } else {
                    item.to = c.directory / item.from.filename();
                    if (item.expected->folder)
                        check(!within(c.directory, item.from), "files.folder_error");
                    if (occupied(item.to) || used.contains(ascii_lower(utf8(item.to.filename())))) {
                        auto other = alternative(item.to, item.expected->folder, used);
                        if (c.choice == ProjectFiles::Choice::Ask) {
                            result.conflict = ProjectFiles::Conflict{item.to.filename(), other.filename(), false};
                            return result;
                        }
                        check(c.choice == ProjectFiles::Choice::KeepBoth, "files.duplicate");
                        item.to = std::move(other);
                    }
                }
            }
            if (!remove)
                writable(item.to, guard);
            check(used.insert(ascii_lower(utf8(item.to.filename()))).second, "files.duplicate");
            if (copy_files)
                sources.push_back(inspect(item.from));
        }

        result.root = remove ? source_parent : c.directory;
        result.previous = c.items.front().from;
        if (!remove)
            result.relative = c.items.front().to;
        result.folder = folder;
        result.items = c.items;
        if (remove)
            for (auto& item : result.items)
                item.to.clear();

        // Finish all potentially expensive copies before publishing any
        // visible names. The source of an external drop is never moved.
        auto moves = c.items;
        std::shared_ptr<cut_io::DirectoryStage> stage;
        if (journal->additions) {
            stage = temporary(c.directory);
            for (std::size_t i = 0; i < moves.size(); ++i) {
                auto& item = moves[i];
                auto scratch = stage->root() / item.to.filename();
                if (folder)
                    check(fs::create_directory(scratch), "files.write");
                else
                    copy(item.from, scratch, sources[i]);
                item.from = scratch;
                item.expected = entry(scratch);
                if (history)
                    journal->contents.push_back(inspect(scratch));
            }
        }
        if (history) {
            journal->next.reserve(moves.size());
            for (const auto& item : moves) {
                journal->objects.push_back(identity(item.from));
                auto expected = *item.expected;
                expected.name = item.to.filename();
                journal->next.push_back({item.to, journal->additions ? fs::path{} : item.from, expected});
            }
            result.local_history = journal;
        }
        if (remove && !history)
            result.recovery = moves.size() == 1 ? moves.front().to : journal->bin->root();
        try {
            transfer(moves);
        } catch (...) {
            if (journal->bin) {
                std::error_code ec;
                if (!fs::is_empty(journal->bin->root(), ec) || ec)
                    journal->bin->retain();
            }
            throw;
        }
        if (remove && !history) {
            // Never let a failed platform trash call become a permanent delete.
            if (c.recycle && c.recycle(result.recovery))
                result.recovery.clear();
            else
                journal->bin->retain();
        }
        return result;
    });
}
std::vector<Item> LocalFiles::replay(LocalFileHistory& edit, const Guard& guard) {
    check(!edit.next.empty(), "files.history_changed");
    auto files = edit.next;
    if (edit.additions && !edit.bin) {
        auto dest = files.front().from.parent_path();
        directory(dest);
        edit.bin = session_bin(dest);
    }
    std::vector<Item> visible, reverse;
    for (std::size_t i = 0; i < files.size(); ++i) {
        auto& op = files[i];
        if (op.to.empty())
            op.to = edit.bin->root() / op.from.filename();
        const bool from_bin = edit.bin && op.from.parent_path() == edit.bin->root();
        const bool to_bin = edit.bin && op.to.parent_path() == edit.bin->root();
        if (!from_bin)
            writable(op.from, guard);
        if (!to_bin)
            writable(op.to, guard);
        auto current = entry(op.from);
        check(identity(op.from) == edit.objects.at(i) &&
                  ((current.folder && op.expected->folder) || current == *op.expected),
              "files.history_changed");
        op.expected = std::move(current);
        if (edit.additions)
            check(unchanged(inspect(op.from), edit.contents.at(i)), "files.history_changed");
        auto after = *op.expected;
        after.name = op.to.filename();
        reverse.push_back({op.to, op.from, after});
        visible.push_back({from_bin ? fs::path{} : op.from, to_bin ? fs::path{} : op.to, op.expected});
    }
    transfer(files);
    edit.next = std::move(reverse);
    return visible;
}
}  // namespace retas::studio
