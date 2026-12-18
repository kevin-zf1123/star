# Vector Line Edit Contract

This document defines three families of persistent vector Line edits: JointLine on vector targets (Gather, ordinary Join, and the native menu reference context), contour Smooth (the scoped kernel, the local 9009 command, and its preference provider), and the local 9010/9011 node side-flag commands. All of them edit the graph of an ordinary Line or Vert-Line owner in place and publish through one Document history item. JointLine also has a separate Paint/Select-owner route that closes Region gaps with Border connectors (section 3.6). LineWidth is described separately in the [Vector Line Width Contract](line-width-contract.md), and the shared graph kernels in the [Vector Topology Kernels Contract](vector-topology-contract.md). Line recoloring by `EDIT_CHANGEGRAY` (mark-run partition and actual-selection cut) and the Pure-Line and Vert-Line routes of `EDIT_CLEAR` (Line release, marked Trim, span detach, and FullPlane release or reset) are menu commands in the [Vector Paint Menu Contract](vector-paint-menu-contract.md) (sections 3.8, 4.6, and 4.7).

## 1. Scope and ownership

| Command | Owners | Target planes | Plane gate |
|---|---|---|---|
| JointLine (vector) | Line `0x22100000`, Vert-Line `0x24400000` | Vert-Line `0x21210001`/`0x21220001`; pure Line `0x21110001`/`0x21120001` planes stay geometric peers | visible, marked, nonbusy |
| JointLine (Paint/Select Region) | Paint `0x21200000`, Select `0x20800000` | Current child pure Line `0x21110001`/`0x21120001` or Paint `0x22100001`/`0x22100002`; the Border Regions are edited | at least one visible, marked, nonbusy child (section 3.6) |
| Smooth kernel and 9009 command | Line `0x22100000`, Vert-Line `0x24400000` | Vert-Line `0x21210001`/`0x21220001` | visible and marked (`flags[1] && flags[2]`); busy, `flags[3]`, and opacity are not gates |
| Node side flags 9010/9011 | Line `0x22100000`, Vert-Line `0x24400000` | Vert-Line `0x21210001`/`0x21220001` | `flags[1]` and `flags[2]`; marked mode also needs `flags[3]` |

