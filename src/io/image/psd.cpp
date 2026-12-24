#include "retas/capacity.hpp"
#include "psd_source.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <optional>
#include "retas/geometry.hpp"
#include <zlib.h>

namespace retas {
namespace {
using namespace psd_detail;
void require(bool ok, const Reader& r, const char* message) {
    if (!ok)
        throw FormatError(r.offset(), message);
}
void dimensions(std::int64_t width, std::int64_t height, unsigned depth, bool large) {
    const int bound = large ? 300000 : 30000;
    if (width < 0 || height < 0 || width > bound || height > bound ||
        std::uint64_t((width + 255) / 256) * ((height + 255) / 256) * 256 * 256 * (depth / 2) > capacity::bytes)
        throw FormatError(0, "PSD dimensions exceed supported limits");
}
Reader section(Reader& r, bool large) {
    if (!large)
        return r.section();
    auto size = r.u64();
    auto offset = r.offset();
    require(size <= r.remaining(), r, "Truncated PSB section");
    return Reader(r.take(std::size_t(size)), Endian::Big, offset);
}
std::string title(Reader block) {
    auto n = block.u32();
    require(n <= block.remaining() / 2, block, "Truncated PSD Unicode name");
    std::string text;
    // A replacement character avoids lossy conversion of the rest of a name
    // when an older writer left a single unpaired UTF-16 code unit.
    auto append = [&](unsigned c) {
        if (!c)
            return;
        if (c < 128) {
            text.push_back(char(c));
            return;
        }
        if (c < 2048)
            text.push_back(char(0xc0 | (c >> 6)));
        else {
            if (c < 65536)
                text.push_back(char(0xe0 | (c >> 12)));
            else {
                text.push_back(char(0xf0 | (c >> 18)));
                text.push_back(char(0x80 | ((c >> 12) & 63)));
            }
            text.push_back(char(0x80 | ((c >> 6) & 63)));
        }
        text.push_back(char(0x80 | (c & 63)));
    };
    unsigned high = 0;
    while (n--) {
        unsigned c = block.u16();
        if (high) {
            if (c >= 0xdc00 && c <= 0xdfff) {
                append(65536 + (high - 0xd800) * 1024 + c - 0xdc00);
                high = 0;
                continue;
            }
            append(0xfffd);
            high = 0;
        }
        if (c >= 0xd800 && c < 0xdc00)
            high = c;
        else
            append(c >= 0xdc00 && c <= 0xdfff ? 0xfffd : c);
    }
    if (high)
        append(0xfffd);
    return text;
}
std::string_view id(Reader& r) {
    auto s = r.take(4);
    return {reinterpret_cast<const char*>(s.data()), 4};
}
bool wide_key(std::string_view key) {
    constexpr std::string_view wide[]{"LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn",
                                      "Alph", "FMsk", "lnk2", "FEid", "FXid", "PxSD"};
    return std::ranges::find(wide, key) != std::end(wide);
}
void additional(Reader& extra, bool large, LayerRecord& layer) {
    auto& info = layer.info;
    while (extra.remaining() >= 12) {
        auto sig = id(extra), key = id(extra);
        if (sig != "8BIM" && sig != "8B64")
            break;
        auto data = section(extra, large && wide_key(key));
        const auto len = data.remaining();
        // These records can have pixel previews, but restoring their live
        // Photoshop controls requires semantics beyond a raster layer.
        constexpr std::string_view rendered[] = {"lrFX", "lfx2", "lmfx", "TySh", "tySh", "SoLd", "SoLE", "PlLd",
                                                 "vmsk", "vsms", "levl", "curv", "brit", "hue2", "blnc", "selc",
                                                 "vibA", "expA", "grdm", "CgEd", "SoCo", "GdFl", "PtFl", "artb",
                                                 "iOpa", "lnk2", "blwh", "thrs", "nvrt", "post", "mixr", "clrL"};
        if (std::ranges::find(rendered, key) != std::end(rendered))
            layer.rendered_effects = true;
        if (key == "luni" && len >= 4)
            info.unicode_name = title(data);
        if ((key == "lsct" || key == "lsdk") && len >= 4) {
            info.section = data.u32();
            if (len >= 12 && id(data) == "8BIM")
                layer.mode = id(data);
        }
        if ((len & 1) && extra.remaining())
            extra.take(1);
    }
}
std::vector<LayerRecord> records(Reader layers, const Psd& psd) {
    if (!layers.remaining())
        return {};
    int count = std::abs(int(std::bit_cast<std::int16_t>(layers.u16())));
    layers.require_count(count, 34);
    std::vector<LayerRecord> result;
    result.reserve(count);
    for (int i = 0; i < count; ++i) {
        const int top = layers.i32(), left = layers.i32(), bottom = layers.i32(), right = layers.i32();
        const auto width = std::int64_t(right) - left, height = std::int64_t(bottom) - top;
        dimensions(width, height, psd.bits, psd.large);
        LayerRecord row;
        auto& info = row.info;
        info.x = left;
        info.y = top;
        info.width = int(width);
        info.height = int(height);
        auto channels = layers.u16();
        layers.require_count(channels, psd.large ? 10 : 6, 56);
        for (unsigned c = 0; c < channels; ++c) {
            int kind = std::bit_cast<std::int16_t>(layers.u16());
            auto size = psd.large ? layers.u64() : layers.u32();
            row.channels.push_back({kind, size, {}});
        }
        require(layers.u32() == 0x3842494d, layers, "Invalid PSD blend signature");
        row.mode = id(layers);
        info.opacity = layers.u8();
        row.clipped = layers.u8() != 0;
        const auto flags = layers.u8();
        row.lock_alpha = flags & 1;
        info.visible = !(flags & 2);
        layers.u8();
        auto extra = layers.section();
        auto mask = extra.section();
        if (mask.remaining() >= 18) {
            const int t = mask.i32(), l = mask.i32(), b = mask.i32(), r = mask.i32();
            const auto w = std::int64_t(r) - l, h = std::int64_t(b) - t;
            dimensions(w, h, psd.bits, psd.large);
            auto& m = row.mask.emplace();
            m.bounds = {l, t, int(w), int(h)};
            m.outside = mask.u8();
            m.flags = mask.u8();
            if ((m.flags & 16) && mask.remaining() && (mask.u8() & 1))
                m.density = mask.u8();
        }
        extra.section();
        auto length = extra.u8();
        info.name = extra.bytes(length);
        extra.take((4 - (length + 1) % 4) % 4);
        additional(extra, psd.large, row);
        result.push_back(std::move(row));
    }
    for (auto& row : result)
        for (auto& channel : row.channels) {
            require(channel.size <= layers.remaining(), layers, "Truncated PSD channel");
            channel.data = layers.take(std::size_t(channel.size));
        }
    return result;
}
Psd parse(View bytes) {
    Reader r(bytes);
    require(r.u32() == 0x38425053, r, "Invalid Photoshop signature");
    auto version = r.u16();
    require(version == 1 || version == 2, r, "Invalid Photoshop version");
    Psd psd;
    psd.large = version == 2;
    r.take(6);
    psd.channels = r.u16();
    auto h = r.u32(), w = r.u32();
    psd.bits = r.u16();
    auto mode = r.u16();
    psd.gray = mode == 1;
    require(w && h && psd.channels >= (psd.gray ? 1u : 3u) && psd.channels <= 56 && (psd.bits == 8 || psd.bits == 16) &&
                (mode == 3 || psd.gray),
            r, "PSD requires 8-bit or 16-bit RGB or grayscale channels");
    dimensions(w, h, psd.bits, psd.large);
    psd.width = int(w);
    psd.height = int(h);
    r.section();
    auto resources = r.section();
    while (resources.remaining()) {
        require(resources.u32() == 0x3842494d, resources, "Invalid PSD resource signature");
        auto code = resources.u16();
        auto name = unsigned(resources.u8());
        resources.take(name);
        if ((name + 1) % 2)
            resources.take(1);
        auto size = resources.u32();
        auto data = resources.take(size);
        if (size % 2)
            resources.take(1);
        if (code == 1005) {
            Reader resolution(data);
            const auto fixed = resolution.u32();
            if (fixed)
                psd.dpi = double(fixed) / 65536;
        }
    }
    auto mask = section(r, psd.large);
    if (mask.remaining()) {
        psd.layers = records(section(mask, psd.large), psd);
        if (mask.remaining() >= 4)
            mask.section();
        while (mask.remaining() >= 12) {
            auto sig = id(mask), key = id(mask);
            if (sig != "8BIM" && sig != "8B64")
                break;
            auto stream = section(mask, psd.large && wide_key(key));
            auto size = stream.remaining();
            if ((key == "Lr16" && psd.bits == 16) || (key == "Layr" && psd.layers.empty()))
                psd.layers = records(stream, psd);
            if (size % 4 && mask.remaining() >= 4 - size % 4)
                mask.take(4 - size % 4);
        }
    }
    psd.composite = r.take(r.remaining());
    return psd;
}
void unpack(Reader source, std::span<std::uint8_t> row) {
    std::size_t at = 0;
    while (source.remaining()) {
        auto control = std::bit_cast<std::int8_t>(source.u8());
        if (control == -128)
            continue;
        unsigned count = control >= 0 ? control + 1 : 1 - control;
        require(count <= row.size() - at, source, "PSD PackBits run exceeds row");
        if (control >= 0)
            std::memcpy(row.data() + at, source.take(count).data(), count);
        else
            std::fill_n(row.data() + at, count, source.u8());
        at += count;
    }
    require(at == row.size(), source, "Truncated PSD PackBits row");
}
class Zip {
    z_stream state_{};
    bool ended_{};
    void read(Reader& src, std::span<std::uint8_t> dst) {
        state_.next_out = dst.data();
        state_.avail_out = uInt(dst.size());
        while (state_.avail_out) {
            require(!ended_, src, "Short PSD ZIP plane");
            if (!state_.avail_in && src.remaining()) {
                auto bytes = src.take(std::min<std::size_t>(UINT32_MAX, src.remaining()));
                state_.next_in = const_cast<Bytef*>(bytes.data());
                state_.avail_in = uInt(bytes.size());
            }
            auto code = inflate(&state_, Z_NO_FLUSH);
            if (code == Z_STREAM_END) {
                ended_ = true;
                break;
            }
            require(code == Z_OK, src, "Invalid PSD ZIP plane");
        }
    }

public:
    explicit Zip(const Reader& r) { require(inflateInit(&state_) == Z_OK, r, "Could not initialize PSD decoder"); }
    ~Zip() { inflateEnd(&state_); }
    Zip(const Zip&) = delete;
    void row(Reader& src, std::span<std::uint8_t> dst) {
        read(src, dst);
        require(!state_.avail_out, src, "Short PSD ZIP plane");
    }
    void finish(Reader& src) {
        if (!ended_) {
            std::array<std::uint8_t, 1> extra{};
            read(src, extra);
            require(state_.avail_out == 1, src, "Oversize PSD ZIP plane");
        }
        require(ended_ && !state_.avail_in && !src.remaining(), src, "Trailing PSD ZIP data");
    }
};
void put(Raster& r, int y, int c, int left, View row) {
    if (y < 0 || y >= r.height || c < 0 || c > 3)
        return;
    auto step = r.depth / 32;
    const auto x0 = int(std::clamp<std::int64_t>(left, 0, r.width));
    auto right = int(std::clamp<std::int64_t>(std::int64_t(left) + int(row.size() / step), 0, r.width));
    if (x0 >= right)
        return;
    auto at = std::size_t(std::int64_t(x0) - left) * step;
    for (int x = x0; x < right;) {
        if (r.depth == 32) {
            auto tile = r.writable_row8(x, y);
            auto n = std::min(right - x, tile.count);
            std::memcpy(std::array{tile.r, tile.g, tile.b, tile.a}[c], row.data() + at, n);
            x += n;
            at += n;
        } else {
            auto p = r.pixel(x, y);
            *std::array{&p.r, &p.g, &p.b, &p.a}[c] = std::uint16_t((row[at] << 8) | row[at + 1]);
            r.set_pixel(x++, y, p);
            at += 2;
        }
    }
}
void decode_channels(const Psd& psd, Reader r, Raster& dest, int w, int h, int x, int y, unsigned count,
                     int channel = -1) {
    auto compression = r.u16();
    require(compression <= 3, r, "Unsupported PSD compression");
    auto pitch = std::size_t(w) * (psd.bits / 8);
    std::vector<std::uint32_t> lengths;
    std::optional<Zip> zip;
    if (compression == 1) {
        auto n = std::size_t(count) * h;
        require(n <= r.remaining() / (psd.large ? 4 : 2), r, "Missing PSD row table");
        lengths.reserve(n);
        for (std::size_t i = 0; i < n; ++i)
            lengths.push_back(psd.large ? r.u32() : r.u16());
    } else if (compression >= 2)
        zip.emplace(r);
    Bytes buffer(pitch);
    for (unsigned c = 0; c < count; ++c)
        for (int line = 0; line < h; ++line) {
            View row;
            if (zip) {
                zip->row(r, buffer);
                if (compression == 3) {
                    if (psd.bits == 8)
                        for (std::size_t i = 1; i < pitch; ++i)
                            buffer[i] += buffer[i - 1];
                    else
                        for (std::size_t i = 2; i < pitch; i += 2) {
                            unsigned sum = (buffer[i - 2] << 8) + buffer[i - 1] + (buffer[i] << 8) + buffer[i + 1];
                            buffer[i] = std::uint8_t(sum >> 8);
                            buffer[i + 1] = std::uint8_t(sum);
                        }
                }
                row = buffer;
            } else if (compression == 1) {
                unpack(Reader(r.take(lengths[std::size_t(c) * h + line])), buffer);
                row = buffer;
            } else
                row = r.take(pitch);
            const auto dy = std::int64_t(y) + line;
            if (dy >= 0 && dy < dest.height) {
                if (channel < 0 && psd.gray && c > 1)
                    continue;
                const auto plane = channel < 0 ? (psd.gray && c == 1 ? 3 : int(c)) : channel;
                put(dest, int(dy), plane, x, row);
                if (psd.gray && plane == 0) {
                    put(dest, int(dy), 1, x, row);
                    put(dest, int(dy), 2, x, row);
                }
            }
        }
    if (zip)
        zip->finish(r);
}
void opacity(Raster& image, Rect area, unsigned amount, bool missing, bool key_white) {
    const int l = std::max(0, area.x), t = std::max(0, area.y);
    const int w = int(std::min<std::int64_t>(image.width, std::int64_t(area.x) + area.width));
    const int h = int(std::min<std::int64_t>(image.height, std::int64_t(area.y) + area.height));
    for (int y = t; y < h; ++y)
        for (int x = l; x < w;) {
            if (image.depth == 32) {
                auto row = image.writable_row8(x, y);
                auto n = std::min(row.count, w - x);
                for (int i = 0; i < n; ++i) {
                    if (missing)
                        row.a[i] = key_white && row.r[i] == 255 && row.g[i] == 255 && row.b[i] == 255 ? 0 : 255;
                    else
                        row.a[i] = std::uint8_t(unsigned(row.a[i]) * amount / 255);
                }
                x += n;
            } else {
                auto p = image.pixel(x, y);
                if (missing)
                    p.a = key_white && p.r == 65535 && p.g == 65535 && p.b == 65535 ? 0 : 65535;
                else
                    p.a = std::uint16_t(unsigned(p.a) * amount / 255);
                image.set_pixel(x++, y, p);
            }
        }
}
}  // namespace
std::vector<PsdLayerInfo> psd_layers(View bytes) {
    auto psd = parse(bytes);
    std::vector<PsdLayerInfo> result;
    for (auto& layer : psd.layers)
        result.push_back(std::move(layer.info));
    return result;
}
psd_detail::Psd psd_detail::read(View bytes) {
    return parse(bytes);
}
Raster psd_detail::layer(const Psd& psd, std::size_t index, Rect surface) {
    const auto& layer = psd.layers.at(index);
    if (!surface.width && !surface.height)
        surface = {0, 0, psd.width, psd.height};
    dimensions(surface.width, surface.height, psd.bits, psd.large);
    Raster image(surface.width, surface.height, static_cast<int>(psd.bits) * 4, psd.dpi);
    auto& b = layer.info;
    if (!b.width || !b.height)
        return image;
    const auto offset = [](int pos, int origin) {
        return int(std::clamp<std::int64_t>(std::int64_t(pos) - origin, INT32_MIN, INT32_MAX));
    };
    const int left = offset(b.x, surface.x), top = offset(b.y, surface.y);
    bool alpha = false;
    unsigned colors = 0;
    for (const auto& ch : layer.channels) {
        if (ch.id < -1 || ch.id > 2)
            continue;
        if (ch.id == -1)
            alpha = true;
        else
            colors |= 1u << ch.id;
        decode_channels(psd, Reader(ch.data), image, b.width, b.height, left, top, 1, ch.id == -1 ? 3 : ch.id);
    }
    if (colors != (psd.gray ? 1u : 7u))
        throw FormatError(0, "Selected PSD layer is missing color channels");
    if (!alpha)
        opacity(image, {left, top, b.width, b.height}, 255, true, false);
    return image;
}
std::optional<Raster> psd_detail::mask(const Psd& psd, const LayerRecord& row) {
    if (!row.mask || (row.mask->flags & 2))
        return {};
    const auto area = row.mask->bounds;
    auto channel = std::ranges::find(row.channels, -2, &Channel::id);
    if (channel == row.channels.end() || !area.width || !area.height)
        return {};
    Raster image(area.width, area.height, int(psd.bits) * 4, psd.dpi);
    decode_channels(psd, Reader(channel->data), image, area.width, area.height, 0, 0, 1, 3);
    return image;
}
Raster decode_psd(View bytes, int selected) {
    auto psd = parse(bytes);
    if (selected < 0 || selected >= int(psd.layers.size())) {
        auto image = psd.blank();
        decode_channels(psd, Reader(psd.composite), image, psd.width, psd.height, 0, 0, psd.channels);
        if (psd.channels == (psd.gray ? 1u : 3u))
            opacity(image, {0, 0, image.width, image.height}, 255, true, true);
        return image;
    }
    auto image = psd_detail::layer(psd, std::size_t(selected));
    const auto& row = psd.layers[selected];
    const auto& b = row.info;
    // The historical single-channel import API treats zero as unspecified.
    if (b.opacity > 0 && b.opacity < 255 && std::ranges::find(row.channels, -1, &Channel::id) != row.channels.end())
        opacity(image, {b.x, b.y, b.width, b.height}, b.opacity, false, false);
    return image;
}
}  // namespace retas
