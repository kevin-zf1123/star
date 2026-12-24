#include "retas/capacity.hpp"
#include "tga_rows.hpp"
#include "../../canvas/parallel.hpp"
#include <algorithm>

namespace retas {
Raster decode_tga(std::span<const std::uint8_t> bytes, TgaPacketPolicy policy) {
    const auto signature = ascii("TRUEVISION-XFILE.");
    if (bytes.size() >= 26 && bytes.back() == 0 && std::equal(signature.begin(), signature.end(), bytes.end() - 18)) {
        const auto footer = bytes.size() - 26;
        Reader tail(bytes.subspan(footer, 8), Endian::Little);
        std::size_t end = footer;
        for (int i = 0; i < 2; ++i) {
            const auto offset = tail.u32();
            if (offset) {
                if (offset < 18 || offset > footer)
                    throw FormatError(footer, "Invalid TGA footer offset");
                end = std::min(end, std::size_t(offset));
            }
        }
        bytes = bytes.first(end);
    }
    Reader r(bytes, Endian::Little);
    const auto id_length = r.u8(), color_map = r.u8(), type = r.u8();
    r.take(9);
    const auto width = r.u16(), height = r.u16();
    const auto depth = r.u8(), descriptor = r.u8();
    if (color_map || !(type == 2 || type == 3 || type == 10 || type == 11) ||
        !(depth == 8 || depth == 24 || depth == 32) || (descriptor & 0xc0))
        throw FormatError(0, "Unsupported TGA color map, pixel layout, or interleaving");
    if (!width || !height ||
        std::uint64_t((width + 255) / 256) * ((height + 255) / 256) * 256 * 256 * 4 > retas::capacity::bytes)
        throw FormatError(12, "TGA dimensions exceed supported allocation limits");
    r.take(id_length);
    Raster image(width, height, 32);
    auto pixel = [&] {
        const auto b = r.u8();
        if (depth == 8)
            return Pixel::rgba8(b, b, b);
        const auto g = r.u8(), red = r.u8();
        const auto a = depth == 32 ? r.u8() : std::uint8_t(255);
        return Pixel::rgba8(red, g, b, a);
    };
    const std::size_t total = std::size_t(width) * height;
    auto put = [&](std::size_t index, Pixel p) {
        const int sx = int(index % width), sy = int(index / width);
        image.set_pixel(descriptor & 0x10 ? width - 1 - sx : sx, descriptor & 0x20 ? sy : height - 1 - sy, p);
    };
    if (type == 2 || type == 3) {
        if (total > r.remaining() / (depth / 8))
            throw FormatError(r.offset(), "Truncated TGA pixels");
        for (std::size_t i = 0; i < total; ++i)
            put(i, pixel());
    } else {
        std::size_t i = 0;
        while (i < total) {
            const auto packet = r.u8();
            const std::size_t count = (packet & 127) + 1;
            const auto used =
                policy == TgaPacketPolicy::LegacyRows ? std::min(count, std::size_t(width) - i % width) : count;
            if (used > total - i)
                throw FormatError(r.offset() - 1, "TGA packet exceeds image dimensions");
            if (packet & 128) {
                const auto p = pixel();
                for (std::size_t n = 0; n < used; ++n)
                    put(i + n, p);
            } else {
                // Legacy packets discard excess row pixels, but consume all bytes.
                if (count > r.remaining() / (depth / 8))
                    throw FormatError(r.offset(), "Truncated TGA raw packet");
                for (std::size_t n = 0; n < count; ++n) {
                    const auto p = pixel();
                    if (n < used)
                        put(i + n, p);
                }
            }
            i += used;
        }
    }
    return image;
}
namespace {
using Word = std::uint32_t;
void packet_row(Bytes& out, std::span<const Word> pixels, int stride, bool compressed) {
    auto emit = [&](Word color) {
        out.push_back(std::uint8_t(color));
        out.push_back(std::uint8_t(color >> 8));
        out.push_back(std::uint8_t(color >> 16));
        if (stride == 4)
            out.push_back(std::uint8_t(color >> 24));
    };
    if (!compressed) {
        for (auto color : pixels)
            emit(color);
        return;
    }
    const auto width = pixels.size();
    for (std::size_t x = 0; x < width;) {
        const auto limit = std::min(x + 128, width);
        const auto start = x++;
        while (x < limit && pixels[x] == pixels[start])
            ++x;
        if (x > start + 1) {
            out.push_back(std::uint8_t(128 | (x - start - 1)));
            emit(pixels[start]);
            continue;
        }
        while (x < limit && (x + 1 == width || pixels[x] != pixels[x + 1]))
            ++x;
        out.push_back(std::uint8_t(x - start - 1));
        for (auto j = start; j < x; ++j)
            emit(pixels[j]);
    }
}
template <class Fill> Bytes encode_rows(int width, int height, TgaSettings settings, std::stop_token stop, Fill fill) {
    if (width <= 0 || height <= 0 || width > 65535 || height > 65535 || !(settings.depth == 24 || settings.depth == 32))
        throw std::invalid_argument("Unsupported TGA output dimensions or depth");
    const int stride = settings.depth / 8;
    const auto bound = std::size_t(width) * (stride + 1);
    if (std::uint64_t(bound) * height > capacity::bytes - 44)
        throw std::length_error("TGA output exceeds supported size limit");
    Writer w(Endian::Little);
    w.data.resize(12);
    w.data[2] = settings.compressed ? 10 : 2;
    w.u16(std::uint16_t(width));
    w.u16(std::uint16_t(height));
    w.u8(std::uint8_t(settings.depth));
    w.u8(0);
    const Word channels = stride == 4 ? 0xffffffffu : 0x00ffffffu;
    // Bound temporary packet storage independently of image height.
    // One worker fills and encodes whole scanlines. Publication in row
    // order keeps packet boundaries and the native byte stream stable.
    const int rows_per_strip = std::clamp(int(128 * 1024 / bound), 1, 64);
    const int strips = (height + rows_per_strip - 1) / rows_per_strip;
    std::vector<Bytes> pending(std::min(strips, 64));
    if (!settings.compressed)
        w.data.reserve(44 + std::size_t(width) * height * stride);
    for (int base = 0; base < strips; base += int(pending.size())) {
        const int count = std::min(int(pending.size()), strips - base);
        canvas::parallel_tiles(count, count > 1 && std::uint64_t(width) * height > 131072, stop, [&](auto part) {
            auto& bytes = pending[part];
            bytes.clear();
            int first = (base + int(part)) * rows_per_strip;
            int last = std::min(height, first + rows_per_strip);
            bytes.reserve(bound * (last - first));
            std::vector<Word> row(width);
            for (int scan = first; scan < last; ++scan) {
                if (stop.stop_requested())
                    throw std::runtime_error("finish.cancelled");
                fill(row, height - 1 - scan, channels);
                packet_row(bytes, row, stride, settings.compressed);
            }
        });
        for (int i = 0; i < count; ++i)
            w.raw(pending[i]);
    }
    w.u32(0);
    w.u32(0);
    w.raw(ascii("TRUEVISION-XFILE."));
    w.u8(0);
    return std::move(w.data);
}
Word pack(unsigned r, unsigned g, unsigned b, unsigned a, Word channels) {
    return (b | (g << 8) | (r << 16) | (Word(a) << 24)) & channels;
}
}  // namespace

Bytes encode_tga(const Raster& image, TgaSettings settings) {
    if (!image.can_edit() && !(image.depth == 24 && image.color_order == 4))
        throw std::invalid_argument("Unsupported TGA output dimensions or depth");
    return encode_rows(image.width, image.height, settings, {}, [&](std::span<Word> out, int y, Word mask) {
        if (image.depth != 32) {
            for (int x = 0; x < image.width; ++x) {
                auto p = image.pixel(x, y);
                out[x] = pack(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8, mask);
            }
            return;
        }
        for (int x = 0; x < image.width;) {
            auto row = image.read_row8(x, y);
            if (!row.r)
                std::fill_n(out.data() + x, row.count, 0x00ffffffu);
            else
                for (int i = 0, offset = 0; i < row.count; ++i, offset += row.stride)
                    out[x + i] = pack(row.r[offset], row.g[offset], row.b[offset], row.a[offset], mask);
            x += row.count;
        }
    });
}

Bytes tga_detail::encode_rgba8(std::span<const std::uint8_t> rgba, int width, int height, TgaSettings settings,
                               std::stop_token stop) {
    if (width <= 0 || height <= 0 || std::uint64_t(width) * height * 4 != rgba.size())
        throw std::invalid_argument("Invalid TGA surface");
    auto result = encode_rows(width, height, settings, stop, [&](std::span<Word> out, int y, Word mask) {
        const auto* p = rgba.data() + std::size_t(y) * width * 4;
        for (auto& pixel : out) {
            pixel = pack(p[0], p[1], p[2], p[3], mask);
            p += 4;
        }
    });
    if (settings.depth == 32)
        result[17] = 8;
    return result;
}
}  // namespace retas
