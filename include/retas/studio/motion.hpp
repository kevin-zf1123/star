#pragma once
#include "render.hpp"
#include <atomic>
#include <set>

namespace retas::studio {
using MotionTrack = std::pair<ScoreBank, std::size_t>;
// Re-evaluate presets against the sheet on each playback and warm-up.
// Opening a drawing tab never narrows a preset to the active drawing.
struct MotionSelection {
    enum class Mode { Sheet, Primary, Derived, Both, Solo, Custom };
    Mode mode{Mode::Sheet};
    std::set<MotionTrack> custom;
    std::vector<MotionTrack> resolve(const ScoreData&, ScoreBank current, std::size_t row,
                                     const TimelineStage* authored = nullptr) const;
};
struct MotionExposure {
    std::vector<DrawingId> drawings;
    bool missing{};
    std::vector<ExposureStyle> styles;
    std::vector<StageSample> samples;
    auto operator<=>(const MotionExposure&) const = default;
};
// The camera gate stays fixed on the workspace paper. Each track maps its
// own original pixels into that space, independently of the viewing transform.
struct ExposurePaper {
    int width{}, height{};
    Rect gate;
    PaperAnchor anchor{PaperAnchor::Center};
    static ExposurePaper resolve(const Project&, const TimelineStage&);
    static std::optional<ExposurePaper> workspace(const Project&, const TimelineStage&);
    StageSample sample(const TimelineStage&, const StageNode*, double frame, int source_width, int source_height) const;
    VideoSample video(const TimelineStage&, const MediaClip&, double frame) const;
    bool operator==(const ExposurePaper&) const = default;
};
struct MotionFrames {
    std::size_t first{};
    int width{}, height{};
    std::vector<std::size_t> frames;
    std::vector<MotionExposure> unique;
    std::optional<ExposurePaper> paper;
    std::vector<Thumbnail> images;
    std::vector<DrawingKey> sources;
    std::size_t gpu_exposures{};
    std::string compute_fallback;
    std::uint64_t sheet_generation{}, stage_version{};
    std::size_t step(std::size_t frame, int direction, bool by_exposure) const;
};
// Own every source snapshot until its final frame is composed. The editor can change
// drawings independently. A preview is published only against the same generations.
enum class MotionSource { Authored, Display };
struct MotionPlan {
    MotionFrames result;
    std::map<DrawingId, DocumentData> sources;
    bool accelerate{};
    static MotionPlan capture(const Project&, std::span<const MotionTrack>, std::size_t first, std::size_t last,
                              bool include_pixels = true, MotionSource source = MotionSource::Authored,
                              std::span<const ExposureStyle> styles = {}, const TimelineStage* preview = nullptr);
    // Select only the exposure mixtures that are not already resident. The
    // returned subplan shares immutable tile backing and owns the native bytes.
    MotionPlan missing(const Project&, std::span<const std::size_t> mixtures) const;
    MotionFrames render(const std::filesystem::path& worker, unsigned threads, ThumbnailRequest, std::stop_token,
                        std::atomic_size_t& ready, std::shared_ptr<RenderCache> cache = {},
                        std::function<void(std::size_t, Thumbnail&&)> publish = {}) &&;
};
}  // namespace retas::studio
