#include "retas/capacity.hpp"
#include "../../vector/vector_native_mask_scope.hpp"
#include "../../document/selection/selection_raster.hpp"
#include "../../document/vector_draw_history.hpp"
#include "../../io/cel/vector_archive_budget.hpp"
#include "retas/vector_eraser_tool.hpp"
#include "vector_eraser_tool.hpp"
#include "vector_eraser_point_trim.hpp"
#include "vector_eraser_group.hpp"
#include "../../vector/vector_paint_graph_input.hpp"
#include "../../vector/edit/vector_fill_boundary.hpp"
#include "../../vector/vector_tool_output_admission.hpp"
#include "../../document/modal_document_guard.hpp"
#include "retas/vector_color_metadata.hpp"
#include <set>
#include <type_traits>

namespace retas::vector_eraser_detail {
WholeResult erase_whole(vector_graph_detail::Editor& e, vector_boundary_detail::Integrator* context, std::size_t plane,
                        const std::vector<int>& input, const vector_probe_detail::Scope& scope) {
    using namespace vector_graph_detail;
    WholeResult result;
    std::vector<int> pending;
    const bool direct = e.layer.planes.at(plane).family == 0x21110001 || e.layer.planes.at(plane).family == 0x21120001;
    if (direct && (!context || !e.owner.border_owner))
        throw std::invalid_argument("Whole Eraser direct backing requires its native Paint prelude");
    if (!direct && context)
        throw std::invalid_argument("Whole Eraser Vert-Line Paint prelude is not recovered");
    // Reuse the index across misses. A hit may invalidate pool addresses.
    std::optional<vector_probe_detail::Graph> graph;
    for (int id : input) {
        e.budget.charge();
        const auto& original = e.line(id);
        if (scope.configured &&
            (original.members.empty() || !vector_probe_detail::overlap(original.archived_bounds, scope.bounds)))
            continue;
        if (e.indexed_lookup) {
            if (!line_matches(e, original, scope))
                continue;
        } else {
            if (!graph)
                graph.emplace(e.a, e.budget, e.platform);
            if (!graph->line_matches(original, scope, false, e.budget))
                continue;
            graph.reset();
        }
        unite(result.immediate_dirty, original.archived_bounds);
        unite(result.context_dirty, original.archived_bounds);
        if (direct) {
            // loc5DACA2 reads both live side Loops, then inserts their Region
            // pointers through5B36E0. Missing prelude ownership rejects here.
            for (auto member : original.members) {
                auto& m = e.model(member.model);
                for (int side : {0, 1}) {
                    if (m.targets[side] < 0)
                        throw std::invalid_argument("Whole Eraser requires recovered complete side ownership");
                    const int region =
                        m.target_kinds[side] ? m.targets[side] : e.value(e.paint->loops, m.targets[side]).region;
                    if (region < 0)
                        throw std::invalid_argument("Whole Eraser pending Region has no recovered live prelude");
                    (void)e.value(e.paint->regions, region);
                    pending.push_back(region);
                    e.budget.charge();
                }
                m.line = -1;
            }
            // 5459F0->545800->59C5A0 clears only MC.line and LC pointer nodes.
            // Live MC/SC/Loops are consumed later by5C1E10, not freed early.
            e.line(id).members.clear();
            Editor::remove(e.owner.lines, id);
            e.erase(e.a.lines, 5, id);
        } else {
            // No counterpart:loc5DADF4 uses59C4E0 before5459F0.
            erase_line(e, id);
        }
        result.erased_lines.push_back(id);
        e.budget.charge();
    }
    if (result.erased_lines.empty())
        return result;
    if (direct) {
        OwnerLists links(e.layer.planes[plane], e.paint);
        links.lines = e.owner.lines;
        links.vertices = e.owner.vertices;
        links.models = e.owner.models;
        links.publish(e.layer.planes[plane], e.paint);
        unite(result.context_dirty, context->materialize_regions(pending));
        context->publish();
    } else
        e.owner.publish(e.layer.planes[plane], nullptr);
    e.budget.charge();
    return result;
}
}  // namespace retas::vector_eraser_detail

