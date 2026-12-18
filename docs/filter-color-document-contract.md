# HSV, ColorBalance and Unsharp Document drivers

## Interfaces and ownership

```cpp
FilterDriverResult Document::apply_hsv_filter(const HsvSettings&,
    std::stop_token = {}, const std::string& label = "HSV");
FilterDriverResult Document::apply_color_balance_filter(const ColorBalanceSettings&,
    std::stop_token = {}, const std::string& label = "Color balance");
FilterDriverResult Document::apply_unsharp_filter(const UnsharpMaskSettings&,
    std::stop_token = {}, const std::string& label = "Unsharp mask");
```

These methods use the [shared capture and typed history protocol](filter-gaussian-document-contract.md). `capture_filter_preview(kind)` freezes artwork and the original selection carrier; `run(settings, cached)` computes privately, and `commit_filter_preview` accepts only an unused capture from the same unchanged Document. The caller serializes access, joins work before acceptance and keeps the Document alive. Direct entry points copy scalar settings before capture can allocate.

Apply query admits a visible owner in `10000100`, `10000400`, `11000800`, `11001000` or `18004000`, a valid current child and at least one marked visible operable child. Current mode4 is admitted. Raster execution accepts the four families excluding `10000400`. That family and the secondary Dust families have settings-only Setup behavior; their command Apply/repeat performs no raster work. A raster API request for a settings-only owner rejects atomically. HSV and ColorBalance Setup query is unconditional; Unsharp follows its shared ordinary query.

For an ordinary run, a cleared selection binds every child's full page. Other selection states derive and clip a common window with child0: a nonempty result binds every child, including children whose individual clipped window is empty, while an empty result skips all bindings. Cached computation performs no prebinding. A marked visible operable owner executes its visible current child alone in mode4, even when that child is unmarked or busy. Other modes visit visible marked children in saved order without a per-child operability gate. The first false stops later children. Dimensions and depth match Common/raster metadata; owner Common, child Common, raster and selection-carrier DPI may differ while remaining positive and finite.

## Temporary output and normal results

Each native wrapper copies the complete source to a temporary with matching actual depth, dimensions and raster DPI. Whole-page CopyAll preserves every present physical block, including padding, and missing topology. Successful computation copies temporary output back. The wrappers preserve the source lock's backing on normal false.

| Worker | Low-depth behavior | Before a final empty selected rectangle | Normal success |
| --- | --- | --- | --- |
| HSV, ColorBalance | Depth1/2/8/16 returns false before either entry lock | Depth24/32/64 locks both `(0,0)` tiles, then returns false | Original backing plus tile `(0,0)`; all other missing tiles stay absent |
| Unsharp | Depth1/2/8/16/24 succeeds with identity content after the rectangle check | All seven depths lock both `(0,0)` tiles, then return false | Low depths retain only entry allocation; RGBA also materializes actual selected output tiles |

New backing is all zero below RGB24, all-white BGR at24, or white RGB with zero alpha at32/64. Existing padding remains unchanged. Normal false preserves earlier successful siblings and the current child's source entry allocation. Unsharp source-only halo allocations disappear after successful temporary CopyAll; immutable typed-default sampling produces the same final values and topology.

HSV uses its [six-sector arithmetic](filter-hsv-contract.md); ColorBalance uses its [reciprocal and gamma arithmetic](filter-color-balance-contract.md); Unsharp uses its [BYTE neighborhood and WORD center/count arithmetic](filter-unsharp-contract.md). All three transform latent RGB under alpha0 and preserve alpha. Mode4 affects target traversal rather than these RGB formulas; mode5 adds no white-key gate. HSV and ColorBalance use complete WORD channels at64 bits. Unsharp range is an integer source-pixel radius and adds no DPI conversion.

HSV/ColorBalance RGB24 processing retains the fourth-byte identity copy from immutable source. An actually admitted physical last sample would access beyond its tile and rejects the complete modern candidate. Unsharp RGB24 is a full-copy identity path and has no such access.

## Selection geometry

After the entry locks, states2–4 form an unscaled rectangle:

```text
delta = selection.origin - owner.origin
R = intersect(storedBounds + delta, actualRasterPage)
q = trunc_toward_zero(pixel * owner.CommonDPI / child.CommonDPI)
```

An empty R returns normal false. Otherwise the RGBA/color loop scans the full page, then admits a center when `q in R`. States3/4 also test the actual original carrier bit at `q-delta`. Raster DPI, carrier DPI and child origins add no scale or translation. States0/1 ignore the stored rectangle and mask. A nonempty R with no admitted mask bits still succeeds. Unsharp low-depth identity branches test R but consume no per-pixel mapping.

For owner DPI100 and child Common DPI200, raw R=`[1,2)×[0,1)` admits target columns2 and3. Clipping the target loop directly to raw R would discard both native centers. Source neighborhoods and stored source channels remain independent of selection.

## History, errors and limits

Ordinary prebinding uses child0 Common DPI to map one stored selection window, then clips it to each child. Cached acceptance maps each child's own window and skips empty intersections. These windows differ from the worker's inverse point predicate. Replay changes only the recorded windows; source entry allocation outside them can survive Undo. Native raster dirty latches remain set until Save clears them.

Normal Skipped/WorkerFailed adds no history and preserves Redo, completed writes and prebinding dirtiness. A source entry allocation with an empty binding can therefore coexist with a clean document and WorkerFailed. Successful workers record Applied history even for identity output or zero changed pixels. Cached normal false remains ready and accepts as1219 with typed history; preview-disabled acceptance retains the ordinary status policy. Copies share one acceptance token, consumed by successful acceptance.

Capture, candidates, computation and history use shared storage and work counters. Native low-depth false and empty-rectangle false charge the stages they actually execute; they incur no unvisited full-page RGB scan. Invalid settings/storage, unsafe physical access, coordinate overflow, allocation failure, cancellation, budget exhaustion and stale acceptance preserve the entire live document and history. These atomic errors differ from native normal false. Raster/DocumentData region adapters retain their independent equal-DPI policy and early empty-bounds no-op.

## Static evidence and checks

Targets are PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan provides HSV `664380/663810` at1015300–1016534, ColorBalance `65D450/65C9A0` at1002717–1003895, Unsharp `66CE80/655E90` at1030036–1030127 and991304–992321, and inverse mapping `61F920` at899206–899265. HSV/ColorBalance Apply query follows the A5-only `6554A8` instructions at990082–990101; the broader A-or-B description in the analysis locator does not define this branch. `651960`, `6540D0`, `449720` and `449570` establish traversal and ordinary/cached history. rcwCmn CopyAll at171231–171278 establishes exact backing restoration/publication.

`filter_hsv_document_contracts.cpp` and `filter_color_document_contracts.cpp` exercise literal BYTE/WORD results, low-depth and empty-rectangle outcomes, large sparse failure order, inverse-DPI original-mask gates, zero-alpha/mode behavior, sparse backing and padding, marked traversal, ordinary/cached replay windows, shared tokens, stale acceptance, allocation refusal and cancellation. Existing numerical suites independently exercise the Raster adapters. MainWindow's existing Apply/Setup/repeat backend uses these Document drivers; sampled visual previews retain their separate adapter profile. Original runtime pixels, arbitrary x87/CRT boundaries, other versions, UI/UX, Windows and physical input remain outside this evidence.
