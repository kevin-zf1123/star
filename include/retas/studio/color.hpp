#pragma once
#include <array>
#include <span>
#include <string_view>
#include <cstdint>

namespace retas::studio {
inline constexpr std::array<unsigned, 7> drawing_colors{0x000000u, 0xff0000u, 0x00ff00u, 0x0000ffu,
                                                        0xff00ffu, 0xffff00u, 0x00ffffu};
constexpr std::uint64_t pack_ink(unsigned c) {
    return 0xffff000000000000ull | (std::uint64_t((c & 255) * 257) << 32) |
           (std::uint64_t(((c >> 8) & 255) * 257) << 16) | (((c >> 16) & 255) * 257);
}
enum class ColorModel { HSV, HSL, Lab, CMYK, RGB };
struct Channel {
    char name{};
    double low{}, high{};
};
using Channels = std::array<double, 4>;
inline constexpr std::array<std::string_view, 5> model_names{"HSV", "HSL", "Lab", "CMYK", "RGB"};
std::span<const Channel> channels(ColorModel);
// RGB data are encoded sRGB bytes, hue is in degrees. Lab uses the D50 reference
// white. Device CMYK without a profile is an algebraic editing approximation.
Channels color_coordinates(ColorModel, unsigned rgb, double previous_hue = 0);
unsigned color_rgb(ColorModel, Channels, bool* gamut_clipped = nullptr);
}  // namespace retas::studio
