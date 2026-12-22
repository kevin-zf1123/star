#include "retas/png.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <zlib.h>

namespace {
int checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
template <class F> void rejects(F action, const char* text) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, text);
}
using retas::Bytes;
std::uint32_t be32(std::span<const std::uint8_t> bytes) {
    check(bytes.size() >= 4, "test parser integer bounds");
    return std::uint32_t(bytes[0]) << 24 | std::uint32_t(bytes[1]) << 16 | std::uint32_t(bytes[2]) << 8 | bytes[3];
}
// Independent bitwise CRC oracle rather than the encoder's zlib CRC helper.
std::uint32_t crc(std::span<const std::uint8_t> data) {
    std::uint32_t result = 0xffffffff;
    for (auto byte : data) {
        result ^= byte;
        for (int bit = 0; bit < 8; ++bit)
            result = (result >> 1) ^ ((result & 1) ? 0xedb88320u : 0u);
    }
    return ~result;
}
struct Parsed {
    Bytes header, physical, text, compressed, rows;
    std::vector<std::string> order;
};
Parsed parse(const Bytes& bytes) {
    check(bytes.size() >= 8 && Bytes(bytes.begin(), bytes.begin() + 8) == Bytes{137, 80, 78, 71, 13, 10, 26, 10},
          "PNG signature");
    Parsed parsed;
    std::size_t offset = 8;
    while (offset < bytes.size()) {
        check(bytes.size() - offset >= 12, "chunk framing");
        const auto length = be32(std::span(bytes).subspan(offset, 4));
        check(length <= bytes.size() - offset - 12, "chunk payload bounds");
        const std::string type(bytes.begin() + offset + 4, bytes.begin() + offset + 8);
        parsed.order.push_back(type);
        check(crc(std::span(bytes).subspan(offset + 4, length + 4)) ==
                  be32(std::span(bytes).subspan(offset + length + 8, 4)),
              "chunk CRC");
        Bytes data(bytes.begin() + offset + 8, bytes.begin() + offset + length + 8);
        if (type == "IHDR")
            parsed.header = data;
        else if (type == "pHYs")
            parsed.physical = data;
        else if (type == "tEXt")
            parsed.text = data;
        else if (type == "IDAT")
            parsed.compressed.insert(parsed.compressed.end(), data.begin(), data.end());
        else
            check(type == "IEND" && length == 0, "only expected chunks emitted");
        offset += length + 12;
    }
    check(parsed.order == std::vector<std::string>{"IHDR", "tEXt", "pHYs", "IDAT", "IEND"},
          "PNG chunk order and no profile/gamma metadata");
    check(parsed.header.size() == 13, "IHDR size");
    const auto width = be32(parsed.header), height = be32(std::span(parsed.header).subspan(4));
    const unsigned channels = parsed.header[9] == 0 ? 1 : (parsed.header[9] == 2 ? 3 : 4);
    const auto stride = std::size_t(width) * channels * parsed.header[8] / 8;
    parsed.rows.resize((stride + 1) * height);
    uLongf size = parsed.rows.size();
    uLong consumed = parsed.compressed.size();
    check(uncompress2(parsed.rows.data(), &size, parsed.compressed.data(), &consumed) == Z_OK &&
              size == parsed.rows.size() && consumed == parsed.compressed.size(),
          "complete IDAT independently inflates");
    return parsed;
}
Bytes default_compress(const Bytes& rows, int strategy) {
    z_stream stream{};
    check(deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15, 8, strategy) == Z_OK,
          "independent default-level zlib initialization");
    Bytes result;
    // Feed small pieces through a streaming oracle, unlike the encoder's
    // complete-buffer compression call.
    std::array<std::uint8_t, 32> output{};
    std::size_t offset = 0;
    int status = Z_OK;
    while (status != Z_STREAM_END) {
        if (!stream.avail_in && offset < rows.size()) {
            const auto count = std::min<std::size_t>(7, rows.size() - offset);
            stream.next_in = const_cast<Bytef*>(rows.data() + offset);
            stream.avail_in = static_cast<uInt>(count);
            offset += count;
        }
        stream.next_out = output.data();
        stream.avail_out = output.size();
        status = deflate(&stream, offset == rows.size() ? Z_FINISH : Z_NO_FLUSH);
        check(status == Z_OK || status == Z_STREAM_END, "independent streaming zlib compression");
        result.insert(result.end(), output.begin(), output.end() - stream.avail_out);
    }
    check(deflateEnd(&stream) == Z_OK, "independent compressor cleanup");
    return result;
}
Bytes reconstruct(const Parsed& png) {
    const auto width = be32(png.header), height = be32(std::span(png.header).subspan(4));
    const unsigned channels = png.header[9] == 0 ? 1 : (png.header[9] == 2 ? 3 : 4);
    const auto bpp = channels * png.header[8] / 8;
    const auto stride = std::size_t(width) * bpp;
    Bytes pixels(stride * height);
    for (unsigned y = 0; y < height; ++y)
        for (std::size_t x = 0; x < stride; ++x) {
            const auto index = std::size_t(y) * stride + x;
            const int left = x >= bpp ? pixels[index - bpp] : 0;
            const int above = y ? pixels[index - stride] : 0;
            const int corner = y && x >= bpp ? pixels[index - stride - bpp] : 0;
            int prediction = 0;
            switch (png.rows[std::size_t(y) * (stride + 1)]) {
            case 0:
                break;
            case 1:
                prediction = left;
                break;
            case 2:
                prediction = above;
                break;
            case 3:
                prediction = (left + above) / 2;
                break;
            case 4: {
                // Min over ordered candidates expresses the tie order independently.
                const int estimate = left + above - corner;
                const std::array candidates{left, above, corner};
                prediction = *std::min_element(candidates.begin(), candidates.end(), [&](int a, int b) {
                    return std::abs(estimate - a) < std::abs(estimate - b);
                });
                break;
            }
            default:
                throw std::runtime_error("Unexpected row filter");
            }
            pixels[index] = std::uint8_t(png.rows[std::size_t(y) * (stride + 1) + 1 + x] + prediction);
        }
    return pixels;
}
}  // namespace

