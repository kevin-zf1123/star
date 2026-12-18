# Level document driver contract

## Interfaces and ownership

```cpp
FilterDriverResult Document::apply_level_filter(const LevelSettings&,
    std::stop_token = {}, const std::string& label = "Level");
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
```

Ordinary Level uses the [shared Document preparation and typed history protocol](filter-gaussian-document-contract.md). Each preview owns a deep artwork baseline and immutable selection, binds to its originating Document and shares a single-use token with its aliases. Callers serialize access, join the worker before accepting and keep that Document alive. Each run starts from baseline; stale source, same-thread reentry or exceptional failure rejects private output.

Level copies all four settings channels before capture allocations. Each channel requires input and output endpoints in0..255, `high-low >= 2`, and finite gamma in0.1..9.99. Reversed output endpoints are valid. Parameter validation precedes prebinding, including when the owner would be skipped.

Command query accepts visible owners in `10000100`, `10000400`, `11000800`, `11001000` or `18004000`, with a valid current child and at least one marked visible operable child. Raster execution accepts the four families excluding `10000400`. Apply/repeat on that family perform no Level operation; Setup opens an ownerless settings-only dialog and retains accepted parameters. Chart Apply query is disabled; Chart Setup and Adjust consumers retain their separate paths.

The owner executes when marked, visible and operable. A visible active mode4 child executes alone regardless of its own mark or operability. Other modes visit marked visible children in saved order. Busy or nonoperable children remain included after query admission. Canonical24/32/64-bit storage executes;1/2/8/16-bit children return normal worker false. Common dimensions/depth must match raster storage; Common, raster and carrier DPI remain independently positive and finite.

## Channel tables and arithmetic

Four fresh256-entry BYTE tables represent master, red, green and blue. Each final channel table is `master[channel[input]]`, independently of target depth. The [ordinary table worker](filter-contrast-document-contract.md#byte-tables-and-physical-storage) supplies physical writes, entry00 materialization, missing-block handling and RGB24 fourth-byte behavior.

The linear stage uses the original high endpoint as its anchor. For an interior input, including a nonzero low endpoint:

```text
slope = binary64((output_low-output_high) / (low-high))
linear = binary64(binary64(slope * (input-high)) + output_high)
integer = clamp(trunc0(linear), 0, maximum)
```

Table entry0 starts at `output_low`; entries1 through `low-1` use that endpoint. Inputs from `max(1,low)` through `high-1` use the formula, and inputs at or above high use `output_high`. Gamma consumes the integer stage, multiplying by the stored normalization constant before `pow` and truncating/clamping again. BYTE normalization uses `0x1.0101010101010p-8`; gamma's exponent is `binary64(1/gamma)`. Gamma1 retains the integer stage.

With input range0..14, output range0..58 and gamma1, BYTE input7 maps to28. With ranges1..15 and1..59, input1 maps to0. These values depend on the high anchor and evaluation order. With identity linear settings, input33 and gamma `0.42176297553891157`, the host binary64/libm profile gives1 using multiplication by the stored reciprocal.

For master output10..110, red output255..0, green output64..64 and default blue, input RGB(40,80,120) maps to(94,35,57). At64 bits the worker reads each RGB high BYTE and writes `mapped << 8`; it gates RGB using the complete nonzero alpha WORD. Default settings therefore map `{0x1234,0x5678,0x9abc,1}` to `{0x1200,0x5600,0x9a00,1}`. Mode4 maps alpha through the composed red table, clears its low byte and retains RGB. Mode5 uses the normal alpha gate.

Raster/DocumentData Level adapters keep their complete WORD table domain at64 bits. Their shared linear builder follows the same anchor and boundary order with endpoints scaled by257; gamma normalization is `0x1.0001000100010p-16`. Adjust rendering uses BYTE tables and its separate `mapped*257` writer.

## Selection, restoration and history

Level shares the [Contrast worker predicate and normal-result policy](filter-contrast-document-contract.md#selection-and-history). States0/1 scan the actual page. States2–4 first intersect the unscaled stored bbox plus `selection.origin-owner.origin` with that page. Each target pixel then tests the inverse Common-DPI coordinate `q=trunc0(pixel*ownerDPI/childDPI)` against that rectangle; states3/4 additionally test the original carrier bit at `q-(selection.origin-owner.origin)`. Raster and carrier DPI add no scale to this predicate. An empty early intersection returns normal false.

Normal false restores the failing child's exact source, including missing blocks and physical padding. Earlier completed child writes and all ordinary prebinding dirty latches remain. Normal statuses1/2 retain Redo and add no history;1219 records one typed ROI item even with identity or an empty binding window. Ordinary history uses child0's mapped common window. Cached preparation omits prebinding; acceptance uses each raster child's own window and records1219 for every ready normal result. Preview-disabled preparation retains ordinary status and common-window policy. Replay affects only bound ROIs and retains native raster dirty latches; Save clears those latches.

## Limits and evidence

Capture, table construction, child scans, COW, new backing and typed history use shared storage and work counters. Coordinate overflow, invalid storage, allocation refusal, cancellation and stale acceptance preserve the complete live document and history. An admitted RGB24 physical-tail fourth-byte access rejects the complete candidate before dereference. These are modern safety and resource policies.

Static targets are PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan shows the four fresh holders and explicit BYTE argument at lines1017126–1017174 (`664A40 -> 6645A0(...,0)`), BYTE allocation at1016930–1016945, `master[channel]` composition at881430–881466 (`614C00`), and shared backup/worker/restore at1017194–1017215. The high-anchored helper `605E60` is at855803–855833; BYTE and WORD gamma branches multiply stored reciprocal constants. Query and settings-only branches remain distinct from Chart and Adjust binding.

`tests/filter_level_document_contracts.cpp` exercises channel composition, linear endpoints, gamma, BYTE-on-WORD writes, physical RGB24 effects, sparse backing, normal failure, mixed DPI, cached/ordinary history, parameter rejection, allocation refusal, frozen settings, stale tokens, cancellation and cumulative limits. MainWindow routes ordinary direct/setup/repeat acceptance through the Document protocol; sampled visual preview retains its Raster adapter. Original execution, MSVCRT `__CIpow` last-bit agreement, x87 environment equivalence, visual parity, other versions, Windows and physical input remain outside this evidence.
