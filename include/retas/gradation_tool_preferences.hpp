#pragma once
#include "preference_archive.hpp"

namespace retas {
class NativePreferenceHost;
struct GradationStop {
    std::uint64_t color{};  // Color64 words from low to high: R, G, B, A.
    float position{};
    bool operator==(const GradationStop&) const = default;
};
struct GradationToolSettings {
    std::vector<GradationStop> stops{{0xffff000000000000ull, 0.0f}, {0xffffffffffffffffull, 1.0f}};
    std::uint32_t type{1};
    std::int32_t angle_lock{}, add{1}, dither_choice{};
};
// Modern bound reserves five fixed records and two records per stop under the
// shared archive record cap. This is not a recovered native limit.
inline constexpr std::size_t gradation_max_stops = (preference_archive_max_records - 5) / 2;
// Tool/GradationTool/pref.pff uses bare NodeNum, Color<i>, Pos<i>, Type,
// AngleLock, Add and DitherChoice. Payloads are BE i32/u64/f32/u32. Raw bits
// and stop order are retained without sorting, clamping or boolean conversion.
// Modern safe policy: first-match missing/wrong-width records retain current.
// Missing/wrong-width NodeNum retains current count; an explicitly negative or
// excessive count rejects. Newly added indices start at opaque black@0 before
// per-field reads. This initialized, atomic fallback is not native failed-read
// parity: native ignores GetValue failures and can append uninitialized lanes.
// Oversized current stop arrays reject. Raw-record indexing uses the shared
// archive record cap; native loads share one bounded scan budget for all keys.
// Byte/record framing remains the codec or host boundary.
// Empty and single-stop profiles are valid here; drawing validates separately.
GradationToolSettings load_gradation_tool_preferences(std::span<const PrefRecord>, GradationToolSettings current = {});
GradationToolSettings load_gradation_tool_preferences(NativePreferenceHost&, GradationToolSettings current = {});
void append_gradation_tool_preferences(NativePreferenceHost&, const GradationToolSettings&);
// Pending keys shadow all matching old duplicates; unknown and stale indexed
// keys remain opaque under PreserveUnshadowed. Arbitrary unknown retention is
// a compatibility policy. The native fourth stop dword is never persisted.
PrefArchive store_gradation_tool_preferences(const GradationToolSettings&, std::span<const PrefRecord> old = {},
                                             PrefMergeMode mode = PrefMergeMode::PreserveUnshadowed);
}  // namespace retas
