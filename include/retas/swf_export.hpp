#pragma once
#include "document.hpp"
#include <stop_token>
namespace retas {
// First visible exact Line221/Paint212 root; does not inspect its geometry.
bool can_export_swf(const DocumentData&) noexcept;
// Read-only native single-document FWS4 export, white background, one frame,
// 12 FPS. Empty bytes mean no eligible root. Empty geometry still emits a movie.
// Saved bounds, raw path order, stroke styles and solid/gradient fills are
// consumed without rasterization. Throws on malformed consumed data, unsafe
// numeric/bit domains, resource limits or cancellation. Does not change history.
Bytes encode_swf(const DocumentData&, std::stop_token stop = {});
}  // namespace retas
