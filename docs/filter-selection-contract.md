# Filter Selection Contract

Public raster FILTER commands apply their current selection during preview, execution and repeat. The 13 RGBA backend kinds share output selection semantics, with the component ordering required by Dust. RGB24 table filters gate the current physical sample and retain the side effects described in their [core contract](filter-rgb24-contract.md). Settings and repeat state store filter parameters; the selection is captured separately for each execution.

## 1. Interfaces and ownership

```cpp
FilterResult apply_filter_region(Raster&, FilterKind, const FilterSettings&,
    Rect target_bounds, const FilterExecutionOptions& = {},
    std::stop_token = {}, const std::optional<RasterSelection>& = {});
FilterResult apply_filter_region(DocumentData&, FilterKind,
    const FilterSettings&, const std::optional<Rect>& document_bounds,
    std::stop_token = {}, const std::optional<RasterSelection>& = {});
```

The Raster entry uses target-local coordinates for both bounds and coverage. The `DocumentData` entry translates document bounds by the owning layer origin; coverage is already owner-local. Child-plane Common origins are metadata and add no translation. Existing `apply_filter` overloads retain whole-image execution. These entry points add C++ symbols without changing existing type layouts, signatures or CEL/PFF storage.

`DocumentData` execution stages every eligible target before publication. A cancelled or rejected target leaves the complete input document unchanged, including earlier targets. Gaussian retains its current-plane target policy; other kinds retain their existing layer and sibling-plane policies.

