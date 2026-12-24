#include "join_planes.hpp"
#include "../../document/layer_groups.hpp"
#include "../../tools/vector/drawing_correction.hpp"
#include "../../tools/vector/stylos_filter_range.hpp"
#include "../../vector/edit/vector_joint_line.hpp"
#include "../../vector/edit/vector_joint_plan.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using namespace vector_joint_detail;
using vector_probe_detail::Scope;

int coordinate(std::int64_t x) {
    if (x < INT32_MIN || x > INT32_MAX)
        throw std::invalid_argument("brush.target");
    return int(x);
}
Scope translated(Scope scope, VectorFaceVertex delta) {
    auto shift = [](int& x, int offset) { x = coordinate(std::int64_t(x) - offset); };
    shift(scope.bounds.left, delta.x);
    shift(scope.bounds.right, delta.x);
    shift(scope.bounds.top, delta.y);
    shift(scope.bounds.bottom, delta.y);
    if (scope.mask) {
        shift(scope.offset[0], delta.x);
        shift(scope.offset[1], delta.y);
    }
    return scope;
}
bool eligible(const Layer& layer) {
    return layer.common.flags[1] && layer.common.opacity && layer.appearance.visible() &&
           drawing_edit::Index::supported(layer);
}
bool selected(const StrokeOptions& options, std::size_t layer, std::size_t plane) {
    if (!options.targets)
        return false;
    auto it = options.targets->find(layer);
    return it != options.targets->end() && std::ranges::find(it->second, plane) != it->second.end();
}
// Some drawing and correction layers also own a 1-bit paint plane. The
// vector editor consumes a dense native graph. Keep the matte out of that
// graph, then put it back at the identical index before publishing.
struct Region {
    JoinedLayer result;
    drawing_edit::Lines writable;
    std::vector<std::size_t> slots;
    Rect area{};
    bool shared{};
    void project(const Document& doc, const JoinLayer& plan, bool keep_material) {
        auto& part = result.patch.doc->data.layers.front();
        const auto& layer = doc.data.layers.at(result.layer);
        std::vector<Plane> vectors;
        vectors.reserve(slots.size());
        for (auto slot : slots) {
            auto& plane = vectors.emplace_back(std::move(part.planes.at(slot)));
            plane.common.flags[2] = plan.write.contains(vectors.size() - 1);
            if (keep_material)
                plane.ink = layer.planes.at(slot).ink;
        }
        part.planes = std::move(vectors);
        part.appearance = layer.appearance;
        part.current_plane = plan.write.empty() ? int(*plan.read.begin()) : int(*plan.write.begin());
    }
    void restore(const Document& doc) {
        auto& part = result.patch.doc->data.layers.front();
        const auto& layer = doc.data.layers.at(result.layer);
        auto planes = std::move(part.planes);
        part.planes.resize(layer.planes.size());
        std::size_t j = 0;
        for (std::size_t p = 0; p < layer.planes.size(); ++p) {
            auto& out = part.planes[p];
            if (j < slots.size() && p == slots[j]) {
                out = std::move(planes.at(j++));
                out.common.flags[2] = layer.planes[p].common.flags[2];
            } else
                out = layer.planes[p];
            out.ink.reset();
        }
        part.current_plane = layer.current_plane;
    }
};
bool postprocess(Document& doc, const StrokeOptions& edit, const Region& region, const BinaryMask* mask,
                 VectorFaceVertex offset) {
    const auto& cfg = edit.process.parameters;
    if (!cfg.convert_curves && !cfg.delete_short)
        return false;
    if (!mask || (!offset.x && !offset.y))
        return drawing_edit::correct_curves(doc, edit, region.area, mask);
    const auto carrier = vector_temporary_detail::common(doc, doc.data.layers.front().common);
    BinaryMask shifted(carrier.width, carrier.height);
    const auto area = region.area;
    const auto right = std::min<std::int64_t>(carrier.width, std::int64_t(area.x) + area.width);
    const auto bottom = std::min<std::int64_t>(carrier.height, std::int64_t(area.y) + area.height);
    for (int y = std::max(0, area.y); y < bottom; ++y) {
        if (edit.cancellation.stop_requested())
            return false;
        for (int x = std::max(0, area.x); x < right; ++x)
            if (mask->test(x + offset.x / 16, y + offset.y / 16))
                shifted.set(x, y);
    }
    return drawing_edit::correct_curves(doc, edit, region.area, &shifted);
}
}  // namespace

