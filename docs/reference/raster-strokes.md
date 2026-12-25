# Raster strokes, pressure and cloning

[简体中文](../zh/reference/raster-strokes.zh.md) · [Documentation](../README.md)

Choose **Brush** or **Pencil** in STAR to draw on a raster plane. Use **Eraser** to clear it and **Copy stamp** to copy a patch. For a straight segment or an editable outline, see [Lines, curves and shapes](drawing-tools.md).

## Choose the stroke and destination

The [STAR gesture adapter](../../src/studio/project/gesture.cpp) resolves the active plane, selection and width units at contact. On ordinary rasters the canvas and plane resolutions match. On supported fine line planes it multiplies the radius and coordinates by the plane scale, then checks selection coverage on the document grid. For example, an 8× plane uses eight samples per document pixel along each axis.

| Tool or profile | What controls the mark |
| --- | --- |
| Pencil | The core starts with a one-pixel hard square. STAR sets the diameter from the configured pixel width or the rounded physical width, clamped to 1–4096 pixels. It passes full pressure. |
| Pen on a raster | STAR uses the pen width, size pressure and sampling settings with a hard round tip. Direct drawing disables smoothing. |
| Brush | The core defaults to a round 30 px or 3 mm tip, hardness 100, interval 15 and base copy. |
| Airbrush in the core | `AirbrushToolSettings` starts with interval 25, blending, subpixel placement and circle antialiasing. |
| Eraser | The [eraser configuration](../../src/tools/raster/eraser_stroke.cpp) uses a hard circle or square. Pressure can vary size. Synchronizing the width with the view divides it by the zoom factor. |

[Pencil color selection](../../src/tools/raster/pencil_stroke.cpp) samples the starting pixel. On an ordinary plane, starting on the selected color switches the stroke to transparent ink. On a 64-bit raster the comparison uses the high byte of each channel. Hold the alternate stroke modifier (Shift by default) to skip the check. On a one-bit target, pure white clears. On an alpha-only plane the tool compares the starting alpha with the selected color's weighted gray, `(4897R + 9611G + 1876B) >> 14`. A fixed plane color can supply the preview while the selected color supplies the final write.

## From input samples to coverage

This C++23 example draws a black line on a detached 64 × 64 raster and checks that the source stays transparent.

```cpp
#include "retas/raster_stroke_session.hpp"

int main() {
    using namespace retas;
    Raster image(64, 64, 32, 144);
    RasterStrokeSettings brush;
    brush.width_px = 5;
    RasterStrokeSession stroke(image, configure_raster_stroke(brush, {}), Pixel::rgba8(0, 0, 0));
    if (!stroke.begin({8, 8}).handled || !stroke.append({24, 8}).handled)
        return 1;
    const auto end = stroke.finish({40, 8});
    return end.handled && !end.cancelled && stroke.changed() &&
           stroke.raster().pixel(16, 8).a == 65535 && image.pixel(16, 8).a == 0 ? 0 : 1;
}
```

[RasterStrokeSession](../../include/retas/raster_stroke_session.hpp) takes a source raster, [runtime settings](../../include/retas/raster_stroke.hpp), color and optional selection, destination mode, final color and constraints. The session keeps the original pixels, a working raster, an 8-bit coverage surface and a frozen selection. Its `raster()` returns a borrowed reference. Copy the result before destroying the session if you need to keep it.

1. `begin(point, pressure)` records the first sample and reference color. The first dab comes from a subsequent segment.
2. `append` advances the preview. With stationary repeat enabled, call `repeat` with elapsed milliseconds since the start. A repeat requires the same position and **more than** 100 ms since the previous accepted repeat or the start.
3. `finish` completes the final segment. With size or opacity pressure enabled the release strength is zero. With both disabled it is one. `cancel` restores access to the original raster.
4. The caller owns publication. STAR rechecks the drawing, selection and plane identities. It compares the finished raster with the source and creates an undo step for a changed stroke. A held preview stays private.

