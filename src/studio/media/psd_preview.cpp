#include "psd_preview.hpp"
#include "psd_effects.hpp"

#include "../../io/image/psd_source.hpp"
#include "retas/brush/engine.hpp"
#include "retas/layer_plane.hpp"
#include "retas/capacity.hpp"
#include "../../document/layer_groups.hpp"
#include <algorithm>
#include <map>
#include <vector>
#include <utility>

namespace retas::studio::media {
namespace {
using Mode = brush::Composite;
using Record = psd_detail::LayerRecord;
using Page = psd_detail::Psd;

// The keys are four bytes. Several include a trailing space.
constexpr std::pair<std::string_view, Mode> keys[] = {
    {"dark", Mode::Darken},    {"mul ", Mode::Multiply},   {"idiv", Mode::Burn},        {"lbrn", Mode::LinearBurn},
    {"dkCl", Mode::Darker},    {"lite", Mode::Lighten},    {"scrn", Mode::Screen},      {"div ", Mode::Dodge},
    {"lddg", Mode::Add},       {"lgCl", Mode::Lighter},    {"over", Mode::Overlay},     {"sLit", Mode::SoftLight},
    {"hLit", Mode::HardLight}, {"vLit", Mode::VividLight}, {"lLit", Mode::LinearLight}, {"pLit", Mode::PinLight},
    {"hMix", Mode::HardMix},   {"diff", Mode::Difference}, {"smud", Mode::Exclusion},   {"fsub", Mode::Subtract},
    {"fdiv", Mode::Divide},    {"hue ", Mode::Hue},        {"sat ", Mode::Saturation},  {"colr", Mode::Color},
    {"lum ", Mode::Luminosity}};
Mode blend_mode(std::string_view name) {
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

// Include both the drawable paper and the imported pixels. A clipped preview
// cannot be written back over a layer that extends outside the document.
Rect editable_bounds(const Page& page, const Record& row, bool& simplified) {
    std::int64_t left{}, top{}, right = page.width, bottom = page.height;
    auto include = [&](std::int64_t x, std::int64_t y, int w, int h) {
        if (w <= 0 || h <= 0)
            return;
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x + w);
        bottom = std::max(bottom, y + h);
    };
    const auto& box = row.info;
    include(box.x, box.y, box.width, box.height);
    if (row.mask) {
        const auto& m = *row.mask;
        const bool relative = m.flags & 1;
        include(std::int64_t(m.bounds.x) + (relative ? box.x : 0), std::int64_t(m.bounds.y) + (relative ? box.y : 0),
                m.bounds.width, m.bounds.height);
    }
    const auto limit = page.large ? 300000 : 30000;
    if (right - left > limit || bottom - top > limit) {
        simplified = true;
        return {0, 0, page.width, page.height};
    }
    return {int(left), int(top), int(right - left), int(bottom - top)};
}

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

std::string_view psd_blend_key(std::uint8_t mode) {
    if (mode == LayerAppearance::pass_through)
        return "pass";
    if (mode == std::uint8_t(Mode::Normal))
        return "norm";
    for (const auto& [key, value] : keys)
        if (mode == std::uint8_t(value))
            return key;
    throw std::invalid_argument("picture.saveCopy");
}

Raster psd_reference(std::span<const std::uint8_t> bytes, std::size_t index) {
    auto psd = psd_detail::read(bytes);
    return Group(psd, index).render(index).image;
}
DocumentData psd_drawing(std::span<const std::uint8_t> bytes, NativePreferenceEncoding encoding, bool& simplified) {
    const auto page = psd_detail::read(bytes);
    simplified |= page.gray || page.channels > 4;
    auto data = make_document(page.width, page.height, 32, page.dpi);
    const auto& records = page.layers;
    if (records.empty()) {
        auto image = decode_psd(bytes);
        // PSD files without layers have no explicit alpha channel in the
        // three-channel variant. Preserve opaque white pixels on import.
        if (page.channels == (page.gray ? 1u : 3u))
            for (int y = 0; y < image.height; ++y)
                for (int x = 0; x < image.width; ++x)
                    if (!image.pixel(x, y).a)
                        image.set_pixel(x, y, Pixel::rgba8(255, 255, 255));
        if (page.bits == 16)
            data = make_document(page.width, page.height, 64, page.dpi);
        data.active_plane()->raster = std::move(image);
        data.active_plane()->pixels_changed = true;
        return data;
    }
    if (page.bits == 16)
        data = make_document(page.width, page.height, 64, page.dpi);
    auto title = [](const PsdLayerInfo& info, std::size_t i) {
        auto name = info.unicode_name;
        if (name.empty() && !info.name.empty())
            for (auto code : {65001u, 932u, 936u, 1252u})
                try {
                    name = decode_native_preference_text(info.name, NativePreferenceEncoding{code});
                    if (!name.empty())
                        break;
                } catch (const std::exception&) {
                }
        if (name.empty() || !folders::valid_name(name))
            name = "Layer " + std::to_string(i + 1);
        return name;
    };
    const auto percent = [](unsigned n) { return std::uint8_t((n * 100 + 127) / 255); };
    std::vector<folders::Id> parents(records.size()), stack{0};
    std::size_t remaining = std::ranges::count_if(records, [](auto& r) { return !r.info.section; });
    if (remaining > 65535)
        throw FormatError(0, "Too many PSD layers");
    for (std::size_t i = records.size(); i-- > 0;) {
        const auto& row = records[i];
        simplified |=
            row.rendered_effects || (row.mode != "pass" && row.mode != "norm" && blend_mode(row.mode) == Mode::Normal);
        if (folder(row)) {
            if (stack.size() > folders::max_depth || data.groups.size() >= folders::max_groups)
                throw FormatError(0, "PSD group limit");
            auto id = data.groups.size() + 1;
            const auto mode = row.mode == "pass" ? LayerAppearance::pass_through : std::uint8_t(blend_mode(row.mode));
            data.groups.push_back(
                {id, stack.back(), remaining, title(row.info, i), mode, percent(row.info.opacity), row.info.visible});
            stack.push_back(id);
            simplified |= row.mask.has_value() || row.clipped;
        } else if (row.info.section == 3) {
            if (stack.size() == 1)
                throw FormatError(0, "Invalid PSD folder divider");
            stack.pop_back();
        } else if (!row.info.section) {
            parents[i] = stack.back();
            --remaining;
        } else
            simplified = true;
    }
    if (stack.size() != 1)
        throw FormatError(0, "Unclosed PSD folder");
    data.layers.clear();
    std::uint64_t total = 0;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const auto& row = records[i];
        if (row.info.section)
            continue;
        LayerCreateOptions opt;
        opt.depth = page.bits == 16 ? 64 : 32;
        try {
            opt.name = encode_native_preference_text(title(row.info, i), encoding);
        } catch (const std::exception&) {
            simplified = true;
            opt.name = ascii("Layer " + std::to_string(i + 1));
        }
        if (opt.name.size() > 255) {
            simplified = true;
            opt.name = ascii("Layer " + std::to_string(i + 1));
        }
        auto part = make_layer(data.base, opt);
        part.common.flags[1] = row.info.visible;
        part.common.flags[2] = 0;
        part.common.opacity = percent(row.info.opacity);
        part.appearance.group = parents[i];
        part.appearance.blend = std::uint8_t(blend_mode(row.mode));
        part.appearance.clipped = row.clipped;
        part.appearance.lock_alpha = row.lock_alpha;
        auto& target = part.planes.front();
        target.common.name = part.common.name;
        const auto bounds = editable_bounds(page, row, simplified);
        part.common.x = bounds.x;
        part.common.y = bounds.y;
        part.common.width = target.common.width = bounds.width;
        part.common.height = target.common.height = bounds.height;
        try {
            auto pixels = psd_detail::layer(page, i, bounds);
            total += std::uint64_t(pixels.tiles.size()) * pixels.tile_bytes();
            if (total > capacity::bytes)
                throw std::length_error("reference.invalid");
            target.raster = std::move(pixels);
            target.pixels_changed = true;
        } catch (const FormatError&) {
            // Keep a named, editable empty layer when an adjustment or
            // live effect has no stored RGB channels.
            if (!row.rendered_effects)
                throw;
            target.raster.emplace(bounds.width, bounds.height, opt.depth, page.dpi);
            simplified = true;
        }
        if (row.mask) {
            const auto& m = *row.mask;
            auto enabled = row;
            enabled.mask->flags &= ~2u;
            if (auto original = psd_detail::mask(page, enabled)) {
                auto mask = std::make_shared<Raster>(bounds.width, bounds.height, 8, page.dpi);
                auto coverage = [&](unsigned c) {
                    if (m.flags & 4)
                        c = 255 - c;
                    return 255 - ((255 - c) * m.density + 127) / 255;
                };
                const auto outside = coverage(m.outside);
                const bool invert = outside == 255;
                const auto fill = std::uint8_t(invert ? 0 : outside);
                if (fill) {
                    auto full = std::make_shared<Bytes>(mask->tile_bytes(), fill);
                    for (int y = 0; y < mask->height; y += Raster::tile_side)
                        for (int x = 0; x < mask->width; x += Raster::tile_side)
                            mask->tiles.emplace(TileCoord{x / Raster::tile_side, y / Raster::tile_side}, full);
                }
                const auto dx = std::int64_t(m.bounds.x) + ((m.flags & 1) ? row.info.x : 0) - bounds.x;
                const auto dy = std::int64_t(m.bounds.y) + ((m.flags & 1) ? row.info.y : 0) - bounds.y;
                for (int y = 0; y < original->height; ++y) {
                    if (y + dy < 0 || y + dy >= mask->height)
                        continue;
                    for (int x = 0; x < original->width; ++x) {
                        if (x + dx < 0 || x + dx >= mask->width)
                            continue;
                        const int u = int(x + dx), v = int(y + dy);
                        auto c = coverage(original->pixel(x, y).a / 257);
                        if (c == outside)
                            continue;
                        auto& tile = mask->tiles[{u / Raster::tile_side, v / Raster::tile_side}];
                        if (!tile || tile.use_count() > 1) {
                            total += mask->tile_bytes();
                            if (total > capacity::bytes)
                                throw std::length_error("reference.invalid");
                            tile = std::make_shared<Bytes>(mask->tile_bytes(), fill);
                        }
                        (*tile)[(v % Raster::tile_side) * Raster::tile_side + u % Raster::tile_side] =
                            std::uint8_t(invert ? 255 - c : c);
                    }
                }
                part.appearance.mask = std::move(mask);
                part.appearance.mask_enabled = !(m.flags & 2);
                part.appearance.mask_inverted = invert;
            } else
                simplified = true;
        }
        data.layers.push_back(std::move(part));
    }
    if (data.layers.empty())
        data.layers.push_back(make_layer(data.base, {}));
    folders::rebuild_effects(data);
    data.current_layer = int(data.layers.size()) - 1;
    for (std::size_t i = data.layers.size(); i-- > 0;)
        if (data.layers[i].common.flags[1] && data.layers[i].appearance.visible()) {
            data.current_layer = int(i);
            break;
        }
    data.layers.at(data.current_layer).common.flags[2] = 1;
    psd_fx::restore(bytes, data, simplified);
    return data;
}
}  // namespace retas::studio::media
