#include "retas/tool_preferences.hpp"
#include "retas/native_preference_host.hpp"
#include <string_view>
#include <type_traits>
#include <variant>

namespace retas {
namespace {
template <class S> struct Field {
    std::string_view key;
    std::variant<std::int32_t S::*, std::uint64_t S::*, double S::*> member;
};
// Native SetValue order: 55D8B0 and 55A780. Each owner has its own file.
constexpr Field<ShapeToolSettings> shape_fields[]{
    {"ShapeType", &ShapeToolSettings::shape_type},    {"PolygonPoints", &ShapeToolSettings::polygon_points},
    {"CreateLine", &ShapeToolSettings::create_line},  {"PenColor", &ShapeToolSettings::pen_color},
    {"PenWidthMm", &ShapeToolSettings::pen_width_mm}, {"PenWidthPx", &ShapeToolSettings::pen_width_px},
    {"CreateFill", &ShapeToolSettings::create_fill},  {"FillColor", &ShapeToolSettings::fill_color},
    {"MagnetOn", &ShapeToolSettings::magnet_on},      {"MagnetPower", &ShapeToolSettings::magnet_power},
    {"HVRateLock", &ShapeToolSettings::hv_rate_lock}, {"RateWidth", &ShapeToolSettings::rate_width},
    {"RateHeight", &ShapeToolSettings::rate_height},  {"StartCenter", &ShapeToolSettings::start_center},
    {"UseRotate", &ShapeToolSettings::use_rotate},    {"AngleLock", &ShapeToolSettings::angle_lock}};
constexpr Field<PolylineToolSettings> polyline_fields[]{{"Curve", &PolylineToolSettings::curve},
                                                        {"CloseShape", &PolylineToolSettings::close_shape},
                                                        {"CreateLine", &PolylineToolSettings::create_line},
                                                        {"PenColor", &PolylineToolSettings::pen_color},
                                                        {"PenWidthMm", &PolylineToolSettings::pen_width_mm},
                                                        {"PenWidthPx", &PolylineToolSettings::pen_width_px},
                                                        {"CreateFill", &PolylineToolSettings::create_fill},
                                                        {"FillColor", &PolylineToolSettings::fill_color},
                                                        {"MagnetOn", &PolylineToolSettings::magnet_on},
                                                        {"MagnetPower", &PolylineToolSettings::magnet_power},
                                                        {"AngleLock", &PolylineToolSettings::angle_lock}};
std::span<const std::uint8_t> label(std::string_view key) {
    return {reinterpret_cast<const std::uint8_t*>(key.data()), key.size()};
}
template <class Lookup, class S, std::size_t N> S load(Lookup lookup, S current, const Field<S> (&fields)[N]) {
    for (const auto& field : fields)
        std::visit(
            [&](auto member) {
                using T = std::remove_cvref_t<decltype(current.*member)>;
                const auto found = lookup(label(field.key), sizeof(T));
                if (found.status != PrefLookupStatus::Found)
                    return;
                if constexpr (std::is_same_v<T, std::int32_t>)
                    current.*member = read_pref_i32(found.payload);
                else if constexpr (std::is_same_v<T, std::uint64_t>)
                    current.*member = read_pref_u64(found.payload);
                else
                    current.*member = read_pref_f64(found.payload);
            },
            field.member);
    return current;
}
template <class S, std::size_t N>
PrefArchive store(const S& settings, std::span<const PrefRecord> old, PrefMergeMode mode, const Field<S> (&fields)[N]) {
    PrefArchive pending;
    pending.reserve(N);
    for (const auto& field : fields)
        std::visit(
            [&](auto member) {
                using T = std::remove_cvref_t<decltype(settings.*member)>;
                Bytes payload;
                if constexpr (std::is_same_v<T, std::int32_t>)
                    payload = pref_i32_payload(settings.*member);
                else if constexpr (std::is_same_v<T, std::uint64_t>)
                    payload = pref_u64_payload(settings.*member);
                else
                    payload = pref_f64_payload(settings.*member);
                const auto key = label(field.key);
                pending.push_back({Bytes(key.begin(), key.end()), std::move(payload)});
            },
            field.member);
    return merge_preference_archives(pending, old, mode);
}
std::uint64_t project(std::uint64_t color, ToolMaterialEnvironment env, bool line) {
    if (env.target_opacity_mode == 4) {
        // 425E70: low R*4897 + G*9611 + high B*1876, truncating at raw16.
        const auto gray =
            (4897u * std::uint16_t(color) + 9611u * std::uint16_t(color >> 16) + 1876u * std::uint16_t(color >> 32)) >>
            14;
        color = 0xffff000000000000ull | (std::uint64_t(gray) << 32) | (std::uint64_t(gray) << 16) | gray;
    } else if (line && (env.target_family == 0x21110001u || env.target_family == 0x21120001u))
        color |= 0xffff000000000000ull;
    // 55DFEC/55E0A3 and 55AF2E/55B04C test RGB, independently of alpha.
    if (env.target_depth == 1 && (color & 0x0000ffffffffffffull) == 0x0000ffffffffffffull)
        color = 0x0000ffffffffffffull;
    return color;
}
}  // namespace
ShapeToolSettings load_shape_tool_preferences(std::span<const PrefRecord> records, ShapeToolSettings current) {
    return load([&](auto key, auto width) { return lookup_preference_record(records, key, width); }, current,
                shape_fields);
}
PolylineToolSettings load_polyline_tool_preferences(std::span<const PrefRecord> records, PolylineToolSettings current) {
    return load([&](auto key, auto width) { return lookup_preference_record(records, key, width); }, current,
                polyline_fields);
}
ShapeToolSettings load_shape_tool_preferences(NativePreferenceHost& host, ShapeToolSettings current) {
    std::uint64_t work{};
    return load([&](auto key, auto width) { return host.lookup(key, width, work); }, current, shape_fields);
}
PolylineToolSettings load_polyline_tool_preferences(NativePreferenceHost& host, PolylineToolSettings current) {
    std::uint64_t work{};
    return load([&](auto key, auto width) { return host.lookup(key, width, work); }, current, polyline_fields);
}
void append_shape_tool_preferences(NativePreferenceHost& host, const ShapeToolSettings& settings) {
    for (const auto& record : store_shape_tool_preferences(settings))
        host.append(record);
}
void append_polyline_tool_preferences(NativePreferenceHost& host, const PolylineToolSettings& settings) {
    for (const auto& record : store_polyline_tool_preferences(settings))
        host.append(record);
}
PrefArchive store_shape_tool_preferences(const ShapeToolSettings& settings, std::span<const PrefRecord> old,
                                         PrefMergeMode mode) {
    return store(settings, old, mode, shape_fields);
}
PrefArchive store_polyline_tool_preferences(const PolylineToolSettings& settings, std::span<const PrefRecord> old,
                                            PrefMergeMode mode) {
    return store(settings, old, mode, polyline_fields);
}
ShapeToolSettings project_shape_tool_material(const ShapeToolSettings& settings, ToolMaterialEnvironment env) {
    auto result = settings;
    if (settings.create_line || settings.shape_type == 3)
        result.pen_color = project(settings.pen_color, env, true);
    if (settings.create_fill)
        result.fill_color = project(settings.fill_color, env, false);
    return result;
}
PolylineToolSettings project_polyline_tool_material(const PolylineToolSettings& settings, ToolMaterialEnvironment env) {
    auto result = settings;
    if (settings.create_line)
        result.pen_color = project(settings.pen_color, env, true);
    if (settings.create_fill)
        result.fill_color = project(settings.fill_color, env, false);
    return result;
}
}  // namespace retas
