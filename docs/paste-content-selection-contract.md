# Selecting pasted content

```cpp
enum class PasteSelection { SourceFrame, Content };

// Document member overloads; FloatingPreviewValidator is Document's alias.
bool Document::paste_foreign_floating(const FloatingSelection&,
    const std::string& label, PasteSelection,
    const FloatingPreviewValidator& validate = {},
    const FloatingTarget* target = nullptr);
bool Document::paste_targeted_floating(const FloatingSelection&, FloatingTarget,
    const std::string& label, PasteSelection,
    const FloatingPreviewValidator& validate = {});

RegionSelection prepare_paste_content_selection(const DocumentData&,
    const FloatingSelection&, const RegionSelection& carrier = {});
```

`PasteSelection::Content` derives a fresh bitmap selection from the prepared floating helper. `SourceFrame` selects the imported capture rectangle and is the policy of the overloads without a policy argument. The standalone clipboard functions expose the same choice through `shrink_selection`; their carrier overloads retain an existing selection surface. With an unspecified carrier, its dimensions resolve to the destination page.

## Import and helper preparation

Import first deep-clones the payload, rebases out-of-page frames, retags DPI and resolves the receiver-dependent floating kind and optional target. Content selection runs after these steps. The standalone helper requires a normalized foreign payload with zero delta and no local source map. It leaves the floating payload, capture frame and tight bounds intact.

Kinds 1 and 3 use the ordinary flattened 32-bit helper; kind 2 uses separate Paint and Line 32-bit helpers. Their storage covers the page/capture union, and the scan uses the tight bounds. The resulting mask resets its origin to zero and retains the existing carrier dimensions and vector flags. It discards the old indication cache.

For ordinary raster helpers, same-DPI and native 2x/4x/8x paths retain raw depth dispatch and the native complement-of-white cache arithmetic. A backed source block materializes every destination block reached through the clipped target grid before density, alpha or depth dispatch can skip pixel writes. A partial final scaled cell can therefore retain a transparent helper block. Missing ordinary source blocks remain absent; same-DPI opaque owners supply the native white fill. Depth 2 and 16 ordinary renderer branches retain their native pixel skip. RGB24 uses the native adjacent-byte read and rejects an access beyond physical backing.

PaintMono helper preparation copies each child at its raw integer owner offset, independently of child DPI, source visibility and density. Exact full-size CopyAll retains sparse topology. Generic Copy32 retains partial missing blocks, delayed release of aligned full missing blocks, and the final cursor visits of its aligned-row and unaligned-pixel branches. Cross-depth copies use native typed Get32 conversion, including latent RGB at zero alpha. Both helper planes participate even when only one contains selected pixels.

## Pixels, bounds and physical blocks

| Floating kind | Selected helper pixel |
| --- | --- |
| General 1 or targeted PaintMono 3 | Primary helper byte alpha is nonzero |
| PaintMono 2 | Either helper has nonzero byte alpha and RGB differs from white |

The tests use independent packed-byte witnesses. For source pixels with zero alpha, opaque white, black at alpha 1 and red at alpha 128, General selects the last three while PaintMono selects the last two. A 64-bit alpha word `0x00ff` becomes byte zero; `0x0100` becomes one. White tests use the resulting helper bytes.

The scanner visits backed helper blocks within the tight bounds. If either helper is backed, a valid piece start materializes the corresponding mask block before testing its pixels. Selected pixels are clipped to the carrier's logical dimensions. Physical tail bits beyond a partial logical edge are ignored while that valid block remains present. A piece whose start lies outside the carrier is skipped. The scanner performs no block optimization.

A nonempty mask publishes Mask state 3 with the selected-bit extent across the complete carrier. It retains visited empty blocks. An empty result publishes Cleared state, drops the fresh mask and suppresses the new floating continuation. Content selection changes selection bounds; it does not crop the stored floating image.

## History and failure

The Document adapter settles any prior floating image before preparing the new import. It records selection history for every admitted paste, including an empty result or a cleared-to-cleared transition. A nonempty import adds the new floating history item and invokes the optional preview validator once. An empty import omits that item and callback. Prior settlement and the import form one Undo/Redo step.

An active floating image participates in `Document::modified()` even before settlement. A selection-only empty import preserves ordinary artwork and clean state; its standalone selection publication can update native vector indication fields under the [Vector Indication Contract](vector-indication-contract.md). Undo restores the previous selection carrier, payload and artwork; Redo restores the prepared immutable result.

Payload validation, helper construction, mask allocation and grouped history complete in a private candidate. Invalid data, unsupported consumer output, resource failure or a throwing validator leaves it unpublished. A reentrant Document mutation invalidates publication and preserves the newer state and its existing Redo branch.

## Limits and evidence

Converted pixels, scratch images, preview backing and helper tiles share checked storage and work totals. The portable path checks the output size against the buffer type. Native helpers account for each backed block. The mask follows the [selection carrier](selection-carrier-contract.md). Invalid dimensions, arithmetic overflow and unsafe accesses stop publication.

Fractional or other non-native DPI ratios use the existing portable raster adapter. Vector content uses the existing certified vector-helper consumers and their resource admission. The regenerated vector cache's physical allocation and the portable DPI adapter are separate from native raster helper allocation equivalence. This API provides headless C++ execution; clipboard preferences and production menu wiring use the [workflow contract](selection-clipboard-workflow-contract.md). CEL, DGA and PFF formats retain their layouts; C++ consumers must rebuild against the added APIs.

Static evidence is PaintMan 6.6.0: `sub_61CE10` (PaintMan Win32) orders import and history; `sub_61BF80` (line `892795`) scans helper blocks; `sub_61BAE0` prepares ordinary helpers. `sub_63C4A0` allocates before raster dispatch, with corresponding scaled paths at `sub_63CD80`, `sub_63D1E0` and `sub_63D5D0`. PaintMono copy behavior follows rcwCmn Win32 and cross-depth CommonCopy at line `211231`; its white-key predicate is at line `29712`.

The focused tests cover literal seven-depth bytes, sparse helper/mask blocks, one-past cursors, logical carrier edges, owner offsets, kind 3, existing vector helpers, 32/64-bit receivers, history, prior floating settlement, allocation failure and reentrant rejection.

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_paste_content_contracts paintman_clipboard_contracts paintman_preview_contracts paintman_document_history_contracts paintman_selection_target_contracts paintman_floating_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(paste_content|clipboard|preview|document_history|selection_target|floating)_contracts$'
```

Validation consists of static original-code analysis and local core execution. Original-runtime pixel comparison, Windows, mouse control and physical pen checks remain outside this validation.
