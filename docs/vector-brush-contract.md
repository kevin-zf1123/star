# Vector Brush Contract

This document defines the vector branch of the BRSH tool on Paint targets: one completed release from client samples to a new Paint Face (`apply_vector_brush_stroke`, `execute_vector_brush_stroke`) and the `vector-brush-stroke` command. The raster Brush keeps its own mode-2 `RasterStrokeSession` pipeline; the vector branch does not use it.

## 1. Scope and ownership

A vector Brush release paints by building geometry. The release replays the client samples into an independent Temp owner, renders a true 4x pattern mask from that Temp Line, traces the mask into a private Work Paint graph, and copies the Work Regions into the target Paint plane with the requested Color64. Pixels are never written; the Document renderer derives them from the new Faces.

| Item | Supported profile |
|---|---|
| Owner | Paint `0x21200000` or Select `0x20800000`, visible, not busy (`flags[0] == 0`), no opaque payload |
| Active plane | Paint `0x22100001` or `0x22100002`, visible, not busy, no raster or opaque payload, native 16x tuple (zero width, height, and depth; resolution `binary64(DPI * 16)`) |
| Carrier | Positive owner dimensions that also fit the 4× mask in raw coordinates. Depth 32 or 64. Owner and document DPI must each be finite and positive. |
| Metadata | Owner opacity 0..100 with modes 1..5; Paint children with zero positions, opacity 0..100 and modes 1..5 on either Paint alias, as checked by the [Vector Tool Output Contract](vector-tool-output-contract.md#7-output-admission) |
| Brush settings | `tool_kind` Brush, hardness 100, any signed 32-bit interval (nonpositive means zero spacing), Circle only for `pattern_raw == 1`; every other signed 32-bit raw value selects Square, size pressure (`pressure_on`) OFF or ON, Sampling (`sampling_on`) OFF or ON with `sampling_level` 1 to 20; opacity pressure, fade, stationary repeat OFF; MaskMode (`mask_mode_raw`) 0 or 1; auxiliary and writeback fields 0 |
| Runtime | The existing `BrushToolSettings` runtime resolves operation mode 1 with a raw 16x radius in $(0, 65536]$ from pixel or physical width |

Typed compatible siblings of the target plane are retained through the shared Paint target admission. Unrelated layers stay untouched. Owner profiles that require the native image terminal validate the complete document stack before publication.

```text
client samples (Down, Move..., Release)
        |
        v
BRSH input adapter (size pressure OFF/ON, Sampling newest-5 average, pending 1 or 2,
                   release nudge) -> accepted packets
        |
        v
Temp owner 0x20000200 (own replay, owner origin kept, fixed or pressure width) -> raw release dirty
        |
        v
4x pattern mask: hard Square/Circle dabs, configured interval
        |
        +-- selection state 2/3/4: clean mask with the actual 1x backing
        +-- selection state 0/1: no cleanup
        v
trace (PolylineOutline 8/50) --- no Line produced --> accepted, performed false, no edit
        |
        v
Work Paint graph: normalize, classify selected side, merge exterior, drop temp LCs, color Faces
        |
        v
source copy into the target Paint plane: query, intersect, repair, commit, merge exteriors
        |
        v
encoded output -> actual Document consumer admission
        |
        +-- positive raw context ------------> one PreserveCurrent history item
        +-- empty context, storage changed --> publish without history
        +-- otherwise -----------------------> nothing published
```

## 2. Public types and entry points

```cpp
struct VectorBrushStrokeSample { ContinuousViewPoint client; double pressure{1}; };
struct VectorBrushStrokeView {
    NativePointMap mapper;           // client -> document mapping, zoom_units > 0
    ViewPoint drawable_origin;
    bool physical_width{};           // use BrushToolSettings::width_mm instead of width_px
};
struct VectorBrushStrokeResult {
    bool handled{}, accepted{}, performed{}, storage_changed{}, history_recorded{}, cancelled{}, stale{};
    Rect dirty{}, document_damage{};                           // owner-local and document pixels
    VectorBounds source_dirty{}, context_dirty{}, history_dirty{}; // raw 16x units
    std::string error;
};
VectorBrushStrokeResult apply_vector_brush_stroke(DocumentData&, const BrushToolSettings&,
    std::uint64_t color, std::span<const VectorBrushStrokeSample>,
    const VectorBrushStrokeView& = {}, const RegionSelection& = {}, std::stop_token = {});
VectorBrushStrokeResult execute_vector_brush_stroke(Document&, const BrushToolSettings&,
    std::uint64_t color, std::span<const VectorBrushStrokeSample>,
    const VectorBrushStrokeView& = {}, std::stop_token = {});
```

The first sample begins the gesture, intermediate samples move, and the last sample releases it; one sample is a click. `color` is a Color64 `AAAABBBBGGGGRRRR` value that mode-1 targets store exactly, a requested alpha of 0 included. On a mode-4 child, the producer stores white RGB and alpha `Y = (4897*R + 9611*G + 1876*B) >> 14`, independently of the input alpha. Owner mode 4 alone does not change the input. Child modes 1, 2, 3 and 5 retain the requested Color64. The ordinary `62FC10 → 646E20` cache walk draws stored Face materials without reading the Paint child density or mode, so those fields do not attenuate, invert, white-key or force opacity on saved pixels. MaskMode captures the original first solid Face Color64 before this input conversion; its matching color stays unprojected.

`apply_vector_brush_stroke` edits a private copy of `DocumentData` and swaps it in when storage changed; it records no history. `execute_vector_brush_stroke` uses the Document's own selection and publishes through the Document (section 6). The header is additive (`include/retas/vector_brush_stroke.hpp`); no existing public type, CEL field, or PFF field changes.

Result channels:

| Field | Meaning |
|---|---|
| `accepted` | The release was admitted, including an admitted no-op such as a selection miss or an empty trace |
| `performed` | The trace produced at least one Line (the native `543560` gate), independently of how many Faces the target receives |
| `storage_changed` | The encoded owner, child wire, or runtime $H$ differs from the source |
| `history_recorded` | `execute_vector_brush_stroke` appended one history item |
| `source_dirty` | The Temp release dirty rectangle |
| `context_dirty` | The original converter context: the first exterior Region's hole bounds in the Work graph, united with repair and exterior-merge damage |
| `history_dirty` | `context_dirty` inflated by 16 raw units on each side, set only when the context has positive area (native `450C30`) |
| `dirty`, `document_damage` | A modern conservative union of the source redraw and the history damage (section 6) |

## 3. Input and Temp replay

The BRSH adapter has its own packet rules. With Sampling OFF it does not average; with Sampling ON it averages the newest five points (step 3) but keeps its own pending, duplicate, and release rules rather than the Eraser's.

1. **Mapping.** Each client point maps through `NativePointMap` relative to the drawable origin, the owner origin is subtracted, and the result is floored to raw 16x units. Raw coordinates must stay within $\pm 134{,}217{,}727$.
2. **Packets.** Every client pressure is validated (finite, 0 to 1). Each packet carries a strength: with size pressure OFF the Down and Move strength is 1, and with size pressure ON it is the Float32 client pressure. The first Move only records the previous point; at that point a strength of at least 1 is multiplied by 1/256 in both profiles (native `542890`) and becomes the held strength. A later Move emits a packet when its raw point differs from the previous one, and the first emitted packet carries the pending event 1. A repeated raw point is dropped without changing the held strength, except a repeat of the Down point, which updates the held strength without emitting geometry (native `540A00` exempts the original Down from the duplicate test).

   The release point is fed as four Moves with strength 0 when size pressure is ON and 1 when it is OFF; the release sample's own pressure is not read. When the release maps to the Down point, the adapter nudges the client x by 0.2, remaps, and uses the held strength instead; if the raw point still equals Down, the final raw x moves by 2. If no packet was emitted at all, a pending Down packet follows, and a terminal event 2 is always emitted, both with the release strength. With size pressure OFF a same-Down click can therefore carry 1/256, which the fixed-width Temp ignores.

   For example, at 144 DPI with a 4-pixel width, Down `(0, 8, 0.9)`, Move `(4, 8, 0.25)`, Move `(8, 8, 1)`, Release `(16, 8, 0.8)` with size pressure ON yields the accepted raw packets `(128, 128)` strength 1 event 1, `(256, 128)` strength 0 event 0, and `(256, 128)` strength 0 event 2.
3. **Sampling.** With Sampling ON, every raw point and its strength first pass through a running average (native `5CA370` ring, `5423E0` window) before the duplicate test of step 2. The ring has 16 slots and keeps at most 15 entries; the average always uses the newest 5 entries, or all entries while fewer exist. The Down point enters the ring with its strength, but its own average is not used. SamplingLevel does not change the window.

   $$
   \bar{x} = \operatorname{trunc}\!\left(\frac{\sum_{i=0}^{w-1} x_{n-i}}{w}\right),\qquad
   \bar{s} = \mathrm{f32}\!\left(\frac{\sum_{i=0}^{w-1} s_{n-i}}{w}\right),\qquad w = \min(n, 5).
   $$

   ```cpp
   // Coordinates are raw 16x integers; signed division truncates toward zero
   // (native IDIV), so the average of -1 and -2 is -1. Pressures accumulate in
   // binary64 from newest to oldest and are stored as Float32.
   std::int64_t x{}, y{}; double sum{};
   for (std::size_t i = 0; i < w; ++i) { x += ring[newest - i].x; y += ring[newest - i].y; sum += ring[newest - i].s; }
   const Point average{int(x / std::int64_t(w)), int(y / std::int64_t(w))};
   const float strength = float(sum / double(w));
   ```

   With Sampling ON the adapter holds back one more packet: the pending counter starts at 2 instead of 1, so after the first Move the next averaged point that differs from the previous one is consumed without a packet, and the following one becomes the first packet with event 1. The same-Down nudge still tests the raw release point before the release Moves. The four release Moves are averaged like any Move, and a fifth average of the release point gives the terminal point and strength; the final raw x + 2 fallback tests that averaged point. A short gesture can therefore end with only the pending Down packet and the terminal packet.

   The Temp sampler then uses accuracy $a$ and maximum perpendicular $m$:

   $$
   a = \begin{cases} \mathrm{f32}(L^2) & \text{Sampling ON, level } L \in [1, 20] \\ 0 & \text{Sampling OFF} \end{cases},\qquad
   m = \mathrm{f32}(64 + 8a),
   $$

   and below zoom 4096 the maximum perpendicular becomes $\mathrm{f32}(m \cdot 4096 / \text{zoom\_units})$. Level 4 thus gives accuracy 16 and a maximum perpendicular of 192 at identity zoom; level 20 gives 400 and 3264. Larger levels drop more intermediate points: the turning gesture of the test suite keeps 7, 2, and 1 Temp spans at levels 1, 4, and 20 at zoom 4096. The accepted-packet duplicate test of the native selected-window sampler is kept. With Sampling OFF, a saved SamplingLevel outside 1 to 20 is ignored.
4. **Temp owner.** The release replays the packets into an independent Temp owner `0x20000200` that keeps the target owner's origin and native zero child metadata (`5CA790`, `5CCD20`, `5CA950`). Its raw release dirty becomes `source_dirty`. With size pressure ON the Temp Line has variable width: the shared width materializer of the [Vector Eraser Contract](vector-eraser-contract.md#6-gesture-producer) (`5CB2B0`) turns the packet strengths into width nodes, and a new node is appended only when its parameter is strictly greater than the current tail (`545A40`).

## 4. Pattern mask

Native `538F50` reads all four bytes of the `Pattern` preference into provider `+0x50` without clamping. `535260` opens `Tool/BrushTool`; SDK `RCRegKey::Open` appends `pref.pff`, and `GetValue(ulong&)` accepts a four-byte record. Configuration `538CF0` tests only `raw == 1` before passing a Boolean to `53F9D0`; every other bit pattern selects Square. `BrushToolSettings.pattern_raw` and the Brush CLI represent those same 32 bits as a signed integer, preserve the raw value, and lower only 1 to Circle (`0xFFFFFFFF` is -1 and `0x80000000` is `INT32_MIN`). Values 2, 3, negative values, and the signed endpoints do not enable AA or Gaussian rendering. This command accepts explicit raw settings; it does not add a Brush PFF import route.

The mask is a depth-1 offscreen of four times owner dimensions and DPI, with `S=b64(b64(TempDPI/bitmapDPI)*16)`, oversample1 and zero origin. Clip edges use `trunc(raw*b64(bitmapDPI/TempChildDPI))`, then LT subtract1 and RB add1. Fresh Temp construction, selection cleanup and their distinct coordinate ratios follow the [coordinate contract](vector-coordinate-topology-contract.md#selection-and-gesture-carriers).

The renderer (`render_stored_line_brush_pattern_mask_4x`, native `5414F0` -> `540B90` with the configured style) walks the Temp Line with the same sampler and inclusive Bresenham path as the Square Eraser mask in the [Vector Eraser Contract](vector-eraser-contract.md#8-1x-square-stored-line-mask). The Brush style differs in spacing and stamp shape. For a Temp half-width $H$ in raw 16x units, a 4x mask, the configured signed 32-bit interval $I$, and a pressure scale $p$ that is 1 with size pressure OFF and, with size pressure ON, the Temp Line's width-node scale interpolated at each sample and stepped linearly along the Bresenham path:

$$
r = \mathrm{f32}\!\left(\frac{H}{S}\right),\qquad d = \mathrm{f32}(r + r),\qquad g = \bigl(d \cdot p\bigr) \cdot f(I),\quad f(I) = \begin{cases}0 & I\leq0,\\\mathrm{b64}(I\times0.01) & I>0,\end{cases},\qquad r_{\mathrm{stamp}} = \max\bigl(2,\ \mathrm{f32}(r \cdot p)\bigr).
$$

```cpp
// The interval is one binary64 product; spacing uses the unclamped diameter.
const double factor = interval <= 0 ? 0.0 : binary64(double(interval) * 0.01);
const double gap = (double(diameter) * p) * factor;
const float stamp_radius = std::max(2.0f, float(double(radius) * p));   // mask pixels
const int side = std::max(1, int(double(stamp_radius) + stamp_radius)); // trunc toward zero
```

- **Spacing.** Native `5379A0` uses a signed `jg` and selects 0.0 for nonpositive values; positive values use the binary64 percentage without a 1000 clamp. Nonpositive intervals therefore stamp every inclusive Bresenham candidate, including a repeated sample-pair join inside one SC. Loop progress comes from the geometric walk, so zero spacing cannot create a zero-step loop. The vector leaf reads `runtime.interval` directly; the raster runtime keeps its separate documented nonpositive spacing fallback. A dab is emitted when the LC has no dab yet, or when $g$ does not exceed the native `rtDouble2Int` rounding of the distance since the last dab. The distance carries across the SCs of one LC and resets at each LC. The interval scales only $g$; the stamp radius and its minimum of 2 mask pixels do not depend on it. With size pressure, a low $p$ shrinks both $g$ and the stamp, down to the 2-pixel minimum.
- **Square.** A half-open square of `side` mask pixels, centered by `side >> 1`.
- **Circle.** The same bounding square filled by the SDK `CircleFill` row spans with inclusive `FillRow` ends.
- **SDK cursor.** One offscreen cursor persists across LCs, SCs, and dabs. Circle's first `MoveCursorY` and each `NextY` keep the x cursor from the previous row or dab, including the final row's `end + 1`, so a cursor move can allocate a 256x256 block that receives no set bit.

The release passes the runtime interval to this renderer through an overload that takes explicit cost and stop arguments; the private three- to five-argument entry used by existing callers keeps interval 15.

Selection cleanup runs only for states 2 (Rectangle), 3 (Mask), and 4 (VectorIndicated); states 0 and 1 bypass it. The cleanup uses the actual 1x raster backing (the bitmap, or for a rectangle without a bitmap its stored bounds) through the grouped 4x rule of the [Vector Eraser Contract](vector-eraser-contract.md#6-gesture-producer), so state 4 needs no Select 208 vector cache. The selection's logical bounds, mapped to the 4x mask, narrow the effective trace clip; an empty intersection ends the release as an admitted no-op. The cleanup itself still covers the original working rectangle. When the mask's active extent misses the effective clip, the tracer keeps the active extent, as native `5C76E0` ignores the failed SDK intersection.

## 5. Work graph and target copy

The tracer converts the mask with the `PolylineOutline` profile (accuracy 8, maximum perpendicular 50; see the [Vector Topology Kernels Contract](vector-topology-contract.md#37-mask-contour-sampling-vector_mask_contour-native-5c9860)). An empty trace returns `accepted` with `performed` false and changes nothing.

A nonempty trace builds a private Work Paint owner:

| Work record | Value |
|---|---|
| Owner header | Paint `0x21200000`, depth 32 even for a 64-bit target, target origin and actual owner dimensions, with document DPI |
| Border, Paint child `0x22100001`, pure-Line child `0x21110001` | Zero width, height, and depth; resolution `binary64(DPI * 16)` |
| Pure-Line `Common.color` | Opaque black `0xFFFF000000000000` (native `62BAE0`) |
| Names | Modern canonical empty names; the native factory uses localized resources `4E70`/`4E74` |

Materialization runs the native normalization (`5B9880` -> `5B96D0`), which keeps each peer's last Vertex and retires the initial Vertex 0, so the Work Vertex identities are sparse (1 to $N$). It then classifies the selected side, merges the exterior, removes the temporary LCs (`5D5720`, `5C9570`), and gives the selected Regions Faces with the requested Color64. No Main geometry is appended to Work. The Work graph uses the same record and reference accounting as the source.

The target copy follows the `5D4440` source-copy traversal with a single plane mapping, Work Paint 0 to the captured current Paint plane:

1. `context_dirty` starts as the bounds of the first exterior Region's secondary (hole) loops in Work.
2. The worker queries target candidates with that rectangle and copies every Border Region and its geometry, including Regions with no selected Face. There is no early return for an empty Face list.
3. When target Regions are affected, the worker intersects and repairs the existing materials and commits the Regions with `rerun` true, adding the repair damage to `context_dirty`.
4. The worker merges the exteriors once.

Destination Vertices are allocated densely (0 to $N-1$). Source and destination caches are separate: the Work Line normalization inflates its stroke cache by `trunc(LC.H) + 1` even at width 0 (`5A53F0`), while the destination rebuild (`5D17A0` -> `59E5E0`) rebuilds a stroke of 0 without an LC.

The encoded owner passes the existing normal2 geometry admission, including mixed Line and Face costs when Lines remain. Owner density below100 or modes2/3/5 additionally require the complete native image route: the worker renders the private document candidate at the target owner depth with the same cumulative ledger and stop token before publication. Unsupported siblings, page-level limits, malformed hidden sources and cancellation preserve the live source and old Redo.

For those extended owner profiles, `DocumentData::composite()`, its point query and image export share the [native image terminal](native-image-output-contract.md#paint-and-select-temporary-surfaces). Mode2 forces opaque present-source composition; other modes retain owner density. The prior density100/mode1/4 normal2 composite profile stays available. `has_unrendered_content()` validates the complete native image for an extended profile, so this query includes bounded rendering work. Preview, Motion and print retain their separately specified consumer profiles.

### 5.1 Click Color and MaskMode

MaskMode 1 captures a separate Color64 at the original Down point (`539A80`). The Click Color coordinate path (`61F830`) truncates signed raw coordinates toward zero; the stroke path (`53FA80`) floors them. The first physical Face of the current Paint child whose Region contains that point wins. A solid Face supplies its complete Color64. A first gradient or texture disables the color mask for this release, without falling through to a later solid Face. A miss supplies transparent Color64 0 and keeps masking enabled. The requested Brush color stays unchanged.

The frozen color follows `543560` through source copy into the optional color argument of Region integration (`5BE350`). Source geometry and material are copied before the conditional merge. For an existing target Region, each source Face finds the first destination Face on the same plane: a matching solid Color64 overwrites that destination in place, preserving its Face identity and memberships while replacing full flags and material backlinks; a missing destination is created only when the frozen alpha WORD is zero. On the reciprocal branch, only the first physical destination Face is tested for removal, then source Faces on missing planes are copied. Newly intersected Regions inherit the old target Faces first, followed by the conditional Brush merge. The original six-argument Integrator entry retains its default behavior.

An opaque captured color over an empty destination can therefore reject every new paint material while still changing allocation H and recording positive converter history. It is not an early geometry no-op. The early allocation-free witness records Face values, referenced material flags, physical Face order and persisted pool H before owning copies; a permanent change in those inputs during capture rejects. A value that changes and returns to its original value before capture compares equal; this witness does not claim arbitrary container reentry or mutation-epoch tracking for native wire bytes.

## 6. Damage, publication, and history

`dirty` is the integer union of two pixel boxes in owner coordinates:

- the source box, `floor(source_dirty / 16)` with left and top minus 1 and right and bottom plus 1;
- when `history_dirty` is positive, its edges divided by 16 with `floor` on left and top and `ceil` on right and bottom.

`document_damage` adds the owner origin with a checked signed 32-bit translation. Native code repaints the view through a separate UI path (`538940`, `53FB60`, `53FCA0`); these fields are the headless publication damage, not that view contract.

| Outcome of `execute_vector_brush_stroke` | Publication |
|---|---|
| Positive raw `context_dirty` | One `PreserveCurrent` history item, also when the rendered RGBA is unchanged (native `6043B0` gates history on the uninflated raw area) |
| Empty `context_dirty`, storage changed | `Document::publish_prepared_without_history`; Undo and the old Redo branch are kept |
| Admitted no-op (empty trace, selection miss) | Nothing; `accepted` is true |
| Rejection, cancellation, staleness, allocation failure | Nothing; the complete CEL bytes, runtime $H$, selection, and old Redo are kept |

`execute_vector_brush_stroke` requires a settled Document (no floating selection, transform, Frame Move, or Vanishing Point session). Before admission and any owning snapshot, both entries capture the current layer and plane, their families, scalar Common metadata, runtime $H$, the selection scalars, a shared reference to the live selection mask, and that mask's `mutation_generation()` (see the [Vector Tool Output Contract](vector-tool-output-contract.md#83-selection-mask-generation)); `execute_vector_brush_stroke` also captures the state and selection generations. The recorded scalar and mask-epoch checks reject the named same-thread fault-injection changes instead of accepting them as the initial witness; the ownership preconditions in section 6.1 still apply. The entry then freezes the full current `DocumentData` first and clones the selection mask second, and rechecks currency after capture, after preparation, and inside the transaction callback. Each check requires the same mask object with the same generation as well as equal bits and blocks, so a bit, block, or replacement change made by an allocation callback during the Document freeze or the mask clone rejects the release as stale, also when a later change restores the bits. A Document-only change during the mask clone is rejected by the complete comparison with the earlier frozen `DocumentData`. A change that arrives while the transaction copies its rollback snapshot moves the live `DocumentData` aside with a `noexcept` move and restores it after rollback, so the newer live state survives; the result reports `stale`. History publication uses the stop-aware `Document::transact` overload of the [Vector Tool Output Contract](vector-tool-output-contract.md#81-stop-aware-transaction), so a stop observed up to the final check restores the content and keeps Undo and the old Redo, and publishing after that check allocates nothing. Existing Undo and Redo revisions are never copied.

### 6.1 Synchronous ownership and limited stale detection

Both public entries are synchronous and require external serialization of the source `Document` or `DocumentData` for the complete call, including capture, preparation and history publication. The caller must keep the document, layers, planes, shared raster/byte backing, selection carrier and mask alive and stable, and must not access them concurrently with the operation. Borrowed settings, view and sample spans also stay alive and unchanged. Sharing a `shared_ptr` retains lifetime; it does not authorize mutation of the pointed-to storage.

The APIs expose no application callback during preparation. Reentry into the same document, structural container edits or raw-byte edits from allocation hooks, a `new_handler` or stop callbacks are outside the contract. A different thread may request cancellation through a separate `stop_source`; any callback invoked by that request must not access or mutate the source. Callers that dispatch the operation to a worker transfer exclusive access until the call returns. The API installs no document mutex and its generation counters are not atomic synchronization. Violating these ownership preconditions does not guarantee a `stale` or error result, rollback, or preserved history.

The existing checks remain a bounded robustness layer. Before the first owning copy, `InitialTarget` records the named scalar metadata and H; MaskMode1 additionally records the `InitialPaintWitness` Face/material/order fields. After that capture, the complete owned snapshot and held mask identity/generation protect preparation and publication at the stated checkpoints. Same-thread test hooks exercise these specific checks while retaining valid container membership and backing. They do not establish arbitrary structural reentry, concurrent mutation, mutation of a container while its copy is executing, arbitrary pre-copy geometry/opaque-byte changes, or restored-value ABA for native wire bytes. Mask mutation epochs detect the documented bit/block/replacement ABA within their same-thread scope; they do not turn the document or mask into a thread-safe object.

This requirement describes the supported headless caller contract. The statically recovered native release is synchronous and uses raw target pointers; it does not establish a general thread-safe editor API. No lock, unrestricted callback facility, public type layout or persistent format is added by this clarification.

## 7. Admission and resources

Before copying, the Brush checks the section length and child count, then scans the borrowed graph for valid list framing and counts live records and repeated references. Storage and work accumulate across these stages.

- four complete current-document snapshots and their comparisons, including originals, nested originals, and unrelated raster payloads;
- the sample packets, the Temp owner, and the source wire;
- the 4x mask, including allocated empty blocks;
- the held and deep-frozen selection witness, also for the bypass states 0 and 1;
- the fixed Sampling averaging state when Sampling is ON;
- the contour, the Work graph, the source copy, and the output admission;
- for extended owner profiles, the whole-page native4 root, all owner caches, material queries, repeated preparation and terminal transfer.

A Rectangle selection may have no bitmap; Mask and VectorIndicated selections require one. The selection origin offset, multiplied by 4, must fit a signed 32-bit integer.

## 8. Command line

```sh
build/macos-arm64/paintman_process paint.cel brushed.cel vector-brush-stroke --color64 ffff00000000ffff \
  --pattern 0 --pen-px 4 --brush-sample 8 8 1 --brush-sample 40 8 1 --brush-sample 40 24 1
build/macos-arm64/paintman_process paint.cel dot.cel vector-brush-stroke --color64 ffff0000ffff0000 \
  --pen-mm 0.5 --selection 0 0 32 32 --brush-sample 16 16 1
build/macos-arm64/paintman_process paint.cel spaced.cel vector-brush-stroke --color64 ffff00000000ffff \
  --pattern 1 --interval 100 --pen-px 4 --brush-sample 8 8 1 --brush-sample 40 8 1
build/macos-arm64/paintman_process paint.cel tapered.cel vector-brush-stroke --color64 ffff00000000ffff \
  --pen-px 4 --pressure-on 1 --brush-sample 0 8 .9 --brush-sample 4 8 .25 --brush-sample 8 8 1 --brush-sample 16 8 .8
build/macos-arm64/paintman_process paint.cel smoothed.cel vector-brush-stroke --color64 ffff00000000ffff \
  --pen-px 4 --sampling 1 --sampling-level 20 --brush-sample 8 8 1 --brush-sample 40 8 1 --brush-sample 40 24 1
```

| Option | Meaning | Default |
|---|---|---|
| `--color64 hex` | Face Color64 `AAAABBBBGGGGRRRR` | Required |
| `--brush-sample x y pressure` | Repeatable, kept in order; finite document-pixel coordinates at the identity view, pressure 0 to 1; at most 65,530. The final sample releases once | Required |
| `--pattern int32` | Raw 1 selects Circle; every other signed 32-bit value selects Square | 1 (Circle) |
| `--interval int32` | Positive: percentage of the original pattern diameter; nonpositive: zero spacing | 15 |
| `--pen-px` / `--pen-mm` | Pixel or physical width; `--pen-mm` or `--units mm` selects physical width, and conflicting options reject | 30 px |
| `--pressure-on 0\|1` | Size pressure from the sample pressures (section 3) | 0 |
| `--sampling 0\|1` | Sampling OFF or ON (section 3, step 3) | 0 |
| `--sampling-level n` | SamplingLevel 1 to 20; read only when Sampling is ON | 4 |
| `--mask-mode 0\|1` | Conditional material merge using the Down-time Click Color | 0 |
| `--selection x y width height`, `--selection-all` | Document-pixel selection set before the release captures it | None |
| `--layer`, `--plane` | Target owner and plane | Current |

The fixed profile is hard 100 with opacity pressure and fade OFF; the command exposes no option to change them. `--interval` sets the pattern spacing, `--pressure-on` enables size pressure, and `--sampling 1` enables Sampling with the level from `--sampling-level` (4 when omitted). A Pattern or interval outside signed 32-bit range, a pressure, sampling, or mask-mode flag other than 0 or 1, a level outside 1 to 20, or a repeated option fails before writing, and the sampling options reject on other commands. It prints `performed`, `storage_changed`, and `history_recorded` as JSON. An admitted no-op writes a CEL equivalent to the source. Parser errors, unsupported targets or settings, and runtime failures write no output and keep an existing destination file.

## 9. Limitations and non-goals

- Auxiliary AA, hardness other than 100, reference providers, and unsupported writeback, mask or target flags reject. Ordinary Brush constructs the separate AA field `+0x54` as 0 and hardness `+0x3C` as 100; its seven persisted fields, dialog, and local commands do not expose either. Gaussian hardness and AA belong to other shared renderer styles, not additional ordinary Brush Pattern codes or missing ordinary Brush preferences.
- Opacity pressure, fade, and stationary repeat also reject. The recovered 6.6.0 ordinary Brush loads and saves exactly seven preference values (`PenWidthMm`, `PenWidthPx`, `SamplingOn`, `SamplingLevel`, `Pattern`, `PressureOn`, `MaskMode`), all of which this bounded profile now consumes; the constructor does not expose opacity pressure, fade, or repeat as Brush parameters; the shared stroke renderer implements their arithmetic for other providers, which does not make them ordinary Brush settings.
- Targets outside the profile reject: arbitrary affine gesture transforms, non-32/64 depths, owner or child opacity modes outside 1..5, densities outside0..100, and unknown pre-existing Temp graphs/events. Finite positive owner DPI is independent of document DPI. Native `543560` sizes the bitmap from the actual target; smaller and larger owners follow the [coordinate contract](vector-coordinate-topology-contract.md#selection-and-gesture-carriers).
- Concurrent access and arbitrary reentry into the source are outside the synchronous ownership contract in section 6.1. Existing stale checks do not provide a general transaction-isolation guarantee.
- There is no pointer adapter, interactive preview, or UI route; the headless command does not change the selectable tool count.
- The Work names are modern canonical empty strings, so the Work owner is not a byte-for-byte native constructor capture.
- The shared topology and output consumers keep their documented geometry and material domains. Tests cover a coincident existing-material intersection but do not establish every target topology, multi-page pointer order, or gradation and texture producer routes.
- Ordinary Brush constructs interval 15, with no Interval entry in its seven persisted fields, dialog, or local commands. The headless API already exposes the shared style and now accepts its complete signed 32-bit interval domain; this is an explicit extension, not a newly recovered ordinary Brush preference or UI control.
- [Resource accounting](resource-accounting-contract.md) covers the expanded carrier, masks, graph lists and temporary copies.
- Evidence is static PaintMan 6.6.0 host and SDK assembly with independent graph and pixel oracles executed on macOS. Native Windows runtime pixels, FreeBSD, x87 control states, and UI behavior are not compared.

## 10. Validation and evidence

MaskMode validation compares nineteen hand-framed material-policy before/after pairs through the actual Integrator, ninety-six public exterior-material releases with independent complete CEL/H/RGBA, four opaque empty-destination releases and four coincident matching-color releases with full RGBA and real Undo/Redo. Actual crossing cases verify the old-first material inheritance and native Face identity/flags. A general mixed-material crossing does not yet have an independent complete public CEL golden. Early known-material/order mutation, prefix limits, mask epochs, allocation failure and stop at the last five actual history allocations are covered; these are macOS functional regressions against static 6.6.0 evidence, not original PE pixels.

The vector Brush suite drives genuine client input through actual packets and the Temp graph. It compares pattern masks with separate oracles and SDK block-presence cases, the complete sparse Work graph (twelve pools, metadata, runtime $H$, caches), and the complete destination CEL with every RGBA32 and RGBA64 pixel across the eight supported target profiles and eight raw Pattern values (including 1 as the Circle control). It also covers an existing Face with a coincident boundary and material repair with full pixels and persistent Undo/Redo, selection states 0 to 4 with the effective clip and no-op paths, nonzero origins, the zero-Face trace gate, alpha 0, unsupported settings and targets, the graph-prefix admission, allocation failure, cancellation, and late source or current-layer changes. The production CLI suite runs 64 raw-Pattern and 4 alpha-zero combinations against complete CEL, RGBA, and PNG 8/16 output, plus the full-selection bypass, a selection miss, and parser, unsupported-target, and existing-destination protection. Expected graphs, masks, and pixels come from the shared independent fixture `tests/vector_brush_stroke_fixture.hpp`, never from production edit, transfer, render, or mask kernels; they are macOS functional checks, not original-runtime captures.

The size-pressure cases replay the gesture of section 3 with size pressure ON and compare the accepted packets, the complete 304-byte Temp owner and its lists with runtime $H$, the raw release dirty, the trace clip, and the converter context. They run intervals 1, 15, 25, 100, and 1000 with both patterns and execute every combination separately on the eight target profiles (depths 32 and 64, Paint and Select owners, both Paint child aliases), comparing the mask, the Work layer and archive, the destination archive, the complete CEL with save and reopen, every RGBA32 and RGBA64 pixel (uncovered pixels as white RGB with alpha 0, compared exactly), and Undo/Redo; the production CLI runs the same 80 combinations with `--pressure-on 1`. Expected values come from 150 committed binary fixtures under `tests/fixtures/vector_brush_pressure/` (520,636 bytes), loaded by `tests/vector_brush_pressure_fixture.hpp`. They are generated by independent numeric and hand-wired oracles, before any production comparison, not by production kernels and not from native captures. At interval 1000 the tiny disconnected dabs produce no SC under the recovered contour accuracy and duplicate thresholds, so the expected graph keeps only the first large dab. A repeated-parameter regression checks that the width constructor keeps the first two of the requested nodes `(0, 1)`, `(1, 0.25)`, `(1, 0.375)`; it establishes the graph, node, and allocation behavior, not a visible mask difference. The suite also covers invalid and NaN pressures, allocation failure while copying a large graph, complete source snapshots, and 36 pressure capture, candidate, and rollback cases with cancellation, allocation failure, and a retargeted current owner, and a stop delivered at each of the last five allocations of history publication, with and without a real old Redo.

The interval cases run `INT32_MIN`, -1, 0, 1, 25, 100, 1000, 1001, and `INT32_MAX` with both patterns. The release preparation is compared with the complete Temp graph, the 4x mask, and the Work owner and archive; `execute_vector_brush_stroke` then runs on all eight target profiles (depths 32 and 64, Paint and Select owners, both Paint child aliases) and is compared with the destination archive, runtime $H$, the complete CEL with save and reopen, every RGBA32 and RGBA64 pixel, and Undo/Redo. The production CLI repeats the Paint-owner profile at both depths against the complete CEL and pixels and rejects signed overflow and invalid numeric text without writing. Expected values come from 56 committed binary fixtures under `tests/fixtures/vector_brush_interval/` (181,396 bytes), loaded by `tests/vector_brush_interval_fixture.hpp`. The fixtures come from an independent numeric oracle, not from production kernels or native captures. For this fixed-width, pressure-OFF, Sampling-OFF gesture, nonpositive values and 1 have the same unique dab centers; 25 has fewer overlapping dabs but the same complete mask as fixture interval 1; 100, 1000, 1001, and `INT32_MAX` emit only the first dab, matching fixture interval 1000. Each value runs separately. The nonpositive path repeats the sample-pair join stamp inside the one SC, charging 576 additional work over two passes; its mask is equal but its work cost is not. This fixture-specific equivalence is not used for other gestures, pressure, or Sampling. The raw RGBA fixtures store uncovered pixels as zero RGBA, and the reader maps them to the Raster default `Pixel{}` (white RGB, alpha 0); covered colors and every alpha value compare exactly. The cases also cover the exact storage and work ledger thresholds, the original-width spacing distinct from the stamp minimum, the per-LC spacing reset, allocation-delivered cancellation, and the private interval-15 entry.

The Sampling cases run levels 1, 4, and 20 with size pressure OFF and ON, intervals 1, 15, and 1000, and both patterns. For each combination they compare the genuine client input through the accepted packets, the complete Temp owner, the 128x128 mask, the Work owner with its twelve pools and child lists, the destination pools with runtime $H$, the complete persistent CEL with current request61 preview and reopen, and every RGBA32 and RGBA64 pixel, through both public entries and with Undo and Redo. For this short collinear gesture the three levels yield identical Temp output, which the oracle establishes independently, so each level reuses the same 96 expected CELs. A separate matrix of 384 input, pressure, zoom, and level profiles compares the adapter packets and the emitted Temp geometry with independent expectations, and 192 Sampling-ON profiles with negative coordinates, duplicate Down and current points, clicks, a 40-point ring, turns, and zoom run through both public entries; the configured level is checked against the expected Temp spans so that a fixed level cannot pass. The suite also covers selection states 0 to 4, a no-hit selection with a real old Redo, level limits rejected before any owning copy, storage and work accounting, nonfinite input and large graphs, saved invalid levels ignored with Sampling OFF, the existing pressure capture and late-history stop cases rerun with Sampling ON, and mask changes injected by allocation callbacks: a 4096x2048 actual mask whose clone is the first large allocation, with unrelated metadata, $H$, bit, and ABA bit changes, plus a bit change during a 2 MiB Document freeze, for Sampling ON and OFF through both entries. Expected values come from 180 committed binary fixtures under `tests/fixtures/vector_brush_sampling/` (615,720 bytes), loaded by `tests/vector_brush_sampling_fixture.hpp`, and from the generated packet and geometry table `tests/vector_brush_sampling_state_fixture.hpp`. Both were produced by independent hand framing and numeric generators before the implementation, not by production kernels and not from native captures; the long turning, negative, and zoom profiles have independent packets and Temp geometry, while their destination CEL and pixels are checked for consistency between routes, not against native pixel goldens. The production CLI runs the 72 Sampling combinations against the complete CEL and pixels and rejects invalid, out-of-range, and repeated sampling options.

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^paintman_(vector_brush_stroke|vector_square_mask_render|vector_mask_contour|vector_eraser_stroke|process_cli)_contracts$'
```

The interval, pressure and Sampling CEL fixtures retain their original persistent bytes; their preview section is refreshed through request61 by `vector_brush_image_fixture.hpp`. Independent geometry, mask and normal2 RGBA literals remain unchanged. `vector_paint_image_contracts` separately checks native1/4x pixel literals, materials, typed owner modes, saved thumbnails and cancellation.

Native evidence comes from PaintMan Win32 and the exported SDK assembly: `538CF0`, `540710`, `540A00`, `541250`, `5423E0`, `5CA370`, `5C9E30`, `5C9B70`, `5CD210`, `7100C0`, `746290`, `542890`, `542E80`, `545A40`, `5CB2B0`, `5CA790`, `5CCD20`, `5CA950`, `5CC690`, `5414F0`, `540B90`, `536F20`, `537040`, `537240`, `543560`, `5C91A0`, `5C9860`, `5C76E0`, `5D5720`, `5C9570`, `5B9880`, `5B96D0`, `59B840`, `59E5E0`, `5A4AF0`, `59E460`, `5A53F0`, `5BE180`, `59CF20`, `5D15F0`, `59C5A0`, `5D17A0`, `5D4440`, `62BAE0`, `6043B0`, `450C30`, `538940`, `53FB60`, and `53FCA0`, with the SDK `CircleFill`, `FillRow`, and `AutoLock` routes and the rtwUtl `rtDouble2Int` export. The shared Airbrush interval range is recorded in raster stroke tool. The implementation is in `include/retas/vector_brush_stroke.hpp`, `src/tools/vector/vector_brush_stroke.cpp`, `src/tools/vector/vector_eraser_stroke.cpp` (Temp replay with the BRSH owner flag), `src/vector/render/vector_square_mask_render.cpp`, `src/vector/geometry/vector_mask_contour.cpp`, and `src/cli/process.cpp`; the tests are `tests/vector_brush_stroke_contracts.cpp`, `tests/vector_brush_stroke_fixture.hpp`, `tests/vector_brush_interval_fixture.hpp`, `tests/vector_brush_pressure_fixture.hpp`, `tests/vector_brush_sampling_fixture.hpp`, `tests/vector_brush_sampling_state_fixture.hpp`, and `tests/process_cli_contracts.cpp`.

The GAP-V09 static review used PaintMan 6.6.0 x86 ASM: LCOL `5830F0` acquires the current raw plane and calls history synchronously (633428–633447, 633922–633928); Brush dispatch and release call source copy and history synchronously (531647–531658, 530765–530784, 531277–531313). `60D270` constructs an `RCWaitCursor` under a plain global flag (868338–868359); it is not a Document mutex. These observations do not establish the whole original process's threading or message-reentry behavior. External serialization is the reconstruction API precondition, supported by the public mutable `DocumentData` and non-atomic generations in `include/retas/document.hpp`, not a claimed original concurrency guarantee.

For the 2026-10-24 GAP-V09 clarification, only documentation and code comments changed. Both focused `paintman_vector_brush_stroke_contracts` and `paintman_vector_line_color_tool_contracts` targets built and passed (19.31 seconds; 3,347,562 Brush and 8,630 LCOL checks). These are the existing bounded mutation/cancellation and functional cases, not new concurrency or structural-reentry acceptance tests. Independent source and static-contract reviews had no remaining required finding. No UI, original runtime, Windows, physical input, device or concurrent-mutation validation was run.

The raw-Pattern cases use `INT32_MIN`, -7, -1, 0, 1, 2, 3, and `INT32_MAX`. The Document execute matrix compares complete CEL, runtime $H$, every RGBA32/64 pixel, reopen, and Undo/Redo against the existing independent Square/Circle literals; direct apply compares its complete CEL with that result and records no history; pressure and Sampling also each exercise raw -7 against independent complete CEL fixtures. The CLI covers all 64 target/raw combinations with CEL and PNG8/16, selection miss and bypass, signed overflow, invalid text, duplicate options, and protected output. Stamp and Eraser retain their own Pattern domains. Native proof is PaintMan 513837–513841, 513667–513677, 525350–525355 and SDK rcwCmn Win32 120517–120544, 122304–122348, 19234–19273.

For the raw-Pattern delivery on 2026-10-24, the named targets built and the focused Brush, raster configuration, and production CLI tests passed (3,458,752, 94, and 710,002 checks; 119.40 seconds total). An additional independent Eraser Square-only corner hit/Circle miss CLI regression was then added; the CLI target rebuilt and its focused test passed with 710,010 checks in 109.85 seconds total. This verifies the separate command parameter fields as well as the new Brush domain. Independent code and static-contract reviews closed their required findings. No original runtime, Windows, UI, physical input, or device validation was run.

Signed-interval mask literals separately use a fixed-width linear SC from raw (64,64) to (400,64), half-width 16. At 4x scale the inclusive centers are x=16..100 for nonpositive intervals, x=16/96 for 1000, x=16/97 for 1001, and x=16 for `INT32_MAX`. Both complete Square and Circle masks and bit counts compare with these independent rows. A zero-pressure SC verifies that `INT32_MAX` still gives zero gap while the stamp keeps its scalar-2 minimum. Exact aggregate budget boundaries, pre-cancelled masks, and late public cancellation include the newly admitted extremes. Static evidence is PaintMan `5379A0` at ASM 511543–511574 (signed interval), 511775–511856 (gap and stamp), and constants 2901378/2904376 (0.0/0.01); ordinary constructor `538ED0` at 513742–513769 keeps 15. Resource bounds, geometry gates, and synchronous ownership remain unchanged.

For the signed-interval delivery on 2026-10-24, the named Brush, raster configuration, process, and CLI test targets built. All three focused tests passed: 4,073,926 Brush checks, 94 raster configuration checks, and 741,006 production CLI checks (98.60 seconds total). Subsequent changes only clarified test diagnostics and documentation about the sample-pair join and overlapping interval-25 dabs; the Brush target rebuilt. Independent code and static-contract reviews closed the required wording finding. No original runtime, Windows, UI, physical input, or device validation was run.
