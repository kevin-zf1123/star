#pragma once

#include "raster_stroke.hpp"
#include "raster.hpp"
#include <optional>

namespace retas {

// Active PNCL's independent fixed packet(sub_53D580). It has no tool provider,
// adjustable width, pressure setting, or persistence schema.
// The caller validates canonical offscreen format, plane write mode and
// coordinate/DPI mapping. Exact11110001 uses the native mainline mask route.
// Pencil's initial-pixel color/transmit adapter is separate: this helper must
// only be used with a draw color already resolved by the caller. Passing an
// unchanged direct color to the pixel kernel does not implement that adapter.
RasterStrokeRuntime configure_pencil_stroke(const RasterStrokeTargetContext& target);

// Normal32/64 initial-color path: compare all four packed high bytes before
// applying a plane fixed color. The raw0x10 key bypass skips only that compare.
// The native transmit sentinel resolves to white with alpha8=1 at seed time.
Pixel resolve_pencil_seed_color(Pixel current, Pixel initial, std::optional<Pixel> fixed_color = {},
                                bool bypass_same_color = false) noexcept;
struct PencilStrokeColor {
    Pixel seed, writeback;
};
// 53D690 picked-color comparison and53DAB0 preview marker are separate from
// the53D0D0 final color. Subtype4 compares red against destination alpha.
PencilStrokeColor resolve_pencil_raster_color(Pixel current, Pixel initial, int depth, bool alpha_only, bool grad_line,
                                              std::optional<Pixel> fixed_color = {},
                                              bool bypass_same_color = false) noexcept;

}  // namespace retas
