#include "drawing_index.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace retas::drawing_edit {
using vector_graph_detail::OwnerLists;
namespace {
using Pools = std::array<Bytes, 6>;
using Claims = std::array<std::unordered_map<int, int>, 6>;
using Owners = std::array<std::vector<int>, 3>;
struct Piece {
    Pools bodies;
    std::vector<int> neighbors;
    Owners owners;
    Entry entry;
};
int checked(std::int64_t n) {
    return int(std::clamp<std::int64_t>(n, INT32_MIN, INT32_MAX));
}
void unite(VectorBounds& a, VectorBounds b) {
    vector_graph_detail::unite(a, b);
}
struct Branch {
    VectorBounds bounds{};
    std::size_t left{}, right{};
    Hit hit{};
};
// Balanced at the median on the wider axis. Separate trees per batch let a
// revision retire a set of lines without moving unrelated span records.
struct Tree {
    struct Leaf {
        VectorBounds box;
        Hit hit;
    };
    std::vector<Branch> nodes;
    std::size_t build(std::span<Leaf> input) {
        const auto index = nodes.size();
        Branch node;
        for (const auto& leaf : input)
            unite(node.bounds, leaf.box);
        nodes.emplace_back();
        if (input.size() == 1)
            node.hit = input.front().hit;
        else {
            const auto& b = node.bounds;
            bool x = std::int64_t(b.right) - b.left >= std::int64_t(b.bottom) - b.top;
            auto center = [&](VectorBounds r) {
                return x ? std::int64_t(r.left) + r.right : std::int64_t(r.top) + r.bottom;
            };
            auto mid = input.size() / 2;
            std::nth_element(input.begin(), input.begin() + mid, input.end(),
                             [&](auto& a, auto& b) { return center(a.box) < center(b.box); });
            node.left = build(input.first(mid));
            node.right = build(input.subspan(mid));
        }
        nodes[index] = node;
        return index;
    }
    void query(VectorBounds r, auto&& fn, std::size_t n = 0) const {
        if (nodes.empty())
            return;
        const auto& b = nodes[n];
        if (!intersects(r, b.bounds))
            return;
        if (!b.left)
            fn(b.hit);
        else {
            query(r, fn, b.left);
            query(r, fn, b.right);
        }
    }
    explicit Tree(std::vector<Leaf>& leaves) {
        if (!leaves.empty()) {
            nodes.reserve(2 * leaves.size() - 1);
            build(leaves);
        }
    }
};
struct Catalog {
    std::unordered_map<int, std::shared_ptr<Piece>> pieces;
    Claims claim;
    std::array<std::vector<int>, 3> order;
    explicit Catalog(const Layer& l, const VectorLineArchive& graph, bool retain_pools = true) {
        auto projected = vector_render_detail::project_encoded_drawing(l, graph, false);
        pieces[-1] = std::make_shared<Piece>();
        for (std::size_t i = 0; i < projected.size(); ++i) {
            auto& p = projected[i];
            std::size_t n = 0, j = 0;
            for (auto& stroke : p.lines.strokes) {
                auto piece = std::make_shared<Piece>();
                auto& entry = piece->entry;
                entry.plane = i;
                entry.bounds = p.line_bounds.at(j++);
                entry.stroke = std::move(stroke);
                for (auto& span : entry.stroke.spans) {
                    entry.models.emplace(span.model_index, p.model_bounds.at(span.model_index));
                    if (!p.line_profiles.empty())
                        entry.profiles.push_back(p.line_profiles.at(n));
                    ++n;
                }
                pieces.emplace(entry.stroke.line_index, std::move(piece));
            }
        }
        // A shared vertex, width node or end profile ties two lines together.
        // Such lines are always moved into the same private edit.
        auto bind = [&](unsigned kind, int id, int lc) {
            if (id < 0)
                return;
            auto [it, fresh] = claim[kind].emplace(id, lc);
            if (!fresh && it->second != lc) {
                pieces.at(lc)->neighbors.push_back(it->second);
                pieces.at(it->second)->neighbors.push_back(lc);
            }
        };
        std::unordered_map<int, bool> forward;
        for (auto& r : graph.lines) {
            if (!pieces.contains(r.index))
                continue;
            bind(5, r.index, r.index);
            for (auto m : r.value.members) {
                bind(3, m.model, r.index);
                forward.emplace(m.model, m.selector != 0);
            }
        }
        for (auto& [id, piece] : pieces)
            for (auto& s : piece->entry.stroke.spans)
                piece->entry.forward.push_back(forward.at(s.model_index));
        for (auto& r : graph.models) {
            const auto& m = r.value;
            if (m.targets[0] >= 0 || m.targets[1] >= 0)
                throw std::invalid_argument("Linked drawing has external targets");
            auto c = claim[3].find(r.index);
            int line = c == claim[3].end() ? -1 : c->second;
            for (int s : m.subcurves)
                bind(2, s, line);
            for (int cp : m.crosspoints)
                bind(4, cp, line);
        }
        for (auto& r : graph.subcurves) {
            auto it = claim[2].find(r.index);
            int lc = it == claim[2].end() ? -1 : it->second;
            const auto& s = r.value;
            bind(0, s.vertex_a, lc);
            bind(0, s.vertex_b, lc);
            for (int w : s.scales)
                bind(1, w, lc);
        }
        if (!pieces.at(-1)->neighbors.empty())
            throw std::invalid_argument("Detached drawing dependencies");
        for (std::size_t i = 0; i < l.planes.size(); ++i) {
            if (l.planes[i].raster)
                continue;
            auto topo = vector_line_plane_topology(l.planes[i]);
            auto collect = [&](int slot, unsigned kind, const auto& list) {
                for (int v : list) {
                    auto it = claim[kind].find(v);
                    if (it == claim[kind].end())
                        throw std::invalid_argument("Unowned topology");
                    auto& item = *pieces.at(it->second);
                    if (item.entry.plane != i)
                        throw std::invalid_argument("Cross-plane topology");
                    item.owners[slot].push_back(v);
                }
            };
            collect(0, 0, topo.vertices);
            collect(1, 3, topo.models);
            collect(2, 5, topo.lines);
        }
        if (!retain_pools)
            return;
        Reader reader(l.specific);
        (void)reader.section();
        auto pools = reader.section();
        for (unsigned i = 0; i < 6; ++i) {
            auto pool = pools.section();
            while (pool.remaining()) {
                auto start = pool.offset();
                int id = pool.i32();
                (void)pool.section();
                auto it = claim[i].find(id);
                auto& bytes = pieces.at(it == claim[i].end() ? -1 : it->second)->bodies[i];
                bytes.insert(bytes.end(), l.specific.begin() + start, l.specific.begin() + pool.offset());
            }
        }
    }
};
void add_render(PlaneRender& out, const Entry& row, std::span<const std::size_t> selected = {}) {
    auto& stroke = out.lines.strokes.emplace_back();
    stroke.line_index = row.stroke.line_index;
    stroke.color = row.stroke.color;
    out.line_bounds.push_back(row.bounds);
    for (std::size_t j = 0; j < (selected.empty() ? row.stroke.spans.size() : selected.size()); ++j) {
        const auto i = selected.empty() ? j : selected[j];
        const auto& s = row.stroke.spans[i];
        stroke.spans.push_back(s);
        out.model_bounds.emplace(s.model_index, row.models.at(s.model_index));
        out.line_profiles.push_back(row.profiles.empty() ? VectorSpanProfiles{} : row.profiles[i]);
    }
    if (stroke.spans.empty()) {
        out.lines.strokes.pop_back();
        out.line_bounds.pop_back();
    }
}
bool drawing_plane(const Plane& p) {
    return !p.opaque && (p.family == 0x21210001 || p.family == 0x21220001);
}
}  // namespace
VectorBounds grid(Rect r, int extra) {
    return {checked((std::int64_t(r.x) - extra) * 16), checked((std::int64_t(r.y) - extra) * 16),
            checked((std::int64_t(r.x) + r.width + extra) * 16), checked((std::int64_t(r.y) + r.height + extra) * 16)};
}
Rect pixels(VectorBounds r, int width, int height) {
    auto l = std::clamp(int(std::floor(r.left / 16.)) - 1, 0, width),
         t = std::clamp(int(std::floor(r.top / 16.)) - 1, 0, height);
    auto right = std::clamp(int(std::ceil(r.right / 16.)) + 1, l, width),
         b = std::clamp(int(std::ceil(r.bottom / 16.)) + 1, t, height);
    return {l, t, right - l, b - t};
}
bool intersects(VectorBounds a, VectorBounds b) {
    return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}
