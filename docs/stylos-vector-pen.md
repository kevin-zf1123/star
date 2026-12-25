# Draw a vector line with the Stylos pen

[简体中文](zh/stylos-vector-pen.zh.md)

Choose a visible, unlocked vector drawing or correction layer and select its main line or a color trace. A pen stroke stores a centerline and its width. Use [raster strokes](reference/raster-strokes.md) for a bitmap or [vector paint](reference/vector-paint-commands.md) to change the color inside an enclosed area.

## Draw, reopen and undo a stroke

This C++ example creates a 64 × 64 drawing at 144 dpi. It draws a horizontal line from (8, 8) to (24, 8), checks its width after a round trip through the codec, then undoes the stroke in the original document.

```cpp
#include <retas/stylos_pen.hpp>
#include <retas/stylos_vector_layer.hpp>
#include <retas/vector_geometry.hpp>
#include <array>
#include <bit>

int main() {
    using namespace retas;
    auto data = make_document(64, 64, 32, 144);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    Document doc(std::move(data));
    StylosPenSettings settings;
    settings.width_px = 5;
    settings.sampling = false;
    const std::array<VectorBrushStrokeSample, 2> points{{
        {{8, 8}, 1}, {{24, 8}, 1}
    }};
    if (!execute_stylos_pen(doc, settings, 0xffff000000000000ULL, points))
        return 1;
    const auto saved = encode_cel(doc.data);
    const auto reopened = decode_cel(saved);
    const auto graph = decode_vector_line_archive(reopened.layers.at(0));
    if (graph.lines.size() != 1 ||
        std::bit_cast<float>(graph.lines.front().value.half_width_bits) != 40.0f)
        return 2;
    doc.undo();
    return decode_vector_line_archive(doc.data.layers.at(0)).lines.empty() ? 0 : 3;
}
```

The [layer factory](../src/document/layer_plane.cpp) selects the main line. The path stores coordinates in sixteenths of a pixel. For this stroke the endpoints are (128, 128) and (384, 128). The half-width is `5 × 16 / 2 = 40`. Read it as an IEEE 754 float from the stored bits. The [path guide](reference/vector-paths.md) shows how to follow the line through its curve records.

## Reproduce a gesture from the command line

Run this [CLI](command-line.md) example with a DGA whose active plane accepts vector strokes. The default view maps one client pixel to one drawing pixel. The first command takes client coordinates with pressure in [0, 1]. The second takes **raw** coordinates and tries to push the line from (12, 10) to (12, 16). The last renders the resulting drawing.

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" drawing.dga "$out/ink.dga" stylos-pen --pen-px 5 --sampling 1 --sampling-level 4 \
  --pressure-on 1 --color64 ffff889977665544 \
  --pen-sample 8 8 0.2 --pen-sample 12 10 0.5 --pen-sample 24 16 0.8
"$p" "$out/ink.dga" "$out/push.dga" line-push --point-raw 192 160 --point-raw 192 256 \
  --push-mode fixed-ends --push-power 5 --px 6
