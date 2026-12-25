# Draw, correct and erase vector strokes

[简体中文](../zh/reference/vector-strokes.zh.md) · [Documentation](../README.md)

Choose the output first. A drawing plane stores editable strokes. A Paint plane stores colored Faces bounded by curves. On the same Paint layer, a Pure Line plane lets you keep an outline as a stroke while sharing the region boundaries. The [path model](vector-paths.md) explains the plane tags and coordinates.

## Try a pressure stroke

Run this from the repository root with [`paintman_process`](../../cmake/CommandLine.cmake) on your PATH. The [input file](../../tests/fixtures/vector_brush_pressure/initial.d32-paint-paint1.cel) is a 32 by 32 Paint document. The command writes a new file in a temporary directory.

```sh
out=$(mktemp -d)
paintman_process tests/fixtures/vector_brush_pressure/initial.d32-paint-paint1.cel \
  "$out/red.cel" vector-brush-stroke --color64 ffff00000000ffff \
  --pen-px 4 --pattern 1 --interval 15 --pressure-on 1 \
  --brush-sample 0 8 .9 --brush-sample 4 8 .25 \
  --brush-sample 8 8 1 --brush-sample 16 8 .8
```

The first sample presses and the last releases. The [CLI test](../../tests/process_cli_contracts.cpp) expects `performed` and `history_recorded` to be true for this gesture. With sampling off, the first move sets the previous point. The first emitted point is raw `(128, 128)` at full pressure. The ordinary pressure release tapers to zero at `(256, 128)`, even though the final input pressure is 0.8. The [fixture](../../tests/vector_brush_pressure_fixture.hpp) gives the converter bounds `{96, 96, 259, 157}` for the round tip.

For a DGA drawing, use `stylos-pen` and `stylos-erase` for the Stylos tools. STAR also has an [interactive drawing path](../../src/studio/project/gesture.cpp). Eligible pen gestures stream geometry near the tip. The [drawing index](../../src/tools/vector/drawing_index.hpp) lets correction and erasing query nearby spans, extract connected lines for editing and publish replacements. The [gesture tests](../../tests/studio/gesture.cpp) compare the updated index to a fresh one and check DGA reopening and replay.

## Choose a tool and target

| Tool | Vert-Line child of a drawing | Pure Line child of Paint or Select | Paint child of Paint or Select |
|---|---|---|---|
| [Line or Curve](../../src/tools/vector/vector_line_curve_tool.cpp) | Write a Line with color, width, taper and endpoint records | Convert a temporary Line into the Border with opaque alpha | Choose a Line child for this operation |
| [Shape](../../src/vector/vector_shape_line.cpp) | Outline only | Convert the outline into a Line | Create fill, outline ring or both as Faces |
| [Polyline](../../include/retas/polyline_tool.hpp) | Keep the centerline, enable Create Line | Convert the Line and repair the affected Regions | Fill a closed path or trace the outline, with optional fill |
| [Vector Brush](../../src/tools/vector/vector_brush_stroke.cpp) | Use the drawing pen | Choose a Paint child | Convert the brush mask into Faces |

See [drawing tools](drawing-tools.md) for canvas gestures. The [CLI](../../src/cli/process.cpp) accepts `--layer` and `--plane` to override the current target. Line, Curve, Shape and Polyline take owner-local raw points. Brush and eraser samples in the identity view use document pixels with finite pressures from 0 to 1. A single sample is a click.

For example, on a visible, unlocked Vert-Line child, this command draws from local pixel `(8, 8)` to `(20, 12)` with a 2 px pen. The selection is in document pixels, so moving the owner changes which portion survives.

```sh
paintman_process drawing.dga selected.dga line --start-raw 128 128 \
  --end-raw 320 192 --pen-px 2 --selection 0 0 16 16
```