The [direct path](../../src/tools/raster/raster_stroke_session.cpp) walks integer grid points between samples and interpolates pressure. A subpixel profile walks sixteenths of a pixel and reports distances in those units. The [sampled path](../../src/tools/raster/raster_stroke_sampling.cpp) builds temporary curves, replaces the provisional tail at release and tracks spacing and fade per material. Sampling levels run from 1 to 20. The base tolerance is $64+8\,\mathrm{level}^2$ raw units. A [captured ruler, guide or grid](../../src/tools/raster/raster_stroke_constraints.cpp) also selects the material path. A ruler hit at the start takes precedence, and constrained strokes disable fade.

For the [brush calculation](../../src/tools/raster/raster_stroke.cpp), let $r$ be half the pixel width or $\mathrm{dpi}\,w_{\rm mm}/50.8$. Let $p$ be the mapped pressure if size pressure is enabled, otherwise 1. For hardness $h$ from 0 to 100 and interval $i$,

$$
r_{\rm dab}=rp\,[1+0.75(100-h)/100],\qquad
s=2rp\,\max(i,0)/100.
$$

The renderer stores the radius in single precision. A square tip (`pattern_raw = 0`) forces hardness 100. A 20 px hard brush at half size pressure and interval 25 has a 5 px radius and 2.5 px nominal spacing. Opacity pressure changes the weight independently. Softening the tip expands its footprint while spacing still uses the original pressured diameter.

## Masks and stored pixels

The region selection limits coverage. When `mask_mode_raw` is enabled and the target allows it, the [pixel adapter](../../src/tools/raster/raster_stroke_pixels.cpp) also compares the source against the color captured at the first point. Normal mode compares the high bytes of RGBA and treats two zero-alpha samples as equal. Alpha-only compares alpha. White-key also accepts two pure-white RGB values regardless of alpha.

| Depth | Color transfer | Ordinary direct erase | Deferred erase |
| --- | --- | --- | --- |
| 1 / 2 / 8 | Set one bit for alpha above 127, store black code 3 at or above 127 for two bits, or store the coverage byte for eight bits | Clear | Clear |
| 16 | Opaque gray, `floor((R8 + 4G8 + 2B8) / 7)` | Leave unchanged | Zero the bytes |
| 24 | Opaque BGR | Leave unchanged | White |
| 32 / 64 | Copy, blend or weight the channels according to the configured transfer | Transparent white | Transparent white |

Direct alpha-only erasing clears alpha while preserving RGB on 32/64-bit planes. It writes full coverage at depths 1/2/8 and opaque black at 16/24. Deferred erase transfers a finished area mask. In the lower-level mixed-DPI adapter this mask expands by the integer target-to-coverage ratio and skips lower-resolution targets. Color copyback scales the rectangle edges and reads coverage at matching coordinates.

`writeback_mode_raw` 0 raises nonzero ink alpha to full opacity for the final copy. Mode 1 blends. Mode 2 uses weighted dabs and a base final copy. The separate pencil line transfer at depth 8 uses `255 - red8`.

## Calibrate and exchange pressure

Open **Pen pressure** or **Tilt calibration** in STAR and draw in the test area. The [calibration editor](../../src/studio/app/pressure.cpp) keeps drafts by tablet model. Apply updates all tablet models edited in that dialog. The canvas looks up the pressure response by vendor and product and passes a mapped value for pen input. Mouse strokes use full strength.

For compatibility files, [PressureSetting](../../include/retas/pressure_setting.hpp) stores four point slots, an active count and a 256-byte lookup table. The default points are `(0, 0)` and `(255, 255)` with an identity table. `rebuild_pressure_setting` accepts two to four active points with coordinates in 0–255 and preserves their order. Two points give a line with a quantized intercept. For three or four points, the [builder](../../src/tools/raster/pressure_setting.cpp) samples de Casteljau at `k/1024` for `k = 0…1023`. Later samples at the same index replace earlier ones.

For finite tablet pressure $x$ in $[0,1]$, the index is $\lfloor255x\rfloor$. The mapper multiplies that byte by the binary64 approximation of $1/255$. Mouse input returns 1. The `*_raw_pressure` session calls use the supplied table on each event. A mapping error leaves the last accepted sample intact.

