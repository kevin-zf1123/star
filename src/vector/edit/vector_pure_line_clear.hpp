#pragma once
#include "../geometry/vector_boundary_integrate.hpp"

namespace retas::vector_clear_detail {
struct ClearResult {
    bool performed{};
    std::uint64_t erased_lines{};
    VectorBounds changed{}, context{};
};
// Ordinary66E730(flags100,!200,!FullPlane) ->5DB0D0 for Paint212 Pure
// children, or generic Select208 Point. The caller supplies physical planes and a private
// candidate. MC marks select whole LCs; actual Scope uses5D7E90 create0.
// One Border Editor spans all selected planes. Paint materializes the ORIGINAL
// pending Regions once; Select only consumes side Loop keys and never repairs
// Regions. Select Point can require the ALL predicate before the same splitter.
// No history, archive encoding, or atomic publication is owned by this leaf.
ClearResult clear_pure_lines(VectorPaintArchive&, Layer&, const std::vector<std::size_t>& selected_planes,
                             const vector_probe_detail::Scope&, bool use_mc_marks, std::uint64_t& wire,
                             std::uint64_t& nodes, std::uint64_t& references, std::uint64_t& storage,
                             std::uint64_t& work, std::stop_token, bool contain = false,
                             std::vector<int>* deferred_pending = nullptr);
}  // namespace retas::vector_clear_detail
