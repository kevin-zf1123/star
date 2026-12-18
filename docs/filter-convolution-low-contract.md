# Fixed convolution at low depth

## Interfaces and target profile

```cpp
FilterResult apply_filter(Raster&, FilterKind, const FilterSettings&,
    const FilterExecutionOptions&, std::stop_token = {});
FilterResult apply_filter_region(Raster&, FilterKind, const FilterSettings&,
    Rect, const FilterExecutionOptions& = {}, std::stop_token = {},
    const std::optional<RasterSelection>& = {});
FilterResult apply_filter_region(DocumentData&, FilterKind,
    const FilterSettings&, const std::optional<Rect>&, std::stop_token = {},
    const std::optional<RasterSelection>& = {});
```

These public core entries accept `std::monostate` settings for `SharpSoft`, `SharpHard`, `BlurSoft` and `BlurHard`. The ordinary 32/64-bit path applies the existing fixed kernels. The low-depth path follows the native worker's depth branches:

| Raster depth | Canonical color order | Low-depth execution |
| --- | --- | --- |
| 1, 2, 8, 16 | 0 | Successful content no-op, returned as `Unchanged`; retain every byte and missing tile |
| 24 | 4 | Identity copyback of stored BGR and padding; materialize a missing top-left tile as white before selection |

The four presets have identical low-depth behavior. Plane mode 4/5 and explicit execution options retain that behavior. The worker uses the actual raster depth. Bounds and coverage follow the [selection contract](filter-selection-contract.md): Raster coordinates are target-local; Document bounds translate by the owning layer origin and coverage is owner-local. Selected Document targets require matching document, owner, plane Common and raster DPI.

The [ordinary fixed-filter Document drivers](filter-convolution-document-contract.md) provide native query/marked traversal, inverse-DPI copyback and Boolean typed history independently of these Raster/DocumentData adapters. Their RGBA calculation materializes the complete source before selection; mode4 convolves alpha alone.

## RGB24 storage and selection

The native binder creates a temporary surface with matching depth, dimensions and DPI, and copies the complete source into it. Its convolution worker writes only 32/64-bit targets, so RGB24 temporary bytes remain identical. Before checking selection or visiting pixels, copyback write-locks source and temporary at `(0,0)`. A missing top-left tile therefore becomes a complete white BGR block, including its physical padding.

| Input backing | Successful output |
| --- | --- |
| Top-left tile present | Retain the same physical bytes and backing pointer |
| Top-left tile missing | Allocate exactly that tile, filled with `0xff` |
| Other tile present | Retain the same physical bytes and backing pointer |
| Other tile missing | Keep absent |

This top-left allocation occurs with disjoint bounds, an empty rectangle or zero mask coverage. Selection gates copyback samples after allocation; it does not suppress that storage effect. A 257-by-257 image with only tile `(1,1)` present, selecting `(256,256)`, finishes with tiles `(0,0)` and `(1,1)` present. Tiles `(1,0)` and `(0,1)` stay absent. A zero mask gives the same topology.

RGB24 copyback copies four bytes per selected sample with a three-byte stride. The fourth byte belongs to the next physical pixel or row. Source and temporary bytes are equal, so the rebuild can omit these identity copies and retain existing backing. At physical local coordinate `(255,255)`, the fourth byte lies outside the complete tile. If an existing or newly materialized tile has this logical sample selected, the rebuild rejects the complete candidate before accessing an unowned byte. A mask or rectangle excluding the sample permits execution; an absent non-top-left tile is skipped. This atomic refusal is a modern safety policy, not a defined native value for the unowned byte.

## Publication, history and limits

Successful RGB24 materialization returns `Applied`. Its `changed_pixels` is the logical area of the top-left tile: missing pixels acquire opaque white storage. Existing identity output returns `Unchanged`, including a selected RGB24 impulse. Low-depth 1/2/8/16-bit bypass also returns `Unchanged`.

The worker stages allocation privately and preserves all original bytes and pointers on cancellation, allocation failure, malformed input or unsafe access. Document execution publishes all consumed targets atomically and sets `pixels_changed` only on modified planes. Its existing target policy processes only the current plane in mode 4 and visible raster siblings otherwise. A later rejected sibling publishes none of the earlier changes.

Callers use `modified()` to decide whether to publish a `Document::transact` history item. A successful low-depth bypass retains history and dirty state when the caller skips publication. The native driver instead treats Boolean worker success as a completed filter and can record history without a content difference; that driver policy is separate from the core result. Undo/Redo of a published RGB24 materialization restore complete physical backing and missing topology. Canonical CEL/DGA saving applies its independent [Optimize contract](native-storage-contract.md); a white RGB24 block survives it.

Targets require positive finite DPI, positive dimensions in the raw coordinate range, a representable area, in-range tile keys and exact tile byte counts. Storage and work accumulate across all low-depth siblings. Work accounts for tile visits, two logical scans for RGB24 and complete physical initialization when needed. Storage accounts for retained source backing, tile-map overhead and private white backing. See [resource accounting](resource-accounting-contract.md). The rebuild omits native temporary copies whose bytes are provably identical.

## Static sources and behavior checks

The selected targets are PaintMan 6.6.0.0 x86 and rcwCmn 6.5.8.0. PaintMan binds the four presets through `65F650`, `65F760`, `65F870` and `65F980` to `6579F0`. That wrapper clones the source, calls `651C30` and, on success, calls `656980` while retaining the original worker Boolean. `651C30` admits convolution branches only for depth 32/64 and returns success for the other depths; `656980` admits depth 24/32/64 and returns false for 1/2/8/16. Its `(0,0)` locks precede the ROI; `657042` checks source block existence, and `657228` copies four BYTE lanes.

rcwCmn maps RGB24 vtable `+0xe0` to `RCVOffscreen24Bit::Copy`. Its thunk appends a zero extra argument to `CommonCopy`; full-surface matching dimensions, zero origins and equal depth select `CopyAll`. `CopyAll` preserves complete physical source blocks and missing topology. `RCVOffscreenAutoLock::Lock` with a valid cursor reaches `SetCurrentBlock` and `LockBlock`; the RGB24 `ClearBlock` virtual slot fills each new physical block from the default `0xffffff`. The convolution worker's `(-1,-1)` locks have no valid block, so the lower-depth bypass retains missing topology.

`tests/filter_convolution_low_contracts.cpp` checks all four presets at 1/2/8/16/24 bits, modes 4/5, an independent RGB24 impulse and sentinel padding, empty/disjoint/holed selection, top-left materialization, skipped missing tiles, selected physical-tail refusal, shared limits, malformed input, cancellation, allocation failure, mixed-depth Document targets, whole-request rollback, actual history and canonical CEL save/reopen.

```sh
cmake --build build/macos-arm64 --target paintman_filter_convolution_low_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_auto_contrast_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_convolution_low|filter|filter_selection|filter_rgb24|filter_auto_contrast|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

These checks establish rebuilt core behavior against static recovery. Original runtime pixels, other original versions and platform/device acceptance remain separate. Ordinary command acceptance uses the Document driver; sampled previews retain their RGBA boundary. This contract adds no CLI filter syntax.
