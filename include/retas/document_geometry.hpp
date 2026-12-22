#pragma once
#include "document.hpp"

namespace retas {
struct ImageSizeRequest {
    Length width, height;
    // Native placements: TL, TC, TR, MR, BR, BC, BL, ML, center; 10 custom.
    int placement{9};
    std::array<int, 2> custom{};
};
struct ImageResolutionRequest {
    // Dialog Lengths and DPI persist independently from the worker's explicit
    // pixel dimensions (+0x48/+0x4c). They do not derive those dimensions.
    Length width, height;
    double dpi{144};
    int pixel_width{}, pixel_height{};
    bool resample{true};
};
struct TrimPacket {
    Rect candidate;
    std::array<int, 2> carrier_origin{};
    std::int32_t state{};
};
struct DocumentGeometryOutcome {
    bool geometry_changed{}, floating_settled{};
    Rect target;
    bool metadata_changed{};  // Resolution acceptance clears history even at equal geometry.
};
// The packet uses selection-carrier coordinates, not document_bounds().
TrimPacket trim_packet(const RegionSelection&);
bool can_trim_document(const TrimPacket&) noexcept;
Rect image_size_target(const BaseInfo&, const ImageSizeRequest&);
std::optional<Rect> trim_document_target(const BaseInfo&, const TrimPacket&);
// Native40092/local1013 query only requires the first exact Frame root.
bool can_fit_camera_frame(const DocumentData&) noexcept;
std::optional<Rect> fit_camera_frame_target(const DocumentData&, std::stop_token stop = {});
}  // namespace retas
