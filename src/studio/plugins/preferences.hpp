#pragma once
#include "protocol.hpp"

namespace retas::studio::sdk {
// Only schema data crosses into the workbench. No plugin code runs during
// discovery, editing, validation or cancellation of the preferences dialog.
constexpr size_t preference_limit = 65536;
struct PreferenceSchema {
    unsigned version{};
    Json title, panels, defaults = Json::object();
    std::map<std::string, Json> items;
    Json resolve(std::string_view saved) const;
    std::string encode(const Json& values) const;
};
std::shared_ptr<const PreferenceSchema> preference_schema(const Json&, unsigned grants);
void validate_preference(const Json& field, const Json& value);
std::string preference_text(const Json&, std::string_view language);
bool preference_condition(const Json& ux, std::string_view name, const Json& values);
PluginPreferences preference_records(const Json&);
}  // namespace retas::studio::sdk
