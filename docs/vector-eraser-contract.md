# Vector Eraser Contract

This document defines the vector branch of the ERAS tool: the release packet API (`apply_vector_eraser`, `execute_vector_eraser`), the Square and Circle gesture producer (`prepare_vector_eraser_stroke`, `apply_vector_eraser_stroke`, `execute_vector_eraser_stroke`), and the `vector-erase-*` commands. The raster Eraser keeps its own API and behavior.

## 1. Scope and ownership

The native release path `53B9B0` maps the Eraser vector mode to a seed and dispatches through `5DB0D0`/`5DA9F0`, or through `5DBAD0` for grouped Paint Regions. The rebuild admits one active plane of a finite-positive-DPI 32/64-bit owner with native 16x planes:

| Owner | Active plane | Erase lane |
|---|---|---|
| Line `0x22100000`, Vert-Line `0x24400000` | Vert-Line `0x21210001`/`0x21220001` | Deep release of geometry (unpaired cast-backed path) |
| Paint `0x21200000`, Select `0x20800000` | pure Line `0x21110001`/`0x21120001` with complete live side Loop and Region ownership | Soft Line release, then pending Region repair |
| Paint `0x21200000`, Select `0x20800000`, with typed Paint/Pure/Vert children | Paint `0x22100001`/`0x22100002`, Point, Whole or Trim mode | Grouped Region Face delete from the owner-specific actual mask: Paint 4x, Select 1x (section 4.4) |

| Mode (`EraserSettings::vector_eraser_type`) | Native seed | Effect |
|---|---|---|
| Point 0 | `1` | Erases the hit spans |
| Whole 1 | `0x22` | Erases every whole Line (LC) that the scope hits |
| Trim 2 | `0x12` | Extends a hit to peer intersections or Line endpoints (ordinary), or partitions whole Model members (Paint) |

Other mode values reject. The result reports the low seed in `mode_bits`, not a synthesized multi-target packet; the grouped Region route ORs `0x200` into it and reports `0x201` for Point, `0x222` for Whole and `0x212` for Trim.

```text
gesture samples (optional)                 frozen packet (rectangle or mask)
   |                                                  |
   v                                                  |
TempPen producer -> real 1x or 4x Square/Circle mask -+
                                                      v
                                     admission (metadata, wire, mask, snapshots)
                                                      |
                                                      v
             one private Layer candidate: Point / Whole / Trim worker, or grouped Region delete
                                                      |
                                                      v
                          Paint lanes: pending Region materialization
                                                      |
                                                      v
                          encoded output -> actual Document consumer admission
                                                      |
                                                      v
             Line hit: one PreserveCurrent item; grouped: history by raw context (section 5)
```

## 2. Public types and entry points

```cpp
struct VectorEraserPacket {
    Rect bounds{};                 // owner pixels; the square-pattern predicate
    const BinaryMask* mask{};      // optional; actual independent bitmap dimensions
    std::int32_t mask_scale{1};    // owner-bounds to bitmap coordinates, 1x or 4x
    double mask_dpi{};             // zero defaults to owner DPI * mask_scale
};
struct VectorEraserResult {
    bool handled{true}, performed{}, storage_changed{}, cancelled{}, history_recorded{};
    std::size_t erased_lines{}, erased_faces{};
    std::uint32_t mode_bits{};
    VectorBounds immediate_dirty{}, context_dirty{};
    Rect dirty{}, document_damage{};
    std::string error;
};
VectorEraserResult apply_vector_eraser(DocumentData&, const EraserSettings&,
    const VectorEraserPacket&, std::stop_token = {});
VectorEraserResult execute_vector_eraser(Document&, const EraserSettings&,
    const VectorEraserPacket&, std::stop_token = {});

struct VectorEraserStrokeSample {
    ContinuousViewPoint client;
    double pressure{1};            // already mapped by the application's pressure curve
};
struct VectorEraserStrokeView {
    NativePointMap mapper;
    ViewPoint drawable_origin;
    bool physical_width{}, alt{}, minimum_width_on{};
};
struct FrozenVectorEraserStroke {
    BinaryMask mask;
    Rect bounds;
    float radius16{};
    std::size_t accepted_samples{};
    std::int32_t mask_scale{1};
    double mask_dpi{};
    VectorEraserPacket packet() const noexcept;   // borrows mask while this value lives
};
FrozenVectorEraserStroke prepare_vector_eraser_stroke(const DocumentData&,
    const EraserSettings&, std::span<const VectorEraserStrokeSample>,
    const VectorEraserStrokeView& = {}, std::stop_token = {});
VectorEraserResult execute_vector_eraser_stroke(Document&, const EraserSettings&,
    std::span<const VectorEraserStrokeSample>, const VectorEraserStrokeView& = {},
    std::stop_token = {});
```

`apply_vector_eraser_stroke` has the same parameters on `DocumentData`. The packet borrows its mask for the call and never rewrites it. Width, pressure, and view settings belong to the producer of the packet; the release consumes only the frozen scope.

`erased_faces` counts Faces deleted by the grouped Region route; `erased_lines` counts retired Lines. On macOS arm64, `VectorEraserResult` and `FrozenVectorEraserStroke` are 120 bytes with alignment 8, and `VectorEraserPacket` is 40 bytes. The frozen stroke owns its `BinaryMask`; `bounds` is at offset 72, `accepted_samples` at 96 and `mask_dpi` at 112. Moving it empties the source mask without allocating. These public C++ layouts require consumers to rebuild. The CEL and PFF formats are unchanged.

## 3. Hit predicate

