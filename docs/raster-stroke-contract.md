# Raster Stroke Contract: PNCL, BRSH, ABRS and ERAS

## 1. Summary

The four Canvas stroke tools Pencil (`PNCL`), Brush (`BRSH`), Airbrush (`ABRS`) and Eraser (`ERAS`) paint decoded raster planes through one captured, detached session per target plane. Each session renders into private scratch, the Canvas shows that scratch as a view-local preview, and a successful primary-button release publishes all changed targets as one Undo/Redo item. This contract covers raster targets only; the headless vector Brush and vector Eraser are described in the [Vector Brush Contract](vector-brush-contract.md) and the [Vector Eraser Contract](vector-eraser-contract.md).

The implementation follows PaintMan 6.6.0 static ASM and live IDA review of the same binary. It reproduces the native branches listed here, including branches that write nothing. It is not certified pixel-identical to an original runtime capture (see section 10).

## 2. Scope and ownership

| Owner | File | Responsibility |
|---|---|---|
| Canvas adapter | `src/ui/canvas/raster_stroke_session.cpp` | Target admission, tool configuration, picked colors, ERAS target set, selection and constraint capture, preview, stale checks, commit and cancel |
| Session | `include/retas/raster_stroke_session.hpp`, `src/tools/raster/raster_stroke_session.cpp` | Captured source, scratch and 8-bit coverage; direct walker; copyback |
| Sampled path | `src/tools/raster/raster_stroke_sampling.cpp` | Native raw-packet stream, temporary RV graph, per-material rendering |
| Constraints | `include/retas/raster_stroke_constraints.hpp`, `src/tools/raster/raster_stroke_constraints.cpp` | Captured Ruler, Guide and Grid geometry; constrained packet generation |
| Pixel adapters | `include/retas/raster_stroke_pixels.hpp`, `src/tools/raster/raster_stroke_pixels.cpp`, `src/tools/raster/raster_stroke_pixels_internal.hpp` | Per-depth getters and setters, terminals, reference mask, transfers |
| Tool packets | `src/tools/raster/pencil_stroke.cpp`, `src/tools/raster/eraser_stroke.cpp`, `src/tools/raster/raster_stroke.cpp` | Fixed Pencil packet and picked color; Eraser packet; Brush/Airbrush provider lowering |
| Options | `src/ui/options/raster_stroke_options.cpp`, `src/ui/options/eraser_options.cpp` | Provider memory and the mapped native PFF application adapter |

The session owns its copies. `RasterStrokeSession` holds the source raster, the scratch raster, an independent 8-bit coverage surface, a frozen `RasterSelection` (`RasterSelection::frozen()`, `src/document/selection/selection.cpp:8`) and an optional owning `RasterStrokeConstraints`. Changing the document during a gesture cannot retarget a session; the Canvas adapter detects the change and ends the gesture instead.

## 3. Target admission

`stroke_target()` (`src/ui/canvas/raster_stroke_session.cpp:22`) admits the current plane of the current layer when all of the following hold:

- The layer and plane are decoded (not opaque) and the plane has a raster.
- The raster is a canonical offscreen (`raster_stroke_surface_supported`, `src/tools/raster/raster_stroke_pixels.cpp:12`): 32 or 64 bits in the editable color order, 1/2/8/16 bits in color order 0, or 24 bits in color order 4.
- The layer and the plane are visible (`common.flags[1]`) and not busy (`common.flags[0]==0`), and the layer family does not carry `0x40000000` (`raster_stroke_target_eligible`, `src/tools/raster/raster_stroke.cpp:15`).
- The plane family is a raster family (`0x1xxxxxxx`).
- Raster DPI equals plane metadata DPI; layer DPI and document DPI are finite and positive. Document, layer and plane DPI may differ (section 6.4).
- Layer origin plus raster size fits in `int`.

Plane opacity mode 4 selects the AlphaOnly route and mode 5 the white-key route. Other opacity values follow the native normal fallback.

ERAS selects its targets in `begin_raster_stroke` (`src/ui/canvas/raster_stroke_session.cpp:150`):

- When the current plane has opacity mode 4, ERAS erases the current plane alone.
- Otherwise ERAS erases every plane of the current layer that is selected (`flags[2]`), visible and not busy (`flags[0]!=1`). The current plane does not need to be selected; an unselected current plane with one selected sibling erases that sibling only.
- With no target, the gesture ends without any change.

The ERAS route depends on the target count and on the constraint flags (section 5.3):

