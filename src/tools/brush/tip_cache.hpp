#pragma once
#include "plot.hpp"
#include "retas/brush/cache.hpp"
#include <compare>
namespace retas::brush::plot {
// Pixel centers are relative to the footprint. No document coordinates,
// drawing colors or stroke history enter a preset. Fields are not bucketed.
struct TipTransform {
    double cx{}, cy{}, width_factor{}, height_factor{}, cosine{}, sine{}, hardness{};
    int width{}, height{}, flow{}, aa{}, level{}, anchor{};
    unsigned tip{}, channels{};
    bool bitmap{}, raised{}, alpha_only{};
    auto operator<=>(const TipTransform&) const = default;
};
struct BakedTip {
    TipTransform transform;
    std::vector<std::uint16_t> weights;
    std::vector<std::uint8_t> tones;
    std::weak_ptr<const Mask> source;
};
std::shared_ptr<const BakedTip> transformed(const Style&, const Shape&, const BitmapDab&, const Stamp&, int flow,
                                            Rect footprint, bool colored, bool prepare_only = false);
Bytes pack_tips(const Style&, std::size_t allowance);
std::size_t unpack_tips(const Style&, std::span<const std::uint8_t>, std::size_t allowance);
}  // namespace retas::brush::plot
