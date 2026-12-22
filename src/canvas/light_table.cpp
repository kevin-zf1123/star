#include "retas/capacity.hpp"
#include "retas/light_table.hpp"
#include "retas/numeric.hpp"
#include "../document/modal_document_guard.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace retas {
namespace {
constexpr std::uint64_t storage_limit = retas::capacity::bytes, work_limit = retas::capacity::counter;
void charge(std::uint64_t& remaining, std::uint64_t amount) {
    if (amount > remaining)
        throw std::length_error("Light Table resource limit exceeded");
    remaining -= amount;
}
void validate_options(const PreviewReferenceOptions& options) {
    if (options.effective_opacity_percent < 0 || options.effective_opacity_percent > 100 ||
        (options.mode != PreviewReferenceMode::Color && options.mode != PreviewReferenceMode::Monotone &&
         options.mode != PreviewReferenceMode::Halftone))
        throw std::invalid_argument("Invalid Light Table row settings");
}
void validate(const Raster& raster, bool cache = false) {
    if (raster.width <= 0 || raster.height <= 0 || raster.width > retas::capacity::extent ||
        raster.height > retas::capacity::extent ||
        std::uint64_t(raster.width) * raster.height > retas::capacity::pixels || !std::isfinite(raster.resolution) ||
        raster.resolution <= 0)
        throw std::invalid_argument("Invalid Light Table raster geometry");
    const bool rgba = raster.can_edit(),
               low = raster.depth == 1 || raster.depth == 2 || raster.depth == 8 || raster.depth == 16;
    if (cache ? !rgba : (!rgba && !low && !(raster.depth == 24 && raster.color_order == 4)))
        throw std::invalid_argument("Unsupported Light Table raster format");
    if (raster.tiles.size() > storage_limit / raster.tile_bytes())
        throw std::length_error("Light Table source exceeds storage limit");
    for (const auto& [key, bytes] : raster.tiles)
        if (key.x < 0 || key.y < 0 || std::int64_t(key.x) * 256 >= raster.width ||
            std::int64_t(key.y) * 256 >= raster.height || !bytes || bytes->size() != raster.tile_bytes())
            throw std::invalid_argument("Invalid Light Table tile");
}
Rect intersect(Rect a, Rect b) {
    if (a.width < 0 || a.height < 0 || b.width < 0 || b.height < 0)
        throw std::invalid_argument("Invalid Light Table region");
    const auto x = std::max<std::int64_t>(a.x, b.x), y = std::max<std::int64_t>(a.y, b.y);
    const auto right = std::min(std::int64_t(a.x) + a.width, std::int64_t(b.x) + b.width);
    const auto bottom = std::min(std::int64_t(a.y) + a.height, std::int64_t(b.y) + b.height);
    return {int(x), int(y), int(std::max<std::int64_t>(0, right - x)), int(std::max<std::int64_t>(0, bottom - y))};
}
Rect bounds(const Raster& raster, const std::array<double, 6>& matrix) {
    for (auto value : matrix)
        if (!std::isfinite(value))
            throw std::invalid_argument("Invalid Light Table matrix");
    double left = std::numeric_limits<double>::infinity(), top = left, right = -left, bottom = -left;
    for (int y : {0, raster.height})
        for (int x : {0, raster.width}) {
            const double px = numeric_detail::binary64(numeric_detail::binary64(matrix[0] * x) +
                                                       numeric_detail::binary64(matrix[2] * y)) +
                              matrix[4];
            const double py = numeric_detail::binary64(numeric_detail::binary64(matrix[1] * x) +
                                                       numeric_detail::binary64(matrix[3] * y)) +
                              matrix[5];
            left = std::min(left, px);
            right = std::max(right, px);
            top = std::min(top, py);
            bottom = std::max(bottom, py);
        }
    const auto l = legacy_rt_double_to_int(left), r = legacy_rt_double_to_int(right), t = legacy_rt_double_to_int(top),
               b = legacy_rt_double_to_int(bottom);
    if (!l || !r || !t || !b || *r < *l || *b < *t || std::int64_t(*r) - *l > std::numeric_limits<int>::max() ||
        std::int64_t(*b) - *t > std::numeric_limits<int>::max())
        throw std::invalid_argument("Light Table bounds exceed supported coordinates");
    return {*l, *t, *r - *l, *b - *t};
}
bool same_source(const Raster& a, const Raster& b) {
    return a.width == b.width && a.height == b.height && a.depth == b.depth && a.resolution == b.resolution &&
           a.color_order == b.color_order && a.tiles == b.tiles;
}
PreviewPixel sample(const Raster& source, int x, int y) {
    const auto p = source.pixel(x, y);
    return {std::uint8_t(p.r / 257), std::uint8_t(p.g / 257), std::uint8_t(p.b / 257), std::uint8_t(p.a / 257)};
}
std::shared_ptr<const Raster> normalize(const Raster& source, std::uint64_t& work) {
    if (source.depth == 32)
        return std::make_shared<const Raster>(source);
    auto result = std::make_shared<Raster>(source.width, source.height, 32, source.resolution);
    for (const auto& [key, bytes] : source.tiles) {
        const int x0 = key.x * 256, y0 = key.y * 256, x1 = std::min(x0 + 256, source.width),
                  y1 = std::min(y0 + 256, source.height);
        charge(work, std::uint64_t(x1 - x0) * (y1 - y0));
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const auto p = sample(source, x, y);
                result->set_pixel(x, y, Pixel::rgba8(p.r, p.g, p.b, p.a));
            }
    }
    return result;
}
PreviewPixel mapped(PreviewPixel source, const PreviewReferenceOptions& options) {
    if (options.color_mapping_applied)
        return source;
    const auto original = source;
    auto channel = [&](unsigned color, unsigned tint) {
        if (options.mode == PreviewReferenceMode::Monotone) {
            const int dark = 255 - (unsigned(original.r) + 4u * original.g + 2u * original.b) / 7;
            // Mathematical floor matches the native signed SAR.
            return std::uint8_t(255 + int(std::floor(double(dark) * (int(tint) - 255) / 256)));
        }
        return std::uint8_t((color >> 1) + (tint >> 1));
    };
    if (options.mode != PreviewReferenceMode::Color) {
        source.r = channel(original.r, options.monotone_color.r >> 8);
        source.g = channel(original.g, options.monotone_color.g >> 8);
        source.b = channel(original.b, options.monotone_color.b >> 8);
    }
    return source;
}
unsigned read(const Bytes& bytes, std::size_t offset, unsigned size) {
    return size == 1 ? bytes[offset] : unsigned(bytes[offset]) | (unsigned(bytes[offset + 1]) << 8);
}
void write(Bytes& bytes, std::size_t offset, unsigned size, unsigned value) {
    bytes[offset] = std::uint8_t(value);
    if (size == 2)
        bytes[offset + 1] = std::uint8_t(value >> 8);
}
void cache_pixel(Bytes& destination, std::size_t dst, const Bytes& source, std::size_t src, unsigned unit) {
    const unsigned maximum = unit == 1 ? 255 : 65535, sa = read(source, src + 3 * unit, unit),
                   da = read(destination, dst + 3 * unit, unit);
    if (!sa || da == maximum)
        return;
    if (sa == maximum && !da) {
        std::copy_n(source.begin() + src, 4 * unit, destination.begin() + dst);
        return;
    }
    for (unsigned c = 0; c < 3; ++c) {
        const auto amount = std::uint64_t(maximum - read(source, src + c * unit, unit)) * (maximum - da) / maximum;
        const auto before = read(destination, dst + c * unit, unit);
        write(destination, dst + c * unit, unit, unsigned(before > amount ? before - amount : 0));
    }
    write(destination, dst + 3 * unit, unit, maximum - std::uint64_t(maximum - sa) * (maximum - da) / maximum);
}
}  // namespace

