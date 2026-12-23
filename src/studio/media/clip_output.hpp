#pragma once
#include "clip.hpp"

namespace retas::studio::media::clip_detail {
class ClipStore;
class ClipTiles;
void write_paper_layer(ClipStore&, ClipTiles&, int, std::int64_t, const Bytes&, const ClipPaper&);
void write_stage_layer(ClipStore&, std::int64_t, const StageNode&, double frame, bool disable = false);
void write_art_track(ClipStore&, const ImportedTimeline&, std::size_t, const ImportedTrack&, std::int64_t id,
                     std::int64_t bank, std::int64_t timeline, std::int64_t next, const Bytes& uuid, int kind,
                     const StageNode* node = nullptr);
std::string layer_name(const Bytes&, NativePreferenceEncoding);
inline bool drawing_planes(const retas::Layer& l) {
    return !l.opaque && !l.planes.empty() &&
           (l.family == 0x22100000 || l.family == 0x24400000 || l.family == 0x12000200 || l.family == 0x14002000 ||
            (l.family == 0x10000100 && l.planes.size() > 1));
}
std::string plane_name(std::string owner, const retas::Layer&, std::size_t, NativePreferenceEncoding);
void isolate_plane(retas::Layer& one, const retas::Layer&, std::size_t, std::string_view, NativePreferenceEncoding);
struct Mixer {
    Bytes bytes;
    std::uint32_t uncompressed{};
};
Bytes compressed(std::span<const std::uint8_t>);
void write_name(Writer&, std::string_view);
Mixer encode_mixer(const ImportedTimeline&, std::size_t column, const ImportedTrack&, bool legacy,
                   const StageNode* node = nullptr);
Bytes track_value_map(const ImportedTimeline&, std::size_t column, const ImportedTrack&,
                      const StageNode* node = nullptr);
Mixer encode_media_mixer(const ImportedTimeline&, const MediaClip&, std::string_view object, bool legacy);
Bytes media_value_map(const MediaClip&, const ImportedTimeline&);
}  // namespace retas::studio::media::clip_detail
