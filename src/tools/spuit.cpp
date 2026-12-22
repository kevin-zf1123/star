#include "retas/capacity.hpp"
#include "retas/spuit.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include "retas/vector_face_archive.hpp"
#include "../vector/edit/vector_fill_boundary.hpp"
#include "../vector/geometry/vector_curve_query.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_extension_archive.hpp"
#include "retas/numeric.hpp"
#include <bit>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
namespace retas {
namespace {
SpuitSample rejected(const char* message) {
    return {{}, message};
}
bool white(Pixel p) {
    return p.r == 65535 && p.g == 65535 && p.b == 65535;
}
Pixel unpack(std::uint64_t color) {
    return {std::uint16_t(color), std::uint16_t(color >> 16), std::uint16_t(color >> 32), std::uint16_t(color >> 48)};
}
template <class T> const T& record(const std::vector<VectorPoolRecord<T>>& pool, int id) {
    const auto found = std::ranges::find(pool, id, &VectorPoolRecord<T>::index);
    if (found == pool.end())
        throw std::invalid_argument("Spuit references a dead vector material");
    return found->value;
}
Pixel material_color(const VectorPaintArchive& archive, const VectorArchiveFace& face, int x, int y,
                     vector_probe_detail::Budget budget) {
    if (face.flags & 1)
        return unpack(face.color);
    if (face.flags & 2) {
        if (face.material < 0)
            throw std::invalid_argument("Spuit active gradation is missing");
        const auto leaf = decode_vector_gradation(record(archive.gradations, face.material));
        auto material = std::make_shared<VectorGradationMaterial>();
        material->flags = leaf.flags;
        material->start_x = leaf.start_x;
        material->start_y = leaf.start_y;
        material->end_x = leaf.end_x;
        material->end_y = leaf.end_y;
        material->minor_ratio_bits = leaf.minor_ratio_bits;
        for (auto id : leaf.stops) {
            budget.charge(archive.gradnodes.size() + 1);
            const auto node = decode_vector_gradnode(record(archive.gradnodes, id));
            material->stops.push_back({node.color, node.position_bits});
        }
        return VectorGradationSampler(material).sample(x, y);
    }
    if (face.material < 0)
        throw std::invalid_argument("Spuit active texture is missing");
    const auto leaf = decode_vector_texture(record(archive.textures, face.material));
    if (leaf.offscreen.empty())
        return {0x7fff, 0x7fff, 0x7fff, 0xffff};
    Reader image(leaf.offscreen);
    VectorTextureMaterial material;
    material.flags = leaf.flags;
    material.origin_x = leaf.origin_x;
    material.origin_y = leaf.origin_y;
    material.scale_x_bits = leaf.scale_x_bits;
    material.scale_y_bits = leaf.scale_y_bits;
    material.rotation_bits = leaf.rotation_bits;
    material.shear_x_bits = leaf.shear_x_bits;
    // A framed empty offscreen is the native null-image texture.
    if (image.remaining() == 4 && image.u32() == 0)
        return {0x7fff, 0x7fff, 0x7fff, 0xffff};
    material.image = decode_offscreen(image);
    return VectorTextureSampler(material).sample(x, y);
}
bool contains(VectorBounds b, VectorFaceVertex p) {
    return p.x >= b.left && p.y >= b.top && p.x < b.right && p.y < b.bottom;
}
int integer(std::int64_t v) {
    if (v < INT32_MIN || v > INT32_MAX)
        throw std::invalid_argument("Spuit native bounds exceed int32");
    return int(v);
}
float scalar(std::uint32_t bits) {
    const auto v = std::bit_cast<float>(bits);
    if (!std::isfinite(v))
        throw std::invalid_argument("Spuit native width is nonfinite");
    return v;
}
void include(VectorBounds& b, VectorFaceVertex p) {
    b.left = std::min(b.left, p.x);
    b.top = std::min(b.top, p.y);
    b.right = std::max(b.right, integer(std::int64_t(p.x) + 1));
    b.bottom = std::max(b.bottom, integer(std::int64_t(p.y) + 1));
}
void cp_bounds(VectorBounds& b, const VectorCrosspoint& cp) {
    const auto point = [&](int at) {
        return VectorFaceVertex{std::bit_cast<std::int32_t>(cp.words[at]),
                                std::bit_cast<std::int32_t>(cp.words[at + 1])};
    };
    include(b, point(4));
    include(b, point(12));
    if (cp.words[0] == 2)
        include(b, point(6));
    if (cp.words[1] == 2)
        include(b, point(10));
    if (cp.words[0] == 1 || cp.words[0] == 2 || cp.words[0] == 4 || cp.words[1] == 1 || cp.words[1] == 2 ||
        cp.words[1] == 4)
        include(b, point(8));
}
double width_scale(const VectorLineArchive& base, const VectorSubcurve& sub, float t) {
    if (sub.scales.empty())
        return 1;
    const auto scale = [&](std::size_t i) { return scalar(record(base.scales, sub.scales[i]).scale_bits); };
    if (t <= 0)
        return scale(0);
    if (t >= 1)
        return scale(sub.scales.size() - 1);
    const auto parameter = [&](std::size_t i) {
        return i == 0                       ? 0.f
               : i + 1 == sub.scales.size() ? 1.f
                                            : scalar(record(base.scales, sub.scales[i]).parameter_bits);
    };
    for (std::size_t i = 1; i < sub.scales.size(); ++i)
        if (parameter(i) > t) {
            const auto left = parameter(i - 1), right = parameter(i);
            if (left == right)
                return 1;
            return numeric_detail::binary64(
                numeric_detail::binary64(
                    numeric_detail::binary64(numeric_detail::binary64(double(right) - t) * scale(i - 1)) +
                    numeric_detail::binary64(numeric_detail::binary64(double(t) - left) * scale(i))) /
                numeric_detail::binary64(double(right) - left));
        }
    return 1;
}
bool line_contains(const VectorLineArchive& base, const VectorLine& line, VectorFaceVertex point,
                   vector_probe_detail::Budget budget) {
    if (!contains(line.archived_bounds, point))
        return false;
    vector_probe_detail::Graph graph(base, budget);
    const double half = scalar(line.half_width_bits);
    if (half < 0)
        throw std::invalid_argument("Spuit native width is negative");
    for (const auto member : line.members) {
        budget.charge(base.models.size() + 1);
        const auto& model = *graph.models.at(member.model);
        if (!contains({model.scalars[4], model.scalars[5], model.scalars[6], model.scalars[7]}, point))
            continue;
        for (int id : model.subcurves) {
            budget.charge();
            const auto& sub = *graph.subcurves.at(id);
            const auto curve = graph.curve(model, sub, budget);
            VectorBounds gate{curve.start.x, curve.start.y, integer(std::int64_t(curve.start.x) + 1),
                              integer(std::int64_t(curve.start.y) + 1)};
            include(gate, curve.end);
            if (!curve.linear)
                include(gate, curve.control);
            double maximum = model.flags & 2 ? 1 : 0;
            if (!(model.flags & 2))
                for (int node : sub.scales) {
                    budget.charge(base.scales.size() + 1);
                    maximum = std::max(maximum, double(scalar(record(base.scales, node).scale_bits)));
                }
            const auto amount = std::trunc(numeric_detail::binary64(half * maximum));
            if (!std::isfinite(amount) || amount < 0 || amount > INT32_MAX - 1)
                throw std::invalid_argument("Spuit native width exceeds bounded raw domain");
            const auto radius = int(amount);
            const auto inflate = integer(std::int64_t(radius) + 1);
            gate = {integer(std::int64_t(gate.left) - inflate), integer(std::int64_t(gate.top) - inflate),
                    integer(std::int64_t(gate.right) + inflate), integer(std::int64_t(gate.bottom) + inflate)};
            if (id == model.subcurves.front() && model.crosspoints[0] >= 0)
                cp_bounds(gate, record(base.crosspoints, model.crosspoints[0]));
            if (id == model.subcurves.back() && model.crosspoints[1] >= 0)
                cp_bounds(gate, record(base.crosspoints, model.crosspoints[1]));
            if (!contains(gate, point))
                continue;
            const auto nearest = vector_query_detail::nearest(curve, point, budget);
            const auto scale = model.flags & 2 ? 1.f : width_scale(base, sub, nearest.parameter);
            const auto dx = double(std::int64_t(point.x) - nearest.point.x),
                       dy = double(std::int64_t(point.y) - nearest.point.y);
            if (std::sqrt(numeric_detail::binary64(dx * dx + dy * dy)) > numeric_detail::binary64(half * scale))
                continue;
            const auto forward = [&](VectorFaceVertex endpoint) {
                return numeric_detail::binary64(
                           double(std::int64_t(curve.control.x) - endpoint.x) * (std::int64_t(point.x) - endpoint.x) +
                           double(std::int64_t(curve.control.y) - endpoint.y) * (std::int64_t(point.y) - endpoint.y)) >
                       0;
            };
            if (nearest.parameter == 0 && !forward(curve.start))
                continue;
            if (nearest.parameter == 1 && !forward(curve.end))
                continue;
            return true;
        }
    }
    return false;
}
void shape_owners(const Layer& layer, const VectorShapeArchive& archive, vector_probe_detail::Budget budget) {
    std::array<std::set<int>, 8> owned;
    const auto claim = [&](const auto& ids, const auto& pool, int slot) {
        for (int id : ids) {
            budget.charge(pool.size() + 1);
            if (id < 0 ||
                std::ranges::find(pool, id, &std::remove_cvref_t<decltype(pool)>::value_type::index) == pool.end() ||
                !owned[slot].insert(id).second)
                throw std::invalid_argument("Spuit Shape has dead or competing intrusive owners");
        }
    };
    const auto& paint = archive.paint;
    const auto& base = paint.base;
    claim(paint.border.vertices, base.vertices, 0);
    claim(paint.border.models, base.models, 1);
    claim(paint.border.regions, paint.regions, 3);
    for (const auto& plane : layer.planes) {
        if (plane.opaque || plane.raster)
            throw std::invalid_argument("Spuit Shape has an opaque or raster child");
        VectorExtensionPlaneReferences refs;
        if (plane.family == 0x40000002)
            refs = vector_extension_plane_references(plane);
        else if (plane.family == 0x21110001 || plane.family == 0x21120001 || plane.family == 0x21210001 ||
                 plane.family == 0x21220001) {
            auto topology = vector_line_plane_topology(plane);
            refs.vertices = std::move(topology.vertices);
            refs.models = std::move(topology.models);
            refs.lines = std::move(topology.lines);
        } else if (plane.family == 0x22100001 || plane.family == 0x22100002) {
            Reader reader(plane.specific);
            const auto list = [&] {
                const auto n = reader.i32();
                reader.require_count(n, 4, retas::capacity::count);
                std::vector<int> values;
                for (int i = 0; i < n; ++i)
                    values.push_back(reader.i32());
                return values;
            };
            refs.faces = list();
            refs.gradations = list();
            refs.textures = list();
        } else
            throw std::invalid_argument("Spuit Shape companion family is unsupported");
        claim(refs.vertices, base.vertices, 0);
        claim(refs.models, base.models, 1);
        claim(refs.lines, base.lines, 2);
        claim(refs.regions, paint.regions, 3);
        claim(refs.faces, paint.faces, 4);
        claim(refs.gradations, paint.gradations, 5);
        claim(refs.textures, paint.textures, 6);
        claim(refs.extensions, archive.shapes, 7);
    }
}
SpuitSample vector_color(const Layer& layer, const Plane& plane, int x, int y, bool anti_alias) {
    try {
        std::uint64_t bytes = layer.specific.size();
        if (layer.planes.size() > retas::capacity::count)
            throw std::invalid_argument("Spuit vector child count exceeds limit");
        for (const auto& child : layer.planes) {
            if (child.specific.size() > retas::capacity::section ||
                bytes > retas::capacity::section - child.specific.size())
                throw std::invalid_argument("Spuit vector envelope exceeds wire limit");
            bytes += child.specific.size();
        }
        std::uint64_t work{};
        vector_probe_detail::Budget budget{work, {}};
        const VectorFaceVertex point{x, y};
        if (plane.family == 0x22100001 || plane.family == 0x22100002) {
            const auto archive = decode_vector_paint_archive(layer);
            vector_fill_detail::validate_paint_owners(archive, layer, budget);
            Reader list(plane.specific);
            const auto n = list.i32();
            list.require_count(n, 4, retas::capacity::count);
            for (int i = 0; i < n; ++i) {
                budget.charge(archive.faces.size() + 1);
                const auto& face = record(archive.faces, list.i32());
                if (vector_fill_detail::region_contains(archive, face.region, point, budget))
                    return {material_color(archive, face, x, y, budget), {}};
            }
            return {};
        }
        if (plane.family == 0x40000002) {
            const auto archive = decode_vector_shape_archive(layer);
            shape_owners(layer, archive, budget);
            auto ids = vector_extension_plane_references(plane).extensions;
            if (!anti_alias)
                std::ranges::reverse(ids);
            for (int id : ids) {
                budget.charge(archive.shapes.size() + 1);
                const auto& shape = record(archive.shapes, id);
                const auto gate = shape.line >= 0 ? record(archive.paint.base.lines, shape.line).archived_bounds
                                  : shape.region >= 0
                                      ? record(archive.paint.regions, shape.region).outer.archived_bounds
                                      : VectorBounds{};
                if (!contains(gate, point))
                    continue;
                if (shape.line >= 0) {
                    const auto& line = record(archive.paint.base.lines, shape.line);
                    if (line_contains(archive.paint.base, line, point, budget))
                        return {unpack(line.color), {}};
                }
                if (shape.region >= 0) {
                    const auto& region = record(archive.paint.regions, shape.region);
                    if (!region.faces.empty() && region.faces.front() >= 0) {
                        const auto& face = record(archive.paint.faces, region.faces.front());
                        if (vector_fill_detail::region_contains(archive.paint, face.region, point, budget))
                            return {material_color(archive.paint, face, x, y, budget), {}};
                    }
                }
            }
            return {};
        }
        VectorLineArchive base;
        if (layer.family == 0x21200000 || layer.family == 0x20800000)
            base = decode_vector_paint_archive(layer).base;
        else if (layer.family == 0x40002000)
            base = decode_vector_shape_archive(layer).paint.base;
        else if (layer.family == 0x40004000)
            base = decode_vector_ruler_archive(layer).base;
        else
            base = decode_vector_line_archive(layer);
        const auto index = std::size_t(&plane - layer.planes.data());
        auto ids = validated_vector_plane_line_references(layer, index);
        if (!anti_alias)
            std::ranges::reverse(ids);
        for (int id : ids) {
            budget.charge(base.lines.size() + 1);
            const auto& line = record(base.lines, id);
            if (line_contains(base, line, point, budget))
                return {unpack(line.color), {}};
        }
        return {};
    } catch (const std::exception& e) {
        return {{}, e.what()};
    }
}
SpuitSample plane_color(const Layer& layer, const Plane& plane, Point point, bool anti_alias) {
    const auto family = plane.family & 0xf0000000u;
    if ((family == 0x20000000u &&
         (plane.family == 0x22100001u || plane.family == 0x22100002u || plane.family == 0x21110001u ||
          plane.family == 0x21120001u || plane.family == 0x21210001u || plane.family == 0x21220001u)) ||
        plane.family == 0x40000002u) {
        if (layer.opaque || plane.opaque || !std::isfinite(layer.common.resolution) || layer.common.resolution <= 0 ||
            !std::isfinite(plane.common.resolution) || plane.common.resolution <= 0)
            return rejected("取色矢量目标无效。");
        const double ratio = plane.common.resolution / layer.common.resolution;
        const auto x = std::trunc((point.x - layer.common.x) * ratio),
                   y = std::trunc((point.y - layer.common.y) * ratio);
        if (!std::isfinite(x) || !std::isfinite(y) || x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX)
            return rejected("取色坐标无效。");
        return vector_color(layer, plane, int(x), int(y), anti_alias);
    }
    if (family != 0x10000000u) {
        if (family == 0x20000000u || plane.family == 0x40000002u)
            return rejected("当前平面的矢量／形状取色尚未实现。");
        return {};
    }
    if (layer.opaque || plane.opaque || !plane.raster || !raster_stroke_surface_supported(*plane.raster))
        return rejected("取色需要已恢复的 canonical 光栅平面。");
    const auto& raster = *plane.raster;
    if (!std::isfinite(layer.common.resolution) || layer.common.resolution <= 0 ||
        !std::isfinite(plane.common.resolution) || plane.common.resolution <= 0 ||
        raster.resolution != plane.common.resolution)
        return rejected("取色目标的分辨率无效或与像素数据不一致。");
    const double ratio = plane.common.resolution / layer.common.resolution;
    // The native Spuit mapper subtracts only the layer position. The plane's
    // own stored position does not participate in this coordinate mapping.
    const double x = std::trunc((point.x - layer.common.x) * ratio);
    const double y = std::trunc((point.y - layer.common.y) * ratio);
    if (!std::isfinite(x) || !std::isfinite(y))
        return rejected("取色坐标无效。");
    if (x < 0 || y < 0 || x >= raster.width || y >= raster.height)
        return {};
    // 56E3EB dispatches Get64BitColor for every native offscreen depth.
    // Packed gray/coverage formats must use that reader, not Raster::pixel's
    // normalized storage-word interpretation.
    auto color = raster_stroke_surface_pixel(raster, int(x), int(y));
    // sub_56E300 rejects pure white for every raster family, independently
    // of opacity mode. Main Line's 0x11110001 forces accepted alpha to 0xffff.
    if (!color.a || white(color))
        return {};
    if (plane.family == 0x11110001u)
        color.a = 65535;
    return {color, {}};
}
}  // namespace
SpuitSample sample_spuit_planes(const DocumentData& document, SpuitSource source, Point point, bool use_alpha,
                                bool anti_alias) {
    if (!std::isfinite(point.x) || !std::isfinite(point.y))
        return rejected("取色坐标无效。");
    if (source != SpuitSource::TopmostPlane && source != SpuitSource::SelectedPlane)
        return rejected("此取色来源需要独立的视图适配器。");
    const auto* current = document.active_plane();
    if (source == SpuitSource::SelectedPlane) {
        if (!current || document.current_layer < 0 || document.current_layer >= int(document.layers.size()))
            return rejected("没有可取色的当前平面。");
        if ((current->family & 0xf0000000u) == 0x40000000u && current->family != 0x40000002u)
            return rejected("当前辅助平面不支持所选取色来源。");
        const auto result =
            plane_color(document.layers[std::size_t(document.current_layer)], *current, point, anti_alias);
        if (result.color || !result.error.empty())
            return result;
    } else {
        for (auto layer = document.layers.rbegin(); layer != document.layers.rend(); ++layer) {
            if (!layer->common.flags[1])
                continue;
            if (layer->opaque)
                return rejected("顶层包含尚未恢复的图层，无法确定取样颜色。");
            for (auto plane = layer->planes.rbegin(); plane != layer->planes.rend(); ++plane) {
                if (!plane->common.flags[1])
                    continue;
                const auto result = plane_color(*layer, *plane, point, anti_alias);
                if (result.color || !result.error.empty())
                    return result;
            }
        }
    }
    // sub_56EC00 uses the active plane's white-key mode for the common
    // fallback even when the selected source was the whole visible stack.
    return {(!use_alpha || (current && current->common.opacity_mode == 5)) ? Pixel::rgba8(255, 255, 255)
                                                                           : Pixel{0, 0, 0, 0},
            {}};
}
}  // namespace retas
