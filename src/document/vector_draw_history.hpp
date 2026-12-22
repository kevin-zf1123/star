#pragma once
#include "vector_paint_history.hpp"
namespace retas::vector_draw_history_detail {
using Budget = vector_paint_history_detail::Budget;
struct Snapshot;
struct ManagerState;
struct Prepared;
struct Bound;
struct Mirrored;
// The writer owns both representations until the synchronous history bind.
// Comparing the encoded bytes prevents a graph for a different release being used.
std::uint64_t graph_storage(const VectorLineArchive&);
class EncodedDrawing {
    VectorLineArchive graph_;
    Bytes wire_;
    std::uint64_t retained_{};

public:
    explicit EncodedDrawing(VectorLineArchive graph);
    explicit EncodedDrawing(const Layer& source);
    const VectorLineArchive& graph() const noexcept { return graph_; }
    const Bytes& wire() const noexcept { return wire_; }
    std::uint64_t retained_bytes() const noexcept { return retained_; }
    const VectorLineArchive& verified_graph(const Layer&, Budget&) const;
};
struct DrawingChange {
    std::optional<EncodedDrawing> before, after;
    std::uint64_t work{};
    void publish(Document&, DocumentData&&, std::array<std::int32_t, 4> raw, const std::string&, std::stop_token,
                 const PreparedOwnerPublication* publication = nullptr, std::uint64_t witness_storage = 0) const;
};
class Manager;
class Edit {
    friend class Manager;
    std::shared_ptr<const Snapshot> primary_, secondary_;
    bool reverse_{};
    std::vector<std::shared_ptr<const Edit>> planes_;
    Prepared replay_planes(const Layer&, Budget&, const ManagerState*, std::shared_ptr<const ManagerState>*) const;

public:
    const auto& planes() const noexcept { return planes_; }
    bool is_redo() const noexcept { return reverse_; }
    static std::shared_ptr<const Edit> plane_sequence(std::vector<std::shared_ptr<const Edit>>, Budget&);
    Prepared replay(const Layer&, Budget&) const;
};
struct Prepared {
    Layer layer;
    std::shared_ptr<const Edit> opposite;
};
class Manager {
    std::shared_ptr<const ManagerState> state_;

public:
    static std::shared_ptr<const Manager> ensure(std::shared_ptr<const Manager>, const Layer&, Budget&,
                                                 bool force = false, const EncodedDrawing* original = nullptr);
    Bound bind(const Layer& post, std::optional<std::size_t> plane, std::optional<VectorBounds> raw_damage, Budget&,
               const std::vector<std::size_t>& selected = {}, const VectorLineArchive* verified = nullptr) const;
    Mirrored replay(const Edit&, const Layer&, Budget&) const;
    const Layer* baseline_owner() const noexcept;
    vector_paint_history_detail::Cache cache(Budget&) const;
    static std::shared_ptr<const Manager> from_cache(vector_paint_history_detail::Cache, Budget&);
};
struct Bound {
    std::shared_ptr<const Edit> edit;
    std::shared_ptr<const Manager> manager;
};
struct Mirrored {
    Layer layer;
    std::shared_ptr<const Edit> opposite;
    std::shared_ptr<const Manager> manager;
};
}  // namespace retas::vector_draw_history_detail