Raster prepare_light_table_source(const DocumentData& document, LightTableSourceMode mode) {
    return prepare_light_table_source(document, mode, LightTableTextFonts::None);
}
Raster prepare_light_table_source(const DocumentData& document, LightTableSourceMode mode, LightTableTextFonts fonts,
                                  std::stop_token stop) {
    return prepare_light_table_source(document, mode, fonts, LightTableVectorQuality::Normal1, stop);
}
Raster prepare_light_table_source(const DocumentData& document, LightTableSourceMode mode, LightTableTextFonts fonts,
                                  LightTableVectorQuality quality, std::stop_token stop) {
    modal_detail::poll(stop);
    if (fonts != LightTableTextFonts::None && fonts != LightTableTextFonts::Platform)
        throw std::invalid_argument("Invalid LightTable Text font provider");
    if ((quality != LightTableVectorQuality::Normal1 && quality != LightTableVectorQuality::AA2) ||
        (quality == LightTableVectorQuality::AA2 && fonts != LightTableTextFonts::Platform))
        throw std::invalid_argument("LightTable vector quality requires a valid explicit platform profile");
    if (mode != LightTableSourceMode::All && mode != LightTableSourceMode::OnlyLine &&
        mode != LightTableSourceMode::OnlyPaint)
        throw std::invalid_argument("Invalid Light Table source mode");
    const Rect page{0, 0, document.base.width(), document.base.height()};
    if (page.width <= 0 || page.height <= 0 || page.width > retas::capacity::extent ||
        page.height > retas::capacity::extent || std::uint64_t(page.width) * page.height > retas::capacity::pixels)
        throw std::invalid_argument("Invalid Light Table source page");
    const std::uint64_t tiles = ((std::uint64_t(page.width) + 255) / 256) * ((std::uint64_t(page.height) + 255) / 256);
    const auto pixels = std::uint64_t(page.width) * page.height;
    if (tiles > storage_limit / (256ull * 256 * 4) || pixels > work_limit ||
        tiles * 256 * 256 * 4 + pixels * 4 > retas::capacity::bytes)
        throw std::length_error("Light Table source exceeds preparation limits");
    PreviewOptions options;
    options.reference_source = true;
    options.reference_stop = stop;
    options.reference_platform_text_fonts = fonts == LightTableTextFonts::Platform;
    options.reference_vector_aa2 = quality == LightTableVectorQuality::AA2;
    if (options.reference_platform_text_fonts) {
        std::uint64_t storage{};
        modal_detail::data_charge(document, storage);
        modal_detail::data_charge(document, storage, false);
        modal_detail::charge(storage, tiles * (65536 * 4 + 128) + pixels * sizeof(PreviewPixel), storage_limit,
                             "LightTable Text output storage size overflow");
        options.resources = {storage, pixels * 2};
    }
    DocumentData filtered = document;
    // 611D80 adds the 440500 family filter only when 624980 finds at least
    // one material owner. Imported ordinary bitmaps keep their All source.
    if (std::none_of(filtered.layers.begin(), filtered.layers.end(),
                     [](const Layer& layer) { return (layer.family & 0x01000000u) != 0; }))
        mode = LightTableSourceMode::All;
    const auto mask = mode == LightTableSourceMode::OnlyLine ? 0x00010000u : 0x02000000u;
    if (mode != LightTableSourceMode::All) {
        bool direct{};
        for (auto i = filtered.layers.rbegin(); i != filtered.layers.rend(); ++i)
            if (i->family & 0x01000000u) {
                direct = direct || std::count_if(i->planes.begin(), i->planes.end(),
                                                 [&](const Plane& p) { return (p.family & mask) != 0; }) == 1;
                if (mode == LightTableSourceMode::OnlyLine)
                    break;
            }
        options.reference_direct_copy = direct;
    }
    for (auto& layer : filtered.layers) {
        if (layer.family & 0x01000000u)
            layer.common.opacity = 100;
        if (mode != LightTableSourceMode::All) {
            layer.common.flags[1] = (layer.family & 0x01000000u) != 0;
            for (auto& plane : layer.planes)
                plane.common.flags[1] = (plane.family & mask) != 0;
        }
    }
    const PreviewScene scene(filtered, nullptr, {}, options);
    auto cache = scene.render_layers(page);
    Raster result(page.width, page.height, 32, document.base.dpi);
    for (int y = 0; y < page.height; ++y) {
        modal_detail::poll(stop);
        for (int x = 0; x < page.width; ++x) {
            const auto p =
                scene.reference_source_direct() ? cache.pixel(x, y) : light_table_straight(cache.pixel(x, y));
            result.set_pixel(x, y, Pixel::rgba8(p.r, p.g, p.b, p.a));
        }
    }
    return result;
}

