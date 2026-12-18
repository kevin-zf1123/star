# Active Dust Range Tool Contract

The active DUST tool uses the [ordinary seven-depth scanline worker](filter-dust-contract.md), with its own target admission, units, owner-coordinate request and physical mask transforms. Its configuration and repeat state remain separate from `FILTER_DUST`.

## Interface and ownership

```cpp
bool can_apply_filter_tool(const DocumentData&, FilterToolKind);
FillResult apply_filter_tool(DocumentData&, FilterToolKind,
    const FilterToolSettings&, bool use_millimeters,
    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr,
    std::stop_token stop = {},
    const std::optional<RasterSelection>& selection = {});

// Member of Document; owns Dust publication and history.
FillResult apply_dust_tool(const FilterToolSettings&, bool use_millimeters,
    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr,
    std::stop_token stop = {},
    const std::optional<RasterSelection>& selection = {},
    const std::string& label = "Dust");
```

Pass `FilterToolKind::Dust` to the data API. Use `Document::apply_dust_tool` for settled artwork with Document history; it rejects floating artwork and competing modal ownership. Bounds and returned dirty rectangles use owner pixels. A raw mask has owner dimensions; `RasterSelection` retains its physical carrier dimensions and offset. The synchronous call borrows these immutable masks for its duration. Owner and child Common origins add no translation to the request. Whole-owner bounds are the default.

The owner must be visible, decoded and operable, with finite positive DPI and dimensions. The active child's opacity mode must differ from4; a hidden or non-raster active child is otherwise permitted. Admission requires at least one marked, visible canonical raster child whose busy field differs from1. Execution visits every marked visible canonical raster child in stored order, including busy children. An unmarked current child stays outside execution. Every consumed raster has canonical metadata, exact backing and matching plane Common/offscreen DPI.

All targets prepare privately. Cancellation, invalid input, allocation failure, geometry overflow or cumulative exhaustion discards all candidates, including an earlier target's backing and payload dirty prelude. Successful execution retains Plane identities and untouched shared backing pointers. Each consumed plane sets `pixels_changed`, even when its requested ROI has an empty page intersection.

## Units and scanline execution

The active settings channel accepts pixels1..20 or finite millimeters0.1..2, with dust type0..2. Pixel size truncates `binary64(binary64(double(px)/ownerDPI)*planeDPI)`. Metric size uses `rtDouble2Int(binary64(binary64(mm*planeDPI)*0x1.42850a142850ap-5))`. Derived values must be finite and at most `INT32_MAX/2`. A converted zero still enters discovery and source probing.

Each ROI edge separately truncates after multiplication by `planeDPI/ownerDPI`, then the worker clips to its page. The worker preserves LIFO scanline probes, the reported rectangle and its visited export, typed transparency/equality, write-locked source/neighbor materialization, R-low unsigned neighbor keys, WORD high-green-byte validity and companion cursor retention. Exact2/16/24 has a uniformly false equality predicate and can probe the whole page. Its sparse backing behavior remains observable even when no positive component fits the size limit.

A `12100001` primary looks up the first `11110002` sibling. Visibility is tested after that first match; a hidden match suppresses the companion, including later matches. The companion's initial opaque cache uses the same coordinates and white-key transparency. Each target observes the candidate state produced by earlier executed targets.

## Physical mask cleanup

Cleanup runs after the original component passes size and strict ROI containment. A raw range mask executes first, followed by an optional projected selection. Each cleanup reads physical carrier bits; logical selection bounds alone do not replace those bits. A missing carrier block reads as zero within carrier extent. Points outside that extent retain component membership.

Let `B` be the original component report, `O` the mask offset, `T` the target page, and `M` the carrier extent. All rectangles below contain four edges, and every division truncates toward zero. Request scaling computes `ownerDPI/planeDPI` directly, independently of the forward scale `r=planeDPI/ownerDPI`.

```text
R = trunc0_edges(B * (ownerDPI/planeDPI)) + O
R.right += 1; R.bottom += 1
r < 1: skip cleanup and Optimize
otherwise k = trunc0(r), delta = -k*O
Q = R intersect trunc0_edges((T-delta)/k)
S = Q intersect M
J = delta + k*Q
```

Each zero carrier sample `(u,v)` in `S` clears membership in the forward cell `[delta.x+k*u, delta.x+k*(u+1)) × [delta.y+k*v, delta.y+k*(v+1))`. Forward cells preserve negative-offset borders without confusing integer truncation with pixel membership.

Optimize enumerates every component block touched by `J`, before clipping to carrier extent. It tests the whole logical exported block, including retained bits outside the job; a zero block is removed. Thus a partial carrier can trigger empty-block removal beyond its write domain. Neighbor voting and fill then consume the remaining physical mask. The final fill reports execution when it processes a present component block and either its payload is opaque or target backing exists; equal bytes also qualify.

The rebuild safely clips each replicated cell to the logical target. Native `5E7BD0` can place a cell before its current block when `k` does not divide256; reproducing that cursor underflow is outside the supported memory contract. Offset multiplication outside signed32-bit coordinates rejects atomically. Bounds and intermediate geometry use checked conversions and wider arithmetic.

## Results and history boundary

`changed_pixels` counts final raw differences plus RGB24 samples that acquire opaque-white backing. `changed` follows that count. `storage_changed` reports newly materialized target backing. `performed` reports positive native component damage, including same-value fill; storage-only discovery can leave it false.

For positive damage, each target report maps its four edges by `ownerDPI/planeDPI`, adds1 to right/bottom, then joins the owner damage union. The union inflates once by1 on every edge. When no target performs, dirty retains the input work rectangle for refresh. Dirty area alone is therefore insufficient to decide whether to record history.

