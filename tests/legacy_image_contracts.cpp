#include "retas/image_codecs.hpp"
#include <iostream>
#include <zlib.h>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const char* message) {
    bool failed = false;
    try {
        action();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}
retas::Bytes psd(bool compressed, bool alpha, bool layer, unsigned opacity = 128, bool has_mask = false) {
    using namespace retas;
    Writer w;
    w.u32(0x38425053);
    w.u16(1);
    w.data.resize(12);
    w.u16(alpha ? 4 : 3);
    w.u32(1);
    w.u32(2);
    w.u16(8);
    w.u16(3);
    w.u32(0);
    w.u32(0);
    if (layer) {
        Writer records;
        records.u16(1);
        records.i32(0);
        records.i32(1);
        records.i32(1);
        records.i32(3);
        records.u16(has_mask ? 5 : 4);
        for (int c = 0; c < 4; ++c) {
            records.u16(c == 3 ? 65535 : c);
            records.u32(4);
        }
        if (has_mask) {
            records.u16(65534);
            records.u32(4);
        }
        records.u32(0x3842494d);
        records.u32(0x6e6f726d);
        records.u8(opacity);
        records.u8(0);
        records.u8(0);
        records.u8(0);
        Writer extra;
        if (has_mask) {
            extra.u32(20);
            extra.data.resize(24);
        } else
            extra.u32(0);
        extra.u32(0);
        extra.u8(3);
        extra.raw(ascii("red"));
        records.section(extra.data);
        for (const auto values : {Bytes{255, 255}, Bytes{0, 0}, Bytes{0, 0}, Bytes{127, 255}}) {
            records.u16(0);
            records.raw(values);
        }
        if (has_mask) {
            records.u16(0);
            records.u8(0);
            records.u8(0);
        }
        Writer mask;
        mask.section(records.data);
        w.section(mask.data);
    } else
        w.u32(0);
    w.u16(compressed ? 1 : 0);
    if (compressed)
        for (int c = 0; c < (alpha ? 4 : 3); ++c)
            w.u16(3);
    for (const auto values : {Bytes{255, 255}, Bytes{0, 255}, Bytes{0, 255}}) {
        if (compressed)
            w.u8(1);
        w.raw(values);
    }
    if (alpha) {
        if (compressed)
            w.u8(1);
        w.raw(Bytes{127, 0});
    }
    return w.data;
}
retas::Bytes rla(bool auxiliary) {
    using namespace retas;
    Writer w;
    w.data.resize(740);
    auto word = [&](unsigned index, unsigned value) {
        w.data[index * 2] = std::uint8_t(value >> 8);
        w.data[index * 2 + 1] = std::uint8_t(value);
    };
    word(5, 1);
    word(11, 1);
    word(329, 8);
    word(331, 8);
    if (auxiliary) {
        const auto text = ascii("(ZOC)");
        std::copy(text.begin(), text.end(), w.data.begin() + 400);
    }
    w.u32(744);
    auto channel = [&](unsigned a, unsigned b) {
        w.u16(3);
        w.u8(254);
        w.u8(a);
        w.u8(b);
    };
    channel(255, 255);
    channel(0, 255);
    channel(0, 255);
    channel(255, 0);
    if (auxiliary) {
        channel(0x3f, 0x40);
        channel(0x80, 0);
        channel(0, 0);
        channel(0, 0);
        channel(0, 0);
        channel(1, 2);
        channel(127, 64);
    }
    return w.data;
}
retas::Bytes skf(const std::array<retas::Bytes, 2>& passes, unsigned version = 4) {
    using namespace retas;
    Writer body;
    body.f64(1);
    body.f64(1);
    body.i32(0);
    body.f64(1);
    body.f64(2);
    body.f64(1);
    body.f64(100);
    body.i32(0);
    for (int i = 0; i < 4; ++i)
        body.f64(0);
    for (int i = 0; i < 6; ++i)
        body.f64(0);
    for (int i = 0; i < 8; ++i)
        body.i32(0);
    for (const auto& pass : passes) {
        uLongf size = compressBound(pass.size());
        Bytes compressed(size);
        check(compress2(compressed.data(), &size, pass.data(), pass.size(), 9) == Z_OK,
              "Create synthetic SKF zlib pass");
        compressed.resize(size);
        body.u32(size);
        body.raw(compressed);
    }
    body.u64(0);
    if (version >= 3) {
        body.i32(100);
        body.i32(100);
    }
    if (version >= 4) {
        body.i32(1);
        body.i32(1);
    }
    Writer file;
    file.u32(0x57534b46);
    file.u16(version);
    file.u16(1);
    file.u16(1);
    file.section(body.data);
    return file.data;
}
}  // namespace
int main() {
    using namespace retas;
    try {
        for (bool compressed : {false, true})
            for (bool alpha : {false, true}) {
                const auto bytes = psd(compressed, alpha, false);
                const auto image = decode_psd(bytes);
                check(image.pixel(0, 0) == Pixel::rgba8(255, 0, 0, alpha ? 127 : 255),
                      "PSD planar red and explicit alpha");
                check(image.pixel(1, 0) == Pixel::rgba8(255, 255, 255, 0), "PSD transparent-white RGB-only convention");
                for (std::size_t n = 0; n < bytes.size(); ++n)
                    rejects([&] { decode_psd(std::span(bytes).first(n)); }, "Truncated PSD accepted");
            }
        auto bytes = psd(false, true, true);
        auto layers = psd_layers(bytes);
        check(layers.size() == 1 && layers[0].name == ascii("red"), "PSD layer table and padded name");
        auto layer = decode_psd(bytes, 0);
        check(layer.pixel(0, 0) == Pixel{} && layer.pixel(1, 0) == Pixel::rgba8(255, 0, 0, 63),
              "PSD selected layer is placed, clipped and opacity-scaled on full canvas");
        check(decode_psd(bytes).pixel(0, 0) == Pixel::rgba8(255, 0, 0, 127), "PSD merged data skips all layer streams");
        check(decode_psd(psd(false, true, true, 0), 0).pixel(1, 0).a == 127 * 257, "PSD opacity zero preserves alpha");
        check(decode_psd(psd(false, true, true, 254), 0).pixel(1, 0).a == 126 * 257,
              "PSD opacity 254 is scaled with floor");
        check(decode_psd(psd(false, true, true, 128, true), 0).pixel(1, 0).a == 63 * 257,
              "PSD RGB+alpha+mask uses adjusted four-channel count");
        bytes = psd(false, false, false);
        bytes[39] = 2;
        rejects([&] { decode_psd(bytes); }, "PSD unsupported ZIP rejected");
        bytes = psd(true, false, false);
        bytes[46] = 0x7f;
        rejects([&] { decode_psd(bytes); }, "PSD PackBits overflow rejected");
        bytes = rla(true);
        auto image = decode_rla(bytes);
        check(image.raster.pixel(0, 0) == Pixel::rgba8(255, 0, 0) && image.raster.pixel(1, 0) == Pixel{},
              "RLA RGB/matte and transparent white");
        check(image.max_object_id == 2 && image.has_z, "RLA auxiliary channel metadata");
        image = decode_rla(bytes, 1);
        check(image.raster.pixel(0, 0) == Pixel::rgba8(255, 0, 0, 127) && image.raster.pixel(1, 0) == Pixel{},
              "RLA matching Object ID uses coverage; others transparent white");
        image = decode_rla(bytes, 10000);
        check(image.z_depth == std::vector<float>{1.0f, 2.0f}, "RLA big-endian float channel planes");
        for (std::size_t n = 0; n < bytes.size(); ++n)
            rejects([&] { decode_rla(std::span(bytes).first(n)); }, "Truncated RLA accepted");
        bytes[740] = 0xff;
        rejects([&] { decode_rla(bytes); }, "RLA row offsets bounded");
        bytes = rla(false);
        bytes[746] = 0x7f;
        rejects([&] { decode_rla(bytes); }, "RLA run overflow rejected");
        bytes = rla(false);
        bytes[744] = 0x80;
        bytes[745] = 0;
        rejects([&] { decode_rla(bytes); }, "RLA negative channel length rejected");
        bytes = rla(false);
        bytes[22] = 0;
        bytes[23] = 0;
        bytes.resize(bytes.size() - 5);
        check(decode_rla(bytes).raster.pixel(0, 0).a == 65535, "RLA absent matte deterministically repaired to opaque");
        for (unsigned depth : {1u, 4u, 8u}) {
            Writer w(Endian::Little);
            w.u16(0x4d42);
            w.u32(66);
            w.u32(0);
            w.u32(62);
            w.u32(40);
            w.i32(3);
            w.i32(1);
            w.u16(1);
            w.u16(depth);
            w.u32(0);
            w.u32(4);
            w.u32(0);
            w.u32(0);
            w.u32(2);
            w.u32(0);
            w.raw(Bytes{0, 0, 255, 0, 255, 0, 0, 0});
            if (depth == 1)
                w.raw(Bytes{0x40, 0, 0, 0});
            else if (depth == 4)
                w.raw(Bytes{0x01, 0, 0, 0});
            else
                w.raw(Bytes{0, 1, 0, 0});
            const auto indexed = decode_bmp(w.data);
            check(indexed.pixel(0, 0) == Pixel::rgba8(255, 0, 0) && indexed.pixel(1, 0) == Pixel::rgba8(0, 0, 255) &&
                      indexed.pixel(2, 0) == Pixel::rgba8(255, 0, 0),
                  "BMP indexed MSB/nibble/byte packing and RGBQUAD palette");
            if (depth == 1) {
                w.data[46] = 3;
                rejects([&] { decode_bmp(w.data); }, "BMP impossible palette count rejected");
            }
        }
        Writer core(Endian::Little);
        core.u16(0x4d42);
        core.u32(30);
        core.u32(0);
        core.u32(26);
        core.u32(12);
        core.u16(1);
        core.u16(1);
        core.u16(1);
        core.u16(24);
        core.raw(Bytes{0x33, 0x22, 0x11, 0});
        check(decode_bmp(core.data).pixel(0, 0) == Pixel::rgba8(0x11, 0x22, 0x33), "OS/2 core BMP24 payload");
        std::array<Bytes, 2> passes{Bytes(96, 255), Bytes(96, 255)};
        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 4; ++col)
                for (int c = 0; c < 3; ++c)
                    passes[0][row * 24 + col * 3 + c] = 0;
        const auto sketch_bytes = skf(passes);
        const auto sketch = decode_skf_data(sketch_bytes);
        check(sketch.width == 2 && sketch.height == 1 && sketch.resolution == 1 && sketch.passes == passes,
              "SKF BE geometry and exact zlib pass data");
        Raster destination(2, 1);
        render_skf(sketch, destination);
        check(destination.pixel(0, 0) == Pixel::rgba8(1, 1, 1, 254) && destination.pixel(1, 0) == Pixel{},
              "SKF full black coverage is 254 and white blocks leave caller pixels unchanged");
        check(decode_skf(sketch_bytes).same_pixels(destination),
              "SKF ordinary import initializes transparent-white 32-bit scratch");
        Raster opaque(2, 1);
        opaque.set_pixel(0, 0, Pixel::rgba8(12, 34, 56));
        render_skf(sketch, opaque);
        check(opaque.pixel(0, 0) == Pixel::rgba8(12, 34, 56), "SKF explicitly honors caller destination alpha");
        auto colored = sketch;
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x) {
                const auto at = y * 24 + x * 3;
                colored.passes[0][at] = 255;
                colored.passes[0][at + 1] = colored.passes[0][at + 2] = 0;
                colored.passes[1][at] = colored.passes[1][at + 1] = 0;
                colored.passes[1][at + 2] = 255;
            }
        Raster ordered(2, 1);
        render_skf(colored, ordered);
        check(ordered.pixel(0, 0) == Pixel::rgba8(1, 1, 255, 255),
              "SKF renders second stored pass before first, with current destination alpha");
        colored.enabled[1] = 0;
        Raster disabled(2, 1);
        render_skf(colored, disabled);
        check(disabled.pixel(0, 0) == Pixel::rgba8(255, 1, 1, 254), "SKF disabled second pass is skipped");
        colored.passes[0].assign(96, 255);
        colored.passes[0][0] = colored.passes[0][1] = colored.passes[0][2] = 0;
        Raster coverage(2, 1);
        render_skf(colored, coverage);
        check(coverage.pixel(0, 0) == Pixel::rgba8(241, 241, 241, 14),
              "SKF one of sixteen samples uses legacy coverage quantization");
        auto older = decode_skf_data(skf(passes, 2));
        check(older.opacity == std::array<int, 2>{100, 100} && older.enabled == std::array<int, 2>{1, 1},
              "SKF version-gated opacity and enable defaults");
        for (std::size_t n = 0; n < sketch_bytes.size(); ++n)
            rejects([&] { decode_skf_data(std::span(sketch_bytes).first(n)); }, "Short SKF accepted");
        std::cout << checks << " legacy image checks passed.\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
