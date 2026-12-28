#pragma once
#include "../../vector/render/vector_stored_line.hpp"
#include "retas/document.hpp"
#include "retas/brush/dga.hpp"
#include <functional>
#include <memory>
#include <set>
#include <unordered_map>

namespace retas::drawing_edit {
using Lines = std::set<int>;
using PlaneRender = vector_render_detail::StoredLinePlane;
struct Entry {
    std::size_t plane{};
    VectorLineStroke stroke;
    std::vector<VectorSpanProfiles> profiles;
    std::map<int, VectorBounds> models;
    VectorBounds bounds{};
    std::vector<bool> forward;
};
// One-shot operations use the same checked line projection as the edit
// index, without retaining serialized pools, undo neighbours or hit trees.
using LineEntries = std::map<int, Entry>;
LineEntries project_entries(const Layer&, const VectorLineArchive&);
struct Hit {
    int line;
    std::size_t span;
    auto operator<=>(const Hit&) const = default;
};
struct Workspace {
    std::unique_ptr<Document> doc;
    Lines captured;
    std::map<int, int> sources;
    bool append_fragments{};
};
// An in-memory edit can supply its decoded records directly. Rebase the
// subdivision metadata with the same identities as the published graph.
struct CurveUpdate {
    VectorLineArchive& graph;
    std::map<int, std::pair<int, double>>& samples;
    std::set<int>& changed;
};
// Published indices are immutable. A working edit reads complete connected
// lines and patches only those records back into the same owner.
class Index {
    struct Data;
    std::shared_ptr<const Data> data_;
    explicit Index(std::shared_ptr<const Data>);

public:
    explicit Index(const Layer&);
    static bool supported(const Layer&);
    const Entry& at(int id) const;
    const std::map<int, int>& parents() const;
    const Lines& replacement() const;
    std::size_t span_count() const;
    std::vector<Hit> query(VectorBounds) const;
    Lines region(VectorBounds) const;
    // Keep the selected plane or its complement on a private copy of this
    // owner. Fall back to the graph splitter for cross-plane dependencies.
    bool isolate(Layer&, std::size_t plane, bool keep) const;
    Workspace extract(const Document&, Lines, std::optional<std::size_t> layer = {}) const;
    std::shared_ptr<const Index> stage(const Workspace&, const Layer& replacement, Layer* relocated = nullptr,
                                       CurveUpdate* edit = nullptr) const;
    std::shared_ptr<const Index> publish(DocumentData&, const Workspace&, Layer* relocated = nullptr,
                                         CurveUpdate* edit = nullptr) const;
    std::shared_ptr<const Index> publish(Layer&, const Workspace&, Layer* relocated = nullptr,
                                         CurveUpdate* edit = nullptr) const;
    std::shared_ptr<const Index> append(const Layer& owner, const Layer& added) const;
    using ReplaceLine = std::function<bool(PlaneRender&, int)>;
    PlaneRender render(std::size_t plane, VectorBounds, const std::vector<int>& excluded = {},
                       const ReplaceLine& replace = {}) const;
    PlaneRender render(std::size_t plane, const Lines& lines) const;
    std::vector<brush::NativeStroke> nearest(const Document&, VectorPoint, std::size_t plane) const;
};
VectorBounds grid(Rect local, int extra = 0);
Rect pixels(VectorBounds, int width, int height);
bool intersects(VectorBounds, VectorBounds);
}  // namespace retas::drawing_edit
