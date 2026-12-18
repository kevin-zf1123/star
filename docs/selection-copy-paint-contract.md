# PaintMono COPY contract

```cpp
struct SelectionCopyOptions { std::int32_t copy_paint_and_line{1}; };
auto packet = document.copy_selection(SelectionCopyOptions{1}, {});
```

The [COPY coordinator](selection-copy-contract.md) admits canonical PaintMono `11000800` and Gray `11001000` owners. Their ordinary raster children retain raw seven-depth COPY and live full-clone behavior. The additional no-live PaintMono fold checks the first exact-family main-line offscreen. If it passes the gates, the worker folds it into the copied paint before white-key and selection masking. It does not cut either source, add history or introduce an OS clipboard/UI route.

The original `copy_selection(stop = {})` entry uses the default preference1. The options overload requires an explicit second stop argument, preserving the existing `copy_selection({})` call. Options are captured by value before preparation. The signed int32 preference is truth-tested; negative and other nonzero values enable the fold. This is an explicit core argument, without a new PFF owner. The production UI persists the preference through the resident workflow.

## Source certificate and gates

| Owner | Admitted child families |
| --- | --- |
| General, Select, RasterIndicator | Existing `10000001` certificate. |
| PaintMono `11000800` | `10000001`, paint `12100001`, main line `11110002`. |
| Gray `11001000` | `10000001`, paint `12100001`, main line `11110001`. |

The existing canonical metadata, physical tile, factory WH, source witness and resource requirements apply. Ordinary copying covers all seven actual depths. A special fold requires all these gates:

1. No live floating holder; owner is exactly `11000800`, copied child is exactly `12100001`, and `copy_paint_and_line != 0`.
2. The first source child with exact family `11110002` exists, is visible and is unselected. A hidden/selected first match does not cause a search for a later match.
3. The paint offscreen uses one of the seven canonical depths and a finite positive DPI. The projected request edges fit signed32.
4. The companion has canonical backing at one of the seven depths, matching owner WH and internally consistent Common/offscreen metadata. Its own DPI may be a different finite positive value.

The four raw request edges are `(selection.bounds + selection.origin - owner.rawXY) * primaryDPI / ownerDPI`, each truncated toward zero. FullPlane still copies all primary backing, while the fold uses that projected request. Companion DPI, XY, density and fixed color do not alter its source sampling. Busy and companion runtime-operability add no gate. A second selected owner can also make the companion an independently copied child.

Actual depth below32 uses the existing native three-pass destination-format terminal, restricted to the projected request. High-depth CommonCopy3 clamps negative destination coordinates without advancing the source cursor. Malformed companion backing rejects atomically. These transfer rules are separate from original x87/native-font runtime acceptance.

## Payload and physical storage

| Selection state | Payload order |
| --- | --- |
| FullPlane1 | Primary physical CopyAll, then companion fold. No white-key or mask. |
| Rectangle2 | Primary raw Copy, fold, then actual32 primary mode5 white-key. |
| Mask3 / VectorIndicated4 | Primary raw Copy, fold, actual32 primary mode5 white-key, forward mask and native destination Optimize. |

The fold follows `5EAC70`'s high-depth terminal: CommonCopy3, Blend mixer, baseColor0, forceSource0 and whiteSkip1. It visits present companion blocks, including A0/white blocks, and establishes destination writable backing before pixel gates. Missing source blocks do not materialize destination storage. With the certified nonnegative same-XY request, no extra terminal block is visited.

Companion depths1/2/8 use zero tint and therefore change no pixel, while present blocks can still create transparent-white backing. Depths16/24/32/64 sample through Get32BitColorFast. Byte-alpha0 and byte-RGB white skip; actual64 low bytes are discarded before the existing native32/64 Blend helper. This is independent of companion Common material settings.

Strong arithmetic controls are part of the executable contract:

- Primary32 white/A128 plus companion black/A128 yields `(85,85,85,192)`. Applying white-key first would produce a different result.
- Primary64 white/A8080 plus sampled black/A80 yields RGB `551D` and alpha `C080`.
- Companion64 `(12AB,56CD,9AEF,80FF)` over primary A0 yields `(1212,5656,9A9A,8080)`.

