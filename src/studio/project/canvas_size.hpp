#pragma once
#include "retas/studio/project.hpp"
#include "retas/document_geometry.hpp"
#include <memory>
#include <vector>

namespace retas::studio {
class CanvasChange {
    struct Item {
        DrawingKey source;
        std::weak_ptr<Document> owner;
        std::uint64_t position{}, selection{};
        Rect area;
        DocumentData input;
        GridState grid;
        GuideState guide;
        std::unique_ptr<Document> alternate;
    };
    std::vector<Item> items_;
    std::optional<AnimationPaper> frames_;
    bool update_frames_{}, applied_{};

public:
    CanvasChange(const Project&, Rect bounds, int anchor, bool all, std::optional<AnimationPaper> paper = {},
                 bool update_frames = false);
    void prepare(std::stop_token = {});
    void exchange(Project&);
    std::vector<DrawingId> drawings() const;
    bool empty() const { return items_.empty() && !update_frames_; }
};
}  // namespace retas::studio
