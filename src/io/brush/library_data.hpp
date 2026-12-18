#pragma once
#include "retas/brush/engine.hpp"
#include <nlohmann/json_fwd.hpp>

namespace retas::brush::library_data {
Library decode(const nlohmann::ordered_json&, std::span<const Preset> factory = {});
}
