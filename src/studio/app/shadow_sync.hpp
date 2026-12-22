#pragma once
#include "retas/studio/project.hpp"
#include <deque>
#include <future>
#include <map>
#include <stop_token>

namespace retas::studio {
// The queue belongs to one project session and moves with it between
// foreground and background windows. Only the scene thread publishes.
struct ShadowSync {
    struct Update {
        DrawingId id{};
        std::uint64_t owner{};
        bool explicit_apply{};
        std::weak_ptr<Document> document;
    };
    struct Result {
        Layer layer;
        bool changed{};
    };
    std::deque<Update> pending;
    std::map<DrawingId, std::filesystem::path> saves;
    std::optional<Update> active;
    std::uint64_t generation{};
    std::future<Result> job;
    std::stop_source stop;
    bool busy() const { return !pending.empty() || bool(active); }
    bool contains(DrawingId) const;
    void enqueue(Update);
};
}  // namespace retas::studio
