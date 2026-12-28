#include "clipboard_stack.hpp"
#include "../layer_groups.hpp"
#include "../layer_plane_internal.hpp"
#include "../mask_relocation.hpp"
#include "../../tools/vector/stylos_append.hpp"
#include "retas/brush/engine.hpp"
#include <algorithm>
#include <climits>
#include <iterator>
#include <numeric>

namespace retas::selection_copy_detail {
namespace {
using Id = std::uint64_t;
bool drawing(const Layer& layer) {
    return layer.family == 0x22100000 || layer.family == 0x24400000;
}
bool typed(const Layer& layer) {
    if (layer.opaque || !layer.common.runtime_operable || layer.planes.empty() || layer.common.flags[3])
        return false;
    if (drawing(layer))
        return std::ranges::all_of(layer.planes, [](const Plane& p) {
            return !p.opaque && !p.raster && !p.common.flags[3] && p.common.runtime_operable &&
                   (p.family == 0x21210001 || p.family == 0x21220001);
        });
    if (layer.family != 0x10000100 && layer.family != 0x12000200 && layer.family != 0x14002000)
        return false;
    return std::ranges::all_of(layer.planes, [](const Plane& p) { return !p.opaque && p.raster && p.raster->can_edit(); });
}

void folders_for(const DocumentData& data, const Checks& marked, const std::vector<std::size_t>& order,
                 LayerStack& result) {
    result.parents.resize(order.size());
    if (marked.empty())
        return;
    folders::Tree tree(data);
    Checks included;
    auto visit = [&](auto&& self, Id parent, bool take) -> void {
        for (auto entry : tree.at(parent).children) {
            if (!entry.folder)
                continue;
            const bool selected = take || marked.contains(entry.folder);
            if (selected) {
                auto& copy = result.groups.emplace_back(tree.at(entry.folder).value);
                copy.parent = take ? parent : 0;
                copy.gap = std::size_t(std::ranges::lower_bound(order, copy.gap) - order.begin());
                included.insert(entry.folder);
            }
            self(self, entry.folder, selected);
        }
    };
    visit(visit, 0, false);
    for (std::size_t i = 0; i < order.size(); ++i) {
        const Id id = data.layers.at(order[i]).appearance.group;
        if (included.contains(id))
            result.parents[i] = id;
    }
}
void bind_ink(Layer& layer, Plane& p, const ink_detail::PoolOffsets& offset = {}) {
    if (!p.ink)
        return;
    auto ink = std::make_shared<brush::InkLayer>(*p.ink);
    ink->owner = layer.common.runtime_identity;
    ink->plane = p.common.runtime_identity;
    if (ink->vector && offset != ink_detail::PoolOffsets{}) {
        auto shift = [&](int& id, int pool) {
            if (id < 0)
                return;
            if (offset[pool] + id > INT32_MAX)
                throw std::length_error("layers.invalid_appearance");
            id = int(offset[pool] + id);
        };
        for (int& line : ink->textured_lines)
            shift(line, 5);
        for (auto& s : ink->strokes) {
            if (!s || !s->path)
                throw std::invalid_argument("layers.copy_restricted");
            auto path = std::make_shared<brush::VectorStroke>(*s->path);
            shift(path->geometry.line, 5);
            for (auto& span : path->geometry.spans) {
                shift(span.model, 3);
                shift(span.subcurve, 2);
                shift(span.vertex_a, 0);
                shift(span.vertex_b, 0);
                for (auto& w : span.width)
                    shift(w.id, 1);
            }
            auto copy = std::make_shared<brush::Stroke>(*s);
            copy->path = std::move(path);
            s = std::move(copy);
        }
    }
    p.ink = std::move(ink);
}
bool sibling(const DocumentData& d, const LayerStack& stack) {
    if (!stack.plane || !stack.groups.empty() || !d.active_plane())
        return false;
    const auto& dest = d.layers.at(d.current_layer);
    return dest.family == stack.layers->front().family && !dest.opaque && dest.common.runtime_operable &&
           dest.common.flags[1] && !dest.common.flags[0] && dest.appearance.visible() &&
           !dest.appearance.lock_alpha && !dest.appearance.group_locked;
}
bool same_space(const CommonElement& a, const CommonElement& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height && a.resolution == b.resolution;
}
void insert_plane(Layer& dest, const Layer& source) {
    const auto& plane = source.planes.front();
    if (dest.planes.size() >= std::size_t(INT_MAX))
        throw std::length_error("layers.invalid_appearance");
    // With an empty receiving graph the plane's native IDs are still free.
    // This is the usual case for pasting main lines into a fresh drawing.
    auto empty = [&] {
        Reader archive(dest.specific);
        auto header = archive.section(), pools = archive.section();
        for (int i = 0; i < 6; ++i)
            if (header.i32() != -1 || pools.section().remaining())
                return false;
        return !header.remaining() && !pools.remaining() && !archive.remaining();
    };
    ink_detail::PoolOffsets offset{};
    if (empty()) {
        dest.specific = source.specific;
        dest.runtime_vector_high_water = {};
        dest.planes.push_back(plane);
    } else {
        // Only shift the incoming graph. Decoding every pre-existing
        // stroke on each paste would make repeated inserts quadratic.
        auto previous = dest.current_plane;
        dest.planes.push_back(make_plane(dest, plane.family, plane.common.name, plane.common.color));
        dest.current_plane = int(dest.planes.size() - 1);
        if (ink_detail::append_plane_graph(dest, source, offset)) {
            auto ids = std::move(dest.planes.back().specific);
            dest.planes.back() = plane;
            dest.planes.back().specific = std::move(ids);
        } else {
            dest.planes.pop_back();
            dest.current_plane = previous;
            if (plane.ink)
                throw std::invalid_argument("layers.copy_restricted");
            stack_detail::append_vector_layer(dest, source);
        }
    }
    dest.planes.back().common.runtime_identity = next_element_identity();
    dest.current_plane = int(dest.planes.size() - 1);
    for (auto& p : dest.planes)
        p.common.flags[2] = &p == &dest.planes.back();
    bind_ink(dest, dest.planes.back(), offset);
}
}  // namespace

AppendedStack::AppendedStack(const DocumentData& before) : groups(before.groups.size()), current(before.current_layer) {
    checked.reserve(before.layers.size());
    for (auto& layer : before.layers)
        checked.push_back(layer.common.flags[2]);
}
void AppendedStack::exchange(DocumentData& data, DocumentData& detached) const {
    const auto first = checked.size();
    const bool undo = detached.layers.empty();
    if (undo ? (data.layers.size() <= first || data.groups.size() < groups)
             : (data.layers.size() != first || data.groups.size() != groups))
        throw std::logic_error("Pasted stack lost its insertion point");
    auto& from = undo ? data : detached;
    auto& to = undo ? detached : data;
    const auto a = undo ? first : 0;
    const auto b = undo ? groups : 0;
    to.layers.reserve(to.layers.size() + from.layers.size() - a);
    to.groups.reserve(to.groups.size() + from.groups.size() - b);
    auto transfer = [](auto& source, auto& target, std::size_t start) {
        auto it = source.begin() + start;
        target.insert(target.end(), std::make_move_iterator(it), std::make_move_iterator(source.end()));
        source.erase(it, source.end());
    };
    transfer(from.layers, to.layers, a);
    transfer(from.groups, to.groups, b);
    data.current_layer = undo ? current : int(data.layers.size() - 1);
    for (std::size_t i = 0; i < data.layers.size(); ++i)
        data.layers[i].common.flags[2] = undo ? checked[i] : int(i) == data.current_layer;
}

std::shared_ptr<const SelectionCopyPacket> copy_stack(const DocumentData& data, const PlaneTargets& selected,
                                                      const Checks& layers, const Checks& groups) {
    if (data.unrestored_external_content)
        return {};
    auto targets = selected;
    // Explicit full-folder copies include the hidden children and their
    // original visibility. A masked copy still uses the visible selection.
    if (!groups.empty()) {
        folders::Tree tree(data);
        for (std::size_t i = 0; i < data.layers.size(); ++i) {
            const auto& layer = data.layers[i];
            auto parent = layer.appearance.group;
            while (parent && !groups.contains(parent))
                parent = tree.at(parent).value.parent;
            if (!parent)
                continue;
            auto& planes = targets[i];
            planes.resize(layer.planes.size());
            std::iota(planes.begin(), planes.end(), 0);
        }
    }
    if (targets.empty())
        return {};
    bool any_vector = false;
    for (auto& [i, planes] : targets) {
        const auto& owner = data.layers.at(i);
        if (!typed(owner) || owner.common.resolution != data.base.dpi || planes.empty() ||
            (!drawing(owner) && planes.size() != owner.planes.size()))
            return {};
        any_vector |= drawing(owner);
    }
    if (!any_vector && groups.empty())
        return {};
    auto packet = std::make_shared<SelectionCopyPacket>();
    auto stack = std::make_shared<LayerStack>();
    auto copies = std::make_shared<std::vector<Layer>>();
    auto sources = std::make_shared<std::vector<FloatingSourceIdentity>>();
    std::vector<std::size_t> order;
    copies->reserve(targets.size());
    for (auto& [i, planes] : targets) {
        const auto& owner = data.layers.at(i);
        order.push_back(i);
        auto& source = sources->emplace_back();
        source.owner = owner.common.runtime_identity;
        for (auto p : planes)
            source.planes.push_back(owner.planes.at(p).common.runtime_identity);
        auto& copy = copies->emplace_back(owner);
        if (planes.size() != owner.planes.size())
            stack_detail::retain_drawing_planes(copy, planes);
        copy.common.flags[2] = copies->size() == 1;
        auto active = std::ranges::find(planes, std::size_t(owner.current_plane));
        copy.current_plane = active == planes.end() ? 0 : int(active - planes.begin());
        for (auto& p : copy.planes)
            p.common.flags[2] = &p == &copy.planes.at(copy.current_plane);
    }
    folders_for(data, groups, order, *stack);
    stack->plane = copies->size() == 1 && drawing(copies->front()) && copies->front().planes.size() == 1 &&
                   !layers.contains(sources->front().owner) && stack->groups.empty();
    packet->capture_frame = packet->tight_bounds = {0, 0, data.base.width(), data.base.height()};
    packet->source_is_current_document = true;
    packet->sources = std::move(sources);
    packet->layers = std::move(copies);
    stack->layers = packet->layers;
    stack->frame = packet->capture_frame;
    stack->whole = true;
    packet->stack = std::move(stack);
    return packet;
}

std::shared_ptr<const SelectionCopyPacket> bind_selection(const DocumentData& data, const Checks& groups,
                                                          std::shared_ptr<const SelectionCopyPacket> source) {
    if (!source || !source->layers || !source->sources || source->sources->size() != source->layers->size())
        return source;
    const bool plane = groups.empty() && data.dga && source->layers->size() == 1 && drawing(source->layers->front()) &&
                       source->layers->front().planes.size() == 1 && !source->layers->front().planes.front().ink;
    if (groups.empty() && !plane)
        return source;
    std::map<Id, std::size_t> by_id;
    for (std::size_t i = 0; i < data.layers.size(); ++i)
        by_id.emplace(data.layers[i].common.runtime_identity, i);
    std::vector<std::size_t> order;
    for (auto& owner : *source->sources)
        order.push_back(by_id.at(owner.owner));
    auto stack = std::make_shared<LayerStack>();
    folders_for(data, groups, order, *stack);
    if (!plane && stack->groups.empty())
        return source;
    stack->plane = plane;
    auto result = std::make_shared<SelectionCopyPacket>(*source);
    stack->layers = result->layers;
    stack->frame = result->capture_frame;
    result->stack = std::move(stack);
    return result;
}

// A clipped drawing already owns a complete, independent graph. On a
// matching grid append its records directly, without validating and then
// materializing a temporary floating selection over the entire destination.
std::optional<Layer> paste_lines(const SelectionCopyPacket& packet, const DocumentData& d,
                                 const FloatingTarget* target) {
    if (!packet.stack || !packet.stack->plane || !packet.layers || packet.layers->size() != 1 ||
        packet.layers->front().planes.size() != 1 || packet.stack->layers != packet.layers ||
        packet.stack->frame != packet.capture_frame || !d.dga || d.unrestored_external_content ||
        !sibling(d, *packet.stack))
        return {};
    const auto& owner = d.layers.at(d.current_layer);
    const auto& source = packet.layers->front();
    const auto& plane = source.planes.front();
    const auto r = packet.capture_frame;
    if (!same_space(owner.common, source.common) || owner.common.resolution != d.base.dpi || r.x < 0 || r.y < 0 ||
        std::int64_t(r.x) + r.width > d.base.width() || std::int64_t(r.y) + r.height > d.base.height() ||
        !typed(owner) || plane.common.resolution != owner.common.resolution * 16 ||
        owner.planes.size() >= std::size_t(INT_MAX))
        return {};
    if (packet.stack->whole && !target) {
        Layer next = owner;
        insert_plane(next, source);
        return next;
    }
    if (plane.ink)
        return {};
    if (target) {
        if (target->layer != std::size_t(d.current_layer) || target->plane != std::size_t(owner.current_plane))
            return {};
        const auto& current = owner.planes.at(target->plane);
        if (current.ink || current.common.flags[0] || !current.common.flags[1] ||
            current.common.resolution != plane.common.resolution || current.common.opacity_mode == 4)
            return {};
    }
    Layer next = owner;
    if (!target) {
        auto fresh = make_plane(owner, plane.family, plane.common.name, plane.common.color);
        next.current_plane = int(next.planes.size());
        for (auto& p : next.planes)
            p.common.flags[2] = 0;
        fresh.common.flags[2] = 1;
        next.planes.push_back(std::move(fresh));
    }
    ink_detail::PoolOffsets offsets{};
    if (!ink_detail::append_plane_graph(next, source, offsets, true))
        return {};
    return next;
}

bool can_paste_stack(const SelectionCopyPacket& packet, const DocumentData& d) {
    if (!packet.stack || !packet.layers || packet.layers->empty() || packet.stack->layers != packet.layers ||
        packet.capture_frame != packet.stack->frame || packet.stack->parents.size() != packet.layers->size() ||
        d.unrestored_external_content || (packet.stack->plane && !packet.stack->whole))
        return false;
    const auto& source = packet.layers->front();
    if (sibling(d, *packet.stack)) {
        const auto& dest = d.layers[d.current_layer];
        return same_space(dest.common, source.common);
    }
    return true;
}

RegionSelection stack_selection(const SelectionCopyPacket& packet, const DocumentData& d, const RegionSelection& prior) {
    auto r = packet.capture_frame;
    if (r.x < 0 || r.y < 0 || std::int64_t(r.x) + r.width > d.base.width() ||
        std::int64_t(r.y) + r.height > d.base.height())
        r.x = r.y = 0;
    return rectangle_selection(r, {}, selection_carrier_size(prior, d.base.width(), d.base.height()));
}

void append_stack(DocumentData& d, const SelectionCopyPacket& packet) {
    auto& stack = *packet.stack;
    if (sibling(d, stack)) {
        insert_plane(d.layers.at(d.current_layer), packet.layers->front());
        return;
    }
    if (d.layers.size() > std::size_t(INT_MAX) || packet.layers->size() > std::size_t(INT_MAX) - d.layers.size() ||
        d.groups.size() > folders::max_groups || stack.groups.size() > folders::max_groups - d.groups.size())
        throw std::length_error("layers.invalid_appearance");
    std::vector<Layer> added;
    if (stack.whole && packet.layers->front().common.resolution == d.base.dpi)
        added = *packet.layers;
    else
        added = prepare_pasted_layers(d, *prepare_plain_paste(d, packet).floating);

    // Remap the complete subtree before touching the live owners. References
    // outside the copied set keep their captured mask, never an unrelated ID.
    std::map<Id, Id> group_ids, source_ids;
    folders::Tree tree(d);
    for (auto& folder : stack.groups)
        group_ids.emplace(folder.id, tree.add(folder.parent ? group_ids.at(folder.parent) : 0, folder.name));
    std::set<Id> used;
    for (auto& layer : d.layers)
        used.insert(layer.appearance.source_id);
    visit_mask_sources(d, [&](const MaskSource& source) {
        if (source.kind == MaskSource::Kind::Layer)
            used.insert(source.id);
    });
    Id next = 1;
    for (auto& layer : added)
        if (auto id = layer.appearance.source_id) {
            while (used.contains(next))
                ++next;
            source_ids.emplace(id, next++);
        }
    auto rebind = [&](auto& item) {
        auto& link = item.mask_source;
        if (!link || link->kind == MaskSource::Kind::Drawing)
            return;
        auto& ids = link->kind == MaskSource::Kind::Layer ? source_ids : group_ids;
        if (auto it = ids.find(link->id); it != ids.end())
            link->id = it->second;
        else
            link.reset();
    };
    const auto base = d.layers.size();
    for (auto folder : stack.groups) {
        folder.id = group_ids.at(folder.id);
        folder.parent = folder.parent ? group_ids.at(folder.parent) : 0;
        folder.gap += base;
        for (auto& effect : folder.effects.nodes)
            rebind(effect);
        d.groups.push_back(std::move(folder));
    }
    d.layers.reserve(base + added.size());
    for (std::size_t i = 0; i < added.size(); ++i) {
        auto& layer = added[i];
        layer.provider_object.reset();
        layer.common.runtime_identity = next_element_identity();
        for (auto& p : layer.planes) {
            p.common.runtime_identity = next_element_identity();
            bind_ink(layer, p);
        }
        auto& a = layer.appearance;
        a.group = stack.parents[i] ? group_ids.at(stack.parents[i]) : 0;
        a.group_blend = LayerAppearance::pass_through;
        a.group_opacity = 100;
        a.group_locked = false;
        a.group_visible = true;
        if (a.source_id)
            a.source_id = source_ids.at(a.source_id);
        rebind(a);
        for (auto& effect : a.effects.nodes)
            rebind(effect);
        d.layers.push_back(std::move(layer));
    }
    folders::rebuild_effects(d);
    d.current_layer = int(d.layers.size() - 1);
    for (auto& layer : d.layers)
        layer.common.flags[2] = &layer == &d.layers.back();
}
}  // namespace retas::selection_copy_detail
