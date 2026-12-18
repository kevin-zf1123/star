# Unsharp filter contract

## Interfaces and ownership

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

`FilterKind::UnsharpMask` accepts `UnsharpMaskSettings` on canonical depths 1/2/8/16/24/32/64. Color order is 0 below RGB24, 4 for RGB24 and 3 for RGBA. Settings require `range` in 1..100, `contain` in 0..255 and `strength` in 1..500. The worker uses actual raster depth.

Each request retains immutable source backing and prepares private output. Cancellation, malformed input, allocation failure or exhausted limits preserve the complete input and its backing pointers. The DocumentData adapter publishes all consumed planes together and marks every modified payload `pixels_changed`. Mode 4 selects the current plane; other modes use the existing visible-sibling target policy. `Document::transact` supplies history when callers publish a result whose `modified()` is true.

The [ordinary Document drivers](filter-color-document-contract.md) separately implement native query/marked traversal, inverse Common-DPI selection, normal-false source-lock publication and typed ordinary/cached history. The Raster/DocumentData adapters described here retain their independent target and transactional publication policy.

## Typed arithmetic

Depths 1/2/8/16/24 take the native successful identity branch. They retain existing physical bytes, including padding, and follow the top-left allocation rule below. RGB24 uses full-surface `CopyAll`; it has no fourth-byte sample access or physical-tail refusal.

RGBA32 and RGBA64 transform stored RGB, including latent RGB under zero alpha, and preserve the center alpha. `coverage_only`, `white_is_transparent`, fixed plane RGB and opacity modes 4/5 do not alter pixel arithmetic. Let `r=range`, `t=contain`, `s=strength`, and let `(x,y)` be a selected output center in a `W` by `H` raster:

```text
N = (min(W-1,x+r)-max(0,x-r)+1)
  * (min(H-1,y+r)-max(0,y-r)+1)

RGBA32: mean[c] = sum(valid square neighborhood BYTE RGB[c]) / N
RGBA64: mean[c] = center WORD[c] / N

d = center[c] - mean[c]
mapped = center[c] - trunc0(d/2)       if abs(d) <= t
         center[c] + trunc0(s*d/100)   otherwise
output[c] = clamp(mapped, 0, depth == 32 ? 255 : 65535)
```

The square includes the center and clips to the image boundary. Integer division truncates toward zero. `contain` remains the raw 0..255 value for both depths. WORD channels keep all 16 bits. The canonical 64-bit virtual `GetColor` slot used by the neighborhood loop returns constant zero; the center seeds its sums before that loop. It therefore computes `center/N`, even on constant-color input.

At `r=1,t=0,s=50`, constant WORD RGB `(1000,2000,3000)` in a 3 by 3 raster becomes `(1444,2889,4333)` at its center and `(1375,2750,4125)` at a corner. For WORD RGB `(510,1000,60000)` with `N=2,s=100`, `t=255` gives `(383,1500,65535)` and `t=254` gives `(765,1500,65535)`. A BYTE center 99 with two neighbors 104 has mean 102: `t=3,s=50` gives 100, while `t=2` gives 98.

Legal inputs have `N <= 40401`, BYTE neighborhood sums at most 10,302,255 and WORD strength products at most 32,767,500. Signed 32-bit arithmetic is sufficient. The BYTE implementation uses horizontal sums and vertical prefixes over immutable source samples; this preserves the integer result while avoiding a square scan at every output center.

## Selection and sparse backing

Raster bounds and coverage are target-local. Document bounds translate by the owning layer origin; child Common origins add no translation. Selected DocumentData adapter execution requires matching document, owner, plane Common and raster DPI, following the [selection contract](filter-selection-contract.md). Bounds and actual mask bits gate each RGBA output center before neighborhood work. BYTE sampling retains the full source neighborhood outside the selection. WORD `N` uses the full clipped square although its neighborhood getter contributes zero.

For nonempty clipped bounds, a missing tile `(0,0)` is materialized before mask-bit tests. Complete physical backing is initialized as follows:

