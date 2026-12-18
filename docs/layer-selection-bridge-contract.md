# Layer to selection contract

```cpp
bool Document::layer_to_selection(const std::string& label,
                                  std::stop_token stop = {});
```

This core command implements the bounded bitmap route of `SELECT_LAYER_TO_SELECT` (public40323/local0x1906). A missing current root or a current family other than `0x10008000` returns false without history. A matching-family source that is malformed or outside the decoded source certificate throws before publication. The command binds that owner's runtime identity before settling any floating image. It reads the same owner's resulting child0 bitmap after settlement, independently of the current plane index. Owner/child selected, visible, locked and operable flags, density, opacity mode, color and child XY do not participate in this route.

The source certificate requires a single normal `0x10000001` depth1 raster child0, finite positive actual DPI, matching child/offscreen WH/depth/DPI, valid8192-byte MSB-first tiles and zero physical edge padding. Owner depth is1; owner DPI may differ from the source offscreen and the live selection. No DPI resampling occurs. Other actual depths, specialty offscreens, arbitrary header mismatches and nonzero physical tails remain outside this certificate. The runtime selection model represents a canonical live carrier whose owner/child/offscreen dimensions and DPI agree.

This is a headless C++ consumer. CEL and DGA do not persist `RegionSelection`; no CLI command writes an apparently converted CEL while losing the result. The inverse persistent export has its own [selection-to-layer contract](selection-layer-bridge-contract.md). UI routing and ConvertPaste are specified in the [workflow contract](selection-clipboard-workflow-contract.md).

## Clear and carrier positioning

The worker clears the old carrier backing, selection state, bounds, indication cache and origin, while retaining the live carrier dimensions and actual DPI. Its subsequent positioning uses the source owner's raw XY and the old live dimensions, rather than the source bitmap dimensions.

For page `[0,0,PW,PH]`, old live size `(W,H)` and source origin `O`, compute `I = ([O,O+(W,H)] ∩ page)`. A nonintersection becomes the empty rectangle at0. If I covers the whole page, no growth occurs. Otherwise each positive uncovered gap gains1; left/top gaps round up to multiples of256, while right/bottom gaps remain that integer distance. With these left/top pads and right/bottom additions:

```text
newWH     = (W + padL + gapR, H + padT + gapB)
newOrigin = O - (padL,padT)
```

Independent controls for an8×8 page and8×8 live carrier:

| Source raw XY | New carrier | New origin | Empty-source bounds |
| --- | --- | --- | --- |
| `(4,-2)` | `264×11` | `(-252,-2)` | `(256,0,0,0)` |
| `(-4,0)` | `13×8` | `(-4,0)` | `(0,0,0,0)` |
| `(20,20)` | `17×17` | `(20,20)` | `(0,0,0,0)` |
| `(0,0)` | `8×8` | `(0,0)` | `(0,0,0,0)` |

These are native coordinate rules. They are not corrected into an intuitive source-owner translation. If the first row's source has bit `(2,1)`, the resulting bit remains at carrier `(2,1)`, which maps to document `(-250,-1)`.

## Extent and physical Copy1

The source's tight logical selected-bit extent E is scanned without modifying or optimizing its backing. Source present-zero blocks do not create an extent. For a nonempty E, same-coordinate Copy1 uses E's original left/top at both source and destination; it clips writes to the two physical carriers, without page clipping or adding the carrier growth padding. The result is always Mask state3 with the original E as bounds, even if every destination write clips away. For an8×8 live carrier and1024×8 source containing only bit `(900,0)`, the output remains8×8 with no present blocks, state3 and bounds `(900,0,1,1)`.

Copy1 preserves native ownership distinctions:

- Exact complete source/destination coverage uses CopyAll and preserves source absent/present-zero/present-live blocks.
- A missing full aligned256² fragment stays absent. A partial missing fragment materializes a zero destination block.
- A present source fragment materializes its destination block even when zero.
- A partial-width fragment advances its destination cursor after the final row. A256 boundary inside the destination can therefore materialize the next zero block. The full-width raw-row branch has no such advance.
- Present-zero blocks outside E are not copied. No output Optimize follows.

