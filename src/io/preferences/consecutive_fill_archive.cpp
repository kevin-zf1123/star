#include "retas/consecutive_fill_archive.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <string_view>
#include <unordered_map>

namespace retas {
namespace {
using Index = std::unordered_map<std::string_view, std::span<const std::uint8_t>>;
void validate(std::span<const PrefRecord> records) {
    if (records.size() > preference_archive_max_records)
        throw std::length_error("BFIL preference record count exceeds modern limit");
    std::size_t total{};
    for (const auto& record : records) {
        if (record.label.size() > 65535 || record.payload.size() > 32767)
            throw std::length_error("BFIL preference record width exceeds native framing");
        const auto size = 4 + record.label.size() + record.payload.size();
        if (size > preference_archive_max_bytes - total)
            throw std::length_error("BFIL preference fragment size overflow");
        total += size;
    }
}
std::span<const std::uint8_t> found(const Index& index, std::string_view label, std::size_t width) {
    const auto at = index.find(label);
    return at == index.end() || at->second.size() != width ? std::span<const std::uint8_t>{} : at->second;
}
template <class Lookup> void load_i32(const Lookup& lookup, std::string_view label, std::int32_t& value) {
    const auto p = lookup(label, 4);
    if (!p.empty())
        value = read_pref_i32(p);
}
void add(PrefArchive& records, std::string_view label, std::int32_t value) {
    records.push_back({ascii(label), pref_i32_payload(value)});
}
bool same_persisted(ConsecutiveFillItem a, ConsecutiveFillItem b) {
    a.current_row = b.current_row = 0;
    for (auto& row : a.rows)
        row.tail = 0;
    for (auto& row : b.rows)
        row.tail = 0;
    return a == b;
}
template <class Lookup> ConsecutiveFillItem load(Lookup lookup, const ConsecutiveFillItem& input) {
    if (input.rows.size() > consecutive_fill_max_rows)
        throw std::length_error("BFIL current row count exceeds modern limit");
    auto current = input;
    load_i32(lookup, "BatchItemSelect", current.selected);
    load_i32(lookup, "BatchItemFocus", current.focused);
    load_i32(lookup, "BatchItemShowDialog", current.show_dialog);
    current.show_dialog = current.show_dialog == 1 ? 1 : 0;
    load_i32(lookup, "BatchItemOwnSetting", current.own_setting);
    for (std::size_t i = 0; i < current.layers.size(); ++i) {
        const auto ordinal = std::to_string(i + 1);
        load_i32(lookup, "BatchItemMatLayerSelect" + ordinal, current.layers[i].select);
        load_i32(lookup, "BatchItemMatLayerCheck" + ordinal, current.layers[i].check);
    }
    load_i32(lookup, "BatchItemMakeAdjust", current.make_adjust);
    load_i32(lookup, "AddColumns", current.add_columns);
    load_i32(lookup, "DelColumns", current.del_columns);
    std::int32_t count{};
    load_i32(lookup, "ListSize", count);
    if (count < 0 || std::size_t(count) > consecutive_fill_max_rows)
        throw FormatError(0, "BFIL ListSize exceeds modern row range");
    current.rows.resize(std::size_t(count));
    for (std::size_t i = 0; i < current.rows.size(); ++i) {
        const auto suffix = std::to_string(i);
        auto& row = current.rows[i];
        const auto color = lookup("Color-" + suffix, 8);
        if (!color.empty())
            row.color = read_pref_u64(color);
        load_i32(lookup, "TargeX-" + suffix, row.x);
        load_i32(lookup, "TargeY-" + suffix, row.y);
        load_i32(lookup, "Done-" + suffix, row.done);
    }
    load_i32(lookup, "ShowPos", current.show_pos);
    if (current.rows.size() < 7)
        current.rows.resize(7);
    return current;
}
}  // namespace
ConsecutiveFillItem load_consecutive_fill_preferences(std::span<const PrefRecord> records,
                                                      const ConsecutiveFillItem& input) {
    validate(records);
    if (input.rows.size() > consecutive_fill_max_rows)
        throw std::length_error("BFIL current row count exceeds modern limit");
    Index index;
    index.reserve(records.size());
    for (const auto& record : records)
        index.emplace(std::string_view(reinterpret_cast<const char*>(record.label.data()), record.label.size()),
                      record.payload);
    return load([&](std::string_view key, std::size_t width) { return found(index, key, width); }, input);
}
ConsecutiveFillItem load_consecutive_fill_preferences(NativePreferenceHost& host, const ConsecutiveFillItem& input) {
    std::uint64_t work{};
    return load_consecutive_fill_preferences(host, input, work);
}
ConsecutiveFillItem load_consecutive_fill_preferences(NativePreferenceHost& host, const ConsecutiveFillItem& input,
                                                      std::uint64_t& work) {
    return load(
        [&](std::string_view key, std::size_t width) {
            const auto value = host.lookup(ascii(key), width, work);
            return value.status == PrefLookupStatus::Found ? value.payload : std::span<const std::uint8_t>{};
        },
        input);
}
void append_consecutive_fill_preferences(NativePreferenceHost& host, const ConsecutiveFillItem& item) {
    for (const auto& record : store_consecutive_fill_preferences(item))
        host.append(record);
}
PrefArchive store_consecutive_fill_preferences(const ConsecutiveFillItem& item, std::span<const PrefRecord> old,
                                               PrefMergeMode mode) {
    validate(old);
    if (item.rows.size() > consecutive_fill_max_rows)
        throw std::length_error("BFIL row count exceeds modern limit");
    PrefArchive records;
    records.reserve(45 + 4 * item.rows.size());
    add(records, "BatchItemSelect", item.selected);
    add(records, "BatchItemFocus", item.focused);
    add(records, "BatchItemShowDialog", item.show_dialog);
    add(records, "BatchItemOwnSetting", item.own_setting);
    for (std::size_t i = 0; i < item.layers.size(); ++i) {
        const auto ordinal = std::to_string(i + 1);
        add(records, "BatchItemMatLayerSelect" + ordinal, item.layers[i].select);
        add(records, "BatchItemMatLayerCheck" + ordinal, item.layers[i].check);
    }
    add(records, "BatchItemMakeAdjust", item.make_adjust);
    add(records, "AddColumns", item.add_columns);
    add(records, "DelColumns", item.del_columns);
    add(records, "ListSize", std::int32_t(item.rows.size()));
    for (std::size_t i = 0; i < item.rows.size(); ++i) {
        const auto suffix = std::to_string(i);
        const auto& row = item.rows[i];
        records.push_back({ascii("Color-" + suffix), pref_u64_payload(row.color)});
        add(records, "TargeX-" + suffix, row.x);
        add(records, "TargeY-" + suffix, row.y);
        add(records, "Done-" + suffix, row.done);
    }
    add(records, "ShowPos", item.show_pos);
    return merge_preference_archives(records, old, mode);
}
ConsecutiveFillArchive decode_consecutive_fill_archive(std::span<const std::uint8_t> bytes) {
    ConsecutiveFillArchive value;
    value.records = decode_preference_archive(bytes);
    value.item = load_consecutive_fill_preferences(value.records);
    return value;
}
Bytes encode_consecutive_fill_archive(const ConsecutiveFillArchive& value, SavePolicy policy) {
    validate(value.records);
    if (value.item.rows.size() > consecutive_fill_max_rows)
        throw std::length_error("BFIL row count exceeds modern limit");
    if (policy == SavePolicy::ExactRaw && same_persisted(value.item, load_consecutive_fill_preferences(value.records)))
        return encode_preference_archive(value.records);
    return encode_preference_archive(store_consecutive_fill_preferences(value.item, value.records));
}
}  // namespace retas
