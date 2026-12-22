#include "retas/gradation_tool_preferences.hpp"
#include "retas/native_preference_host.hpp"
#include <string_view>
#include <unordered_map>

namespace retas {
namespace {
using Index = std::unordered_map<std::string_view, std::span<const std::uint8_t>>;
std::span<const std::uint8_t> found(const Index& index, std::string_view key, std::size_t width) {
    const auto item = index.find(key);
    if (item == index.end() || item->second.size() != width)
        return {};
    return item->second;
}
template <class Lookup> void load_i32(const Lookup& lookup, std::string_view key, std::int32_t& current) {
    const auto payload = lookup(key, 4);
    if (!payload.empty())
        current = read_pref_i32(payload);
}
void append(PrefArchive& pending, std::string_view key, Bytes payload) {
    pending.push_back({ascii(key), std::move(payload)});
}
Bytes f32_payload(float value) {
    return pref_i32_payload(std::bit_cast<std::int32_t>(value));
}
template <class Lookup> GradationToolSettings load(Lookup lookup, GradationToolSettings current) {
    if (current.stops.size() > gradation_max_stops)
        throw std::length_error("Gradation current stop count exceeds modern limit");
    auto count = static_cast<std::int32_t>(current.stops.size());
    load_i32(lookup, "NodeNum", count);
    if (count < 0 || static_cast<std::size_t>(count) > gradation_max_stops)
        throw FormatError(0, "Gradation NodeNum exceeds modern stop range");
    current.stops.resize(static_cast<std::size_t>(count), GradationStop{0xffff000000000000ull, 0.0f});
    for (std::size_t i = 0; i < current.stops.size(); ++i) {
        auto& stop = current.stops[i];
        const auto suffix = std::to_string(i);
        const auto color = lookup("Color" + suffix, 8);
        if (!color.empty())
            stop.color = read_pref_u64(color);
        const auto position = lookup("Pos" + suffix, 4);
        if (!position.empty())
            stop.position = std::bit_cast<float>(read_pref_i32(position));
    }
    const auto type = lookup("Type", 4);
    if (!type.empty())
        current.type = std::bit_cast<std::uint32_t>(read_pref_i32(type));
    load_i32(lookup, "AngleLock", current.angle_lock);
    load_i32(lookup, "Add", current.add);
    load_i32(lookup, "DitherChoice", current.dither_choice);
    return current;
}
}  // namespace
GradationToolSettings load_gradation_tool_preferences(std::span<const PrefRecord> records,
                                                      GradationToolSettings current) {
    if (records.size() > preference_archive_max_records)
        throw std::length_error("Gradation preference archive exceeds modern record limit");
    if (current.stops.size() > gradation_max_stops)
        throw std::length_error("Gradation current stop count exceeds modern limit");
    // First raw matches include malformed widths; indexed access avoids N*N.
    Index index;
    index.reserve(records.size());
    for (const auto& record : records)
        index.emplace(std::string_view(reinterpret_cast<const char*>(record.label.data()), record.label.size()),
                      record.payload);
    return load([&](std::string_view key, std::size_t width) { return found(index, key, width); }, std::move(current));
}
GradationToolSettings load_gradation_tool_preferences(NativePreferenceHost& host, GradationToolSettings current) {
    std::uint64_t work{};
    return load(
        [&](std::string_view key, std::size_t width) {
            const auto value = host.lookup(ascii(key), width, work);
            return value.status == PrefLookupStatus::Found ? value.payload : std::span<const std::uint8_t>{};
        },
        std::move(current));
}
void append_gradation_tool_preferences(NativePreferenceHost& host, const GradationToolSettings& settings) {
    for (const auto& record : store_gradation_tool_preferences(settings))
        host.append(record);
}
PrefArchive store_gradation_tool_preferences(const GradationToolSettings& settings, std::span<const PrefRecord> old,
                                             PrefMergeMode mode) {
    if (settings.stops.size() > gradation_max_stops)
        throw std::length_error("Gradation stop count exceeds modern limit");
    PrefArchive pending;
    pending.reserve(5 + 2 * settings.stops.size());
    append(pending, "NodeNum", pref_i32_payload(static_cast<std::int32_t>(settings.stops.size())));
    for (std::size_t i = 0; i < settings.stops.size(); ++i) {
        const auto suffix = std::to_string(i);
        append(pending, "Color" + suffix, pref_u64_payload(settings.stops[i].color));
        append(pending, "Pos" + suffix, f32_payload(settings.stops[i].position));
    }
    append(pending, "Type", pref_i32_payload(std::bit_cast<std::int32_t>(settings.type)));
    append(pending, "AngleLock", pref_i32_payload(settings.angle_lock));
    append(pending, "Add", pref_i32_payload(settings.add));
    append(pending, "DitherChoice", pref_i32_payload(settings.dither_choice));
    return merge_preference_archives(pending, old, mode);
}
}  // namespace retas