On a Paint child, a [Shape outline](../../src/vector/vector_shape_outline.cpp) adds and subtracts the truncated raw half-width from the radii. Both inset radii must exceed four raw units to leave room for an inner Region. An ellipse has eight quadratic spans. A [Polyline fill](../../src/vector/vector_polyline_paint.cpp) closes the path and can fill both lobes of a crossing. A [Polyline outline](../../src/vector/vector_polyline_outline.cpp) can stay open and uses a 4x one-bit mask. Its minimum-width option affects that mask. The persistent Line width stays unchanged.

## Bind the selection to the output

For Line, Curve, Shape and Polyline, states 0 (cleared) and 1 (full plane) bypass clipping. Choose the frozen selection by target for other states.

| Selection | [`FrozenVectorLineSelection`](../../include/retas/vector_line_selection.hpp) | [`FrozenVectorToolSelection`](../../include/retas/vector_tool_selection.hpp) for Paint |
|---|---|---|
| 2, rectangle | Keep the unclamped rectangle | Construct its four boundary Models |
| 3, mask | Keep physical bits, allocated blocks and actual bitmap DPI | Trace the active extent with accuracy 32 and maximum perpendicular distance 200 |
| 4, vector indication | Supply the actual bitmap | Supply the existing Select graph and origin through `freeze_cached_vector_tool_selection` |

Pass an explicit packet for state 4 or a carrier at a different density. [Line clipping](../../src/vector/edit/vector_line_selected_copy.hpp) copies selected runs into a drawing child or extracts them before conversion to Pure Line. Paint first intersects the generated graph with the selection, then transfers selected Regions with the tool's color. The saved control hull can extend beyond a selection that contains the visible curve. Check the [selection binding tests](../../tests/vector_tool_selection_binding_contracts.cpp) when a curved boundary is missing.

## Control brush spacing and color

The native Brush draws hard dabs into a one-bit mask at four times the owner dimensions and DPI. A signed `--pattern` of 1 gives a circle. Every other value gives a square. Positive `--interval` values are percentages of the pressure-scaled diameter. Zero and negative values stamp every candidate on the integer walk. The radius has a minimum of two mask pixels after pressure scaling. Spacing uses the unclamped diameter.

With `--sampling 1`, the input adapter averages up to five recent points and pressures and holds one additional packet. Levels 1 through 20 change the curve fit. At identity zoom the accuracy is the level squared and the maximum perpendicular distance is `64 + 8 * accuracy`. The [contour tracer](../../src/vector/geometry/vector_mask_contour.hpp) then uses 8 and 50 for the brush outline. A small isolated dab may leave no usable contour.

For `--mask-mode 1`, the first Face under the initial press supplies the comparison color. A miss gives transparent zero. A gradient or texture disables color matching for that stroke. A matching solid on the same plane can be replaced in place. An absent destination can be painted when the captured alpha is zero. Geometry can still change when every color replacement fails.

Color64 uses `AAAABBBBGGGGRRRR`. A Paint child in mode 4 stores white with alpha `(4897*R + 9611*G + 1876*B) >> 14` from the requested 16-bit channels. Other supported child modes keep the requested color. See the [brush stroke tests](../../tests/vector_brush_stroke_contracts.cpp) for the packet, mask and resulting Faces.

## Change width, join endpoints or smooth a contour

This example scales only the selected part of intersecting strokes on a drawing with visible, marked, unlocked Line children. The rectangle is owner-local and given as x, y, width and height in pixels.

```sh
paintman_process drawing.dga thinner.dga line-width --width-type div \
  --width-factor 0.8 --width-whole 0 --width-rect 10 4 40 20
```

### Width

Both Mult and Div multiply by the supplied factor. Here 0.8 keeps 80% of the width. A successful edit can return `performed=true`, `history_recorded=true` and `changed_pixels=0`. [`execute_line_volume`](../../include/retas/line_volume.hpp) operates on complete Lines in the owner frame and preserves the current selection. Use `execute_scoped_line_volume` for an explicit rectangle or mask and `execute_line_volume_menu` for the document selection and indication flags. A current Face refuses the operation. Marked Face siblings are skipped.