PreviewPixel light_table_straight(PreviewPixel cache) noexcept {
    if (!cache.a || cache.a == 255)
        return cache;
    const double reciprocal = numeric_detail::binary64(1.0 / double(cache.a));
    auto channel = [&](unsigned value) {
        const double attenuation = numeric_detail::binary64(double((255 - value) * 255) * reciprocal);
        return std::uint8_t(std::max(0.0, std::trunc(numeric_detail::binary64(255.0 - attenuation))));
    };
    return {channel(cache.r), channel(cache.g), channel(cache.b), cache.a};
}

std::array<double, 6> light_table_matrix(Point source, Point destination, Point offset, int scale_percent,
                                         int angle_degrees, bool horizontal, bool vertical) {
    if (scale_percent < 5 || scale_percent > 1600 || !std::isfinite(source.x) || !std::isfinite(source.y) ||
        !std::isfinite(destination.x) || !std::isfinite(destination.y) || !std::isfinite(offset.x) ||
        !std::isfinite(offset.y))
        throw std::invalid_argument("Invalid Light Table placement");
    const double angle = numeric_detail::binary64(angle_degrees * 0.0174532925199433),
                 scale = double(scale_percent) / 100;
    const double c = std::cos(angle), s = std::sin(angle), mx = horizontal ? -1 : 1, my = vertical ? -1 : 1;
    const double a = mx * c * scale, b = my * s * scale, d = -mx * s * scale, e = my * c * scale;
    return {a,
            b,
            d,
            e,
            destination.x + offset.x - (a * source.x + d * source.y),
            destination.y + offset.y - (b * source.x + e * source.y)};
}

