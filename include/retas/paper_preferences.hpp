#pragma once
#include "document.hpp"
#include "native_preference_host.hpp"

namespace retas {
struct PaperPreference {
    std::string name;
    std::int32_t unit{1};
    double resolution{144};
    // Standard width/height, L/T/R/B margins, L/T/R/B TV margins.
    std::array<Length, 10> lengths;
    bool operator==(const PaperPreference&) const = default;
};
struct PaperPreferences {
    std::vector<PaperPreference> papers;
    std::int32_t current{};
    bool operator==(const PaperPreferences&) const = default;
};
PaperPreferences default_paper_preferences(NativePreferenceEncoding = {65001});
// Raw x86 RCLength in PFF uses LE f64/i32/padding/f64, not the archive
// codec's20-byte typed form. Save writes deterministic zero padding.
Bytes paper_preference_length(const Length&);
Length load_paper_preference_length(std::span<const std::uint8_t>, Length current);
PaperPreferences load_paper_preferences(const std::filesystem::path&, NativePreferenceEncoding = {});
void save_paper_preferences(const std::filesystem::path&, const PaperPreferences&, NativePreferenceEncoding = {});
struct PaperCreateOptions {
    double maximum_percent{100}, horizontal_ratio{1}, vertical_ratio{1};
    int frame_position{5};
};
// New-document preset at100 percent, unit aspect ratio and centered frame.
// Round each physical term independently, then add the margins.
BaseInfo paper_preference_base(const PaperPreference&);
BaseInfo paper_preference_base(const PaperPreference&, PaperCreateOptions);
}  // namespace retas
