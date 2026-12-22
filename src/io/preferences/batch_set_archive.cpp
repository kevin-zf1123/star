#include "retas/batch_set_archive.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <map>
#include <set>
#ifdef _WIN32
#include "../../workflow/batch_windows.hpp"
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#endif

namespace retas {
namespace {
using Path = std::filesystem::path;
using FileMap = std::map<Path, Bytes>;
std::size_t path_bytes(const Path& p) {
    return p.native().size() * sizeof(Path::value_type);
}
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("BatchSet directory operation cancelled");
}
void charge(std::size_t& total, std::size_t size) {
    if (size > batch_set_max_bytes - total)
        throw std::length_error("BatchSet aggregate size overflow");
    total += size;
}
void text_ok(const std::string& s) {
    if (s.size() > 32767 ||
        std::any_of(s.begin(), s.end(), [](unsigned char c) { return c == 0 || c == 13 || c > 127; }))
        throw std::invalid_argument("BatchSet typed text requires ASCII without NUL/CR");
}
void relative_ok(const Path& p, bool root = false) {
    if (p.empty()) {
        if (root)
            return;
        throw std::invalid_argument("Empty BatchSet member path");
    }
    if (p.is_absolute() || p.has_root_name())
        throw std::invalid_argument("Absolute BatchSet member path");
    for (const auto& c : p) {
        if (c == ".." || c == "." || c.empty())
            throw std::invalid_argument("BatchSet member traversal or empty component");
#ifdef _WIN32
        batch_windows::component(c);
#endif
    }
    if (p.native().find(Path::value_type{}) != Path::string_type::npos)
        throw std::invalid_argument("BatchSet member NUL");
}
Path root_path(const Path& input) {
    if (input.empty() || input.native().find(Path::value_type{}) != Path::string_type::npos)
        throw std::invalid_argument("Invalid BatchSet directory path");
    const auto path = std::filesystem::absolute(input).lexically_normal();
    if (path == path.root_path())
        throw std::invalid_argument("BatchSet cannot replace filesystem root");
#ifdef _WIN32
    batch_windows::path_components(path);
#endif
    Path prefix;
    for (const auto& c : path) {
        prefix /= c;
        const auto status = std::filesystem::symlink_status(prefix);
        if (std::filesystem::is_symlink(status)) {
            const auto target = std::filesystem::read_symlink(prefix);
            const bool standard = (prefix == "/tmp" && (target == "private/tmp" || target == "/private/tmp")) ||
                                  (prefix == "/var" && (target == "private/var" || target == "/private/var"));
            if (!standard)
                throw std::invalid_argument("BatchSet directory symlink is unsupported");
        }
    }
    return std::filesystem::weakly_canonical(path);
}
bool same_identity(const BatchSetSourceEntry& a, const BatchSetSourceEntry& b) {
    return a.device == b.device && a.inode == b.inode && a.inode_high == b.inode_high && a.size == b.size &&
           a.modified_seconds == b.modified_seconds && a.modified_nanoseconds == b.modified_nanoseconds &&
           a.directory == b.directory;
}
#ifdef _WIN32
BatchSetSourceEntry captured_identity(const batch_windows::State& st, const Path& relative) {
    if (st.st_size < 0)
        throw std::runtime_error("Invalid BatchSet member size");
    BatchSetSourceEntry value;
    value.relative_path = relative;
    value.device = st.st_dev;
    value.inode = st.st_ino;
    value.inode_high = st.inode_high;
    value.size = std::uint64_t(st.st_size);
    value.directory = st.directory;
    value.modified_seconds = st.modified / 10000000;
    value.modified_nanoseconds = (st.modified % 10000000) * 100;
    return value;
}
BatchSetSourceEntry identity(const Path& path, const Path& relative) {
    return captured_identity(batch_windows::state(path), relative);
}
Bytes read_entry(const Path& path, const BatchSetSourceEntry& source, std::stop_token stop) {
    auto file = batch_windows::open(path, GENERIC_READ | FILE_READ_ATTRIBUTES);
    if (source.directory ||
        !same_identity(source, captured_identity(batch_windows::state(file.value), source.relative_path)))
        throw std::runtime_error("BatchSet leaf changed during load");
    Bytes bytes(std::size_t(source.size));
    std::size_t done{};
    while (done < bytes.size()) {
        poll(stop);
        const auto n = batch_windows::read(
            file.value, std::span(bytes).subspan(done, std::min<std::size_t>(bytes.size() - done, 1 << 20)));
        if (!n)
            throw std::runtime_error("Short BatchSet leaf read");
        done += n;
    }
    if (!same_identity(source, captured_identity(batch_windows::state(file.value), source.relative_path)))
        throw std::runtime_error("BatchSet leaf changed during load");
    return bytes;
}
#else
BatchSetSourceEntry identity(const Path& path, const Path& relative) {
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0)
        throw std::system_error(errno, std::generic_category(), "Stat BatchSet member");
    if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))
        throw std::invalid_argument("BatchSet symlink/special file is unsupported");
    BatchSetSourceEntry value;
    value.relative_path = relative;
    value.device = std::uint64_t(st.st_dev);
    value.inode = std::uint64_t(st.st_ino);
    value.size = std::uint64_t(st.st_size);
    value.directory = S_ISDIR(st.st_mode);
#ifdef __APPLE__
    value.modified_seconds = std::uint64_t(st.st_mtimespec.tv_sec);
    value.modified_nanoseconds = std::uint64_t(st.st_mtimespec.tv_nsec);
