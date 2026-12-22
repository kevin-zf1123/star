#pragma once
#include "native_preference_host.hpp"
#include <map>
#include <variant>

namespace retas {
using ApplicationPreferenceValue = std::variant<std::int32_t, std::uint64_t, double, std::string>;
// PrefInfo's ordinary application fields. Machine-owned VM defaults are
// supplied explicitly; licensing/intro state remains unshadowed in the file.
using ApplicationPreferences = std::map<std::string, ApplicationPreferenceValue, std::less<>>;
ApplicationPreferences default_application_preferences(std::string vm_folder = {}, std::int32_t vm_percent = 0);
ApplicationPreferences load_application_preferences(const std::filesystem::path&,
                                                    ApplicationPreferences current = default_application_preferences(),
                                                    NativePreferenceEncoding = {});
void save_application_preferences(const std::filesystem::path&, const ApplicationPreferences&,
                                  NativePreferenceEncoding = {});
// Native generated name advances only the counter; formatting includes the sign.
std::string next_document_name(ApplicationPreferences&);
}  // namespace retas
