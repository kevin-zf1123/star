#pragma once
#include "retas/brush/engine.hpp"
#include <set>
namespace retas::brush {
struct DryPrefix;
}
namespace retas::brush::vector_ink {
bool supported(const Layer&, const Plane&);
void insert(DocumentData&, VectorStroke&);
void erase(DocumentData&, int line);
bool matches(const Layer&, std::size_t plane, const InkLayer&);
void update(InkLayer&);
struct Replay {
    // A contact always reconciles against the same immutable original.
    // A weak pointer can only reuse the image still held by this plane.
    std::map<const InkLayer*, std::weak_ptr<const InkLayer>> last;
    std::map<int, std::shared_ptr<DryPrefix>> starts;
    bool parallel{true};
    std::stop_token stop;
};
Rect repaint(InkLayer&, const InkLayer&, Replay* cache = nullptr);
struct Change {
    std::shared_ptr<const InkLayer> layer;
    Rect damage;
};
// Project a live change using the same bindings and material sampler as
// the final write. New vertices identify their original span and parameter.
Change reconcile_paths(const std::shared_ptr<const InkLayer>& prior, std::vector<NativeStroke> geometry,
                       const std::set<int>& captured, const std::map<int, int>& parents,
                       const std::map<int, std::pair<int, double>>* subdivisions, Replay* cache = nullptr);
Change reconcile(const std::shared_ptr<const InkLayer>& prior, const Layer& local, std::size_t plane,
                 const std::set<int>& captured, const std::map<int, int>& parents,
                 const std::map<int, std::pair<int, double>>* subdivisions = nullptr);
}  // namespace retas::brush::vector_ink
