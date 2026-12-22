#include "retas/color_preferences.hpp"
#include <string>
#include <algorithm>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlwapi.h>
#endif

namespace retas {
namespace {
std::span<const std::uint8_t> label(std::string_view value) {
    return {reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
}
template <class T> T field(NativePreferenceHost& host, std::string_view key, T current, std::uint64_t& work) {
    const auto item = host.lookup(label(key), sizeof(T), work);
    if (item.status != PrefLookupStatus::Found)
        return current;
    Reader input(item.payload);
    if constexpr (sizeof(T) == 2)
        return T(input.u16());
    else if constexpr (sizeof(T) == 4)
        return T(input.i32());
    else
        return T(input.u64());
}
void append(NativePreferenceHost& host, std::string_view key, Bytes payload) {
    host.append({ascii(key), std::move(payload)});
}
// Chart paths remain ACP bytes in the owner. Decode only at the filesystem
// boundary; invalid text is not a missing file and must never clear a profile.
std::span<const std::uint8_t> path_prefix(std::span<const std::uint8_t> raw) {
    const auto bounded = raw.first(std::min(raw.size(), std::size_t(32768)));
    const auto end = std::find(bounded.begin(), bounded.end(), 0);
    if (std::size_t(end - bounded.begin()) > 32767)
        throw std::length_error("Color chart preference path exceeds32767 bytes");
    return bounded.first(end - bounded.begin());
}
std::filesystem::path chart_path(std::span<const std::uint8_t> raw, NativePreferenceEncoding encoding) {
    const auto text = decode_native_preference_text(path_prefix(raw), encoding);
    if (std::ranges::any_of(text, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::invalid_argument("Control character in color chart path");
#ifndef _WIN32
    // Foreign Windows paths need an explicit mapping. In particular, a DBCS
    // trail 5C is not a separator: inspect decoded text, never the raw bytes.
    if (text.find('\\') != std::string::npos || text.find(':') != std::string::npos || text.starts_with("//"))
        throw std::invalid_argument("Windows color chart path requires a host path mapping");
#endif
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
ColorChartReference prepare_reference(const ColorChartReference& value, NativePreferenceEncoding encoding) {
    const auto prefix = path_prefix(value.path);
    const auto path = chart_path(prefix, encoding);
    ColorChartReference current{Bytes(prefix.begin(), prefix.end()), value.visible};
    if (!path.empty() && !std::filesystem::exists(path))
        current.path.clear();
#ifdef _WIN32
    // RCFilePath::GetFullPath copies the spelling and removes trailing
    // backslashes only for non-roots; it does not make a relative path absolute.
    if (!current.path.empty() && !PathIsRootW(path.c_str())) {
        auto text = decode_native_preference_text(current.path, encoding);
        while (!text.empty() && text.back() == '\\')
            text.pop_back();
        current.path = encode_native_preference_text(text, encoding);
    }
#endif
    return current;
}
bool is_ccf(const std::filesystem::path& path) {
    // Native GetFileName removes terminal backslashes before _splitpath.
    // Its last-dot rule also treats the entire filename ".ccf" as CCF.
    auto text = path.u8string();
    while (!text.empty() && text.back() == u8'\\')
        text.pop_back();
    if (text.size() < 4)
        return false;
    const auto suffix = std::u8string_view(text).substr(text.size() - 4);
    return suffix[0] == u8'.' && (suffix[1] == u8'c' || suffix[1] == u8'C') &&
           (suffix[2] == u8'c' || suffix[2] == u8'C') && (suffix[3] == u8'f' || suffix[3] == u8'F');
}
void write_reference(const std::filesystem::path& root, std::size_t index, const ColorChartReference& value,
                     NativePreferenceEncoding encoding) {
    const auto key = "ColorChartPalette\\ColorChartPalette" + std::string(1, char('A' + index));
    auto writer = NativePreferenceHost::open(root, key, 2, encoding);
    append_chart_reference_preferences(*writer, value);
    writer->close();
}
void save_reference(const std::filesystem::path& root, std::size_t index, const ColorChartReference& value,
                    NativePreferenceEncoding encoding) {
    write_reference(root, index, prepare_reference(value, encoding), encoding);
}
ColorChartReference read_reference(const std::filesystem::path& root, std::size_t index,
                                   NativePreferenceEncoding encoding) {
    const auto key = "ColorChartPalette\\ColorChartPalette" + std::string(1, char('A' + index));
    auto reader = NativePreferenceHost::open(root, key, 1, encoding);
    auto current = reader ? load_chart_reference_preferences(*reader) : ColorChartReference{};
    const auto path = chart_path(current.path, encoding);
    if (!path.empty() && !std::filesystem::exists(path))
        current.path.clear();
    return current;
}
}  // namespace
Palette80 load_palette_preferences(NativePreferenceHost& host, Palette80 current) {
    std::uint64_t work{};
    current.current_sample = field(host, "CurrentSample", current.current_sample, work);
    current.color_mode = field(host, "ColorMode", current.color_mode, work);
    // Native leaves this temporary uninitialized when its getter fails.
    // The safe profile keeps entries unless an exact-width count is 80.
    const auto count = host.lookup(label("ColorCount"), 4, work);
    if (count.status != PrefLookupStatus::Found || read_pref_i32(count.payload) != 80)
        return current;
    for (std::size_t i = 0; i < 80; ++i) {
        const auto value = host.lookup(label("Color" + std::to_string(i + 1)), 8, work);
        if (value.status != PrefLookupStatus::Found)
            break;
        current.entries[i] = color_state_pixel(Reader(value.payload).u64());
    }
    return current;
}
CurrentColorState load_current_color_preferences(NativePreferenceHost& host, CurrentColorState current) {
    std::uint64_t work{};
    current.foreground = color_state_pixel(field(host, "ForegroundColor", color_state_word(current.foreground), work));
    current.background = color_state_pixel(field(host, "BackgroundColor", color_state_word(current.background), work));
    current.use_alpha = field(host, "UseAlpha", current.use_alpha, work);
    return current;
}
ColorChartReference load_chart_reference_preferences(NativePreferenceHost& host) {
    std::uint64_t work{};
    ColorChartReference result;
    if (auto path = host.string_value(label("ColorChartPath"), work))
        result.path = std::move(*path);
    result.visible = field(host, "ColorChartPaletteVisivle", std::int32_t{}, work);
    return result;
}
ColorReplacePreferences load_color_replace_preferences(NativePreferenceHost& host, ColorReplacePreferences current) {
    std::uint64_t work{};
    current.add_columns = field(host, "AddColumns", current.add_columns, work);
    current.del_columns = field(host, "DelColumns", current.del_columns, work);
    const auto count = field(host, "ListSize", std::int32_t{}, work);
    if (count < 0 || count > 65535)
        throw std::invalid_argument("Unsafe ColorReplace preference row count");
    const auto initialized = std::max(std::size_t(7), current.rules.size());
    current.rules.resize(std::size_t(count));
    for (int i = 0; i < count; ++i) {
        auto& row = current.rules[std::size_t(i)];
        const auto source = host.lookup(label("ColorSrc-" + std::to_string(i)), 8, work);
        const auto destination = host.lookup(label("ColorDst-" + std::to_string(i)), 8, work);
        const auto done = host.lookup(label("Done-" + std::to_string(i)), 4, work);
        // Additional native POD slots have no initialized fallback. Require
        // all three fields instead of inventing their unknown stack/heap data.
        if (std::size_t(i) >= initialized &&
            (source.status != PrefLookupStatus::Found || destination.status != PrefLookupStatus::Found ||
             done.status != PrefLookupStatus::Found))
            throw std::invalid_argument("Uninitialized native ColorReplace preference row");
        if (source.status == PrefLookupStatus::Found)
            row.source = color_state_pixel(Reader(source.payload).u64());
        if (destination.status == PrefLookupStatus::Found)
            row.destination = color_state_pixel(Reader(destination.payload).u64());
        if (done.status == PrefLookupStatus::Found)
            row.done = read_pref_i32(done.payload);
    }
    while (current.rules.size() < 7)
        current.rules.push_back(ColorReplaceRule{});
    return current;
}
void append_palette_preferences(NativePreferenceHost& host, const Palette80& palette) {
    append(host, "CurrentSample", pref_i32_payload(palette.current_sample));
    Writer mode;
    mode.u16(palette.color_mode);
    append(host, "ColorMode", std::move(mode.data));
    append(host, "ColorCount", pref_i32_payload(80));
    for (std::size_t i = 0; i < 80; ++i)
        append(host, "Color" + std::to_string(i + 1), pref_u64_payload(color_state_word(palette.entries[i])));
}
void append_current_color_preferences(NativePreferenceHost& host, const CurrentColorState& current) {
    append(host, "ForegroundColor", pref_u64_payload(color_state_word(current.foreground)));
    append(host, "BackgroundColor", pref_u64_payload(color_state_word(current.background)));
    append(host, "UseAlpha", pref_i32_payload(current.use_alpha));
}
void append_chart_reference_preferences(NativePreferenceHost& host, const ColorChartReference& reference) {
    host.append_string(label("ColorChartPath"), reference.path);
    append(host, "ColorChartPaletteVisivle", pref_i32_payload(reference.visible));
}
void append_color_replace_preferences(NativePreferenceHost& host, const ColorReplacePreferences& preferences) {
    if (preferences.rules.size() > 65535)
        throw std::length_error("Too many ColorReplace preference rows");
    append(host, "AddColumns", pref_i32_payload(preferences.add_columns));
    append(host, "DelColumns", pref_i32_payload(preferences.del_columns));
    append(host, "ListSize", pref_i32_payload(std::int32_t(preferences.rules.size())));
    for (std::size_t i = 0; i < preferences.rules.size(); ++i) {
        const auto& row = preferences.rules[i];
        append(host, "ColorSrc-" + std::to_string(i), pref_u64_payload(color_state_word(row.source)));
        append(host, "ColorDst-" + std::to_string(i), pref_u64_payload(color_state_word(row.destination)));
        append(host, "Done-" + std::to_string(i), pref_i32_payload(row.done));
    }
}
ColorPreferences load_color_preferences(const std::filesystem::path& root) {
    return load_color_preferences(root, {});
}
ColorPreferences load_color_preferences(const std::filesystem::path& root, NativePreferenceEncoding encoding) {
    ColorPreferences result;
    if (auto reader = NativePreferenceHost::open(root, "Data\\ColorPalette", 1, encoding))
        result.palette = load_palette_preferences(*reader);
    if (auto reader = NativePreferenceHost::open(root, "Data\\AppColor", 1, encoding))
        result.current = load_current_color_preferences(*reader);
    for (std::size_t i = 0; i < 5; ++i)
        result.charts[i] = read_reference(root, i, encoding);
    return result;
}
void save_color_preferences(const std::filesystem::path& root, const ColorPreferences& preferences) {
    save_color_preferences(root, preferences, {});
}
void save_color_preferences(const std::filesystem::path& root, const ColorPreferences& preferences,
                            NativePreferenceEncoding encoding) {
    // Reject every path admission error before the first leaf is published.
    // Subsequent Close/I/O failures retain the original ordered-leaf semantics.
    std::array<ColorChartReference, 5> references;
    for (std::size_t i = 0; i < 5; ++i)
        references[i] = prepare_reference(preferences.charts[i], encoding);
    auto palette = NativePreferenceHost::open(root, "Data\\ColorPalette", 2, encoding);
    append_palette_preferences(*palette, preferences.palette);
    palette->close();
    auto current = NativePreferenceHost::open(root, "Data\\AppColor", 2, encoding);
    append_current_color_preferences(*current, preferences.current);
    current->close();
    for (std::size_t i = 0; i < 5; ++i)
        write_reference(root, i, references[i], encoding);
}
ColorChartPaletteState restore_color_chart_palette(const std::filesystem::path& root, std::size_t index) {
    return restore_color_chart_palette(root, index, {});
}
ColorChartPaletteState restore_color_chart_palette(const std::filesystem::path& root, std::size_t index,
                                                   NativePreferenceEncoding encoding) {
    if (index >= 5)
        throw std::out_of_range("Color chart palette slot");
    auto reference = read_reference(root, index, encoding);
    const auto path = chart_path(reference.path, encoding);
    if (path.empty() || !std::filesystem::exists(path)) {
        reference.path.clear();
        return {std::move(reference), ColorChartDocument{}};
    }
    // The native owner treats only CCF specially; every other extension takes
    // the ordinary RCDocument/RCC path, including its failure-time path clear.
    const auto format = is_ccf(path) ? ColorChartFormat::Ccf : ColorChartFormat::Rcc;
    try {
        ColorChartDocument document(decode_color_chart(read_file(path), format));
        document.path = path;
        return {reference, std::move(document)};
    } catch (...) {
        if (format == ColorChartFormat::Rcc)
            reference.path.clear();
        // Preserve the primary load error. This modern policy also suppresses
        // preparation errors, beyond the native destructor-only Close guard.
        try {
            save_reference(root, index, reference, encoding);
        } catch (...) {
        }
        throw;
    }
}
void save_color_chart_palette(const std::filesystem::path& root, std::size_t index, ColorChartPaletteState& state) {
    save_color_chart_palette(root, index, state, {});
}
void save_color_chart_palette(const std::filesystem::path& root, std::size_t index, ColorChartPaletteState& state,
                              NativePreferenceEncoding encoding) {
    if (index >= 5)
        throw std::out_of_range("Color chart palette slot");
    const auto text = state.document.path.u8string();
    if (text.find(char8_t{}) != std::u8string::npos)
        throw std::invalid_argument("NUL in color chart document path");
    const auto raw = encode_native_preference_text(
        std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), encoding);
    auto reference = prepare_reference({raw, state.reference.visible}, encoding);
    // Encoding and existence admission complete before mutating live state.
    if (reference.path.empty())
        state.document.path.clear();
    state.reference = std::move(reference);
    write_reference(root, index, state.reference, encoding);
}
}  // namespace retas
