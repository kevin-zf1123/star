#pragma once
#include "line_smooth_tool_preferences.hpp"

namespace retas {
struct VectorLineSmoothCommandContext {
    std::uint32_t app_flags{1};
    bool target_enabled{true};  // Captured runtime+0x1c gate; not CEL storage.
    bool operator==(const VectorLineSmoothCommandContext&) const = default;
};
struct VectorLineSmoothCommandResult : VectorLineSmoothResult {
    bool whole_line_mode{}, marked_curve_mode{}, context_skipped{};
};
// Local9009 lowers raw tool fields and a direct host runtime context snapshot.
// A disabled target gate skips before consuming tool/selection fields.
// App bit0 uses tool WholeLine. Otherwise owner.flags[3] enables marked MC
// filtering and app bit0x20 supplies WholeLine. Without that owner marker,
// an active selection skips the command; a cleared selection forces WholeLine.
// SmoothCorner is a boolean here, independent of the kernel selector2 mode.
// Ordinary probes borrow the actual selection carrier and translate its
// origin into the owner frame. State0/1 are unconfigured, state2 is a rect,
// and state3/4 use the immutable mask. Dirty output is in document pixels.
// Native preview flush/partial-abort behavior is outside this settled,
// same-DPI32/64 command adapter. Rejection/cancellation publish atomically.
VectorLineSmoothCommandResult apply_vector_line_smooth_command(DocumentData&, const LineSmoothToolSettings&,
                                                               const VectorLineSmoothCommandContext& = {},
                                                               const RegionSelection& = {}, std::stop_token stop = {});
VectorLineSmoothCommandResult execute_vector_line_smooth_command(Document&, const LineSmoothToolSettings&,
                                                                 const VectorLineSmoothCommandContext& = {},
                                                                 std::stop_token stop = {});
}  // namespace retas
