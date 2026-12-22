#include "gallery.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/brush/archive.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <set>

namespace retas::studio::media {
namespace {
using Json = nlohmann::ordered_json;
void check(bool ok) {
    if (!ok)
        throw std::runtime_error("reference.library_error");
}
bool safe(const fs::path& path) {
    auto s = utf8(path);
    return !s.empty() && s.find('\0') == s.npos && path == path.filename() && !path.has_root_path() &&
           s.find_first_of("/\\:") == s.npos && image_extension(path);
}
bool component_name(std::string_view name) {
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\") == name.npos &&
           !std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; }) &&
           name.find_first_not_of(' ') != name.npos;
}
bool folder_name(std::string_view name) {
    if (name.size() > 2048)
        return false;
    for (int n = 0; n < 64; ++n) {
        auto slash = name.find('/');
        if (!component_name(name.substr(0, slash)))
            return false;
        if (slash == name.npos)
            return true;
        name.remove_prefix(slash + 1);
    }
    return false;
}
fs::path collection(const fs::path& root, std::uint64_t id) {
    return root / ("item-" + std::to_string(id));
}
void discard_owned(const fs::path& root, const ReferenceRecord& item) noexcept {
    if (!item.stored)
        return;
    try {
        auto folder = collection(root, item.id);
        if (folder != item.file.parent_path() || fs::is_symlink(root) || fs::is_symlink(folder))
            return;
        std::error_code ec;
        fs::remove(item.file, ec);
        fs::remove(brush::ink_path(item.file), ec);
        fs::remove(folder, ec);
    } catch (...) {
    }
}
}  // namespace
Gallery Gallery::open(const fs::path& dir) {
    check(!dir.empty());
    Gallery out;
    out.root_ = fs::absolute(dir).lexically_normal() / "References";
    auto file = out.root_ / "index.msgpack";
    check(!fs::is_symlink(out.root_) && !fs::is_symlink(file));
    if (!fs::exists(file))
        return out;
    out.original_ = read_file(file);
    auto j = Json::from_msgpack(out.original_);
    check(j.at("version") == 1 && j.at("items").is_array() && j.at("next").is_number_unsigned());
    out.next_ = j.at("next");
    std::set<std::string> folders;
    if (j.contains("folders")) {
        out.folders_ = j.at("folders").get<std::vector<std::string>>();
        for (const auto& name : out.folders_)
            check(folder_name(name) && folders.insert(name).second);
    }
    std::set<std::uint64_t> seen;
    for (const auto& row : j.at("items")) {
        ReferenceRecord item;
        check(row.at("id").is_number_unsigned());
        item.id = row.at("id");
        check(item.id > 0 && item.id < out.next_ && seen.insert(item.id).second);
        item.name = row.at("name").get<std::string>();
        check(!item.name.empty() && item.name.find('\0') == std::string::npos);
        item.folder = row.value("folder", std::string{});
        check(item.folder.empty() || folders.contains(item.folder));
        item.albums = row.value("albums", std::vector<std::string>{});
        std::set<std::string> unique{item.folder};
        for (auto& name : item.albums)
            check(folders.contains(name) && unique.insert(name).second);
        item.stored = row.at("stored").get<bool>();
        auto path = path_of(row.at("path").get<std::string>());
        if (item.stored) {
            check(safe(path));
            item.file = collection(out.root_, item.id) / path;
        } else {
            check(path.is_absolute() && image_extension(path) && utf8(path).find('\0') == std::string::npos);
            item.file = std::move(path);
            if (row.contains("bookmark")) {
                const auto& b = row.at("bookmark").get_binary();
                item.locator.assign(b.begin(), b.end());
            }
        }
        out.entries_.push_back(std::move(item));
    }
    return out;
}
const ReferenceRecord* Gallery::find(std::uint64_t id) const {
    auto it = std::ranges::find(entries_, id, &ReferenceRecord::id);
    return it == entries_.end() ? nullptr : &*it;
}
void Gallery::publish() {
    check(!root_.empty() && !fs::is_symlink(root_) && !fs::is_symlink(root_ / "index.msgpack"));
    fs::create_directories(root_);
    auto items = Json::array();
    for (auto& item : entries_) {
        Json row = {{"id", item.id},
                    {"name", item.name},
                    {"stored", item.stored},
                    {"path", utf8(item.stored ? item.file.filename() : item.file)}};
        if (!item.folder.empty())
            row["folder"] = item.folder;
        if (!item.albums.empty())
            row["albums"] = item.albums;
        if (!item.locator.empty())
            row["bookmark"] = Json::binary({item.locator.begin(), item.locator.end()});
        items.push_back(std::move(row));
    }
    Json index = {{"version", 1}, {"next", next_}, {"items", std::move(items)}};
    if (!folders_.empty())
        index["folders"] = folders_;
    auto b = Json::to_msgpack(index);
    Bytes next(b.begin(), b.end());
    storage_detail::write_matching(root_ / "index.msgpack", next, original_.empty() ? nullptr : &original_);
    original_.swap(next);
}
LibraryImage Gallery::load(std::uint64_t id) const {
    auto* item = find(id);
    check(item != nullptr);
    if (item->stored)
        check(!fs::is_symlink(item->file.parent_path()) && !fs::is_symlink(item->file));
    auto path = resolve(item->file, item->locator);
    return {subview_image(path.file), id};
}
ReferenceRecord Gallery::prepare_file(const fs::path& path, bool copy, const std::string& folder) {
    check(!root_.empty() && image_extension(path) && next_ && next_ != UINT64_MAX);
    if (!fs::is_regular_file(path))
        throw std::runtime_error("reference.missing");
    ReferenceRecord record{next_++, utf8(path.filename()), path, copy, folder};
    if (!copy) {
        record.locator = bookmark(path);
        return record;
    }
    check(!fs::is_symlink(root_));
    fs::create_directories(root_);
    auto parent = collection(root_, record.id);
    while (!fs::create_directory(parent)) {
        check(next_ != UINT64_MAX);
        record.id = next_++;
        parent = collection(root_, record.id);
    }
    record.file = parent / path_of("source" + utf8(path.extension()));
    try {
        const auto stamp = fs::last_write_time(path);
        const auto length = fs::file_size(path);
        check(fs::copy_file(path, record.file));
        if (fs::is_regular_file(fs::symlink_status(brush::ink_path(path))))
            check(fs::copy_file(brush::ink_path(path), brush::ink_path(record.file)));
        check(fs::last_write_time(path) == stamp && fs::file_size(record.file) == length);
        return record;
    } catch (...) {
        discard_owned(root_, record);
        throw;
    }
}
LibraryImage Gallery::import_file(const fs::path& file, bool copy, std::uint64_t replace, std::string folder) {
    const auto path = fs::absolute(file).lexically_normal();
    if (replace) {
        const auto* previous = find(replace);
        check(previous);
        folder = previous->folder;
    }
    check(folder.empty() || std::ranges::find(folders_, folder) != folders_.end());
    if (!copy && !replace)
        for (const auto& item : entries_)
            if (!item.stored && item.file == path && item.folder == folder)
                return load(item.id);
    Gallery next = *this;
    auto record = next.prepare_file(path, copy, folder);
    try {
        auto image = subview_image(record.file);
        std::optional<ReferenceRecord> old;
        if (replace) {
            auto it = std::ranges::find(next.entries_, replace, &ReferenceRecord::id);
            old = *it;
            record.albums = it->albums;
            *it = record;
        } else
            next.entries_.push_back(record);
        next.publish();
        *this = std::move(next);
        if (old)
            discard_owned(root_, *old);
        return {std::move(image), record.id};
    } catch (...) {
        discard_owned(root_, record);
        throw;
    }
}
namespace {
bool child_of(std::string_view folder, std::string_view parent) {
    return folder.size() > parent.size() && folder.starts_with(parent) && folder[parent.size()] == '/';
}
std::string parent_of(std::string_view folder) {
    auto slash = folder.rfind('/');
    return slash == folder.npos ? std::string{} : std::string(folder.substr(0, slash));
}
void unique_folders(ReferenceRecord& item) {
    std::set<std::string> seen{item.folder};
    std::erase_if(item.albums, [&](const auto& name) { return name.empty() || !seen.insert(name).second; });
    if (item.folder.empty() && !item.albums.empty()) {
        item.folder = item.albums.front();
        item.albums.erase(item.albums.begin());
    }
}
}  // namespace
void Gallery::add_folder(const std::string& folder) {
    add_folder(folder, {});
}
void Gallery::add_folder(const std::string& folder, std::span<const std::uint64_t> ids) {
    auto parent = parent_of(folder);
    if (!folder_name(folder) || std::ranges::find(folders_, folder) != folders_.end() ||
        (!parent.empty() && std::ranges::find(folders_, parent) == folders_.end()))
        throw std::invalid_argument("browser.bad_folder");
    auto next = *this;
    next.folders_.push_back(folder);
    for (auto id : ids) {
        auto it = std::ranges::find(next.entries_, id, &ReferenceRecord::id);
        check(it != next.entries_.end());
        it->folder = folder;
        unique_folders(*it);
    }
    next.publish();
    *this = std::move(next);
}
void Gallery::move_to(std::uint64_t id, const std::string& folder) {
    move_to(std::array{id}, folder);
}
void Gallery::move_to(std::span<const std::uint64_t> ids, const std::string& folder, bool also,
                      const std::string& from) {
    check(folder.empty() || std::ranges::find(folders_, folder) != folders_.end());
    auto next = *this;
    for (auto id : ids) {
        auto it = std::ranges::find(next.entries_, id, &ReferenceRecord::id);
        check(it != next.entries_.end());
        auto& item = *it;
        if (also && !folder.empty() && !item.folder.empty())
            item.albums.push_back(folder);
        else if (!from.empty() && from != item.folder) {
            std::erase(item.albums, from);
            if (!folder.empty())
                item.albums.push_back(folder);
        } else
            item.folder = folder;
        unique_folders(item);
    }
    next.publish();
    *this = std::move(next);
}
void Gallery::rename(std::uint64_t id, const std::string& name) {
    auto next = *this;
    auto it = std::ranges::find(next.entries_, id, &ReferenceRecord::id);
    if (it == next.entries_.end() || !component_name(name))
        throw std::invalid_argument("browser.bad_folder");
    auto title = path_of(name);
    if (title.extension() != it->file.extension())
        title += it->file.extension();
    it->name = utf8(title);
    next.publish();
    *this = std::move(next);
}
void Gallery::move_folder(const std::string& folder, const std::string& target, const std::string& before) {
    auto parent = parent_of(target);
    auto contains = [&](const std::string& n) { return std::ranges::find(folders_, n) != folders_.end(); };
    if (!contains(folder) || !folder_name(target) || child_of(target, folder) ||
        (folder != target && contains(target)) || (!parent.empty() && !contains(parent)) ||
        (!before.empty() &&
         (!contains(before) || child_of(before, folder) || before == folder || parent_of(before) != parent)))
        throw std::invalid_argument("browser.bad_folder");
    auto next = *this;
    auto transform = [&](std::string& n) {
        if (n == folder || child_of(n, folder)) {
            n.replace(0, folder.size(), target);
            if (!folder_name(n))
                throw std::invalid_argument("browser.bad_folder");
            return true;
        }
        return false;
    };
    for (auto& r : next.entries_) {
        transform(r.folder);
        for (auto& n : r.albums)
            transform(n);
    }
    if (before.empty() && parent == parent_of(folder) && target != folder) {
        for (auto& n : next.folders_)
            transform(n);
    } else {
        std::vector<std::string> changed;
        std::erase_if(next.folders_, [&](const auto& n) {
            auto name = n;
            if (!transform(name))
                return false;
            changed.push_back(std::move(name));
            return true;
        });
        auto slot = std::ranges::find(next.folders_, before);
        next.folders_.insert(slot, changed.begin(), changed.end());
    }
    next.publish();
    *this = std::move(next);
}
void Gallery::dissolve(const std::string& folder) {
    auto next = *this;
    check(std::erase(next.folders_, folder) > 0);
    const auto parent = parent_of(folder);
    auto lower = [&](std::string& n) {
        if (n == folder)
            n = parent;
        else if (child_of(n, folder))
            n.replace(0, folder.size() + 1, parent.empty() ? "" : parent + "/");
    };
    std::set<std::string> names;
    for (auto& n : next.folders_) {
        lower(n);
        if (!names.insert(n).second)
            throw std::invalid_argument("browser.bad_folder");
    }
    for (auto& r : next.entries_) {
        lower(r.folder);
        for (auto& n : r.albums)
            lower(n);
        unique_folders(r);
    }
    next.publish();
    *this = std::move(next);
}
Gallery Gallery::relocated(const fs::path& directory, bool copy) const {
    auto destination = Gallery::open(directory);
    auto root = destination.root_;
    if (root_ == root)
        return *this;
    if (!destination.original_.empty())
        return destination;
    if (!copy || root_.empty()) {
        destination.publish();
        return destination;
    }
    // The chosen parent is not owned by STAR. Only create our own catalog
    // and its private item directories. Never copy linked artwork or scan
    // unrelated contents in either parent.
    destination.next_ = next_;
    destination.folders_ = folders_;
    std::vector<fs::path> created;
    try {
        fs::create_directories(root);
        for (auto& r : entries_) {
            auto item = r;
            if (r.stored) {
                auto folder = collection(root, r.id);
                check(!fs::is_symlink(r.file.parent_path()) && fs::is_regular_file(fs::symlink_status(r.file)));
                check(fs::create_directory(folder));
                created.push_back(folder);
                item.file = folder / r.file.filename();
                auto transfer = [&](const fs::path& src, const fs::path& dst) {
                    const auto stamp = fs::last_write_time(src);
                    check(fs::is_regular_file(fs::symlink_status(src)) && fs::copy_file(src, dst));
                    created.push_back(dst);
                    check(fs::last_write_time(src) == stamp && fs::file_size(dst) == fs::file_size(src));
                };
                transfer(r.file, item.file);
                if (fs::exists(brush::ink_path(r.file)))
                    transfer(brush::ink_path(r.file), brush::ink_path(item.file));
            }
            destination.entries_.push_back(std::move(item));
        }
        if (!original_.empty())
            check(read_file(root_ / "index.msgpack") == original_);
        destination.publish();
    } catch (...) {
        std::error_code ec;
        for (auto i = created.rbegin(); i != created.rend(); ++i)
            fs::remove(*i, ec);
        throw;
    }
    return destination;
}
std::string Gallery::import_folder(const fs::path& directory, bool copy) {
    auto dir = fs::canonical(directory);
    check(fs::is_directory(dir));
    auto base = utf8(dir.filename());
    if (!folder_name(base))
        throw std::invalid_argument("browser.bad_folder");
    auto name = base;
    for (std::size_t i = 2; std::ranges::find(folders_, name) != folders_.end(); ++i)
        name = base + " (" + std::to_string(i) + ")";
    std::vector<fs::path> files;
    std::set<std::string> children;
    for (auto it = fs::recursive_directory_iterator(dir); it != fs::recursive_directory_iterator{}; ++it) {
        const auto& entry = *it;
        if (entry.is_symlink() || utf8(entry.path().filename()).starts_with('.') || entry.path() == root_) {
            it.disable_recursion_pending();
            continue;
        }
        if (entry.is_directory()) {
            auto relative = entry.path().lexically_relative(dir).generic_u8string();
            auto child = name + "/" + std::string(relative.begin(), relative.end());
            if (!folder_name(child))
                throw std::invalid_argument("browser.bad_folder");
            children.insert(std::move(child));
        } else if (entry.is_regular_file() && image_extension(entry.path()))
            files.push_back(entry.path());
    }
    if (files.empty())
        throw std::invalid_argument("browser.no_files");
    std::ranges::sort(files);
    auto next = *this;
    next.folders_.push_back(name);
    next.folders_.insert(next.folders_.end(), children.begin(), children.end());
    next.entries_.reserve(entries_.size() + files.size());
    try {
        // Register the selection at once. Decode only visible thumbnails
        // and the full-size picture explicitly requested by a reader.
        for (const auto& file : files) {
            auto folder = name;
            if (file.parent_path() != dir) {
                auto sub = file.parent_path().lexically_relative(dir).generic_u8string();
                folder += "/" + std::string(sub.begin(), sub.end());
            }
            next.entries_.push_back(next.prepare_file(file, copy, folder));
        }
        next.publish();
    } catch (...) {
        for (auto i = entries_.size(); i < next.entries_.size(); ++i)
            discard_owned(root_, next.entries_[i]);
        throw;
    }
    *this = std::move(next);
    return name;
}
void Gallery::remove(std::uint64_t id) {
    auto* row = find(id);
    if (!row)
        return;
    auto item = *row;
    auto next = *this;
    std::erase_if(next.entries_, [id](auto& t) { return t.id == id; });
    next.publish();
    *this = std::move(next);
    discard_owned(root_, item);
}
}  // namespace retas::studio::media
