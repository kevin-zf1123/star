#pragma once
#include "retas/vector_clear_menu.hpp"
#include "vector_pure_line_clear.hpp"

namespace retas::vector_clear_detail {
// Ordinary 66E730 -> 5DB0D0 -> 5DA9F0 on real Vert-Line children.
// Selected planes retain caller occurrence order. Marks select a complete LC
// if ANY source MC is marked; actual Scope uses low bit4 for ALL admission
// and low bit1 for Point retained-run copies. Point takes priority over bit10.
// The caller supplies a private candidate and shared operation ledgers, binds
// Scope once, and owns archive encoding, output admission and history. Errors
// may have edited that candidate and must prevent its publication. Bit10
// without Point replays actual Scope transitions against visible Vert peers.
ClearResult clear_ordinary_vert_lines(VectorLineArchive&, Layer&, const std::vector<std::size_t>& selected_planes,
                                      const vector_probe_detail::Scope&, bool use_mc_marks, std::uint32_t low_flags,
                                      std::uint64_t& wire, std::uint64_t& nodes, std::uint64_t& references,
                                      std::uint64_t& storage, std::uint64_t& work, std::stop_token,
                                      VectorPaintArchive* companions = nullptr, std::map<int, int>* retained = nullptr);
// The local editor allocates fresh identities for retained pieces. Pass their
// parents to the studio's merge and brush attachment code only on success.
VectorClearMenuResult clear_with_parents(DocumentData&, const VectorClearMenuOptions&, const RegionSelection&,
                                         std::map<int, int>& retained, std::stop_token);
}  // namespace retas::vector_clear_detail