The uncached ordinary `Document::apply_dust_filter` reads its live `RegionSelection` and owns the [Dust driver and typed ROI history](filter-dust-contract.md#ordinary-document-driver-and-history). A nonempty child0 common window binds all children before marked-target execution. Normal `Skipped` and `WorkerFailed` retain prebinding dirtiness and completed worker writes without adding history; cancellation and rejection preserve the complete live input. Empty worker bounds can therefore coexist with dirty bindings. Successful workers record one typed item even without pixel or backing changes.

The [ordinary Gaussian Document driver](filter-gaussian-document-contract.md) uses the same marked traversal and typed publication protocol, with its own carrier-page geometry, unscaled selected bbox and plain translated mask sampling. Its `DocumentData` current-plane adapter remains a separate interface. Gaussian Document copyback materializes the complete final footprint even with zero mask coverage; state0 can copy a margin when work itself is empty or outside the target.

The ordinary [Contrast](filter-contrast-document-contract.md), [Level](filter-level-document-contract.md) and [ToneCurve](filter-tone-curve-document-contract.md) Document drivers share BYTE physical writes, inverse Common-DPI per-pixel selection gates and typed history. Their bitmap gate samples the original carrier at the inverse-mapped coordinate minus the selection-to-owner translation. States0/1 scan the actual page; an empty state2–4 early rectangle returns normal worker false. Their Raster/DocumentData adapters remain independent.

The table-filter `Document::apply_*_filter` wrappers also support an Adjust owner through its dedicated [attached-helper executor](adjust-render-contract.md#attached-helpers-and-commands). Adjust query, structural addition history and retained session tables are separate from raster preview tokens and ROI history.

The [ordinary AutoContrast Document driver](filter-auto-contrast-document-contract.md) uses the same inverse Common-DPI predicate after full-source statistics. At64 bits it consumes full WORD tables. Low-depth or empty-final-rectangle normal false restores the current child after statistics; zero mask coverage over a nonempty rectangle remains successful.

The ordinary [HSV, ColorBalance and Unsharp drivers](filter-color-document-contract.md) use inverse Common-DPI selection, marked traversal, normal-false restoration and typed ordinary/cached history. Their numerical kernels and backing rules remain depth-specific. The [four fixed convolution drivers](filter-convolution-document-contract.md) compute from the complete source before inverse-mapped output gates; mode4 filters alpha while retaining center RGB. All 13 kinds share the baseline token and acceptance protocol.

## 2. Selection and source sampling

This table describes the Raster/DocumentData region adapters. The ordinary Document drivers for all 13 kinds use their dedicated geometry and normal-result publication contracts.

| Input | Execution |
|---|---|
| State 0 or 1 | LUT, color and fixed-kernel filters use the full admitted target. Gaussian retains its separately clipped document-page work rectangle. Dust uses the actual selection carrier rectangle and retained origin for state 0, and the stored logical rectangle for state 1. |
| State 2 | Translate and clip the logical rectangle; ignore mask backing. |
| State 3 or 4 | Intersect the logical rectangle with actual immutable mask coverage. RGBA holes and excluded corners remain unchanged. |
| Empty rectangle or mask | RGB24 fixed convolution materializes a missing top-left tile even for empty clipped bounds or a zero mask. Other kinds preserve content, dirty state and Redo on empty clipped bounds. With nonempty bounds, AutoContrast statistics, HSV, ColorBalance, Unsharp, low-depth Gaussian, Dust and RGB24 table mode 4 can allocate missing tiles even for an empty mask; other RGBA kinds preserve backing. A normally completed Dust scan with nonempty bounds reports `Applied` even when no backing or pixel changes. |

At 32/64 bits, Contrast, ToneCurve, Level, HSV and ColorBalance restrict final writes. The four fixed convolution kinds retain their full source neighborhoods, including samples outside the selection. [Unsharp](filter-unsharp-contract.md) uses the full BYTE neighborhood at 32 bits; its canonical 64-bit neighborhood getter returns zero, so its mean is the center WORD divided by the full clipped neighborhood count. [AutoContrast](filter-auto-contrast-contract.md) retains the original transposed histogram walk, typed out-of-range getters and complete normal-row pass that materializes missing tiles and writes observed table entries; selection gates only its final application. Gaussian retains its existing full-neighborhood selected copyback at RGBA depths. Its [low-depth final copy](filter-gaussian-low-contract.md) preserves content and allocates backing independently of actual mask bits. RGB24 mode 4 can change the next physical B byte or padding outside the selected sample.

[Fixed convolution at low depth](filter-convolution-low-contract.md) bypasses convolution: 1/2/8/16-bit targets return `Unchanged`; RGB24 retains existing bytes and allocates only a missing top-left white tile. Its selected four-byte identity copyback has no mode 4/5 branch, and an admitted physical-tail access outside the tile rejects atomically.

[HSV](filter-hsv-contract.md) transforms stored RGB at 24/32/64 bits without alpha or mode 4/5 gates and preserves the alpha/fourth-byte copy. Nonempty bounds materialize a missing top-left tile even with zero mask coverage. Its arithmetic retains the original BYTE/WORD operation order, including RGB changes with zero parameters.

[ColorBalance](filter-color-balance-contract.md) transforms stored RGB at 24/32/64 bits using reciprocal multiplication and gamma powers, independently of alpha and modes 4/5. It materializes typed top-left backing for nonempty bounds, preserves alpha/fourth-byte identity and rejects an actually consumed RGB24 physical-tail access. Neutral settings can change RGB by one; lower packed/gray depths retain native rejection.

[Unsharp](filter-unsharp-contract.md) accepts all seven canonical depths. With nonempty bounds it materializes typed top-left backing before mask-bit tests. Depths below RGBA retain existing bytes; RGBA also materializes selected output blocks. Missing halo-only blocks remain absent after copyback. Stored RGB transforms independently of alpha and mode 4/5, with the raw 0..255 threshold at both RGBA depths.

[Ordinary Dust](filter-dust-contract.md) preserves ordered scanline discovery, reported-rectangle mask export and visited ordering before size and strict work-rectangle containment. Physical source probes can allocate blocks even when the component is rejected. Actual coverage then clears component points within the physical carrier and optimizes zero component blocks before neighboring colors are chosen. Neighbor reads and seed-cursor restoration can also allocate original blocks. Excluded component points can become replacement-color neighbors; clipping an independently completed Dust result would change this behavior.

The ordinary 32/64-bit region adapter, excluding Gaussian, Dust, AutoContrast, HSV, ColorBalance and Unsharp, computes an immutable full-source result and merges only selected pixel differences into a private candidate. Its `changed_pixels` counts those differences, and unselected physical tile backing is retained. This adds a temporary raster result and a pass over the union of materialized source/result tiles. Gaussian, Dust, AutoContrast, HSV, ColorBalance, Unsharp, RGB24 table filters and low-depth fixed convolution use dedicated region kernels with their own backing policies.

## 3. Command publication

MainWindow captures bounds and actual mask coverage for direct, setup and repeat commands. Repeat uses the live selection with the remembered filter parameters. FilterDialog resamples the same half-open bounds and mask for its sampled preview, and its worker receives the full-resolution capture. Preview runs the Raster entry so an admitted secondary-layer mode is not replaced with a synthetic primary-layer context.

A modal result publishes only while content generation, target indices, selection value and selection generation still match the capture. Generic `Applied` results create one `PreserveCurrent` history item and refresh shared views; `Unchanged` retains existing history. The noninteractive Dust repeat route uses `Document::apply_dust_filter`, including its independent query/execution gates and common binding ROI. Only its `Applied` result updates repeat state and refreshes document views. Interactive Dust uses an opaque baseline token and the actual selection carrier. Preview-enabled preparation runs without bindings; cached acceptance records per-child typed ROI history even for normal driver1/2. Preview-disabled preparation retains the uncached driver and common binding window. Both paths publish private raster candidates through the Document; the sampled visual preview remains separate. Chart filtering remains independent of raster selection.

Gaussian interactive acceptance uses the same generic `FilterPreview` token and cached/uncached policy; repeat uses `Document::apply_gaussian_filter`. The five-family command query and four-family raster execution admission remain separate, so `10000400` opens settings-only interaction and performs no Gaussian repeat. Gaussian Common and raster DPI can differ: worker geometry uses Common DPI, radius uses raster DPI, and carrier mask pixels remain unscaled. Contrast, Level and ToneCurve also route direct/setup/repeat through `FilterPreview` and their dedicated Document entry points. Their workers use inverse Common-DPI mapping, independently of raster and carrier DPI. Settings-only interaction remains separate from raster execution. AutoContrast direct/repeat uses its own Document entry without Setup and rejects current mode4 in query; its marked mode4 siblings still execute. HSV, ColorBalance, Unsharp and the four fixed presets use their dedicated Document drivers for Apply/repeat and interactive acceptance. Sampled visual previews retain the Raster adapters described above.

## 4. Limits and evidence

The region entries admit the existing canonical editable 32/64-bit raster profile; core Contrast, Level and ToneCurve also admit canonical RGB24 under their [physical-byte contract](filter-rgb24-contract.md), while AutoContrast has its [typed statistics contract](filter-auto-contrast-contract.md). The four fixed presets also admit the [canonical low-depth profile](filter-convolution-low-contract.md), [HSV](filter-hsv-contract.md) and [ColorBalance](filter-color-balance-contract.md) admit RGB24, [Unsharp](filter-unsharp-contract.md) admits all seven canonical depths, and ordinary [Gaussian](filter-gaussian-low-contract.md) admits low-depth identity copyback with its own backing footprint, and [Dust](filter-dust-contract.md) admits all seven canonical depths with ordered discovery and typed storage side effects. Selected `DocumentData` adapter execution requires equal document, owner, plane Common and raster DPI for every consumed target. A different-DPI sibling rejects that complete candidate. Dust Document operations accept mixed owner/child/carrier DPI and map each worker independently. Uncached history uses child0's common window; cached history uses each child's own window and skips empty bindings. Dust children require matching Common/offscreen metadata and DPI. All twelve non-Dust Document kinds admit independent positive finite Common and raster DPI while retaining matching dimensions/depth. Sampled/live visual previews, other native profiles, [Adjust rendering](adjust-render-contract.md) and original pixel/platform acceptance are separate capabilities.

The selected original is Windows PaintMan 6.6.0. The static paths are:

| Family | Static selection evidence |
|---|---|
| LUT and AutoContrast writes | `654220`, state gate `654358–654366`, mapped mask/write gates `6546FE–654781` and `654AB8–654B3E` |
| AutoContrast statistics | Full-source histogram workers `65E740`/`65ECA0`; byte scan `65E838–65E8A4` |
| Fixed convolution copyback | `6579F0 -> 656980`, selection state `656AE7–656AFB`, mapped output gates `656D7C–656E1D` and `657182–657226` |
| HSV and ColorBalance | `663810`, `66392D–66393B`; `65C9A0`, `65CAB7–65CAC5`, followed by mapped mask/write gates |
| Unsharp | `655E90`, state `655F63–655F77`, output gates `656235–6562B3` and `6565B5–656633` |
| Gaussian | `65C0A0 -> 65BF90`, state `65C100`, bounds `65C253`, mask branch `65C2D6–65C2E2` |
| Dust | `6618A0 -> 6614D0 -> 660F00`; component/ROI `65FF20`, mask-before-neighbor selection `660B70` |
| Uncached Dust driver and history | Query `6552E0`, marked driver `651960`, transaction `6540D0 -> 449720 -> 44C4E0` |
| Cached Dust acceptance | Baseline `6577A0`, preview `653250 -> 657920` (reset), then `651960`; acceptance `657700 -> 6540D0 -> 449570 -> 44C4E0` |

The functional suites cover all 13 kinds at 32/64 bits with rectangles and holed masks, whole-source response, histogram and halo witnesses, Dust ordering, translated origins, multi-plane atomic rejection, cancellation and exact backing preservation on no-op. The Dust Document suite covers native query/driver gates, common versus per-worker ROI, mixed DPI, normal-failure publication, empty history, native dirty latches, identity replay and exceptional atomic refusal. Production command checks cover direct filtering, current-selection repeat, preview, worker acceptance, modal stale selection, history and secondary-layer Dust. They invoke QActions and dialog controls programmatically without mouse/tablet events.

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_filter_selection_contracts paintman_filter_selection_ui_contracts paintman_filter_contracts paintman_filter_tool_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_selection|filter_selection_ui|filter|filter_tool)_contracts$'
```

These are static recovery and rebuilt behavior checks. Original runtime pixels, 6.6.8 behavior, x87 bit equivalence, physical input and Windows execution are unverified.