Pixel light_table_reference_behind64(Pixel destination, PreviewPixel source, PreviewReferenceOptions options) {
    validate_options(options);
    if (!source.a || (destination.g >> 8) == 255 || !options.effective_opacity_percent)
        return destination;
    const unsigned density = *legacy_rt_mul_div(options.effective_opacity_percent, 256, 100);
    source = mapped(source, options);
    if (options.see_through) {
        const unsigned alpha = ((unsigned(source.a) * density) >> 8) << 8;
        if (!alpha || destination.a == 65535)
            return destination;
        const auto weight = std::uint64_t(65535 - destination.a) * alpha / 65535;
        auto channel = [&](unsigned d, unsigned s) {
            const auto amount = std::uint64_t(65535 - (s << 8)) * weight / 65535;
            return std::uint16_t(d > amount ? d - amount : 0);
        };
        return {channel(destination.r, source.r), channel(destination.g, source.g), channel(destination.b, source.b),
                std::uint16_t(65535 - std::uint64_t(65535 - alpha) * (65535 - destination.a) / 65535)};
    }
    const unsigned q = ((unsigned(source.a) + 1) * density) >> 8, weight = q * q / 255;
    auto channel = [&](unsigned value) { return std::uint16_t(65535 - (255 - value) * weight); };
    return {channel(source.r), channel(source.g), channel(source.b), 65535};
}

