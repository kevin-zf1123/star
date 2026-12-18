# ColorBalance filter contract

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

`FilterKind::ColorBalance` accepts `ColorBalanceSettings` on canonical RGB24, RGBA32 and RGBA64. Color order is 4 for RGB24 and 3 for RGBA. Each channel amount accepts any finite double. The worker normalizes amounts whose absolute value exceeds 100 using the formula below. `keep_luminosity` is retained by settings storage and ignored by pixel execution. Depths 1/2/8/16 retain the original worker's rejection before allocation.

The worker retains immutable source backing and prepares private output. Invalid input, cancellation, allocation failure and exhausted limits preserve all input bytes and pointers. The DocumentData adapter stages all consumed targets before publishing them together; a modified plane sets `pixels_changed`. Mode 4 targets the current plane, while other modes retain the existing visible-sibling policy. Callers use `modified()` to publish through `Document::transact` and record history.

The [ordinary Document drivers](filter-color-document-contract.md) separately implement native query/marked traversal, inverse Common-DPI selection, normal-false source-lock publication and typed ordinary/cached history. The Raster/DocumentData adapters described here retain their independent target and transactional publication policy.

## Channel arithmetic

ColorBalance transforms stored RGB even with zero alpha. Alpha is preserved. `coverage_only`, `white_is_transparent`, plane fixed RGB and modes 4/5 do not change pixel arithmetic. RGB24 and RGBA32 use BYTE channels with `M=255`; RGBA64 uses complete WORD channels with `M=65535`.

The numerical profile uses round-to-nearest arithmetic with 53 significant bits and explicit binary64 stores. For each input channel `v` and its amount `a`, the original helper computes:

```text
if abs(a) > 100:
    a = store_binary64(round53(round53(a*100)/abs(a)))
q = round53(1.0/M)
u = store_binary64(round53(q*v))
p = pow(0.5, round53(a*percent))
mapped = store_binary64(round53(pow(u,p)*M))
output = trunc0(mapped) & M
percent = 0x1.47ae147ae147bp-7
```

Normalization retains the x87 exponent range through multiplication and division. The rebuild extracts `m=frexp(a,&e)`, then evaluates `(m*100)/abs(m)` with separate binary64 rounding. Cancelling the exact power of two preserves the 53-bit significant result while admitting finite amounts such as `DBL_MAX` without an intermediate host overflow. Normalized amounts can differ from exactly 100 by one ULP; replacing this sequence with `clamp(a,-100,100)` changes the intermediate value.

The worker computes the reciprocal before multiplying each channel. `q*v` and `v/M` can round differently. With neutral amounts, BYTE and WORD RGB `(33,37,41)` become `(32,36,40)`. WORD `(264,1056,4224)` becomes `(263,1055,4223)`. Neutral settings therefore still execute the conversion.

| Depth | Input RGB | Amount RGB | Output RGB |
| --- | --- | --- | --- |
| BYTE | `(1,64,128)` | `(-100,100,100)` | `(0,127,180)` |
| WORD | `(1,64,128)` | `(-100,100,100)` | `(0,2047,2896)` |
| WORD | `(4660,32769,65534)` | `(12.5,-37.25,63.125)` | `(5803,26716,65534)` |
| WORD | `(257,32769,65534)` | `(-99.75,33.3,-0.125)` | `(1,37801,65533)` |

The original evaluates independent channels in R, B, G order and narrows the final `__ftol2` result through AL or AX. The rebuild preserves that order and truncation. Powers for fixed request parameters are prepared once. Admitted values keep the mathematical result finite and in `[0,M]`; no additional RGB clamp is applied. General powers use the host libm reference model. Agreement with every original MSVC CRT rounding boundary is outside this numerical profile; the neutral witnesses use exponent 1.

## Selection and physical backing

Raster bounds and coverage are target-local. Document bounds translate by the owner layer origin; child Common origins add no translation. Selected DocumentData adapter execution requires matching document, owner, plane Common and raster DPI, following the [selection contract](filter-selection-contract.md). Bounds and actual mask bits gate the current RGB sample before conversion and physical fourth-byte access.

