# Export one drawing

[简体中文](../zh/reference/image-output.zh.md) · [Documentation](../README.md)

For a still image of the open drawing, use STAR's Export menu. For a standalone CEL or DGA, choose the command by what you want to keep. See [playback and output](playback-and-output.md) for a timeline or a whole cut and [printing](printing.md) for a paper layout.

| Desired output | `paintman_process` operation | What the file contains |
| --- | --- | --- |
| PNG | `render` | One composite at the document size |
| CEL or DGA | `raster-export` | A fresh document with 32-bit raster layers, optional frame and configurable margins |
| EPS | `eps-export` | Paths and solid fills from the first eligible vector layer |
| SWF | `swf-export` | A single white-background frame with vector strokes, solids and gradients |

## Export a still image in STAR

1. Finish floating edits, text previews and frame or vanishing point moves. Activate the drawing and open the [Export menu](../../src/studio/app/export_menu.cpp). Choose JPEG, PNG, TIFF, TGA or the still image dialog. The dialog also offers BMP, WebP, SGI and PIC. Direct TGA export starts with binary processing enabled.
2. Choose the canvas, selection, nontransparent content, active layer or a paper frame. The selection must be active. A frame must exist on the animation paper. Content bounds require at least one nontransparent pixel. The active-layer option isolates that layer from its groups and clipping.
3. Set the crop, size and color options in the [image dialog](../../src/studio/app/image_dialog.cpp). With only one pixel dimension specified, STAR derives the other from the cropped aspect ratio. JPEG, PIC and output with alpha disabled use white behind the artwork. Choose a new filename with the matching extension or omit the extension.

[Still image processing](../../src/studio/app/image_export.cpp) captures the drawing, selection, paper and working color profile when the dialog opens. It crops before resizing, converts the color profile before grayscale or monochrome processing, and creates a new file. Both the initial render region and final image must fit 134,217,728 pixels. Each output dimension is limited to 65,535. See [STAR export tests](../../tests/studio/workbench.cpp).

## Render a PNG or prepare a raster document

Run from the repository root. The first command renders the source directly. The next two retain the margins in a new DGA and render that file with 16 bits per channel.

```sh
out=$(mktemp -d)
src=tests/fixtures/brush_b_guard_repair.cel
build/core/paintman_process "$src" "$out/page.png" render --png-filter paeth
build/core/paintman_process "$src" "$out/layers.dga" raster-export --export-whole 1 --export-include draft 0
build/core/paintman_process "$out/layers.dga" "$out/rgba16.png" render --png16
```

[`render`](../../src/cli/process.cpp) accepts `--depth 32` or `--depth 64` for composition. `--png16` forces 64-bit composition and writes 16-bit channels. Without it the PNG uses 8-bit channels. JSON `depth` reports composition depth. The filters are `none`, `sub`, `up`, `average` and `paeth`. Both operations accept `--text-font-backend system` when the drawing needs installed fonts.

[`prepare_raster_export`](../../include/retas/raster_export.hpp) reads the source synchronously and returns independent `DocumentData`. It leaves the original artwork, caches, selection and history intact. Keep the source stable until the call returns. The CLI requires a separate `.cel` or `.dga` destination. It encodes the entire result before replacing that file. See [raster CLI tests](../../tests/raster_export_cli_contracts.cpp).

### Control framing and size

The [page calculation](../../src/canvas/raster_export.cpp) removes the four margins by default. It converts each margin at the source DPI, subtracts left and top from the origin and shifts artwork by the same amount. `--export-whole 1` retains the full canvas. A zero width, height or DPI selects the corresponding source default.

| `--export-size` | Sizing rule |
| --- | --- |
| `original` | Keep the source DPI and resulting lengths. |
| `resolution` | Set `--export-dpi` and retain physical lengths. |
| `pixels` | Multiply the source DPI by `--export-width` divided by the source frame width. Only a cropped page also scales its height by `--export-height` divided by the source frame height. |

For example, doubling the requested frame width doubles the DPI even with margins present. A whole-page export ignores the requested height. The reference width and height come from `BaseInfo.lengths[4]` and `[5]`.

### Choose layers and trace settings

Repeat `--export-include category 0|1` to change categories in order. IDs below are hexadecimal. The [category tests](../../tests/raster_export_contracts.cpp) also cover hidden planes and how adjustments apply.

| Category | Layer families | Default |
| --- | --- | --- |
| `draw` | `12000200`, `22100000` | On |
| `paint` | `11000800`, `11001000`, `21200000` | On |
| `raster`, `draft` | `10000100`, `10000400` respectively | On, off |
| `modify` | `14002000`, `24400000` | Off |
| `indicate` | `18004000` | On |
| `shadow` | `10010000`, `10040000` | On |
| `select`, `mask` | `10008000`, `20000100` respectively | Off, on |
| `text`, `frame`, `shape` | `40000800`, `40001000`, `40002000` respectively | On |
| `ruler`, `grid`, `guide`, `vanishing` | `40004000`, `40008000`, `40010000`, `40020000` respectively | Off |