| Storage | Contents and reload behavior |
| --- | --- |
| External file | Bytes 0–31 hold four little-endian signed 32-bit X/Y pairs. Bytes 32–287 hold the table and 288–291 hold the little-endian signed count. Import keeps the table and ignores trailing bytes. Export writes 292 bytes. |
| [Native preferences](../../src/io/preferences/pressure_setting.cpp) | `Data\PressureSetting` stores big-endian `CtrlCount` and active point pairs named `CtrlPoint%d1` through `CtrlPoint%d4`. The `%d` is literal. Loading rebuilds the table. A failed open preserves the current setting. A missing or malformed active point restores defaults. |

The [pressure command](../../src/cli/pressure_workflow.cpp) accepts `--input-kind file|pff|native` and the corresponding output kinds plus `none`. Use `--rebuild` to regenerate an imported table, `--dump-table` to inspect it or `--input-source mouse` to check the full-strength route.

## Copy a raster patch

With **Copy stamp**, tap the drawing to set the first source. Alt-click to replace it or enable source selection for the next contact. **Aligned stamp** keeps the offset from the first destination. **Fixed source** restarts each stroke at the chosen source. The [canvas](../../src/studio/app/canvas.cpp) tracks the anchors per drawing. For example, a source at `(20, 20)` and a first destination at `(20, 50)` give a vertical offset of 30 pixels. A second aligned stroke at `(40, 50)` starts reading at `(40, 20)`.

For a file operation, [StampTool](../../include/retas/stamp_tool.hpp) captures a shared source document, layer, plane and integer anchor. `begin_sample` freezes the source pixels for each stroke, so overlapping copies read the pre-stroke image. Submit intermediate points with `update_sample` and the release position with `finish`. Replacing a bound plane requires recapture. Serialize access to the documents. The stamp preview returned by `raster()` is a detached copy.

The [stamp implementation](../../src/tools/stamp_tool.cpp) converts each anchor from owner pixels to its plane grid by truncating after DPI scaling. It then copies one source pixel per destination pixel. The [stamp settings](../../include/retas/stamp_tool_preferences.hpp) default to 30 px or 3 mm, a hard square and interval 25. Pixel width uses integer division by two for the radius. Pattern 0 is a hard square. Pattern 1 uses circles with hardness 0–100. At depths 1/2/8, the writer uses source alpha and Gaussian weight. At 16/24 it uses unweighted RGB. At 32/64 it applies opacity weight, preserving destination RGB in alpha-only mode. The stamp mask tests the evolving destination against a fresh reference captured at each start.

Source depths 1, 2, 8, 16 and 24 require physical tiles at the anchor and every sampled position. Missing 32/64-bit source samples give transparent white. A nonempty clipped footprint records one undo step even when all writes are masked. The step also restores any selection blocks materialized during the walk. Cancellation, a stale source or a failed read discards the entire candidate.

## Try pressure and cloning

Run from the repository root. The first pressure sample maps to `127/255`. The three-point curve maps the same input to `149/255`. The last two commands draw a line and copy part of it 30 pixels down.

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" - - pressure-setting --sample 0.5
"$p" - "$out/curve.bin" pressure-setting --point 0 0 --point 32 255 --point 255 80
"$p" "$out/curve.bin" - pressure-setting --sample 0.5
"$p" tests/fixtures/blank_001.cel "$out/mark.cel" line \
  --start-raw 160 320 --end-raw 640 320 --pen-px 5
"$p" "$out/mark.cel" "$out/copy.cel" stamp \
  --source-point 20 20 --stamp-point 20 50 --stamp-point 40 50 \
  --pattern 1 --hardness 100 --pen-px 8
```

Use `--source` for another CEL, or `--source-layer` and `--source-plane` to choose another plane. `--stamp-point` supplies full pressure. `--stamp-sample x y pressure` supplies a measured value. In a multipoint stroke, the last sample supplies only the release position.

See the [STAR gesture tests](../../tests/studio/gesture.cpp), [stroke sessions](../../tests/raster_stroke_session_contracts.cpp), [pixel transfer cases](../../tests/raster_stroke_pixels_contracts.cpp), [pressure codec](../../tests/pressure_setting_contracts.cpp) and [stamp CLI tests](../../tests/stamp_process_cli_contracts.cpp).
