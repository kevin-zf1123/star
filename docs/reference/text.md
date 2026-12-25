# Edit and render text

[简体中文](../zh/reference/text.zh.md) · [Documentation](../README.md)

Choose **Text** on an editable drawing in STAR and tap to place a caption. Enter the text, font, point size and position. For wrapped text, set the drag action to create a frame and drag at least two drawing pixels along each axis. The dialog takes the upper-left corner and the absolute width and height from the drag. A zero dimension means automatic sizing.

## Choose what to save

| Choice in the [text dialog](../../src/studio/app/paper_actions.cpp) | Result |
| --- | --- |
| **Editable text layer** | A Text layer (`0x40000800`) containing an editable text plane (`0x40000004`). |
| **Direction note** | An Indication layer (`0x48040800`) containing the same kind of text plane. [Finished artwork](../../src/studio/app/finish_artwork.cpp) must include both text and indications to show it. |
| **Rasterize on current plane** | Pixels on the active raster. Undo restores the previous pixels. Reopening the baked image cannot recover an editable caption. |

To keep several captions on one layer, choose the insertion option for adding to the current layer. STAR appends a plane if the active layer is visible, unlocked, decoded and of the chosen family. Otherwise it creates a layer. The dialog rejects empty text and checks that the drawing still matches the one on which the dialog opened.

Use [**Edit text on this layer**](../../src/studio/app/inspector.cpp) in the inspector to reopen the active caption. With the Text tool in its default selection mode, click an existing frame to edit it. With the Object tool targeting text, double-click. For a group move, choose marquee selection, drag around the frames, then switch to moving text and drag inside the selection. The [frame editor](../../src/studio/app/lettering_tool.cpp) commits the whole movement in one undo step. Resizing updates the frame, point size and width and height percentages. Shift toggles the aspect constraint on scale handles.

For example, create a 249 × 220 pixel frame, set vertical type at 19.5 points, enter `描画45試作` and use `びょうが` as the reading. Save as CEL and reopen the frame. The reading, frame dimensions and fractional point size remain editable. The [workbench tests](../../tests/studio/workbench.cpp) use this example to check rendering, reopening, undo and group movement.

## Lay out and rasterize a caption

The [STAR renderer](../../src/studio/render/lettering.cpp) maps local anchors and dimensions to page pixels using page DPI divided by plane DPI. It rounds the text anchor and uses the page extent for an unspecified plane dimension. An enabled native leader draws from the anchor to its endpoint, clipped to the backing raster. The layer position is applied separately.

- [Framed text](../../src/studio/render/text_layout.cpp) accepts 0.1–2,048 points in the dialog. The renderer rounds `points * page_dpi / 72` to at least one pixel and rejects an em size above 4,096 pixels. At 144 DPI, 19.5 points gives 39 pixels. Horizontal text without wrapping, tracking or condensation uses shaped runs. Other layouts group common combining marks and joined characters with their base. Vertical columns advance right to left and can keep short digit groups horizontal.
- The renderer positions the reading above horizontal text or to the right of vertical text. It builds coverage in local coordinates, applies the flips, successive horizontal and vertical shears and rotation around the frame centre, then samples the background, edge and ink in that order. The hard-edge option thresholds coverage at 128. Other settings use bilinear sampling. The coverage image and the combined unique glyph images each have a limit of 33,554,432 cells.
- [Circular text](../../include/retas/drawing_effects.hpp) uses the anchor as the circle centre. Set radius to 1–65,535 pixels, start to 0–359 degrees measured from the top, and sweep to 1–360 degrees. Only the first line runs along the arc. The renderer stops before a cluster would exceed the arc length. Justification distributes the spare length over the gaps, including the closing gap for a full circle. Use the [arc controls](../../src/studio/app/arc_tool.cpp) to adjust the circle.
- [Font shaping](../../src/studio/render/text_shape.cpp) uses Core Text on Apple platforms for styled runs, with switches for ligatures, contextual alternates, kerning and punctuation. Other builds call spiderUI and synthesize bold and slant on the mask. Installed fonts and platform substitution affect measurements and pixels.

**Rasterize on current plane** requires a visible, unlocked 32- or 64-bit BGRA raster at page DPI with no ink attachment. STAR subtracts the layer offset from the anchor before drawing. The [bake function](../../src/tools/raster/raster_stroke_pixels.cpp) writes every nonzero coverage sample at full opacity. In opacity mode 4 on 32- or 64-bit targets it keeps the destination RGB and replaces alpha with the grey value `(4897*R + 9611*G + 1876*B) >> 14` from 8-bit source channels, expanded to the target depth. Uncovered pixels stay intact. The lower-level function also accepts canonical 1-, 2-, 8-, 16- and 24-bit targets. It writes black there, except that alpha-only mode clears coverage at depths up to 8.

## Read the saved plane

Use the [text codec](../../src/tools/text_tool.cpp) from [`retas/text_tool.hpp`](../../include/retas/text_tool.hpp) to change just the text while keeping the font, anchors, colors and trailing bytes.

```cpp
#include <retas/text_tool.hpp>

retas::Bytes label_shot(std::span<const std::uint8_t> plane_payload) {
    auto settings = retas::decode_text_parameters(plane_payload);
    settings.text = retas::ascii("A-07");
    return retas::encode_text_parameters(settings);
}
```

