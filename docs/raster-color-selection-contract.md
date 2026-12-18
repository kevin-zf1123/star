# Raster color selection

```cpp
enum class SelectionColorCommand { Color, NotColor, ColorAdd, ColorSpace };
bool can_select_raster_color(const DocumentData&, SelectionColorCommand) noexcept;
RegionSelection select_raster_color(const DocumentData&, const RegionSelection&,
    SelectionColorCommand, Pixel reference, bool additive_space = false,
    std::stop_token stop = {});
bool Document::select_raster_color(SelectionColorCommand, Pixel reference,
    const std::string& label, bool additive_space = false,
    std::stop_token stop = {});
```

These headless interfaces implement the raster branches of `SELECT_COLOR`, `SELECT_NOTCOLOR`, `SELECT_COLORADD` and `SELECT_COLORSPACE`. Color and NotColor replace the selection; ColorAdd adds to it. ColorSpace uses the explicit additive modifier. `Pixel` supplies logical WORD RGBA channels; byte comparisons select their high bytes.

## Admission and coordinates

The query requires visible current owner and plane, a raster-family plane, and an owner without the auxiliary `0x40000000` bit. ColorSpace also requires plane mode other than 4. Busy and selected flags, plus Wand's special plane-family gate, have no role in this query. The query is a command gate; execution validates canonical decoded storage and resolution metadata separately.

The worker scans the page translated by negative owner origin, clipped to the source offscreen. It translates each source pixel into the existing selection carrier by `owner.origin - selection.origin`. Child position and source-to-owner DPI ratios do not resample these coordinates. Existing selection coverage, seeds, connectivity, CloseGap and ColorMargin do not restrict the scan.

The result retains carrier dimensions and vector flags. A nonempty result combines the tight incoming extent through the direct-mask path with control 0, without a ShrinkType validator. Empty Replace clears state, bounds, origin and backing while retaining carrier dimensions. Empty Add preserves the old selection. ColorSpace below 32 bits returns the old selection; its Document command still records an admitted history item.

## Equality and missing storage

| Present source depth | Color equality |
| --- | --- |
| 1 | Stored bit equals whether reference WORD alpha is nonzero |
| 8 | Stored byte equals `255 - (reference.r >> 8)` |
| 2, 16, 24 | False |
| 32, ordinary mode | Exact packed byte RGBA, including transparent RGB |
| 64, ordinary mode | Exact WORD RGBA, including transparent RGB |
| 32 or 64, mode 4 | Stored alpha equals the reference RGB gray value at that depth |

Gray is `(4897*R + 9611*G + 1876*B) >> 14`, using high-byte channels at depth 32 and full WORD channels at depth 64. For reference WORD RGB `1234/3456/5678`, the gray values are byte 45 and WORD 11786.

Depth-32 mode 5 first accepts exact equality. If reference WORD alpha is zero, or its converted byte RGB is white, it additionally accepts every present pixel with white byte RGB. Depth 64 retains exact equality in mode 5.

Missing source blocks have their own branch: they match a zero-WORD-alpha reference at every depth. Depth-32 mode 5 also matches a white-byte-RGB reference. This branch is independent of the absent raster accessor's default RGB. NotColor complements the equality result. For example, with a transparent-black reference, a present transparent-white pixel fails ordinary 32/64 equality, a missing pixel succeeds, and a present transparent-black pixel succeeds.

## ColorSpace

ColorSpace selects nonzero-alpha pixels outside the recovered YIQ thresholds. Missing blocks contribute no pixels. Let normalized channels be `r`, `g`, `b`:

```text
Y = .299*r + .587*g + .114*b
I = .596*r - .275*g - .321*b
Q = .212*r - .523*g + .311*b
C = sqrt(I*I + Q*Q)
select = (Y + C > 1.05) || (Y - C < -.2)
```

Normalization uses the original Float32 constants with bits `3b808081` for bytes and `37800080` for WORDs, followed by the native Float32 spill. Coefficients are Float32 values. Arithmetic follows the executable's default 53-bit x87 precision with explicit binary64 operation order and strict binary64 thresholds. The implementation prevents fused multiply-add contraction through the shared numeric adapter.

