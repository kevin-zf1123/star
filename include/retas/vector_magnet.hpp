#pragma once
#include "document.hpp"
#include "viewport.hpp"
#include "vector_face_render.hpp"
namespace retas {
// 604850: visible sibling Line planes; endpoints take priority over curves.
// Query and result use the owner's stored vector coordinates. power1/2/3
// admits radius32/48/80; other powers produce no hit. Read-only and bounded.
std::optional<VectorFaceVertex> vector_magnet(const Layer&, VectorFaceVertex, std::int32_t power, std::stop_token = {});
std::optional<VectorFaceVertex> vector_magnet(const Layer&, VectorFaceVertex, std::int32_t power, std::stop_token,
                                              StylosInputPlatform);
}  // namespace retas
