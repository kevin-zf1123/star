#pragma once
#include <spiderui/catalog.hpp>
#include <array>
#include <string>
#include <string_view>
namespace retas::studio {
inline constexpr std::array<std::string_view, 3> languages{"zh-Hans", "ja", "en"};
// One translation service per UI thread. Worker tasks receive values, never the
// mutable catalog set. External project and plug-in strings bypass lookup.
spiderui::Translations& translations();
std::string tr(std::string_view key);
std::string display_title(std::string_view name);
}  // namespace retas::studio