The [archive](../../include/retas/archive.hpp) uses big-endian integers. The plane's `specific` payload starts with text and font name, each prefixed by a 16-bit byte count. Eight 32-bit words follow in order. They hold integer point size, text and line COLORREF values, a signed line flag, text X/Y and line X/Y. Red occupies the low byte, then green and blue. The codec keeps the high byte, noncanonical flag values and trailing bytes. STAR encodes edits using the project encoding. When reading UTF-8 projects it retries failed decoding as CP936.

[`lettering::set_layout`](../../src/studio/render/text_layout.cpp) preserves unrelated suffix bytes and replaces only a final STAR packet. It writes MessagePack fields `size`, `type` and `reading`, then a big-endian 32-bit payload length, ASCII `STARTXT` and byte 1. A default layout removes the packet. The payload limit is 256 KiB, each dimension is 0–1,000,000, and the reading allows up to 65,535 bytes without embedded NUL. The integer point size is rounded to at least one. The layout renderer uses fractional points when they agree with that rounded value. [Arc settings](../../src/io/cel/layer_style.cpp) belong to the plane's layer style record.

[`Document::set_text_layout`](../../src/document/document.cpp) records layer and plane identities, the previous payload, name and arc for undo. The derived raster lives in `Plane::runtime_text_cache`. Cache lookup checks the payload, source dimensions, DPI and arc. STAR regenerates missing caches on load. A failed plane render clears that cache and allocation failures propagate. [`worker_copy`](../../src/studio/render/lettering.cpp) substitutes raster planes in a private display copy and raises `type.unreadable` if it cannot obtain the pixels. The editable document retains its parameters.

## Render ordinary CEL text outside STAR

For a CEL with ordinary Text or Indication planes, the [command-line renderer](../../src/cli/process.cpp) accepts an explicit system font provider. With `paintman_process` on the search path and `input.cel` in the working directory, these commands write 8- and 16-bit-per-channel PNG files.

```sh
paintman_process input.cel text.png render --text-font-backend system
paintman_process input.cel text16.png render --png16 --text-font-backend system
```

The [build option](../../cmake/Backends.cmake) `STAR_PLATFORM_TEXT` requires spiderUI and defaults to `RETAS_BUILD_STUDIO` on first configuration. Check `retas::text_font_backend_available()` before constructing [`TextFontBackend`](../../include/retas/text_font_backend.hpp). Construction throws if the feature is disabled. This adapter uses the native fields and CP936 string rules. Use STAR to render the frame styles, reading and circular layout described above.

Keep the document exclusively available throughout `prepare(data, stop)` or `prepare_image(data, stop)`. The [backend](../../src/platform/text_font_backend.cpp) prepares all decoded text planes, even hidden ones, and returns the count. It publishes cache pointers together after the final cancellation check. Invalid data, cancellation and allocation failure preserve the previous pointers. It accepts 1–9,600 document DPI, finite positive layer and plane DPI, layer opacity 0–100%, point sizes 1–4,096 and resolved sizes 1–8,192 pixels. It truncates DPI to an integer before point conversion. Each mask and backing raster counts whole 256 × 256 tiles.

The native string reader expands carriage returns before decoding. A single byte after a carriage return can be overwritten by the inserted line feed. For example, `A\rW` produces A and an empty line, while `A\rWW` retains both W characters. The [backend tests](../../tests/text_font_backend_contracts.cpp) also cover embedded NULs, trailing lines, negative anchors and failure during a multi-plane request.

| Consumer | Placement and compositing |
| --- | --- |
| [Ordinary display](../../tests/text_display_properties_contracts.cpp) | `prepare` requires plane DPI equal to page DPI. Geometry is local. Layer DPI does not scale it. Empty text suppresses the leader. A leader endpoint to the right shifts the glyph box left by its width and joins at the bottom row. |
| [Image and thumbnail](../../tests/text_image_dpi_contracts.cpp) | `prepare_image` also handles mixed DPI. For each axis it adds layer position and anchor, scales by page DPI divided by plane DPI, then truncates toward zero. These masks are absolute. Prepare them again after moving the layer. |
| [Preview](../../tests/text_view_dpi_contracts.cpp) and [plane view](../../tests/text_plane_view_contracts.cpp) | Mixed-DPI preview reuses bitmap sizes but positions them at unscaled layer plus anchor coordinates. It clips to both bitmap and destination. Plane view retains coloured visible text and the layer stack stops for modes 2 and 4. |
| [Motion check](../../tests/text_motion_check_contracts.cpp), [light table](light-table.md) and [raster export](image-output.md) | Explicit platform providers generate private masks with scaled placement. These paths can operate independently of an existing display cache. |
| [Layer conversion](../../src/document/layer_plane.cpp) and [printing](printing.md) | Conversion writes at target DPI and full density, then resets layer XY. CEL printing uses unscaled placement. |

The [mask compositor](../../src/tools/text_mask_terminal.cpp) keeps glyphs and leaders separate. Ordinary display draws the glyph first and the leader behind it, using the layer's density for each pass. In the 50% density test, the glyph alone gives alpha 127 at 8 bits or 32,767 at 16 bits. The overlap gives 191 or 49,151 respectively. The overlap therefore differs from applying opacity once to a flattened image. Child density, mode, fixed colour and Adjust do not recolour the masks. See the [density cases](../../tests/text_density_contracts.cpp).