Raster light_table_cache_behind(const Raster& destination, const Raster& cache, Rect region) {
    validate(destination, true);
    validate(cache, true);
    region =
        intersect(intersect(region, {0, 0, destination.width, destination.height}), {0, 0, cache.width, cache.height});
    std::uint64_t work = work_limit, storage = storage_limit;
    charge(storage, std::uint64_t(destination.tiles.size()) * (destination.tile_bytes() + 64));
    charge(storage, std::uint64_t(cache.tiles.size()) * (cache.tile_bytes() + 64));
    charge(work, std::uint64_t(region.width) * region.height);
    Raster result = destination;
    if (!region.width || !region.height)
        return result;
    const unsigned step = cache.depth / 8, stride = 256 * step, target_step = destination.depth / 8;
    for (int ty = region.y / 256; ty <= (region.y + region.height - 1) / 256; ++ty)
        for (int tx = region.x / 256; tx <= (region.x + region.width - 1) / 256; ++tx) {
            const auto found = cache.tiles.find({tx, ty});
            if (found == cache.tiles.end())
                continue;
            const auto part = intersect(region, {tx * 256, ty * 256, 256, 256});
            const auto src = std::size_t(part.y % 256) * stride + std::size_t(part.x % 256) * step;
            const auto dst = std::size_t(part.y % 256) * 256 * target_step + std::size_t(part.x % 256) * target_step;
            const auto span = std::size_t(part.height - 1) * stride + std::size_t(part.width) * step;
            if (dst > destination.tile_bytes() || span > destination.tile_bytes() - dst)
                throw std::invalid_argument("Unsafe native mixed-depth Light Table span");
            charge(storage, destination.tile_bytes());
            // MoveCursor allocates a target block even when every pixel skips.
            result.set_pixel(part.x, part.y, result.pixel(part.x, part.y));
            auto& bytes = *result.tiles.at({tx, ty});
            for (int y = 0; y < part.height; ++y)
                for (int x = 0; x < part.width; ++x)
                    cache_pixel(bytes, dst + std::size_t(y) * stride + x * step, *found->second,
                                src + std::size_t(y) * stride + x * step, step / 4);
        }
    return result;
}

