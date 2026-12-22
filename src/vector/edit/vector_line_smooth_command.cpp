#include "retas/vector_line_smooth_command.hpp"
#include "vector_line_smooth_command_kernel.hpp"
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
void cancelled(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Smooth command cancelled");
}
int coordinate(std::int64_t value) {
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
        throw std::invalid_argument("Smooth command document damage exceeds signed32 coordinates");
    return int(value);
}
VectorLineSmoothCommandResult apply(DocumentData& d, const LineSmoothToolSettings& tool,
                                    const VectorLineSmoothCommandContext& context, const RegionSelection& selection,
                                    std::stop_token stop) {
    VectorLineSmoothCommandResult out;
    try {
        cancelled(stop);
        if (d.current_layer < 0 || d.current_layer >= int(d.layers.size()))
            throw std::invalid_argument("Smooth command requires current native Line owner");
        const auto& owner = d.layers[std::size_t(d.current_layer)];
        if (!context.target_enabled) {
            out.context_skipped = true;
            return out;
        }
        if (owner.opaque || (owner.family != 0x22100000 && owner.family != 0x24400000) || !owner.common.flags[1])
            throw std::invalid_argument("Smooth command requires visible native221/244 owner");
        const auto state = int(selection.state);
        if (state < 0 || state > 4)
            throw std::invalid_argument("Smooth command invalid selection state");
        // 670AA0's two branch-local DWORDs are distinct from9010/9011's OR
        // policy. In particular an active selection without owner marker exits.
        if (context.app_flags & 1)
            out.whole_line_mode = tool.whole_line != 0;
        else if (owner.common.flags[3]) {
            out.marked_curve_mode = true;
            out.whole_line_mode = (context.app_flags & 0x20) != 0;
        } else if (state != 0) {
            out.context_skipped = true;
            return out;
        } else
            out.whole_line_mode = true;
        const VectorLineSmoothSettings settings{tool.smooth_level, tool.smooth_corner != 0 ? 1 : 0, out.whole_line_mode,
                                                out.marked_curve_mode};
        auto candidate = d;
        const auto result = vector_smooth_detail::apply_command_scope(candidate, settings, selection, stop);
        static_cast<VectorLineSmoothResult&>(out) = result;
        if (!out.handled || out.cancelled)
            return out;
        if (out.dirty.width > 0 && out.dirty.height > 0) {
            const auto x = std::int64_t(out.dirty.x) + owner.common.x;
            const auto y = std::int64_t(out.dirty.y) + owner.common.y;
            coordinate(x + out.dirty.width);
            coordinate(y + out.dirty.height);
            out.dirty.x = coordinate(x);
            out.dirty.y = coordinate(y);
        }
        cancelled(stop);
        if (out.performed || out.storage_changed)
            d = std::move(candidate);
        return out;
    } catch (const std::exception& ex) {
        out = {};
        if (stop.stop_requested())
            out.cancelled = true;
        else {
            out.handled = false;
            out.error = ex.what();
        }
        return out;
    }
}
}  // namespace
VectorLineSmoothCommandResult apply_vector_line_smooth_command(DocumentData& d, const LineSmoothToolSettings& tool,
                                                               const VectorLineSmoothCommandContext& context,
                                                               const RegionSelection& selection, std::stop_token stop) {
    // Keep the original immutable carrier alive throughout the staged worker.
    const auto captured = selection;
    return apply(d, tool, context, captured, stop);
}
VectorLineSmoothCommandResult execute_vector_line_smooth_command(Document& d, const LineSmoothToolSettings& tool,
                                                                 const VectorLineSmoothCommandContext& context,
                                                                 std::stop_token stop) {
    VectorLineSmoothCommandResult out;
    try {
        if (d.has_floating_selection() || d.has_floating_transform() || d.has_frame_move() ||
            d.has_vanishing_point_move())
            throw std::invalid_argument("Smooth command requires settled document sessions");
        const auto selection = d.region_selection;
        auto candidate = d;
        out = apply(candidate.data, tool, context, selection, stop);
        if (!out.handled || out.cancelled || (!out.performed && !out.storage_changed))
            return out;
        cancelled(stop);
        if (out.performed)
            candidate.commit(d.data, "Smooth line", HistorySelection::PreserveCurrent);
        cancelled(stop);
        d = std::move(candidate);
        out.history_recorded = out.performed;
        return out;
    } catch (const std::exception& ex) {
        out = {};
        if (stop.stop_requested())
            out.cancelled = true;
        else {
            out.handled = false;
            out.error = ex.what();
        }
        return out;
    }
}
}  // namespace retas
