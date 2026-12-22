#include "retas/capacity.hpp"
#include "../document/shadow_joint.hpp"
#include "retas/raster_export.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/layer_plane.hpp"
#include "retas/numeric.hpp"
#include "adjust_render.hpp"
#include "../document/layer_plane_internal.hpp"
#include "../document/selection/selection_clipboard_target.hpp"
#include "../document/selection/selection_raster.hpp"
#include "../document/raster_history.hpp"
#include "../platform/text_font_backend_internal.hpp"
#include "retas/text_font_backend.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace retas {
namespace {
using Budget = resolution_detail::Budget;
using Tables = adjust_render_detail::Tables;
int integer(double value) {
    if (!std::isfinite(value) || value < INT32_MIN || value > INT32_MAX)
        throw std::length_error("Raster export coordinate exceeds signed32");
    return int(value);
}
void geometry(int width, int height, double dpi) {
    if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent ||
        std::uint64_t(width) * height > retas::capacity::pixels || !std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("Invalid raster export geometry");
}
bool included(std::uint32_t family, const RasterExportOptions& options) {
    const auto at = [&](RasterExportCategory c) { return options.include[std::size_t(c)]; };
    using C = RasterExportCategory;
    switch (family) {
    case 0x12000200:
    case 0x22100000:
        return at(C::Draw);
    case 0x11000800:
    case 0x11001000:
    case 0x21200000:
        return at(C::Paint);
    case 0x10000100:
        return at(C::RasterNormal);
    case 0x10000400:
        return at(C::Draft);
    case 0x14002000:
    case 0x24400000:
        return at(C::Modify);
    case 0x18004000:
        return at(C::Indicate);
    case 0x10010000:
    case 0x10040000:
        return at(C::Shadow);
    case 0x10008000:
        return at(C::Select);
    case 0x20000100:
        return at(C::Mask);
    case 0x40000800:
        return at(C::Text);
    case 0x40001000:
        return at(C::CameraFrame);
    case 0x40002000:
        return at(C::Shape);
    case 0x40004000:
        return at(C::Ruler);
    case 0x40008000:
        return at(C::Grid);
    case 0x40010000:
        return at(C::Guide);
    case 0x40020000:
        return at(C::VanishingPoint);
    case 0x48040800:
        return at(C::Text) && at(C::Indicate);
    case 0x40000200:
        return true;
    default:
        return false;
    }
}
void validate(const Raster& image, Budget& budget) {
    geometry(image.width, image.height, image.resolution);
    if (!raster_stroke_surface_supported(image))
        throw std::invalid_argument("Unsupported raster export source storage");
    const auto count = std::uint64_t((image.width + 255) / 256) * ((image.height + 255) / 256);
    if (image.tiles.size() > count)
        throw std::invalid_argument("Invalid raster export source block count");
    for (const auto& [tile, bytes] : image.tiles) {
        budget.visit(1);
        if (tile.x < 0 || tile.y < 0 || std::int64_t(tile.x) * 256 >= image.width ||
            std::int64_t(tile.y) * 256 >= image.height || !bytes || bytes->size() != image.tile_bytes())
            throw std::invalid_argument("Invalid raster export source block");
        budget.allocate(bytes->size() + 128);
    }
}
void ensure(Raster& image, TileCoord tile, Budget& budget) {
    const auto found = image.tiles.find(tile);
    if (found != image.tiles.end() && found->second.use_count() == 1)
        return;
    budget.allocate(image.tile_bytes() + 128);
    budget.visit(65536);
    selection_detail::store_raw_pixel(image, tile.x * 256, tile.y * 256,
                                      selection_detail::raw_pixel(image, tile.x * 256, tile.y * 256));
}
void ensure_all(Raster& image, Budget& budget) {
    for (int y = 0; y < image.height; y += 256)
        for (int x = 0; x < image.width; x += 256)
            ensure(image, {x / 256, y / 256}, budget);
}
template <class F> void pixels(Raster& image, Budget& budget, F transform) {
    for (auto& [tile, bytes] : image.tiles) {
        budget.poll();
        const int right = std::min(image.width, (tile.x + 1) * 256),
                  bottom = std::min(image.height, (tile.y + 1) * 256);
        bool owned = bytes.use_count() == 1;
        for (int y = tile.y * 256; y < bottom; ++y)
            for (int x = tile.x * 256; x < right; ++x) {
                budget.visit(1);
                const auto at = (std::size_t(y % 256) * 256 + x % 256) * 4;
                const std::uint32_t before = (*bytes)[at] | std::uint32_t((*bytes)[at + 1]) << 8 |
                                             std::uint32_t((*bytes)[at + 2]) << 16 |
                                             std::uint32_t((*bytes)[at + 3]) << 24;
                const auto after = transform(before);
                if (before == after)
                    continue;
                if (!owned) {
                    budget.allocate(image.tile_bytes() + 128);
                    budget.visit(65536);
                    bytes = std::make_shared<Bytes>(*bytes);
                    owned = true;
                }
                for (int i = 0; i < 4; ++i)
                    (*bytes)[at + i] = std::uint8_t(after >> (8 * i));
            }
    }
}
std::uint32_t rgb(std::uint64_t color) {
    return std::uint32_t((color >> 40) & 255) | std::uint32_t((color >> 24) & 255) << 8 |
           std::uint32_t((color >> 8) & 255) << 16;
}
void modifiers(Raster& image, const Tables* tables, const CommonElement* fixed, int density, Budget& budget) {
    if (!tables && !fixed && density == 100)
        return;
    const auto tint = fixed ? rgb(fixed->color) : 0u;
    pixels(image, budget, [&](std::uint32_t value) {
        const unsigned alpha = value >> 24;
        if (!alpha)
            return value;
        unsigned red = fixed ? (tint >> 16) & 255 : (value >> 16) & 255,
                 green = fixed ? (tint >> 8) & 255 : (value >> 8) & 255, blue = fixed ? tint & 255 : value & 255;
        if (tables) {
            red = (*tables)[0][red];
            green = (*tables)[1][green];
            blue = (*tables)[2][blue];
        }
        return blue | green << 8 | red << 16 | unsigned(alpha * density / 100) << 24;
    });
}
void merge(Raster& target, const Raster& source, int x, int y, int white_key, Budget& budget) {
    stack_detail::merge_raster(target, source, x, y, white_key ? 5 : 1, 1, true, &budget);
}
void raster(Plane& target, const CommonElement& to, const Plane& source, const CommonElement& from,
            const Tables* tables, Budget& budget) {
    if (!source.raster || !target.raster)
        throw std::invalid_argument("Raster export plane has no offscreen");
    const auto& input = *source.raster;
    auto& output = *target.raster;
    validate(input, budget);
    const double ratio = from.resolution / to.resolution;
    const int sx = integer(double(integer(to.x * ratio)) - from.x),
              sy = integer(double(integer(to.y * ratio)) - from.y);
    const int density = from.opacity;
    const bool stage = from.resolution != to.resolution || tables || source.common.flags[4] || density != 100;
    if (!stage) {
        Raster same = input;
        same.resolution = output.resolution;
        merge(output, same, integer(-double(sx)), integer(-double(sy)), source.common.opacity_mode == 5, budget);
        return;
    }
    const int width = integer(output.width * ratio), height = integer(output.height * ratio);
    if (width <= 0 || height <= 0)
        return;
    auto temporary = resolution_detail::resample(input, {sx, sy, width, height}, output.width, output.height,
                                                 output.resolution, budget, true, 32);
    modifiers(temporary, tables, source.common.flags[4] ? &source.common : nullptr, density, budget);
    merge(output, temporary, 0, 0, source.common.opacity_mode == 5, budget);
}
Raster bitmap(const Plane& source, const CommonElement& from, const Plane& target, const CommonElement& to,
              const RasterExportOptions& options, Budget& budget) {
    if (!source.raster || source.raster->depth != 1)
        throw std::invalid_argument("Raster export line plane requires native one-bit storage");
    const auto& raw = *source.raster;
    const auto& destination = *target.raster;
    validate(raw, budget);
    const int k = integer(raw.resolution / from.resolution);
    if (k <= 0)
        throw std::invalid_argument("Raster export line DPI multiplier is zero");
    const double scale = raw.resolution / to.resolution;
    int dx = integer((double(from.x) - to.x) * k), dy = integer((double(from.y) - to.y) * k);
    Raster input = raw;
    if (from.resolution != to.resolution) {
        const int sx = integer(double(integer(to.x * scale)) - integer(double(from.x) * k)),
                  sy = integer(double(integer(to.y * scale)) - integer(double(from.y) * k));
        input = resolution_detail::resample(
            raw, {sx, sy, integer(destination.width * scale), integer(destination.height * scale)},
            integer(double(destination.width) * k), integer(double(destination.height) * k), to.resolution * k, budget,
            true, 1, true);
        dx = dy = 0;
    }
    Raster temporary(destination.width, destination.height, 32, to.resolution);
    ensure_all(temporary, budget);
    const auto color = source.common.flags[4] ? source.common.color : 0xffff000000000000ull;
    const bool trace = options.trace_type != 0;
    const auto pigment = trace ? 0xffff000000000000ull : color;
    const unsigned tint = rgb(pigment), color_alpha = unsigned(pigment >> 56);
    for (int oy = 0; oy < destination.height; oy += 256)
        for (int ox = 0; ox < destination.width; ox += 256) {
            budget.poll();
            const auto left = std::int64_t(ox) * k - dx, top = std::int64_t(oy) * k - dy;
            const auto right = std::int64_t(std::min(destination.width, ox + 256)) * k - dx,
                       bottom = std::int64_t(std::min(destination.height, oy + 256)) * k - dy;
            const int cl = int(std::clamp<std::int64_t>(left, 0, input.width)),
                      ct = int(std::clamp<std::int64_t>(top, 0, input.height));
            const int cr = int(std::clamp<std::int64_t>(right, 0, input.width)),
                      cb = int(std::clamp<std::int64_t>(bottom, 0, input.height));
            for (int ty = ct / 256; ty * 256 < cb; ++ty)
                for (int tx = cl / 256; tx * 256 < cr; ++tx) {
                    const auto block = input.tiles.find({tx, ty});
                    if (block == input.tiles.end())
                        continue;
                    const int sl = std::max(cl, tx * 256), st = std::max(ct, ty * 256),
                              sr = std::min(cr, (tx + 1) * 256), sb = std::min(cb, (ty + 1) * 256);
                    const int columns = (sr - sl) / 8, rows = (sb - st) / 8;
                    if (!columns || !rows)
                        continue;
                    const auto px = (std::int64_t(sl) + dx) / k, py = (std::int64_t(st) + dy) / k;
                    if (px < 0 || py < 0 || px >= destination.width || py >= destination.height)
                        throw std::invalid_argument("Raster export line destination cursor is outside its page");
                    const auto start = (std::size_t(py % 256) * 256 + px % 256) * 4;
                    if (start + std::size_t(rows - 1) * 1024 + std::size_t(columns) * 4 > temporary.tile_bytes())
                        throw std::invalid_argument("Raster export line writer exceeds physical backing");
                    auto& bytes = *temporary.tiles.at({int(px / 256), int(py / 256)});
                    const auto input_start = std::size_t(st % 256) * 32 + sl % 256 / 8;
                    for (int y = 0; y < rows; ++y)
                        for (int x = 0; x < columns; ++x) {
                            budget.visit(64);
                            unsigned count{};
                            for (int row = 0; row < 8; ++row)
                                count += std::popcount(
                                    unsigned(block->second->at(input_start + std::size_t(y * 8 + row) * 32 + x)));
                            const unsigned alpha = (((count * 255) >> 6) * (color_alpha + 1)) >> 8;
                            const auto at = start + std::size_t(y) * 1024 + x * 4;
                            const unsigned old = bytes[at + 3];
                            if (!alpha || old == 255)
                                continue;
                            if (alpha == 255 && !old) {
                                for (int c = 0; c < 3; ++c)
                                    bytes[at + c] = std::uint8_t(tint >> (8 * c));
                                bytes[at + 3] = 255;
                                continue;
                            }
                            const unsigned weight = alpha * (255 - old) / 255;
                            for (int c = 0; c < 3; ++c)
                                bytes[at + c] = std::uint8_t(std::max(
                                    0, int(bytes[at + c]) - int((255 - ((tint >> (8 * c)) & 255)) * weight / 255)));
                            bytes[at + 3] = std::uint8_t(255 - (255 - alpha) * (255 - old) / 255);
                        }
                }
        }
    const auto threshold = std::uint8_t(255 - std::uint8_t(options.trace_value));
    pixels(temporary, budget, [&](std::uint32_t value) {
        const auto alpha = value >> 24;
        if (trace)
            return alpha >= threshold ? rgb(color) | std::uint32_t(color >> 56) << 24 : 0x00ffffffu;
        if (!alpha || alpha == 255)
            return value;
        using numeric_detail::binary64;
        const double inverse = binary64(1.0 / alpha);
        unsigned result = alpha << 24;
        for (int c = 0; c < 3; ++c) {
            const auto product = binary64(double(255 * (255 - ((value >> (8 * c)) & 255))) * inverse);
            const int v = integer(binary64(255.0 - product));
            result |= unsigned(std::max(0, v)) << (8 * c);
        }
        return result;
    });
    modifiers(temporary, nullptr, nullptr, from.opacity, budget);
    return temporary;
}
int length_pixels(const Length& length, double dpi) {
    using numeric_detail::binary64;
    double value{};
    if (!std::isfinite(length.value))
        throw std::invalid_argument("Invalid raster export Length");
    switch (length.unit) {
    case 0:
        if (length.reference == 0)
            return 0;
        if (!std::isfinite(length.reference))
            throw std::invalid_argument("Invalid raster export reference DPI");
        value = binary64(binary64(length.value / length.reference) * dpi);
        break;
    case 1:
        value = binary64(binary64(dpi * length.value) * 0.3937007874015748);
        break;
    case 2:
        value = binary64(binary64(dpi * length.value) * 0.03937007874015748);
        break;
    case 3:
        value = binary64(dpi * length.value);
        break;
    case 5:
        value = binary64(binary64(dpi * length.value) * 0.01388888888888889);
        break;
    case 6:
        value = binary64(binary64(dpi * length.value) * 0.00984251968503937);
        break;
    default:
        return 0;
    }
    const auto result = legacy_rt_double_to_int(value);
    if (!result)
        throw std::length_error("Raster export Length exceeds signed32");
    return *result;
}
BaseInfo page(const BaseInfo& source, const RasterExportOptions& options, std::array<int, 2>& offset, Budget& budget,
              std::array<int, 2>* old_size = nullptr) {
    using numeric_detail::binary64;
    geometry(source.width(), source.height(), source.dpi);
    budget.allocate(sizeof(BaseInfo) + source.suffix.size());
    auto output = source;
    const auto sample = [&](int index) { return length_pixels(source.lengths[std::size_t(index)], source.dpi); };
    if (!options.whole) {
        const int left = sample(6), top = sample(7), right = sample(8), bottom = sample(9);
        offset = {left, top};
        const std::array<int, 4> values{integer(double(source.width()) - left - right),
                                        integer(double(source.height()) - top - bottom),
                                        integer(double(sample(2)) - left), integer(double(sample(3)) - top)};
        for (int i = 0; i < 4; ++i)
            output.lengths[std::size_t(i)] = {double(values[std::size_t(i)]), 0, source.dpi};
        for (int i = 6; i < 10; ++i)
            output.lengths[std::size_t(i)] = {0, 0, source.dpi};
    }
    if (old_size)
        *old_size = {output.width(), output.height()};
    switch (options.size) {
    case RasterExportSize::Original:
        break;
    case RasterExportSize::Pixels: {
        const int frame_width = sample(4), width = options.width ? options.width : frame_width;
        const int frame_height = options.whole ? 1 : sample(5), height = options.height ? options.height : frame_height;
        if (width <= 0 || frame_width <= 0 || (!options.whole && (height <= 0 || frame_height <= 0)))
            throw std::invalid_argument("Invalid raster export pixel dimensions");
        output.dpi = binary64(binary64(double(width) / frame_width) * source.dpi);
        if (!options.whole)
            output.lengths[1] = {
                binary64(length_pixels(output.lengths[1], source.dpi) * binary64(double(height) / frame_height)), 0,
                output.dpi};
        break;
    }
    case RasterExportSize::Resolution:
        output.dpi = options.dpi ? options.dpi : source.dpi;
        break;
    default:
        throw std::invalid_argument("Invalid raster export size mode");
    }
    geometry(output.width(), output.height(), output.dpi);
    return output;
}
Layer destination(const BaseInfo& base, std::uint32_t family) {
    LayerCreateOptions options;
    options.color = 0;
    options.family = family == 0x10040000 ? 0x11000800 : family;
    auto result = make_layer(base, options);
    if (family == 0x10040000) {
        result.family = family;
        result.planes[0].family = 0x12400001;
        result.planes[1].family = 0x11410001;
    }
    result.common.name.clear();
    result.common.position = {Length{0, -1, 0}, Length{0, -1, 0}};
    return result;
}
void metadata(const Layer& layer, Budget& budget) {
    if (layer.planes.size() > retas::capacity::count)
        throw std::length_error("Raster export source plane count exceeds limits");
    budget.allocate(sizeof(Layer) + layer.common.name.size() + layer.common.suffix.size() + layer.specific.size() +
                    layer.suffix.size() + layer.plane_suffix.size() + layer.opaque_record.size());
    for (const auto& p : layer.planes) {
        budget.visit(1);
        budget.allocate(sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.specific.size() +
                        p.suffix.size() + p.opaque_record.size() + adjust_render_detail::cache_storage(p));
        if (p.raster) {
            const auto& r = *p.raster;
            geometry(r.width, r.height, r.resolution);
            const auto count = std::uint64_t((r.width + 255) / 256) * ((r.height + 255) / 256);
            if (r.tiles.size() > count)
                throw std::invalid_argument("Raster export source map exceeds its page");
            budget.allocate(r.tiles.size() * 128ull);
        }
    }
}
void vector_plane(Raster& output, const Layer& source, std::size_t child, const Layer& target, const Plane& plane,
                  const Tables* tables, const RasterExportOptions& options, Budget& budget) {
    // Binary delivery has no coverage to threshold on an empty ink plane.
    // Skip allocating a complete drawing surface for every unused trace color.
    if (options.vector_binary_level && (source.family == 0x22100000 || source.family == 0x24400000)) {
        if (*options.vector_binary_level > 255)
            throw std::invalid_argument("Invalid line threshold");
        if (vector_line_plane_references(source.planes.at(child)).empty())
            return;
    }
    metadata(source, budget);
    auto vector = source;
    std::size_t index{};
    for (std::size_t i = 0; i < child; ++i)
        if (!source.planes[i].raster)
            ++index;
    std::erase_if(vector.planes, [](const Plane& p) { return p.raster.has_value(); });
    std::uint64_t bytes = retas::capacity::bytes - budget.bytes, work = retas::capacity::counter - budget.work;
    const bool binary = options.vector_binary_level && (source.family == 0x22100000 || source.family == 0x24400000);
    auto image = selection_detail::clipboard_vector_raster(vector, index, target, plane, {}, bytes, work, false,
                                                           binary || options.trace_type == 0, budget.stop);
    budget.bytes = retas::capacity::bytes - bytes;
    budget.work = retas::capacity::counter - work;
    if (binary) {
        const auto threshold = 255u - *options.vector_binary_level;
        const auto& ink = source.planes.at(child).common;
        const auto solid = ink.flags[4] ? std::optional(rgb(ink.color)) : std::nullopt;
        pixels(image, budget, [threshold, solid](std::uint32_t value) {
            const auto alpha = value >> 24;
            return alpha && alpha >= threshold ? solid.value_or(value) | 0xff000000u : 0x00ffffffu;
        });
    }
    modifiers(image, tables, nullptr, 100, budget);
    merge(output, image, 0, 0, false, budget);
}
void text_plane(Raster& output, const Layer& owner, const Plane& plane, const TextFontBackend& fonts,
                std::array<int, 2> old_size, double dpi, Budget& budget, std::uint64_t& mask_pixels) {
    geometry(old_size[0], old_size[1], dpi);
    budget.allocate(sizeof(Raster));
    const auto masks = text_font_detail::export_masks(fonts, owner, plane, dpi, budget, mask_pixels);
    Raster temporary(old_size[0], old_size[1], 32, dpi);
    text_font_detail::paint_export_masks(temporary, masks, owner.common.opacity, budget);
    const int width = std::min(old_size[0], output.width), height = std::min(old_size[1], output.height);
    // Native ChangeResolution2 clips source and destination independently.
    // Preserve its equal-size Copy(1) route before allocating a resampler.
    const auto close = [&](int scale, int tolerance, bool grow) {
        return std::abs((grow ? scale * temporary.width : temporary.width) - (grow ? width : scale * width)) <=
                   tolerance &&
               std::abs((grow ? scale * temporary.height : temporary.height) - (grow ? height : scale * height)) <=
                   tolerance;
    };
    const bool shortcut = close(4, 4, true) || close(2, 2, true) || close(2, 2, false) || close(4, 4, false);
    if (!shortcut && width == temporary.width && height == temporary.height) {
        raster_history_detail::copy_roi(temporary, output, {0, 0, width, height}, budget);
        return;
    }
    auto mapped = resolution_detail::resample(temporary, {0, 0, temporary.width, temporary.height}, width, height,
                                              output.resolution, budget, true, 32);
    raster_history_detail::copy_roi(mapped, output, {0, 0, width, height}, budget);
}
}  // namespace