namespace retas {
namespace {
using vector_material_detail::charge;
using vector_material_detail::poll;
bool paint_owner(unsigned f) {
    return f == 0x21200000 || f == 0x20800000;
}
bool line_owner(unsigned f) {
    return f == 0x22100000 || f == 0x24400000;
}
bool pure(unsigned f) {
    return f == 0x21110001 || f == 0x21120001;
}
bool vertex(unsigned f) {
    return f == 0x21210001 || f == 0x21220001;
}
int integer(std::int64_t value) {
    if (value < INT32_MIN || value > INT32_MAX)
        throw std::invalid_argument("Whole Eraser coordinate exceeds signed32");
    return int(value);
}
Rect pixel_damage(VectorBounds b) {
    if (b.left >= b.right || b.top >= b.bottom)
        return {};
    const auto low = [](int n) { return std::int64_t(std::floor(double(n) / 16)); };
    const auto high = [](int n) { return std::int64_t(std::ceil(double(n) / 16)); };
    const auto l = low(b.left), t = low(b.top), r = high(b.right), d = high(b.bottom);
    return {integer(l), integer(t), integer(r - l), integer(d - t)};
}
void counts(const VectorLineArchive& a, const VectorPaintArchive* p, const Layer& owner, std::uint64_t& nodes,
            std::uint64_t& refs) {
    nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
            a.lines.size();
    for (const auto& v : a.vertices)
        refs += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        refs += s.value.scales.size();
    for (const auto& m : a.models)
        refs += m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& l : a.lines)
        refs += l.value.members.size();
    if (p) {
        nodes += p->loops.size() + p->regions.size() + p->faces.size() + p->gradnodes.size() + p->gradations.size() +
                 p->textures.size();
        refs += p->border.vertices.size() + p->border.models.size() + p->border.regions.size();
        for (const auto& l : p->loops)
            refs += l.value.members.size();
        for (const auto& r : p->regions)
            refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    }
    for (const auto& plane : owner.planes) {
        if (pure(plane.family) || vertex(plane.family)) {
            const auto topology = vector_line_plane_topology(plane);
            refs += topology.vertices.size() + topology.models.size() + topology.lines.size();
        } else if (p && (plane.family == 0x22100001 || plane.family == 0x22100002)) {
            vector_material_detail::PaintLists lists(plane);
            for (const auto& ids : lists.ids)
                refs += ids.size();
        }
    }
}
struct Admission {
    std::uint64_t wire{}, storage{}, work{};
    bool paint{}, group{};
    VectorBounds history_dirty{};
    std::optional<std::size_t> drawing_child;
};
std::uint64_t layer_snapshot_bytes(const Layer& layer, std::stop_token stop) {
    std::uint64_t bytes{};
    const auto add = [&](std::uint64_t n) {
        poll(stop);
        charge(bytes, n, vector_material_detail::max_bytes, "Whole Eraser Layer metadata size overflow");
    };
    const auto raw = [&](const Bytes& b) { add(b.size()); };
    const auto common = [&](const CommonElement& c) {
        raw(c.name);
        raw(c.suffix);
    };
    add(sizeof(Layer));
    add(layer.planes.size() * sizeof(Plane));
    common(layer.common);
    raw(layer.specific);
    raw(layer.suffix);
    raw(layer.plane_suffix);
    raw(layer.opaque_record);
    for (const auto& p : layer.planes) {
        common(p.common);
        raw(p.specific);
        raw(p.suffix);
        raw(p.opaque_record);
        if (p.raster) {
            add(p.raster->tiles.size() * 96ull);
            for (const auto& [key, tile] : p.raster->tiles) {
                (void)key;
                if (!tile)
                    throw std::invalid_argument("Whole Eraser sibling raster has a null tile");
                raw(*tile);
            }
        }
    }
    return bytes;
}
Admission admit(const DocumentData& data, const EraserSettings& settings, const VectorEraserPacket& packet,
                std::stop_token stop, std::optional<std::size_t> drawing_child = {}) {
    poll(stop);
    if (settings.vector_eraser_type < 0 || settings.vector_eraser_type > 2)
        throw std::invalid_argument("Vector Eraser release mode is outside0..2");
    if (data.current_layer < 0 || data.current_layer >= int(data.layers.size()) || !data.active_plane())
        throw std::invalid_argument("Vector Eraser has no active target");
    const auto& source = data.layers[std::size_t(data.current_layer)];
    const auto& active = drawing_child ? source.planes.at(*drawing_child) : *data.active_plane();
    const bool paint = paint_owner(source.family), group = vector_eraser_detail::region_target(source);
    if (group)
        vector_eraser_detail::admit_region_target(source, settings.vector_eraser_type);
    if (source.opaque || active.opaque || active.raster || (!paint && !line_owner(source.family)) ||
        !(group || (paint ? pure(active.family) : vertex(active.family))) || source.common.flags[0] ||
        !source.common.flags[1] ||
        (!drawing_child && (active.common.flags[0] || !active.common.flags[1] || active.common.opacity_mode == 4)))
        throw std::invalid_argument("Whole Eraser target backing/prelude is not recovered");
    vector_tool_output_detail::admit_metadata(source, drawing_child
                                                          ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                                          : vector_tool_output_detail::PaintProfile::Normal);
    const auto& c = source.common;
    if (c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent || c.height > retas::capacity::extent ||
        (c.depth != 32 && c.depth != 64) || !std::isfinite(data.base.dpi) || data.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0 ||
        active.common.resolution != numeric_detail::binary64(c.resolution * 16) || active.common.width ||
        active.common.height || active.common.depth)
        throw std::invalid_argument("Whole Eraser requires bounded native16x32/64 owner");
    if (packet.bounds.width < 0 || packet.bounds.height < 0 || (packet.mask_scale != 1 && packet.mask_scale != 4))
        throw std::invalid_argument("Invalid frozen Eraser scope");
    const auto& bounds = packet.bounds;
    for (auto n : {std::int64_t(bounds.x), std::int64_t(bounds.y), std::int64_t(bounds.x) + bounds.width,
                   std::int64_t(bounds.y) + bounds.height})
        (void)integer(n * 16);
    // 53B9B0 rebuilds a 4x mask only for exact Paint212. Select208
    // retains the document-DPI Temp mask; actual mask DPI binds its scope.
    if (group && (!packet.mask || packet.mask_scale != (source.family == 0x21200000 ? 4 : 1)))
        throw std::invalid_argument("Grouped Region Eraser requires actual native Paint4x/Select1x mask");
    if (settings.pattern_raw == 1 && !packet.mask)
        throw std::invalid_argument("Circle Eraser requires its actual frozen mask");
    if (packet.mask) {
        const double dpi =
            packet.mask_dpi == 0 ? numeric_detail::binary64(c.resolution * packet.mask_scale) : packet.mask_dpi;
        if (!std::isfinite(dpi) || dpi <= 0)
            throw std::invalid_argument("Frozen Eraser actual mask DPI is invalid");
    }
    if (packet.mask &&
        (packet.mask->width() > retas::capacity::extent || packet.mask->height() > retas::capacity::extent))
        throw std::length_error("Frozen Eraser mask carrier count overflow");
    std::uint64_t wire = source.specific.size(), storage{}, work{};
    if (source.planes.size() > retas::capacity::count)
        throw std::length_error("Whole Eraser child limit");
    for (const auto& p : source.planes)
        charge(wire, p.specific.size(), retas::capacity::section, "Whole Eraser wire size overflow");
    if (wire > retas::capacity::section)
        throw std::length_error("Whole Eraser wire size overflow");
    if (group)
        vector_paint_input_detail::admit_graph_prefix(source, work, stop);
    if (drawing_child) {
        const auto decode = vector_archive_detail::drawing_decode_cost(source, vector_graph_detail::max_drawing_records,
                                                                       retas::capacity::counter, stop);
        // Typed pools, validation maps, child lists, and a private wire copy.
        charge(storage, decode.retained + decode.scratch + 2 * wire + 4096 * 512, vector_material_detail::max_bytes,
               "Drawing eraser staging size overflow");
        charge(work, decode.work, vector_material_detail::max_work, "Drawing eraser parsing size overflow");
    } else {
        charge(storage, 16 * wire + 4096 * 512, vector_material_detail::max_bytes,
               "Whole Eraser staging size overflow");
        charge(work, 12 * wire, vector_material_detail::max_work, "Whole Eraser parsing size overflow");
    }
    // The frozen mask is borrowed, but its live dense words and native block
    // ownership coexist with this operation's candidates and renderer plans.
    // Scope::masked separately bills the complete word scan in the work ledger.
    if (packet.mask) {
        const auto w = std::uint64_t(packet.mask->width()), h = std::uint64_t(packet.mask->height());
        charge(storage, sizeof(BinaryMask) + ((w + 31) / 32) * h * 4 + ((w + 255) / 256) * ((h + 255) / 256),
               vector_material_detail::max_bytes, "Whole Eraser frozen mask storage overflow");
    }
    const auto snapshot = layer_snapshot_bytes(source, stop);
    for (int i = 0; i < 2; ++i)
        charge(storage, snapshot, vector_material_detail::max_bytes, "Whole Eraser Layer snapshots size overflow");
    return {wire, storage, work, paint, group, {}, drawing_child};
}
void carry_prepared_resources(Admission& admission, vector_eraser_detail::PreparedInputCosts resources,
                              std::stop_token stop) {
    poll(stop);
    // Only preparation work already spent and extra storage still held across
    // release survive here. The packet's brush mask and this release's own
    // snapshots are charged by admit/execute, not by the producer again.
    charge(admission.storage, resources.additional_held_bytes, vector_material_detail::max_bytes,
           "Vector Eraser held preparation storage overflow");
    charge(admission.work, resources.prior_work, vector_material_detail::max_work,
           "Vector Eraser preparation work overflow");
}
struct DetailEraseResult {
    bool processed{}, storage_changed{};
};
DetailEraseResult erase_detail_mask(Raster& raster, const BinaryMask& mask, Rect rect, double dpi,
                                    vector_probe_detail::Budget budget) {
    if (raster.resolution < dpi || rect.width <= 0 || rect.height <= 0)
        return {};
    const double ratio = std::trunc(raster.resolution / dpi);
    if (!std::isfinite(ratio) || ratio < 1 || ratio > INT32_MAX)
        throw std::invalid_argument("Invalid detail eraser scale");
    const int k = int(ratio);
    const int w = std::min(mask.width(), raster.width / k), h = std::min(mask.height(), raster.height / k);
    const int l = std::clamp(rect.x, 0, w) * k, t = std::clamp(rect.y, 0, h) * k;
    const int r = int(std::clamp<std::int64_t>(std::int64_t(rect.x) + rect.width, 0, w)) * k;
    const int b = int(std::clamp<std::int64_t>(std::int64_t(rect.y) + rect.height, 0, h)) * k;
    DetailEraseResult result;
    // An absent 1-bit destination stays absent. An allocated block reports
    // processing on overlap with an allocated source block, even for zero ink.
    for (auto it = raster.tiles.begin(); it != raster.tiles.end();) {
        budget.charge();
        const auto key = it->first;
        if (key.x < 0 || key.y < 0 || std::int64_t(key.x) * 256 >= raster.width ||
            std::int64_t(key.y) * 256 >= raster.height || !it->second || it->second->size() != 8192)
            throw std::invalid_argument("Invalid detail eraser backing");
        const int tx = key.x * 256, ty = key.y * 256;
        const int left = std::max(l, tx), right = std::min(r, tx + 256), top = std::max(t, ty),
                  bottom = std::min(b, ty + 256);
        if (left >= right || top >= bottom) {
            ++it;
            continue;
        }
        for (int y = top; y < bottom; ++y) {
            budget.charge(right - left);
            for (int x = left; x < right; ++x) {
                const int sx = x / k, sy = y / k;
                if (!mask.block_present(sx / 256, sy / 256))
                    continue;
                result.processed = true;
                if (mask.test(sx, sy) && selection_detail::raw_pixel(raster, x, y)) {
                    selection_detail::store_raw_pixel(raster, x, y, 0);
                    result.storage_changed = true;
                }
            }
        }
        const int width = std::min(256, raster.width - tx), height = std::min(256, raster.height - ty);
        bool ink = false;
        for (int y = 0; y < height && !ink; ++y) {
            budget.charge(width);
            const auto* row = it->second->data() + 32 * y;
            ink = std::any_of(row, row + width / 8, [](auto v) { return v != 0; });
            if (!ink && width % 8)
                ink = (row[width / 8] & (0xffu << (8 - width % 8))) != 0;
        }
        if (ink)
            ++it;
        else {
            it = raster.tiles.erase(it);
            result.storage_changed = true;
        }
    }
    return result;
}
struct DrawArchives {
    std::optional<vector_draw_history_detail::EncodedDrawing> original, edited;
};
VectorEraserResult apply(DocumentData& data, const EraserSettings& settings, const VectorEraserPacket& packet,
                         Admission& admission, std::stop_token stop, std::span<const std::size_t> targets = {},
                         std::vector<BatchContentTarget>* history = nullptr, DrawArchives* drawings = nullptr,
                         Rect detail_window = {}, std::map<int, int>* sources = nullptr) {
    const auto& source = data.layers[std::size_t(data.current_layer)];
    const auto& c = source.common;
    const bool paint = admission.paint;
    auto wire = admission.wire;
    auto& storage = admission.storage;
    auto& work = admission.work;
    std::uint64_t nodes{}, refs{};
    const vector_probe_detail::Budget budget{work, stop};
    const auto raw = [](std::int64_t n) { return integer(n * 16); };
    const auto& b = packet.bounds;
    const Rect mask_clip{integer(std::int64_t(b.x) * packet.mask_scale), integer(std::int64_t(b.y) * packet.mask_scale),
                         integer(std::int64_t(b.width) * packet.mask_scale),
                         integer(std::int64_t(b.height) * packet.mask_scale)};
    auto scope = packet.mask
                     ? vector_menu_scope_detail::mask(
                           *packet.mask, {0, 0}, mask_clip, budget,
                           numeric_detail::binary64(
                               numeric_detail::binary64(
                                   data.base.dpi / (packet.mask_dpi == 0
                                                        ? numeric_detail::binary64(c.resolution * packet.mask_scale)
                                                        : packet.mask_dpi)) *
                               16))
                     : vector_probe_detail::Scope::rectangle(
                           {raw(b.x), raw(b.y), raw(std::int64_t(b.x) + b.width), raw(std::int64_t(b.y) + b.height)});
    if (packet.mask)
        scope.bitmap_dpi =
            packet.mask_dpi == 0 ? numeric_detail::binary64(c.resolution * packet.mask_scale) : packet.mask_dpi;
    const std::array current{std::size_t(source.current_plane)};
    if (targets.empty())
        targets = current;
    const auto first_line = admission.drawing_child.value_or(targets.front());
    const auto lines =
        admission.group ? std::vector<int>{} : validated_vector_plane_line_references(source, first_line);
    poll(stop);
    auto layer = source;
    std::optional<VectorPaintArchive> archive;
    VectorLineArchive base;
    if (paint)
        archive = decode_vector_paint_archive(source);
    else if (drawings) {
        drawings->original.emplace(source);
        charge(storage, drawings->original->retained_bytes(), vector_material_detail::max_bytes,
               "Eraser source archive storage limit");
        budget.charge(wire);
        base = drawings->original->graph();
    } else
        base = decode_vector_line_archive(source);
    auto& graph = archive ? archive->base : base;
    counts(graph, archive ? &*archive : nullptr, source, nodes, refs);
    std::map<int, VectorModelCurve> history_models;
    if (admission.group)
        for (const auto& r : graph.models) {
            budget.charge();
            charge(storage, 128 + sizeof(VectorModelCurve) + r.value.subcurves.size() * sizeof(int),
                   vector_material_detail::max_bytes, "Region Eraser history scope size overflow");
            history_models.emplace(r.index, r.value);
        }
    vector_eraser_detail::WholeResult erased;
    vector_eraser_detail::WholeRegionResult region_erased;
    bool detail_changed = false, detail_processed = false;
    VectorBounds detail_damage{};
    if (paint) {
        if (archive->border.common.resolution != numeric_detail::binary64(c.resolution * 16))
            throw std::invalid_argument("Whole Eraser Border DPI prelude is not recovered");
        vector_fill_detail::validate_paint_owners(*archive, layer, budget);
        vector_graph_detail::Editor e(graph, &*archive, layer, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs,
                                      storage, work, stop);
        e.owner.lines = lines;
        vector_boundary_detail::Integrator context(e);
        if (admission.group)
            region_erased =
                settings.vector_eraser_type == 0
                    ? vector_eraser_detail::erase_point_regions(context, scope, {std::size_t(layer.current_plane)},
                                                                data.base.dpi)
                    : vector_eraser_detail::erase_whole_regions(context, scope, {std::size_t(layer.current_plane)});
        else if (settings.vector_eraser_type == 1)
            erased = vector_eraser_detail::erase_whole(e, &context, std::size_t(layer.current_plane), lines, scope);
        else {
            const auto split = vector_eraser_detail::erase_point_trim(e, &context, std::size_t(layer.current_plane),
                                                                      lines, scope, settings.vector_eraser_type);
            erased = {split.processed_lines, split.immediate_dirty, split.context_dirty};
        }
    } else
        for (auto index : targets) {
            auto& plane = layer.planes.at(index);
            if (history && plane.raster) {
                // 537FF9 dispatches raster siblings in the same compound edit.
                const auto& r = detail_window;
                const auto edge = [](std::int64_t value, int limit) {
                    return int(std::clamp<std::int64_t>(value * 8, 0, limit));
                };
                const int left = edge(r.x, plane.raster->width), top = edge(r.y, plane.raster->height);
                const Rect saved{left, top, edge(std::int64_t(r.x) + r.width, plane.raster->width) - left,
                                 edge(std::int64_t(r.y) + r.height, plane.raster->height) - top};
                const auto edit = erase_detail_mask(*plane.raster, *packet.mask, r, packet.mask_dpi, budget);
                if (edit.storage_changed) {
                    detail_changed = true;
                    plane.pixels_changed = true;
                }
                if (edit.processed) {
                    detail_processed = true;
                    vector_graph_detail::unite(detail_damage, {integer(2ll * saved.x), integer(2ll * saved.y),
                                                               integer(2ll * (saved.x + saved.width)),
                                                               integer(2ll * (saved.y + saved.height))});
                }
                BatchContentTarget target;
                target.layer = std::size_t(data.current_layer);
                target.raster_planes = {index};
                target.raster_regions = {saved};
                target.skip_empty_raster_regions = true;
                history->push_back(std::move(target));
                continue;
            }
            const auto occurrences = index == first_line ? lines : vector_line_plane_references(layer.planes.at(index));
            vector_graph_detail::Editor edit(graph, nullptr, layer, index, wire, nodes, refs, storage, work, stop,
                                             retas::capacity::count);
            edit.platform = packet.input_platform;
            if (history) {
                edit.indexed_lookup = true;
                edit.node_limit = vector_graph_detail::max_drawing_records;
                edit.reference_limit = retas::capacity::counter;
            }
            vector_eraser_detail::WholeResult part;
            if (settings.vector_eraser_type == 1)
                part = vector_eraser_detail::erase_whole(edit, nullptr, index, occurrences, scope);
            else {
                auto split =
                    vector_eraser_detail::erase_point_trim(edit, nullptr, index, occurrences, scope,
                                                           settings.vector_eraser_type, plane.ink ? sources : nullptr);
                part = {std::move(split.processed_lines), split.immediate_dirty, split.context_dirty};
            }
            erased.erased_lines.insert(erased.erased_lines.end(), part.erased_lines.begin(), part.erased_lines.end());
            vector_graph_detail::unite(erased.immediate_dirty, part.immediate_dirty);
            vector_graph_detail::unite(erased.context_dirty, part.context_dirty);
            const auto bounds = erased.context_dirty;
            // 537860 clears RVVectorDelete+78 once per gesture. Once positive,
            // each later target binds its own VecDraw item, even on a local miss.
            if (history && bounds.left < bounds.right && bounds.top < bounds.bottom) {
                BatchContentTarget target;
                target.layer = std::size_t(data.current_layer);
                target.vector_content = true;
                target.vector_draw_history = true;
                target.vector_plane = index;
                target.vector_damage = std::array{bounds.left, bounds.top, bounds.right, bounds.bottom};
                history->push_back(std::move(target));
            }
        }
    vector_graph_detail::unite(erased.context_dirty, detail_damage);
    VectorEraserResult result;
    result.mode_bits = settings.vector_eraser_type == 0 ? 1 : settings.vector_eraser_type == 1 ? 0x22 : 0x12;
    result.erased_lines = erased.erased_lines.size();
    result.performed = result.storage_changed = !erased.erased_lines.empty();
    result.immediate_dirty = erased.immediate_dirty;
    result.context_dirty = erased.context_dirty;
    if (admission.group) {
        result.mode_bits |= 0x200;
        result.erased_faces = region_erased.erased_faces;
        result.performed = region_erased.performed;
        result.immediate_dirty = region_erased.immediate_dirty;
        result.context_dirty = region_erased.context_dirty;
    }
    result.dirty = pixel_damage(result.context_dirty);
    result.document_damage = result.dirty;
    if (result.dirty.width && result.dirty.height) {
        result.document_damage.x = integer(std::int64_t(result.dirty.x) + c.x);
        result.document_damage.y = integer(std::int64_t(result.dirty.y) + c.y);
    }
    // The native converter context controls whether history exists. A modern
    // typed partial item additionally needs all actually changed geometry to
    // keep references from captured Regions live after Undo. Do not broaden
    // the generic history collector or change the reported native context.
    admission.history_dirty = result.context_dirty;
    if (admission.group && result.context_dirty.left < result.context_dirty.right &&
        result.context_dirty.top < result.context_dirty.bottom) {
        std::map<int, const VectorModelCurve*> after;
        for (const auto& r : graph.models) {
            budget.charge();
            after.emplace(r.index, &r.value);
        }
        const auto box = [](const VectorModelCurve& m) {
            return VectorBounds{m.scalars[0], m.scalars[1], m.scalars[2], m.scalars[3]};
        };
        for (const auto& [id, old] : history_models) {
            budget.charge();
            const auto at = after.find(id);
            const auto* now = at == after.end() ? nullptr : at->second;
            if (!now || old.flags != now->flags || old.line != now->line || old.scalars != now->scalars ||
                old.targets != now->targets || old.target_kinds != now->target_kinds ||
                old.crosspoints != now->crosspoints || old.subcurves != now->subcurves) {
                vector_graph_detail::unite(admission.history_dirty, box(old));
                if (now)
                    vector_graph_detail::unite(admission.history_dirty, box(*now));
            }
        }
    }
    poll(stop);
    if (result.storage_changed || admission.group) {
        if (archive)
            store_vector_paint_archive(layer, *archive);
        else if (drawings) {
            drawings->edited.emplace(std::move(base));
            layer.specific = drawings->edited->wire();
        } else
            layer.specific = encode_vector_line_archive(graph);
        std::uint64_t output = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output, p.specific.size(), retas::capacity::section, "Whole Eraser output size overflow");
        if (output > retas::capacity::section)
            throw std::length_error("Whole Eraser output size overflow");
        // Actual LC occurrence decides mixed versus Face-only Paint. Admit the
        // already encoded private result with all earlier operation costs;
        // texture projection may move decoded leaves, so never encode again.
        vector_tool_output_detail::admit_output(layer, archive ? &*archive : nullptr, storage, work, stop,
                                                history ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                                        : vector_tool_output_detail::PaintProfile::Normal,
                                                drawings ? &drawings->edited->graph() : nullptr);
        if (admission.group) {
            result.storage_changed = layer.specific != source.specific ||
                                     layer.runtime_vector_high_water != source.runtime_vector_high_water ||
                                     !vector_runtime_detail::face_colors_equal(layer, source);
            for (std::size_t i = 0; i < layer.planes.size(); ++i)
                result.storage_changed |= layer.planes[i].specific != source.planes[i].specific;
        }
    }
    result.performed |= detail_processed;
    result.storage_changed |= detail_changed;
    poll(stop);
    if (result.storage_changed)
        data.layers[std::size_t(data.current_layer)] = std::move(layer);
    return result;
}
}  // namespace
VectorEraserResult vector_eraser_detail::apply_prepared_vector_eraser(DocumentData& data,
                                                                      const EraserSettings& settings,
                                                                      const VectorEraserPacket& packet,
                                                                      PreparedInputCosts resources,
                                                                      std::stop_token stop) {
    try {
        auto admission = admit(data, settings, packet, stop);
        carry_prepared_resources(admission, resources, stop);
        return apply(data, settings, packet, admission, stop);
    } catch (const std::exception& e) {
        VectorEraserResult result;
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
VectorEraserResult apply_vector_eraser(DocumentData& data, const EraserSettings& settings,
                                       const VectorEraserPacket& packet, std::stop_token stop) {
    return vector_eraser_detail::apply_prepared_vector_eraser(data, settings, packet, {}, stop);
}
VectorEraserResult vector_eraser_detail::execute_prepared_vector_eraser(Document& document,
                                                                        const EraserSettings& settings,
                                                                        const VectorEraserPacket& packet,
                                                                        PreparedInputCosts resources,
                                                                        std::stop_token stop) {
    try {
        poll(stop);
        if (document.has_floating_selection() || document.has_floating_transform() || document.has_frame_move() ||
            document.has_vanishing_point_move())
            throw std::invalid_argument("Vector Eraser requires settled document sessions");
        auto admission = admit(document.data, settings, packet, stop);
        carry_prepared_resources(admission, resources, stop);
        std::uint64_t snapshot{};
        modal_detail::data_charge(document.data, snapshot);
        for (int i = 0; i < 3; ++i)
            charge(admission.storage, snapshot, vector_material_detail::max_bytes,
                   "Whole Eraser Document snapshots size overflow");
        // Existing Revision metadata is never cloned. The transaction moves
        // the prepared data and reserves history before consuming rollback.
        const auto generation = document.state_generation();
        const int current_layer = document.data.current_layer,
                  current_plane = document.data.layers[std::size_t(current_layer)].current_plane;
        const auto current = [&] {
            return document.state_generation() == generation && document.data.current_layer == current_layer &&
                   current_layer >= 0 && current_layer < int(document.data.layers.size()) &&
                   document.data.layers[std::size_t(current_layer)].current_plane == current_plane;
        };
        poll(stop);
        auto candidate = document.data;
        auto result = apply(candidate, settings, packet, admission, stop);
        const bool history = admission.group ? (result.context_dirty.left < result.context_dirty.right &&
                                                result.context_dirty.top < result.context_dirty.bottom)
                                             : result.performed;
        if (!result.handled || result.cancelled || (!history && !result.storage_changed))
            return result;
        poll(stop);
        std::uint64_t output_snapshot{};
        modal_detail::data_charge(candidate, output_snapshot);
        // Three source-sized snapshots were reserved before the candidate
        // copy. Retain that reservation plus graph/output consumer costs;
        // if the prepared output grows, reserve its additional snapshot bytes.
        if (output_snapshot > snapshot)
            charge(admission.storage, output_snapshot - snapshot, vector_material_detail::max_bytes,
                   "Whole Eraser output snapshot size overflow");
        poll(stop);
        if (admission.group && !current())
            throw std::logic_error("Region Eraser current target changed");
        if (admission.group && !history) {
            document.publish_prepared_without_history(std::move(candidate), generation, stop);
            return result;
        }
        const auto r = admission.history_dirty;
        const auto raw = r.left < r.right && r.top < r.bottom
                             ? std::optional{std::array<std::int32_t, 4>{r.left, r.top, r.right, r.bottom}}
                             : std::nullopt;
        document.publish_vector_tool_content(std::move(candidate), "Vector eraser", generation, current, raw, stop);
        result.history_recorded = true;
        return result;
    } catch (const std::exception& e) {
        VectorEraserResult result;
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
VectorEraserResult vector_eraser_detail::execute_stylos_line_release(
    Document& doc, const DocumentData& source, const EraserSettings& settings, const VectorEraserPacket& packet,
    PreparedInputCosts costs, std::span<const std::size_t> targets, std::stop_token stop,
    const std::function<bool()>& current, const std::function<void(const DocumentData&)>& prepare_display,
    std::optional<std::size_t> vector_plane, Rect detail_window, std::map<int, int>* sources) {
    if (targets.empty())
        return {};
    auto admission = admit(source, settings, packet, stop, vector_plane.value_or(targets.front()));
    carry_prepared_resources(admission, costs, stop);
    std::uint64_t snapshot{};
    modal_detail::data_charge(source, snapshot);
    for (int i = 0; i < 3; ++i)
        charge(admission.storage, snapshot, modal_detail::max_bytes, "Stylos eraser document snapshots size overflow");
    const auto generation = doc.state_generation();
    auto candidate = source;
    std::vector<BatchContentTarget> history;
    DrawArchives drawings;
    auto result =
        apply(candidate, settings, packet, admission, stop, targets, &history, &drawings, detail_window, sources);
    if (!result.handled || result.cancelled)
        return result;
    if (!result.storage_changed && history.empty())
        return result;
    std::uint64_t output_size{};
    modal_detail::data_charge(candidate, output_size);
    if (output_size > snapshot)
        charge(admission.storage, output_size - snapshot, modal_detail::max_bytes,
               "Stylos eraser candidate size overflow");
    // 5380A9 converts raw context to owner pixels, then expands the
    // display notification by two pixels on every edge.
    if (result.document_damage.width > 0 && result.document_damage.height > 0) {
        const auto& origin = source.layers.at(std::size_t(source.current_layer)).common;
        const auto& r = result.context_dirty;
        const auto floor_pixel = [](int raw) { return std::int64_t(std::floor(double(raw) / 16)); };
        result.document_damage = {integer(floor_pixel(r.left) + origin.x - 2),
                                  integer(floor_pixel(r.top) + origin.y - 2),
                                  integer(floor_pixel(r.right) - floor_pixel(r.left) + 4),
                                  integer(floor_pixel(r.bottom) - floor_pixel(r.top) + 4)};
    }
    if (prepare_display)
        prepare_display(candidate);
    poll(stop);
    if (!current())
        throw std::logic_error("Stylos eraser source changed before publication");
    auto held = costs.additional_held_bytes;
    charge(held, snapshot, modal_detail::max_bytes, "Stylos eraser source witness size overflow");
    if (packet.mask) {
        const auto w = std::uint64_t(packet.mask->width()), h = std::uint64_t(packet.mask->height());
        charge(held, sizeof(BinaryMask) + ((w + 31) / 32) * h * 4 + ((w + 255) / 256) * ((h + 255) / 256),
               modal_detail::max_bytes, "Stylos eraser mask size overflow");
    }
    if (history.empty()) {
        // 537860 skips the VecDraw binder when either context extent is zero.
        charge(held, output_size, modal_detail::max_bytes, "Stylos eraser candidate size overflow");
        doc.publish_prepared_without_history(std::move(candidate), generation, stop, true, {held, admission.work});
    } else {
        for (auto& target : history) {
            target.original_drawing = &*drawings.original;
            target.encoded_drawing = drawings.edited ? &*drawings.edited : &*drawings.original;
        }
        doc.publish_batch_content(std::move(candidate), history, true, "矢量橡皮", stop, {held, admission.work});
        result.history_recorded = true;
    }
    return result;
}
VectorEraserResult execute_vector_eraser(Document& document, const EraserSettings& settings,
                                         const VectorEraserPacket& packet, std::stop_token stop) {
    return vector_eraser_detail::execute_prepared_vector_eraser(document, settings, packet, {}, stop);
}
}  // namespace retas
