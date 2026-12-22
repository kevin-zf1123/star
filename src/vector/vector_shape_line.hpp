#pragma once
#include "retas/shape_tool.hpp"

namespace retas::vector_draw_history_detail {
struct DrawingChange;
}
namespace retas::vector_shape_line_detail {
bool line_target(const DocumentData&) noexcept;
// Native55DE30 rejects CreateFill on every2121/2122 or2111/2112 child.
// The supported normalized current-target lane requires CreateLine alone.
void mode_gate(const ShapeToolSettings&);
// Transient validation uses the same exact low-level primitive arithmetic;
// persistent emission below allocates through the target's live pool cursors.
void preview(const ShapeToolSettings&, ShapeGeometryPacket, double, bool, std::stop_token);
// No-allocation combined current-data snapshot and frozen Scope admission,
// repeated immediately before Session candidate capture/publication.
// Returns the storage retained by the selection packet.
std::uint64_t admit_capture(const DocumentData&, const FrozenVectorLineSelection* = nullptr,
                            std::uint64_t witness_storage = 0, std::uint64_t witness_work = 0);
ShapeToolResult line(DocumentData&, const ShapeToolSettings&, ShapeGeometryPacket, bool use_millimeters,
                     std::stop_token, const FrozenVectorLineSelection* = nullptr, std::uint64_t witness_storage = 0,
                     std::uint64_t witness_work = 0, vector_draw_history_detail::DrawingChange* history = nullptr);
}  // namespace retas::vector_shape_line_detail
