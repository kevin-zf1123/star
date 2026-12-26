#include "spider_blocks.hpp"
#include "spider_plugins.hpp"
#include "../project/light_archive.hpp"
#include "../drawing_planes.hpp"
#include "retas/brush/archive.hpp"
#include "retas/capacity.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace retas::studio::media {
namespace {
using namespace spider;
constexpr auto le = Endian::Little;
bool flag(Reader& r) {
    const auto v = r.u8();
    expect(v <= 1);
    return v != 0;
}
std::string text(Reader& r) {
    const auto b = r.string();
    expect(std::ranges::find(b, 0) == b.end());
    return {b.begin(), b.end()};
}
void put(Writer& w, Length l) {
    w.f64(l.value);
    w.i32(l.unit);
    w.f64(l.reference);
}
Length length(Reader& r) {
    Length l{r.f64(), r.i32(), r.f64()};
    expect(std::isfinite(l.value) && std::isfinite(l.reference));
    return l;
}
void put(Writer& w, const CommonElement& c) {
    w.i32(c.width);
    w.i32(c.height);
    w.i32(c.depth);
    w.f64(c.resolution);
    w.string(c.name);
    for (auto f : c.flags)
        w.i32(f);
    w.u64(c.color);
    w.i32(c.x);
    w.i32(c.y);
    for (auto l : c.position)
        put(w, l);
    w.i32(c.opacity);
    w.i32(c.opacity_mode);
    w.i32(c.field_14);
    w.section(c.suffix);
}
void get(Reader& r, CommonElement& c) {
    c.width = r.i32();
    c.height = r.i32();
    c.depth = r.i32();
    c.resolution = r.f64();
    expect(c.width >= 0 && c.height >= 0 && c.width <= capacity::extent && c.height <= capacity::extent &&
           std::isfinite(c.resolution) && c.resolution > 0);
    c.name = r.string();
    for (auto& f : c.flags)
        f = r.i32();
    c.color = r.u64();
    c.x = r.i32();
    c.y = r.i32();
    for (auto& l : c.position)
        l = length(r);
    c.opacity = r.i32();
    c.opacity_mode = r.i32();
    c.field_14 = r.i32();
    c.suffix = r.section().rest();
}
Bytes pack_info(const SpiderInfo& h) {
    Writer w(le);
    expect(h.work_time_ms >= 0 && h.expression <= ExpressionColor::Monochrome);
    w.string(h.name);
    w.u32(h.encoding.code_page);
    w.u64(h.work_time_ms);
    w.u8(unsigned(h.expression));
    w.u8(h.paper.has_value());
    if (h.paper) {
        auto& p = *h.paper;
        expect(p.opacity <= 256);
        w.string(p.name);
        for (auto c : p.color)
            w.u32(c);
        w.u16(p.opacity);
        w.u8(p.visible);
    }
    w.u8(h.frames.has_value());
    if (h.frames) {
        const auto& p = *h.frames;
        expect(p.valid());
        for (auto n : {p.width, p.height, p.drawing_width, p.drawing_height, p.offset_x, p.offset_y})
            w.f64(n);
        for (auto n : p.margins)
            w.f64(n);
        for (auto n : p.safe)
            w.f64(n);
        w.u8(p.anchor);
        w.u8(p.drawing);
        w.u8(p.action);
        w.u8(p.show);
        w.u8(p.show_action);
        w.u8(p.designation);
        w.u32(p.flags);
    }
    validate_profile(h.profile);
    w.u8(unsigned(h.profile.intent));
    w.u8(h.profile.compensate_black);
    w.u8(h.profile.preview);
    w.section(h.profile.working);
    w.section(h.profile.proof);
    return std::move(w.data);
}
SpiderInfo unpack_info(Reader r) {
    SpiderInfo h;
    h.name = text(r);
    h.encoding.code_page = r.u32();
    const auto time = r.u64();
    expect(time <= INT64_MAX && h.encoding.code_page > 0);
    h.work_time_ms = std::int64_t(time);
    h.expression = ExpressionColor(r.u8());
    expect(h.expression <= ExpressionColor::Monochrome);
    if (flag(r)) {
        auto& p = h.paper.emplace();
        p.name = text(r);
        for (auto& c : p.color)
            c = r.u32();
        p.opacity = r.u16();
        p.visible = flag(r);
        expect(p.opacity <= 256);
    }
    if (flag(r)) {
        auto& p = h.frames.emplace();
        p.width = r.f64();
        p.height = r.f64();
        p.drawing_width = r.f64();
        p.drawing_height = r.f64();
        p.offset_x = r.f64();
        p.offset_y = r.f64();
        for (auto& m : p.margins)
            m = r.f64();
        for (auto& m : p.safe)
            m = r.f64();
        p.anchor = r.u8();
        p.drawing = flag(r);
        p.action = flag(r);
        p.show = flag(r);
        p.show_action = flag(r);
        p.designation = r.u8();
        p.flags = r.u32();
        expect(p.valid());
    }
    h.profile.intent = RenderingIntent(r.u8());
    expect(h.profile.intent <= RenderingIntent::Absolute);
    h.profile.compensate_black = flag(r);
    h.profile.preview = flag(r);
    auto icc = [&](ICC& v) {
        auto b = r.take(r.u32());
        v.assign(b.begin(), b.end());
    };
    icc(h.profile.working);
    icc(h.profile.proof);
    validate_profile(h.profile);
    expect(!r.remaining());
    return h;
}
Bytes pack_root(const DocumentData& doc) {
    Writer w(le);
    w.u16(doc.version);
    w.u8(doc.dga);
    w.i32(doc.current_layer);
    const auto& b = doc.base;
    for (const auto& l : b.lengths)
        put(w, l);
    w.i32(b.frame_mode);
    w.f64(b.scale);
    w.f64(b.dpi);
    w.f64(b.dialog_dpi);
    w.i32(b.flags);
    w.section(b.suffix);
    w.section(doc.layer_suffix);
    w.section(doc.trailing);
    return std::move(w.data);
}
void unpack_root(Reader r, DocumentData& doc) {
    doc.version = r.u16();
    doc.dga = flag(r);
    doc.current_layer = r.i32();
    expect(doc.version < 0x200);
    auto& b = doc.base;
    for (auto& l : b.lengths)
        l = length(r);
    b.frame_mode = r.i32();
    b.scale = r.f64();
    b.dpi = r.f64();
    b.dialog_dpi = r.f64();
    b.flags = r.i32();
    b.suffix = r.section().rest();
    doc.layer_suffix = r.section().rest();
    doc.trailing = r.section().rest();
    expect(!r.remaining() && std::isfinite(b.scale) && std::isfinite(b.dialog_dpi) && b.dpi > 0 &&
           std::isfinite(b.dpi) && b.width() > 0 && b.height() > 0 && b.width() <= capacity::extent &&
           b.height() <= capacity::extent);
}
constexpr unsigned side = Raster::tile_side;
unsigned cells(unsigned px) {
    return (px + side - 1) / side;
}
void compatible(const Raster& im, const CommonElement& c) {
    expect(im.width == c.width && im.height == c.height && im.depth == c.depth && im.resolution == c.resolution &&
           im.width > 0 && im.height > 0);
}
void store_grid(WriterTree& archive, Key key, const Raster& image, unsigned pitch, Kind kind, Key address) {
    expect(image.color_order == Raster(image.width, image.height, image.depth, image.resolution).color_order);
    const auto cols = cells(image.width), rows = cells(image.height);
    Writer w(le);
    w.u32(image.width);
    w.u32(image.height);
    w.u8(image.depth);
    w.u8(image.color_order);
    w.u16(pitch);
    w.f64(image.resolution);
    w.u32(cols);
    w.u32(rows);
    w.u32(unsigned(image.tiles.size()));
    auto id = archive.add(kind, key, address, std::move(w.data));
    // Pitch describes the relation to the drawing, never a tile multiplier.
    // Both 8x line families live on the same physical sample grid as RGB.
    archive.file.logical_tiles += std::uint64_t(cols) * rows;
    for (auto& [coord, t] : image.tiles) {
        expect(unsigned(coord.x) < cols && unsigned(coord.y) < rows && t && t.byte_size() == image.tile_bytes());
        archive.add_tile(id, std::uint64_t(coord.y) * cols + coord.x, t);
    }
}
Raster read_grid(ReaderTree& file, Key id, unsigned& pitch) {
    auto r = file.get(id);
    const auto w = r.i32(), h = r.i32();
    const auto depth = r.u8(), order = r.u8();
    pitch = r.u16();
    Raster image(w, h, depth, r.f64());
    expect(image.color_order == order);
    const auto cols = r.u32(), rows = r.u32(), count = r.u32();
    expect(!r.remaining() && cols == cells(w) && rows == cells(h) && count == file.children(id).size() &&
           count <= std::uint64_t(cols) * rows);
    file.file.logical_tiles += std::uint64_t(cols) * rows;
    for (auto part : file.children(id)) {
        const auto& record = file.consume(part);
        expect(record.kind == tile && record.index < std::uint64_t(cols) * rows && record.raw == image.tile_bytes());
        const TileCoord at{int(record.index % cols), int(record.index / cols)};
        expect(image.tiles.emplace(at, record.pixels).second);
    }
    return image;
}
void store_pixels(WriterTree& archive, Key key, const Layer& owner, const Plane& p) {
    compatible(*p.raster, p.common);
    store_grid(archive, key, *p.raster, line_bitmap_scale(owner, p), raster, 0);
}
void load_pixels(ReaderTree& file, Key id, const Layer& owner, Plane& p) {
    unsigned pitch = 0;
    p.raster = read_grid(file, id, pitch);
    compatible(*p.raster, p.common);
    expect(pitch == line_bitmap_scale(owner, p));
    p.pixels_changed = true;
}
using Mask = std::shared_ptr<const Raster>;
Mask descriptor(const Mask& pixels) {
    if (!pixels)
        return {};
    expect(pixels->depth == 8 && pixels->color_order == 0);
    return std::make_shared<const Raster>(pixels->width, pixels->height, 8, pixels->resolution);
}
// The descriptor distinguishes a reveal-all mask from a missing mask.
// Coverage lives in independently compressible tiles next to its graph.
void put_graph(WriterTree& store, Kind kind, Key parent, Key index, const fx::Stack& effects, const Mask& owner) {
    auto stack = effects;
    for (auto& node : stack.nodes)
        node.mask = descriptor(node.mask);
    auto id = store.add(kind, parent, index, fx::encode_graph(stack, kind == workflow ? parent : index));
    if (owner)
        store_grid(store, id, *owner, 1, coverage, 0);
    for (std::size_t i = 0; i < effects.nodes.size(); ++i)
        if (auto& mask = effects.nodes[i].mask)
            store_grid(store, id, *mask, 1, coverage, i + 1);
}
void bind_masks(ReaderTree& file, Key graph, fx::Stack& stack, Mask& owner) {
    std::set<std::uint64_t> bound;
    for (auto id : file.list(graph, coverage, false)) {
        auto index = file.at(id).index;
        expect(index <= stack.nodes.size() && bound.insert(index).second);
        auto& dest = index ? stack.nodes[index - 1].mask : owner;
        unsigned pitch{};
        auto image = read_grid(file, id, pitch);
        expect(dest && dest->tiles.empty() && image.width == dest->width && image.height == dest->height &&
               image.resolution == dest->resolution && image.depth == 8 && pitch == 1);
        dest = std::make_shared<const Raster>(std::move(image));
    }
}
Bytes appearance_bytes(const DocumentData& d) {
    if (std::ranges::none_of(d.layers, [](auto& l) { return bool(l.appearance.mask) || l.image_material(); }) &&
        std::ranges::none_of(d.groups, [](auto& g) { return bool(g.mask); }))
        return brush::encode_ink(d);
    auto detached = d;
    for (auto& l : detached.layers) {
        l.appearance.mask = descriptor(l.appearance.mask);
        l.appearance.material.reset();
    }
    for (auto& g : detached.groups)
        g.mask = descriptor(g.mask);
    return brush::encode_ink(detached);
}
void index_ok(int current, std::size_t count) {
    expect((current == -1 || (current >= 0 && std::size_t(current) < count)) && count <= 262144);
}
void put_layer(WriterTree& table, Key root, const Layer& l, std::size_t ordinal) {
    Writer w(le);
    w.u32(l.family);
    w.u8(l.opaque);
    if (l.opaque)
        w.section(l.opaque_record);
    else {
        index_ok(l.current_plane, l.planes.size());
        put(w, l.common);
        w.i32(l.current_plane);
        w.section(l.plane_suffix);
        w.section(l.suffix);
    }
    const auto id = table.add(layer, root, ordinal, std::move(w.data));
    put_graph(table, workflow, id, 0, l.appearance.effects, l.appearance.mask);
    if (l.opaque)
        return;
    if (auto* placed = l.image_material()) {
        const auto& source = *placed->source;
        expect(source.depth == 32 && source.can_edit() &&
               std::uint64_t(source.width) * source.height <= 128ull * 1024 * 1024);
        Writer matrix(le);
        for (double v : placed->from_unit) {
            expect(std::isfinite(v));
            matrix.f64(v);
        }
        auto key = table.add(material, id, 0, std::move(matrix.data));
        store_grid(table, key, source, 1, raster, 0);
    }
    if (!l.specific.empty())
        table.add(vector, id, 0, l.specific);
    for (std::size_t i = 0; i < l.planes.size(); ++i) {
        const auto& p = l.planes[i];
        Writer q(le);
        q.u32(p.family);
        q.u8(p.opaque);
        if (p.opaque)
            q.section(p.opaque_record);
        else {
            put(q, p.common);
            q.section(p.suffix);
            q.u8(bool(p.raster));
            // Keep family-specific bytes after the old offscreen. Never
            // serialize a stale, second bitmap alongside the editable tiles.
            if (p.raster && !p.specific.empty()) {
                Reader legacy(p.specific);
                (void)legacy.section();
                q.section(legacy.take(legacy.remaining()));
            } else
                q.u32(0);
        }
        const auto child = table.add(plane, id, i, std::move(q.data));
        if (p.opaque)
            continue;
        if (p.raster)
            store_pixels(table, child, l, p);
        else if (!p.specific.empty())
            table.add(vector, child, 0, p.specific);
    }
}
Layer get_layer(ReaderTree& tree, Key id) {
    Layer l;
    auto r = tree.get(id);
    l.family = r.u32();
    l.opaque = flag(r);
    const auto& graph = tree.consume(tree.one(id, workflow));
    l.appearance.effects = fx::decode_graph(graph.content, id);
    if (l.opaque)
        l.opaque_record = r.section().rest();
    else {
        get(r, l.common);
        l.current_plane = r.i32();
        l.plane_suffix = r.section().rest();
        l.suffix = r.section().rest();
        if (auto x = tree.one(id, vector, true))
            l.specific = tree.consume(x).content;
        auto planes = tree.list(id, plane);
        index_ok(l.current_plane, planes.size());
        l.planes.reserve(planes.size());
        for (const auto child : planes) {
            auto& p = l.planes.emplace_back();
            auto q = tree.get(child);
            p.family = q.u32();
            p.opaque = flag(q);
            if (p.opaque)
                p.opaque_record = q.section().rest();
            else {
                get(q, p.common);
                p.suffix = q.section().rest();
                bool pixels = flag(q);
                auto extra = q.section();
                if (pixels) {
                    if (extra.remaining()) {
                        p.specific.resize(4);
                        auto b = extra.take(extra.remaining());
                        p.specific.insert(p.specific.end(), b.begin(), b.end());
                    }
                    load_pixels(tree, tree.one(child, raster), l, p);
                } else {
                    expect(!extra.remaining());
                    if (auto x = tree.one(child, vector, true))
                        p.specific = tree.consume(x).content;
                }
            }
            expect(!q.remaining());
        }
    }
    expect(!r.remaining());
    return l;
}
}  // namespace
SpiderFile encode_spider(const DocumentData& d, const SpiderInfo& info, const SpiderFile* previous,
                         std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("spider.cancelled");
    if (d.encoded_reference)
        return encode_spider(d.materialize_reference(stop), info, previous, stop);
    expect(!d.unrestored_external_content && !d.layers.empty());
    index_ok(d.current_layer, d.layers.size());
    WriterTree file;
    file.add(meta, 0, 0, pack_info(info));
    if (info.thumbnail) {
        const auto& thumb = *info.thumbnail;
        expect(thumb.width > 0 && thumb.height > 0 && thumb.width <= 2048 && thumb.height <= 2048 &&
               thumb.rgba.size() == std::size_t(thumb.width) * thumb.height * 4);
        Writer preview_bytes(le);
        preview_bytes.u32(thumb.width);
        preview_bytes.u32(thumb.height);
        preview_bytes.raw(thumb.rgba);
        file.add(preview, 0, 0, std::move(preview_bytes.data));
    }
    auto root = file.add(tree, 0, 0, pack_root(d));
    for (std::size_t i = 0; i < d.layers.size(); ++i) {
        if (stop.stop_requested())
            throw std::runtime_error("spider.cancelled");
        put_layer(file, root, d.layers[i], i);
    }
    for (auto& group : d.groups)
        if (!group.effects.nodes.empty() || group.mask) {
            expect(group.id && !group.effects.adjustment);
            put_graph(file, directory_graph, root, group.id, group.effects, group.mask);
        }
    if (auto style = appearance_bytes(d); !style.empty())
        file.add(appearance, root, 0, std::move(style));
    if (!d.preview.empty())
        file.add(cache, root, 0, d.preview);
    if (info.light) {
        auto j = exchange::Json::object();
        light_archive::put(j, *info.light);
        auto bytes = exchange::Json::to_msgpack(j);
        file.add(light, 0, 0, {bytes.begin(), bytes.end()});
    }
    auto objects = object_bytes(d);
    if (!objects.empty()) {
        file.add(extra, 0, object_table, objects);
        file.file.extensions.emplace(object_table, std::move(objects));
    }
    if (previous)
        for (const auto& [key, b] : previous->extensions) {
            expect(key);
            if (key == object_table) {
                if (supported_objects(b))
                    continue;
                expect(!file.file.extensions.contains(object_table));
            }
            file.add(extra, 0, key, b);
            file.file.extensions.emplace(key, b);
        }
    return file.finish(previous, stop);
}
SpiderDrawing decode_spider(std::shared_ptr<const Bytes> bytes, std::stop_token stop) {
    ReaderTree file(std::move(bytes), stop);
    SpiderDrawing out;
    out.info = unpack_info(file.get(file.one(0, meta)));
    if (auto at = file.one(0, preview, true))
        out.info.thumbnail = spider::thumbnail(file.get(at));
    const auto root = file.one(0, tree);
    auto& d = out.drawing;
    unpack_root(file.get(root), d);
    const auto layers = file.list(root, layer);
    expect(!layers.empty());
    index_ok(d.current_layer, layers.size());
    d.layers.reserve(layers.size());
    for (Key k : layers) {
        if (stop.stop_requested())
            throw std::runtime_error("spider.cancelled");
        d.layers.push_back(get_layer(file, k));
    }
    if (auto id = file.one(root, cache, true))
        d.preview = file.consume(id).content;
    if (auto id = file.one(root, appearance, true))
        expect(brush::attach_ink(d, file.consume(id).content));
    for (std::size_t i = 0; i < layers.size(); ++i) {
        auto& a = d.layers[i].appearance;
        bind_masks(file, file.one(layers[i], workflow), a.effects, a.mask);
        if (auto id = file.one(layers[i], material, true)) {
            auto& layer = d.layers[i];
            expect(layer.planes.size() == 1 && layer.planes[0].raster && !a.material);
            auto stored = std::make_shared<ImageMaterial>();
            auto r = file.get(id);
            for (auto& v : stored->from_unit) {
                v = r.f64();
                expect(std::isfinite(v));
            }
            expect(!r.remaining());
            unsigned pitch{};
            auto source = read_grid(file, file.one(id, raster), pitch);
            expect(source.depth == 32 && source.can_edit() && pitch == 1 &&
                   std::uint64_t(source.width) * source.height <= 128ull * 1024 * 1024);
            stored->source = std::make_shared<const Raster>(std::move(source));
            stored->rendered = *layer.planes[0].raster;
            a.material = std::move(stored);
        }
    }
    std::set<std::uint64_t> saved_groups;
    for (auto id : file.list(root, directory_graph, false)) {
        auto& entry = file.consume(id);
        auto at = std::ranges::find(d.groups, entry.index, &LayerGroup::id);
        expect(at != d.groups.end() && saved_groups.insert(entry.index).second);
        at->effects = fx::decode_graph(entry.content, entry.index);
        expect(!at->effects.adjustment);
        bind_masks(file, id, at->effects, at->mask);
    }
    if (auto id = file.one(0, light, true)) {
        auto& blob = file.consume(id).content;
        out.info.light = light_archive::read(exchange::Json::from_msgpack(blob.begin(), blob.end()));
    }
    for (auto id : file.list(0, extra, false)) {
        auto& r = file.consume(id);
        expect(r.index && file.file.extensions.emplace(r.index, r.content).second);
        if (r.index == object_table && supported_objects(r.content))
            restore_objects(d, r.content);
    }
    out.file = file.finish();
    return out;
}
std::shared_ptr<const Thumbnail> spider::thumbnail(Reader r) {
    auto result = std::make_shared<Thumbnail>();
    auto w = r.u32(), h = r.u32();
    expect(w && h && w <= 2048 && h <= 2048 && r.remaining() == std::uint64_t(w) * h * 4);
    result->width = int(w);
    result->height = int(h);
    result->rgba = r.rest();
    return result;
}
std::shared_ptr<const Thumbnail> read_spider_thumbnail(const std::filesystem::path& path) {
    auto data = spider::preview_bytes(path);
    if (data.empty())
        return {};
    return spider::thumbnail(Reader(data, Endian::Little));
}
SpiderDrawing read_spider(const std::filesystem::path& path, std::stop_token stop) {
    return decode_spider(std::make_shared<const Bytes>(read_file(path)), stop);
}
}  // namespace retas::studio::media
