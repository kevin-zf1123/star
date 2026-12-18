# Selection color command contract

```cpp
bool Document::can_select_color(SelectionColorCommand) const noexcept;
bool Document::select_color(SelectionColorCommand, Pixel reference,
    const std::string& label, bool additive_space = false,
    bool minimum_width = false, std::stop_token stop = {});
```

The unified headless command dispatches Color, ColorAdd, NotColor and ColorSpace to the existing [raster](raster-color-selection-contract.md), [vector bitmap](vector-color-bitmap-selection-contract.md) and [primitive marking](vector-color-primitive-selection-contract.md) producers. It publishes their coupled selection, artwork indication fields and global state with one selection/floating Undo step. Application UI routing and floating settlement use the [workflow contract](selection-clipboard-workflow-contract.md); original runtime comparison remains separate.

The entry query requires a visible current owner and current plane, excludes owner family bit `0x40000000`, and excludes plane mode4 for ColorSpace. It does not require a selected, unlocked or runtime-operable target, or inspect the plane's high nibble. Missing current indices and invalid command values return false without history. Matching raster/vector branches retain their existing decoded source certificates; malformed or unsupported producer input throws before publication.

Execution snapshots the old selection first, settles any admitted floating payload, and then resolves the resulting current owner/plane. The execute gate repeats only visibility; it does not repeat the auxiliary-owner or ColorSpace-mode4 entry checks. Private producer entry points implement this distinction while the existing public branch-specific functions retain their original query behavior. A visible unhandled plane high nibble, an invisible target after settlement or raster ColorSpace below32 is admitted history-only. The Boolean result means the command was admitted and recorded, including these cases and primitive zero-hit results. The original primitive worker's beep/return value is not exposed as a publication failure.

Reference Color64, the ColorSpace additive modifier and bitmap minimum-width preference are explicit captured arguments. ColorSpace ignores reference. Vector branch selection uses the current application `VecselectType` bit0, falling back to the runtime selection flags when no application value is bound. Other preference bits do not alter direct color comparisons. Minimum width is consumed only by bitmap geometry; its existing raw Float32 floor is `9.600000381469727` (`0x4119999A`).

## First-execution effects

| Branch/result | Effect |
| --- | --- |
| Raster no effective extent, Replace | Clear selection and gated old indications/global only. |
| Raster no effective extent, Add | Preserve selection, marks and global. |
| Copy/apply request outside page-in-carrier | Replace clears; Add preserves. |
| Nonempty Add with old FullPlane | Preserve, even when a scratch mask exists. |
| Nonempty Replace or Add with old Cleared | Apply bitmap then refresh native indications. |
| Nonempty Add with old Rectangle/Mask/VectorIndicated | Union and refresh; state4 normalizes through the existing worker. Equal pixels still refresh. |
| Vector bitmap Replace | Clear before scanning, then use the bitmap effect above. |
| Vector bitmap Add with no hit/extent | Preserve. |
| Vector primitive | Publish direct marks, current plane/owner summaries, selection and global; no trailing geometry refresh. |
| History-only execution | Preserve the command's live selection/indications after settlement. |

These are explicit worker outcomes, not inferred from selection equality. Clear uses the native gated clear worker: an old false global state can leave orphan marks intact. Preserve performs no marker or geometry pass.

Primitive Color/NotColor clears the selection, while Add and additive ColorSpace retain it. A matching alpha0 LC with model flags `0x20/0x400`, member selectors0/7, empty SC lists and unusable width/bounds still marks `0x10020/0x10400`; no raster geometry is required. A matching Face without a Region can likewise be marked. A primitive Add miss can retain old MC marks while replacing current plane/owner summaries with0 and leaving global active. These three state planes remain independent.

## History and floating ownership

The group order is old Select, optional materialization/Size/topology content, then Floating(mode1). First execution's primitive marks do not become a color-content history snapshot. Unpaired Select replay restores selection and recomputes indication fields using current application preferences. For a pre-existing target that remains in the graph, a cleared selection allows initial primitive Color to mark objects and activate global; Undo and Redo then clear those marks/global. Select replay does not run the color predicate again. AddLayer retains its detached object independently: a newly created foreign vector layer can reappear with its stored primitive marks and global false after Redo, consistent with the existing object-identity history contract.

Foreign floating settlement retains the existing AddLayer/topology route and resolves the newly current target afterward. For example, ColorSpace can enter through a mode1 target and operate on a foreign mode4 raster that becomes current during settlement; a subsequent entry query against that new mode4 target rejects.