For nonempty clipped bounds, a missing tile `(0,0)` is materialized before testing mask bits. Its complete backing is white BGR at RGB24, or white RGB with zero alpha at RGBA32/64. Other missing tiles remain absent. A nonempty work rectangle with a zero mask still publishes this top-left allocation. Existing tiles retain original physical padding and unselected bytes; identity output keeps its backing pointer.

The native RGB24 loop copies `temporary[p+3]=original[p+3]` unconditionally and transforms the current BGR sample with stride 3. This fourth byte belongs to the next physical sample, row or padding. The rebuild omits its identity copy from immutable source, retaining owned neighboring bytes. A selected logical sample at tile-local `(255,255)` would read and write outside that tile; the complete candidate is rejected before access. Actual mask coverage can exclude it. Missing non-top-left tiles are skipped before pixel access, even if their physical corner lies inside bounds. At `x=255,y<255`, the fourth byte remains inside the tile and is safe.

Empty clipped bounds return `Unchanged` before allocation under the public no-op policy. The native worker instead locks both top-left surfaces before testing ROI intersection, so its false return can leave original top-left backing materialized. The ordinary Document driver preserves this allocation on normal false, separately from core atomic publication. A successful identity scan maps to public `Unchanged` when stored backing also remains unchanged.

`Applied` can have `changed_pixels == 0` when transparent RGBA backing is materialized. RGB24 top-left allocation counts every logical sample in that new tile, because missing pixels acquire opaque-white storage; this is a rebuild count rather than the native Boolean result. Existing RGB changes count selected samples, including latent RGB under zero alpha. Undo/Redo restore complete physical bytes and missing topology. Canonical CEL/DGA saving independently applies [native Optimize](native-storage-contract.md), which can remove completely transparent backing while retaining white RGB24.

## Limits and evidence

Admission requires positive finite DPI, positive dimensions in the raw coordinate range, a representable area, in-range tile keys and exact backing sizes. Storage and work accumulate across the affected ColorBalance planes. Work includes twice the logical area, tile visits, 64 units per transformed sample, and complete physical tile initialization or cloning. Storage includes retained source backing, map overhead and private tiles. Validation and limits precede empty-bounds handling. These are modern resource policies.

The static targets are PaintMan 6.6.0.0 x86 and rcwCmn 6.5.8.0. PaintMan supplies constructor `65C3C0`, archive `65C480`, mathematical helper `65C6E0`, worker `65C9A0` and binder `65D450`. Commands 40113/40114 share this helper; repeat normalizes to 139A. The worker receives the temporary destination as `arg_4` and original source as `arg_8`; the binder copies the complete source before processing and copies back only on success. BYTE conversion starts at `65D272`; the WORD path passes `65535.0` and complete raw WORD values to the same helper.

The helper's binary64 constants are `percent=0x3f847ae147ae147b`, `0.5=0x3fe0000000000000`, `255=0x406fe00000000000` and `65535=0x40efffe000000000`. rcwCmn supplies typed clear values, top-left write-lock allocation, tile existence checks and full-surface `CopyAll`, which preserves complete physical bytes and missing topology.

`tests/filter_color_balance_contracts.cpp` checks independent BYTE/WORD and neutral literals, full WORD precision, fractional and extreme finite amounts, ignored keep flags, modes and alpha, exact physical backing, selection, top-left allocation, missing-block skipping, RGB24 tail refusal, cumulative limits, malformed input, cancellation, allocation failure, mixed-depth Document publication, rollback, actual history and canonical CEL save/reopen.

```sh
cmake --build build/macos-arm64 --target paintman_filter_color_balance_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_hsv_contracts paintman_filter_unsharp_contracts paintman_filter_gaussian_low_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_color_balance|filter|filter_selection|filter_rgb24|filter_hsv|filter_unsharp|filter_gaussian_low|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

This contract covers core behavior and static reconstruction. Sampled previews and custom clear values remain separate capabilities; ordinary command acceptance uses the Document driver. Original runtime pixels, arbitrary floating control state, other original versions, Windows and physical input remain unverified.