| Targets | Constraint flags | Route |
|---|---|---|
| One | None | Direct (operation mode 2); geometry resets on every input pair |
| One | Any | Deferred material mask (Circle mode 0, Square mode 1) with the ordinary clearing token, also on an AlphaOnly plane |
| More than one | Any | Deferred native TempPen mask (mode 1) with the ordinary clearing token, also on mode-4 siblings |

The flagged single-target branch follows `53B6C0` -> `53C490` -> `53B0F0` -> `5E8860` in the static ASM.

## 4. Parameters and colors

### 4.1 Pencil

`configure_pencil_stroke` (`src/tools/raster/pencil_stroke.cpp:8`) builds the fixed native packet of `sub_53D580`. Pencil has no provider, width setting, pressure input or persisted schema:

```cpp
runtime.radius16 = 8.0f;           // 0.5 pixel half square, a 1-pixel stamp
runtime.pattern = RasterStrokePattern::Square;
runtime.hardness = 100; runtime.interval = 25;
runtime.operation_mode = runtime.target_flags ? 1 : 2;
runtime.pencil_line_target = target.plane_family == 0x11110001u; // mode 0
```

Pencil separates the preview seed from the final color (`resolve_pencil_raster_color`, `include/retas/pencil_stroke.hpp:26`):

| Input | Seed (preview) | Final writeback |
|---|---|---|
| Picked pixel equals the selected color | WHITE/alpha8 = 1 marker | WHITE/A0 (transmit) |
| 1-bit plane, exact WHITE selected | WHITE/alpha8 = 1 marker | WHITE/A0 (transmit) |
| Plane fixed color set (`flags[4]`), result not transmit | Fixed color | Selected color, unchanged |
| AlphaOnly plane, gray differs from picked alpha | Gray from `(4897*r+9611*g+1876*b)>>14`, full alpha | Same gray, full alpha |
| AlphaOnly plane, gray equals picked alpha | Black, full alpha | Black, full alpha; the AlphaCopy terminal then writes alpha 0 |
| Shift held (raw `0x10`) | Same-color test skipped | Same-color test skipped |

The transmit result takes precedence over the plane fixed color. The same-color rule does not apply to the `0x11110001` family. The initial lookup reads the plane at `trunc(local * plane_dpi / layer_dpi)`. Equality compares alpha bytes on 1/2/8-bit planes, gray against the picked alpha on AlphaOnly planes, and the four packed high bytes otherwise. A start outside the raster or on a sparse block reads BLACK/A0, as the guarded native read does, so the stroke may begin outside the raster and enter it.

Family `0x11110001` uses the mainline mode-0 Circle 1x mask route (`transfer_pencil_line`, `src/tools/raster/raster_stroke_pixels.cpp:302`). Its 8-bit output is `255 - red8`, not the selected alpha; its 1/2-bit output uses the original alpha WORD; coverage must be strictly greater than 127.

### 4.2 Brush and Airbrush

Sampling, provider MaskMode and the provider fields below belong to Brush and Airbrush only; Pencil uses its fixed packet (section 4.1) and Eraser its own profile (section 4.4).

`configure_raster_stroke` (`src/tools/raster/raster_stroke.cpp:22`) lowers the shared provider memory `RasterStrokeSettings` (`include/retas/raster_stroke.hpp:11`) into `RasterStrokeRuntime`:

| Setting | Effect |
|---|---|
| Width mm/px, Pattern 0/1 | Square or Circle radius; Pattern 0 forces hardness 100 |
| PressureOn, PressureOnOpacity | Size and opacity pressure; release uses a literal 0 with either gate, otherwise 1 |
| SamplingOn, SamplingLevel | Selects the sampled path (operation mode 1); the session accepts levels 1..20 |
| MaskMode | Enables the reference-color mask (section 4.3) |
| Hardness, Interval | Gaussian weight. Positive spacing uses `interval * 0.01`. Nonpositive intervals use zero in `0x5379A0`. |
| Fade, stationary repeat | Fade step (disabled under constraints); repeat at a fixed position after more than 100 ms |
| `writeback_mode_raw` (provider `+0x34`) | Internal runtime and renderer configuration, not a dialog field |
| `auxiliary_54_raw` (provider `+0x54`) | Internal raw1/16 subpixel coordinates and Circle antialiasing, not a dialog field |

