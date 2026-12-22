#include "tip_cache.hpp"
#include "retas/archive.hpp"
#include <algorithm>
#include <cmath>
#include <list>
#include <mutex>
#include <zlib.h>

namespace retas::brush {
namespace {
using plot::BakedTip;
using plot::TipTransform;
using Page = std::shared_ptr<const BakedTip>;
using List = std::list<std::pair<TipCache*, Page>>;
constexpr std::size_t entry_limit = 8u << 20;
constexpr std::size_t brush_limit = 16u << 20;
constexpr std::size_t total_limit = 64u << 20;
struct Pool {
    std::mutex lock;
    List entries;
    std::size_t bytes{};
};
std::shared_ptr<Pool> pool() {
    static const auto shared = std::make_shared<Pool>();
    return shared;
}
std::size_t cost(const BakedTip& tip) {
    return tip.weights.size() * sizeof(std::uint16_t) + tip.tones.size() + sizeof(tip);
}
bool belongs(const Style& style, const BakedTip& data) {
    const auto& t = data.transform;
    if (!t.bitmap)
        return style.tips.empty();
    return t.tip < style.tips.size() && data.source.lock() == style.tips[t.tip];
}
}  // namespace
struct TipCache {
    std::shared_ptr<Pool> shared = pool();
    std::map<TipTransform, List::iterator> local;
    std::array<std::size_t, 16> recent{};
    std::size_t cursor{}, bytes{};
    std::uint64_t hits{}, misses{};
    bool saved{};
    ~TipCache() {
        std::lock_guard guard(shared->lock);
        for (auto& [_, it] : local)
            shared->entries.erase(it);
        shared->bytes -= bytes;
    }
    void evict(List::iterator it) {
        auto n = cost(*it->second);
        auto* owner = it->first;
        owner->local.erase(it->second->transform);
        owner->bytes -= n;
        shared->bytes -= n;
        shared->entries.erase(it);
    }
    void insert(Page page) {
        const auto n = cost(*page);
        if (n > entry_limit)
            return;
        std::lock_guard guard(shared->lock);
        if (auto it = local.find(page->transform); it != local.end())
            evict(it->second);
        while (bytes + n > brush_limit || local.size() >= 128) {
            auto it = std::find_if(shared->entries.rbegin(), shared->entries.rend(),
                                   [&](auto& x) { return x.first == this; });
            evict(std::prev(it.base()));
        }
        while (shared->bytes + n > total_limit || shared->entries.size() >= 4096)
            evict(std::prev(shared->entries.end()));
        auto it = shared->entries.emplace(shared->entries.begin(), this, std::move(page));
        try {
            local.emplace(it->second->transform, it);
        } catch (...) {
            shared->entries.erase(it);
            throw;
        }
        bytes += n;
        shared->bytes += n;
    }
    Page lookup(const Style& style, const TipTransform& t, bool& cook) {
        std::lock_guard guard(shared->lock);
        auto i = local.find(t);
        if (i != local.end() && belongs(style, *i->second->second)) {
            shared->entries.splice(shared->entries.begin(), shared->entries, i->second);
            ++hits;
            return i->second->second;
        }
        ++misses;
        // A one-off random transform should not allocate a square of pixels.
        // This filter controls admission only. Reuse always tests the full key.
        auto signature = std::hash<double>{}(t.width_factor) ^ (std::hash<double>{}(t.cx) << 1) ^
                         (std::hash<double>{}(t.cy) >> 2) ^ std::hash<double>{}(t.cosine) ^
                         (std::hash<double>{}(t.height_factor) >> 1) ^ t.flow;
        if (!cook)
            cook = std::ranges::find(recent, signature | 1) != recent.end();
        recent[cursor++ % recent.size()] = signature | 1;
        return {};
    }
};
std::shared_ptr<TipCache> make_tip_cache() {
    return std::make_shared<TipCache>();
}
TipCacheStats tip_cache_stats(const Style& style) {
    if (!style.cache)
        return {};
    auto& c = *style.cache;
    std::lock_guard lock(c.shared->lock);
    return {c.local.size(), c.bytes, c.hits, c.misses, c.saved};
}
void clear_tip_cache(Style& style) {
    style.cache = make_tip_cache();
    if (style.dual) {
        auto secondary = std::make_shared<Style>(*style.dual);
        secondary->cache = make_tip_cache();
        style.dual = std::move(secondary);
    }
}
void bake_tip_cache(Style& style, double dpi) {
    using namespace plot;
    style.validate();
    clear_tip_cache(style);
    auto warm = [&](const Style& item) {
        // A canonical coverage page contains no document samples. It may
        // be shared by dry or wet strokes with different ink colors.
        Stroke stroke;
        stroke.style = std::make_shared<Style>(item);
        stroke.fixed_ink = true;
        stroke.diameter = item.pixels(dpi);
        if (!std::isfinite(stroke.diameter))
            throw std::invalid_argument("brush.invalid");
        Program kernel(stroke);
        Stroke color_stroke = stroke;
        color_stroke.fixed_ink = false;
        std::optional<Program> colors;
        if (item.tip_color && !item.mix && item.colored_tips())
            colors.emplace(color_stroke);
        Raster base(2048, 2048, 32, dpi), dst = base;
        MaskTiles masks;
        WetState wet;
        const auto count = std::min<std::size_t>(std::max<std::size_t>(1, item.tips.size()), 8);
        auto add = [&](double diameter, double angle, double ratio, std::size_t tip, double phase) {
            if (!(diameter >= 1 && diameter <= 1024 && ratio > 0 && ratio <= 2))
                return;
            auto radius = diameter * .5;
            auto aa = item.aa;
            if (item.tips.empty() && item.hardness < .99999999) {
                if (radius > 3 && radius * (1. - item.hardness) > 25)
                    aa = 0;
                radius *= 1.5 - .5 * item.hardness;
            }
            if (radius * ratio < 1.)
                ratio = radius >= 1. ? 1. / radius : std::max(1., ratio);
            Stamp dab{1024 + phase,
                      1024 + phase,
                      radius,
                      ratio,
                      angle,
                      aa,
                      item.flow,
                      1.,
                      0.,
                      Pixel::rgba8(0, 0, 0),
                      {tip, item.mirror_x == 1, item.mirror_y == 1}};
            kernel.paint(dab, base, dst, masks, wet, true);
            if (colors && !item.tips[tip]->tones.empty())
                colors->paint(dab, base, dst, masks, wet, true);
        };
        for (std::size_t i = 0; i < count; ++i) {
            for (double diameter : {1., 2., 4., 8., 16., 32., 64., 128., 256.})
                add(diameter, item.angle, item.thickness, i, 0.);
            add(stroke.diameter, item.angle + 90., item.thickness, i, 0.);
            add(stroke.diameter, item.angle, item.thickness * .5, i, 0.);
            add(stroke.diameter, item.angle, item.thickness, i, .5);
            add(stroke.diameter, item.angle, item.thickness, i, 0.);
            if (tip_cache_stats(item).bytes >= brush_limit / 2)
                break;
        }
        std::lock_guard guard(item.cache->shared->lock);
        item.cache->saved = true;
    };
    if (style.dual && style.dual_enabled)
        warm(*style.dual);
    warm(style);
}
namespace plot {
std::shared_ptr<const BakedTip> transformed(const Style& style, const Shape& shape, const BitmapDab& bitmap,
                                            const Stamp& dab, int flow, Rect b, bool colored, bool prepare_only) {
    const auto channels = colored ? bitmap.image.channels() : 0u;
    if (!style.cache || !b.width || !b.height ||
        std::uint64_t(b.width) * b.height > (entry_limit - sizeof(BakedTip)) / (2 + channels))
        return {};
    // A small freehand dab at a unique phase is cheaper to evaluate than to
    // contend for the shared cache across several independent dry strokes.
    if (!prepare_only && b.width * b.height < 1024 &&
        (dab.x * 2 != std::trunc(dab.x * 2) || dab.y * 2 != std::trunc(dab.y * 2)))
        return {};
    TipTransform t;
    t.channels = channels;
    t.cx = dab.x - b.x;
    t.cy = dab.y - b.y;
    t.flow = flow;
    t.width = b.width;
    t.height = b.height;
    t.aa = dab.aa;
    t.bitmap = !style.tips.empty();
    if (t.bitmap) {
        t.width_factor = bitmap.u_step;
        t.height_factor = bitmap.v_step;
        t.cosine = bitmap.axes.c;
        t.sine = bitmap.axes.s;
        t.alpha_only = style.mix;
        t.level = int(bitmap.image.level);
        t.tip = unsigned(dab.tip.index);
        auto origin = std::max(
            0., std::floor(bitmap.cx - std::abs(t.cosine) * bitmap.image.width / (2 * std::abs(t.width_factor)) -
                           std::abs(t.sine) * bitmap.image.height / (2 * std::abs(t.height_factor))));
        if (origin > INT32_MAX)
            return {};
        t.anchor = int(origin) - b.x;
    } else {
        t.width_factor = shape.radius;
        t.height_factor = shape.aspect;
        t.cosine = shape.axes.c;
        t.sine = shape.axes.s;
        t.raised = shape.raised;
        t.hardness = shape.hardness;
    }
    if (!std::isfinite(t.width_factor) || !std::isfinite(t.height_factor) || !std::isfinite(t.cx) ||
        !std::isfinite(t.cy))
        return {};
    bool cook = prepare_only;
    if (auto page = style.cache->lookup(style, t, cook))
        return page;
    if (!cook)
        return {};
    auto out = std::make_shared<BakedTip>();
    out->transform = t;
    if (t.bitmap)
        out->source = style.tips.at(t.tip);
    out->weights.resize(std::size_t(b.width) * b.height);
    out->tones.resize(out->weights.size() * channels);
    // Keep the very same sampling origin and coefficient rounding as the
    // direct path. Rows are captured before stencil, texture and color mixing.
    TipColors colors{};
    colors.alpha_only = style.mix;
    for (int i = 0; i < b.height; ++i) {
        auto row = std::span(out->weights).subspan(std::size_t(i) * b.width, b.width);
        if (channels)
            colors.record = std::span(out->tones).subspan(std::size_t(i) * b.width * channels, b.width * channels);
        if (t.bitmap)
            bitmap.row(b.x, b.y + i, row, flow, colors);
        else
            shape.row(b.x, b.y + i, row, flow);
    }
    style.cache->insert(out);
    return out;
}
namespace {
unsigned source_crc(const Mask& image) {
    uLong crc = 0;
    auto add = [&](const auto& pixels) {
        auto* p = pixels.data();
        auto n = pixels.size();
        while (n) {
            auto block = std::min<std::size_t>(n, UINT_MAX);
            crc = crc32(crc, p, uInt(block));
            p += block;
            n -= block;
        }
    };
    add(image.pixels);
    add(image.tones);
    return unsigned(crc);
}
void check_tip(bool ok) {
    if (!ok)
        throw std::invalid_argument("brush.invalid_tip_cache");
}
}  // namespace
Bytes pack_tips(const Style& s, std::size_t allowance) {
    if (!s.cache || !allowance)
        return {};
    auto& owner = *s.cache;
    std::vector<Page> list;
    {
        std::lock_guard guard(owner.shared->lock);
        if (!owner.saved)
            return {};
        for (auto& [cache, page] : owner.shared->entries) {
            if (cache != &owner || !belongs(s, *page) || cost(*page) > allowance)
                continue;
            allowance -= cost(*page);
            list.push_back(page);
        }
    }
    if (list.empty())
        return {};
    std::map<unsigned, unsigned> material;
    Writer writer;
    const bool colored = std::ranges::any_of(list, [](auto& page) { return page->transform.channels != 0; });
    writer.u32(colored ? 0x54495002 : 0x54495001);
    writer.u32(unsigned(list.size()));
    for (auto& page : list) {
        const auto& t = page->transform;
        for (auto n : {t.cx, t.cy, t.width_factor, t.height_factor, t.cosine, t.sine, t.hardness})
            writer.f64(n);
        for (auto n : {t.width, t.height, t.flow, t.aa, t.level, t.anchor})
            writer.i32(n);
        writer.u32(t.tip);
        writer.u8(unsigned(t.bitmap) | (unsigned(t.raised) << 1) | (unsigned(t.alpha_only) << 2) | (t.channels << 3));
        if (t.bitmap && !material.contains(t.tip))
            material.emplace(t.tip, source_crc(*s.tips.at(t.tip)));
        writer.u32(t.bitmap ? material.at(t.tip) : 0);
        Bytes raw;
        raw.reserve(page->weights.size() * 2 + page->tones.size());
        for (auto word : page->weights) {
            raw.push_back(std::uint8_t(word));
            raw.push_back(std::uint8_t(word >> 8));
        }
        raw.insert(raw.end(), page->tones.begin(), page->tones.end());
        uLongf length = compressBound(uLong(raw.size()));
        Bytes compressed(length);
        check_tip(compress2(compressed.data(), &length, raw.data(), uLong(raw.size()), Z_BEST_SPEED) == Z_OK);
        compressed.resize(length);
        writer.section(compressed);
    }
    writer.u32(std::uint32_t(crc32(0, writer.data.data(), uInt(writer.data.size()))));
    return std::move(writer.data);
}
std::size_t unpack_tips(const Style& style, std::span<const std::uint8_t> bytes, std::size_t allowance) {
    if (!style.cache || bytes.empty() || !allowance)
        return 0;
    if (bytes.size() > 2 * brush_limit || bytes.size() < 12)
        return 0;
    std::size_t charged = 0;
    try {
        Reader in(bytes.first(bytes.size() - 4)), check(bytes.last(4));
        check_tip(check.u32() == crc32(0, bytes.data(), uInt(bytes.size() - 4)));
        const auto version = in.u32();
        check_tip(version == 0x54495001 || version == 0x54495002);
        auto count = in.u32();
        check_tip(count <= 128);
        std::map<unsigned, unsigned> material;
        std::vector<Page> ready;
        for (unsigned i = 0; i < count; ++i) {
            auto page = std::make_shared<BakedTip>();
            auto& t = page->transform;
            for (auto* out : {&t.cx, &t.cy, &t.width_factor, &t.height_factor, &t.cosine, &t.sine, &t.hardness}) {
                *out = in.f64();
                check_tip(std::isfinite(*out));
            }
            for (auto* out : {&t.width, &t.height, &t.flow, &t.aa, &t.level, &t.anchor})
                *out = in.i32();
            t.tip = in.u32();
            auto flags = in.u8();
            t.bitmap = flags & 1;
            t.raised = flags & 2;
            t.alpha_only = flags & 4;
            auto crc = in.u32();
            t.channels = flags >> 3;
            check_tip(!t.channels ||
                      (version == 0x54495002 && t.bitmap && !t.alpha_only && (t.channels == 1 || t.channels == 3)));
            check_tip(t.width > 0 && t.height > 0 && t.level >= 0 && t.level <= 2 && t.flow >= 0 && t.flow <= one &&
                      t.aa >= 0 && t.aa <= 3);
            auto n = std::uint64_t(t.width) * t.height;
            check_tip(n <= (entry_limit - sizeof(BakedTip)) / (2 + t.channels));
            auto raw_size = std::size_t(n) * (2 + t.channels);
            check_tip(charged + raw_size + sizeof(BakedTip) <= std::min(allowance, brush_limit));
            charged += raw_size + sizeof(BakedTip);
            if (t.bitmap) {
                check_tip(t.tip < style.tips.size());
                check_tip(!t.channels || t.channels == style.tips[t.tip]->color_channels());
                if (!material.contains(t.tip))
                    material.emplace(t.tip, source_crc(*style.tips[t.tip]));
                check_tip(crc == material.at(t.tip));
                page->source = style.tips[t.tip];
            } else
                check_tip(style.tips.empty());
            auto data = in.section();
            uLong consumed = uLong(data.remaining());
            uLongf len = uLongf(raw_size);
            Bytes raw(len);
            auto source = data.take(consumed);
            check_tip(uncompress2(raw.data(), &len, source.data(), &consumed) == Z_OK && len == raw.size() &&
                      consumed == source.size());
            page->weights.reserve(n);
            for (std::size_t j = 0; j < n; ++j) {
                auto q = raw[2 * j] + unsigned(raw[2 * j + 1]) * 256;
                check_tip(q <= one);
                page->weights.push_back(std::uint16_t(q));
            }
            page->tones.assign(raw.begin() + std::ptrdiff_t(2 * n), raw.end());
            ready.push_back(std::move(page));
        }
        check_tip(!in.remaining());
        for (auto it = ready.rbegin(); it != ready.rend(); ++it)
            style.cache->insert(*it);
        std::lock_guard lock(style.cache->shared->lock);
        style.cache->saved = true;
    } catch (const FormatError&) {
        return charged;
    } catch (const std::invalid_argument&) {
        return charged;
    }
    return charged;
}
}  // namespace plot
}  // namespace retas::brush
