#include "retas/pict.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {

int checks{};

void check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}

template <class Action>
void rejects(Action action, const char* message) {
    bool failed = false;
    try {
        action();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}

template <class Action>
void rejects_with(Action action, const std::string& fragment, const char* message) {
    bool matched = false;
    try {
        action();
    } catch (const std::exception& error) {
        matched = std::string(error.what()).contains(fragment);
    }
    check(matched, message);
}

void rect(retas::Writer& writer, int top, int left, int bottom, int right) {
    writer.u16(static_cast<std::uint16_t>(top));
    writer.u16(static_cast<std::uint16_t>(left));
    writer.u16(static_cast<std::uint16_t>(bottom));
    writer.u16(static_cast<std::uint16_t>(right));
}

retas::Writer picture(int width, int height, bool file_header) {
    retas::Writer writer;
    if (file_header) writer.data.resize(512, 0);
    writer.u16(0);
    rect(writer, 0, 0, height, width);
    writer.u16(0x0011);
    writer.u16(0x02ff);
    writer.u16(0x0c00);
    writer.u16(0xfffe);
    writer.u16(0);
    writer.u32(0x00480000);
    writer.u32(0x00480000);
    rect(writer, 0, 0, height, width);
    writer.u32(0);
    return writer;
}

retas::Bytes finish(retas::Writer writer, bool file_header) {
    const std::size_t payload = file_header ? 512 : 0;
    if ((writer.data.size() - payload) & 1U) writer.u8(0);
    writer.u16(0x00ff);
    const auto size = writer.data.size() - payload;
    if (size <= 65535) {
        writer.data[payload] = static_cast<std::uint8_t>(size >> 8U);
        writer.data[payload + 1] = static_cast<std::uint8_t>(size);
    }
    return std::move(writer.data);
}

void direct_header(retas::Writer& writer, int width, int height, unsigned row_bytes,
                   unsigned depth, unsigned packing, unsigned components,
                   unsigned opcode = 0x009a) {
    writer.u16(static_cast<std::uint16_t>(opcode));
    writer.u32(0x000000ff);
    writer.u16(static_cast<std::uint16_t>(0x8000U | row_bytes));
    rect(writer, 0, 0, height, width);
    writer.u16(0);
    writer.u16(static_cast<std::uint16_t>(packing));
    writer.u32(0);
    writer.u32(0x00480000);
    writer.u32(0x00480000);
    writer.u16(16);
    writer.u16(static_cast<std::uint16_t>(depth));
    writer.u16(static_cast<std::uint16_t>(components));
    writer.u16(static_cast<std::uint16_t>(depth == 16 ? 5 : 8));
    writer.u32(0);
    writer.u32(0);
    writer.u32(0);
    rect(writer, 0, 0, height, width);
    rect(writer, 0, 0, height, width);
    writer.u16(0);
}

retas::Bytes direct_picture(int width, int height, unsigned row_bytes, unsigned depth,
                            unsigned packing, unsigned components,
                            std::span<const std::uint8_t> pixels, bool file_header = false) {
    auto writer = picture(width, height, file_header);
    direct_header(writer, width, height, row_bytes, depth, packing, components);
    writer.raw(pixels);
    return finish(std::move(writer), file_header);
}

retas::Bytes indexed_picture(unsigned flags = 0) {
    auto writer = picture(4, 1, false);
    writer.u16(0x0098);
    writer.u16(0x8008);
    rect(writer, 0, 0, 1, 4);
    writer.u16(0);
    writer.u16(0);
    writer.u32(0);
    writer.u32(0x00480000);
    writer.u32(0x00480000);
    writer.u16(0);
    writer.u16(2);
    writer.u16(1);
    writer.u16(2);
    writer.u32(0);
    writer.u32(0);
    writer.u32(0);
    writer.u32(0);
    writer.u16(static_cast<std::uint16_t>(flags));
    writer.u16(3);
    const auto color = [&](unsigned index, unsigned red, unsigned green, unsigned blue) {
        writer.u16(static_cast<std::uint16_t>(index));
        writer.u16(static_cast<std::uint16_t>(red * 257U));
        writer.u16(static_cast<std::uint16_t>(green * 257U));
        writer.u16(static_cast<std::uint16_t>(blue * 257U));
    };
    color(2, 0, 0, 255);
    color(0, 255, 0, 0);
    color(3, 255, 255, 255);
    color(1, 0, 255, 0);
    rect(writer, 0, 0, 1, 4);
    rect(writer, 0, 0, 1, 4);
    writer.u16(0);
    writer.u8(9);
    writer.u8(7);
    writer.raw(retas::Bytes{0x1b, 0, 0, 0, 0, 0, 0, 0});
    return finish(std::move(writer), false);
}

retas::Bytes bitmap_picture() {
    auto writer = picture(8, 1, false);
    writer.u16(0x0090);
    writer.u16(1);
    rect(writer, 0, 0, 1, 8);
    rect(writer, 0, 0, 1, 8);
    rect(writer, 0, 0, 1, 8);
    writer.u16(0);
    writer.u8(0xaa);
    return finish(std::move(writer), false);
}

retas::Bytes clipped_picture() {
    auto writer = picture(4, 2, false);
    writer.u16(0x0001);
    writer.u16(40);
    rect(writer, 0, 0, 2, 4);
    for (auto value : {0, 1, 3, 0x7fff,
                       1, 0, 1, 3, 4, 0x7fff,
                       2, 0, 4, 0x7fff, 0x7fff}) {
        writer.u16(static_cast<std::uint16_t>(value));
    }
    direct_header(writer, 4, 2, 16, 32, 1, 4);
    for (int i = 0; i < 8; ++i) writer.raw(retas::Bytes{0xff, 0xff, 0, 0});
    return finish(std::move(writer), false);
}

retas::Bytes empty_region_picture(bool mask, bool inverted = false) {
    auto writer = picture(2, 1, false);
    if (!mask) {
        writer.u16(0x0001);
        writer.u16(10);
        rect(writer, 0, 0, inverted ? -1 : 0, 0);
    }
    direct_header(writer, 2, 1, 8, 32, 1, 4, mask ? 0x009b : 0x009a);
    if (mask) {
        writer.u16(10);
        rect(writer, 0, 0, inverted ? -1 : 0, 0);
    }
    writer.raw(retas::Bytes{0xff, 0xff, 0, 0, 0xff, 0xff, 0, 0});
    return finish(std::move(writer), false);
}

retas::Bytes reserved_then_raster(unsigned opcode, const retas::Bytes& operands) {
    auto writer = picture(1, 1, false);
    writer.u16(static_cast<std::uint16_t>(opcode));
    writer.raw(operands);
    if (writer.data.size() & 1U) writer.u8(0);
    direct_header(writer, 1, 1, 4, 32, 1, 4);
    writer.raw(retas::Bytes{0xff, 0x12, 0x34, 0x56});
    return finish(std::move(writer), false);
}

retas::Bytes high_dpi_picture() {
    retas::Writer writer;
    writer.u16(0);
    rect(writer, 0, 0, 1, 1); // 72-dpi presentation frame
    writer.u16(0x0011);
    writer.u16(0x02ff);
    writer.u16(0x0c00);
    writer.u16(0xfffe);
    writer.u16(0);
    writer.u32(0x00900000);
    writer.u32(0x00900000);
    rect(writer, 10, 20, 12, 22); // native 2x2 bounds at 144 dpi
    writer.u32(0);
    writer.u16(0x0001);
    writer.u16(10);
    rect(writer, 10, 20, 12, 22);
    writer.u16(0x009a);
    writer.u32(0xff);
    writer.u16(0x8008);
    rect(writer, 10, 20, 12, 22);
    writer.u16(0);
    writer.u16(1);
    writer.u32(0);
    writer.u32(0x00900000);
    writer.u32(0x00900000);
    writer.u16(16);
    writer.u16(32);
    writer.u16(4);
    writer.u16(8);
    writer.u32(0);
    writer.u32(0);
    writer.u32(0);
    rect(writer, 10, 20, 12, 22);
    rect(writer, 10, 20, 12, 22);
    writer.u16(0);
    writer.raw(retas::Bytes{
        0x10, 0xff, 0x00, 0x00, 0x20, 0x00, 0xff, 0x00,
        0x30, 0x00, 0x00, 0xff, 0x40, 0xff, 0xff, 0xff,
    });
    return finish(std::move(writer), false);
}

retas::Bytes quicktime_wrapper(const retas::Bytes& chunk, int width, int height,
                               std::uint32_t codec = 0x726c6520U,
                               bool fallback = false, unsigned depth = 32) {
    retas::Writer payload;
    payload.u16(0);
    for (auto value : {0x00010000U, 0U, 0U, 0U, 0x00010000U, 0U,
                       0U, 0U, 0x40000000U}) payload.u32(value);
    payload.u32(0);
    rect(payload, 0, 0, 0, 0);
    payload.u16(0);
    rect(payload, 0, 0, height, width);
    payload.u32(0x00000400);
    payload.u32(0);
    payload.u32(86);
    payload.u32(codec);
    payload.u32(0);
    payload.u16(0);
    payload.u16(0);
    payload.u16(0);
    payload.u16(0);
    payload.u32(0x6170706c);
    payload.u32(0);
    payload.u32(0x00000400);
    payload.u16(static_cast<std::uint16_t>(width));
    payload.u16(static_cast<std::uint16_t>(height));
    payload.u32(0x00480000);
    payload.u32(0x00480000);
    payload.u32(static_cast<std::uint32_t>(chunk.size()));
    payload.u16(1);
    payload.data.resize(payload.data.size() + 32, 0);
    payload.u16(static_cast<std::uint16_t>(depth));
    payload.u16(0xffff);
    payload.raw(chunk);

    auto writer = picture(width, height, true);
    writer.u16(0x8200);
    writer.u32(static_cast<std::uint32_t>(payload.data.size()));
    writer.raw(payload.data);
    if (fallback) {
        if ((writer.data.size() - 512U) & 1U) writer.u8(0);
        writer.raw(retas::Bytes{0x00, 0x07, 0x00, 0xae, 0x00, 0x7c});
        writer.data.resize(writer.data.size() + 124U, 0xa5);
    }
    return finish(std::move(writer), true);
}

retas::Bytes quicktime_animation(std::uint32_t codec = 0x726c6520U) {
    retas::Writer chunk;
    chunk.u32(0);
    chunk.u16(0);
    chunk.u8(1);
    chunk.u8(2);
    chunk.raw(retas::Bytes{0x40, 0x11, 0x22, 0x33,
                           0x80, 0xaa, 0xbb, 0xcc});
    chunk.u8(0xff);
    chunk.u8(0);
    const auto chunk_size = chunk.data.size();
    chunk.data[0] = static_cast<std::uint8_t>(chunk_size >> 24U);
    chunk.data[1] = static_cast<std::uint8_t>(chunk_size >> 16U);
    chunk.data[2] = static_cast<std::uint8_t>(chunk_size >> 8U);
    chunk.data[3] = static_cast<std::uint8_t>(chunk_size);
    return quicktime_wrapper(chunk.data, 2, 1, codec, true);
}

retas::Raster sample() {
    retas::Raster image(2, 2, 32, 144.75);
    image.set_pixel(0, 0, retas::Pixel::rgba8(0x11, 0x22, 0x33, 0x44));
    image.set_pixel(1, 0, retas::Pixel::rgba8(0xaa, 0xbb, 0xcc, 0x80));
    image.set_pixel(0, 1, retas::Pixel::rgba8(0, 0xff, 0, 0xff));
    image.set_pixel(1, 1, retas::Pixel::rgba8(0xff, 0, 0xff, 0));
    return image;
}

} // namespace

