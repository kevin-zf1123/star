# RGB24 table filter contract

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

These public core entries admit canonical RGB24 (`depth == 24`, `color_order == 4`) for Contrast, Level and ToneCurve. The whole-document overload delegates to the same Document entry. Settings use the existing public types and validation. Contrast shares one BYTE table across RGB; Level and ToneCurve compose `master[channel[i]]`. The [Adjust contract](adjust-render-contract.md#table-construction) describes the shared numerical builders. ToneCurve accepts loaded Bezier records through ten points under the [ToneCurve contract](filter-tone-curve-document-contract.md#tables-and-numerical-sampling).

Each request retains immutable source backing and writes private copy-on-write tiles. Successful `DocumentData` execution publishes all consumed targets together and sets `Plane::pixels_changed`. Rejection, allocation failure or cancellation retains the complete input object and its backing pointers. `Document::transact` supplies history; the `DocumentData` filter entry itself changes only its argument.

## Physical layout and writes

```cpp
const auto offset = (local_y * 256 + local_x) * 3;
// p points into one complete 256 * 256 * 3 byte tile.
auto* p = tile.data() + offset;
```

Every allocated tile has 768 bytes per physical row and stores B, G, R for each sample. The original worker also accesses `p[3]`: the B byte of the next physical sample, or the first B byte of the next physical row. It can be padding outside the logical image. Fixed plane RGB does not replace the stored RGB.

| Execution context | Selected sample operation |
| --- | --- |
| Ordinary, including plane mode 5 | When `p[3] != 0`, assign `p[2] = red[p[2]]`, `p[1] = green[p[1]]`, `p[0] = blue[p[0]]` |
| `coverage_only`, plane mode 4 | Assign `p[3] = red[p[3]]` |

Mode 5 uses the fourth-byte gate without an additional white-key test. Mode 4 may modify the next logical pixel even when that neighbor is outside the selection. An ordinary whole-result/selected-pixel copyback adapter would lose this behavior, so RGB24 uses its own kernel.

For a two-pixel row with physical bytes `10,20,30,0,50,60,255`, constant red/green/blue tables of 11/22/33 produce:

| Operation | Resulting seven physical bytes |
| --- | --- |
| Ordinary whole row | `10,20,30,33,22,11,255` |
| Mode 4 whole row | `10,20,30,11,50,60,11` |
| Mode 4 selecting only pixel 0 | `10,20,30,11,50,60,255` |
| Mode 4 selecting only pixel 1 | `10,20,30,0,50,60,11` |

`changed_pixels` counts logical RGB samples whose values differ, including neighbors changed outside the selection. Allocating a missing white tile changes every logical pixel in that tile from missing to present. A padding-only edit returns `Applied` with zero changed logical pixels. Callers publish using `FilterResult::modified()`.

## Selection and missing tiles

Raster bounds and coverage use target-local coordinates. Document bounds translate by the owner layer origin; child Common origins add no translation. Selected `DocumentData` adapter execution requires equal document, owner, plane Common and raster DPI, following the existing [selection contract](filter-selection-contract.md).

Bounds and mask bits gate each current sample before any fourth-byte access. Empty clipped bounds return `Unchanged`. A nonempty rectangle with zero selected mask bits still participates in the missing-tile behavior below.

| Source tile and context | Operation |
| --- | --- |
| Missing, ordinary | Keep absent |
| Missing, whole-image mode 4, `red[0] == 0` | Keep absent |
| Missing, whole-image mode 4, `red[0] > 0` | Allocate a complete white tile through the RGB24 RectFill profile; skip per-pixel mapping for this tile |
| Missing, selected mode 4 | Allocate white before testing individual selected samples, for every logical surface tile, including tiles outside the selection |
| Present | Visit logical samples in physical tile/row order, applying selection gates and the corresponding table operation |

The kernel retains white tiles and padding. Canonical CEL/DGA serialization applies its independent [storage Optimize contract](native-storage-contract.md); retained tiles preserve their complete physical bytes. Undo and Redo restore physical bytes, including padding.

## Limits and native boundaries

The reconstruction requires positive finite DPI, positive dimensions in the raw coordinate range, a representable area, in-range tile keys and exact tile byte counts. The operation checks cumulative storage and work for overflow. Work includes twice the logical area, tile visits and bounded table construction; storage includes retained source backing, copied tile maps, candidate tile backing and curve scratch. RGB24 siblings in one Document request share cumulative counters. These are modern resource policies.

At physical local coordinate `(255,255)`, `p[3]` lies outside the tile. If selection admits that access, the rebuild rejects the complete candidate before dereferencing it. A mask that excludes it permits execution; the whole-image missing-tile RectFill fast path also avoids that access. The native unowned read/write is not assigned a fabricated pixel value.

The original shared worker rejects depths 1, 2, 8 and 16 before entering its byte/WORD branches. These three filters retain that rejection rather than converting such targets to RGBA. [AutoContrast](filter-auto-contrast-contract.md) has a separate RGB24 statistics and materialization profile; the four [fixed convolution presets](filter-convolution-low-contract.md) retain RGB24 identity copyback and top-left allocation. [HSV](filter-hsv-contract.md) transforms RGB without a fourth-byte gate and preserves its identity copy. [Unsharp](filter-unsharp-contract.md) preserves RGB24 through full-surface CopyAll and typed top-left allocation, with no fourth-byte access. Ordinary [Gaussian](filter-gaussian-low-contract.md) preserves RGB24 and allocates white backing throughout its tile-rounded final-copy footprint. [ColorBalance](filter-color-balance-contract.md) applies its BYTE gamma conversion without alpha/mode gates and retains top-left materialization and fourth-byte identity copy. Other RGB24 filter kinds and selected mixed-DPI mapping are outside this profile. Existing menu admission and sampled FilterDialog previews retain their RGBA target boundary; this contract covers core calls and Document transactions. UI/UX and new CLI filter syntax are separate interfaces.

The `DocumentData` adapter retains its target policy: mode 4 targets the current plane; other modes consume its visible raster siblings, with whole-request atomic publication. Ordinary original-driver execution (`arg_4 == 0`) checks owner selected/visible/operable flags and selected visible siblings; a nonzero argument bypasses the selected gates. After a later failure, it restores only the failing current plane. Native worker success is a Boolean even for an unchanged scan; the public core API retains its `Unchanged` no-op result.

The ordinary [Contrast](filter-contrast-document-contract.md), [Level](filter-level-document-contract.md) and [ToneCurve](filter-tone-curve-document-contract.md) Document drivers separately implement native entry00 materialization, inverse-Common-DPI selection gates, marked traversal, normal-false restoration and typed ordinary/cached history. Their raster command routes accept RGB24. The [ordinary AutoContrast Document driver](filter-auto-contrast-document-contract.md) shares final selection and history while building its tables from complete source statistics before final application. The Raster/DocumentData adapters and sampled previews retain the policies above.

## Static sources and behavior checks

The static targets are PaintMan 6.6.0.0 x86 and rcwCmn 6.5.8.0. In the saved PaintMan, binders `65DE60`, `664A40` and `66A6F0` call backup `653F00`, shared worker `654220` and restore `653F80`. The worker's entry at `654220` gates depth; BYTE stride is `65487F`; missing-tile handling is `6548AF–654944`; selection precedes `654B44`; mode 4 writes at `654B44–654B72`, and the ordinary gate/BGR writes occupy `654B74–654BDC`. Driver `651960` defines target traversal. The runtime ASM supplies RGB24 block allocation, clear-white and RectFill behavior.

`tests/filter_rgb24_contracts.cpp` checks independent raw-byte literals, all three kinds, mode 5, holed and empty coverage, cross-row writes, missing topology, padding-only publication, translated Document bounds, multiple siblings, cumulative limits, malformed input, cancellation, allocation failure, actual Document Undo/Redo and canonical CEL save/reopen.

```sh
cmake --build build/macos-arm64 --target paintman_filter_rgb24_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_rgb24|filter|filter_selection|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

These checks establish rebuilt core behavior against static recovery. Original runtime pixels, x87 bit equivalence, other original versions, UI execution, Windows and physical input remain unverified.
