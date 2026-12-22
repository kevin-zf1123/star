#pragma once
#include "retas/polyline_tool.hpp"

namespace retas::vector_draw_history_detail {
struct DrawingChange;
}
namespace retas::vector_polyline_outline_detail {
struct Resources {
    std::uint64_t wire{}, nodes{}, references{}, storage{}, work{};
};
struct TemporaryPolyline {
    Layer owner;
    VectorLineArchive archive;
    int line{-1};
    VectorBounds bounds;
};
bool line_target(const DocumentData&) noexcept;
// Allocation-free CURRENT DocData/target/packet aggregate guard before session
// snapshots. Native Line scope preparation is charged to the same ledger.
void admit_line_capture(const DocumentData&, const FrozenVectorLineSelection* = nullptr);
// 55B4E0 allocates the original LC/MC/SC/Vertex graph before native persistent
// normalization. This preserves sparse IDs and H, including released SC slots.
// The caller owns all budgets across the source and its later copy pipeline.
TemporaryPolyline make_source(const Layer&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                              bool use_millimeters, const BaseInfo&, Resources&, std::stop_token,
                              StylosInputPlatform = StylosInputPlatform::Win32);
TemporaryPolyline make_source(const Layer&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                              bool use_millimeters, Resources&, std::stop_token);
PolylineToolResult line(DocumentData&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                        bool use_millimeters, const std::optional<RasterSelection>&, std::stop_token,
                        const FrozenVectorLineSelection* native_selection = nullptr,
                        vector_draw_history_detail::DrawingChange* history = nullptr,
                        StylosInputPlatform = StylosInputPlatform::Win32);
PolylineToolResult paint(DocumentData&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                         bool use_millimeters, const std::optional<RasterSelection>&, std::stop_token,
                         const FrozenVectorToolSelection* native_selection = nullptr, PolylinePaintMaskOptions = {});
}  // namespace retas::vector_polyline_outline_detail
