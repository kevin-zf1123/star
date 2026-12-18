# Selection to layer contract

```cpp
bool Document::selection_to_layer(const std::string& label,
                                  std::stop_token stop = {});
```

This core command implements the bounded canonical-carrier route of `SELECT_SELECT_TO_LAYER` (public40322/local0x1905). It appends one raster selection layer and records one AddLayer item. It reads the document's runtime `RegionSelection`, independently of the current artwork layer or plane. It preserves that selection and any floating payload without settlement. The inverse layer-to-selection command, ConvertPaste and menu wiring remain separate.

## Carrier and output

The output is family `0x10008000`, with exactly one `0x10000001` raster child. Owner width, height, actual DPI and raw XY come from the selection carrier, independently of page dimensions or DPI. It is not a tight-bounds crop and performs no resampling. Owner depth1, density50, mode1 and color0 follow the canonical runtime carrier. The child is depth1/density100/mode1, fixed-color `0xffff00007fff0000`, rawXY0, current and selected. Both typed positions remain native null Length `(0,-1,0)`. The normal bound-host projection makes the new owner current/selected and leaves it visible.

Names use the existing rebuild layer/plane factory labels. Native creation uses resource0x4E50 for the exported owner and0x4E64 for the source child; their localized string bytes have not been recovered and are not claimed equivalent. Arbitrary imported carrier Common fields, multiple children, mismatched Common/offscreen headers and nonzero physical edge padding are outside the `RegionSelection` source certificate. No native schema or public structure layout changes; the new C++ method is additive.

| Runtime state | Export |
| --- | --- |
| Cleared0 | Return false without creating a layer or history. |
| FullPlane1 / Rectangle2 with a mask | Copy the actual mask, including bits outside controller bounds. |
| Mask3 / VectorIndicated4 | Require actual bitmap backing and copy it. The vector indication cache is not read or normalized. |
| Lazy FullPlane1 | Require origin0 and bounds exactly equal to the current page; reconstruct fresh page∩carrier backing. Other lazy full snapshots require a materialized mask. |
| Lazy Rectangle2 | Reconstruct fresh RectFill(bounds∩carrier), retaining the requested controller state and origin. Empty coverage still creates a layer/history. |

Materialized input preserves each present-live, present-zero and absent physical256×256 block. Every output block owns independent8192-byte MSB-first backing. The current mask model represents logical bits and block presence; fresh padding is zero. Controller bounds never clip a materialized source. At lazy fill edges, only nonempty intersecting blocks are allocated, with no extra terminal cursor block and no Optimize.

Independent byte controls for a257×257 carrier:

| Request LTRB | Result |
| --- | --- |
| `[-2,-1,2,1]` | Only tile(0,0), byte0=C0. |
| `[255,255,257,256]` | Tile(0,0) byte8191=01; tile(1,0) byte8160=80; no tile at y1. |
| `[256,256,257,257]` | Only tile(1,1), byte0=80 and all other bytes0. |
| `[8,4,8,5]` | No blocks, but one new layer and AddLayer item. |

Canonical CEL/DGA saving remains a separate consumer: its existing Optimize removes all-zero raster blocks while preserving selected bits and survivor padding. Export does not optimize the live layer. The tests distinguish live CopyAll ownership from subsequent canonical-save behavior.

## Publication and history

Insertion always appends to the root's end, rather than using current+1. For four old layers with current0, export produces index4/current4; Undo removes it and selects old index3, and Redo reinserts/selects4. AddLayer does not capture the old current index or a region-selection snapshot. A newer selection assigned after export therefore survives Undo/Redo. The same detached layer object retains subsequent name changes and physical backing. Existing floating source bindings remain valid and later writeback still reaches the original artwork.

The candidate's bitmap, block metadata and visits are admitted before output tile allocation. The worker checks carrier dimensions, pixel counts, retained data, output, structural metadata and visits, including tile initialization. Invalid states, absent required masks, invalid DPI, negative bounds sizes, signed-coordinate overflow and unrepresentable lazy FullPlane snapshots reject before publication.