#else
    value.modified_seconds = std::uint64_t(st.st_mtim.tv_sec);
    value.modified_nanoseconds = std::uint64_t(st.st_mtim.tv_nsec);
#endif
    return value;
}
Bytes read_entry(const Path& path, const BatchSetSourceEntry& source, std::stop_token stop) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0)
        throw std::system_error(errno, std::generic_category(), "Open BatchSet leaf");
    try {
        struct stat st{};
        if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || std::uint64_t(st.st_dev) != source.device ||
            std::uint64_t(st.st_ino) != source.inode || std::uint64_t(st.st_size) != source.size)
            throw std::runtime_error("BatchSet leaf changed during load");
        Bytes data(std::size_t(source.size));
        std::size_t done{};
        while (done < data.size()) {
            poll(stop);
            const auto n = ::read(fd, data.data() + done, std::min<std::size_t>(data.size() - done, 1 << 20));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                throw std::runtime_error("Short BatchSet leaf read");
            done += std::size_t(n);
        }
        ::close(fd);
        return data;
    } catch (...) {
        ::close(fd);
        throw;
    }
}
#endif
using Index = std::map<std::string_view, std::span<const std::uint8_t>>;
Index indexed(std::span<const PrefRecord> records) {
    Index index;
    for (const auto& r : records)
        index.emplace(std::string_view(reinterpret_cast<const char*>(r.label.data()), r.label.size()), r.payload);
    return index;
}
std::span<const std::uint8_t> lookup(const Index& records, std::string_view name) {
    const auto at = records.find(name);
    return at == records.end() ? std::span<const std::uint8_t>{} : at->second;
}
std::int32_t get(const Index& records, std::string_view name, std::int32_t fallback = 0) {
    const auto p = lookup(records, name);
    return p.size() == 4 ? read_pref_i32(p) : fallback;
}
std::optional<std::string> get_text(const Index& records, std::string_view name) {
    const auto at = records.find(name);
    if (at == records.end())
        return {};
    const auto p = at->second;
    if (p.size() == 1 && p[0] == 0x20)
        return std::string{};
    return std::string(p.begin(), p.end());
}
std::size_t count(std::int32_t n) {
    if (n <= 0)
        return 0;
    if (std::size_t(n) > batch_set_max_nodes)
        throw FormatError(0, "BatchSet count overflow");
    return std::size_t(n);
}
BatchItemCommon common(const Index& records) {
    BatchItemCommon c;
    c.selected = get(records, "BatchItemSelect", 1);
    c.focused = get(records, "BatchItemFocus");
    c.show_dialog = get(records, "BatchItemShowDialog") == 1 ? 1 : 0;
    c.own_setting = get(records, "BatchItemOwnSetting", 1);
    c.make_adjust = get(records, "BatchItemMakeAdjust");
    for (std::size_t i = 0; i < 18; ++i) {
        const auto n = std::to_string(i + 1);
        c.layers[i] = {get(records, "BatchItemMatLayerSelect" + n), get(records, "BatchItemMatLayerCheck" + n)};
    }
    return c;
}
void add(PrefArchive& r, std::string_view name, std::int32_t value) {
    r.push_back({ascii(name), pref_i32_payload(value)});
}
void add(PrefArchive& r, std::string_view name, const std::string& value) {
    text_ok(value);
    r.push_back({ascii(name), value.empty() ? Bytes{0x20} : ascii(value)});
}
void add_common(PrefArchive& r, const BatchItemCommon& c) {
    add(r, "BatchItemSelect", c.selected);
    add(r, "BatchItemFocus", c.focused);
    add(r, "BatchItemShowDialog", c.show_dialog);
    add(r, "BatchItemOwnSetting", c.own_setting);
    for (std::size_t i = 0; i < 18; ++i) {
        const auto n = std::to_string(i + 1);
        add(r, "BatchItemMatLayerSelect" + n, c.layers[i].select);
        add(r, "BatchItemMatLayerCheck" + n, c.layers[i].check);
    }
    add(r, "BatchItemMakeAdjust", c.make_adjust);
}
struct Projection {
    const std::vector<BatchSetFile>& files;
    const std::vector<Path>& directories;
    std::map<Path, PrefArchive> cache;
    std::size_t records{}, nodes{};
    const PrefArchive& leaf(const Path& p) {
        const auto existing = cache.find(p);
        if (existing != cache.end())
            return existing->second;
        const auto f =
            std::find_if(files.begin(), files.end(), [&](const auto& item) { return item.relative_path == p; });
        if (f == files.end())
            return cache.emplace(p, PrefArchive{}).first->second;
        if (f->bytes.size() > preference_archive_max_bytes)
            throw FormatError(0, "BatchSet PFF leaf size overflow");
        // Count/width preflight BEFORE decode allocates label/payload records.
        Reader scan(f->bytes);
        while (scan.remaining()) {
            if (++records > preference_archive_max_records)
                throw FormatError(0, "BatchSet aggregate PFF records overflow");
            scan.take(scan.u16());
            const auto n = scan.u16();
            if (n > 32767)
                throw FormatError(scan.offset(), "Negative PFF payload");
            scan.take(n);
        }
        return cache.emplace(p, decode_preference_archive(f->bytes)).first->second;
    }
    bool directory(const Path& p) const {
        return std::find(directories.begin(), directories.end(), p) != directories.end();
    }
    BatchSet load() {
        BatchSet result;
        const auto root = indexed(leaf("pref.pff"));
        result.open_folder = get_text(root, "OpenFolder");
        const auto n = count(get(root, "BatchSetCount"));
        nodes = n;
        result.lists.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            auto& slot = result.lists[i];
            slot.kind = get(root, "BatchListKind" + std::to_string(i + 1));
            const Path dir = "BatchList" + std::to_string(i + 1);
            if (!directory(dir))
                continue;
            const auto r = indexed(leaf(dir / "pref.pff"));
            const auto m = count(get(r, "BatchListCount"));
            if (m > batch_set_max_nodes - nodes)
                throw FormatError(0, "BatchSet aggregate node count overflow");
            nodes += m;
            slot.list.emplace();
            auto& list = *slot.list;
            list.name = get_text(r, "BatchListName").value_or("");
            list.focus = get(r, "BatchListFocus", -1);
            list.items.resize(m);
            for (std::size_t j = 0; j < m; ++j) {
                auto& item = list.items[j];
                item.kind = get(r, "BatchItemKind" + std::to_string(j + 1));
                const Path child = dir / ("BatchItem" + std::to_string(j + 1));
                item.present = directory(child);
                if (!item.present)
                    continue;
                const auto& raw = leaf(child / "pref.pff");
                const auto fields = indexed(raw);
                if (item.kind == 23)
                    item.value = load_consecutive_fill_preferences(raw);
                else if (batch_operation_kind(item.kind))
                    item.value = load_batch_operation_preferences(item.kind, raw);
                else if (item.kind == 1) {
                    BatchInputItem input;
                    input.common = common(fields);
                    input.source_kind = get(fields, "SourceKind", slot.kind == 0 ? 3 : 2);
                    input.focus_file = get(fields, "FocusFile");
                    input.focus_folder = get(fields, "FocusFolder");
                    input.focus_file_top = get(fields, "FocusFileTop");
                    input.focus_folder_top = get(fields, "FocusFolderTop");
                    input.adf_flag = get(fields, "ADFFlag");
                    const auto a = count(get(fields, "FileCount")), b = count(get(fields, "FolderCount"));
                    if (a + b > batch_set_max_nodes)
                        throw FormatError(0, "Batch input path count overflow");
                    input.files.reserve(a);
                    input.folders.reserve(b);
                    for (std::size_t k = 1; k <= a; ++k)
                        input.files.push_back(get_text(fields, "FilePath" + std::to_string(k)).value_or(""));
                    for (std::size_t k = 1; k <= b; ++k)
                        input.folders.push_back(get_text(fields, "FolderPath" + std::to_string(k)).value_or(""));
                    item.value = std::move(input);
                } else if (item.kind == 2) {
                    BatchOutputItem o;
                    o.common = common(fields);
                    o.source_kind = get(fields, "SourceKind", 2);
                    o.divide_flag = get(fields, "DivideFlag");
                    o.wait_time = get(fields, "WaitTime");
                    o.layer_name = get_text(fields, "LayerName");
                    o.path = get_text(fields, "Path");
                    o.extension = get_text(fields, "Extension");
                    o.cut_folder_name = get_text(fields, "CutFolderName");
                    for (auto pair : {std::pair{"NumberKind", &o.number_kind}, std::pair{"WARN", &o.warn},
                                      std::pair{"Number", &o.number}})
                        if (lookup(fields, pair.first).size() == 4)
                            *pair.second = get(fields, pair.first);
                    item.value = std::move(o);
                } else {
                    item.unknown_selected = get(fields, "BatchItemSelect", 1);
                    item.unknown_show_dialog = get(fields, "BatchItemShowDialog") == 1 ? 1 : 0;
                }
            }
        }
        return result;
    }
};
std::size_t source_size(const BatchSetArchive& a) {
    std::size_t total{}, nodes = a.files.size() + a.directories.size();
    if (nodes > batch_set_max_nodes || a.source_entries.size() > batch_set_max_nodes)
        throw std::length_error("BatchSet physical node count overflow");
    charge(total, path_bytes(a.source_directory));
    charge(total, a.files.size() * sizeof(BatchSetFile) + a.directories.size() * sizeof(Path) +
                      a.source_entries.size() * sizeof(BatchSetSourceEntry));
    for (const auto& f : a.files) {
        relative_ok(f.relative_path);
        charge(total, path_bytes(f.relative_path));
        charge(total, f.bytes.size());
    }
    for (const auto& p : a.directories) {
        relative_ok(p, true);
        charge(total, path_bytes(p));
    }
    for (const auto& e : a.source_entries) {
        relative_ok(e.relative_path, true);
        charge(total, path_bytes(e.relative_path));
    }
    if (a.set.lists.size() > batch_set_max_nodes)
        throw std::length_error("BatchSet list count overflow");
    std::size_t typed_nodes = a.set.lists.size();
    charge(total, a.set.lists.size() * sizeof(BatchListSlot));
    if (a.set.open_folder)
        charge(total, a.set.open_folder->size());
    for (const auto& s : a.set.lists)
        if (s.list) {
            const auto& list = *s.list;
            if (list.items.size() > batch_set_max_nodes - typed_nodes)
                throw std::length_error("BatchSet aggregate typed node count overflow");
            typed_nodes += list.items.size();
            charge(total, list.items.size() * sizeof(BatchItemSlot));
            charge(total, list.name.size());
            for (const auto& item : list.items) {
                if (const auto* p = std::get_if<BatchOperationItem>(&item.value))
                    charge(total, batch_operation_storage(item.kind, *p));
                if (const auto* p = std::get_if<ConsecutiveFillItem>(&item.value)) {
                    if (p->rows.size() > consecutive_fill_max_rows)
                        throw std::length_error("Batch BFIL row count exceeds modern limit");
                    charge(total, p->rows.size() * sizeof(ConsecutiveFillRow));
                }
                if (const auto* p = std::get_if<BatchInputItem>(&item.value)) {
                    if (p->files.size() > batch_set_max_nodes || p->folders.size() > batch_set_max_nodes)
                        throw std::length_error("Batch input path count overflow");
                    charge(total, (p->files.size() + p->folders.size()) * sizeof(std::string));
                    for (const auto& t : p->files)
                        charge(total, t.size());
                    for (const auto& t : p->folders)
                        charge(total, t.size());
                }
                if (const auto* p = std::get_if<BatchOutputItem>(&item.value))
                    for (const auto* t : {&p->layer_name, &p->path, &p->extension, &p->cut_folder_name})
                        if (*t)
                            charge(total, (**t).size());
            }
        }
    return total;
}
void encoding_preflight(const BatchSetArchive& archive) {
    // Conservative prefix ledger before copying raw files or allocating any
    // generated PrefArchive: every typed node may need a canonical rewrite.
    std::size_t bytes = 0, records = 1 + archive.set.lists.size();
    for (const auto& f : archive.files) {
        charge(bytes, f.bytes.size() + path_bytes(f.relative_path) + sizeof(BatchSetFile));
        if (f.relative_path.filename() == "pref.pff") {
            charge(bytes, 2 * f.bytes.size());
            charge(bytes, std::min(f.bytes.size() / 4, preference_archive_max_records) * (sizeof(PrefRecord) + 64));
        }
    }
    charge(bytes, 64 * (1 + archive.set.lists.size()));
    if (archive.set.open_folder) {
        ++records;
        charge(bytes, 64 + archive.set.open_folder->size());
    }
    auto text = [&](const std::optional<std::string>& value) {
        if (value)
            charge(bytes, value->size());
    };
    for (const auto& s : archive.set.lists)
        if (s.list) {
            const auto& list = *s.list;
            records += 3 + list.items.size();
            charge(bytes, 64 * (3 + list.items.size()) + list.name.size());
            for (const auto& item : list.items)
                if (item.present) {
                    if (const auto* p = std::get_if<BatchOperationItem>(&item.value)) {
                        records += 41 + p->parameters.size();
                        charge(bytes, 2 * batch_operation_storage(item.kind, *p) + 96 * 41);
                    } else if (const auto* p = std::get_if<ConsecutiveFillItem>(&item.value)) {
                        records += 45 + 4 * p->rows.size();
                        charge(bytes, 96 * (45 + 4 * p->rows.size()));
                    } else if (const auto* p = std::get_if<BatchInputItem>(&item.value)) {
                        records += 49 + p->files.size() + p->folders.size();
                        charge(bytes, 96 * (49 + p->files.size() + p->folders.size()));
                        for (const auto& t : p->files)
                            charge(bytes, t.size());
                        for (const auto& t : p->folders)
                            charge(bytes, t.size());
                    } else if (const auto* p = std::get_if<BatchOutputItem>(&item.value)) {
                        records += 51;
                        charge(bytes, 96 * 51);
                        text(p->layer_name);
                        text(p->path);
                        text(p->extension);
                        text(p->cut_folder_name);
                    } else {
                        records += 2;
                        charge(bytes, 192);
                    }
                    if (records > preference_archive_max_records)
                        throw std::length_error("BatchSet aggregate canonical records overflow");
                }
        }
    if (records > preference_archive_max_records)
        throw std::length_error("BatchSet aggregate canonical records overflow");
}
PrefArchive item_records(const BatchItemSlot& item, std::span<const PrefRecord> old) {
    PrefArchive r;
    if (batch_operation_kind(item.kind)) {
        const auto* p = std::get_if<BatchOperationItem>(&item.value);
        if (!p)
            throw std::invalid_argument("Batch operation kind/value mismatch");
        return store_batch_operation_preferences(item.kind, *p, old);
    }
    if (item.kind == 23) {
        const auto* p = std::get_if<ConsecutiveFillItem>(&item.value);
        if (!p)
            throw std::invalid_argument("Batch BFIL kind/value mismatch");
        return store_consecutive_fill_preferences(*p, old);
    }
    if (item.kind == 1) {
        const auto* p = std::get_if<BatchInputItem>(&item.value);
        if (!p)
            throw std::invalid_argument("Batch Input kind/value mismatch");
        add_common(r, p->common);
        add(r, "SourceKind", p->source_kind);
        add(r, "FocusFile", p->focus_file);
        add(r, "FocusFolder", p->focus_folder);
        add(r, "FocusFileTop", p->focus_file_top);
        add(r, "FocusFolderTop", p->focus_folder_top);
        add(r, "ADFFlag", p->adf_flag);
        add(r, "FileCount", std::int32_t(p->files.size()));
        for (std::size_t i = 0; i < p->files.size(); ++i)
            add(r, "FilePath" + std::to_string(i + 1), p->files[i]);
        add(r, "FolderCount", std::int32_t(p->folders.size()));
        for (std::size_t i = 0; i < p->folders.size(); ++i)
            add(r, "FolderPath" + std::to_string(i + 1), p->folders[i]);
    } else if (item.kind == 2) {
        const auto* p = std::get_if<BatchOutputItem>(&item.value);
        if (!p)
            throw std::invalid_argument("Batch Output kind/value mismatch");
        add_common(r, p->common);
        add(r, "SourceKind", p->source_kind);
        if (p->layer_name)
            add(r, "LayerName", *p->layer_name);
        add(r, "DivideFlag", p->divide_flag);
        if (p->path)
            add(r, "Path", *p->path);
        if (p->number_kind)
            add(r, "NumberKind", *p->number_kind);
        if (p->warn)
            add(r, "WARN", *p->warn);
        if (p->number)
            add(r, "Number", *p->number);
        if (p->extension)
            add(r, "Extension", *p->extension);
        if (p->cut_folder_name)
            add(r, "CutFolderName", *p->cut_folder_name);
        add(r, "WaitTime", p->wait_time);
    } else {
        if (!std::holds_alternative<std::monostate>(item.value))
            throw std::invalid_argument("Unknown Batch kind/value mismatch");
        add(r, "BatchItemSelect", item.unknown_selected);
        add(r, "BatchItemShowDialog", item.unknown_show_dialog);
    }
    return merge_preference_archives(r, old, PrefMergeMode::PreserveUnshadowed);
}
bool same_item(BatchItemSlot a, BatchItemSlot b) {
    for (auto* item : {&a, &b})
        if (auto* p = std::get_if<BatchOperationItem>(&item->value);
            p && !p->common.own_setting && !batch_operation_global_key(item->kind).empty()) {
            p->parameters.clear();
            p->global_settings_resolved = true;
        }
    if (auto* p = std::get_if<ConsecutiveFillItem>(&a.value)) {
        p->current_row = 0;
        for (auto& row : p->rows)
            row.tail = 0;
    }
    if (auto* p = std::get_if<ConsecutiveFillItem>(&b.value)) {
        p->current_row = 0;
        for (auto& row : p->rows)
            row.tail = 0;
    }
    return a == b;
}
FileMap prepared(const BatchSetArchive& archive, SavePolicy policy) {
    source_size(archive);
    encoding_preflight(archive);
    std::set<Path> unique;
    for (const auto& f : archive.files)
        if (!unique.insert(f.relative_path).second)
            throw std::invalid_argument("Duplicate BatchSet file member");
    Projection projection{archive.files, archive.directories, {}, 0, 0};
    const auto baseline = projection.load();
    FileMap files;
    for (const auto& f : archive.files)
        if (!files.emplace(f.relative_path, f.bytes).second)
            throw std::invalid_argument("Duplicate BatchSet file member");
    std::size_t final_records = projection.records, observed_records = projection.records;
    auto emit = [&](const Path& path, const PrefArchive& r) {
        const auto old = projection.leaf(path).size();
        final_records += projection.records - observed_records;
        observed_records = projection.records;
        final_records -= old;
        if (r.size() > preference_archive_max_records - final_records)
            throw std::length_error("BatchSet resulting known records overflow");
        final_records += r.size();
        files[path] = encode_preference_archive(r);
    };
    const auto& set = archive.set;
    if (policy != SavePolicy::ExactRaw && policy != SavePolicy::LegacyCanonical)
        throw std::invalid_argument("Invalid BatchSet save policy");
    bool same_root = set.open_folder == baseline.open_folder && set.lists.size() == baseline.lists.size();
    if (same_root)
        for (std::size_t i = 0; i < set.lists.size(); ++i)
            if (set.lists[i].kind != baseline.lists[i].kind)
                same_root = false;
    if (policy != SavePolicy::ExactRaw || !same_root) {
        PrefArchive r;
        add(r, "BatchSetCount", std::int32_t(set.lists.size()));
        for (std::size_t i = 0; i < set.lists.size(); ++i)
            add(r, "BatchListKind" + std::to_string(i + 1), set.lists[i].kind);
        if (set.open_folder)
            add(r, "OpenFolder", *set.open_folder);
        emit("pref.pff", merge_preference_archives(r, projection.leaf("pref.pff"), PrefMergeMode::PreserveUnshadowed));
    }
    for (std::size_t i = 0; i < set.lists.size(); ++i) {
        if (!set.lists[i].list) {
            if (i < baseline.lists.size() && baseline.lists[i].list)
                throw std::invalid_argument(
                    "Absent BatchSet slot cannot delete a retained directory; remove its count slot instead");
            continue;
        }
        const auto& list = *set.lists[i].list;
        const auto* old = i < baseline.lists.size() && baseline.lists[i].list ? &*baseline.lists[i].list : nullptr;
        const Path dir = "BatchList" + std::to_string(i + 1);
        bool same = old && list.name == old->name && list.focus == old->focus && list.items.size() == old->items.size();
        if (same)
            for (std::size_t j = 0; j < list.items.size(); ++j)
                if (list.items[j].kind != old->items[j].kind)
                    same = false;
        if (policy != SavePolicy::ExactRaw || !same) {
            PrefArchive r;
            add(r, "BatchListCount", std::int32_t(list.items.size()));
            add(r, "BatchListName", list.name);
            add(r, "BatchListFocus", list.focus);
            for (std::size_t j = 0; j < list.items.size(); ++j)
                add(r, "BatchItemKind" + std::to_string(j + 1), list.items[j].kind);
            emit(dir / "pref.pff",
                 merge_preference_archives(r, projection.leaf(dir / "pref.pff"), PrefMergeMode::PreserveUnshadowed));
        }
        for (std::size_t j = 0; j < list.items.size(); ++j) {
            const auto& item = list.items[j];
            if (!item.present) {
                if (old && j < old->items.size() && old->items[j].present)
                    throw std::invalid_argument(
                        "Absent Batch item cannot delete a retained directory; remove its count slot instead");
                continue;
            }
            const Path path = dir / ("BatchItem" + std::to_string(j + 1)) / "pref.pff";
            if (policy == SavePolicy::ExactRaw && old && j < old->items.size() && same_item(item, old->items[j]))
                continue;
            emit(path, item_records(item, projection.leaf(path)));
        }
    }
    std::size_t total{};
    for (const auto& [path, bytes] : files) {
        charge(total, path_bytes(path) + sizeof(BatchSetFile));
        charge(total, bytes.size());
    }
    if (files.size() > batch_set_max_nodes)
        throw std::length_error("BatchSet prepared file count overflow");
    return files;
}
void check_generation(const Path& root, const BatchSetArchive& archive) {
    if (archive.source_directory.empty() || root != archive.source_directory || archive.source_entries.empty() ||
        !archive.source_entries.front().relative_path.empty() || !archive.source_entries.front().directory)
        throw std::invalid_argument("Existing BatchSet destination is not the captured source tree");
    for (const auto& e : archive.source_entries)
        if (!same_identity(e, identity(root / e.relative_path, e.relative_path)))
            throw std::runtime_error("BatchSet destination changed since load");
#ifdef _WIN32
    std::set<Path> expected;
    for (const auto& e : archive.source_entries)
        if (!e.relative_path.empty())
            expected.insert(e.relative_path);
    std::size_t count{};
    for (const auto& e : std::filesystem::recursive_directory_iterator(root)) {
        if (++count > batch_set_max_nodes || !expected.contains(e.path().lexically_relative(root)))
            throw std::runtime_error("BatchSet directory membership changed since load");
        identity(e.path(), e.path().lexically_relative(root));
    }
    if (count != expected.size())
        throw std::runtime_error("BatchSet directory membership changed since load");
#endif
}
#ifdef _WIN32
void cleanup_admission(const Path& root, const BatchSetArchive& archive) {
    for (const auto& e : archive.source_entries) {
        const auto path = root / e.relative_path;
        auto handle = batch_windows::open(path, DELETE | FILE_READ_ATTRIBUTES);
        const auto st = batch_windows::state(handle.value);
        if (st.attributes & FILE_ATTRIBUTE_READONLY)
            throw std::runtime_error("Existing BatchSet read-only member is unsupported for replacement");
        if (!same_identity(e, captured_identity(st, e.relative_path)))
            throw std::runtime_error("BatchSet cleanup member changed since load");
    }
}
struct EmptyStageGuard {
    HANDLE directory;
    ~EmptyStageGuard() {
        if (directory != INVALID_HANDLE_VALUE) {
            FILE_DISPOSITION_INFO remove{TRUE};
            (void)::SetFileInformationByHandle(directory, FileDispositionInfo, &remove, sizeof(remove));
        }
    }
    void release() noexcept { directory = INVALID_HANDLE_VALUE; }
};
#else
void cleanup_admission(const Path& root, const BatchSetArchive& archive) {
    for (const auto& e : archive.source_entries) {
        const auto path = root / e.relative_path;
        struct stat st{};
        if (::lstat(path.c_str(), &st) != 0)
            throw std::system_error(errno, std::generic_category(), "Check BatchSet cleanup admission");
        if (e.directory && ::access(path.c_str(), W_OK | X_OK) != 0)
            throw std::runtime_error("Existing BatchSet directory is not writable for safe stage cleanup");
#if defined(__APPLE__) || defined(__FreeBSD__)
        if (st.st_flags & (UF_IMMUTABLE | SF_IMMUTABLE | UF_APPEND | SF_APPEND))
            throw std::runtime_error("Existing BatchSet immutable/append-only member is unsupported for replacement");
#endif
    }
}
// Install immediately after mkdtemp, before any allocating Path construction.
// The borrowed name outlives this guard; rmdir is an allocation-free fallback
// for the still-empty stage if a C++ allocation fails at that boundary.
struct EmptyStageGuard {
    const char* name;
    ~EmptyStageGuard() {
        if (name)
            ::rmdir(name);
    }
    void release() noexcept { name = nullptr; }
};
#endif
}  // namespace
BatchSetArchive load_batch_set_directory(const Path& input, std::stop_token stop) {
    poll(stop);
    const auto root = root_path(input);
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(root)))
        throw std::invalid_argument("BatchSet root directory is missing");
    BatchSetArchive result;
    result.source_directory = root;
    // Reserve bounded typed node/row metadata before reading any bytes.
    std::size_t bytes = 6ull * 1024 * 1024;
    result.source_entries.push_back(identity(root, {}));
    result.directories.push_back({});
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        poll(stop);
        if (result.source_entries.size() >= batch_set_max_nodes)
            throw std::length_error("BatchSet physical nodes overflow");
        const auto path = entry.path().lexically_relative(root);
        relative_ok(path);
        const auto id = identity(entry.path(), path);
        charge(bytes, sizeof(BatchSetSourceEntry) + path_bytes(path));
        if (!id.directory) {
            charge(bytes, sizeof(BatchSetFile) + path_bytes(path));
            charge(bytes, id.size);
            if (path.filename() == "pref.pff") {
                if (id.size > preference_archive_max_bytes)
                    throw std::length_error("BatchSet leaf size overflow");
                // Raw+decoded payload+typed text and maximal framed record
                // metadata, conservatively even for an orphan PFF leaf.
                charge(bytes, 2 * id.size);
                charge(bytes, std::min<std::uint64_t>(id.size / 4, preference_archive_max_records) *
                                  (sizeof(PrefRecord) + 64));
            }
        } else
            charge(bytes, sizeof(Path) + path_bytes(path));
        result.source_entries.push_back(id);
        if (id.directory)
            result.directories.push_back(path);
    }
    // Complete aggregate source ledger precedes reading any file payload.
    for (const auto& e : result.source_entries)
        if (!e.directory) {
            poll(stop);
            result.files.push_back({e.relative_path, read_entry(root / e.relative_path, e, stop)});
        }
    Projection projection{result.files, result.directories, {}, 0, 0};
    result.set = projection.load();
    source_size(result);
    return result;
}
void save_batch_set_directory(const Path& input, const BatchSetArchive& archive, SavePolicy policy,
                              std::stop_token stop) {
    poll(stop);
    source_size(archive);
    const auto root = root_path(input);
    const bool exists = std::filesystem::exists(std::filesystem::symlink_status(root));
    if (exists) {
        if (!std::filesystem::is_directory(std::filesystem::symlink_status(root)))
            throw std::invalid_argument("BatchSet destination is not a directory");
        check_generation(root, archive);
#ifndef _WIN32
        cleanup_admission(root, archive);
#endif
    }
#ifdef _WIN32
    if (exists)
        cleanup_admission(root, archive);
#endif
    const auto files = prepared(archive, policy);
    std::set<Path> directories;
    for (const auto& p : archive.directories) {
        relative_ok(p, true);
        directories.insert(p);
    }
    for (const auto& [p, bytes] : files) {
        (void)bytes;
        for (auto parent = p.parent_path(); !parent.empty(); parent = parent.parent_path())
            directories.insert(parent);
    }
    // Retained path metadata is charged before creating the staged tree.
    if (directories.size() + files.size() > batch_set_max_nodes)
        throw std::length_error("BatchSet candidate nodes overflow");
    for (const auto& [p, b] : files) {
        (void)b;
        if (directories.contains(p))
            throw std::invalid_argument("BatchSet member is both file and directory");
    }
#ifdef _WIN32
    struct CaseLess {
        bool operator()(const std::wstring& a, const std::wstring& b) const {
            const auto order = ::CompareStringOrdinal(a.data(), int(a.size()), b.data(), int(b.size()), TRUE);
            if (!order)
                batch_windows::error("Compare BatchSet member names");
            return order == CSTR_LESS_THAN;
        }
    };
    std::map<std::wstring, std::pair<Path, bool>, CaseLess> members;
    const auto admit = [&](const Path& path, bool directory) {
        if (path.empty())
            return;
        relative_ok(path);
        const auto [at, inserted] = members.emplace(path.generic_wstring(), std::pair{path, directory});
        if (!inserted && (at->second.first != path || at->second.second != directory))
            throw std::invalid_argument("BatchSet Windows case-alias member collision");
    };
    for (const auto& d : directories)
        admit(d, true);
    for (const auto& [p, b] : files) {
        (void)b;
        admit(p, false);
    }
#endif
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(root.parent_path())))
        throw std::invalid_argument("BatchSet parent directory is missing");
