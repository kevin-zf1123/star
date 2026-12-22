#include "ipc.hpp"
#include <cmath>
#include <algorithm>
#include <limits>

namespace retas::studio::ipc {
std::array<int, 2> reduced_size(int width, int height, ThumbnailRequest limit) {
    if (width <= 0 || height <= 0 || limit.width <= 0 || limit.height <= 0)
        throw std::invalid_argument("Invalid thumbnail extent");
    const std::size_t w = width, h = height;
    return {int(std::max<std::size_t>(1, std::min({w, std::size_t(limit.width), w * limit.height / h}))),
            int(std::max<std::size_t>(1, std::min({h, std::size_t(limit.height), h * limit.width / w})))};
}
static Thumbnail part(std::span<const std::uint8_t> pixels, int stride, int width, int height,
                      std::optional<PreviewPixel> bg, ThumbnailRequest limit) {
    // Integer aspect fit. Products of two positive int32 extents fit int64.
    const std::size_t w = width, h = height;
    const auto dimensions = reduced_size(width, height, limit);
    const std::size_t tw = dimensions[0], th = dimensions[1];
    if (((w + tw - 1) / tw) * ((h + th - 1) / th) > std::numeric_limits<std::uint64_t>::max() / 255)
        throw std::overflow_error("Thumbnail channel sum overflow");
    Thumbnail out{int(tw), int(th), Bytes(tw * th * 4)};
    std::vector<PreviewPixel> row(w);
    Bytes rgba(w * 4);
    std::vector<std::array<std::uint64_t, 4>> sums(tw);
    // Composite before averaging, matching display_rgba followed by the film
    // strip box filter. Working storage is one row plus the reduced image.
    for (std::size_t y = 0; y < th; ++y) {
        const std::size_t top = y * h / th, bottom = (y + 1) * h / th;
        std::fill(sums.begin(), sums.end(), std::array<std::uint64_t, 4>{});
        for (auto sy = top; sy < bottom; ++sy) {
            std::memcpy(row.data(), pixels.data() + sy * stride * sizeof(PreviewPixel), w * sizeof(PreviewPixel));
            display_rgba(row, rgba, bg);
            for (std::size_t x = 0; x < tw; ++x) {
                const auto right = (x + 1) * w / tw;
                for (std::size_t sx = x * w / tw; sx < right; ++sx) {
                    for (int k = 0; k < 3; ++k)
                        sums[x][k] += rgba[4 * sx + k];
                    if (limit.transparent)
                        sums[x][3] += row[sx].a;
                }
            }
        }
        for (std::size_t x = 0; x < tw; ++x) {
            const auto count = (bottom - top) * ((x + 1) * w / tw - x * w / tw);
            const auto offset = (y * tw + x) * 4;
            if (limit.transparent && !bg) {
                // Average the premultiplied coverage, then recover straight
                // RGB once. A white stroke is opaque even over dark video.
                const auto alpha = sums[x][3];
                for (int k = 0; k < 3; ++k) {
                    const auto ink = std::min(alpha, count * 255 - sums[x][k]);
                    out.rgba[offset + k] = alpha ? std::uint8_t(255 - std::lround(255. * ink / alpha)) : 255;
                }
                out.rgba[offset + 3] = std::uint8_t((alpha + count / 2) / count);
            } else {
                for (int k = 0; k < 3; ++k)
                    out.rgba[offset + k] = std::uint8_t(sums[x][k] / count);
                out.rgba[offset + 3] = 255;
            }
        }
    }
    return out;
}
Thumbnail reduce(std::span<const std::uint8_t> pixels, int width, int height, std::optional<PreviewPixel> bg,
                 ThumbnailRequest limit) {
    if (width <= 0 || height <= 0 || limit.width <= 0 || limit.height <= 0 ||
        std::size_t(width) * height * sizeof(PreviewPixel) != pixels.size())
        throw std::invalid_argument("Invalid thumbnail input");
    auto whole = part(pixels, width, width, height, bg, limit);
    if (!limit.content)
        return whole;
    // Measure coverage before compositing the paper or reducing the source.
    int left = width, top = height, right = 0, bottom = 0;
    for (int y = 0; y < height; ++y) {
        const auto* row = pixels.data() + std::size_t(y) * width * 4;
        int first = 0, last = width;
        while (first < last && !row[4 * first + 3])
            ++first;
        if (first == width)
            continue;
        while (last > first && !row[4 * (last - 1) + 3])
            --last;
        left = std::min(first, left);
        right = std::max(last, right);
        top = std::min(top, y);
        bottom = y + 1;
    }
    if (!right)
        return whole;
    const auto pad = std::max(1, std::max(right - left, bottom - top) / 16);
    left = std::max(0, left - pad);
    top = std::max(0, top - pad);
    right = std::min(width, right + pad);
    bottom = std::min(height, bottom + pad);
    if (left || top || right != width || bottom != height)
        whole.detail = std::make_shared<Thumbnail>(
            part(pixels.subspan((std::size_t(top) * width + left) * 4), width, right - left, bottom - top, bg, limit));
    return whole;
}
}  // namespace retas::studio::ipc