`writeback_mode_raw` selects the renderer terminal: 0 is Base (AlphaCopy on an AlphaOnly plane), 1 is Blend (AlphaBlend), 2 is WeightCopy (AlphaWeightCopy). The final copyback onto the original source maps it separately (`src/tools/raster/raster_stroke_session.cpp:65`): 0 and 1 keep the Base/Blend terminal or its Alpha variant, while 2 and every other nonzero value copy back with Base.

The option dialog (`src/ui/options/raster_stroke_options.cpp:41`) exposes width 1..200 px or 0.1..20 mm, sampling level 1..20, hardness 0..100, interval 1..1000 and fade step 0..100, plus pattern, pressure, MaskMode and repeat switches. Programmatic callers of `RasterStrokeSettings` are bounded only by the configure and session checks, which are wider than the dialog. Brush keeps writeback 0 and auxiliary 0; Airbrush defaults to interval 25, writeback 1 and auxiliary 1 (subpixel AA). Brush persists seven fields (`PenWidthMm`, `PenWidthPx`, `SamplingOn`, `SamplingLevel`, `Pattern`, `PressureOn`, `MaskMode`); Airbrush persists nine (`PenWidthMm`, `PenWidthPx`, `PressureOn`, `Hardness`, `Interval`, `FadeOn`, `FadeStep`, `PressureOnOpacity`, `AirbrushOn`). Airbrush sampling is session memory because the native save schema does not contain it.

Brush and Airbrush picked colors (`src/ui/canvas/raster_stroke_session.cpp:130`):

- On an AlphaOnly plane the final color is WHITE RGB with the luminance gray in alpha, unlike Pencil. Copyback with `writeback_mode_raw` 0 then raises any nonzero alpha WORD to 65535, so the Brush default stores full alpha while the Airbrush default (mode 1) keeps the gray.
- On a 1-bit plane, exact WHITE is WHITE/A0; near white draws ink.

### 4.3 Reference-color MaskMode

`RasterStrokeReferenceMask::allows` (`src/tools/raster/raster_stroke_pixels.cpp:29`) is a provider predicate, distinct from the region selection. The session captures the reference color at begin from the source at `trunc(point * copy_scale)`. A pixel is writable when it equals the reference:

- Normal mode compares RGBA high bytes and also equates two alpha-0 pixels.
- White-key mode (opacity mode 5) also equates any two pixels whose RGB is WHITE, ignoring their alpha.
- AlphaOnly mode compares alpha only.

Reference coordinates use truncation for X and the recovered RT integer rounding for Y. A missing source block reads BLACK/A0, so white-key mode does not equate a missing block with opaque white.

### 4.4 Eraser

`configure_eraser_stroke` (`src/tools/raster/eraser_stroke.cpp:16`) stores the raw16 radius, half the configured width, as `float` from millimeters (`owner_dpi * 16 * mm / 50.8`) or pixels (`px * 8`), applies SyncViewScale (`* 4096 / view_scale`) and Alt (`* 0.25`). ERAS is hard integer geometry: hardness 100, no AA, no fade, no repeat, no opacity pressure. Unflagged ERAS input is prequantized to `trunc(floor(local*16)/16)`. Section 3 gives the direct and deferred routes.

## 5. Execution model

```text
 press ── begin ──> Active ──move/repeat──> Active ──release──> Finished
            │          │                                   │
            │          ├─ stale target/selection/view ─────┼──> gesture ends, document untouched
            │          └─ cancel ──────────────────────────┤
            │                                              ├─ no net change ──> no history
            └─ no ERAS target ──> no session               └─ changed ──> one history item
```

### 5.1 Direct path (operation mode 2)

Direct mode applies to unsampled, unflagged Brush/Airbrush, unflagged Pencil outside the `0x11110001` family, and unflagged single-target ERAS. `RasterStrokeSession::advance` (`src/tools/raster/raster_stroke_session.cpp:93`) walks a major-axis Bresenham line between input points, interpolates strength in binary32 and emits a dab when the Euclidean distance since the last dab reaches the spacing. Integer profiles convert points with `legacy_rt_double_to_int`. Subpixel profiles walk the raw16 lattice and divide by 16 only at dab emission; distance, pressure and spacing use the same lattice, with a one-pixel minimum spacing. `RasterStrokeProgress` distance fields are therefore raw16 units for subpixel profiles and pixels otherwise (`include/retas/raster_stroke_session.hpp:20`).

