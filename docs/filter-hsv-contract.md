# HSV filter contract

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

`FilterKind::Hsv` accepts `HsvSettings` on canonical RGB24, RGBA32 and RGBA64. Hue is a finite degree adjustment in `[-180,180]`; saturation and brightness are finite percentages in `[-100,100]`. Canonical color order is 4 for RGB24 and 3 for RGBA. Depths 1/2/8/16 retain the native worker's rejection. The worker uses actual raster depth; WORD samples remain full 16-bit values throughout the conversion.

Each request retains immutable source backing and prepares private output tiles. Cancellation, invalid input, allocation failure, exhausted limits and unsafe physical access preserve every input byte and backing pointer. The DocumentData adapter stages all consumed targets before publishing them together. A modified plane sets `pixels_changed`; `Document::transact` supplies history when the caller publishes a result whose `modified()` is true.

The [ordinary Document drivers](filter-color-document-contract.md) separately implement native query/marked traversal, inverse Common-DPI selection, normal-false source-lock publication and typed ordinary/cached history. The Raster/DocumentData adapters described here retain their independent target and transactional publication policy.

## Stored channels and selection

HSV transforms stored RGB even when alpha is zero. It preserves the alpha lane and ignores `coverage_only`, `white_is_transparent`, fixed plane RGB and opacity modes 4/5 for pixel arithmetic. Mode 4 still selects the current plane through the existing Document target policy; other modes consume visible raster siblings.

| Target | RGB input/output | Preserved lane |
| --- | --- | --- |
| RGB24 | BYTE B, G, R with stride 3 | Fourth physical byte from the source |
| RGBA32 | BYTE B, G, R with stride 4 | BYTE alpha |
| RGBA64 | WORD B, G, R with stride 8 | WORD alpha |

The fourth RGB24 byte belongs to the next physical pixel, row or logical padding. Its native copy is identity from the immutable source; it is neither an alpha gate nor an additional transformed channel. The rebuild omits this identity write and retains all owned neighboring bytes. If the current selected sample is physical local coordinate `(255,255)`, the fourth byte is outside the tile. The rebuild rejects the complete candidate before accessing it. Bounds or an actual mask excluding that sample permit execution; absent non-top-left tiles are skipped.

Raster bounds and coverage use target-local coordinates. Document bounds translate by the owning layer origin; child Common origins add no translation. Selected DocumentData adapter execution requires matching document, owner, plane Common and raster DPI, following the [selection contract](filter-selection-contract.md). Bounds and actual mask bits gate the current RGB sample before conversion and fourth-byte access.

## HSV arithmetic

The numerical profile uses round-to-nearest binary64 operations and separate stores, matching the existing PC53 reconstruction contract. Every arithmetic operation below is rounded before the next one; fused operations and algebraic rearrangement can change the final BYTE/WORD result. Let `M` be 255 or 65,535, `V=max(R,G,B)`, `m=min(R,G,B)` and `d=V-m`.

```text
if V == m: H = 0
else if G == V:
    H = ((V-R)/d + 1)*60       if B == m
        (B-m)/d*60 + 120       otherwise
else if B == V:
    H = (V-G)/d*60 + 180       if R == m
        (R-m)/d*60 + 240       otherwise
else:
    H = (G-m)/d*60             if B == m
        (V-B)/d*60 + 300       otherwise
S = 0 if V == 0 else (V-m)/V*M
```

Add the hue setting once. If the result is greater than 360, subtract 360; otherwise, if negative, add 360. Clamp to `[0,359]`. Exactly 360 becomes 359. Adjust saturation and value separately using the corresponding percentage `a`:

```text
adjust(x,a) = x + ((M-x)*a)*p   if a > 0
              x*(a*p + 1)      if a < 0
              x                otherwise
p = 0x1.47ae147ae147bp-7       // stored binary64 0.01
```

Compute `m = V - (S*V)/M`, then `c = V-m`. Let `ramp(base) = (c*(H-base))*u`, where `u = 0x1.1111111111111p-6` is the stored binary64 value of `1/60`.

| Hue | Output R, G, B before conversion |
| --- | --- |
| `H < 60` | `V, ramp(0)+m, m` |
| `H < 120` | `V-ramp(60), V, m` |
| `H < 180` | `m, V, ramp(120)+m` |
| `H < 240` | `m, V-ramp(180), V` |
| `H < 300` | `ramp(240)+m, m, V` |
| Otherwise | `V, m, V-ramp(300)` |

