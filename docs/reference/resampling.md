# Resample a drawing without losing plane alignment

[简体中文](../zh/reference/resampling.zh.md) · [Documentation](../README.md)

Use [`resolution_raster`](../../include/retas/resolution_raster.hpp) for one raster. Use [`Document::change_image_resolution`](../../src/document/document_geometry.cpp) when the other planes, vector geometry and page metadata must move with it. [Change canvas size](canvas-geometry.md) when you only want more space around the artwork.

## Clip first, then scale

The raster function clips a positive source rectangle to the logical image, then maps the intersection across the output. A request that misses the source produces an empty sparse raster with the requested dimensions. The result owns its tiles. Keep the source and any mutable aliases stable until the call returns.

```cpp
#include <retas/resolution_raster.hpp>
#include <cassert>

void check_clipped_resize() {
    retas::Raster source(4, 1, 32, 144);
    const auto red = retas::Pixel::rgba8(255, 0, 0);
    const auto blue = retas::Pixel::rgba8(0, 0, 255);
    source.set_pixel(2, 0, red);
    source.set_pixel(3, 0, blue);
    const auto out = retas::resolution_raster(source, {2, 0, 4, 1}, 4, 1, 144);
    assert(out.pixel(0, 0) == red && out.pixel(1, 0) == red);
    assert(out.pixel(2, 0) == blue && out.pixel(3, 0) == blue);
}
```

Only two source pixels lie in the rectangle. Both are duplicated. To leave the last two pixels empty instead, copy into a larger canvas.

## Map a plane to the page

Let `r` be the old plane DPI divided by the old layer DPI. A 144 dpi layer with a 1152 dpi correction plane has `r = 8`. A 160 × 96 page therefore needs 1280 × 768 physical samples for that plane. Each [tile](../../include/retas/raster.hpp) still holds 256 × 256 samples. A full 256 × 256 page tile covers eight tiles across and eight down on the correction plane.

| Operation | Mapping |
| --- | --- |
| Crop | For raster data subtract the layer offset from each target edge, multiply each edge by `r` and truncate toward zero. Subtract converted edges to find the extent. |
| Change resolution | The source starts at the negative sum of the layer and plane offsets. Multiply the old and new page sizes by `r` separately and truncate. Set the plane origin to zero and its DPI to the effective page DPI times `r`. |
| Preserve metadata | Frame, text and vector data have dedicated handlers. Frame origin conversion uses the old DPI. Text keeps its layer origin. |

Rounding the width once can give the wrong edge. At `r = 1.5`, the interval [1, 3) maps to [1, 4). At [1, 2) the converted width is 2 even though truncating the scaled width alone gives 1.

## Choose the sample rule

[The raster worker](../../src/canvas/raster/resolution_raster.cpp) checks these cases in order for the public same-depth call.

1. **Equal extents.** A full identity copies complete backing blocks, including edge padding. A partial identity copies the requested samples. A horizontally unaligned 2-bit copy turns undefined code 1 into code 0.
2. **1-bit image.** The worker maps blocks with signed 32-bit integer products and divisions. Each sample covers at least one row and column. A strict majority of set bits produces 1. A tie produces 0.
3. **Both axes shrink exactly by 2 or 4.** Sum each raw channel over a 2 × 2 or 4 × 4 block. Shift right by two or four bits to round down.
4. **Other ratios.** Accumulate each source pixel in proportion to its overlap with the output footprint. The worker advances the two boundaries by repeated binary64 addition, sums across each row, then combines rows. The [numeric conversion](../../include/retas/numeric.hpp) rounds through thousandths and sends exact half ties toward zero.

For an output sample with footprint area `A`, an overlapping source sample with area `a` contributes `value × a / A` to a channel. A 3-to-2 reduction of the gray values 0, 90 and 180 gives 30 and 150.

| Depth | Storage and channel behavior |
| --- | --- |
| 1, 2 | Most significant sample first. In 2-bit storage 0 is clear, 2 white and 3 black. The general area path thresholds black coverage at 127. Half and quarter reductions first clear alpha up to 127, then choose black below gray 127 or white otherwise. |
| 8, 16 | A gray byte, or an alpha byte followed by a gray byte. The latter stores `(B + 4G + 2R) / 7` for gray. |
| 24 | BGR bytes. A missing block contributes white to general area sampling and zero to the reduction shortcuts. |
| 32, 64 | BGRA bytes or little-endian 16-bit channels. Each channel is sampled independently, including alpha. |

A sparse input can produce a dense output. The general path writes every sample. The worker accounts for the entire padded destination before allocating backing blocks. See [Capacity and failure handling](capacity.md) and the [raster cases](../../tests/resolution_raster_contracts.cpp).

## Transform the stored vectors

[Vector geometry](../../src/document/vector_document_geometry.cpp) uses sixteenths of a pixel. Image Size and Trim translate the point pools by `(−16x, −16y)` for the global target origin. Fit and Paper use each layer's local crop rectangle. Both paths keep pool identities, order, references and unrecognized suffixes.

For resolution changes, divide the new page dimensions by the old ones to obtain `Sx` and `Sy`. On the X axis the worker rounds `16 × layerX × Sx` to the nearest integer with half ties away from zero. It adds that translation to `rawX × Sx` and truncates once. The Y axis uses `Sy`. Half-widths use the horizontal scale and return to binary32. Model, line and loop bounds are rebuilt from the transformed points and widths.

The [material worker](../../src/vector/geometry/vector_material_geometry.cpp) projects linear gradients using the transformed axis and normal. It evaluates a radial gradient in 36 directions spaced 5 degrees apart and uses the first maximum. A texture moves its origin and transforms its two basis vectors. If a basis vector is zero the scalar parameters stay unchanged. Embedded texture pixels remain encoded.

For compatibility tests, compare [stored vector coordinates](../../tests/vector_document_geometry_contracts.cpp), [materials](../../tests/vector_material_geometry_contracts.cpp) and the [Ruler and Shape extensions](../../tests/vector_extension_archive_contracts.cpp) separately. In particular, the primary lengths use binary32 and the extra Ruler lengths use binary64, so a one-unit difference can be correct.
