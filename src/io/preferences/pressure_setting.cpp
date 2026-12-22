#include "retas/pressure_setting.hpp"
#include <bit>
#include <string>

namespace retas {
namespace {
constexpr std::string_view leaf = "Data\\PressureSetting";
Bytes key(int index) {
    return ascii("CtrlPoint%d" + std::to_string(index + 1));
}
void bounded_count(int count) {
    if (count > 4)
        throw std::invalid_argument("Pressure preference count exceeds four stored points");
}
template <class Lookup> PressureSetting load(Lookup lookup, PressureSetting current) {
    const auto count = lookup(ascii("CtrlCount"), 4);
    if (count.status == PrefLookupStatus::Found)
        current.count = read_pref_i32(count.payload);
    bounded_count(current.count);
    for (int i = 0; i < current.count; ++i) {
        const auto point = lookup(key(i), 8);
        if (point.status != PrefLookupStatus::Found)
            return PressureSetting{};
        Reader r(point.payload);
        current.points[i] = {r.i32(), r.i32()};
    }
    return rebuild_pressure_setting(std::move(current));
}
std::int32_t little(Reader& r) {
    const auto b = r.take(4);
    return std::bit_cast<std::int32_t>(std::uint32_t(b[0]) | (std::uint32_t(b[1]) << 8) | (std::uint32_t(b[2]) << 16) |
                                       (std::uint32_t(b[3]) << 24));
}
void little(Writer& w, std::int32_t value) {
    const auto u = std::bit_cast<std::uint32_t>(value);
    for (unsigned shift : {0u, 8u, 16u, 24u})
        w.u8(std::uint8_t(u >> shift));
}
}  // namespace
PressureSetting decode_pressure_setting(std::span<const std::uint8_t> bytes) {
    Reader r(bytes);
    PressureSetting s;
    for (auto& p : s.points)
        p = {little(r), little(r)};
    for (auto& value : s.table)
        value = r.u8();
    s.count = little(r);
    return s;
}
Bytes encode_pressure_setting(const PressureSetting& s) {
    Writer w;
    for (auto p : s.points) {
        little(w, p.x);
        little(w, p.y);
    }
    w.raw(s.table);
    little(w, s.count);
    return w.data;
}
PressureSetting load_pressure_setting_preferences(std::span<const PrefRecord> records, PressureSetting current) {
    return load([&](const auto& k, std::size_t width) { return lookup_preference_record(records, k, width); },
                std::move(current));
}
PressureSetting load_pressure_setting_preferences(NativePreferenceHost& host, PressureSetting current) {
    std::uint64_t work{};
    return load([&](const auto& k, std::size_t width) { return host.lookup(k, width, work); }, std::move(current));
}
PrefArchive store_pressure_setting_preferences(const PressureSetting& s, std::span<const PrefRecord> old,
                                               PrefMergeMode mode) {
    bounded_count(s.count);
    PrefArchive pending{{ascii("CtrlCount"), pref_i32_payload(s.count)}};
    for (int i = 0; i < s.count; ++i) {
        Writer w;
        w.i32(s.points[i].x);
        w.i32(s.points[i].y);
        pending.push_back({key(i), std::move(w.data)});
    }
    return merge_preference_archives(pending, old, mode);
}
void append_pressure_setting_preferences(NativePreferenceHost& host, const PressureSetting& s) {
    for (const auto& r : store_pressure_setting_preferences(s))
        host.append(r);
}
PressureSetting load_native_pressure_setting(const std::filesystem::path& root, PressureSetting current,
                                             NativePreferenceEncoding encoding) {
    auto host = NativePreferenceHost::open(root, leaf, 1, encoding);
    if (!host)
        return current;
    auto result = load_pressure_setting_preferences(*host, std::move(current));
    host->close();
    return result;
}
void save_native_pressure_setting(const std::filesystem::path& root, const PressureSetting& s,
                                  NativePreferenceEncoding encoding) {
    // Validate the complete pending set before creating the output directory.
    const auto records = store_pressure_setting_preferences(s);
    auto host = NativePreferenceHost::open(root, leaf, 2, encoding);
    for (const auto& r : records)
        host->append(r);
    host->close();
}
}  // namespace retas