Finally truncate each channel toward zero and retain its low BYTE or WORD. The admitted domain keeps the floating-point-to-int conversions representable. There is no intermediate integer HSV quantization or RT rounding. Zero settings still execute the conversion: BYTE RGB `(108,248,192)` becomes `(107,248,192)`; WORD RGB `(27756,63736,49344)` becomes `(27755,63736,49344)`. Replacing division-then-multiplication or the six sector expressions with equivalent real-number formulas would lose those values.

Other independent literals include BYTE `(64,160,78)` with settings `(60,50,-25)` producing `(24,106,120)`, and BYTE cyan with hue `+180` producing `(255,0,4)` after the 359 clamp. WORD cyan with that hue produces `(65535,0,1092)`.

## Missing backing, publication and persistence

For a nonempty clipped work rectangle, the native locks materialize a missing top-left tile in both original and temporary surfaces before scanning selected samples. RGB24 initializes complete white BGR backing; RGBA32/64 initializes complete white RGB with alpha zero. Other missing tiles remain absent. A nonempty rectangle with zero selected mask bits still publishes this top-left allocation.

Only selected logical samples are transformed. Existing backing is copied only when RGB actually changes; identity output retains the original pointer. Newly allocated physical padding retains its typed clear value. The worker preserves transparent tiles and latent RGB rather than optimizing storage during execution.

`Applied` can have `changed_pixels == 0` when RGBA clear backing is materialized without changing a logical value. RGB24 materialization counts every logical sample in the new tile, because absent pixels acquire opaque white storage. Other transformed samples count differences in their stored RGB, including latent RGB under zero alpha. Callers publish using `modified()` rather than a nonzero pixel count.

Empty clipped bounds return `Unchanged` before allocation as the public no-op policy. The native worker instead locks both top-left tiles and then returns false when the selection rectangle does not intersect the surface; its binder skips copyback without restoring the original lock's allocation. The ordinary Document driver preserves that source-lock allocation on normal false; this Raster adapter retains transactional core publication.

Undo/Redo restore complete physical backing and missing topology. Canonical CEL/DGA saving independently applies [native Optimize](native-storage-contract.md): a completely transparent RGBA tile is removed, while nonempty RGB24 output retains its complete physical bytes. Committed topology and saved topology can therefore differ.

## Limits and evidence

Admission requires positive finite DPI, positive dimensions in the raw coordinate range, a representable area, in-range tile keys and exact backing sizes. Storage and work accumulate across all HSV siblings. Work includes twice the logical area, tile visits, 64 units per transformed sample and complete physical tile initialization or cloning. Storage includes retained source backing, map overhead and private tiles. Validation and limits precede empty-bounds handling.

The static targets are PaintMan 6.6.0.0 x86 and rcwCmn 6.5.8.0. PaintMan provides settings initialization/archive/reading at `662CE0`, `6632B0` and `6636B0`; mathematical helpers `662E10`, `662FE0`, `663120`; worker `663810`; and binder `664380`. The worker's WORD path at `663D9E` passes raw WORD values to the same helpers with the WORD flag. Its BYTE path at `664155` reads stored BGR and copies the fourth byte unconditionally. Selection precedes that path. The binder creates a matching temporary, copies the complete source, runs the worker and copies back on Boolean success.

The selected PaintMan IDB stores qword `0x3f91111111111111` at `9E6328` for `u`, and qword `0x3f847ae147ae147b` at `9D41C8` for `p`. These raw values define the binary64 constants above.

rcwCmn maps the RGB24 Copy slot through `CommonCopy` to full-surface `CopyAll`, preserving physical padding and missing topology. `AutoLock`, `SetCurrentBlock`, `LockBlock` and the 24/32/64-bit `Initialize`/`ClearBlock` implementations establish the top-left clear values. Both native surfaces are locked before ROI intersection.

`tests/filter_hsv_contracts.cpp` checks independent BYTE/WORD literals, all six hue sectors, strict hue wrap and percent endpoints, zero/nonzero alpha, modes 4/5, exact owned backing and padding, selection, missing topology, physical-tail refusal, shared limits, malformed input, cancellation, allocation failure, mixed-depth Document publication, rollback, actual history and canonical CEL save/reopen.

```sh
cmake --build build/macos-arm64 --target paintman_filter_hsv_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_auto_contrast_contracts paintman_filter_convolution_low_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_hsv|filter|filter_selection|filter_rgb24|filter_auto_contrast|filter_convolution_low|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

These are rebuilt core checks and static reconstruction under the stated numeric profile. Original execution, arbitrary x87 control state, runtime goldens, other original versions, UI/UX, Windows and physical input remain separate evidence. Sampled previews retain their RGBA boundary; ordinary command acceptance uses the Document driver. This contract adds no CLI filter syntax.