int main(int argc, char** argv) {
    using namespace retas;
    try {
        if (argc == 2 && std::string(argv[1]) == "--emit") {
            const auto bytes = encode_pict(sample());
            std::cout.write(reinterpret_cast<const char*>(bytes.data()),
                            static_cast<std::streamsize>(bytes.size()));
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--decode-stdin") {
            const Bytes bytes(std::istreambuf_iterator<char>(std::cin), {});
            const auto image = decode_pict(bytes);
            std::cout << image.width << ' ' << image.height;
            for (int y = 0; y < image.height; ++y) for (int x = 0; x < image.width; ++x) {
                const auto pixel = image.pixel(x, y);
                std::cout << ' ' << std::hex << unsigned(pixel.r >> 8U)
                          << unsigned(pixel.g >> 8U) << unsigned(pixel.b >> 8U)
                          << unsigned(pixel.a >> 8U);
            }
            std::cout << '\n';
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--wrap-qtrle-stdin") {
            const Bytes chunk(std::istreambuf_iterator<char>(std::cin), {});
            const auto bytes = quicktime_wrapper(chunk, 2, 2);
            std::cout.write(reinterpret_cast<const char*>(bytes.data()),
                            static_cast<std::streamsize>(bytes.size()));
            return 0;
        }

        const auto raw32 = direct_picture(
            1, 1, 4, 32, 1, 4, Bytes{0x44, 0x11, 0x22, 0x33});
        auto image = decode_pict(raw32);
        check(image.pixel(0, 0) == Pixel::rgba8(0x11, 0x22, 0x33, 0x44),
              "independent raw ARGB DirectBits vector");
        auto byte_swapped_base = raw32;
        byte_swapped_base[42] = 0xff;
        byte_swapped_base[43] = byte_swapped_base[44] = byte_swapped_base[45] = 0;
        check(decode_pict(byte_swapped_base).pixel(0, 0) ==
                  Pixel::rgba8(0x11, 0x22, 0x33, 0x44),
              "classic little-endian PICT baseAddr placeholder is accepted");
        auto canonical_v2_header = raw32;
        std::fill(canonical_v2_header.begin() + 16, canonical_v2_header.begin() + 40, 0);
        std::fill(canonical_v2_header.begin() + 16, canonical_v2_header.begin() + 20, 0xff);
        canonical_v2_header[29] = 1;
        canonical_v2_header[33] = 1;
        check(decode_pict(canonical_v2_header).pixel(0, 0) ==
                  Pixel::rgba8(0x11, 0x22, 0x33, 0x44),
              "canonical nonextended version-2 HeaderOp is accepted");
        auto sized_v2_header = raw32;
        std::fill(sized_v2_header.begin() + 16, sized_v2_header.begin() + 40, 0);
        sized_v2_header[18] = sized_v2_header[0];
        sized_v2_header[19] = sized_v2_header[1];
        sized_v2_header[29] = 1;
        sized_v2_header[33] = 1;
        check(decode_pict(sized_v2_header).pixel(0, 0) ==
                  Pixel::rgba8(0x11, 0x22, 0x33, 0x44),
              "version-2 HeaderOp accepts the widespread full-size field form");
        auto unknown_v2_header = raw32;
        unknown_v2_header[16] = 0xff;
        unknown_v2_header[17] = 0xfe;
        unknown_v2_header[18] = 0x44;
        unknown_v2_header[19] = 0x55;
        rejects_with([&] { decode_pict(unknown_v2_header); }, "header kind",
                     "unknown PICT version-2 HeaderOp kind accepted");
        image = decode_pict(high_dpi_picture());
        check(image.width == 2 && image.height == 2 && image.resolution == 144.0 &&
                  image.pixel(0, 0) == Pixel::rgba8(255, 0, 0, 0x10) &&
                  image.pixel(1, 0) == Pixel::rgba8(0, 255, 0, 0x20) &&
                  image.pixel(0, 1) == Pixel::rgba8(0, 0, 255, 0x30) &&
                  image.pixel(1, 1) == Pixel::rgba8(255, 255, 255, 0x40),
              "extended HeaderOp native bounds control high-DPI raster dimensions");

        const auto packed24 = direct_picture(
            2, 1, 8, 32, 2, 3, Bytes{0x10, 0x20, 0x30, 0xa0, 0xb0, 0xc0});
        image = decode_pict(packed24);
        check(image.pixel(0, 0) == Pixel::rgba8(0x10, 0x20, 0x30) &&
                  image.pixel(1, 0) == Pixel::rgba8(0xa0, 0xb0, 0xc0),
              "independent drop-pad RGB DirectBits vector");
        rejects([&] {
            decode_pict(direct_picture(2, 1, 8, 32, 2, 4,
                                       Bytes{0x10, 0x20, 0x30, 0xa0, 0xb0, 0xc0}));
        }, "drop-pad PICT packing accepted a declared fourth component");

        const Bytes planar{13, 11, 0x40, 0x80, 0xff, 0x11, 0x11, 0x11,
                           0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
        image = decode_pict(direct_picture(3, 1, 12, 32, 4, 4, planar));
        check(image.pixel(0, 0) == Pixel::rgba8(0x11, 0x22, 0x55, 0x40) &&
                  image.pixel(2, 0) == Pixel::rgba8(0x11, 0x44, 0x77),
              "independent component PackBits ARGB DirectBits vector");
        auto planar_with_nop = planar;
        ++planar_with_nop.front();
        planar_with_nop.push_back(0x80);
        check(decode_pict(direct_picture(3, 1, 12, 32, 4, 4, planar_with_nop))
                      .pixel(0, 0) == Pixel::rgba8(0x11, 0x22, 0x55, 0x40),
              "PackBits permits a trailing no-op inside the declared row");
        planar_with_nop.back() = 0;
        rejects([&] {
            decode_pict(direct_picture(3, 1, 12, 32, 4, 4, planar_with_nop));
        }, "PackBits accepts a trailing non-no-op inside the declared row");

        const Bytes words{9, 3, 0x7c, 0x00, 0x03, 0xe0,
                          0x00, 0x1f, 0x7f, 0xff};
        image = decode_pict(direct_picture(4, 1, 8, 16, 3, 3, words));
        check(image.pixel(0, 0) == Pixel::rgba8(255, 0, 0) &&
                  image.pixel(1, 0) == Pixel::rgba8(0, 255, 0) &&
                  image.pixel(2, 0) == Pixel::rgba8(0, 0, 255) &&
                  image.pixel(3, 0) == Pixel::rgba8(255, 255, 255),
              "independent word-PackBits RGB555 DirectBits vector");

        image = decode_pict(indexed_picture());
        check(image.pixel(0, 0) == Pixel::rgba8(255, 0, 0) &&
                  image.pixel(1, 0) == Pixel::rgba8(0, 255, 0) &&
                  image.pixel(2, 0) == Pixel::rgba8(0, 0, 255) &&
                  image.pixel(3, 0) == Pixel::rgba8(255, 255, 255),
              "indexed PixMap resolves ColorSpec values rather than entry order");
        image = decode_pict(indexed_picture(0x8000));
        check(image.pixel(0, 0) == Pixel::rgba8(0, 0, 255) &&
                  image.pixel(1, 0) == Pixel::rgba8(255, 0, 0) &&
                  image.pixel(2, 0) == Pixel::rgba8(255, 255, 255) &&
                  image.pixel(3, 0) == Pixel::rgba8(0, 255, 0),
              "device ColorTable flag resolves colors by entry order");

        image = decode_pict(bitmap_picture());
        for (int x = 0; x < 8; ++x) {
            check(image.pixel(x, 0) ==
                      (x % 2 == 0 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 255, 255)),
                  "one-bit BitsRect uses MSB-first QuickDraw foreground/background");
        }

        image = decode_pict(clipped_picture());
        check(image.pixel(0, 0) == Pixel{} &&
                  image.pixel(1, 0) == Pixel::rgba8(255, 0, 0) &&
                  image.pixel(2, 0) == Pixel::rgba8(255, 0, 0) &&
                  image.pixel(3, 0) == Pixel{} &&
                  image.pixel(0, 1) == Pixel::rgba8(255, 0, 0) &&
                  image.pixel(3, 1) == Pixel::rgba8(255, 0, 0),
              "complex QuickDraw clip region uses XOR endpoint bands");
        image = decode_pict(empty_region_picture(false));
        check(image.pixel(0, 0) == Pixel{} && image.pixel(1, 0) == Pixel{},
              "empty QuickDraw clipping region draws no pixels");
        image = decode_pict(empty_region_picture(true));
        check(image.pixel(0, 0) == Pixel{} && image.pixel(1, 0) == Pixel{},
              "empty QuickDraw bitmap mask draws no pixels");
        rejects([&] { decode_pict(empty_region_picture(false, true)); },
                "inverted QuickDraw region bounds accepted");

        const std::array<std::pair<unsigned, Bytes>, 8> reserved_vectors{{
            {0x0024, Bytes{0, 3, 1, 2, 3}},
            {0x00a2, Bytes{0, 3, 1, 2, 3}},
            {0x00b0, Bytes{}},
            {0x00d0, Bytes{0, 0, 0, 3, 1, 2, 3}},
            {0x0100, Bytes{1, 2}},
            {0x8000, Bytes{}},
            {0x8100, Bytes{0, 0, 0, 3, 1, 2, 3}},
            {0xffff, Bytes{0, 0, 0, 3, 1, 2, 3}},
        }};
        for (const auto& [opcode, operands] : reserved_vectors) {
            check(decode_pict(reserved_then_raster(opcode, operands)).pixel(0, 0) ==
                      Pixel::rgba8(0x12, 0x34, 0x56),
                  "bounded reserved PICT opcode is skipped");
        }
        const auto check_fixed_reserved_range = [&](unsigned first, unsigned last,
                                                    std::size_t size) {
            for (unsigned opcode = first; opcode <= last; ++opcode) {
                check(decode_pict(reserved_then_raster(opcode, Bytes(size, 0xa5)))
                              .pixel(0, 0) == Pixel::rgba8(0x12, 0x34, 0x56),
                      "fixed-size reserved PICT opcode is skipped");
            }
        };
        check_fixed_reserved_range(0x0035, 0x0037, 8);
        check_fixed_reserved_range(0x003d, 0x003f, 0);
        check_fixed_reserved_range(0x0045, 0x0047, 8);
        check_fixed_reserved_range(0x004d, 0x004f, 0);
        check_fixed_reserved_range(0x0055, 0x0057, 8);
        check_fixed_reserved_range(0x005d, 0x005f, 0);
        check_fixed_reserved_range(0x0065, 0x0067, 12);
        check_fixed_reserved_range(0x006d, 0x006f, 4);
        check_fixed_reserved_range(0x007d, 0x007f, 0);
        check_fixed_reserved_range(0x008d, 0x008f, 0);

        Writer shape;
        shape.u16(10);
        rect(shape, 0, 0, 1, 1);
        for (unsigned opcode = 0x0075; opcode <= 0x0077; ++opcode) {
            check(decode_pict(reserved_then_raster(opcode, shape.data)).pixel(0, 0) ==
                      Pixel::rgba8(0x12, 0x34, 0x56),
                  "polygon-sized reserved PICT opcode is skipped");
        }
        for (unsigned opcode = 0x0085; opcode <= 0x0087; ++opcode) {
            check(decode_pict(reserved_then_raster(opcode, shape.data)).pixel(0, 0) ==
                      Pixel::rgba8(0x12, 0x34, 0x56),
                  "region-sized reserved PICT opcode is skipped");
        }
        rejects([&] {
            decode_pict(reserved_then_raster(0x0024, Bytes{0xff, 0xff}));
        }, "oversized word-length reserved PICT opcode accepted");
        rejects([&] {
            decode_pict(reserved_then_raster(0x8100, Bytes{0xff, 0xff, 0xff, 0xff}));
        }, "oversized long-length reserved PICT opcode accepted");
        rejects([&] {
            decode_pict(reserved_then_raster(0x0075, Bytes{0, 9, 0, 0, 0, 0, 0, 1, 0}));
        }, "malformed reserved PICT polygon accepted");
        rejects([&] {
            decode_pict(reserved_then_raster(0x0085, Bytes{0, 8, 0, 0, 0, 0, 0, 0}));
        }, "malformed reserved PICT region accepted");

        const auto original_style = quicktime_animation();
        image = decode_pict(original_style);
        check(image.pixel(0, 0) == Pixel::rgba8(0x11, 0x22, 0x33, 0x40) &&
                  image.pixel(1, 0) == Pixel::rgba8(0xaa, 0xbb, 0xcc, 0x80),
              "original-style QuickTime Animation ARGB keyframe vector");

        const Bytes qtrle24_repeat{
            0x40, 0, 0, 20, 0, 8,
            0, 0, 0, 0, 0, 1, 0, 0,
            1, 0xfd, 0x12, 0x34, 0x56, 0xff,
        };
        image = decode_pict(quicktime_wrapper(qtrle24_repeat, 3, 1,
                                              0x726c6520U, false, 24));
        check(image.pixel(0, 0) == Pixel::rgba8(0x12, 0x34, 0x56) &&
                  image.pixel(1, 0) == Pixel::rgba8(0x12, 0x34, 0x56) &&
                  image.pixel(2, 0) == Pixel::rgba8(0x12, 0x34, 0x56),
              "independent 24-bit QuickTime Animation repeat-packet vector");

        const Bytes qtrle16_literal{
            0, 0, 0, 15, 0, 0, 1, 3,
            0x7c, 0, 0x03, 0xe0, 0, 0x1f, 0xff,
        };
        image = decode_pict(quicktime_wrapper(qtrle16_literal, 3, 1,
                                              0x726c6520U, false, 16));
        check(image.pixel(0, 0) == Pixel::rgba8(255, 0, 0) &&
                  image.pixel(1, 0) == Pixel::rgba8(0, 255, 0) &&
                  image.pixel(2, 0) == Pixel::rgba8(0, 0, 255),
              "independent RGB555 QuickTime Animation literal-packet vector");
        for (std::size_t length = 0; length < original_style.size(); ++length) {
            rejects([&] { decode_pict(std::span(original_style).first(length)); },
                    "truncated PICT QuickTime payload accepted");
        }
        auto oversized_fallback = original_style;
        const Bytes sentinel{0x00, 0x07, 0x00, 0xae, 0x00, 0x7c};
        const auto sentinel_at = std::search(oversized_fallback.begin(),
                                             oversized_fallback.end(),
                                             sentinel.begin(), sentinel.end());
        check(sentinel_at != oversized_fallback.end(),
              "fixed QuickTime fallback sentinel is present");
        *(sentinel_at + 5) = 0x7d;
        rejects([&] { decode_pict(oversized_fallback); },
                "QuickTime fallback byte-count overrun accepted");
        rejects_with([&] { decode_pict(quicktime_animation(0x6a706567)); },
                     "compression codec", "unsupported QuickTime codec is explicit");

        auto source = sample();
        const auto encoded = encode_pict(source);
        check(encoded.size() > 512 &&
                  std::all_of(encoded.begin(), encoded.begin() + 512,
                              [](auto byte) { return byte == 0; }),
              "encoder writes historical 512-byte zero header");
        check(encoded[522] == 0x00 && encoded[523] == 0x11 &&
                  encoded[524] == 0x02 && encoded[525] == 0xff &&
                  encoded[526] == 0x0c && encoded[527] == 0x00,
              "encoder writes extended PICT version-2 stanza in big endian");
        image = decode_pict(encoded);
        check(source.same_pixels(image), "PICT component-PackBits alpha roundtrip");
        check(image.resolution == 144.0, "legacy writer truncates resolution to whole dpi");
        check(encoded == encode_pict(source), "PICT encoding is deterministic");

        Raster one(1, 1);
        one.set_pixel(0, 0, Pixel::rgba8(1, 2, 3, 4));
        check(decode_pict(encode_pict(one)).same_pixels(one),
              "sub-eight-byte DirectBits rows remain unpacked");

        for (std::size_t length = 0; length < raw32.size(); ++length) {
            rejects([&] { decode_pict(std::span(raw32).first(length)); },
                    "truncated PICT accepted");
        }
        auto malformed = raw32;
        malformed[108] = 0x7f;
        rejects([&] { decode_pict(malformed); }, "unsupported PICT opcode accepted");
        malformed = planar;
        malformed[1] = 0xff;
        rejects([&] {
            decode_pict(direct_picture(3, 1, 12, 32, 4, 4, malformed));
        }, "PackBits row overflow accepted");

        auto boundary = one;
        boundary.width = 4095;
        check(!encode_pict(boundary).empty(), "4095-pixel PICT export boundary");
        boundary.width = 4096;
        rejects([&] { encode_pict(boundary); }, "4096-pixel PICT export accepted");

        std::cout << checks << " PICT contract checks passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