The data API publishes prepared raster storage and payload dirty flags; its caller owns Document history. `Document::apply_dust_tool` binds every consumed plane's scaled work ROI after clipping it to that plane's page, including empty intersections. It freezes source bytes before execution, builds each ROI snapshot from that frozen source and records one typed item when `performed` is true. A positive target includes all bound targets in that item. A same-value fill with positive component damage also records history.

Undo lazily captures each opposite ROI into a full-sized private offscreen, then copies the original ROI to the live plane. Redo reuses the captured opposite. Replay resolves the original owner and plane identities, retaining later selection, visibility and mark state. Pixels and probe backing outside each saved ROI survive replay.

A successful storage-only or dirty-only operation publishes every bound plane, advances `state_generation` and retains both Undo and Redo directions. It leaves the revision unchanged. Binding and either replay direction latch the consumed plane's runtime `raster_modified` flag, so `Document::modified()` becomes true even for an empty ROI or zero changed pixels. Save clears this flag; Undo followed by Redo can return to saved bytes while remaining modified. Detaching a dirty plane removes that plane's contribution to the live document's dirty state.

Canvas uses this Document operation and refreshes backing/prelude results. It emits its modified notification only for `performed`; that notification gate is separate from the plane dirty flag. The public `Plane` layout contains `raster_modified`, so C++ consumers must rebuild. The flag is runtime state and leaves persistent formats unchanged.

## Raw ROI copies

History uses same-coordinate `Copy(flag=1)` semantics at canonical depths1/2/8/16/24/32/64. Present source samples retain raw packed codes, alpha-zero gray/RGB and target bytes outside the ROI. The exact whole-page request uses CopyAll, deeply copying all present blocks and their padding while replacing target block topology. The helper tests that whole-page condition before clipping an oversized request; the history binder supplies its already clipped ROI.

| Depth | Partial copy from present source | Missing source and terminal storage |
|---|---|---|
| 1 / 2 | Raw bits/codes; a complete256x256 block copies physical bytes | A complete block is removed after traversal; other samples clear to zero. A partial-width loop can materialize the final NextY block at `(left,bottom)` |
| 8 | Raw bytes; a complete256x256 block copies physical bytes | A complete block is removed after traversal; partial samples clear to zero, with no terminal NextY block |
| 16 / 24 | Raw alpha/gray or BGR samples, retaining latent values | Typed clear is zero for16 and white for24. Cleared blocks remain present; these paths have no terminal cursor block |
| 32 | Raw BGRA; a complete256x256 block copies physical bytes | A complete block is removed after traversal; partial samples clear to transparent white. Partial-width copies can materialize the final NextY block |
| 64 | Raw16-bit BGRA samples | Missing-source samples clear to transparent white and advance NextX after each row's final sample, potentially materializing the block at `(right,y)` |

A width256 partial-height copy preserves the target's remaining physical rows. Terminal storage is created only inside the logical target page. Copying reads the source without materializing source blocks and preserves present-zero blocks unless the selected branch explicitly replaces their topology. These history copies do not run Optimize.

## Limits and evidence

The Document operation accumulates storage and work across source freezing, worker targets, ROI snapshots and history preparation. Costs include validation, guarded bitmaps, stack growth, votes, source retention, probes, COW blocks and comparisons. Its physical selection witness precharges two complete scans, with cancellation checks on each row. It prepares history capacity before a final check of source bytes, identities, selection generation and Document ownership; publication then performs no allocation or callback. Rejected stale work preserves a newer reentrant edit. These limits, checked geometry, safe cell writes and atomic failure are modern policies.

Static evidence uses PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan supplies query `57A560/63BC20`, driver `57A670`, DPI edge transforms `61F770/61F9A0`, worker `6614D0`, cleanup `660B70 -> 5E8700 -> 5E7120/5E7530/5E7BD0`, and history binding/replay `44C4E0/44C690/44C8F0`. rcwCmn supplies `GetBlockArea`, `OptimizeBlock1Bit`, depth-specific Copy and CopyAll. Native binding and replay call plane `63B830/63B840`, both of which increment the dirty counter. `43CDD0 -> 61F4E0 -> 60DA40` checks that live counter, and Save clears it through `43CE60 -> 61F530 -> 63B820`.

`tests/filter_dust_tool_contracts.cpp` checks marked/busy admission and execution, empty-ROI prelude, seven-depth zero-size probes, lookahead, raw2 predicates, unsigned voting, same-value damage, mixed-DPI forward cells, negative offsets, partial-carrier Optimize, safe cell crossings, companion lookup/cursor behavior, cumulative limits and cancellation/allocation rollback. `tests/filter_dust_history_contracts.cpp` checks literal packed/raw copies, seven-depth topology and ROI replay, same-value history, storage/dirty-only publication retaining both history directions, Save/Undo/Redo dirtiness, detached owners, target reordering, allocation/stop rollback, late reentry and selection witness limits. These are core tests from static reconstruction. Original runtime pixels, arbitrary x87 state, UI gestures, Windows, mouse and physical pen validation remain unverified.

```sh
cmake --build build/macos-arm64 --target paintman_filter_dust_history_contracts paintman_filter_dust_tool_contracts paintman_filter_dust_contracts paintman_filter_tool_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_clipboard_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_selection_indication_history_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_dust_history|filter_dust_tool|filter_dust|filter_tool|filter|filter_selection|document_history|native_cel_interop|clipboard|floating|floating_transform|selection_indication_history)_contracts$'
```
