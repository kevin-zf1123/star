#pragma once
#include "projection.hpp"
#include "retas/score.hpp"
#include "retas/preview.hpp"
#include <array>
#include <cstdint>
#include <compare>
#include <span>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace retas::studio {
// Score columns still own exposure. This independent composition tree is
// stored with the project or translated to CLIP layer and timeline records.
using StageId = std::uint64_t;
struct MediaClip;
enum class StageKind : unsigned { Artwork, Video, Folder, Camera };
enum class StageRole : unsigned {
    Key,
    Inbetween,
    Supervisor,
    Chief,
    Director,
    Layout,
    Background,
    Draft,
    Cover,
    Other
};
enum class StageAxis : unsigned { PositionX, PositionY, Scale, Angle, Opacity, ScaleY, PivotX, PivotY, Count };
enum class Interpolation : unsigned { Hold, Linear, Bezier };
struct MotionKey {
    double frame{}, value{};
    Interpolation interpolation{Interpolation::Linear};
    // Tangents in property units per frame. Time handles are measured as
    // fractions of the adjacent interval, from the respective endpoints.
    double incoming{}, outgoing{}, left{1. / 3}, right{1. / 3};
    bool operator==(const MotionKey&) const = default;
};
struct ScalarCurve {
    double base{};
    std::vector<MotionKey> keys;
    double at(double frame) const;
    const MotionKey* find(double frame) const;
    void set(MotionKey);
    bool erase(double frame);
    bool operator==(const ScalarCurve&) const = default;
};
struct MotionCurves {
    static constexpr std::size_t count = std::size_t(StageAxis::Count);
    std::array<ScalarCurve, count> channels{};
    bool uniform{true};
    MotionCurves();
    ScalarCurve& operator[](StageAxis axis) { return channels.at(std::size_t(axis)); }
    const ScalarCurve& operator[](StageAxis axis) const { return channels.at(std::size_t(axis)); }
    bool keyed() const;
    bool identity() const;
    bool operator==(const MotionCurves&) const = default;
};
// The base appearance and any hold-local changes are independent of
// exposure keys and of a camera's animatable opacity channel.
struct StageLook {
    std::optional<bool> visible;
    unsigned opacity{100};
    PreviewReferenceMode mode{PreviewReferenceMode::Color};
    std::optional<unsigned> tint;
    // -1 returns to the base eye. Other values are explicit closed/open.
    std::map<unsigned, int> changes;
    std::optional<bool> eye(std::size_t frame) const;
    void set_range(unsigned first, unsigned end, bool open);
    bool operator==(const StageLook&) const = default;
};
struct StageNode {
    StageId id{}, parent{};
    StageKind kind{};
    ScoreBank bank{ScoreBank::Derived};
    std::size_t row{};
    std::uint64_t media{};
    std::string title;
    StageRole role{StageRole::Other};
    int width{}, height{};  // Camera gate or keyed movie source, in pixels.
    MotionCurves motion;
    bool enabled{true};
    std::int64_t source{};  // native layer identity for in-place updates
    StageLook look;
    bool operator==(const StageNode&) const = default;
    bool group() const { return kind == StageKind::Folder || kind == StageKind::Camera; }
    void value(StageAxis, double frame, double value, bool auto_key, Interpolation mode = Interpolation::Linear);
    Homography transform(double frame) const;
    // A keyed CSP movie maps the original image pixels straight to paper.
    // Its static poster already contains the placement for non-animated use.
    bool movie_pixels() const { return kind == StageKind::Video && width > 0 && height > 0 && enabled; }
    void key_movie(const MediaClip&, int paper_width, int paper_height);
};
struct StageSample {
    // Each target pixel center is mapped directly to its original source.
    std::array<double, 6> inverse{1, 0, 0, 0, 1, 0};
    double opacity{1};
    std::array<int, 2> inset{};
    // For a full-paper preview, letterbox insets are relative to this gate.
    std::array<int, 4> gate{};
    Homography placement() const {
        Homography map;
        for (std::size_t i = 0; i < 6; ++i)
            map.m[i] = inverse[i];
        return map.inverse();
    }
    auto operator<=>(const StageSample&) const = default;
    bool neutral() const { return *this == StageSample{}; }
};
struct VideoSample {
    Homography placement;
    double opacity{1};
    std::array<int, 2> inset{};
};
struct TimelineStage {
    std::vector<StageNode> nodes;  // siblings in bottom to top compositing order
    bool operator==(const TimelineStage&) const = default;
    const StageNode* find(StageId) const;
    StageNode* find(StageId);
    const StageNode* track(ScoreBank, std::size_t row) const;
    const StageNode* video(std::uint64_t media) const;
    std::vector<StageId> children(StageId parent) const;
    std::vector<StageId> descendants(StageId parent) const;
    bool under(StageId, StageId group) const;
    std::string path(StageId) const;
    StageId add(StageNode);
    StageId group(std::span<const StageId>, std::string name, int width = 0, int height = 0);
    // Insert the supplied rows as one block in bottom-to-top order.
    void move(std::span<const StageId>, StageId parent, StageId before = 0);
    void dissolve(StageId);
    void validate() const;
    const StageNode* camera() const;
    std::array<int, 2> size(int width, int height) const;
    StageSample sample(const StageNode*, double frame, int page_width, int page_height,
                       bool through_camera = true) const;
    VideoSample video_sample(const MediaClip&, double frame, int page_width, int page_height,
                             bool through_camera = true) const;
    bool animated() const;
};
StageRole stage_role(std::string_view text, StageRole fallback = StageRole::Other);
void resample_exposure(std::span<const PreviewPixel>, int source_width, int source_height, std::span<PreviewPixel>,
                       int width, int height, const StageSample&, std::stop_token = {});
}  // namespace retas::studio
