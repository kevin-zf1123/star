#include "retas/line_smooth_tool_preferences.hpp"
#include "retas/native_preference_host.hpp"
#include <string_view>
#include <type_traits>
#include <variant>

namespace retas {
namespace {
struct Field {
    std::string_view key;
    std::variant<std::int32_t LineSmoothToolSettings::*, double LineSmoothToolSettings::*> member;
};
// sub_5839F0/sub_583AA0 invoke base sub_57AC50/sub_57AD20 first.
constexpr Field fields[]{{"PenType", &LineSmoothToolSettings::pen_type},
                         {"PenWidthMm", &LineSmoothToolSettings::pen_width_mm},
                         {"PenWidthPx", &LineSmoothToolSettings::pen_width_px},
                         {"PressureOn", &LineSmoothToolSettings::pressure_on},
                         {"SyncViewScale", &LineSmoothToolSettings::sync_view_scale},
                         {"SmoothLevel", &LineSmoothToolSettings::smooth_level},
                         {"SmoothCorner", &LineSmoothToolSettings::smooth_corner},
                         {"WholeLine", &LineSmoothToolSettings::whole_line}};
std::span<const std::uint8_t> label(std::string_view key) {
    return {reinterpret_cast<const std::uint8_t*>(key.data()), key.size()};
}
template <class Lookup> LineSmoothToolSettings load(Lookup lookup, LineSmoothToolSettings current) {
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
LineSmoothToolSettings load_line_smooth_tool_preferences(std::span<const PrefRecord> records,
                                                         LineSmoothToolSettings current) {
    return load([&](auto key, auto width) { return lookup_preference_record(records, key, width); }, current);
}
LineSmoothToolSettings load_line_smooth_tool_preferences(NativePreferenceHost& host, LineSmoothToolSettings current) {
    std::uint64_t work{};
    return load([&](auto key, auto width) { return host.lookup(key, width, work); }, current);
}
PrefArchive store_line_smooth_tool_preferences(const LineSmoothToolSettings& settings, std::span<const PrefRecord> old,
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
void append_line_smooth_tool_preferences(NativePreferenceHost& host, const LineSmoothToolSettings& settings) {
    for (const auto& record : store_line_smooth_tool_preferences(settings))
        host.append(record);
}
void save_line_smooth_tool_preferences(const std::filesystem::path& root, const LineSmoothToolSettings& settings) {
    save_line_smooth_tool_preferences(root, settings, {});
}
void save_line_smooth_tool_preferences(const std::filesystem::path& root, const LineSmoothToolSettings& settings,
                                       NativePreferenceEncoding encoding) {
    const auto records = store_line_smooth_tool_preferences(settings);
    // sub_57AD20 owns and closes the base key before sub_583AA0 reopens it.
    for (const auto stage :
         {std::span<const PrefRecord>(records).first(5), std::span<const PrefRecord>(records).subspan(5)}) {
        auto writer = NativePreferenceHost::open(root, "Tool\\LineSmoothTool", 2, encoding);
        for (const auto& record : stage)
            writer->append(record);
        writer->close();
    }
}
VectorLineSmoothSettings project_line_smooth_settings(const LineSmoothToolSettings& settings, bool marked_only) {
    return {settings.smooth_level, settings.smooth_corner != 0 ? 1 : 0, settings.whole_line != 0, marked_only};
}
}  // namespace retas
