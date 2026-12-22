#include "retas/capacity.hpp"
#include "airbrush_texture_kernel.hpp"
#include "../../canvas/raster/native_offscreen.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <zlib.h>

namespace retas::airbrush_texture_detail {
namespace {
constexpr std::uint64_t storage_limit = retas::capacity::bytes, work_limit = retas::capacity::counter;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Airbrush Texture cancelled");
}
void charge(std::uint64_t& total, std::uint64_t amount, std::uint64_t limit) {
    if (total > limit || amount > limit - total)
        throw std::length_error("Airbrush Texture cumulative resource limit");
    total += amount;
}
VectorBounds clipped(VectorBounds q, const Raster& image) {
    if (q.right < q.left || q.bottom < q.top)
        throw std::invalid_argument("Invalid Airbrush Texture work bounds");
    return {std::clamp(q.left, 0, image.width), std::clamp(q.top, 0, image.height), std::clamp(q.right, 0, image.width),
            std::clamp(q.bottom, 0, image.height)};
}
std::uint64_t blocks(const Raster& image) {
    return std::uint64_t((image.width + 255) / 256) * ((image.height + 255) / 256);
}
void validate(const Raster& image) {
    if (!raster_stroke_surface_supported(image) || image.width < 1 || image.height < 1 ||
        image.width > retas::capacity::extent || image.height > retas::capacity::extent ||
        !std::isfinite(image.resolution) || image.resolution <= 0)
        throw std::invalid_argument("Invalid Airbrush Texture surface");
    for (const auto& [key, tile] : image.tiles)
        if (key.x < 0 || key.y < 0 || std::int64_t(key.x) * 256 >= image.width ||
            std::int64_t(key.y) * 256 >= image.height || !tile || tile->size() != image.tile_bytes())
            throw std::invalid_argument("Invalid Airbrush Texture tile");
}
struct Sum {
    std::array<std::uint64_t, 6> value{};
    void add(const Sum& other) {
        for (unsigned i = 0; i < 6; ++i)
            value[i] += other.value[i];
    }
    void remove(const Sum& other) {
        for (unsigned i = 0; i < 6; ++i)
            value[i] -= other.value[i];
    }
    Pixel mean(int depth) const {
        const auto lane = [&](unsigned n) { return std::uint16_t(value[1] ? value[n] / value[1] : 65535); };
        Pixel p{lane(3), lane(4), lane(5), std::uint16_t(value[0] ? value[2] / value[0] : 0)};
        return depth == 32 ? Pixel::rgba8(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8) : p;
    }
};
}  // namespace
std::size_t mean(Raster& image, std::span<const Pixel> profiles, int radius, bool white_key, const BinaryMask* mask,
                 VectorBounds work, MeanSource policy, Costs costs, std::stop_token stop) {
    poll(stop);
    validate(image);
    if (radius < 0 || radius > 4096 || profiles.size() > retas::capacity::count)
        throw std::invalid_argument("Invalid Airbrush Texture radius or class count");
    if (mask && (mask->width() != image.width || mask->height() != image.height))
        throw std::invalid_argument("Airbrush Texture mask differs from page");
    const auto q = clipped(work, image);
    if (q.left >= q.right || q.top >= q.bottom)
        return 0;
    const int left = std::max(0, q.left - radius), right = std::min(image.width, q.right + radius);
    const auto rows = std::uint64_t(q.bottom - q.top), columns_count = std::uint64_t(right - left);
    const auto initial_rows = std::uint64_t(std::min(image.height, q.top + radius + 1) - std::max(0, q.top - radius));
    // A narrow output can still sample a page-sized halo. Admit initialization,
    // rolling add/remove samples and horizontal/center visits before allocation.
    charge(costs.work,
           8 * (columns_count * (initial_rows + 2 * (rows - 1)) + std::uint64_t(q.right - q.left) * rows +
                std::min<std::uint64_t>(columns_count, 2 * radius + 1) * rows),
           work_limit);
    charge(costs.storage,
           std::uint64_t(right - left) * sizeof(Sum) + blocks(image) * image.tile_bytes() +
               profiles.size() * sizeof(Pixel),
           storage_limit);
    const Raster source = image;
    std::vector<Pixel> keys;
    keys.reserve(profiles.size());
    for (auto p : profiles)
        keys.push_back(image.depth != 64 ? Pixel::rgba8(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8) : p);
    const auto color = [&](int x, int y) {
        if (!source.tiles.contains({x / 256, y / 256}))
            return image.depth == 16 ? Pixel{0, 0, 0, 0} : Pixel{};
        auto p = raster_stroke_surface_pixel(source, x, y);
        if (white_key && image.depth != 64 && p.r == 65535 && p.g == 65535 && p.b == 65535)
            p.a = 0;
        return p;
    };
    const auto sample = [&](int x, int y) -> std::optional<Pixel> {
        if (mask && !mask->test(x, y))
            return {};
        const auto p = color(x, y);
        if (policy == MeanSource::Surface)
            return p;
        if (x < q.left || x >= q.right || y < q.top || y >= q.bottom)
            return {};
        charge(costs.work, keys.size(), work_limit);
        const auto i = std::ranges::find(keys, p);
        if (i == keys.end())
            return {};
        return profiles[std::size_t(i - keys.begin())];
    };
    const auto sum_of = [&](int x, int y) {
        Sum sum;
        if (const auto p = sample(x, y)) {
            sum.value[0] = 1;
            sum.value[2] = p->a;
            if (p->a) {
                sum.value[1] = 1;
                sum.value[3] = p->r;
                sum.value[4] = p->g;
                sum.value[5] = p->b;
            }
        }
        return sum;
    };
    std::vector<Sum> columns(std::size_t(right - left));
    for (int y = std::max(0, q.top - radius); y < std::min(image.height, q.top + radius + 1); ++y) {
        poll(stop);
        for (int x = left; x < right; ++x)
            columns[x - left].add(sum_of(x, y));
    }
    std::size_t changed{};
    for (int y = q.top; y < q.bottom; ++y) {
        poll(stop);
        Sum sum;
        for (int x = std::max(left, q.left - radius); x < std::min(right, q.left + radius + 1); ++x)
            sum.add(columns[x - left]);
        for (int x = q.left; x < q.right; ++x) {
            if (!(x % 256))
                poll(stop);
            if (sample(x, y) && offscreen_detail::store_color(image, x, y, sum.mean(image.depth)))
                ++changed;
            const int remove = x - radius, add = x + radius + 1;
            if (remove >= left && remove < right)
                sum.remove(columns[remove - left]);
            if (add >= left && add < right)
                sum.add(columns[add - left]);
        }
        const int remove = y - radius, add = y + radius + 1;
        if (y + 1 < q.bottom)
            for (int x = left; x < right; ++x) {
                if (remove >= 0)
                    columns[x - left].remove(sum_of(x, remove));
                if (add < image.height)
                    columns[x - left].add(sum_of(x, add));
            }
    }
    poll(stop);
    return changed;
}
Raster dilate_twice(const Raster& input, VectorBounds work, Costs costs, std::stop_token stop) {
    poll(stop);
    validate(input);
    if (input.depth != 32 && input.depth != 64)
        throw std::invalid_argument("Airbrush Texture dilation requires32/64");
    const auto q = clipped(work, input);
    charge(costs.storage, 2 * blocks(input) * input.tile_bytes(), storage_limit);
    charge(costs.work, std::uint64_t(std::max(0, q.right - q.left)) * std::max(0, q.bottom - q.top) * 10, work_limit);
    auto result = input;
    Raster scratch(input.width, input.height, input.depth, input.resolution);
    Raster* current = &result;
    Raster* next = &scratch;
    for (int pass = 0; pass < 2; ++pass) {
        if (q.left < q.right && q.top < q.bottom)
            for (int ty = q.top / 256; ty * 256 < q.bottom; ++ty)
                for (int tx = q.left / 256; tx * 256 < q.right; ++tx) {
                    poll(stop);
                    if (!current->tiles.contains({tx, ty}))
                        continue;
                    for (int y = std::max(q.top, ty * 256); y < std::min(q.bottom, (ty + 1) * 256); ++y)
                        for (int x = std::max(q.left, tx * 256); x < std::min(q.right, (tx + 1) * 256); ++x) {
                            const auto p = current->pixel(x, y);
                            if (!p.a)
                                continue;
                            next->set_pixel(x, y, p);
                            for (const auto delta :
                                 {std::array{-1, 0}, std::array{1, 0}, std::array{0, -1}, std::array{0, 1}}) {
                                const auto xx = x + delta[0], yy = y + delta[1];
                                if (current->contains(xx, yy) && !current->pixel(xx, yy).a)
                                    next->set_pixel(xx, yy, p);
                            }
                        }
                }
        std::swap(current, next);
    }
    poll(stop);
    return *current;
}
Bytes raw_offscreen(const Raster& image, Costs costs, std::stop_token stop) {
    poll(stop);
    validate(image);
    const int columns = (image.width + 255) / 256, rows = (image.height + 255) / 256;
    charge(costs.storage, 4 * blocks(image) + 4 * compressBound(static_cast<uLong>(image.tile_bytes())) + 256,
           storage_limit);
    Writer body, header;
    header.u16(0x100);
    header.u32(image.width);
    header.u32(image.height);
    header.u32(image.depth);
    header.f64(image.resolution);
    header.u32(std::uint32_t(columns * rows));
    header.u8(image.color_order);
    body.section(header.data);
    Writer extent;
    for (int n : {0, 0, image.width, image.height})
        extent.i32(n);
    extent.u8(1);
    body.section(extent.data);
    Writer payload;
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x) {
            poll(stop);
            const auto at = image.tiles.find({x, y});
            payload.u8(at != image.tiles.end());
            if (at == image.tiles.end())
                continue;
            const auto& raw = *at->second;
            charge(costs.work, raw.size(), work_limit);
            uLongf size = compressBound(static_cast<uLong>(raw.size()));
            Bytes compressed(size);
            if (compress2(compressed.data(), &size, raw.data(), static_cast<uLong>(raw.size()),
                          Z_DEFAULT_COMPRESSION) != Z_OK)
                throw std::runtime_error("Airbrush Texture compression failed");
            charge(costs.storage, 4 * size + 32, storage_limit);
            payload.u32(std::uint32_t(raw.size()));
            payload.u32(std::uint32_t(size));
            payload.raw(std::span(compressed).first(size));
        }
    body.section(payload.data);
    Writer framed;
    framed.section(body.data);
    poll(stop);
    return framed.data;
}
}  // namespace retas::airbrush_texture_detail
