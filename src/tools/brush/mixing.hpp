#pragma once
#include "retas/brush/engine.hpp"

namespace retas::brush::plot {
// Colour-space tables are immutable and shared between strokes. The reference
// colour and accumulated deposits below belong to exactly one pen contact.
class MixSpace {
public:
    enum class Method { Standard, Perceptual, OKLab, Linear };
    MixSpace(Method,unsigned luminance);
    explicit MixSpace(const Style&);
    bool perceptual() const { return table_ != nullptr; }
    Pixel forward(Pixel) const;
    Pixel inverse(Pixel) const;
    Pixel blend(Pixel a, Pixel b, unsigned wa, unsigned wb) const;

private:
    struct Tables;
    Method method_{Method::Standard};
    const Tables* table_{};
};

struct Average {
    std::uint64_t alpha{}, red{}, green{}, blue{};
    std::uint32_t count{};
    void add(Pixel);
};
struct Feedback {
    std::array<std::uint32_t, 3> rgb{};
    std::uint32_t alpha{};
    bool valid{};
    bool update(const Average&, double extension, const MixSpace&);
    Pixel mix(Pixel ink, double paint, double density, const MixSpace&, bool glaze) const;
};
struct Smear {
    struct Field {
        int w{}, h{};
        std::vector<Pixel> colors;
        std::vector<std::uint16_t> mask;
        void resize(int width, int height);
    };
    Field scratch;
    void filter(Field&, int radius, bool quality);
};
using Deposits = std::map<TileCoord, std::shared_ptr<std::vector<Pixel>>>;
using MaskTiles = std::map<TileCoord, std::shared_ptr<std::vector<std::uint16_t>>>;
struct WetState {
    bool capture{};
    MaskTiles textured;
    Feedback reference;
    Deposits pigment;
    std::shared_ptr<Smear::Field> previous;
};
struct WetStamp {
    double paint{}, density{}, radius{};
};
// The work area covers only the current dab's intersection with the canvas.
class Mixing {
public:
    explicit Mixing(const Style& style) : style_(style), space_(style) {}
    void begin(Rect bounds, bool colored = false);
    const MixSpace& space() const { return space_; }
    std::span<Pixel> colors(int x, int y, int count);

    std::span<std::uint16_t> mask(int x, int y, int count);
    bool sample(const Raster& image, WetState&, WetStamp, Pixel ink);
    void paint_row(const Raster&,
                   Raster&,
                   int x,
                   int y,
                   std::span<std::uint16_t> covered,
                   std::span<const std::uint16_t> mask,
                   std::shared_ptr<std::vector<Pixel>>& colors,
                   int ceiling,
                   int opacity,
                   const class Paper*,
                   int intensity,
                   std::uint16_t* final_coverage) const;

private:
    const Style& style_;
    const MixSpace space_;
    Rect bounds_{};
    std::vector<Pixel> tip_colors_;
    std::vector<std::uint16_t> coverage_;
    Pixel uniform_{};
    Smear smear_;
    std::shared_ptr<Smear::Field> local_, spare_;
    WetStamp bleed_{};
};
} // namespace retas::brush::plot
