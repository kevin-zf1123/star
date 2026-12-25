# Select and recolor vector artwork

[简体中文](../zh/reference/vector-color.zh.md) · [Documentation](../README.md)

To find every stroke with the same stored color, call `Document::select_color` on its plane. To recolor everything intersecting a rectangle, use `line-color`. To fill blank space or edit previously marked strokes, use [Fill or ChangeGray](vector-paint-commands.md). The [CEL paint records](vector-paint.md) identify a Line (LC), its member Model curves (MCs), their subcurves (SCs) and the Faces attached to Regions.

## Recolor a whole stroke or a patch

Use an input CEL whose active plane contains a solid red rectangle covering the test area. The [sample `vector_paint_fixture()`](../../tests/vector_document_geometry_fixture.hpp) supplies one. Run from the repository root with `paintman_process` built in `build/core`.

```sh
build/core/paintman_process square.cel whole.cel line-color --color64 4567abcd23451234 --whole-vector 1 --color-rect 10 10 10 10
build/core/paintman_process square.cel patch.cel line-color --color64 4567abcd23451234 --whole-vector 0 --color-rect 10 10 10 10
build/core/paintman_process patch.cel patch.png render
```

In both outputs `changed_records` is 1. The whole-object output contains one Face. The patch output has two. Pixel `(12,13)` inside the patch takes RGB `12 23 AB` at 8 bits per channel, and `(9,13)` remains red. The original Face is opaque. The leading `4567` of `AAAABBBBGGGGRRRR` has no effect on that alpha. See the [CLI cases](../../tests/process_cli_contracts.cpp).

[`LineColorSettings::whole_vector`](../../include/retas/line_color.hpp) defaults to 0 in C++ and [the CLI](../../src/cli/process.cpp) defaults to 1. `--color-rect x y width height` uses layer-local pixels. Omitting it covers the layer. The C++ overloads also accept an immutable `BinaryMask` matching the layer dimensions. The tools preserve the current document selection.

| Target | Whole object | Partial cut |
|---|---|---|
| Line | Test original spans and saved LC/MC boxes. Write the input RGB and alpha `FFFF` to each hit LC. | Split into inside and outside runs. Recolor the inside runs and retain outside colors. The cutter needs Vert-Line topology or a Paint or Select Border. |
| Solid Face | Test the Region with its holes. Replace RGB and preserve all 16 alpha bits, including zero. | Copy the boundary into the graph. Recolor only the first Face on the active plane in each selected Region, preserving its inherited alpha. |
| Gradient or texture | Detach the old material and make the Face opaque solid. | Detach only the selected patch. A remaining consumer keeps the original material alive. |

[LCOL](../../src/tools/line_color_tool.cpp) accepts Pure-Line `0x21110001` and `0x21120001`, Vert-Line `0x21210001`, and Paint planes `0x22100001` and `0x22100002`. Vert-Line `0x21220001` can be a sibling but cannot be the active LCOL target. Face edits require Paint or Select. Line edits also accept Line, Vert-Line or Temp owners. The layer must be visible and idle, with normal mode, opacity 100 and depth 32 or 64. The active plane must be visible, decoded, free of raster storage and have zero dimensions and depth at 16 times the layer DPI. Its own busy flag does not block LCOL. Hidden siblings participate in the [output check](../../src/vector/vector_tool_output_admission.cpp), even on a miss or equal-color write.

The [Line cutter](../../src/vector/edit/vector_line_color_cut.cpp) snapshots original LC order. It estimates arc length with four chords, accumulates a Float32 parameter and advances four sample steps after a transition. The final endpoint has no extra sample. A zero selector reverses the resulting parts. The cutter splits width profiles at the same parameter, retains ordered duplicates, repairs the affected Loop sides and endpoints, inserts residual Lines before the source and appends selected runs. Untouched SCs keep their identities.

The [Face cutter](../../src/vector/edit/vector_line_color_face_cut.cpp) builds four Models for a rectangle or traces a mask into sampled contours. It creates a temporary exterior, copies the geometry without mapping paint planes, integrates intersecting boundaries and merges the exteriors. After coloring it reloads the material lists before dissolving equivalent neighboring Regions. This order prevents a released material from reappearing. A selected Region without a target Face can change topology alone.

