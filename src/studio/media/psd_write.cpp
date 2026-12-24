#include "psd_preview.hpp"
#include "psd_effects.hpp"
#include "bake.hpp"
#include "../../canvas/parallel.hpp"
#include "../../document/layer_groups.hpp"
#include "../../io/image/psd_source.hpp"
#include "../paths.hpp"
#include "retas/capacity.hpp"
#include <algorithm>
#include <cmath>
#include <zlib.h>

namespace retas::studio::media {
namespace {
void require(bool ok) {
    if (!ok)
        throw std::invalid_argument("picture.saveCopy");
}
void block(Writer& out, std::span<const std::uint8_t> bytes, bool large) {
    if (large) {
        out.u64(bytes.size());
        out.raw(bytes);
    } else
        out.section(bytes);
}
void tagged(Writer& out, std::string_view key, const Writer& value, bool wide = false) {
    out.raw(ascii("8BIM"));
    out.raw(ascii(key));
    block(out, value.data, wide);
    if (value.data.size() % 2)
        out.u8(0);
}
void resources(Writer& out, std::span<const std::uint8_t> original, double dpi, std::span<const std::uint8_t> profile,
               const DocumentData& doc, std::span<const std::uint8_t> layers) {
    Reader src(original);
    if (!original.empty()) {
        src.take(26);
        src.section();
    }
    auto old = original.empty() ? Reader({}) : src.section();
    Writer kept;
    if (!profile.empty()) {
        require(profile.size() <= UINT32_MAX);
        kept.raw(ascii("8BIM"));
        kept.u16(1039);
        kept.u16(0);
        kept.section(profile);
        if (profile.size() & 1)
            kept.u8(0);
    }
    while (old.remaining()) {
        auto start = old.offset();
        require(old.u32() == 0x3842494d);
        auto type = old.u16();
        auto count = unsigned(old.u8()) + 1;
        auto label = old.take(count - 1);
        old.take(count % 2);
        auto length = old.u32();
        auto contents = old.take(length);
        old.take(length % 2);
        if (psd_fx::ours(type, label, contents))
            continue;
        // Retain ICC, EXIF, IPTC and other unrelated resources. A stale
        // embedded thumbnail would hide the edits in file previews.
        if (type != 1005 && type != 1033 && type != 1036)
            kept.raw(original.subspan(start, old.offset() - start));
    }
    kept.raw(ascii("8BIM"));
    kept.u16(1005);
    kept.u16(0);
    kept.u32(16);
    require(std::isfinite(dpi) && dpi > 0 && dpi < 65536);
    for (int axis = 0; axis < 2; ++axis) {
        kept.u32(std::uint32_t(std::round(dpi * 65536)));
        kept.u16(1);
        kept.u16(1);
    }
    if (!original.empty())
        psd_fx::write(kept, doc, layers);
    out.section(kept.data);
}
Bytes samples(const Raster& image, int channel, unsigned bits) {
    const auto width = image.width, height = image.height;
    auto count = std::uint64_t(width) * height * (bits / 8);
    require(count <= capacity::bytes && count <= UINT32_MAX);
    Bytes bytes(static_cast<std::size_t>(count));
    auto dst = bytes.data();
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width;) {
            if (image.depth == 32 && bits == 8) {
                auto row = image.read_row8(x, y);
                const auto* plane = channel == 0 ? row.r : channel == 1 ? row.g : channel == 2 ? row.b : row.a;
                if (!plane)
                    std::fill_n(dst, row.count, channel < 0 ? 0 : 255);
                else if (row.stride == 1)
                    std::copy_n(plane, row.count, dst);
                else
                    for (int i = 0; i < row.count; ++i)
                        dst[i] = plane[i * row.stride];
                dst += row.count;
                x += row.count;
                continue;
            }
            const auto p = image.pixel(x++, y);
            const auto value = channel == 0 ? p.r : channel == 1 ? p.g : channel == 2 ? p.b : p.a;
            if (bits == 16) {
                *dst++ = std::uint8_t(value >> 8);
                *dst++ = std::uint8_t(value);
            } else
                *dst++ = std::uint8_t((value + 128u) / 257u);
        }
    }
    return bytes;
}