Color dabs render black at full coverage into the 8-bit coverage surface. Gaussian hardness modifies the separate 8-bit weight even when the final terminal ignores that weight. After each event, `composite` (`src/tools/raster/raster_stroke_session.cpp:65`) copies the coverage rectangle onto a copy of the original source with the final color and the copyback terminal from section 4.2. With `writeback_mode_raw` 0 a nonzero alpha WORD is raised to 65535; other values keep the selected alpha; 64-bit targets keep the RGB WORDs.

### 5.2 Sampled and material path (operation mode 1 or 0)

Brush/Airbrush Sampling, constraint flags on any of the four tools, multi-target ERAS and the Pencil `0x11110001` family use `advance_sampled` (`src/tools/raster/raster_stroke_sampling.cpp:39`). It rebuilds the native raw-packet stream from every captured input, materializes the native temporary RV graph and rasterizes its spans:

- Brush sampling keeps the newest five samples, the pending release samples, pressure and value keys, per-material spacing and the view-dependent perpendicular tolerance (`64 + 8 * level^2`, scaled by `4096/zoom` below zoom 1).
- Each Line of the temporary graph is one material with its own distance and fade state; the renderer accumulates coverage and composites once per material.
- A move preview appends a provisional tail; release rebuilds the stream, so the provisional tail never enters history.
- ERAS and Pencil line targets render the native 1x Circle or Square mask and transfer it through the area-mask writer.

### 5.3 Constraints

`target_flags` bit 0 is Ruler snap and bit 1 is Guide or Grid snap; both come from the per-view snap menu (`EDIT_SNAP_RULER`, `EDIT_SNAP_GUIDE`, `EDIT_SNAP_GRID`, `src/ui/main_window.cpp:2073`). A flagged stroke always takes the material path; ERAS Circle uses mode 0 and Square mode 1. The session rejects flags without captured constraints or with direct mode (`src/tools/raster/raster_stroke_session.cpp:43`).

`capture_raster_stroke_constraints` (`src/tools/raster/raster_stroke_constraints.cpp:67`) copies visible decoded Ruler owners and planes in native order into owner-local raw1/16 coordinates, excluding circle-only records as the native drawing query does, and keeps only the geometry the constraint uses. Guide and Grid values and their per-view visibility are copied at the same time.

`raster_constraint_detail::packets` (`src/tools/raster/raster_stroke_constraints.cpp:97`) runs once per sampled rebuild:

1. Begin tests Ruler paths within `trunc(512/zoom)` raw units; a hit locks Ruler mode. Otherwise a Guide or Grid hit locks overlay mode. A miss leaves the gesture unconstrained.
2. Each move is first averaged over the newest five points and strengths when smoothing is on (Brush/Airbrush Sampling or Eraser), and only then constrained.
3. In Ruler mode the averaged point projects to the nearest point of the locked path, and the stream walks the path with the native 256-raw-unit chord subdivision across spans. Closed paths traverse the seam in either direction. Pressure interpolates across generated points.
4. In overlay mode each averaged point snaps independently (truncation at begin, floor afterwards).
5. Pending packets and four release moves complete the stream before rasterization.

`Canvas::begin_snap` (`src/ui/canvas/snap_session.cpp:32`) leaves raster tool points raw, so they are not snapped twice. No new shortcut is assigned to `EDIT_SNAP_RULER`.

## 6. Pixel writers

### 6.1 Depth adapters

| Depth | Read (`raster_stroke_surface_pixel`) | Write (`surface_store`) |
|---|---|---|
| 1 | Bit set = opaque black, clear = A0 | Set when alpha byte > 127 |
| 2 | Code 3 opaque black, code 2 opaque white, codes 0/1 A0 | Black code 3 when alpha byte >= 127, else code 0 |
| 8 | Alpha coverage | Alpha byte |
| 16 | Gray byte with alpha byte | Opaque weighted gray `(r + 4g + 2b) / 7` |
| 24 | RGB, opaque | RGB of the source; new tiles start white |
| 32 / 64 | RGBA | Terminal arithmetic (`raster_stroke_mix_pixel`, `src/tools/raster/raster_stroke_pixels.cpp:138`) |

Guarded source reads at sparse or out-of-range positions return BLACK/A0, while destination comparisons keep the allocated-background convention. Clearing a 2-bit code 1 pixel to code 0 is a storage change even though both decode to alpha 0.

### 6.2 Eraser writers

