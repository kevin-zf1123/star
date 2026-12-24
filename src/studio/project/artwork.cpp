#include "retas/studio/artwork.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../drawing_planes.hpp"
#include "../../document/layer_groups.hpp"
#include <algorithm>

namespace retas::studio {
void resolve_drawing_inks(Layer& layer) {
    if (layer.opaque || (layer.family != 0x22100000 && layer.family != 0x24400000))
        return;
    for (const auto& plane : layer.planes) {
        if (plane.opaque || !plane.common.flags[1] || (plane.family != 0x21210001 && plane.family != 0x21220001))
            continue;
        auto lines = vector_line_plane_references(plane);
        // A drawing mask supplies coverage. Neither archived alpha field
        // supplies opacity. Paint and temporary owners keep per-line ink.
        if (!lines.empty())
            set_vector_layer_line_colors(layer, lines, plane.common.color | 0xffff000000000000ull);
    }
}

ArtTargets selected_art(const DocumentData& data, const ArtChecks& marked, ArtUse purpose) {
    ArtTargets targets;
    if (data.unrestored_external_content)
        return targets;
    std::optional<folders::Tree> tree;
    if (!marked.groups.empty())
        tree.emplace(data);
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        const auto& layer = data.layers[i];
        const auto id = layer.common.runtime_identity;
        const bool current = std::size_t(data.current_layer) == i;
        bool whole = marked.layers.contains(id);
        if (!whole && tree && layer.appearance.group)
            for (auto group : tree->ancestors(layer.appearance.group))
                if (marked.groups.contains(group)) {
                    whole = true;
                    break;
                }
        if (layer.opaque || !layer.common.flags[1] || !layer.common.opacity || !layer.appearance.visible() ||
            (purpose != ArtUse::Clipboard && (layer.common.flags[0] || layer.appearance.group_locked)))
            continue;
        if ((purpose == ArtUse::Warp || purpose == ArtUse::Transform) && layer.common.resolution != data.base.dpi)
            continue;
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            const auto& plane = layer.planes[j];
            if (marked.empty()) {
                if (!current || int(j) != layer.current_plane)
                    continue;
            } else if (!whole && !marked.planes.contains({id, plane.common.runtime_identity}))
                continue;
            if (plane.opaque || !plane.common.flags[1] || !plane.common.opacity ||
                (purpose != ArtUse::Clipboard && plane.common.flags[0]))
                continue;
            if (purpose != ArtUse::Clipboard && layer.appearance.lock_alpha &&
                (purpose != ArtUse::Warp || !plane.raster))
                continue;
            if (purpose == ArtUse::Transform || purpose == ArtUse::Warp) {
                auto vector = data.dga && !plane.raster && (layer.family == 0x22100000 || layer.family == 0x24400000) &&
                              (plane.family == 0x21210001 || plane.family == 0x21220001);
                auto pixels = plane.raster && plane.raster->can_edit() && plane.raster->resolution == data.base.dpi;
                if (!vector && !pixels && (layer.appearance.lock_alpha || !line_bitmap_scale(layer, plane)))
                    continue;
            }
            targets[i].push_back(j);
        }
    }
    return targets;
}
void mark_art(DocumentData& data, const ArtTargets& targets) {
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        auto& layer = data.layers[i];
        auto it = targets.find(i);
        layer.common.flags[2] = it != targets.end();
        for (std::size_t j = 0; j < layer.planes.size(); ++j)
            layer.planes[j].common.flags[2] =
                it != targets.end() && std::ranges::find(it->second, j) != it->second.end();
    }
}
void restore_art_marks(DocumentData& data, const DocumentData& before) {
    if (data.layers.size() != before.layers.size())
        return;
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        auto& after = data.layers[i];
        auto& prior = before.layers[i];
        if (after.planes.size() != prior.planes.size())
            continue;
        after.common.flags[2] = prior.common.flags[2];
        for (std::size_t j = 0; j < after.planes.size(); ++j)
            after.planes[j].common.flags[2] = prior.planes[j].common.flags[2];
    }
}
}  // namespace retas::studio
