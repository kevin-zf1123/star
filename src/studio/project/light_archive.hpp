#pragma once
#include "retas/studio/project.hpp"
#include "../strict_json.hpp"

namespace retas::studio::light_archive {
void put(exchange::Json&, const LightSnapshot&);
LightSnapshot read(const exchange::Json&);
std::string key(const std::filesystem::path&);
} // namespace retas::studio::light_archive