struct LightTableScene::Impl {
    struct Row {
        std::uint64_t id;
        Raster witness;
        std::shared_ptr<const Raster> source;
        Rect bounds;
        PreviewReferenceOptions options;
    };
    std::vector<Row> rows;
};
LightTableScene::LightTableScene(std::span<const LightTableRow> rows, const LightTableScene* previous) {
    if (rows.size() > retas::capacity::count)
        throw std::length_error("Too many Light Table rows");
    auto candidate = std::make_shared<Impl>();
    candidate->rows.reserve(rows.size());
    std::uint64_t storage = storage_limit, work = work_limit;
    charge(storage, rows.size() * sizeof(Impl::Row));
    for (const auto& row : rows) {
        if (!row.source)
            throw std::invalid_argument("Missing Light Table source");
        validate_options(row.options);
        validate(*row.source);
        charge(storage, row.source->tiles.size() * (row.source->tile_bytes() + 128));
        if (row.source->depth != 32)
            charge(storage, row.source->tiles.size() * (256ull * 256 * 4 + 64));
        std::shared_ptr<const Raster> prepared;
        if (previous && previous->impl_)
            for (const auto& old : previous->impl_->rows)
                if (old.id == row.id && same_source(old.witness, *row.source)) {
                    prepared = old.source;
                    break;
                }
        if (!prepared)
            prepared = normalize(*row.source, work);
        candidate->rows.push_back(
            {row.id, *row.source, std::move(prepared), bounds(*row.source, row.source_to_document), row.options});
    }
    impl_ = std::move(candidate);
}
Rect LightTableScene::row_bounds(std::size_t index) const {
    return impl_->rows.at(index).bounds;
}
PreviewImage LightTableScene::render(Rect region) const {
    PreviewImage result(region);
    std::uint64_t work = work_limit;
    for (const auto& row : impl_->rows) {
        if (!row.options.effective_opacity_percent)
            continue;
        const auto part = intersect(intersect(region, row.bounds),
                                    {row.bounds.x, row.bounds.y, row.source->width, row.source->height});
        charge(work, std::uint64_t(part.width) * part.height);
        for (int y = 0; y < part.height; ++y)
            for (int x = 0; x < part.width; ++x) {
                const int dx = part.x + x, dy = part.y + y;
                result.set_pixel(dx, dy,
                                 preview_reference_behind(result.pixel(dx, dy),
                                                          sample(*row.source, dx - row.bounds.x, dy - row.bounds.y),
                                                          row.options));
            }
    }
    return result;
}
std::vector<PreviewImage> LightTableScene::render_sparse(Rect region) const {
    if (region.x < 0 || region.y < 0 || region.width < 0 || region.height < 0 ||
        std::int64_t(region.x) + region.width > retas::capacity::extent ||
        std::int64_t(region.y) + region.height > retas::capacity::extent)
        throw std::invalid_argument("Invalid sparse Light Table page region");
    std::set<TileCoord> tiles;
    std::uint64_t work = work_limit, storage = storage_limit;
    for (const auto& row : impl_->rows) {
        if (!row.options.effective_opacity_percent)
            continue;
        for (const auto& [key, bytes] : row.source->tiles) {
            const auto left = std::int64_t(row.bounds.x) + key.x * 256, top = std::int64_t(row.bounds.y) + key.y * 256;
            if (left > std::numeric_limits<int>::max() || top > std::numeric_limits<int>::max())
                continue;
            const auto part = intersect(intersect(region, row.bounds),
                                        {int(left), int(top), std::min(256, row.source->width - key.x * 256),
                                         std::min(256, row.source->height - key.y * 256)});
            if (!part.width || !part.height)
                continue;
            // A translated source tile crosses at most four destination tiles.
            charge(work, 4ull * part.width * part.height);
            for (int y = part.y / 256; y <= (part.y + part.height - 1) / 256; ++y)
                for (int x = part.x / 256; x <= (part.x + part.width - 1) / 256; ++x)
                    if (tiles.insert({x, y}).second)
                        charge(storage, 256ull * 256 * sizeof(PreviewPixel) + 128);
        }
    }
    // Preflight the actual row spans, including logically empty source tiles.
    // render() visits those spans too; a fresh per-tile allowance would let
    // many transparent rows multiply total work beyond the operation limit.
    charge(work, std::uint64_t(tiles.size()) * impl_->rows.size());
    for (const auto key : tiles) {
        const auto request = intersect(region, {key.x * 256, key.y * 256, 256, 256});
        for (const auto& row : impl_->rows)
            if (row.options.effective_opacity_percent) {
                const auto part = intersect(intersect(request, row.bounds),
                                            {row.bounds.x, row.bounds.y, row.source->width, row.source->height});
                charge(work, std::uint64_t(part.width) * part.height);
            }
    }
    std::vector<PreviewImage> result;
    result.reserve(tiles.size());
    for (const auto key : tiles)
        result.push_back(render(intersect(region, {key.x * 256, key.y * 256, 256, 256})));
    return result;
}
Raster LightTableScene::render_rows(const Raster& destination, Rect region) const {
    validate(destination, true);
    region = intersect(region, {0, 0, destination.width, destination.height});
    Raster result = destination;
    std::uint64_t work = work_limit, storage = storage_limit;
    charge(storage, destination.tiles.size() * (destination.tile_bytes() + 64));
    for (const auto& row : impl_->rows) {
        if (!row.options.effective_opacity_percent)
            continue;
        const auto part = intersect(intersect(region, row.bounds),
                                    {row.bounds.x, row.bounds.y, row.source->width, row.source->height});
        charge(work, std::uint64_t(part.width) * part.height);
        for (int y = 0; y < part.height; ++y)
            for (int x = 0; x < part.width; ++x) {
                const int dx = part.x + x, dy = part.y + y;
                const auto key = TileCoord{dx / 256, dy / 256};
                if (!result.tiles.contains(key) ||
                    result.tiles.at(key) == (destination.tiles.contains(key) ? destination.tiles.at(key) : nullptr))
                    charge(storage, result.tile_bytes() + 64);
                const auto before = result.pixel(dx, dy);
                const auto source = sample(*row.source, dx - row.bounds.x, dy - row.bounds.y);
                if (result.depth == 64)
                    result.set_pixel(dx, dy, light_table_reference_behind64(before, source, row.options));
                else {
                    const auto p = preview_reference_behind({std::uint8_t(before.r >> 8), std::uint8_t(before.g >> 8),
                                                             std::uint8_t(before.b >> 8), std::uint8_t(before.a >> 8)},
                                                            source, row.options);
                    result.set_pixel(dx, dy, Pixel::rgba8(p.r, p.g, p.b, p.a));
                }
            }
    }
    return result;
}
}  // namespace retas