The partial mask runs after folding and can prune the resulting transparent blocks. FullPlane/Rectangle retain present backing introduced by skipped companion samples. Primary A0 channels and edge padding survive raw CopyAll and COW. Final packet blocks remain independent of both source planes.

## Live cloning, consumers and limits

Live PaintMono/Gray COPY clones every raw child, including hidden or unselected ones, and never applies this preference/fold again. The prior Common full-clone, field14 default, current/selected normalization, raw frames/XY, omitted delta/target and producer-relative provenance rules remain. It leaves live identity, clocks, selection, indications and history unchanged.

The existing explicit foreign packet importer recalculates FloatingKind from the receiver. A single eligible PaintMono packet becomes PaintMono only when the receiver has the corresponding owner; otherwise it remains General. Import, content-selection and finalization use the existing foreign contracts. Resident same-document and foreign destination resolution is defined by the [workflow contract](selection-clipboard-workflow-contract.md).

Raw preparation, companion lookup and present-block visits, new/COW destination backing, key/mask/Optimize, final physical deep copy and the existing one no-live indication tail share the coordinator's storage and work counters. Metadata and map capacity are reserved before allocation. Fold COW/initialization and final copies charge physical bytes as work; rows/blocks poll stop. Source witnesses and final no-throw publication preserve newer delivered state, existing Redo, selection and original archive identities on failure. Ordinary dirty/history behavior is unchanged. ExactRaw eligibility still depends on whether the indication tail changes persisted fields.

Static authority:

- preference default/nonzero and exact companion gates.
- PaintMan Win32: primary copy, first-companion fold, white-key and mask order;95143–95162/869615–869662 ordinal-zero lookup.
- PaintMan Win32: request origin/owner translation and native DPI projection.
- PaintMan Win32: high-depth `5EAC70` CommonCopy3/Blend arguments;916320–916475/916827–916964 Mono/Gray factory;947067–947160 child default modes and explicit clone recovery.
- rcwCmn Win32: negative-destination and source getter clipping;168050–168256/168287–168448 low/high depth sampling, backing and terminal cursor.
- rcwCmn Win32: native byte/WORD Blend formulas, independently calculated for the literal controls above. No original executable was run.

Focused macOS arm64 validation passes156 PaintMono COPY checks,277 ordinary COPY checks and16/16 related CTest targets (186.61s). The focused build also rebuilds the actual `paintman_process` C++ consumer.

```sh
cmake --build build/macos-arm64 --target paintman_selection_copy_paint_contracts paintman_selection_copy_contracts paintman_clipboard_contracts paintman_paste_content_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_native_storage_contracts paintman_native_cel_interop_contracts paintman_selection_contracts paintman_selection_carrier_contracts paintman_selection_indication_history_contracts paintman_vector_indication_contracts paintman_selection_color_command_contracts paintman_layer_selection_bridge_contracts paintman_selection_layer_bridge_contracts paintman_document_history_contracts paintman_process -j6
ctest --test-dir build/macos-arm64 -R '^paintman_(selection_copy_paint|selection_copy|clipboard|paste_content|floating|floating_transform|native_storage|native_cel_interop|selection|selection_carrier|selection_indication_history|vector_indication|selection_color_command|layer_selection_bridge|selection_layer_bridge|document_history)_contracts$' --output-on-failure
```

Direct controls cover FullPlane/Rectangle/Mask/state4 ordering, exact32/64 Blend literals, all seven companion depths, positive16-gray/24-black sampling, A0/white/zero-tint backing, no extra terminal block at256, first-match/preference gates, multi-owner child selection, companion Common-field independence, primary padding/latent RGB, foreign import/finalization, live no-fold cloning, ordinary seven-depth Mono/Gray, legacy bare-`{}` call compatibility, captured options under allocator delivery, malformed/unsupported source rejection, allocation failure, fold/final-copy cancellation and aggregate storage/work limits. Changed Markdown local references and the three ledger markers are checked separately. The [Chinese mirror](zh/selection-copy-paint-contract.zh.md) has the same certificate. Original runtime, Windows, devices, mouse control, UI/OS clipboard and printer validation are excluded.
