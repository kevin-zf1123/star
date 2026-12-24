#include "clip_tiles.hpp"
#include "clip_output.hpp"
#include "../../vector/vector_byte_sink.hpp"
#include "../../io/image/preview_png.hpp"
#include <algorithm>
#include <utility>
#include <vector>

namespace retas::studio::media::clip_detail {
namespace {
constexpr int edge = 256;
constexpr int plane = edge * edge;
constexpr unsigned empty_block = 104;
void array_header(Writer& writer, std::string_view key, unsigned count) {
    write_name(writer, key);
    writer.u32(12);
    writer.u32(count);
    writer.u32(4);
}
Bytes attributes(int width, int height, const std::vector<unsigned>& lengths, bool paper, bool mask = false) {
    Writer out;
    out.u32(16);
    out.u32(102);
    out.u32(paper ? 58 : 42);
    out.u32(34 + 4 * unsigned(lengths.size()));
    write_name(out, "Parameter");
    for (int n : {width,
                  height,
                  (width + edge - 1) / edge,
                  (height + edge - 1) / edge,
                  mask ? 1 : 33,
                  1,
                  mask ? 0 : 4,
                  mask ? 1 : 5,
                  mask ? 0 : plane,
                  mask ? 0 : 4,
                  mask ? 0 : 4 * edge,
                  1,
                  edge,
                  mask ? 0 : plane,
                  edge,
                  edge,
                  8,
                  8,
                  0,
                  0})
        out.u32(n);
    write_name(out, "InitColor");
    // CSP's paper uses an opaque initialized surface. The paper color
    // comes from DrawColorMain, so no full-canvas bitmap is required.
    if (paper) {
        for (unsigned n : {20u, 1u, 0xffffffffu, 4u, 4u, 0u, 0u, 0u, 0u})
            out.u32(n);
    } else
        for (int n : {20, 0, 0, 0, 4})
            out.u32(n);
    array_header(out, "BlockSize", unsigned(lengths.size()));
    for (auto n : lengths)
        out.u32(n);
    return std::move(out.data);
}
void record(Writer& out, int i, const Bytes& compressed, int block_bytes = plane * 5) {
    out.u32(compressed.empty() ? empty_block : 112 + unsigned(compressed.size()));
    write_name(out, "BlockDataBeginChunk");
    out.u32(i);
    out.u32(block_bytes);
    out.u32(edge);
    out.u32(edge);
    out.u32(!compressed.empty());
    if (!compressed.empty()) {
        out.u32(unsigned(compressed.size()) + 4);
        Writer length(Endian::Little);
        length.u32(unsigned(compressed.size()));
        out.raw(length.data);
        out.raw(compressed);
    }
    write_name(out, "BlockDataEndChunk");
}
void end_blocks(Writer& payload, unsigned count) {
    array_header(payload, "BlockStatus", count);
    for (unsigned i = 0; i < count; ++i)
        payload.u32(1);
    // Zero is the CLIP convention for an absent optional checksum.
    array_header(payload, "BlockCheckSum", count);
    for (unsigned i = 0; i < count; ++i)
        payload.u32(0);
}
}  // namespace

Id brush_mipmap(ClipStore& file, const brush::Mask& image) {
    const auto count = std::uint64_t(image.width) * image.height;
    if (image.width <= 0 || image.height <= 0 || count > max_canvas_pixels || image.pixels.size() != count)
        throw std::invalid_argument("clip.invalidDocument");
    const auto channels = image.color_channels();
    const int columns = (image.width + edge - 1) / edge, rows = (image.height + edge - 1) / edge;
    Writer out;
    std::vector<unsigned> lengths;
    Bytes raw(channels ? 5 * plane : plane);
    for (int i = 0; i < rows * columns; ++i) {
        std::ranges::fill(raw, 0);
        const int left = i % columns * edge, top = i / columns * edge;
        for (int y = 0; y < std::min(edge, image.height - top); ++y) {
            for (int x = 0; x < std::min(edge, image.width - left); ++x) {
                const auto from = std::size_t(y + top) * image.width + x + left;
                const auto to = y * edge + x;
                raw[to] = image.pixels[from];
                if (channels)
                    for (int c = 0; c < 3; ++c)
                        raw[plane + 4 * to + c] = image.tones[channels == 1 ? from : from * 3 + (2 - c)];
            }
        }
        const auto begin = out.data.size();
        record(out, i, compressed(raw), int(raw.size()));
        lengths.push_back(unsigned(out.data.size() - begin));
    }
    end_blocks(out, unsigned(lengths.size()));
    const Id surface = file.allocate("Offscreen"), info = file.allocate("MipmapInfo"), mip = file.allocate("Mipmap");
    file.row("Offscreen(MainId,CanvasId,LayerId,Attribute,BlockData)", surface, 1, 0,
             attributes(image.width, image.height, lengths, false, !channels), file.external(out.data));
    file.row("MipmapInfo(MainId,CanvasId,LayerId,ThisScale,Offscreen,NextIndex)", info, 1, 0, 100., surface, 0);
    file.row("Mipmap(MainId,CanvasId,LayerId,MipmapCount,BaseMipmapInfo)", mip, 1, 0, 1, info);
    return mip;
}

TileSource layer_source(const DocumentData& data, std::size_t index, std::optional<std::size_t> plane) {
    const auto& owner = data.layers.at(index);
    const auto& look = owner.appearance;
    if (!plane && !owner.opaque && owner.family == 0x10000100 && owner.planes.size() == 1 && !owner.common.x &&
        !owner.common.y && owner.common.opacity_mode == 1 && owner.common.resolution == data.base.dpi &&
        !look.monochrome && !look.tone.enabled) {
        const auto& p = owner.planes.front();
        if (!p.opaque && p.family == 0x10000001 && p.common.flags[1] && !p.common.flags[4] && !p.common.x &&
            !p.common.y && p.common.opacity_mode == 1 && p.common.opacity == 100 && p.raster && p.raster->can_edit() &&
            p.raster->resolution == data.base.dpi && p.raster->width == data.base.width() &&
            p.raster->height == data.base.height())
            return std::cref(*p.raster);
    }
    DocumentData isolated;
    isolated.base = data.base;
    isolated.dga = data.dga;
    isolated.layers.push_back(data.layers.at(index));
    auto& layer = isolated.layers.front();
    layer.common.flags[1] = layer.common.flags[2] = 1;
    layer.common.opacity = 100;
    layer.appearance.group = 0;
    layer.appearance.blend = 0;
    // The CLIP mask has its own alpha offscreen. Never bake it into the ink.
    layer.appearance.mask.reset();
    layer.appearance.effects = {};
    layer.appearance.clipped = false;
    if (plane) {
        for (std::size_t j = 0; j < layer.planes.size(); ++j)
            layer.planes[j].common.flags[1] = static_cast<int>(j == *plane);
        layer.planes.at(*plane).common.opacity = 100;
        layer.current_plane = static_cast<int>(*plane);
    }
    PreviewOptions options;
    options.drawing_plane_inks = true;
    options.drawing_vector_antialias = true;
    return PreviewScene(isolated, nullptr, {}, options);
}
ClipTiles::ClipTiles(ClipStore& store, int width, int height) : file_(store), width_(width), height_(height) {
    if (width <= 0 || height <= 0 || std::uint64_t(width) * height > max_canvas_pixels)
        throw std::invalid_argument("clip.invalidDocument");
    while (std::max(width, height) / scale_ > 1536)
        scale_ *= 2;
    preview_width_ = std::max(1, width / scale_);
    preview_height_ = std::max(1, height / scale_);
    preview_.resize(std::size_t(preview_width_) * preview_height_ * 4);
}
void ClipTiles::grid(int owner, int width, int height, const TileSource* source, unsigned opacity, Id existing,
                     bool mask_level) {
    const auto nx = (width + edge - 1) / edge, ny = (height + edge - 1) / edge;
    const unsigned count = unsigned(nx) * unsigned(ny);
    std::vector<unsigned> lengths(count, empty_block);
    Writer payload;
    if (source && std::holds_alternative<MaskSurface>(*source)) {
        mask_level = true;
        const auto& coverage = std::get<MaskSurface>(*source);
        const auto& pixels = coverage.pixels;
        supports(pixels.depth == 8 && !pixels.color_order);
        Bytes block(plane);
        for (unsigned i = 0; i < count; ++i) {
            const int left = int(i % nx) * edge, top = int(i / nx) * edge;
            std::ranges::fill(block, 0);
            for (int y = 0; y < edge && top + y < height; ++y) {
                const auto sy = Id(top + y) - coverage.y;
                if (sy < 0 || sy >= pixels.height)
                    continue;
                for (int x = 0; x < edge && left + x < width;) {
                    auto sx = Id(left + x) - coverage.x;
                    if (sx < 0) {
                        x += int(std::min<Id>(-sx, edge - x));
                        continue;
                    }
                    if (sx >= pixels.width)
                        break;
                    const auto n =
                        std::min({edge - x, width - left - x, pixels.width - int(sx), edge - int(sx % edge)});
                    auto dest = block.data() + edge * y + x;
                    auto tile = pixels.tiles.find({int(sx / edge), int(sy / edge)});
                    if (tile != pixels.tiles.end()) {
                        check(tile->second && tile->second->size() == plane);
                        const auto* begin = tile->second->data() + sy % edge * edge + sx % edge;
                        std::copy_n(begin, n, dest);
                    }
                    if (coverage.inverted)
                        for (int k = 0; k < n; ++k)
                            dest[k] = 255 - dest[k];
                    x += n;
                }
            }
            auto start = payload.data.size();
            const bool nonempty = std::ranges::any_of(block, [](auto b) { return b != 0; });
            record(payload, i, nonempty ? compressed(block) : Bytes{}, plane);
            lengths[i] = unsigned(payload.data.size() - start);
        }
        end_blocks(payload, count);
    } else if (source) {
        const auto* raster = std::get_if<RasterSource>(source);
        static_assert(edge == retas::Raster::tile_side);
        Bytes block(plane * 5);
        for (int i = 0; i < nx * ny; ++i) {
            if (raster && !raster->get().tiles.contains({i % nx, i / nx})) {
                record(payload, i, {});
                continue;
            }
            const int left = (i % nx) * edge, top = (i / nx) * edge;
            Rect rect{left, top, std::min(edge, width - left), std::min(edge, height - top)};
            std::optional<PreviewImage> tile;
            if (!raster) {
                tile.emplace(std::get<PreviewScene>(*source).render_layers(rect));
                if (std::ranges::none_of(tile->pixels(), [](const auto& p) { return p.a; })) {
                    record(payload, i, {});
                    continue;
                }
            }
            std::ranges::fill(block, 0);
            bool content = false;
            for (int y = 0; y < rect.height; ++y) {
                for (int x = 0; x < rect.width; ++x) {
                    const auto px = left + x, py = top + y;
                    Pixel p;
                    if (raster) {
                        // Premultiplying a translucent pixel to eight bits
                        // would irreversibly quantize the original colour.
                        p = raster->get().pixel(px, py);
                    } else {
                        const auto s = tile->pixels()[std::size_t(y) * rect.width + x];
                        p = vector_render_detail::byte_sink::straight(Pixel::rgba8(s.r, s.g, s.b, s.a));
                    }
                    const auto alpha = std::uint8_t(p.a >> 8);
                    // A disabled mask or later alpha edit can reveal the
                    // source pigment. Keep straight RGB at zero coverage too.
                    if (!alpha && !(raster && (p.r || p.g || p.b)))
                        continue;
                    content = true;
                    const auto at = y * edge + x;
                    block[at] = alpha;
                    auto* bgr = &block[plane + 4 * at];
                    bgr[0] = std::uint8_t(p.b >> 8);
                    bgr[1] = std::uint8_t(p.g >> 8);
                    bgr[2] = std::uint8_t(p.r >> 8);
                    if (opacity && px % scale_ == 0 && py % scale_ == 0 && px / scale_ < preview_width_ &&
                        py / scale_ < preview_height_) {
                        auto* dst = &preview_[4 * ((py / scale_) * preview_width_ + px / scale_)];
                        const std::uint8_t rgb[]{bgr[2], bgr[1], bgr[0]};
                        over(dst, rgb, (alpha * opacity + 128) / 256);
                    }
                }
            }
            auto begin = payload.data.size();
            record(payload, i, content ? compressed(block) : Bytes{});
            lengths[i] = unsigned(payload.data.size() - begin);
        }
        end_blocks(payload, count);
    }
    auto attr = attributes(width, height, lengths, paper_, mask_level);
    if (existing) {
        Query q(file_.db(), "SELECT BlockData FROM Offscreen WHERE MainId=? AND LayerId=?");
        q.bind(1, existing);
        q.bind(2, owner);
        if (!q.step())
            throw std::invalid_argument("clip.saveCopy");
        auto name = q.text("BlockData");
        if (q.step())
            throw std::invalid_argument("clip.saveCopy");
        if (name.empty()) {
            auto id = file_.external(payload.data);
            file_.change("UPDATE Offscreen SET Attribute=?,BlockData=? WHERE MainId=?", attr, id, existing);
        } else {
            file_.replace_external(name, payload.data);
            file_.change("UPDATE Offscreen SET Attribute=? WHERE MainId=?", attr, existing);
        }
        return;
    }
    auto key = file_.external(payload.data);
    offscreen_ = file_.editing() ? int(file_.allocate("Offscreen")) : offscreen_ + 1;
    file_.row("Offscreen(MainId,CanvasId,LayerId,Attribute,BlockData)", offscreen_, 1, owner, attr, key);
}
void ClipTiles::mipmap(int id, int owner, int w, int h, const TileSource* source, unsigned opacity) {
    if (w <= 0 || h <= 0 || std::uint64_t(w) * h > max_canvas_pixels)
        throw std::invalid_argument("clip.invalidDocument");
    if (file_.editing())
        level_ = int(file_.allocate("MipmapInfo")) - 1;
    const auto first = level_ + 1;
    double scale = 100.;
    for (;;) {
        grid(owner, w, h, scale == 100. ? source : nullptr, opacity, 0,
             source && std::holds_alternative<MaskSurface>(*source));
        ++level_;
        const bool last = std::max(w, h) < edge;
        file_.row("MipmapInfo(MainId,CanvasId,LayerId,ThisScale,Offscreen,NextIndex)", level_, 1, owner, scale,
                  offscreen_, last ? 0 : level_ + 1);
        if (last)
            break;
        if (file_.editing() && file_.allocate("MipmapInfo") != level_ + 1)
            throw std::invalid_argument("clip.saveCopy");
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
        scale *= .5;
    }
    file_.row("Mipmap(MainId,CanvasId,LayerId,MipmapCount,BaseMipmapInfo)", id, 1, owner, level_ - first + 1, first);
}
void ClipTiles::layer(int owner, const TileSource* source, unsigned opacity, bool allocate_ids) {
    const auto allocate = allocate_ids || file_.editing();
    auto mip = allocate ? int(file_.allocate("Mipmap")) : owner;
    auto thumbnail = allocate ? int(file_.allocate("LayerThumbnail")) : owner;
    mipmap(mip, owner, width_, height_, source, opacity);
    paper_ = false;
    this->thumbnail(owner, thumbnail);
    if (allocate && file_.change("UPDATE Layer SET LayerRenderMipmap=?,LayerRenderThumbnail=? WHERE MainId=?", mip,
                                 thumbnail, owner) != 1)
        throw std::invalid_argument("clip.saveCopy");
}
void ClipTiles::thumbnail(int owner, int thumbnail) {
    grid(owner, 512, 512, nullptr, 0);
    file_.row(
        "LayerThumbnail(MainId,CanvasId,LayerId,ThumbnailCanvasWidth,ThumbnailCanvasHeight,ThumbnailOffscreen,"
        "ThumbnailFixMode,ThumbnailSmallerNeedRefresh,ThumbnailSmallNeedRefresh,ThumbnailMiddleNeedRefresh,"
        "ThumbnailLargeNeedRefresh,ThumbnailLargerNeedRefresh,"
        "ThumbnailMiddle2xNeedRefresh,ThumbnailLarger2xNeedRefresh,"
        "ThumbnailSmallerNeedRefresh1,ThumbnailSmallNeedRefresh1,"
        "ThumbnailMiddleNeedRefresh1,ThumbnailLargeNeedRefresh1,"
        "ThumbnailLargerNeedRefresh1,ThumbnailMiddle2xNeedRefresh1,ThumbnailLarger2xNeedRefresh1,"
        "ThumbnailColorTypeBlack,ThumbnailColorTypeWhite,ThumbnailDrewUseCanvasAspect0,ThumbnailDrewUseCanvasAspect1)",
        thumbnail, 1, owner, width_, height_, offscreen_, -1, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 1,
        1, 1, 1);
}
void ClipTiles::rewrite(Id owner, Id base, Id thumbnail, const TileSource& source) {
    if (owner <= 0 || owner > INT_MAX || base <= 0)
        throw std::invalid_argument("clip.saveCopy");
    Query q(file_.db(), "SELECT BaseMipmapInfo,MipmapCount FROM Mipmap WHERE MainId=? AND LayerId=?");
    q.bind(1, base);
    q.bind(2, owner);
    if (!q.step())
        throw std::invalid_argument("clip.saveCopy");
    auto info = q.integer("BaseMipmapInfo");
    auto count = q.integer("MipmapCount");
    if (q.step() || count < 1 || count > 32)
        throw std::invalid_argument("clip.saveCopy");
    // Keep all existing owner and mipmap identities. Only the full-size
    // surface is authoritative. Invalidate smaller cached views on edit.
    int w = width_, h = height_;
    for (Id i = 0; i < count; ++i) {
        Query level(file_.db(), "SELECT Offscreen,NextIndex FROM MipmapInfo WHERE MainId=? AND LayerId=?");
        level.bind(1, info);
        level.bind(2, owner);
        if (!info || !level.step())
            throw std::invalid_argument("clip.saveCopy");
        auto surface = level.integer("Offscreen");
        info = level.integer("NextIndex");
        if (surface <= 0 || level.step())
            throw std::invalid_argument("clip.saveCopy");
        grid(int(owner), w, h, i ? nullptr : &source, 0, surface, std::holds_alternative<MaskSurface>(source));
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
    }
    if (info)
        throw std::invalid_argument("clip.saveCopy");
    if (thumbnail) {
        Query thumb(file_.db(), "SELECT ThumbnailOffscreen FROM LayerThumbnail WHERE MainId=? AND LayerId=?");
        thumb.bind(1, thumbnail);
        thumb.bind(2, owner);
        if (!thumb.step())
            throw std::invalid_argument("clip.saveCopy");
        auto surface = thumb.integer("ThumbnailOffscreen");
        if (thumb.step())
            throw std::invalid_argument("clip.saveCopy");
        if (surface)
            grid(int(owner), 512, 512, nullptr, 0, surface);
        file_.change("UPDATE LayerThumbnail SET ThumbnailSmallerNeedRefresh=50,ThumbnailSmallNeedRefresh=50,"
                     "ThumbnailMiddleNeedRefresh=50,ThumbnailLargeNeedRefresh=50,ThumbnailLargerNeedRefresh=50,"
                     "ThumbnailMiddle2xNeedRefresh=50,ThumbnailLarger2xNeedRefresh=50,"
                     "ThumbnailSmallerNeedRefresh1=50,ThumbnailSmallNeedRefresh1=50,"
                     "ThumbnailMiddleNeedRefresh1=50,ThumbnailLargeNeedRefresh1=50,"
                     "ThumbnailLargerNeedRefresh1=50,ThumbnailMiddle2xNeedRefresh1=50,"
                     "ThumbnailLarger2xNeedRefresh1=50 WHERE MainId=?",
                     thumbnail);
    }
}
void ClipTiles::label(Id owner, std::optional<std::uint32_t> rgb) {
    file_.ensure("Layer", {"LayerUsePaletteColor", "LayerPaletteRed", "LayerPaletteGreen", "LayerPaletteBlue"});
    auto component = [&](int shift) { return ((rgb.value_or(0) >> shift) & 255u) * 0x01010101u; };
    supports(file_.change("UPDATE Layer SET LayerUsePaletteColor=?,LayerPaletteRed=?,LayerPaletteGreen=?,"
                          "LayerPaletteBlue=? WHERE MainId=?",
                          int(rgb.has_value()), component(16), component(8), component(0), owner) == 1);
}
void ClipTiles::mask(Id owner, const retas::Raster* pixels, int x, int y, bool inverted, bool enabled,
                     const Layer* before, bool rewrite_pixels) {
    supports(owner > 0 && owner <= INT_MAX);
    file_.ensure("Layer", {"LayerLayerMaskMipmap", "LayerLayerMaskThumbnail", "LayerMaskOffsetX", "LayerMaskOffsetY",
                           "LayerMaskOffscrOffsetX", "LayerMaskOffscrOffsetY"});
    Id mip = before ? before->mask : 0, thumb = before ? before->mask_thumbnail : 0;
    if (!pixels) {
        supports(file_.change("UPDATE Layer SET LayerLayerMaskMipmap=0,LayerLayerMaskThumbnail=0,"
                              "LayerVisibility=LayerVisibility & ~2, LayerSelect=LayerSelect & ~258,"
                              "LayerType=CASE WHEN LayerType=3 THEN 1 ELSE LayerType END WHERE MainId=?",
                              owner) == 1);
        return;
    }
    if (!mip || rewrite_pixels) {
        TileSource src = MaskSurface{*pixels, x, y, inverted};
        if (mip)
            rewrite(owner, mip, thumb, src);
        else {
            mip = file_.allocate("Mipmap");
            thumb = file_.allocate("LayerThumbnail");
            mipmap(int(mip), int(owner), width_, height_, &src, 0);
            thumbnail(int(owner), int(thumb));
        }
        // The new base level is in page coordinates. Keep the existing
        // transform and compensate it in the native mask offscreen origin.
        supports(
            file_.change(
                "UPDATE Layer SET LayerLayerMaskMipmap=?,LayerLayerMaskThumbnail=?,"
                "LayerMaskOffscrOffsetX=-(CASE WHEN LayerOffsetX IS NULL THEN 0 ELSE LayerOffsetX END)-(CASE WHEN LayerMaskOffsetX IS NULL THEN 0 ELSE LayerMaskOffsetX END),"
                "LayerMaskOffscrOffsetY=-(CASE WHEN LayerOffsetY IS NULL THEN 0 ELSE LayerOffsetY END)-(CASE WHEN LayerMaskOffsetY IS NULL THEN 0 ELSE LayerMaskOffsetY END),"
                "LayerType=CASE WHEN LayerType=1 THEN 3 ELSE LayerType END,"
                "LayerSelect=(CASE WHEN LayerSelect IS NULL THEN 0 ELSE LayerSelect END) | 256 WHERE MainId=?",
                mip, thumb, owner) == 1);
    }
    supports(
        file_.change(
            "UPDATE Layer SET LayerVisibility=((CASE WHEN LayerVisibility IS NULL THEN 1 ELSE LayerVisibility END)&~2) | ? WHERE MainId=?",
            enabled ? 2 : 0, owner) == 1);
}
void ClipTiles::preview_art(const ImportedAnimation& book) {
    auto draw = [&](const DocumentData& d) {
        PreviewOptions opts;
        opts.drawing_plane_inks = true;
        opts.drawing_vector_antialias = true;
        if (std::ranges::any_of(d.groups, [](const auto& g) { return !g.effects.nodes.empty(); }) ||
            std::ranges::any_of(d.layers, [](const auto& l) {
                return l.appearance.effects.active() || l.appearance.effects.adjustment;
            })) {
            auto clean = d;
            for (auto& layer : clean.layers)
                layer.appearance.effects = {};
            for (auto& group : clean.groups)
                group.effects = {};
            preview_layer(PreviewScene(clean, nullptr, {}, opts), 256);
        } else
            preview_layer(PreviewScene(d, nullptr, {}, opts), 256);
    };
    if (book.still)
        draw(*book.still);
    else {
        const auto& page = book.timelines.at(book.selected);
        for (std::size_t i = 0; i < book.tracks.size(); ++i) {
            const auto& track = book.tracks[i];
            if (!track.visible)
                continue;
            const auto& label = page.columns.at(i).at(page.current);
            auto it = std::ranges::find(track.films, label, &ImportedFilm::name);
            if (it != track.films.end())
                draw(it->drawing);
        }
    }
}
void ClipTiles::preview_layer(const PreviewScene& scene, unsigned opacity) {
    for (int first = 0; first < height_; first += edge) {
        auto patch = scene.render_layers({0, first, width_, std::min(edge, height_ - first)});
        for (int y = (first + scale_ - 1) / scale_; y < preview_height_ && y * scale_ < first + edge; ++y)
            for (int x = 0; x < preview_width_; ++x) {
                auto pixel = patch.pixels()[(y * scale_ - first) * std::size_t(width_) + x * scale_];
                if (!pixel.a)
                    continue;
                auto p = vector_render_detail::byte_sink::straight(Pixel::rgba8(pixel.r, pixel.g, pixel.b, pixel.a));
                const std::uint8_t rgb[]{std::uint8_t(p.r >> 8), std::uint8_t(p.g >> 8), std::uint8_t(p.b >> 8)};
                over(&preview_[4 * (y * preview_width_ + x)], rgb, (pixel.a * opacity + 128) / 256);
            }
    }
}
void ClipTiles::paper(int owner, const ClipPaper& paper) {
    paper_ = true;
    layer(owner, nullptr, 0);
    background(paper);
}
void ClipTiles::background(const ClipPaper& paper) {
    if (!paper.visible)
        return;
    for (std::size_t i = 0; i < preview_.size(); i += 4) {
        for (unsigned c = 0; c < 3; ++c)
            preview_[i + c] = std::uint8_t(paper.color[c] >> 24);
        preview_[i + 3] = std::uint8_t((paper.opacity * 255 + 128) / 256);
    }
}
void ClipTiles::preview() {
    const auto image = image_detail::preview_png(preview_width_, preview_height_, preview_);
    if (file_.editing()) {
        file_.change("UPDATE CanvasPreview SET ImageType=1,ImageWidth=?,ImageHeight=?,ImageData=? WHERE CanvasId=1",
                     preview_width_, preview_height_, image);
    } else
        file_.row("CanvasPreview(MainId,CanvasId,ImageType,ImageWidth,ImageHeight,ImageData)", 1, 1, 1, preview_width_,
                  preview_height_, image);
}
}  // namespace retas::studio::media::clip_detail
