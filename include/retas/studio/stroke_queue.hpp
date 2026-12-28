#pragma once
#include "gesture.hpp"
#include <chrono>
#include <functional>
#include <future>

namespace retas::drawing_edit {
class Index;
}
namespace retas::studio {
// Single producer on the window thread, one persistent consumer for drawing.
// No reference to a live Project is passed to the consumer.
class StrokeQueue {
    struct Worker;
    struct Stream;
    std::shared_ptr<Worker> worker_;

public:
    struct Update {
        std::optional<Patch> patch;
        bool complete{}, changed{};
        std::size_t packets{}, inserted{};
        double max_queue_ms{}, max_batch_ms{};
        std::uint64_t time_ns{};
        std::chrono::steady_clock::time_point received;
        double work_ms{}, display_ms{};
        unsigned gpu_batches{}, cpu_batches{};
    };
    class Contact {
        friend class StrokeQueue;
        std::shared_ptr<Stream> stream_;
        std::weak_ptr<Worker> worker_;
        DrawingKey key_;
        std::weak_ptr<Document> owner_;
        std::uint64_t plane_{}, layer_{}, selection_{}, mask_{};
        bool releasing_{}, closed_{}, deferred_{};
        std::size_t sent_{1};
        void send(VectorBrushStrokeSample, PenAxes, bool release);
        Contact() = default;

    public:
        ~Contact();
        Contact(const Contact&) = delete;
        Contact& operator=(const Contact&) = delete;
        void feed(VectorBrushStrokeSample, PenAxes = {});
        void end(VectorBrushStrokeSample, PenAxes = {});
        bool releasing() const { return releasing_; }
        // Nonblocking. Only this method publishes history, on the caller's thread.
        std::optional<Update> poll(Project&);
    };
    StrokeQueue();
    // Terminal. Cancel active contacts first and join before closing video.
    void warm_liquify();
    void shutdown();
    ~StrokeQueue();
    StrokeQueue(const StrokeQueue&) = delete;
    StrokeQueue& operator=(const StrokeQueue&) = delete;
    using Spatial = std::shared_ptr<const drawing_edit::Index>;
    Spatial spatial(const Project&, std::shared_future<Spatial>* pending = nullptr) const;
    // A ready, revision-matched AA2 drawing. Picking never waits for priming.
    std::shared_ptr<const PreviewScene> drawing_scene(const Project&) const;
    Document::SelectionEffect select_region(Project&, RegionSelection, const std::string& label);
    enum class HistoryStep { Undo, Redo };
    void history_step(Project&, HistoryStep);
    void discard_prepared();
    void prime(Project&, bool antialias);
    // Shared-source fills still use AA line art in the raw-pixel display mode.
    void warm_fill(Project&, Tool, const ProcessSettings&);
    std::unique_ptr<Contact> begin(Project&, const StrokeOptions&, VectorBrushStrokeSample, PenAxes, std::string label,
                                   std::function<void()> wake = {});
};
}  // namespace retas::studio
