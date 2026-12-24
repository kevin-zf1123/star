#include "image_export.hpp"
#include "../../canvas/parallel.hpp"
#include "../../io/image/tga_rows.hpp"
#include "retas/batch_image_codec.hpp"
#ifdef STAR_MOVIE_JPEG
#include "../../io/image/batch_image_native.h"
#endif
#include <webp/encode.h>
#include <webp/mux.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <zlib.h>

namespace retas::studio::still {
namespace {
using View = std::span<const std::uint8_t>;
void check(bool ok) {
    if (!ok)
        throw std::runtime_error("finish.codec");
}
void chunk(Writer& output, std::string_view name, View bytes) {
    check(bytes.size() <= UINT32_MAX - 4);
    output.u32(unsigned(bytes.size()));
    auto p = output.data.size();
    output.raw(ascii(name));
    output.raw(bytes);
    output.u32(unsigned(crc32(0, output.data.data() + p, uInt(output.data.size() - p))));
}
Bytes compress(View raw, unsigned level) {
    uLongf n = compressBound(uLong(raw.size()));
    Bytes out(n);
    check(compress2(out.data(), &n, raw.data(), uLong(raw.size()), int(level)) == Z_OK);
    out.resize(n);
    return out;
}
struct Part {
    Bytes bytes;
    unsigned length{};
    uLong checksum{};
};
Bytes png(const Result& frame, const Options& opt, std::stop_token token) {
    const unsigned channels = opt.alpha ? 4 : 3;
    const unsigned pitch = 1 + frame.width * channels;
    // Each stripe has an independent deflate dictionary. Byte-aligned
    // sync flushes and the combined Adler checksum form one zlib stream.
    const auto rows = std::max(1u, (768u * 1024) / pitch);
    const auto count = (unsigned(frame.height) + rows - 1) / rows;
    std::vector<Part> blocks(count);
    canvas::parallel_tiles(count, true, token, [&](std::size_t i) {
        auto& dest = blocks[i];
        auto first = i * rows;
        auto lines = std::min<std::size_t>(rows, frame.height - first);
        Bytes raw(lines * pitch);
        for (unsigned row = 0; row < lines; ++row) {
            auto* out = raw.data() + row * pitch;
            auto* src = frame.rgba.data() + (first + row) * frame.width * 4;
            *out++ = 1;
            std::copy_n(src, channels, out);
            if (channels == 4) {
                for (unsigned k = 4; k < pitch - 1; ++k)
                    out[k] = std::uint8_t(src[k] - src[k - 4]);
            } else
                for (int k = 1; k < frame.width; ++k)
                    for (unsigned c = 0; c < 3; ++c)
                        out[k * 3 + c] = std::uint8_t(src[k * 4 + c] - src[k * 4 - 4 + c]);
        }
        z_stream z{};
        check(deflateInit2(&z, opt.compression, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
        struct End {
            z_stream* p;
            ~End() { deflateEnd(p); }
        } end{&z};
        dest.length = unsigned(raw.size());
        dest.checksum = adler32(1, raw.data(), dest.length);
        dest.bytes.resize(deflateBound(&z, dest.length) + 16);
        z.next_in = raw.data();
        z.avail_in = dest.length;
        z.next_out = dest.bytes.data();
        z.avail_out = uInt(dest.bytes.size());
        bool last = i + 1 == blocks.size();
        auto status = deflate(&z, last ? Z_FINISH : Z_SYNC_FLUSH);
        check(!z.avail_in && z.avail_out && status == (last ? Z_STREAM_END : Z_OK));
        dest.bytes.resize(z.total_out);
    });
    Writer output;
    std::size_t estimate = 512 + frame.profile.size();
    for (auto& part : blocks)
        estimate += part.bytes.size() + 12;
    output.data.reserve(estimate);
    output.raw(Bytes{137, 80, 78, 71, 13, 10, 26, 10});
    Writer info;
    info.u32(frame.width);
    info.u32(frame.height);
    info.u8(8);
    info.u8(opt.alpha ? 6 : 2);
    info.u8(0);
    info.u8(0);
    info.u8(0);
    chunk(output, "IHDR", info.data);
    Writer physical;
    unsigned ppm = unsigned(std::lround(frame.dpi / .0254));
    physical.u32(ppm);
    physical.u32(ppm);
    physical.u8(1);
    chunk(output, "pHYs", physical.data);
    if (!frame.profile.empty()) {
        Writer tag;
        tag.raw(Bytes{'R', 'G', 'B', 0, 0});
        tag.raw(compress(frame.profile, 6));
        chunk(output, "iCCP", tag.data);
    } else if (opt.embed)
        chunk(output, "sRGB", Bytes{0});
    chunk(output, "IDAT", Bytes{0x78, 0x01});
    uLong adler = 1;
    for (auto& part : blocks) {
        chunk(output, "IDAT", part.bytes);
        adler = adler32_combine(adler, part.checksum, part.length);
    }
    Writer tail;
    tail.u32(unsigned(adler));
    chunk(output, "IDAT", tail.data);
    chunk(output, "IEND", {});
    return std::move(output.data);
}
Bytes tiff(const Result& frame, const Options& opt, std::stop_token stop) {
    constexpr unsigned rows = 96;
    const auto width = unsigned(frame.width), h = unsigned(frame.height), samples = opt.alpha ? 4u : 3u;
    const unsigned count = (h + rows - 1) / rows;
    std::vector<Bytes> blocks(count);
    canvas::parallel_tiles(count, true, stop, [&](std::size_t index) {
        auto n = std::size_t(std::min(rows, h - unsigned(index) * rows)) * width;
        auto src = View(frame.rgba).subspan(index * rows * width * 4, n * 4);
        if (opt.alpha) {
            blocks[index] = opt.compression ? compress(src, opt.compression) : Bytes(src.begin(), src.end());
        } else {
            Bytes rgb(3 * n);
            for (std::size_t i = 0; i < n; ++i)
                std::copy_n(src.data() + 4 * i, 3, rgb.data() + 3 * i);
            blocks[index] = opt.compression ? compress(rgb, opt.compression) : std::move(rgb);
        }
    });
    const auto n = 13 + int(opt.alpha) + int(!frame.profile.empty());
    const unsigned bits = 8 + 2 + 12 * n + 4, dpi = bits + 2 * samples, start = dpi + 8, sizes = start + 4 * count,
                   icc = sizes + 4 * count;
    std::uint64_t offset = icc + frame.profile.size() + (frame.profile.size() & 1);
    std::vector<unsigned> pos;
    for (auto& b : blocks) {
        pos.push_back(unsigned(offset));
        offset += b.size() + (b.size() & 1);
    }
    check(offset < UINT32_MAX);
    Writer w(Endian::Little);
    w.data.reserve(offset);
    w.u16(0x4949);
    w.u16(42);
    w.u32(8);
    w.u16(n);
    auto tag = [&](unsigned id, unsigned type, unsigned count, unsigned value) {
        w.u16(id);
        w.u16(type);
        w.u32(count);
        w.u32(value);
    };
    tag(256, 4, 1, width);
    tag(257, 4, 1, h);
    tag(258, 3, samples, bits);
    tag(259, 3, 1, opt.compression ? 8 : 1);
    tag(262, 3, 1, 2);
    tag(273, 4, count, count == 1 ? pos[0] : start);
    tag(277, 3, 1, samples);
    tag(278, 4, 1, rows);
    tag(279, 4, count, count == 1 ? unsigned(blocks[0].size()) : sizes);
    tag(282, 5, 1, dpi);
    tag(283, 5, 1, dpi);
    tag(284, 3, 1, 1);
    tag(296, 3, 1, 2);
    if (opt.alpha)
        tag(338, 3, 1, 2);
    if (!frame.profile.empty())
        tag(34675, 7, unsigned(frame.profile.size()), icc);
    w.u32(0);
    check(w.data.size() == bits);
    for (unsigned i = 0; i < samples; ++i)
        w.u16(8);
    w.u32(unsigned(std::round(frame.dpi * 1000)));
    w.u32(1000);
    for (auto p : pos)
        w.u32(p);
    for (auto& b : blocks)
        w.u32(unsigned(b.size()));
    w.raw(frame.profile);
    if (w.data.size() & 1)
        w.u8(0);
    for (auto& b : blocks) {
        w.raw(b);
        if (w.data.size() & 1)
            w.u8(0);
    }
    return std::move(w.data);
}
Bytes jpeg(const Result& in, unsigned quality) {
#ifdef STAR_MOVIE_JPEG
    Bytes rgb(std::size_t(in.width) * in.height * 3);
    canvas::parallel_tiles(in.height, rgb.size() > 262144, {}, [&](std::size_t row) {
        auto* src = in.rgba.data() + row * in.width * 4;
        auto* p = rgb.data() + row * in.width * 3;
        for (int i = 0; i < in.width; ++i, p += 3, src += 4)
            std::copy_n(src, 3, p);
    });
    retas_image_buffer b{};
    check(retas_write_jpeg(rgb.data(), in.width, in.height, int(quality), &b));
    std::unique_ptr<std::uint8_t, decltype(&std::free)> guard(b.data, std::free);
    check(b.size >= 2);
    Writer out;
    out.raw(View(b.data, 2));
    // Rewrite the density in the original JFIF segment where available.
    std::size_t offset = 2;
    if (b.size > 20 && b.data[2] == 0xff && b.data[3] == 0xe0 && std::memcmp(b.data + 6, "JFIF", 5) == 0) {
        // The length includes its two-byte length field. Insert APP2
        // before the next marker, never between DQT and its payload.
        offset = 4 + unsigned(b.data[4]) * 256 + b.data[5];
        check(offset >= 20 && offset <= b.size);
        out.raw(View(b.data + 2, 11));
        out.u8(1);
        out.u16(unsigned(std::lround(in.dpi)));
        out.u16(unsigned(std::lround(in.dpi)));
        out.raw(View(b.data + 18, offset - 18));
    }
    constexpr std::size_t step = 65519;
    const auto segments = (in.profile.size() + step - 1) / step;
    check(segments <= 255);
    for (std::size_t i = 0; i < segments; ++i) {
        auto piece = View(in.profile).subspan(i * step, std::min(step, in.profile.size() - i * step));
        out.u16(0xffe2);
        out.u16(unsigned(piece.size()) + 16);
        out.raw(ascii("ICC_PROFILE"));
        out.u8(0);
        out.u8(unsigned(i + 1));
        out.u8(unsigned(segments));
        out.raw(piece);
    }
    out.raw(View(b.data + offset, b.size - offset));
    return std::move(out.data);
#else
    (void)in;
    (void)quality;
    throw std::runtime_error("movie.no_jpeg");
#endif
}
Bytes webp(const Result& in, const Options& opt) {
    WebPConfig c{};
    WebPPicture img{};
    WebPMemoryWriter encoded{};
    check(WebPConfigInit(&c) && WebPPictureInit(&img));
    WebPMemoryWriterInit(&encoded);
    struct Guard {
        WebPPicture* p;
        WebPMemoryWriter* w;
        ~Guard() {
            WebPPictureFree(p);
            WebPMemoryWriterClear(w);
        }
    } guard{&img, &encoded};
    c.method = 2;
    c.lossless = opt.lossless;
    c.exact = opt.lossless;
    c.quality = float(opt.quality);
    c.thread_level = 1;
    img.width = in.width;
    img.height = in.height;
    img.use_argb = 1;
    img.writer = WebPMemoryWrite;
    img.custom_ptr = &encoded;
    check(WebPValidateConfig(&c) && WebPPictureImportRGBA(&img, in.rgba.data(), in.width * 4) && WebPEncode(&c, &img));
    if (in.profile.empty())
        return {encoded.mem, encoded.mem + encoded.size};
    WebPData bits{encoded.mem, encoded.size}, icc{in.profile.data(), in.profile.size()}, output{};
    std::unique_ptr<WebPMux, decltype(&WebPMuxDelete)> m(WebPMuxCreate(&bits, 0), WebPMuxDelete);
    check(m && WebPMuxSetChunk(m.get(), "ICCP", &icc, 0) == WEBP_MUX_OK &&
          WebPMuxAssemble(m.get(), &output) == WEBP_MUX_OK);
    struct Clear {
        WebPData* info;
        ~Clear() { WebPDataClear(info); }
    } clear{&output};
    return {output.bytes, output.bytes + output.size};
}
}  // namespace
Bytes encode(const Result& in, const Options& opt, std::stop_token stop) {
    check(in.width > 0 && in.height > 0 && in.width <= 65535 && in.height <= 65535 && in.dpi > 0 && in.dpi <= 65535 &&
          std::uint64_t(in.width) * in.height * 4 == in.rgba.size() && opt.quality <= 100 && opt.compression <= 9 &&
          in.profile.size() <= 16 * 1024 * 1024);
    if (stop.stop_requested())
        throw std::runtime_error("finish.cancelled");
    if (opt.format == Format::Png)
        return png(in, opt, stop);
    if (opt.format == Format::Tiff)
        return tiff(in, opt, stop);
    if (opt.format == Format::WebP)
        return webp(in, opt);
    if (opt.format == Format::Jpeg)
        return jpeg(in, opt.quality);
    if (opt.format == Format::Tga)
        return tga_detail::encode_rgba8(in.rgba, in.width, in.height, {opt.rle, opt.alpha ? 32 : 24}, stop);
    Raster raster(in.width, in.height, 32, in.dpi);
    for (int y = 0; y < in.height; ++y) {
        if (stop.stop_requested())
            throw std::runtime_error("finish.cancelled");
        for (int x = 0; x < in.width;) {
            auto row = raster.writable_row8(x, y);
            auto* p = in.rgba.data() + 4 * (std::size_t(y) * in.width + x);
            for (int k = 0; k < row.count; ++k, p += 4) {
                row.r[k] = p[0];
                row.g[k] = p[1];
                row.b[k] = p[2];
                row.a[k] = p[3];
            }
            x += row.count;
        }
    }
    switch (opt.format) {
    case Format::Bmp:
        return encode_bmp(raster, !opt.alpha);
    case Format::Sgi:
        return encode_sgi(raster, opt.rle);
    case Format::Pic:
        return encode_pic(raster);
    default:
        throw std::invalid_argument("finish.codec");
    }
}
}  // namespace retas::studio::still
