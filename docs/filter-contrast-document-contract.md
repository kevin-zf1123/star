# Contrast document driver contract

## Interfaces and ownership

```cpp
FilterDriverResult Document::apply_contrast_filter(const ContrastSettings&,
    std::stop_token = {}, const std::string& label = "Contrast");
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
```

Ordinary Contrast uses the [shared Document driver and guarded preview protocol](filter-gaussian-document-contract.md). Raster command query accepts the five primary families; execution accepts the four excluding `10000400`. Apply/repeat on that family perform no Contrast operation. Setup opens an ownerless settings-only dialog and retains accepted parameters. Chart and Adjust consumers have separate paths.

Owner mark/visibility/operability, active mode4 and stored-order marked-visible traversal follow the shared driver. Common dimensions/depth must match decoded canonical storage; plane Common and raster DPI may differ. Settings are copied before capture allocations, and both integer fields must be in-127..127. Low depths1/2/8/16 return normal worker false;24/32/64 execute. Each preview owns a deep baseline, binds to one Document and shares a single-use token across aliases. Callers serialize access, join the worker before accepting, and keep that Document alive.

## BYTE tables and physical storage

The ordinary Contrast wrapper constructs fresh256-entry BYTE tables independently of raster depth. Contrast and brightness compose through the existing [BYTE numerical builder](adjust-render-contract.md#table-construction). Writes use these tables as follows:

| Target | Normal, including mode5 | Mode4 |
| --- | --- | --- |
|32|Full alpha BYTE nonzero gates B/G/R BYTE mapping|Map the alpha BYTE|
|64|Full alpha WORD nonzero gates B/G/R high-BYTE lookup; write `mapped << 8`, clearing each low byte|Map alpha's high BYTE and write `mapped << 8`; retain RGB|
|24|Use stride3 and gate B/G/R with the fourth physical byte|Map the fourth physical byte through the red table|

At64 bits, identity settings can quantize RGB: `{0x1234,0x5678,0x9abc,1}` becomes `{0x1200,0x5600,0x9a00,1}`. Mode4 quantizes alpha instead. Adjust rendering also consumes BYTE tables but expands their values by257; its writer remains independent. The Raster/DocumentData filter adapters retain their own full-WORD mathematical profile.

The native entry write lock materializes tile00 before inspecting block existence. Success retains that tile even for identity, alpha0 or a zero mask. Missing RGB24 tile00 becomes white and is scanned as present: a1×1 target with brightness-20 becomes opaqueRGB235. Other missing normal-mode blocks stay absent. Whole-surface mode4 fills other missing blocks only when the table maps0 above0; RGB remains white, alpha receives the table value, and RGB24 retains white. Selected mode4 materializes every logical tile before individual selection tests. Existing padding is preserved and execution retains all backing.

RGB24 fourth-byte writes can change a neighboring B sample or padding outside the selected current sample. Physical tile offset `(255,255)` would access an unowned fourth byte; an admitted access rejects the complete modern candidate. The whole-image missing-block RectFill path avoids that access. `changed_pixels` counts final logical differences; padding-only changes can accompany a zero count. Storage allocation is reported separately from normal worker success.

## Selection and history

```text
delta = selection.origin - owner.origin
R = intersect(stored_bbox + delta, actual_target_page)
q(x,y) = trunc0_each((x,y) * owner.CommonDPI / child.CommonDPI)
```

State0/1 scan the actual page and ignore bbox, origin and bitmap. State2–4 first construct the unscaled `R`; an empty intersection returns normal false. Each target pixel then tests `R.contains(q)`. States3/4 additionally sample the actual bitmap at `q-delta`; missing or out-of-carrier bits reject that pixel. Carrier DPI adds no scale. Raster DPI controls neither this predicate nor the BYTE table. Child Common origins add no translation.

For owner DPI100, child Common DPI200, bbox `{1,0,1,1}` and zero delta, only target x2/3 pass. A bitmap with bit `(1,0)` produces the same pair at every carrier DPI. Early clipping uses the actual target page before inverse mapping, so a raw bbox wholly outside that page returns false even if a different transformed predicate might have selected pixels.

The wrapper backs up the whole child and restores it on normal false through CopyAll, including missing blocks, raw physical bytes and padding. The implementation discards that child's private candidate to obtain the same restored result. Shared prebinding dirtiness and earlier successful child writes remain. Normal1/2 add no history and retain Redo;1219 records typed bound ROI history even for identity or an empty item. State1 can therefore run a whole-page worker with an empty binding window. Cached preparation omits prebinding and cached acceptance records1219 for every ready normal result, using per-child history windows. Preview-disabled preparation retains ordinary common-window/status policy. History windows and worker predicates remain independent; replay preserves storage outside each bound ROI. Save clears native raster dirty latches.

## Limits and evidence

All children use shared storage and work counters across capture, BYTE tables, full-page scan, COW, new clear tiles and typed history. Invalid storage, coordinate overflow, allocation refusal, stale capture or an observed stop preserve the complete live document and history. These modern rejections are separate from the original normal-false child restoration.

Static targets are PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan establishes fresh BYTE tables at `65DE60 -> 614A20 -> 614AD0(1)`, worker `654220`, backup/restore `653F00/653F80`, inverse mapping `61F920` and marked driver `651960`. The64-bit BYTE leaf at lines988631–988688 clears low bytes. The rcwCmn CopyAll path at171231–171291 preserves complete physical blocks and removes absent ones during restore.

`tests/filter_contrast_document_contracts.cpp` checks literal WORD quantization, physical RGB24 writes, entry00 and mode4 storage, low-depth normal failure, inverse-DPI rectangles/masks, traversal, typed ordinary/cached history, allocation refusal, settings reentry, stale selection, cancellation and cumulative limits. MainWindow routes direct/setup/repeat through these Document APIs. Sampled visual previews retain the Raster adapter. Original runtime pixels, x87 equivalence, visual parity, other versions, Windows and physical input remain outside this evidence.
