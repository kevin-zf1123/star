#pragma once
#include "retas/studio/render.hpp"
#include "retas/studio/motion.hpp"
#include <spiderui/ui.hpp>
#include <list>
#include <thread>
#include <condition_variable>
#include <mutex>
#include <deque>

namespace retas::studio {
struct CachePolicy {
    // A zero byte limit requests sizing from available host memory.
    std::uint64_t film{}, exposures{}, thumbnails{};
    std::filesystem::path directory;
    unsigned lookahead{2};
    bool disk{true}, all_tracks{true};
    bool operator==(const CachePolicy&) const = default;
};
struct FrameToken {
    enum Kind { Drawing, MotionSource, Exposure } kind{};
    int width{}, height{};
    ContentId digest{};
    // Dependency IDs are process-local and excluded from persistent keys.
    std::vector<DrawingKey> inputs;
    auto identity() const { return std::tie(kind, width, height, digest); }
    bool operator==(const FrameToken& other) const { return identity() == other.identity(); }
    auto operator<=>(const FrameToken& other) const { return identity() <=> other.identity(); }
};
struct CacheStats {
    std::uint64_t films{}, exposures{}, memory_hits{}, disk_hits{}, writes{}, errors{};
    std::size_t queued{};
};
// The cache owns disposable images only. Frontend pins for displayed images,
// mutable document pixels, undo and render scratch have separate lifetimes.
class FrameStore final : public RenderCache {
    struct Entry {
        std::optional<SparsePreview> sparse;
        std::vector<PreviewPixel> pixels;
        std::optional<PreviewPixel> background;
        spiderui::Picture picture;
        // The displayed frame owns this image. Do not pin a second decoded
        // copy after the last canvas stops showing it.
        mutable std::mutex display_mutex;
        mutable std::weak_ptr<const spiderui::Image> displayed;
        std::vector<PreviewPixel> unpack() const;
        spiderui::Picture display(const FrameToken&) const;
        std::size_t memory() const;
    };
    using Value = std::shared_ptr<const Entry>;
    using Queue = std::list<FrameToken>;
    struct Node {
        Value value;
        Queue::iterator lru;
        bool backed{};
    };
    mutable std::mutex mutex_;
    std::mutex files_;
    std::condition_variable work_;
    std::map<DrawingId, std::uint64_t> live_;
    bool managed_{};
    bool current(const FrameToken&) const;
    void prune();
    std::map<DrawingId, ContentId> sources_;
    std::map<FrameToken, Node> memory_;
    std::map<FrameToken, Value> spilling_;
    std::array<Queue, 2> lru_;
    std::deque<FrameToken> pending_, film_pending_;
    // Pin only the next few expanded sparse frames. Compressed entries
    // otherwise lose the expanded image as soon as it leaves the display.
    std::map<FrameToken, spiderui::Picture> decoded_;
    std::set<FrameToken> display_window_;
    std::optional<FrameToken> wanted_;
    std::optional<FrameToken> missed_;
    std::optional<FrameToken> loading_;
    std::pair<FrameToken, Value> oversized_;
    bool compact_exposures_{};
    bool auto_film_{};
    bool reclaim_{};
    std::uint64_t auto_ceiling_{};
    CachePolicy limits_;
    CacheStats stats_;
    ContentId nonce_;
    std::function<void()> wake_;
    std::jthread reader_;
    Value peek(const FrameToken&, bool touch = true);
    Value fetch(const FrameToken&);
    void insert(const FrameToken&, Value, bool backed);
    void trim(unsigned tier, std::unique_lock<std::mutex>&);
    void spill(const FrameToken&, const Entry&);
    Value restore(const FrameToken&);
    void prefetch_loop(std::stop_token);
    void error();

public:
    static std::filesystem::path default_directory();
    explicit FrameStore(CachePolicy, std::function<void()> wake = {});
    ~FrameStore() override;
    FrameStore(const FrameStore&) = delete;
    FrameStore& operator=(const FrameStore&) = delete;
    CacheStats stats() const;
    CachePolicy limits() const;
    void working_set(const Project&, bool full_previews = false);
    void release_unused();
    void observe(DrawingKey);
    void forget_project(const Project&);
    void register_project(const Project&);
    FrameToken token(const RenderKey&) const;
    FrameToken exposure(std::span<const DrawingKey>, int width, int height, ThumbnailRequest,
                        std::span<const ExposureStyle> styles = {}, std::span<const StageSample> samples = {}) const;
    bool read(Result&) override;
    void retain(Result&) override;
    bool resident(Result&);
    bool contains(const FrameToken&);
    bool warm(const FrameToken& key) { return bool(fetch(key)); }
    spiderui::Picture picture(const FrameToken&);
    spiderui::Picture load_picture(const FrameToken&);
    void publish(const FrameToken&, spiderui::Picture);
    void prefetch_film(std::span<const FrameToken>);
    void prefetch(std::span<const FrameToken>);
    bool missed(const FrameToken&) const;
};
}  // namespace retas::studio
