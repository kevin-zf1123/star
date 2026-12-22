#include "retas/tga.hpp"
#include "retas/document.hpp"
#include <iostream>

namespace {
int checks{};
void check(bool value, const char* label) {
    ++checks;
    if (!value)
        throw std::runtime_error(label);
}
template <class F> void rejects(F f, const char* label) {
    bool failed = false;
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, label);
}
retas::Bytes header(int width, int height, int depth, int type, int descriptor = 0) {
    retas::Bytes b(18);
    b[2] = type;
    b[12] = width & 255;
    b[13] = width >> 8;
    b[14] = height & 255;
    b[15] = height >> 8;
    b[16] = depth;
    b[17] = descriptor;
    return b;
}
}  // namespace
int main() {
    using namespace retas;
    try {
        const Pixel red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255), green = Pixel::rgba8(0, 255, 0),
                    white = Pixel::rgba8(255, 255, 255);
        for (int origin : {0, 16, 32, 48}) {
            auto data = header(2, 2, 24, 2, origin);
            const Bytes payload{0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255};
            data.insert(data.end(), payload.begin(), payload.end());
            const auto image = decode_tga(data);
            const int x = origin & 16 ? 1 : 0, y = origin & 32 ? 0 : 1;
            check(image.pixel(x, y) == red && image.pixel(1 - x, y) == green && image.pixel(x, 1 - y) == blue &&
                      image.pixel(1 - x, 1 - y) == white,
                  "four origin orientations");
            data[0] = 3;
            data.insert(data.begin() + 18, {7, 8, 9});
            check(decode_tga(data).same_pixels(image), "skip image ID only");
        }
        for (int type : {3, 11}) {
            auto b = header(2, 1, 8, type);
            if (type == 11)
                b.push_back(1);
            b.insert(b.end(), {0, 199});
            auto r = decode_tga(b);
            check(r.pixel(0, 0) == Pixel::rgba8(0, 0, 0) && r.pixel(1, 0) == Pixel::rgba8(199, 199, 199),
                  "grayscale raw/RLE import to color raster");
        }
        Raster raster(259, 3);
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 259; ++x)
                raster.set_pixel(
                    x, y, x < 130 ? Pixel::rgba8(12, 34, 56, 78) : Pixel::rgba8(x % 256, y * 20, 200, (x * 13) % 256));
        for (bool compressed : {false, true})
            for (int depth : {24, 32}) {
                const auto encoded = encode_tga(raster, {compressed, depth});
                check(encoded[2] == (compressed ? 10 : 2) && encoded[16] == depth && encoded[17] == 0,
                      "legacy output type/depth/descriptor");
                const auto footer = ascii("TRUEVISION-XFILE.");
                check(std::equal(footer.begin(), footer.end(), encoded.end() - 18) && encoded.back() == 0,
                      "TGA 2 footer signature");
                const auto decoded = decode_tga(encoded);
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 259; ++x) {
                        auto expected = raster.pixel(x, y);
                        if (depth == 24)
                            expected.a = 65535;
                        check(decoded.pixel(x, y) == expected, "raw/RLE alpha and channel roundtrip");
                    }
                const auto standard = decode_tga(encoded, TgaPacketPolicy::Continuous);
                check(standard.same_pixels(decoded), "writer packets never cross row boundaries");
            }
        auto packet = header(2, 2, 24, 10, 32);
        packet.insert(packet.end(), {0x83, 0, 0, 255, 0x81, 255, 0, 0});
        check(decode_tga(packet).pixel(0, 1) == blue, "legacy overlong run discards row remainder");
        check(decode_tga(packet, TgaPacketPolicy::Continuous).pixel(0, 1) == red, "explicit continuous packet policy");
        auto raw = header(2, 2, 8, 11, 32);
        raw.insert(raw.end(), {3, 10, 20, 30, 40, 1, 50, 60});
        check(decode_tga(raw).pixel(0, 1) == Pixel::rgba8(50, 50, 50), "legacy raw packet consumes discarded bytes");
        auto valid = header(1, 1, 32, 2);
        valid.insert(valid.end(), {12, 23, 34, 0});
        check(decode_tga(valid).pixel(0, 0) == Pixel::rgba8(34, 23, 12, 0),
              "descriptor zero retains stored alpha and invisible RGB");
        for (std::size_t n = 0; n < valid.size(); ++n)
            rejects([&] { decode_tga(std::span(valid).first(n)); }, "truncated TGA accepted");
        auto bad = valid;
        bad[1] = 1;
        rejects([&] { decode_tga(bad); }, "color map must reject");
        bad = valid;
        bad[17] = 0xc0;
        rejects([&] { decode_tga(bad); }, "unsupported interleaving must reject");
        auto truncated_pixels = encode_tga(raster, {false, 32});
        truncated_pixels.erase(truncated_pixels.end() - 27);
        rejects([&] { decode_tga(truncated_pixels); }, "footer bytes cannot substitute for missing image data");
        rejects([&] { decode_tga(header(65535, 65535, 32, 10)); }, "RLE allocation bomb must reject");
        auto run = header(2, 1, 32, 10);
        run.push_back(0x81);
        run.push_back(0);
        rejects([&] { decode_tga(run); }, "truncated run pixel must reject");
        rejects([&] { encode_tga(raster, {true, 16}); }, "invalid export depth must reject");
        retas::Raster rgb24(1, 1, 24);
        rgb24.tiles[{0, 0}] = std::make_shared<retas::Bytes>(rgb24.tile_bytes(), 0);
        (*rgb24.tiles.at({0, 0}))[2] = 255;
        check(retas::decode_tga(retas::encode_tga(rgb24)).pixel(0, 0) == retas::Pixel::rgba8(255, 0, 0),
              "TGA accepts BGR24 source raster");
        const auto original = read_file(std::filesystem::path(reinterpret_cast<const char8_t*>(PAINTMAN_TEST_DATA)) /
                                        "stylos_blank_1280x960.tga");
        const auto native = decode_tga(original);
        check(native.width == 1280 && native.height == 960, "original Stylos TGA dimensions");
        for (int y = 0; y < native.height; ++y)
            for (int x = 0; x < native.width; ++x)
                check(native.pixel(x, y) == white, "original Stylos blank TGA pixel");
        const auto rebuilt = encode_tga(native);
        check(original.size() > rebuilt.size() && std::equal(rebuilt.begin(), rebuilt.end(), original.begin()),
              "blank TGA plugin stream matches original before host trailer");
        std::cout << checks << " TGA specification checks passed.\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
