#include "packages.hpp"
#include "preferences.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <cstring>
#include <zip.h>
#include <unzip.h>

namespace retas::studio::sdk {
namespace {
using Span = std::span<const uint8_t>;
constexpr auto manifest_suffix = ".retas-plugin.json";
constexpr auto receipt = "star-plugins.json";
constexpr auto original = ".star-original.zip";
std::string_view as_text(Span data) {
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}
Payload buffer(std::string_view input) {
    return std::make_shared<Data>(input.begin(), input.end());
}
std::string lower(std::string s) {
    for (auto& ch : s)
        if (ch >= 'A' && ch <= 'Z')
            ch = char(ch + 'a' - 'A');
    return s;
}
void leaf(std::string_view name) {
    require(!name.empty() && name.size() <= 240 && name != "." && name != ".." && name.back() != '.' &&
                name.back() != ' ' && name.find_first_of("/\\:*?\"<>|") == name.npos &&
                std::ranges::none_of(name, [](unsigned char c) { return c < 32 || c == 127; }),
            "Unsafe package filename");
    auto stem = lower(std::string(name.substr(0, name.find('.'))));
    require(stem != "aux" && stem != "prn" && stem != "nul" && stem != "con" &&
                !(stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem.back() >= '0' &&
                  stem.back() <= '9'),
            "Reserved device name");
}
void safe_name(std::string_view name) {
    require(!name.empty() && name.size() <= 1024, "Invalid package path");
    (void)Json(name).dump();
    while (!name.empty()) {
        auto slash = name.find('/');
        leaf(name.substr(0, slash));
        if (slash == name.npos)
            break;
        name.remove_prefix(slash + 1);
    }
}
struct Memory {
    Span source;
    Data output;
    size_t offset{};
    bool writing{}, failed{};
    static voidpf ZCALLBACK open(voidpf self, const void*, int) { return self; }
    static ZPOS64_T ZCALLBACK tell(voidpf, voidpf stream) { return static_cast<Memory*>(stream)->offset; }
    static long ZCALLBACK seek(voidpf, voidpf stream, ZPOS64_T n, int origin) {
        auto& m = *static_cast<Memory*>(stream);
        auto end = m.writing ? m.output.size() : m.source.size();
        auto base = origin == ZLIB_FILEFUNC_SEEK_SET ? 0 : origin == ZLIB_FILEFUNC_SEEK_CUR ? m.offset : end;
        if (base > end || n > end - base)
            return -1;
        m.offset = base + size_t(n);
        return 0;
    }
    static uLong ZCALLBACK read(voidpf, voidpf stream, void* out, uLong n) {
        auto& m = *static_cast<Memory*>(stream);
        if (m.writing || m.offset > m.source.size())
            return 0;
        auto count = std::min<size_t>(n, m.source.size() - m.offset);
        if (count)
            std::memcpy(out, m.source.data() + m.offset, count);
        m.offset += count;
        return uLong(count);
    }
    static uLong ZCALLBACK write(voidpf, voidpf stream, const void* data, uLong n) {
        auto& m = *static_cast<Memory*>(stream);
        try {
            if (!m.writing || n > archive_limit - m.offset || m.failed) {
                m.failed = true;
                return 0;
            }
            if (m.offset + n > m.output.size())
                m.output.resize(m.offset + n);
            if (n)
                std::memcpy(m.output.data() + m.offset, data, n);
            m.offset += n;
            return n;
        } catch (...) {
            m.failed = true;
            return 0;
        }
    }
    static int ZCALLBACK close(voidpf, voidpf) { return 0; }
    static int ZCALLBACK error(voidpf, voidpf stream) { return static_cast<Memory*>(stream)->failed ? 1 : 0; }
    zlib_filefunc64_def io() { return {open, read, write, tell, seek, close, error, this}; }
};
struct Zip {
    Memory memory;
    unzFile file{};
    std::map<std::string, size_t> names;
    ImportBudget* budget{};
    explicit Zip(Span bytes, ImportBudget* charge = nullptr) : memory{bytes}, budget(charge) {
        require(bytes.size() <= archive_limit, "Archive too large", STAR_LIMIT);
        auto io = memory.io();
        file = unzOpen2_64("archive", &io);
        require(file, "Cannot open ZIP");
        try {
            unz_global_info64 global{};
            require(unzGetGlobalInfo64(file, &global) == UNZ_OK && global.number_entry && global.number_entry <= 1024,
                    "Invalid ZIP member count");
            size_t total = 0;
            std::set<std::string> seen;
            for (uint64_t n = 0; n < global.number_entry; ++n) {
                require((n ? unzGoToNextFile(file) : unzGoToFirstFile(file)) == UNZ_OK, "Missing ZIP member");
                unz_file_info64 info{};
                char name[1025]{};
                require(unzGetCurrentFileInfo64(file, &info, name, sizeof(name), nullptr, 0, nullptr, 0) == UNZ_OK &&
                            info.size_filename && info.size_filename < sizeof(name),
                        "Invalid ZIP path");
                std::string key(name, info.size_filename);
                safe_name(key);
                auto type = (info.external_fa >> 16) & 0170000;
                require(!(info.flag & 1) && (info.compression_method == 0 || info.compression_method == Z_DEFLATED) &&
                            (type == 0 || type == (key.ends_with('/') ? 0040000 : 0100000)) &&
                            !(info.external_fa & 0x400),
                        "Unsupported ZIP entry");
                require(seen.insert(lower(key)).second, "Duplicate ZIP entry");
                require(info.uncompressed_size <= archive_limit - total, "ZIP expands beyond limit", STAR_LIMIT);
                total += size_t(info.uncompressed_size);
                if (!key.ends_with('/'))
                    names.emplace(std::move(key), size_t(info.uncompressed_size));
            }
        } catch (...) {
            unzClose(file);
            file = nullptr;
            throw;
        }
    }
    Zip(const Zip&) = delete;
    ~Zip() {
        if (file)
            unzClose(file);
    }
    Payload read(const std::string& name, size_t max) const {
        auto found = names.find(name);
        require(found != names.end() && found->second > 0, "Missing or empty ZIP member");
        require(found->second <= max, "ZIP member exceeds limit", STAR_LIMIT);
        if (budget)
            budget->charge(budget->expanded, found->second);
        require(unzLocateFile(file, name.c_str(), 1) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK,
                "Cannot read ZIP member");
        struct Entry {
            unzFile file;
            ~Entry() {
                if (file)
                    unzCloseCurrentFile(file);
            }
        } current{file};
        auto data = std::make_shared<Data>(found->second);
        size_t done = 0;
        while (done < data->size()) {
            auto count = unzReadCurrentFile(file, data->data() + done, unsigned(data->size() - done));
            require(count > 0, "Truncated ZIP member");
            done += size_t(count);
        }
        uint8_t extra{};
        require(unzReadCurrentFile(file, &extra, 1) == 0, "Invalid ZIP member length");
        current.file = nullptr;
        require(unzCloseCurrentFile(file) == UNZ_OK, "Damaged ZIP member");
        return data;
    }
};
// Read only file headers during preview. Executable loading and ABI
// negotiation are deferred until explicit activation.
bool native_module(Span code) {
    auto word = [](Span bytes, size_t offset, bool big = false, unsigned count = 4) -> uint64_t {
        if (offset > bytes.size() || count > bytes.size() - offset)
            return 0;
        uint64_t n = 0;
        for (unsigned i = 0; i < count; ++i)
            n = (n << 8) | bytes[offset + (big ? i : count - i - 1)];
        return n;
    };
    if (code.size() < 64)
        return false;
#if defined(__aarch64__) || defined(_M_ARM64)
    constexpr bool arm = true;
#elif defined(__x86_64__) || defined(_M_X64)
    constexpr bool arm = false;
#else
    return true;  // Rely on the native loader for other supported CPUs.
#endif
#if defined(__aarch64__) || defined(_M_ARM64) || defined(__x86_64__) || defined(_M_X64)
#if defined(__APPLE__)
    auto mach = [&](Span bytes) {
        auto type = word(bytes, 12);
        return word(bytes, 0) == 0xfeedfacf && word(bytes, 4) == (arm ? 0x100000cu : 0x1000007u) &&
               (type == 6 || type == 8) && bytes.size() >= 32 && word(bytes, 16) > 0 &&
               word(bytes, 20) <= bytes.size() - 32;
    };
    if (mach(code))
        return true;
    auto magic = word(code, 0, true);
    const bool fat64 = magic == 0xcafebabfu;
    if (!fat64 && magic != 0xcafebabeu)
        return false;
    auto count = word(code, 4, true);
    size_t stride = fat64 ? 32 : 20;
    if (count > (code.size() - 8) / stride || count > 64)
        return false;
    for (size_t i = 0; i < count; ++i) {
        auto base = 8 + stride * i;
        auto offset = word(code, base + 8, true, fat64 ? 8 : 4),
             size = word(code, base + (fat64 ? 16 : 12), true, fat64 ? 8 : 4);
        if (offset <= code.size() && size <= code.size() - offset && mach(code.subspan(size_t(offset), size_t(size))))
            return true;
    }
    return false;
#elif defined(_WIN32)
    const auto pe = word(code, 0x3c);
    return word(code, 0, false, 2) == 0x5a4d && pe >= 64 && pe <= code.size() - 26 && word(code, pe) == 0x4550 &&
           word(code, pe + 4, false, 2) == (arm ? 0xaa64 : 0x8664) && (word(code, pe + 22, false, 2) & 0x2000) &&
           word(code, pe + 24, false, 2) == 0x20b;
#else
    return word(code, 0) == 0x464c457f && code[4] == 2 && code[5] == 1 && word(code, 16, false, 2) == 3 &&
           word(code, 18, false, 2) == (arm ? 183 : 62);
#endif
#endif
}
struct Contents {
    PluginInfo info;
    std::string manifest, library;
    Payload descriptor, code;
};
Contents contents(Zip& zip, const std::string& path) {
    Contents out;
    out.descriptor = zip.read(path, STAR_JSON_LIMIT);
    auto doc = parse(as_text(*out.descriptor));
    auto& info = out.info;
    info.id = identifier(doc.at("id"));
    require(info.id != "star", "Reserved plugin ID");
    info.title = string(doc.at("title"), 256);
    out.library = string(doc.at("library"), 240);
    leaf(out.library);
    require(!lower(out.library).ends_with(manifest_suffix) && lower(out.library) != original, "Library name conflict");
    auto split = path.find_last_of('/');
    auto base = split == path.npos ? "" : path.substr(0, split + 1);
    out.manifest = path.substr(base.size());
    sdk::manifest(info, doc);
    require(info.details->compatible(), "Plugin does not support " + platform(), STAR_UNSUPPORTED);
    out.code = zip.read(base + out.library, package_limit);
    require(native_module(*out.code), "Invalid library or unsupported architecture for " + platform(),
            STAR_UNSUPPORTED);
    info.library = path_of(out.library);
    info.manifest_file = path_of(out.manifest);
    info.fingerprint = identity(info, *out.code);
    return out;
}
Contents single(const Payload& bytes, ImportBudget* budget = nullptr) {
    require(bytes && bytes->size() <= package_limit, "Package exceeds limit", STAR_LIMIT);
    Zip zip(*bytes, budget);
    std::string location;
    for (auto& [name, _] : zip.names)
        if (name.ends_with(manifest_suffix)) {
            require(location.empty(), "Expected a single plugin package");
            location = name;
        }
    require(!location.empty(), "Missing .retas-plugin.json");
    auto parsed = contents(zip, location);
    parsed.info.archive_id = digest(*bytes);
    return parsed;
}
std::string filename(const PluginInfo& info, std::set<std::string>& used) {
    std::string label;
    for (unsigned char c : info.title) {
        if (c < 32 || c == 127 || std::string_view("/\\:*?\"<>|").find(char(c)) != std::string_view::npos)
            label += '_';
        else
            label += char(c);
    }
    if (label.empty() || label.size() > 80 || label.front() == '.')
        label = "plugin";
    const auto suffix = "-" + info.details->release;
    auto name = label + suffix + ".zip";
    if (!used.insert(lower(name)).second) {
        name = label + suffix + " (" + info.id + ").zip";
        if (name.size() > 230 || !used.insert(lower(name)).second)
            name = "plugin-" + info.fingerprint + ".zip";
    }
    leaf(name);
    return "packages/" + name;
}
}  // namespace
Data zip_members(const ArchiveMembers& members) {
    require(!members.empty() && members.size() <= 1024, "Empty or oversized ZIP");
    Memory memory{};
    memory.writing = true;
    auto io = memory.io();
    auto zip = zipOpen2_64("archive", APPEND_STATUS_CREATE, nullptr, &io);
    require(zip, "Cannot create ZIP");
    size_t total = 0;
    try {
        for (auto& [name, bytes] : members) {
            safe_name(name);
            require(bytes && bytes->size() <= archive_limit - total, "Backup exceeds limit", STAR_LIMIT);
            total += bytes->size();
            zip_fileinfo info{};
            require(zipOpenNewFileInZip4_64(zip, name.c_str(), &info, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED,
                                            Z_BEST_SPEED, 0, -MAX_WBITS, DEF_MEM_LEVEL, Z_DEFAULT_STRATEGY, nullptr, 0,
                                            0, 1u << 11, 0) == ZIP_OK,
                    "Cannot add ZIP member");
            require(zipWriteInFileInZip(zip, bytes->data(), unsigned(bytes->size())) == ZIP_OK &&
                        zipCloseFileInZip(zip) == ZIP_OK,
                    "Cannot write ZIP member");
        }
        auto status = zipClose(zip, nullptr);
        zip = nullptr;
        require(status == ZIP_OK && !memory.failed, "Cannot finish ZIP");
        return std::move(memory.output);
    } catch (...) {
        if (zip)
            zipClose(zip, nullptr);
        throw;
    }
}
Package installed_package(const PluginInfo& info) {
    Payload bytes;
    if (!info.archive_id.empty()) {
        auto root = info.library.parent_path();
        require(fs::is_directory(fs::symlink_status(root)) && info.manifest_file.parent_path() == root &&
                    fs::is_regular_file(fs::symlink_status(info.library)) &&
                    fs::is_regular_file(fs::symlink_status(info.manifest_file)),
                "Invalid installed package files");
        auto manifest = read_packet_file(info.manifest_file, STAR_JSON_LIMIT);
        require(parse(as_text(manifest)).dump() == info.manifest &&
                    identity(info, read_packet_file(info.library, package_limit)) == info.fingerprint,
                "Installed files have changed", RETAS_STALE);
        auto path = root / original;
        require(fs::is_regular_file(fs::symlink_status(path)), "Missing cached package");
        bytes = std::make_shared<Data>(read_packet_file(path, package_limit));
        require(digest(*bytes) == info.archive_id, "Installed package digest mismatch");
    } else {
        for (const auto& path : {info.library, info.manifest_file})
            require(fs::is_regular_file(fs::symlink_status(path)), "Missing plugin file");
        bytes = std::make_shared<Data>(zip_members(
            {{utf8(info.manifest_file.filename()),
              std::make_shared<Data>(read_packet_file(info.manifest_file, STAR_JSON_LIMIT))},
             {utf8(info.library.filename()), std::make_shared<Data>(read_packet_file(info.library, package_limit))}}));
    }
    auto content = single(bytes);
    require(content.info.fingerprint == info.fingerprint, "Installed files have changed", RETAS_STALE);
    return {std::move(content.info), std::move(bytes), content.code->size() + content.descriptor->size()};
}
void extract_package(const Package& package, const fs::path& folder) {
    auto files = single(package.original);
    require(files.info.archive_id == package.info.archive_id && files.info.fingerprint == package.info.fingerprint,
            "Package changed since preview", RETAS_STALE);
    require(fs::create_directory(folder), "Install target exists", STAR_CONFLICT);
    storage_detail::write_new_checked(folder / path_of(files.manifest), *files.descriptor, {});
    storage_detail::write_new_checked(folder / path_of(files.library), *files.code, {});
    storage_detail::write_new_checked(folder / original, *package.original, {});
}
std::vector<std::string> read_tags(const Json& input) {
    require(input.is_array() && input.size() <= 64, "Invalid plugin tags");
    std::vector<std::string> out;
    for (auto& tag : input)
        out.push_back(string(tag, 256));
    return out;
}
void backup_plugins(std::span<const PluginInfo> selected, const PluginPreferences& preferences, const fs::path& path,
                    bool configuration, const PluginTags& tags) {
    require(!selected.empty() && selected.size() <= 256, "Select plugins to back up");
    require(fs::symlink_status(path).type() == fs::file_type::not_found, "Backup destination exists", STAR_CONFLICT);
    const auto format = configuration ? "star.plugin-settings/1" : "star.plugins/1";
    Json rows = Json::array();
    std::set<std::string> used;
    ArchiveMembers files;
    size_t retained = 0, expanded = 0;
    for (const auto& info : selected) {
        Json row = {{"id", info.id},
                    {"version", info.details->release},
                    {"title", info.title},
                    {"enabled", info.active},
                    {"mode", info.mode == PluginMode::TrustedInProcess ? "trusted" : "isolated"},
                    {"settings", nullptr}};
        if (auto it = tags.find(info.id); it != tags.end())
            row["tags"] = it->second;
        else
            row["tags"] = nullptr;
        if (auto it = preferences.find(info.id); it != preferences.end())
            row["settings"] = parse(it->second, preference_limit);
        if (!configuration) {
            auto pack = installed_package(info);
            auto name = filename(info, used);
            require(pack.original->size() <= archive_limit - retained, "Backup exceeds limit", STAR_LIMIT);
            retained += pack.original->size();
            require(pack.expanded <= archive_limit - expanded, "Unpacked backup exceeds limit", STAR_LIMIT);
            expanded += pack.expanded;
            files.emplace(name, pack.original);
            row["file"] = name;
            row["sha256"] = pack.info.archive_id;
            row["repacked"] = info.archive_id.empty();
        }
        rows.push_back(std::move(row));
    }
    auto document = Json{{"format", format}, {"plugins", std::move(rows)}}.dump(2);
    require(document.size() <= 8 * 1024 * 1024, "Backup manifest too large", STAR_LIMIT);
    if (configuration) {
        storage_detail::write_new_checked(path, {reinterpret_cast<const uint8_t*>(document.data()), document.size()},
                                          {});
    } else {
        files.emplace(receipt, buffer(document));
        auto bytes = zip_members(files);
        storage_detail::write_new_checked(path, bytes, {});
    }
}
namespace {
std::vector<ImportItem> restore_rows(const Json& doc, Zip* zip, ImportBudget& budget) {
    const auto format = string(doc.at("format"), 64);
    const bool config = format == "star.plugin-settings/1";
    require((config && !zip) || (!config && zip && format == "star.plugins/1"), "Unknown backup format");
    const auto& rows = doc.at("plugins");
    require(rows.is_array() && !rows.empty() && rows.size() <= 256, "Invalid backup item count");
    budget.charge(budget.packages, rows.size());
    std::vector<ImportItem> items;
    std::set<std::string> ids, files;
    for (auto& row : rows) {
        ImportItem item;
        item.restore = true;
        item.configuration = config;
        try {
            item.id = identifier(row.at("id"));
            require(item.id != "star" && ids.insert(item.id).second, "Repeated or reserved plugin ID");
            item.title = string(row.at("title"), 256);
            item.version = string(row.at("version"), 32);
            item.enabled = boolean(row.at("enabled"));
            const auto mode = identifier(row.at("mode"));
            require(mode == "isolated" || mode == "trusted", "Invalid execution mode");
            item.trusted = mode == "trusted";
            item.includes_tags = row.contains("tags");
            if (item.includes_tags && !row.at("tags").is_null())
                item.tags = read_tags(row.at("tags"));
            if (!row.at("settings").is_null()) {
                auto settings = row.at("settings").dump();
                auto parsed = parse(settings, preference_limit);
                number(parsed.at("version"), UINT32_MAX, 1);
                require(parsed.at("values").is_object(), "Invalid preference snapshot");
                item.settings = std::move(settings);
            }
            if (zip) {
                auto name = string(row.at("file"), 256);
                require(name.starts_with("packages/") && name.ends_with(".zip") && files.insert(lower(name)).second,
                        "Invalid or duplicate package name");
                leaf(name.substr(9));
                auto bytes = zip->read(name, package_limit);
                require(digest(*bytes) == string(row.at("sha256"), 64), "Package SHA-256 mismatch");
                auto content = single(bytes, &budget);
                require(content.info.id == item.id && content.info.details->release == item.version,
                        "Backup identity or version mismatch");
                item.package = Package{std::move(content.info), std::move(bytes),
                                       content.code->size() + content.descriptor->size()};
            }
        } catch (const ImportLimit&) {
            throw;
        } catch (const std::exception& e) {
            item.error = e.what();
        }
        items.push_back(std::move(item));
    }
    return items;
}
std::vector<ImportItem> inspect(Payload bytes, std::string source, ImportBudget& budget) {
    require(bytes && !bytes->empty(), "Invalid import size", STAR_LIMIT);
    budget.charge(budget.compressed, bytes->size());
    if (bytes->front() == '{' || lower(source).ends_with(".json"))
        return restore_rows(parse(as_text(*bytes), 8 * 1024 * 1024), nullptr, budget);
    Zip zip(*bytes, &budget);
    if (zip.names.contains(receipt))
        return restore_rows(parse(as_text(*zip.read(receipt, 8 * 1024 * 1024)), 8 * 1024 * 1024), &zip, budget);
    std::vector<ImportItem> rows;
    std::vector<std::string> manifests, archives;
    for (auto& [name, _] : zip.names) {
        if (name.ends_with(manifest_suffix))
            manifests.push_back(name);
        else if (lower(name).ends_with(".zip"))
            archives.push_back(name);
    }
    require(!manifests.empty() || !archives.empty(), "Expected one or more STAR plugin packages");
    budget.charge(budget.packages, manifests.empty() ? archives.size() : manifests.size());
    auto add = [&](std::string origin, auto read) {
        ImportItem item;
        item.source = std::move(origin);
        try {
            item.package = read();
            auto& info = item.package->info;
            item.id = info.id;
            item.title = info.title;
            item.version = info.details->release;
        } catch (const ImportLimit&) {
            throw;
        } catch (const std::exception& e) {
            item.error = e.what();
        }
        rows.push_back(std::move(item));
    };
    if (!manifests.empty()) {
        size_t retained = archive_limit;
        for (const auto& path : manifests) {
            add(manifests.size() == 1 ? source : path, [&] {
                auto files = contents(zip, path);
                Payload packet = bytes;
                if (manifests.size() > 1)
                    packet = std::make_shared<Data>(
                        zip_members({{files.manifest, files.descriptor}, {files.library, files.code}}));
                require(packet->size() <= package_limit, "Package exceeds limit", STAR_LIMIT);
                budget.charge(retained, packet->size());
                files.info.archive_id = digest(*packet);
                return Package{std::move(files.info), packet, files.descriptor->size() + files.code->size()};
            });
        }
    } else {
        for (auto& name : archives)
            add(name, [&] {
                auto packet = zip.read(name, package_limit);
                auto parsed = single(packet, &budget);
                return Package{std::move(parsed.info), packet, parsed.descriptor->size() + parsed.code->size()};
            });
    }
    return rows;
}
}  // namespace
std::vector<ImportItem> inspect_import(Payload bytes, std::string source) {
    ImportBudget budget;
    return inspect(std::move(bytes), std::move(source), budget);
}
std::vector<ImportItem> inspect_import(const fs::path& path, ImportBudget& budget) {
    require(fs::is_regular_file(fs::symlink_status(path)), "Select a regular ZIP or settings file");
    if (fs::file_size(path) > budget.compressed)
        throw ImportLimit{};
    return inspect(std::make_shared<Data>(read_packet_file(path, budget.compressed)), utf8(path.filename()), budget);
}
std::vector<ImportItem> inspect_import(const fs::path& path) {
    ImportBudget budget;
    return inspect_import(path, budget);
}
}  // namespace retas::studio::sdk
