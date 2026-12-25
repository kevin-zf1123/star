#pragma once
#include "retas/document.hpp"
#include "retas/studio/process.hpp"
#include "object_targets.hpp"

namespace retas::studio {
inline unsigned object_type(const Layer& layer, const Plane& plane) {
    using Role = LayerAppearance::Purpose;
    if (plane.family == 0x40000004)
        return objects::text;
    if (layer.image_material())
        return objects::image;
    switch (layer.appearance.purpose) {
    case Role::Balloon:
        return objects::balloon;
    case Role::Frame:
        return objects::frame;
    case Role::Gradient:
        return objects::gradient;
    case Role::FramePaper:
    case Role::SolidFill:
        return objects::solid;
    case Role::FocusLines:
    case Role::SpeedLines:
        return objects::effects;
    default:
        break;
    }
    if (layer.family == 0x40004000)
        return objects::ruler;
    if (plane.family == 0x21210001 || plane.family == 0x21220001)
        return objects::vector;
    return plane.raster ? objects::raster : 0;
}
inline bool selectable_object(const Layer& layer, const Plane& plane, const ToolParameters& cfg) {
    return bool(object_type(layer, plane) & cfg.object_targets);
}
// Visibility and coverage are checked separately by the point and area
// samplers. These exclusions belong to the subtool, never the live layer.
inline bool excluded_reference(const Layer& layer, const ProcessSettings& cfg) {
    if (cfg.output == Output::EditObject)
        return false;
    using Purpose = LayerAppearance::Purpose;
    const auto role = layer.appearance.purpose;
    if ((cfg.omit_locked && (layer.common.flags[0] || layer.appearance.group_locked)) ||
        (cfg.omit_draft && (layer.appearance.draft || layer.family == 0x10000400)) ||
        (cfg.omit_balloons && role == Purpose::Balloon))
        return true;
    if (!cfg.omit_paper)
        return false;
    if (role == Purpose::SolidFill || role == Purpose::FramePaper)
        return true;
    if (cfg.output == Output::PickLayer)
        return false;
    return layer.family == 0x40004000 || layer.family == 0x40001000 || layer.family == 0x40008000 ||
           layer.family == 0x40010000 || layer.family == 0x40020000;
}
inline bool excluded_reference(const Plane& plane, const ProcessSettings& cfg) {
    if (cfg.output == Output::EditObject)
        return false;
    return (cfg.omit_locked && plane.common.flags[0]) || (cfg.omit_text && plane.family == 0x40000004);
}
inline void filter_references(DocumentData& copy, const ProcessSettings& cfg) {
    for (auto& layer : copy.layers) {
        if (excluded_reference(layer, cfg))
            layer.common.flags[1] = 0;
        for (auto& plane : layer.planes)
            if (excluded_reference(plane, cfg) ||
                (cfg.output == Output::EditObject && !selectable_object(layer, plane, cfg.parameters)))
                plane.common.flags[1] = 0;
    }
}
}  // namespace retas::studio