namespace {
DocumentData prepare_export(const DocumentData& input, const RasterExportOptions& request, std::stop_token stop) {
    const auto options = request;
    Budget budget{0, 0, stop};
    budget.poll();
    if (options.text_fonts != RasterExportTextFonts::None && options.text_fonts != RasterExportTextFonts::Platform)
        throw std::invalid_argument("Invalid raster export font provider");
    std::optional<TextFontBackend> fonts;
    const bool use_fonts = options.text_fonts == RasterExportTextFonts::Platform;
    if (input.unrestored_external_content || input.layers.size() > retas::capacity::count)
        throw std::invalid_argument("Raster export requires a bounded restored document");
    DocumentData output;
    std::array<int, 2> offset{}, old_size{};
    output.base = page(input.base, options, offset, budget, &old_size);
    std::uint64_t mask_pixels{};
    budget.allocate(sizeof(DocumentData));
    const auto tables = adjust_render_detail::prepare(input, budget.bytes, budget.work, stop);
    std::optional<std::array<std::size_t, 2>> last_primary;
    for (std::size_t n = 0; n < input.layers.size(); ++n) {
        budget.poll();
        const auto& original = input.layers[n];
        if ((!original.common.flags[1] && !(original.family & 0x03000000u)) || !included(original.family, options))
            continue;
        if (original.opaque)
            throw std::invalid_argument("Opaque raster export source owner");
        const bool text_owner = original.family == 0x40000800 || original.family == 0x48040800;
        if (!(use_fonts && text_owner))
            geometry(original.common.width, original.common.height, original.common.resolution);
        if (original.common.opacity < 0 || original.common.opacity > 100)
            throw std::invalid_argument("Invalid raster export source density");
        metadata(original, budget);
        if (original.family == 0x40001000) {
            auto frame = original;
            frame.common.runtime_identity = next_element_identity();
            for (auto& p : frame.planes) {
                if (p.opaque || p.raster || (p.family != 0x40001008 && p.family != 0x40002008))
                    throw std::invalid_argument("Unsupported raster export Frame child");
                p.common.runtime_identity = next_element_identity();
            }
            output.layers.push_back(std::move(frame));
            continue;
        }
        const auto family = original.family == 0x11001000   ? 0x11001000u
                            : original.family == 0x10040000 ? 0x10040000u
                            : original.family == 0x11000800 || original.family == 0x12000200 ||
                                    original.family == 0x21200000 || original.family == 0x22100000
                                ? 0x11000800u
                                : 0x10000100u;
        auto target = destination(output.base, family);
        budget.allocate(sizeof(Layer) + target.planes.size() * sizeof(Plane));
        std::optional<std::size_t> primary;
        for (std::size_t i = 0; i < target.planes.size(); ++i)
            if (target.planes[i].family & 0x10000u)
                primary = i;
        if (primary)
            last_primary = std::array<std::size_t, 2>{output.layers.size(), *primary};
        auto source = original;
        source.common.x = integer(double(source.common.x) - offset[0]);
        source.common.y = integer(double(source.common.y) - offset[1]);
        const auto* map = tables.empty() ? nullptr : tables[n].get();
        const bool group = source.common.opacity < 100 && ((source.family & 0x20000000u) ||
                                                           source.family == 0x40004000 || source.family == 0x40002000);
        for (std::size_t child = 0; child < source.planes.size(); ++child) {
            budget.poll();
            const auto& p = source.planes[child];
            if (!p.common.flags[1] && p.family != 0x11110002 && p.family != 0x11110001 && p.family != 0x12100001)
                continue;
            if (p.opaque)
                throw std::invalid_argument("Opaque raster export source child");
            if (use_fonts && text_owner && p.family != 0x40000004)
                geometry(source.common.width, source.common.height, source.common.resolution);
            const auto sink = (p.family & 0x10000u) && primary ? *primary : std::size_t(0);
            auto& plane = target.planes[sink];
            const auto high = p.family & 0xf0000000u;
            if (high == 0x10000000u) {
                if ((p.family & 0x00f00000u) == 0x00200000u) {
                    auto image = bitmap(p, source.common, plane, target.common, options, budget);
                    merge(*plane.raster, image, 0, 0, false, budget);
                } else
                    raster(plane, target.common, p, source.common, map, budget);
            } else if (high == 0x20000000u || p.family == 0x40000001 || p.family == 0x40000002) {
                vector_plane(*plane.raster, source, child, target, plane, map, options, budget);
            } else if (p.family == 0x40000004) {
                if (!use_fonts || !text_owner)
                    throw std::invalid_argument(
                        "Raster export Text requires its explicit font/mask provider and Text owner");
                if (!fonts)
                    fonts.emplace();
                text_plane(*plane.raster, source, p, *fonts, old_size, input.base.dpi, budget, mask_pixels);
            }
        }
        if (group)
            for (auto& p : target.planes) {
                auto staged = std::move(*p.raster);
                p.raster.emplace(staged.width, staged.height, 32, staged.resolution);
                modifiers(staged, nullptr, nullptr, source.common.opacity, budget);
                merge(*p.raster, staged, 0, 0, false, budget);
            }
        for (auto& p : target.planes) {
            p.pixels_changed = true;
            p.raster_modified = true;
        }
        output.layers.push_back(std::move(target));
    }
    if (options.change_main_line_color && last_primary) {
        auto& image = *output.layers[(*last_primary)[0]].planes[(*last_primary)[1]].raster;
        ensure_all(image, budget);
        CommonElement color;
        color.color = options.main_line_color;
        modifiers(image, nullptr, &color, 100, budget);
    }
    output.current_layer = output.layers.empty() ? -1 : int(output.layers.size() - 1);
    for (std::size_t i = 0; i < output.layers.size(); ++i)
        if (output.layers[i].family & 0x01000000u) {
            output.current_layer = int(i);
            break;
        }
    for (std::size_t i = 0; i < output.layers.size(); ++i)
        output.layers[i].common.flags[2] = int(i) == output.current_layer;
    budget.poll();
    return output;
}
}  // namespace
void create_shadow_layer(DocumentData& data, const ShadowLayerOptions& options, std::stop_token stop) {
    Budget budget{0, 0, stop};
    budget.poll();
    if (options.density < 0)
        throw std::invalid_argument("Invalid shadow density");
    const auto existing = std::ranges::find(data.layers, 0x10040000u, &Layer::family);
    const bool fresh = existing == data.layers.end();
    auto shadow = fresh ? destination(data.base, 0x10040000u) : *existing;
    if (fresh) {
        shadow.common.name = ascii("Shadow");
        shadow.common.opacity = 50;
        shadow.current_plane = 0;
    }
    if (shadow.opaque || shadow.common.depth != 32)
        throw std::invalid_argument("Unsupported shadow owner");
    if (std::ranges::find(shadow.planes, 0x12400001u, &Plane::family) == shadow.planes.end()) {
        shadow.planes.insert(shadow.planes.begin(), make_plane(shadow, 0x12400001u, ascii("Shadow Paint")));
        ++shadow.current_plane;
    }
    auto target = std::ranges::find(shadow.planes, 0x11410001u, &Plane::family);
    if (target == shadow.planes.end()) {
        shadow.planes.push_back(make_plane(shadow, 0x11410001u, ascii("Shadow Boundary")));
        target = std::prev(shadow.planes.end());
    }
    if (target->opaque || target->common.depth != 32)
        throw std::invalid_argument("Unsupported shadow boundary");
    target->raster.emplace(target->common.width, target->common.height, 32, target->common.resolution);
    RasterExportOptions trace;
    trace.trace_type = 1;
    trace.trace_value = 128;
    for (const auto& layer : data.layers) {
        if (options.visible_vectors_only && (layer.family != 0x22100000 || !layer.common.flags[1]))
            continue;
        if (layer.family != 0x12000200 && layer.family != 0x22100000 &&
            !(options.include_normal && layer.family == 0x10000100))
            continue;
        if (layer.opaque)
            throw std::invalid_argument("Opaque shadow source");
        metadata(layer, budget);
        auto from = layer.common;
        from.opacity = 100;
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            budget.poll();
            const auto& p = layer.planes[i];
            if (options.visible_vectors_only && !p.common.flags[1])
                continue;
            if (p.opaque)
                throw std::invalid_argument("Opaque shadow source plane");
            if ((p.family & 0xf0000000u) == 0x10000000u) {
                if ((p.family & 0x00f00000u) == 0x00200000u) {
                    auto image = bitmap(p, from, *target, shadow.common, trace, budget);
                    merge(*target->raster, image, 0, 0, false, budget);
                } else
                    raster(*target, shadow.common, p, from, nullptr, budget);
            } else if ((p.family & 0xf0000000u) == 0x20000000u)
                vector_plane(*target->raster, layer, i, shadow, *target, nullptr, trace, budget);
        }
    }
    if (options.joint_line)
        join_shadow_boundary(*target, options.joint_gap_px, stop);
    if (options.density < 100) {
        const unsigned q = unsigned(options.density) * 256 / 100;
        pixels(*target->raster, budget, [q](std::uint32_t value) {
            if (!(value >> 24))
                return value;
            auto out = value & 0xff000000u;
            for (int shift : {0, 8, 16})
                out |= (255u - (((255 - ((value >> shift) & 255)) * q) >> 8)) << shift;
            return out;
        });
    }
    budget.poll();
    target->raster_modified = target->pixels_changed = true;
    if (fresh) {
        data.layers.insert(data.layers.begin(), std::move(shadow));
        data.current_layer = 0;
        for (std::size_t i = 0; i < data.layers.size(); ++i)
            data.layers[i].common.flags[2] = int(i == 0);
    } else
        *existing = std::move(shadow);
}
RasterExportPage raster_export_page(const BaseInfo& input, const RasterExportOptions& options) {
    Budget budget{0, 0, {}};
    RasterExportPage result;
    result.base = page(input, options, result.offset, budget);
    return result;
}
DocumentData prepare_raster_export(const DocumentData& input, const RasterExportOptions& options,
                                   std::stop_token stop) {
    return prepare_export(input, options, stop);
}
}  // namespace retas