int main() {
    using namespace retas;
    try {
        Raster image(2, 2, 32, 144.0);
        image.set_pixel(0, 0, Pixel::rgba8(10, 10, 0, 100));
        image.set_pixel(1, 0, Pixel::rgba8(0, 30, 100, 0));
        image.set_pixel(0, 1, Pixel::rgba8(30, 0, 0, 255));
        image.set_pixel(1, 1, Pixel::rgba8(40, 40, 50, 127));
        const auto original = encode_offscreen(image);
        const std::array filters{PngFilter::None, PngFilter::Sub, PngFilter::Up, PngFilter::Average, PngFilter::Paeth};
        const std::array<Bytes, 5> residuals{
            {{0, 10, 10, 0, 100, 0, 30, 100, 0, 0, 30, 0, 0, 255, 40, 40, 50, 127},
             {1, 10, 10, 0, 100, 246, 20, 100, 156, 1, 30, 0, 0, 255, 10, 40, 50, 128},
             {2, 10, 10, 0, 100, 0, 30, 100, 0, 2, 20, 246, 0, 155, 40, 10, 206, 127},
             {3, 10, 10, 0, 100, 251, 25, 100, 206, 3, 25, 251, 0, 205, 25, 25, 0, 0},
             {4, 10, 10, 0, 100, 246, 20, 100, 156, 4, 20, 246, 0, 155, 10, 10, 206, 27}}};
        const Bytes rgba{10, 10, 0, 100, 0, 30, 100, 0, 30, 0, 0, 255, 40, 40, 50, 127};
        for (unsigned index = 0; index < filters.size(); ++index) {
            auto png = parse(encode_png(image, {filters[index], false}));
            check(png.rows == residuals[index],
                  "literal selected-filter residual vector including Paeth ties and Average overflow");
            check(reconstruct(png) == rgba,
                  "independent filter reconstruction preserves straight alpha and invisible RGB");
            check(png.compressed == default_compress(residuals[index], Z_FILTERED),
                  "all RGBA filters retain native default-level filtered zlib strategy");
            check(png.header == Bytes{0, 0, 0, 2, 0, 0, 0, 2, 8, 6, 0, 0, 0}, "RGBA8 IHDR fields");
            check(png.text == Bytes{'S', 'o', 'f', 't', 'w', 'a', 'r', 'e', 0, 'R', 'E', 'T', 'A', 'S'},
                  "Software text metadata");
            check(png.physical == Bytes{0, 0, 0x16, 0x25, 0, 0, 0x16, 0x25, 1},
                  "pHYs truncates 144 DPI to 5669 pixels/meter");
        }
        check(parse(encode_png(image)).rows == residuals[0], "default filter is raw8 None");
        check(encode_offscreen(image) == original, "encoding preserves source backing");
        Raster tile_edge(259, 2);
        tile_edge.set_pixel(255, 0, Pixel::rgba8(1, 2, 3, 4));
        tile_edge.set_pixel(256, 0, Pixel::rgba8(5, 7, 9, 11));
        const auto edge_png = parse(encode_png(tile_edge, {PngFilter::Sub, false}));
        const auto edge_pixels = reconstruct(edge_png);
        check(Bytes(edge_pixels.begin() + 255 * 4, edge_pixels.begin() + 257 * 4) == Bytes{1, 2, 3, 4, 5, 7, 9, 11},
              "source addressing crosses tile edge");
        check(Bytes(edge_png.rows.begin() + 1 + 256 * 4, edge_png.rows.begin() + 1 + 257 * 4) == Bytes{4, 5, 6, 7},
              "Sub predictor crosses tile edge without resetting");
        check(edge_pixels[259 * 4] == 255 && edge_pixels[259 * 4 + 3] == 0,
              "sparse missing pixels retain transparent white backing across row boundary");

        Raster wide(2, 2, 64);
        wide.set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 0xdef0});
        wide.set_pixel(1, 0, {0xff01, 0x0001, 0xabcd, 0x0000});
        wide.set_pixel(0, 1, {0x7788, 0x9900, 0x2233, 0x4455});
        wide.set_pixel(1, 1, {0x1234, 0x5678, 0x9abc, 0xffff});
        const Bytes rgba16{0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0, 0xff, 0x01, 0,
                           1,    0xab, 0xcd, 0,    0,    0x77, 0x88, 0x99, 0,    0x22, 0x33,
                           0x44, 0x55, 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xff, 0xff};
        for (auto filter : filters) {
            const auto png = parse(encode_png(wide, {filter, true}));
            check(png.header[8] == 16 && png.header[9] == 6, "RGBA16 output gated by source64 and setting");
            check(png.rows[0] == unsigned(std::find(filters.begin(), filters.end(), filter) - filters.begin()) &&
                      png.rows[17] == png.rows[0],
                  "RGBA16 selected filter applies on every row");
            check(reconstruct(png) == rgba16, "RGBA16 byte-oriented filter preserves low bytes and network byte order");
        }
        check(reconstruct(parse(encode_png(wide))) ==
                  Bytes{0x12, 0x56, 0x9a, 0xde, 0xfe, 0, 0xab, 0, 0x77, 0x98, 0x22, 0x44, 0x12, 0x56, 0x9a, 0xff},
              "default source64 conversion scales by257 including low-byte boundary");
        check(parse(encode_png(image, {PngFilter::None, true})).header[8] == 8,
              "source32 stays eight-bit with wide setting");

        Raster rgb(2, 1, 24);
        rgb.tiles[{0, 0}] = std::make_shared<Bytes>(rgb.tile_bytes(), 0);
        (*rgb.tiles.begin()->second)[0] = 0x33;
        (*rgb.tiles.begin()->second)[1] = 0x22;
        (*rgb.tiles.begin()->second)[2] = 0x11;
        (*rgb.tiles.begin()->second)[3] = 0xaa;
        const auto rgb_png = parse(encode_png(rgb, {PngFilter::Sub, true}));
        check(rgb_png.header[9] == 2 && reconstruct(rgb_png) == Bytes{0x11, 0x22, 0x33, 0, 0, 0xaa},
              "RGB24 supports BGR source and three-byte filter distance");
        Raster gray(2, 1, 8);
        gray.tiles[{0, 0}] = std::make_shared<Bytes>(gray.tile_bytes(), 0);
        (*gray.tiles.begin()->second)[0] = 17;
        (*gray.tiles.begin()->second)[1] = 200;
        const auto gray_png = parse(encode_png(gray, {PngFilter::Sub, false}));
        check(gray_png.header[9] == 0 && gray_png.rows == Bytes{1, 17, 183},
              "gray8 exports stored grayscale with one-byte filter distance");
        check(gray_png.compressed == default_compress(gray_png.rows, Z_FILTERED),
              "gray8 retains implicit filtered zlib strategy even with selected Sub filter");
        check(rgb_png.compressed == default_compress(rgb_png.rows, Z_FILTERED), "RGB retains filtered zlib strategy");
        Raster strategy_source(64, 1);
        for (int x = 0; x < strategy_source.width; ++x)
            strategy_source.set_pixel(x, 0, Pixel::rgba8(1, 2, 3, (x * 13) % 251));
        const auto strategy_png = parse(encode_png(strategy_source));
        check(strategy_png.compressed == default_compress(strategy_png.rows, Z_FILTERED),
              "None row filter still uses preinitialized filtered zlib strategy");
        check(strategy_png.compressed != default_compress(strategy_png.rows, Z_DEFAULT_STRATEGY),
              "short RGB matches distinguish native implicit strategy from generic compress2");

        for (unsigned invalid : {0u, 1u, 7u, 9u, 24u, 255u})
            rejects([&] { encode_png(image, {static_cast<PngFilter>(invalid), false}); },
                    "invalid filter masks rejected");
        auto bad = image;
        for (double resolution : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                                  std::numeric_limits<double>::quiet_NaN(), double(UINT32_MAX) * 0.0254 + 1}) {
            bad.resolution = resolution;
            rejects([&] { encode_png(bad); }, "invalid pHYs resolution rejected");
        }
        bad = image;
        bad.resolution = 0.0254;
        check(parse(encode_png(bad)).physical == Bytes{0, 0, 0, 1, 0, 0, 0, 1, 1}, "pHYs unit boundary");
        bad.resolution = 72;
        check(parse(encode_png(bad)).physical == Bytes{0, 0, 0x0b, 0x12, 0, 0, 0x0b, 0x12, 1},
              "pHYs truncates72 DPI to2834 rather than rounding to2835");
        bad.resolution = 0x1.2c5460aa64c2fp+5;
        check(parse(encode_png(bad)).physical == Bytes{0, 0, 0x05, 0xc5, 0, 0, 0x05, 0xc5, 1},
              "pHYs preserves native multiply100 then divide2.54 precision at1477 boundary");
        bad = image;
        bad.width = 0;
        rejects([&] { encode_png(bad); }, "zero dimensions rejected");
        bad.width = INT32_MAX;
        rejects([&] { encode_png(bad); }, "mutated extreme dimensions rejected before allocation");
        Raster wide_row(100001, 1, 32);
        wide_row.set_pixel(100000, 0, Pixel::rgba8(1, 2, 3, 255));
        const auto wide_png = parse(encode_png(wide_row));
        check(be32(wide_png.header) == 100001 && wide_png.rows.size() == 400005,
              "wide scanline preserves its complete pixel and filter data");
        bad = image;
        bad.color_order = 4;
        rejects([&] { encode_png(bad); }, "unsupported source layout rejected");
        rejects([&] { encode_png(Raster(1, 1, 16)); }, "plane-specific source16 rejected");
        bad = image;
        bad.tiles[{0, 0}] = nullptr;
        rejects([&] { encode_png(bad); }, "null tile rejected");
        bad = image;
        bad.tiles[{0, 0}] = std::make_shared<Bytes>(3);
        rejects([&] { encode_png(bad); }, "truncated tile rejected");
        bad = image;
        bad.tiles[{1, 0}] = std::make_shared<Bytes>(bad.tile_bytes());
        rejects([&] { encode_png(bad); }, "outside tile rejected");

        std::vector<std::size_t> progress;
        unsigned cancel_checks = 0;
        std::size_t expected_height = 0;
        PngWriteContext context{[&](std::size_t row, std::size_t total) {
                                    check(total == expected_height, "progress total height");
                                    progress.push_back(row);
                                },
                                [&] {
                                    ++cancel_checks;
                                    return false;
                                }};
        for (auto dimensions : {std::pair{4000, 101}, std::pair{1, 4000}, std::pair{4001, 100}}) {
            progress.clear();
            cancel_checks = 0;
            expected_height = dimensions.second;
            encode_png(Raster(dimensions.first, dimensions.second), {}, context);
            check(progress.empty() && cancel_checks == 0, "small dimensions or fewer than101 rows have no callbacks");
        }
        progress.clear();
        cancel_checks = 0;
        expected_height = 201;
        encode_png(Raster(4001, 201), {}, context);
        check(progress == std::vector<std::size_t>{100, 200} && cancel_checks == 2,
              "width4001 cadence before rows100 and200 with no final callback");
        progress.clear();
        cancel_checks = 0;
        expected_height = 4001;
        encode_png(Raster(1, 4001), {}, context);
        check(progress.size() == 40 && cancel_checks == 40, "height4001 cadence includes before final row4000");
        for (std::size_t i = 0; i < progress.size(); ++i)
            check(progress[i] == (i + 1) * 100, "height progress every100 rows");
        Raster cancel_source(4001, 101, 64);
        cancel_source.set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 0x0001});
        const auto cancel_baseline = encode_offscreen(cancel_source);
        bool distinctive = false;
        progress.clear();
        expected_height = 101;
        context.cancelled = [&] {
            check(progress == std::vector<std::size_t>{100}, "progress precedes cancellation");
            return true;
        };
        try {
            encode_png(cancel_source, {PngFilter::Paeth, true}, context);
        } catch (const PngWriteCancelled&) {
            distinctive = true;
        }
        check(distinctive, "typed PNG cancellation exception");
        check(encode_offscreen(cancel_source) == cancel_baseline,
              "cancelled write preserves source low bytes and alpha");
        check(parse(encode_png(cancel_source, {PngFilter::None, true})).header[8] == 16,
              "same source can encode after cancellation");
        std::cout << checks << " PNG codec checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
