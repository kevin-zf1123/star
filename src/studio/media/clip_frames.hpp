#pragma once
#include "clip_store.hpp"

namespace retas::studio::media::clip_detail {
std::optional<AnimationPaper> read_frames(const ReaderState&);
void write_frames(ClipStore&, const std::optional<AnimationPaper>&, unsigned width, unsigned height);
}  // namespace retas::studio::media::clip_detail
