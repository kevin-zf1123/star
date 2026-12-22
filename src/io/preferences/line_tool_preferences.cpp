#include "retas/line_tool_preferences.hpp"
#include "retas/native_preference_host.hpp"
#include <string_view>
#include <type_traits>
#include <variant>

namespace retas {
namespace {
struct Field {
    std::string_view key;
    std::variant<std::int32_t LineToolSettings::*, double LineToolSettings::*> member;
};
// CLineToolParam GetValue/SetValue order: sub_552020/sub_552160.
constexpr Field fields[]{{"PenWidthMm", &LineToolSettings::pen_width_mm},
                         {"PenWidthPx", &LineToolSettings::pen_width_px},
                         {"InOn", &LineToolSettings::in_on},
                         {"InLengthMm", &LineToolSettings::in_length_mm},
                         {"InLengthPx", &LineToolSettings::in_length_px},
                         {"OutOn", &LineToolSettings::out_on},
                         {"OutLengthMm", &LineToolSettings::out_length_mm},
                         {"OutLengthPx", &LineToolSettings::out_length_px},
                         {"MagnetOn", &LineToolSettings::magnet_on},
                         {"MagnetPower", &LineToolSettings::magnet_power},
                         {"AngleLock", &LineToolSettings::angle_lock},
                         {"PatternRect", &LineToolSettings::pattern_rect}};
std::span<const std::uint8_t> label(std::string_view key) {
    return {reinterpret_cast<const std::uint8_t*>(key.data()), key.size()};
}
template <class Lookup> LineToolSettings load(Lookup lookup, LineToolSettings current) {
    for (const auto& field : fields)
        std::visit(
            [&](auto member) {
                using T = std::remove_cvref_t<decltype(current.*member)>;
                const auto found = lookup(label(field.key), sizeof(T));
                if (found.status != PrefLookupStatus::Found)
                    return;
                if constexpr (std::is_same_v<T, std::int32_t>)
                    current.*member = read_pref_i32(found.payload);
                else
                    current.*member = read_pref_f64(found.payload);
            },
            field.member);
    return current;
}
}  // namespace
LineToolSettings load_line_tool_preferences(std::span<const PrefRecord> records, LineToolSettings current) {
    return load([&](auto key, auto width) { return lookup_preference_record(records, key, width); }, current);
}
LineToolSettings load_line_tool_preferences(NativePreferenceHost& host, LineToolSettings current) {
    std::uint64_t work{};
    return load([&](auto key, auto width) { return host.lookup(key, width, work); }, current);
}
void append_line_tool_preferences(NativePreferenceHost& host, const LineToolSettings& settings) {
    for (const auto& record : store_line_tool_preferences(settings))
        host.append(record);
}
PrefArchive store_line_tool_preferences(const LineToolSettings& settings, std::span<const PrefRecord> old,
                                        PrefMergeMode mode) {
    PrefArchive pending;
    pending.reserve(std::size(fields));
    for (const auto& field : fields)
        std::visit(
            [&](auto member) {
                using T = std::remove_cvref_t<decltype(settings.*member)>;
                Bytes payload;
                if constexpr (std::is_same_v<T, std::int32_t>)
                    payload = pref_i32_payload(settings.*member);
                else
                    payload = pref_f64_payload(settings.*member);
                const auto key = label(field.key);
                pending.push_back({Bytes(key.begin(), key.end()), std::move(payload)});
            },
            field.member);
    return merge_preference_archives(pending, old, mode);
}
std::uint64_t project_line_tool_color(std::uint64_t color, const ToolMaterialEnvironment& env) {
    if (env.target_opacity_mode == 4) {
        // sub_425E70: low R, middle G, high B words, truncating at raw16.
        const auto gray =
            (4897u * std::uint16_t(color) + 9611u * std::uint16_t(color >> 16) + 1876u * std::uint16_t(color >> 32)) >>
            14;
        // sub_553380+142 skips the ordinary depth1 white check.
        return 0xffff000000000000ull | (std::uint64_t(gray) << 32) | (std::uint64_t(gray) << 16) | gray;
    }
    if (env.target_family == 0x21110001u || env.target_family == 0x21120001u)
        color |= 0xffff000000000000ull;
    if (env.target_depth == 1 && (color & 0x0000ffffffffffffull) == 0x0000ffffffffffffull)
        color = 0x0000ffffffffffffull;
    return color;
}
}  // namespace retas
