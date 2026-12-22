#pragma once
#include "retas/shape_tool.hpp"

namespace retas::vector_shape_detail {
// 561040's Paint/Select branch. Pure Line children use a separate outline
// command and55DE30 excludes them when CreateFill is enabled.
bool paint_target(const DocumentData&) noexcept;
// No-allocation budget gate before a public session captures its document.
void admit_capture(const DocumentData&, const FrozenVectorToolSelection* selection = nullptr,
                   std::uint64_t witness_storage = 0, std::uint64_t witness_work = 0);
// Carry current-data live/capture/candidate/rollback costs into downstream
// selection and stored-consumer ledgers; prior Revisions are not copied.
void reserve_document_snapshots(const DocumentData&, std::uint64_t& storage);
// 5603E0 null-Line-sink geometry → Scratch Paint →5D4440. Only the
// unmasked states0/1 or an immutable native selected indication packet.
// Shared typed destination transfer. Outer creates a solid-style Face with
// its exact Color64; an inner primitive creates a ring hole and a separate
// positive Region, optionally with its own Face (native560880 CreateFill).
ShapeToolResult paint_contours(DocumentData&, const VectorFaceGeometry& outer, const VectorFaceGeometry* inner,
                               bool color_inner, std::stop_token, const FrozenVectorToolSelection* selection = nullptr,
                               std::uint64_t witness_storage = 0, std::uint64_t witness_work = 0);
ShapeToolResult fill(DocumentData&, const VectorFaceGeometry&, std::stop_token,
                     const FrozenVectorToolSelection* selection = nullptr);
}  // namespace retas::vector_shape_detail
