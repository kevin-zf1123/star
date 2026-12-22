#include "psd_preview.hpp"

#include "../../io/image/psd_source.hpp"
#include "retas/brush/engine.hpp"
#include <algorithm>
#include <map>
#include <vector>
#include <utility>

namespace retas::studio::media {
namespace {
using Mode = brush::Composite;
using Record = psd_detail::LayerRecord;
using Page = psd_detail::Psd;

Mode blend_mode(std::string_view name) {
    // The keys are four bytes. Several include a trailing space.
    constexpr std::pair<std::string_view, Mode> keys[] = {
        {"dark", Mode::Darken},    {"mul ", Mode::Multiply},   {"idiv", Mode::Burn},        {"lbrn", Mode::LinearBurn},
        {"dkCl", Mode::Darker},    {"lite", Mode::Lighten},    {"scrn", Mode::Screen},      {"div ", Mode::Dodge},
        {"lddg", Mode::Add},       {"lgCl", Mode::Lighter},    {"over", Mode::Overlay},     {"sLit", Mode::SoftLight},
        {"hLit", Mode::HardLight}, {"vLit", Mode::VividLight}, {"lLit", Mode::LinearLight}, {"pLit", Mode::PinLight},
        {"hMix", Mode::HardMix},   {"diff", Mode::Difference}, {"smud", Mode::Exclusion},   {"fsub", Mode::Subtract},
        {"fdiv", Mode::Divide},    {"hue ", Mode::Hue},        {"sat ", Mode::Saturation},  {"colr", Mode::Color},
        {"lum ", Mode::Luminosity}};
    for (const auto& [key, mode] : keys)
        if (name == key)
            return mode;
    return Mode::Normal;
}

struct Bounds {
    int x{}, y{}, end_x{}, end_y{};
    bool empty() const { return x >= end_x || y >= end_y; }
    void include(Bounds other) {
        if (empty())
            *this = other;
        else if (!other.empty())
            *this = {std::min(x, other.x), std::min(y, other.y), std::max(end_x, other.end_x),
                     std::max(end_y, other.end_y)};
    }
};

struct Surface {
    Raster image;
    Bounds area;
    void apply(const Page& psd, const Record& node) {
        if (area.empty() || (!node.mask && node.info.opacity == 255))
            return;
        const auto mask = psd_detail::mask(psd, node);
        if (!mask && node.info.opacity == 255)
            return;
        for (auto y = area.y; y < area.end_y; ++y)
            for (auto x = area.x; x < area.end_x; ++x) {
                auto p = image.pixel(x, y);
                if (!p.a)
                    continue;
                unsigned alpha = node.info.opacity;
                if (mask) {
                    const auto& m = *node.mask;
                    const auto u = static_cast<std::int64_t>(x) - m.bounds.x - ((m.flags & 1) ? node.info.x : 0);
                    const auto v = static_cast<std::int64_t>(y) - m.bounds.y - ((m.flags & 1) ? node.info.y : 0);
                    unsigned coverage = u >= 0 && v >= 0 && u < mask->width && v < mask->height
                                            ? mask->pixel(static_cast<int>(u), static_cast<int>(v)).a / 257u
                                            : m.outside;
                    if (m.flags & 4)
                        coverage = 255 - coverage;
                    coverage = 255 - ((255 - coverage) * m.density + 127) / 255;
                    alpha = (alpha * coverage + 127) / 255;
                }
                p.a = static_cast<std::uint16_t>((p.a * alpha + 127) / 255);
                image.set_pixel(x, y, p);
            }
    }
    void paint(Surface top, Mode mode, bool clip) {
        if (top.area.empty())
            return;
        if (area.empty() && !clip) {
            *this = std::move(top);
            return;
        }
        auto box = top.area;
        if (clip) {
            box = {std::max(box.x, area.x), std::max(box.y, area.y), std::min(box.end_x, area.end_x),
                   std::min(box.end_y, area.end_y)};
        } else {
            area.include(box);
        }
        for (int y = box.y; y < box.end_y; ++y)
            for (int x = box.x; x < box.end_x; ++x) {
                auto src = top.image.pixel(x, y);
                if (!src.a)
                    continue;
                auto dst = image.pixel(x, y);
                if (clip && !dst.a)
                    continue;
                const auto alpha = dst.a;
                if (clip)
                    dst.a = 65535;
                auto value = mode == Mode::Normal ? over(dst, src) : brush::composite(dst, src, mode, 32768, 32768);
                if (clip)
                    value.a = alpha;
                image.set_pixel(x, y, value);
            }
    }
};

bool folder(const Record& node) {
    return node.info.section == 1 || node.info.section == 2;
}

// PSD records run from the bottom of the stack to the top. Walk backwards
// from the requested folder, pairing its dividers without touching siblings.
struct Group {
    const Page& page;
    std::map<std::size_t, std::vector<std::size_t>> children;
    Group(const Page& psd, std::size_t owner) : page(psd) {
        if (owner >= psd.layers.size() || psd.layers[owner].info.section == 3)
            throw FormatError(0, "Invalid PSD layer index");
        if (!folder(psd.layers[owner]))
            return;
        std::vector<std::size_t> parents{owner};
        for (auto i = owner; i-- > 0 && !parents.empty();) {
            const auto& child = psd.layers[i];
            if (child.info.section == 3) {
                parents.pop_back();
                continue;
            }
            children[parents.back()].push_back(i);
            if (folder(child)) {
                if (parents.size() >= 128)
                    throw FormatError(0, "PSD folder nesting exceeds supported limits");
                parents.push_back(i);
            }
        }
        if (!parents.empty())
            throw FormatError(0, "Missing PSD folder divider");
    }
    Surface render(std::size_t index) {
        const auto& node = page.layers[index];
        const auto& b = node.info;
        if (!folder(node)) {
            const auto end_x = std::clamp<std::int64_t>(static_cast<std::int64_t>(b.x) + b.width, 0, page.width);
            const auto end_y = std::clamp<std::int64_t>(static_cast<std::int64_t>(b.y) + b.height, 0, page.height);
            Surface out{psd_detail::layer(page, index),
                        {std::max(0, b.x), std::max(0, b.y), static_cast<int>(end_x), static_cast<int>(end_y)}};
            out.apply(page, node);
            return out;
        }
        Surface out{page.blank(), {}};
        const auto& rows = children[index];
        // Clip each stack to its own base before compositing that base into
        // the folder. Hidden bases never reveal their clipped children.
        for (auto i = rows.size(); i;) {
            const auto base = rows[--i];
            const auto& source = page.layers[base];
            const bool visible = source.info.visible && source.info.opacity && !source.clipped;
            auto part = visible ? render(base) : Surface{};
            while (i && page.layers[rows[i - 1]].clipped) {
                const auto child = rows[--i];
                const auto& layer = page.layers[child];
                if (!part.area.empty() && layer.info.visible && layer.info.opacity)
                    part.paint(render(child), blend_mode(layer.mode), true);
            }
            if (visible)
                out.paint(std::move(part), blend_mode(source.mode), false);
        }
        out.apply(page, node);
        return out;
    }
};
}  // namespace

Raster psd_reference(std::span<const std::uint8_t> bytes, std::size_t index) {
    auto psd = psd_detail::read(bytes);
    return Group(psd, index).render(index).image;
}
}  // namespace retas::studio::media
