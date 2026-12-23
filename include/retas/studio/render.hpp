#pragma once
#include "project.hpp"
#include "retas/preview.hpp"
#include <memory>

namespace retas::studio {
struct ThumbnailRequest {
    int width{}, height{};  // Display-pixel bounds. Never enlarge the source.
    bool only{};            // Release the source after reducing it directly from the mapping.
    bool retain_sparse{};   // preserve the rendered source for later scrubbing
    bool transparent{};     // preserve coverage for video underlays during motion checks
    bool show_shadow{};     // use the authored shadow guide when mixing exposure tracks
    bool content{};         // Also reduce the painted bounds for detail thumbnails.
    bool operator==(const ThumbnailRequest&) const = default;
};
struct Thumbnail {
    int width{}, height{};
    Bytes rgba;
    std::shared_ptr<Thumbnail> detail;
};
// Keep only nonempty runs of the actual AA render. Dense images can decline
// retention when the run table and samples would exceed the original.
class SparsePreview {
    struct Range {
        std::size_t first, count;
    };
    std::vector<Range> ranges_;
    Bytes values_;
    std::size_t count_{};
    PreviewPixel fill_{};

public:
    static std::optional<SparsePreview> pack(std::span<const std::uint8_t>, PreviewPixel fill = {});
    // A disposable cache record. Decline if the run table is larger than RGBA.
    bool append_runs(Writer&, std::size_t pixels) const;
    static SparsePreview read_runs(Reader&, std::size_t pixels);
    void expand_into(std::span<std::uint8_t>) const;
    std::vector<PreviewPixel> expand() const;
    std::size_t bytes() const noexcept;
};
// An embedded film thumbnail is a display hint only. It never supplies
// editable pixels or an export, and callers must check the source revision.
Thumbnail film_thumbnail(const DocumentData&);
struct RenderKey {
    DrawingKey drawing;
    Rect region;  // document pixels
    bool minimum_width{}, antialias{true};
    std::optional<ThumbnailRequest> thumbnail;
    bool motion_check{}, motion_show_shadow{};
    bool operator==(const RenderKey&) const = default;
};
struct Result {
    RenderKey key;
    std::vector<PreviewPixel> pixels;  // native cache before background
    std::optional<PreviewPixel> background;
    std::string error;
    Thumbnail thumbnail;
    std::optional<SparsePreview> sparse;
};
// Called on render coordinators, never during pointer dispatch. Implementations
// may keep different representations for editing and motion-check pixels.
class RenderCache {
public:
    virtual ~RenderCache() = default;
    virtual bool read(Result& destination) = 0;
    virtual void retain(Result& rendered) = 0;
};
// The UI submits immutable states, polls completed work and rejects stale keys.
// A newer drawing version supersedes older queued requests. A full request
// with identical thumbnail bounds also supersedes a queued thumbnail-only job.
class RenderService {
    struct State;
    std::unique_ptr<State> state_;

public:
    explicit RenderService(const std::filesystem::path& worker, unsigned threads = 0);
    ~RenderService();
    RenderService(const RenderService&) = delete;
    RenderService& operator=(const RenderService&) = delete;
    // Only signal that a result is available. The UI owns poll and publication.
    void on_result(std::function<void()> wake);
    void cache(std::shared_ptr<RenderCache>);
    void submit(const RenderKey&, const Document&, bool foreground);
    // Move an already queued request to the front, without another snapshot.
    void prioritize(const RenderKey&);
    std::optional<Result> poll();
    Result wait();
    void discard_pending();
    // Invalidate queued and in-flight results for just the closing project.
    void discard_pending(const Project&);
};
// Similarities in a common, paper-centred physical unit. Split inverse(B)*A
// at the specified fraction. Neither input pose is used as the output origin.
std::array<ReferencePose, 2> inbetween_poses(ReferencePose first, ReferencePose last, double fraction);
// Two ordered landmarks per sheet, in source drawing pixels. Both sheets
// meet at the same interpolated position. Drawing data stays unchanged.
std::array<ReferencePose, 2> align_references(std::array<ContinuousViewPoint, 4>, double fraction);
enum class ReferenceBlend { Native, Multiply, Under, Over, Working };
// Only the combined timeline display uses grouped compositing. Authored
// exports and normal light-table rows do not carry this preview state.
struct ExposureStyle {
    ScoreBank bank{};
    unsigned opacity{100};
    PreviewReferenceMode mode{};
    unsigned tint{};
    auto operator<=>(const ExposureStyle&) const = default;
};
struct ReferenceView {
    int width{}, height{};
    std::span<const PreviewPixel> pixels;
    PreviewReferenceOptions options;
    DrawingKey owner{};
    int offset_x{}, offset_y{};
    ReferencePose pose{};
    bool flip_x{}, flip_y{}, high_quality{true};
    ReferenceBlend blend{ReferenceBlend::Native};
    Homography warp{};
    std::optional<ExposureStyle> track;
};
void layer_references(std::span<PreviewPixel> pixels, Rect region, std::span<const ReferenceView>);
void display_rgba(std::span<const PreviewPixel>, std::span<std::uint8_t>, std::optional<PreviewPixel> background = {});
}  // namespace retas::studio
