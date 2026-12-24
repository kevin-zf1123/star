#pragma once
#include "retas/studio/project.hpp"
#include <future>
#include <map>
#include <stop_token>

namespace retas::studio {
// Selection identities only. A link never asks the OS to open a path from
// a drawing. A missing or ambiguous source leaves the last coverage intact.
struct MaskChoice {
    MaskSource link;
    std::uint64_t layer{};  // source layer runtime identity during registration
    DrawingId drawing{};
};
struct MaskEdit {
    DrawingKey target;
    std::uint64_t layer{};
    MaskChoice source;
    bool invert{}, live{true};
    fx::Target effect;
};
struct MaskUpdate {
    DrawingId drawing{};
    std::uint64_t layer{};
    std::shared_ptr<const Raster> image;
    bool missing{};
    fx::Target effect;
};
struct MaskResult {
    std::vector<DrawingKey> versions;
    std::vector<MaskUpdate> updates;
    std::optional<MaskEdit> edit;
    bool missing{};
};
std::vector<MaskChoice> mask_choices(const Project&, DrawingId, std::size_t target, std::uint64_t group = 0);
std::future<MaskResult> prepare_masks(const Project&, std::optional<MaskEdit>, std::stop_token = {});
std::vector<DrawingId> publish_masks(Project&, MaskResult);
bool bake_mask(Document&, std::size_t);
struct MaskSync {
    bool enabled{}, pending{}, missing{};
    std::vector<DrawingKey> observed;
    std::future<MaskResult> work;
    std::stop_source cancel;
    std::string notice;
    bool busy() const { return pending || work.valid(); }
    void inspect(const Project&);
    bool changed(const Project&) const;
    void remember(const Project&);
};
struct MaskPicker {
    MaskEdit edit;
    std::vector<MaskChoice> choices;
    unsigned type{};
    std::size_t index{};
};
}  // namespace retas::studio
