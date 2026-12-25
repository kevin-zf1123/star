#include "history_snapshot.hpp"
#include <algorithm>
#include <array>
#include <cstring>

namespace retas::snapshot_detail {
namespace {
constexpr std::size_t page_size = 4096;
constexpr std::size_t threshold = 1024;
using Chunk = std::shared_ptr<const Bytes>;
using Pages = std::vector<Chunk>;
using Run = std::shared_ptr<const Pages>;
using TileMap = decltype(Raster::tiles);
using View = std::span<const std::uint8_t>;
enum class Body { Plain, Drawing, Lines };
struct Field {
    std::size_t slot{};
    std::vector<Run> runs;
};
struct Tiles {
    std::size_t slot{};
    std::shared_ptr<const TileMap> table;
};
template <class D, class Binary, class RasterIndex>
void visit(D& doc, Binary bytes, RasterIndex tiles) {
    std::size_t slot{};
    auto field = [&](auto& value, Body kind = Body::Plain) { bytes(slot++, value, kind); };
    field(doc.base.suffix);
    field(doc.preview);
    field(doc.layer_suffix);
    field(doc.trailing);
    for (auto& layer : doc.layers) {
        const bool drawing = !layer.opaque && (layer.family == 0x22100000 || layer.family == 0x24400000);
        field(layer.specific, drawing ? Body::Drawing : Body::Plain);
        field(layer.suffix);
        field(layer.plane_suffix);
        field(layer.opaque_record);
        for (auto& plane : layer.planes) {
            // Frame parameters are exchanged separately from content on
            // replay. Their live values belong to the destination document.
            if (plane.family != 0x40001008 && plane.family != 0x40002008 && plane.family != 0x40000080) {
                const bool line = drawing && (plane.family == 0x21210001 || plane.family == 0x21220001);
                field(plane.specific, line ? Body::Lines : Body::Plain);
            }
            field(plane.suffix);
            field(plane.opaque_record);
            if (plane.raster)
                tiles(slot++, plane.raster->tiles);
        }
    }
}
// An appended curve shifts the start of every following pool. Give the six
// pool bodies independent page origins, and keep all framing and suffix bytes.
// A field without the expected framing is safe to store as a single run.
struct Runs {
    std::array<std::size_t, 10> ends{};
    std::size_t count{};
    Runs(View input, Body kind) {
        try {
            Reader outer(input);
            auto split = [&](Reader& r) {
                auto pool = r.section();
                ends[count++] = pool.offset();
                return pool;
            };
            if (kind == Body::Drawing) {
                (void)outer.section();
                auto bodies = outer.section();
                for (int i = 0; i < 6; ++i)
                    (void)split(bodies);
                ends[count++] = bodies.offset();
            } else if (kind == Body::Lines) {
                (void)split(outer);
                (void)split(outer);
                ends[count++] = outer.offset();
            }
        } catch (const FormatError&) {
            count = 0;
        }
        ends[count++] = input.size();
    }
};
Run share(View src, const Run& prior) {
    auto count = src.size() / page_size + (src.size() % page_size != 0);
    std::shared_ptr<Pages> pages;
    for (std::size_t i = 0; i < count; ++i) {
        auto part = src.first(std::min(page_size, src.size()));
        src = src.subspan(part.size());
        const auto* old = prior && i < prior->size() ? (*prior)[i].get() : nullptr;
        if (old && old->size() == part.size() && !std::memcmp(old->data(), part.data(), part.size())) {
            if (pages)
                pages->push_back((*prior)[i]);
            continue;
        }
        if (!pages) {
            pages = std::make_shared<Pages>();
            pages->reserve(count);
            if (i)
                pages->assign(prior->begin(), prior->begin() + i);
        }
        pages->push_back(std::make_shared<const Bytes>(part.begin(), part.end()));
    }
    if (pages)
        return pages;
    if (prior && prior->size() == count)
        return prior;
    if (!count)
        return {};
    return std::make_shared<const Pages>(prior->begin(), prior->begin() + count);
}
template <class T> const T* find(std::span<const T> rows, std::size_t slot) {
    auto it = std::ranges::lower_bound(rows, slot, {}, &T::slot);
    return it != rows.end() && it->slot == slot ? &*it : nullptr;
}
}  // namespace

struct Payload {
    std::vector<Field> fields;
    std::vector<Tiles> maps;
};
Storage capture(const DocumentData& d, const Storage& previous) {
    std::shared_ptr<Payload> result;
    auto payload = [&]() -> Payload& {
        if (!result)
            result = std::make_shared<Payload>();
        return *result;
    };
    visit(d, [&](std::size_t slot, const Bytes& bytes, Body kind) {
        if (bytes.size() < threshold)
            return;
        auto* prior = previous ? find<Field>(previous->fields, slot) : nullptr;
        const Runs runs(bytes, kind);
        auto& field = payload().fields.emplace_back();
        field.slot = slot;
        field.runs.reserve(runs.count);
        std::size_t from = 0;
        for (std::size_t i = 0; i < runs.count; ++i) {
            auto part = View(bytes).subspan(from, runs.ends[i] - from);
            field.runs.push_back(share(part, prior && i < prior->runs.size() ? prior->runs[i] : Run{}));
            from = runs.ends[i];
        }
    }, [&](std::size_t slot, const TileMap& tiles) {
        if (tiles.empty())
            return;
        auto* prior = previous ? find<Tiles>(previous->maps, slot) : nullptr;
        // RasterTile equality checks backing identity, without decoding
        // compressed tiles or reading pixels from other render threads.
        auto table = prior && *prior->table == tiles ? prior->table : std::make_shared<const TileMap>(tiles);
        payload().maps.push_back({slot, std::move(table)});
    });
    return result;
}
void detach(DocumentData& d, const Storage& stored) noexcept {
    if (!stored)
        return;
    auto field = stored->fields.begin();
    auto map = stored->maps.begin();
    visit(d, [&](std::size_t slot, Bytes& bytes, Body) {
        if (field != stored->fields.end() && field->slot == slot) {
            Bytes{}.swap(bytes);
            ++field;
        }
    }, [&](std::size_t slot, TileMap& tiles) {
        if (map != stored->maps.end() && map->slot == slot) {
            tiles.clear();
            ++map;
        }
    });
    // Replay always reattaches the current save baseline. Retaining previous
    // versions here would pin an entire file for each intermediate save.
    d.original.reset();
    d.original_content.reset();
}
DocumentData restore(const DocumentData& skeleton, const Payload& stored) {
    auto doc = skeleton;
    auto field = stored.fields.begin();
    auto map = stored.maps.begin();
    visit(doc, [&](std::size_t slot, Bytes& bytes, Body) {
        if (field == stored.fields.end() || field->slot != slot)
            return;
        std::size_t size{};
        for (auto& run : field->runs)
            if (run)
                for (auto& chunk : *run)
                    size += chunk->size();
        bytes.reserve(size);
        for (auto& run : field->runs)
            if (run)
                for (auto& chunk : *run)
                    bytes.insert(bytes.end(), chunk->begin(), chunk->end());
        ++field;
    }, [&](std::size_t slot, TileMap& tiles) {
        if (map != stored.maps.end() && map->slot == slot) {
            tiles = *map->table;
            ++map;
        }
    });
    if (field != stored.fields.end() || map != stored.maps.end())
        throw std::logic_error("Invalid drawing history layout");
    return doc;
}
}  // namespace retas::snapshot_detail
