# Vector color primitive selection contract

```cpp
struct VectorColorPrimitiveSelection {
    VectorIndicationUpdate indications;
    RegionSelection selection;
};

bool can_select_vector_color_primitives(
    const DocumentData&, SelectionColorCommand) noexcept;
VectorColorPrimitiveSelection prepare_vector_color_primitive_selection(
    const DocumentData&, bool indication_active, const RegionSelection&,
    SelectionColorCommand, Pixel reference, bool additive_space = false,
    std::stop_token stop = {});
```

The explicit worker in `retas/selection_color.hpp` implements the primitive branch of vector Color, NotColor, ColorAdd and ColorSpace. It prepares actual LC-member and Face flags, plane and owner summaries, global indication state and selection state as one owning result. The input remains unchanged. The caller owns Document publication, source-currency validation and history.

The bitmap branch has a separate [contract](vector-color-bitmap-selection-contract.md). The caller chooses a branch from application `VecselectType` bit zero. This worker operates directly on object colors and reads none of the geometry-category or LC-mode preference bits retained in `RegionSelection::vector_flags`.

## Admission and ownership

Admission requires a visible current owner and plane, excludes auxiliary owners with family bit `0x40000000`, and excludes plane mode four for ColorSpace. Busy flags, selected flags and runtime operability do not gate this color producer. A failed query returns unchanged data, selection and global state with `redraw == false`.

Supported owners are ordinary Line `0x22100000` / `0x24400000`, Temp `0x20000200`, Paint `0x21200000` and Select `0x20800000`. The four Pure/Vert-Line aliases and the two Paint Face aliases use their existing typed archive grammar. Unsupported decoded owner/plane profiles reject before returning a result.

The worker validates archive framing, identities and structural references. It reads current-plane LC references or the first Face list. Other material lists in a Face plane remain uninterpreted for Color and NotColor. Width, cached bounds, selected geometry, Region rendering, child DPI and page dimensions do not affect a color match. A Face with no Region can be marked; an LC with no members can still produce a plane hit.

## Selection state and indication transitions

| Command | Selection and old indications |
| --- | --- |
| Color / NotColor | Replace: clear bounds, origin, bitmap and indication cache; retain physical carrier size, DPI and vector flags. Clear old indications through the native global/owner/member gates. |
| ColorAdd | Add: retain the complete selection and old primitive flags. |
| ColorSpace | Replace by default; `additive_space` chooses Add. |

Replace uses the [global indication clear worker](vector-indication-contract.md). A false old global flag leaves orphan primitive marks intact. Add preserves old marks even when the current round misses them.

For each matching LC, the worker ORs `0x10000` into every member MC. It preserves other model bits and ignores member selectors, existing model flags and SC counts. A matching Face receives only its own `0x10000` bit; boundary MCs and their Line-plane summaries retain their current values.

After the scan, the current plane summary becomes the current round's hit Boolean. The owner summary becomes one if any child summary is nonzero, including hidden children. Other owners retain their state except for Replace's gated clear. Admitted work always returns `indications.active == true` and `redraw == true`, including zero hits and an already active input. The original worker's return value is separate from this hit summary.

## Color and material predicates

LC Color compares the complete Color64 value, including WORD alpha zero; NotColor compares inequality. Face Color requires flag bit zero and equal Color64. Face NotColor includes a Face without that bit, or with a different color. Unknown odd material tags retain the loader's zero union and can match an all-zero reference.

ColorSpace ignores the reference color. LC and solid Face predicates use WORD RGB and require nonzero WORD alpha. Gradient Faces test their raw stop Color64 values, independently of stop positions, axis and transform. Texture Faces scan backed logical image pixels through Get32 conversion, so alpha is tested after truncation to a byte. Physical padding outside the logical image does not contribute. Null gradient or texture material produces no hit. Solid, gradient and texture checks follow the recovered material priority and loader interpretation.

The shared YIQ predicate, gradient framing and texture conversion are also used by the bitmap branch. Primitive selection finishes after marking and summary updates; it performs no geometry redraw or trailing indication refresh.

## Resources and integration boundary

The owning candidate, archive work, optional global clear and material scans share cumulative storage and work counters. The current layer’s archive and child counts must fit their fields. Carrier masks are shared immutable state and require no page scratch. Invalid input, resource failure and observed cancellation throw before a prepared result is returned.

This worker exposes a core operation. Native command history, floating settlement and the application branch dispatcher have separate publication ordering; callers must validate their source and publish data, selection and global state together. `Doc+284` and application preferences remain outside native selection snapshots, as specified by the [Selection Carrier Contract](selection-carrier-contract.md).

## Static evidence and validation

The recovered PaintMan 6.6.0 worker is `676DB0`. Static anchors are:

- PaintMan Win32: Replace pre-clear and branch selection from `VecselectType & 1`.
- PaintMan Win32: LC color comparison and direct member-mark path.
- PaintMan Win32: `59B8F0`, OR/clear the indication bit for every LC member.
- PaintMan Win32: Face color and material predicates.
- PaintMan Win32: current-plane overwrite, owner aggregation, unconditional global activation and notification.

`paintman_selection_vector_primitive_contracts` checks literal flags and summaries, all Line aliases, Paint/Select Face aliases, alpha-zero colors, empty members, unusable render metadata, retained orphan marks, exact state-four Add preservation, gradients, texture byte alpha, source immutability, allocation failure and cancellation. The shared bitmap-color and global-indication suites cover their reused predicates and clear behavior.

```sh
cmake --build build/macos-arm64 --target paintman_selection_vector_primitive_contracts paintman_selection_vector_color_contracts paintman_vector_indication_contracts -j 6
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_vector_primitive|selection_vector_color|vector_indication)_contracts$'
```

Evidence consists of static original-code analysis and local core execution. Original-runtime, Windows, mouse control and physical pen validation are separate evidence classes.

The unified [Document color command](selection-color-command-contract.md) now owns native query/branch dispatch, private publication and unpaired selection/floating history for its certified profiles. This explicit producer remains available with its existing admission and limits. Local vector-owned settlement and tool-command capture remain separate.
