#include "effects_gpu.hpp"
#include "../../canvas/parallel.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace retas::studio::effects {
bool bind_masks(Layers& frames, const fx::Stack& stack, std::stop_token stop) {
    if (!frames.source)
        return false;
    const int w = frames.source->width, h = frames.source->height;
    for (auto& n : stack.nodes) {
        auto mask = n.mask;
        if (!mask || std::ranges::any_of(frames.masks, [&](auto& p) { return p.first == mask; }))
            continue;
        if (frames.masks.size() >= spiderui::ImagePlan::max_slots - 7 || mask->depth != 8 || mask->color_order ||
            mask->width != w || mask->height != h)
            return false;
        auto image = std::make_shared<spiderui::Image>(w, h);
        constexpr int edge = Raster::tile_side;
        canvas::parallel_tiles(h, std::uint64_t(w) * h >= 65536, stop, [&](auto row) {
            auto* dst = image->rgba.data() + std::size_t(row) * w * 4;
            for (int x = 0; x < w; x += edge) {
                auto found = mask->tiles.find({x / edge, int(row) / edge});
                if (found == mask->tiles.end() || !found->second)
                    continue;
                const auto& bytes = *found->second;
                if (bytes.size() != edge * edge)
                    throw std::invalid_argument("layers.invalid_mask");
                auto* p = bytes.data() + int(row) % edge * edge;
                for (int i = 0; i < std::min(edge, w - x); ++i)
                    dst[(x + i) * 4 + 3] = p[i];
            }
        });
        frames.masks.emplace_back(mask, std::move(image));
    }
    return true;
}
#ifdef STAR_GPU_EFFECTS
namespace {
namespace ui = spiderui;
using fx::Op;
using fx::PassKind;
using Word = fx::Word;
namespace color {
#include "star_fx_color.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace color
namespace box {
#include "star_fx_box.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace box
namespace layer {
#include "star_fx_layer.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace layer
namespace outline {
#include "star_fx_outline.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 32, 8};
}  // namespace outline
namespace gaussian {
#include "star_fx_gaussian.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace gaussian
namespace noise {
#include "star_fx_noise.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace noise
namespace water {
#include "star_fx_water.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 32, 8};
}  // namespace water
namespace matte {
#include "star_fx_matte.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace matte
namespace extrema {
#include "star_fx_extrema.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace extrema
namespace median {
#include "star_fx_median.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace median
namespace region {
#include "star_fx_region.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace region
namespace geometry {
#include "star_fx_geometry.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace geometry
namespace motion {
#include "star_fx_motion.hpp"
constexpr ui::ImageKernel kernel{shader_code, sizeof(shader_code), 16, 8};
}  // namespace motion
const ui::ImageKernel* select(const fx::Pass& step) {
    switch (step.kind) {
    case PassKind::BlurX:
    case PassKind::BlurY:
        return step.p[4] ? &gaussian::kernel : &box::kernel;
    case PassKind::MinimumX:
    case PassKind::MinimumY:
    case PassKind::MaximumX:
    case PassKind::MaximumY:
        return &extrema::kernel;
    case PassKind::Pixel:
        switch (step.op) {
        case Op::Motion:
        case Op::Lens:
        case Op::Radial:
        case Op::Spin:
            return &motion::kernel;
        case Op::Median:
            return &median::kernel;
        case Op::Perlin:
            return step.p[0] >= float(16u << (int(step.p[1]) - 1)) ? &noise::kernel : &region::kernel;
        case Op::Border:
            return step.p[0] <= 4 ? &outline::kernel : &layer::kernel;
        case Op::Noise:
        case Op::Film:
            return &color::kernel;
        default:
            if (step.op >= Op::Border)
                return &layer::kernel;
            if (step.op >= Op::Pinch)
                return &geometry::kernel;
            if (step.op >= Op::Smooth)
                return &region::kernel;
            break;
        }
        break;
    default:
        break;
    }
    return &color::kernel;
}
// Fold consecutive per-channel transforms into one table, including each
// intermediate 8-bit rounding. The host retains the original editable nodes.
void chain(fx::Pass& into, const fx::Pass& next) {
    for (auto& x : into.table)
        x = (next.table[x & 255] & 255) | (next.table[x >> 8 & 255] & 0xff00) | (next.table[x >> 16 & 255] & 0xff0000) |
            0xff000000;
}
struct Builder {
    ui::ImagePlan plan;
    unsigned last{};
    unsigned input(const ui::Picture& image) {
        if (!image)
            return 0;
        plan.inputs.push_back(image);
        return unsigned(plan.inputs.size() - 1);
    }
    unsigned add(const ui::ImageKernel* kernel, unsigned current, unsigned original, unsigned type, unsigned opcode,
                 const std::array<float, 8>& p, float opacity, const Word* table = nullptr) {
        unsigned target = unsigned(plan.inputs.size());
        while (target == current || target == original)
            ++target;
        auto& step = plan.steps.emplace_back();
        step.kernel = kernel;
        step.source = current;
        step.base = original;
        step.output = target;
        step.uniforms.resize(20 + 256);
        auto* u = step.uniforms.data();
        u[0] = plan.inputs[0]->width;
        u[1] = plan.inputs[0]->height;
        u[2] = type;
        u[3] = opcode;
        std::memcpy(u + 4, p.data(), sizeof(p));
        u[12] = std::bit_cast<Word>(opacity);
        if (table)
            std::copy_n(table, 256, u + 20);
        if (kernel == &median::kernel || kernel == &outline::kernel)
            step.span_y = 2;
        if (kernel == &gaussian::kernel) {
            if (type == 5)
                step.span_x = 4;
            else
                step.span_y = 4;
        }
        if (kernel == &box::kernel) {
            const auto n = p[0] > 32 ? 32u : p[0] > 8 ? 16u : 8u;
            const bool vertical = type == 6 || type == 9 || type == 11;
            if (vertical)
                step.span_y = n;
            else
                step.span_x = n;
            u[15] = std::bit_cast<Word>(float(n));
        }
        if (kernel == &outline::kernel) {
            for (int i = 0; i <= 32; ++i) {
                float factor = p[4] ? std::clamp(p[0] + .5f - std::sqrt(float(i)), 0.f, 1.f) : float(i <= p[0] * p[0]);
                u[20 + i] = std::bit_cast<Word>(factor);
            }
        }
        if (kernel == &layer::kernel && opcode == unsigned(Op::Border) && p[0] <= 7) {
            const int r = int(std::ceil(p[0]));
            auto weight = [&](int x, int y) {
                float d = float(x * x + y * y);
                return p[4] ? std::clamp(p[0] + .5f - std::sqrt(d), 0.f, 1.f) : float(d <= p[0] * p[0]);
            };
            unsigned count = 0;
            for (int y = -r; y <= r; y += 2)
                for (int x = -r; x <= r; x += 2) {
                    auto a = weight(x, y + 1), b = weight(x + 1, y + 1), c = weight(x + 1, y), d = weight(x, y);
                    if (!(a + b + c + d))
                        continue;
                    auto* entry = u + 20 + 4 * count++;
                    entry[0] = std::bit_cast<Word>(float(x + 1));
                    entry[1] = std::bit_cast<Word>(float(y + 1));
                    auto pair = [](float x, float y) {
                        return Word(std::lround(x * 65535.f)) | (Word(std::lround(y * 65535.f)) << 16);
                    };
                    entry[2] = pair(a, b);
                    entry[3] = pair(c, d);
                }
            u[11] = std::bit_cast<Word>(float(count));
        }
        if (kernel == &motion::kernel) {
            constexpr float rad = std::numbers::pi_v<float> / 180.f;
            const int samples = std::clamp(int(p[5]), 5, 63);
            bool fixed = Op(opcode) == Op::Motion || Op(opcode) == Op::Lens;
            for (int i = 0; i < samples; ++i) {
                const float t = float(i) / (samples - 1) - .5f;
                std::array<float, 4> entry{};
                switch (Op(opcode)) {
                case Op::Motion: {
                    const auto d = (t + p[2] * .005f) * p[0];
                    entry = {p[6] * d, p[7] * d};
                    break;
                }
                case Op::Lens: {
                    float theta = 2.39996323f * i + p[3] * rad;
                    float sector = 2 * std::numbers::pi_v<float> / p[2];
                    const float factor = std::cos(.5f * sector) / std::cos(std::remainder(theta - p[3] * rad, sector));
                    float d = p[0] * std::sqrt(float(i) / samples) * std::lerp(factor, 1.f, p[4] / 100);
                    entry = {std::cos(theta) * d, std::sin(theta) * d};
                    break;
                }
                case Op::Radial:
                    entry[2] = -(t + .5f) * p[0] * .01f;
                    break;
                case Op::Spin:
                    entry = {0, 0, std::cos(t * p[0] * rad) - 1, std::sin(t * p[0] * rad)};
                    break;
                default:
                    break;
                }
                std::memcpy(u + 20 + 4 * i, entry.data(), sizeof(entry));
                // A fraction just below 0.5 can round up when added to a
                // large coordinate. Only use shared offsets when both
                // endpoints have the same nearest pixel displacement.
                if (fixed) {
                    for (int axis = 0; axis < 2; ++axis) {
                        int page = int(u[axis]) - 1;
                        int delta = int(std::floor(entry[axis] + .5f));
                        if (int(std::floor((float(page) + entry[axis]) + .5f)) - page != delta)
                            fixed = false;
                        u[22 + 4 * i + axis] = Word(delta);
                    }
                }
            }
            u[15] = std::bit_cast<Word>(float(fixed));
        }
        return last = target;
    }
    unsigned emit(const fx::Pass& s, unsigned in, unsigned base) {
        return add(select(s), in, base, unsigned(s.kind), unsigned(s.op), s.p, s.opacity, s.table.data());
    }
    void backdrop(const ui::Color& color, float opacity) {
        if (plan.steps.empty())
            add(&color::kernel, last, last, 23, 0, {1}, 1);
        auto& u = plan.steps.back().uniforms;
        u[13] |= 1;
        u[14] = std::bit_cast<Word>(opacity);
        u[16] = std::bit_cast<Word>(color.r);
        u[17] = std::bit_cast<Word>(color.g);
        u[18] = std::bit_cast<Word>(color.b);
        u[19] = std::bit_cast<Word>(color.a);
    }
};
}  // namespace
bool available() noexcept {
    return true;
}
static spiderui::Picture build(const Layers& frames, const fx::Stack& stack, Fallback fallback,
                               const spiderui::Picture& first = {}) {
    const auto& source = frames.source;
    if (!source || source->width > 16384 || source->height > 16384 ||
        (!source->compute && std::uint64_t(source->width) * source->height != source->rgba.size() / 4) ||
        !(frames.opacity >= 0 && frames.opacity <= 1))
        return {};
    bool changed = false, analysis = false;
    for (auto& m : stack.nodes)
        if (m.enabled && m.opacity > 0) {
            if (m.op == Op::Match || m.op == Op::AutoLevels) {
                // These nodes analyze their actual input. A node after another
                // transform requires the host's intermediate frame.
                if (changed || source->compute)
                    return {};
                analysis = true;
            }
            changed = true;
        }
    const fx::Grid grid{int(source->width), int(source->height), 1, frames.dpi};
    auto stats = frames.statistics;
    if (analysis && !stats)
        stats = std::make_shared<const fx::Statistics>(fx::analyze(source->rgba));
    auto passes = fx::prepare(grid, stack, stats.get());
    Builder b;
    b.plan.fallback = std::move(fallback);
    if (first)
        b.input(first);
    const auto source_slot = b.input(source);
    const unsigned below = b.input(frames.below);
    const unsigned above = b.input(frames.above);
    const unsigned mask = b.input(frames.mask);
    std::vector<unsigned> masks(stack.nodes.size());
    std::map<const Raster*, unsigned> bound;
    for (std::size_t i = 0; i < stack.nodes.size(); ++i) {
        auto& node = stack.nodes[i];
        if (!node.enabled || !node.opacity || !node.mask_enabled || !node.mask)
            continue;
        auto& slot = bound[node.mask.get()];
        if (!slot) {
            auto it = std::ranges::find_if(frames.masks, [&](auto& p) { return p.first == node.mask; });
            if (it == frames.masks.end() || !it->second || b.plan.inputs.size() >= ui::ImagePlan::max_slots - 3)
                return {};
            slot = b.input(it->second);
        }
        masks[i] = slot;
    }
    auto bind = [&](unsigned index, bool inverted) {
        auto& step = b.plan.steps.back();
        step.mask = index;
        step.uniforms[13] |= inverted ? 6u : 2u;
    };
    std::array<unsigned, 4> slots{};
    if (first) {
        // The cached texture is fully filtered, before applying node
        // opacity or coverage. Blend the two original 8-bit values once.
        auto& node = stack.nodes.front();
        slots[passes.outputs.front()] = b.add(&color::kernel, 0, source_slot, 23, 0, {node.opacity}, 1);
        if (masks.front())
            bind(masks.front(), node.mask_inverted);
    }
    const auto& steps = passes.steps;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        auto combined = steps[i];
        if (first && combined.node_index == 0)
            continue;
        auto current = slots.at(combined.input);
        auto orig = slots.at(combined.base);
        while (combined.kind == PassKind::Table && i + 1 < steps.size() && steps[i + 1].kind == PassKind::Table &&
               !masks.at(combined.node_index) && !masks.at(steps[i + 1].node_index)) {
            chain(combined, steps[++i]);
            combined.output = steps[i].output;
        }
        if ((combined.kind == PassKind::MinimumX || combined.kind == PassKind::MaximumX) &&
            combined.p[0] <= (combined.op == Op::Watercolor ? 10 : 6) && i + 1 < steps.size() &&
            steps[i + 1].node_index == combined.node_index) {
            const auto& last = steps[++i];
            slots.at(last.output) =
                b.add(combined.op == Op::Watercolor ? &water::kernel : &matte::kernel, current, orig,
                      unsigned(combined.kind), unsigned(combined.op), combined.p, last.opacity, combined.table.data());
            b.plan.steps.back().span_y = combined.op == Op::Watercolor ? 3 : 2;
        } else if (combined.kind == PassKind::BlurY && combined.p[4] && i + 1 < steps.size() &&
                   steps[i + 1].node_index == combined.node_index && steps[i + 1].kind == PassKind::Detail) {
            const auto& detail = steps[++i];
            slots.at(detail.output) = b.add(&gaussian::kernel, current, orig, 7, unsigned(combined.op), combined.p,
                                            detail.opacity, combined.table.data());
        } else
            slots.at(combined.output) = b.emit(combined, current, orig);
        auto index = combined.node_index;
        if (masks.at(index) && (i + 1 == steps.size() || steps[i + 1].node_index != index))
            bind(masks[index], stack.nodes.at(index).mask_inverted);
    }
    if (frames.mask && !stack.adjustment)
        b.add(&color::kernel, b.last, mask, 20, 0, {float(frames.invert_mask)}, 1);
    float opacity = frames.opacity;
    if (stack.adjustment) {
        if (opacity != 1 || frames.mask)
            b.add(&color::kernel, b.last, source_slot, 23, 0, {opacity}, 1);
        if (frames.mask)
            bind(mask, frames.invert_mask);
        opacity = 1;
    } else if (frames.below) {
        b.add(&color::kernel, b.last, below, 21, 0, {opacity, float(stack.texture())}, 1);
        opacity = 1;
    }
    if (frames.above) {
        if (opacity != 1)
            b.add(&color::kernel, b.last, b.last, 24, 0, {opacity}, 1);
        b.add(&color::kernel, above, b.last, 21, 0, {1}, 1);
        opacity = 1;
    }
    if (frames.paper)
        b.backdrop(*frames.paper, opacity);
    else if (opacity != 1)
        b.add(&color::kernel, b.last, b.last, 24, 0, {opacity}, 1);
    if (b.plan.steps.empty())
        return source;
    return std::make_shared<const ui::Image>(std::move(b.plan));
}
spiderui::Picture filtered(const Layers& frames, const fx::Stack& stack, Fallback fallback) {
    return build(frames, stack, std::move(fallback));
}
#else
bool available() noexcept {
    return false;
}
spiderui::Picture filtered(const Layers&, const fx::Stack&, Fallback) {
    return {};
}
#endif
spiderui::Picture preview(Prefix& held, std::size_t edited, const Layers& frames, const fx::Stack& stack,
                          Fallback fallback, bool opacity_only) {
#ifdef STAR_GPU_EFFECTS
    // Opacity sits after the first operator and before its mask. The same
    // arithmetic applies to blur, detail, geometry and layer effects. Tone
    // tables fold their strength into the lookup and take the regular path.
    if (opacity_only && !edited && !stack.nodes.empty() && frames.source && !frames.source->compute) {
        const auto& n = stack.nodes.front();
        if (n.enabled && n.opacity > 0 && fx::describe(n.op).group != fx::Group::Tone) {
            fx::Stack base{{n}};
            auto& node = base.nodes.front();
            node.opacity = 1;
            node.mask.reset();
            node.mask_source.reset();
            if (!held.picture || held.input != frames.source || held.dpi != frames.dpi || held.stack != base) {
                Layers raw;
                raw.source = frames.source;
                raw.dpi = frames.dpi;
                held = {frames.source, filtered(raw, base, fallback), std::move(base), frames.dpi};
            }
            if (held.picture && held.picture != frames.source)
                return build(frames, stack, std::move(fallback), held.picture);
        }
    }
#else
    (void)opacity_only;
#endif
    // Adjustments with a mask mix with the original backing. Texture
    // changes the final blend even when its node belongs to the prefix.
    if (!edited || edited >= stack.nodes.size() || !frames.source || frames.source->compute ||
        (stack.adjustment && (frames.mask || frames.opacity != 1)) || stack.texture()) {
        held = {};
        return filtered(frames, stack, std::move(fallback));
    }
    fx::Stack lead;
    lead.nodes.assign(stack.nodes.begin(), stack.nodes.begin() + edited);
    if (!held.picture || held.input != frames.source || held.dpi != frames.dpi || held.stack != lead) {
        Layers base;
        base.source = frames.source;
        base.dpi = frames.dpi;
        base.masks = frames.masks;
        base.statistics = frames.statistics;
        held = {frames.source, filtered(base, lead, fallback), std::move(lead), frames.dpi};
    }
    if (!held.picture)
        return {};
    Layers tail = frames;
    tail.source = held.picture;
    fx::Stack rest;
    rest.adjustment = stack.adjustment;
    rest.nodes.assign(stack.nodes.begin() + edited, stack.nodes.end());
    return filtered(tail, rest, std::move(fallback));
}
}  // namespace retas::studio::effects