struct Layers {
    bool large;
    unsigned bits;
    NativePreferenceEncoding encoding;
    Writer records, pixels;
    Bytes channel(int id, const Raster* image) const {
        if (!image)
            return {};
        auto data = samples(*image, id, bits);
        auto length = compressBound(uLong(data.size()));
        require(length >= data.size() && length <= UINT32_MAX - 2);
        Bytes buffer(length);
        require(compress2(buffer.data(), &length, data.data(), uLong(data.size()), Z_BEST_SPEED) == Z_OK);
        buffer.resize(length);
        return buffer;
    }
    void record(const std::string& name, const Layer* layer, std::uint8_t blend, unsigned opacity, bool visible,
                unsigned section = 0) {
        const auto* style = layer ? &layer->appearance : nullptr;
        const auto* mask = style ? style->mask.get() : nullptr;
        const Raster* image{};
        int x{}, y{};
        if (layer) {
            require(!layer->opaque && layer->planes.size() == 1 && !style->material && !style->monochrome &&
                    !style->tone.enabled && layer->family == 0x10000100);
            const auto& plane = layer->planes.front();
            require(!plane.opaque && plane.raster && plane.raster->can_edit() && !plane.ink);
            image = &*plane.raster;
            visible &= bool(plane.common.flags[1]);
            x = layer->common.x + plane.common.x;
            y = layer->common.y + plane.common.y;
        }
        records.i32(y);
        records.i32(x);
        records.i32(y + (image ? image->height : 0));
        records.i32(x + (image ? image->width : 0));
        records.u16(mask ? 5 : 4);
        constexpr int ids[]{-1, 0, 1, 2, -2};
        std::array<Bytes, 5> channels{};
        unsigned count = mask ? 5 : 4;
        canvas::parallel_tiles(count, image && std::size_t(image->width) * image->height >= 65536, {},
                               [&](auto i) { channels[i] = channel(ids[i], i == 4 ? mask : image); });
        for (unsigned i = 0; i < count; ++i) {
            records.u16(std::uint16_t(ids[i]));
            records.integer(channels[i].size() + 2, large ? 8 : 4);
            pixels.u16(channels[i].empty() ? 0 : 2);
            pixels.raw(channels[i]);
        }
        records.raw(ascii("8BIM"));
        auto key = psd_blend_key(blend);
        records.raw(ascii(key == "pass" ? "norm" : key));
        records.u8(std::uint8_t((std::min(opacity, 100u) * 255 + 50) / 100));
        records.u8(style && style->clipped);
        records.u8((visible ? 0 : 2) | (style && style->lock_alpha ? 1 : 0) | (section ? 24 : 0));
        records.u8(0);
        Writer extra;
        if (mask) {
            extra.u32(20);
            extra.i32(y);
            extra.i32(x);
            extra.i32(y + mask->height);
            extra.i32(x + mask->width);
            extra.u8(0);
            extra.u8((style->mask_enabled ? 0 : 2) | (style->mask_inverted ? 4 : 0));
            extra.u16(0);
        } else
            extra.u32(0);
        extra.u32(0);
        auto short_name = name.substr(0, 255);
        for (auto& c : short_name)
            if (static_cast<unsigned char>(c) > 127)
                c = '?';
        extra.u8(std::uint8_t(short_name.size()));
        extra.raw(ascii(short_name));
        for (auto n = (short_name.size() + 1) % 4; n && n < 4; ++n)
            extra.u8(0);
        Writer unicode;
        const auto chars = path_of(name).u16string();
        unicode.u32(std::uint32_t(chars.size()));
        for (auto c : chars)
            unicode.u16(c);
        tagged(extra, "luni", unicode);
        if (section) {
            Writer divider;
            divider.u32(section);
            divider.raw(ascii("8BIM"));
            divider.raw(ascii(key));
            tagged(extra, "lsct", divider);
        }
        records.section(extra.data);
    }
    void group(const DocumentData& doc, const folders::Tree& tree, folders::Id id) {
        for (auto child : tree.at(id).children) {
            if (child.folder) {
                const auto& folder = tree.at(child.folder).value;
                record("</Layer group>", nullptr, 0, 100, true, 3);
                group(doc, tree, child.folder);
                record(folder.name, nullptr, folder.blend, folder.opacity, folder.visible, 1);
            } else {
                auto& layer = doc.layers.at(child.layer);
                auto title = decode_native_preference_text(layer.common.name, encoding);
                if (title.empty())
                    title = "Layer " + std::to_string(child.layer + 1);
                record(title, &layer, layer.appearance.blend, layer.common.opacity, layer.common.flags[1]);
            }
        }
    }
};
}  // namespace

