#pragma once
#include "preference_archive.hpp"
#include "native_preference_host.hpp"
#include <array>

namespace retas {
struct PressureControlPoint {
    std::int32_t x{}, y{};
    bool operator==(const PressureControlPoint&) const = default;
};
struct PressureSetting {
    std::int32_t count{2};
    std::array<PressureControlPoint, 4> points{{{0, 0}, {255, 255}, {0, 0}, {0, 0}}};
    std::array<std::uint8_t, 256> table{};
    PressureSetting();
    bool operator==(const PressureSetting&) const = default;
};
// Rebuild only the LUT. Active count2..4 and coordinates0..255 are the
// bounded safe domain; interior points retain their order. Inactive slots
// remain raw. Failure leaves the caller's value untouched.
PressureSetting rebuild_pressure_setting(PressureSetting);
enum class PressureInputSource { Tablet, Mouse };
// Tablet consumes the stored LUT, including an imported non-derived table.
// Mouse returns literal1 and does not consult the table or raw pressure.
double remap_pressure(const PressureSetting&, double, PressureInputSource);
// Ordinary modal drag packets lift an exactly zero mapped pressure to 1/256.
double stylos_drag_pressure(double mapped);

// External native file: four LE POINTs,256 LUT bytes,LE count (292 bytes).
// Import retains raw count/coordinates and the LUT; trailing bytes are ignored.
// Export writes the fixed prefix only. Neither operation rebuilds the curve.
PressureSetting decode_pressure_setting(std::span<const std::uint8_t>);
Bytes encode_pressure_setting(const PressureSetting&);

// Missing/width-mismatched count keeps current; a missing/malformed active
// point resets the complete setting. A successful load rebuilds the LUT.
PressureSetting load_pressure_setting_preferences(std::span<const PrefRecord>, PressureSetting current = {});
PressureSetting load_pressure_setting_preferences(NativePreferenceHost&, PressureSetting current = {});
PrefArchive store_pressure_setting_preferences(const PressureSetting&, std::span<const PrefRecord> old = {},
                                               PrefMergeMode = PrefMergeMode::PreserveUnshadowed);
void append_pressure_setting_preferences(NativePreferenceHost&, const PressureSetting&);
// Native leaf Data\PressureSetting. Failed Open preserves current, including
// its LUT. Save has one explicit Close; stale inactive keys remain unshadowed.
PressureSetting load_native_pressure_setting(const std::filesystem::path&, PressureSetting current = {},
                                             NativePreferenceEncoding = {});
void save_native_pressure_setting(const std::filesystem::path&, const PressureSetting&, NativePreferenceEncoding = {});
}  // namespace retas
