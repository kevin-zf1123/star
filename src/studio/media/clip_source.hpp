#pragma once
#include "clip.hpp"
#include "retas/capacity.hpp"
#include <zlib.h>
#if defined(_WIN32) && defined(_MSC_VER)
#include <winsqlite/winsqlite3.h>
#else
#include <sqlite3.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <climits>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace retas::studio::media::clip_detail {
inline void check(bool valid) {
    if (!valid)
        throw std::runtime_error("reference.invalid");
}
struct Unsupported {};
inline void supports(bool b) {
    if (!b)
        throw Unsupported{};
}
struct Extent {
    std::uint64_t pos{}, size{};
};
class Chunks {
    std::ifstream input;
    const std::uint64_t length;

public:
    Bytes sql;
    std::map<std::string, Extent, std::less<>> items;
    Bytes read(Extent location) {
        auto [pos, n] = location;
        check(pos <= length && n <= length - pos && n <= std::numeric_limits<std::streamsize>::max());
        input.seekg(std::streamoff(pos));
        Bytes data(std::size_t(n), 0);
        check(bool(input.read(reinterpret_cast<char*>(data.data()), std::streamsize(n))));
        return data;
    }
    explicit Chunks(const fs::path& f) : input(f, std::ios::binary), length(fs::file_size(f)) {
        auto magic = read({0, 24});
        check(std::memcmp(magic.data(), "CSFCHUNK", 8) == 0);
        Reader intro(magic);
        intro.take(16);
        check(intro.u64() == 24);
        for (std::uint64_t pos = 24; pos <= length && length - pos >= 16;) {
            auto header = read({pos, 16});
            Reader r(header);
            auto bytes = r.take(8);
            std::string_view name(reinterpret_cast<const char*>(bytes.data()), 8);
            auto n = r.u64();
            pos += 16;
            check(n <= length - pos);
            if (name == "CHNKSQLi") {
                check(sql.empty() && n >= 100);
                sql = read({pos, n});
            } else if (name == "CHNKExta" && n >= 16) {
                auto meta = read({pos, 8});
                auto key_size = Reader(meta).u64();
                check(key_size <= n - 16);
                // Current resources use "extrnlid" and a 32 character id.
                if (key_size == 40) {
                    auto id = read({pos + 8, key_size + 8});
                    auto size = Reader(std::span{id}.subspan(key_size)).u64();
                    check(size <= n - 16 - key_size);
                    items.insert_or_assign(std::string(id.begin(), id.begin() + key_size),
                                           Extent{pos + 16 + key_size, size});
                }
            }
            pos += n;
        }
        check(!sql.empty());
    }
};
class Query {
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> handle{nullptr, sqlite3_finalize};
    std::map<std::string, int, std::less<>> fields;

public:
    Query(sqlite3* db, const char* sql) {
        sqlite3_stmt* p{};
        auto rc = sqlite3_prepare_v2(db, sql, -1, &p, nullptr);
        handle.reset(p);
        supports(rc == SQLITE_OK);
        for (int i = 0; i < sqlite3_column_count(p); ++i)
            fields.emplace(sqlite3_column_name(p, i), i);
    }
    void bind(int n, sqlite3_int64 id) { check(sqlite3_bind_int64(handle.get(), n, id) == SQLITE_OK); }
    bool step() {
        auto result = sqlite3_step(handle.get());
        check(result == SQLITE_DONE || result == SQLITE_ROW);
        return result == SQLITE_ROW;
    }
    int index(std::string_view name) const {
        auto it = fields.find(name);
        return it == fields.end() ? -1 : it->second;
    }
    std::int64_t integer(std::string_view name, std::int64_t fallback = 0) const {
        int i = index(name);
        if (i < 0 || sqlite3_column_type(handle.get(), i) == SQLITE_NULL)
            return fallback;
        return sqlite3_column_int64(handle.get(), i);
    }
    double real(std::string_view name,double fallback=0.) const {
        int i=index(name);
        if(i<0 || sqlite3_column_type(handle.get(),i)==SQLITE_NULL)return fallback;
        double value=sqlite3_column_double(handle.get(),i);
        check(std::isfinite(value));
        return value;
    }
    Bytes data(std::string_view name) const {
        int i = index(name);
        if (i < 0)
            return {};
        auto* start = static_cast<const std::uint8_t*>(sqlite3_column_blob(handle.get(), i));
        auto count = sqlite3_column_bytes(handle.get(), i);
        if (!count)
            return {};
        check(start && count > 0);
        return {start, start + count};
    }
    std::string text(std::string_view field) const {
        auto bytes = data(field);
        return {bytes.begin(), bytes.end()};
    }
};
using Id = std::int64_t;
struct Layer {
    Id first{}, next{}, type{}, raster{}, embedded{}, stroke{}, x{}, y{};
    std::string uuid,link,name;
    Id offset_x{},offset_y{};
    bool vector{},folder{},line_color{};
    bool visible{}, animation{}, mask{}, clipped{};
    unsigned mode{}, opacity{};
    std::array<std::uint8_t, 3> color{};
    Bytes placement;
};
inline void over(std::uint8_t* dst, const std::uint8_t* rgb, unsigned alpha) {
    if (!alpha)
        return;
    if (alpha == 255 || !dst[3]) {
        std::memcpy(dst, rgb, 3);
        dst[3] = std::uint8_t(alpha);
        return;
    }
    unsigned back = (255 - alpha) * dst[3], combined = alpha * 255 + back;
    for (int i = 0; i < 3; ++i)
        dst[i] = std::uint8_t((rgb[i] * alpha * 255 + dst[i] * back + combined / 2) / combined);
    dst[3] = std::uint8_t((combined + 127) / 255);
}
struct Raster {
    unsigned width{}, height{};
    Extent extent;
};
struct ReaderState {
    Chunks& chunks;
    sqlite3* db;
    Id root{}, active{}, canvas_id{}, unit{};
    double dpi{};
    Bytes profile;
    std::map<Id,Id> parent;
    unsigned w{}, h{};
    std::map<Id, Layer> nodes;
    std::map<std::string, Id, std::less<>> proxies;
    std::set<Id> active_path;
    std::shared_ptr<spiderui::Image> output;
    explicit ReaderState(Chunks& file, sqlite3* db) : chunks(file), db(db) {}
    Raster raster(Id id) {
        supports(id != 0);
        Query q(db,
                "SELECT o.Attribute, o.BlockData FROM Mipmap m JOIN MipmapInfo n ON m.BaseMipmapInfo=n.MainId "
                "JOIN Offscreen o ON n.Offscreen=o.MainId WHERE m.MainId=? LIMIT 1");
        q.bind(1, id);
        supports(q.step());
        auto key = q.text("BlockData");
        auto found = chunks.items.find(key);
        supports(found != chunks.items.end());
        auto attr = q.data("Attribute");
        Reader r(attr);
        r.take(16);
        auto chars = r.u32();
        r.take(std::size_t(chars) * 2);
        auto width = r.u32(), height = r.u32(), columns = r.u32(), rows = r.u32();
        supports(width > 0 && height > 0 && width <= capacity::extent && height <= capacity::extent);
        supports(columns == (width + 255) / 256 && rows == (height + 255) / 256);
        supports(r.u32() == 33 && r.u32() == 1 && r.u32() == 4 && r.u32() == 5);
        check(std::uint64_t(columns) * rows <= found->second.size / 28);
        return {width, height, found->second};
    }
    void tiles(const Raster& source, Id dx, Id dy, unsigned opacity) {
        const auto columns = (source.width + 255) / 256, rows = (source.height + 255) / 256;
        constexpr unsigned plane = 256 * 256;
        Bytes block(5 * plane);
        auto pos = source.extent.pos, end = pos + source.extent.size;
        for (std::size_t i = 0; i < std::size_t(columns) * rows; ++i) {
            check(pos <= end && end - pos >= 8);
            auto length = chunks.read({pos, 8});
            Reader first(length);
            auto n = first.u32();
            auto chars = first.u32();
            check(n <= end - pos && n >= 28 && chars <= (n - 28) / 2);
            auto label = 8 + chars * 2;
            const auto bodyStart = pos + label;
            const auto available = n - label;
            pos += n;
            auto head = chunks.read({bodyStart, std::min(available, 24u)});
            Reader b(head);
            supports(b.u32() == i && b.u32() == block.size() && b.u32() == 256 && b.u32() == 256);
            if (!b.u32())
                continue;
            auto count = b.u32();
            check(count >= 4 && count <= available - 24);
            // This profile stores a single zlib member per fixed-size block.
            // Do not load the block's unrelated trailer into memory.
            supports(count - 4 <= compressBound(block.size()));
            auto body = chunks.read({bodyStart + 24, count});
            Reader little(body, Endian::Little);
            auto payload = little.u32();
            check(payload == little.remaining());
            auto compressed = little.take(payload);
            uLongf output_bytes = block.size();
            check(uncompress(block.data(), &output_bytes, compressed.data(), payload) == Z_OK &&
                  output_bytes == block.size());
            const Id left = Id(i % columns) * 256, top = Id(i / columns) * 256;
            for (unsigned y = 0; y < 256 && top + y < source.height; ++y) {
                auto sy = dy + top + y;
                if (sy < 0 || sy >= h)
                    continue;
                for (unsigned x = 0; x < 256 && left + x < source.width; ++x) {
                    auto sx = dx + left + x;
                    auto offset = y * 256 + x;
                    if (sx < 0 || sx >= w || !block[offset])
                        continue;
                    auto* c = block.data() + plane + offset * 4;
                    const std::uint8_t rgb[]{c[2], c[1], c[0]};
                    auto* dest = output->rgba.data() + 4 * (std::size_t(sy) * w + sx);
                    over(dest, rgb, (unsigned(block[offset]) * opacity + 128) / 256);
                }
            }
        }
    }
    void stored(const Layer& item, unsigned opacity) {
        auto source = raster(item.embedded);
        supports(item.placement.size() >= 184);
        Reader r(std::span{item.placement}.subspan(120));
        std::array<double, 8> p;
        for (auto& x : p) {
            x = r.f64();
            supports(std::isfinite(x) && std::abs(x) <= capacity::extent);
        }
        // Only translate when the archived grid is one-to-one. An arbitrary
        // homography requires the saved composite to preserve its resampling.
        supports(p[0] == std::round(p[0]) && p[1] == std::round(p[1]) && p[2] == p[0] + source.width &&
                 p[3] == p[1] && p[4] == p[0] && p[5] == p[1] + source.height && p[6] == p[2] && p[7] == p[5]);
        tiles(source, Id(p[0]), Id(p[1]), opacity);
    }
    void load() {
        Query c(db, "SELECT * FROM Canvas ORDER BY MainId LIMIT 1");
        supports(c.step());
        canvas_id=c.integer("MainId");
        dpi=c.real("CanvasResolution",144);
        unit=c.integer("CanvasUnit");
        profile=c.data("CanvasSimulateSrcProfile");
        root = c.integer("CanvasRootFolder");
        active = c.integer("CanvasCurrentLayer");
        auto width = c.integer("CanvasWidth"), height = c.integer("CanvasHeight");
        supports(width > 0 && height > 0 && width <= capacity::extent && height <= capacity::extent &&
                 c.integer("CanvasChannelBytes", 1) == 1 && c.integer("CanvasDefaultChannelOrder", 33) == 33);
        w = unsigned(width);
        h = unsigned(height);
        Query rows(db, "SELECT * FROM Layer WHERE CanvasId=?");
        rows.bind(1, c.integer("MainId"));
        parent.clear();
        while (rows.step()) {
            auto id = rows.integer("MainId");
            check(id > 0 && !nodes.contains(id));
            auto& l = nodes[id];
            l.name=rows.text("LayerName");
            l.offset_x=rows.integer("LayerOffsetX");l.offset_y=rows.integer("LayerOffsetY");
            l.folder=rows.integer("LayerFolder")!=0;
            l.line_color=rows.integer("DrawColorEnable")!=0;
            l.type = rows.integer("LayerType");
            l.next = rows.integer("LayerNextIndex");
            l.first = rows.integer("LayerFirstChildIndex");
            l.visible = rows.integer("LayerVisibility", 1) & 1;
            l.mode = unsigned(rows.integer("LayerComposite"));
            l.mask = rows.integer("LayerLayerMaskMipmap") != 0;
            l.clipped = rows.integer("LayerClip") != 0;
            auto alpha = rows.integer("LayerOpacity", 256);
            check(alpha >= 0 && alpha <= 256);
            l.opacity = unsigned(alpha);
            l.uuid = rows.text("LayerUuid");
            l.link = rows.text("LinkLayerUUID");
            l.animation = rows.integer("AnimationFolder") != 0;
            l.raster = rows.integer("LayerRenderMipmap");
            l.embedded = rows.integer("ResizableOriginalMipmap");
            l.stroke = rows.integer("VectorNormalStrokeIndex");
            l.vector=l.stroke || rows.integer("DrawToRenderOffscreenType")==10;
            l.placement = rows.data("ResizableImageInfo");
            auto xy = [&](const char* a, const char* b) {
                auto x = rows.integer(a), y = rows.integer(b);
                supports(x >= INT_MIN && x <= INT_MAX && y >= INT_MIN && y <= INT_MAX);
                return x + y;
            };
            l.x = xy("LayerOffsetX", "LayerRenderOffscrOffsetX");
            l.y = xy("LayerOffsetY", "LayerRenderOffscrOffsetY");
            l.color = {std::uint8_t(rows.integer("DrawColorMainRed") >> 24),
                       std::uint8_t(rows.integer("DrawColorMainGreen") >> 24),
                       std::uint8_t(rows.integer("DrawColorMainBlue") >> 24)};
            if (rows.integer("LightTableReferCell") && l.embedded && !l.link.empty())
                proxies.emplace(l.link, id);
        }
        supports(nodes.contains(root));
        // Non-pixel canvas dimensions (for example A4 in millimetres)
        // must not be used as pixel counts. Use the stored canvas grid.
        if(unit) {
            try {
                auto grid=raster(nodes.at(root).raster);
                w=grid.width;h=grid.height;
            } catch (const Unsupported&) {
                supports(unit==2 && dpi>0);
                double x=std::round(c.real("CanvasWidth")*dpi/25.4),y=std::round(c.real("CanvasHeight")*dpi/25.4);
                supports(x>=1 && x<=capacity::extent && y>=1 && y<=capacity::extent);
                w=unsigned(x);h=unsigned(y);
            }
        }
        for (auto& [id, l] : nodes)
            for (Id child = l.first; child; child = nodes.at(child).next) {
                check(nodes.contains(child) && child != root && parent.emplace(child, id).second);
            }
        for (auto id = active; id && nodes.contains(id);) {
            check(active_path.insert(id).second);
            auto it = parent.find(id);
            id = it == parent.end() ? 0 : it->second;
        }
    }
    spiderui::Picture composite() {
        if (nodes.empty())load();
        // An image with no actual tile data may still be an arbitrarily large
        // empty canvas. In that case retain the embedded small preview.
        const auto covers = [&](const Raster& grid) {
            // Cropping transparent borders can leave the last block partly empty.
            return (grid.width + 255) / 256 >= (w + 255) / 256 && (grid.height + 255) / 256 >= (h + 255) / 256;
        };
        bool has_grid = false;
        for (auto& [id, l] : nodes) {
            if (has_grid)
                break;
            if (!l.visible && l.link.empty())
                continue;
            for (auto bitmap : {l.embedded, l.raster})
                if (bitmap) {
                    try {
                        if (covers(raster(bitmap))) {
                            has_grid = true;
                            break;
                        }
                    } catch (const Unsupported&) {
                    }
                }
        }
        supports(has_grid);
        output = std::make_shared<spiderui::Image>(w, h);
        output->color_space = 1;
        std::vector<Id> todo{root};
        std::set<Id> visited;
        bool art = false;
        while (!todo.empty()) {
            auto id = todo.back();
            todo.pop_back();
            check(visited.insert(id).second);
            const auto& l = nodes.at(id);
            if (!l.visible || !l.opacity || l.type == 8720 || l.type == 10016 || l.type == 800)
                continue;
            supports(l.mode == 0 && !l.mask && !l.clipped);
            if (l.type == 1584) {
                for (std::size_t i = 0; i < output->rgba.size(); i += 4)
                    over(output->rgba.data() + i, l.color.data(), (255 * l.opacity + 128) / 256);
            } else if (l.first) {
                supports(l.opacity == 256);
                if (l.animation) {
                    Id visible{};
                    for (auto child = l.first; child; child = nodes.at(child).next)
                        if (active_path.contains(child)) {
                            visible = child;
                            break;
                        }
                    supports(visible && nodes.at(visible).visible);
                    auto linked = proxies.find(nodes.at(visible).uuid);
                    if (linked != proxies.end()) {
                        stored(nodes.at(linked->second), nodes.at(visible).opacity);
                        art = true;
                    } else
                        todo.push_back(visible);
                } else {
                    auto at = todo.size();
                    for (auto child = l.first; child; child = nodes.at(child).next)
                        todo.push_back(child);
                    std::reverse(todo.begin() + at, todo.end());
                }
            } else if (l.embedded) {
                stored(l, l.opacity);
                art = true;
            } else if (l.type == 1 || l.stroke) {
                try {
                    tiles(raster(l.raster), l.x, l.y, l.opacity);
                    art = true;
                } catch (const Unsupported&) {
                    if (l.stroke)
                        throw;
                    // No stored data for an empty raster layer.
                    Query q(db,
                            "SELECT o.BlockData FROM Mipmap m JOIN MipmapInfo n ON m.BaseMipmapInfo=n.MainId "
                            "JOIN Offscreen o ON n.Offscreen=o.MainId WHERE m.MainId=?");
                    q.bind(1, l.raster);
                    supports(q.step() && !chunks.items.contains(q.text("BlockData")));
                }
            } else
                supports(l.type == 0 && !l.stroke);
        }
        supports(art);
        return output;
    }
};
using Db=std::unique_ptr<sqlite3,decltype(&sqlite3_close)>;
Db database(Chunks&);
spiderui::Picture animation_preview(ReaderState&);
} // namespace retas::studio::media::clip_detail
