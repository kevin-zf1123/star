# Vector color bitmap selection

```cpp
bool can_select_vector_color_bitmap(const DocumentData&,
    SelectionColorCommand) noexcept;
RegionSelection select_vector_color_bitmap(const DocumentData&,
    const RegionSelection&, SelectionColorCommand, Pixel reference,
    bool additive_space = false, bool minimum_width = false,
    std::stop_token stop = {});
bool Document::select_vector_color_bitmap(SelectionColorCommand,
    Pixel reference, const std::string& label,
    bool additive_space = false, bool minimum_width = false,
    std::stop_token stop = {});
```

These headless APIs generate a bitmap selection from the current vector plane. They expose the bitmap producer used when native `VecselectType` bit 0 is set. Color and NotColor replace the selection; ColorAdd adds; ColorSpace uses the explicit additive modifier. The caller captures the global minimum-width preference in `minimum_width`.

## Source and predicates

The command query requires visible current owner and plane, a vector-family plane, and an owner without auxiliary bit `0x40000000`. ColorSpace additionally excludes opacity mode 4. Owner/plane busy and selected flags have no role. Execution admits decoded Line/244-Line, Paint/Select and temporary Line owners with current Pure-Line, Vert-Line or Face planes; opaque sources and unsupported envelopes reject.

LC selection uses the current plane's forward LC list and its original logical Color64, packed as `AAAABBBBGGGGRRRR`. Vert plane common color, density and alpha magnitude do not replace that color. Only matching LCs are projected into stored drawing geometry. Source graph identities, ownership and attachments are validated before projection; unmatched unsupported widths do not enter the renderer.

| Object | Color / ColorAdd | NotColor | ColorSpace |
| --- | --- | --- | --- |
| LC | Exact Color64 equality | Exact Color64 inequality | Original Color64 outside the YIQ thresholds |
| Solid Face | Face bit 0 set and exact Color64 equality | Bit 0 clear, or unequal Color64 | Original Color64 outside the thresholds |
| Gradient Face | False | True | Any original gradient stop outside the thresholds |
| Texture Face | False | True | Any backed logical source pixel outside the thresholds |