`apply_line_color_tool` edits `DocumentData`. `execute_line_color_tool` requires settled floating, transform, frame and vanishing-point sessions. It records one undo item when saved damage has positive area, even for an unchanged color. Each raw edge is divided by 16 toward zero and padded outward by two pixels. A storage-only change with empty damage retains both history stacks. `changed_records` counts different values and `changed_pixels` remains zero. See [LCOL undo and cut cases](../../tests/vector_line_color_tool_contracts.cpp).

## Select by stored color

For an open `retas::Document`, the following function selects opaque red on the current plane. The application's vector preference chooses whether to generate a bitmap or mark objects. The return value reports command admission, including an empty match.

```cpp
#include "retas/selection_color.hpp"

bool select_red(retas::Document& doc) {
    return doc.select_color(retas::SelectionColorCommand::Color,
                            {65535, 0, 0, 65535}, "Select red");
}
```

[`Document::select_color`](../../src/document/document.cpp) requires a visible current layer and plane, excludes auxiliary layers with `0x40000000`, and excludes plane mode 4 for `ColorSpace`. Busy, selection and runtime operability flags do not gate this query. The command records the selection, settles floating content and resolves the target again. A vector plane uses `application_vector_selection_flags.value_or(region_selection.vector_flags)`. Bit 0 set chooses a bitmap. Bit 0 clear chooses primitive marks.

| Command | Match | Existing selection |
|---|---|---|
| `Color` | Equal LC Color64, or Face bit 0 set and equal Color64 | Replace |
| `NotColor` | Unequal LC, or Face bit 0 clear or unequal color. Includes gradients and textures. | Replace |
| `ColorAdd` | Same as `Color` | Add |
| `ColorSpace` | Any qualifying LC color, solid color, gradient stop or backed texture pixel outside the YIQ limits | Replace by default, add with `additive_space=true` |

Equality includes alpha, even at zero. It uses the LC's color independently of the plane's Common color. Only the exact Face tags 2 and 4 read material IDs. Unknown odd tags can match zero after loading. A null material produces no `ColorSpace` match. A match on any material sample selects the entire Face. Stop positions, gradient axes and texture transforms have no role in the test.

[`outside_space`](../../src/document/selection/selection_color_math.hpp) ignores the reference color and transparent samples. It normalizes RGB using Float32 factors `0x3b808081` for bytes and `0x37800080` for 16-bit words, rounds each product to Float32 and evaluates the following expressions in binary64 with Float32 coefficients.

$$
\begin{aligned}
Y &= 0.299r + 0.587g + 0.114b \\
I &= 0.596r - 0.275g - 0.321b \\
Q &= 0.212r - 0.523g + 0.311b \\
C &= \sqrt{I^2+Q^2}
\end{aligned}
$$

A sample qualifies when $Y+C>1.05$ or $Y-C<-0.2$. Lines, solids and stops use full alpha words. Textures use the high byte after conversion to 32 bits. Alpha 1 survives on a gradient stop and becomes zero on a 64-bit texture pixel. The [selection scan](../../src/document/selection/selection_vector_color.cpp) accepts sparse 1-, 2-, 8-, 16-, 24-, 32- and 64-bit images, skipping missing tiles and padding beyond the logical edge.

## Compare bitmap coverage and primitive marks

Both [selection functions](../../include/retas/selection_color.hpp) leave their input unchanged. Replace resets origin, bounds, bitmap and indication cache while retaining carrier dimensions, DPI and vector preferences. Add preserves prior coverage and origin. A miss therefore empties a replacement and leaves additive coverage intact.

### Bitmap selection

`select_vector_color_bitmap` creates a one-bit scratch image at page dimensions and DPI. For each matching LC or Region outer box it computes a binary64 ratio `layerDPI / planeDPI`, multiplies each edge by that ratio, truncates toward zero and adds `layerOrigin - selectionOrigin`. It clips against the translated page and scratch bounds, splitting at 256-pixel block edges. Drawing geometry uses 16 raw units per pixel and the integer translation. The plane position adds no further offset.

- Lines draw in forward order, including the right endpoint. A nonzero alpha word sets bits and a later zero-alpha stroke can clear them. `minimum_width=true` uses Float32 bits `0x4119999a` (about 9.6 raw units). Saved bounds and endpoint profiles still apply.
- Faces fill the original Region with its holes, excluding the right endpoint. Once a material matches, its alpha and texture pattern do not mask the coverage.
- The tight extent determines logical bounds. Actual bit copies also clip to the retained carrier. A smaller carrier can leave nonempty bounds without accessible selected bits. For a 128 × 256 source copied into 128 × 512, Replace retains a second, empty block at `(0,1)` after the last row advance. Add onto an active mask uses OR and needs only `(0,0)` in this example. See the [bitmap cases](../../tests/selection_vector_color_contracts.cpp).

