#include "retas/paper_preferences.hpp"

namespace retas {
namespace {
constexpr const char* fields[]{"PaperStandardFrameSizeWidth",
                               "PaperStandardFrameSizeHeight",
                               "PaperMarginLeft",
                               "PaperMarginTop",
                               "PaperMarginRight",
                               "PaperMarginBottom",
                               "PaperTVFrameMarginLeft",
                               "PaperTVFrameMarginTop",
                               "PaperTVFrameMarginRight",
                               "PaperTVFrameMarginBottom"};
constexpr std::size_t max_papers = 256;
}  // namespace
PaperPreferences default_paper_preferences(NativePreferenceEncoding encoding) {
    PaperPreferences result;
    result.current = 3;
    const char* names[]{"标准", "PencilMan纸张", "STYLOS纸张", "无余白"};
    for (int i = 0; i < 4; ++i) {
        PaperPreference p;
        p.name = names[i];
        const double horizontal = i == 3 ? 0 : i == 1 ? 2.2 : 2, vertical = i == 3 ? 0 : i == 1 ? 1.65 : 1.5;
        const double values[]{i == 2 ? 22.5 : 22.57,
                              i == 2 ? 16.88 : 16.93,
                              horizontal,
                              vertical,
                              horizontal,
                              vertical,
                              2.2,
                              1.65,
                              2.2,
                              1.65};
        for (int j = 0; j < 10; ++j)
            p.lengths[j] = {values[j], 1, 144};
        result.papers.push_back(std::move(p));
    }
    try {
        for (const auto& p : result.papers)
            (void)encode_native_preference_text(p.name, encoding);
    } catch (const std::invalid_argument&) {
        const char* portable[]{"Standard", "PencilMan paper", "STYLOS paper", "No margin"};
        for (std::size_t i = 0; i < 4; ++i) {
            result.papers[i].name = portable[i];
            (void)encode_native_preference_text(result.papers[i].name, encoding);
        }
    }
    return result;
}
Bytes paper_preference_length(const Length& l) {
    Writer w(Endian::Little);
    w.f64(l.value);
    w.i32(l.unit);
    w.u32(0);
    w.f64(l.reference);
    return w.data;
}
Length load_paper_preference_length(std::span<const std::uint8_t> bytes, Length current) {
    if (bytes.size() != 24)
        throw std::invalid_argument("Paper RCLength requires24 bytes");
    Reader r(bytes, Endian::Little);
    current.value = r.f64();
    const auto unit = r.i32();
    r.u32();
    const auto dpi = r.f64();
    if (unit != -2)
        current.unit = unit;
    if (dpi > 0)
        current.reference = dpi;
    return current;
}
PaperPreferences load_paper_preferences(const std::filesystem::path& root, NativePreferenceEncoding encoding) {
    auto host = NativePreferenceHost::open(root, "PrefInfo", 1, encoding);
    if (!host)
        return default_paper_preferences(encoding);
    PaperPreferences result;
    std::int32_t count{};
    std::uint64_t work{};
    const auto size = host->lookup(ascii("PaperCount"), 4, work);
    if (size.status == PrefLookupStatus::Found)
        count = read_pref_i32(size.payload);
    const auto current = host->lookup(ascii("PaperCurrent"), 4, work);
    if (current.status == PrefLookupStatus::Found)
        result.current = read_pref_i32(current.payload);
    host->close();
    if (count > std::int32_t(max_papers))
        throw std::length_error("Paper preferences exceed256 presets");
    const auto defaults = default_paper_preferences(encoding);
    for (int i = 1; i <= count; ++i) {
        auto leaf = NativePreferenceHost::open(root, "PrefInfo\\Paper" + std::to_string(i), 1, encoding);
        if (!leaf)
            continue;
        auto p = defaults.papers[0];
        const auto name = leaf->string_value(ascii("PaperName"), work);
        if (!name)
            continue;
        const auto unit = leaf->lookup(ascii("PaperUnit"), 4, work);
        if (unit.status != PrefLookupStatus::Found)
            continue;
        p.unit = read_pref_i32(unit.payload);
        const auto dpi = leaf->lookup(ascii("PaperResolution"), 8, work);
        if (dpi.status != PrefLookupStatus::Found)
            continue;
        p.resolution = read_pref_f64(dpi.payload);
        bool valid = true;
        for (int j = 0; j < 10; ++j) {
            const auto length = leaf->lookup(ascii(fields[j]), 24, work);
            if (length.status != PrefLookupStatus::Found) {
                valid = false;
                break;
            }
            p.lengths[j] = load_paper_preference_length(length.payload, p.lengths[j]);
        }
        if (valid) {
            p.name = decode_native_preference_text(*name, encoding);
            result.papers.push_back(std::move(p));
        }
        leaf->close();
    }
    if (result.papers.empty())
        return defaults;
    if (result.current >= std::int32_t(result.papers.size()))
        result.current = 0;
    return result;
}
void save_paper_preferences(const std::filesystem::path& root, const PaperPreferences& value,
                            NativePreferenceEncoding encoding) {
    if (value.papers.size() > max_papers)
        throw std::length_error("Paper preferences exceed256 presets");
    std::vector<Bytes> names;
    for (const auto& paper : value.papers)
        names.push_back(encode_native_preference_text(paper.name, encoding));
    for (std::size_t i = 0; i < value.papers.size(); ++i) {
        const auto& p = value.papers[i];
        auto leaf = NativePreferenceHost::open(root, "PrefInfo\\Paper" + std::to_string(i + 1), 2, encoding);
        leaf->append_string(ascii("PaperName"), names[i]);
        leaf->append({ascii("PaperUnit"), pref_i32_payload(p.unit)});
        leaf->append({ascii("PaperResolution"), pref_f64_payload(p.resolution)});
        for (int j = 0; j < 10; ++j)
            leaf->append({ascii(fields[j]), paper_preference_length(p.lengths[j])});
        leaf->close();
    }
    auto host = NativePreferenceHost::open(root, "PrefInfo", 2, encoding);
    host->append({ascii("PaperCount"), pref_i32_payload(std::int32_t(value.papers.size()))});
    host->append({ascii("PaperCurrent"), pref_i32_payload(value.current)});
    host->close();
}
}  // namespace retas
