#pragma once
#include "retas/gradation_tool.hpp"
namespace retas::vector_shape_gradation_detail {
bool target(const DocumentData&) noexcept;
void admit_capture(const DocumentData&);
// Explicit headless context: mark every Shape occurrence on the current child.
void mark_all(DocumentData&);
GradationToolResult apply(DocumentData&, const GradationToolSettings&, GradationAxisPacket, std::stop_token);
}  // namespace retas::vector_shape_gradation_detail
