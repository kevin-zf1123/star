#include "vector_temporary_coordinates.hpp"
#include "retas/raster_stroke_session.hpp"
#include <algorithm>

namespace retas::vector_temporary_detail {
std::shared_ptr<const AttachedTemporaryLayers> cleared(const Document& doc, const CommonElement& geometry, int depth,
                                                       bool clear_raster) {
    // The separate TempRaster has its own geometry. Its bootstrap size is the page.
    const auto existing = doc.attached_temporary_layers();
    auto layer_set =
        make_attached_temporary_layers(doc.data.base.width(), doc.data.base.height(), doc.data.base.dpi, depth);
    if (existing && existing->raster)
        layer_set.raster = existing->raster;
    if (clear_raster && layer_set.raster) {
        auto& raster = *layer_set.raster;
        raster.common.flags[1] = 0;
        for (auto& p : raster.planes)
            if (p.raster)
                p.raster->tiles.clear();
    }
    auto& temp = *layer_set.vector;
    if (existing && existing->vector) {
        const auto& previous = *existing->vector;
        temp.common = previous.common;
        for (auto& p : temp.planes) {
            const auto match = std::ranges::find(previous.planes, p.family, &Plane::family);
            if (match != previous.planes.end())
                p.common.runtime_identity = match->common.runtime_identity;
        }
    }
    temp.common.width = geometry.width;
    temp.common.height = geometry.height;
    temp.common.resolution = geometry.resolution;
    temp.common.x = geometry.x;
    temp.common.y = geometry.y;
    temp.common.depth = depth;
    temp.common.flags[1] = 0;
    temp.planes.front().common.resolution = numeric_detail::binary64(geometry.resolution * 16);
    auto& detail = temp.planes.back();
    detail.common.width = geometry.width * 8;
    detail.common.height = geometry.height * 8;
    detail.common.resolution = numeric_detail::binary64(geometry.resolution * 8);
    detail.raster->width = detail.common.width;
    detail.raster->height = detail.common.height;
    detail.raster->resolution = detail.common.resolution;
    return std::make_shared<AttachedTemporaryLayers>(std::move(layer_set));
}
std::shared_ptr<const AttachedTemporaryLayers> held(const AttachedTemporaryLayers& clear,
                                                    std::shared_ptr<const Raster> bitmap, const Layer* drawing) {
    auto out = std::make_shared<AttachedTemporaryLayers>(clear);
    auto& temp = out->vector.value();
    if (!bitmap || bitmap->width != temp.common.width || bitmap->height != temp.common.height ||
        bitmap->depth != temp.common.depth || bitmap->resolution != temp.common.resolution)
        throw std::invalid_argument("Held drawing bitmap does not match its attachment");
    out->vector_main_bitmap = std::move(bitmap);
    if (drawing) {
        temp.specific = drawing->specific;
        temp.planes.front().specific = drawing->planes.front().specific;
        temp.runtime_vector_high_water = drawing->runtime_vector_high_water;
    }
    temp.common.flags[1] = 1;
    return out;
}

}  // namespace retas::vector_temporary_detail
