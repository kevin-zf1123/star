#pragma once
#include "clip_layout.hpp"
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
inline constexpr std::uint64_t max_canvas_pixels = 128u * 1024 * 1024;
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
#ifdef _WIN32
    struct CloseFile {
        void operator()(void*) const noexcept;
    };
    std::unique_ptr<void, CloseFile> input;
    void read_bytes(std::uint64_t offset, std::span<std::uint8_t> data);
#else
    std::ifstream input;
#endif
    const std::uint64_t length;
    std::span<const std::uint8_t> memory_;

public:
    Bytes sql;
    std::map<std::string, Extent, std::less<>> items;
    Bytes read(Extent location) {
        auto [pos, n] = location;
        check(pos <= length && n <= length - pos && n <= std::numeric_limits<std::streamsize>::max());
        if (!memory_.empty()) {
            const auto part = memory_.subspan(pos, n);
            return {part.begin(), part.end()};
        }
        Bytes data(std::size_t(n), 0);
#ifdef _WIN32
        read_bytes(pos, data);
#else
        input.seekg(std::streamoff(pos));
        check(bool(input.read(reinterpret_cast<char*>(data.data()), std::streamsize(n))));
#endif
        return data;
    }
    void close_reader() {
#ifdef _WIN32
        input.reset();
#else
        if (input.is_open())
            input.close();
#endif
    }
#ifdef _WIN32
    void open_reader(const fs::path&);
#else
    void open_reader(const fs::path& path) {
        input.open(path, std::ios::binary);
        check(input.good() && fs::file_size(path) == length);
    }
#endif
    explicit Chunks(const fs::path& f) : length(fs::file_size(f)) {
        open_reader(f);
        load();
    }
    explicit Chunks(std::span<const std::uint8_t> bytes) : length(bytes.size()), memory_(bytes) { load(); }