Literal opaque black, white, red, green, blue, yellow, magenta and cyan select as `0,0,1,1,1,1,0,1`; transparent red selects zero.

## Physical blocks and history

Present source blocks write-lock their mapped scratch pieces before evaluating pixels. When the worker scans its extent while retaining that write lock, it materializes the complete scratch carrier. A nonempty extent passes that scratch to selection combination; the live selection receives the tight Copy/OR result rather than the whole scratch by default.

Same-coordinate one-bit Copy preserves its cursor topology. Full-surface CopyAll retains all source blocks. A 256-wide piece uses raw copy/clear without a final cursor advance. A narrower piece advances NextY after its last row, for both present and missing source blocks; an in-carrier next tile row can therefore remain present with zero bits. No Copy optimization removes it. With a 512 by 512 carrier and the only selected bit at `(1,255)`, Replace retains blocks `(0,0)` and `(0,1)`. A full-width 256-pixel piece at that row retains only `(0,0)`.

The Document adapter settles existing floating content before scanning and groups that settlement with selection history. Every admitted invocation records a selection item, including no matches or a below-32 ColorSpace no-op. Selection-only work preserves ordinary artwork and dirty state. Standalone publication and unpaired selection replay can update other admitted vector owners' indication fields from the result bitmap and current preferences under the [Vector Indication Contract](vector-indication-contract.md). Native selection replay may resolve an unspecified carrier size, and existing layer insertion/removal history maintains its own active-owner markers.

The adapter prepares the operation and all history allocations on a private Document. It checks current generations, selection, floating identity and admission after preparation, then publishes with a nonthrowing swap. Allocation failure, an observed stop or stale reentrant selection leaves the candidate unpublished and preserves newer state and existing Redo. This atomic publication policy belongs to the rebuild.

## Limits, evidence and validation

The mask must fit raw coordinates and its backing type. A checked work counter covers the source rectangle, complete carrier and nonempty incoming extent. Malformed tiles, unsupported color orders and inconsistent decoded depth/resolution reject before pixel access. Caller mutation of borrowed source data requires serialization.

The vector branches use current-plane object materials, a separate one-bit renderer or primitive marks, and their own replay semantics. They are outside these raster entry points. Menu wiring and application preferences are separate integrations. Persistent CEL/DGA/PFF layouts retain their formats; the additive C++ APIs require consumers to rebuild.

Static evidence is PaintMan 6.6.0: `sub_674D60` is the query (PaintMan Win32); `sub_675F70` scans equality (line `1044903`); `sub_676760` scans ColorSpace (line `1045785`); `sub_674DC0` and its byte/WORD adapters implement the numerical predicate (line `1043143`). Gray helpers are `sub_425E10` and `sub_425E40`. The write-locked extent scan is rcwCmn Win32 together with `GetExtentRect` at address `10553680`; one-bit Copy starts at line `215671`.

Tests use literal seven-depth samples, missing/present-zero distinctions, alpha/white-key and gray cases, YIQ palette results, carrier translation, mixed DPI without resampling, empty/add results, cursor-only blocks, history, prior floating settlement, allocation failure, cancellation and allocation-triggered selection reentry.

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_selection_color_contracts paintman_selection_contracts paintman_selection_tools_contracts paintman_selection_invert_contracts paintman_selection_morphology_contracts paintman_floating_contracts paintman_document_history_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_color|selection|selection_tools|selection_invert|selection_morphology|floating|document_history)_contracts$'
```

Validation uses static original-code analysis and local core execution. Original-runtime comparison, Windows, mouse control and physical pen validation remain outside this evidence.

The unified [Document color command](selection-color-command-contract.md) now owns native query/branch dispatch, private publication and unpaired selection/floating history for its certified profiles. This explicit producer remains available with its existing admission and limits. Local vector-owned settlement and tool-command capture remain separate.
