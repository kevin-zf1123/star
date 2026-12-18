# Stylos vector pen

The pen (`PEN `, 钢笔) appends a persistent line to the current Vert-Line child of a vector drawing or correction layer. New Drawing creates a CDGA with the main-line child active. Select the pen in the tool palette, set its width and correction level, then release the pointer to commit the stroke. The command-line equivalent accepts ordered client samples. The first sample presses and the last releases.

```sh
paintman_process input.dga output.dga stylos-pen \
  --pen-px 5 --sampling 1 --sampling-level 4 --pressure-on 1 \
  --color64 0xffff889977665544 \
  --pen-sample 8 8 0.2 --pen-sample 12 10 0.5 --pen-sample 24 16 0.8
```

### Pen presets and shortcuts

With Pen active, pressing its assigned key again cycles presets 1 → 2 → 3 → 1. The original default key is X. Each preset keeps its own inlet, outlet, correction, magnet, pressure and corner switches. All six shortcut commands update the current preset, including while Direct Draw disables the corresponding checkbox. The size commands adjust only the active unit by 1 px or 0.01 mm. Win32 dispatches these commands through `53A360` and queries them through `53A530`. The Mac i386 counterparts are `221290` and `221480`. The corner binding in a shortcut profile is `SHORTCUT_TOOLOPTION_TOGGLE_SHARPENCORNER`.

The metric panel shows width to two decimal places and both taper lengths to one. On Win32, activating a preset writes these displayed values back into that preset, even when the taper switches are off. With initial widths 0.254, 0.637 and 0.813 mm, the original stored strokes use 0.25, 0.64 and 0.81 mm. The edit and Undo files for each one were reproduced in full. Starting taper lengths 1.237 and 2.876 mm were saved as 1.2 and 2.9 mm. The Win32 refresh and edit handlers are `71EF40 → 743520` and `720140 → 71EB60/71EC70/71ED40`. Static inspection of Mac i386 `38D9D0` and `38DCC0` confirms its display precision. [Pen controls](../src/ui/options/stylos_pen_options.cpp) · [Preset tests](../tests/eraser_options_contracts.cpp)

## Win32 function correspondence

| Stage | Original | Rebuild behavior |
|---|---|---|
| Tool and settings | `0x4042A0`, `0x53AFB0`, `0x539C30`, `0x53A2B0`, `0x53A580` | Three PenTool profiles. A fresh profile uses 5 px or 0.5 mm, sampling level 4, pressure and taper off. |
| Target and color | `0x53A6E0`, `0x53B090`, `0x53ABF0`, `0x53C660` | Select the visible editable drawing child and capture the primary color at press. The raw half-width is eight times the pixel width or DPI × 16 × width in mm / 50.8. |
| Input correction | `0x53E330`, `0x53E7E0`, `0x53EDD0`, `0x5C3330`, `0x5C2DF0` | Convert to owner-local sixteenth-pixel coordinates. With sampling enabled, average the five newest available samples. Without it the downstream sampler still runs at level 1. Direct Draw also bypasses the mean, taper and sharpening. |
| Pressure and taper | `0x5C5340`, `0x5C3CE0`, `0x5C3AD0`, `0x5C48A0`, `0x5C4A40`, `0x5C4C00` | Delay input over the enabled taper lengths. Interpolate position and pressure at a boundary while retaining its path distance. When both tapers overlap, their common peak is at total distance × inlet length / sum of lengths. |
| Geometry and width | `0x5C5CE0`, `0x5C5650`, `0x5C4C70`, `0x5C4270` | Emit linear or quadratic spans and width keys. Fixed-width strokes keep the native model flag. Pressure or a nonzero taper produces variable width. |
| Release and selection | `0x53B280 → 0x5427A0 → 0x53FBE0 → 0x53F180` | Recolor the surviving temporary line to the primary color captured at press. The fixed child color is used in preview. Selection is read at release. |
| Whole-line append | `0x5CA2C0 → 0x5CA150 → 0x5C9CF0`, `0x594760` | Allocate the new line at the end of the target child's list. Copy each oriented model, carrying its shared endpoint forward, and recalculate bounds. |
| Selected append | `0x5C07A0 → 0x5D4560 → 0x5D4050 → 0x5D3970 → 0x5D0470` | A rectangle or backed mask selects the segments to copy. When a stroke misses the selection, the ordinary pen leaves the artwork intact, records an undo step and clears the previous Redo branch. |
| History | `0x6B4B20`, `0x6B4C80`, `0x44DB70`, `0x44F410`, `0x44E6E0`, `0x627470 → 0x632E80` | Positive raw damage creates a VecDraw item for the target child. On replay the child reapplies its own color to its lines. A live Undo may retain allocator high-water marks after all new geometry has been released. |

The pen reuses the [sampler](../src/vector/geometry/vector_mask_contour.cpp), selection copy and VecDraw history. The [pressure setting](pressure-setting-contract.md) determines the input curve.

## Validation boundaries

