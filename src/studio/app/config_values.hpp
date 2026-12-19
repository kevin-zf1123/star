#pragma once
#include "../strict_json.hpp"

namespace retas::studio {
struct Preferences;
namespace config {
using exchange::Json;
// Shared by the local preferences file and the in-memory comparison.
Json encode_preferences(const Preferences&, Json root = Json::object());
Preferences decode_preferences(const Json&);
}  // namespace config
}  // namespace retas::studio