namespace retas::studio {
std::optional<SparsePreview> SparsePreview::pack(std::span<const std::uint8_t> raw, PreviewPixel fill) {
    constexpr auto stride = sizeof(PreviewPixel);
    if (raw.size() % stride)
        throw std::invalid_argument("Incomplete preview pixel");
    SparsePreview image;
    image.count_ = raw.size() / stride;
    // A short gap costs less to copy than to encode as another range.
    // Compare a whole group at once, including the original alpha bytes.
    constexpr auto group = sizeof(Range) / stride;
    image.fill_ = fill;
    std::array<PreviewPixel, group> empty;
    empty.fill(fill);
    std::size_t stored = 0;
    for (std::size_t i = 0; i < image.count_;) {
        const auto n = std::min(group, image.count_ - i);
        if (std::memcmp(raw.data() + i * stride, empty.data(), n * stride) != 0) {
            if (!image.ranges_.empty() && image.ranges_.back().first + image.ranges_.back().count == i)
                image.ranges_.back().count += n;
            else
                image.ranges_.push_back({i, n});
            stored += n * stride;
            if (stored + image.ranges_.size() * sizeof(Range) >= raw.size())
                return {};
        }
        i += n;
    }
    if (stored + image.ranges_.capacity() * sizeof(Range) >= raw.size())
        return {};
    image.values_.resize(stored);
    auto dest = image.values_.data();
    for (auto [first, n] : image.ranges_) {
        std::memcpy(dest, raw.data() + first * stride, n * stride);
        dest += n * stride;
    }
    return image;
}
bool SparsePreview::append_runs(Writer& out, std::size_t pixels) const {
    if (count_ != pixels)
        throw std::invalid_argument("Mismatched preview extent");
    const auto bytes = sizeof(PreviewPixel) + sizeof(std::uint64_t) * (1 + 2 * ranges_.size()) + values_.size();
    if (bytes >= pixels * sizeof(PreviewPixel))
        return false;
    out.data.reserve(out.data.size() + bytes);
    out.u8(fill_.r);
    out.u8(fill_.g);
    out.u8(fill_.b);
    out.u8(fill_.a);
    out.u64(ranges_.size());
    for (auto [first, n] : ranges_) {
        out.u64(first);
        out.u64(n);
    }
    out.raw(values_);
    return true;
}
SparsePreview SparsePreview::read_runs(Reader& in, std::size_t pixels) {
    SparsePreview result;
    result.count_ = pixels;
    result.fill_ = {in.u8(), in.u8(), in.u8(), in.u8()};
    const auto count = in.u64();
    constexpr auto stride = sizeof(PreviewPixel);
    constexpr auto min_range = 2 * sizeof(std::uint64_t) + stride;
    if (count > pixels || count > in.remaining() / min_range)
        throw FormatError(in.offset(), "Invalid preview run count");
    result.ranges_.reserve(std::size_t(count));
    std::size_t end = 0, stored = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto first = in.u64(), size = in.u64();
        if (!size || first < end || first >= pixels || size > pixels - first)
            throw FormatError(in.offset(), "Invalid preview run");
        result.ranges_.push_back({std::size_t(first), std::size_t(size)});
        end = std::size_t(first + size);
        stored += std::size_t(size);
    }
    if (in.remaining() % stride || in.remaining() / stride != stored)
        throw FormatError(in.offset(), "Invalid preview samples");
    result.values_ = in.rest();
    return result;
}
std::vector<PreviewPixel> SparsePreview::expand() const {
    std::vector<PreviewPixel> pixels(count_, fill_);
    auto src = values_.data();
    for (auto [first, n] : ranges_) {
        std::memcpy(pixels.data() + first, src, n * sizeof(PreviewPixel));
        src += n * sizeof(PreviewPixel);
    }
    return pixels;
}
void SparsePreview::expand_into(std::span<std::uint8_t> dst) const {
    if (dst.size() != count_ * sizeof(PreviewPixel))
        throw std::invalid_argument("Invalid image destination");
    if (fill_.r == fill_.g && fill_.g == fill_.b && fill_.b == fill_.a)
        std::ranges::fill(dst, fill_.r);
    else
        for (std::size_t i = 0; i < count_; ++i)
            std::memcpy(dst.data() + i * sizeof(PreviewPixel), &fill_, sizeof(PreviewPixel));
    auto src = values_.data();
    for (auto [start, n] : ranges_) {
        std::memcpy(dst.data() + start * sizeof(PreviewPixel), src, n * sizeof(PreviewPixel));
        src += n * sizeof(PreviewPixel);
    }
}
std::size_t SparsePreview::bytes() const noexcept {
    return values_.capacity() + ranges_.capacity() * sizeof(Range);
}
Thumbnail film_thumbnail(const DocumentData& data) {
    try {
        Reader preview(data.preview);
        while (preview.remaining()) {
            auto tag = preview.u16();
            auto record = preview;
            auto section = preview.section();
            // Skip the full-resolution tag 8 without inflating any tiles.
            if (tag != 1)
                continue;
            auto header = section.section();
            header.u16();
            const auto w = header.u32(), h = header.u32(), depth = header.u32();
            header.f64();
            const auto tiles = header.u32();
            if (!w || !h || w > 128 || h > 96 || depth != 32 || tiles > 1 || header.u8() != 3)
                return {};
            auto pixels = decode_offscreen(record);
            Thumbnail hint{int(w), int(h), Bytes(w * h * 4, 255)};
            const auto white = Pixel::rgba8(255, 255, 255);
            for (unsigned y = 0; y < h; ++y) {
                for (unsigned x = 0; x < w; ++x) {
                    const auto pixel = over(white, pixels.pixel(x, y), 65535);
                    const auto i = (y * w + x) * 4;
                    hint.rgba[i] = pixel.r >> 8;
                    hint.rgba[i + 1] = pixel.g >> 8;
                    hint.rgba[i + 2] = pixel.b >> 8;
                }
            }
            return hint;
        }
    } catch (const FormatError&) {
    } catch (const std::invalid_argument&) {
    } catch (const std::length_error&) {
    }
    return {};
}
}  // namespace retas::studio