| Depth | New backing |
| --- | --- |
| 1/2/8/16 | Every byte zero |
| 24 | Every BGR byte 255 |
| 32/64 | White RGB and zero alpha |

Low-depth identity execution allocates only this top-left tile. RGBA execution also materializes every tile containing an actual selected output center, even when its RGB remains unchanged. A zero mask retains only the top-left allocation. Existing tiles retain their complete raw bytes except selected RGB changes; identity output keeps its original pointer. Valid missing BYTE source samples contribute white RGB with zero alpha. Missing tiles used only as a source halo remain absent in the final result.

The native binder copies the source to a matching temporary, runs the worker and copies the temporary back on Boolean success. Source neighborhood cursor movement may allocate halo tiles, but `CopyAll` removes source-only tiles absent from that temporary. Sampling typed defaults directly gives the same final values and topology without retaining those transient allocations.

`Applied` with `changed_pixels == 0` publishes storage changes for zero-filled low depths and transparent RGBA. RGB24 top-left materialization counts every logical sample in the new tile because the public raster view changes from missing to opaque white. This count is a rebuild convention; the native worker returns a Boolean. Transformed RGBA samples count stored RGB differences, including zero-alpha RGB.

Empty clipped bounds return `Unchanged` before allocation as the public no-op policy. The native worker instead locks both top-left tiles before ROI intersection and then returns false; its binder skips copyback without restoring the original lock's allocation. The ordinary Document driver preserves that allocation on normal false, separately from the transactional core policy.

Undo/Redo restore complete physical bytes and missing topology. Canonical CEL/DGA saving independently applies [native Optimize](native-storage-contract.md): zero-filled coverage tiles and completely transparent RGBA tiles can disappear, while white RGB24 backing remains. Execution itself retains these tiles.

## Limits and evidence

Admission requires positive finite DPI, positive dimensions in the raw coordinate range, a representable area, in-range tile keys and exact backing sizes. Storage and work accumulate across the affected Unsharp planes. Work includes tile visits, twice the logical area for RGBA, physical tile initialization or cloning, BYTE prefix preparation and 16 units per selected RGBA sample. Storage includes retained backing, map overhead, private tiles and the reusable BYTE prefix buffer. Validation and limits precede empty-bounds handling. These limits are rebuild policies.

The static targets are PaintMan 6.6.0.0 x86 and rcwCmn 6.5.8.0. PaintMan supplies binder `66CE80`, worker `655E90`, selection state and mask gates, BYTE loop `6562C2–656389`, WORD loop `656642–65671D`, arithmetic and setters through `656863`. The binder passes original source as worker `arg_4` and temporary output as `arg_8`. Both surfaces lock `(0,0)` before ROI intersection.

rcwCmn supplies canonical 64-bit construction, its virtual table, zero-return `GetColor` alias at `1050C3E0`, typed `ClearBlock`, `MoveCursor` allocation and full-surface `CopyAll`. In the actual PaintMan `rcwCmn.dll`, the table slot at `1059A220` contains `1050C3E0`; the target bytes are `33 C0 C3`. This static dispatch establishes the WORD formula above.

`tests/filter_unsharp_contracts.cpp` checks independent BYTE/WORD literals, raw thresholds, boundary counts, alpha and modes, all seven canonical depths, sparse topology, zero masks, physical padding, RGB24 final samples, shared limits, malformed input, cancellation, allocation failure, mixed-depth Document publication, rollback, actual history and canonical CEL save/reopen.

```sh
cmake --build build/macos-arm64 --target paintman_filter_unsharp_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_auto_contrast_contracts paintman_filter_convolution_low_contracts paintman_filter_hsv_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_unsharp|filter|filter_selection|filter_rgb24|filter_auto_contrast|filter_convolution_low|filter_hsv|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

These checks establish rebuilt core behavior against static recovery. Original execution, runtime goldens and other original versions remain separate evidence. Ordinary command acceptance uses the Document driver; sampled previews retain their independent UI profile. Windows and physical input remain unverified.