The worker traverses Lines in the original physical owner order and uses the native original-curve predicate `5C7F00`: an inactive mask succeeds, the saved LC box gates first, and any/all original-curve tests decide the hit (see the [Vector Line Width Contract](line-width-contract.md#5-scope-and-eligibility) for the shared scope arithmetic). A packet without a mask uses its rectangle as the square-pattern predicate. A packet with a mask uses that mask, with its actual dimensions and DPI, for either pattern: Circle (`pattern_raw` 1) requires it, and the Square gesture producer supplies its rendered Square mask.

## 4. Release workers

### 4.1 Whole

The source's saved LC bounds contribute immediate and context dirty before mutation.

- **Paint lane.** For each hit Line, the worker resolves each member Model's two side Loops (`MC+2C`/`+30`) and their Regions (`Loop+2C`), soft-releases only the Line's member nodes and backlinks (`59C5A0`, `5459F0`, `545800`), and runs the live Integrator's pending materializer (`5C1E10`). Models, SCs, and Loops stay until material equivalence decides whether the boundary dissolves; a Model is never deep-released before its Loops are repaired.
- **Ordinary lane.** The worker deep-releases the Line with `59C4E0` before owner removal: CP, profile, SC, orphan Vertex, and Model records go with the Editor's cursor and runtime $H$ rules.

### 4.2 Point

- **Paint lane.** The worker splits the actual Model and SC spans at the hits and detaches the selected Models through native `5B59D0`, keeping their side Loop and Region ownership for pending materialization. No temporary Line is constructed.
- **Ordinary lane.** The worker clones the kept directed spans with `5D0D30`, carries an output Vertex across kept members, rebuilds each kept Line's caches, and then deeply retires the original split source.

### 4.3 Trim

- **Ordinary lane.** The worker projects real peer Line and Model intersections as raw mode-0 LOCATION records, merges raster transitions and code-2 peer events in physical SC and Float32-key order, reverses logical member codes for selector 0, and replays the native nearest-boundary expansion (`5D8C80`). A hit without a peer expands to the source Line's endpoints.
- **Paint lane.** The worker partitions complete Model members with the original-curve predicate, keeping the original member selectors. The first kept Line appends; later kept runs insert before the source. Boundary CP repair (`5B7760`) uses the incoming current Model and its selector; native negative-zero CP parameters are retained.

One Editor allocator lifetime covers splits, copies, and releases; the Paint Integrator stays live through pending Region materialization. A source Line whose members repeat one Model identity rejects atomically. Known siblings stay untouched.

### 4.4 Grouped Region Whole and Trim

When the active plane is a Paint child, the release follows the bounded grouped profile of `53B9B0` with seed `0x222` (Whole) or `0x212` (Trim), `5DBAD0`, and `5DB770`. Both seeds clear bits 0 and 2, and `5DB770` decodes only bits `0x200` and `0x100` on this Paint-only lane. The Trim bit `0x10` has no consumer here because the explicit current-Paint target list offers no `0x100` curve target, so Whole and Trim run the same Region worker:

- **Target.** The owner is Paint `0x21200000` or Select `0x20800000`, the mode is Whole or Trim, and every child of the current owner is a typed Paint, Pure-Line or Vert-Line plane without raster or opaque payload. Other Document layers are not inputs and stay untouched, whatever their family.
- **Scope.** Paint212 requires `mask_scale` 4; Select208 requires 1. The actual mask dimensions and `mask_dpi` are independent. `5C76E0` uses `b64(b64(documentDPI/maskDPI)*16)` for the Region stencil and scanline Router. A maskless rectangle and the other owner's bounds scale reject before a snapshot. Fresh same-DPI carriers reduce to raw units 4 and 16.
- **Regions.** The worker walks the Border Region order and chooses every Region whose original-span stencil meets the mask (`5C7F90`, Any mode). Face marks do not filter.
- **Delete.** The shared grouped Face delete helper (`5DA0B0`) erases the current Paint child's Faces of each chosen Region in physical Region Face order. Its ALL comparison counts every Paint child of the owner, hidden ones included, so an owner with a single Paint child erases every Face of the chosen Regions. The Face and material lifecycle is the helper's; see the [Vector Topology Kernels Contract](vector-topology-contract.md#35-region-integration-vector_boundary_integrate).
- **Materialization.** The worker then always materializes the original ordered Region IDs (`5C1E10`), whether or not a Face was erased.
- **Result.** `performed` is the delete result (true when a Face was erased). `storage_changed` compares the encoded owner and child bytes and runtime $H$ independently, so a materializer-only change reports `performed` false and `storage_changed` true. `immediate_dirty` is the union of the saved outer bounds of Regions that lost a Face; `context_dirty` adds the materializer damage.

The Select route has direct static entry evidence. Query `53AEC0` admits visible, runtime-enabled, unlocked Select owners. Begin `53C700` calls `53B6C0`, which captures the actual owner and collects marked, visible, unlocked children; a Paint child contributes `0x200`. Release `53B9B0` tests the owner's exact tag before allocating its new 4x mask: only `0x21200000` takes that branch. Select keeps the original Temp offscreen at its original DPI. `5C76E0` therefore uses raw16 for a fresh same-DPI Select carrier, and `5DBAD0` reads the actual owner's Border before `5DB770` deletes and materializes the pending Regions. The headless adapter names one current target explicitly; it does not add a multi-child UI target collector.

### 4.5 Grouped Point and mixed children

Point uses mode bits `0x201`. It traces the actual Paint4x or Select1x mask through `5C9860` with accuracy 8 and maximum perpendicular 50, materializes a private Work graph without Faces, and copies its geometry through `5D4440` with an empty PlaneMap and a non-null selected Region collector. The copy uses a NULL matrix: the tracer has already produced the caller's raw coordinates, including mixed-DPI inputs. It then deletes the current Paint child's Faces in the returned Regions and materializes that Region array. An empty selected array after normalization still runs the copy path when the tracer produced a Line.

Whole and Trim retain their Region-hit behavior. All three modes accept typed Pure and Vert siblings; the current Paint child is the explicit target. The ALL predicate counts every Paint child, including hidden ones, and excludes Line children. Independent Vert topology and Pure Line ownership stay intact; outlined Border Models remain protected from materialization. Destructive ownership, metadata, output-consumer and resource checks still apply to the complete candidate.

Static authority is PaintMan 6.6.0 `53B9B0`, `5DBAD0`, `5C9860`, `5DB770`, and `5D8430`; the exported ASM ranges are 518344 onward, 786334–786758, 756042–756274, and 781030–781115. These establish the recovered call path, not original execution or pixel goldens.

## 5. Admission, damage, and publication

Before capturing a candidate, the adapter validates the settings, target, raw scope, mask dimensions and density, wire, the complete target Layer metadata, and the Document metadata profile that its renderer supports (owner opacity 100 with mode 1, zero Paint positions). It reserves the mask's dense word storage, block ownership bytes, and metadata, and bills the full mask word scan to the work ledger. One ledger then flows through the private mutation, and the encoded output is certified through the actual Document consumer before publication: normal stored Line costs for an ordinary owner, mixed Paint costs when any Line remains, or the independent Face-only Paint costs otherwise (see the [Vector Tool Output Contract](vector-tool-output-contract.md#7-output-admission)). Hidden siblings participate. An output the renderer cannot draw (for example a Face-only Paint result whose elliptic gradient overflows Float32 over the whole owner) rejects with the source unchanged.

On the grouped Region route, release admission and gesture admission both run a borrowed graph scan right after the wire and child-count gates, before any Layer or `DocumentData` copy, TempPen geometry, or mask bitmap. The scan reads the owner and child wire in place, counts live records in all twelve vector pools and serialized geometry, Border, and vector-child reference occurrences (including duplicates), and charges each framing step to the operation's work ledger with a stop poll. Invalid counts, truncated lists, cancellation and counter overflow stop the scan before copying. A successful scan allocates nothing; a rejection may allocate its short diagnostic message. The scan bounds framing and resources only; record identities, reciprocity, and material semantics stay with the typed decoder. The 1x Line and Vert-Line profiles keep their existing wire and metadata gates without this scan.

`immediate_dirty` and `context_dirty` are raw 16x rectangles. `dirty` is the half-open owner-pixel coverage of `context_dirty`; `document_damage` adds the layer origin. The native host refresh inflation is not applied.

`execute_vector_eraser` rejects active floating, transform, Frame Move, and Vanishing Point sessions, prepares the admitted `DocumentData`, and publishes it through `Document::transact` with `PreserveCurrent`. It never clones existing Revision data; the live, captured, prepared, and rollback snapshots are included in the checked storage total before copying. A stop request is polled at callback entry, after the transaction's rollback copy and before the prepared data moves in. Failure and cancellation publish nothing and keep the source, runtime $H$, generations, selection, and Redo branch.

| Route and outcome | Publication |
|---|---|
| Line route, at least one Line hit | One `PreserveCurrent` history item |
| Grouped Region route, positive raw `context_dirty` | One `PreserveCurrent` history item, also when `performed` is false (native `53B9B0` history gate) |
| Grouped Region route, empty `context_dirty`, storage changed | `Document::publish_prepared_without_history`; Undo and Redo are kept |
| Miss, failure, cancellation, stale target | Nothing |

The grouped route also captures the state generation and the current layer and plane before copying and rejects a change before publication and inside the transaction callback. When a current-target change arrives while the transaction copies its rollback snapshot, the adapter moves the actual live `DocumentData` aside (`noexcept`, without another snapshot), lets the transaction roll back, and moves the live state back, so the newer current owner survives and no history or Redo is consumed.


Grouped publication preserves the native positive-context history gate, but expands only the typed history scope by the saved bounds of actually changed Model records. This keeps Undo references valid when materialization deletes geometry outside the reported converter context; it does not change the returned damage or generic partial-history collector.

## 6. Gesture producer

`prepare_vector_eraser_stroke` reproduces the native complex ERAS gesture (`53B6C0`/`53B9B0`) for both brush patterns. `EraserSettings::pattern_raw` 0 selects Square, which native code maps to internal TempLine mode 1; `pattern_raw` 1 selects Circle (internal mode 0). Other pattern values, and modes outside 0 to 2, reject before any work.

1. **Mapping.** Samples map in order from continuous view coordinates to owner-local raw 16x units through `NativePointMap` and the drawable origin; the owner origin is subtracted, so a nonzero owner origin is supported. The first sample begins the stroke and the last releases it; one sample is a click.
2. **Radius.** Pixel width stores `F32(px * 8)`; physical width stores `F32(b64(b64(DPI * 16) * mm) * 0.01968503937007874)`. View-scale sync multiplies by `4096 / zoom`, and Alt multiplies by 0.25. The result must be positive and within $134{,}217{,}727$.
3. **Sampling.** Accuracy 4 and maximum perpendicular 96 (multiplied by `4096 / zoom` below zoom 4096), averaging the newest five raw integer points with signed truncating division and the pressures as a Float32 mean. With pressure on, begin and move use the remapped sample and release uses 0; with pressure off they use 1. A click whose final point equals the origin moves its final raw x by 2. Release flushes the pending packets and the final main packet before the auxiliary geometry retires.
4. **Geometry.** The producer builds the actual TempPen auxiliary and main geometry with ordered per-consume clear, main, preview, and terminal-main actions, so auxiliary allocator lifecycles are not collapsed. Width materialization follows `5CB2B0`. A new width node is appended only when its parameter is strictly greater than the current tail node's (`545A40`); an equal or earlier parameter returns without allocating a node, charging a reference, or changing a scale. The rule applies to node construction only: saved width chains are neither sorted nor deduplicated, and the final-tail parameter overwrite (`5CB40E`) is unchanged. The vector Brush builds its size-pressure Temp Line with the same constructor.
5. **Mask.** The actual TempPen main Line, its traced bounds, and the floor-projected trace clip feed one of two native renderers, chosen by `5414F0`: Square goes to `540B90` (section 8), Circle to the 1x Circle stored-Line mask (section 7). The mask carries `mask_scale` 1 and the traced bounds. A Paint child of Paint212 uses the grouped 4x profiles of section 8.1 instead and carries `mask_scale` 4. A Select208 Paint child retains the 1x profile, including the captured Circle minimum-width preference and Square's NULL scalar.

The Circle renderer receives `VectorEraserStrokeView::minimum_width_on` as the captured global preference (`globalPrefInfo+98`, read by `5E0340`). Square calls `540B90` with a NULL pressure scalar, so the global minimum preference does not reach it; the flag changes nothing for Square. On the grouped 4x route neither pattern reads the flag: Circle uses its forced raw 9.6 floor and Square its mask-radius clamp (section 8.1).

Preparation changes no document. Invalid input, resource limits, and cancellation throw before a value is returned.

`execute_vector_eraser_stroke` runs one preparation and one release transaction; preview events neither publish nor add history. Document selection states 2, 3, and 4 clean the actual tool mask, Square or Circle, before release with the actual selection backing (`5E8860`/`5E8700`): bitmap bits outside the saved logical bounds still count, a rectangle without a bitmap is synthesized from its bounds clipped to the carrier, and the target-owner minus selection-owner origin applies once. States 0 and 1 bypass the cleanup, even with dormant bitmap metadata. On the grouped route, both densities follow the original clipped transfer: same-DPI Select uses `5E8860`/`5E8700` with `5E7120` or `5E7530`, while Paint4x uses `5E7BD0`. With matching document/owner/selection DPI, each zero source pixel clears one destination pixel for Select1x or its mapped 4x4 tile for Paint4x, at `mask_scale * (selectionOrigin - ownerOrigin)`. Only pixels inside the trace working rectangle and the selection's physical carrier are visited; pixels outside that carrier or working rectangle stay untouched, and set bits outside the saved logical bounds still count. Afterwards each allocated 256x256 block of the mapped working area that holds no set bit is released, even when the working rectangle misses the source carrier; a partial block at the logical edge is scanned only over its actual extent, as SDK `GetBlockArea(..., 0)` does. Ordinary1x uses the same clipped-transfer rule. For mixed DPI, the integer replication factor is `trunc(bitmapDPI/selectionDPI)`; lower destination DPI skips cleanup. See the [coordinate contract](vector-coordinate-topology-contract.md#selection-and-gesture-carriers) for fresh Temp placement, actual DPI, clip arithmetic and the independent cleanup factor. Selection storage that stays held and preparation work already spent carry into the release ledger; the brush mask and the Document snapshots are charged once by the release. On the grouped route, `execute_vector_eraser_stroke` passes its initial gesture admission, including the graph-scan work already spent, into preparation instead of admitting the source again; the release admission then runs its own scan. The grouped gesture captures the state and selection generations and the current layer and plane after that initial admission, and rejects a change found before or after preparation.

The supported gesture domain is one active ordinary Vert-Line plane, Paint pure-Line plane, or Paint child of a Paint `0x21200000` or Select `0x20800000` owner in Point, Whole or Trim mode (section 4.4), at finite positive owner DPI with native16 children; the ordinary carrier uses the fresh Temp dimensions and the Paint carrier uses four times owner dimensions; see the [coordinate contract](vector-coordinate-topology-contract.md#selection-and-gesture-carriers). Both patterns and both minimum-width preference states are admitted. The release consumer treats a Square mask like a Circle mask: the packet's `mask` presence selects the masked scope.

## 7. 1x Circle stored-Line mask

`render_stored_line_circle_mask_1x` is the private renderer leaf for the gesture mask (native `62E820` with `6453C0`, `541250`/`5414F0`, `53FB60`, and `62D220`):

| Property | Value |
|---|---|
| Context | depth 1, base scale 16, oversample 1, zero origin, actual fresh Temp dimensions and DPI |
| Order | LC occurrences in reverse; Model and SC span order unchanged |
| Clip | Caller raw dirty projected `floor(edge / 16)`, left/top `-1`, right/bottom `+1`; drawing inflates by 2 more before intersecting the offscreen |
| Bits | Alpha WORD 0 clears; every nonzero alpha sets |
| Clear | Per block before drawing: an absent handle is skipped, a fully covered physical 256x256 block releases its handle, and a partially covered block clears its half-open bits and stays allocated |
| Minimum width | `BitCircleMaskOptions::minimum_width` carries the global preference, not a style multiplier; off by default (section 7.1) |

It shares the stored-Line preparation, saved LC/MC gates, body and CP generation, point routing, span and cursor writers, and the direct bit writer with the 4x one-bit profile described in the [Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md#46-one-bit-stored-line-masks). Backing, block metadata, boundary writes, and clear-handle work are prepaid; cancellation is polled right after the mask allocation.

### 7.1 Minimum-width preference

With `minimum_width` on, the renderer enables the native `+634`/`+638` width floor that `5E0340` stores. The threshold is a Float32 store of the binary64 product of the actual context base scale and the Float32 constant at `9DE758`. At the ordinary base scale of 16:

$$
T = \mathrm{f32}\bigl(16 \times \mathrm{f32}(0.6)\bigr) = 9.6000003814697265625 \quad (\texttt{0x4119999a}).
$$

```cpp
// 9DE758 holds f32(0.6) = 0.60000002f; the binary64 product is stored once as Float32.
const float threshold = float(16.0 * double(0.60000002f));   // raw 16x units, 0x4119999a
```

The floor is transient. It never rewrites the archived width, the original Scale nodes, the saved CPs, or the source graph, and each width consumer applies it differently:

| Consumer | Width used |
|---|---|
| Effective base | $\max(H, T)$, where $H$ is the original LC half-width; clamped before any pressure multiplication |
| Cap, body, and end samples (`5A4320`, `5A7080`) | `F32(effective_base * pressure)`, then clamped to $T$ again |
| Deferred radius | `effective_base * max(original scale)`, without the second clamp |
| No-point fallback test (`5DD880`) | Compares the dimensions with twice the effective base |
| Analytic no-point width (`5A5030`) | `effective_base * original pressure`, without the second clamp, so a zero pressure stays zero here |
| SC admission gate (`5A53F0`), fallback box, explicit CP emitters | The original $H$, nodes, and CP points |

The cached LC and MC gates also stay original. A Line whose original saved gates miss the clip therefore stays undrawn even when the effective width would reach it. Color and byte callers keep the default off state. The Polyline Paint 4x mask applies the same consumer rules with threshold $\mathrm{f32}(\mathrm{baseScale} \times \mathrm{f32}(0.6))$ (`0x4019999a` at base scale 4) when its captured option is on; see the [Vector Tool Output Contract](vector-tool-output-contract.md#4-polyline).

## 8. 1x Square stored-Line mask

`render_stored_line_square_mask_1x` (private, `src/vector/render/vector_square_mask_render.hpp`) is the Square gesture renderer: native `5414F0` -> `540B90` with a fresh brush style from `540AC0` (hardness 100, spacing 1, type 0 Square, size pressure on, density pressure off) and a NULL pressure scalar. It returns the packed logical bits and the native 256x256 block presence of a depth-1 offscreen.

```cpp
BitLineMask render_stored_line_square_mask_1x(const StoredLinePlane& source,
    const VectorRenderContext& context,       // depth 1, base 16, oversample 1, zero origin, owner DPI
    StoredLineCacheCosts previous = {}, std::stop_token = {});
```

| Property | Value |
|---|---|
| Order | LCs walk head-forward; Model and SC span order unchanged |
| Gates | Saved LC and MC gates, then an analytic SC gate from the span hull expanded by `trunc(H * max scale) + 1`, extended by saved CP points; CPs draw no Square decoration |
| Sampling | Fixed linear spans use both endpoints; pressure linear spans sample at each saved width node. A quadratic samples `max(2, trunc(L / step)) + 1` times, where $L$ is the four-chord length and `step = trunc(DPI * 16 * (1 / 31.75))`, which must be at least 1; samples round raw coordinates with `trunc(x + 0.5)` |
| Pressure | Saved effective Float32 nodes; one cursor per quadratic SC advances monotonically with the native strict `t > next` comparison (`5A6001`/`5A60A0`) |
| Path | Inclusive Bresenham between pixel-truncated samples with linear pressure progression; distance, last-stamp, and stamp-count state continue across SCs of one LC and reset per LC |
| Spacing | A stamp is emitted when the LC has no stamp yet, or when `diameter * pressure * 0.01` does not exceed the distance since the last stamp rounded by the native `rtDouble2Int` (fraction rounded to three decimals, then strictly greater than 0.5 rounds up) |
| Stamp | Square of side `max(1, trunc(2 * F32(radius * pressure)))`, half-open, centered by `side >> 1`; `radius = H / 16`. Zero width still writes a 1-pixel stamp |
| Clip | Offscreen `GetRect` intersected with the trace clip, without Circle's 2-pixel draw inflation. When the SDK `IntersectRect` fails (disjoint or degenerate trace), `540B90` ignores the failure and the destination keeps the physical `GetRect` |
| Clear | One `ClrRect` per context before drawing: absent blocks stay absent, fully covered padded 256x256 blocks release, partially covered blocks clear their bits and keep their handle; the clear allocates nothing |
| Bits | SDK `RectFill` with caller-supplied black ink sets bits; saved LC Color64 and its alpha are ignored. The last-pixel cursor move can allocate a blank neighbor block |

The renderer runs the whole plan once without output to check storage, work and sample counts for overflow, then allocates the bitmap and repeats the walk. Stop requests poll before allocation, during the clear, and during the walk; a stop after allocation discards the private candidate.

### 8.1 Grouped 4x masks

A Paint-child gesture on Paint212 renders a true 4x brush mask from the original raw 16x TempPen geometry, pressure, and CPs; it neither scales the geometry nor supersamples a 1x mask. The context is a depth-1 offscreen of 4 times the owner width, height, and DPI, raw scale `b64(b64(documentDPI/bitmapDPI)*16)` (4 at matching document/owner DPI), oversample 1, and zero origin; the traced owner-local bounds are multiplied by 4. The tool checks the scaled carrier dimensions, pixel count and backing size before the TempPen, bitmap, or Document copies.

| Pattern | Renderer | Rule |
|---|---|---|
| Square | `render_stored_line_square_eraser_mask_4x` (private; `53B9B0` -> `537420`) | The section 8 sampler and walker at the actual context raw scale, with a nonnull pressure scalar of 2: each stamp's mask-pixel half-radius is `max(2, F32(radius * pressure))`, clamped after pressure. Spacing still uses the original unclamped diameter (`5379A0`). One clear per context; no Circle 2-pixel draw inflation. A failed SDK `IntersectRect` keeps the physical `GetRect`, as in section 8 |
| Circle | `render_stored_line_circle_eraser_mask_4x` (private; `62EFA0`) | The 4x `BitMask` engine of the [Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md#46-one-bit-stored-line-masks) in forward LC order, with the `+634`/`+638` width floor forced to raw Float32 bits `0x4119999a` (9.6000003814697265625), independently of the captured global minimum preference. The global 4x minimum (raw 2.4) and the 1x profiles are unchanged. When the physical intersection fails, the renderer draws nothing; it does not copy the Square fallback |

The vector Brush reuses the section 8 sampler and walker for its configured 4x pattern mask (interval 1 to 1000, hard Circle or Square dabs, fixed or size-pressure width); see the [Vector Brush Contract](vector-brush-contract.md#4-pattern-mask). The Eraser renderers above keep their own spacing and are unchanged by it.

## 9. Command line

```sh
build/macos-arm64/paintman_process input.cel erased.cel vector-erase-whole --erase-rect 8 8 16 16
build/macos-arm64/paintman_process input.cel trimmed.cel vector-erase-trim --erase-rect 20 4 4 4 --layer 0 --plane 1
build/macos-arm64/paintman_process input.cel stroked.cel vector-erase-stroke --erase-mode whole --pattern 0 \
  --pen-px 4 --pressure-on 1 --erase-sample 0 8 .2 --erase-sample 16 8 .6 --erase-sample 32 8 1
build/macos-arm64/paintman_process input.cel thin.cel vector-erase-stroke --erase-mode trim --pattern 1 \
  --pen-mm 0.05 --minimum-width-on 1 --selection-all --erase-sample 4 8 1 --erase-sample 40 8 1
```

`vector-erase-point`, `vector-erase-whole`, and `vector-erase-trim` run the release packet with an owner-pixel rectangle. Paint edits rebuild the adjacent Regions. A rectangle packet has no mask, so these commands reject a Paint-child target: the grouped Region route needs the actual owner-specific TempPen mask (Paint4x or Select1x) and is reached through `vector-erase-stroke --erase-mode point`, `--erase-mode whole`, or `--erase-mode trim`. The CLI never substitutes a filled rectangle for the `540B90` mask.

`vector-erase-stroke` runs `execute_vector_eraser_stroke` with one preparation and one release transaction:

| Option | Meaning | Default |
|---|---|---|
| `--erase-sample x y pressure` | Repeatable, kept in order; finite document-pixel coordinates at the identity view, pressure 0 to 1; at most 65,530. The first sample begins and the last releases | Required |
| `--erase-mode point\|whole\|trim` | `vector_eraser_type` 0, 1, 2 | `point` |
| `--pattern 0\|1` | Square or Circle | Circle (`EraserSettings` default) |
| `--pen-px` / `--pen-mm` | Pixel or physical width; `--pen-mm` or `--units mm` selects physical width, and conflicting options reject | 30 px |
| `--pressure-on 0\|1` | Pressure taper | Off |
| `--minimum-width-on 0\|1` | Global minimum-width preference; affects Circle only | Off |
| `--selection x y width height`, `--selection-all` | Document-pixel selection set before the session captures it | None |
| `--layer`, `--plane` | Target owner and plane; target metadata is preserved | Current |

All `vector-erase-*` commands print `performed`, `storage_changed`, `history_recorded`, `erased_lines`, and `erased_faces` as JSON; the two counters are independent. Unsupported patterns, modes, or pressure flags and invalid samples reject before any output is written.

## 10. Limitations and non-goals

- The grouped Region route covers Point, Whole and Trim on a single current Paint `0x21200000` or Select `0x20800000` owner with typed Paint, Pure-Line or Vert-Line children and a fresh carrier at depth 32 or 64. Raster or extension children, maskless rectangle packets on Paint children, unknown legacy Temp graphs or event histories, multi-owner mutation, arbitrary affine gesture transforms, pointer events, and the interactive UI preview are not implemented.
- A storage-equal grouped run with a positive context and a strictly $H$-only change with an empty context are handled by the publication gate but have no natural fixture in the bounded domain; the tests cover a geometry and $H$ change with an empty context, and a false delete result with a positive context.
- The Square renderer covers only the fresh native brush style (hardness 100, spacing 1, NULL scalar). It is not a general Square brush SDK, and mutable drawing preferences or other styles are not modeled. Its output reproduces logical bits and block presence, not the SDK's native wire layout.
- Ordinary pure-Line and Paint Vert-Line backing preludes, missing side ownership, a null side Region setup, and raster sibling fan-out are outside the admitted targets; their native behavior is not asserted.
- Mixed DPI and multi-plane gestures reject.
- See [resource accounting](resource-accounting-contract.md) for the limits of graph fields, derived dimensions and scratch storage.
- Evidence is static PaintMan 6.6.0 assembly plus macOS executable contracts. Arithmetic uses explicit PC53 binary64 and Float32 stores with contraction disabled; exceptional x87 control states, Windows runtime pixels, and native runtime parity are not verified.

## 11. Validation and evidence

The vector Eraser, Point/Trim, Eraser admission, Eraser stroke, grouped Region Eraser, bit-mask render, Square mask render, and production CLI suites cover the three modes on both owner lanes, all admitted aliases, depths 32 and 64, forward and reverse selectors, native insert-before order, peer and duplicate LOCATION records, 1x and 4x masks, equal-material Region dissolution, unsupported gradient outputs, hidden siblings, sparse large Paint owners, full baseline mask pixels, pressure taper, Square and Circle masks on fixed, pressure, subpixel, physical-width, view-scale, Alt, negative, and nonzero-origin strokes, the exact Square corner hit that Circle misses, minimum-width off versus on (an $H = 2$ Line at 144 DPI that only the minimum-width Circle erases), Square sampling and Bresenham literals, the failed-intersection clip fallback, clear-once block lifecycle, selection cleanup, complete CEL reopen and RGBA, Undo/Redo, allocation-failure sweeps, and cancellation during the rollback copy. The grouped suite runs its public release, producer, selection, history, cancellation, resource, stale-target and five-entry borrowed-admission contracts for both Paint212 and Select208, once for Whole and once for Trim, with expected CEL built from an explicit schema fixture and literal Face, list, and $H$ changes. It adds complete CEL reopen, RGBA, and Undo/Redo fixtures at depths 32 and 64 on both Paint aliases, hidden-Paint ALL counting next to an unrelated raster layer, selection states 0 to 4 with nonzero origins, stray bits, and physical backing outside the carrier, fixed pressure on both owners, plus zero pressure, independence from the global minimum, physical width, view scale, and Alt on Paint212, pre-copy carrier, wire, metadata, and domain gates, the borrowed graph scan on the five public entries (release apply and execute, gesture prepare, apply, and execute), malformed and truncated lists, stop and allocation failure during the candidate and rollback, a stale current owner during the rollback copy, combined prepared-resource rejection, and the false-delete materializer cases with empty and positive contexts. Independent Select1x fixtures additionally check every Square/Circle mask pixel, captured Circle minimum off/on and its genuine empty-mask outcome, working/carrier clipping, negative origins, stray bits, empty-block optimization, and current/selection changes during preparation. Both Paint aliases at depths 32 and 64 have complete CEL, RGBA and Undo/Redo checks. The production CLI suite runs both owners and aliases through grouped Whole/Trim stroke patterns with minimum preference 0 and 1 and selection cleanup from their actual native-density gestures, and rejects grouped rectangle requests in all three modes while keeping the source bytes and an existing destination. The Eraser stroke suite also feeds the shared Temp constructor a packet sequence that repeats a width parameter and checks that only the strictly increasing nodes are created. Expected graphs and mask bits are independent literals, the forced Circle and clamped Square bits derived from the assembly; they are macOS functional checks, not original-runtime goldens.

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^paintman_(vector_eraser_tool|vector_eraser_point_trim|vector_eraser_admission|vector_eraser_stroke|vector_eraser_group|vector_bit_mask_render|vector_square_mask_render|document_history|process_cli)_contracts$'
```

Native evidence comes from PaintMan Win32 and eraser tool: `53B9B0`, `53B6C0`, `542890`, `542E80`, `5DA9F0`, `5DB0D0`, `5C7F00`, `5B36E0`, `59C5A0`, `5459F0`, `545800`, `59C4E0`, `5C1E10`, `5D6DB0`, `5D74F0`, `5D7E90`, `5D85B0`, `5D8C80`, `5D0D30`, `5B7760`, `5C9E30`, `5CCD20`, `5CC690`, `5CB2B0`, `5CA790`, `5CA950`, `5E8860`, `5E8700`, `62E820`, `5414F0`, `540B90`, `540AC0`, `537240`, `5E0340`, `5A4320`, `5A7080`, `5A53F0`, `5DD880`, and `5A5030`, with the rcwCmn `RCVOffscreen::ClrRect`, `RectFill`, and `IntersectRect` routes and the rtwUtl `rtDouble2Int` export. The grouped route adds `5DBAD0`, `5DB770`, `5DA0B0`, `5C7F90`, `5E7BD0`, `62EFA0`, `537420`, `5379A0`, and `597670`, with the rcwCmn `GetBlockArea` and `OptimizeBlock` routes. The implementation is in `include/retas/vector_eraser_tool.hpp`, `include/retas/vector_eraser_stroke.hpp`, `src/tools/vector/vector_eraser_tool.cpp`, `src/tools/vector/vector_eraser_point_trim.cpp`, `src/tools/vector/vector_eraser_group.cpp`, `src/tools/vector/vector_eraser_stroke.cpp`, `src/vector/vector_paint_graph_input.hpp`, `src/vector/render/vector_render.cpp`, `src/vector/render/vector_square_mask_render.cpp`, `src/vector/render/vector_region_stencil.cpp`, and `src/cli/process.cpp`.

Select208 static evidence is PaintMan 6.6.0 x86 PaintMan Win32: query `53AEC0` (517144–517184), target capture `53B6C0` (518074–518220), exact Paint212-only 4x branch (518599–518677), grouped release (518788–518909), Border/Region traversal `5DBAD0` (786763–786845), and same-DPI cleanup `5E7120`/`5E7530` (806010–806943). Select uses its real Border and material pools; the extension adds no public layout or CEL/PFF schema. Original runtime, UI, pen, mouse-control, Windows and device execution remain unrun.

For the 2026-10-24 Select208 extension, the named macOS arm64 build succeeded. Nine focused CTest entries passed on the first run: Brush 3,347,562 checks, Eraser admission 1,725, stroke 1,707, Square mask 65, bit mask 96, Point/Trim 566, release tool 211, Document history 6,018, and production CLI 670,248 (100.75 seconds). The grouped entry initially rejected a new test fixture whose 4x4 selection mask omitted its explicit carrier size; after fixing that fixture, the exact grouped CTest passed 1,655 checks in 3.48 seconds. The nine unchanged passing suites were not repeated. No original runtime, UI, pen, mouse-control, Windows or device validation was run.

## Stylos drawing planes

The Stylos canvas and the `stylos-erase` CLI apply one gesture to the captured children of a drawing or correction layer. The two eraser presets have independent width, pressure, shape, scale synchronization and erase mode. Repeating E cycles the preset.

An 8 px Square Whole gesture on a 3900 × 2000 production DGA removed the intended line from the active child with all eleven marked children enabled. The layer went from 1,286 lines to 1,285. Reopening the saved drawing preserved the resulting geometry and bytes. The edit changed 628 full-page pixels. Undo reproduced the original pixels and Redo reproduced the saved pixels. The five required plane items ran in reverse order for Undo and forward order for Redo, including the color transfer on later planes missed by the mask. The temporary mask and the release share the work budget. The VecDraw binder verifies the encoded candidate after the display callback and retains the independent history item for each required child.

The same six input samples were also applied in Point and Trim modes with all eleven marks. Point changed 509 pixels and Trim changed 614. Both saved and reopened with the release image intact. Each mode restored the complete original page on Undo and reproduced the edited page on Redo, with zero pixel differences in either comparison.

A longer stroke on the same child erased two lines, one containing 31 models and 78 subcurves. The page changed by 800 pixels. The six pools matched the source after Undo and the edit after Redo. VecDraw appends restored ROI members to the child list. Restacking those lines changed four pixels after Undo and one after Redo by one channel level. An independent run of the previous sequential item implementation produced byte-identical DGA files at all four stages. Restoring just the earlier LC order removed the pixel differences. This comparison used the rebuild; original application pixel captures remain open.

The drawing eraser captures ruler and Guide/Grid requests at press. Win32 `537570` and i386 Mac `21C1D0` pass them to the same temporary stroke controller as the pen. Circle and Square use the captured constraint for the held mask and release. Point, Whole and Trim select how to apply the finished mask. For example, a one-pixel Whole eraser dragged five pixels from an existing stroke can erase that stroke when a horizontal guide coincides with it. [Ruler and guide sampling](stylos-vector-pen.md#rulers-guides-and-grid) · [Canvas eraser test](../tests/layer_plane_ui_contracts.cpp)

| Win32 entry | Recovered behavior |
|---|---|
| `0x536AA0` | Dispatches preset, shape, mode, pressure, scale synchronization and width shortcuts. The mode cycle is Point → Trim → Whole. |
| `0x5385B0 → 0x537570` | Captures children in stored order. Ordinary mode includes marked visible children whose busy byte differs from one. Opacity mode four chooses the current child alone. |
| `0x538740 → 0x537860` | Finishes one sampled mask. The Square tip stamps at 15% of its diameter and redraws the surviving main line into the original 1× backing. Selection states two through four clip the mask at release. Point cuts the stroke at the mask, Trim extends removal to intersections or endpoints, and Whole removes the hit line. |
| `0x5D4560`, `0x5D3970` | Applies the geometry operation to each captured Vert-Line child. Each child sees changes from preceding children. |
| `0x44DB70`, `0x44F410`, `0x61C670` | Positive cumulative damage binds each remaining child's history, including a later miss. One Undo reverses the gesture. A zero-area edit retains the previous history peer. Display damage extends two pixels beyond the converted rectangle. |

The current canvas handles ordinary Vert-Line children. While held, the eraser redraws the three temporary lines as a 1-bit circle or square mask. The ordinary eraser view uses `0x63E3B0 → 0x60EB20` to place it in front of the entire stack at full density. `0x45F4A0` uses black for active opacity mode four, then the transparent-view swatch, then the highest visible background owner. The default is white. A marked 8× binary Detail child shares the stroke and undo group with the drawing’s vector children. [Detail plane transfer and original saves](stylos-vector-pen.md#erasing-a-raster-detail-plane-and-vector-lines-together) Stylos backend · [Gesture tests](../tests/vector_eraser_stroke_contracts.cpp)


### Square stamp spacing on drawings

The drawing eraser uses 15% of the pressure-scaled diameter as the distance between square stamps. Win32 `5337B0` multiplies the diameter and pressure before storing the final double-precision spacing. It rounds the distance travelled since the last stamp using `rtDouble2Int`. Mac i386 `4C5520` rounds the diameter times pressure to single precision before applying the interval. It compares against the distance rounded by `826860`, which adds one half and truncates nonnegative distances. The held preview and the final mask use the same host profile.

With a 100 px tip following the pixel centers (80, 80), (61, 69) and (66, 75), the candidate distance at the endpoint is approximately 14.50041055 px. Both profiles stamp at (80, 80) and (67, 72). Mac reaches the 15 px threshold at (66, 75), adding 139 mask pixels. A second boundary occurs with a 25 px tip and mapped pressure `0.8f`. Mac rounds their product to 20 before calculating a spacing of 3 px. Win32 obtains a spacing just above 3 px. On a short horizontal stroke from (20, 32) to (23, 32), the Mac Whole eraser deletes a vertical line at x=31. Win32 keeps it. [Mask, preview and history tests](../tests/vector_eraser_stroke_contracts.cpp)

### Drawing mask edges and Trim intersections

An ordinary drawing uses the platform's integer curve coordinates when deciding whether a binary mask hits a line. For a masked Point edit, the first pair of retained vertices can therefore lie at different positions on Win32 and Mac i386. Successive cuts on one source SC use a parameter relative to the surviving subcurve. In Trim mode an intersecting neighbor supplies the cutting parameter on the source. Both hosts use mode 0 without scaling the coordinates. Mac rounds the multiplication and addition separately when mapping the intersection back to the source parameter. It can produce a different saved control even when the intersection lies in the same document pixel. [Point and Trim contracts](../tests/vector_eraser_point_trim_contracts.cpp)

### Coincident control at a cut

If a quadratic control coincides with its cut endpoint, the release still chooses each crosspoint lane from its hint. Win32 `5ADA80` and Mac i386 `1F98A0` assign a 90° heading to the zero direction. For kind 3 the Win32 conversion produces an anchor at the endpoint. The Mac conversion supplies the 32-bit integer-indefinite offset before the center addition. For kind 1 the native quadratic inverse can supply its repeated root. A linear inverse misses and takes the opposite endpoint parameter. A companion lane with an active trim can further limit that parameter.

On the quadratic with raw start `(16,0)`, control `(16,68)`, end `(16,41)` and mask pixels `(0,3)` and `(1,3)`, both profiles save a single surviving head. The Win32 head ends with two kind-3 anchors at `(16,48)`. The Mac head ends with two kind-1 lanes at parameter 1, with anchors at `(22,48)` and `(7,47)`. The saved crosspoint has fourteen 32-bit words. [Point release and replay](../tests/vector_eraser_point_trim_contracts.cpp) · [Endpoint records](../tests/vector_edit_profile_contracts.cpp)

### Drawing width knots at a cut

A split allocates fresh width nodes for both surviving spans. At parameter zero the leading span receives a constant two-node profile, and the trailing span copies the source. At parameter one the trailing span receives two nodes at the seam width. For interior cuts Win32 stores binary32 reciprocals before rescaling the parameters. Mac i386 divides in binary32 and rounds each product and sum during interpolation. A saved linear span with one width node uses its scale at both caps. A nondegenerate quadratic requires a second node for interpolation.

Point and Trim were exercised on a seven-node production curve and beside a subcurve with coincident endpoint coordinates and distinct vertex identities. After each edit, the live six-pool records agreed with the reopened records. Undo restored the original record IDs and payloads, and Redo restored the edited records. Allocation high-water marks may differ after Undo.
