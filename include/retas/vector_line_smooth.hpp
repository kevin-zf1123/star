#pragma once
#include "retas/fill.hpp"
namespace retas {
// Explicit scoped5CFF30 request. Selector remains an integer:0 omits the
// corner pass,1 bypasses its approach-angle gate,2 adds accumulated fit error.
// Local9009 callers map SmoothCorner!=0 to1 before constructing this request.
struct VectorLineSmoothSettings {
    std::int32_t level{5}, selector{};
    bool whole_line{}, marked_only{};
    bool operator==(const VectorLineSmoothSettings&) const = default;
};
struct VectorLineSmoothResult {
    bool handled{true}, performed{}, cancelled{}, storage_changed{}, history_recorded{};
    std::uint64_t processed_lines{};
    Rect dirty{};
    std::string error;
    bool positive_raw_damage{};
};
// Native221/244, same-DPI32/64 and VertLine21210001/21220001.
// Targets are visible and marked; busy/opacity are not independent gates.
// WholeLine bypasses inner span gates, not the outer saved-cache/curve gate. MarkedOnly
// consumes MC.flags bit10000 and is independent of WholeLine. An admitted LC
// owns processing and history even without a geometric delta. Mask dimensions
// match the owner and bounds are owner-local pixels at16raw units/pixel.
// Published dirty bounds include VecDraw raw16 expansion (even for empty raw
// damage), per-edge truncation toward zero, and exclusive right/bottom+1.
// Checked finite input/work limits and cancellation publish atomically;
// original native partial-abort and arbitrary x87 control words are unverified.
VectorLineSmoothResult apply_vector_line_smooth(DocumentData&, const VectorLineSmoothSettings&,
                                                const std::optional<Rect>& bounds = {},
                                                const BinaryMask* mask = nullptr, std::stop_token stop = {});
// Batch6B0B00 binds no Scope, ignores child marks, and uses whole/unmarked.
VectorLineSmoothResult apply_batch_vector_line_smooth(DocumentData&, std::size_t owner, std::int32_t level,
                                                      std::int32_t corner, std::stop_token stop = {});
VectorLineSmoothResult execute_vector_line_smooth(Document&, const VectorLineSmoothSettings&,
                                                  const std::optional<Rect>& bounds = {},
                                                  const BinaryMask* mask = nullptr, std::stop_token stop = {});
}  // namespace retas
