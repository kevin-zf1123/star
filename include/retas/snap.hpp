#pragma once
#include "retas/document.hpp"
#include "retas/viewport.hpp"

namespace retas {
struct SnapSettings {
    bool guides{}, grid{}, rulers{};
    bool operator==(const SnapSettings&) const = default;
};
struct SnapResult {
    ViewPoint point;
    bool x{}, y{};
    bool operator==(const SnapResult&) const = default;
};
int snap_radius(double zoom);
int snap_radius(double zoom, StylosInputPlatform);
// Flags supplied here already combine per-view request and visibility.
// Shared support gates remain checked independently. All geometry is in
// canonical document axes, before any inverse mapping back to the view.
std::optional<SnapResult> snap_to_overlays(const GuideState&, const GridState&, ViewPoint point, double document_dpi,
                                           double zoom, SnapSettings effective);
std::optional<SnapResult> snap_to_overlays(const GuideState&, const GridState&, ViewPoint point, double document_dpi,
                                           double zoom, SnapSettings effective, StylosInputPlatform,
                                           std::uint64_t* visited = nullptr);
}  // namespace retas
