#pragma once
#include "mixing.hpp"
#include "taper.hpp"
namespace retas::brush::plot {
class Colors {
public:
    Colors(const Stroke&, std::uint32_t& seed);
    Pixel primary() const { return main_; }
    Pixel dab(const Sample&,
              double speed,
              const Taper* taper,
              double envelope,
              std::uint32_t& seed,
              Pixel* secondary = nullptr) const;

private:
    const Style& s_;
    MixSpace space_;
    Pixel main_, secondary_;
};
Point particle_offset(const Style&, std::size_t i, double rotation, double radius, std::uint32_t& seed);
} // namespace retas::brush::plot
