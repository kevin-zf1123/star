# AutoContrast contract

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

`FilterKind::AutoContrast` uses `std::monostate` settings and accepts canonical RGB24, RGBA32 and RGBA64. The `DocumentData` adapter requires each plane's Common depth to match its raster depth, because the native binder selects BYTE or WORD tables from Common metadata. Selection coordinates and equal-DPI admission follow the [filter selection contract](filter-selection-contract.md).

The worker retains source backing and prepares private tiles and tables. A successful request publishes pixel and storage changes together. `Applied` with `changed_pixels == 0` represents storage-only materialization; callers use `modified()` for publication. `Document::transact` supplies one history item, including that storage-only result. Rejection, allocation failure and cancellation preserve all original bytes and backing pointers, including earlier siblings in a Document request.

## Statistics and physical storage

The first pass follows the original transposed walk: outer index `0..height-1`, inner index `0..width-1`, sample `(x=outer,y=inner)`. For a non-square image, valid samples cover its upper-left `min(width,height)` square; the remaining visits use the getter's out-of-range color. Every sample contributes RGB regardless of alpha, selection, fixed plane color or opacity mode.

| Target | Valid missing tile after write-lock materialization | Out-of-range getter RGB |
| --- | --- | --- |
| RGB24 | White BGR | White |
| RGBA32 | White BGR, alpha 0 | Black |
| RGBA64 | White BGR WORDs, alpha 0 | Black |

Both statistics passes use a native write lock. The second pass visits ordinary rows across the complete logical image, so all logical surface tiles exist before final application. Newly allocated tiles have full physical clear values, including padding. The rebuild can allocate these private tiles before the first pass because their clear RGB gives the same statistics; failure or cancellation publishes none of them.

Three identity tables are prepared, each with 256 BYTE or 65,536 WORD entries. After range selection, the second pass replaces only entries observed in that channel's logical RGB samples. Values contributed solely by out-of-range getters retain identity unless also observed in the logical image. Alpha values and RGB24 padding can consequently index an identity entry during mode 4.

## Range and table arithmetic

The range finder scans 250 BYTE bins or 63,750 WORD bins. It tracks threshold clusters, first and last nonzero samples, and two Boolean outputs. A cluster starts with its high endpoint set to literal 249 for either precision. After entering a gap, thirty subsequent low-count bins end an active cluster; the first subsequent above-threshold bin clears the gap before another bin can start a cluster.

| Cluster count | Range and flags |
| --- | --- |
| Zero | Scan only bins 0..249 with initial low 249/high 0; retain both flags as true |
| One | Use its endpoints; a span at most 100 falls back to the full initial scan's first/last nonzero samples and returns early |
| Two | Compare each span with unsigned 32-bit `>= 10`; if exactly one qualifies, use it, otherwise combine first low with second high. A span at most 100 falls back to the first cluster and returns early |
| More than two | Set low to the first cluster's low when its high is more than 30 from the second low; otherwise retain the caller's prior low. Use the last cluster's high |

Early fallback clears the clustered flag and sets the wide flag from `high-low > 100`. Other branches retain both true and expand a final range 0..1 to 0..maximum. Early returns bypass that expansion. Endpoints start at maximum and remain available to later threshold attempts.

Threshold calculation uses stored binary64 arithmetic: `base = trunc(area * 0.0001)`, initially `factor = 0.9`, then up to three attempts at `trunc(base * factor)`, with `factor = factor - 0.2` stored after each failed attempt. The third factor is `0x1.fffffffffffffp-2`; base 2 therefore yields thresholds 1, 1, 0. An attempt stops when any channel retains its clustered flag.

If every wide flag is false, use common low 0 and span maximum. Otherwise, when any clustered flag is true, clear endpoints of nonclustered channels to zero. Choose the greatest signed span, breaking ties B, then G, then R. The common mapping is:

```text
scale = signed16(RT(binary64(binary64(maximum / span) * 100)))
q = trunc_toward_zero((value - common_low) * scale / 100)
BYTE blue only: q = signed16(q)
table[channel][value] = clamp(q, 0, maximum)
```

`RT` uses the existing native thousandths rule from `rtDouble2Short`, including ties toward zero. Negative spans participate in the same calculation. For zero span, the native ordinary masked x87/CRT path yields AX 0; the rebuild assigns scale 0 directly. It models this value without modifying host floating-point exception state. Legal products fit signed 32-bit arithmetic; the reconstruction uses a wider integer for the product.

