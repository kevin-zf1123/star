#include "svd_fixture.hpp"
#include "retas/batch_image_codec.hpp"
#include <iostream>
#include <limits>

namespace {
using namespace retas;
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
int count(const Raster& raster, Pixel color) {
    int n = 0;
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x)
            n += raster.pixel(x, y) == color;
    return n;
}
}  // namespace
int main() {
    try {
        using namespace wcel_fixture;
        const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255);
        const Line ink{960, 1200, 3840, 2880, red}, direction{960, 1200, 3840, 2880, blue};
        const auto drawing = file({ink}), directions = file({}, {direction}), blank = file({});
        SvdImportSettings s{64, 0, 0, 0, 0};
        // Inclusive row spans captured from the Win32 SVD GetImageInfo and Read
        // exports for this geometry, using a transparent-white RGBA destination.
        constexpr int left[]{12, 11, 10, 10, 11, 12, 14, 16, 17, 19, 21, 22, 24, 26,
                             27, 29, 31, 33, 34, 36, 38, 39, 41, 43, 44, 46, 48};
        constexpr int right[]{12, 13, 14, 16, 18, 20, 21, 23, 25, 27, 28, 30, 32, 34,
                              36, 37, 39, 41, 43, 44, 46, 48, 50, 51, 51, 51, 51};
        const auto art = decode_svd(drawing, s);
        check(art.width == 76 && art.height == 76 && art.resolution == 64, "WCEL import size and resolution");
        for (int y = 0; y < 76; ++y)
            for (int x = 0; x < 76; ++x) {
                const bool inside = y >= 13 && y <= 39 && x >= left[y - 13] && x <= right[y - 13];
                check(art.pixel(x, y) == (inside ? red : Pixel{}), "WCEL native stroke row");
            }
        check(count(decode_svd(directions, s), Pixel{}) == 76 * 76, "hidden direction layer");
        s.direction = 1;
        check(count(decode_svd(directions, s), blue) == 214, "direction option draws independent DB");
        s.antialias = 1;
        const auto aa = decode_svd(drawing, s);
        check(count(aa, red) == 131 && count(aa, Pixel{}) == 76 * 76 - 228 &&
                  aa.pixel(12, 13) == Pixel::rgba8(255, 0, 0, 14) && aa.pixel(11, 14) == Pixel::rgba8(255, 0, 0, 158),
              "4x ink coverage and straight RGB");
        auto codecs = default_batch_image_codecs(s);
        const auto* codec = codecs.find("SVD");
        check(codec && codec->decode && !codec->encode, "read-only SVD codec");
        const auto batch = codec->decode("svd", directions, {});
        check(batch.data.active_plane()->raster->pixel(12, 13) == Pixel::rgba8(0, 0, 255, 14),
              "batch decoder consumes the captured direction and AA settings");
        s.frame = 1;
        const auto black = Pixel::rgba8(0, 0, 0), gray = Pixel::rgba8(179, 179, 179);
        const auto frame = decode_svd(blank, s);
        check(count(frame, black) == 604 && count(frame, gray) == 207, "standard and safe frames");
        s.clip = 1;
        const auto cropped = decode_svd(blank, s);
        check(cropped.width == 63 && cropped.height == 63 && count(cropped, black) == 157 &&
                  count(cropped, gray) == 207,
              "cropped frame uses render origin and native probe truncation");
        s = {64, 0, 0, 0, 0};
        std::vector<Line> ring{{960, 1200, 3840, 1200, {}, red},
                               {3840, 1200, 3840, 3600, {}, red},
                               {3840, 3600, 960, 3600, {}, red},
                               {960, 3600, 960, 1200, {}, red}};
        const auto face = decode_svd(file(ring), s);
        check(count(face, red) == 1248 && face.pixel(12, 16) == red && face.pixel(51, 16) == Pixel{},
              "directed side paint and exclusive plane boundary");
        s.antialias = 1;
        const auto curve = decode_svd(file({{800, 1200, 1600, 1200, red, {}, 300},
                                            {1600, 1200, 2400, 1400, red, {}, 300},
                                            {2400, 1400, 3300, 2000, red, {}, 300},
                                            {3300, 2000, 4000, 2900, red, {}, 300}}),
                                      s);
        check(count(curve, red) == 398 && count(curve, Pixel{}) == 5260, "connected smooth stroke coverage");
        const auto acute =
            decode_svd(file({{960, 1200, 2000, 3200, red, {}, 300}, {2000, 3200, 2200, 1250, red, {}, 300}}), s);
        check(count(acute, red) == 427 && count(acute, Pixel{}) == 5247, "sharp turn outline and join coverage");
        const std::array<std::pair<int, int>, 8> points{{{2750, 900},
                                                         {3650, 1250},
                                                         {4000, 2150},
                                                         {3650, 3050},
                                                         {2750, 3400},
                                                         {1850, 3050},
                                                         {1500, 2150},
                                                         {1850, 1250}}};
        std::vector<Line> loop;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto [x, y] = points[i];
            const auto [xx, yy] = points[(i + 1) % points.size()];
            loop.push_back({x, y, xx, yy, red, {}, 160});
        }
        const auto closed = decode_svd(file(loop), s);
        check(count(closed, red) == 326 && count(closed, Pixel{}) == 5269 &&
                  closed.pixel(31, 11) == Pixel::rgba8(255, 0, 0, 46),
              "closed spline splits and samples from the original stroke seam");
        const Line half_red{960, 1200, 3840, 2880, Pixel::rgba8(255, 0, 0, 128)};
        const Line half_blue{1600, 2400, 2880, 1280, Pixel::rgba8(0, 0, 255, 128)};
        const auto same_plane = decode_svd(file({half_red, half_blue}), s);
        s.direction = 1;
        const auto two_planes = decode_svd(file({half_red}, {half_blue}), s);
        check(same_plane.pixel(27, 23) == Pixel::rgba8(115, 0, 137, 128) &&
                  two_planes.pixel(27, 23) == Pixel::rgba8(115, 0, 137, 151),
              "per-plane alpha and direction composition");
        auto print = s;
        print.dpi = 12000;
        // The 3.048 cm page rounds down just below 14400 with WCEL's
        // stored conversion factor. Probe the size without rendering it.
        check(svd_image_size(blank, print) == std::array<int, 2>{14399, 14399},
              "large WCEL size uses the same conversion as a small page");
        for (double dpi : {std::numeric_limits<double>::infinity(), 2.e9}) {
            print.dpi = dpi;
            bool rejected = false;
            try {
                (void)decode_svd(blank, print);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "nonfinite or unrepresentable WCEL dimensions were accepted");
        }
        auto truncated = drawing;
        truncated.pop_back();
        bool failed = false;
        try {
            (void)decode_svd(truncated, s);
        } catch (const FormatError&) {
            failed = true;
        }
        check(failed, "truncated view rejected before publication");
        std::cout << "WCEL import contracts passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
