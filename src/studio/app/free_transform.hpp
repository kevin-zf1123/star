#pragma once
#include "../project/transform_art.hpp"
#include "retas/studio/form.hpp"
#include "retas/studio/project.hpp"
#include <spiderui/ui.hpp>
#include <map>
#include <future>

namespace retas::studio {
struct TransformPreview {
    Rect bounds;
    spiderui::Picture source, background, mask;
    std::vector<ContinuousViewPoint> hull;
};
struct TransformSession {
    std::uint64_t serial{}, selection{}, light{};
    DrawingKey drawing;
    int layer{}, plane{};
    ArtTargets targets;
    RegionSelection area;
    bool keep_selection{};
    bool frame_only{}, edit_points{}, ring_scale{}, was_hidden{}, preparing{}, committing{};
    TransformBox original, box;
    TransformPreview preview;
    struct Drag {
        TransformBox start;
        TransformBox::Handle handle;
        ContinuousViewPoint press;
        TransformBox::Mode mode;
        Form translation{Form::Drag};
        bool frame_only{};
    };
    std::optional<Drag> drag;
    std::vector<Reference> lights;
    std::vector<Reference> placed;
    // A modifying subtool must see the displayed selection. Hold its first
    // packet until the pending geometry has reached the editable document.
    std::optional<spiderui::Event> after_commit;
    bool temporary_edit{};
    struct LightTexture {
        DrawingKey key;
        spiderui::Picture prepared;
    };
    std::map<DrawingId, LightTexture> textures;
    bool lighting() const { return !lights.empty(); }
    bool includes(const Reference& row) const {
        for (const auto& ref : lights)
            if (ref.scope == row.scope && ref.id == row.id)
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
    std::future<TransformedArt> render;
};
} // namespace retas::studio
