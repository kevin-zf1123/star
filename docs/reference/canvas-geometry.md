# Change the canvas, crop a cel or resample a page

[简体中文](../zh/reference/canvas-geometry.zh.md) · [Documentation](../README.md)

Choose the operation by what should happen to the drawing outside the new bounds. STAR can hide that area while keeping the original strokes editable. The CEL/DGA commands below produce a new page from the selected rectangle.

| Goal | Entry point | Effect |
| --- | --- | --- |
| Reveal a margin or adjust framing while drawing | **Edit > Change Canvas Size** or **Resize All Cels** | Keeps the scale and DPI. Expanding the boundary can reveal artwork again. |
| Crop or pad around an anchor | `image-size` | Translates the page origin and copies samples into the requested bounds. |
| Crop to a selection | `trim` | Intersects a rectangle with the page in selection coordinates. |
| Set pixel count and resolution | `image-resolution` | Rebuilds the planes at the requested pixel dimensions. |
| Fit the paper to frame guides | [Frame and paper commands](frames-and-guides.md) | Uses the stored frame corners, paper sides and placement rules. |
| Mirror or turn the entire page | `mirror-horizontal`, `mirror-vertical`, `rotate-left`, `rotate-right` | Changes all supported layers together. A quarter turn exchanges width and height. |

## Adjust a working cut

Drag the boundary in STAR, hold Space to pan and press Enter to apply. A CLIP cut shares one canvas across its cels. **Resize All Cels** skips pinned references and read-only drawings. For different original sizes, the chosen point on the 3 × 3 grid stays aligned across drawings. See [Create, open and save](../studio.md#create-open-and-save).

[CanvasChange](../../src/studio/project/canvas_size.cpp) captures the current drawing key, owner, history position, selection generation and bounds for each participating cel. The worker builds each replacement document privately. On the editor thread, `exchange` checks the complete set before swapping any document. An intervening edit invalidates the operation. Finish floating selections, transforms, frame moves and text editing before resizing.

The layer backing covers the union of the new page and the existing layer. The worker translates vector records in sixteenths of a pixel, shifts raster brush samples and footprints, and moves guides and the grid with the page origin. It reframes masks in their own coordinate spaces. [The editor](../../src/studio/app/canvas_size.cpp) submits one canvas edit to the history category configured for this operation. The prepared alternate documents make the same exchange usable for undo and redo.

## Try the CEL commands

Run from the repository root after [building the CLI](../command-line.md). The fixture is 2340 × 1654 at 144 dpi. These commands keep the source intact.

```sh
process=build/core/paintman_process
src=tests/fixtures/blank_001.cel
out=$(mktemp -d)
"$process" "$src" "$out/center.cel" image-size --image-width 160 0 144 --image-height 96 0 144 --image-placement 9
"$process" "$src" "$out/crop.cel" trim --trim-rect 20 10 100 60
"$process" "$src" "$out/resampled.cel" image-resolution --resolution-pixels 120 90 --resolution-dpi 200 --image-width 120 0 200 --image-height 90 0 200
"$process" "$src" "$out/turned.cel" rotate-left
```

The first command reports `target_x=1090` and `target_y=779`. The second starts at (20, 10) and keeps 100 × 60 pixels. The last two produce 120 × 90 at 200 dpi and 1654 × 2340 respectively. Each command emits a JSON result. A command can write a file even if the result reports no change.

### Anchor and trim coordinates

[ImageSizeRequest](../../include/retas/document_geometry.hpp) uses the same placement numbers as `--image-placement`. They run clockwise from the top left with the center last.

| Left | Center | Right |
| --- | --- | --- |
| 1 | 2 | 3 |
| 8 | 9 | 4 |
| 7 | 6 | 5 |

For each axis, subtract the new size from the old size. The starting edge uses zero, the middle uses half the difference truncated toward zero and the ending edge uses the full difference. Placement 10 uses the negative of `--image-custom x y`. Expanding by three pixels at the center places one extra pixel before the original and two after it. Image Size accepts 64 to 20,000 pixels on each axis.

`--trim-rect x y width height` is in the coordinate system of the selection mask. For `--trim-origin ox oy`, the page begins at (−ox, −oy) in that system. `trim_packet` reads the selection bounds and origin. `can_trim_document` checks for a nonzero state. The worker uses the supplied rectangle directly. Empty intersections and same-sized targets leave the page alone.

### Resolution and physical lengths

Each `--image-width` or `--image-height` takes a value, unit and reference dpi. Unit 0 means pixels at the reference dpi. Other supported units include centimeters (1), millimeters (2), inches (3), points (5) and quarter millimeters (6). At 288 dpi, a length of `100 0 144` spans 200 pixels.

For `image-resolution`, `--resolution-pixels` sets the output grid independently of the two physical lengths. `--resample 0` keeps the existing document DPI. A change to either pixel dimension still resizes the backing. The default, `--resample 1`, also applies the requested DPI.

| [BaseInfo](../../include/retas/document.hpp) field | Value after resolution |
| --- | --- |
| `lengths[0..1]` | Pixel width and height referenced to the effective DPI |
| `lengths[2..5]` | In frame mode 0, the integer page center followed by page size. A Frame layer can shift the stored origin in other modes. |
| `lengths[6..9]` and `lengths[12..13]` | Existing paper sides and insets |
| `lengths[14..15]`, `dialog_dpi` | Requested lengths and requested DPI, including when the document DPI stays unchanged |

When copying a length, the worker always writes the value. Unit −2 keeps the destination unit. Only a positive reference replaces the previous reference. The [sampling rules](resampling.md) explain how individual rasters, vector points and brush widths change.

## Commit and undo

The [geometry worker](../../src/document/document_geometry.cpp) stages the document and selection, settles floating content where required and checks every participating layer, including hidden and locked layers. It rechecks the original data, selection and active editing sessions before publication. Invalid layers, cancellation or a stale source leave the live drawing intact.

A changed Image Size, Trim or Fit clears selection and both history directions. Accepting Resolution does this even for a metadata-only update. Read `metadata_changed` separately from `geometry_changed`. A same-size Image Size can still settle a floating selection. Passing `--geometry-confirm 0` declines the edit. Keep the input when a reversible copy is needed.

Whole-page mirrors and turns have inverse history. The [page worker](../../tests/page_geometry_contracts.cpp) uses kinds 28 through 31 for the four commands in table order. Their native spellings are `CEL_MIRRER_HORZ`, `CEL_MIRRER_VERT`, `CEL_ROTATE_LEFT` and `CEL_ROTATE_RIGHT`. To move only a selected region, use [floating selection](floating-selection.md).

The [geometry cases](../../tests/document_geometry_contracts.cpp) cover placement, trimming and publication. The [resolution cases](../../tests/document_resolution_contracts.cpp) distinguish backing changes from metadata-only acceptance.
