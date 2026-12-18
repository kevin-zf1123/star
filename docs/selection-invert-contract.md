# Selection invert contract

```cpp
RegionSelection invert_selection(const RegionSelection& current,
    int page_width, int page_height);
bool Document::invert_region_selection(const std::string& label);
```

`Document::invert_region_selection` implements the core `EDIT_SELECTINVERT` command. An active selection admits the command independently of the current artwork layer or plane. A cleared selection returns `false` and preserves history. An admitted command returns `true` and records one selection edit, including when the resulting physical bits are unchanged.

## Carrier operation

The helper reads immutable selection storage in carrier coordinates. Given origin `(ox, oy)` and page dimensions `(W, H)`, the page rectangle in those coordinates is `P = {-ox, -oy, W, H}`. The stored selection bounds are `B`.

| Input state | Result |
| --- | --- |
| Cleared | Direct worker fallback: FullPlane with page bounds, zero origin and page bits materialized within the retained carrier. Public Document admission excludes this input. |
| FullPlane | Cleared, with zero bounds and origin, empty backing and indication cache, and retained carrier size and vector flags. |
| Rectangle | Uses existing physical backing, or materializes `B` within the carrier for a lazy rectangle. |
| Mask / VectorIndicated | Uses existing physical backing; missing backing rejects. |

For Rectangle, Mask and VectorIndicated, the helper copies the complete physical mask, flips every bit in `P` intersected with the carrier, and optimizes the visited physical blocks. Optimization examines the complete logical area of each touched block and releases an all-zero block.

It then clears four possible strips of the old bounds, in left, top, right, bottom order:

| Condition | Strip edges `(left, top, right, bottom)` |
| --- | --- |
| `B.left < P.left` | `(B.left, B.top, P.left, B.bottom)` |
| `B.top < P.top` | `(B.left, B.top, B.right, P.top)` |
| `B.right > P.right` | `(P.right, B.top, B.right, B.bottom)` |
| `B.bottom > P.bottom` | `(B.left, P.bottom, B.right, B.bottom)` |

Strip clearing skips absent blocks. A complete nominal 256 by 256 tile is released; a partially covered tile retains its allocation even when all remaining bits are zero. The comparison uses the original strip edges: covering only a smaller logical carrier edge follows the partial rule, while a strip extending over its complete nominal tile releases that tile. There is no optimization after strip clearing.

When all four edges of `B` are strictly inside `P`, the result retains `P` as its logical bounds, including when `P` extends beyond physical storage. Otherwise, bounds come from the selected-bit extent of the complete carrier. This scan includes stray bits outside both `B` and `P`. An empty extent produces Cleared. A nonempty result has Mask state and retains origin, carrier size and vector flags. VectorIndicated additionally clears its indication cache and cache origin.

## Publication and history

The Document adapter uses `edit_region_selection` to calculate the candidate against settled artwork. Existing floating content and the new selection publish as one history entry. Undo restores the pending floating content and previous immutable selection snapshot; Redo repeats the settlement and inversion. Shared selection and floating history replay a saved VectorIndicated state as Mask and drop its indication cache. Carrier dimensions and DPI follow the [Selection Carrier Contract](selection-carrier-contract.md).

A selection-only edit preserves ordinary artwork and dirty state. Standalone shared publication and unpaired selection replay can update persisted vector indication fields under the [Vector Indication Contract](vector-indication-contract.md). Candidate validation or allocation failure preserves live artwork, selection, floating content and existing Redo. The helper rejects invalid states, negative bounds dimensions, signed-coordinate overflow, mismatched mask dimensions and absent Mask/VectorIndicated backing before publication. The mask must fit raw coordinates and its backing type.

## Static source and validation

The recovered source is PaintMan 6.6.0. The public command maps to local command 7; its query tests nonzero selection state. The worker is `sub_675440`, with bit inversion in `sub_5E6ED0` and state transitions in `sub_6156B0`, `sub_615740` and `sub_615790`.

Static anchors:

- PaintMan Win32: complete invert worker.
- PaintMan Win32: inversion, block enumeration and optimization.
- PaintMan Win32: clear, state update and FullPlane transitions.
- rcwCmn Win32: `RCVOffscreen::ClrRect` and nominal-tile ownership.

`paintman_selection_invert_contracts` checks literal physical bits, translated page coverage, strict-edge behavior, stray bits, block presence, indication caches, active-target independence, content dirty state, exact CEL preservation, grouped floating history and failure atomicity. Existing selection and floating contract suites cover the shared publication machinery.

```sh
cmake --build build/macos-arm64 --target paintman_selection_invert_contracts paintman_selection_contracts paintman_floating_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_invert|selection|floating)_contracts$'
```

The implementation exposes core C++ entry points. The production menu routes through this command; see the [workflow contract](selection-clipboard-workflow-contract.md). Validation uses local core execution and static original-code analysis; original-runtime pixel comparison, Windows, mouse control and physical pen validation are separate evidence classes.
