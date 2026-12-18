# Clear menu contract

`execute_clear_menu` implements the settled PaintMan Clear action across physical owners and children. It stages raster and vector edits, binds their native history items in order, and publishes one compound command followed by one selection-indication refresh.

```cpp
bool can_clear_menu(const DocumentData&, const RegionSelection&,
                    std::uint32_t application_flags) noexcept;
ClearMenuResult execute_clear_menu(Document&,
    const ClearMenuOptions& = {}, std::stop_token = {});
```

`ClearMenuOptions::application_flags` overrides the document setting, which otherwise falls back to the selection's vector flags. `ClearMenuResult` separates worker execution, storage changes, history creation, raster/vector item counts, erased vector objects and document damage. A refused, cancelled or stale operation reports no unpublished effects.

## Targets and selection

The default query follows `45AC30 -> 66E480(view, 0, 1)`. It examines visible, selected, runtime-operable owners in the native registry. A visible raster child enables the command for a nonzero selection state. Child selection, busy, scope and operability flags do not participate in that raster query. With vector application bit 0 clear, a visible vector child uses the owner's scope marker; with bit 0 set it requires a nonzero selection state.

The action follows `66E730` independently of the query. It visits visible, selected, runtime-operable owners in physical order, excluding the native helper families `40000200`, `40000800` and `48040800`. A coarse owner/selection miss skips raster owners, and skips vector owners when application bit 0 is set. If bit 0 is set and the selection state is zero, the action returns before history or indication refresh.

The current child's opacity mode 4 selects the AlphaCopy branch for the whole command and restricts execution to the current owner and child. Otherwise each visible, selected raster child executes regardless of child busy, operability, scope or vector category flags. The selection states dispatch as follows:

| State | Raster worker |
|---|---|
| FullPlane (1) | Destroy every stored tile |
| Rectangle (2) | Clear the raw rectangle mapped through Common DPI |
| Mask / VectorIndicated (3/4) | Clear through the actual bitmap carrier and actual offscreen DPI |
| Any nonzero state with current mode 4 | Copy bitmap alpha into the current offscreen |

States 3/4 require actual bitmap backing. For mode 4, states 1/2 may construct a bounded bitmap from the stored selection rectangle. A vector state-4 route that consumes a selection cache also requires its actual Select208 cache.

## Raster storage and coordinates

For selection bounds `B`, selection origin `S`, owner origin `O`, owner Common DPI `Do` and child Common DPI `Dc`, history binds:

$$
H = \operatorname{trunc}_{\text{edges}}((B + S - O) D_c / D_o)
    \cap \operatorname{OffscreenRect}.
$$

The arithmetic uses the project's binary64 contract. History and execution deliberately have different coordinate sources for mask and AlphaCopy routes. FullPlane still binds the stored rectangle `H` although its worker destroys all tiles. Undo restores only that bound rectangle.

Rectangle Clear deletes a tile only when the raw rectangle covers its nominal 256-by-256 physical block. Partial tiles retain their allocation, including a logical edge tile whose visible pixels have all been cleared. Rectangle Clear does not run Optimize.

Mask Clear uses `n = trunc(actualDestinationDPI / actualSourceDPI)`. A lower destination DPI returns false without cleanup. Otherwise the worker follows the source-block, destination-block and signed pullback divisions of the native loop. Fastest cursor addressing may cross a physical row into padding inside the same allocation. An address outside that allocation refuses the whole operation. A visited pair of backed blocks reports success even when every source bit is zero. Cleanup optimizes the mapped original request, including parts outside the carrier that received no writes.

AlphaCopy clips a negative destination by shortening width/height while retaining the original source origin. A backed zero source block can allocate destination cursors; an absent source block is skipped. A set source bit writes:

| Depth | Raw result |
|---|---|
| 1 / 2 / 8 | 1 / 3 / 255 |
| 16 | `0x00ff` |
| 24 | black RGB |
| 32 / 64 | alpha zero with the original RGB retained |

AlphaCopy does not run Optimize and contributes no ordinary raster damage. Normal Clear uses zero for depths 1/2/8/16, white RGB for 24/32, and white RGB48 with alpha zero for 64. Mask cleanup follows native depth-specific Optimize rules; notably RGB24 tests black bytes, and full versus edge 2-bit blocks use different transparency tests.