All three admit finite positive owner DPI independently of document DPI at depth 32 or 64 with native 16x planes, validate the exclusive ownership of every sibling before editing, and bound consumed raw coordinates to $\pm134{,}217{,}727$. [Resource accounting](resource-accounting-contract.md) covers graph sections, records, references, working storage and work counters for all three operations. Other owner families and mutable selection carriers are outside this contract. Caller-specific selection DPI numerators and physical-width mapping follow the [coordinate contract](vector-coordinate-topology-contract.md#selection-and-gesture-carriers).

```text
captured context (settings, app flags, selection, owner latch)
        |
        v
scope: unconfigured | raw rectangle | immutable mask carrier | marked MCs
        |
        v
private candidate: graph edit -> endpoint CP rebuild -> Model/Line caches
        |
        v
native damage conversion -> one PreserveCurrent history item when processed
```

## 2. Public types and entry points

```cpp
struct JointLineSettings {
    FilterToolRangeSettings range;
    double gap_mm{.5}; std::int32_t gap_px{5};
    double line_width_mm{.2}; std::int32_t line_width_px{2};
    std::int32_t smooth_vector_width{};
    double smooth_dist_mm{.4}; std::int32_t smooth_dist_px{4};
    std::int32_t gather_vector_edge{}, smooth_line{};
};
struct JointLineResult {
    bool handled{true}, performed{}, cancelled{};
    std::uint64_t changed_pixels{}, connectors{};
    Rect dirty{};
    std::string error;
    bool storage_changed{}, history_recorded{}, stale{};
};
struct JointLineMenuPacket {
    bool alternate_edit_mode{};
    std::optional<Rect> reference_bounds;
    std::optional<std::array<int, 2>> reference_origin;
};
JointLineResult execute_joint_line(Document&, const JointLineSettings&, bool use_millimeters,
    const std::optional<Rect>& bounds = {}, const BinaryMask* endpoint_mask = nullptr,
    const std::optional<Rect>& endpoint_bounds = {}, std::stop_token = {},
    LineEditCaller = LineEditCaller::Tool, const std::optional<RasterSelection>& = {});
JointLineResult execute_joint_line_menu(Document&, const JointLineSettings&,
    bool use_millimeters, const JointLineMenuPacket& = {}, std::stop_token = {});
class JointLineSession {                 // Paint212 and Select208 owners
public:
    JointLineSession(Document&, JointLineSettings, bool use_millimeters,
        const JointLineMenuPacket& = {});
    JointLineResult finish(std::stop_token = {});
    void cancel() noexcept;
};

struct VectorLineSmoothSettings {
    std::int32_t level{5}, selector{};   // selector 0, 1, or 2
    bool whole_line{}, marked_only{};
};
struct VectorLineSmoothResult {
    bool handled{true}, performed{}, cancelled{}, storage_changed{}, history_recorded{};
    std::uint64_t processed_lines{};
    Rect dirty{};
    std::string error;
};
VectorLineSmoothResult apply_vector_line_smooth(DocumentData&, const VectorLineSmoothSettings&,
    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr, std::stop_token = {});
VectorLineSmoothResult execute_vector_line_smooth(Document&, const VectorLineSmoothSettings&,
    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr, std::stop_token = {});

struct LineSmoothToolSettings {
    std::int32_t pen_type{};
    double pen_width_mm{3.0};
    std::int32_t pen_width_px{30}, pressure_on{}, sync_view_scale{};
    std::int32_t smooth_level{5}, smooth_corner{}, whole_line{};
};
struct VectorLineSmoothCommandContext {
    std::uint32_t app_flags{1};
    bool target_enabled{true};           // captured runtime +0x1c gate, not CEL data
};
struct VectorLineSmoothCommandResult : VectorLineSmoothResult {
    bool whole_line_mode{}, marked_curve_mode{}, context_skipped{};
};
VectorLineSmoothCommandResult execute_vector_line_smooth_command(Document&,
    const LineSmoothToolSettings&, const VectorLineSmoothCommandContext& = {}, std::stop_token = {});

struct VectorNodeFlagsSettings {
    bool set_bits{true};                 // 9010 sets, 9011 clears
    std::uint32_t app_flags{1};
};
struct VectorNodeFlagsResult {
    bool handled{true}, performed{}, cancelled{}, storage_changed{}, history_recorded{};
    bool marked_curve_mode{};
    std::uint64_t processed_lines{}, changed_nodes{};
    Rect dirty{};                        // document pixels, including owner origin
    std::string error;
};
VectorNodeFlagsResult execute_vector_node_flags(Document&, const VectorNodeFlagsSettings&,
    std::stop_token = {});
```

Each `execute_*` function has an `apply_*` counterpart on `DocumentData`; the smooth command and node-flag `apply_*` variants take the captured `RegionSelection` explicitly. `JointLineResult` carries `storage_changed`, `history_recorded`, and `stale`. On macOS arm64 the new `stale` flag occupies former padding at offset 66, so `sizeof(JointLineResult)` stays 72 with alignment 8; `JointLineSession` is an 8-byte owning pointer. Consumers must still rebuild for the new field and class. The `BinaryMask` passed by pointer to `execute_joint_line` and to `apply_vector_line_smooth` and `execute_vector_line_smooth` grew from 64 to 72 bytes for its per-object mutation generation (see the [Vector Tool Output Contract](vector-tool-output-contract.md#83-selection-mask-generation)); the signatures here are unchanged, but every C++ caller that constructs, copies, or embeds a mask must rebuild against the current `include/retas/fill.hpp`. The CEL and PFF formats are unchanged.

## 3. JointLine on vector targets

`apply_joint_line` and `execute_joint_line` query vector ownership first and route vector owners to the vector worker; raster owners keep the raster kernel. With `gather_vector_edge` nonzero the worker runs Gather; otherwise it runs ordinary Join.

### 3.1 Gather

The Stylos drawing path uses Win32 or Mac i386 arithmetic in overlap matching, directed intersections and nearest-point fallback. A curve-body hit moves the source endpoint to the integer projection. When the peer splits, its original parameter also determines both saved controls. For example, a one-pixel gap admits a nearest squared distance up to 256 raw units squared. At the same endpoint, curve sampling can yield 257 on Win32 and 226 on Mac. The command then connects the Mac drawing and leaves the Win32 drawing intact. [Join gesture contracts](../tests/vector_joint_line_contracts.cpp)

Endpoint selection follows native `59C060`. Bit `0x02000000` is read from `Layer.family`, not from `CommonElement.flags[3]`. A Line owner (221) uses continuation-attachment evidence; a Vert-Line owner (244) uses physical Vertex degree and opposite-endpoint distance. Exactly one endpoint per Line (LC) is selected, by XOR of its two candidate tests.

| Selected endpoints | Result |
|---|---|
| Several | All move to the signed 32-bit sum divided with truncation (the mean) |
| Exactly two on one plane | Width bases normalize and the two LCs merge, keeping the first LC's full Color64 material |
| Across planes | Endpoints move; separate LCs and coincident Vertex identities are kept |
| One (singleton) | A fixed 1600-raw directed extension (`5B6A90`), then the native nearest fallback. A hit within squared distance 16 snaps; otherwise the peer SC splits in the same Model. The selected retained source CP is released before the source Vertex moves and the chain normalizes; the source Vertex and the new split Vertex stay distinct identities |

Gather does not consume the ordinary gap radius. In a mixed-width line, Stylos `0x5811A0` advances to the next model member when the threshold lands on a subcurve without width nodes. The accumulated distance stays at the preceding subcurve boundary. The writeback passes over empty lists in either direction. Width writes use the selected-end plateau of `57F0D0`, including the native first-span infinity and the selected member's fixed-width gate; no extra cache refresh follows the singleton width write.

### 3.2 Ordinary Join

Ordinary Join requires a positive signed 32-bit radius square. It runs three phases; phase A finishes on every target before phase B starts, and B before C.

- **A, overlap merge** (`5AFC70`, `5AE390`, `5ACCD0`, `5AD250`, `5AD4A0`, `5AF600`). Candidates are recruited only from the initial inflated saved source bounds; sampling inside the source needs a far-end peer hit first. Matching keeps the stored Float32 addition, the Float32 0.1 compression gate, endpoint pops, the previous member's start parameter across selector changes, the later nearest tie, and the orientation and side modes. A new LC appends before the old one is deleted, keeping the source Color64, the cut/weld/member-transfer order, and sparse $H$. A first fixed Model takes the native shortcut and stores finite nonnegative zero widths when no division is consumed.
- **B, endpoint gap closure.** A pair closes when the endpoint distance is strictly positive and below the gap squared, both ends pass the scope gates, and the physical chord length is below a strict threshold. SCs run in physical forward order with separately accumulated Model sums and early stops on the remaining threshold. Logical selectors choose endpoints only. The midpoint is a DWORD sum followed by an arithmetic shift, not a truncating average.
- **C, directed extension.** The native directed hit, snap, and interior split path runs with the raw gap length. A hit with zero coordinate delta still performs.

Width plateaus follow `5AE7A0` (partial and full Scale rewriting) and `5ADF60` (overlap plateau): partial lists keep duplicate parameters, only full rewrites filter, equal width products take the right operand, and the native inverted ratio and previous cumulative denominator are kept. When `smooth_vector_width` is set, the smoothing distance follows the selected unit mode (`smooth_dist_px` or `smooth_dist_mm`) with the distinct Tool and Menu metric multiplications and legacy rounding.

Deleting a live side Loop rejects; no global Face or Region rewrite is attempted. Bounding boxes convert with a checked `+1`, so `INT_MAX` peers reject atomically.

### 3.3 SmoothLine inside JointLine

With `smooth_line` set, the contour Smooth kernel (section 4) runs with level 4, selector 1, and WholeLine 0 over the same scope, after each changed ordinary overlap merge (phase A) and after a same-plane two-endpoint Gather. Singleton Gather, ordinary phases B and C, multi-plane Gather, and Gather of more than two endpoints ignore it.

### 3.4 Scope and menu reference context

The Tool route gates endpoints with `bounds`, `endpoint_mask`, and `endpoint_bounds`. A projected `RasterSelection` intersects its exact contained bits with the explicit mask and binds the result as a masked scope. Interior mutations at the final stage are not clipped to mask bits.

`execute_joint_line_menu` snapshots the current `RegionSelection` and reproduces native `66DA60`/`581340`:

| Selection state | Reference scope |
|---|---|
| 0 | The carrier's real extent; a `reference_bounds` override is ignored |
| 1, 2 | The stored bounds (or the override); a dormant mask is ignored |
| 3, 4 | The actual mask carrier, which must exist |

The reference bounds intersect the owner footprint translated by `owner_origin - reference_origin`. A vector rectangle probe is the reference rectangle times 16 with no origin delta (`61F770` scales by DPI only). A vector mask probe uses scale 16 and offset `16 * (reference_origin - owner_origin)`. A raster work rectangle is the reference rectangle plus that delta, inflated by one pixel, and the raster mask reads `point + delta`. `alternate_edit_mode` (window flag `0x10`) rejects raster targets.

### 3.5 Damage and history

The Tool dirty rectangle conservatively unions the source and peer old and new bounds; native `581340` keeps separate local and history channels, so this is a stronger damage contract than the native public rectangle. The menu result converts raw damage with `floor(edge / 16)` and right/bottom `+1` before adding the owner origin, in document pixels; JointLine does not apply the raw `±16` draw expansion that Smooth and node flags use. Both routes publish one history item when performed and preserve the selection; missing masks, malformed graphs, signed overflow, budgets, and cancellation leave the Document and history unchanged.

The drawing-canvas Join tool records one VecDraw item for the participating Vert-Line children in owner order. A source endpoint belongs to this set when it moves. Its peer also belongs when the operation splits its curve on another child. Gather includes every participating child, including a child whose endpoint already occupies the mean position. Closing a line contributes its rebuilt bounds. An interior split adds the old and new peer bounds to history, while the immediate display rectangle follows the moved source. On a production drawing, a six-by-seven-pixel Gather range changed 24 pixels. Undo and Redo restored both six-pool archives. Reordering the affected child’s line list accounted for nine differing pixels on each replay.

### 3.6 Paint/Select Region JointLine

All four public JointLine entries (`apply_joint_line`/`execute_joint_line`, `execute_joint_line_menu`, and `JointLineSession`) recognize current Paint `0x21200000` and Select `0x20800000` owners before any other dispatch and send them to the shared Region worker, which follows native `57F310`. An unsupported caller or target state on either owner rejects before any Document copy. This route is established by public query `66D9F0`, execute `66DA60`, and router `581E80`: the vector branch sends only 221/244 to `581340`; other admitted Face-layer owners reach `57F310`. Select208 is constructed through the same Face-layer constructor (`621190`/`6243B0`), and its initializer `62C380` creates the Border pools and a Paint child.

**Admission.** The owner is non-opaque and visible, with depth 32 or 64, positive dimensions that fit raw coordinates, and DPI equal to the document DPI. The current child is a pure Line or Paint child without raster storage and with opacity mode other than 4. The Tool caller additionally requires a nonbusy owner and a visible, nonbusy current child. Every child must be a native 16x child (zero dimensions and depth, resolution `DPI * 16`). The worker runs only when at least one child is visible, marked, and nonbusy. The gap is `gap_px`, or `(DPI * gap_mm) * 0.03937007874015748` in binary64 operations for metric units, within 0 to 4,096 pixels; the raw radius `trunc(gap * 16)` must keep its square in signed 32 bits (at most 46,340). A zero radius is a no-op.

**Connector pass.** The worker snapshots the ordered Border Region list (`Border+0x3E8`) once. For each entry, a retired identity is skipped and a reused live slot is processed. The Region box follows `5A1B70`: the saved outer box when the outer has members, otherwise the union of its hole boxes. A Region whose positive box misses the scope rectangle is skipped. The others run the shared gap driver `5B22C0(region, gap, extra = 1, branch = null, scope, gather = 0, null)` with the whole-graph MC, LC, and Loop cutter and converter described in the [Consecutive Fill Core Contract](consecutive-fill-contract.md#vector-paint-targets). With `extra = 1`, an ordinary connector Model (`5B0330`) stores flags `0x41`; a special replacement (`5B0640`) copies the source Model flags, Line material, Scale nodes, and CP behavior. The pass ends with one exterior merge and no pending-materializer rerun. Each processed connector increments `connectors` and sets `performed`.

**Storage and BOOL are separate.** An ordinary connector whose source and cut points coincide still cuts the target Model and records its damage, then returns false. The result is `performed = false`, `connectors = 0`, `storage_changed = true`, and, because the converter context damage is positive, one history item. The cut creates coordinate-equal but distinct Vertex identities; they are not normalized.

**Scope.** The Tool route scopes endpoints with `endpoint_bounds`, else `bounds`, else the full owner, and with the explicit mask and any projected `RasterSelection` intersected into one masked scope. The menu and session routes follow section 3.4 with two Face-layer differences. A Paint/Select rectangle probe first translates the reference rectangle by `reference_origin - owner_origin` and then binds it in raw 1/16 units; the 221/244 rectangle probe stays reference-local. A masked probe whose SDK `RCRect::IntersectRect` with the reference rectangle fails (disjoint, touching, or degenerate) keeps the mask's active extent, because native `5C76E0` ignores that BOOL. The Region prefilter rectangle stays separate from the point scope. The menu state 3/4 path queries the actual mask and needs no 208 indication geometry.

### Damage and publication

 The converter context damage and the boxes of processed Regions are united and converted with `floor(raw / 16)` and right/bottom `+1`; the menu and session routes add the owner origin (`6043B0` captures this damage independently of the `5B22C0` BOOL). Publication stages only the current `DocumentData`, never cloning the existing Undo/Redo Revisions. A positive rectangle with a performed or storage change publishes one `PreserveCurrent` history item through a live transaction that rechecks the capture; a storage change without positive damage uses `publish_prepared_without_history`; a no-op keeps the old Redo stack.

The MainWindow `EDIT_JOINTLINE` action uses the same storage-versus-BOOL distinction. It publishes a cut-only Paint/Select candidate when `performed` is false and `storage_changed` is true, recording one `PreserveCurrent` history item for positive converter damage. Storage changes without history preserve existing Undo/Redo, while a no-op preserves the content generation as well. The command retains the current selection and refreshes shared document views.

**Session.** `JointLineSession` freezes the settings, unit mode, and menu packet, and deep-copies the selection mask bits and physical block presence. `finish` returns `stale` when the state or selection generation, the selection, the owner or plane metadata (compared by raw IEEE `Length` and resolution bits), the persistent bytes and opaque envelopes, the allocator $H$, the page, the DPI, or the frozen mask changed; otherwise it runs the menu route once. A finished or cancelled session is terminal. This is a captured command adapter, not the native interactive pointer-gesture lifecycle.

**Resources.** Before copying, the worker checks metadata, wire size and the storage for four snapshots of the current `DocumentData`. Older revisions stay in place. Menu entry points also count mask storage and three content comparisons. Before publication the candidate passes the actual Document consumer admission, so Face graphs with invalid structural, material or numerical domains reject atomically; geometric complexity uses the native Face traversal.

## 4. Contour Smooth kernel

`apply_vector_line_smooth` runs the explicit scoped kernel `5CFF30`. `level` is a signed integer in 0..724 (larger values overflow the signed thresholds). `selector` 0 omits the corner pass, 1 bypasses its approach-angle gate, and 2 adds the accumulated fit budget. `whole_line` bypasses the inner span gates but not the outer saved-cache and curve gate; `marked_only` selects Models with flag `0x10000` and is independent of `whole_line`. Bounds and mask are owner pixels at 16 raw units per pixel; the mask must match the owner dimensions.

```text
outer gate: saved LC/MC caches, then current SC scope (or MC flag 0x10000)
    |
    v
optional corner pre-pass (selector 1/2)
    |
    v
iterative solver over Model pairs   <-- proposal/fit, span writer
    |
    v
coalesce corner Models, reverse where needed
    |
    v
prune width nodes
    |
    v
general normalizer, acute partition, CP rebuild, full caches
```

- **Proposal and fit.** Distances are saturated integers; thresholds are `(level * 64)^2` and `(level * 16)^2`. The left four-chord length is reused for both original quadratics, $t$ advances by repeated Float32 addition, distances use the sampled nearest polyline point, and selector 2 weights the error by length. The first infinite tangent intersection (`596CD0`) keeps a finite-only temporary guard; a temporary point beyond the fresh-path $2^{30}$ guard is discarded by the saturated distance test.
- **Solver.** Accepted pairs advance disjointly and rejected pairs slide; linear Models are skipped; a closed seam does not wrap.
- **Span writer** (`5CF780`). The right SC survives. Raw width parameters remap through refined lengths and Float32 alpha/beta; old right widths clear in forward order; sparse pools are reused; the left SC releases before its width nodes; the native signed midpoint shift applies only when the proposal equals the old right start. A closed left Model may be reversed, receive the right Model, and be reversed whole (`5B90B0`), so the captured left and right SCs need not be physical neighbors.
- **Reversal.** A physical Model reversal keeps Scale node order and IDs, mirrors raw values, complements parameters, swaps CP pointers and active kind-1 trims, and keeps inactive CP words.
- **Coalescer.** The left Model survives, the right SC chain moves into it, the end CP transfers, and the right Model releases before the remaining CP; fixed-mode mismatch activation and the final flags replacement follow the native code.
- **Pruner.** A first Model with the fixed bit skips the entire LC. Otherwise each activated list keeps at least two nodes, including later fixed dormant lists; the predecessor-to-successor distance test is strict `<`, and duplicate raw parameters remain legal.

A CP shared with another Model rejects atomically. An admitted LC is processed even without a geometric delta, and every performed result records history regardless of an empty dirty rectangle, because native `670AA0` builds its history from the processed flag.

The published dirty rectangle reproduces the native VecDraw path: raw edges expand by 16 with DWORD arithmetic (also for an empty raw rectangle), each edge divides toward zero by 16 at the same DPI, and right and bottom gain 1. An empty raw rectangle yields `{-1, -1, 3, 3}`; saved raw `[-17, -17, 17, 17]` expands to `[-33, -33, 33, 33]` and yields `{-2, -2, 5, 5}`, where flooring would have given `-3`.

### Interactive Stylos SmoothLine

The `LSMT` palette tool smooths the curves intersecting a brush, rectangle, polygon or lasso on a drawing or correction owner. Win32 `0x585DD0` admits the owner. The shared range controller uses `0x57F5D0` on press, `0x57E0F0` on move and `0x57F9A0` on release. The tool combines the completed gesture with the selection present at release. The gesture backing uses the page DPI. At release a non-axis gesture compares its mask DPI to the actual selection bitmap DPI, after testing the translated bounds for overlap. A lower-DPI gesture skips the operation. A higher-DPI gesture uses the truncated integer density ratio to clear the mapped selection pixels. The cleanup converts the clipped edges of each destination tile back to selection pixels using signed division toward zero. At 3× this can preserve the last pixel of a 256-pixel tile when its neighbor is absent. A missing source tile and a physically allocated all-zero tile can also produce different dispatch results. Selection states 3 and 4 both use their captured bitmap. An axis-aligned selected rectangle copies pixels one-to-one and tightens its extent. The final mask uses 16 × owner DPI / gesture DPI with zero offset. An axis rectangle with no active selection uses 16 raw units per coordinate. Rotated and mirrored rectangles follow the transformed four-corner polygon route. Brush pressure, width and view-scale sync affect the brush range.

For Stylos freehand ranges, Win32 57E480 → 53DCD0 → 5337B0 → 533230 and i386 Mac 373560 → 25D740 → 4C5520 → 4C5050 write integer circle stamps into a one-bit backing. Press seeds the previous raw point and pressure. Move and release walk the integer endpoint segment, retaining the 15% spacing distance across packets. The release endpoint strength is 1 with pressure enabled and 0 otherwise. The held overlay uses fixed green at 50% above the drawing stack. The edit consumes the full one-bit mask, and the working bounds extend one pixel beyond the stamp boxes. A 3 px horizontal gesture from (10.9375, 10.9375) to (14.9375, 10.9375) produces 17 set bits in three rows. The direct walker is shared by the drawing range tools. [Mask tests](../tests/selection_contracts.cpp) · [Canvas checks](../tests/joint_line_ui_contracts.cpp)

`0x585E20` visits marked Vert-Line children in owner order. Hidden and busy children participate if marked. The active child can be unmarked or absent. `0x5C8EF0` first tests each line against the gesture. Whole Line extends processing to the rest of a hit line. Smooth Corner selects the corner prepass, and the strength control admits integers 1–20. On a hit, `0x44DD80` binds a single VecDraw history item to the children that returned processed. It inflates the common raw bounds by 16, including a zero rectangle. `0x60D9B0` converts all four edges into owner pixels using truncation. The menu command in section 5 has its own mode and visibility rules.

Rebuild tests cover an inactive marked child, a hidden busy child, misses with Whole Line enabled, rectangle release through Canvas, and undo/redo. Tests cover both mixed-density directions, nonintegral ratios, nonzero selection origins and an empty scaled overlap. All four modes were exercised on the same production drawing in the original Win32 application and the rebuilt Qt canvas. Edited, Undo and Redo files match byte for byte. [Gesture settings and pixel counts](stylos-vector-pen.md#brush-rectangle-polygon-and-lasso-ranges) Win32 tool · [Implementation](../src/vector/edit/vector_line_smooth.cpp)

## 5. Local 9009 Smooth command and preferences

`LineSmoothToolSettings` represents the eight fields of `Tool/LineSmoothTool/pref.pff`. `store_line_smooth_tool_preferences` and `append_line_smooth_tool_preferences` emit a field fragment with the five base brush fields followed by the three derived fields: bare case-sensitive ASCII keys `PenType`, `PenWidthMm`, `PenWidthPx`, `PressureOn`, `SyncViewScale`, `SmoothLevel`, `SmoothCorner`, `WholeLine`. Payloads are big-endian i32 or binary64. Raw-record loading takes the first exact label only when its width matches; a missing or wrong-width first record keeps the current value even if a valid duplicate follows. Raw storing uses the shared PFF merge (`PreserveUnshadowed` by default, `NativeClose` on request) and keeps raw IEEE bits and noncanonical integer booleans. `project_line_smooth_settings` maps `SmoothCorner != 0` to selector 1 and `WholeLine != 0` to the whole-line flag and keeps the level; `marked_only` is a call argument. Brush fields do not affect the projection.

The native overload loads through C-string label matching with one aggregate scan budget. `save_line_smooth_tool_preferences` closes the five base fields first, then opens and closes the three derived fields separately. Final disk order is derived3 followed by base5 and unshadowed old records; old labels pass through both Close conversions. Explicit Close errors propagate, and a successful base stage remains published if the derived stage fails. The [Native Preference Host Contract](native-preference-host-contract.md) defines the directory CLI, string conversion, ownership and limits.

`execute_vector_line_smooth_command` lowers the command context (native `670AA0`, ASM 1036318–1036388):

| Condition | Marked curves | WholeLine |
|---|---|---|
| `target_enabled` false | — | Skips before reading tool or selection fields; `context_skipped`, no history |
| `app_flags & 1` | no | tool `WholeLine != 0` |
| bit 0 clear, owner `flags[3] != 0` | yes | `app_flags & 0x20` |
| bit 0 clear, no owner marker, active selection | — | Command skips |
| bit 0 clear, no owner marker, cleared selection | no | yes |

`target_enabled` mirrors the runtime `+0x1c` gate, whose constructor default is 1 and which the common archive does not serialize. Any nonzero `SmoothCorner`, including stored 2 and negative values, selects selector 1.

Selection binding follows `5C77E0`: states 0 and 1 leave the probe unconfigured; state 2 translates each rectangle edge by `selection.origin - owner.common.xy` and multiplies by 16; states 3 and 4 borrow the captured bitmap with `forward = b64(b64(document_dpi / actual_mask_dpi) * 16)` and `floor(b64(origin_delta * forward))` on each axis, retaining its stored bounds. Explicit carrier dimensions must match the bitmap; see the [coordinate contract](vector-coordinate-topology-contract.md#selection-and-gesture-carriers). The carrier may have dimensions different from the owner, and selected geometry may lie outside the owner's display dimensions; there is no bitmap resize, page clip, or bounding-box substitute. Marked mode does not bind the selection at all. The kernel owns the `±16`, truncation, and `+1` damage conversion; the wrapper adds the owner origin once with checked signed 32-bit arithmetic. Active floating, Frame Move, and Vanishing Point sessions reject.

## 6. Node side flags (local 9010/9011)

`VectorNodeFlagsSettings::set_bits` selects 9010 (set) or 9011 (clear) of the physical Model start and end side bits `0x4` and `0x8`. The descriptive names are not recovered PaintMan command names.

1. **Mode.** Marked-curve mode requires app bit 0 clear and either a nonzero selection state or a nonzero owner `flags[3]`.
2. **Planes.** Native CPlane `+28`/`+2c` map to `flags[1]`/`flags[2]`; marked mode additionally needs `flags[3]`. These gates precede the RTTI cast, and the virtual CPlane offset does not shift them again.
3. **Scope.** Marked mode selects LCs containing a Model with flag `0x10000` and ignores clipping. Otherwise the native ROI/mask curve probe admits the LC: kinds 0/1 reset probing, kind 2 translates rectangle edges, and kinds 3/4 use the immutable mask carrier; the selection origin minus the owner origin applies once, using fixed 16 for rectangles and the actual bitmap DPI scale with floor conversion for masks.
4. **Write.** Each member's physical first SC point A and last SC point B control bits 4 and 8 independently; the LC selector does not swap them. Every admitted LC then runs the endpoint reconstruction and full cache rebuild without a normalizer, so neighbor caches and CP pool changes are real graph changes.
5. **Damage.** The raw old/new LC union expands by `±16` (`44D560`), truncates toward zero at ratio 1/16 (`61F9A0`), gains right/bottom `+1`, and translates by the owner origin (`455EA0`).

Every processed LC records history even when its side flags already match. A Model whose CP is shared with another Model rejects before rewriting. The lossless codec keeps raw Model flags, suffixes, and sparse $H$; native canonical save masks Model flags to `0xFFFF`, which this command does not apply.

## 7. Command line

```sh
build/macos-arm64/paintman_process input.cel joined.cel joint-line --px 4 --smooth-vector-width 1 --smooth-dist-px 4
build/macos-arm64/paintman_process input.cel gathered.cel joint-line --gather-vector-edge 1 --joint-rect 0 0 64 64
build/macos-arm64/paintman_process input.cel menu.cel joint-line --joint-menu --selection 8 8 32 32 --joint-reference-origin 0 0
build/macos-arm64/paintman_process paint.cel cut.cel joint-line --px 1 --joint-rect 0 0 1 1
build/macos-arm64/paintman_process input.cel smooth.cel line-smooth --smooth-level 5 --smooth-corner 1 --smooth-rect 0 0 64 64
build/macos-arm64/paintman_process input.cel smooth.cel line-smooth-command --prefs smooth.pff --smooth-app-flags 0 --selection-all
build/macos-arm64/paintman_process - smooth.pff line-smooth-prefs --smooth-level 4 --smooth-corner 1
build/macos-arm64/paintman_process input.cel flags.cel node-flags --node-flags-set 1 --node-flags-app-flags 1
```

`joint-line` defaults to ordinary Join; `--gather-vector-edge 1` selects Gather. `--smooth-vector-width`, `--smooth-dist-px`, and `--smooth-dist-mm` enable width smoothing, and `--smooth-line 1` enables contour smoothing. `--joint-menu`, `--joint-alternate-mode`, `--joint-reference-origin`, `--selection`, and `--selection-all` route through the menu wrapper; `--joint-rect` alone keeps the Tool route, and with the menu it supplies `reference_bounds` without inventing a selection state. On a Paint `0x21200000` or Select `0x20800000` owner the same command runs section 3.6; its JSON reports `performed`, `storage_changed`, `history_recorded`, and `connectors` independently, so a target cut can print `performed: false`, `storage_changed: true`, `history_recorded: true`, and `connectors: 0`, and the CLI saves that topology. `line-smooth` calls the explicit kernel; `line-smooth-command` calls the 9009 wrapper with raw preference values, explicit app flags (`--smooth-app-flags`), the runtime target gate (`--smooth-target-enabled`), and the captured document selection. `line-smooth-prefs` writes the preference file. `node-flags` runs 9010/9011 with `--node-flags-set` and `--node-flags-app-flags`. Selection rectangles are document pixels. Failures leave the input and any existing output unchanged.

## 8. Limitations and non-goals

- Smooth on Paint/Select owners, arbitrary Loop reversal, the native preview flush, and native partial-abort behavior are not reproduced; the explicit kernel is distinct from the 9009 command and from the batch dispatcher.
- JointLine pure-Line interior peer splitting on 221/244 owners has no valid native topology path. Queries `62E5A0`/`62E670` can hit a visible pure211 peer, but `5B6590` downcasts its plane to `CVectorVertLinePlane` and the interior branch calls `545B40` through that result without a null check. Pure211 RTTI does not derive from Vert-Line, so this branch statically reaches an invalid access. The rebuild rejects it atomically and preserves the source and old Redo. The valid Paint/Select Region connector in section 3.6 is a separate route. Cross-DPI and reference-transform packets and live side-Loop deletion remain outside the admitted domain.
- Paint/Select Region JointLine admits the same bounded native16 profile on both owners; cross-page guarantees and gradient or texture Face closures through this entry are not established.
- Shared CPs across Models reject in Smooth, node flags, and the shared endpoint helpers.
- Arithmetic follows RN53 binary64 operations with explicit Float32 and binary64 stores; the original effective x87 control word and FPATAN versus host libm edge cases are not verified.

## 9. Validation and evidence

A 141,242-record production drawing exercised actual manual Join and Smooth hits. Join reported one connector and changed one line in the active child. Interactive Smooth changed three lines across two marked children. Both saved drawings reopened with the edited geometry and reproduced their saved bytes. Undo and Redo restored the expected six pools and full-page pixels. In the Smooth case the affected children retained their V, MC and LC memberships with a different list order.

The vector JointLine, JointLine menu, raster JointLine, Smooth, Smooth command, Smooth preference, node flags, endpoint profile, curve path builder, and production CLI suites cover owners 221/244 and both Vert-Line aliases at depths 32 and 64: Gather pairs, cross-plane and singleton cases, the ordinary A/B/C phases with width plateaus and slot reuse, menu selection states with shifted origins, contour smoothing with width remapping, CP reversal, closed corners, zero-damage history, the 9009 mode matrix with translated carriers, the eight-field preference archive, node-flag directional writes and CP fan modes, complete CEL reopen, Undo/Redo, and atomic failure and cancellation. The Paint/Select Region suite covers both owner families on the direct, execute, menu, and session routes at depths 32 and 64: a cut-only case against a complete independently authored CEL with all-blank RGBA, exact RGBA for an ordinary `0x41` closure and an inherited Face, file save and reopen, Undo/Redo, stale source, $H$, IEEE, opaque, mask, and generation changes, physical block snapshots, non-cloning of a large old Undo stack, rollback allocation cancellation and `bad_alloc`, wire and mask accounting, and the metadata reservation on all four routes. Ordinary and special connector outputs are checked by flags, material, ownership, RGBA, save/reopen, and history rather than a separate complete CEL literal. Expected graphs are independent primitive literals; they are macOS functional checks, not original-runtime goldens. The production CLI covers cut-only publication, no-op and malformed scope, and the actual menu selection route for both families and depths. The vector JointLine suite checks an actual pure211 interior hit on 221/244, both caller modes and both depths, including complete CEL, allocator $H$, and old Redo preservation.

The dedicated `paintman_joint_line_storage_ui_contracts` suite invokes production QActions without mouse or tablet events. It checks 32/64-bit cut-only results against independent complete CEL literals at zero and translated owner origins, file save/reopen, content generation, clean/dirty state, shared views, one-step Undo/Redo, and zero-gap preservation of the old Redo stack.

```sh
cmake --build build/macos-arm64 --target paintman_joint_line_storage_ui_contracts paintman_vector_joint_region_contracts paintman_joint_line_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(joint_line_storage_ui|vector_joint_region|joint_line)_contracts$'
```

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^paintman_(vector_joint_region|vector_boundary_gap|document_history|vector_joint_line|vector_joint_line_menu|joint_line|vector_line_smooth|vector_line_smooth_command|line_smooth_tool_preferences|vector_node_flags|vector_edit_profile|vector_curve_path_builder|process_cli)_contracts$'
```

PaintMan Win32 entry points include `59C060`, `5B6A90`, `57F0D0`, `57F310`, `5A1B70`, `5B22C0`, `5B0330`, `5B0640`, `5C76E0`, `6043B0`, the SDK `RCRect::IntersectRect`, `5AFC70` through `5AF600`, `5AE7A0`, `5ADF60`, `66DA60`, `581340`, `61F770`, `57FA60`, `5CFF30`, `5CEB20`, `5CF780`, `5CF5D0`, `5B90B0`, `596CD0`, `670AA0`, `670EB0`, `5C77E0`, `44D560`, `61F9A0`, `455EA0`, and the LineSmoothTool provider `57AC00`/`57AC50`/`57AD20`/`5839F0`/`583AA0`. The implementation is in `include/retas/joint_line.hpp`, `include/retas/vector_line_smooth.hpp`, `include/retas/vector_line_smooth_command.hpp`, `include/retas/line_smooth_tool_preferences.hpp`, `include/retas/vector_node_flags.hpp`, `src/tools/joint_line.cpp`, `src/vector/edit/vector_joint_region.cpp`, `src/vector/geometry/vector_boundary_gap.cpp`, `src/vector/edit/vector_joint_line.cpp`, `src/vector/edit/vector_joint_connect.cpp`, `src/vector/edit/vector_line_smooth.cpp`, `src/vector/edit/vector_line_smooth_command.cpp`, `src/vector/geometry/vector_node_flags.cpp`, `src/io/preferences/line_smooth_tool_preferences.cpp`, and `src/cli/process.cpp`.

Select208 admission and the pure211 safety boundary were rechecked against PaintMan 6.6.0 x86 static ASM: `66D9F0`/`66DA60` (lines 1031231–1031268 and 1031546–1031557), router `581E80` (631281–631308), Select construction and initialization (902107–902119, 920918–920946, 925305–925330), pure-Line queries (924491–924523 and 924592–924622), the unchecked interior downcast/use (722340–722354 and 722447–722450), and the distinct RTTI hierarchies (2957875–2957920). The runtime `+0x1C` gate defaults to 1 (868492–868498); it is not a serialized CEL field. This check did not run the original, UI, Windows, mouse, pen, or device paths.

For the Select208 extension, the existing MainWindow publication predicate also recognizes positive-damage storage changes on208, so widening the shared query does not silently discard Undo. That caller was checked statically and compiled only; no UI or pointer validation was run. Canvas now sends vector JointLine gestures to `execute_joint_line`. Qt mouse tests cover endpoint gathering on Line and Vert-Line owners.

The 2026-10-24 GAP-V05 validation built the five targets below plus `paintman_process`, and all five CTest entries passed (88.10 seconds). `paintman_ui` compiled successfully; its tests were not run. Independent code and static-spec reviews had no remaining blocker or required finding.

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^paintman_(vector_joint_region|vector_joint_line|vector_joint_line_menu|joint_line|process_cli)_contracts$'
```