Independent literals include all BYTE-white statistics mapping white to black through low 249/span -249/scale -102. With 20,164 gray samples `{10:1,11:1,255:20162}`, low 10/span 1/scale 25,500 maps white to RGB `(255,255,0)` because only blue narrows after division. WORD samples `[250..260]`, `[1000..1010]`, 63,748 and 63,749, plus white, produce low 250/span -1/scale 100 and map 63,749 to 63,499.

## Final application and persistence

Bounds and actual mask bits gate the final current sample after statistics and table construction. Ordinary RGBA uses nonzero stored alpha; mode 4 maps alpha through the red table. Ordinary RGB24 uses its fourth physical byte as the gate; mode 4 maps that byte, which can belong to an unselected neighbor or padding. The [RGB24 contract](filter-rgb24-contract.md#physical-layout-and-writes) defines this layout. Mode 5 adds no white-key test to this shared worker.

Missing tiles are already present after statistics. AutoContrast consequently does not take the ordinary RGB24 LUT worker's missing-tile RectFill shortcut. An admitted final fourth-byte access outside a physical tile rejects the complete RGB24 candidate. A mask can exclude that sample before the access.

The Raster/DocumentData region adapters can publish allocated tiles for nonempty bounds with an empty mask. Empty clipped bounds return `Unchanged` before statistics as a modern no-op policy. Explicit Raster execution with `coverage_only` models the binder's mode-4 worker; the adapters retain their target traversal and whole-request publication policy. The [ordinary AutoContrast Document driver](filter-auto-contrast-document-contract.md) instead runs statistics before the final empty-rectangle/low-depth normal-false gate, uses inverse Common-DPI selection and typed ordinary/cached history, and preserves earlier successful siblings after normal false. Its command query refuses current mode4 while allowing a marked mode4 sibling under another current mode.

The worker preserves allocated tiles and latent RGB. Undo/Redo restore physical storage. Canonical CEL/DGA saving independently applies [native Optimize](native-storage-contract.md): transparent RGBA tiles are removed, as are RGB24 tiles whose logical BGR is completely black; nonempty surviving tiles retain their padding. Filter publication and saved topology are distinct states.

## Limits and evidence

Targets require positive finite DPI, positive dimensions in the raw coordinate range, a representable area, valid tile coordinates and exact byte counts. Storage and work accumulate across all AutoContrast siblings. Charges include four logical scans, numeric work, full physical tile initialization/cloning, retained source bytes, map copies and histogram/table scratch. The Raster/DocumentData adapters reject depths1/2/8/16 and mismatched Common/raster precision atomically. The ordinary Document driver runs low-depth statistics privately, then restores that child after the final worker returns normal false.

The static targets are PaintMan 6.6.0.0, rcwCmn 6.5.8.0 and the matching rtwUtl analysis. PaintMan provides range finder `65E230`, BYTE/WORD workers `65E740/65ECA0`, binder `65F230`, identity initialization `614AD0` and final application `654220`. rcwCmn provides `MoveCursor`, write-lock block allocation, typed getters and clear values. rtwUtl locates `rtDouble2Short@1100EED0`; its CRT route through `_modf@1101C730`, `__modf_default@1101FB0A` and `__ftol2@1101C50C` establishes the zero-span value under masked invalid conversion.

`tests/filter_auto_contrast_contracts.cpp` covers independent numerical literals, transposed sampling and typed out-of-range colors, unique zero-alpha extrema, observed identity entries, actual selection, mode 4/5, missing topology, shared limits, malformed input, cancellation, allocation failure, Document publication/history and canonical CEL save/reopen. The existing range fixtures use square images so they isolate arithmetic; the dedicated non-square cases establish coordinate behavior.

```sh
cmake --build build/macos-arm64 --target paintman_filter_auto_contrast_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_auto_contrast|filter|filter_selection|filter_rgb24|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

These are static reconstruction and rebuilt core checks. Original execution, arbitrary x87 control state, runtime pixel goldens, other original versions, UI/UX, Windows and physical input remain separate evidence. Sampled previews retain their RGBA boundary; ordinary command acceptance uses the separate Document driver. This core contract adds no CLI filter syntax.
