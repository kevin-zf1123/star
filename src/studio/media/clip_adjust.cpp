#include "clip_effects.hpp"
#include "clip_store.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace retas::studio::media::clip_detail {
namespace {
using fx::Op;
// Each section has its own byte length. A future recipe can be kept intact
// even when its controls cannot be represented in the current editor.
void field(Reader& r, std::string_view name) {
    supports(r.u32() == name.size());
    for (unsigned char c : name)
        supports(r.u16() == c);
}
unsigned rgb(Reader& r) {
    const auto red = r.u32() >> 24, green = r.u32() >> 24, blue = r.u32() >> 24;
    return (red << 16) | (green << 8) | blue;
}
struct Ramp {
    std::vector<fx::Stop> stops;
    std::vector<unsigned> alpha;
};
Ramp gradient(Reader& r) {
    auto table = r.section();
    const auto header = table.u32(), size = table.u32(), count = table.u32();
    supports(header >= 24 && size >= 28 && count >= 2 && count <= 64);
    table.take(header - 12);
    Ramp ramp;
    for (unsigned i = 0; i < count; ++i) {
        Reader stop(table.take(size));
        const auto color = rgb(stop);
        ramp.alpha.push_back(stop.u32() >> 24);
        stop.u32();
        const auto at = stop.u32();
        supports(at <= 0x8000 && (ramp.stops.empty() || ramp.stops.back().position < at / 32768.f));
        ramp.stops.push_back({at / 32768.f, color});
        const auto curve = stop.u32();
        supports(curve <= 64);
        table.take(8 * curve);
    }
    return ramp;
}
fx::Stack correction(const Bytes& data) {
    fx::Stack result;
    result.adjustment = true;
    Reader in(data);
    const auto kind = in.u32();
    auto r = in.section();
    auto append = [&](Op op) -> fx::Node& { return result.nodes.emplace_back(fx::make(op)); };
    auto basic = [&](Op op) {
        auto& node = append(op);
        for (unsigned j = 0; j < fx::describe(op).count; ++j)
            fx::change(node, j, float(r.i32()));
    };
    switch (kind) {
    case 1:
        basic(Op::Brightness);
        break;
    case 2:
        // Master and RGB use five 16-bit values each. Remaining records are
        // reserved channels and travel in the original native parameter blob.
        for (unsigned channel = 0; channel < 4; ++channel) {
            const auto lo = r.u16(), mid = r.u16(), hi = r.u16(), black = r.u16(), white = r.u16();
            if (channel && !lo && mid == 0x7fff && hi == 65535 && !black && white == 65535)
                continue;
            supports(hi > lo);
            auto& node = append(Op::Levels);
            const float center = std::clamp(float(mid - lo) / float(hi - lo), 0.0001f, 0.9999f);
            node.p = {std::min(lo / 257.f, 254.f),
                      std::max(hi / 257.f, 1.f),
                      std::clamp(-std::log2(center), .1f, 5.f),
                      black / 257.f,
                      white / 257.f,
                      float(channel)};
        }
        break;
    case 3:
        for (unsigned channel = 0; channel < 4; ++channel) {
            Reader curve(r.take(130));
            const auto n = curve.u16();
            supports(n >= 2 && n <= 32);
            auto node = fx::make(Op::Curve);
            node.p[0] = float(channel);
            node.stops.clear();
            bool identical = true;
            for (unsigned i = 0; i < n; ++i) {
                const auto x = curve.u16(), y = curve.u16();
                identical = identical && x == y;
                node.stops.push_back({x / 65535.f, ((y + 128u) / 257u) * 0x010101});
            }
            if (!identical || !channel)
                result.nodes.push_back(std::move(node));
        }
        break;
    case 4:
        basic(Op::HSL);
        break;
    case 5: {
        const bool keep = r.u32() != 0;
        for (unsigned k = 1; k <= 3; ++k) {
            const auto c = r.i32(), m = r.i32(), y = r.i32();
            if (c || m || y || k == 2)
                append(Op::Balance).p = {float(c), float(m), float(y), float(k), float(keep)};
        }
        break;
    }
    case 6:
        append(Op::Invert);
        break;
    case 7:
        basic(Op::Posterize);
        break;
    case 8:
        basic(Op::Threshold);
        break;
    case 9:
        append(Op::Gradient).stops = gradient(r).stops;
        break;
    default:
        throw Unsupported{};
    }
    fx::validate(result);
    return result;
}
ScreenTone read_tone(const Bytes& data) {
    Reader r(data);
    supports(r.u32() <= data.size() && r.u32() == 2);
    field(r, "EffectEdge");
    r.take(24);
    field(r, "EffectTone");
    ScreenTone tone;
    tone.enabled = r.u32() != 0;
    if (!tone.enabled)
        return tone;
    r.f64();
    r.u32();
    const auto mode = r.u32();
    tone.source = mode == 2   ? ScreenTone::Source::Fixed
                  : mode == 1 ? ScreenTone::Source::Alpha
                              : ScreenTone::Source::Brightness;
    tone.density = r.u32();
    const double frequency = r.f64();
    supports(frequency >= 1 && frequency <= 240);
    tone.frequency = unsigned(std::round(frequency));
    const unsigned shape = r.u32();
    if (shape == 2)
        tone.shape = ScreenTone::Shape::Lines;
    if (shape == 3)
        tone.shape = ScreenTone::Shape::Diamonds;
    if (shape == 4)
        tone.shape = ScreenTone::Shape::Crosses;
    r.u32();
    tone.degrees = r.u32() % 180;
    supports(tone.valid());
    return tone;
}
// Effect records have independent versioned payloads. Preserve every
// uninterpreted byte in NativeEffects and project only recognized records.
void layer_effects(ClipLayout::NativeEffects& n) {
    auto record = [&](std::string_view title) -> std::optional<Reader> {
        Writer tag;
        tag.u32(unsigned(title.size()));
        for (unsigned char c : title)
            tag.u16(c);
        auto pos = std::ranges::search(n.effect, tag.data);
        if (pos.empty())
            return {};
        return Reader(std::span<const std::uint8_t>(pos.end(), n.effect.end()));
    };
    using Optional = std::optional<Reader>;
    auto add = [&](fx::Node node) {
        if (n.original.nodes.size() < fx::max_nodes)
            n.original.nodes.push_back(std::move(node));
    };
    if (Optional line = record("EffectLine"); line && line->remaining() >= 16) {
        const auto size = line->u32();
        if (size >= 16 && size - 4 <= line->remaining() && line->u32() == 1) {
            auto node = fx::make(Op::Extract);
            const auto black = line->u32();
            const auto level = line->u32() >> 24;
            fx::change(node, 3, black ? float(255 - level) : 0.f);
            if (size >= 36 && line->remaining() >= 20) {
                line->take(8);
                fx::change(node, 0, 1.f + line->u32());
                line->u32();
                fx::change(node, 1, float(line->u32()));
                if (size >= 88 && line->remaining() >= 52) {
                    line->take(16);
                    auto count = line->u32();
                    if (count == 4) {
                        unsigned flags = 0;
                        for (unsigned i = 0; i < 4; ++i) {
                            const auto axis = line->u32();
                            if (line->u32() && axis < 4)
                                flags |= 1u << axis;
                        }
                        node.p[5] = float(flags);
                    }
                }
            }
            add(std::move(node));
        }
    }
    if (Optional texture = record("EffectTextureMap"); texture && texture->remaining() >= 16) {
        if (texture->u32() == 16 && texture->u32() == 1) {
            auto node = fx::make(Op::Texture);
            fx::change(node, 0, float(texture->u32()));
            fx::change(node, 1, float(texture->u32() >> 24));
            add(std::move(node));
        }
    }
    if (n.tone.enabled) {
        auto t = fx::make(Op::Tone);
        t.p = {float(n.tone.frequency), float(n.tone.density), float(n.tone.degrees), float(n.tone.shape),
               float(n.tone.source)};
        add(std::move(t));
    }
    bool watercolor = false;
    if (Optional water = record("EffectWaterEdge"); water && water->remaining() >= 40) {
        if (water->u32() >= 40 && water->u32() == 1) {
            watercolor = true;
            auto node = fx::make(Op::Watercolor);
            for (unsigned j = 0; j < 4; ++j) {
                const auto v = water->f64();
                if (std::isfinite(v) && std::abs(v) < 10000)
                    fx::change(node, std::array{0u, 2u, 1u, 3u}[j], float(v));
            }
            add(std::move(node));
        }
    }
    if (Optional border = record("EffectEdge");
        !watercolor && border && border->remaining() >= 24 && border->u32() == 1) {
        const auto width = border->f64();
        auto node = fx::make(Op::Border);
        if (std::isfinite(width) && std::abs(width) < 10000)
            fx::change(node, 0, float(width));
        for (unsigned k = 1; k < 4; ++k)
            node.p[k] = float(border->u32() >> 24);
        add(std::move(node));
    }
}
struct Fill {
    Ramp ramp;
    unsigned geometry{}, spread{}, solid{}, color{};
    double x{}, y{}, dx{}, dy{};
};
std::optional<Fill> recipe(const ClipLayout::Fill& f) {
    try {
        Reader r(f.recipe);
        supports(r.u32() <= f.recipe.size() && r.u32() == 2);
        field(r, "GradationData");
        Fill s;
        s.ramp = gradient(r);
        field(r, "GradationSetting");
        s.geometry = r.u32();
        s.spread = r.u32();
        r.u32();
        r.take(24);
        auto x = r.f64(), y = r.f64();
        s.x = x + f.x;
        s.y = y + f.y;
        s.dx = r.f64() - x;
        s.dy = r.f64() - y;
        supports(std::isfinite(s.x) && std::isfinite(s.y) && std::isfinite(s.dx) && std::isfinite(s.dy));
        if (r.remaining()) {
            field(r, "GradationSettingAdd0001");
            auto extra = r.section();
            s.solid = extra.u32();
            s.color = rgb(extra);
        }
        return s;
    } catch (const Unsupported&) {
    } catch (const FormatError&) {
    }
    return {};
}
}  // namespace
bool solid_fill(const ClipLayout::Fill& f) {
    const auto decoded = recipe(f);
    return decoded && decoded->solid;
}
void project_fill(const ClipLayout::Fill& f, retas::Raster& target) {
    const auto data = recipe(f);
    if (!data)
        return;
    const auto& s = *data;
    if (s.solid) {
        constexpr int side = retas::Raster::tile_side;
        auto tile = std::make_shared<Bytes>(target.tile_bytes(), 255);
        for (std::size_t i = 0; i < tile->size(); i += 4) {
            (*tile)[i] = std::uint8_t(s.color);
            (*tile)[i + 1] = std::uint8_t(s.color >> 8);
            (*tile)[i + 2] = std::uint8_t(s.color >> 16);
        }
        for (int y = 0; y * side < target.height; ++y)
            for (int x = 0; x * side < target.width; ++x)
                target.tiles[{x, y}] = tile;
        return;
    }
    const auto& stops = s.ramp.stops;
    const auto den = s.dx * s.dx + s.dy * s.dy;
    if (!std::isfinite(den) || den < 1e-12)
        return;
    for (int y = 0; y < target.height; ++y)
        for (int x = 0; x < target.width;) {
            const auto row = target.writable_row8(x, y);
            check(row.count > 0);
            const int n = std::min(row.count, target.width - x);
            for (int j = 0; j < n; ++j) {
                const double dx = x + j + .5 - s.x, dy = y + .5 - s.y;
                auto t = s.geometry ? std::hypot(dx, dy) / std::sqrt(den) : (dx * s.dx + dy * s.dy) / den;
                if (!std::isfinite(t))
                    t = 0;
                if (s.spread == 1)
                    t -= std::floor(t);
                if (s.spread == 2)
                    t = 1 - std::abs(std::fmod(std::abs(t), 2.) - 1);
                auto high = std::lower_bound(stops.begin() + 1, stops.end() - 1, t,
                                             [](auto& a, double v) { return a.position < v; });
                const auto low = high - 1;
                const auto index = std::size_t(low - stops.begin());
                const auto p = std::clamp((t - low->position) / (high->position - low->position), 0., 1.);
                auto blend = [&](unsigned a, unsigned b) {
                    return std::uint8_t(std::lerp(double(a & 255), double(b & 255), p) + .5);
                };
                row.r[j] = blend(low->color >> 16, high->color >> 16);
                row.g[j] = blend(low->color >> 8, high->color >> 8);
                row.b[j] = blend(low->color, high->color);
                row.a[j] =
                    (s.spread == 3 && (t < 0 || t > 1)) ? 0 : blend(s.ramp.alpha[index], s.ramp.alpha[index + 1]);
            }
            x += n;
        }
}
void read_native_effects(Layer& layer, const Query& row) {
    const auto attached = row.integer("LayerEffectAttached");
    const bool tint = layer.line_color && !layer.vector && layer.type != 1584;
    if (layer.type != 4098 && !attached && !layer.fill && !tint)
        return;
    auto n = std::make_shared<ClipLayout::NativeEffects>();
    n->version = row.integer("FilterLayerV132");
    n->mixing = row.integer("FilterLayerColorMixingInfo");
    n->fill_mixing = row.integer("GradationFillColorMixingInfo");
    n->mask_flags = row.integer("LayerMasking");
    if (layer.type == 4098) {
        n->correction = row.data("FilterLayerInfo");
        n->original.adjustment = true;
        try {
            n->original = correction(n->correction);
        } catch (const Unsupported&) {
        } catch (const FormatError&) {
        } catch (const std::invalid_argument&) {
        }
        layer.effects = n->original;
    }
    if (attached) {
        n->effect = row.data("LayerEffectInfo");
        n->render = {row.integer("EffectLayerRenderType"),  row.integer("EffectRenderType"),
                     row.integer("EffectReferAreaType"),    row.integer("EffectSetUpdateRectType"),
                     row.integer("EffectOffscreenFixType"), row.integer("EffectOffscreenMoveType")};
        n->edge_render = row.integer("LayerEffectEdgeNewRender");
        try {
            n->tone = read_tone(n->effect);
        } catch (const Unsupported&) {
        } catch (const FormatError&) {
        }
        layer_effects(*n);
        layer.effects = n->original;
    }
    if (tint) {
        auto& color = n->layer_color.emplace();
        color = {row.integer("DrawColorMainRed"),
                 row.integer("DrawColorMainGreen"),
                 row.integer("DrawColorMainBlue"),
                 row.integer("DrawColorSubRed", UINT32_MAX),
                 row.integer("DrawColorSubGreen", UINT32_MAX),
                 row.integer("DrawColorSubBlue", UINT32_MAX)};
        auto& op = n->original.nodes.emplace_back(fx::make(Op::LayerColor));
        for (unsigned i = 0; i < color.size(); ++i)
            op.p[i] = float(std::uint32_t(color[i]) >> 24);
        layer.effects = n->original;
    }
    layer.native = std::move(n);
}
void write_native_effects(ClipStore& store, Id id, const ClipLayout::NativeEffects& n) {
    if (n.layer_color) {
        store.ensure("Layer", {"DrawColorEnable", "DrawColorMainRed", "DrawColorMainGreen", "DrawColorMainBlue",
                               "DrawColorSubRed", "DrawColorSubGreen", "DrawColorSubBlue"});
        const auto& c = *n.layer_color;
        supports(
            store.change("UPDATE Layer SET DrawColorEnable=1,DrawColorMainRed=?,DrawColorMainGreen=?,"
                         "DrawColorMainBlue=?,DrawColorSubRed=?,DrawColorSubGreen=?,DrawColorSubBlue=? WHERE MainId=?",
                         c[0], c[1], c[2], c[3], c[4], c[5], id) == 1);
    }
    if (n.original.adjustment) {
        supports(
            store.change(
                "UPDATE Layer SET LayerType=4098,FilterLayerInfo=?,FilterLayerV132=?,FilterLayerColorMixingInfo=?,"
                "LayerMasking=?,SpecialRenderType=13,SetRenderThumbnailInfoType=20,DrawRenderThumbnailType=20 WHERE MainId=?",
                n.correction, n.version, n.mixing, n.mask_flags, id) == 1);
    }
    if (n.fill_mixing)
        store.change("UPDATE Layer SET GradationFillColorMixingInfo=? WHERE MainId=?", n.fill_mixing, id);
    if (!n.effect.empty()) {
        auto& v = n.render;
        supports(
            store.change(
                "UPDATE Layer SET LayerEffectAttached=1,LayerEffectInfo=?,LayerEffectEdgeNewRender=?,EffectLayerRenderType=?,"
                "EffectRenderType=?,EffectReferAreaType=?,EffectSetUpdateRectType=?,EffectOffscreenFixType=?,EffectOffscreenMoveType=? WHERE MainId=?",
                n.effect, n.edge_render, v[0], v[1], v[2], v[3], v[4], v[5], id) == 1);
    }
}
}  // namespace retas::studio::media::clip_detail
