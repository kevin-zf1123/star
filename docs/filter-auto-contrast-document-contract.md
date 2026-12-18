# AutoContrast document driver contract

## Interfaces and ownership

```cpp
FilterDriverResult Document::apply_auto_contrast_filter(std::stop_token = {},
    const std::string& label = "Auto contrast");
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
```

AutoContrast accepts `std::monostate` settings through the [shared capture and typed history protocol](filter-gaussian-document-contract.md). A capture owns immutable artwork and selection, belongs to its originating Document and shares one acceptance token across aliases. The caller serializes access, joins computation before acceptance and keeps the Document alive. Each run starts from baseline; successful acceptance consumes all aliases.

Command query accepts a visible owner in `10000100`, `10000400`, `11000800`, `11001000` or `18004000`, with a valid current child whose mode is not4 and at least one visible marked operable child. Owner mark and operability are execution gates. Actual raster execution accepts the four families excluding `10000400`; the command handles that remaining family without executing a filter. The convenience raster API rejects it. AutoContrast has Apply/repeat and no Setup command. Chart and Adjust keep their independent consumers.

The ordinary driver binds every child before execution. A marked visible operable owner visits visible marked children in saved order, without an individual child operability test. A marked mode4 sibling can therefore execute when the current child has another mode. Query refuses a current mode4 child. Plane Common dimensions/depth match raster storage; owner Common, child Common, raster and carrier DPI may differ and remain positive and finite.

## Statistics and final application

The worker retains a whole-source baseline, constructs three identity tables and runs the [AutoContrast statistics and observed-entry algorithm](filter-auto-contrast-contract.md). Common depth64 selects 65,536-entry WORD tables; other canonical depths select256-entry BYTE tables. Ordinary64-bit AutoContrast maps complete WORD values and writes each complete result, including its low byte. It uses a different table profile from ordinary Contrast, Level and ToneCurve.

Both statistics passes process the complete source independently of selection, origins, DPI, mode or alpha. The first walk is transposed; the second walks ordinary rows and updates only table entries observed in the logical image. Together their write-lock cursor visits materialize all missing logical tiles with native typed clear values. Low1/2/8-bit `GetColor` contributes its typed scalar to red and zero to green/blue; undefined2-bit code1 reads as0. Gray16 contributes its stored gray BYTE to all RGB channels. These low-depth statistics remain private because final application returns normal false for1/2/8/16-bit rasters.

After statistics, the final shared table predicate uses:

```text
delta = selection.origin - owner.origin
R = intersect(storedBounds + delta, rasterPage)
q = trunc_toward_zero(pixel * owner.CommonDPI / child.CommonDPI)
```

States0/1 ignore the stored rectangle and scan the whole page. States2–4 return normal false when the unscaled rectangle R is empty; otherwise each target pixel tests `q in R`. States3/4 also read the original carrier bit at `q-delta`. Raster and carrier DPI add no scale. A nonempty rectangle with an all-zero mask still succeeds and retains statistical backing.

RGBA writes use the full stored alpha as their ordinary gate; mode4 maps alpha through the red table while preserving RGB. Mode5 adds no white-key gate. RGB24 uses the [fourth physical byte](filter-rgb24-contract.md#physical-layout-and-writes); selected mode4 writes may affect an unselected neighbor or padding. Statistics has already made every tile present, so final application uses no missing-tile RectFill shortcut. An admitted access past the final physical sample rejects the complete candidate before dereference.

## Results and history

Normal worker false restores the current child's exact bytes and sparse topology, including temporary statistical allocations. Earlier successful children and ordinary prebinding dirtiness remain. The driver stops before later children. Normal Skipped/WorkerFailed preserves Redo and adds no history. A successful worker records native Applied history even for identity output or zero changed pixels.

Ordinary history maps the stored selection edges using child0 Common DPI divided by owner Common DPI, clips to child0 and uses that common window for every bound child. This differs from the final inverse-DPI predicate. Cached acceptance uses each raster child's own mapped window and omits empty bindings. Cached normal false remains ready and accepts as Applied with typed history; preview-disabled runs retain ordinary status/history. Replay changes only bound windows and retains native dirty latches; Save clears those latches.

Statistics, candidate backing, capture and history use shared storage and work counters. Low-depth or empty-final-rectangle requests still incur full statistical work before normal false. Resource exhaustion, malformed storage, coordinate overflow, allocation failure, cancellation and stale acceptance preserve the complete live document and history, including earlier private children. These atomic error policies are modern boundaries, distinct from normal false. Raster/DocumentData region adapters retain their equal-DPI target policy, early empty-rectangle no-op and whole-request publication contract.

## Evidence and checks

Static targets are PaintMan6.6.0.0 x86, rcwCmn6.5.8.0 and the matching rtwUtl analysis. PaintMan locates query at989916–989987 and990059–990071, Apply/repeat at990469–990472 and991171–991184, precision/backup/statistics/final application/restore in `65F230` at1007046–1007120, statistics in `65E740/65ECA0`, final predicate in `654220` at988200–988615, and the inverse-DPI helper `61F920` at899216–899264. Common history binding is at117982–118114. rcwCmn supplies low-depth getters at26537–28147 and whole-source CopyAll restoration at171231–171278.

`tests/filter_auto_contrast_document_contracts.cpp` exercises independent BYTE/WORD literals, seven-depth statistics and normal failure, marked traversal, mixed DPI and original carrier bits, identity/storage-only history, sibling mode4, ordinary/cached replay windows, private cancellation, allocation refusal, stale tokens and cumulative limits. The existing AutoContrast adapter tests independently retain their earlier interface behavior; Contrast, Level and ToneCurve tests consume the shared final predicate. MainWindow routes ordinary direct/repeat acceptance through the Document API. Original execution, arbitrary x87 state, other versions, sampled visual previews, UI/UX, Windows and physical input are outside this evidence.
