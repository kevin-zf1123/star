#include "../../canvas/parallel.hpp"
#include "plot.hpp"
#include "vector_ink.hpp"
#include <algorithm>
#include <unordered_map>

namespace retas::brush::vector_ink {
namespace {
Rect run(Raster& dst, const Stroke& s) {
    Engine engine(dst, s);
    if (!s.path)
        for (auto q : s.samples)
            engine.append(q);
    engine.finish();
    dst = engine.result();
    return engine.dirty();
}
void lines(InkLayer& ink) {
    ink.textured_lines.clear();
    for (auto& s : ink.strokes)
        if (s->path)
            ink.textured_lines.push_back(s->path->geometry.line);
}
bool picks_up(const Stroke& s) {
    const auto& style = *s.style;
    return style.mix || (style.dual_enabled && style.dual && style.dual->mix);
}
void extend(Rect& a, Rect b) {
    if (b.width <= 0 || b.height <= 0)
        return;
    if (a.width <= 0) {
        a = b;
        return;
    }
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    a = {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
bool touches(Rect a, Rect b) {
    return a.width > 0 && a.height > 0 && b.width > 0 && b.height > 0 && a.x < b.x + b.width && b.x < a.x + a.width &&
           a.y < b.y + b.height && b.y < a.y + a.height;
}
}  // namespace
void update(InkLayer& ink) {
    lines(ink);
    ink.rendered = ink.base;
    ink.footprints.clear();
    for (auto& s : ink.strokes) {
        const auto bounds = run(ink.rendered, *s);
        if (ink.vector)
            ink.footprints.push_back(bounds);
    }
}
// A material sampler reads the same bounded footprint that it marks,
// even when there is no pigment underneath. A wet stroke may carry it
// the length of its path. See the forward and backward walks below.
Rect repaint(InkLayer& ink, const InkLayer& previous, Replay* cache) {
    if (ink.strokes == previous.strokes)
        return {};
    auto full = [&]() -> Rect {
        update(ink);
        return {0, 0, ink.base.width, ink.base.height};
    };
    if (!previous.vector || previous.footprints.size() != previous.strokes.size())
        return full();
    lines(ink);
    ink.footprints.resize(ink.strokes.size());
    const auto prefix = std::size_t(std::ranges::mismatch(previous.strokes, ink.strokes).in2 - ink.strokes.begin());
    std::unordered_map<const Stroke*, std::size_t> old;
    old.reserve(previous.strokes.size() - prefix);
    for (std::size_t i = prefix; i < previous.strokes.size(); ++i)
        old.emplace(previous.strokes[i].get(), i);
    // Fixed-color dry marks have no dependency on earlier colors. Resolve
    // dab overlap once per changed stroke in parallel. Keep pigment feedback,
    // dual brushes, edge filters and arbitrary blending in strict paint order.
    std::map<std::size_t, std::optional<DryCoverage>> deposits;
    std::vector<std::size_t> independent;
    for (std::size_t i = prefix; i < ink.strokes.size(); ++i) {
        auto& s = *ink.strokes[i];
        if (old.contains(&s) || !DryCoverage::accepts(s))
            continue;
        independent.push_back(i);
        if (independent.size() == 16)
            break;
    }
    if (!independent.empty()) {
        constexpr std::size_t max_tiles = (40u << 20) / (Raster::tile_side * Raster::tile_side * sizeof(std::uint16_t));
        std::vector<std::optional<DryCoverage>> work(independent.size());
        std::vector<std::shared_ptr<DryPrefix>*> cursors(work.size());
        std::vector<const Stroke*> source(work.size());
        if (cache)
            for (std::size_t k = 0; k < independent.size(); ++k) {
                auto i = independent[k];
                if (i >= previous.strokes.size())
                    continue;
                const auto& prior = previous.strokes[i];
                const auto id = ink.strokes[i]->path->geometry.line;
                if (!prior->path || prior->path->geometry.line != id)
                    continue;
                if (!cache->starts.contains(id) && cache->starts.size() >= 16)
                    continue;
                source[k] = prior.get();
                cursors[k] = &cache->starts[id];
            }
        canvas::parallel_tiles(
            work.size(), !cache || cache->parallel, cache ? cache->stop : std::stop_token{}, [&](std::size_t n) {
                work[n] = DryCoverage::prepare(ink.base, *ink.strokes[independent[n]], max_tiles / independent.size(),
                                               source[n], cursors[n]);
            });
        for (std::size_t i = 0; i < work.size(); ++i)
            if (work[i])
                deposits.emplace(independent[i], std::move(work[i]));
    }
    Rect damage{};
    std::optional<std::pair<std::size_t, Raster>> first;
    std::size_t prior_position = prefix;
    for (std::size_t i = 0; i < ink.strokes.size(); ++i) {
        const auto& s = *ink.strokes[i];
        // Older samplers can read a clamped centre outside the clipped
        // paint area. Their recorded bounds don't describe every read.
        if (picks_up(s) && s.sampler != Sampler::Material)
            return full();
        auto& footprint = ink.footprints[i];
        if (i < prefix) {
            footprint = previous.footprints[i];
        } else if (auto prior = old.find(&s); prior != old.end()) {
            if (prior->second < prior_position)
                return full();
            prior_position = prior->second + 1;
            footprint = previous.footprints[prior->second];
            old.erase(prior);
        } else if (auto cached = deposits.find(i); cached != deposits.end()) {
            footprint = cached->second->bounds;
            extend(damage, footprint);
        } else {
            // Measure the real deposit, including spray, texture, pressure,
            // taper, dual stamps and any edge filtering outside the centreline.
            auto seed = ink.base;
            footprint = run(seed, s);
            extend(damage, footprint);
            if (!first)
                first.emplace(i, std::move(seed));
        }
    }
    for (const auto& [_, position] : old)
        extend(damage, previous.footprints[position]);
    if (damage.width <= 0)
        return {};
    // A later wet stroke that samples changed ink can affect its entire
    // path. Advance in paint order so this also covers chains of pickups.
    for (std::size_t i = prefix; i < ink.strokes.size(); ++i) {
        const auto bounds = ink.footprints[i];
        if (touches(damage, bounds) && picks_up(*ink.strokes[i]))
            extend(damage, bounds);
    }
    constexpr int n = Raster::tile_side;
    int l = damage.x / n * n, t = damage.y / n * n;
    Rect tiles{l, t, ((damage.x + damage.width - 1) / n + 1) * n - l, ((damage.y + damage.height - 1) / n + 1) * n - t};
    // Rebuild whole destination tiles. A stroke crossing the tile edge
    // may have picked up ink from an earlier stroke on another tile.
    // Include those prerequisites without publishing the other tile.
    Rect inputs = tiles;
    std::vector<std::size_t> replay;
    for (auto i = ink.strokes.size(); i > 0;) {
        --i;
        const auto bounds = ink.footprints[i];
        if (!touches(inputs, bounds))
            continue;
        replay.push_back(i);
        if (picks_up(*ink.strokes[i]))
            extend(inputs, bounds);
    }
    auto scratch = ink.base;
    bool started = false;
    for (auto it = replay.rbegin(); it != replay.rend(); ++it) {
        auto i = *it;
        if (!started && first && first->first == i)
            scratch = std::move(first->second);
        else if (auto j = deposits.find(i); j != deposits.end())
            j->second->composite_into(scratch, *ink.strokes[i]);
        else
            run(scratch, *ink.strokes[i]);
        started = true;
    }
    auto affected = [&](TileCoord c) { return tiles.contains(c.x * n, c.y * n); };
    std::erase_if(ink.rendered.tiles, [&](const auto& item) { return affected(item.first); });
    for (auto& [coord, tile] : scratch.tiles)
        if (affected(coord))
            ink.rendered.tiles.emplace(coord, std::move(tile));
    return damage;
}
}  // namespace retas::brush::vector_ink
