#pragma once
#include "retas/vector_clear_menu.hpp"
namespace retas::vector_clear_detail {
VectorBounds paint_clear_history_scope(const Layer& before, const Layer& after, VectorBounds, std::uint64_t& storage,
                                       std::uint64_t& work, std::stop_token);
void admit_clear_driver_owner(const Layer&, std::uint64_t& work, std::stop_token);
// 66E730 owner stage, independent of the single-current-owner query. Companion
// planes stay at their physical ordinals in the published owner. Shared costs
// include each private vector view and any native selection preparation.
VectorClearMenuResult clear_driver_owner(DocumentData&, std::size_t, const VectorClearMenuOptions&,
                                         const RegionSelection&, bool paint_prelude, std::uint64_t& storage,
                                         std::uint64_t& work, std::stop_token);
}  // namespace retas::vector_clear_detail