static Bytes write_document(const DocumentData& doc, std::span<const std::uint8_t> original,
                            NativePreferenceEncoding code, std::span<const std::uint8_t> profile) {
    auto source = psd_detail::Psd{};
    if (!original.empty())
        source = psd_detail::read(original);
    else
        source.bits = 8;
    const bool large = source.large;
    const int width = doc.base.width(), height = doc.base.height(), limit = large ? 300000 : 30000;
    const auto count = doc.layers.size() + 2 * doc.groups.size();
    require(!source.gray && source.channels <= 4 && width > 0 && width <= limit && height > 0 && height <= limit &&
            count && count <= INT16_MAX && !doc.unrestored_external_content);
    const unsigned bits = source.bits;
    Writer out;
    out.raw(ascii("8BPS"));
    out.u16(large ? 2 : 1);
    out.data.resize(12);
    out.u16(4);
    out.u32(height);
    out.u32(width);
    out.u16(bits);
    out.u16(3);
    out.u32(0);
    {
        Layers layers{large, bits, code, Writer(), Writer()};
        // Negative layer count identifies a merged transparency channel.
        layers.records.u16(std::uint16_t(-int(count)));
        layers.group(doc, folders::Tree(doc), 0);
        auto& info = layers.records;
        info.raw(layers.pixels.data);
        layers.pixels.data = {};
        if (info.data.size() & 1)
            info.u8(0);
        Writer mask;
        if (bits == 16) {
            mask.integer(0, large ? 8 : 4);
            mask.u32(0);
            tagged(mask, "Lr16", info, large);
            while (mask.data.size() % 4)
                mask.u8(0);
        } else {
            block(mask, info.data, large);
            mask.u32(0);
        }
        resources(out, original, doc.base.dpi, profile, doc, mask.data);
        block(out, mask.data, large);
    }
    auto composite = [&] {
        if (!fx::attached(doc))
            return doc.composite(bits * 4);
        auto clean = doc;
        for (auto& layer : clean.layers)
            layer.appearance.effects = {};
        for (auto& folder : clean.groups)
            folder.effects = {};
        return clean.composite(bits * 4);
    }();
    out.u16(0);
    for (auto channel : {0, 1, 2, -1})
        out.raw(samples(composite, channel, bits));
    auto parsed = psd_detail::read(out.data);
    require(parsed.layers.size() == count && parsed.height == height && parsed.width == width);
    return std::move(out.data);
}
Bytes write_psd(const DocumentData& doc, std::span<const std::uint8_t> original, NativePreferenceEncoding code) {
    require(!original.empty());
    return write_document(doc, original, code, {});
}
Bytes export_psd(const DocumentData& doc, NativePreferenceEncoding code, std::span<const std::uint8_t> profile) {
    return write_document(bake_export(doc, DeliveryKind::Photoshop, code), {}, code, profile);
}
}  // namespace retas::studio::media
