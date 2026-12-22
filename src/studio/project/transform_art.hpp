#pragma once
#include "transform_box.hpp"
#include "retas/studio/artwork.hpp"
#include "retas/document.hpp"
#include "retas/vector_geometry.hpp"

namespace retas::studio {
// A transform snapshot always uses document coordinates. Only a successful
// accept publishes the candidate and the matching selection to history.
using ProjectedStrokes = std::map<int, VectorLineStroke>;
struct TransformedArt {
    DocumentData data;
    RegionSelection selection;
    bool changed{};
    std::map<std::size_t, ProjectedStrokes> strokes;
};
struct LineTransform;
using LinePlans = std::map<std::size_t, std::shared_ptr<const LineTransform>>;
LinePlans prepare_line_transforms(const BaseInfo&, std::map<std::size_t, Layer>, const ArtTargets&,
                                  const RegionSelection&, std::stop_token);
std::vector<std::size_t> transform_planes(const DocumentData&);
TransformedArt transform_art(DocumentData, const RegionSelection&, const Homography&, std::stop_token = {});
TransformedArt transform_checked_art(DocumentData, const RegionSelection& input, const RegionSelection& live,
                                     const Homography&, const ArtTargets&, bool keep_selection, std::stop_token = {},
                                     bool duplicate = false, const LinePlans& prepared = {});
void publish_transform(Document&, TransformedArt&&, const std::string& label);
// The drawing plane marks belong to a private projection. Switching the
// selection relation must not rewrite the drawing, its history or its mask.
Layer marked_drawing(const BaseInfo&, Layer, std::span<const std::size_t>, const RegionSelection&,
                     std::stop_token = {});
std::set<int> indicated_lines(const Layer&);
// Split the visible line references of two private render snapshots. The
// complete geometry pools stay in both, so neighbours retain their profiles.
Rect split_line_preview(const BaseInfo&, Layer& selected, Layer& remaining, std::span<const std::size_t>,
                        const RegionSelection&, std::stop_token);
void transform_objects(DocumentData&, const std::set<int>& lines, const Homography&, bool scale_width);
bool transform_lines(DocumentData&, std::span<const std::size_t> planes, const RegionSelection&, const Homography&,
                     std::stop_token, bool duplicate, const LineTransform*, ProjectedStrokes*);
}  // namespace retas::studio