The pen accepts drawing and correction owners with native 16× Vert-Line children, including owners at a different DPI from the page. The editor checks representable pool IDs, references, section sizes, storage and work. The active plane determines which line list receives the new stroke. [Resource accounting](resource-accounting-contract.md) · [DGA sample checks](verification.md#drawing-files)

The Win32 drag path creates three temporary lines at `0x5C3750`. They hold accepted geometry, a short fitted preview and the latest raw segments. `0x5C5160` replaces the short preview, and `0x5C45E0` removes raw segments as the fitted anchor advances. `0x53D440 → 0x61C670` redraws the temporary backing before release. The canvas advances those three lines on accepted movement. The first accepted point has no area. A new raw segment can be visible while the inlet taper still holds the fitted line. Cancel restores the affected display pixels. Release retires both auxiliary lines.

The ordinary Win32 display reads a 1-bit backing or, with `AntiAliasTempLine`, an 8-bit backing. `VecAntiAlias` enables 2× sampling for the latter. `0x61ACC0` inserts the pen immediately above the current child. Higher siblings cover the pen. When owner opacity is below 100%, the children and the pen are drawn at full density into a private image before `0x639FE0` applies the owner opacity once. The fixed mask leaves `0x638C90` and `0x639B30` use the fixed color's RGB and the backing's coverage. [Preview compositor](../src/canvas/preview.cpp) · [Pixel and geometry checks](../tests/stylos_pen_contracts.cpp)

### Magnet and automatic join

Each of the three presets stores `MagnetOn` and `MagnetPower`. Strengths 1, 2 and 3 use search radii of `(sampling level + 2) × (8, 12 or 20)` in sixteenth-pixel units. Disabling sampling sets its effective level to 1. At strength 2 this leaves a 2.25 px radius. Direct Draw disables magnetic input and automatic joining. The CLI accepts `--magnet-on`, `--magnet-power` and a per-event `--pen-shift-sample x y pressure` alongside normal pen samples.

| Win32 path | Gesture behavior |
|---|---|
| `0x53E330 → 0x61C3F0 → 0x632FE0 → 0x594B80 → 0x598040` | Press queries all visible line children in storage order before initializing the moving average. A body hit at the radius is included. A tie goes to the later visited subcurve. |
| `0x53E7E0 → 0x6B5070` | Moves first update the mean. With no lock they query only logical endpoints strictly inside one quarter of the radius. Equal-distance endpoints retain the first hit. |
| `0x53E7E0 → 0x594B80`, `0x53EDD0` | A locked move queries only the captured line at full radius. A miss or a temporary Shift toggle preserves the lock. Shift reverses the preset for the current move or release. The four release replays use that state. The final mode-2 point receives no independent magnetic query. |
| `0x53B280 → 0x583F50 → 0x583410` | Release with magnet active passes the final main-line mask and flag `0x20`. The current Vert-Line child is the sole source, even if unmarked. A disjoint selection can suppress ink transfer while this mask still connects existing geometry. |
| `0x5A8BB0 → 0x5A8540`, `0x5AFB30 → 0x5AF630` | Overlapping lines on the active plane can merge using the earlier source material. An endpoint can move to a visible sibling's curve interior while the sibling keeps its original subcurve. |
| `53B280 → 534330 → 450130 → 6B4C80 → 44DB70` | Add the raw release and join rectangles to the pending history area. VecDraw captures the earlier geometry and the final joined drawing, expanding the group rectangle by 16 raw units on each side. |

[Magnet lookup](../src/vector/geometry/vector_magnet.cpp) · [Input processing](../src/tools/vector/vector_brush_stroke.cpp) · [Automatic join](../src/vector/edit/vector_joint_line.cpp)

The release rectangle comes from the terminal sampler packets, the two temporary lines as they are retired, and the final main line. The four preceding pressure-drain moves have their own display damage. Where joining changes an existing line, the history rectangle also covers the old and new bounds of the affected lines. Mac i386 uses `224B32 → 224C33 → 4045B0 → 594810 → 3F8CD0` for this path. On the Win32 `I0008.dga` reference, Undo restores the six geometry pools and places lines 108 and 230 last on the active child. Redo places the two existing lines before the new line 110. The rebuilt edit, Undo and Redo files match in full with minimum line width enabled.

The interactive pen groups successive strokes on the same target until the idle timer fires. A new press stops the timer and the next release starts it again. Saving or replaying history closes the current group. The Qt canvas also closes it when window deactivation or loss of the pointer grab interrupts a held stroke, or when the drawing target changes. With `UndoTime` set to 1.5 seconds, two strokes 40 ms apart changed the active line count from 145 to 147 and a single Undo restored 145. With a 2.2-second gap, successive Undo operations restored 146 and 145. The macOS Qt canvas reproduced the original Win32 files after the edit, two Undos and two Redos in each case. [Stroke publication](../src/tools/vector/stylos_pen.cpp) · [History tests](../tests/stylos_pen_contracts.cpp) · [Canvas timer tests](../tests/layer_plane_ui_contracts.cpp)

During a held pen or eraser stroke, the Win32 input loop at `46A1E0` drains keyboard messages `0x100` through `0x108` before dispatch. Escape leaves the stroke active until button release. On `I0008.dga`, moves following Escape extended the stored pen line to the same endpoint as the control gesture. Three strokes 40 ms apart formed one Undo item. With a 2.2-second pause after the second stroke, the first Undo retained two lines. Point, Trim and Whole erasers produced identical edit, Undo and Redo files with and without Escape.

On the Win32 reference drawing, a 60 × 30 pixel selection starting at (1061, 1494) cuts across the stroke. With sampling level 4, the rebuilt Win32 profile matches the original drawing files after edit, Undo and Redo for both the ordinary pen and magnet strength 3. The historical Mac arithmetic profile on the Qt canvas gives the same page and thumbnail pixels. Its magnetic edit and Redo differ from Win32 by one single-precision step in the fourth word of crosspoint 1318.

A six-sample stroke with the magnet enabled completed on all 126 drawings of a production cut. Each run rendered the full 3900 × 2000 page, saved and reopened the drawing, and checked the active child’s line identities after Undo and Redo. A child with 952 lines went through 953, 952 and 953. This fixed input exercises the whole transaction. A separate six-point gesture targeted an existing quadratic subcurve on the same 952-line child. The press snapped from raw (33414, 24026) to (33397, 24024). Joining changed two existing lines and left 951 on that child. Sibling geometry was preserved, all 7,800,000 preview pixels matched after reopening, and Redo reproduced the merged geometry and pixels.

On the 952-line child, a reproducible 65-event pressure stroke with an alternating vertical displacement of 1.25 px added one line in each sampling mode. With correction off it stored 62 subcurves and 124 width nodes. Level 4 stored six subcurves and 36 width nodes. Level 20 stored one subcurve and 28 width nodes. All three drawings reopened and re-encoded byte for byte. These counts describe the same synthesized input under the Win32 profile.

The same cut was tested through the Line, Curve and Polyline document sessions. All 378 operations added one persistent line, and save/reopen plus Undo and Redo preserved the expected ordered line list. Four of the drawings also exercised partially selected strokes for all three tools. On the largest main-line child, offscreen Qt mouse input snapped a Line press from raw (33414,24026) to (33397,24024), which matched the stored vertex. A separate Qt tablet gesture grew its list from 952 to 953. An inverted tablet tip removed the new line, and Undo and Redo restored the two ordered lists.

### Related drawing functions

| Operation | Stylos Win32 | Stylos Mac i386 | Rebuild behavior |
|---|---|---|---|
| Temp binding and flushing | `53D1A0`, `53BF60` | `25B050`, `25ABD0` | Retain grown dimensions, replace the origin for the current layer, and clear transient ink after release. |
| Join | `584390`, `583F50`, `583410`, `44DD80` | `3834C0`, `382230`, `37FBB0`, `3F8890` | Collect one ordered set of affected children and bind their raw history window. A split peer can extend the history beyond the immediate display damage. |
| Primitive-tool magnet | `557540` (Line/Curve), `55A5C0` (Polyline), `561880` (Shape) → `6B5070` | `2D8030`, `46AF50`, `2EDAC0` → `594B50` | Prefer visible endpoints, then project onto a curve body using its platform's sampled coordinates. |
| Directed Join intersection | `5AFD89 → 61C4C0 → 598880 → 58C9D0` | `1FBFE0 → 209C0 → 1278E0 → 1113F0` | Keep the first candidate at the smallest ray parameter below one. The target parameter determines both controls when the peer splits. |
| Join nearest-point fallback | `5AFB30 → 61C3F0 → 58B740 → 547570` | `1FBFE0 → 20480 → 10F910 → 67DE0` | When the tangent probe misses, project onto sampled chords. The selected integer point moves the loose endpoint and splits an interior peer. |
| Eraser hit and cut | `5D3970 → 5C09C0`, `5C1620 → 5CFD30` | `A8300 → B43E0`, `B60E0 → 9C710` | Sample a binary mask with the platform's curve coordinates. Point erasing records transitions, then remaps later cuts onto the surviving subcurve. Whole and Trim first test line membership in the mask. |
| Smooth | `585E20`, `5C06A0` | `4A6920`, `B1730` | Bind the released Temp bitmap at its DPI with zero raw offset, then smooth eligible curves. |
| Line width | `588CC0`, `588860`, `588390`, `44DB70` | `4AD9E0`, `4ACFE0`, `4A9730`, `3F8CD0` | Convert the scope per target and record raw damage per affected Vert-Line child. |
| Width-node split | `5A0EE0` | `145930` | Copy the two new profiles and reproduce each platform's rounding at the cut. |
| Line and Curve | Tool registration `4042A0`, constructors `557920` and `557990`, release worker `558100` | Constructors `2D8B10` and `2D8AE0`, release worker `2D91F0` | Append to the current main- or color-line child, or transfer selected pieces through the temporary line. |
| Polyline | Constructor `55E1A0`, finish `55FDA0`, line bounds `55EB90`, transfer `53F180` | Constructor `4706A0`, finish `4788C0`, line bounds `472400`, transfer `264090` | Bind the direct LC bounds or the converter’s replacement bounds. A selected long line can have surviving pieces on both sides of the selection. |

On Mac the ordinary Vert-Line binder is `594750 → 3F8CD0`. The selected transfer uses `265D50 → 264090 → AAC60` and dispatches its replacement bounds through `594810` to that binder. The Win32 counterparts are `6B4B20 → 44DB70`, `53FBE0 → 53F180 → 5D4560`, and `6B4C80`.

The [coordinate contract](vector-coordinate-topology-contract.md), [Join and Smooth contract](vector-line-edit-contract.md), [width contract](line-width-contract.md) and [eraser contract](vector-eraser-contract.md) describe the input domains and replay behavior.

The Shape tool draws a rectangle, ellipse or polygon outline directly on the active Vert-Line child. Win32 `563F10 → 5632B0` and Mac `2F4980 → 2EFBE0` finish the new LC before passing its raw bounding box to VecDraw. VecDraw expands the box by 16 raw units per side. The view converts that expanded box to pixels by truncating each edge toward zero and adding one to the right and bottom. With a partial selection the tool builds a temporary line. The view uses its source box, and Undo uses the converter's surviving source and destination bounds. Both routes use the ordinary drawing archive limits and validate the sparse AA2 output.

A Smooth gesture also uses the platform's curve coordinates for pruning width nodes. At level 1 it removes the middle node only when the squared distance between its neighbors is less than 4,096 raw units squared. The fitted centerline can also differ. For two tangents at a right angle, the Win32 heading calculation can round just above 90 degrees while Mac `63C670 → 1D9A70` compares exactly 90. The Win32 fixture saves four subcurves and the Mac fixture saves one. [Smooth gesture tests](../tests/vector_line_smooth_contracts.cpp)

The Mac drawing-width worker rounds the per-node whole-line increment, subdivision candidates and interpolation intermediates to binary32. In a partial edit, the rounded Bézier position selects the affected pixel row. [Line width](line-width-contract.md#stylos-platform-arithmetic)

A physical Wacom session in the original Win32 Stylos under CrossOver added 16 lines and 461 width nodes on two children of a 3900 × 2000 production drawing. The first line carried 98 width nodes with 57 distinct scales. Native Undo removed the last LC, its two subcurves and eight width nodes. Native Redo reproduced the complete saved DGA byte for byte. Binding that same pre/post graph pair in the rebuild reproduced the saved drawing owner, all 31 child payloads and all page pixels on Undo and Redo. The in-memory allocator retained three higher pool cursors on Undo until canonical save. This comparison verifies history replay for that final pen edit. The Windows executable was the original 2.6.0.0 build with the local WinTab bridge and CrossOver dialog resources.

On copies of that same saved drawing, a 4 px circular eraser crossed the final stroke on child 26. Point changed 89 page pixels. At this location, Trim and Whole each removed the entire LC and changed 343 pixels. For both platform profiles, each whole-line removal reproduced the native Undo file's encoded owner, all 31 child payloads, and the rendered page. This comparison uses the native removal of that particular stroke as its reference. [Whole and Trim](../tests/vector_eraser_tool_contracts.cpp) · [Point cuts](../tests/vector_eraser_point_trim_contracts.cpp)

When a Point erasure makes a control coincide with the cut endpoint, Stylos still uses the two cut hints to construct its crosspoint. Depending on the native geometry and hints, the retained head can carry two anchors at the cut on Win32 or two sampled endpoint lanes on Mac. Save/reopen and Undo/Redo preserve those records. [Cut endpoint arithmetic](vector-eraser-contract.md#coincident-control-at-a-cut)

### Original edit and history reference

The Win32 original and the rebuild produce the same complete DGA for each of these edits on working copies of `I0008.dga`. The curve starts from a copy that already contains the straight coordinate-calibration line. Each Undo and Redo file also matches byte for byte when saving with minimum line width enabled. The pixel counts below compare each original save with its own starting file, rendered with the same full-page renderer at 3900 × 2000.

| Gesture on drawing child 10 (zero-based) | Edited pixels | Pixels different after Undo | Pixels different after Redo |
|---|---:|---:|---:|
| Gather endpoints, 5 px gap, rectangle (1025, 1450, 100, 125) | 1400 | 12 | 1405 |
| Smooth whole lines and corners, level 12, rectangle (1049, 1484, 40, 40) | 733 | 3 | 734 |
| Multiply whole-line widths by 1.5, same rectangle | 419 | 3 | 422 |
| Translate line 108 by (+32, +16) raw units | 546 | 32 | 548 |
| Point erase at (1069, 1504), 0.5 mm circular tip | 200 | 32 | 200 |
| Trim at the same point and width | 268 | 32 | 268 |
| Whole-line erase at the same point and width | 315 | 32 | 315 |
| Quadratic through the 30° decision boundary, 0.25 mm | 1301 | 8 | 1309 |
| Pen, 0.5 mm, correction off | 560 | 0 | 560 |
| Same mouse path, correction level 4 | 534 | 0 | 534 |
| Same mouse path, correction level 20 | 444 | 0 | 444 |
| Same mouse path, Direct Draw with corner and magnet options set | 560 | 0 | 560 |
| Same mouse path, correction level 4 and Sharpen Corner | 536 | 0 | 536 |
| Same mouse path, correction level 4 and magnet strength 3 | 744 | 32 | 777 |

The pen used 13 cursor positions held for 65 ms each. The Win32 drag loop (`46A1E0 → 5312E0` on the mouse path) can read the current position repeatedly between moves. Repeating each position until the five-sample mean fills reproduces all three files for levels 4 and 20. Sending only the position changes at level 4 yields four subcurves and changes 502 page pixels relative to the original edit. The original stores nine subcurves at level 4, eight with correction off and one at level 20. Qt delivers stationary mouse samples on successive event-loop turns, allowing an intervening movement to change the window before it fills.

The straight calibration line starts at raw (17104, 24064), exactly 16 times the eraser click. The quadratic has raw start (14400, 26400), control (14816, 26256) and end (18656, 21824). For CLI replay, select `--units mm` and `--minimum-width-on 1` with the table’s effective width.

Win32’s active metric width field formats LINE/CURV to two decimal places and ERAS to one. Updating the field sends an edit notification that parses the displayed width back into the tool. Thus PFF values of 0.254 and 0.508 become 0.25 and 0.5 mm respectively when the panel binds. A user can type additional digits and retain them until the next panel refresh. The PFF reader preserves the original double in pixel units. Win32 routes the display update through `743520 → 743390` and the parse through `71E5A0 → 71D5D0` (LINE/CURV) or `716E50 → 716240` (ERAS). The Mac i386 display setter and commit handler are distinct. Static inspection confirms the display precision there. Activation-time writeback on the original Carbon host remains unverified.

### Brush, rectangle, polygon and lasso ranges

Join, Smooth and Line Width accept four ways to specify the affected lines. On separate copies of `I0008.dga`, the Qt canvas running on macOS arm64 reproduced the complete Win32 edit, Undo and Redo files for all twelve tool/range combinations at 100% zoom. Each table entry lists full-page pixels different from the same gesture’s starting file, in edit / Undo / Redo order.

| Range | Join | Smooth | Line Width |
|---|---:|---:|---:|
| 6 mm brush | 444 / 1 / 444 | 766 / 4 / 768 | 834 / 4 / 838 |
| Rectangle | 1400 / 12 / 1405 | 733 / 3 / 734 | 419 / 3 / 422 |
| Polygon | 701 / 1 / 702 | 766 / 4 / 768 | 743 / 4 / 747 |
| Lasso | 701 / 1 / 702 | 766 / 4 / 768 | 743 / 4 / 747 |

The brush travelled from (1053,1488) to (1085,1520). Polygon and lasso used (1044,1466), (1107,1473), (1098,1544), (1065,1511) and (1030,1539). The rectangle dimensions are given above. Join used a 1 mm gap for the brush and the two contours, and a 5 px gap for the rectangle. Smooth used level 12 with corner and whole-line processing enabled. Width multiplied the entire line by 1.5. The metric brush radius is stored as binary32 in raw units before view synchronization. Win32 `57E480` multiplies by the reciprocal of 50.8. Mac i386 `373560` halves the width, multiplies by raw DPI and divides by 25.4. [Range brush](../src/canvas/mask_geometry.cpp) · [Stamp tests](../tests/selection_contracts.cpp)

In Win32, pressing Escape while holding the mouse button during a brush or rectangle drag leaves the range active until release. The three tools reproduced all eighteen edit, Undo and Redo files for these gestures through the Qt canvas.

After a polygon vertex is released, an Escape delivered to the drawing window removes that vertex. Return commits the polygon. The Win32 filter tool calls `57FBA0 → 55D380`. Escape clears a one-point path through `55CFF0` or backs up through `55D0D0`. Return calls `55CD80` and the tool consumes the completed range through `57EFF0`. The historical Mac equivalents `375A30 → 470060` recognize Carbon key codes 53 and 36. During a held button, a posted Escape preserves the polygon or lasso point and a posted Return leaves the polygon uncommitted. Right-click between vertices removes the last one. A double-click completes the polygon.

Win32 `55D420` also closes a polygon when the distance from the accepted pointer position to the first point is at most eight client pixels. On `I0008.dga` at 100%, offsets (7, 0), (8, 0) and (5, 6) from the first point committed the same triangle. Offsets (9, 0) and (6, 6) kept the range open. On a five-vertex contour, dropping the third vertex changed the Line Width result by 478 page pixels. Posting key messages to the original frame or drawing window between clicks produced the same geometry and history. In CrossOver, macOS keyboard input and Win32 `keybd_event` left the open path untouched in this setup even with the drawing window focused. Across the five closure offsets and seven message-delivery cases, the rebuilt edit, Undo and Redo files matched all 36 Win32 reference files. The four between-click cases also matched when the Qt events were sent to the corresponding main window or focused canvas.

Shift constrains the next polygon or lasso point in client space. Win32 `55D420 → 6B6460` reads either Shift key. Mac i386 `46E240 → 1DA6D0` polls left Shift (Carbon key 56). The helper selects a 45-degree sector and truncates each diagonal component separately. On `I0008.dga`, a pointer move of (+32, +32) pinned the corner at (+31, +32), changing 63 page pixels relative to the unconstrained corner. A (+32, +24) move produced (+28, +28). The shifted edits, their explicit-coordinate controls and the unshifted edit reproduced all 15 original Win32 edit, Undo and Redo files. Mac computes the heading in single precision. At delta (3363, 1393), the Mac profile selects 45 degrees and the Win32 profile selects horizontal.

Win32 refreshes the Join, Smooth and Line Width fields through `718360/7186E0`, `719110/718220` and `718990/718E90`. In metric mode each range-brush width, the join gap, the joining-line width, the width-smoothing distance and the fixed line width use one decimal place. The additive and subtractive widths use two. In pixel mode these millimetre values retain their stored precision. Both width multipliers use two decimal places in either unit, including the disabled multiplier. With PFF brush width 6.037 mm, join gap 1.037 mm and multiplier 1.5037, the original and rebuilt options produced 6.0 mm, 1.0 mm and 1.50. All three brush gestures above then reproduced their original edit, Undo and Redo files.

The Join palette exposes three vector options. Gather moves endpoints together and disables the ordinary gap and connector-width controls (`7174C0`). Uniform vector width enables its own distance control. Smooth vector line applies contour smoothing to a joined line. On the same range-brush drag, enabling both smoothing options changed 850 page pixels relative to Gather alone. The Qt canvas reproduced the three original files after edit, Undo and Redo, including all eleven child-plane payloads.

The Join input functions `581000` on Win32 and `379AB0` on Mac i386 convert the physical gap before the vector search. At 127 dpi with a 0.7 mm gap, Win32 truncates the raw radius to 55 and Mac to 56. A perpendicular peer at 56 sixteenth-pixel units is split on the Mac profile. At 55 units both profiles join it, and at 57 both miss. For width smoothing, Mac scales the DPI by 16 before the millimetre conversion, then `826860` adds 0.5 to a nonnegative distance and truncates. At a distance of exactly half a raw unit, Win32 preserves the incoming width knots and Mac smooths one raw unit at the endpoint. [Join tests](../tests/vector_joint_line_contracts.cpp)

### Erasing a raster detail plane and vector lines together

A drawing can store an 8×, 1-bit Detail plane (`0x11240001`) among its 16× vector children. The Win32 collector `629A40` preserves the marked children’s order. The release loop `537F13` sends vector children to `5D4560` and calls `536FA0` for each raster child. A single Undo restores both kinds of content. The raster item captures the transformed stroke rectangle before applying the mask. It exists even when the stroke hits no ink. An allocated source block overlapping an allocated destination block reports processing independently of the number of changed bits.

In an `I0008.dga` working copy with an added marked Detail plane, one 0.5 mm Point erasure split a line, taking the active child from 145 to 146 lines. It cleared 576 of 2,401 inked detail bits. Undo restored all 2,401 bits and 145 lines. The rebuild reproduced all three complete Win32 files.

Ordinary DGA previews composite the detail plane in its saved stack position. At equal owner and page DPI, `62ABA0 → 6396D0` counts the inked bits in each 8×8 cell. A v5 preview uses `62B3F0 → 638F40` on 2×2 cells inside a 4× sample grid, composites the vector siblings there, then resolves the group through `636C90`. A half-filled red cell above a solid black line gives RGB (127,64,64) in an ordinary preview and (127,0,0) in the measured v5 pattern. Placing that same cell behind the line gives black in both. [Mixed erasure](../tests/vector_eraser_stroke_contracts.cpp) · [Preview tests](../tests/vector_line_output_contracts.cpp)

The Win32 original saves a visible Detail child’s parent position differently from its child position. In both a 128 × 96 and a 512 × 128 drawing, the original encoded parent (3,2) as (0,0) while retaining child (13,9). Both ordinary and v5 previews include the parent’s initial offset in the first page block. Later blocks use the reset position. On the wider sample the v5 raster in the second column starts one 4× sample row lower. The rebuild reproduces all preview pixels in these four files and currently preserves the parent position in its serialized metadata. Original pixel coverage for this comparison is confined to the first row of 256-pixel page blocks.

### Square eraser on a drawing

On `I0008.dga`, a 1.7 mm Point eraser at (1069, 1504) produced a 72-pixel difference between square and round tips. Dragging through (1052, 1479), (1055, 1485), (1054, 1496), (1062, 1507), (1071, 1517) and (1080, 1521) produced a 148-pixel difference. Four Point gestures plus square Trim and Whole gestures reproduced all 18 original Win32 edit, Undo and Redo files with pressure disabled. In the Mac reconstruction of the square drags, the Point and Trim results each differed from Win32 in one crosspoint record. The page and both thumbnails matched.

Square stamp centers also depend on the host's distance rounding and pressure multiplication. A 25 px tip at mapped pressure `0.8f` can therefore erase a line on Mac that remains on Win32. [Spacing and full-gesture tests](vector-eraser-contract.md#square-stamp-spacing-on-drawings)

### Line Push

Select **线抓** in the drawing palette or cycle J through Join, Smooth, Line Width and Line Push. Press near a stroke and drag. Each line on the visible active drawing child whose centerline falls inside the grab radius responds independently. The default radius is 20 px in pixel mode or 2.0 mm in physical mode. The palette accepts 1–100 px or 0.1–10.0 mm. The default strength is 5 on a scale of 1–20.

The Stylos Bucket tool has its own owner gate. Win32 `545F80` and Mac `327240` exclude ordinary vector Drawing and Correction owners before looking up the active child. Their normal geometry consists of stored line records. The Shape tool creates its filled geometry through a separate path.

Object Select (`SLOB`, Y) picks horizontal or vertical document guides. Its Win32 press path `5679A0 → 567580 → 460470` and Mac path `4B84E0 → 4B8040 → 172040` both enumerate the guide list. Moving or deleting the selected guide records a guide history item.

| Mode | Effect of the drag |
|---|---|
| Fix both ends | Hold both terminal vertices and bend the line around the grab point. |
| Fix one end | Hold the end farther from the grab point along the path. A distance tie holds the logical last end. |
| Free both ends | Move either end when it falls within the strength-dependent reach. |
| Translate entire line | Move the line, its controls and crosspoints by the full pointer displacement. The strength control is disabled. |

The CLI option `--minimum-width-on 1` applies the original minimum-line-width preference when generating the saved previews. The CLI accepts a press followed by optional move and release points. Coordinates are integers in the active child's native space, normally 16 units per drawing pixel. A single point represents a click. For a fixed-end bend with a 192-unit downward drag, run the following command.

```sh
paintman_process input.dga output.dga line-push --push-mode fixed-ends --px 20 --push-power 5 \
  --point-raw 1536 2048 --point-raw 1536 2240 --stylos-platform win32
```

| Operation | Stylos Win32 | Stylos Mac i386 |
|---|---|---|
| Register LPUS and open its settings | `4042A0 → 56E300`, `56DD30 → 71CF50` | `305950`, `6CCE60` |
| Capture the active plane and hit-test curve bodies | `56EF40 → 56E430 → 594B80` | `4A4A00`, `119C30 → 126FB0` |
| Compute weights from the grab position and half-subcurve lengths | `56E6D0 → 59D310` | `4A3DD0` |
| Apply weighted motion and rotate the cut-end anchors | `56F460 → 56F1E0 → 56E150` | `4A1DD0 → 4A1950 → 4A15B0` |
| Translate the complete line | `56E040 → 590850` | `4A1460` |
| Normalize the surviving line and bind one history region | `56FA30 → 56ECD0 → 5B3600`, `44DB70` | `4A2F90 → 4A2AB0 → 13CA50`, `3F8CD0` |

The weighted modes distribute each pointer increment along the stored path. The reach in raw units is 64 times the square of the strength. A fixed end shortens its side's reach to the distance between the end and the grab. Each affected coordinate receives a cosine-weighted displacement truncated separately for that increment. Release normalizes every hit line and binds the union of its original and final bounds. A press that misses all lines preserves the redo stack.

Each subcurve contributes two stations, one at half its length for the control and one at its far end. The body hit gives the grab station in logical member order. Let `L` be the reach on the current side and `d` the path distance to the grab. At `d >= L` the weight is zero. Otherwise the weight is `cos(πd / (2L))`. The tool squares this weight on a free side and on a fixed side whose reach exceeds half the strength-dependent reach.

For a marked cut end, the press captures the two crosspoint anchors, the terminal vertex and the control direction. Drag rotates both original anchors about that vertex by the binary32 change in direction and translates them to the moved vertex. Each final absolute coordinate is truncated to an integer. The crosspoint center becomes the moved vertex. Win32 `56E150` and Mac `4A15B0` apply these operations in matrix order. For example, with a fixed vertex at (128, 128), moving the control from (160, 128) to (160, 160) moves the anchors (128, 120) and (128, 136) to (133, 122) and (122, 133).

The Win32 history binder expands the raw region by 16 units on every side. It captures each line whose complete saved bounding box lies inside that region, including neighboring lines that the drag did not move. Undo removes contained lines from the live child, keeps the other lines in their existing order, and appends the captured lines in their saved order. Redo uses the same rule with the opposite snapshot. Where line edges overlap, the changed draw order can alter a few antialiased pixels even when the restored coordinates are identical. The relevant functions are `44DB70` (window), `634300` (capture), `6341B0` (removal) and `44E6E0 → 627470 → 634030` (append). [History order test](../tests/stylos_line_push_contracts.cpp)

On the 3900 × 2000 production drawing `I0008.dga`, translating line 108 by (+32, +16) raw units also captures line 230 in the history window on child 10. The original Win32 save after Undo restores the owner geometry and places those two lines last, in the order 108, 230. Rendering that saved drawing changes 32 pixels relative to the starting page. The saved Redo differs from the first edited page by two pixels. With minimum line width enabled for the saved previews, the rebuild reproduces all three original DGA files byte for byte, including both thumbnails and all eleven child payloads. The 32-pixel comparison uses the same full-page renderer on both saved graphs.

On the same production drawing, dragging from (1069, 1504) to (1081, 1512) at strength 5 and a 0.5 mm radius changed 584 page pixels with both ends fixed, 608 with the far end fixed, 656 with both ends free and 660 with translation. Undo changed 32 pixels relative to the starting page in each mode. The Qt canvas on macOS and the Win32 arithmetic profile reproduced the twelve original edit, Undo and Redo files in full.

The Win32 Line Push palette formats the active metric radius to one decimal place (`71CCF0 → 743520`) and parses the displayed value back into the tool (`71D1A0 → 71CC60`). Opening the palette with 0.637 mm in the PFF leaves 0.6 mm on close. The Mac i386 panel uses the same display precision at `6CCE60`. On this drawing, a 0.637 mm preference misses at (1073, 1499) after the panel opens. A 0.7 mm radius at the same point moves the line. Holding the mouse button and pressing Escape before the drag still allows the fixed-far-end edit to finish on release.

A 256 × 256 drawing saved by Win32 Stylos supplies a four-mode reference. The initial endpoints were (1024, 2048) and (3072, 2048), with the control at (2048, 2048). Dragging from (1536, 2048) to (1536, 2240) gave the following stored Y coordinates. Starting with the same original-saved baseline, each rebuild output matches the corresponding complete DGA byte for byte. [Behavioral tests](../tests/stylos_line_push_contracts.cpp)

| Mode | First endpoint | Control | Last endpoint |
|---|---:|---:|---:|
| Fix both ends | 2048 | 2192 | 2048 |
| Fix one end | 2195 | 2192 | 2048 |
| Free both ends | 2195 | 2195 | 2048 |
| Translate entire line | 2240 | 2240 | 2240 |

### Drawing cursor and temporary Join

The real-size cursor shows the configured diameter while hovering and drawing. Hide Cursor on Draw suppresses the held outline. Pen shows its width, Eraser shows its selected round or square tip, and Line Push shows twice its grab radius. The drawing owner supplies the physical DPI. The cursor first rounds physical width to an integer number of document pixels and then rounds the scaled screen diameter. Eraser's view-scale sync keeps the first diameter at every zoom. Pressure changes the erased footprint while the cursor keeps its configured size.

Join, Smooth and Line Width display a circular cursor in brush range mode. Their rectangle, polygon and lasso ranges use their own gesture outlines. Win32 `57D640 → 57D0B0` and Mac `3730A0 → 373240` enable the size cursor for brush mode 4.

At 144 owner dpi, 0.8 mm rounds to five document pixels. At 150% zoom the unsynchronized diameter is eight screen pixels on Mac and seven on Win32. With sync it stays at five. Diameters up to five add four detached markers eight screen pixels from the center. A diameter of two uses a square frame for either tip. Win32 uses `536520 → 4717B0` for Eraser, `539BE0` for Pen and `56DB20` for Line Push. Mac Eraser uses `21BBC0 → 782CA0` for sizing and `592F50 → 782A00` for drawing. [Canvas cursor tests](../tests/layer_plane_ui_contracts.cpp)

On a drawing, Pen, Eraser, Line and an idle Curve can borrow Join by holding Alt before a press on Win32 or left Option on Mac. Releasing the key returns to the previously selected tool for subsequent gestures. A Join gesture already in progress finishes as Join even if the key is released before mouse-up. Eraser uses `536E10` on Win32 and `21B920 → 377FC0` on Mac. Line and Curve enter through `557190` and `559B20` on Win32, `2D77E0` and `2E02B0` on Mac. A Curve already awaiting its control point accepts the second press as its control. Shape and Polyline continue their own geometry gestures with the modifier held. [Temporary Join tests](../tests/joint_line_ui_contracts.cpp)

### Line and Curve endpoint angles

Line and Curve constrain the endpoint in client pixels when the 45-degree lock is enabled or Shift is held. Win32 uses `559E10` for movement and `5593F0` (Line) or `559830` (Curve) at release, calling `6B6460` with the view scale. The corresponding Mac i386 functions are `2E1070`, `2E0D30` and `2E06A0`, calling `1DA6D0`. Win32 polls either Shift key. Mac polls left Shift. The control click in the second stage of a Curve remains free.

From page point (1069, 1504) in `I0008.dga`, a (+32, +32) client drag at 100% stored a free endpoint at raw (17616, 24576) and a constrained endpoint at (17600, 24576). At 200% the corresponding endpoints were (17360, 24320) and (17344, 24320). The diagonal branch first truncates each component divided by view scale, then truncates again after multiplying by the scale. The Win32 rebuild reproduced 48 original edit, Undo and Redo files for 16 Line and Curve cases at these zooms.

Win32 `71D9A0` formats the metric width to two decimal places and the inlet and outlet lengths to one. Opening the panel with 0.637 mm width, 1.237 mm inlet and 2.876 mm outlet writes back 0.64, 1.2 and 2.9 mm, including when both taper checkboxes are off. In pixel mode all three stored millimetre values retain their input precision. With taper enabled, the fractional inputs and their rounded controls produced identical complete drawing files. Turning both tapers off changed 142 page pixels on the same line. The Qt option panel and canvas matched all nine edit, Undo and Redo files for these cases.

The shared Stylos LineTool parameter object loads and saves eleven fields, from `PenWidthMm` to `AngleLock` (Win32 `556A50/556B80`, Mac `2D59F0/2D5B50`). A foreign `PatternRect=1` in that PFF produced the same tapered Line edit and history files as the eleven-field control. The drawing palette uses the round tip and retains a PaintMan square-tip setting for use in PaintMan. [Canvas tests](../tests/layer_plane_ui_contracts.cpp) · [Preference tests](../tests/preferences_ui_contracts.cpp)

### Curve subdivision and junctions

Stylos normalizes a quadratic on release. Win32 `5B3600 → 5B2370` and Mac i386 `13CA50 → 13BA40` subdivide at a tangent turn of 30 degrees or more. For raw points (128, 480), control (154, 471), end (394, 194), the Win32 calculation retains the original span. The Mac calculation reaches 30 degrees and creates two spans at vertex (207, 404). Both the temporary CURV contour and the stored drawing take the platform branch. The `curve` and `polyline` commands accept `--stylos-platform win32|mac-i386` on a vector drawing.

At a shared subcurve endpoint the normalizer tests a different angle. It measures from the joint toward each adjacent control, substituting that side's far endpoint if its control coincides with the joint. It splits the model when the folded angle is strictly below `min(177, 150 + rawHalfWidth/16)` degrees. Win32 `5B3270` compares the wide heading difference. Mac `138F60` rounds the subtraction, negative-angle wrap and fold separately to binary32. [Stored curve and model tests](../tests/stylos_line_push_contracts.cpp)

At a junction between lines, the angle of each incident curve is a binary32 key. The most recently visited curve with an equal key supplies that direction. Win32 `5AFF30 → 5A4E90` and Mac `1F6C40 → 153300` can therefore retain different numbers of directions at an almost parallel join. Each side contributes its own endpoint width. Anchor offsets are floored before adding the integer joint position. The platform arithmetic in Win32 `5AE330` and Mac `1F6140` can also move an anchor by a raw unit at an ordinary right-angle join. [Crosspoint record tests](../tests/vector_edit_profile_contracts.cpp)

### Saved drawing previews

Canonical DGA save uses the current v5 compatibility and minimum-line-width preferences. The first selects the plain 1× or fractional 4× rendering path. The second raises a narrow raw half-width to 0.6 page pixels before stroke outline sampling. Both preferences default to off. A v5 file starts with its full-size preview (tag 8). Tag 1 uses block-local integer sampling of the page. Tag 2 averages tag 1. A clipped outline with no non-horizontal edges contributes no ink to the neighboring physical tile.

With minimum line width enabled and the matching v5 choice, the rebuild reproduced all original preview pixels of the 126-drawing production cut. This compares 252 thumbnails and 80 full-page 3900 × 2000 previews decoded from the original DGA files. On separate edited copies, all 126 completed a six-point magnetic pen gesture, v5 save/reopen and undo/redo. A separate read/save/reopen comparison covered 131 vector owners, all 2,724,436 indexed records across their six pools, and 1,540 child plane payloads. For the untouched drawings the record IDs and payload bytes, six pool high-water marks and child payloads all matched. Preview comparisons use decoded pixels independently of file compression.

With the matching v5 and minimum-width preferences, a normal main-window Open and Save reproduced the complete Win32 resave for every drawing in the cut. Compared to the supplied files, 74 remained identical, 40 changed only pool limits, seven changed only marked child planes and five changed both. Raster-plane payloads use zlib’s default compression level even when the user chooses a different level for the preview. [Canonical drawing saves and slot reuse](vector-canonical-save-contract.md#stylos-drawing-saves)

### macOS 2.6.0 input

Pen and Eraser use the active drawing owner’s DPI. Line and Curve use the page DPI for the width and both taper lengths (`5573B0` on Win32, `2D78F0` on Mac). Win32 takes the raw-DPI product times a stored reciprocal. Mac `222E00` (pen) and `21C1D0` (eraser) divide by 25.4 before storing the raw half-width in binary32. Pen inlet and outlet lengths use the same host-specific conversion. At rounding boundaries this can move a full-width knot by one raw unit. The eraser stores the base radius before applying view-scale synchronization.

The Win32 pressure-key scan at `5C3E00` compares the unspilled difference against binary32 `0.1`. The Mac scan at `83D70` rounds the subtraction to binary32 first. An already mapped pressure rising from `0.025f` to `0.125f` reaches the threshold on Mac. On a straight stroke the Mac stores the two interior width keys. Win32 retains the endpoints.

For a shallow turn at fitting accuracy 4 or below, Win32 `5C2B30` compares the normalized direction dot product at wide precision. Mac `89BE0` rounds both products and their sum to binary32 before comparing with 0.707. For native points (128, 128), (134, 183), (200, 236), Win32 stores the middle sample as the vertex shared by two spans. Mac stores it as the control of a single quadratic. The public pen path preserves that distinction through canonical DGA save and history replay.

Win32 `58EA40` normalizes direction by multiplying each component by a reciprocal. Mac `11DCD0` divides each component by the length before narrowing to binary32. The shared fitter also affects the eraser footprint. For a 2 px round Whole eraser with constant pressure, one eight-position test moves through the same averaged points on both hosts. The Windows profile erases the short line in pixel (7, 11) and retains the one in (10, 10). The Mac profile selects the other line. Each result survives saving and history replay. [Eraser stroke test](../tests/vector_eraser_stroke_contracts.cpp)

Cumulative distance also differs by platform. Mac `8DD00` rounds each segment length before adding it to the running binary32 total. Win32 `5C5CE0` adds the unrounded segment first. The Mac taper uses binary32 for the split fraction and coordinate displacement (`820D0`), the shared inlet/outlet peak (`821F0`) and the angle passed to sine (`7DC70`). On a horizontal line from raw x=160 to 207 with a one-pixel inlet, the first full-width point falls at x=175 on Mac and x=176 on Win32.

When a width key falls inside a fitted quadratic, both versions try the curve's longer coordinate axis first. If there is no root, they project onto sampled chords. Mac `7D940 → 11DA90 → 10F910` rounds the three Bézier weights to binary32, sums the weighted coordinates in start, control, end order, and rounds the local chord parameter product before adding the chord offset. Mac also rounds each subtraction, division and multiplication in pressure interpolation at a subcurve boundary. The ordinary Vert-Line copy preserves the stored parameter and width words.

Static inspection of the i386 build identifies press at `0x223E30`, move at `0x224110` and release at `0x2247E0`. The pressure mean at `0x7CBC0` rounds each addition and the division to binary32. With successive binary32 pressures 0.1, 0.2 and 0.4, the newest-first Mac mean has bits `0x3E6EEEF0`. The Win32 mean rounds the sum at higher precision and yields `0x3E6EEEEF`. For the magnetic toggle the Mac reads the left Shift key (Carbon key code `0x38`), while Windows reads the combined Shift state.

On macOS the drawing canvas uses the i386 pressure mean for pen and eraser input, including held previews. It polls left Shift during pen input. The Windows canvas uses the Win32 mean and the combined Shift state. Both `stylos-pen` and `stylos-erase` accept `--stylos-platform win32|mac-i386`; the CLI defaults to Win32. A CLI Shift sample represents the effective toggle for that event. The Mac eraser enters the same input code through press `0x21C870`, move `0x21CAA0` and release `0x21FCE0`. The physical session above exercises the Win32 executable. Matching Mac i386 tablet dispatch still requires a capture from that host.

The canvas reads the tablet pointer type at press. With Pen selected, the inverted tip uses the vector eraser, and the pen tip resumes drawing. Alt on Win32 or left Option on macOS selects Join for the gesture. Ordinary drag dispatch replaces a zero pressure after the application curve with 1/256. Press and release keep their own input rules.

The device dispatcher delivers the physical press to both Begin and Move. A recorded tool-callback stream can represent that event with a press followed by a move at the same client position and pressure. While a Mac tablet stroke is held, a Qt input-loop poll reuses the retained tablet packet. The release drain delivers it with its original mapped pressure. The number of polls depends on the host event loop.

### Active drawing DPI

The pointer mapper subtracts the active owner’s saved position, then multiplies by 16 and takes the floor. Pixel width uses eight raw units per pixel of half-width. Physical width uses the owner DPI. The temporary layer keeps the page DPI and stores its position as the active position multiplied by page DPI / owner DPI, truncated toward zero. A whole-line copy retains the temporary raw vertices and width. Automatic joining maps the page-DPI mask back with `16 × owner DPI / mask DPI`, offset by the difference between the temporary and active saved positions. Selection masks instead use the page DPI in the numerator.

At page 100 DPI, owner 200 DPI and owner position (27, −9), the temporary position is (13, −4). A press at (50.1875, 22.6875) gives raw (371, 507). A 5 px pen has half-width 40, and a 1.27 mm pen has half-width 80. The held pen transfers its page-DPI temporary mask at (13, −4). The owner-DPI 8-bit child masks and the settled 32/64-bit cache have no transfer pixels at mismatched display DPI in this native view. The saved curves still participate in editing and export. The mixed-DPI tests cover both DPI ratios, saved geometry, the temporary mask, Undo and Redo. [Input and display checks](../tests/stylos_pen_contracts.cpp) · [Settled cache](../tests/vector_line_cache_contracts.cpp)

### Rulers, guides and grid

At press the canvas captures visible snapping geometry and the viewport. An enabled line ruler takes precedence over Guide/Grid. A miss on both leaves the stroke free to acquire an LC magnet. A hit binds the gesture to that kind of constraint until release. Direct Draw bypasses all three. The vector drawing eraser captures the same constraints at press. Its Circle or Square tip follows the constraint while preparing the mask, then Point, Whole or Trim consumes the mask at release. Moving the pointer over a guide later in a free stroke does not bind it.

| Stage | Win32 / macOS i386 | Behavior |
|---|---|---|
| Press | `53D740` / `25BBE0` | Probe each visible ruler owner at the original client point. Pass the reduced search radius to the next owner. Rulers project through their own plane DPI. Guide/Grid probes truncate the drawable-client point, then use the integer viewport transform. |
| Move | `53E7E0 → 53DA40` / `261CA0 → 25E2F0` | Average before constraining. A guide miss keeps the current sample. A bound ruler walks the selected path, subdividing long endpoint chords at 256 raw units. Hit tests visit physical subcurves while the walk follows line-member selectors. The stored Ruler flag `0x100000` permits traversal across its seam. |
| Release | `53EDD0 → 53C730` / `262D70 → 25C850` | Replay four moves, compute the last mean and project the endpoint. A miss reuses the last accepted position. |

At 100% zoom a stroke at page y=8 binds to a horizontal guide at y=10 and stores vertex y=160. A competing ruler at y=12 produces y=192. Direct Draw stores y=128. At zoom `4228/4096`, Win32 and i386 Mac have Guide/Grid search radii of 15 and 16 pixels respectively. The tests cover both the integer boundary and a pen stroke sent through the drawing canvas. [Pen contracts](../tests/stylos_pen_contracts.cpp) · [Snap boundary](../tests/snap_contracts.cpp) · [Canvas input](../tests/layer_plane_ui_contracts.cpp)

The separate interactive [SmoothLine tool](vector-line-edit-contract.md#interactive-stylos-smoothline) consumes a completed range and can operate on several marked child planes in one gesture.

Stored-line display skips a subcurve whose endpoints have identical coordinates, even when distinct vertex records or a noncoincident control point are present. Subsequent subcurves retain their original endpoint-cap positions. The skipped records are preserved during save. Stylos erasing uses the same drawing planes and its own target-selection and history rules. [Stored-line projection](../src/io/cel/vector_geometry.cpp) · [Stylos eraser](vector-eraser-contract.md#stylos-drawing-planes)
