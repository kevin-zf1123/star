#pragma once
#include "clip_source.hpp"

namespace retas::studio::media::clip_detail {
class ClipTiles;
class ClipStore;
using LightTargets = std::map<std::string, Id>;

// Only actual document loads materialize reference snapshots. Thumbnail
// readers never need to inflate the offscreen data of light-table layers.
void read_light_table(ReaderState&, ImportedAnimation&);
void write_light_table(ClipStore&, ClipTiles&, const ImportedAnimation&, const LightTargets&, int, int, ClipLayout*);
}  // namespace retas::studio::media::clip_detail