`48040800` requires both `text` and `indicate`. Adjust layers (`40000200`) pass the category check. The renderer binds their lookup tables before filtering, so even an excluded layer consumes a one-layer adjustment. Hidden layers pass visibility only when `family & 0x03000000` is nonzero. The exceptions for hidden planes are `11110002`, `11110001` and `12100001`.

The exporter processes layers in saved order. It retains paired paint and main-line planes for production artwork, copies frame layers and creates ordinary raster layers for other included families. `--export-change-main-line-color 1` with `--export-main-line-color64` changes RGB only on nontransparent pixels of the last primary plane. It preserves alpha. Empty output has current layer -1.

The default trace type is 1 and the value is 100. `--export-trace-type 0` uses a weighted average for 4× vector samples. Other types choose the most frequent sample. A one-bit line uses complete 8 × 8 cells. Its coverage is `floor(255 * setBits / 64)`, so 32 and 33 set bits give 127 and 131. A nonzero type applies the threshold `255 - uint8_t(trace_value)` using `--export-trace-value`.

For included text, select the system font backend. The exporter builds separate glyph and leader masks at the source DPI, draws them in that order on a temporary image the size of the cropped source, then copies the result. Transparent samples from a later text plane can overwrite an earlier plane. Excluding the text before preparation avoids the font requirement. See [text export tests](../../tests/text_raster_export_contracts.cpp).

## Diagnose differences between PNG and the saved preview

[`render_retas_image_base`](../../include/retas/retas_resources.hpp) stages production color layers `11000800` and `11001000` at full visibility and opacity, including their planes. In the [standard image](../../src/io/cel/retas_resources.cpp), a visible `11001000` layer suppresses the optional white backdrop. The renderer tries the complete native stack when effects permit it. If a layer falls outside the supported types, it can use a complete document composite. Unrenderable content, malformed data or resource exhaustion can stop output.

| Native request | Excluded layers | Line and Paint sampling | Default background |
| --- | --- | --- | --- |
| Standard image `0x322` | Selection `10008000` and shadow designation `10040000` | Weighted 4× | Transparent |
| Plain preview `0x61` | Selection | 1× | White |
| Quality preview `0x361` | Selection | Weighted 4× | White |

The [native renderer](../../src/vector/render/vector_line_output.cpp) draws visible layers in reverse stored order. The first visible layer with family bit `0x04000000` in that scan supplies background RGB. Without a background, one visible drawing layer containing exactly one saved plane allows direct copy. A hidden second plane can disable it. For a one-bit mask colored `(17,34,51)` at 50% opacity, direct output is `(137,145,154,127)`. With normalization it becomes `(18,34,52,127)`.

### Check raster depth and DPI

For a General layer, the native renderer chooses a handler per plane. A skipped plane contributes no samples but still counts toward the direct copy test. Check this table before switching to 64-bit output.

| Source plane | 32-bit target | 64-bit target |
| --- | --- | --- |
| 1 or 8 bits at page DPI | Coverage mask using fixed RGB or black | Skip |
| 2 or 16 bits at page DPI | Skip | Skip |
| 24 bits at page DPI | Packed BGR with coverage from the next physical byte | Skip |
| 32 or 64 bits at page DPI | RGBA | RGBA |
| 1 bit at exactly 2×, 4× or 8× page DPI | Count set bits in the corresponding cell | Only 8×, using black ink |
| Other DPI and depth combinations | Skip | Skip |

For 24-bit BGR, the extra byte can come from padding or the next row. If a partially covered destination needs a byte outside the source tile, rendering fails. For an 8× one-bit source on a 64-bit target, partial coverage stays in the 0–255 range and the writer advances two physical rows at a time. A write outside the owned tile fails.

[Channel conversion and blending](../../src/vector/render/vector_line_output.hpp) use the layer opacity to compute density `D = floor((M * percent + 49) / 100)`, with `M` equal to 255 or 65535. At 50% this gives 127 or 32767. A fixed-color General plane on a 64-bit target combines its stored alpha with density using bitwise OR. The following transfers use the source alpha `A` at its original precision.

| Source to target | Alpha after applying density |
| --- | --- |
| 32 -> 32 | `A * (D + 1) >> 8` |
| 64 -> 32 | `A * (257 * D + 1) >> 24` |
| 32 -> 64 | `A * (D + 1) >> 8` |
| 64 -> 64 | `A * (D + 1) >> 16` |
| 32 -> 64 with a white key | `257 * A * (D + 1) >> 16` |

