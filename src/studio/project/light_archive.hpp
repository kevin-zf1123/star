#pragma once
#include "retas/studio/project.hpp"
#include "../strict_json.hpp"

namespace retas::studio::light_archive {
void put(exchange::Json&, const LightSnapshot&);
LightSnapshot read(const exchange::Json&);
std::string key(const std::filesystem::path&);
bool move_tracks(exchange::Json&, const std::map<FilmTrack, FilmTrack>&);
bool move_tracks(TrackRoles&, const std::map<FilmTrack, FilmTrack>&);
}  // namespace retas::studio::light_archive
