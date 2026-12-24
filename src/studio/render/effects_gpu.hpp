#pragma once
#include "../../canvas/effect_analysis.hpp"
#include <spiderui/ui.hpp>
#include <functional>
#include <span>
namespace retas::studio::effects {
// Immutable, unassociated RGBA8 snapshots owned by the preview session.
// Keep these pictures across parameter changes so both presenters can
// retain their textures. There is no readback on the display path.
struct Layers {
    spiderui::Picture source, below, above, mask;
    bool invert_mask{};
    float opacity{1};
    std::optional<spiderui::Color> paper;
    // Source and its histogram are frozen at the same revision.
    std::shared_ptr<const fx::Statistics> statistics;
    double dpi{144};
    std::vector<std::pair<std::shared_ptr<const Raster>, spiderui::Picture>> masks;
};
using Fallback = std::function<void(std::span<std::uint8_t>)>;
// Exactly one retained, immutable prefix per open popover. Editing an
// earlier node invalidates both the result and its source binding.
struct Prefix {
    spiderui::Picture input, picture;
    fx::Stack stack;
    double dpi{};
};
spiderui::Picture preview(Prefix&, std::size_t edited, const Layers&, const fx::Stack&, Fallback = {},
                          bool opacity_only = false);
bool available() noexcept;
// Called off the event thread. A painted coverage plane is uploaded once
// even when several steps share it, or a live slider invalidates the chain.
bool bind_masks(Layers&, const fx::Stack&, std::stop_token = {});
// Null means that the current host or graph needs the CPU compositor.
spiderui::Picture filtered(const Layers&, const fx::Stack&, Fallback = {});
}  // namespace retas::studio::effects
