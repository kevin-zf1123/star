#include "retas/stamp_tool_preferences.hpp"
#include "retas/native_preference_host.hpp"
#include <bit>
#include <string_view>

namespace retas {
namespace {
template <class Lookup> void integer(const Lookup& lookup, std::string_view key, std::int32_t& value) {
    const auto found = lookup(ascii(key), 4);
    if (found.status == PrefLookupStatus::Found)
        value = read_pref_i32(found.payload);
}
template <class Lookup> StampToolSettings load(Lookup lookup, StampToolSettings current) {
    const auto mm = lookup(ascii("PenWidthMm"), 8);
    if (mm.status == PrefLookupStatus::Found)
        current.width_mm = read_pref_f64(mm.payload);
    integer(lookup, "PenWidthPx", current.width_px);
    integer(lookup, "Hardness", current.hardness);
    integer(lookup, "Interval", current.interval);
    integer(lookup, "MaskMode", current.mask_mode);
    auto pattern = std::bit_cast<std::int32_t>(current.pattern);
    integer(lookup, "Pattern", pattern);
    current.pattern = std::bit_cast<std::uint32_t>(pattern);
    integer(lookup, "PressureOn", current.pressure_on);
    integer(lookup, "PressureOnOpacity", current.pressure_on_opacity);
    return current;
}
}  // namespace
StampToolSettings load_stamp_tool_preferences(std::span<const PrefRecord> records, StampToolSettings current) {
    if (records.size() > preference_archive_max_records)
        throw std::length_error("Stamp preference record limit");
    std::size_t bytes{};
    for (const auto& record : records) {
        if (record.label.size() > 65535 || record.payload.size() > 32767)
            throw std::length_error("Stamp preference field size limit");
        const auto size = record.label.size() + record.payload.size() + 4;
        if (size > preference_archive_max_bytes - bytes)
            throw std::length_error("Stamp preference byte limit");
        bytes += size;
    }
    return load([&](auto key, auto width) { return lookup_preference_record(records, key, width); }, current);
}
StampToolSettings load_stamp_tool_preferences(NativePreferenceHost& host, StampToolSettings current) {
    std::uint64_t work{};
    return load([&](auto key, auto width) { return host.lookup(key, width, work); }, current);
}
void append_stamp_tool_preferences(NativePreferenceHost& host, const StampToolSettings& settings) {
    for (const auto& record : store_stamp_tool_preferences(settings))
        host.append(record);
}
PrefArchive store_stamp_tool_preferences(const StampToolSettings& settings, std::span<const PrefRecord> old,
                                         PrefMergeMode mode) {
    PrefArchive pending;
    const auto append = [&](std::string_view key, Bytes value) { pending.push_back({ascii(key), std::move(value)}); };
    append("PenWidthMm", pref_f64_payload(settings.width_mm));
    append("PenWidthPx", pref_i32_payload(settings.width_px));
    append("Hardness", pref_i32_payload(settings.hardness));
    append("Interval", pref_i32_payload(settings.interval));
    append("MaskMode", pref_i32_payload(settings.mask_mode));
    append("Pattern", pref_i32_payload(std::bit_cast<std::int32_t>(settings.pattern)));
    append("PressureOn", pref_i32_payload(settings.pressure_on));
    append("PressureOnOpacity", pref_i32_payload(settings.pressure_on_opacity));
    return merge_preference_archives(pending, old, mode);
}
}  // namespace retas