Local and targeted settlement bind unique runtime owner/plane identities. Raster history scopes physical targets and affected geometry; vector-owned content uses typed Draw/Paint history or its explicit scoped extension route. Native resident imports use the same source resolver during selection commands. Raster conversion, mixed-DPI and backing admission retain their materializer certificates.

Raster settlement scopes physical transfer regions and affected owner/child geometry. Other owners, sibling planes outside that scope, root metadata and unrelated marks remain live. The generic finalizer uses the same publication boundary without a blanket group-tail refresh. This is a bounded storage policy, not a claim of native allocation-byte equivalence. Persistent formats are unchanged; C++ consumers must rebuild.

## Publication, limits and evidence

The command prepares source witnesses, floating state, history, producer output and runtime fields privately. Its shared preparation guard checks document/selection/floating generations, source layout and bytes, mutable mask generation, application flags/global, attached temporary layers, grid/guide/path and history state after preparation. No-throw publication follows the final stop check. Invalid input, resource failure, stop or reentrant replacement retains the live document, newer delivered state and its existing Redo branch.

The source snapshot and shared clear and refresh steps check their storage and work totals. Each raster/vector producer retains its own established storage/work limits; their costs are not combined into one new global command ledger. Scope binding and replay charge their identity visits and offscreen storage. Duplicate or lost owner/plane identities reject before publication/replay. Document and borrowed storage require serialized access.

Focused validation commands:


```sh
cmake --build build/macos-arm64 --target paintman_selection_color_command_contracts paintman_selection_color_contracts paintman_selection_vector_color_contracts paintman_selection_vector_primitive_contracts paintman_vector_indication_contracts paintman_selection_indication_history_contracts paintman_layer_selection_bridge_contracts paintman_selection_layer_bridge_contracts paintman_document_history_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_native_storage_contracts paintman_native_cel_interop_contracts paintman_selection_contracts paintman_selection_carrier_contracts paintman_clipboard_contracts paintman_paste_content_contracts paintman_process -j6
ctest --test-dir build/macos-arm64 -R '^paintman_(selection_color_command|selection_color|selection_vector_color|selection_vector_primitive|vector_indication|selection_indication_history|layer_selection_bridge|selection_layer_bridge|document_history|floating|floating_transform|native_storage|native_cel_interop|selection|selection_carrier|clipboard|paste_content)_contracts$' --output-on-failure
ctest --test-dir build/macos-arm64 --rerun-failed --output-on-failure
```

Static authority is PaintMan6.6.0:

- public/local mapping and wrapper roles.
- PaintMan Win32 (`674D60` entry query);1043661 (`6752B0` Select/floating group);1047603/1047696 (`677970/677A50` post-settlement target and visibility);1047737 (below32 Space).
- PaintMan Win32 (`676DB0` clear/branch);1047392–1047469 (primitive summaries/global/direct notification);1045553/1046267 (raster extents);884239–884272 (apply admission/FullPlane Add);883125/883444 (bitmap refresh).
- PaintMan Win32,120395,120429,882849 (unpaired Select capture/replay);127427/127461 (Multi Undo/Redo order).
- PaintMan Win32,895292,895350 (Floating mode1 metadata);895584–895638,895759 (typed materialization before Float);953132–953159,953237 (target RasterPlane history);123543/124075 (bound offscreen history).

The macOS arm64 command suite passes79 checks and the shared layer-to-selection suite passes1090. Direct cases cover all four commands, primitive Line/Face publication without usable geometry, preference branch and bitmap minimum width, Preserve/ClearOnly/Refresh differences, unknown-nibble/below32 history-only work, post-settlement mode4 admission, foreign target re-resolution, existing-object and foreign AddLayer replay, local raster marks isolation, targeted sibling preservation, mixed-DPI Size replay, duplicate mapped/unmapped/replay identities,128-plane cancellation, allocation failure and final-slot stop/selection/preference delivery. The17-target focused invocation initially passes16 with one positive vector-color fixture failing its prior floating-capture admission (210.38s total). That fixture now explicitly enables runtime operability and binds carrier DPI144, as required by capture/history; the original assertions remain. The corrected vector-color suite passes522 checks, and failed-only CTest rerun passes1/1 (0.09s). These results cover all17 selected targets after that correction; they are not one full17-target green rerun. The existing unrelated Paint fixture failure in the [layer bridge validation](layer-selection-bridge-contract.md#static-source-and-validation) is outside this focused set. No original runtime, Windows, UI widget, real pen, mouse-control or printer execution is performed.
