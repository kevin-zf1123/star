#pragma once
#include <atomic>
#include <future>
#include <chrono>
#include "retas/studio/gesture.hpp"
#include "retas/preview.hpp"
namespace retas::drawing_edit {
class Index;
}
namespace retas::studio {
// A priming job writes base in FIFO order. Its index slot stays on the UI
// thread and is copied to each new contact before it is posted. The contact
// then belongs to the stamp worker until it publishes its completed edit.
class WarpSampler;
struct StrokeTiles {
    using Damage = std::map<TileCoord, Rect>;
    std::map<TileCoord, std::shared_ptr<const TilePatch>> live;
    std::optional<Patch> paint(const PreviewScene&, const Damage&);
};
struct StrokeSurface {
    // Stamp-worker to presentation-worker hand-off. Only immutable scenes
    // cross the boundary. The queue consumes the damage after each batch.
    bool defer_display{};
    std::optional<StrokeTiles::Damage> updates;
    std::weak_ptr<WarpSampler> sampler;
    // Priming writes base on the stamp worker. Once published, that surface
    // is immutable and all subsequent contacts write their own surfaces.
    std::atomic_bool published{};
    std::shared_ptr<const PreviewScene> base;
    std::shared_ptr<const PreviewScene> result;
    using Scene = std::shared_ptr<const PreviewScene>;
    // Optional fill reference for raw-pixel display. It is never presented
    // directly, and it is invalidated by any edit that cannot update it.
    struct Reference {
        Scene view;
        std::shared_future<Scene> pending;
        Scene load() const {
            if (!pending.valid())
                return view;
            try {
                return pending.get();
            } catch (const std::future_error&) {
                return {};
            }
        }
    } reference;
    struct IndexSlot {
        using Ptr = std::shared_ptr<const drawing_edit::Index>;
        // Assigned on the UI thread before posting. The indexer only
        // completes the associated promise. UI queries never wait for it.
        Ptr value;
        std::shared_future<Ptr> pending;
        Ptr load() const {
            if (pending.valid() && pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                return wait();
            return value;
        }
        Ptr wait() const {
            if (!pending.valid())
                return value;
            try {
                return pending.get();
            } catch (const std::future_error&) {
                return {};
            }
        }
        void store(Ptr next) {
            value = std::move(next);
            pending = {};
        }
    } index;
    std::shared_ptr<const drawing_edit::Index> revised;
};
}  // namespace retas::studio
