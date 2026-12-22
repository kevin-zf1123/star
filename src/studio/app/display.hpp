#pragma once
#include "retas/studio/color.hpp"
#include "retas/studio/profile.hpp"
#include <spiderui/window.hpp>
#include <memory>
#include <map>
namespace retas::studio {
enum class StockProfile { SRGB, DisplayP3, AdobeRGB, Rec709, Rec2020, GenericCMYK };
ICC stock_profile(StockProfile);
std::string icc_name(std::span<const std::uint8_t>);
// The display transform is downstream of drawing, merge, undo and file export.
class DisplayColors {
    struct Impl;
    std::shared_ptr<Impl> transforms_;
    struct Conversion {
        spiderui::Picture picture;
        bool visible{};
    };
    std::map<std::weak_ptr<const spiderui::Image>, Conversion, std::owner_less<>> images_;
    spiderui::Picture picture(const spiderui::Picture&);

public:
    void reset(const ColorProfile&, std::span<const std::uint8_t> monitor = {});
    void present(spiderui::Frame&, const std::function<DisplayColors&(std::uint64_t)>& source = {},
                 bool playback = false);
    bool profiled_cmyk() const;
    bool managed() const;
    Channels coordinates(ColorModel, unsigned, double) const;
    unsigned rgb(ColorModel, Channels, bool* clipped = nullptr) const;
    std::vector<std::uint8_t> convert(std::span<const std::uint8_t> rgba, bool interface = false) const;
};
}  // namespace retas::studio
