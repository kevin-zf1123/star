#pragma once
#include "spider.hpp"
#include <utility>

namespace retas::studio::media::spider {
using Key = std::uint64_t;
using Kind = std::uint32_t;
constexpr Kind fourcc(const char (&s)[5]) {
    return unsigned(s[0]) | (unsigned(s[1]) << 8) | (unsigned(s[2]) << 16) | (unsigned(s[3]) << 24);
}
constexpr Kind material = fourcc("MTRL"), coverage = fourcc("MASK"), preview = fourcc("THMB"), meta = fourcc("META"),
               tree = fourcc("TREE"), layer = fourcc("LAYR"), plane = fourcc("PLNE"), directory_graph = fourcc("GDAG"),
               vector = fourcc("VECT"), raster = fourcc("RSTR"), tile = fourcc("TILE"), workflow = fourcc("PDAG"),
               cache = fourcc("CACH"), appearance = fourcc("STYL"), light = fourcc("LGHT"), extra = fourcc("XTRA");
constexpr std::size_t max_entries = 1048576;
inline void expect(bool ok) {
    if (!ok)
        throw FormatError(0, "spider.invalid");
}
struct Record {
    Kind kind{};
    Key parent{}, index{};
    Bytes content;
    RasterTile source;
    std::shared_ptr<Bytes> pixels;
    std::uint64_t offset{};
    std::uint32_t raw{}, packed{}, method{}, crc{};
};
std::shared_ptr<const Thumbnail> thumbnail(Reader);
Bytes preview_bytes(const std::filesystem::path&);
class WriterTree {
    std::vector<Record> records_;

public:
    SpiderFile file;
    Key add(Kind kind, Key parent, Key index, Bytes content) {
        expect(records_.size() < max_entries && parent <= records_.size() && content.size() <= UINT32_MAX);
        Record r;
        r.kind = kind;
        r.parent = parent;
        r.index = index;
        r.raw = unsigned(content.size());
        r.content = std::move(content);
        records_.push_back(std::move(r));
        return records_.size();
    }
    void add_tile(Key parent, Key index, const RasterTile& t) {
        add(tile, parent, index, {});
        auto& last = records_.back();
        last.source = t;
        last.raw = unsigned(t.byte_size());
        ++file.stored_tiles;
    }
    SpiderFile finish(const SpiderFile*, std::stop_token);
};
class ReaderTree {
    std::vector<Record> records_;
    std::vector<std::vector<Key>> children_;
    std::vector<bool> used_;

public:
    SpiderFile file;
    ReaderTree(std::shared_ptr<const Bytes>, std::stop_token);
    const Record& at(Key key) const {
        expect(key && key <= records_.size());
        return records_[key - 1];
    }
    std::span<const Key> children(Key root) const { return children_.at(root); }
    const Record& consume(Key key) {
        const auto& r = at(key);
        expect(!used_[key - 1]);
        used_[key - 1] = true;
        return r;
    }
    std::vector<Key> list(Key parent, Kind, bool sequential = true) const;
    Key one(Key parent, Kind, bool optional = false) const;
    Reader get(Key key) { return Reader(consume(key).content, Endian::Little); }
    SpiderFile finish();
};
}  // namespace retas::studio::media::spider
