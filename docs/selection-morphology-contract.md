# Selection expansion and shrinking

```cpp
enum class SelectionMorphology { Expand, Shrink };
int selection_morphology_radius(double millimeters, double carrier_dpi);
RegionSelection morph_selection(const RegionSelection&, int page_width,
    int page_height, SelectionMorphology, int radius_px,
    std::stop_token stop = {});
bool Document::morph_region_selection(SelectionMorphology, int radius_px,
    const std::string& label, std::stop_token stop = {});
```

These core entry points implement standalone `SELECT_EXPAND` and `SELECT_SHRINK`. Rectangle, Mask and VectorIndicated admit the operation independently of the active artwork target. Cleared and FullPlane return unchanged from the helper; the Document adapter returns `false` without history. Every admitted command records one selection edit, including radius zero and unchanged bit results.

## Radius and work bounds

The operation accepts a resolved nonnegative integer radius. Metric conversion uses the explicit selection carrier DPI:

```text
radius = rtDouble2Int(millimeters * carrier_dpi * 0.03937007874015748)
```

The conversion retains binary64 operation order and the native quantized tie rule. `0.1 mm` at `72 DPI` resolves to zero. The caller supplies the resolved DPI from the [selection carrier binding](selection-carrier-contract.md). Standalone distance settings belong to `Data/SelectExpand` or `Data/SelectShrink`, with native `ExpandMm=0.1` and `ExpandPx=1`; tool-side `ShrinkType` and `ExpandOn` have separate contracts.

Let `B` be the stored carrier-local bounds and `P={-origin.x,-origin.y,page_width,page_height}` the translated page. Expand inflates `B` by the radius; Shrink inflates `B` by exactly one pixel. If the inflated rectangle intersects `P`, their intersection becomes the work rectangle `U`. An empty intersection preserves the inflated rectangle. A valid carrier can therefore support work wholly outside the page.

The rebuild requires `U` to fit within the physical carrier and checks signed-coordinate arithmetic before allocation. The mask must fit raw coordinates and its backing type. Work beyond this safe physical domain rejects; it is not clipped to an approximate result. Negative radii, invalid modes or states, mismatched mask dimensions and missing Mask/VectorIndicated backing also reject. A lazy Rectangle materializes its stored bounds within the carrier; an existing mask is the authority even for Rectangle.

## Bits and physical blocks

The first pass scans columns vertically, and the second scans rows horizontally. Expand uses the OR of the radius window; Shrink uses AND. Each window includes only points within `U`. Outside-work samples do not act as zeros. A filled page in Rectangle state consequently survives even a shrink radius larger than the page.

Expand starts with a fresh zero scratch mask and writes its vertical result there. Its horizontal pass writes into a copy of the original physical mask. Shrink copies the original mask to scratch, applies its vertical pass, copies scratch to the result, and applies the horizontal pass. Both operations preserve bits outside `U`.

Physical block ownership follows the native write cursor in addition to these bit rules. For a scanline `[L,R)`, each transition compares the current source bit with the preceding state, initialized from the first source bit:

| Operation and transition | Writable cursor interval, including the final cursor |
| --- | --- |
| Expand, selected stays selected | `[i,i]` |
| Expand, selected to clear | `[i,min(i+radius,R)]` |
| Expand, clear to selected | `[max(i-radius,L),i+1]` |
| Shrink, selected to clear | `[max(i-radius,L),i]` |
| Shrink, clear to selected | `[i,min(i+radius,R)]` |

Every in-carrier point in these intervals visits its block. The final cursor can allocate an empty block just beyond `U`; radius zero can allocate a block without changing any bits. Grow scratch allocations are discarded with scratch, while Shrink scratch allocations transfer through its full copy. Neither operation optimizes blocks.

The implementation computes bits with linear prefix counts and records cursor visits as intervals of physical tiles. Its work scales with scanned pixels and tile ranges rather than radius times transitions. Candidate and scratch storage depend on the actual padded bitmaps, block tables and scanline buffers.

Expand commits Mask state with `bounds=U`, including an all-zero result. Shrink uses the selected-bit extent of the complete resulting carrier, including stray bits outside `U`. An empty shrink clears state, bounds, origin, backing and indication cache while retaining carrier size and vector flags. A nonempty result retains origin and carrier size; an old VectorIndicated state clears its cache and cache origin.

## History, cancellation and evidence

`Document::morph_region_selection` uses `edit_region_selection`, so floating settlement and the new selection publish as one history item. Undo/Redo follow the shared selection normalization rules. Selection-only edits preserve ordinary artwork and dirty state. Standalone publication and unpaired selection replay refresh native vector indication fields under the [Vector Indication Contract](vector-indication-contract.md). Invalid input, allocation failure or an observed stop leaves the candidate unpublished and preserves existing Redo. Stop is checked before computation, between scanlines and before returning the candidate; cancellation reports an exception.

Static evidence is PaintMan 6.6.0: `sub_677F00` at PaintMan Win32 orchestrates the operation; `sub_584600` at line `635489` and `sub_584B70` at line `636021` implement the passes. Metric conversion is `sub_56AA40` at line `593727`. rcwCmn Win32 supplies the failed-intersection behavior; write-lock and cursor allocation are at lines `166543`, `149197`, `38413` and `38576` in that DLL export.

The dedicated test enumerates every 3 by 3 mask against an independent direct square-window oracle at radii 0, 1 and 4. Literal cases cover page edges, off-page work, stray bits, empty expansion, indication cleanup, physical cursor allocations, metric conversion, history, floating settlement and failed publication.

```sh
cmake --build build/macos-arm64 --target paintman_selection_morphology_contracts paintman_selection_invert_contracts paintman_selection_contracts paintman_floating_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_morphology|selection_invert|selection|floating)_contracts$'
```

The interfaces provide headless C++ execution. Distance-dialog persistence and menu wiring are separate integrations. Validation uses local core tests and static original-code analysis; original-runtime comparison, Windows, mouse control and physical pen checks remain separate.
