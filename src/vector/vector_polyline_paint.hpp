#pragma once
#include "retas/polyline_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "vector_tool_selection_binding.hpp"
#include "vector_tool_output_admission.hpp"

namespace retas::vector_polyline_detail {
// Native55C6F0 Paint target family; detailed admission occurs before staging.
bool paint_target(const DocumentData&) noexcept;
// No-allocation admission before public session snapshots/candidate clones.
void admit_capture(const DocumentData&, const FrozenVectorToolSelection* selection = nullptr);
// Carry the current-data capture/candidate/rollback reservation into downstream
// geometry/mask/output ledgers; old Revision payloads remain unborrowed.
void reserve_document_snapshots(const DocumentData&, std::uint64_t& storage);
struct PaintTargetStage {
    Layer layer;
    VectorPaintArchive archive;
    std::uint64_t wire{}, nodes{}, references{};
};
// Shared55CE1E tail for fill-only and the native55C020 mask emitter.
// Admission precedes target cloning; callers keep source costs in these ledgers.
PaintTargetStage
prepare_paint_target(const DocumentData&, std::uint64_t& storage, std::uint64_t& work, std::stop_token,
                     vector_tool_output_detail::PaintProfile = vector_tool_output_detail::PaintProfile::Normal);
PolylineToolResult copy_paint_patch(DocumentData&, PaintTargetStage&, const VectorPaintArchive& source,
                                    const Layer& source_owner, VectorBounds original_line_bounds,
                                    std::uint64_t& storage, std::uint64_t& work, std::stop_token,
                                    const vector_selection_detail::FrozenNativeSelection* selection = nullptr);
// 55CC3D/55C430 fill-only emitter, followed by5D4440 target copy. Input is
// the fresh width0/color0 centerline from55B4E0, not arbitrary decoded LC data.
// The target is published only after both complete native graph pipelines.
PolylineToolResult fill(DocumentData&, const VectorLineGeometry&, std::uint64_t color, std::stop_token,
                        const FrozenVectorToolSelection* selection = nullptr);
}  // namespace retas::vector_polyline_detail
