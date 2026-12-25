# Render vector layers and inspect the result

[简体中文](../zh/reference/vector-rendering.zh.md) · [Documentation](../README.md)

Use `DocumentData::composite(32)` for a page image and `composite_pixel(x, y)` to inspect one page pixel. For a canvas discrepancy, check which layer supplied the color, its DPI and the kind of preview. A drawing plane can supply one color for the entire plane while the saved Lines carry individual colors.

## Compare a pixel with the page

This C++23 check accepts a decoded document and a point inside the page. It checks the [document's rendering capability](../../src/document/document.cpp) first. A successfully decoded [archive](vector-paths.md) can contain artwork outside the renderer's supported range.

```cpp
#include "retas/document.hpp"
#include <stdexcept>

retas::Pixel check_pixel(const retas::DocumentData& drawing, int x, int y) {
    if (drawing.has_unrendered_content())
        throw std::runtime_error("Incomplete drawing");
    const auto image = drawing.composite(32);
    const auto sample = drawing.composite_pixel(x, y);
    if (sample != image.pixel(x, y))
        throw std::runtime_error("Pixel mismatch");
    return sample;
}
```

The single-pixel API uses the 32-bit path. For a 64-bit comparison read `drawing.composite(64).pixel(x, y)`. A 64-bit target can exceed the memory limit even when 32-bit output succeeds. Page effects and some Paint or text settings make the single-pixel query render the whole page.

In the [mixed-DPI example](../../tests/vector_coordinate_routes_contracts.cpp), a blue Line on a 216 DPI layer at `(4, -2)` reaches page pixel `(13, 4)` at 144 DPI. At 50% layer opacity its alpha is 127 at depth 32 and 32767 at depth 64. Over opaque green, the 32-bit result is `(0, 128, 127, 255)`.

## Choose the rendering path

| Request | Geometry and material | Placement |
|---|---|---|
| [Normal page composition](../../src/document/document.cpp) | Stored Line colors and Paint materials, normally sampled twice per axis. Line and Face commands share a surface on mixed Paint layers | Matching layers render locally. Line, Vert-Line, Temp, Paint and Select with a different size or DPI use page-sized output |
| [Ordinary drawing preview](../../src/canvas/preview.cpp) | A coverage mask per Vert-Line plane and its `Common.color`. STAR can supply rendered brush material for textured strokes | The formal cache uses layer dimensions and DPI. Its ordinary transfer leaves lower layers visible at a different DPI |
| [Direct reference redraw](../../src/vector/vector_direct_context.hpp) | Line, Vert-Line, Temp, Paint and Select use their own materials at the requested quality | The matrix includes the layer origin. The destination transfer starts at zero |
| [Ruler](../../src/io/cel/vector_ruler_render.cpp) and [Shape](../../src/io/cel/vector_shape_render.cpp) | Only extension records issue commands. Supporting planes supply records | Draw an owner-local cache, then apply the layer origin once |
| [Native image and file previews](../../src/vector/render/vector_line_output.cpp) | The caller selects standard image, plain preview or quality preview. The request controls sampling, background and layer selection | Check the actual saved preview separately from page composition |

For [CEL printing](printing.md), the layer kind selects the cache and transfer rules. The print path prepares color caches at the layer DPI. A color cache at a different DPI can leave the paper unchanged even when a direct page redraw shows the stroke.

In an ordinary 32-bit drawing cache a fully covered sample contributes 255 to the byte mask regardless of Line alpha. At 2x, two covered samples out of four resolve to 127. The renderer applies plane colors in reverse plane order over transparent white and converts to straight color once for the layer. Two masks with coverage 127, blue then red, produce `(85, 1, 170, 191)`. The formal 64-bit cache leaves the fresh transparent-white surface unchanged on the 8-bit mask transfer. The [line cache tests](../../tests/vector_line_cache_contracts.cpp) cover both depths.

For textured drawing strokes, the preview removes their Line IDs from the ordinary coverage pass before adding the rendered material. This prevents a solid copy from showing through the texture. Check the [brush geometry guide](../brush-geometry.md) for the attached stroke records.

### Place a clipped or transformed image

[`VectorRenderContext`](../../include/retas/vector_render.hpp) stores output size, depth, resolution, raw units per destination pixel, origin, a half-open clip and the sampling factor. At matching DPI, 16 raw units map to a pixel. Direct redraw uses `(owner_dpi / target_dpi) * 16`. For example, 216 DPI to 144 DPI gives 24 raw units per destination pixel.

For an [affine block](../../src/vector/vector_clipboard_context.hpp), transform all four corners through the inverse matrix, truncate the four extrema toward zero and map that entire bound forward again. Expand only the right and bottom edges of the raw bound. At depth 8 or greater the base expansion is half the raw scale at 2x and three quarters at 4x, truncated to an integer. Other modes start at zero. If either forward edge falls short, add one to both expansions. The router requires finite coordinates and absolute quantized values below `2^30`. See the [rotation and reflection tests](../../tests/vector_affine_context_contracts.cpp).

## Diagnose a missing stroke or cap

The [stored Line decoder](../../src/io/cel/vector_geometry.cpp) checks connected chains and reciprocal adjacency before it omits a coincident span. When both endpoints have the same coordinates, the native stored path skips that span even with a distant quadratic control. The next span retains its original cap position. No file records change. The public `decode_vector_line_geometry` targets isolated open chains. Use document composition for closed or shared paths with stored endpoint records.

For Line, Vert-Line, Temp and Paint linework, `flags & 3` selects straight or curved geometry and fixed or variable width. Stored Shape and Ruler Lines admit retention bits `0x10` and `0x20` in addition to those two class bits and require isolated chains. A variable straight span can use a single width node at both ends. A genuine quadratic needs at least two. Repeated parameters stay in order. A straight span consumes every node, while quadratic interpolation uses the last equal parameter on the left.

A CrossPoint has fourteen 32-bit words. Words 0 and 1 give the two kinds, 2 and 3 hold Float32 trims and the remaining pairs give `point0`, `control0`, `middle`, `control1` and `point2`. A present descriptor overrides the cap even when both kinds are zero. A Line selector changes the cap assignment and leaves the physical descriptor order intact.

| Kind | Contribution |
|---|---|
| 0 or 3 | Straight connection using the two outer points |
| 1 | Include the middle point and trim original body samples |
| 2 | Sample a quadratic half through its control and the middle point |
| 4 | Include the middle point without trimming |

For kind 1, the forward side must lie strictly between the second head trim and first tail trim. The reverse side uses the first head and second tail. Only active halves impose bounds. A lower trim of 0.5 excludes a sample at 0.5. The renderer inserts no new sample there. See [stored Line cases](../../tests/vector_stored_line_contracts.cpp) and [trim tests](../../tests/vector_shape_render_contracts.cpp).

## Trace drawing order inside a block

The renderer works on physical 256 by 256 pixel blocks. Child planes draw in reverse saved order. At 1x a Line plane draws Lines backwards. At 2x it draws them forwards and flushes the accumulated samples once per plane. The renderer resolves the shared surface once for the layer. A single-pixel publication clip must preserve the original block and material coordinates.

- **Ruler** starts each block with the plane color and visits commands in saved order. A Line whose saved box intersects the block changes the current color even if its Models draw nothing. The next circle inherits that color. For raw radius 32 and scale 16, the [circle sampler](../../src/vector/render/vector_render.cpp) uses `2 * trunc(32 / 16) + 4` intervals and samples both ends. See the [color inheritance test](../../tests/vector_ruler_render_contracts.cpp).
- **Shape** visits commands backwards at 1x and forwards at 2x. Each command draws its Line and then the first Face of its Region. At 2x each part flushes separately. A Line's saved box controls the entire command if present, otherwise the outer Region box does. A misplaced Model stroke box can hide just the outline. A misplaced Line box can hide both parts.
- **Paint** processes the outer contour and then the holes in saved order. The outer bounds alone select the blocks. An edge with both sides on the same Loop breaks the emitted contour but still participates in Region queries. See the [Paint model](vector-paint.md) for ownership, material sampling and history.

The [Face renderer](../../src/vector/render/vector_face_render.cpp) pairs sorted scanline crossings when routed edges reach the block. Nested or overlapping holes can leave a filled island. If no points reach a block, the center must hit the outer contour and miss every hole. An internal line through the center can therefore exclude the entire block. [Complex Face tests](../../tests/vector_native_face_topology_contracts.cpp) and [mixed hole tests](../../tests/vector_mixed_hole_contracts.cpp) check full and clipped output.

Production rendering accepts crossings and branches with connected, identity-closed walks and reciprocal side ownership. The public [`project_vector_paint_plane`](../../include/retas/vector_face_archive.hpp) has stronger contour requirements. A document can render correctly even when that stricter check fails. Dead references, competing owners, odd crossing counts and invalid active material values require investigation.

## Soften a color boundary with Airbrush Effect

[`execute_vector_airbrush_effect`](../../include/retas/vector_airbrush_effect.hpp) replaces selected materials with a shared Texture while keeping the Border intact. It requires a visible, operable Paint or Select owner and a visible Paint child. The [CEL loader](../../src/io/cel/native_cel.cpp) marks Select layers inoperable. Check `can_apply_vector_airbrush_effect` before offering the operation.

For [adjacent red and blue rectangles](../../tests/vector_airbrush_fixture.hpp) two pixels wide, running `paintman_process colors.cel soft.cel airbrush-effect --px 1` gives this row of 8-bit RGB values in the resulting texture.

```text
(255, 0, 0)   (170, 0, 85)   (85, 0, 170)   (0, 0, 255)
```

The [implementation](../../src/tools/vector/vector_airbrush_effect.cpp) converts millimeters at owner DPI and accepts radii from 0 through 4096 pixels. It skips empty outer contours. With application bit 0 set, a cleared selection admits every remaining Region. An active selection requires a missing Face or a Face with flag 1, plus a rectangle or bitmap hit for states 2 through 4. With bit 0 clear, a zero child scope admits all remaining Regions. A nonzero scope requires Face flags 1 and `0x10000` together.

The collector sorts distinct live Color64 values, using transparent white for a missing Face. One class or fewer leaves the material unchanged. At two or more classes, even radius zero can create a Texture.

| Color classes | Mean calculation |
|---|---|
| 2 through 250 | Match pixels to sorted original colors. If two colors quantize to the same bytes, use the first complete 16-bit color |
| 251 or more | Read actual rendered pixels. Expand 8-bit channels by multiplying by 257 |

Alpha is the integer mean over all accepted samples. RGB uses only nonzero-alpha samples with equal weight. When all are transparent, RGB is white. Two passes then spread color to transparent neighbors in left, right, up, down order. Each pass reads a frozen source.

Scale each edge of the raw bounds by `layerDPI / planeDPI`, truncate toward zero and expand by one layer pixel. The scratch raster and mask still use 16 raw units per pixel. After selection cleanup, use the remaining mask extent. Expand the resulting rectangle by `radius + 1` for the texture window. With at most 250 color classes, clip the window to the layer's local bounds if they overlap. With more classes, keep the window and pad samples outside the layer with transparent white. The Texture has flags `0x12`, scales 16 and a raw origin computed from the child-to-owner DPI ratio. The history window uses the same ratio before the Paint history code adds its 16-unit margin. The [effect tests](../../tests/vector_airbrush_effect_contracts.cpp) check the boundary colors, window and 250/251 changeover.

## Handle failures before export

Check hidden siblings and the active material even when the visible curve looks valid. The [preparation code](../../src/vector/render/vector_stored_render_costs.hpp) counts geometry, repeated draw commands, full physical tiles, scratch storage and texture decoding. A small clip can still need the complete source. For embedded textures, cancellation is checked around decompression and during tile processing.

The public geometry renderer reports invalid inputs with `std::invalid_argument`, exhausted limits with `std::length_error` and cancellation with `std::runtime_error`. Keep the source archive available when a draw fails. A retained thumbnail alone cannot establish that every layer can be exported.