| Whole-line operation | Stored change |
|---|---|
| Add or Sub with a fixed first Model | Change the base half-width by eight raw units per pixel. Sub keeps at least one raw unit |
| Add or Sub with a variable first Model | Divide the raw half-width delta by the base and update node multipliers. Sub clamps negative results to zero. Add above a maximum multiplier of 5 rescales the profile and compensates in the base |
| Mult or Div | Multiply the base half-width |
| Const | Set the base, mark every member fixed and release its width nodes |

A partial edit can turn a fixed Line into a variable one. Native sampling inserts nodes in parameter gaps. The [width worker](../../src/tools/line_volume.cpp) also supports existing nodes and transitions along the stroke through `LineVolumeSettings::Sampling`. It rebuilds endpoint descriptors and bounds after applying the profile. At base 24, scale 0.5 and Add 1 px, a whole-line edit stores `0x3f555555` on the Win32 profile and `0x3f555556` on Mac i386 because the latter rounds the increment before addition. The [width tests](../../tests/vector_width_region_contracts.cpp) check both bit patterns.

### Join and Smooth

- [Join](../../src/vector/edit/vector_joint_line.cpp) merges overlaps, closes endpoint gaps and finally extends toward peers. A one-pixel radius is 16 raw units. Gather chooses a single eligible end per Line and moves multiple ends to their mean. Two on one plane can merge with the first Line's color. Across planes they keep separate identities. A singleton tries a directed extension and then the nearest point.
- [Join on Paint or Select](../../src/vector/edit/vector_joint_region.cpp) edits the Border. An ordinary connector stores flags `0x41`. A cut can change the graph while adding zero connectors. The [Region tests](../../tests/vector_joint_region_contracts.cpp) check that the cut survives save and undo.
- [Smooth](../../src/vector/edit/vector_line_smooth.cpp) checks the original stroke against the range before extending the edit to a whole Line. The explicit kernel accepts levels 0 through 724. Selector 0 skips the corner pass, 1 relaxes its angle test and 2 adds the accumulated fit test. It refits adjacent quadratics, remaps width nodes and rebuilds the ends. STAR offers a strength of 1 to 100. The core gesture command `execute_stylos_line_smooth` uses the selection at release and visits marked Vert-Line planes, including hidden or busy siblings. The current plane can be unmarked.
- [Node flags](../../src/vector/geometry/vector_node_flags.cpp) set or clear `0x4` and `0x8` at the physical Model start and end. A reversed Line selector keeps these physical meanings. Rebuilding a processed Line can record history even if those bits were already set.

In the Width and [Smooth command](../../src/vector/edit/vector_line_smooth_command.cpp) menus, application bit 0 enables the tool's whole-line setting. With that bit clear and owner indication set, Model flag `0x10000` selects marked curves and application bit `0x20` selects whole lines. Without indication an active selection normally skips the command. Width also accepts bit `0x20` alone to rewrite whole Lines in the selection.

## Choose the eraser by what should survive

| Mode | Drawing Line | Pure Line on Paint or Select | Paint child |
|---|---|---|---|
| Point (0) | Keep the spans outside the hit | Split and detach hit Models, then repair Regions | Trace the mask, cut the Regions and delete the selected Faces |
| Whole (1) | Retire the entire hit Line and its exclusive geometry | Release the Line and let material repair decide which boundaries survive | Delete Faces in every hit Region |
| Trim (2) | Extend removal to intersections or endpoints | Partition runs of whole Model members | Same Region operation as Whole |

On the indexed STAR route, the [eraser](../../src/tools/vector/drawing_eraser.cpp) sweeps between successive positions against the original curves. Whole and Trim respect selection boundaries. Other layers can supply Trim intersections while the writable targets stay fixed. The preview draws fragments at their original place in the stack.

For an existing mask, pass a [`VectorEraserPacket`](../../include/retas/vector_eraser_tool.hpp). For mapped pointer samples, [`prepare_vector_eraser_stroke`](../../include/retas/vector_eraser_stroke.hpp) returns a mask owner. Its `packet()` borrows the mask, so keep the frozen stroke alive through the call. Use `execute_vector_eraser_stroke` to include the document selection. The following command erases from the brush output above.