The shared [raster color predicate](raster-color-selection-contract.md#colorspace) defines normalization, arithmetic order and strict thresholds. Solid and gradient tests inspect WORD alpha. Texture tests use the native logical Get32 conversion, including each WORD's high byte for a 64-bit source, then inspect byte alpha. Thus alpha WORD 1 remains visible to a gradient predicate and becomes zero in a texture predicate.

Gradient position, axis, type and dither fields do not participate in this query. Intrusive stop IDs must be live and exclusive across gradations so the saved order represents the loaded native linked chains. Texture transforms and cursor modes also do not participate. Texture source images admit canonical 1/2/8/16/24/32/64-bit storage, including sparse images; missing blocks and physical padding outside logical dimensions contribute no pixels. A material match selects the entire Face Region.

Negative Face material references produce no ColorSpace match. Unknown Face low nibbles retain the loader's zero color and null material fields. Bit 0 still controls their color predicate; an unknown odd kind can therefore match zero Color64. Only exact low nibbles 2 and 4 install gradation/texture pointers during archive loading. A default integer material ID of zero in another kind represents that null field, rather than pool index zero. Invalid image framing is rejected; it is not treated as a valid null image encoding.

## Drawing and coordinates

The producer allocates a page-sized, page-DPI one-bit scratch surface. Replace first clears selection state, origin and backing while retaining the old carrier dimensions. Add retains the old selection and origin. For each matching object, the producer projects every saved LC or outer Region bbox edge by first computing `ratio = binary64(ownerDPI / childDPI)`, then truncating `binary64(edge * ratio)` toward zero, translates by `owner.origin - selection.origin`, and intersects the result with the translated page and physical scratch rectangle.

Each object receives its own projected clip; each clip is divided at the physical 256-pixel block boundaries before constructing the drawing context. Geometry uses fixed raw scale 16 and the integer owner-to-selection translation, independent of the bbox DPI ratio. Child position is not another geometry offset. There is no clip inflation. At page DPI 144 the curve sampling step is 72 raw units.

Matching LCs draw in forward source order. Alpha WORD zero clears covered bits; every nonzero WORD sets them. A later transparent LC can erase an earlier opaque LC. The Line polygon writer includes its right span endpoint and retains native cursor-only block allocations. The optional minimum width is raw Float32 `9.600000381469727` (bits `4119999a`); the default is zero. Saved gates and endpoint profiles remain authoritative with either setting.

A matching Face fills its original-span Region directly, including holes and saved Loop/MC gates. Its material alpha and texture samples do not mask that fill. The Face polygon writer uses its separate half-open right-edge rule; center-confirmed no-point blocks use half-open RectFill. The producer shares the bitmap across matching objects and keeps per-context cursor resets. It does not convert through an RGBA owner cache.

## Publication and retained carriers

No matches or an empty scratch extent leave Add unchanged and clear Replace. A nonempty extent is computed while the native outer write lock remains live, so every page scratch block is present before publication. The producer combines the tight extent through the direct-mask path without a ShrinkType validator or Optimize.

The operation rectangle is admitted against `page - selection.origin`, independently of source and target storage sizes. Stored Replace bounds retain that admitted rectangle; Add takes its union with the old bounds. Actual bit operations clip separately against the page scratch and retained target carrier. Consequently a nonempty stored selection can have no accessible selected bits when its old carrier is smaller than the page.

One-bit CopyAll requires equal source/target dimensions and a request covering both complete surfaces. Otherwise Copy keeps the target carrier and follows normal block/row paths. A clipped piece narrower than 256 pixels performs its terminal NextY even beyond the source's logical bottom when that cursor remains inside the target. For source 128 by 256 and target 128 by 512, full-source Replace retains present blocks `(0,0)` and `(0,1)`; the latter is empty. Active-selection Add performs OR and retains only the source-backed `(0,0)` block for that input.

For a 4 by 4 page, old carrier 260 by 4 and old origin `(-255,0)`, Replace draws with origin zero and copies into the retained carrier. Add keeps its origin; its translated page begins at x 255, beyond the scratch's x range `[0,4)`, so it preserves the old selection.

The Document adapter settles floating content through the selection edit path and groups settlement and bitmap history. It prepares all history allocations in a private Document, validates the live generations, admission, selection and floating identity, then publishes with a nonthrowing swap. Failure, observed cancellation or stale reentry leaves that candidate unpublished. Every admitted call records selection history, including an empty result. Selection-only work preserves ordinary artwork dirty state.

## Limits and evidence

The producer checks carrier geometry, section lengths and child counts. It accounts for work and storage across source decoding, geometry preparation, original-span routing, texture decompression/scanning, bitmap extent and result combination. These are rebuild resource policies. Borrowed source mutation requires caller serialization.

These APIs own bitmap generation and its selection history. The free bitmap producer retains vector flags and leaves primitive marks unchanged. Standalone Document publication and unpaired selection replay refresh global indications from current preferences under the [Vector Indication Contract](vector-indication-contract.md). Primitive color-mark selection has its own producer and publication rules. Menu and preference integration are separate. CEL/DGA/PFF layouts retain their formats; C++ consumers must rebuild for the additive APIs.

Static evidence is the saved PaintMan 6.6.0 export. `676DB0` starts at PaintMan Win32; LC iteration begins at `6770E0`, Face iteration at `677351`, and bitmap extent/publication at `677710`. Query `674D60`, WORD/byte ColorSpace adapters `674F00`/`674E70`, texture scan `674F70`, bbox conversion `61F9A0`, direct-mask combination `616490` and copy helper `615B30` define the remaining boundaries. Face load initializes the material union at `598B08` and reads only exact low-nibble kinds. One-bit Copy is in rcwCmn Win32 at `10571602`; its CopyAll equality gate is `10571648`.

Behavioral tests exercise independent complete LC/Face bitmap literals, all ordinary Pure/Vert aliases, transparent overwrite, owner/child DPI mapping, expanded and cropped carriers, source/target Copy topology, gradient/texture predicates, selection history and allocation-triggered failure, reentry and cancellation. Shared Region and Line bit-renderer suites cover the extracted sinks and existing profiles.

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_selection_vector_color_contracts paintman_selection_color_contracts paintman_selection_contracts paintman_vector_region_probe_contracts paintman_vector_bit_mask_render_contracts paintman_document_history_contracts paintman_floating_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_vector_color|selection_color|selection|vector_region_probe|vector_bit_mask_render|document_history|floating)_contracts$'
```

The evidence combines original-code static analysis and local core execution. Original-runtime, Windows, mouse-control and physical-pen validation are outside this scope.

The unified [Document color command](selection-color-command-contract.md) now owns native query/branch dispatch, private publication and unpaired selection/floating history for its certified profiles. This explicit producer remains available with its existing admission and limits. Local vector-owned settlement and tool-command capture remain separate.
