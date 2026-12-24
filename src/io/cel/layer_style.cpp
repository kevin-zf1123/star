#include "../../document/layer_groups.hpp"
#include "layer_style.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/capacity.hpp"
#include <set>
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
constexpr unsigned signature = 0x534c5901;     // SLY 1
constexpr unsigned extended = 0x534c5902;      // SLY 2, tone phase and circular text
constexpr unsigned directory = 0x534c5903;     // SLY 3, named folder tree
constexpr unsigned linked = 0x534c5904;        // SLY 4, live masks and layer identities
constexpr unsigned materials = 0x534c5905;     // SLY 5, original image pixels and placement
constexpr unsigned destinations = 0x534c5906;  // SLY 6, frame, balloon and effect-line destinations
constexpr unsigned clipping = 0x534c5907;      // SLY 7, clipping to the base layer
constexpr unsigned folder_style = 0x534c5908;  // SLY 8, folder labels, status and masks
constexpr unsigned no_color = 0x01000000;
std::uint32_t collection_count(std::size_t size) {
    if (size > INT32_MAX)
        throw std::length_error("layers.invalid_appearance");
    return std::uint32_t(size);
}
struct Prepared {
    LayerAppearance appearance;
    std::vector<std::optional<TextArc>> arcs;
    std::vector<std::optional<unsigned>> labels;
};
bool supported(unsigned mode) {
    return mode <= 26 || mode == 36;
}
void validate(const Layer& l, const LayerAppearance& a) {
    if (a.purpose > LayerAppearance::Purpose::Gradient || !a.tone.valid() || !supported(a.blend) ||
        (!supported(a.group_blend) && a.group_blend != LayerAppearance::pass_through) || a.group_opacity > 100 ||
        a.tint >= no_color || (a.label && *a.label >= no_color))
        throw std::invalid_argument("layers.invalid_appearance");
    if (a.mask_source) {
        auto& source = *a.mask_source;
        if (!a.mask || unsigned(source.kind) > unsigned(MaskSource::Kind::Drawing) ||
            unsigned(source.channel) > unsigned(MaskSource::Channel::Blue) || source.bank < -1 || source.bank > 1 ||
            !folders::valid_name(source.track) || !folders::valid_name(source.drawing) ||
            (source.kind == MaskSource::Kind::Drawing
                 ? (source.drawing.empty() || source.id)
                 : (!source.id || !source.drawing.empty() || !source.track.empty())))
            throw std::invalid_argument("layers.invalid_mask");
    }
    if (a.mask && (a.mask->depth != 8 || a.mask->color_order != 0 || a.mask->width != l.common.width ||
                   a.mask->height != l.common.height || a.mask->resolution != l.common.resolution))
        throw std::invalid_argument("layers.invalid_mask");
}
std::optional<unsigned> color(Reader& r) {
    auto value = r.u32();
    if (value > no_color)
        throw FormatError(r.offset(), "Invalid layer label");
    if (value == no_color)
        return {};
    return value;
}
}  // namespace
Bytes encode_appearance(const DocumentData& d, bool live) {
    const bool images = !live && std::ranges::any_of(d.layers, [](const auto& l) { return l.image_material(); });
    const bool styled_folders = std::ranges::any_of(
        d.groups, [](const auto& g) { return g.label || g.collapsed || g.locked || g.clipped || g.mask; });
    const bool clipped =
        styled_folders || std::ranges::any_of(d.layers, [](const auto& l) { return l.appearance.clipped; });
    const bool roles = clipped || std::ranges::any_of(d.layers, [](const auto& l) {
                           return l.appearance.purpose != LayerAppearance::Purpose::Artwork;
                       });
    const bool links = roles || images || std::ranges::any_of(d.layers, [](auto& l) {
                           return l.appearance.source_id || l.appearance.mask_source;
                       });
    const bool tree = links || !d.groups.empty();
    const bool extra = tree || std::ranges::any_of(d.layers, [](auto& l) {
                           return l.appearance.tone != ScreenTone{} ||
                                  std::ranges::any_of(l.planes, [](auto& p) { return p.arc.has_value(); });
                       });
    if (!extra && std::ranges::none_of(d.layers, [](auto& l) {
            auto style = l.appearance;
            style.effects = {};
            return style != LayerAppearance{} ||
                   std::ranges::any_of(l.planes, [](auto& p) { return p.label.has_value(); });
        }))
        return {};
    std::set<std::uint64_t> sources;
    Writer w;
    w.u32(styled_folders ? folder_style
          : clipped      ? clipping
          : roles        ? destinations
          : images       ? materials
          : links        ? linked
          : tree         ? directory
          : extra        ? extended
                         : signature);
    w.u32(collection_count(d.layers.size()));
    for (const auto& l : d.layers) {
        auto& a = l.appearance;
        validate(l, a);
        w.u32(l.family);
        w.i32(l.common.width);
        w.i32(l.common.height);
        w.string(l.common.name);
        w.u8(a.blend);
        w.u32(a.label.value_or(no_color));
        w.u32(a.tint);
        w.u8(unsigned(a.reference) | (unsigned(a.draft) << 1) | (unsigned(a.lock_alpha) << 2) |
             (unsigned(a.monochrome) << 3) | (unsigned(a.mask_enabled) << 4) | (unsigned(a.mask_inverted) << 5) |
             (unsigned(a.group_visible) << 6) | (unsigned(a.clipped) << 7));
        w.u64(a.group);
        w.u8(a.group_blend);
        w.u8(a.group_opacity);
        if (links) {
            if (a.source_id && !sources.insert(a.source_id).second)
                throw std::invalid_argument("layers.invalid_mask");
            w.u64(a.source_id);
            w.u8(a.mask_source.has_value());
            if (a.mask_source) {
                const auto& src = *a.mask_source;
                w.u8(unsigned(src.kind));
                w.u8(unsigned(src.channel));
                w.u8(unsigned(src.bank + 1));
                w.u64(src.id);
                w.string(std::string_view(src.track));
                w.string(std::string_view(src.drawing));
            }
        }
        if (extra) {
            auto& t = a.tone;
            w.u8(unsigned(t.enabled));
            w.u8(unsigned(t.shape));
            w.u8(unsigned(t.source));
            w.u8(t.frequency);
            w.u8(t.density);
            w.u8(t.degrees);
            w.i32(t.offset[0]);
            w.i32(t.offset[1]);
        }
        w.u32(collection_count(l.planes.size()));
        for (const auto& p : l.planes) {
            if (p.label && *p.label >= no_color)
                throw std::invalid_argument("layers.invalid_appearance");
            w.u32(p.family);
            w.u32(p.label.value_or(no_color));
            if (extra) {
                w.u8(p.arc.has_value());
                if (p.arc) {
                    const auto& arc = *p.arc;
                    if (p.opaque || p.family != 0x40000004 || !arc.valid())
                        throw std::invalid_argument("layers.invalid_appearance");
                    w.u32(arc.radius);
                    w.u32(arc.start);
                    w.u32(arc.sweep);
                    w.u8(unsigned(arc.inward) | (unsigned(arc.justify) << 1));
                }
            }
        }
        if (a.mask)
            w.section(live ? storage_detail::encode_live_offscreen(*a.mask) : encode_offscreen(*a.mask));
        else
            w.u32(0);
        if (roles)
            w.u8(unsigned(a.purpose));
        if (images || roles) {
            const auto* image = live ? nullptr : l.image_material();
            w.u8(image != nullptr);
            if (image) {
                for (double v : image->from_unit) {
                    if (!std::isfinite(v))
                        throw std::invalid_argument("layers.invalid_appearance");
                    w.f64(v);
                }
                w.section(encode_offscreen(*image->source));
            }
        }
    }
    if (tree) {
        folders::validate(d.groups);
        std::set<std::uint64_t> identifiers;
        w.u32(collection_count(d.groups.size()));
        for (const auto& group : d.groups) {
            identifiers.insert(group.id);
            w.u64(group.id);
            w.u64(group.parent);
            w.u32(collection_count(std::min(group.gap, d.layers.size())));
            w.string(std::string_view(group.name));
            w.u8(group.blend);
            w.u8(group.opacity);
            w.u8(group.visible);
            if (styled_folders) {
                w.u32(group.label.value_or(no_color));
                w.u8(unsigned(group.collapsed) | (unsigned(group.locked) << 1) | (unsigned(group.clipped) << 2) |
                     (unsigned(group.mask_enabled) << 3) | (unsigned(group.mask_inverted) << 4));
                if (group.mask)
                    w.section(live ? storage_detail::encode_live_offscreen(*group.mask)
                                   : encode_offscreen(*group.mask));
                else
                    w.u32(0);
            }
        }
        for (auto& layer : d.layers)
            if (layer.appearance.group && !identifiers.contains(layer.appearance.group))
                throw std::invalid_argument("layers.invalid_appearance");
    }
    return std::move(w.data);
}
void apply_appearance(DocumentData& d, std::span<const std::uint8_t> bytes) {
    Reader r(bytes);
    auto check = [&](bool ok) {
        if (!ok)
            throw FormatError(r.offset(), "Invalid layer appearance or layer layout");
    };
    const auto version = r.u32();
    const bool roles = version == destinations || version == clipping || version == folder_style;
    const bool links = version == linked || version == materials || roles;
    const bool extra = version == extended || version == directory || links;
    std::set<std::uint64_t> sources;
    check((extra || version == signature) && r.u32() == d.layers.size());
    std::vector<Prepared> ready;
    ready.reserve(d.layers.size());
    std::uint64_t remaining = capacity::bytes;
    for (auto& l : d.layers) {
        check(r.u32() == l.family && r.i32() == l.common.width && r.i32() == l.common.height &&
              r.string() == l.common.name);
        auto& next = ready.emplace_back();
        auto& a = next.appearance;
        a.blend = r.u8();
        a.label = color(r);
        a.tint = r.u32();
        auto flags = r.u8();
        check(version == clipping || version == folder_style || !(flags & 128));
        a.clipped = flags & 128;
        a.reference = flags & 1;
        a.draft = flags & 2;
        a.lock_alpha = flags & 4;
        a.monochrome = flags & 8;
        a.mask_enabled = flags & 16;
        a.mask_inverted = flags & 32;
        a.group_visible = flags & 64;
        a.group = r.u64();
        a.group_blend = r.u8();
        a.group_opacity = r.u8();
        if (links) {
            a.source_id = r.u64();
            check(!a.source_id || sources.insert(a.source_id).second);
            auto has_link = r.u8();
            check(has_link <= 1);
            if (has_link) {
                auto& src = a.mask_source.emplace();
                src.kind = MaskSource::Kind(r.u8());
                src.channel = MaskSource::Channel(r.u8());
                const auto bank = r.u8();
                check(bank <= 2);
                src.bank = int(bank) - 1;
                src.id = r.u64();
                auto track = r.string();
                auto name = r.string();
                src.track.assign(track.begin(), track.end());
                src.drawing.assign(name.begin(), name.end());
            }
        }
        if (extra) {
            auto& t = a.tone;
            auto enabled = r.u8();
            check(enabled <= 1);
            t.enabled = bool(enabled);
            t.shape = ScreenTone::Shape(r.u8());
            t.source = ScreenTone::Source(r.u8());
            t.frequency = r.u8();
            t.density = r.u8();
            t.degrees = r.u8();
            t.offset = {r.i32(), r.i32()};
            check(t.valid());
        }
        check(r.u32() == l.planes.size());
        for (auto& p : l.planes) {
            check(r.u32() == p.family);
            next.labels.push_back(color(r));
            auto& arc = next.arcs.emplace_back();
            if (extra) {
                auto present = r.u8();
                check(present <= 1);
                if (present) {
                    auto& v = arc.emplace();
                    v.radius = r.u32();
                    v.start = r.u32();
                    v.sweep = r.u32();
                    auto bits = r.u8();
                    v.inward = bits & 1;
                    v.justify = bits & 2;
                    check(bits < 4 && !p.opaque && p.family == 0x40000004 && v.valid());
                }
            }
        }
        auto mask = r.section();
        if (mask.remaining()) {
            a.mask = std::make_shared<Raster>(decode_offscreen(mask));
            check(!mask.remaining() && a.mask->tiles.size() <= remaining / a.mask->tile_bytes());
            remaining -= a.mask->tiles.size() * a.mask->tile_bytes();
        }
        if (roles)
            a.purpose = LayerAppearance::Purpose(r.u8());
        if (version == materials || roles) {
            const auto present = r.u8();
            check(present <= 1);
            if (present) {
                check(l.planes.size() == 1 && l.planes.front().raster.has_value());
                auto material = std::make_shared<ImageMaterial>();
                for (auto& v : material->from_unit) {
                    v = r.f64();
                    check(std::isfinite(v));
                }
                auto payload = r.section();
                auto source = std::make_shared<Raster>(decode_offscreen(payload));
                check(!payload.remaining() && source->depth == 32 && source->can_edit() && source->width > 0 &&
                      source->height > 0 && std::uint64_t(source->width) * source->height <= 128ull * 1024 * 1024 &&
                      source->tiles.size() <= remaining / source->tile_bytes());
                remaining -= source->tiles.size() * source->tile_bytes();
                material->source = std::move(source);
                material->rendered = *l.planes.front().raster;
                a.material = std::move(material);
            }
        }
        validate(l, a);
    }
    std::vector<LayerGroup> groups;
    std::map<std::uint64_t, std::size_t> by_id;
    if (version == directory || links) {
        const auto count = r.u32();
        check((count > 0 || links) && count <= folders::max_groups && count <= r.remaining() / 25);
        groups.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            auto& g = groups.emplace_back();
            g.id = r.u64();
            g.parent = r.u64();
            g.gap = r.u32();
            check(g.gap <= d.layers.size() && by_id.emplace(g.id, i).second);
            auto text = r.string();
            g.name.assign(text.begin(), text.end());
            g.blend = r.u8();
            g.opacity = r.u8();
            const auto visible = r.u8();
            check(visible <= 1);
            g.visible = visible;
            if (version == folder_style) {
                g.label = color(r);
                const auto flags = r.u8();
                check(flags < 32);
                g.collapsed = flags & 1;
                g.locked = flags & 2;
                g.clipped = flags & 4;
                g.mask_enabled = flags & 8;
                g.mask_inverted = flags & 16;
                auto mask = r.section();
                if (mask.remaining()) {
                    g.mask = std::make_shared<Raster>(decode_offscreen(mask));
                    check(!mask.remaining() && g.mask->tiles.size() <= remaining / g.mask->tile_bytes());
                    remaining -= g.mask->tiles.size() * g.mask->tile_bytes();
                }
            }
        }
    } else {
        for (std::size_t i = 0; i < ready.size(); ++i) {
            auto& a = ready[i].appearance;
            if (!a.group || by_id.contains(a.group))
                continue;
            by_id.emplace(a.group, groups.size());
            groups.push_back({a.group, 0, i, {}, a.group_blend, a.group_opacity, a.group_visible});
        }
    }
    try {
        folders::validate(groups);
    } catch (const std::invalid_argument&) {
        check(false);
    }
    for (auto& row : ready) {
        auto& a = row.appearance;
        if (!a.group)
            continue;
        check(by_id.contains(a.group));
        auto& direct = groups[by_id.at(a.group)];
        a.group_blend = direct.blend;
        a.group_opacity = direct.opacity;
        a.group_visible = true;
        for (auto id = a.group; id;) {
            auto& owner = groups[by_id.at(id)];
            a.group_locked |= owner.locked;
            if (!owner.visible || !owner.opacity)
                a.group_visible = false;
            id = owner.parent;
        }
    }
    check(!r.remaining());
    if (!d.groups.empty()) {
        for (const auto& old : d.groups)
            if (auto it = by_id.find(old.id); it != by_id.end())
                groups.at(it->second).effects = old.effects;
    }
    d.groups = std::move(groups);
    for (std::size_t i = 0; i < ready.size(); ++i) {
        auto& layer = d.layers[i];
        ready[i].appearance.effects = std::move(layer.appearance.effects);
        layer.appearance = std::move(ready[i].appearance);
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            auto& p = layer.planes[j];
            p.label = ready[i].labels[j];
            if (p.arc != ready[i].arcs[j])
                p.runtime_text_cache.reset();
            p.arc = ready[i].arcs[j];
        }
    }
}
}  // namespace retas::studio