## Vector workers and history

Paint212 enters the owner prelude when it is in scope, or when application bit 0 is set with a nonzero selection. Prelude entry requires one Paint history item even when category bits `0x300` are zero. The prelude processes its vector children once; physical raster companions still execute. Generic children outside the prelude use ordinary Pure/Vert workers. Paint materializes pending Regions after each generic Pure child, while its prelude materializes once after all participating children. Select208 never performs that Paint materializer.

Each raster child contributes one history item before its worker result is considered. Nonempty `H` copies that ROI and sets the raster-modified latch. Empty `H` contributes an empty item without a plane snapshot or dirty latch; execution, Undo and Redo of that empty item preserve an otherwise clean document. Paint history follows the owner's raster items. A generic Vert collector uses one VecDraw item gated by the actual Scope rectangle. Its history window includes Scope and old/new Line damage bounds so Lines crossing a narrow Scope remain fully restorable; this is a reconstruction safety extension and does not change reported damage. FullPlane uses a null vector history ROI.

Pure and Vert children retain separate topology ownership. Line-only ordinary Vert deletion under Paint or Select uses the Vert deep-release path. Grouped marked/Full operations retain the native grouped path; consumed Vert curves with null Region sides are refused before publication instead of substituting ordinary deletion. Native partial Paint history copies LC references for Vert children without activating their independent MC backing. The reconstruction therefore captures, clears and replays each independent Vert child in full, including out-of-window Lines and isolated Vertices, while keeping Border, Pure and Paint history scoped to the original ROI. Shared or external Vert ownership refuses this safety envelope; it is a modern repair rather than a claim of native partial-copy behavior.

The history helper follows every eligible owner entrance, including raster owners and owners that create no items. Same-owner storage-only Clear retains the old helper baseline. Visiting another owner changes that baseline; the final return to the current owner captures its post-Clear storage. Explicit Select208 history support applies to this Clear helper without changing the saved-file operability gate.

The outer command contains all generated items. A storage-only generic vector write does not manufacture a history item. Empty commands still refresh indications unless the bit-0/state-0 early return applies. If a native materializer changes geometry but reports zero damage, the reconstruction retains its old/new geometry footprint for partial history safety while leaving reported damage unchanged. Partial Paint history also includes both endpoints of changed MC/LC caches, including zero or reversed caches, so clearing the old owner and copying the new owner use the same ownership scope.

## CLI

```sh
paintman_process input.cel output.cel clear --selection-all --vector-app-flags 769
paintman_process input.cel output.cel clear --selection 10 20 30 40
```

`--layer` and `--plane` choose the current pair, including the global mode-4 branch. Owner and child selection flags still determine the other action targets. The JSON result reports execution, storage, history and raster/vector item counts. The existing `vector-clear` command keeps its single-current-vector-owner contract.

## Admission and evidence

The command requires settled artwork. Source capture, worker allocations, history snapshots and indication refresh share checked storage and work counters. Vector operations also check section sizes, counts, reference occurrences and child lists. Cancellation, source changes, invalid topology and resource refusal discard the private candidate and preserve existing history and Redo.

Clear materializes pending Regions in deterministic packed-ID order, equivalent to page number followed by slot number. The native `5C1E10` instead sorts Region pointers; `562DD0` maps an ID to `pageBase[id >> 5] + 0x68 * (id & 31)`. CEL does not retain cross-page addresses, and different page orders can change allocated Region/Face IDs. The reconstruction order preserves deduplication, related-Region suppression, inactive-slot skipping and live-slot reuse; it does not reproduce an unknown native heap layout. Other spatial topology operations retain their own pointer-order admission.

The vector workers retain their documented topology and other native pointer-order boundaries in the [vector menu contract](vector-paint-menu-contract.md). The default query excludes the special LAYP query mode. Legacy Temp20000100 construction, unowned native memory accesses and opaque eligible storage remain outside admission.

Evidence comes from static PaintMan/rcwCmn disassembly and local headless behavioral tests. Native anchors include query `66E480`, action `66E730`, history binding `449570`, cache helper `44ABA0`, raster mask `5E8700` dispatch, and rcwCmn AlphaCopy. No Windows process, physical pen, mouse-control or UI validation is implied.