### Primitive selection

`prepare_vector_color_primitive_selection` returns a candidate document, indication state and selection. It marks every MC of a matching LC with `0x10000`. A matching Face receives that bit on the Face alone. A Line without members can count as a hit, and a Face without a Region can be marked. The scan needs neither geometry sampling nor a page-sized image.

The plane summary `common.flags[3]` reflects this scan. The layer summary is the logical OR of all child summaries, including hidden planes. An Add miss can therefore preserve a marked MC while clearing its plane summary. An admitted scan always returns `active=true` and `redraw=true`, even without a hit. It ends without a geometric refresh. See the [primitive cases](../../tests/selection_vector_primitive_contracts.cpp).

## Refresh indications and replay selections

[Indication refresh](../../src/vector/vector_indication.cpp) first clears old marks if `vector_indication_active` is true. It visits only marked layers and marked child chains. Line children clear linked MC marks and Paint children clear listed Faces. Both reset child summaries. Shape and Ruler clear only their extension records and retain child summaries. Each visited layer loses its summary. Orphan records and marks behind an inactive global flag survive.

Refresh stops after clearing if the selection is empty or bit 0 is set. Otherwise the worker counts selected, visible, idle layers before testing family or `runtime_operable`. With one candidate, children must be selected and visible. With several, visibility suffices. Only operable layers receive new marks. The [CEL loader](../../src/io/cel/native_cel.cpp) enables Paint for this pass and leaves loaded Line, Vert-Line, Select, Shape and Ruler disabled. Fresh elements default to enabled.

| Flags | Geometry test and mark |
|---|---|
| `0x100 + 0x10` | Test each MC after its LC box, even for FullPlane. Takes priority over `0x20`. |
| `0x100 + 0x20` | Test a whole LC and mark its members. FullPlane bypasses geometry. |
| `0x200` | Test the Region and mark the Face. |
| `0x100 + 0x40` | Test the Region and mark outer and hole MCs with a live LC on a selected Line plane, including hidden planes. Set that Line plane's summary too. |
| `0x400` | Mark Ruler or Shape extensions. A Ruler uses its Line. A Shape follows the Region of its first referenced Face, falling back to its Line if that Face is absent. |
| `0x4` | Require containment instead of any hit. |

The [frozen Line selection](../../include/retas/vector_line_selection.hpp) uses the actual bitmap for both Mask and VectorIndicated. Bounds use `16 * documentDPI / carrierDPI`. The Face stencil uses `topologyDPI / carrierDPI` for geometry. The two scales are independent. For example, a 144 dpi document and a 72 dpi bitmap use 32 raw units per mask pixel for the bounds. Only the stencil path that omits the bitmap DPI restricts the scale to 4 or 16. The topology belongs to the Border or the Shape plane that owns the Region. For document and carrier DPI 144, a raw square from `(16,16)` to `(48,48)` hits mask bit `(2,2)` at topology DPI 2304 and misses at 576. See [indication tests](../../tests/vector_indication_contracts.cpp).

[Explicit clear and refresh](../../include/retas/vector_indication.hpp) return the new global state and request a redraw if the old state was active or any new predicate hit. The Document methods leave the artwork dirty flag and history stacks alone. `set_region_selection` only assigns the selection. `select_region` normally records a selection item and refreshes indications even when the coverage matches.

[Selection replay](../../tests/selection_indication_history_contracts.cpp) restores coverage and recomputes marks from current artwork and preferences. State 4 becomes Mask and loses its cached graph. Equal carrier dimensions retain the live DPI. Paired raster edits use their prepared storage. Floating offset Undo restores the offset before the selection, and Redo restores the selection first. [Color commands](../../tests/selection_color_command_contracts.cpp) group the selection with any settlement and keep selection-only edits separate from the artwork dirty state.

[`prepare_live_floating_capture`](../../src/document/selection/floating.cpp) consumes the existing marks, then refreshes the remainder once, even for an empty transfer. Paint binds the source before filtering Line and Face categories, so a source history item can exist without floating content. Its [history manager](vector-paint.md) mirrors restored content before indication refresh. Keep borrowed documents, masks and shared backing stable through synchronous calls. Source checks guard publication but provide no mutual exclusion. Invalid references, exhausted storage, observed cancellation or a stale candidate prevent publication.