#ifdef _WIN32
    auto parent = batch_windows::directory(root.parent_path());
    const auto parent_id = batch_windows::state(parent.value);
    const Path stage = batch_windows::unused_name(root.parent_path()),
               backup = batch_windows::unused_name(root.parent_path());
    const auto native_stage = batch_windows::api_path(stage);
    if (!::CreateDirectoryW(native_stage.c_str(), nullptr))
        batch_windows::error("Create BatchSet stage");
    batch_windows::Handle stage_handle(::CreateFileW(
        native_stage.c_str(), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (stage_handle.value == INVALID_HANDLE_VALUE) {
        const auto code = ::GetLastError();
        ::RemoveDirectoryW(native_stage.c_str());
        batch_windows::error("Pin owned BatchSet stage", code);
    }
    EmptyStageGuard empty_stage{stage_handle.value};
    const auto stage_id = batch_windows::state(stage_handle.value);
#else
    std::string name = (root.parent_path() / (root.filename().string() + ".pmb-XXXXXX")).string();
    std::vector<char> temporary(name.begin(), name.end());
    temporary.push_back(0);
    if (!::mkdtemp(temporary.data()))
        throw std::system_error(errno, std::generic_category(), "Create BatchSet stage");
    EmptyStageGuard empty_stage{temporary.data()};
    const Path stage = temporary.data();
#if defined(__FreeBSD__) && defined(AT_RENAME_NOREPLACE)
    const Path displaced = stage.string() + ".original";
#endif
#endif
    bool published{};
    try {
        for (const auto& d : directories)
            if (!d.empty()) {
                poll(stop);
                std::filesystem::create_directories(stage / d);
            }
        for (const auto& [p, b] : files) {
            poll(stop);
#ifdef _WIN32
            auto file = batch_windows::open(stage / p, GENERIC_WRITE | FILE_READ_ATTRIBUTES,
                                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, CREATE_NEW);
            batch_windows::write(file.value, b, stop);
#else
            write_file_atomic(stage / p, b);
#endif
        }
        poll(stop);
        if (exists) {
            check_generation(root, archive);
            cleanup_admission(root, archive);
#ifdef _WIN32
            auto old_tree = batch_windows::directory(root, DELETE | FILE_READ_ATTRIBUTES);
            if (!same_identity(archive.source_entries.front(),
                               captured_identity(batch_windows::state(old_tree.value), {})) ||
                !batch_windows::same_identity(stage_id, batch_windows::state(stage)))
                throw std::runtime_error("BatchSet tree identity changed before publication");
            auto to_backup = batch_windows::rename_record(backup), to_root = batch_windows::rename_record(root);
            const auto backup_text = backup.generic_u8string();
            const std::runtime_error rollback_error(
                "BatchSet not published; rollback failed; original tree retained at " +
                std::string(backup_text.begin(), backup_text.end()));
            if (!batch_windows::same_identity(parent_id, batch_windows::state(root.parent_path())))
                throw std::runtime_error("BatchSet parent directory changed before publication");
            // Windows has no directory exchange. All allocating records are
            // prepared first; a failed second rename restores the original.
            poll(stop);
            if (!batch_windows::rename(old_tree.value, to_backup))
                batch_windows::error("Move original BatchSet to backup");
            if (!batch_windows::rename(stage_handle.value, to_root)) {
                const auto failed = ::GetLastError();
                if (!batch_windows::rename(old_tree.value, to_root))
                    throw rollback_error;
                batch_windows::error("Publish BatchSet candidate; original restored", failed);
            }
#elif defined(__APPLE__)
            poll(stop);
            if (::renameatx_np(AT_FDCWD, stage.c_str(), AT_FDCWD, root.c_str(), RENAME_SWAP) != 0)
                throw std::system_error(errno, std::generic_category(), "Exchange BatchSet tree");
#elif defined(__linux__) && defined(SYS_renameat2) && defined(RENAME_EXCHANGE)
            poll(stop);
            if (::syscall(SYS_renameat2, AT_FDCWD, stage.c_str(), AT_FDCWD, root.c_str(), RENAME_EXCHANGE))
                throw std::system_error(errno, std::generic_category(), "Exchange BatchSet tree");
#elif defined(__FreeBSD__) && defined(AT_RENAME_NOREPLACE)
            // Prepare all paths and the recovery message before moving the
            // original. Neither publication nor rollback may replace a newcomer.
            const std::runtime_error rollback_error("BatchSet rollback failed. Original retained at " +
                                                    displaced.string());
            poll(stop);
            if (::renameat2(AT_FDCWD, root.c_str(), AT_FDCWD, displaced.c_str(), AT_RENAME_NOREPLACE))
                throw std::system_error(errno, std::generic_category(), "Move original BatchSet tree");
            if (::renameat2(AT_FDCWD, stage.c_str(), AT_FDCWD, root.c_str(), AT_RENAME_NOREPLACE)) {
                const int error = errno;
                if (::renameat2(AT_FDCWD, displaced.c_str(), AT_FDCWD, root.c_str(), AT_RENAME_NOREPLACE))
                    throw rollback_error;
                throw std::system_error(error, std::generic_category(),
                                        "Publish BatchSet candidate. Original restored");
            }
#else
            throw std::runtime_error("BatchSet directory replacement is unavailable on this system");
#endif
        } else {
            if (std::filesystem::exists(std::filesystem::symlink_status(root)))
                throw std::runtime_error("BatchSet destination appeared during save");
#ifdef _WIN32
            if (!batch_windows::same_identity(stage_id, batch_windows::state(stage)))
                throw std::runtime_error("BatchSet stage identity changed before publication");
            auto destination = batch_windows::rename_record(root);
            if (!batch_windows::same_identity(parent_id, batch_windows::state(root.parent_path())))
                throw std::runtime_error("BatchSet parent directory changed before publication");
            poll(stop);
            if (!batch_windows::rename(stage_handle.value, destination))
                batch_windows::error("Publish new BatchSet directory");
#elif defined(__linux__) && defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
            if (::syscall(SYS_renameat2, AT_FDCWD, stage.c_str(), AT_FDCWD, root.c_str(), RENAME_NOREPLACE))
                throw std::system_error(errno, std::generic_category(), "Publish new BatchSet directory");
#elif defined(__FreeBSD__) && defined(AT_RENAME_NOREPLACE)
            if (::renameat2(AT_FDCWD, stage.c_str(), AT_FDCWD, root.c_str(), AT_RENAME_NOREPLACE))
                throw std::system_error(errno, std::generic_category(), "Publish new BatchSet directory");
#else
            std::filesystem::rename(stage, root);
#endif
        }
        published = true;
        empty_stage.release();
        std::error_code cleanup;
#ifdef _WIN32
        std::filesystem::remove_all(exists ? backup : stage, cleanup);
#elif defined(__FreeBSD__) && defined(AT_RENAME_NOREPLACE)
        if (exists)
            std::filesystem::remove_all(displaced, cleanup);
#else
        std::filesystem::remove_all(stage, cleanup);
#endif
        if (cleanup)
            throw std::system_error(cleanup, "BatchSet published; old stage cleanup failed");
        empty_stage.release();
    } catch (...) {
        if (!published) {
            std::error_code cleanup;
#ifdef _WIN32
            std::filesystem::remove_all(batch_windows::handle_path(stage_handle.value), cleanup);
#else
            std::filesystem::remove_all(stage, cleanup);
#endif
            if (cleanup)
                throw std::system_error(cleanup, "BatchSet not published; temporary stage cleanup failed");
        }
        throw;
    }
}
}  // namespace retas
