#pragma once
#include "../project/transform_art.hpp"
#include "retas/studio/form.hpp"
#include "retas/studio/project.hpp"
#include <spiderui/ui.hpp>
#include <map>
#include <future>

namespace retas::studio {
inline constexpr std::array anchor_names{"placement.topLeft", "placement.top", "placement.topRight",
                                         "placement.left", "placement.canvasCenter", "placement.right",
                                         "placement.bottomLeft", "placement.bottom", "placement.bottomRight"};
struct ReferenceControls {
    bool rotate_drag{}, click_center{true}, keep_ratio{};
    bool touch_move{}, touch_scale{}, touch_rotate{};
    bool operator==(const ReferenceControls&) const = default;
};
struct ReferenceValues {
    double scale_x{100}, scale_y{100}, angle{};
    ContinuousViewPoint center;
    Quadrilateral corners;
};
enum class ReferenceChange { ScaleX, ScaleY, Angle, PositionX, PositionY, FlipX, FlipY, Center, Fit };
struct ReferenceTarget {
    enum class Kind { LightTable, Video, Image };
    Kind kind{};
    std::uint64_t id{};
    std::size_t layer{};
    bool operator==(const ReferenceTarget&) const = default;
};
struct PlacementEdit {
    ReferenceTarget target;
    std::size_t frame{}, timeline{};
    std::uint64_t media_revision{};
    DrawingKey owner{};
    Homography original, base, applied;
    std::shared_ptr<const ImageMaterial> material;
    spiderui::Picture source, texture, above, below;
    float opacity{1};
    void invalidate_preview() {
        texture.reset();
        above.reset();
        below.reset();
    }
};
struct TransformPreview {
    Rect bounds;
    spiderui::Picture source, background, mask;
    std::vector<ContinuousViewPoint> hull;
};
TransformPreview preview_art(DocumentData, RegionSelection, ArtTargets, bool, std::optional<PreviewPixel>,
                             std::stop_token);
// Keep the accepted image visible until its full-resolution replacement
// reaches the canvas. The generated strokes seed the first selection outline.
struct AppliedTransform {
    DrawingKey before, after;
    TransformPreview preview;
    Homography content;
    std::map<std::size_t, ProjectedStrokes> strokes;
};
struct TransformSession {
    enum class Save { None, Drawing, All, As };
    Save save_after{Save::None};
    std::uint64_t serial{}, selection{}, light{};
    DrawingKey drawing;
    int layer{}, plane{};
    ArtTargets targets;
    RegionSelection area;
    bool keep_selection{};
    bool frame_only{}, edit_points{}, ring_scale{}, was_hidden{}, preparing{}, committing{};
    bool material_frame{}, adjusting{}, flip_horizontal{}, flip_vertical{};
    std::size_t center_choice{}, fit_choice{};
    std::optional<TransformBox> two_finger;
    TransformBox original, box;
    TransformPreview preview;
    std::shared_future<LinePlans> line_plans;
    // Only a settled pose owns a calculation. A new drag invalidates this
    // result without cancelling the selection shared by all poses.
    std::chrono::steady_clock::time_point settle_after{};
    std::optional<std::stop_source> calculating;
    std::future<TransformedArt> staged;
    struct Drag {
        TransformBox start;
        TransformBox::Handle handle;
        ContinuousViewPoint press;
        TransformBox::Mode mode;
        Form translation{Form::Drag};
        bool frame_only{};
        bool click{}, moved{};
    };
    std::optional<Drag> drag;
    std::optional<PlacementEdit> placement;
    std::vector<Reference> lights;
    std::vector<Reference> initial_lights;
    std::optional<PaperAnchor> aligned_to;
    std::vector<Reference> placed;
    // A modifying subtool must see the displayed selection. Hold its first
    // packet until the pending geometry has reached the editable document.
    std::optional<spiderui::Event> after_commit;
    bool temporary_edit{};
    struct LightTexture {
        DrawingKey key;
        spiderui::Picture prepared;
    };
    std::map<ReferenceKey, LightTexture> textures;
    bool lighting() const { return placement.has_value() || !lights.empty(); }
    bool ring() const { return lighting() && !material_frame; }
    void reset_flips();
    bool includes(const Reference& row) const {
        for (const auto& ref : lights)
            if (ref.scope == row.scope && ref.key() == row.key())
                return true;
        return false;
    }
    std::stop_source stop;
};
// Jobs never keep an App, editable document or live window alive. A cancelled
// preview can finish in the background while another drawing becomes active.
struct TransformJob {
    std::stop_token token;
    std::future<TransformPreview> prepare;
    std::shared_future<LinePlans> line_plans;
    std::future<TransformedArt> render;
};
}  // namespace retas::studio
