#include "config_comparison.hpp"
#include "retas/studio/content_id.hpp"
#include <algorithm>
#include <cstring>
#include <unzip.h>

namespace retas::studio::config {
namespace {
using Span = std::span<const std::uint8_t>;
void require(bool value) {
    if (!value)
        throw std::invalid_argument("backup.invalid");
}
std::string digest(Span data) {
    std::string value;
    constexpr char hex[] = "0123456789abcdef";
    for (auto n : content_id(data)) {
        value += hex[n >> 4];
        value += hex[n & 15];
    }
    return value;
}
// Both the outer archive and .skeys have two known members. Read each
// from the supplied buffer without extracting any paths or loading plugins.
struct Memory {
    Span bytes;
    std::size_t at{};
    static voidpf ZCALLBACK open(voidpf self, const void*, int) { return self; }
    static ZPOS64_T ZCALLBACK tell(voidpf, voidpf stream) { return static_cast<Memory*>(stream)->at; }
    static long ZCALLBACK seek(voidpf, voidpf stream, ZPOS64_T offset, int origin) {
        auto& input = *static_cast<Memory*>(stream);
        auto base = origin == ZLIB_FILEFUNC_SEEK_CUR   ? input.at
                    : origin == ZLIB_FILEFUNC_SEEK_END ? input.bytes.size()
                                                       : 0;
        if (offset > input.bytes.size() - base)
            return -1;
        input.at = base + std::size_t(offset);
        return 0;
    }
    static uLong ZCALLBACK read(voidpf, voidpf stream, void* buffer, uLong size) {
        auto& input = *static_cast<Memory*>(stream);
        auto n = std::min<std::size_t>(size, input.bytes.size() - input.at);
        if (n)
            std::memcpy(buffer, input.bytes.data() + input.at, n);
        input.at += n;
        return uLong(n);
    }
    static int ZCALLBACK done(voidpf, voidpf) { return 0; }
};
std::pair<Json, Bytes> archive(Span bytes, const char* metadata, const char* payload, std::size_t limit) {
    require(bytes.size() <= limit + (1u << 20));
    Memory buffer{bytes};
    zlib_filefunc64_def io{Memory::open, Memory::read, nullptr,      Memory::tell,
                           Memory::seek, Memory::done, Memory::done, &buffer};
    auto file = unzOpen2_64("archive", &io);
    require(file);
    struct Close {
        unzFile handle;
        ~Close() { unzClose(handle); }
    } close{file};
    unz_global_info64 info{};
    require(unzGetGlobalInfo64(file, &info) == UNZ_OK && info.number_entry == 2);
    auto member = [&](const char* name, std::size_t max) {
        unz_file_info64 entry{};
        require(unzLocateFile(file, name, 1) == UNZ_OK &&
                unzGetCurrentFileInfo64(file, &entry, nullptr, 0, nullptr, 0, nullptr, 0) == UNZ_OK &&
                entry.size_filename == std::strlen(name) && !(entry.flag & 1) && entry.uncompressed_size &&
                entry.uncompressed_size <= max && unzOpenCurrentFile(file) == UNZ_OK);
        Bytes data(std::size_t(entry.uncompressed_size));
        std::size_t at{};
        while (at < data.size()) {
            auto n = unzReadCurrentFile(file, data.data() + at, unsigned(data.size() - at));
            require(n > 0);
            at += std::size_t(n);
        }
        require(unzCloseCurrentFile(file) == UNZ_OK);
        return data;
    };
    auto json = member(metadata, 256 * 1024);
    auto meta = exchange::parse({reinterpret_cast<const char*>(json.data()), json.size()});
    return {std::move(meta), member(payload, limit)};
}

void modifiers(InputProfile& keys, Span data) {
    Reader in(data, Endian::Little);
    require(in.u32() == 0x31444f4d);
    const auto size = in.u32(), crc = in.u32();
    in.u64();  // FILETIME
    require(size == in.remaining() && size <= 12 + 4096 * 16 && crc32(0, data.data() + 20, size) == crc);
    const auto version = in.u32(), flags = in.u32(), count = in.u32();
    require((version == 1 || version == 2) && flags < (version == 1 ? 8u : 32u) && count <= 4096 &&
            in.remaining() == count * 16);
    keys.flags = flags | (version == 1 ? 16u : 0u);
    std::erase_if(keys.rules, [](const auto& r) { return r.subtool.empty() && r.mask < 32; });
    std::set<std::tuple<unsigned, unsigned, unsigned>> rows;
    for (unsigned i = 0; i < count; ++i) {
        ModifierRule r{in.u32(), in.u32(), in.u32(), in.u32()};
        require(r.mask && r.mask < 32 && r.mask != 16 && rows.emplace(r.tool, r.layer, r.mask).second);
        if (r.mask & 16)
            require(r.action == InspectLight || r.action == Disable);
        if (r.action == ToolParent || r.action == LayerParent)
            require(r.tool && r.layer);
        if (r.action == Common)
            require(r.tool || r.layer);
        keys.assign(r);
    }
    const auto hand = keys.flags & 8 ? 8u : 1u;
    if (!rows.contains({0, 0, hand}))
        keys.assign({0, 0, hand, tool_tag(Tool::Hand)});
    if (!rows.contains({0, 0, 9}))
        keys.assign({0, 0, 9, DragZoom});
}
}  // namespace

void import_legacy(Values& values, Version& info, const fs::path& path, Span data) {
    auto ext = ascii_lower(utf8(path.extension()));
    Bytes nested;
    if (ext == ".rbackup") {
        auto [meta, payload] = archive(data, "config.json", "payload", 16 << 20);
        require(meta.at("format") == "retas.config/1" && meta.at("digest") == digest(payload));
        const auto provider = meta.at("provider").get<std::string>();
        if (provider == "shortcut-backup")
            ext = ".skeys";
        else if (provider == "modifier-manager")
            ext = ".smods";
        else if (provider == "environment-backup") {
            info.kind = Kind::Extensions;
            auto enabled = exchange::parse({reinterpret_cast<const char*>(payload.data()), payload.size()});
            require(enabled.is_array() && enabled.size() <= 1024);
            values.extensions.clear();
            for (const auto& id : enabled)
                values.extensions[id.get<std::string>()] = true;
            return;
        } else
            throw std::invalid_argument("backup.provider");
        nested = std::move(payload);
        data = nested;
    }
    if (ext == ".smods") {
        info.kind = Kind::Modifiers;
        modifiers(values.keys, data);
        return;
    }
    info.kind = Kind::Shortcuts;
    if (ext == ".skeys") {
        auto [meta, rac] = archive(data, "version.json", "shortcut.rac", 4 << 20);
        require(meta.at("format") == "retas.shortcuts/1" && meta.at("hash") == digest(rac));
        nested = std::move(rac);
        data = nested;
    }
    require(data.size() <= (4 << 20));
#ifdef __APPLE__
    constexpr bool apple = true;
#else
    constexpr bool apple = false;
#endif
    auto result = values.keys.import_stylos(data, apple, true);
    require(result.commands || result.tools);
    if (result.unavailable)
        info.details = tr("keys.skipped") + std::to_string(result.unavailable);
}
}  // namespace retas::studio::config