struct Index::Data {
    struct Item {
        std::shared_ptr<const Piece> piece;
        std::shared_ptr<const Tree> tree;
        std::size_t position{};
    };
    std::map<int, Item> rows;
    std::array<int, 6> high{};
    std::shared_ptr<const Tree> root;
    std::vector<std::vector<int>> order;
    std::map<int, int> parents;
    Lines inserted;
    std::size_t spans{};
    void refresh() {
        std::vector<Tree::Leaf> leaves;
        for (const auto& plane : order)
            for (std::size_t i = 0; i < plane.size(); ++i)
                rows.at(plane[i]).position = i;
        spans = 0;
        for (auto& [id, row] : rows) {
            if (id < 0)
                continue;
            const auto& entry = row.piece->entry;
            spans += entry.stroke.spans.size();
            if (!row.tree) {
                std::vector<Tree::Leaf> parts;
                parts.reserve(entry.stroke.spans.size());
                for (std::size_t i = 0; i < entry.stroke.spans.size(); ++i) {
                    auto b = entry.stroke.spans[i].bounds;
                    if (!entry.profiles.empty() && (entry.profiles[i].start || entry.profiles[i].end))
                        unite(b, entry.models.at(entry.stroke.spans[i].model_index));
                    parts.push_back({b, {id, i}});
                }
                row.tree = std::make_shared<Tree>(parts);
            }
            if (!row.tree->nodes.empty())
                leaves.push_back({row.tree->nodes[0].bounds, {id, 0}});
        }
        root = std::make_shared<Tree>(leaves);
    }
    void insert(Catalog& catalog) {
        inserted.clear();
        for (auto& [id, p] : catalog.pieces) {
            if (id < 0 && rows.contains(id)) {
                for (auto& b : p->bodies)
                    if (!b.empty())
                        throw std::invalid_argument("New drawing left orphan records");
                continue;
            }
            if (id >= 0)
                inserted.insert(id);
            if (!rows.emplace(id, Item{std::move(p), {}}).second)
                throw std::invalid_argument("Drawing edit reused an unrelated line");
        }
        refresh();
    }
    std::vector<int> ordered(std::size_t plane, const Lines& lines) const {
        std::vector<int> out;
        for (auto id : lines)
            if (rows.at(id).piece->entry.plane == plane)
                out.push_back(id);
        std::ranges::sort(out, [&](int a, int b) { return rows.at(a).position < rows.at(b).position; });
        return out;
    }
    void write_pools(Layer& l, const Lines* selected) const {
        Reader input(l.specific);
        auto old_header = input.section(), old_pools = input.section();
        Writer head, out;
        for (int n : high) {
            (void)old_header.i32();
            head.i32(n);
        }
        head.raw(old_header.take(old_header.remaining()));
        out.data.reserve(selected ? 0 : l.specific.size());
        out.section(head.data);
        std::array<std::size_t, 6> sizes{};
        auto each = [&](auto fn) {
            if (selected) {
                for (auto id : *selected)
                    fn(*rows.at(id).piece);
            } else
                for (auto& [id, row] : rows)
                    fn(*row.piece);
        };
        each([&](const Piece& item) {
            for (unsigned k = 0; k < 6; ++k)
                sizes[k] += item.bodies[k].size();
        });
        for (unsigned k = 0; k < 6; ++k)
            (void)old_pools.section();
        auto total = old_pools.remaining() + 24;
        for (auto n : sizes)
            total += n;
        if (total > capacity::section)
            throw std::length_error("Drawing edit exceeds DGA pool section");
        out.u32(std::uint32_t(total));
        for (unsigned k = 0; k < 6; ++k) {
            out.u32(std::uint32_t(sizes[k]));
            each([&](const Piece& item) { out.raw(item.bodies[k]); });
        }
        out.raw(old_pools.take(old_pools.remaining()));
        out.raw(input.take(input.remaining()));
        if (out.data.size() > capacity::section)
            throw std::length_error("Drawing edit exceeds DGA layer section");
        l.specific = std::move(out.data);
        for (unsigned i = 0; i < 6; ++i)
            l.runtime_vector_high_water[i] = high[i];
    }
    void write(Layer& l, const Lines* selected) const {
        write_pools(l, selected);
        for (std::size_t i = 0; i < l.planes.size(); ++i) {
            auto& plane = l.planes[i];
            if (!drawing_plane(plane))
                continue;
            // Private tools need only the selected topology. Preserve the
            // full owner's extension tails when publishing the final edit.
            OwnerLists lists = selected ? OwnerLists(std::vector<int>{}, std::vector<int>{}, std::vector<int>{})
                                        : OwnerLists(plane, nullptr);
            lists.vertices.clear();
            lists.models.clear();
            lists.lines.clear();
            std::vector<int> local;
            if (selected)
                local = ordered(i, *selected);
            for (int id : selected ? local : order.at(i)) {
                const auto& list = rows.at(id).piece->owners;
                lists.vertices.insert(lists.vertices.end(), list[0].begin(), list[0].end());
                lists.models.insert(lists.models.end(), list[1].begin(), list[1].end());
                lists.lines.insert(lists.lines.end(), list[2].begin(), list[2].end());
            }
            lists.publish(plane, nullptr);
        }
    }
};
Index::Index(std::shared_ptr<const Data> d) : data_(std::move(d)) {
}
LineEntries project_entries(const Layer& layer, const VectorLineArchive& graph) {
    if (!Index::supported(layer))
        throw std::invalid_argument("Reference layer is not an indexable drawing");
    Catalog catalog(layer, graph, false);
    LineEntries entries;
    for (auto& [id, piece] : catalog.pieces)
        if (id >= 0)
            entries.emplace(id, std::move(piece->entry));
    return entries;
}
Index::Index(const Layer& layer) {
    if (!supported(layer))
        throw std::invalid_argument("Reference layer is not an indexable drawing");
    auto next = std::make_shared<Data>();
    auto graph = decode_vector_line_archive(layer);
    next->high = graph.high_water;
    for (unsigned i = 0; i < 6; ++i)
        next->high[i] = std::max(next->high[i], layer.runtime_vector_high_water[i].value_or(-1));
    Catalog catalog(layer, graph);
    next->order.resize(layer.planes.size());
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        if (drawing_plane(layer.planes[i]))
            next->order[i] = vector_line_plane_references(layer.planes[i]);
    next->insert(catalog);
    data_ = std::move(next);
}
bool Index::supported(const Layer& l) {
    return !l.opaque && (l.family == 0x22100000 || l.family == 0x24400000) &&
           std::ranges::all_of(
               l.planes, [](auto& p) { return drawing_plane(p) || (p.family == 0x11240001 && p.raster && !p.opaque); });
}
const Entry& Index::at(int id) const {
    return data_->rows.at(id).piece->entry;
}
const std::map<int, int>& Index::parents() const {
    return data_->parents;
}
const Lines& Index::replacement() const {
    return data_->inserted;
}
std::size_t Index::span_count() const {
    return data_->spans;
}
std::vector<Hit> Index::query(VectorBounds b) const {
    std::vector<Hit> out;
    data_->root->query(b, [&](Hit h) { data_->rows.at(h.line).tree->query(b, [&](Hit h) { out.push_back(h); }); });
    std::ranges::sort(out);
    return out;
}
Lines Index::region(VectorBounds b) const {
    Lines out;
    data_->root->query(b, [&](Hit h) { data_->rows.at(h.line).tree->query(b, [&](Hit h) { out.insert(h.line); }); });
    return out;
}
bool Index::isolate(Layer& owner, std::size_t plane, bool keep) const {
    if (owner.planes.size() != data_->order.size() || plane >= owner.planes.size())
        return false;
    Lines selected;
    for (std::size_t i = 0; i < data_->order.size(); ++i)
        if ((i == plane) == keep)
            selected.insert(data_->order[i].begin(), data_->order[i].end());
    for (auto id : selected)
        for (auto other : data_->rows.at(id).piece->neighbors)
            if (!selected.contains(other))
                return false;
    // Whole-plane operations keep the original reference order and opaque
    // extensions. Only the excluded planes need new (empty) owner lists.
    data_->write_pools(owner, &selected);
    for (std::size_t i = 0; i < owner.planes.size(); ++i) {
        auto& p = owner.planes[i];
        if ((i == plane) == keep || !drawing_plane(p))
            continue;
        OwnerLists lists(p, nullptr);
        lists.vertices.clear();
        lists.models.clear();
        lists.lines.clear();
        lists.publish(p, nullptr);
    }
    return true;
}
Workspace Index::extract(const Document& doc, Lines selected, std::optional<std::size_t> layer) const {
    std::vector<int> todo(selected.begin(), selected.end());
    for (std::size_t i = 0; i < todo.size(); ++i)
        for (auto neighbor : data_->rows.at(todo[i]).piece->neighbors)
            if (selected.insert(neighbor).second)
                todo.push_back(neighbor);
    const auto& source = doc.data;
    DocumentData edit;
    edit.base = source.base;
    edit.dga = true;
    edit.current_layer = 0;
    const auto& original = source.layers.at(layer.value_or(source.current_layer));
    auto& owner = edit.layers.emplace_back();
    owner.family = original.family;
    owner.common = original.common;
    owner.current_plane = original.current_plane;
    owner.planes = original.planes;
    for (auto& p : owner.planes)
        p.ink.reset();
    // Only the section envelope is needed for the private graph.
    Writer header, body, envelope;
    for (int i = 0; i < 6; ++i) {
        header.i32(-1);
        body.u32(0);
    }
    envelope.section(header.data);
    envelope.section(body.data);
    owner.specific = std::move(envelope.data);
    data_->write(owner, &selected);
    auto target = std::make_unique<Document>(std::move(edit));
    target->region_selection = doc.region_selection;
    target->application_vector_selection_flags = doc.application_vector_selection_flags;
    target->vector_indication_active = doc.vector_indication_active;
    target->publish_attached_temporary_layers(doc.attached_temporary_layers());
    return {std::move(target), std::move(selected)};
}
PlaneRender Index::render(std::size_t plane, const Lines& lines) const {
    PlaneRender out;
    for (int id : data_->ordered(plane, lines))
        add_render(out, at(id));
    return out;
}
PlaneRender Index::render(std::size_t plane, VectorBounds bounds, const std::vector<int>& excluded,
                          const ReplaceLine& replace) const {
    PlaneRender out;
    // Query reports individual spans, including enlarged end-profile bounds.
    // Sort only visible lines by paint position, not the entire owner.
    std::map<int, std::vector<std::size_t>> parts;
    for (auto hit : query(bounds))
        if (at(hit.line).plane == plane)
            parts[hit.line].push_back(hit.span);
    for (auto id : excluded)
        parts.erase(id);
    Lines visible;
    for (const auto& [id, _] : parts)
        visible.insert(id);
    for (int id : data_->ordered(plane, visible)) {
        if (replace && replace(out, id))
            continue;
        add_render(out, at(id), parts.at(id));
    }
    return out;
}
namespace {
struct Relocation {
    std::array<std::unordered_set<int>, 6> captured;
    std::array<std::unordered_map<int, int>, 6> changes;
    std::array<int, 6>& high;
    explicit Relocation(std::array<int, 6>& marks) : high(marks) {}
    void reserve(const Piece& p) {
        for (int i = 0; i < 6; ++i) {
            Reader r(p.bodies[i]);
            while (r.remaining()) {
                captured[i].insert(r.i32());
                (void)r.section();
            }
        }
    }
    void prepare(unsigned k, auto& records) {
        for (auto& row : records)
            if (!captured[k].contains(row.index)) {
                if (high[k] == INT32_MAX)
                    throw std::length_error("No free drawing identity");
                changes[k].emplace(row.index, ++high[k]);
                row.index = high[k];
            }
    }
    void id(unsigned k, int& value) const {
        if (value < 0)
            return;
        if (auto it = changes[k].find(value); it != changes[k].end())
            value = it->second;
        else if (!captured[k].contains(value))
            throw std::invalid_argument("Dangling drawing identity");
    }
    void ids(unsigned k, auto& list) const {
        for (int& n : list)
            id(k, n);
    }
    void move(Layer& part, VectorLineArchive& g) {
        prepare(0, g.vertices);
        prepare(1, g.scales);
        prepare(2, g.subcurves);
        prepare(3, g.models);
        prepare(4, g.crosspoints);
        prepare(5, g.lines);
        for (auto& r : g.vertices)
            ids(2, r.value.subcurves);
        for (auto& r : g.subcurves) {
            auto& s = r.value;
            id(0, s.vertex_a);
            id(0, s.vertex_b);
            id(3, s.model);
            ids(1, s.scales);
        }
        for (auto& r : g.models) {
            auto& m = r.value;
            id(5, m.line);
            ids(2, m.subcurves);
            ids(4, m.crosspoints);
        }
        for (auto& r : g.lines)
            for (auto& q : r.value.members)
                id(3, q.model);
        g.high_water = high;
        part.specific = encode_vector_line_archive(g);
        for (auto& p : part.planes)
            if (drawing_plane(p)) {
                OwnerLists lists(p, nullptr);
                ids(0, lists.vertices);
                ids(3, lists.models);
                ids(5, lists.lines);
                lists.publish(p, nullptr);
            }
    }
};
}  // namespace
std::shared_ptr<const Index> Index::publish(DocumentData& d, const Workspace& patch, Layer* relocated,
                                            CurveUpdate* edit) const {
    return publish(d.layers.at(d.current_layer), patch, relocated, edit);
}
std::shared_ptr<const Index> Index::publish(Layer& full, const Workspace& patch, Layer* relocated,
                                            CurveUpdate* edit) const {
    auto revised = stage(patch, patch.doc->data.layers.at(0), relocated, edit);
    revised->data_->write(full, nullptr);
    return revised;
}
std::shared_ptr<const Index> Index::stage(const Workspace& patch, const Layer& replacement, Layer* relocated,
                                          CurveUpdate* edit) const {
    auto part = replacement;
    auto next = std::make_shared<Data>(*data_);
    Relocation relocation(next->high);
    for (int v : patch.captured) {
        relocation.reserve(*next->rows.at(v).piece);
        next->rows.erase(v);
    }
    VectorLineArchive decoded;
    if (!edit)
        decoded = decode_vector_line_archive(part);
    auto& graph = edit ? edit->graph : decoded;
    relocation.move(part, graph);
    if (edit) {
        std::map<int, std::pair<int, double>> samples;
        for (const auto& [vertex, param] : edit->samples) {
            auto key = vertex;
            relocation.id(0, key);
            samples.emplace(key, param);
        }
        edit->samples.swap(samples);
        std::set<int> updated;
        for (auto curve : edit->changed) {
            relocation.id(2, curve);
            updated.insert(curve);
        }
        edit->changed.swap(updated);
    }
    next->parents.clear();
    for (auto [id, source] : patch.sources) {
        int key = id;
        relocation.id(5, key);
        next->parents.emplace(key, source);
    }
    Catalog cat(part, graph);
    for (std::size_t i = 0; i < part.planes.size(); ++i) {
        if (!drawing_plane(part.planes[i]))
            continue;
        auto& order = next->order.at(i);
        auto incoming = vector_line_plane_references(part.planes[i]);
        std::vector<int> merged;
        merged.reserve(order.size() + incoming.size());
        // Keep untouched objects in their original slots. A point clear
        // appends its retained copies after the original tail. An eraser
        // split instead keeps the fragments at the parent's paint depth.
        // Reused pool IDs cannot distinguish these two cases.
        std::map<int, std::vector<int>> replacements;
        std::vector<int> tail;
        for (int id : incoming) {
            auto parent = next->parents.find(id);
            if (parent != next->parents.end()) {
                if (patch.append_fragments)
                    tail.push_back(id);
                else
                    replacements[parent->second].push_back(id);
            } else if (patch.captured.contains(id))
                replacements[id].push_back(id);
            else
                tail.push_back(id);
        }
        for (int id : order) {
            if (!patch.captured.contains(id))
                merged.push_back(id);
            else if (auto k = replacements.find(id); k != replacements.end())
                merged.insert(merged.end(), k->second.begin(), k->second.end());
        }
        merged.insert(merged.end(), tail.begin(), tail.end());
        order.swap(merged);
    }
    next->insert(cat);
    if (relocated)
        *relocated = std::move(part);
    return std::shared_ptr<const Index>(new Index(std::move(next)));
}
std::shared_ptr<const Index> Index::append(const Layer& owner, const Layer& added) const {
    Layer part = added;
    auto next = std::make_shared<Data>(*data_);
    auto graph = decode_vector_line_archive(part);
    Relocation move(next->high);
    move.move(part, graph);
    Catalog cat(part, graph);
    const auto plane = std::size_t(owner.current_plane);
    auto& order = next->order.at(plane);
    for (int id : vector_line_plane_references(part.planes.at(0))) {
        cat.pieces.at(id)->entry.plane = plane;
        order.push_back(id);
    }
    if (order != vector_line_plane_references(owner.planes.at(plane)))
        throw std::logic_error("Drawing append identity changed");
    next->insert(cat);
    return std::shared_ptr<const Index>(new Index(std::move(next)));
}
std::vector<brush::NativeStroke> Index::nearest(const Document& doc, VectorPoint p, std::size_t plane) const {
    auto bound = [](double v) { return int(std::clamp(v, double(INT32_MIN), double(INT32_MAX))); };
    double range = 16.;
    if (data_->order.at(plane).empty())
        return {};
    for (;;) {
        auto ids = region({bound(std::floor(p.x - range)), bound(std::floor(p.y - range)),
                           bound(std::ceil(p.x + range) + 1), bound(std::ceil(p.y + range) + 1)});
        std::erase_if(ids, [&](int id) { return at(id).plane != plane; });
        if (!ids.empty()) {
            auto set = extract(doc, std::move(ids));
            auto rows = brush::drawing_strokes(set.doc->data.layers.front(), plane);
            auto hit = brush::nearest_span(rows, p);
            if (hit) {
                auto point = brush::point_on_span(rows[hit->stroke].spans[hit->span], hit->parameter);
                const auto distance = std::hypot(point.x - p.x, point.y - p.y);
                if (distance <= range)
                    return rows;
                range = std::max(distance, range);
            }
        }
        if (range >= double(UINT32_MAX))
            return {};
        range *= 2;
    }
}
}  // namespace retas::drawing_edit
