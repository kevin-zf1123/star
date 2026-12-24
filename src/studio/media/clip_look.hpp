#pragma once
#include "clip_source.hpp"

namespace retas::studio::media::clip_detail {
class ClipStore;
using TrackLooks = std::map<std::pair<Id, Id>, StageLook>;
// Recover track-level controls before decoding any cel. The native
// folder opacity must contribute to the composite exactly once.
TrackLooks read_track_looks(ReaderState&);
bool write_track_looks(ClipStore&, const ClipLayout&, Chunks* original = nullptr);
}  // namespace retas::studio::media::clip_detail
