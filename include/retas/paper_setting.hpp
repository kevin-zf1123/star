#pragma once
#include "document_geometry.hpp"
#include "batch_image_codec.hpp"
#include <chrono>

namespace retas {
struct PaperSettingRequest {
    double ratio_x{1}, ratio_y{1};
    int canvas_anchor{9};  // TL,TC,TR,MR,BR,BC,BL,ML,center.
    double scale_percent{100};
    int frame_position{1};  // TL,TR,BR,BL,center.
    bool backup{};
};
struct PaperSettingBackup {
    // Explicit destination for an unnamed/missing-source document. Never
    // overwritten; an absent destination rejects a required backup.
    std::filesystem::path unnamed_destination;
    BatchImageContext image;
    std::shared_ptr<const BatchImageCodecs> codecs;
    std::chrono::system_clock::time_point timestamp{std::chrono::system_clock::now()};
};
struct PaperSettingOutcome {
    bool accepted{}, canvas_changed{}, resolution_applied{}, frame_position_applied{}, floating_settled{};
    Rect canvas_target;
    std::filesystem::path backup_path;
};
bool can_change_paper_setting(const DocumentData&) noexcept;
PaperSettingRequest paper_setting_defaults(const DocumentData&);
}  // namespace retas
