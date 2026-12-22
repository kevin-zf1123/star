#pragma once
#include "../project/canvas_size.hpp"
#include <spiderui/ui.hpp>
namespace retas::studio {
struct CanvasBoundary {
    std::uint64_t serial{};
    DrawingKey source;
    int width{}, height{}, anchor{4};
    bool all{};
    Rect bounds;
    struct Drag {
        int handle{};
        Rect initial;
        spiderui::Point from, pan;
    };
    std::optional<Drag> drag;
    std::optional<AnimationPaper> frames;
    bool replace_frames{};
    std::stop_source stop;
    std::future<std::shared_ptr<CanvasChange>> task;
    bool current(const Project& p, std::uint64_t project_serial) const {
        return project_serial == serial && source.id == p.active_id() && p.current(source) && p.editable();
    }
    void place(int w, int h) { bounds = {(width - w) * (anchor % 3) / 2, (height - h) * (anchor / 3) / 2, w, h}; }
};
}  // namespace retas::studio