"$p" "$out/push.dga" "$out/preview.png" render
```

Check `performed` for the pen. For Line Push, `hit` tells you whether the press found a line. `performed` describes the edit and `history_recorded` describes undo. The output filename alone cannot tell you which of these happened. To choose another target, use zero-based `--layer` and `--plane`.

## Choose units and pressure

[`StylosPenSettings`](../include/retas/stylos_pen.hpp) holds separate physical and pixel sizes. Set `VectorBrushStrokeView::physical_width` to use millimeters. The [pen](../src/tools/vector/stylos_pen.cpp) uses the active layer's DPI. A 1.27 mm pen at 200 dpi has a diameter of 10 pixels and a raw half-width of 80, even on a page set to 100 dpi.

| Setting | Accepted values | Effect |
| --- | --- | --- |
| Width | 1–100 px or 0.01–10 mm | The initial settings are 5 px and 0.5 mm. |
| Sampling | Levels 1–20, default 4 | Average up to five recent positions and pressures, then fit the curve. With averaging off, the fitter still runs at level 1. |
| Pressure | Normalized tablet samples | Vary the width along the line. With pressure off the input strength is one. |
| Inlet and outlet | 1–2,000 px or 0–200 mm when enabled | Vary the width over a distance measured along the path. If the tapers overlap, the peak divides the stroke in proportion to their lengths. |
| Direct drawing | On or off | Bypass averaging, taper, corner sharpening, guides and magnet snapping. Size pressure remains available. |

For device input, the [pressure API](../include/retas/pressure_setting.hpp) maps a tablet value through the saved 256-byte table. Mouse input yields one. The ordinary drag adapter raises a mapped zero to 1/256. The command-line samples supply the already mapped pressure. The `win32` and `mac-i386` options for `--stylos-platform` select the arithmetic used to reproduce a recorded gesture.

A pressure file contains four little-endian point pairs, the table and a little-endian point count. Import keeps the table from the 292-byte record. Editing two to four control points and calling `rebuild_pressure_setting` computes a new table. See the [pressure command example](reference/raster-strokes.md).

## Follow input through the editor

1. [STAR](../src/studio/project/gesture.cpp) takes the ink from a fixed-color vector plane at press. The lower-level function uses the color passed by its caller. The child stores coordinates at 16 times the layer DPI, with zero raster dimensions. The parent carries the page placement.
2. [Input mapping](../src/tools/vector/vector_brush_stroke.cpp) accounts for the drawable origin and view before subtracting the layer position. A ruler, guide or grid acquired at press constrains the stroke. Freehand input can snap to existing lines.
3. On an eligible pen gesture with a cached surface, the [incremental preview](../src/tools/vector/ink_stream.cpp) updates the active end. A selection, Shift at press or an enabled magnet takes the general route. In the standalone API, `StylosStrokePreview::move` can return an empty optional when a packet produces no visible change.
4. The last sample releases the pen. The input handler feeds the endpoint through the smoothing window four times before finalizing it. With pressure enabled an ordinary release ends at zero pressure. A click at the press point gets a small displacement and keeps the previous pressure.
5. The command appends the oriented curves to the target plane, clipping against a [selection](reference/selections.md) when present. It rechecks the document, active layer and plane, selection and temporary drawing state before publication. If a display callback changes the target, the command rejects the stale candidate and preserves the newer drawing.

### Snap and join endpoints

The [pen magnet](../src/vector/geometry/vector_magnet.cpp) can catch the body of a line at press. While moving freely it looks for endpoints at a quarter of the search radius. After acquiring a line it uses the full radius on the locked line. Shift inverts the magnet during moves. The final Shift state also controls automatic joining on release. A replay can mark individual samples with `--pen-shift-sample`.

The full search radius in raw units is `(level + 2) × multiplier`. Use level 1 when sampling is off. Direct drawing sets the radius to zero. The three powers use 8, 12 and 20. At level 4 and power 2 the radius is 72 raw units or 4.5 layer pixels. The release pass searches the stroke mask for joins. For a separate correction after release, see [Join and Smooth](reference/vector-strokes.md#join-and-smooth).

### Keep editing and undo predictable

Pass the same `StylosPenHistoryGroup` to group consecutive strokes on a compatible target. Each stroke is immediately undoable. Replaying history breaks the group. Passing no group gives independent edits. [Pen cases](../tests/stylos_pen_contracts.cpp) cover taper, guide priority, mixed DPI, joining and stale input.

[`StylosLinePushSession`](../include/retas/stylos_line_push.hpp) lets you hold both ends, hold the far end, free the ends or translate the line. Keep the document alive, check `hit()`, update the private candidate with `move` or `move_with_pressure` and display `preview_data()`. Call `finish` to publish or `cancel` to discard. For a deformation, a positive `pinch_level` fixes the origin at the press point. To vary its reach, enable `LinePushSettings::pressure` and pass positive finite pressure to `move_with_pressure`. Zero keeps the previous value. Translate moves the whole line by the latest displacement. See the [Line Push cases](../tests/stylos_line_push_contracts.cpp).
