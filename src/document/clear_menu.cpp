#include "retas/capacity.hpp"
#include "retas/clear_menu.hpp"
#include "retas/numeric.hpp"
#include "retas/vector_face_archive.hpp"
#include "raster_clear_menu.hpp"
#include "raster_history.hpp"
#include "../vector/edit/vector_clear_menu_driver.hpp"
#include "../vector/vector_indication.hpp"
#include "../vector/vector_paint_graph_input.hpp"
#include "../vector/vector_native_mask_scope.hpp"
#include "modal_document_guard.hpp"
#include <algorithm>

namespace retas {
namespace {
using numeric_detail::binary64;
struct ClearStale : std::logic_error {
    using std::logic_error::logic_error;
};
constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter;
struct Costs {
    std::uint64_t storage{}, work{};
    std::stop_token stop;
    void bytes(std::uint64_t n) {
        modal_detail::poll(stop);
        modal_detail::charge(storage, n, max_bytes, "Clear staging size overflow");
    }
    void visit(std::uint64_t n = 1) {
        modal_detail::poll(stop);
        modal_detail::charge(work, n, max_work, "Clear work overflow");
    }
};
bool raster(unsigned family) {
    return (family & 0xf0000000u) == 0x10000000u;
}
bool vector(unsigned family) {
    return (family & 0xf0000000u) == 0x20000000u;
}
bool vert(unsigned f) {
    return f == 0x21210001u || f == 0x21220001u;
}
bool eligible(const Layer& l) {
    return l.common.flags[1] && l.common.flags[2] && l.common.runtime_operable && l.family != 0x40000200u &&
           l.family != 0x40000800u && l.family != 0x48040800u;
}
bool registry(unsigned f) {
    switch (f) {
    case 0x11000800u:
    case 0x11001000u:
    case 0x21200000u:
    case 0x18004000u:
    case 0x40020000u:
    case 0x10008000u:
    case 0x10000100u:
        return true;
    default:
        return false;
    }
}
int integer(double value) {
    if (!std::isfinite(value) || value < INT32_MIN || value > INT32_MAX)
        throw std::invalid_argument("Clear coordinate outside signed32 domain");
    return int(value);
}
bool positive(VectorBounds b) {
    return b.left < b.right && b.top < b.bottom;
}
void unite(VectorBounds& a, VectorBounds b) {
    if (!positive(b))
        return;
    if (!positive(a))
        a = b;
    else
        a = {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right),
             std::max(a.bottom, b.bottom)};
}
Rect rect(VectorBounds b) {
    return {b.left, b.top, integer(double(b.right) - b.left), integer(double(b.bottom) - b.top)};
}
std::array<std::int64_t, 2> delta(const RegionSelection& s, const Layer& l) {
    return {std::int64_t(s.origin[0]) - l.common.x, std::int64_t(s.origin[1]) - l.common.y};
}
bool miss(const Layer& l, const RegionSelection& s, std::uint32_t flags) {
    if (s.state == SelectionLayerState::Cleared)
        return false;
    const auto d = delta(s, l);
    const auto& b = s.bounds;
    const bool hit = std::int64_t(b.x) + d[0] < l.common.width && std::int64_t(b.x) + b.width + d[0] > 0 &&
                     std::int64_t(b.y) + d[1] < l.common.height && std::int64_t(b.y) + b.height + d[1] > 0;
    return !hit && ((flags & 1) || !vector(l.family));
}
Rect mapped(const RegionSelection& s, const Layer& l, const Plane& p) {
    if (!std::isfinite(l.common.resolution) || l.common.resolution <= 0 || !std::isfinite(p.common.resolution) ||
        p.common.resolution <= 0)
        throw std::invalid_argument("Clear Common DPI must be positive");
    const auto d = delta(s, l);
    const auto b = s.bounds;
    const auto ratio = binary64(p.common.resolution / l.common.resolution);
    return rect({integer(binary64(double(std::int64_t(b.x) + d[0]) * ratio)),
                 integer(binary64(double(std::int64_t(b.y) + d[1]) * ratio)),
                 integer(binary64(double(std::int64_t(b.x) + b.width + d[0]) * ratio)),
                 integer(binary64(double(std::int64_t(b.y) + b.height + d[1]) * ratio))});
}
VectorBounds raw_scope(const RegionSelection& s, const Layer& l) {
    const auto d = delta(s, l);
    const auto b = s.bounds;
    return {integer(16.0 * (std::int64_t(b.x) + d[0])), integer(16.0 * (std::int64_t(b.y) + d[1])),
            integer(16.0 * (std::int64_t(b.x) + b.width + d[0])),
            integer(16.0 * (std::int64_t(b.y) + b.height + d[1]))};
}
VectorBounds draw_scope(const DocumentData& d, const Layer& l, const RegionSelection& s, Costs& c) {
    if (int(s.state) < 2)
        return {};
    if (s.state == SelectionLayerState::Rectangle)
        return raw_scope(s, l);
    return vector_menu_scope_detail::selection(s, delta(s, l), s.bounds, d.base.dpi,
                                               selection_carrier_dpi(s, d.base.dpi), {c.work, c.stop})
        .bounds;
}
VectorBounds document_scope(const RegionSelection& s) {
    const auto b = s.bounds;
    return {integer(double(b.x) + s.origin[0]), integer(double(b.y) + s.origin[1]),
            integer(double(b.x) + b.width + s.origin[0]), integer(double(b.y) + b.height + s.origin[1])};
}
VectorBounds display(VectorBounds raw, const Layer& l) {
    if (!positive(raw))
        return {};
    return {integer(double(raw.left / 16) + l.common.x), integer(double(raw.top / 16) + l.common.y),
            integer(1 - double(-std::int64_t(raw.right) / 16) + l.common.x),
            integer(double(raw.bottom / 16) + l.common.y)};
}
void admit(const Document& d, const RegionSelection& s, std::uint32_t flags, Costs& c) {
    c.visit();
    if (d.data.current_layer < 0 || std::size_t(d.data.current_layer) >= d.data.layers.size())
        throw std::invalid_argument("Clear requires a current owner");
    if (int(s.state) < 0 || int(s.state) > 4 || s.bounds.width < 0 || s.bounds.height < 0)
        throw std::invalid_argument("Clear selection state is invalid");
    std::uint64_t bytes{};
    modal_detail::data_charge(d.data, bytes);
    c.bytes(4 * bytes);
    c.visit(6 * bytes);
    if (s.mask) {
        const auto w = s.mask->width(), h = s.mask->height();
        if (w < 1 || h < 1 || w > retas::capacity::extent || h > retas::capacity::extent)
            throw std::length_error("Clear mask dimensions exceed bounds");
        c.bytes(2 * ((std::uint64_t(w) + 31) / 32 * h * 4 +
                     ((std::uint64_t(w) + 255) / 256) * ((std::uint64_t(h) + 255) / 256)));
        c.visit(8 * std::uint64_t(w) * h);
        if (s.carrier_size != std::array<int, 2>{} && s.carrier_size != std::array<int, 2>{w, h})
            throw std::invalid_argument("Clear mask differs from actual carrier");
    } else if (int(s.state) >= 3)
        throw std::invalid_argument("Clear state3/4 requires actual bitmap backing");
    const auto* active = d.data.active_plane();
    const bool alpha = active && active->common.opacity_mode == 4;
    for (const auto& l : d.data.layers)
        if (!alpha && eligible(l) && !miss(l, s, flags) && vector(l.family))
            vector_clear_detail::admit_clear_driver_owner(l, c.work, c.stop);
}
BinaryMask implicit_mask(const RegionSelection& s, const DocumentData& d, Costs& c) {
    const auto size = selection_carrier_size(s, d.base.width(), d.base.height());
    if (size[0] < 1 || size[1] < 1 || size[0] > retas::capacity::extent || size[1] > retas::capacity::extent)
        throw std::invalid_argument("Clear selection carrier dimensions are invalid");
    const auto w = std::uint64_t(size[0]), h = std::uint64_t(size[1]);
    c.bytes(((w + 31) / 32) * h * 4 + ((w + 255) / 256) * ((h + 255) / 256));
    c.visit(w * h);
    BinaryMask mask(size[0], size[1]);
    const auto q = s.bounds;
    const auto l = std::clamp<std::int64_t>(q.x, 0, size[0]), t = std::clamp<std::int64_t>(q.y, 0, size[1]),
               r = std::clamp<std::int64_t>(std::int64_t(q.x) + q.width, l, size[0]),
               b = std::clamp<std::int64_t>(std::int64_t(q.y) + q.height, t, size[1]);
    for (int y = int(t); y < b; ++y) {
        c.visit();
        for (int x = int(l); x < r; ++x)
            mask.set(x, y);
    }
    return mask;
}
}  // namespace
bool can_clear_menu(const DocumentData& d, const RegionSelection& s, std::uint32_t flags) noexcept {
    if (int(s.state) < 0 || int(s.state) > 4)
        return false;
    for (const auto& l : d.layers) {
        if (!eligible(l) || !registry(l.family) || l.opaque)
            continue;
        for (const auto& p : l.planes)
            if (p.common.flags[1] && !p.opaque) {
                if ((flags & 1) || raster(p.family)) {
                    if (s.state != SelectionLayerState::Cleared)
                        return true;
                } else if (l.common.flags[3])
                    return true;
            }
    }
    return false;
}
void Document::publish_clear_menu_content(DocumentData prepared, std::span<const BatchContentTarget> targets,
                                          std::uint32_t flags, std::uint64_t expected,
                                          const std::function<bool()>& current, std::stop_token stop,
                                          std::array<std::uint64_t, 2> prior_costs) {
    if (state_generation() != expected || !current())
        throw ClearStale("Clear source changed before publication preparation");
    prepare_selection_command(
        "Clear", stop,
        [&](Document& staged, std::uint64_t& bytes, std::uint64_t& work) {
            if (!current())
                throw ClearStale("Clear source changed during publication preparation");
            const bool dirty = staged.runtime_dirty_;
            if (!targets.empty())
                staged.publish_batch_content(std::move(prepared), targets, true, "Clear", stop);
            else if (!modal_detail::data_same(staged.data, prepared))
                staged.publish_prepared_without_history(std::move(prepared), staged.state_generation(), stop);
            if (std::none_of(targets.begin(), targets.end(),
                             [](const auto& t) { return t.vector_content && !t.vector_storage_only; }))
                staged.runtime_dirty_ = dirty;
            // Generic selection adoption retains live dirty flags.449570's binding
            // is a new native increment, so install its latch after that adoption.
            for (const auto& target : targets)
                for (std::size_t i = 0; i < target.raster_planes.size(); ++i)
                    if (target.raster_regions.empty() ||
                        (target.raster_regions[i].width > 0 && target.raster_regions[i].height > 0))
                        staged.data.layers.at(target.layer).planes.at(target.raster_planes[i]).raster_modified = true;
            const auto& selection = staged.region_selection;
            const bool mask =
                selection.state == SelectionLayerState::Mask || selection.state == SelectionLayerState::VectorIndicated;
            staged.vector_indication_active = vector_indication_detail::refresh_marks(
                staged.data, staged.vector_indication_active, selection, flags,
                mask && !(flags & 1) ? selection_carrier_dpi(selection, staged.data.base.dpi) : 0, bytes, work, stop);
            if (!current())
                throw ClearStale("Clear source changed before final publication");
        },
        true, prior_costs);
}
ClearMenuResult execute_clear_menu(Document& d, const ClearMenuOptions& options, std::stop_token stop) {
    ClearMenuResult result;
    try {
        const auto settled = [&] {
            return !d.has_floating_selection() && !d.has_floating_transform() && !d.has_frame_move() &&
                   !d.has_vanishing_point_move() && !d.has_text_preview();
        };
        if (!settled())
            throw std::invalid_argument("Clear requires settled artwork");
        const auto request = options;
        const auto source_selection = d.region_selection;
        const auto generation = d.state_generation(), selection_generation = d.region_selection_generation();
        const auto mask_generation = source_selection.mask ? source_selection.mask->mutation_generation() : 0;
        const auto application = d.application_vector_selection_flags;
        const auto indication = d.vector_indication_active;
        const auto flags = request.application_flags.value_or(application.value_or(source_selection.vector_flags));
        result.handled = true;
        if ((flags & 1) && source_selection.state == SelectionLayerState::Cleared)
            return result;
        Costs costs{0, 0, stop};
        admit(d, source_selection, flags, costs);
        auto selection = source_selection;
        if (selection.mask)
            selection.mask = std::make_shared<const BinaryMask>(*selection.mask);
        const auto source = modal_detail::frozen(d.data, stop);
        const auto current = [&] {
            return settled() && d.state_generation() == generation &&
                   d.region_selection_generation() == selection_generation && d.region_selection == source_selection &&
                   d.application_vector_selection_flags == application && d.vector_indication_active == indication &&
                   (!source_selection.mask || source_selection.mask->mutation_generation() == mask_generation) &&
                   modal_detail::selection_same(d.region_selection, selection, stop) &&
                   modal_detail::data_same(d.data, source);
        };
        if (!current())
            throw ClearStale("Clear source changed during capture");
        auto candidate = source;
        const auto* active = source.active_plane();
        const bool alpha = active && active->common.opacity_mode == 4;
        std::optional<BinaryMask> generated;
        if (alpha && !selection.mask && selection.state != SelectionLayerState::Cleared)
            generated.emplace(implicit_mask(selection, source, costs));
        const auto* bitmap = selection.mask ? selection.mask.get() : generated ? &*generated : nullptr;
        costs.bytes(source.layers.size() * sizeof(BatchContentTarget));
        std::vector<BatchContentTarget> targets;
        VectorBounds damage;
        for (std::size_t index = 0; index < source.layers.size(); ++index) {
            costs.visit();
            const auto& original = source.layers[index];
            if (!eligible(original) || (alpha && index != std::size_t(source.current_layer)) ||
                miss(original, selection, flags))
                continue;
            if (original.opaque)
                throw std::invalid_argument("Clear cannot edit an opaque eligible owner");
            const bool prelude =
                !alpha && original.family == 0x21200000u &&
                ((flags & 1) ? selection.state != SelectionLayerState::Cleared : original.common.flags[3] != 0);
            VectorClearMenuResult vectors;
            VectorBounds context;
            if (!alpha && vector(original.family)) {
                vectors = vector_clear_detail::clear_driver_owner(candidate, index, {flags, true}, selection, prelude,
                                                                  costs.storage, costs.work, stop);
                if (!vectors.handled)
                    throw std::invalid_argument(vectors.error);
                unite(context, vectors.immediate_dirty);
                unite(context, vectors.context_dirty);
                result.erased_faces += vectors.erased_faces;
                result.erased_lines += vectors.erased_lines;
                result.performed |= vectors.performed;
                result.storage_changed |= vectors.storage_changed;
            }
            BatchContentTarget entry;
            entry.layer = index;
            entry.native_owner_entry = true;
            entry.vector_draw_history = vectors.history_required && !prelude;
            costs.bytes(sizeof(BatchContentTarget));
            targets.push_back(std::move(entry));
            auto& owner = candidate.layers[index];
            for (std::size_t plane = 0; plane < original.planes.size(); ++plane) {
                costs.visit();
                const auto& before = original.planes[plane];
                if (!raster(before.family) || !before.common.flags[1] || !before.common.flags[2] ||
                    selection.state == SelectionLayerState::Cleared ||
                    (alpha && plane != std::size_t(original.current_plane)))
                    continue;
                if (before.opaque || !before.raster)
                    throw std::invalid_argument("Clear requires decoded eligible raster storage");
                const auto requested = mapped(selection, original, before);
                const auto roi = raster_history_detail::clipped(requested, *before.raster);
                auto& target = owner.planes[plane];
                if (roi.width > 0 && roi.height > 0)
                    target.raster_modified = true;
                raster_clear_detail::Result changed;
                if (alpha) {
                    if (!bitmap)
                        throw std::invalid_argument("Alpha Clear requires actual selection carrier");
                    changed =
                        raster_clear_detail::alpha_copy(*target.raster, *bitmap, selection.bounds,
                                                        delta(selection, original), {costs.storage, costs.work, stop});
                } else if (selection.state == SelectionLayerState::FullPlane) {
                    changed.native_success = true;
                    changed.storage_changed = !target.raster->tiles.empty();
                    target.raster->tiles.clear();
                } else if (selection.state == SelectionLayerState::Rectangle)
                    changed =
                        raster_clear_detail::rectangle(*target.raster, requested, {costs.storage, costs.work, stop});
                else
                    changed = raster_clear_detail::mask(
                        *target.raster, *bitmap, selection.bounds, delta(selection, original),
                        selection_carrier_dpi(selection, source.base.dpi), {costs.storage, costs.work, stop});
                target.pixels_changed |= changed.storage_changed;
                result.storage_changed |= changed.storage_changed;
                result.performed = true;
                ++result.raster_items;
                BatchContentTarget item;
                item.layer = index;
                item.raster_planes = {plane};
                item.raster_regions = {roi};
                item.skip_empty_raster_regions = true;
                costs.bytes(sizeof(BatchContentTarget) + sizeof(Rect) + sizeof(std::size_t));
                targets.push_back(std::move(item));
                if (changed.native_success) {
                    unite(damage, document_scope(selection));
                    if (vector(owner.family))
                        unite(context, raw_scope(selection, owner));
                }
            }
            if (!alpha && vector(owner.family)) {
                unite(damage, display(context, owner));
                if (vectors.history_required) {
                    BatchContentTarget item;
                    item.layer = index;
                    item.vector_content = true;
                    if (prelude) {
                        auto history_scope = context;
                        if (vectors.storage_changed && selection.state != SelectionLayerState::FullPlane)
                            history_scope = vector_clear_detail::paint_clear_history_scope(
                                original, owner, history_scope, costs.storage, costs.work, stop);
                        if (selection.state != SelectionLayerState::FullPlane)
                            item.vector_damage = std::array<int, 4>{history_scope.left, history_scope.top,
                                                                    history_scope.right, history_scope.bottom};
                    } else {
                        item.vector_draw_history = true;
                        for (std::size_t p = 0; p < original.planes.size(); ++p) {
                            const auto& child = original.planes[p];
                            if (vert(child.family) && child.common.flags[1] && child.common.flags[2] &&
                                ((flags & 1) || child.common.flags[3]))
                                item.vector_draw_planes.push_back(p);
                        }
                        if (selection.state != SelectionLayerState::FullPlane) {
                            auto scope = draw_scope(source, original, selection, costs);
                            unite(scope, context);
                            item.vector_damage = std::array<int, 4>{scope.left, scope.top, scope.right, scope.bottom};
                        }
                    }
                    costs.bytes(sizeof(BatchContentTarget) + item.vector_draw_planes.size() * sizeof(std::size_t));
                    targets.push_back(std::move(item));
                    ++result.vector_items;
                } else if (vectors.storage_changed) {
                    BatchContentTarget item;
                    item.layer = index;
                    item.vector_content = item.vector_storage_only = true;
                    targets.push_back(std::move(item));
                }
            }
        }
        result.document_damage = positive(damage) ? rect(damage) : Rect{};
        costs.visit();
        if (!current()) {
            result = {};
            result.stale = true;
            result.error = "Clear source changed before publication";
            return result;
        }
        d.publish_clear_menu_content(std::move(candidate), targets, flags, generation, current, stop,
                                     {costs.storage, costs.work});
        result.history_recorded = result.raster_items || result.vector_items;
        return result;
    } catch (const std::exception& e) {
        result = {};
        result.stale = dynamic_cast<const ClearStale*>(&e) != nullptr;
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
}  // namespace retas