std::vector<JoinedLayer> join_planes(const Document& doc, const StrokeOptions& edit, Rect area, const BinaryMask* mask,
                                     JoinIndices& indices, JoinPreview* preview) {
    const auto& data = doc.data;
    const auto current = std::size_t(data.current_layer);
    const auto& active = data.layers.at(current);
    const auto& settings = edit.joint;
    const auto platform = edit.pen.input_platform;
    const auto stop = edit.cancellation;
    const double gap =
        edit.physical_width
            ? vector_temporary_detail::raw_millimeters(settings.gap_mm, active.common.resolution, platform)
            : settings.gap_px;
    if (!data.dga || !eligible(active) || !(gap >= 0 && gap <= 4096))
        throw std::invalid_argument("brush.target");
    const auto carrier = vector_temporary_detail::common(doc, active.common);
    stylos_filter_detail::Range range;
    if (!range.prepare(doc, carrier, area, mask, {}, stop))
        return {};
    const auto scope = range.bind(active.common, carrier, stylos_filter_detail::Tool::Join, stop);
    vector_probe_detail::Budget budget{range.work, stop};
    std::optional<folders::Tree> groups;
    if (settings.scope == JoinScope::Group && active.appearance.group)
        groups.emplace(data);
    std::vector<JoinLayer> plans;
    std::vector<Region> regions;
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        budget.charge();
        const auto& layer = data.layers[i];
        if (!eligible(layer) || layer.common.resolution != active.common.resolution)
            continue;
        const bool local = i == current;
        if (!local && (settings.scope == JoinScope::Layer || settings.scope == JoinScope::Current))
            continue;
        if (settings.scope == JoinScope::Group && !local &&
            !(groups ? groups->contains(active.appearance.group, layer.appearance.group) : !layer.appearance.group))
            continue;
        Region region;
        JoinLayer plan;
        for (std::size_t p = 0; p < layer.planes.size(); ++p) {
            const auto& plane = layer.planes[p];
            if (plane.raster)
                continue;
            const auto slot = region.slots.size();
            region.slots.push_back(p);
            if (!plane.common.flags[1] || !plane.common.opacity)
                continue;
            const bool self = local && p == std::size_t(active.current_plane);
            const bool checked = self || selected(edit, i, p);
            if (settings.scope == JoinScope::Current && !self)
                continue;
            if (settings.scope == JoinScope::Selected && !checked)
                continue;
            if (settings.scope != JoinScope::References || layer.appearance.reference)
                plan.read.insert(slot);
            if (checked && !layer.common.flags[0] && !layer.appearance.group_locked && !layer.appearance.lock_alpha &&
                !plane.common.flags[0] && plane.common.opacity_mode != 4)
                plan.write.insert(slot);
        }
        if (plan.read.empty() && plan.write.empty())
            continue;
        const auto dx = std::int64_t(layer.common.x) - active.common.x;
        const auto dy = std::int64_t(layer.common.y) - active.common.y;
        region.area = {coordinate(area.x - dx), coordinate(area.y - dy), area.width, area.height};
        plan.offset = {coordinate(dx * 16), coordinate(dy * 16)};
        plan.scope = translated(scope, plan.offset);
        auto& index = indices[i];
        if (!index)
            index = std::make_shared<const drawing_edit::Index>(layer);
        // Both paired tips and any T contact must be inside the actual sweep.
        // The pairing gap is not a radius for fetching unrelated artwork.
        auto lines = index->region(drawing_edit::grid(region.area, 1));
        std::set<std::size_t> present;
        std::erase_if(lines, [&](int id) {
            const auto p = index->at(id).plane;
            const auto slot = std::size_t(std::ranges::lower_bound(region.slots, p) - region.slots.begin());
            present.insert(slot);
            if (plan.write.contains(slot))
                region.writable.insert(id);
            return !plan.write.contains(slot) && !plan.read.contains(slot);
        });
        if (lines.empty())
            continue;
        std::erase_if(plan.read, [&](auto p) { return !present.contains(p); });
        std::erase_if(plan.write, [&](auto p) { return !present.contains(p); });
        region.shared = region.writable.size() != lines.size();
        region.result = {i, index, index->extract(doc, std::move(lines), i)};
        region.project(doc, plan, !settings.allow_different);
        plan.owner = &region.result.patch.doc->data.layers.front();
        plans.push_back(std::move(plan));
        regions.push_back(std::move(region));
    }
    // Freeze every contact first. Even a checked correction layer may be
    // below its peer and have the same native line and vertex numbers.
    std::vector<JoinedLayer> changes;
    if (std::ranges::none_of(regions, [](const Region& r) { return !r.writable.empty(); }))
        return {};
    const bool local = plans.size() == 1 && plans.front().write.size() == 1 &&
                       plans.front().read == plans.front().write && !plans.front().owner->appearance.mask;
    if (!local)
        plan_joins(plans, int(std::trunc(gap * 16)), settings, platform, budget);
    for (std::size_t i = 0; i < regions.size(); ++i) {
        auto& region = regions[i];
        if (region.writable.empty())
            continue;
        auto& plan = plans[i];
        auto& result = region.result;
        // Do not give the graph publisher ownership of any reference lines.
        if (region.shared) {
            result.patch = result.index->extract(doc, std::move(region.writable), result.layer);
            region.project(doc, plan, false);
        }
        auto& candidate = *result.patch.doc;
        plan.owner = &candidate.data.layers.front();
        ToolHistory history;
        history.plan = local ? nullptr : &plan;
        history.preview = preview;
        history.input_platform = platform;
        const auto change =
            vector_joint_detail::apply(candidate.data, settings, edit.physical_width, region.area, nullptr, {}, stop,
                                       LineEditCaller::Tool, {}, &plan.scope, 0, nullptr, 0, &history);
        if (!change.handled || change.cancelled || !change.error.empty())
            throw std::runtime_error(change.error.empty() ? "brush.target" : change.error);
        if (preview)
            continue;
        const bool extra = postprocess(candidate, edit, region, mask, plan.offset);
        if (!extra && !change.storage_changed)
            continue;
        region.restore(doc);
        changes.push_back(std::move(result));
    }
    budget.charge();
    return changes;
}
}  // namespace retas::studio
