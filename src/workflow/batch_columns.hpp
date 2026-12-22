#pragma once
#include "retas/batch_operation.hpp"
#include "retas/plane_operations.hpp"
namespace retas::batch_columns_detail {
bool split_vector(Layer&, const PlaneSplitSettings&, std::stop_token,
                  std::array<std::uint64_t, 2>* cumulative = nullptr);
std::size_t airbrush(Layer&, const BatchOperationItem&, std::stop_token,
                     std::array<std::uint64_t, 2>* cumulative = nullptr);
}  // namespace retas::batch_columns_detail
