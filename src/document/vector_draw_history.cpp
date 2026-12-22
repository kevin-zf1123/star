#include "retas/capacity.hpp"
#include "vector_draw_history.hpp"
#include "../vector/edit/vector_graph_edit.hpp"
#include "../io/cel/vector_archive_budget.hpp"
#include <bit>
#include <cstring>
#include "retas/vector_extension_archive.hpp"
namespace retas::vector_draw_history_detail {
namespace {
using vector_graph_detail::OwnerLists;
bool vert(unsigned f) {
    return f == 0x21210001u || f == 0x21220001u;
}
bool positive(VectorBounds b) {
    return b.left < b.right && b.top < b.bottom;
}
bool contained(VectorBounds a, VectorBounds b) {
    return a.left <= b.left && a.top <= b.top && a.right >= b.right && a.bottom >= b.bottom;
}
int reference(int id) {
    return id < 0 ? -1 : id;
}
template <class T> void remove_first(std::vector<T>& a, const T& v) {
    const auto i = std::ranges::find(a, v);
    if (i != a.end())
        a.erase(i);
}
template <class T> std::uint64_t value_storage(const T& value) {
    std::uint64_t size = sizeof(T);
    if constexpr (std::is_same_v<T, Bytes>)
        size += value.size();
    if constexpr (std::is_same_v<T, VectorVertex> || std::is_same_v<T, VectorModelCurve>)
        size += 4 * value.subcurves.size();
    if constexpr (std::is_same_v<T, VectorSubcurve>)
        size += 4 * value.scales.size();
    if constexpr (std::is_same_v<T, VectorLine> || std::is_same_v<T, VectorArchiveLoop>)
        size += sizeof(VectorLineMember) * value.members.size();
    if constexpr (std::is_same_v<T, VectorArchiveLoop>)
        size += value.suffix.size();
    if constexpr (std::is_same_v<T, VectorArchiveRegion>)
        size += value_storage(value.outer) + 4 * (value.holes.size() + value.faces.size());
    return size;
}
template <class T> std::uint64_t pool_storage(const std::vector<VectorPoolRecord<T>>& pool) {
    std::uint64_t size{};
    for (const auto& r : pool)
        size += sizeof(r) + value_storage(r.value) + r.suffix.size();
    return size;
}
template <class T> using PoolMemory = vector_paint_history_detail::CachePoolMemory<T>;
template <class T> struct Pool {
    struct Cell {
        T value{};
        Bytes suffix;
        bool active{};
    };
    std::map<int, Cell> cells;
    vector_material_detail::VectorSlots slots;
    Budget& budget;
    bool touched{};
    Pool(std::vector<VectorPoolRecord<T>>& source, std::optional<int> high, Budget& b)
        : slots(source, b.work, b.stop, high), budget(b) {
        b.allocate(source.size() * (sizeof(Cell) + 128));
        for (auto& r : source)
            cells.emplace(r.index, Cell{std::move(r.value), std::move(r.suffix), true});
        std::vector<VectorPoolRecord<T>>{}.swap(source);
    }
    bool active(int id) const {
        const auto i = cells.find(id);
        return i != cells.end() && i->second.active;
    }
    Cell& cell(int id) {
        if (id < 0)
            throw std::invalid_argument("Paint history negative slot reference");
        auto found = cells.find(id);
        if (found != cells.end())
            return found->second;
        budget.allocate(sizeof(Cell) + 128);
        Cell fresh;
        if constexpr (std::is_same_v<T, VectorModelCurve>) {
            fresh.value.line = -1;
            fresh.value.targets = {-1, -1};
            fresh.value.crosspoints = {-1, -1};
        }
        if constexpr (std::is_same_v<T, VectorArchiveFace>) {
            fresh.value.region = -1;
            fresh.value.material = -1;
        }
        return cells.emplace(id, std::move(fresh)).first->second;
    }
    T& value(int id) { return cell(id).value; }
    bool activate(int id, Budget& b) {
        b.visit();
        if (active(id))
            return false;
        auto& target = cell(id);
        // 634A20 activates the requested identity, never a fresh free slot.
        auto it = slots.live.insert(id).first;
        if (id > slots.high)
            slots.high = id;
        if (id == slots.cursor) {
            // All smaller slots were already occupied before this activation.
            // Advance through the newly contiguous run only.
            while (it != slots.live.end() && *it == slots.cursor) {
                b.visit();
                if (slots.cursor == INT32_MAX)
                    throw std::length_error("VecDraw slot identity exhausted");
                ++slots.cursor;
                ++it;
            }
        }
        target.active = true;
        touched = true;
        return true;
    }
    void retire(int id, Budget& b) {
        b.visit();
        if (!active(id))
            return;
        slots.release(id);
        cells.at(id).active = false;
        touched = true;
    }
    std::vector<VectorPoolRecord<T>> output() const {
        std::vector<VectorPoolRecord<T>> out;
        out.reserve(slots.live.size());
        for (const auto& [id, c] : cells)
            if (c.active)
                out.push_back({id, c.value, c.suffix});
        return out;
    }
    std::uint64_t storage() const {
        std::uint64_t size{};
        for (const auto& [id, c] : cells) {
            (void)id;
            if (c.active)
                size += sizeof(VectorPoolRecord<T>) + value_storage(c.value) + c.suffix.size();
        }
        return size;
    }
    PoolMemory<T> remember() const {
        PoolMemory<T> result;
        result.high = slots.high;
        result.cursor = slots.cursor;
        for (const auto& [id, c] : cells)
            if (!c.active) {
                budget.visit();
                budget.allocate(sizeof(VectorPoolRecord<T>) + value_storage(c.value) + c.suffix.size());
                result.retired.push_back({id, c.value, c.suffix});
            }
        return result;
    }
    void restore(const PoolMemory<T>& saved) {
        if (saved.high != slots.high || saved.cursor != slots.cursor)
            throw std::invalid_argument("Paint baseline allocator state changed");
        for (const auto& r : saved.retired) {
            budget.visit();
            budget.allocate(value_storage(r.value) + r.suffix.size());
            auto& c = cell(r.index);
            if (c.active)
                throw std::invalid_argument("Paint baseline retired identity is active");
            c.value = r.value;
            c.suffix = r.suffix;
        }
    }
};
using Memory = vector_paint_history_detail::CacheMemory;
struct Child {
    std::uint64_t identity{};
    unsigned family{};
    std::optional<OwnerLists> lists;
};
bool drawing_lines(const Layer& owner) {
    return (owner.family == 0x22100000u || owner.family == 0x24400000u) &&
           std::ranges::all_of(owner.planes, [](const Plane& p) {
               return !p.opaque &&
                      ((vert(p.family) && !p.raster) || (p.family == 0x11240001 && p.raster && p.raster->depth == 1));
           });
}
std::vector<Child> children(const Layer& owner, Budget& b) {
    const std::size_t reference_limit = retas::capacity::counter;
    if (owner.planes.size() > retas::capacity::count)
        throw std::length_error("VecDraw child limit");
    b.allocate(owner.planes.size() * sizeof(Child));
    std::vector<Child> result;
    std::array<std::set<int>, 3> owned;
    std::size_t references{};
    for (const auto& p : owner.planes) {
        b.visit();
        Child child{p.common.runtime_identity, p.family, {}};
        if (vert(p.family)) {
            if (p.opaque || p.raster)
                throw std::invalid_argument("VecDraw requires decoded Vert topology");
            b.allocate(p.specific.size() * 2);
            child.lists.emplace(p, nullptr, retas::capacity::count);
            const std::array lists{&child.lists->vertices, &child.lists->models, &child.lists->lines};
            const auto count = lists[0]->size() + lists[1]->size() + lists[2]->size();
            if (count > reference_limit - references)
                throw std::length_error("VecDraw child reference limit");
            references += count;
            b.allocate(count * 64);
            for (unsigned lane = 0; lane < lists.size(); ++lane) {
                for (int id : *lists[lane]) {
                    b.visit(1 + std::bit_width(owned[lane].size()));
                    if (id < 0 || !owned[lane].insert(id).second)
                        throw std::invalid_argument("VecDraw competing topology ownership");
                }
            }
        }
        result.push_back(std::move(child));
    }
    return result;
}
std::vector<Child> empty_children(const std::vector<Child>& source, Budget& b) {
    b.allocate(source.size() * sizeof(Child));
    std::vector<Child> result;
    result.reserve(source.size());
    for (const auto& src : source) {
        b.visit();
        auto& child = result.emplace_back(Child{src.identity, src.family, {}});
        if (!src.lists)
            continue;
        const auto& in = *src.lists;
        b.allocate(in.topology_tail.size() + in.line_tail.size() + in.tail.size());
        auto& out = child.lists.emplace(std::vector<int>{}, std::vector<int>{}, std::vector<int>{});
        out.vertex_plane = in.vertex_plane;
        out.border_owner = in.border_owner;
        out.topology_tail = in.topology_tail;
        out.line_tail = in.line_tail;
        out.tail = in.tail;
    }
    return result;
}
struct Content {
    VectorLineArchive line;
    std::optional<VectorPaintArchive> paint;
    std::optional<VectorShapeArchive> shape;
};
Content decode(const Layer& owner, Budget& b) {
    if (owner.opaque || (owner.family != 0x22100000u && owner.family != 0x24400000u && owner.family != 0x21200000u &&
                         owner.family != 0x20800000u && owner.family != 0x40002000u && owner.family != 0x20000200u))
        throw std::invalid_argument("VecDraw requires a native Vector owner");
    std::uint64_t wire = owner.specific.size();
    for (const auto& p : owner.planes)
        wire += p.specific.size();
    if (wire > retas::capacity::section)
        throw std::length_error("VecDraw wire limit");
    if (drawing_lines(owner)) {
        const auto cost = vector_archive_detail::drawing_decode_cost(owner, vector_graph_detail::max_drawing_records,
                                                                     retas::capacity::counter, b.stop);
        b.allocate(cost.retained + 8192 + vector_runtime_detail::face_colors_storage(owner));
        b.allocate(cost.scratch);
        b.bytes -= cost.scratch;
        b.visit(cost.work);
    } else {
        b.allocate(32 * wire + 8192 + vector_runtime_detail::face_colors_storage(owner));
        b.visit(16 * wire + 1);
    }
    Content content;
    if (owner.family == 0x40002000u) {
        content.shape = decode_vector_shape_archive(owner);
        content.paint = std::move(content.shape->paint);
        content.shape->paint = {};
    } else if (owner.family == 0x21200000u || owner.family == 0x20800000u)
        content.paint = decode_vector_paint_archive(owner);
    if (content.paint) {
        content.line = std::move(content.paint->base);
        content.paint->base = {};
    } else
        content.line = decode_vector_line_archive(owner);
    return content;
}
std::uint64_t content_storage(const Content& c) {
    const auto& a = c.line;
    std::uint64_t size = sizeof(c) + pool_storage(a.vertices) + pool_storage(a.scales) + pool_storage(a.subcurves) +
                         pool_storage(a.models) + pool_storage(a.crosspoints) + pool_storage(a.lines) +
                         a.header_suffix.size() + a.body_suffix.size() + a.layer_suffix.size();
    if (c.paint) {
        const auto& p = *c.paint;
        size += pool_storage(p.loops) + pool_storage(p.regions) + pool_storage(p.faces) + pool_storage(p.gradnodes) +
                pool_storage(p.gradations) + pool_storage(p.textures) + p.face_header_suffix.size() +
                p.face_body_suffix.size() + p.core_suffix.size() + p.outer_suffix.size() +
                4 * (p.border.vertices.size() + p.border.models.size() + p.border.regions.size()) +
                p.border.topology_suffix.size() + p.border.specific_suffix.size() + p.border.record_suffix.size() +
                p.border.common.name.size() + p.border.common.suffix.size();
    }
    if (c.shape)
        size += pool_storage(c.shape->shapes) + c.shape->header_suffix.size() + c.shape->body_suffix.size();
    return size;
}
void store(Layer& owner, Content content) {
    if (content.paint) {
        content.paint->base = std::move(content.line);
        if (content.shape) {
            content.shape->paint = std::move(*content.paint);
            store_vector_shape_archive(owner, *content.shape);
        } else
            store_vector_paint_archive(owner, *content.paint);
    } else
        owner.specific = encode_vector_line_archive(content.line);
}
struct State {
    bool drawing;
    VectorLineArchive envelope;
    std::optional<VectorPaintArchive> paint;
    std::optional<VectorShapeArchive> shape;
    std::array<std::optional<int>, 6> extra_high{};
    std::vector<Child> child;
    Budget& b;
    Memory retained;
    bool extension_memory_restored{};
    Pool<VectorVertex> vertices;
    Pool<VectorLineScale> scales;
    Pool<VectorSubcurve> subs;
    Pool<VectorModelCurve> models;
    Pool<VectorCrosspoint> crosses;
    Pool<VectorLine> lines;
    State(const Layer& owner, Content a, Budget& budget, bool fresh = false, const std::vector<Child>* layout = nullptr)
        : drawing(drawing_lines(owner)), envelope(std::move(a.line)), paint(std::move(a.paint)),
          shape(std::move(a.shape)), child(layout ? empty_children(*layout, budget) : children(owner, budget)),
          b(budget), vertices(envelope.vertices, fresh ? std::nullopt : owner.runtime_vector_high_water[0], b),
          scales(envelope.scales, fresh ? std::nullopt : owner.runtime_vector_high_water[1], b),
          subs(envelope.subcurves, fresh ? std::nullopt : owner.runtime_vector_high_water[2], b),
          models(envelope.models, fresh ? std::nullopt : owner.runtime_vector_high_water[3], b),
          crosses(envelope.crosspoints, fresh ? std::nullopt : owner.runtime_vector_high_water[4], b),
          lines(envelope.lines, fresh ? std::nullopt : owner.runtime_vector_high_water[5], b) {
        for (std::size_t i = 0; i < 6; ++i)
            extra_high[i] = fresh ? std::optional<int>{} : owner.runtime_vector_high_water[i + 6];
        if (fresh && (owner.family == 0x21200000u || owner.family == 0x20800000u || owner.family == 0x40002000u))
            paint.emplace();
        if (fresh && owner.family == 0x40002000u)
            shape.emplace();
        if (fresh)
            for (auto& c : child)
                if (c.lists) {
                    c.lists->vertices.clear();
                    c.lists->models.clear();
                    c.lists->lines.clear();
                }
    }
    auto pools() { return std::tie(vertices, scales, subs, models, crosses, lines); }
    template <std::size_t... I> void restore(const Memory& m, std::index_sequence<I...>) {
        auto p = pools();
        (std::get<I>(p).restore(std::get<I>(m)), ...);
    }
    template <std::size_t... I> void retain_extensions(const Memory& m, std::index_sequence<I...>) {
        ((b.allocate(pool_storage(std::get<I + 6>(m).retired)), std::get<I + 6>(retained) = std::get<I + 6>(m)), ...);
        extension_memory_restored = true;
    }
    void restore(const Memory& m) {
        restore(m, std::make_index_sequence<6>{});
        retain_extensions(m, std::make_index_sequence<6>{});
    }
    template <std::size_t... I> void copy_extensions(Memory& m, std::index_sequence<I...>) {
        ((b.allocate(pool_storage(std::get<I + 6>(retained).retired)), std::get<I + 6>(m) = std::get<I + 6>(retained)),
         ...);
    }
    Memory remember() {
        Memory result;
        std::get<0>(result) = vertices.remember();
        std::get<1>(result) = scales.remember();
        std::get<2>(result) = subs.remember();
        std::get<3>(result) = models.remember();
        std::get<4>(result) = crosses.remember();
        std::get<5>(result) = lines.remember();
        copy_extensions(result, std::make_index_sequence<6>{});
        return result;
    }
    using Removed = std::array<std::set<int>, 3>;
    static constexpr std::array lanes{&OwnerLists::vertices, &OwnerLists::models, &OwnerLists::lines};
    void remove_member(unsigned lane, int id, Removed* removed) {
        if (removed) {
            if ((*removed)[lane].insert(id).second)
                b.allocate(64);
        } else {
            for (auto& c : child)
                if (c.lists) {
                    auto& list = (*c.lists).*lanes[lane];
                    if (drawing)
                        b.visit(list.size() + 1);
                    remove_first(list, id);
                }
        }
    }
    void endpoint(int id, int sc, Removed* removed) {
        auto& v = vertices.value(id);
        const auto n = v.subcurves.size();
        if (drawing)
            b.visit(n + 1);
        remove_first(v.subcurves, sc);
        if (n != v.subcurves.size() && v.subcurves.empty()) {
            vertices.retire(id, b);
            remove_member(0, id, removed);
        }
    }
    void free_model(int id, Removed* removed = nullptr) {
        if (!models.active(id))
            return;
        models.retire(id, b);
        auto& m = models.value(id);
        const auto chain = m.subcurves;
        for (unsigned side = 0; side < 2; ++side)
            if (m.crosspoints[side] >= 0) {
                crosses.retire(m.crosspoints[side], b);
                m.flags &= ~(0x10u << side);
                m.crosspoints[side] = -1;
            }
        if (!chain.empty()) {
            endpoint(subs.value(chain.front()).vertex_a, chain.front(), removed);
            endpoint(subs.value(chain.back()).vertex_b, chain.back(), removed);
            for (std::size_t i = 0; i + 1 < chain.size(); ++i) {
                const int id = subs.value(chain[i]).vertex_b;
                vertices.retire(id, b);
                vertices.value(id).subcurves.clear();
                remove_member(0, id, removed);
            }
        }
        for (int sc : chain) {
            const auto widths = subs.value(sc).scales;
            subs.retire(sc, b);
            subs.value(sc).scales.clear();
            for (int width : widths)
                scales.retire(width, b);
        }
        m.subcurves.clear();
        if (!chain.empty())
            m.scalars = {};
        remove_member(1, id, removed);
    }
    void free_line(int id, bool deep, Removed* removed = nullptr) {
        if (!lines.active(id))
            return;
        const auto members = lines.value(id).members;
        if (deep)
            for (auto member : members)
                free_model(member.model, removed);
        lines.retire(id, b);
        auto& l = lines.value(id);
        for (auto member : members)
            models.value(member.model).line = -1;
        l.members.clear();
        l.archived_bounds = {};
        remove_member(2, id, removed);
    }
    void clear(std::optional<std::size_t> plane, std::optional<VectorBounds> window) {
        Removed removed;
        // A positive window reads a frozen LC list. Deletion order controls
        // pool retirement, but no worker queries child membership mid-clear.
        const bool compact = drawing && window.has_value();
        for (std::size_t p = 0; p < child.size(); ++p) {
            if (!child[p].lists || (plane && p != *plane))
                continue;
            auto& list = *child[p].lists;
            if (window) {
                const auto ids = list.lines;
                for (int id : ids)
                    if (contained(*window, lines.value(id).archived_bounds))
                        free_line(id, true, compact ? &removed : nullptr);
            } else {
                const auto ms = list.models;
                for (int id : ms)
                    free_model(id);
                const auto vs = list.vertices;
                for (int id : vs) {
                    vertices.retire(id, b);
                    vertices.value(id).subcurves.clear();
                }
                list.vertices.clear();
                const auto ls = list.lines;
                for (int id : ls)
                    free_line(id, false);
            }
        }
        if (compact) {
            for (auto& c : child)
                if (c.lists)
                    for (unsigned i = 0; i < lanes.size(); ++i) {
                        if (removed[i].empty())
                            continue;
                        auto& list = (*c.lists).*lanes[i];
                        b.visit(list.size() * (1 + std::bit_width(removed[i].size())));
                        std::erase_if(list, [&](int id) { return removed[i].contains(id); });
                    }
        }
    }
    VectorLineArchive line_packet() {
        auto a = envelope;
        b.allocate(vertices.storage() + scales.storage() + subs.storage() + models.storage() + crosses.storage() +
                   lines.storage());
        a.vertices = vertices.output();
        a.scales = scales.output();
        a.subcurves = subs.output();
        a.models = models.output();
        a.crosspoints = crosses.output();
        a.lines = lines.output();
        std::size_t i{};
        std::apply([&](const auto&... p) { ((p.touched ? void(a.high_water[i++] = p.slots.high) : void(++i)), ...); },
                   pools());
        return a;
    }
    Content packet() { return {line_packet(), paint, shape}; }
    Layer carrier(const Layer& live) {
        auto layer = live;
        std::size_t i{};
        std::apply(
            [&](const auto&... p) {
                ((p.touched ? void(layer.runtime_vector_high_water[i++] = p.slots.high) : void(++i)), ...);
            },
            pools());
        for (std::size_t p = 0; p < child.size(); ++p)
            if (child[p].lists)
                child[p].lists->publish(layer.planes[p], nullptr);
        for (std::size_t i = 0; i < 6; ++i)
            if (extra_high[i])
                layer.runtime_vector_high_water[i + 6] = extra_high[i];
        return layer;
    }
    Layer finish(const Layer& live) {
        auto result = carrier(live);
        auto content = packet();
        if (drawing) {
            store(result, std::move(content));  // the encoder validates all graph references
            std::uint64_t wire = result.specific.size();
            for (const auto& plane : result.planes)
                wire += plane.specific.size();
            if (wire > retas::capacity::section)
                throw std::length_error("VecDraw wire limit");
            b.visit(wire);
        } else {
            store(result, std::move(content));
            (void)decode(result, b);
        }
        (void)children(result, b);
        return result;
    }
};
struct Copier {
    State& d;
    const Content& content;
    const VectorLineArchive& s;
    Budget& b;
    OwnerLists* topology{};
    Copier(State& target, const Content& source, Budget& budget, const VectorLineArchive* encoded = nullptr)
        : d(target), content(source), s(encoded ? *encoded : source.line), b(budget) {}
    State* live_source{};
    template <class T> using Index = std::vector<const VectorPoolRecord<T>*>;
    std::tuple<Index<VectorVertex>, Index<VectorLineScale>, Index<VectorSubcurve>, Index<VectorModelCurve>,
               Index<VectorCrosspoint>, Index<VectorLine>>
        indexes;
    template <class T> const Index<T>& ordered(const std::vector<VectorPoolRecord<T>>& pool) {
        auto& index = std::get<Index<T>>(indexes);
        if (index.empty() && !pool.empty()) {
            b.allocate(pool.size() * sizeof(index.front()));
            b.visit(3 * pool.size());
            index.reserve(pool.size());
            for (const auto& record : pool)
                index.push_back(&record);
            const auto identity = &VectorPoolRecord<T>::index;
            if (!std::ranges::is_sorted(index, {}, identity)) {
                if (std::ranges::is_sorted(index, std::ranges::greater{}, identity))
                    std::ranges::reverse(index);
                else {
                    b.visit(pool.size() * (1 + std::bit_width(pool.size())));
                    std::ranges::sort(index, {}, identity);
                }
            }
        }
        return index;
    }
    template <class T> const T& read(const std::vector<VectorPoolRecord<T>>& pool, int id) {
        if (live_source) {
            auto& source = std::get<Pool<T>&>(live_source->pools());
            b.visit(1 + std::bit_width(source.cells.size()));
            const auto found = source.cells.find(id);
            if (found == source.cells.end() || !found->second.active)
                throw std::invalid_argument("Missing live VecDraw source record");
            return found->second.value;
        }
        const auto& index = ordered(pool);
        b.visit(1 + std::bit_width(index.size()));
        const auto it = std::ranges::lower_bound(index, id, {}, &VectorPoolRecord<T>::index);
        if (it == index.end() || (*it)->index != id)
            throw std::invalid_argument("Missing VecDraw source record");
        return (*it)->value;
    }
    void vertex(int id, bool adjacency) {
        const auto& source = read(s.vertices, id);
        const bool fresh = d.vertices.activate(id, b);
        auto& target = d.vertices.value(id);
        if (fresh) {
            target.x = source.x;
            target.y = source.y;
            if (topology)
                topology->vertices.push_back(id);
        }
        if (fresh || adjacency) {
            target.subcurves = source.subcurves;
            for (int& id : target.subcurves)
                id = reference(id);
        }
    }
    void scale(int id) {
        d.scales.activate(id, b);
        d.scales.value(id) = read(s.scales, id);
    }
    void sub(int id, bool deep) {
        d.subs.activate(id, b);
        const auto& source = read(s.subcurves, id);
        auto& target = d.subs.value(id);
        target = source;
        target.vertex_a = reference(target.vertex_a);
        target.vertex_b = reference(target.vertex_b);
        target.model = reference(target.model);
        if (deep) {
            vertex(source.vertex_a, false);
            vertex(source.vertex_b, false);
            for (int width : source.scales)
                scale(width);
        }
    }
    void cross(int id) {
        d.crosses.activate(id, b);
        d.crosses.value(id) = read(s.crosspoints, id);
    }
    void model(int id, bool deep) {
        const bool fresh = d.models.activate(id, b);
        if (fresh && topology)
            topology->models.push_back(id);
        const auto& source = read(s.models, id);
        auto& target = d.models.value(id);
        target.flags = source.flags & 0xffffu;
        target.subcurves = source.subcurves;
        target.line = reference(source.line);
        target.scalars = source.scalars;
        target.crosspoints = source.crosspoints;
        for (int& id : target.crosspoints)
            id = reference(id);
        for (int side = 0; side < 2; ++side)
            if (source.targets[side] >= 0) {
                target.targets[side] = source.targets[side];
                target.target_kinds[side] = source.target_kinds[side];
            }
        if (deep) {
            for (int sc : source.subcurves)
                sub(sc, true);
            for (int cp : source.crosspoints)
                if (cp >= 0)
                    cross(cp);
            if (!source.subcurves.empty()) {
                vertex(read(s.subcurves, source.subcurves.front()).vertex_a, true);
                vertex(read(s.subcurves, source.subcurves.back()).vertex_b, true);
            }
        }
    }
    void line(int id, bool deep) {
        d.lines.activate(id, b);
        const auto& source = read(s.lines, id);
        if (deep)
            for (auto member : source.members)
                model(member.model, true);
        d.lines.value(id) = source;
        for (auto member : source.members)
            d.models.value(member.model).line = id;
    }
    template <class T, class F> void ascending(const std::vector<VectorPoolRecord<T>>& pool, F f) {
        for (const auto* record : ordered(pool)) {
            b.visit();
            f(record->index);
        }
    }
    void extensions() {
        if (!content.paint)
            return;
        if (!d.paint)
            throw std::invalid_argument("VecDraw extension family mismatch");
        auto destination = *d.paint, source = *content.paint;
        destination.base = d.line_packet();
        source.base = s;
        Layer carrier;
        carrier.family = 0x21200000u;
        auto memory = d.remember();
        const auto initialize = [&](std::size_t i, auto& saved, const auto& records) {
            if (!d.extension_memory_restored) {
                saved.high = d.extra_high[i].value_or(destination.face_high_water[i]);
                std::set<int> active;
                for (const auto& r : records)
                    active.insert(r.index);
                saved.cursor = 0;
                while (active.contains(saved.cursor)) {
                    b.visit();
                    ++saved.cursor;
                }
            }
        };
        initialize(0, std::get<6>(memory), destination.loops);
        initialize(1, std::get<7>(memory), destination.regions);
        initialize(2, std::get<8>(memory), destination.faces);
        initialize(3, std::get<9>(memory), destination.gradnodes);
        initialize(4, std::get<10>(memory), destination.gradations);
        initialize(5, std::get<11>(memory), destination.textures);
        std::size_t pool_index{};
        std::apply([&](const auto&... p) { ((carrier.runtime_vector_high_water[pool_index++] = p.high), ...); },
                   memory);
        auto copied = vector_paint_history_detail::copy_draw_extensions(carrier, std::move(destination),
                                                                        std::move(source), b, &memory);
        d.retain_extensions(memory, std::make_index_sequence<6>{});
        for (const auto& r : std::get<3>(memory).retired) {
            auto& target = d.models.value(r.index);
            target.targets = r.value.targets;
            target.target_kinds = r.value.target_kinds;
        }
        for (const auto& m : copied.base.models) {
            auto& target = d.models.value(m.index);
            target.targets = m.value.targets;
            target.target_kinds = m.value.target_kinds;
        }
        copied.base = {};
        d.extra_high = {std::get<6>(memory).high, std::get<7>(memory).high,  std::get<8>(memory).high,
                        std::get<9>(memory).high, std::get<10>(memory).high, std::get<11>(memory).high};
        d.paint = std::move(copied);
        if (content.shape) {
            if (!d.shape)
                throw std::invalid_argument("VecDraw Shape family mismatch");
            for (const auto& record : content.shape->shapes) {
                b.visit(d.shape->shapes.size() + 1);
                auto i = std::ranges::find(d.shape->shapes, record.index, &VectorPoolRecord<VectorArchiveShape>::index);
                if (i == d.shape->shapes.end()) {
                    b.allocate(sizeof(record));
                    d.shape->shapes.push_back({record.index, {}, {}});
                    i = d.shape->shapes.end() - 1;
                    d.shape->high_water = std::max(d.shape->high_water, record.index);
                }
                i->value = record.value;
                i->value.line = reference(i->value.line);
                i->value.region = reference(i->value.region);
                i->value.flags &= 0xffffu;
            }
            std::ranges::sort(d.shape->shapes, {}, &VectorPoolRecord<VectorArchiveShape>::index);
        }
    }
    void full(const std::vector<Child>& child) {
        ascending(s.vertices, [&](int id) { vertex(id, true); });
        ascending(s.scales, [&](int id) { scale(id); });
        ascending(s.subcurves, [&](int id) { sub(id, false); });
        ascending(s.models, [&](int id) { model(id, false); });
        ascending(s.crosspoints, [&](int id) { cross(id); });
        ascending(s.lines, [&](int id) { line(id, false); });
        for (std::size_t p = 0; p < child.size(); ++p) {
            if (!child[p].lists)
                continue;
            auto& out = *d.child[p].lists;
            const auto& in = *child[p].lists;
            if (!in.vertices.empty()) {
                b.allocate(64ull * (out.vertices.size() + in.vertices.size()));
                b.visit(out.vertices.size() * (1 + std::bit_width(out.vertices.size())));
                std::set<int> seen(out.vertices.begin(), out.vertices.end());
                for (int id : in.vertices) {
                    b.visit(1 + std::bit_width(seen.size()));
                    if (seen.insert(id).second)
                        out.vertices.push_back(id);
                }
            }
            out.models.insert(out.models.end(), in.models.begin(), in.models.end());
            out.lines.insert(out.lines.end(), in.lines.begin(), in.lines.end());
        }
        extensions();
    }
    void selected(const std::vector<Child>& child, const std::vector<std::size_t>& planes,
                  std::optional<VectorBounds> window) {
        std::set<std::size_t> seen;
        for (auto plane : planes) {
            b.visit();
            if (plane >= child.size() || !child[plane].lists || !seen.insert(plane).second)
                throw std::invalid_argument("VecDraw selected history requires unique Vert children");
            auto& out = *d.child[plane].lists;
            topology = &out;
            // 646550 walks LC membership even when the rectangle is NULL.
            for (int id : child[plane].lists->lines)
                if (!window || contained(*window, read(s.lines, id).archived_bounds)) {
                    line(id, true);
                    out.lines.push_back(id);
                }
            topology = nullptr;
        }
    }
    void partial(const std::vector<Child>& child, std::size_t plane, VectorBounds window) {
        if (plane >= child.size() || !child[plane].lists)
            throw std::invalid_argument("VecDraw ROI requires a Vert child");
        auto& out = *d.child[plane].lists;
        topology = &out;
        for (int id : child[plane].lists->lines)
            if (contained(window, read(s.lines, id).archived_bounds)) {
                line(id, true);
                out.lines.push_back(id);
            }
        topology = nullptr;
    }
};
}  // namespace
struct Snapshot {
    std::vector<std::size_t> selected;
    Content content;
    std::vector<Child> child;
    std::optional<std::size_t> plane;
    std::optional<VectorBounds> window;
    std::uint64_t owner{};
};
struct ManagerState {
    Layer owner;
    Content content;
    Memory memory;
};
const Layer* Manager::baseline_owner() const noexcept {
    return state_ ? &state_->owner : nullptr;
}
vector_paint_history_detail::Cache Manager::cache(Budget& b) const {
    if (!state_ || !state_->content.paint)
        throw std::logic_error("Missing extended Draw baseline");
    b.allocate(8192 + 4 * content_storage(state_->content));
    std::apply([&](const auto&... p) { (b.allocate(pool_storage(p.retired)), ...); }, state_->memory);
    vector_paint_history_detail::Cache result;
    result.owner = state_->owner;
    result.content = *state_->content.paint;
    result.content.base = state_->content.line;
    result.shape = state_->content.shape;
    result.memory = state_->memory;
    return result;
}
std::shared_ptr<const Manager> Manager::from_cache(vector_paint_history_detail::Cache cache, Budget& b) {
    b.allocate(sizeof(Manager) + sizeof(ManagerState));
    auto state = std::make_shared<ManagerState>();
    state->owner = std::move(cache.owner);
    state->content.line = std::move(cache.content.base);
    cache.content.base = {};
    state->content.paint = std::move(cache.content);
    state->content.shape = std::move(cache.shape);
    state->memory = std::move(cache.memory);
    auto result = std::make_shared<Manager>();
    result->state_ = std::move(state);
    return result;
}
namespace {
std::shared_ptr<const Snapshot> capture(const Layer& owner, const Content& source, std::optional<std::size_t> plane,
                                        std::optional<VectorBounds> window, Budget& b,
                                        const std::vector<std::size_t>& selected = {}) {
    b.allocate(sizeof(Snapshot) + selected.size() * sizeof(std::size_t));
    auto result = std::make_shared<Snapshot>();
    result->owner = owner.common.runtime_identity;
    result->plane = plane;
    result->window = window;
    result->selected = selected;
    auto child = children(owner, b);
    State fresh(owner, {}, b, true, &child);
    Copier copy{fresh, source, b};
    if (!selected.empty())
        copy.selected(child, selected, window);
    else if (window && plane)
        copy.partial(child, *plane, *window);
    else
        copy.full(child);
    result->content = fresh.packet();
    result->child = std::move(fresh.child);
    return result;
}
void apply(State& target, const Snapshot& saved, const Layer& receiver, Budget& b) {
    if (saved.owner != receiver.common.runtime_identity || saved.child.size() != target.child.size())
        throw std::invalid_argument("VecDraw owner membership changed");
    std::vector<Child> mapped = target.child;
    std::optional<std::size_t> plane;
    std::vector<std::size_t> selected;
    std::set<std::size_t> used;
    for (std::size_t p = 0; p < target.child.size(); ++p) {
        std::optional<std::size_t> found;
        for (std::size_t q = 0; q < saved.child.size(); ++q)
            if (target.child[p].identity == saved.child[q].identity &&
                target.child[p].family == saved.child[q].family) {
                if (found)
                    throw std::invalid_argument("VecDraw ambiguous child identity");
                found = q;
            }
        if (!found || !used.insert(*found).second)
            throw std::invalid_argument("VecDraw missing child identity");
        mapped[p] = saved.child[*found];
        if (saved.plane && *saved.plane == *found)
            plane = p;
        if (std::ranges::find(saved.selected, *found) != saved.selected.end())
            selected.push_back(p);
    }
    if (selected.empty())
        target.clear(plane, saved.window);
    else
        for (auto p : selected)
            target.clear(p, saved.window);
    Copier copy{target, saved.content, b};
    copy.full(mapped);
    for (std::size_t p = 0; p < mapped.size(); ++p)
        if (mapped[p].lists && (!plane || p == *plane) &&
            (selected.empty() || std::ranges::find(selected, p) != selected.end()))
            for (int id : target.child[p].lists->lines)
                target.lines.value(id).color = receiver.planes[p].common.color;
}
std::shared_ptr<const ManagerState> remember(State& state, const Layer& live, Budget& b) {
    b.allocate(sizeof(ManagerState));
    auto result = std::make_shared<ManagerState>();
    result->owner = state.carrier(live);
    Bytes{}.swap(result->owner.specific);
    result->memory = state.remember();
    result->content = state.packet();
    return result;
}
}  // namespace
std::shared_ptr<const Edit> Edit::plane_sequence(std::vector<std::shared_ptr<const Edit>> items, Budget& b) {
    if (items.empty() || std::ranges::any_of(items, [&](const auto& e) {
            return !e || !e->primary_ || !e->primary_->plane || !e->primary_->window ||
                   !e->primary_->selected.empty() || e->reverse_ != items.front()->reverse_;
        }))
        throw std::logic_error("Invalid VecDraw plane sequence");
    b.allocate(sizeof(Edit));
    auto sequence = std::make_shared<Edit>();
    sequence->reverse_ = items.front()->reverse_;
    sequence->planes_ = std::move(items);
    return sequence;
}
Prepared Edit::replay_planes(const Layer& receiver, Budget& b, const ManagerState* baseline,
                             std::shared_ptr<const ManagerState>* next) const {
    if (!drawing_lines(receiver))
        throw std::invalid_argument("Expected a drawing during plane sequence replay");
    State live(receiver, decode(receiver, b), b);
    std::optional<State> peer;
    if (baseline) {
        peer.emplace(baseline->owner, baseline->content, b);
        peer->restore(baseline->memory);
    }
    b.allocate(sizeof(Edit) + planes_.size() * sizeof(std::shared_ptr<const Edit>));
    auto opposite = std::make_shared<Edit>(*this);
    for (std::size_t step = 0; step < planes_.size(); ++step) {
        b.visit();
        const auto i = reverse_ ? step : planes_.size() - step - 1;
        const auto& item = *planes_[i];
        b.allocate(sizeof(Edit));
        auto undo = std::make_shared<Edit>(item);
        if (!undo->secondary_) {
            const auto& key = item.primary_->child.at(*item.primary_->plane);
            std::optional<std::size_t> mapped;
            for (std::size_t p = 0; p < live.child.size(); ++p) {
                if (live.child[p].identity != key.identity || live.child[p].family != key.family)
                    continue;
                if (mapped)
                    throw std::invalid_argument("Ambiguous VecDraw child");
                mapped = p;
            }
            if (!mapped)
                throw std::invalid_argument("Missing VecDraw child");
            const auto held = b.bytes;
            auto captured = std::make_shared<Snapshot>();
            captured->owner = receiver.common.runtime_identity;
            captured->plane = mapped;
            captured->window = item.primary_->window;
            {
                Content empty;
                State fresh(receiver, {}, b, true, &live.child);
                Copier copy{fresh, empty, b};
                copy.live_source = &live;
                copy.partial(live.child, *mapped, *captured->window);
                captured->content = fresh.packet();
                captured->child = std::move(fresh.child);
            }
            // Only the opposite item's sparse copied graph and child metadata survive.
            b.bytes = held;
            b.allocate(sizeof(Snapshot) + content_storage(captured->content) +
                       captured->child.capacity() * sizeof(Child));
            for (const auto& child : captured->child)
                if (child.lists) {
                    const auto& v = *child.lists;
                    b.allocate(4 * (v.vertices.capacity() + v.models.capacity() + v.lines.capacity()) +
                               v.topology_tail.capacity() + v.line_tail.capacity() + v.tail.capacity());
                }
            undo->secondary_ = std::move(captured);
        }
        const auto& saved = item.reverse_ ? *undo->secondary_ : *item.primary_;
        apply(live, saved, receiver, b);
        if (peer)
            apply(*peer, saved, baseline->owner, b);
        undo->reverse_ = !item.reverse_;
        opposite->planes_[i] = std::move(undo);
        // A live receiver reconstructs only active wire records between native
        // items. The independent history peer retains its retired slot payloads.
        if (step + 1 < planes_.size())
            std::apply(
                [&](auto&... pool) {
                    const auto discard = [&](auto& p) {
                        b.visit(p.cells.size());
                        std::erase_if(p.cells, [](const auto& entry) { return !entry.second.active; });
                    };
                    (discard(pool), ...);
                },
                live.pools());
    }
    opposite->reverse_ = !reverse_;
    if (peer)
        *next = remember(*peer, baseline->owner, b);
    return {live.finish(receiver), std::move(opposite)};
}
Prepared Edit::replay(const Layer& receiver, Budget& b) const {
    if (!planes_.empty())
        return replay_planes(receiver, b, nullptr, nullptr);
    if (!primary_)
        throw std::logic_error("Unbound VecDraw history");
    auto source = decode(receiver, b);
    b.allocate(sizeof(Edit));
    auto opposite = std::make_shared<Edit>(*this);
    if (!opposite->secondary_) {
        std::optional<std::size_t> plane;
        if (primary_->plane) {
            const auto& key = primary_->child.at(*primary_->plane);
            for (std::size_t p = 0; p < receiver.planes.size(); ++p)
                if (receiver.planes[p].common.runtime_identity == key.identity &&
                    receiver.planes[p].family == key.family) {
                    if (plane)
                        throw std::invalid_argument("VecDraw ambiguous ROI child");
                    plane = p;
                }
            if (!plane)
                throw std::invalid_argument("VecDraw missing ROI child");
        }
        std::vector<std::size_t> selected;
        for (auto old : primary_->selected) {
            const auto& key = primary_->child.at(old);
            std::optional<std::size_t> found;
            for (std::size_t p = 0; p < receiver.planes.size(); ++p)
                if (receiver.planes[p].common.runtime_identity == key.identity &&
                    receiver.planes[p].family == key.family) {
                    if (found)
                        throw std::invalid_argument("VecDraw ambiguous selected child");
                    found = p;
                }
            if (!found)
                throw std::invalid_argument("VecDraw missing selected child");
            selected.push_back(*found);
        }
        opposite->secondary_ = capture(receiver, source, plane, primary_->window, b, selected);
    }
    const auto& saved = reverse_ ? *opposite->secondary_ : *primary_;
    State target(receiver, std::move(source), b);
    apply(target, saved, receiver, b);
    auto layer = target.finish(receiver);
    opposite->reverse_ = !reverse_;
    return {std::move(layer), std::move(opposite)};
}
void DrawingChange::publish(Document& doc, DocumentData&& candidate, std::array<std::int32_t, 4> raw,
                            const std::string& label, std::stop_token stop, const PreparedOwnerPublication* publication,
                            std::uint64_t witness_storage) const {
    const auto index = std::size_t(candidate.current_layer);
    BatchContentTarget target;
    target.layer = index;
    target.vector_content = true;
    target.vector_draw_history = true;
    target.vector_plane = std::size_t(candidate.layers.at(index).current_plane);
    target.vector_damage = raw;
    target.original_drawing = &before.value();
    target.encoded_drawing = &after.value();
    doc.publish_batch_content(std::move(candidate), std::span{&target, 1}, true, label, stop,
                              {before->retained_bytes() + after->retained_bytes() + witness_storage, work},
                              publication);
}
EncodedDrawing::EncodedDrawing(VectorLineArchive graph)
    : graph_(std::move(graph)), wire_(encode_vector_line_archive(graph_)) {
    if (std::ranges::any_of(graph_.high_water, [](int high) { return high < -1; }))
        throw std::invalid_argument("Invalid VecDraw pool high-water mark");
    retained_ = sizeof(*this) - sizeof(graph_) + wire_.capacity() + graph_storage(graph_);
}
EncodedDrawing::EncodedDrawing(const Layer& source)
    : graph_(decode_vector_line_archive(source)), wire_(source.specific) {
    retained_ = sizeof(*this) - sizeof(graph_) + wire_.capacity() + graph_storage(graph_);
}
std::uint64_t graph_storage(const VectorLineArchive& graph) {
    std::uint64_t retained =
        sizeof(graph) + graph.header_suffix.capacity() + graph.body_suffix.capacity() + graph.layer_suffix.capacity();
    const auto pool = [&](const auto& records) {
        retained += records.capacity() * sizeof(typename std::decay_t<decltype(records)>::value_type);
        for (const auto& r : records) {
            retained += r.suffix.capacity();
            if constexpr (requires { r.value.subcurves; })
                retained += r.value.subcurves.capacity() * sizeof(int);
            if constexpr (requires { r.value.scales; })
                retained += r.value.scales.capacity() * sizeof(int);
            if constexpr (requires { r.value.members; })
                retained += r.value.members.capacity() * sizeof(VectorLineMember);
        }
    };
    pool(graph.vertices);
    pool(graph.scales);
    pool(graph.subcurves);
    pool(graph.models);
    pool(graph.crosspoints);
    pool(graph.lines);
    return retained;
}
const VectorLineArchive& EncodedDrawing::verified_graph(const Layer& owner, Budget& budget) const {
    if (!drawing_lines(owner))
        throw std::invalid_argument("Encoded VecDraw history requires a drawing owner");
    std::uint64_t bytes = owner.specific.size();
    for (const auto& plane : owner.planes)
        bytes += plane.specific.size();
    if (bytes > retas::capacity::section)
        throw std::length_error("VecDraw wire limit");
    if (owner.specific.size() != wire_.size())
        throw std::invalid_argument("VecDraw encoded graph does not match the prepared drawing");
    // Check every byte in native words; memcpy also handles unaligned payloads.
    // Charge two loads and one comparison per word, polling between blocks.
    std::size_t offset = 0;
    while (wire_.size() - offset >= 8) {
        const auto words = std::min<std::size_t>(4096, (wire_.size() - offset) / 8);
        budget.visit(3 * words);
        for (std::size_t n = 0; n < words; ++n, offset += 8) {
            std::uint64_t left, right;
            std::memcpy(&left, wire_.data() + offset, 8);
            std::memcpy(&right, owner.specific.data() + offset, 8);
            if (left != right)
                throw std::invalid_argument("VecDraw encoded graph does not match the prepared drawing");
        }
    }
    budget.visit(3 * (wire_.size() - offset) + graph_.vertices.size() + graph_.subcurves.size() + graph_.models.size() +
                 graph_.lines.size() + 1);
    for (; offset < wire_.size(); ++offset)
        if (wire_[offset] != owner.specific[offset])
            throw std::invalid_argument("VecDraw encoded graph does not match the prepared drawing");

    budget.allocate(retained_);
    return graph_;
}
std::shared_ptr<const Manager> Manager::ensure(std::shared_ptr<const Manager> previous, const Layer& owner, Budget& b,
                                               bool force, const EncodedDrawing* original) {
    if (previous && !force && previous->state_->owner.common.runtime_identity == owner.common.runtime_identity &&
        previous->state_->owner.family == owner.family)
        return previous;
    Content source;
    const VectorLineArchive* graph = nullptr;
    if (original)
        graph = &original->verified_graph(owner, b);
    else
        source = decode(owner, b);
    auto child = children(owner, b);
    auto carrier = owner;
    carrier.runtime_vector_high_water.fill(std::nullopt);
    State target(carrier, {}, b, true, &child);
    if (source.paint) {
        b.allocate(content_storage(source));
        target.paint->border = source.paint->border;
    }
    Copier copy{target, source, b, graph};
    copy.full(child);
    b.allocate(sizeof(Manager));
    auto result = std::make_shared<Manager>();
    result->state_ = remember(target, carrier, b);
    return result;
}
Bound Manager::bind(const Layer& post, std::optional<std::size_t> plane, std::optional<VectorBounds> raw, Budget& b,
                    const std::vector<std::size_t>& selected, const VectorLineArchive* graph) const {
    std::optional<VectorBounds> window;
    if (raw) {
        if ((!positive(*raw) && (selected.empty() || *raw != VectorBounds{})) || (!plane && selected.empty()))
            throw std::invalid_argument("VecDraw ROI requires positive damage and child");
        const auto edge = [](int n, int d) {
            const auto r = std::int64_t(n) + d;
            if (r < INT32_MIN || r > INT32_MAX)
                throw std::overflow_error("VecDraw ROI overflow");
            return int(r);
        };
        window = VectorBounds{edge(raw->left, -16), edge(raw->top, -16), edge(raw->right, 16), edge(raw->bottom, 16)};
    }
    b.allocate(sizeof(Edit) + sizeof(Manager));
    auto edit = std::make_shared<Edit>();
    edit->primary_ = capture(state_->owner, state_->content, plane, window, b, selected);
    auto child = children(post, b);
    if (graph && selected.empty() && window && plane && edit->primary_->content.line.lines.empty()) {
        if (*plane >= child.size() || !child[*plane].lists)
            throw std::invalid_argument("VecDraw ROI requires a Vert child");
        // No source LC is about to be cleared. If the destination also has
        // no LC inside the window, the native allocator and peer stay exactly
        // as they were. The child still receives its own replayable item.
        const auto& ids = child[*plane].lists->lines;
        bool occupied = false;
        if (!ids.empty()) {
            b.visit(graph->lines.size() * (1 + std::bit_width(graph->lines.size())) +
                    ids.size() * (1 + std::bit_width(graph->lines.size())));
            b.allocate(graph->lines.size() * 64);
            std::map<int, VectorBounds> bounds;
            for (const auto& r : graph->lines)
                bounds.emplace(r.index, r.value.archived_bounds);
            for (int id : ids) {
                const auto at = bounds.find(id);
                if (at == bounds.end())
                    throw std::invalid_argument("Missing VecDraw source record");
                occupied |= contained(*window, at->second);
            }
            b.bytes -= graph->lines.size() * 64;
        }
        if (!occupied) {
            auto peer = std::make_shared<Manager>(*this);
            return {std::move(edit), std::move(peer)};
        }
    }
    State target(state_->owner, state_->content, b);
    target.restore(state_->memory);
    if (selected.empty())
        target.clear(plane, window);
    else
        for (auto p : selected)
            target.clear(p, window);
    Content source;
    if (!graph)
        source = decode(post, b);
    Copier copy{target, source, b, graph};
    if (!selected.empty())
        copy.selected(child, selected, window);
    else if (window && plane)
        copy.partial(child, *plane, *window);
    else
        copy.full(child);
    auto result = std::make_shared<Manager>();
    result->state_ = remember(target, state_->owner, b);
    return {std::move(edit), std::move(result)};
}
Mirrored Manager::replay(const Edit& edit, const Layer& receiver, Budget& b) const {
    b.allocate(sizeof(Manager));
    auto manager = std::make_shared<Manager>(*this);
    bool paired = state_ && state_->owner.common.runtime_identity == receiver.common.runtime_identity &&
                  state_->owner.family == receiver.family && state_->owner.planes.size() == receiver.planes.size();
    if (paired)
        for (std::size_t p = 0; p < receiver.planes.size(); ++p)
            paired = paired && state_->owner.planes[p].family == receiver.planes[p].family;
    if (!edit.planes_.empty()) {
        auto result = edit.replay_planes(receiver, b, paired ? state_.get() : nullptr, &manager->state_);
        return {std::move(result.layer), std::move(result.opposite), std::move(manager)};
    }
    auto result = edit.replay(receiver, b);
    if (paired) {
        const auto& saved = edit.reverse_ ? *result.opposite->secondary_ : *edit.primary_;
        State target(state_->owner, state_->content, b);
        target.restore(state_->memory);
        apply(target, saved, state_->owner, b);
        manager->state_ = remember(target, state_->owner, b);
    }
    return {std::move(result.layer), std::move(result.opposite), std::move(manager)};
}
}  // namespace retas::vector_draw_history_detail
