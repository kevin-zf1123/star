#include "spider_blocks.hpp"
#include "../../canvas/parallel.hpp"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <zlib.h>

namespace retas::studio::media {
struct SpiderCache {
    struct Stream {
        RasterTile tile;
        std::uint64_t offset;
        std::uint32_t packed, method, crc;
    };
    std::vector<Stream> tiles;
    // Offsets are meaningful only in the original byte stream.
    std::weak_ptr<const Bytes> backing;
};
namespace spider {
namespace {
constexpr unsigned header_size = 64, entry_size = 48, version = 1;
constexpr std::string_view signature = "SPIDER\r\n";
constexpr std::uint64_t max_decoded = std::uint64_t{8} << 30;
constexpr std::size_t alignment = 16;
std::uint64_t align(std::uint64_t n) {
    return (n + alignment - 1) & ~std::uint64_t(alignment - 1);
}
std::uint32_t checksum(std::span<const std::uint8_t> bytes) {
    expect(bytes.size() <= UINT32_MAX);
    return std::uint32_t(crc32(0, bytes.data(), uInt(bytes.size())));
}
bool allowed(Kind k, Kind parent) {
    switch (k) {
    case meta:
    case tree:
    case extra:
    case light:
    case preview:
        return !parent;
    case layer:
    case appearance:
    case directory_graph:
        return parent == tree;
    case plane:
    case workflow:
    case material:
        return parent == layer;
    case vector:
        return parent == plane || parent == layer;
    case raster:
        return parent == plane || parent == material;
    case coverage:
        return parent == workflow || parent == directory_graph;
    case tile:
        return parent == raster || parent == coverage;
    case cache:
        return parent == tree || parent == workflow;
    default:
        return false;
    }
}
void bounds(const Record& r, std::uint64_t& total) {
    expect(r.method <= 1 && (r.method == 0 ? r.raw == r.packed : r.raw > r.packed && r.packed > 0));
    total += r.raw;
    expect(total <= max_decoded);
    if (r.kind == tile) {
        constexpr auto unit = Raster::tile_side * Raster::tile_side / 8;
        expect(r.raw == unit || r.raw == unit * 2 || r.raw == unit * 8 || r.raw == unit * 16 || r.raw == unit * 24 ||
               r.raw == unit * 32 || r.raw == unit * 64);
    } else if (r.kind == raster || r.kind == coverage)
        expect(r.raw == 32);
    else if (r.kind == material)
        expect(r.raw == 72);
    else if (r.kind == preview)
        expect(r.raw >= 12 && r.raw <= 8 + 2048u * 2048 * 4);
    else if ((r.kind == workflow || r.kind == directory_graph))
        expect(r.raw <= 128 * 1024 * 1024);
    else if (r.kind == meta || r.kind == light)
        expect(r.raw <= 128 * 1024 * 1024);
    else
        expect(r.raw <= std::uint32_t(1) << 30);
}
void compress_record(Record& r) {
    auto held = r.source ? r.source.native_block() : std::shared_ptr<const Bytes>{};
    const auto& raw = held ? *held : r.content;
    expect(raw.size() == r.raw);
    r.crc = checksum(raw);
    if (r.raw > 80) {
        uLongf capacity = compressBound(r.raw);
        Bytes packed(capacity);
        if (compress2(packed.data(), &capacity, raw.data(), r.raw, Z_BEST_SPEED) != Z_OK)
            throw std::runtime_error("spider.write");
        if (capacity < raw.size()) {
            r.method = 1;
            r.packed = unsigned(capacity);
            packed.resize(capacity);
            // The deflate bound for a solid canvas can be several orders
            // larger than the retained stream. Release it before packing.
            if (capacity * 2 < raw.size())
                packed.shrink_to_fit();
            r.content = std::move(packed);
            return;
        }
    }
    if (held)
        r.content = raw;
    r.packed = r.raw;
}
void read_record(Record& r, std::span<const std::uint8_t> file) {
    auto chunk = file.subspan(r.offset, r.packed);
    auto& dest = r.content;
    dest.resize(r.raw);
    if (!r.method)
        std::ranges::copy(chunk, dest.begin());
    else {
        z_stream state{};
        expect(inflateInit(&state) == Z_OK);
        state.next_in = const_cast<Bytef*>(chunk.data());
        state.avail_in = r.packed;
        state.next_out = dest.data();
        state.avail_out = r.raw;
        const int rc = inflate(&state, Z_FINISH);
        const bool valid = rc == Z_STREAM_END && !state.avail_in && !state.avail_out;
        inflateEnd(&state);
        expect(valid);
    }
    expect(checksum(dest) == r.crc);
    if (r.kind == tile)
        r.pixels = std::make_shared<Bytes>(std::move(dest));
}
std::shared_ptr<const SpiderCache> retain(const SpiderFile& file, const std::vector<Record>& records) {
    auto cache = std::make_shared<SpiderCache>();
    cache->backing = file.bytes;
    cache->tiles.reserve(file.stored_tiles);
    for (auto& r : records)
        if (r.kind == tile)
            cache->tiles.push_back({r.source ? r.source : RasterTile(r.pixels), r.offset, r.packed, r.method, r.crc});
    return cache;
}
}  // namespace
SpiderFile WriterTree::finish(const SpiderFile* previous, std::stop_token stop) {
    const SpiderCache* last =
        previous && previous->cache && previous->bytes && previous->cache->backing.lock() == previous->bytes
            ? previous->cache.get()
            : nullptr;
    std::uint64_t decoded = 0;
    std::size_t idx = 0;
    for (auto& r : records_) {
        r.packed = r.raw;
        bounds(r, decoded);
        if (r.kind != tile)
            continue;
        // The stream has no geometric information. A move or reorder
        // can reuse the same bytes if this immutable tile is unchanged.
        if (last && idx < last->tiles.size()) {
            auto& stored = last->tiles[idx];
            if (stored.tile == r.source && stored.tile.byte_size() == r.raw) {
                r.offset = stored.offset;
                r.packed = stored.packed;
                r.method = stored.method;
                r.crc = stored.crc;
                ++file.reused_tiles;
            }
        }
        ++idx;
    }
    canvas::parallel_tiles(records_.size(), true, stop, [&](auto i) {
        if (!records_[i].offset)
            compress_record(records_[i]);
    });
    std::uint64_t offset = header_size + entry_size * records_.size();
    Writer table(Endian::Little);
    table.data.reserve(entry_size * records_.size());
    for (const auto& r : records_) {
        table.u32(r.kind);
        table.u32(r.method);
        table.u64(r.parent);
        table.u64(r.index);
        table.u64(offset);
        table.u64(r.raw);
        table.u32(r.packed);
        table.u32(r.crc);
        offset = align(offset + r.packed);
    }
    Writer h(Endian::Little);
    h.raw(ascii(signature));
    h.u16(version);
    h.u16(0);
    h.u32(header_size);
    h.u32(entry_size);
    h.u32(Raster::tile_side);
    h.u64(records_.size());
    h.u64(header_size);
    h.u64(offset);
    h.u32(checksum(table.data));
    h.u64(0);
    h.u32(checksum(h.data));
    expect(h.data.size() == header_size && table.data.size() == entry_size * records_.size());
    auto out = std::make_shared<Bytes>();
    out->reserve(offset);
    out->insert(out->end(), h.data.begin(), h.data.end());
    out->insert(out->end(), table.data.begin(), table.data.end());
    for (auto& r : records_) {
        if (stop.stop_requested())
            throw std::runtime_error("spider.cancelled");
        auto at = out->size();
        auto span = r.offset ? std::span<const std::uint8_t>(*previous->bytes).subspan(r.offset, r.packed)
                             : std::span<const std::uint8_t>(r.content);
        out->insert(out->end(), span.begin(), span.end());
        out->resize(align(out->size()), 0);
        r.offset = at;
        Bytes{}.swap(r.content);
    }
    expect(out->size() == offset);
    file.bytes = std::move(out);
    file.cache = retain(file, records_);
    return std::move(file);
}

namespace {
struct Directory {
    std::size_t count;
    std::uint32_t crc;
};
Directory index_header(std::span<const std::uint8_t> bytes, std::uint64_t length) {
    expect(bytes.size() >= header_size && length >= header_size);
    Reader header(bytes.first(header_size), Endian::Little);
    expect(header.bytes(8) == ascii(signature) && header.u16() == version && !header.u16() &&
           header.u32() == header_size && header.u32() == entry_size && header.u32() == Raster::tile_side);
    const auto count = header.u64();
    expect(count >= 2 && count <= max_entries && count <= (length - header_size) / entry_size &&
           header.u64() == header_size && header.u64() == length);
    const auto crc = header.u32();
    expect(!header.u64() && checksum(bytes.first(header_size - 4)) == header.u32());
    return {std::size_t(count), crc};
}
template <class Visitor>
void index_records(Directory index, std::span<const std::uint8_t> table, std::uint64_t size, Visitor visit) {
    expect(table.size() == index.count * entry_size && checksum(table) == index.crc);
    Reader dir(table, Endian::Little);
    std::uint64_t offset = header_size + table.size(), total = 0;
    std::vector<Kind> kinds(index.count + 1);
    unsigned roots = 0, metadata = 0, hints = 0;
    for (Key i = 1; i <= index.count; ++i) {
        Record r;
        r.kind = dir.u32();
        r.method = dir.u32();
        r.parent = dir.u64();
        r.index = dir.u64();
        r.offset = dir.u64();
        const auto length = dir.u64();
        r.packed = dir.u32();
        r.crc = dir.u32();
        expect(r.parent < i && allowed(r.kind, kinds[r.parent]) && r.offset == offset && offset <= size &&
               r.packed <= size - offset && length <= UINT32_MAX);
        kinds[i] = r.kind;
        roots += r.kind == tree;
        metadata += r.kind == meta;
        if (r.kind == preview)
            expect(!r.index && ++hints == 1);
        r.raw = unsigned(length);
        bounds(r, total);
        offset = align(offset + r.packed);
        visit(i, std::move(r));
    }
    expect(offset == size && roots == 1 && metadata == 1);
}
}  // namespace
Bytes preview_bytes(const std::filesystem::path& path) {
    // Gallery enumeration reads the directory and the bounded preview.
    // It need not allocate a writable raster or inflate the working planes.
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    auto end = stream.tellg();
    expect(end >= std::streamoff(header_size));
    const auto length = std::uint64_t(end);
    stream.seekg(0);
    auto read = [&](std::size_t n) {
        Bytes part(n);
        expect(bool(stream.read(reinterpret_cast<char*>(part.data()), std::streamsize(n))));
        return part;
    };
    auto index = index_header(read(header_size), length);
    auto table = read(index.count * entry_size);
    std::optional<Record> found;
    index_records(index, table, length, [&](Key, Record&& r) {
        if (r.kind == preview)
            found = std::move(r);
    });
    if (!found)
        return {};
    stream.seekg(std::streamoff(found->offset));
    auto packed = read(found->packed);
    found->offset = 0;
    read_record(*found, packed);
    return std::move(found->content);
}
ReaderTree::ReaderTree(std::shared_ptr<const Bytes> source, std::stop_token stop) {
    expect(source && source->size() >= header_size);
    std::span<const std::uint8_t> all(*source);
    auto index = index_header(all, all.size());
    auto table = all.subspan(header_size, index.count * entry_size);
    records_.resize(index.count);
    used_.resize(index.count);
    children_.resize(index.count + 1);
    index_records(index, table, all.size(), [&](Key i, Record&& r) {
        children_[r.parent].push_back(i);
        if (r.kind == tile)
            ++file.stored_tiles;
        records_[i - 1] = std::move(r);
    });
    // Validate all parent links, extents and aggregate budgets first.
    canvas::parallel_tiles(records_.size(), true, stop, [&](auto i) { read_record(records_[i], all); });
    file.bytes = std::move(source);
}
std::vector<Key> ReaderTree::list(Key parent, Kind kind, bool sequential) const {
    std::vector<Key> out;
    for (auto id : children(parent))
        if (at(id).kind == kind) {
            if (sequential)
                expect(at(id).index == out.size());
            out.push_back(id);
        }
    return out;
}
Key ReaderTree::one(Key parent, Kind kind, bool optional) const {
    const auto out = list(parent, kind);
    expect(out.size() == 1 || (optional && out.empty()));
    return out.empty() ? 0 : out.front();
}
SpiderFile ReaderTree::finish() {
    expect(std::ranges::all_of(used_, [](bool v) { return v; }));
    file.cache = retain(file, records_);
    return std::move(file);
}
}  // namespace spider
}  // namespace retas::studio::media