```sh
paintman_process "$out/red.cel" "$out/cut.cel" vector-erase-stroke \
  --erase-mode point --pattern 1 --pen-px 4 \
  --erase-sample 10 4 1 --erase-sample 10 12 1
```

On this fixture a 4 px tip removes one Face. Reducing it to 2 px gives zero deleted Faces and still changes storage and records history.

The native eraser accepts pattern 0 for Square and 1 for Circle. A rectangle alone works for a Square Line packet. A Paint child requires a real mask at 4x on Paint or 1x on Select. `mask_scale` converts the bounds and `mask_dpi` supplies the physical density, defaulting to owner DPI times the scale. The [group worker](../../src/tools/vector/vector_eraser_group.cpp) counts hidden Paint siblings when deciding whether every Paint child is targeted.

For selection states 2 through 4, mask cleanup reads the actual selection bits in the working rectangle. If the tool mask DPI is lower, cleanup is skipped. The integer scale is `trunc(mask_dpi / selection_dpi)`. Paint uses four times the layer DPI. Select uses the page or retained temporary raster's DPI. The [cleanup pass](../../src/tools/vector/vector_eraser_group.cpp) maps each allocated destination tile back to selection coordinates and truncates the clipped edges. When the scale does not divide 256, this can leave a boundary pixel set. The [3× case](../../tests/vector_eraser_group_contracts.cpp) keeps (255, 3).

At 1x the Circle can apply a minimum half-width of 9.6 raw units. At 4x the grouped Circle forces that floor and the Square clamps its radius to two mask pixels. A 4x Polyline outline with the minimum enabled uses 2.4 raw units at matching DPI. The [mask tests](../../tests/vector_bit_mask_render_contracts.cpp) cover the distinction.

The [Stylos eraser](../../src/tools/vector/vector_eraser_stroke.cpp) captures visible, marked, unlocked children in plane order at press and reads the selection at release. A marked binary Detail plane can share the gesture with vector strokes. When the active child uses opacity mode 4, only that child participates. One undo reverses the gesture.

Its [square spacing](../../src/vector/render/vector_square_mask_render.cpp) is 15% of the pressure-scaled diameter. For a 25 px tip at pressure `0.8f`, Mac i386 rounds the product to 20 before calculating a 3 px spacing. Win32 keeps a value slightly above 3. A short stroke can therefore hit a different line. See [gesture arithmetic](../../tests/vector_eraser_stroke_contracts.cpp) and [Point and Trim cuts](../../tests/vector_eraser_point_trim_contracts.cpp).

## Check the result before saving

The synchronous `apply_*` entries edit `DocumentData`. Use the `execute_*` or session entry points for document history. Finish floating, transform and move operations first. Keep the document, aliased storage, settings and sample spans stable until return. A worker needs exclusive access. Another thread can request cancellation without touching the source. Mask generation checks detect changes to the captured object and provide no thread synchronization.

The [output checks](../../src/vector/vector_tool_output_admission.cpp) validate the encoded candidate, including hidden siblings, with the renderer for the resulting graph. Brush can also require whole-document image preparation. Stale capture, cancellation or failed validation discards the private edit. Read the fields that the chosen operation returns.

| Field | What it answers |
|---|---|
| `performed` | Did the tool reach its own success condition, such as Brush producing a Line or grouped Eraser deleting a Face? |
| `storage_changed` | Did records, child lists or effective allocator values change? |
| `history_recorded` | Did the document add an undo entry? |
| `dirty`, `document_damage` | For Brush and Eraser, what area needs repainting in owner and page pixels? |
| `context_dirty` or `converter_dirty` | What raw area did the conversion affect? |

A positive converter area can record history even when the pixels match. Some selected transfers, Brush and grouped Eraser can publish changed storage with an empty area and keep both history stacks. A vector edit can report zero changed pixels because it writes geometry. Verify the saved [paths](vector-paths.md) and [pixels](vector-rendering.md) separately.