For page/live/source768×512, bits `(1,0)` and `(513,255)` give E=`[1,0,514,256]`. With middle tile(1,0) absent, output presence is `{(0,0),(0,1),(2,0),(2,1)}`. A present-zero middle tile adds only(1,0). Source tile(1,1), outside E, is ignored. Both terminal tiles contain zero bits. The output mask owns an independent copy of its logical bits and presence.

If the source has no selected bits, the command retains the positioned clear header from the previous section and still records history. It does not publish state3 or keep a mask. Source present-zero backing remains unchanged.

## History, publication and limits

One admitted call records one Undo step, including an empty result. Without floating content it is selection-only and preserves ordinary content dirty state and artwork. With floating content, settlement precedes reading the bound source and shares the selection Undo step. Undo restores the old selection/floating content and settlement artwork; Redo restores the prepared result. The command never inserts a layer or imports the source's style.

Existing unpaired selection-history rules apply: saved state4 restores as state3, indication caches are regenerated and same-size restores retain live carrier DPI. A saved state0 contains no origin/bounds snapshot. Thus an empty source's first execution may leave a nonzero positioned clear origin, while its Redo clears to origin0 and empty bounds and retains the then-live carrier dimensions/DPI. This command does not introduce exact paired selection snapshots.

The rebuild prepares source witnesses, bitmap, floating settlement, indication refresh and history privately. It checks stop, document/selection/floating currency, source identity/layout and bytes, borrowed-mask mutation generation and application indication state, shared temporary layers, grid/guide/path and history currency after preparation, then publishes with a no-throw swap. Allocation failure, invalid data, stop or stale input leaves the candidate unpublished and preserves newer delivered state and any existing Redo branch. This is a modern atomicity policy; the original enqueues history before bitmap work and has no equivalent cancellation/rollback guarantee. Document and borrowed backing access remain serialized under the [layer workflow ownership contract](layer-plane-workflow-contract.md).

The source and live mask dimensions must fit raw coordinates and the backing representation. The bitmap worker accounts for retained source copies, including dense masks and physical tile visits; shared floating/history/indication helpers retain their own existing limits. Coordinate overflow, invalid tile maps, unsupported headers, excessive growth and unsafe resource totals reject. The method adds a C++ symbol without changing public data layout or CEL/DGA schemas.

## Static source and validation

Authority is PaintMan6.6.0 static ASM:

- PaintMan Win32 query;174042 router;1044383–1044519 worker6759C0.
- PaintMan Win32 selection/floating history prelude6752B0;881653 positioning614E00;882512 clear6156B0;882578 commit615740;95120 rawXY43A670.
- PaintMan Win32 carrier growth61FD70;899985/947624 AllocateRect propagation;119537 selection snapshot;120395/882849 replay.
- rcwCmn Win32 logical GetExtentRect;215671–216661 Copy1;215819 full-surface shortcut;216076/216105 missing-block branches;216278/216464 partial-width terminal cursors;223907 AllocateRect.

[The layer selection test](../tests/layer_selection_bridge_contracts.cpp) covers positioning, mixed DPI, sparse and empty blocks, floating settlement, source and selection changes, allocation failure and undo. A selection layer can contain many coordinates sharing one physical block. Importing it must preserve each coordinate's source bytes even if the editor changes the storage ownership.

```sh
cmake --build build/macos-arm64 --target paintman_layer_selection_bridge_contracts paintman_selection_layer_bridge_contracts paintman_selection_contracts paintman_selection_carrier_contracts paintman_selection_invert_contracts paintman_selection_morphology_contracts paintman_selection_indication_history_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_layer_plane_contracts paintman_document_history_contracts paintman_native_storage_contracts paintman_native_cel_interop_contracts paintman_vector_indication_contracts paintman_vector_paint_document_contracts paintman_selection_tools_contracts paintman_selection_target_contracts paintman_paste_content_contracts -j6
ctest --test-dir build/macos-arm64 -R '^paintman_(layer_selection_bridge|selection_layer_bridge|selection|selection_carrier|selection_invert|selection_morphology|selection_indication_history|floating|floating_transform|layer_plane|document_history|native_storage|native_cel_interop|vector_indication|vector_paint_document|selection_tools|selection_target|paste_content)_contracts$' --output-on-failure
```
