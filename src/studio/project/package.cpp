#include "../../platform/publish_file.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/brush/archive.hpp"
#include "package.hpp"
#include "cut_io.hpp"
#include "retas/capacity.hpp"
#include "labels.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <fstream>
#include <set>
#include <map>
#include <random>
#include <utility>
#include <zip.h>
#include <unzip.h>
#ifdef _WIN32
#include <iowin32.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace retas::studio {
namespace {
void require(bool ok, const char* error = "star.invalid") {
    if (!ok)
        throw std::runtime_error(error);
}
// ZIP APPNOTE 4.6.9. The checksum covers the original filename bytes,
// including every directory component, before any character conversion.
std::optional<std::string_view> unicode_path(std::string_view raw, std::span<const std::uint8_t> extra) {
    std::optional<std::string_view> result;
    const auto word = [](const auto* p) { return std::uint16_t(p[0] | (p[1] << 8)); };
    while (extra.size() >= 4) {
        const auto tag = word(extra.data()), size = word(extra.data() + 2);
        extra = extra.subspan(4);
        require(size <= extra.size());
        const auto field = extra.first(size);
        extra = extra.subspan(size);
        if (tag != 0x7075 || size < 5 || field[0] != 1)
            continue;
        const auto crc = word(field.data() + 1) | (std::uint32_t(word(field.data() + 3)) << 16);
        if (crc != crc32(0, reinterpret_cast<const Bytef*>(raw.data()), uInt(raw.size())))
            continue;
        const std::string_view path(reinterpret_cast<const char*>(field.data() + 5), field.size() - 5);
        require(!result || *result == path, "star.name");
        result = path;
    }
    return result;
}

std::string member_name(std::string_view raw, bool utf, std::span<const std::uint8_t> extra,
                        NativePreferenceEncoding fallback) {
    require(!raw.empty() && raw.find('\0') == raw.npos, "star.name");
    const auto alternate = utf ? std::nullopt : unicode_path(raw, extra);
    const auto name = alternate.value_or(raw);
    require(!name.empty() && name.find('\0') == name.npos && name.ends_with('/') == raw.ends_with('/'), "star.name");
    if (std::ranges::all_of(name, [](unsigned char c) { return c < 128; }))
        return std::string(name);
    const std::span bytes(reinterpret_cast<const std::uint8_t*>(name.data()), name.size());
    try {
        return decode_native_preference_text(bytes, {65001});
    } catch (const std::invalid_argument&) {
        // Only unlabelled paths may use the cut's legacy code page.
        // Never reinterpret malformed UTF-8 or infer a code page from the host.
        if (!utf && !alternate && fallback.code_page != 65001)
            try {
                return decode_native_preference_text(bytes, fallback);
            } catch (const std::invalid_argument&) {
            }
        throw std::runtime_error("star.encoding");
    }
}

[[noreturn]] void unpack_error(const std::error_code& error) {
    if (error == std::errc::no_space_on_device
#ifdef EDQUOT
        || error == std::error_code(EDQUOT, std::generic_category())
#endif
    )
        throw std::runtime_error("star.space");
    if (error == std::errc::filename_too_long || error == std::errc::illegal_byte_sequence ||
        error == std::errc::file_exists || error == std::errc::not_a_directory || error == std::errc::is_a_directory ||
        error == std::errc::invalid_argument)
        throw std::runtime_error("star.name");
    throw std::runtime_error("star.unpack");
}
std::string internal(const fs::path& relative) {
    auto text = relative.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}
fs::path local(std::string_view name) {
    require(!name.empty() && name.front() != '/' && name.find('\\') == name.npos && name.find('\0') == name.npos);
    fs::path relative;
    while (!name.empty()) {
        auto end = name.find('/');
        auto part = name.substr(0, end);
        require(part != "." && part != ".." && !part.empty());
        try {
            relative /= end == name.npos ? cut_io::artwork_name(part) : cut_io::component(part);
        } catch (const std::invalid_argument&) {
            throw std::runtime_error("star.name");
        }
        if (end == name.npos)
            break;
        name.remove_prefix(end + 1);
    }
    require(!relative.empty() && !relative.has_root_path());
    return relative;
}
fs::path private_directory(const fs::path& parent) {
    std::random_device random;
    for (;;) {
        auto path = parent / (".star-" + std::to_string(random()) + "-" + std::to_string(random()));
#ifdef _WIN32
        if (fs::create_directory(path))
            return path;
#else
        if (!::mkdir(path.c_str(), 0700))
            return path;
        if (errno != EEXIST)
            throw std::system_error(errno, std::generic_category(), "star.write");
#endif
    }
}
void discard(const fs::path& location) noexcept {
    std::error_code ec;
    if (!location.empty())
        fs::remove_all(location, ec);
}
struct Stage {
    fs::path folder;
    explicit Stage(const fs::path& parent) : folder(private_directory(parent)) {}
    ~Stage() { discard(folder); }
};
struct ReaderZip {
    unzFile file{};
    explicit ReaderZip(const fs::path& path) {
#ifdef _WIN32
        zlib_filefunc64_def funcs{};
        fill_win32_filefunc64W(&funcs);
        file = unzOpen2_64(path.c_str(), &funcs);
#else
        file = unzOpen64(path.c_str());
#endif
        require(file);
    }
    ~ReaderZip() {
        if (file)
            unzClose(file);
    }
    void each(NativePreferenceEncoding fallback, auto visit, bool management_only = false) {
        unz_global_info64 info{};
        require(unzGetGlobalInfo64(file, &info) == UNZ_OK && info.number_entry);
        require(unzGoToFirstFile(file) == UNZ_OK);
        std::set<std::string> seen;
        for (ZPOS64_T i = 0; i < info.number_entry; ++i) {
            if (i)
                require(unzGoToNextFile(file) == UNZ_OK);
            unz_file_info64 item{};
            require(unzGetCurrentFileInfo64(file, &item, nullptr, 0, nullptr, 0, nullptr, 0) == UNZ_OK);
            require(item.size_filename && !(item.flag & 1) && !item.disk_num_start &&
                    (item.compression_method == 0 || item.compression_method == Z_DEFLATED));
            std::string raw(item.size_filename, '\0');
            const bool utf = (item.flag & (1u << 11)) != 0;
            Bytes extra(utf ? 0 : item.size_file_extra);
            require(unzGetCurrentFileInfo64(file, &item, raw.data(), uLong(raw.size()), extra.data(),
                                            uLong(extra.size()), nullptr, 0) == UNZ_OK);
            if (management_only) {
                if (raw.size() < 4 || ascii_lower(raw.substr(raw.size() - 4)) != ".mn6" ||
                    std::ranges::count(raw, '/') > 1 || raw.starts_with("__MACOSX/"))
                    continue;
                // Only the payload can provide evidence for decoding names.
                visit(item, fs::path{}, false);
                continue;
            }
            const auto name = member_name(raw, utf, extra, fallback);
            const bool folder = name.back() == '/';
            auto mode = (item.external_fa >> 16) & 0170000;
            require(!mode || mode == (folder ? 0040000 : 0100000));
            if (name.starts_with("__MACOSX/") || name == ".DS_Store" || name.ends_with("/.DS_Store"))
                continue;
            auto path = local(name);
            require(seen.insert(ascii_lower(internal(path))).second, "star.name");
            if (folder)
                require(!item.uncompressed_size);
            visit(item, path, folder);
        }
    }
    void read(const unz_file_info64& item, bool raw, auto consume) {
        int method{};
        require(unzOpenCurrentFile2(file, &method, nullptr, raw) == UNZ_OK);
        const auto size = raw ? item.compressed_size : item.uncompressed_size;
        ZPOS64_T done{};
        std::array<std::uint8_t, 65536> block;
        for (;;) {
            int n = unzReadCurrentFile(file, block.data(), unsigned(block.size()));
            require(n >= 0 && ZPOS64_T(n) <= size - done);
            if (!n)
                break;
            consume(block.data(), unsigned(n));
            done += n;
        }
        require(unzCloseCurrentFile(file) == UNZ_OK && done == size);
    }
};
struct WriterZip {
    zipFile file{};
    explicit WriterZip(const fs::path& path) {
#ifdef _WIN32
        zlib_filefunc64_def funcs{};
        fill_win32_filefunc64W(&funcs);
        file = zipOpen2_64(path.c_str(), APPEND_STATUS_CREATE, nullptr, &funcs);
#else
        file = zipOpen64(path.c_str(), APPEND_STATUS_CREATE);
#endif
        require(file, "star.write");
    }
    ~WriterZip() {
        if (file)
            zipClose(file, nullptr);
    }
    void close() { require(zipClose(std::exchange(file, nullptr), nullptr) == ZIP_OK, "star.write"); }
    void entry(const fs::path& relative, bool directory, std::uintmax_t size, int method, bool raw = false,
               unsigned dos_date = 0) {
        auto key = internal(relative);
        if (directory)
            key += '/';
        require(key.size() <= UINT16_MAX && local(key) == relative, "star.name");
        zip_fileinfo info{};
        info.dosDate = dos_date;
        if (!dos_date) {
            std::tm now{};
            auto current = std::time(nullptr);
#ifdef _WIN32
            localtime_s(&now, &current);
#else
            localtime_r(&current, &now);
#endif
            info.tmz_date.tm_year = unsigned(now.tm_year + 1900);
            info.tmz_date.tm_mon = unsigned(now.tm_mon);
            info.tmz_date.tm_mday = unsigned(now.tm_mday);
            info.tmz_date.tm_hour = unsigned(now.tm_hour);
            info.tmz_date.tm_min = unsigned(now.tm_min);
            info.tmz_date.tm_sec = unsigned(now.tm_sec);
        }
        info.external_fa = directory ? 0x10 : 0;
        require(zipOpenNewFileInZip4_64(file, key.c_str(), &info, nullptr, 0, nullptr, 0, nullptr, method,
                                        method ? Z_BEST_SPEED : 0, raw, -MAX_WBITS, DEF_MEM_LEVEL, Z_DEFAULT_STRATEGY,
                                        nullptr, 0, 0, 1u << 11, size >= UINT32_MAX) == ZIP_OK,
                "star.write");
    }
    void write(const void* data, unsigned n) { require(zipWriteInFileInZip(file, data, n) == ZIP_OK, "star.write"); }
    void copy(ReaderZip& source, const unz_file_info64& item, const fs::path& name, bool directory) {
        entry(name, directory, item.uncompressed_size, static_cast<int>(item.compression_method), true,
              static_cast<unsigned>(item.dosDate));
        source.read(item, true, [&](auto* p, unsigned size) { write(p, size); });
        require(zipCloseFileInZipRaw64(file, item.uncompressed_size, item.crc) == ZIP_OK, "star.write");
    }
    void add(const fs::path& source, const fs::path& name, bool folder) {
        const auto size = folder ? 0 : fs::file_size(source);
        entry(name, folder, size, size ? Z_DEFLATED : 0);
        if (!folder) {
            std::ifstream input(source, std::ios::binary);
            require(input.good(), "star.write");
            std::array<char, 65536> block;
            std::uintmax_t total{};
            while (input) {
                input.read(block.data(), block.size());
                const auto count = unsigned(input.gcount());
                if (count)
                    write(block.data(), count);
                total += count;
            }
            require(input.eof() && !input.bad() && total == size, "star.write");
        }
        require(zipCloseFileInZip(file) == ZIP_OK, "star.write");
    }
};
void replace_file(const fs::path& prepared, const fs::path& dest, bool existing) {
#ifdef _WIN32
    if (!MoveFileExW(prepared.c_str(), dest.c_str(),
                     (existing ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH))
        throw fs::filesystem_error("star.write", dest, std::error_code(int(GetLastError()), std::system_category()));
#else
    if (existing)
        fs::rename(prepared, dest);
    else if (storage_detail::publish_new_file(prepared.c_str(), dest.c_str()))
        throw std::system_error(errno, std::generic_category(), "star.write");
#endif
}
}  // namespace

StarPackage::StarPackage(fs::path path)
    : file_(std::move(path)), scratch_(private_directory(fs::canonical(fs::temp_directory_path()))),
      root_(scratch_ / "project") {
}
StarPackage::~StarPackage() {
    discard(scratch_);
}
StarPackage::Fingerprint StarPackage::fingerprint(const fs::path& file) {
    require(fs::is_regular_file(fs::symlink_status(file)), "star.changed");
    return {fs::file_size(file), fs::last_write_time(file)};
}
void StarPackage::check_file() const {
    require(!detached_, "star.changed");
    if (saved_)
        require(fingerprint(file_) == *saved_, "star.changed");
    else
        require(fs::symlink_status(file_).type() == fs::file_type::not_found, "cut.exists");
}
bool StarPackage::contains(const fs::path& path) const {
    const auto relative = path.lexically_normal().lexically_relative(root_);
    return !relative.empty() && !relative.has_root_path() && *relative.begin() != ".." && relative != ".";
}
std::shared_ptr<StarPackage> StarPackage::create(const fs::path& path) {
    auto out = std::shared_ptr<StarPackage>(new StarPackage(path));
    out->check_file();
    return out;
}
std::shared_ptr<StarPackage> StarPackage::open(const fs::path& path, std::stop_token stop,
                                               NativePreferenceEncoding fallback) try {
    auto pack = std::shared_ptr<StarPackage>(new StarPackage(path));
    pack->saved_ = fingerprint(path);
    fs::create_directory(pack->root_);
    ReaderZip source(path);
    auto poll = [&] {
        if (stop.stop_requested())
            throw std::runtime_error("Cancelled project open");
    };
    // Inspect the directory before expanding any payload. Choosing an ordinary
    // ZIP should not fill the device with the contents of an unrelated archive.
    fs::path first;
    bool one_folder = true;
    bool artwork{}, exchange{}, film_folder{};
    std::size_t flat_sheets{}, enclosed_sheets{}, sheets{};
    auto inspect = [&] {
        first.clear();
        one_folder = true;
        artwork = exchange = film_folder = false;
        flat_sheets = enclosed_sheets = sheets = 0;
        source.each(fallback, [&](const auto&, const fs::path& name, bool directory) {
            poll();
            const auto top = *name.begin();
            if (first.empty())
                first = top;
            if (top != first || (!directory && name == top))
                one_folder = false;
            if (directory)
                return;
            const auto type = ascii_lower(utf8(name.extension()));
            if (type == ".sxf") {
                ++sheets;
                flat_sheets += name.parent_path().empty();
                enclosed_sheets += name.parent_path() == first;
            }
            artwork |= cut_io::drawing_file(name);
            exchange |= type == ".xdts" || ascii_lower(utf8(name.filename())).ends_with(".ats.json");
            film_folder |= name.parent_path() == first && ascii_lower(utf8(name.filename())) == "cfinfo.cf6";
        });
    };
    try {
        inspect();
    } catch (const std::runtime_error& e) {
        if (fallback.code_page != 65001 || std::string_view(e.what()) != "star.encoding")
            throw;
        std::optional<NativePreferenceEncoding> language;
        source.each(
            fallback,
            [&](const unz_file_info64& item, const fs::path&, bool) {
                poll();
                if (item.uncompressed_size > retas::capacity::section)
                    return;
                Bytes bytes;
                source.read(item, false, [&](auto first, unsigned count) {
                    poll();
                    bytes.insert(bytes.end(), first, first + count);
                });
                if (auto hint = cut_io::catalog_language(bytes)) {
                    if (language && hint->code_page != language->code_page)
                        throw std::runtime_error("star.encoding");
                    language = hint;
                }
            },
            true);
        if (!language)
            throw;
        fallback = *language;
        inspect();
    }
    pack->fallback_ = fallback;
    if (!sheets) {
        require(artwork || exchange, "star.missing");
        if (one_folder && !film_folder && !cut_io::bank_folder(first))
            pack->prefix_ = first;
    } else if (one_folder && enclosed_sheets == 1)
        pack->prefix_ = first;
    else
        require(flat_sheets == 1, "star.missing");
    source.each(fallback, [&](const auto& item, const fs::path& name, bool directory) {
        poll();
        const auto target = pack->root_ / name;
        if (directory) {
            fs::create_directories(target);
            return;
        }
        fs::create_directories(target.parent_path());
        require(!fs::exists(target), "star.name");
        std::error_code ec;
        const auto space = fs::space(target.parent_path(), ec);
        if (!ec)
            require(item.uncompressed_size <= space.available, "star.space");
        errno = 0;
        std::ofstream stream(target, std::ios::binary | std::ios::trunc);
        if (!stream)
            unpack_error({errno, std::generic_category()});
        source.read(item, false, [&](auto* block, unsigned n) {
            poll();
            errno = 0;
            stream.write(reinterpret_cast<const char*>(block), n);
            if (!stream)
                unpack_error({errno, std::generic_category()});
        });
        errno = 0;
        stream.close();
        if (!stream)
            unpack_error({errno, std::generic_category()});
    });
    if (!pack->prefix_.empty())
        pack->root_ /= pack->prefix_;
    pack->check_file();
    return pack;
} catch (const fs::filesystem_error& e) {
    unpack_error(e.code());
}
void StarPackage::publish(const fs::path& overlay, std::span<const fs::path> removed, bool replace_current) {
    std::lock_guard guard(writer_);
    publish_locked(overlay, removed, replace_current);
}
void StarPackage::publish_locked(const fs::path& overlay, std::span<const fs::path> removed, bool replace_current) {
    auto expected = saved_;
    if (replace_current) {
        require(saved_.has_value(), "save.invalidTarget");
        if (fs::symlink_status(file_).type() == fs::file_type::not_found)
            expected.reset();
        else
            expected = fingerprint(file_);
    } else
        check_file();
    auto validate = [&] {
        if (expected)
            require(fingerprint(file_) == *expected, "star.changed");
        else
            require(fs::symlink_status(file_).type() == fs::file_type::not_found, "cut.exists");
    };
#ifdef RETAS_IOS_PROVIDER
    Stage temp(expected ? scratch_ : file_.parent_path());
#else
    Stage temp(file_.parent_path());
#endif
    auto dest = temp.folder / "package.zip";
    WriterZip writer(dest);
    std::map<fs::path, bool> entries;
    std::set<std::string> names;
    std::set<fs::path> removals;
    for (const auto& name : removed) {
        require(!name.empty() && !name.has_root_path() && name.lexically_normal() == name && !name.filename().empty() &&
                    name != "." && *name.begin() != "..",
                "star.name");
        removals.insert(name);
    }
    auto retiring = [&](fs::path member) {
        if (removals.empty())
            return false;
        for (; !member.empty(); member = member.parent_path())
            if (removals.contains(member))
                return true;
        return false;
    };
    for (const auto& item : fs::recursive_directory_iterator(overlay)) {
        const auto relative = item.path().lexically_relative(overlay);
        require(!item.is_symlink() && (item.is_directory() || item.is_regular_file()), "star.name");
        require(names.insert(ascii_lower(internal(relative))).second, "star.name");
        entries.emplace(relative, item.is_directory());
    }
    if (replace_current && root_ != overlay) {
        // The confirmed target may be a different ZIP or no longer exist.
        // Preserve unedited members from this session's private working tree.
        for (const auto& file : fs::recursive_directory_iterator(root_)) {
            auto name = file.path().lexically_relative(root_);
            require(!file.is_symlink() && (file.is_regular_file() || file.is_directory()), "star.name");
            if (entries.contains(name) || retiring(name))
                continue;
            require(names.insert(ascii_lower(internal(name))).second, "star.name");
            writer.add(file.path(), prefix_ / name, file.is_directory());
        }
    } else if (saved_ && !replace_current) {
        ReaderZip input(file_);
        input.each(fallback_, [&](auto& item, const fs::path& name, bool directory) {
            if (!prefix_.empty() && name == prefix_ && directory) {
                writer.copy(input, item, name, true);
                return;
            }
            const auto member = prefix_.empty() ? name : name.lexically_relative(prefix_);
            require(!member.empty() && *member.begin() != ".." && member != ".", "star.changed");
            if (entries.contains(member) || retiring(member))
                return;
            require(names.insert(ascii_lower(internal(member))).second, "star.name");
            writer.copy(input, item, name, directory);
        });
    }
    for (auto& [name, directory] : entries)
        writer.add(overlay / name, prefix_ / name, directory);
    writer.close();
    auto prepared = fingerprint(dest);
    // Mirror exactly the staged members into the private native tree. Keep
    // the previous versions there until atomic publication has succeeded.
    Stage journal(scratch_);
    std::vector<fs::path> installed;
    std::vector<fs::path> created;
    std::vector<fs::path> retired;
    installed.reserve(entries.size() + removals.size());
    created.reserve(entries.size());
    retired.reserve(removals.size());
    try {
        if (overlay != root_) {
            // Detach whole source trees before applying a batch. A destination
            // may be another source, even with a different spelling on APFS.
            // Merging the old directories would leave stale children on disk.
            for (const auto& name : removals) {
                if (retiring(name.parent_path()))
                    continue;
                const auto file = root_ / name;
                if (!fs::exists(file))
                    continue;
                const auto type = fs::symlink_status(file);
                require(fs::is_regular_file(type) || fs::is_directory(type), "star.name");
                const auto backup = journal.folder / "retired" / name;
                fs::create_directories(backup.parent_path());
                fs::rename(file, backup);
                retired.push_back(name);
            }
            for (auto& [name, directory] : entries) {
                auto file = root_ / name;
                if (directory) {
                    if (fs::create_directories(file))
                        created.push_back(file);
                    else
                        require(fs::is_directory(fs::symlink_status(file)), "star.name");
                    continue;
                }
                fs::create_directories(file.parent_path());
                auto saved = journal.folder / "updated" / name;
                if (fs::exists(file)) {
                    require(fs::is_regular_file(fs::symlink_status(file)), "star.name");
                    fs::create_directories(saved.parent_path());
                    fs::rename(file, saved);
                }
                installed.push_back(name);
                fs::copy_file(overlay / name, file);
            }
        }
        for (const auto& name : removals) {
            if (overlay != root_ || entries.contains(name) || retiring(name.parent_path()))
                continue;
            auto file = root_ / name;
            if (!fs::exists(file))
                continue;
            const auto type = fs::symlink_status(file);
            require(fs::is_regular_file(type) || fs::is_directory(type), "star.name");
            fs::create_directories((journal.folder / "updated" / name).parent_path());
            fs::rename(file, journal.folder / "updated" / name);
            installed.push_back(name);
        }
        validate();
#ifdef RETAS_IOS_PROVIDER
        if (expected) {
            storage_detail::replace_provider_archive(file_, dest, validate);
            prepared = fingerprint(file_);
        } else
#endif
            replace_file(dest, file_, expected.has_value());
        saved_ = prepared;
        detached_ = false;
    } catch (...) {
        for (auto& name : installed) {
            std::error_code ec;
            fs::remove(root_ / name, ec);
            if (fs::exists(journal.folder / "updated" / name, ec))
                fs::rename(journal.folder / "updated" / name, root_ / name, ec);
        }
        for (auto it = created.rbegin(); it != created.rend(); ++it) {
            std::error_code ec;
            fs::remove(*it, ec);
        }
        for (const auto& name : retired) {
            std::error_code ec;
            fs::rename(journal.folder / "retired" / name, root_ / name, ec);
        }
        throw;
    }
}
void StarPackage::write_drawing(WrittenDrawing& result, const Bytes* prior_ink) {
    const auto& path = result.path;
    require(contains(path), "star.name");
    const auto side = brush::ink_path(path);
    if (prior_ink)
        require(fs::is_regular_file(fs::symlink_status(side)) && read_file(side) == *prior_ink, "brush.stale");
    else
        require(!fs::exists(side), "brush.stale");
    if (prior_ink && !result.ink)
        result.ink = std::make_shared<const Bytes>(brush::encode_ink(*result.baseline, true));
    Stage temp(scratch_);
    auto dest = temp.folder / path.lexically_relative(root_);
    fs::create_directories(dest.parent_path());
    write_file_atomic(dest, *result.baseline->original);
    if (result.ink)
        write_file_atomic(brush::ink_path(dest), *result.ink);
    publish_member(temp.folder, result.clock_metadata.get());
}
void StarPackage::write_profile(const fs::path& file, ProjectMetadata& metadata, const ColorProfile& settings,
                                std::optional<std::vector<ExposureBinding>> bindings) {
    require(contains(file) && metadata.error().empty(), "star.changed");
    Stage stage(scratch_);
    auto dest = stage.folder / file.lexically_relative(root_);
    fs::create_directories(dest.parent_path());
    auto next = metadata;
    if (bindings)
        next.write(dest, settings, std::move(*bindings));
    else
        next.write(dest, settings);
    publish(stage.folder);
    metadata = ProjectMetadata::read(file);
}
void StarPackage::put_matching(const fs::path& path, std::span<const std::uint8_t> contents, const Bytes* before) {
    require(contains(path) && path == path.lexically_normal(), "star.name");
    Stage temp(scratch_);
    auto dest = temp.folder / path.lexically_relative(root_);
    fs::create_directories(dest.parent_path());
    write_file_atomic(dest, contents);
    // Two windows can have different revisions of the same ZIP member.
    // Recheck the member under the very same lock as the outer publication.
    std::lock_guard guard(writer_);
    const auto type = fs::symlink_status(path);
    require(before ? fs::is_regular_file(type) && read_file(path) == *before : !fs::exists(type), "star.changed");
    publish_locked(temp.folder, {}, false);
}
void StarPackage::publish_member(const fs::path& overlay, ProjectMetadata* clock) {
    std::lock_guard guard(writer_);
    if (clock) {
        require(contains(clock->path()), "star.name");
        const auto dest = overlay / clock->path().lexically_relative(root_);
        fs::create_directories(dest.parent_path());
        clock->write_time(dest);
    }
    publish_locked(overlay, {}, false);
}
void StarPackage::put(const fs::path& path, std::span<const std::uint8_t> contents, ProjectMetadata* clock) {
    require(contains(path), "star.name");
    Stage temp(scratch_);
    auto dest = temp.folder / path.lexically_relative(root_);
    fs::create_directories(dest.parent_path());
    write_file_atomic(dest, contents);
    publish_member(temp.folder, clock);
}
}  // namespace retas::studio
