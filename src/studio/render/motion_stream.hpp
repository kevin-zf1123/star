#pragma once
#include "retas/studio/motion.hpp"

namespace retas::studio {
// Consume the exposure list in order. A cache hit emits the frame through
// reuse and skips both film rendering and composition for that exposure.
void stream_motion(MotionPlan& plan,
                   const std::filesystem::path& worker,
                   unsigned threads,
                   ThumbnailRequest,
                   std::stop_token,
                   std::atomic_size_t& ready,
                   std::shared_ptr<RenderCache>,
                   const std::function<void(std::size_t, Thumbnail&&)>& publish,
                   const std::function<bool(std::size_t)>& reuse);
} // namespace retas::studio
