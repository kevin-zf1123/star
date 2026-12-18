#pragma once
#include "transform_box.hpp"
#include "retas/studio/artwork.hpp"
#include "retas/document.hpp"

namespace retas::studio {
// A transform snapshot always uses document coordinates. Only a successful
// accept publishes the candidate and the matching selection to history.
struct TransformedArt {
    DocumentData data;
    RegionSelection selection;
    bool changed{};
};
std::vector<std::size_t> transform_planes(const DocumentData&);
TransformedArt transform_art(DocumentData, const RegionSelection&, const Homography&, std::stop_token = {});
TransformedArt transform_checked_art(DocumentData, const RegionSelection& input,const RegionSelection& live,
                                     const Homography&, const ArtTargets&, bool keep_selection, std::stop_token = {});
void publish_transform(Document&, TransformedArt&&, const std::string& label);
bool transform_lines(DocumentData&, std::span<const std::size_t> planes, const RegionSelection&,
                     const Homography&, std::stop_token);
} // namespace retas::studio
