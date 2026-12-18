# Selection carrier and history contract

```cpp
struct RegionSelection {
    // State, bounds, owner origin, immutable bitmap and vector indication fields.
    std::array<int, 2> carrier_size{};
    double carrier_dpi{};
};

double selection_carrier_dpi(const RegionSelection&, double document_dpi);
void Document::set_region_selection(RegionSelection);
void Document::select_region(RegionSelection, const std::string& label);
```

The structure excerpt shows the two physical carrier bindings; other members are omitted. `carrier_size` and `carrier_dpi` belong to the selection offscreen independently of page geometry, artwork owner DPI and selected bounds. Zero DPI represents a deferred initial binding. `selection_carrier_dpi` resolves it from the supplied document DPI and rejects a nonfinite or nonpositive result. A positive explicit DPI takes precedence over that argument.

`set_region_selection` transports the complete supplied state and increments selection generation. An available application preference supplies its vector flags. `select_region` records a selection edit, settles existing floating content through the grouped history path, and retains the live carrier DPI when its input leaves that field zero. An input without a bitmap or explicit carrier dimensions also reuses the live dimensions, including a carrier expanded by movement.

## Immutable snapshots and replay

Selection-only history and the selection portion of floating history use these rules:

| Saved state | Snapshot | Replay |
| --- | --- | --- |
| Cleared | State zero | Clear bounds, origin, bitmap and indication cache; retain the live carrier dimensions and DPI. |
| FullPlane, Rectangle, Mask | Bitmap binding, bounds, owner origin, resolved physical dimensions and actual DPI | Restore saved coverage and origin. Retain live DPI when physical dimensions match; use saved DPI when rebuilding a differently sized carrier. |
| VectorIndicated | Same bitmap snapshot as other active states | Restore as Mask and discard the vector indication cache and cache origin. |

Immutable mask ownership retains logical bits, present-zero blocks and untouched storage outside selected bounds. Lazy FullPlane and Rectangle representations keep their existing coverage semantics. Native selection history omits vector indication caches and application preferences. Replay uses the current application vector flags, or the live selection flags when no application value is attached.

For example, an 8 by 8 snapshot captured at 72 DPI and replayed into an 8 by 8 live carrier at 96 DPI produces 96 DPI. Replaying that same snapshot into a 10 by 9 carrier rebuilds an 8 by 8 carrier at 72 DPI. Replaying Cleared keeps the 10 by 9 carrier at its current DPI.

Snapshot preparation resolves an active deferred DPI at capture time. A later change to document DPI therefore cannot change the saved DPI used for a carrier rebuild. Validation and history allocation finish before selection publication, preserving live state and the opposite history stack on failure.

Paired raster-and-selection edits have an explicit atomic replay policy: both prepared selections retain their exact state, cache and DPI. This policy belongs to `commit_raster_selection`, whose nonempty artwork snapshot distinguishes it from selection-only native history.

## Producers and prepared consumers

Mask combination, movement, inversion, morphology, color selection and paste selection preserve carrier DPI. Geometry operations that recreate the selection carrier assign the resulting document DPI. Floating transforms preserve the original DPI when they rebuild selection bits.

Prepared vector selection packets, modal document guards, Stamp, floating transforms and Vector Brush compare the captured DPI when checking source currency. Vector Brush captures it before allocating owning document or mask witnesses. A DPI-only mutation during preparation rejects the stale result and retains the newer live selection.

The [selection-to-layer command](selection-layer-bridge-contract.md) separately exports canonical bitmap carrier bits and physical block presence, preserving carrier DPI/raw origin and ignoring the controller bounds for materialized masks. It appends one selection layer with AddLayer history, preserves live selection/floating content and newer selections during replay, and performs its final stop/currency check after all structural preparation. Ordinary New Layer keeps its existing insertion policy; the inverse [layer-to-selection core](layer-selection-bridge-contract.md) has its own live-carrier Copy1 and selection-history contract. UI wiring remains separate.

## Boundaries and evidence

These APIs own selection state and history metadata. Standalone selection publication, unpaired selection-only replay and the selection portion of floating offset replay also recompute global indication marks through the [Vector Indication Contract](vector-indication-contract.md), using current preferences and the resulting live carrier DPI. Live floating capture consumes existing marks, binds source history and refreshes the remainder once, including an empty result. Document Paint source replay refreshes after its typed content and baseline mirror; settlement and other content-history adapters own their separate ordering. Raw selection assignment remains available without a mark refresh. General mixed-DPI artwork sampling follows each consumer's existing admission rules.

The field changes the C++ structure layout, so consumers must rebuild. CEL, DGA and PFF storage formats remain independent of this document-owned runtime state. Physical carrier dimensions must be positive, fit the raw coordinate representation and have a representable pixel count.

The following PaintMan routines handle snapshots and copying.

- PaintMan Win32: `44A420`, active snapshot creation with offscreen DPI and state-zero early return.
- PaintMan Win32: `6159B0`, clear-first restore, dimension comparison, saved-DPI reconstruction and state-four normalization.
- rcwCmn Win32: `RCVOffscreen::CopyAll`, complete backing transfer while retaining the destination DPI.

`paintman_selection_carrier_contracts` checks literal DPI outcomes, saved bitmap/origin and live preferences, all three floating history modes, exact paired history, transform propagation and stale rejection. The document geometry and history suites cover rebuilding and failure atomicity; Vector Brush exercises DPI mutation during an actual mask allocation.

```sh
cmake --build build/macos-arm64 --target paintman_selection_carrier_contracts paintman_document_geometry_contracts paintman_document_history_contracts paintman_selection_invert_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_vector_brush_stroke_contracts -j 6
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_carrier|document_geometry|document_history|selection_invert|floating|floating_transform|vector_brush_stroke)_contracts$'
```

Evidence consists of static original-code analysis and local core execution. Original-runtime, Windows, mouse control and physical pen validation are separate evidence classes.

The [unified color command](selection-color-command-contract.md) records old Select before optional raster materialization/topology and Floating(mode1). Its primitive branch publishes direct marks without a selection-based refresh tail; later unpaired Select replay uses current preferences. Its raster settlement scope preserves unrelated live indication fields, while foreign AddLayer retains the actual detached object. Local vector-owned materialization has separate admission.
