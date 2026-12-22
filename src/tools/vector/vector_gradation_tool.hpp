#pragma once
#include "retas/gradation_tool.hpp"
namespace retas::vector_gradation_detail {
bool target(const DocumentData&) noexcept;
void admit_capture(const DocumentData&, const FrozenVectorToolSelection* = nullptr);
bool same_owner(const Layer&, const Layer&) noexcept;
GradationToolResult apply(DocumentData&, const GradationToolSettings&, GradationAxisPacket, GradationVectorOptions,
                          const FrozenVectorToolSelection*, std::stop_token);
}  // namespace retas::vector_gradation_detail