| Route | 1/2/8 | 16 | 24 | 32/64 |
|---|---|---|---|---|
| Normal direct (one unflagged target) | Clear | No write (native) | No write (native) | Transparent WHITE |
| AlphaOnly direct (one unflagged target) | Fill coverage | Opaque black | Opaque black | Clear alpha, keep RGB |
| Deferred (multiple targets, or one flagged target including AlphaOnly) | Clear | Zero bytes | White | Transparent WHITE |

These are observed native branches (`transfer_eraser_coverage`, `src/tools/raster/raster_stroke_pixels.cpp:298`), not missing RGBA blending.

### 6.3 Selection

The adapter projects the document selection onto a selection surface at document DPI and coverage size (`src/ui/canvas/raster_stroke_session.cpp:169`) and passes a frozen copy to each session. The session tests the selection in coverage or area-mask coordinates: when a dab writes coverage, when the Pencil line mask is built, and when the Eraser area mask is read. The transfer rules of section 6.4 then write the result back; on a mixed-DPI target the selection is not tested again per destination pixel. The reference mask is a separate predicate.

### 6.4 Mixed DPI

The coverage surface uses the document DPI and `max(document size, layer size)`. `copy_scale` is plane DPI divided by layer DPI.

- Color copyback truncates the scaled coverage rectangle edges and reads coverage and destination at identical coordinates, as native `CommonCopy3` does. It does not stretch coverage. A scaled rectangle that misses nonzero coverage is a native no-op.
- The ERAS area mask expands by `trunc(target_dpi / coverage_dpi)` when the target DPI is not lower; a lower-DPI target receives no transfer.
- Scale must be finite and positive. Each transformed copy edge and the resulting extent must fit signed 32-bit coordinates.
- The Canvas redraws the whole view cache for mixed-DPI previews and commits.

## 7. Preview, history and no-op

- Preview renders a candidate copy of the document with each target's scratch in place and publishes it to this view only. Shared observers are notified only after commit, so an uncommitted preview is never treated as saved content.
- Every move, preview and release first calls `raster_stroke_target_matches` (`src/ui/canvas/raster_stroke_session.cpp:74`). It compares document state generation, selection generation, selection mask `mutation_generation()` (an in-place change and restore is still stale), target snapshot, document DPI, viewport transform and size, layer and plane family and common fields, and each target's live raster identity. A mismatch ends the gesture without touching the document.
- Only a primary (left) button release finishes the stroke (`Canvas::mouseReleaseEvent`, `src/ui/canvas/canvas.cpp:1775`). A secondary release appends no tail and publishes nothing. A middle release ends panning only. A primary release while the middle button is still held is processed before the panning branch (`src/ui/canvas/canvas.cpp:1562`); if the pan actually moved the view, the viewport guard cancels the stroke instead.
- Release with no net change against the captured source (`source_.same_pixels(scratch_)`) cancels and records no history. A stroke that returns to the original pixels is a no-op.
- A changed release stages all changed targets into one copy, publishes one history item labeled 铅笔, 画笔, 喷枪 or 橡皮 with `HistorySelection::PreserveCurrent`, then notifies observers.
- Cancel restores the captured view preview when the view is unchanged, otherwise it refreshes the damaged region from the live document.

`Raster::same_pixels` (`src/canvas/raster/raster.cpp:75`) merges allocated tile keys, skips shared or equal backing and compares logical pixels only in differing tiles, so the no-op test on a sparse distant edit does not scan the empty canvas.

## 8. Saving and compatibility

- Painted planes save through the ordinary CEL/DGA path, which runs native storage Optimize on normal rasters ([Native Storage Optimize Contract](native-storage-contract.md)). There is no CEL, DGA or PFF schema or version change.
- Mapped provider fields persist through the [native application adapter](application-preferences-contract.md); unconfigured embedding callers retain QSettings. Shared global pressure curves are consumed per tablet event; mouse uses literal full pressure.
- C++ consumers must rebuild. Changed public interfaces: `RasterStrokeRuntime` (surface, view-scale, copy-scale, mask and Pencil-line members), the `RasterStrokeSession` constructor (optional final writeback color and optional `RasterStrokeConstraints`), `RasterStrokeProgress` units, `raster_stroke_pixels` (reference mask argument), new `raster_stroke_surface_supported`, `raster_stroke_surface_pixel` and `RasterStrokeReferenceMask`, new `PencilStrokeColor` and `resolve_pencil_raster_color`, new `RasterSelection::frozen()`, `SnapSettings::rulers`, and the new header `include/retas/raster_stroke_constraints.hpp`.

## 9. Validation

