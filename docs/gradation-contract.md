# GRAD Core Contract

This document specifies the bounded headless GRAD path from typed preferences and owner-local geometry to a CEL edit. On raster targets the core samples pixels, projects the selection, applies Add composition, and publishes one atomic history item. On native Paint/Select vector targets it writes one persistent Gradation material into the selected Faces instead of pixels (see [Vector Paint targets](#vector-paint-targets)). PaintMan pointer conversion, preview behavior, and native runtime execution remain outside this contract.

## Scope and ownership

`GradationToolSession` borrows a `Document` for its lifetime. It owns a captured document snapshot, the press-time tool settings, the projected selection state, the vector application options and frozen vector selection packet when the target is a Paint child, and the most recent transient axis. `apply_gradation` edits a `DocumentData` directly and does not create history; callers that need undo/redo use the session.

The material is sampled in raw owner-local coordinates, where 16 units equal one pixel. The raster writer builds a copy-on-write candidate and publishes only after validation and cancellation checks complete.

```text
PFF records -> typed settings -> press-time capture
                                      |
raw axis -----------------------------+-> transient update
                                      |
release-time Stops/Add -> validation -> selection projection
                                      |
                            bounded raster candidate
                                      |
                       one history commit or rejection
```

## Public API

```cpp
struct GradationStop {
    std::uint64_t color; // Color64 lanes, low to high: R, G, B, A
    float position;
};

struct GradationToolSettings {
    std::vector<GradationStop> stops;
    std::uint32_t type;
    std::int32_t angle_lock, add, dither_choice;
};

struct GradationAxisPacket {
    std::int32_t start_x, start_y, end_x, end_y; // raw 1/16-pixel units
    float minor_ratio; // Type 2 perpendicular radius / axis radius
};

// Runtime application flags, not a PFF field. Bit 0 selects spatial Regions.
struct GradationVectorOptions { std::uint32_t app_flags{1}; };

struct GradationToolResult {
    bool handled, accepted, performed, cancelled, stale;
    bool storage_changed, history_recorded;
    std::size_t changed_pixels;
    Rect dirty, document_damage, history_dirty;
    std::string error;
};

bool can_apply_gradation(const DocumentData&) noexcept; // raster or Paint/Select vector target

GradationToolResult apply_gradation(
    DocumentData&, const GradationToolSettings&, GradationAxisPacket,
    const std::optional<RasterSelection>& = {}, std::stop_token = {});
GradationToolResult apply_gradation(                     // Paint/Select vector branch
    DocumentData&, const GradationToolSettings&, GradationAxisPacket,
    GradationVectorOptions, const std::optional<FrozenVectorToolSelection>&,
    std::stop_token = {});
FrozenVectorToolSelection prepare_gradation_vector_tool_selection(
    const RegionSelection&, const CommonElement& document,
    double actual_mask_dpi, std::stop_token = {});

GradationToolSession(Document&, GradationToolSettings);
GradationToolSession(Document&, GradationToolSettings, GradationVectorOptions);
GradationToolSession(Document&, GradationToolSettings,
                     FrozenVectorToolSelection, GradationVectorOptions = {});
GradationToolResult update(GradationAxisPacket, std::stop_token = {});
GradationToolResult finish(const GradationToolSettings& release_provider,
                           std::stop_token = {});
void cancel() noexcept;
```

The default settings contain two stops: opaque black at position `0` and opaque white at `1`, Type 1, Add 1, DitherChoice 0, and AngleLock 0. The session captures Type, DitherChoice, and AngleLock at construction. `finish(release_provider)` reads the live stop list and Add value from the release provider while retaining those captured fields. The overload `finish(stop)` uses the captured provider for all fields.

The session borrows the release provider by const reference and validates its stop metadata before making any owned copy of the stop list: the count must be 1 to `gradation_max_stops`, and every position must be finite and nondecreasing. A raster target also checks Add 0/1 at this point; a vector target skips that check because vector Add is dormant. After admission the session builds one provider from a single copy of the validated live stops, the live Add, and the captured Type, AngleLock, and DitherChoice; it does not copy the press-time stops. On a vector target, the direct `apply_gradation` calls (the four-argument form and the explicit-options overload) run the same count, finite, and order checks on the borrowed settings before their sampling copy. An oversized, nonfinite, or unordered stop list therefore rejects without allocating an owned stop vector, and the caller's settings, the document, the selection, the generations, and the Undo/Redo stacks stay unchanged.

`update` records geometry without painting or creating history. A successful `finish` publishes at most one history item; `storage_changed` and `history_recorded` report the two publication channels separately, and a raster edit sets both together with `performed`. It rechecks document and selection generations, floating-selection state, active target identity, tile contents, and captured metadata before publication. Captured `Length` fields compare their raw IEEE binary64 bits, so identical NaN payloads remain valid while a payload or signed-zero change makes the session stale. A mismatch returns stale; cancellation and all other failures leave the original document unchanged.

## Sampling and Color64 lanes

Stops must be nonempty, finite, and nondecreasing in position. Positions outside `[0, 1]` and duplicate positions are retained. A single stop produces a constant color. The sampler clamps to the first or last stop outside the range. For an interior parameter it uses the first upper stop whose position is not below the parameter, preserving duplicate-stop order.

Color64 is interpreted as four 16-bit lanes, from least to most significant: red, green, blue, alpha. Each lane is interpolated with a 65536 scale and integer truncation. A 64-bit target receives all four words. A 32-bit target receives each word's high byte expanded to the core's canonical byte lane representation.

Type 1 projects a sample onto the axis. A collapsed axis yields parameter zero. Let `D` be the squared axis length. When `D >= INT_MAX`, the core uses a full binary64 dot product and squared-length denominator. For smaller `D`, the native signed-DWORD dot operation still saturates its numerator to `[-INT_MAX, INT_MAX]`; it does not switch to the full-precision path merely because the dot product saturates. Raw coordinate differences outside the admitted nonwrapping signed-DWORD range reject before raster mutation.

Type 2 evaluates an elliptical radial parameter. If `L` is the axis length and `q` is the stored minor ratio, the inverse radii are `u = 1/L` and `v = 1/(qL)`. The native angle calculation uses float32 degrees constant bits `0x42652EE0`, then multiplies the float32 heading by the binary64 radians constant bits `0x3F91DF46A2529D39`. The rotated X expression is stored as float32 before squaring; the Y expression remains binary64. Type 2 requires a nonzero axis and a finite positive ratio. Type 1 ignores the inactive ratio, including a non-finite value.

DitherChoice values `1` through `3` use the recovered 16 by 16 byte table and coefficient bit patterns `0x37A7C5AC`, `0x38A7C5AC`, and `0x399D4952`. The table phase is selected from the signed raw sample coordinates shifted by four bits, then masked to the low four bits. The signed table offset adjusts the float32 parameter before stop lookup. Choice `0` adds no dither. The core uses binary64 operation barriers and float32 stores; original-runtime trigonometric and floating-point pixel identity has not been measured.

## Selection and raster publication

The session maps the captured selection into the active raster's owner-local coordinates. Selection states use different source data:

| State | Raster extent and coverage |
| --- | --- |
| Cleared | The complete physical selection-carrier rectangle; an older zero-sized carrier uses the documented page-size fallback. |
| FullPlane or Rectangle | The stored rectangle; any attached mask is ignored. |
| Mask or VectorIndicated | The stored bounds and materialized carrier bits. |

A Mask or VectorIndicated selection without a materialized carrier rejects. The core clips the selected rectangle to the raster bounds. A null selection means the full raster.

Add 0 writes gradient pixels only where the selection covers the sample. Add 1 applies the native negative-space composition over the entire stored clipped rectangle. Mask-off positions use transparent-white scratch input, so Add 1 can alter pixels outside the covered mask. The candidate materializes the complete physical tile rectangle before processing and does not prune tiles by alpha. A nonempty rectangle is considered performed and creates one history entry even when its logical pixels are unchanged.

The operation result can include RGB changes hidden beneath zero alpha. Canonical Save then applies native Optimize, which deletes a tile whose logical alpha is entirely zero; the saved file therefore need not contain those hidden samples. See the [Native Storage Optimize Contract](native-storage-contract.md).

Add is a GRAD-specific integer operation, not `Raster::over`. On depth 32, both input colors must use canonical byte-expanded lanes. Depth 64 operates on full 16-bit lanes. Transparent gradient input can still quantize a partially transparent destination by one native lane; this behavior is part of the operation.

## Vector Paint targets

The vector branch reproduces the native VecPaint GRAD release path (`5F3270`/`5F3430`). It writes no pixels: `changed_pixels` stays zero, and the Document compositor draws the new material through the [Vector Paint Contract](vector-paint-contract.md).

```text
press: capture settings, app flags, selection packet, document snapshot budget
        |
release: Stops (Add is dormant) -> choose target Faces
        |
        +-- spatial with packet --> copy selection geometry, use returned Regions
        +-- spatial, no packet  --> every Region with a nonempty outer
        +-- bit 0 clear         --> all such Regions, or marked Faces
        |
one new Gradation + exclusive GradNodes -> replace each target Face material
        |
output admission -> history (positive history damage) | storage-only | nothing
```

### Admission

The native query (`58ADE0`) checks the window blocker, owner visibility and runtime operability (`+0x1C`), and current-child visibility. Its vector-family test admits the Paint-plane group, including `0x22100001` and `0x22100002`; it does not test the owner family or either serialized `Common.flags[2]` marked lane. The runtime gate defaults to 1 and is not a CEL field. The headless adapter assumes an enabled runtime target; window and pointer state are outside this contract.

Select `0x20800000` has a valid public GRAD route. Begin `58D0C0` captures the current child at tool `+0x60`; release `58CB90` passes that child to `5F3430`. The vector branch casts the child to `CVectorPaintPlane` and reads its real owner through `CPlane+0x98`, without a Paint212-only cast or family check. The Select initializer `62C380` creates its Paint child with the actual Select instance as owner and constructs the same Border and material pools. Whole processing `5F3270` and the Gradation setter `59A410` use those owner pools. This is an active query/execute and ownership route, not admission inferred solely from inheritance.

The rebuild admits Paint `0x21200000` and Select `0x20800000` owners with current Paint child `0x22100001` or `0x22100002`, without raster or opaque storage. Both owner and child must be visible; their marked lanes do not affect admission and remain unchanged. Modern bounds additionally require a nonbusy owner and child, a settled Document (no floating selection, floating transform, frame move, or vanishing-point move), a same-DPI owner at depth 32 or 64, and the existing Document consumer checks and snapshot budget used by the vector tool adapters ([Vector Tool Output Contract](vector-tool-output-contract.md#7-output-admission)). The separate current-plane scope marker `Common.flags[3]` still selects the Face-mark branch below. Shape combined targets use the separate branch below.

### Target Faces

Application flag bit 0 is read at release in native `5F3430`. The rebuild captures `GradationVectorOptions` with the session; this immutable capture is a modern ownership boundary, not proof that the native host freezes the flag at press. Axis hit-testing never selects targets.

| `app_flags & 1` | Selection or plane state | Target Faces |
|---|---|---|
| 1 | Cleared (state 0) | Every Region in the Border list whose embedded outer has members (the empty-outer exterior is skipped) |
| 1 | FullPlane, Rectangle, Mask (states 1 to 3) | The Regions returned by the selection copy below |
| 1 | VectorIndicated (state 4) | Requires the frozen-cache constructor with an actual native 208 cache; the default session rejects |
| 0 | Current plane marker `Common.flags[3] == 0` | Every Region with a nonempty outer, as in state 0 |
| 0 | Current plane marker nonzero | Existing Faces of the current plane whose flags contain `0x10000`; no Face is created |

For Region targets, the first Face of the Region on the current plane receives the material; a Region without one receives a new flags-1 Face on that plane. The selection packet uses `prepare_gradation_vector_tool_selection`, which differs from the Shape/Polyline factory only in state 1: native `616950` converts the complete physical selection carrier into a rectangle and ignores the stored state-1 bounds, while the packet keeps the original state-1 snapshot as its source witness. A state-1 packet from the ordinary factory is a bypass packet and rejects. States 2 and 3 match ordinary preparation; state 4 uses `freeze_cached_vector_tool_selection`. See [Selection packets](vector-tool-output-contract.md#6-selection-packets).

The spatial transfer is one selection-to-target copy (`all_copy`): the complete selection geometry is copied into the current owner with an empty plane map, a nonnull returned-selected Region collector, and the pending rerun off. Its cuts become persistent target topology, and the collected Regions receive the material. GRAD has no generated source graph, so the two-copy transfer of Shape and Polyline does not apply. An unavailable (empty) state 2/3 conversion is a no-op.

### Material replacement

When there are targets to process, the worker allocates one new Gradation record (pool 10) and one exclusive GradNode (pool 9) per stop, in stop order, before any old material is released. All target Faces share this parent. The Gradation flags are `Type | dither`, where DitherChoice 1, 2, and 3 store `0x10`, `0x20`, and `0x40`; the axis endpoints, raw Float32 minor-ratio bits, Color64 stops, and raw Float32 positions are stored unchanged. Add is never consumed on this branch (native `5F3430`), so any raw integer Add value is accepted; the raster branch keeps its Add 0/1 validation.

`Integrator::replace_face_gradation` detaches the old material through the existing material-release path, resets the material slot caches, and stores Face flags `(old & 0xFFFFFFF2) | 2`, which keeps the non-material bits. Ownership lists, reciprocal Face lists, and sparse allocator $H$ stay synchronized. An old Gradation or Texture still shared by an untouched Face survives; the last Gradation consumer releases its exclusive GradNodes, and the last Texture consumer removes the Texture from the plane list.

When whole or marked mode finds zero target Faces, the worker still allocates the new parent and its stops and then releases the orphan in forward stop order (native `599800`/`599720`). The live pools return to their previous contents, but runtime high-water marks advance: in an empty pool, two stops leave the GradNode $H$ at 1 while the Gradation $H$ returns to −1. This is a storage-only change: `performed` is false, no history item is recorded, and the existing Undo/Redo stacks survive. A spatial copy that returns no Regions skips material allocation, but its topology cuts may still change storage and own history through the converter damage.

### Damage and publication

`dirty` is the material redraw rectangle: the union of the target Regions' saved outer boxes, converted per edge with lower `trunc(raw / 16)` and upper `1 + trunc(raw / 16)` (native `5F43B5` `__ftol2`). The history context is separate: the spatial converter damage when a selection copy ran, otherwise the material box, united with the single pending materializer's damage when that context is positive. Pending Regions are the visited Regions in whole mode, the returned Regions in spatial mode, and none in marked mode. Native `450C30` pads the raw history box by 16 units; `history_dirty` reports a conservative floor/ceil pixel projection of that padded box, and `document_damage` adds the owner origin. How the native history replay projects this box into pixels is not established.

`finish` stages only the current `DocumentData` and never copies the retained Undo/Redo Revisions:

| Outcome | Publication |
|---|---|
| Positive `history_dirty` | One `PreserveCurrent` history item through a live transaction; the capture is rechecked after the rollback allocation |
| Storage change with empty `history_dirty` | `Document::publish_prepared_without_history`; Undo/Redo unchanged |
| No storage change | Nothing |
| Failure, stale capture, cancellation | Nothing |

`storage_changed` compares the encoded owner and child archives and the runtime vector high-water state with the source. Before publication the candidate passes the actual Document consumer admission, so an output the renderer would refuse rejects atomically.

## Vector Shape targets

`GradationToolSession` and both direct vector calls also accept Shape owner `0x40002000` with current combined child `0x40000002`. This edits existing Shape objects; it does not add a gradient fill option to the SHAP primitive generator. The native query `58ADE0` admits this exact combined family. The fresh Shape factory enables runtime operability, but the loaded-owner initialization route can leave it disabled. The headless adapter assumes an enabled runtime target; this does not establish default loaded-menu availability.

Native `5F3430` takes a separate Shape branch:

1. A zero current-child scope marker (`Common.flags[3]`) returns without material allocation or history. Neither the owner scope nor the owner/child marked lane gates this branch.
2. With nonzero scope, visit the current child's Shape extension list in forward occurrence order. Only Shape flags containing `0x10000` qualify.
3. A NULL Shape Region or a Region with no first Face is skipped. Only the first Face is edited, with no Face creation. A borrowed Region can belong to the independent Border; Region ownership is not an edit gate.
4. For **each occurrence**, allocate a new Gradation and its exclusive stops before detaching the old Face material. Two Shapes borrowing the same Region therefore replace the same Face twice; their materials are not shared or deduplicated. The flags, axis, stops, dormant Add and Face flag rewrite follow the Paint material rules, while allocation/deletion preserves the live sparse cursor and high-water state across the walk.

The application flags, selection state 0 through 4, selection bits and axis location do not choose Shape targets. No spatial selection converter, Paint pending Region materializer or geometry rebuild runs. A supplied frozen Paint selection packet rejects. Selection metadata is retained, and the session rejects a changed selection generation or metadata before publication; ignored mask bits do not participate in target selection.

The modern edit profile requires the edited first Face and its old Gradation/Texture to be owned by the current combined child. This is a safety restriction, not a native rejection: native `598F70` can assign a current-owned material to a peer Face, but subsequent final-consumer release takes the material list from the Face owner and can modify the wrong intrusive list. Untouched ordinary Line/Region borrowing remains supported. The initial graph must also pass the geometry validator's material reciprocal and exclusive-stop checks. An edited Face with duplicate backlinks in its old material rejects: native removal of only the first occurrence would leave an old backlink inconsistent with the new forward pointer, outside the next edit's reciprocal profile. These are modern bounds stronger than the Shape renderer alone.

The current child remains combined `0x40000002`. Siblings may also be Pure Line `0x21110001`/`0x21120001`, Vert-Line `0x21210001`/`0x21220001`, or Paint `0x22100001`/`0x22100002`. Their intrusive lists participate in ownership validation and resource accounting; their stored bytes and suffixes remain unchanged by GRAD. A Shape can borrow a sibling-owned Line. Ordinary siblings are not independent drawing commands in the Shape owner: only combined Shape references contribute pixels, as in native owner draw `626610` and occurrence draw `639980`.

Owner and all child metadata must fit the same-DPI normal32/64 consumer profile: opacity100/mode1, supported zero positions (including unit and reference metadata), bounded positive owner dimensions,16x child DPI and zero child dimensions/depth. The owner and current child must be visible and nonbusy; hidden siblings remain in structural and final consumer admission. The operation checks child counts, section sizes, graph records including Shapes, repeated references, storage and work. Raw count prefixes and current-document snapshot storage are checked before typed graph copies. The encoded candidate passes the actual Shape `decode_vector_shape_geometries`/`shape_output_costs` consumer before publication.

### Shape history and damage

The Shape branch always adds a native `CCelDoItemShape` once nonzero scope is entered, including zero qualifying Faces. That truncates the old Redo branch even when no material bytes change. Static analysis also finds a potential NULL-owner access in native empty-item Undo: the constructor leaves the owner unset until the first actual Shape capture. The rebuild preserves history insertion through `CaptureSourceEdit` for the complete target owner: owner-specific data, live vector state and every physical child participate in content replay. The session separately checks a complete document snapshot before publication. Undo retains current Common metadata and unrelated document state. This is a reconstruction history policy, not equivalence with native per-Shape internal replay.

Mixed sibling editing is a safe reconstruction extension. Native loading `620ED0` and factory `63B280` accept these ordinary child families, and the Shape drawing path safely skips their independent output. Native history preparation `4513A0`, however, visits every physical child, casts it to `CShapePlane` at `451522` and dereferences the result at `451533`/`451581` without a NULL check. An ordinary sibling therefore crosses an unsafe native history boundary even when it is empty. The rebuild's owner content capture supports this graph without that cast; the current-owned Face/material checks remain mandatory to prevent the separate intrusive-list release problem described above.

Accordingly, a nonzero-scope session records exactly one `PreserveCurrent` history item even when `performed` and `storage_changed` are both false. That item supports actual Undo and Redo with identical document bytes. Scope0 records nothing and preserves old Redo. The direct `DocumentData` API never records history. Failure, cancellation or stale source publishes neither data nor history.

For hits, `dirty` and `history_dirty` both use the union of the edited Face Regions' saved outer boxes: lower edges are `trunc(raw/16)` and upper edges are `1+trunc(raw/16)`. There is no Paint raw16 history padding. A saved box `{128,128,385,385}` gives `{8,8,17,17}`; `document_damage` adds the owner origin. Zero hits expose empty damage. Native zero-hit cache refresh and GUI view-coordinate lowering are not modeled by these rectangles.

Shape sessions require stable borrowed objects on one thread; concurrent mutation and raw-value ABA are outside this contract. They freeze the complete source data, including shared raster/original backing, and check it before publication. They use the stop-aware transaction overload and preserve newer live data if allocator reentry changes it during rollback preparation. Existing Undo/Redo payloads are not cloned. No public struct member or CEL/PFF format changes in this addition.

Static source anchors in PaintMan6.6.0 x86 PaintMan Win32: query646710–646764; runtime factory902129–902131 and load initialization2903615–2903623; Shape worker826040–826206; first-Face lookup697516–697532; Face replacement669475–669513; Face-owner release669340–669344; empty history insertion826176–826181, constructor131293 and Undo131795–131799. These establish static behavior only; original-runtime, Windows, UI, mouse and tablet execution were not performed.

The mixed-sibling checks exercise all six ordinary child aliases with nonempty ownership chains, visible and hidden children, a nonzero current-child index, complete CEL and RGBA expectations, save/reopen and Undo/Redo. Malformed counts, competing ownership, peer-owned first Faces and old materials, cancellation and sibling changes reject without replacing live data or the retained Redo branch. The focused vector-producer CLI checks run the same admitted families through `gradation` and verify saved files, pixels and protected-output rejection.

## Raster target admission, limits, and failure behavior

The current raster adapter admits a non-opaque owner with family `0x10000100` and a non-opaque target with family `0x10000001`. Both must be visible, marked, and nonbusy; the raster target must use opacity mode 1 and depth 32 or 64. Owner, target, raster, and document DPI must match. Target dimensions must match the raster storage and fit the raw coordinate and pixel count types. Existing physical tiles must be valid and source tile storage must fit the byte budget. This is a bounded modern admission rule, not proof of full native query-gate parity.

The implementation counts source storage, temporary rectangles, retained tiles, copy-on-write tiles and total work. Stop count is bounded by the preference/archive record budget. It checks dimensions, selected bounds, coordinate differences, storage, and work before creating the raster candidate. Cancellation is polled during tile and row processing and before publication.

Invalid settings, unsupported geometry, malformed tiles, and exhausted limits return an error from the public result. Requested cancellation returns `cancelled`. A session whose captured document or selection has changed returns `stale`. No failure path publishes a partial raster or history item.

## Preference archive

The owner-specific archive is `Tool/GradationTool/pref.pff`. It uses bare labels in this order: `NodeNum`, then `Color<i>` and `Pos<i>` for each stop, followed by `Type`, `AngleLock`, `Add`, and `DitherChoice`. Integer, Color64, and float32 payloads are big-endian with widths 4, 8, and 4 bytes respectively. Float bits and stop order are retained without sorting, clamping, or boolean conversion.

Loading uses the first exact-label record. A missing or wrong-width field keeps its current value; a later duplicate is not searched. A missing or malformed `NodeNum` keeps the current count. A valid count initializes new entries to opaque black at position zero before per-field reads. An explicitly negative or excessive count rejects atomically. The modern maximum is 49,997 stops: it reserves five fixed records and two records per stop from the shared preference record cap. It is not a recovered native maximum.

Saving shadows known fields and preserves unshadowed records, including stale indexed keys and unknown records. After reducing the stop count, old `Color<i>` and `Pos<i>` entries may remain in the file; `NodeNum` controls which entries are active. This initialized fallback and preservation policy are modern behavior; native failed reads can leave uninitialized values.

## Headless commands

`paintman_process` exposes `gradation` for CEL/DGA raster edits and `gradation-prefs` for the PFF profile. Axis coordinates are signed integers in owner-local raw 1/16-pixel units. Each repeated `--stop64` supplies one packed `AAAABBBBGGGGRRRR` Color64 value and a finite float position. Explicit stops replace the loaded list; `--empty-stops` is available only to the preference operation.

```sh
paintman_process - gradation.pff gradation-prefs \
  --gradient-type 1 --add 0 --dither 2 \
  --stop64 ffff000000000000 0 --stop64 ffffffffffffffff 1

paintman_process input.cel output.cel gradation \
  --start-raw 0 0 --end-raw 1600 0 --prefs gradation.pff \
  --layer 0 --plane 0

paintman_process input.cel radial.cel gradation \
  --start-raw 0 0 --end-raw 1600 0 --gradient-type 2 \
  --minor-ratio 0.5 --stop64 ffff000000000000 0 \
  --stop64 ffffffffffffffff 1 --layer 0 --plane 0
```

On a Paint/Select vector target the same `gradation` command runs the vector session. `--selection x y width height` and `--selection-all` set the Document selection in document pixels before capture. `--vector-app-flags uint32` supplies the application flags (default 1); it also accepts Shape `0x40002000`, whose branch ignores these flags and spatial selection. Other owner families reject. The command prints `performed`, `storage_changed`, `history_recorded`, and `changed_pixels` independently, so a zero-target orphan cleanup reports `storage_changed: true` with `performed: false`.

```sh
paintman_process paint.cel spatial.cel gradation \
  --start-raw 0 0 --end-raw 512 0 --selection 0 0 16 16 \
  --stop64 ffff000000000000 0 --stop64 ffffffffffffffff 1

paintman_process paint.cel marked.cel gradation \
  --start-raw 0 0 --end-raw 512 0 --vector-app-flags 0
```

For a Shape target, `--shape-mark-all` explicitly marks every Shape occurrence owned by the current combined child and sets its scope marker before session capture. An empty Shape list clears that child scope. The option accepts only a visible, nonbusy Shape owner with a combined current child, checks the same resource and ownership bounds, and records no separate history item for the context preparation. Other child marks and sibling content remain unchanged. This is a headless context option: canonical CEL saving clears the transient Shape bit `0x10000`, and ordinary loading does not restore a selection from it. Without the option, GRAD consumes only existing runtime marks and scope, as described above; the selection rectangle alone does not synthesize those marks.

```sh
paintman_process shape.cel gradient-shape.cel gradation \
  --shape-mark-all --layer 0 --plane 1 \
  --start-raw 128 128 --end-raw 384 128 \
  --stop64 ffff00000000ffff 0 --stop64 ffffffff00000000 1
```

The CLI parses finite numeric arguments, rejects repeated ordinary options and unknown flags, and writes the resulting CEL/DGA through the atomic file helper. Supplying a PFF loads it before explicit options override the selected fields.

## Compatibility

The vector branch adds result fields and session members. On macOS arm64, `sizeof(GradationToolResult)` grew from 72 to 88 bytes and `sizeof(GradationToolSession)` from 760 to 792 bytes, with alignment 8 unchanged, so C++ callers must rebuild. The existing four-argument call `apply_gradation(data, settings, axis, {})` still compiles: on a Paint/Select vector target it runs whole-plane spatial mode with default options; on Shape it visits the current child's marked Shapes, and a raster selection argument rejects there. The vector overload takes the frozen packet as an explicit fifth argument; pass `{}` for no packet. The CEL and PFF formats are unchanged.

## Validation and evidence boundary

The vector suite runs both Paint/Select owner families and both Paint-child aliases at depths 32 and 64, and uses an independent 4x4 raw 0..32 square, complete twelve-pool CEL and WORD payload expectations, full RGBA 32/64 output, real CEL save/reopen, Undo/Redo, shared, marked, and sparse material lifecycles, selection states 1 to 4, the zero-target orphan residue, zero-damage storage publication, stale and cancelled sessions, late rollback-allocation cancellation, and an allocation sentinel that rejects oversized, nonfinite, and unordered live stops through the default and explicit-options direct overloads and the vector and raster sessions while checking the full CEL, allocator $H$, selection, generations, caller metadata, and retained Redo. The native unmarked query is covered with all four owner/child marked-lane combinations through direct apply and Session publication, with complete expected CEL and Undo; busy, hidden and wrong-family targets still reject. The real CLI covers both families and aliases for Rectangle/FullPlane transfer, whole/all/Face-mark material replacement, orphan cleanup, exact CEL, full RGBA and PNG8/16. These source-derived behavior checks do not establish original-runtime parity.

No GUI interaction, Windows or FreeBSD execution, or original PaintMan runtime validation is claimed; native x87 and trigonometric pixel identity, UI pointer and angle lowering, the native history replay projection and all-depth or all-DPI vector admission remain unverified. The separate Shape target and Select208 target are implemented within the bounded profiles above, without original-runtime acceptance. Native evidence comes from PaintMan 6.6.0 PaintMan Win32: `58ADE0`, `5F3270`, `5F3430`, `5F43B5`, `598F70`, `5F47D0`, `599800`, `599720`, `616950`, `6043B0`, and `450C30`. The product target is PaintMan 6.6.0, the version of the available original static binary (6.6.0.0).

Relevant implementation and tests are `include/retas/gradation_tool.hpp`, `include/retas/vector_tool_selection.hpp`, `src/tools/gradation_tool.cpp`, `src/tools/vector/vector_gradation_tool.cpp`, `src/vector/vector_shape_gradation.cpp`, `src/vector/vector_tool_selection_binding.cpp`, `src/vector/geometry/vector_boundary_integrate.cpp`, `include/retas/gradation_tool_preferences.hpp`, `src/io/preferences/gradation_tool_preferences.cpp`, `tests/gradation_tool_contracts.cpp`, `tests/vector_gradation_tool_contracts.cpp`, `tests/vector_shape_gradation_contracts.cpp`, `tests/gradation_tool_preferences_contracts.cpp`, and `src/cli/process.cpp`.

The Select208 and unmarked-admission extension was checked statically against PaintMan 6.6.0 x86 PaintMan Win32: query `58ADE0` (646714–646763), begin `58D0C0` (650138–650146), release `58CB90` (649529–649540), vector child/owner binding in `5F3430` (825571–825602), whole Border access in `5F3270` (824406–824415), Select initialization (920938–920940, 925305–925330), Paint child owner storage (946106–946107), and GradNode/FaceLink pool binding in `59A410` (671871–671877). This extension changes admission without adding a new material kernel, public layout or CEL/PFF schema.

The 2026-10-24 Select208 extension passed the six focused CTest entries for the vector tool (2,408 checks), vector selection binding (4,750), preferences (217), vector sampler (26), raster tool (1,247), and production CLI (668,900), in 95.40 seconds. The named targets were built on macOS arm64. No original executable, UI, pen, mouse-control, Windows, or device validation was run.

The 2026-10-24 Shape extension passed12,510 checks in the dedicated core/Session suite (0.35s),2,408 existing Paint/Select GRAD checks (1.58s),1,247 raster GRAD checks (0.03s), and785,174 actual production CLI checks (100.93s). Named macOS arm64 targets and the updated production help were built/executed. Shape checks include literal final CEL and runtime H for one/two/three repeated first-Face assignments, separate materials for distinct Faces, first-Face-only shared and final-consumer cleanup, all selection states without converter backing, scope0 and safe zero-hit history, exact32/64 gradient samples and PNG8/16 export, full save/reopen/Undo/Redo, peer ownership and duplicate-backlink refusal, near8MiB output growth, position metadata, stale source, allocation reentry and cancellation. Validation was limited to the reconstruction's CPU core/CLI and static original assembly.
