#include "retas/capacity.hpp"
#include "vector_gray_line_direct.hpp"
#include "vector_graph_edit.hpp"
#include "../vector_edit_profile.hpp"

namespace retas::vector_gray_detail {
namespace {
using namespace vector_graph_detail;
bool marked(Editor& e, int id) {
    for (auto member : e.line(id).members) {
        e.budget.charge();
        if (e.model(member.model).flags & 0x10000u)
            return true;
    }
    return false;
}
void endpoint(Editor& e, VectorLineMember member, bool at_start, bool cache_at_start, std::uint32_t width) {
    // partition_endpoint owns the live CP cursor. Drop our cached allocator
    // before and after it, including exceptional exits.
    e.slots[4].reset();
    try {
        vector_edit_detail::partition_endpoint(e.a, e.layer, member.model, at_start, cache_at_start, width, e.wire,
                                               e.nodes, e.refs, e.storage, e.budget.work, e.budget.stop, &e);
    } catch (...) {
        e.slots[4].reset();
        throw;
    }
    e.slots[4].reset();
}
void partition(Editor& e, int id, VectorBounds& context) {
    const auto& source = e.line(id);
    charge(e.storage, 8 * source.members.size() + sizeof(VectorLine), retas::capacity::bytes,
           "GrayLine partition storage limit");
    e.budget.charge(32 * source.members.size() + 32);
    const auto old = source;
    unite(context, old.archived_bounds);
    // 5D7160 always creates its first clone, even when all members share one
    // class. Every clone is inserted immediately before the retiring source.
    int clone = e.new_line(old, id);
    std::optional<bool> selected;
    std::optional<VectorLineMember> previous;
    for (auto member : old.members) {
        e.budget.charge();
        const bool now = (e.model(member.model).flags & 0x10000u) != 0;
        const bool transition = selected && *selected != now;
        if (transition) {
            // Incoming selector chooses the previous endpoint; the previous
            // selector independently selects the SC whose cache is updated.
            endpoint(e, *previous, member.selector == 0, previous->selector == 0, old.half_width_bits);
            e.cache(clone, false);
            unite(context, e.line(clone).archived_bounds);
            clone = e.new_line(old, id);
        }
        e.reference();
        e.line(clone).members.push_back(member);
        e.model(member.model).line = clone;
        if (transition)
            endpoint(e, member, member.selector != 0, member.selector != 0, old.half_width_bits);
        selected = now;
        previous = member;
    }
    e.cache(clone, false);
    unite(context, e.line(clone).archived_bounds);
    // Members have moved, so retiring LC alone must not destroy MC/SC/CP.
    if (e.refs < old.members.size() + 1)
        throw std::invalid_argument("GrayLine source reference ledger underflow");
    e.refs -= old.members.size() + 1;
    if (e.wire < 44 + 8 * old.members.size() + record(e.a.lines, id).suffix.size())
        throw std::invalid_argument("GrayLine source wire ledger underflow");
    e.wire -= 44 + 8 * old.members.size() + record(e.a.lines, id).suffix.size();
    Editor::remove(e.owner.lines, id);
    e.erase(e.a.lines, 5, id);
}
}  // namespace
GrayDirectResult gray_direct(vector_graph_detail::Editor& e, std::uint64_t color, bool skip, bool force) {
    GrayDirectResult result;
    if (e.owner.border_owner || e.layer.current_plane < 0 ||
        std::size_t(e.layer.current_plane) >= e.layer.planes.size())
        throw std::invalid_argument("GrayLine requires an active Line plane owner");
    e.budget.charge(32 * e.owner.lines.size() + 1);
    charge(e.storage, 4 * e.owner.lines.size(), retas::capacity::bytes, "GrayLine owner snapshot storage limit");
    if (!skip) {
        const auto original = e.owner.lines;
        for (int id : original) {
            e.budget.charge();
            if (marked(e, id))
                partition(e, id, result.context);
        }
    }
    for (int id : e.owner.lines) {
        e.budget.charge();
        if (!force && !marked(e, id))
            continue;
        auto& line = e.line(id);
        line.color = color;
        unite(result.changed, line.archived_bounds);
        result.performed = true;
    }
    if (skip)
        unite(result.context, result.changed);
    e.budget.charge();
    e.owner.publish(e.layer.planes.at(std::size_t(e.layer.current_plane)), e.paint);
    return result;
}
}  // namespace retas::vector_gray_detail
