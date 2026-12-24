#pragma once
#include "retas/brush/engine.hpp"
#include <nlohmann/json_fwd.hpp>

namespace retas::brush::library_data {
Library decode(const nlohmann::ordered_json&, std::span<const Preset> factory = {});
// Backups carry all source assets, but never need the machine's tip cache.
nlohmann::ordered_json encode(const Library&, bool include_cache);
// Keep independently selectable parameters separate from the sampled material.
nlohmann::ordered_json encode_dynamics(const Dynamics&);
Dynamics decode_dynamics(const nlohmann::ordered_json&, bool normalized);
nlohmann::ordered_json parameters(const Style&);
nlohmann::ordered_json source_parameters(const Style&);
std::shared_ptr<const Style> with_parameters(const Style&, const nlohmann::ordered_json&);
}  // namespace retas::brush::library_data
