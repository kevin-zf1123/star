#include "color_row.hpp"
#include "mixing.hpp"
#include "plot.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <stdexcept>

namespace retas::brush::plot {
namespace {
using Word = std::uint16_t;
using Quad = std::uint32_t;
using Wide = std::uint64_t;
using Table = std::array<Word, one + 1>;
using Matrix = int[3][3];
// Normalized HPE cone responses for the sRGB primaries and D65 white.
// The inverse is quantized separately, before rounding the forward matrix.
constexpr Matrix forward_matrix{{10287, 20957, 1525}, {5089, 24837, 2842}, {581, 3587, 28605}};
constexpr Matrix inverse_matrix{{179316, -152104, 5555}, {-36854, 75122, -5499}, {981, -6332, 38114}};
// For a weighted OKLab interpolation the final linear Lab basis and
// its inverse cancel. Mix the cube roots of LMS directly.
constexpr Matrix lab_forward{{13508, 17575, 1686}, {6944, 22305, 3519}, {2893, 9231, 20643}};
constexpr Matrix lab_inverse{{133587, -108387, 7568}, {-41564, 85517, -11184}, {-137, -23050, 55955}};
constexpr Quad expand(Word v) {
    return Quad(v) * 65537u;
}
Word q15(double v) {
    return Word(std::clamp(v * one + .5, 0., double(one)));
}
struct Cube {
    Table roots{}, cubes{};
    Cube() {
        for (unsigned i = 0; i <= one; ++i) {
            roots[i] = Word(std::cbrt(double(i)) * 1024.);
            cubes[i] = Word((std::uint64_t(i) * i * i) >> 30);
        }
    }
};
const Cube& lab_tables() {
    static const Cube table;
    return table;
}
struct RGBTransfer {
    Table expand{}, compress{};
    RGBTransfer() {
        constexpr double knot = .03928;
        const auto y = std::pow((knot + .055) / 1.055, 2.4);
        auto store = [](double value) { return Word(std::clamp(value * 65535. + .5, 0., 65535.)); };
        for (unsigned i = 0; i <= one; ++i) {
            const double x = double(i) / one;
            expand[i] = store(x <= knot ? x * y / knot : std::pow((x + .055) / 1.055, 2.4));
            compress[i] = store(x <= y ? x * knot / y : std::pow(x, 1. / 2.4) * 1.055 - .055);
        }
    }
};
const RGBTransfer& rgb_transfer() {
    static const RGBTransfer table;
    return table;
}
Pixel transfer(Pixel p, const Table& curve) {
    return {curve[(p.r + 1) >> 1], curve[(p.g + 1) >> 1], curve[(p.b + 1) >> 1], p.a};
}
struct Perceptual {
    Table encode{}, decode{};
    Perceptual() {
        for (int i = 0; i <= one; ++i) {
            double x = double(i) / one;
            auto p = std::pow(.008 * x, .1593017578125);
            encode[i] = q15(std::pow((.8359375 + 18.875 * p) / (1 + 18.6875 * p), 78.84375));
            auto z = std::pow(x, .012683313515655966);
            decode[i] = q15(125 * std::pow(std::max(z - .8359375, 0.) / (18.875 - 18.6875 * z), 6.277394636015326));
        }
    }
};
const Perceptual& perceptual_tables() {
    static const Perceptual tables;
    return tables;
}
Pixel transform(Pixel input, const Table& first, const Matrix& matrix, const Table& last) {
    const std::int64_t r = first[(input.r + 1) >> 1], g = first[(input.g + 1) >> 1], b = first[(input.b + 1) >> 1];
    const auto component = [&](const int* a) {
        auto v = std::clamp<std::int64_t>((r * a[0] + g * a[1] + b * a[2] + one / 2) >> 15, 0, one);
        return Word((unsigned(last[v]) * 65535 + one / 2) >> 15);
    };
    return {component(matrix[0]), component(matrix[1]), component(matrix[2]), input.a};
}
Pixel narrow(const std::array<Quad, 3>& color, Quad a) {
    return {Word(color[0] >> 16), Word(color[1] >> 16), Word(color[2] >> 16), Word(a >> 16)};
}
std::array<Quad, 3> wide(Pixel p) {
    return {expand(p.r), expand(p.g), expand(p.b)};
}
}  // namespace
struct MixSpace::Tables {
    Table linear{}, gamma{};
    const Perceptual& curve = perceptual_tables();
    explicit Tables(unsigned level) {
        const double t = level * .25, p = 1 + 1.4 * t, b = .055 * t, d = 1 + .05499999999999994 * t;
        constexpr auto knot = .03928;
        const auto q = std::pow((knot + b) / d, p);
        const auto low = (d * std::pow(q, 1 / p) - b) / q;
        for (int i = 0; i <= one; ++i) {
            double x = double(i) / one;
            linear[i] = q15(x <= knot ? x * q / knot : std::pow((x + b) / d, p));
            gamma[i] = q15(x <= q ? x * low : d * std::pow(x, 1 / p) - b);
        }
    }
};
MixSpace::MixSpace(const Style& style)
    : MixSpace(style.color_mix == 1 ? Method::Perceptual : Method::Standard,
               unsigned(std::clamp(style.luminance, 0, 4))) {
}
MixSpace::MixSpace(Method method, unsigned luminance) : method_(method) {
    if (method == Method::Standard || method == Method::Linear)
        return;
    static std::array<std::once_flag, 5> once;
    static std::array<std::unique_ptr<const Tables>, 5> tables;
    const auto index = method == Method::OKLab ? 4u : std::min(luminance, 4u);
    std::call_once(once[index], [index] { tables[index] = std::make_unique<const Tables>(index); });
    table_ = tables[index].get();
}
Pixel MixSpace::forward(Pixel p) const {
    if (method_ == Method::Linear)
        return transfer(p, rgb_transfer().expand);
    if (method_ == Method::OKLab)
        return transform(p, table_->linear, lab_forward, lab_tables().roots);
    return table_ ? transform(p, table_->linear, forward_matrix, table_->curve.encode) : p;
}
Pixel MixSpace::inverse(Pixel p) const {
    if (method_ == Method::Linear)
        return transfer(p, rgb_transfer().compress);
    if (method_ == Method::OKLab)
        return transform(p, lab_tables().cubes, lab_inverse, table_->gamma);
    return table_ ? transform(p, table_->curve.decode, inverse_matrix, table_->gamma) : p;
}
Pixel MixSpace::blend(Pixel a, Pixel b, unsigned wa, unsigned wb) const {
    if (!wb || (a.r == b.r && a.g == b.g && a.b == b.b))
        return a;
    if (!wa)
        return b;
    auto x = forward(a), y = forward(b);
    Wide sum = Wide(wa) + wb;
    auto part = [&](Word l, Word r) { return Word((Wide(wa) * l + Wide(wb) * r + sum / 2) / sum); };
    return inverse({part(x.r, y.r), part(x.g, y.g), part(x.b, y.b), a.a});
}
void Average::add(Pixel p) {
    if (count == UINT32_MAX)
        throw std::length_error("Brush reference sample count");
    ++count;
    if (!p.a)
        return;
    alpha += p.a;
    red += unsigned(p.a) * p.r;
    green += unsigned(p.a) * p.g;
    blue += unsigned(p.a) * p.b;
}
bool Feedback::update(const Average& received, double extension, const MixSpace& space) {
    if (!received.count)
        return false;
    auto a = Quad(received.alpha * 65537 / received.count);
    Pixel color;
    if (received.alpha) {
        auto part = [&](Wide c) { return Word(c / received.alpha); };
        color = space.inverse({part(received.red), part(received.green), part(received.blue), Word(a >> 16)});
    }
    const auto next = wide(color);
    if (!valid) {
        alpha = a;
        rgb = next;
        valid = true;
        return true;
    }
    const auto fraction = extension == 0 ? 1. : .05 / (extension + .05);
    auto carry = [&](Quad before, Quad after) { return Quad(fraction * after + (1 - fraction) * before); };
    if (a) {
        if (!alpha)
            rgb = next;
        else if (space.perceptual())
            rgb = wide(
                space.blend(color, narrow(rgb, alpha), unsigned(fraction * 65535), unsigned((1 - fraction) * 65535)));
        else
            for (unsigned i = 0; i < 3; ++i)
                rgb[i] = carry(rgb[i], next[i]);
    }
    alpha = carry(alpha, a);
    return true;
}
Pixel Feedback::mix(Pixel ink, double paint, double density, const MixSpace& space, bool glaze) const {
    const Quad a = expand(ink.a);
    const auto ref = narrow(rgb, alpha);
    auto blended = ink;
    if (glaze) {
        if (!ref.a)
            return ink;
        auto k = unsigned(std::pow(paint, 2.5) * one + .50000001);
        auto w = (one - k) * ref.a / 65535;
        if (k == 0)
            blended = ref;
        else if (space.perceptual())
            blended = space.blend(ink, ref, k, w);
        else {
            auto part = [&](Word primary, Word reference) { return Word((k * primary + w * reference) / (k + w)); };
            blended = {part(ink.r, ref.r), part(ink.g, ref.g), part(ink.b, ref.b), ink.a};
        }
        blended.a = ink.a;
        return blended;
    }
    const auto amount = Quad((1 - density) * alpha + density * a + .50000001);
    if (amount && alpha && paint < .99999999) {
        if (!a || paint <= 1e-8)
            blended = ref;
        else {
            const auto u = paint * paint * a, v = (1 - paint * paint) * alpha;
            if (space.perceptual()) {
                auto k = unsigned(65535 * u / (u + v) + .50000001);
                blended = space.blend(ink, ref, k, 65535 - k);
            } else {
                auto part = [&](Word c, Quad previous) {
                    return Word(Quad((u * expand(c) + v * previous) / (u + v) + .50000001) >> 16);
                };
                blended = {part(ink.r, rgb[0]), part(ink.g, rgb[1]), part(ink.b, rgb[2]), ink.a};
            }
        }
    }
    blended.a = Word(amount >> 16);
    return blended;
}
void Mixing::begin(Rect r, bool colored) {
    bounds_ = r;
    coverage_.resize(std::size_t(r.width) * r.height);
    tip_colors_.resize(colored ? coverage_.size() : 0);
}
std::span<Pixel> Mixing::colors(int x, int y, int count) {
    if (tip_colors_.empty())
        return {};
    return {tip_colors_.data() + std::size_t(y - bounds_.y) * bounds_.width + (x - bounds_.x), std::size_t(count)};
}
std::span<Word> Mixing::mask(int x, int y, int count) {
    return {coverage_.data() + std::size_t(y - bounds_.y) * bounds_.width + (x - bounds_.x), std::size_t(count)};
}
bool Mixing::sample(const Raster& image, WetState& state, WetStamp wet, Pixel ink) {
    if (!style_.mix) {
        uniform_ = ink;
        return true;
    }
    const bool bleed = style_.water_mode == 1;
    const bool glaze = style_.water_mode == 2;
    auto& r = bounds_;
    if (bleed) {
        std::swap(local_, spare_);
        if (!local_ || local_.use_count() != 1)
            local_ = std::make_shared<Smear::Field>();
        local_->resize(r.width, r.height);
    }
    Average average;
    for (int y = 0; y < r.height; ++y) {
        int py = r.y + y;
        for (int x = 0; x < r.width;) {
            const int px = r.x + x;
            const auto row = image.depth == 32 ? image.read_row8(px, py) : ColorRead8{};
            const int n = image.depth == 32 ? std::min(r.width - x, row.count) : r.width - x;
            const auto current = std::size_t(y) * r.width + x;
            for (int j = 0; j < n; ++j) {
                const auto k = current + j;
                const auto active = coverage_[k] != 0;
                if (bleed)
                    local_->mask[k] = active ? 255 : 0;
                if (!active)
                    continue;
                auto p = image.depth == 32 ? row.at(j) : image.pixel(px + j, py);
                if (p.a && space_.perceptual())
                    p = space_.forward(p);
                if (bleed)
                    local_->colors[k] = p;
                else
                    average.add(p);
            }
            x += n;
        }
    }
    if (!bleed) {
        if (!state.reference.update(average, style_.extension, space_))
            return false;
        uniform_ = state.reference.mix(ink, wet.paint, wet.density, space_, glaze);
        return true;
    }
    const auto radius = std::clamp(wet.radius + .50000001, 0., double(std::max(r.width, r.height)));
    smear_.filter(*local_, int(radius), style_.blur_quality);
    // The reference field follows the brush centre. A preview holds a shared
    // snapshot and must not mutate the field of the settled part of the line.
    auto previous = std::move(state.previous);
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x) {
            const auto k = std::size_t(y) * r.width + x;
            if (!coverage_[k]) {
                local_->mask[k] = 0;
                continue;
            }
            auto sample = space_.inverse(local_->colors[k]);
            if (previous && style_.extension) {
                const auto u = x + (previous->w - r.width) / 2, v = y + (previous->h - r.height) / 2;
                const auto pos = std::size_t(v) * previous->w + u;
                if (u >= 0 && v >= 0 && u < previous->w && v < previous->h && previous->mask[pos]) {
                    const auto prior = previous->colors[pos];
                    unsigned left = (one - fixed(style_.extension)) * sample.a,
                             right = fixed(style_.extension) * prior.a;
                    sample = space_.blend(sample, prior, left, right);
                    sample.a = Word((Wide(left) + right + one / 2) >> 15);
                }
            }
            local_->colors[k] = sample;
        }
    state.previous = local_;
    spare_ = std::move(previous);
    bleed_ = wet;
    uniform_ = ink;
    return true;
}
void Mixing::paint_row(const Raster& base, Raster& output, int x, int y, std::span<Word> covered,
                       std::span<const Word> shape, std::shared_ptr<std::vector<Pixel>>& colors, int ceiling,
                       int opacity, const Paper* paper, int intensity, std::uint16_t* final_coverage) const {
    constexpr int side = Raster::tile_side;
    if (!colors)
        colors = std::make_shared<std::vector<Pixel>>(side * side);
    else if (colors.use_count() != 1)
        colors = std::make_shared<std::vector<Pixel>>(*colors);
    auto* deposits = colors->data() + (y % side) * side + x % side;
    const auto offset = std::size_t(y - bounds_.y) * bounds_.width + (x - bounds_.x);
    ColorWriter writer(base, output, y);
    for (int i = 0; i < int(shape.size()); ++i) {
        const auto product = ceiling * shape[i];
        if (product < one)
            continue;
        auto amount = product >> 15;
        const int old = covered[i];
        if (style_.darken_overlap && amount <= old)
            continue;
        auto pigment = tip_colors_.empty() ? uniform_ : tip_colors_[offset + i];
        if (local_) {
            auto p = local_->colors[offset + i];
            Feedback ref{wide(p), expand(p.a), true};
            pigment = ref.mix(uniform_, bleed_.paint, bleed_.density, space_, false);
        }
        if (!style_.darken_overlap && old && amount != one) {
            const auto next = old + ((std::max(0, ceiling - old) * shape[i]) >> 15);
            if (next != amount) {
                const auto w = std::min(one, product / next);
                auto part = [&](Word a, Word b) {
                    return Word((unsigned(one - w) * a + unsigned(w) * b + one / 2) >> 15);
                };
                auto prev = deposits[i];
                pigment = {part(prev.r, pigment.r), part(prev.g, pigment.g), part(prev.b, pigment.b),
                           part(prev.a, pigment.a)};
            }
            amount = next;
        }
        deposits[i] = pigment;
        covered[i] = Word(amount);
        if (paper && intensity && !style_.texture_each)
            amount = paper->apply(amount, intensity, opacity, x + i, y);
        if (final_coverage)
            final_coverage[i] = Word(amount);
        if (amount)
            writer.store(x + i, pigment, style_.blend, amount, opacity, old != 0);
    }
}
}  // namespace retas::brush::plot
