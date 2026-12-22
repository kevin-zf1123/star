#include "retas/capacity.hpp"
#include "batch_columns.hpp"
#include "../vector/geometry/vector_boundary_integrate.hpp"
#include "../vector/edit/vector_fill_boundary.hpp"
#include "../vector/render/vector_face_program.hpp"
#include "../vector/geometry/vector_region_probe.hpp"
#include "../io/cel/vector_face_projection.hpp"
#include "../document/selection/selection_raster.hpp"
#include "../document/modal_document_guard.hpp"
#include "../canvas/raster/native_offscreen.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include "../tools/raster/airbrush_texture_kernel.hpp"

namespace retas::batch_columns_detail {
namespace {
using namespace vector_graph_detail;
using vector_boundary_detail::Integrator;
using vector_material_detail::poll;
bool paint(unsigned family) {
    return family == 0x22100001u || family == 0x22100002u;
}
bool line(unsigned family) {
    return family == 0x21110001u || family == 0x21120001u || family == 0x21210001u || family == 0x21220001u;
}
struct Resources {
    std::uint64_t wire{}, nodes{}, references{}, storage{}, work{};
    std::array<std::uint64_t, 2>* cumulative{};
    explicit Resources(const Layer& owner, std::stop_token stop, std::array<std::uint64_t, 2>* costs = nullptr)
        : cumulative(costs) {
        if (cumulative) {
            storage = (*cumulative)[0];
            work = (*cumulative)[1];
        }
        wire = owner.specific.size();
        for (const auto& p : owner.planes) {
            poll(stop);
            charge(wire, p.specific.size(), retas::capacity::section, "Batch vector wire size overflow");
        }
        charge(storage, wire * 16 + 4096 * 512, retas::capacity::bytes, "Batch vector storage overflow");
        charge(work, wire * 8, retas::capacity::counter, "Batch vector parse size overflow");
        if (owner.opaque || owner.planes.size() > retas::capacity::count)
            throw std::invalid_argument("Batch column owner is opaque or exceeds plane limit");
    }
    ~Resources() {
        if (cumulative)
            *cumulative = {storage, work};
    }
    void count(const VectorLineArchive& a) {
        references = 0;
        nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
                a.lines.size();
        for (const auto& v : a.vertices)
            references += v.value.subcurves.size();
        for (const auto& s : a.subcurves)
            references += s.value.scales.size();
        for (const auto& m : a.models)
            references += m.value.subcurves.size() + 2;
        for (const auto& l : a.lines)
            references += l.value.members.size();
    }
    void count(const VectorPaintArchive& a) {
        count(a.base);
        nodes += a.loops.size() + a.regions.size() + a.faces.size() + a.gradnodes.size() + a.gradations.size() +
                 a.textures.size();
        for (const auto& v : a.regions)
            references += v.value.outer.members.size() + v.value.holes.size() + v.value.faces.size();
        for (const auto& l : a.loops)
            references += l.value.members.size();
    }
};
bool listed(Pixel value, const PlaneSplitSettings& s) {
    const bool found = std::ranges::any_of(s.colors, [&](const auto& row) { return row.done && row.color == value; });
    return s.other_colors ? !found : found;
}
void split_lines(VectorLineArchive& a, VectorPaintArchive* pa, Layer& owner, const PlaneSplitSettings& s, Resources& r,
                 std::stop_token stop) {
    std::optional<vector_material_detail::VectorSlots> slots;
    for (auto& p : owner.planes) {
        poll(stop);
        if (!line(p.family))
            continue;
        if (p.opaque)
            throw std::invalid_argument("Batch Split cannot consume opaque Line plane");
        OwnerLists lists(p, pa);
        const auto ids = lists.lines;
        for (int id : ids) {
            charge(r.work, 32 + a.lines.size(), retas::capacity::counter, "Batch Split traversal limit");
            auto& lc = record(a.lines, id).value;
            if (listed(unpack_plane_split_pff_color(lc.color), s)) {
                if (s.specify_color_enabled)
                    lc.color = pack_plane_split_pff_color(s.specify_color);
                continue;
            }
            // 5B5D60 is shallow LC retirement. The geometry remains available
            // to the Border/Vert topology and to subsequent region repair.
            for (auto m : lc.members)
                record(a.models, m.model).value.line = -1;
            if (!slots)
                slots.emplace(a.lines, r.work, stop, owner.runtime_vector_high_water[5]);
            slots->release(id);
            std::erase(lists.lines, id);
            std::erase_if(a.lines, [&](const auto& item) { return item.index == id; });
            a.high_water[5] = slots->high;
            owner.runtime_vector_high_water[5] = slots->high;
        }
        lists.publish(p, pa);
    }
}
struct Values {
    const PrefArchive& records;
    std::span<const std::uint8_t> get(const std::string& name, std::size_t size) const {
        const auto p = lookup_preference_record(records, ascii(name), size);
        if (p.status != PrefLookupStatus::Found)
            throw std::invalid_argument("Missing Batch column parameter " + name);
        return p.payload;
    }
    int integer(const std::string& name) const { return read_pref_i32(get(name, 4)); }
    double real(const std::string& name) const { return read_pref_f64(get(name, 8)); }
    std::uint64_t color(const std::string& name) const { return read_pref_u64(get(name, 8)); }
};
std::size_t restricted_mean(Raster& image, const std::vector<Pixel>& profiles, int radius, bool white,
                            const BinaryMask* mask, Resources& r, std::stop_token stop) {
    return airbrush_texture_detail::mean(image, profiles, radius, white, mask, {0, 0, image.width, image.height},
                                         airbrush_texture_detail::MeanSource::Profiles, {r.storage, r.work}, stop);
}
Bytes raw_offscreen(const Raster& image, Resources& r, std::stop_token stop) {
    return airbrush_texture_detail::raw_offscreen(image, {r.storage, r.work}, stop);
}
Raster dilate_twice(const Raster& image, Resources& r, std::stop_token stop) {
    return airbrush_texture_detail::dilate_twice(image, {0, 0, image.width, image.height}, {r.storage, r.work}, stop);
}
std::size_t vector_airbrush(Layer& owner, std::size_t plane, const std::vector<Pixel>& profiles, int radius,
                            Resources& resources, std::stop_token stop) {
    if (owner.planes[plane].common.resolution != numeric_detail::binary64(owner.common.resolution * 16))
        throw std::invalid_argument("Batch vector AirBrush requires native16x Paint-plane DPI");
    auto a = decode_vector_paint_archive(owner);
    resources.count(a);
    vector_fill_detail::validate_paint_owners(a, owner, {resources.work, stop});
    const vector_material_detail::PaintLists lists(owner.planes[plane]);
    std::map<int, int> faces;
    for (int id : lists.ids[0]) {
        const auto& face = record(a.faces, id).value;
        if (!faces.emplace(face.region, id).second)
            throw std::invalid_argument("Batch AirBrush competing Region Face");
    }
    const auto class_of = [&](int region) {
        const auto f = faces.find(region);
        if (f != faces.end()) {
            const auto& face = record(a.faces, f->second).value;
            if (!(face.flags & 1))
                return profiles.size();
            const auto p = unpack_plane_split_pff_color(face.color);
            return std::size_t(std::ranges::find(profiles, p) - profiles.begin());
        }
        const Pixel empty;
        return std::size_t(std::ranges::find(profiles, empty) - profiles.begin());
    };
    std::vector<int> selected;
    VectorBounds raw;
    for (int id : a.border.regions) {
        poll(stop);
        const auto& region = record(a.regions, id).value;
        if (region.outer.members.empty())
            continue;
        const auto color = class_of(id);
        if (color == profiles.size())
            continue;
        bool adjacent{};
        const auto inspect = [&](const VectorArchiveLoop& loop) {
            for (auto member : loop.members) {
                const auto& m = record(a.base.models, member.model).value;
                for (int side = 0; side < 2; ++side)
                    if (m.targets[side] >= 0) {
                        const int other =
                            m.target_kinds[side] ? m.targets[side] : record(a.loops, m.targets[side]).value.region;
                        if (other != id) {
                            const auto c = class_of(other);
                            if (c != profiles.size() && c != color)
                                adjacent = true;
                        }
                    }
            }
        };
        inspect(region.outer);
        for (int hole : region.holes)
            inspect(record(a.loops, hole).value);
        if (adjacent) {
            selected.push_back(id);
            unite(raw, region.outer.archived_bounds);
        }
    }
    if (selected.empty())
        return 0;
    const int width = owner.common.width, height = owner.common.height, depth = owner.common.depth;
    if (width < 1 || height < 1 || (depth != 32 && depth != 64) || owner.common.resolution <= 0 ||
        !std::isfinite(owner.common.resolution))
        throw std::invalid_argument("Invalid Batch AirBrush vector page");
    const auto pixels = std::uint64_t(width) * height;
    charge(resources.work, pixels * 4, retas::capacity::counter, "Batch vector AirBrush output limit");
    charge(resources.storage, pixels * (depth / 8 + 1) + 65536 * sizeof(Pixel), retas::capacity::bytes,
           "Batch vector AirBrush storage limit");
    auto projections = vector_archive_detail::project_paint_regions(a, owner);
    std::vector<vector_render_detail::FaceOccurrence> occurrences;
    for (auto& projection : projections)
        if (std::ranges::find(selected, projection.region_index) != selected.end()) {
            auto& g = projection.region;
            g.geometry.material_flags = 1;
            g.geometry.color = pack_plane_split_pff_color(profiles[class_of(projection.region_index)]);
            occurrences.push_back({&g.geometry, g.region_bounds, g.region_bounds, g.model_bounds, g.loop_bounds, {}});
        }
    const VectorBounds q{std::clamp(raw.left / 16 - 1, 0, width), std::clamp(raw.top / 16 - 1, 0, height),
                         std::clamp(raw.right / 16 + 1, 0, width), std::clamp(raw.bottom / 16 + 1, 0, height)};
    const VectorRenderContext context{width, height, depth, owner.common.resolution, 16, {0, 0}, q, 1};
    auto programs = vector_render_detail::prepare_shape_face_programs(occurrences, context,
                                                                      {resources.storage, resources.work}, stop);
    vector_render_detail::complete_face_programs(programs, stop);
    resources.storage = programs.costs.storage;
    resources.work = programs.costs.work;
    Raster image(width, height, depth, owner.common.resolution);
    BinaryMask mask(width, height);
    vector_probe_detail::PaintGraph graph(a, {resources.work, stop});
    const auto blocks = vector_render_detail::face_program_blocks(programs);
    for (std::size_t i = 0; i < occurrences.size(); ++i)
        for (const auto block : blocks) {
            if (!vector_render_detail::face_program_has_block(programs, i, block))
                continue;
            const auto stride = block.right - block.left;
            std::vector<Pixel> tile(std::size_t(stride) * (block.bottom - block.top));
            for (int y = block.top; y < block.bottom; ++y)
                for (int x = block.left; x < block.right; ++x)
                    tile[std::size_t(y - block.top) * stride + x - block.left] = image.pixel(x, y);
            if (vector_render_detail::paint_shape_face_program(programs, i, block, tile, context, stop, true))
                for (int y = block.top; y < block.bottom; ++y)
                    for (int x = block.left; x < block.right; ++x)
                        image.set_pixel(x, y, tile[std::size_t(y - block.top) * stride + x - block.left]);
        }
    for (int id : selected)
        graph.stencil_into(record(a.regions, id).value, q, 16, {0, 0},
                           numeric_detail::binary64(owner.common.resolution * 16), mask, resources.storage,
                           {resources.work, stop});
    const auto changed =
        restricted_mean(image, profiles, radius, owner.planes[plane].common.opacity_mode == 5, &mask, resources, stop);
    image = dilate_twice(image, resources, stop);
    const auto halo = radius + 2;
    const int left = std::clamp(raw.left / 16 - halo, 0, width), top = std::clamp(raw.top / 16 - halo, 0, height),
              right = std::clamp(raw.right / 16 + halo, 0, width),
              bottom = std::clamp(raw.bottom / 16 + halo, 0, height);
    if (left >= right || top >= bottom)
        return changed;
    Raster texture(right - left, bottom - top, depth, owner.common.resolution);
    for (int y = top; y < bottom; ++y) {
        poll(stop);
        for (int x = left; x < right; ++x)
            texture.set_pixel(x - left, y - top, image.pixel(x, y));
    }
    Editor edit(a.base, &a, owner, BorderOwnerTag{}, resources.wire, resources.nodes, resources.references,
                resources.storage, resources.work, stop);
    Integrator integrator(edit);
    VectorArchiveTexture material;
    material.offscreen = raw_offscreen(texture, resources, stop);
    material.flags = 0x12;
    material.origin_x = left * 16;
    material.origin_y = top * 16;
    material.scale_x_bits = material.scale_y_bits = std::bit_cast<std::uint32_t>(16.0f);
    const auto id = integrator.create_material(11, plane, encode_vector_texture(material));
    for (int region : selected) {
        const auto existing = faces.find(region);
        if (existing == faces.end())
            integrator.create_face(plane, region, {region, 4, 0, id});
        else
            integrator.replace_face_texture(existing->second, id);
    }
    integrator.publish();
    store_vector_paint_archive(owner, a);
    return changed;
}
}  // namespace
bool split_vector(Layer& owner, const PlaneSplitSettings& settings, std::stop_token stop,
                  std::array<std::uint64_t, 2>* cumulative) {
    Resources r(owner, stop, cumulative);
    const auto before = owner.specific;
    std::vector<Bytes> planes;
    for (const auto& p : owner.planes)
        planes.push_back(p.specific);
    if (owner.family == 0x22100000u || owner.family == 0x24400000u) {
        auto a = decode_vector_line_archive(owner);
        r.count(a);
        split_lines(a, nullptr, owner, settings, r, stop);
        owner.specific = encode_vector_line_archive(a);
    } else if (owner.family == 0x21200000u || owner.family == 0x20800000u) {
        auto a = decode_vector_paint_archive(owner);
        r.count(a);
        vector_fill_detail::validate_paint_owners(a, owner, {r.work, stop});
        split_lines(a.base, &a, owner, settings, r, stop);
        r.count(a);
        {
            Editor editor(a.base, &a, owner, BorderOwnerTag{}, r.wire, r.nodes, r.references, r.storage, r.work, stop);
            Integrator context(editor);
            for (std::size_t p = 0; p < owner.planes.size(); ++p)
                if (paint(owner.planes[p].family)) {
                    const vector_material_detail::PaintLists lists(owner.planes[p]);
                    for (int id : lists.ids[0]) {
                        editor.budget.charge();
                        const auto face = editor.value(a.faces, id);
                        const bool keep = (face.flags & 1) ? listed(unpack_plane_split_pff_color(face.color), settings)
                                                           : settings.other_colors != 0;
                        if (!keep)
                            context.erase_face(id);
                        else if (settings.specify_color_enabled)
                            context.replace_face_solid(id, pack_plane_split_pff_color(settings.specify_color), false);
                    }
                }
            context.publish();
        }
        // 5C2170 walks forward Border membership. Its visited set contains
        // only returned survivors, independently of the pending-set worker.
        const auto ordered = a.border.regions;
        std::set<int> visited;
        for (int id : ordered) {
            poll(stop);
            if (visited.contains(id) ||
                std::ranges::find(a.regions, id, &VectorPoolRecord<VectorArchiveRegion>::index) == a.regions.end())
                continue;
            const auto result = vector_fill_detail::materialize_region(a, owner, id, r.wire, r.nodes, r.references,
                                                                       r.storage, {r.work, stop});
            if (result.region >= 0)
                visited.insert(result.region);
        }
        store_vector_paint_archive(owner, a);
    } else
        throw std::invalid_argument("Unsupported native Batch Split vector owner");
    poll(stop);
    if (owner.specific != before)
        return true;
    for (std::size_t i = 0; i < planes.size(); ++i)
        if (owner.planes[i].specific != planes[i])
            return true;
    return false;
}
std::size_t airbrush(Layer& owner, const BatchOperationItem& item, std::stop_token stop,
                     std::array<std::uint64_t, 2>* cumulative) {
    Resources resources(owner, stop, cumulative);
    const Values values{item.parameters};
    const auto count = values.integer("ListSize");
    std::size_t changed{};
    for (int row = 0; row < count; ++row) {
        poll(stop);
        const auto suffix = "-" + std::to_string(row);
        if (!values.integer("Done" + suffix))
            continue;
        const auto color_count = values.integer("ColorNum" + suffix);
        if (color_count <= 1)
            continue;
        std::vector<std::uint64_t> distinct;
        for (int c = 0; c < color_count; ++c) {
            const auto raw = values.color("Color" + suffix + "-" + std::to_string(c));
            if (std::ranges::find(distinct, raw) == distinct.end())
                distinct.push_back(raw);
        }
        if (distinct.size() < 2)
            continue;
        const double physical = values.real("EffectSizeMm" + suffix);
        const auto radius =
            values.integer("UseMm")
                ? legacy_rt_double_to_int(numeric_detail::binary64(
                      numeric_detail::binary64(physical * owner.common.resolution) * 0.03937007874015748))
                : std::optional<std::int32_t>{values.integer("EffectSizePx" + suffix)};
        if (!radius || *radius < 0 || *radius > 4096)
            throw std::invalid_argument("Batch AirBrush radius exceeds0..4096");
        for (std::size_t p = 0; p < owner.planes.size(); ++p) {
            auto& plane = owner.planes[p];
            if (!plane.common.flags[1])
                continue;
            std::vector<Pixel> profiles;
            for (auto raw : distinct) {
                auto color = unpack_plane_split_pff_color(raw);
                if (plane.common.opacity_mode == 5 && color.r == 65535 && color.g == 65535 && color.b == 65535)
                    color.a = 0;
                if (std::ranges::find(profiles, color) == profiles.end())
                    profiles.push_back(color);
            }
            if (profiles.size() < 2)
                continue;
            if (plane.raster) {
                if (plane.opaque)
                    throw std::invalid_argument("Batch AirBrush raster is opaque");
                changed += restricted_mean(*plane.raster, profiles, *radius, plane.common.opacity_mode == 5, nullptr,
                                           resources, stop);
                plane.pixels_changed = true;
                plane.raster_modified = true;
            } else if (paint(plane.family))
                changed += vector_airbrush(owner, p, profiles, *radius, resources, stop);
        }
    }
    poll(stop);
    return changed;
}
}  // namespace retas::batch_columns_detail
