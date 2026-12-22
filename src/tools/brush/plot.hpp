#pragma once
#include "reference.hpp"
#include "mixing.hpp"
#include "retas/brush/engine.hpp"

namespace retas::brush {
// Derived data belongs to the immutable asset. It is never serialized and
// never owns the original bitmap, so unregistering the last user releases it.
struct MaskLevels {
    struct Level {
        int width{}, height{};
        std::vector<std::uint8_t> pixels, tones;
    };
    std::array<Level, 2> reduced;
    unsigned count{};
    int mean{};
    explicit MaskLevels(const Mask& original);
};
namespace plot {
constexpr int one = 1 << 15;
struct Bitmap {
    int width{}, height{};
    std::span<const std::uint8_t> pixels;
    unsigned level{};
    std::span<const std::uint8_t> tones;
    unsigned channels() const { return tones.empty() ? 0u : tones.size() == pixels.size() ? 1u : 3u; }
    int at(int x, int y) const noexcept { return pixels[std::size_t(y) * width + x]; }
};
class Pattern {
    const Mask& source_;
    std::shared_ptr<const MaskLevels> levels_;

public:
    explicit Pattern(const Mask&);
    Bitmap at_scale(double fraction) const;
    Bitmap tip(double radius, int mode) const;
    int mean() const { return levels_->mean; }
};

class Paper {
    Pattern pattern_;
    Bitmap view_;
    std::uint64_t c_{}, s_{};
    bool interpolate_{}, stress_{};
    int mode_{}, mean_{};
    std::array<int, 256> tone_{};

public:
    explicit Paper(const Style&);
    int sample(int x, int y) const;
    int intensity(double density) const;
    int apply(int amount, int intensity, int limit, int x, int y) const;
};
int texture_mode(int mode, int amount, int tone, int intensity, int limit, bool stress, int mean);

struct Rotation {
    double c, s;
};
Rotation rotation(double degrees);
int fixed(double unit);
struct TipColors {
    std::span<Pixel> output;
    Pixel primary, secondary;
    const MixSpace* space{};
    bool alpha_only{};
    // Canonical tip tones before projecting the two live drawing colors.
    std::span<std::uint8_t> record{};
    void shade(std::size_t at, unsigned channels, unsigned red, unsigned green, unsigned blue) const;
};
struct TipSample {
    unsigned alpha{}, red{}, green{}, blue{}, count{};
    void add(const Bitmap&, std::size_t index);
    std::uint16_t resolve(const TipColors&, unsigned channels, unsigned samples, int flow, std::size_t at) const;
};
struct BitmapDab {
    Bitmap image;
    double cx{}, cy{}, u_step{}, v_step{};
    Rotation axes;
    bool aa{};
    void row(int x, int y, std::span<std::uint16_t> weights, int flow, TipColors colors = {}) const;
};
struct Shape {
    double cx{}, cy{}, radius{}, aspect{}, hardness{};
    Rotation axes;
    int aa{};
    bool raised{};
    void row(int x, int y, std::span<std::uint16_t> weights, int flow) const;
};
int hardness_sample(double hardness, bool raised, unsigned u, unsigned v);

// Write changed coverage only. Input and output are Q15, inclusive of 32768.
void accumulate(std::span<std::uint16_t> covered, std::span<std::uint16_t> weights, int ceiling, bool maximum,
                bool refresh);
struct TipChoice {
    std::size_t index{};
    bool horizontal{}, vertical{};
};
class Sequence {
    std::vector<std::size_t> order_;

public:
    void start(const Style&, std::uint32_t&);
    std::optional<TipChoice> next(const Style&, std::size_t& cursor, std::uint32_t&) const;
};
struct RibbonNode {
    Point position;
    double radius{}, direction{};
};
struct RibbonSpan {
    RibbonNode from, to;
    double first{}, last{};  // normalized position along the source strip
    unsigned turn{};
};
struct Stamp {
    double x{}, y{}, radius{}, thickness{}, angle{};
    int aa{};
    double flow{}, opacity{}, density{};
    Pixel ink;
    TipChoice tip{};
    WetStamp wet{};
    const RibbonSpan* ribbon{};
    std::optional<Pixel> secondary;
};
class Program {
    const Stroke& stroke_;
    std::vector<Pattern> tips_;
    std::optional<Paper> paper_;
    std::optional<ReferenceMask> boundary_;
    std::optional<Mixing> mixing_;

public:
    // Nonzero only when a dry fixed-ink stroke is being replayed into
    // a bounded coverage map, before applying it in original paint order.
    std::size_t coverage_limit{};
    explicit Program(const Stroke&);
    Rect paint(const Stamp&, const Raster& base, Raster& output, MaskTiles&, WetState&, bool prepare_only = false);
};
}  // namespace plot
struct CoverageFull {};
struct DryPrefix;
struct DryCoverage {
    Rect bounds;
    plot::MaskTiles masks;
    static bool accepts(const Stroke&);
    static std::optional<DryCoverage> prepare(const Raster&, const Stroke&, std::size_t limit, const Stroke* original,
                                              std::shared_ptr<DryPrefix>* cursor);
    void composite_into(Raster&, const Stroke&) const;
};
}  // namespace retas::brush