private:
    void load() {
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
    void bind(int n, const Bytes& data) {
        check(data.size() <= INT_MAX &&
              sqlite3_bind_blob(handle.get(), n, data.data(), int(data.size()), SQLITE_TRANSIENT) == SQLITE_OK);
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
    double real(std::string_view name, double fallback = 0.) const {
        int i = index(name);
        if (i < 0 || sqlite3_column_type(handle.get(), i) == SQLITE_NULL)
            return fallback;
        double value = sqlite3_column_double(handle.get(), i);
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
    Id first{}, next{}, type{}, raster{}, embedded{}, stroke{}, x{}, y{}, thumbnail{};
    std::string uuid, link, name, item;
    Id offset_x{}, offset_y{}, mask{}, mask_x{}, mask_y{}, mask_thumbnail{};
    std::optional<std::uint32_t> label;
    bool collapsed{}, draft{}, alpha_lock{};
    bool vector{}, folder{}, line_color{}, locked{}, unassigned{};
    bool visible{}, animation{}, use_mask{}, clipped{}, light_table{}, movie{}, audio{};
    unsigned mode{}, opacity{};
    std::array<std::uint8_t, 3> color{};
    Bytes placement, camera;
    std::shared_ptr<const ClipLayout::Fill> fill;
    fx::Stack effects;
    std::uint64_t source_id{};
    std::optional<MaskSource> mask_source;
    bool inverted_mask{};
    std::shared_ptr<const ClipLayout::NativeEffects> native;
    bool keyframes{}, keyframes_disabled{};
    std::array<double, 2> camera_center{};
    bool auxiliary() const { return unassigned || light_table || type == 10016 || type == 800 || audio || movie; }
    Homography image_placement() const {
        supports(placement.size() >= 184);
        Reader reader(std::span{placement}.subspan(120));
        Quadrilateral corners;
        for (auto i : {0, 1, 3, 2}) {
            auto& p = corners[i];
            p = {reader.f64() + offset_x, reader.f64() + offset_y};
            supports(std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= capacity::extent &&
                     std::abs(p.y) <= capacity::extent);
        }
        const auto [a, b, c, d] = corners;
        const bool flip = (b.x - a.x) * (d.y - a.y) < (b.y - a.y) * (d.x - a.x);
        if (!flip)
            return Homography::unit_to(corners);
        return Homography::unit_to({b, a, d, c}) * Homography::translate(1, 0) * Homography::scale(-1, 1);
    }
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
void read_native_effects(Layer&, const Query&);
struct Raster {
    unsigned width{}, height{};
    Extent extent;
    unsigned channels{5};
    std::array<std::uint8_t, 4> initial{};
};
struct ReaderState {
    Chunks& chunks;
    sqlite3* db;
    Id root{}, active{}, canvas_id{}, unit{}, paper_id{};
    std::int64_t work_time_ms{};
    std::optional<ClipPaper> paper;
    double dpi{}, page_width{}, page_height{};
    ExpressionColor expression{};
    Bytes profile;
    std::map<Id, Id> parent;
    unsigned w{}, h{};
    std::map<Id, Layer> nodes;
    std::map<std::string, Id, std::less<>> proxies;
    std::set<Id> active_path;
    std::map<Id, Id> exposed;
    std::shared_ptr<spiderui::Image> output;
    explicit ReaderState(Chunks& file, sqlite3* db) : chunks(file), db(db) {}
    struct Appearance {
        bool visible{true};
        unsigned opacity{256};
        std::size_t shared_ancestors{};
    };
    Appearance appearance(Id id) const {
        Appearance result;
        for (std::size_t depth = 0;; ++depth) {
            check(depth < nodes.size());
            const auto& layer = nodes.at(id);
            result.visible &= layer.visible;
            result.opacity = (result.opacity * layer.opacity + 128) / 256;
            result.shared_ancestors += active_path.contains(id);
            auto it = parent.find(id);
            if (it == parent.end())
                return result;
            id = it->second;
        }
    }
    Raster raster(Id id, bool dimensions_only = false, bool allow_empty = false, bool mask = false) {
        supports(id != 0);
        Query q(db, "SELECT o.Attribute, o.BlockData FROM Mipmap m JOIN MipmapInfo n ON m.BaseMipmapInfo=n.MainId "
                    "JOIN Offscreen o ON n.Offscreen=o.MainId WHERE m.MainId=? LIMIT 1");
        q.bind(1, id);
        supports(q.step());
        auto key = q.text("BlockData");
        auto found = chunks.items.find(key);
        supports(dimensions_only || allow_empty || found != chunks.items.end());
        auto attr = q.data("Attribute");
        Reader r(attr);
        r.take(16);
        auto chars = r.u32();
        r.take(std::size_t(chars) * 2);
        auto width = r.u32(), height = r.u32(), columns = r.u32(), rows = r.u32();
        supports(width > 0 && height > 0 && width <= capacity::extent && height <= capacity::extent);
        supports(columns == (width + 255) / 256 && rows == (height + 255) / 256);
        if (dimensions_only)
            return {width, height, {}};
        const unsigned channels = mask ? 1 : 5;
        supports(r.u32() == (mask ? 1u : 33u) && r.u32() == 1 && r.u32() == channels - 1 && r.u32() == channels);
        Raster result{width, height, {}, channels};
        if (found != chunks.items.end()) {
            check(std::uint64_t(columns) * rows <= found->second.size / 28);
            result.extent = found->second;
        }
        // The second named section specifies the contents of omitted blocks.
        // Blank RGB layers are transparent. A mask can start fully revealed.
        if (allow_empty) {
            Reader header(attr);
            const auto prefix = header.u32();
            const auto parameter = std::uint64_t(prefix) + header.u32();
            if (parameter && parameter + 4 <= attr.size()) {
                Reader colors(std::span<const std::uint8_t>(attr).subspan(std::size_t(parameter)));
                const auto length = colors.u32();
                check(length <= colors.remaining() / 2);
                colors.take(std::size_t(length) * 2);
                if (colors.remaining() >= 20) {
                    colors.u32();
                    const auto initialized = colors.u32();
                    const auto alpha = colors.u32();
                    const auto count = colors.u32();
                    colors.u32();
                    if (initialized) {
                        result.initial[3] = std::uint8_t(alpha >> 24);
                        if (count >= 3 && colors.remaining() >= 12)
                            for (auto i : {2, 1, 0})
                                result.initial[i] = std::uint8_t(colors.u32() >> 24);
                    }
                }
            }
        }
        return result;
    }
    template <class F> void blocks(const Raster& source, F&& paint) {
        if (!source.extent.size)
            return;
        const auto columns = (source.width + 255) / 256, rows = (source.height + 255) / 256;
        constexpr unsigned plane = 256 * 256;
        Bytes block(source.channels * plane);
        // A sparse cel may have thousands of tiny empty records. Read their
        // headers in one pass instead of issuing two file seeks per tile.
        Bytes buffer, scratch;
        if (source.extent.size <= 16 * 1024 * 1024)
            buffer = chunks.read(source.extent);
        auto read = [&](std::uint64_t offset, std::size_t count) -> std::span<const std::uint8_t> {
            if (!buffer.empty())
                return std::span<const std::uint8_t>(buffer).subspan(std::size_t(offset), count);
            scratch = chunks.read({source.extent.pos + offset, count});
            return scratch;
        };
        std::uint64_t pos = 0;
        const auto end = source.extent.size;
        for (std::size_t i = 0; i < std::size_t(columns) * rows; ++i) {
            check(pos <= end && end - pos >= 8);
            auto length = read(pos, 8);
            Reader first(length);
            auto n = first.u32();
            auto chars = first.u32();
            check(n <= end - pos && n >= 28 && chars <= (n - 28) / 2);
            auto label = 8 + chars * 2;
            const auto bodyStart = pos + label;
            const auto available = n - label;
            pos += n;
            auto head = read(bodyStart, std::min(available, 24u));
            Reader b(head);
            supports(b.u32() == i && b.u32() == block.size() && b.u32() == 256 && b.u32() == 256);
            if (!b.u32())
                continue;
            auto count = b.u32();
            check(count >= 4 && count <= available - 24);
            // This profile stores a single zlib member per fixed-size block.
            // Do not load the block's unrelated trailer into memory.
            supports(count - 4 <= compressBound(block.size()));
            auto body = read(bodyStart + 24, count);
            Reader little(body, Endian::Little);
            auto payload = little.u32();
            check(payload == little.remaining());
            auto compressed = little.take(payload);
            uLongf output_bytes = block.size();
            check(uncompress(block.data(), &output_bytes, compressed.data(), payload) == Z_OK &&
                  output_bytes == block.size());
            paint(Id(i % columns) * 256, Id(i / columns) * 256, block);
        }
    }
    void tiles(const Raster& source, Id dx, Id dy, unsigned opacity, spiderui::Image* image = nullptr) {
        auto& target = image ? *image : *output;
        constexpr unsigned plane = 256 * 256;
        supports(source.channels == 5);
        blocks(source, [&](Id left, Id top, const Bytes& block) {
            for (unsigned y = 0; y < 256 && top + y < source.height; ++y) {
                auto sy = dy + top + y;
                if (sy < 0 || sy >= target.height)
                    continue;
                for (unsigned x = 0; x < 256 && left + x < source.width; ++x) {
                    auto sx = dx + left + x;
                    auto offset = y * 256 + x;
                    if (sx < 0 || sx >= target.width || !block[offset])
                        continue;
                    auto* c = block.data() + plane + offset * 4;
                    const std::uint8_t rgb[]{c[2], c[1], c[0]};
                    auto* dest = target.rgba.data() + 4 * (std::size_t(sy) * target.width + sx);
                    over(dest, rgb, (unsigned(block[offset]) * opacity + 128) / 256);
                }
            }
        });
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
        if (p[0] == std::round(p[0]) && p[1] == std::round(p[1]) && p[2] == p[0] + source.width && p[3] == p[1] &&
            p[4] == p[0] && p[5] == p[1] + source.height && p[6] == p[2] && p[7] == p[5]) {
            tiles(source, Id(p[0]) + item.offset_x, Id(p[1]) + item.offset_y, opacity);
            return;
        }
        placed(source, p, item.offset_x, item.offset_y, opacity);
    }
    void placed(const Raster&, const std::array<double, 8>&, Id, Id, unsigned);
    void load() {
        Query c(db, "SELECT * FROM Canvas ORDER BY MainId LIMIT 1");
        supports(c.step());
        canvas_id = c.integer("MainId");
        work_time_ms = std::max<std::int64_t>(0, c.integer("CanvasWorkTime"));
        dpi = c.real("CanvasResolution", 144);
        unit = c.integer("CanvasUnit");
        profile = c.data("CanvasSimulateSrcProfile");
        root = c.integer("CanvasRootFolder");
        active = c.integer("CanvasCurrentLayer");
        page_width = c.real("CanvasWidth");
        page_height = c.real("CanvasHeight");
        const auto color = c.integer("CanvasDefaultColorTypeIndex");
        if (color >= 0 && color <= int(ExpressionColor::Monochrome))
            expression = ExpressionColor(color);
        supports(page_width > 0 && page_height > 0 && page_width <= capacity::extent &&
                 page_height <= capacity::extent && c.integer("CanvasChannelBytes", 1) == 1 &&
                 c.integer("CanvasDefaultChannelOrder", 33) == 33);
        w = unsigned(page_width);
        h = unsigned(page_height);
        Query rows(db, "SELECT * FROM Layer WHERE CanvasId=?");
        rows.bind(1, c.integer("MainId"));
        parent.clear();
        while (rows.step()) {
            auto id = rows.integer("MainId");
            check(id > 0 && !nodes.contains(id));
            auto& l = nodes[id];
            l.name = rows.text("LayerName");
            l.offset_x = rows.integer("LayerOffsetX");
            l.offset_y = rows.integer("LayerOffsetY");
            const auto folder = rows.integer("LayerFolder");
            l.folder = folder != 0;
            l.collapsed = (folder & 16) != 0;
            l.draft = rows.integer("DraftLayer") != 0;
            l.alpha_lock = (rows.integer("LayerLock") & 2) != 0;
            if (rows.integer("LayerUsePaletteColor")) {
                const auto channel = [&](const char* field) { return std::uint32_t(rows.integer(field)) >> 24; };
                l.label = (channel("LayerPaletteRed") << 16) | (channel("LayerPaletteGreen") << 8) |
                          channel("LayerPaletteBlue");
            }
            l.line_color = rows.integer("DrawColorEnable") != 0;
            l.type = rows.integer("LayerType");
            l.next = rows.integer("LayerNextIndex");
            l.first = rows.integer("LayerFirstChildIndex");
            l.visible = rows.integer("LayerVisibility", 1) & 1;
            l.locked = rows.integer("LayerLock") & 1;
            l.mode = unsigned(rows.integer("LayerComposite"));
            l.mask = rows.integer("LayerLayerMaskMipmap");
            l.mask_thumbnail = rows.integer("LayerLayerMaskThumbnail");
            l.use_mask = l.mask && (rows.integer("LayerVisibility", 1) & 2);
            l.clipped = rows.integer("LayerClip") != 0;
            auto alpha = rows.integer("LayerOpacity", 256);
            check(alpha >= 0 && alpha <= 256);
            l.opacity = unsigned(alpha);
            l.uuid = rows.text("LayerUuid");
            l.link = rows.text("LinkLayerUUID");
            l.item = rows.text("LinkLayerItemUUID");
            if (l.item.empty())
                l.item = rows.text("BankItemUuid");
            l.light_table = rows.integer("LightTableReferCell") != 0;
            l.audio = l.type == 8720 || rows.integer("AudioLayer") != 0;
            l.animation = rows.integer("AnimationFolder") != 0;
            l.raster = rows.integer("LayerRenderMipmap");
            l.thumbnail = rows.integer("LayerRenderThumbnail");
            l.embedded = rows.integer("ResizableOriginalMipmap");
            l.stroke = rows.integer("VectorNormalStrokeIndex");
            l.vector = l.stroke || rows.integer("DrawToRenderOffscreenType") == 10;
            l.placement = rows.data("ResizableImageInfo");
            l.keyframes = rows.integer("TimeLineLayerKeyFrameEnabled") != 0;
            l.keyframes_disabled = rows.integer("TimeLineLayerKeyFrameEnabled", -1) == 0;
            if (l.type == 512) {
                l.camera = rows.data("Camera2DResizableImageInfo");
                l.camera_center = {rows.real("Camera2DOriginalFrameCenterX", w * .5),
                                   rows.real("Camera2DOriginalFrameCenterY", h * .5)};
            }
            auto xy = [&](const char* a, const char* b) {
                auto x = rows.integer(a), y = rows.integer(b);
                supports(x >= INT_MIN && x <= INT_MAX && y >= INT_MIN && y <= INT_MAX);
                return x + y;
            };
            l.mask_x = xy("LayerMaskOffsetX", "LayerMaskOffscrOffsetX") + l.offset_x;
            l.mask_y = xy("LayerMaskOffsetY", "LayerMaskOffscrOffsetY") + l.offset_y;
            if (l.type == 2) {
                auto recipe = rows.data("GradationFillInfo");
                if (!recipe.empty()) {
                    const std::array handlers{
                        rows.integer("DrawToRenderOffscreenType"),   rows.integer("DrawToRenderMipmapType"),
                        rows.integer("MoveOffsetAndExpandType"),     rows.integer("FixOffsetAndExpandType"),
                        rows.integer("RenderBoundForLayerMoveType"), rows.integer("SetRenderThumbnailInfoType"),
                        rows.integer("DrawRenderThumbnailType")};
                    l.fill = std::make_shared<const ClipLayout::Fill>(
                        ClipLayout::Fill{std::move(recipe), handlers, l.offset_x, l.offset_y});
                }
            }
            read_native_effects(l, rows);
            l.x = xy("LayerOffsetX", "LayerRenderOffscrOffsetX");
            l.y = xy("LayerOffsetY", "LayerRenderOffscrOffsetY");
            l.color = {std::uint8_t(rows.integer("DrawColorMainRed") >> 24),
                       std::uint8_t(rows.integer("DrawColorMainGreen") >> 24),
                       std::uint8_t(rows.integer("DrawColorMainBlue") >> 24)};
            if (l.light_table && l.embedded && !l.link.empty())
                proxies.emplace(l.link, id);
        }
        supports(nodes.contains(root));
        // The bottom canvas child is the special paper object. Other
        // monochrome fills, including white ones inside cels, are artwork.
        const auto first = nodes.at(root).first;
        if (first && nodes.contains(first) && nodes.at(first).type == 1584) {
            Query item(db, "SELECT * FROM Layer WHERE MainId=?");
            item.bind(1, first);
            check(item.step());
            const auto& p = nodes.at(first);
            paper_id = first;
            paper = ClipPaper{p.name,
                              {std::uint32_t(item.integer("DrawColorMainRed")),
                               std::uint32_t(item.integer("DrawColorMainGreen")),
                               std::uint32_t(item.integer("DrawColorMainBlue"))},
                              p.opacity,
                              p.visible};
        }
        // Non-pixel canvas dimensions (for example A4 in millimetres)
        // must not be used as pixel counts. Use the stored canvas grid.
        if (unit) {
            try {
                auto grid = raster(nodes.at(root).raster, true);
                w = grid.width;
                h = grid.height;
            } catch (const Unsupported&) {
                supports((unit == 2 || unit == 3) && dpi > 0);
                const auto units_per_inch = unit == 2 ? 25.4 : 1.;
                double x = std::round(c.real("CanvasWidth") * dpi / units_per_inch),
                       y = std::round(c.real("CanvasHeight") * dpi / units_per_inch);
                supports(x >= 1 && x <= capacity::extent && y >= 1 && y <= capacity::extent);
                w = unsigned(x);
                h = unsigned(y);
            }
        }
        supports(w && h && std::uint64_t(w) * h <= max_canvas_pixels);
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
};
using Db = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
Db database(Chunks&);
void select_exposures(ReaderState&);
spiderui::Picture vector_preview(ReaderState&, Id layer);
spiderui::Picture native_preview(ReaderState&, Id owner, const TimelineStage* stage = nullptr, double frame = 0,
                                 bool apply_camera = true);
}  // namespace retas::studio::media::clip_detail
