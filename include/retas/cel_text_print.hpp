#pragma once
#include "document.hpp"
#include <optional>
#include <span>
#include <stop_token>

namespace retas {
enum class CelPrintTextFonts { None, Platform };
enum class CelPrintPlaneMode { Color, LayerPalette };
// Document-sized opaque white-paper image for the native print intermediate's
// ordinary Text/Indication, canonical General rasters (native depth/DPI dispatch)
// and 32/64 Line/Vert-Line with exact Vert children (bounded normal2
// Common/Raster8 cache; native8-to64 skip) or Temp Pure/Vert normal1 LC caches.
// Also supports certified actual32/64 normal2 Paint/Select LC/Face and
// Ruler/Shape caches with validated ownership companions. All these vector
// owners retain finite positive owner DPI within their cache context bounds;
// every nonmatching-DPI32/64 cache skips the outer transfer after preparation.
// Frame Origin/Camera outlines, safe area and marks
// draw afterwards with default preference colors. No NotPrint list; LAYP is off. Nullopt
// means another owner/child domain; admitted malformed inputs and limits throw.
// Adjust owners bind the complete saved stack's RGB tables without drawing;
// Text and present mask/scaled/RGB24 leaves retain table-free terminals.
// Private vector caches follow fresh-load block allocation: every logical
// tile retains transparent-white backing, including edge padding.
// Hidden content owners participate; Frame retains owner/child visibility.
// Nonempty Text requires the explicit platform font adapter. Source data,
// caches and history are unchanged. This function owns no printer or window.
std::optional<Raster> render_cel_text_print_image(const DocumentData&, CelPrintTextFonts = CelPrintTextFonts::None,
                                                  std::stop_token = {});
// Explicit LAYP profile for canonical General rasters, ordinary Line/Vert,
// Temp, Text/Indication, Frame and Adjust. Ordinary Line/Vert omit the final
// transfer after full cache preparation; Temp retains its colored terminal.
// Their behavior is independent of active owner/child and child mode.
// Certified Paint/Select/Ruler/Shape prepare their complete caches, then omit
// transfer. An invalid active child or active mode4 vector child rejects:
// these children cannot supply the native CRasterPlane gray path. Inactive
// selection and active child modes other than4 skip safely.
// Every native alpha read must fit its physical source tile, even at density0.
// Keep the stop argument explicit so existing three-argument calls stay valid.
std::optional<Raster> render_cel_text_print_image(const DocumentData&, CelPrintTextFonts, CelPrintPlaneMode,
                                                  std::stop_token);
// Bounded safe NotPrint family membership (up to4096 entries). Source indices
// and complete Adjust bindings remain intact; excluded content still receives
// its existing graph/cache admission, but no output or LAYP selection access.
// Excluded visible Text decodes payloads without fonts; nonempty Text also
// checks owner numeric metadata. Frame exclusion
// removes its postpass. Duplicates/unknown families have set membership only.
std::optional<Raster> render_cel_text_print_image(const DocumentData&, CelPrintTextFonts, CelPrintPlaneMode,
                                                  std::span<const std::uint32_t>, std::stop_token);
}  // namespace retas
