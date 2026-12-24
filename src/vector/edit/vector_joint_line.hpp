#pragma once
#include "retas/joint_line.hpp"
#include "../geometry/vector_probe.hpp"
#include "retas/viewport.hpp"
#include "../../document/vector_draw_history.hpp"
#include <set>
namespace retas::vector_draw_history_detail {
class EncodedDrawing;
}
namespace retas::vector_joint_detail {
struct JoinPreview;
struct JoinLayer;
struct ToolHistory {
    // Release snapping can join a moved endpoint only to a stationary
    // one. An ordinary pair brush leaves this set empty.
    std::set<std::pair<int, bool>> moved;
    JoinPreview* preview{};
    const JoinLayer* plan{};
    bool verify_endpoint_output{};
    std::set<std::size_t> planes;
    VectorBounds raw{}, display{};
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
    std::uint64_t work{};
    std::optional<vector_draw_history_detail::EncodedDrawing> before, after;
};
struct PenJoin {
    int radius16;
    std::uint64_t storage, work;
    VectorBounds raw;
    const vector_draw_history_detail::EncodedDrawing* encoded{};
    // Returned only after validating ownership on an unmodified private candidate.
    const VectorLineArchive* unchanged_graph{};
    std::optional<vector_draw_history_detail::EncodedDrawing> after{};
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
};
JointLineResult preview_join(Document&, const JointLineSettings&, bool metric, Rect, const BinaryMask*,
                             StylosInputPlatform, std::stop_token, JoinPreview&);
bool owner(const DocumentData&, const JointLineSettings&, LineEditCaller);
JointLineResult apply(DocumentData&, const JointLineSettings&, bool, const std::optional<Rect>&, const BinaryMask*,
                      const std::optional<Rect>&, std::stop_token, LineEditCaller,
                      const std::optional<RasterSelection>&, const vector_probe_detail::Scope* native_scope = nullptr,
                      std::uint64_t setup_work = 0, PenJoin* pen = nullptr, std::uint64_t setup_storage = 0,
                      ToolHistory* history = nullptr);
}  // namespace retas::vector_joint_detail