The shared AddLayer helper prepares the new layer array, floating remap, attached Paint-manager work, label record and undo capacity before its final publication callback. That callback rechecks stop, document/selection generations, page binding and mask mutation generation. Only then do no-throw moves publish one history item and the new layer. Tile allocation, final structural allocation and label allocation failures/cancellation preserve artwork and both history branches; a newer delivered selection or physical mask mutation is retained while the stale candidate rejects. Preparation and use require serialized access to the document and borrowed backing, following the existing [layer workflow ownership contract](layer-plane-workflow-contract.md).

This prepare-then-publish policy is a modern safety extension. The native worker creates and inserts the layer before its import/history tail and has no cancellation poll or equivalent atomic rollback guarantee.

## Production CLI

```sh
paintman_process input.cel output.cel selection-to-layer --selection 255 255 2 1
paintman_process input.cel output.dga selection-to-layer --selection-all
```

Selection is explicitly supplied runtime state, not loaded from CEL. The existing CLI rectangle parser requires positive dimensions; a rectangle entirely outside the carrier still exports an empty layer. The core API also admits a zero-size active Rectangle. Missing or conflicting selection options, artwork target options and invalid output extensions reject without replacing an existing output. The normal CEL/DGA format switch and atomic file writer remain in use. JSON reports operation, performed, history_recorded, layers and index.

## Static source and validation

PaintMan6.6.0 static authority:

- PaintMan Win32: active-state query;174029 execute router;1044165–1044375 worker675760.
- PaintMan Win32 (`43B110` mode0),115098 (`447B60`),870041 (`60DF80` append),869926 (`60DEB0` pointer lookup),869794 (`60DDA0` current/selected).
- PaintMan Win32 (`61FBB0` Common/child clone),951246 (`63EAB0` actual offscreen copy),881570/915814/868471/898781 (canonical carrier/child/Common setup).
- PaintMan Win32/882685` (fresh FullPlane/Rectangle),884428 (indication does not replace bitmap),120697/120774/78094 (AddLayer dirty/detach/reinsert).
- rcwCmn Win32 (`CopyAll`),191637–191986 (`RectFill1Bit`),223841 (nominal block descriptor),143909/149315 (zero clear),151946/38712 (MSB bit order),74109 (null Length).

The core suite passes8297 checks and the actual CLI suite passes46 checks on macOS arm64. Cases cover all active states, lazy/full/materialized differences, independent byte/presence controls, zero padding, out-of-bounds bits, actual carrier DPI/origin, empty output, indication-cache isolation, append/current/history identity, newer selection, live floating, active-target independence, CEL/DGA, pre-allocation work limits, mask mutation, stop and allocation failures through the final structural publication window. All15 focused selection, carrier, invert, morphology, indication-history, floating, transform, layer, document-history, native-storage/interoperability and vector-indication/Paint suites pass (204.21s total). No original runtime, UI widgets, Windows, printer, pen or mouse execution is performed.

Focused validation commands (the regular macOS arm64 build, not a clean/release matrix):

```sh
cmake --build build/macos-arm64 --target paintman_selection_layer_bridge_contracts paintman_selection_layer_bridge_process_cli_contracts paintman_selection_contracts paintman_selection_carrier_contracts paintman_selection_invert_contracts paintman_selection_morphology_contracts paintman_selection_indication_history_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_layer_plane_contracts paintman_document_history_contracts paintman_native_storage_contracts paintman_native_cel_interop_contracts paintman_vector_indication_contracts paintman_vector_paint_document_contracts paintman_process -j6
ctest --test-dir build/macos-arm64 -R '^paintman_(selection_layer_bridge|selection_layer_bridge_process_cli|selection|selection_carrier|selection_invert|selection_morphology|selection_indication_history|floating|floating_transform|layer_plane|document_history|native_storage|native_cel_interop|vector_indication|vector_paint_document)_contracts$' --output-on-failure
```
