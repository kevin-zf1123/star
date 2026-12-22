#include "retas/image_codecs.hpp"
#include <iostream>
#include <zlib.h>

namespace {
int checks{};
void check(bool v, const char* text) {
    ++checks;
    if (!v)
        throw std::runtime_error(text);
}
template <class F> void rejects(F f, const char* text) {
    bool failed = false;
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, text);
}
}  // namespace
int main() {
    using namespace retas;
    try {
        Raster source(259, 3);
        for (int y = 0; y < source.height; ++y)
            for (int x = 0; x < source.width; ++x)
                source.set_pixel(x, y, Pixel::rgba8(x < 130 ? 33 : x % 256, 17 * y, 199, (x + y) % 256));
        for (bool compressed : {false, true})
            for (int channels : {3, 4}) {
                const auto bytes = encode_sgi(source, compressed, channels);
                check(bytes[0] == 1 && bytes[1] == 0xda && bytes[2] == unsigned(compressed) && bytes[11] == channels,
                      "SGI header fields");
                auto restored = decode_sgi(bytes);
                for (int y = 0; y < source.height; ++y)
                    for (int x = 0; x < source.width; ++x) {
                        auto expected = source.pixel(x, y);
                        if (channels == 3)
                            expected.a = 65535;
                        check(restored.pixel(x, y) == expected, "SGI row/channel/RLE roundtrip");
                    }
                for (std::size_t n : {std::size_t(0), std::size_t(511), bytes.size() - 1})
                    rejects([&] { decode_sgi(std::span(bytes).first(n)); }, "short SGI accepted");
            }
        Raster one(1, 1);
        one.set_pixel(0, 0, Pixel::rgba8(0x11, 0x22, 0x33, 0x44));
        auto sgi = encode_sgi(one, false, 3);
        check(Bytes(sgi.begin() + 512, sgi.end()) == Bytes{0x11, 0x22, 0x33}, "independent SGI planar RGB vector");
        auto invalid = encode_sgi(one);
        invalid[512] = 0xff;
        rejects([&] { decode_sgi(invalid); }, "SGI row offset bounded");
        invalid = encode_sgi(one);
        invalid[544] = 0;
        rejects([&] { decode_sgi(invalid); }, "SGI early zero-count rejects without looping");
        const auto tiff = encode_tiff(source);
        auto restored = decode_tiff(tiff);
        check(source.same_pixels(restored), "TIFF preserves straight alpha and invisible RGB");
        check(tiff[0] == 'M' && tiff[1] == 'M' && tiff[9] == 12, "legacy big-endian TIFF has twelve tags");
        check(tiff[166] == 0 && tiff[167] == 8 && tiff.size() == 174 + 259 * 3 * 4,
              "TIFF bit depths and raster offset");
        const auto pixel = encode_tiff(one);
        check(Bytes(pixel.begin() + 174, pixel.end()) == Bytes{0x11, 0x22, 0x33, 0x44},
              "independent TIFF RGBA payload vector");
        for (std::size_t n = 0; n < pixel.size(); ++n)
            rejects([&] { decode_tiff(std::span(pixel).first(n)); }, "short TIFF accepted");
        invalid = pixel;
        invalid[6] = 0xff;
        rejects([&] { decode_tiff(invalid); }, "TIFF IFD offset bounded");
        Raster word(1, 1, 64);
        word.set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 0xdef0});
        auto narrow = decode_tiff(encode_tiff(word));
        check(narrow.pixel(0, 0) == Pixel::rgba8(0x12, 0x56, 0x9a, 0xde),
              "legacy TIFF downsamples each 16-bit channel using high byte");
        check(encode_raw(word).size() == 8 && encode_raw(word, 183).size() == 4, "RAW ABI depth and row padding");
        check(encode_raw(one).size() == 4, "RAW contains no header");
        check(encode_raw(one) == Bytes{0x11, 0x22, 0x33, 0x44}, "independent RAW RGBA byte vector");
        check(encode_raw(word) == Bytes{0x34, 0x12, 0x78, 0x56, 0xbc, 0x9a, 0xf0, 0xde},
              "independent RAW64 little-endian RGBA vector");
        check(encode_raw(word, 183) == Bytes{0x12, 0x56, 0x9a, 0}, "RAW24 high bytes and zero row padding");
        auto oversized = one;
        oversized.width = INT32_MAX;
        oversized.height = INT32_MAX;
        rejects([&] { encode_raw(oversized); }, "RAW dimension product bounded");
        const auto pic = encode_pic(source);
        check(source.same_pixels(decode_pic(pic)), "PIC RGB and separate alpha mixed RLE roundtrip");
        const auto pic_one = encode_pic(one);
        check(Bytes(pic_one.begin() + 112, pic_one.end()) == Bytes{0, 0x11, 0x22, 0x33, 0, 0x44},
              "independent PIC channel payload vector");
        for (std::size_t n = 0; n < pic_one.size(); ++n)
            rejects([&] { decode_pic(std::span(pic_one).first(n)); }, "short PIC accepted");
        Raster long_run(300, 1);
        for (int x = 0; x < 300; ++x)
            long_run.set_pixel(x, 0, Pixel::rgba8(255, 0, 0, 127));
        auto runs = encode_pic(long_run);
        check(Bytes(runs.begin() + 112, runs.end()) == Bytes{128, 1, 44, 255, 0, 0, 128, 1, 44, 127},
              "PIC extended repeat counts are BE and include separate alpha");
        check(long_run.same_pixels(decode_pic(runs)), "PIC extended repeat decode");
        runs[113] = 0;
        runs[114] = 0;
        rejects([&] { decode_pic(runs); }, "PIC zero run rejected");
        auto lif_header = [](unsigned version, unsigned depth, unsigned width, unsigned height, const Bytes& payload) {
            Writer w(Endian::Little);
            w.u32(0x4c494646);
            w.u32(version);
            w.data.resize(52);
            w.u32(width);
            w.u32(height);
            w.u32(depth);
            w.u32(payload.size());
            w.data.resize(92);
            w.u32(0);
            w.data.resize(112);
            w.raw(payload);
            return w.data;
        };
        auto lif = lif_header(0, 32, 1, 2, Bytes{0, 0x80, 0, 0, 0xff, 0, 0xff, 0xff, 0, 0});
        auto li = decode_lif(lif);
        check(li.pixel(0, 1) == Pixel::rgba8(255, 0, 0, 128) && li.pixel(0, 0) == Pixel::rgba8(0, 0, 255),
              "independent LIF legacy ABGR bottom-up vector");
        for (std::size_t n = 0; n < lif.size(); ++n)
            rejects([&] { decode_lif(std::span(lif).first(n)); }, "short LIF accepted");
        const Bytes raw_lif{255, 0, 0, 99, 0, 0, 255, 77};
        uLongf packed_size = compressBound(raw_lif.size());
        Bytes packed(packed_size);
        check(compress2(packed.data(), &packed_size, raw_lif.data(), raw_lif.size(), 9) == Z_OK,
              "compress synthetic LIF fixture");
        packed.resize(packed_size);
        Writer envelope(Endian::Little);
        envelope.u32(packed.size());
        envelope.raw(packed);
        lif = lif_header(0x10000, 24, 1, 2, envelope.data);
        li = decode_lif(lif);
        check(li.pixel(0, 0) == Pixel::rgba8(255, 0, 0) && li.pixel(0, 1) == Pixel::rgba8(0, 0, 255),
              "LIF zlib RGB top-down and aligned rows");
        lif.back() ^= 0xff;
        rejects([&] { decode_lif(lif); }, "LIF invalid zlib checksum rejected");
        Raster red(1, 1);
        red.set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 0));
        const auto yuv = encode_yuv(red);
        check(yuv.size() == 699840 &&
                  Bytes(yuv.begin(), yuv.begin() + 8) == Bytes{0x63, 0x51, 0xd3, 0x51, 0x5a, 0x52, 0xf0, 0x51},
              "YUV independent red vector and ignored alpha");
        check(encode_yuv(red, {false, true}).size() == 829440, "YUV PAL output size");
        Raster fields(720, 486);
        for (int y = 0; y < 486; ++y)
            for (int x = 0; x < 720; ++x)
                fields.set_pixel(x, y, Pixel::rgba8(y % 256, 0, 0));
        const auto progressive = encode_yuv(fields), interlaced = encode_yuv(fields, {true, false});
        for (int y = 0; y < 486; ++y) {
            const auto out = (y % 2) * 243 + y / 2;
            check(std::equal(progressive.begin() + y * 1440, progressive.begin() + (y + 1) * 1440,
                             interlaced.begin() + out * 1440),
                  "YUV even-field then odd-field order with reset accumulators");
        }
        check(source.same_pixels(decode_bmp(encode_bmp(source, false))),
              "BMP preserves straight alpha and invisible RGB");
        check(encode_bmp(one)[28] == 24, "BMP default output is 24-bit");
        const auto bmp24 = encode_bmp(one, true);
        check(bmp24.size() == 58 && Bytes(bmp24.begin() + 54, bmp24.end()) == Bytes{0x33, 0x22, 0x11, 0},
              "BMP24 BGR and deterministic aligned padding");
        auto bmp = encode_bmp(one, false);
        check(Bytes(bmp.begin() + 54, bmp.end()) == Bytes{0x33, 0x22, 0x11, 0x44}, "BMP32 BGRA byte vector");
        for (std::size_t n = 0; n < bmp.size(); ++n)
            rejects([&] { decode_bmp(std::span(bmp).first(n)); }, "Short BMP accepted");
        bmp[10] = 0xff;
        rejects([&] { decode_bmp(bmp); }, "BMP pixel offset bounded");
        std::cout << checks << " image codec specification checks passed.\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