Behavior suites: `tests/raster_stroke_session_contracts.cpp`, `tests/raster_stroke_pixels_contracts.cpp`, `tests/raster_stroke_contracts.cpp`, `tests/raster_stroke_constraints_contracts.cpp`, `tests/pencil_stroke_contracts.cpp`, `tests/eraser_stroke_contracts.cpp`, `tests/eraser_pixels_contracts.cpp`, `tests/raster_stroke_ui_contracts.cpp`, `tests/raster_stroke_provider_ui_contracts.cpp`, `tests/raster_stroke_options_contracts.cpp`, `tests/eraser_ui_contracts.cpp`, `tests/eraser_options_contracts.cpp`, `tests/snap_ui_contracts.cpp`, `tests/selection_ui_contracts.cpp`, `tests/canvas_contracts.cpp`, `tests/native_storage_contracts.cpp` and the sparse-equality cases in `tests/contracts.cpp`. They cover:

- All seven canonical depths through actual Canvas routing for all four tools, with CEL save and reopen and one Undo/Redo (`tests/raster_stroke_ui_contracts.cpp:190`), and the ERAS direct 16/24 no-op.
- Pencil seed and final colors, AlphaOnly differences between Pencil and Brush/Airbrush, and 1-bit exact white.
- Reference mask holes and sparse blocks, sampled cancellation and replay, repeat clock retention, mixed-DPI transfer and no-transfer (`tests/raster_stroke_session_contracts.cpp:159`), extreme-DPI rejection and selection ABA.
- Constraints for the four tools with flags 1/2/3, Ruler precedence, closed seams, pressure interpolation, Guide and Ruler pixels through Canvas (`tests/snap_ui_contracts.cpp:72`, `:91`), half-pixel AA shifts and a default 4K Airbrush event.
- Button release (`tests/raster_stroke_ui_contracts.cpp:39`): all four tools on 32/64-bit targets with a secondary release, a held middle button without movement, and a held middle button after movement.

Coverage boundaries: mixed DPI is verified through the bounded core session behavior (transfer, no-transfer and rejection); all-depth routing and ordinary CEL save and reopen are verified through the UI. General positive mixed-DPI UI strokes and multi-plane ERAS CEL reopen combinations are not tested, so these tests do not accept every parameter and target combination.

Reproduce the focused behavior checks:

```sh
ctest --test-dir build/macos-validation --output-on-failure -j 4 -R '^paintman_(contracts|(native_storage|pencil_stroke|raster_stroke|raster_stroke_pixels|raster_stroke_session|raster_stroke_constraints|eraser_stroke|eraser_pixels|raster_stroke_ui|raster_stroke_provider_ui|raster_stroke_options|eraser_ui|eraser_options|snap_ui|selection_ui|canvas|vector_brush_stroke|vector_eraser_stroke|selection_trace_stroke|document_history|snap|vector_ruler_render|menu_edit_ui|png_export)_contracts)$'
```

Two independent read-only reviews (core and UI) closed with no blocker or required finding.

Native evidence: PaintMan 6.6.0 static ASM and live IDA, including `53CE60`, `53D580`, `53D690`, `53D0D0`, `53DAB0`, `53B6C0`, `546A00` (cross-checked against its disassembly), `5379A0`/`536DD0`/`536F50` and `5417F0`/`541AF0`/`542890`/`542E80`/`5A31A0`/`5A3700`/`5A2D80`. `546A00` confirms that the original copyback shares source and destination coordinates. The flagged single-target ERAS route follows `53B6C0` -> `53C490` -> `53B0F0` -> `5E8860`. AlphaOnly erasing with constraints takes the deferred transfer, and sampled stationary repeat does not imply direct-mode material accumulation; both are native branches.

## 10. Limitations and non-goals

- Opaque or undecoded payloads, noncanonical color orders and non-raster plane families are rejected before a session starts. Vector targets use the separate headless vector Brush and Eraser.
- Validate the source dimensions, raw coordinates, projected tile grid, event counts and cumulative work against their actual representations. A failed check rejects the operation before publishing the edited raster. See [resource accounting](resource-accounting-contract.md).
- Verified on macOS with synthetic Qt input only. Windows and FreeBSD builds, physical tablets and drivers, UI appearance, manual interaction, original-runtime pixel goldens and x87 bit-exact arithmetic are not verified.
- This contract does not claim complete PaintMan compatibility. The native no-write branches in sections 6.2 and 6.4 are intended behavior, not defects.