Without an adjustment table, mode 5 makes exact white transparent after RGB conversion. A near-white 64-bit sample can therefore disappear at 32 bits. With a table, composition checks original white before mapping, and direct copy bypasses the key. General mode 2 uses full density at page DPI and fills missing blocks with white. Its opaque RGBA operation writes numeric alpha 255 even to a 64-bit target. See [pixel tests](../../tests/vector_line_output_contracts.cpp) and [Paint tests](../../tests/vector_paint_image_contracts.cpp).

## Write EPS or a single-frame SWF

```sh
out=$(mktemp -d)
src=tests/fixtures/vector_brush_interval/i1-circle.d32-paint-paint1.cel
build/core/paintman_process "$src" "$out/drawing.eps" eps-export
build/core/paintman_process "$src" "$out/drawing.swf" swf-export
```

The [EPS](../../include/retas/eps_export.hpp) and [SWF](../../include/retas/swf_export.hpp) queries choose the first visible Line `0x22100000` or Paint `0x21200000` layer in saved order. The current layer, marks and selection have no effect. Neither query checks geometry. Both encoders keep that choice even if nothing draws.

| Input | EPS | SWF |
| --- | --- | --- |
| No matching layer | No file | No file |
| Matching layer with empty bounds | No file | White single frame if the stage is valid |
| Positive saved bounds, empty paths | A page can contain empty strokes or fills | A character ID can be consumed without placing a shape |

Check JSON `generated` and `bytes`. If the command succeeds with `generated=false`, it leaves an existing file intact. Library callers should likewise skip writing empty `Bytes`. The CLI accepts no extra options, checks the suffix case-insensitively and rejects the same file, including a hard link. Invalid references, missing nodes for variable widths, invalid DPI or cancellation stop encoding before publication. See [EPS CLI tests](../../tests/eps_export_cli_contracts.cpp) and [SWF CLI tests](../../tests/swf_export_cli_contracts.cpp).

### Check vector geometry and color

Both formats walk visible line planes `21110001`, `21120001`, `21210001` and `21220001` and paint planes `22100001` and `22100002`. A nonzero selector traverses a model forward. Zero traverses it in reverse. Each line starts with one move. The first model's fixed-width bit selects the stored half-width. Otherwise the encoder multiplies the half-width by the sum of all scale samples and divides by the number of samples. It then doubles and scales the result.

[EPS](../../src/io/eps_export.cpp) computes the page from saved line and outer face bounds. Holes cannot enlarge it. Only negative left and top coordinates shift to zero. The point scale is `72 / (16 * layerDPI)`. Quadratic curves become cubic using `(A + 2Q) / 3` and `(B + 2Q) / 3` for endpoints A, B and control Q. The implementation wraps each integer sum to 32 bits before multiplying by the binary64 approximation of one third. It reverses Y, formats three decimal places and uses 16-bit RGB without alpha. Only solid faces emit filled paths. Hole orientation determines nonzero winding. See [EPS byte examples](../../tests/eps_export_contracts.cpp).

[SWF](../../src/io/swf_export.cpp) subtracts paper margins at the document DPI, offsets artwork by the layer origin minus the left and top margins, and scales raw coordinates by `1440 / (16 * layerDPI)`, truncating toward zero. Each stage dimension must be 1–32767 twips. The 21-byte FWS4 header specifies 12 FPS and one frame. The writer sets a white background once, emits a `DefineShape3` and `PlaceObject2` pair per shape, then writes `ShowFrame` and `End`. An eligible layer with no shapes still produces a white frame. Quadratic edges stay quadratic unless a quantized control coincides with an endpoint.

SWF strokes use opaque alpha. Solid fills retain alpha and use the high byte of each channel. Gradient stops keep their order, divide each channel by 257 and take the low byte of `trunc(position * 255)`. Each stop must belong to a single descriptor. A texture resolves to fill style zero. Edges with the same fill style on both sides disappear. See [SWF byte examples](../../tests/swf_export_contracts.cpp).

## Check other file formats

For [batch processing](batch-processing.md), inspect the `decode` and `encode` callbacks returned by [`default_batch_image_codecs`](../../src/io/image/batch_image_codec.cpp). The registry reads and writes CEL, DGA, BMP, DIB, TIFF, TGA, SGI, PIC, PICT and PCT. LIF, SKF and [SVD](../../include/retas/svd.hpp) are input only. RAW and YUV are output only. PNG writing is always available. PNG and JPEG reading and JPEG writing require the [PNG and JPEG backends](../../cmake/Backends.cmake) together.

Keep the decoded image context with the drawing when re-encoding a raster file. `FF01` carries a row-major, most-significant-bit-first main-line mask. `FF06` stores per-color PackBits masks. The resource writer can reuse unchanged shadow data. If `can_write_compatible()` is false, inspect `unsupported_existing_ids` and `has_unrendered_document_content` before saving. See [resource tests](../../tests/retas_resource_contracts.cpp).
