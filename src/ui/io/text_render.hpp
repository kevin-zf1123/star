#pragma once
#include "retas/document.hpp"
#include "retas/text_tool.hpp"
#include <QRectF>
namespace paintman {
struct TextLayout {QRectF bounds;QPointF text_anchor,line_anchor;};
TextLayout text_layout(const retas::Plane&);
retas::Raster render_text_plane(const retas::Plane&);
// Derived Qt glyphs never enter the native specific payload.
void cache_text_raster(retas::Plane&,QSize fallback = {},double target_dpi=0);
std::uint64_t text_cache_pixel_count(const retas::DocumentData&);
void prepare_text_rasters(retas::DocumentData&);
}
