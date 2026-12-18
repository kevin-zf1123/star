# Vector Line Color Contract

This document defines the native vector branch of LCOL: `apply_line_color_tool`, `execute_line_color_tool`, and `paintman_process line-color`. The raster LCOL APIs (`change_line_color`, `change_line_color_document`) keep their own pixel-delta contract and are not covered here.

## 1. Scope and ownership

The vector branch reproduces native `5830F0` for the current vector plane. It changes the color of persistent Lines (LC) and Faces, and with WholeVector 0 it also cuts Line runs and Face patches out of the existing topology. The owner's `specific` archive and the plane lists are the only persistent outputs; the worker installs no raster.

```text
current owner + current vector plane + Color64 + owner-pixel scope
        |
        +-- WholeVector 1 --> select whole LCs / whole Faces --> recolor in place
        |
        +-- WholeVector 0, Line plane --> cut selected original-span runs --> recolor runs
        |
        +-- WholeVector 0, Face plane --> trace scope into scratch Paint
                                          --> copy, intersect, integrate Regions
                                          --> recolor current-plane Faces
                                          --> materialize residual Regions
        |
        v
one private Document candidate -> one Undo/Redo item when saved damage is nonempty
```

| Target | Owners | Plane families |
|---|---|---|
| Line | Line `0x22100000`, Vert-Line `0x24400000`, Temp `0x20000200`, Paint `0x21200000`, Select `0x20800000` | `0x21110001`, `0x21120001`, `0x21210001` |
| Face | Paint, Select | `0x22100001`, `0x22100002` |

Vert-Line plane `0x21220001` is rejected: the native dynamic cast routes it to an incompatible Paint path, and the adapter does not invent a route. Other tools that accept `0x21220001` are unaffected.

## 2. Public types and entry points

```cpp
struct LineColorSettings : FilterToolRangeSettings {
    std::int32_t whole_vector{};
};
struct LineColorToolResult {
    bool handled{true}, performed{}, storage_changed{}, cancelled{}, history_recorded{};
    std::uint64_t changed_pixels{}, changed_records{};
    Rect dirty{};
    std::string error;
};

LineColorToolResult apply_line_color_tool(DocumentData&, Pixel, const LineColorSettings&,
    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr, std::stop_token = {});
LineColorToolResult execute_line_color_tool(Document&, Pixel, const LineColorSettings&,
    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr, std::stop_token = {});
```

`bounds` and `mask` are owner pixels; the default scope is the full owner frame. The mask is borrowed and immutable. `performed` reports native acceptance; `storage_changed` and `changed_records` report actual archive changes; `changed_pixels` stays zero. `execute_line_color_tool` stages one private candidate, preserves the Document selection, requires settled floating, transform, Frame Move, and Vanishing Point Move sessions, and records one Undo/Redo item when the native history gate opens (section 6).

## 3. Admission

| Area | Requirement |
|---|---|
| Geometry | Same-DPI native 16x planes: width, height, and depth 0, resolution `binary64(ownerDPI * 16)`; owner depth 32 or 64; finite bounded raw geometry |
| Owner | Visible, non-opaque and nonbusy (`common.flags[0] == 0`) |
| Current plane | Visible, non-opaque, without raster storage, and opacity mode other than 4; its `common.flags[0]` is not an admission gate. Sessions must be settled |
| WholeVector 0 Lines | A topology owner: a Vert-Line plane with embedded Vertex topology, or a Paint/Select Border. A pure Line in a base Line owner without a Border rejects |
| WholeVector 0 Faces | Same-DPI 16x Border on the Paint/Select owner |

The saved Windows PaintMan 6.6.0 LCOL query `582FE0` reads owner busy at `583007–58300C`. Its active-plane checks at `58302E–58303C` read visibility and opacity mode, without reading the active busy lane. The shared begin path calls that query through vtable slot `+0x18`; release reaches `5830F0` through `+0x64`. WholeVector 1 recolors Lines and Faces without adding an active busy check. Thus an active plane with busy value 1 or 2 remains eligible when the owner and other gates pass.

The operation checks graph records and references, layer and plane counts, scratch buffers and work. Input and encoded output must fit their archive sections. Preparation failure leaves the live document unchanged.

**Persistent output consumer.** Both public entry points run an allocation-free target metadata preflight before source capture or geometry copies. The owner must have opacity 100 and mode 1. On Paint/Select, every child, including hidden or empty siblings, must have a supported Line or Paint family, no opaque or raster storage, zero dimensions and depth, resolution `binary64(ownerDPI * 16)`, zero x/y and supported zero Length positions, opacity 100 and mode 1. The active-plane busy rule above is unchanged. These are the modern LCOL output profile; some other Document consumers support additional metadata profiles.

After encoding a changed candidate, the worker calls the shared `vector_tool_output_detail::admit_output` on its private owner and matching decoded Paint graph, continuing the same storage/work ledger. Ordinary owners use stored Line costs; Paint/Select use the actual mixed Line/Face consumer when LC lists are nonempty and the Face-only consumer otherwise. Hidden siblings, fixed-point domains, Face closure and active material recipes participate. Texture recipes retain their owning storage throughout preparation. Projection may move leaves out of the private decoded graph after encoding, so that graph is never encoded again. The persistent layer bytes publish only after admission succeeds.

Scope misses, equal-color, dirty-only and storage-only results also pass this gate: the CLI can save a no-op result, so no-change is not an output-admission bypass. Rejection clears acceptance/change/history fields and preserves the original CEL, runtime allocator H, selection, generations, Undo and Redo. The guarantee applies to the edited target owner at its 32/64-bit persistent normal RGBA/AA2 output depth. Unrelated layers, Text/Adjust backends, formal Line display caches and viewport rendering retain their own admission; the tool does not run or require a full-document render.

## 4. WholeVector 1: whole objects

**Lines.** Every LC that intersects the scope through its original spans and saved LC/MC gates receives the full 16-bit RGB of the color and alpha `FFFF`. No equality gate applies. Topology, profile and cache bits, record suffixes, and the plane's Common color are unchanged.

**Faces.** The worker queries Regions with the raw rectangle predicate of the [Vector Topology Kernels Contract](vector-topology-contract.md#310-region-probe-and-stencil): original spans, saved Loop and Model gates, root order and duplicates, holes, and empty-outer complement semantics. A mask scope uses the one-bit Region stencil on the immutable carrier through the Border topology. Then:

- A solid Face (color tag 1) keeps its original alpha WORD (zero, partial, or full) and takes the new RGB.
- A gradation or texture Face becomes solid. The worker removes the first matching backlink, clears the forward pointer, and releases a material whose reverse list becomes empty, together with its plane-owner list node and, for a gradation, its exclusive stops. The GradNode pool keeps the native release $H$.

Material replacement shares its helpers with Consecutive Fill and does not decompress texture images while detaching references. The separate output consumer may prepare retained texture images and recipes before allowing publication.

## 5. WholeVector 0: partial cuts

### 5.1 Lines

The Line cutter (native `5EE550` -> `5D8A00`/`5D7E90`) splits each selected LC into the runs inside and outside the scope:

1. **Events.** Each original SC is sampled in physical order under its Model's saved center and hull gates, with a four-chord length estimate, accumulated Float32 $t$ and $h$, a transition jump of 4, and no final endpoint sample. Rectangle hints use native DWORD subtraction and absolute value, including the signed `INT_MIN` case choosing a boundary. Mask hints use the native ten-step directional walk in the original immutable carrier extent.
2. **Topology.** Child Model, SC, and profile nodes allocate before old records are released; untouched SCs keep their identities and suffixes. An internal snap moves the original SC whole. A quadratic split uses floored De Casteljau temporary children, native closest-chord parameters, and truncation of the actual-versus-temporary delta; a linear control uses the signed arithmetic-shift midpoint.
3. **Profiles.** Width profiles split with the `5A7FD0` epsilon and keep ordered duplicates. Loaded endpoint words follow `5A6C70` (effective head 0, tail 1) and raw source endpoint words stay until an edited chain is copied.
4. **Ownership.** The first matching LC and Loop occurrence is replaced with selector truth. Residual child selectors normalize to 0/1; the selected append keeps the full original selector. On side 0 a regular Loop uses suffix 0/prefix 0; on side 1 the Region outer uses prefix 1/suffix 1. A residual LC inserts before the source LC; the selected LC appends at the tail; the source traversal is bounded to its original inputs. Loop, Region, and Face caches are not recomputed globally.
5. **Endpoints and caches.** Explicit `5B49E0` cut hints and the retained-only `5B4E30` wrapper rebuild the cut ends; there is no general endpoint fan rebuild. Full child Model caches precede the new cut CP writes; the residual LC unions the saved Model caches; the selected LC refreshes in full. Live aliases, inactive CP fields, and unrelated same-plane CPs are preserved.

The selected runs then receive the color with alpha `FFFF`; residual runs keep their old Color64.

### 5.2 Faces (Partial Face)

The Face branch follows native `5830F0` -> `5C9860` -> `5F0240`. The recovered `5F0240` ABI takes the transaction as `this` and six stack arguments: target Paint plane, scratch Paint plane, `Color64*`, scratch rectangle, whole flag, and caller dirty; it returns with `RET 18`.

1. **Scratch.** A private scratch WorkPaint owner holds Paint plane 0 and Line plane 1 with a separate Border; the Paint factory creates its empty exterior before any source Region.
2. **Source.** A rectangle scope uses the direct four-Model constructor (`5C95E0`/`5CE0C0`). A mask scope traces the immutable carrier with the `FaceColor` 32/200 sampler, then the Mask Region conversion groups contours: separate, nested, and touching contours keep their sampled geometry. The source bounds are the saved hole union of the first empty-outer Region (`643E60`/`5A1B70`).
3. **Transfer.** The worker checks the source Face head, queries the target before allocating, copies the whole source with an empty Plane map, runs boundary intersections and Region integration only when affected Regions exist, and merges the first exterior pair once.
4. **Color.** In each selected Region, only the first Face that belongs to the current plane is recolored. A solid Face whose alpha is below `FFFF` keeps that alpha; an opaque solid Face takes the complete incoming Color64. Gradation and texture Faces detach their material and keep their flags; non-target sibling Faces keep their full flags, color, and material. Hidden sibling planes inherit Faces in original physical order.
5. **Dissolution.** The direct saved damage is captured before a separately constructed pending materializer dissolves equivalent residual Regions, so an equal-color patch can dissolve while its accepted damage still records history.

The temporary Line tombstone record stays alive beside the immutable carrier until after the copy; the modern scratch is never presented as an encodable native scratch CEL. When the selected Regions have no Face in the current plane, the topology and allocator changes publish without a color write or history item.

## 6. Damage and history

The WholeVector 1 dirty rectangle is the union of the touched objects' raw saved bounds, each signed edge divided toward zero by 16 and padded by 2 pixels; no LineWidth `+1` rule applies.

History follows the native gate `5830F0` -> `604460` -> `604300`/`6043B0`: a nonempty saved damage rectangle records the item, independently of color acceptance. Equal-color edits and cut operations with no selected hit can therefore change topology and record history, while a change in color with empty saved damage does not. One private Document candidate preserves the selection, complete native archive, and runtime $H$; Undo and Redo restore exact bytes. Errors and cancellation publish nothing. Storage-only edits use `publish_prepared_without_history` and preserve both existing history directions.

`execute_line_color_tool` constructs an allocation-free bounded native-color witness before its first owning copy: known Line color, width, saved bounds and member order, Face values, physical child lists and persisted/runtime H cannot be absorbed into the initial capture by a permanent scalar change. Opaque suffix and general wire-byte ABA changes before the first copy are outside this narrow early witness; the complete owned witness protects subsequent preparation and publication.

The Document entry captures all five generations, the current target and selection metadata, the held selection-mask identity and mutation generation, and the explicit input-mask generation before owning capture. A complete immutable artwork witness includes unrelated layers, preview, runtime H, retained and nested originals, and raster backing. Raster backing is counted and cloned by distinct physical identity, retaining aliases and absent tiles; a logical 512 MiB raster is not treated as 512 MiB of allocated backing. Capture and geometry continue on one storage/work ledger. The candidate retains unedited live backing identities and does not copy existing Undo/Redo revisions. Before publication the complete witness is compared again. Positive saved damage uses the stop-aware four-argument `Document::transact`; source changes during rollback preparation preserve the newer live value and the real old Redo. Source or selection changes return `handled` false with an error, using the existing result layout.

### 6.1 Synchronous ownership and limited stale detection

Both public LCOL entries require external serialization of the source `Document` or `DocumentData` for the complete synchronous call, including capture, preparation and publication. The source and every aliased mutable byte/raster backing, selection and mask must stay alive and stable; borrowed settings and bounds must also remain unchanged. A caller that uses a worker transfers exclusive access until return. A `shared_ptr` or a generation counter provides no cross-thread synchronization.

There is no application callback parameter in either entry. Allocation hooks, `new_handler` and stop callbacks must not reenter or mutate the same source, resize or replace its containers, or write its raw bytes. A separate thread may request cancellation through `stop_source`, provided callbacks from that request do not access the source. The API adds no document lock; its public mutable `DocumentData` and non-atomic generations cannot enforce exclusion against direct writes. Violating these ownership preconditions does not guarantee a `stale` or error result, rollback, or preserved history.

The Document entry, `execute_line_color_tool`, retains the specific pre-copy scalar/color/order/H checks of `InitialTarget` and `InitialColorWitness`. Its subsequent immutable snapshot and currency comparisons protect the named capture/preparation/publication checkpoints. Direct `apply_line_color_tool` relies on exclusive source ownership and private target staging; it does not install the Document entry's complete artwork-currency witness. Existing same-thread allocation-hook tests demonstrate those bounded defenses with stable container membership. They do not establish a universal first-copy snapshot, structural reentry safety, arbitrary pre-copy geometry or opaque-byte detection, restored-value ABA detection for native wire, or concurrent access safety. Mask identity and mutation epochs have the separate same-thread bit/block/replacement scope described by the Vector Tool Output Contract.

The native `5830F0` route is recovered as a synchronous raw-pointer edit and history call; static evidence does not imply a general thread-safe API. This clarification changes no native cutter, output admission, history behavior, public layout or persistent format.

## 7. Command line

```sh
build/macos-arm64/paintman_process input.cel recolored.cel line-color --color64 ffff00000000ffff
build/macos-arm64/paintman_process input.cel patch.cel line-color --color64 ffff0000ffff0000 \
  --whole-vector 0 --color-rect 8 8 16 12 --layer 0 --plane 1
```

`--color64 AAAABBBBGGGGRRRR` sets the color. `--whole-vector 0|1` defaults to 1 for this explicit headless adapter. `--color-rect x y width height` uses owner pixels. The JSON summary reports `performed`, `storage_changed`, `history_recorded`, and `changed_records`. Invalid packets leave the input and any existing output unchanged; a same-path accepted save is supported.

## 8. Limitations and non-goals

- Mixed DPI, fractional transfer, rotation, and shear reject; only same-DPI 16x geometry with integer offsets is admitted.
- The vector `EDIT_FILL` and `EDIT_CHANGEGRAY` menu routes are defined in the [Vector Paint Menu Contract](vector-paint-menu-contract.md); ChangeGray on Line children reuses the Line cutter of section 5.1 with the actual selection scope. The native raster LCOL acceptance and history adapter is separate work.
- A sampled mask contour is an approximation by the recovered sampler, not Boolean raster clipping.
- Public LCOL rejects results outside the target owner's persistent consumer profile. The low-level native cutters remain available to verify static numerical behavior on private graphs beyond that profile; they do not authorize Document publication. Previously accepted geometry-only large-coordinate or identity-open Face results now return `handled = false`; this is an intentional behavior restriction without a C++ layout or CEL/PFF format change.
- Native malformed pointers, odd crossings, and exceptional partial mutation are outside the admitted domain.

## 9. Validation and evidence

The vector LCOL, Region probe, mask contour, Mask Region, and production CLI suites cover depths 32 and 64, Paint and Select owners, both Face aliases, the admitted Line aliases, selectors 0/1/17, reversed snaps, Loop and Region sides, mask and rectangle cuts, duplicate profiles, rectangle and dual-contour Face patches, sampled quadratic boundary crossings, disjoint, nested, diagonal-contact, and bow-tie masks, gradient and texture inheritance and detachment, alpha preservation, equal-color dissolution, complete CEL reopen, Undo/Redo, cancellation, and output growth refusal. The WholeVector 1 suite also covers active-plane busy values 0, 1 and 2 for LC and Face targets at both depths, retaining flags and exact CEL bytes through Undo/Redo; owner busy values 1/2, hidden active planes and mode 4 remain atomic rejection cases. Expected graphs are complete independent literals; RGBA values are portable regressions of the recovered writers, not original-runtime captures. Output-admission regressions cover ordinary Line/Vert-Line/Temp and Paint/Select owners at 32/64 bits, hidden empty siblings, invalid owner opacity/mode, actual fixed-point refusal on both partial cuts and default-scope no-ops, full CEL/H/generation/selection/old-Redo preservation, and successful shared gradation/texture detachment against an independent complete CEL and actual `composite(depth)`. Native first-match stale material backlinks, identity-open side contours and large quadratic split arithmetic retain low-level literal checks while their public candidates reject. Production CLI checks protect existing output and same-path input on admission failure. These gates preserve the original saved-damage history rule; they do not claim original runtime verification.

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^paintman_(vector_line_color_tool|vector_region_probe|vector_mask_contour|vector_mask_region|line_color|process_cli)_contracts$'
```

Native evidence comes from the saved Windows PaintMan 6.6.0 paths `582FE0`, `5355C0`, `57D3D0`, `57D820`, `57B920`, `5830F0`, `5EDA20`, `5EE550`, `5D8A00`, `5D7E90`, `5A7FD0`, `5A6C70`, `5B49E0`, `5B4E30`, `5C7F90`, `5C9860`, `5C95E0`, `5CE0C0`, `5CDBA0`, `5D4440`, `5D0680`, `643E60`, `5A1B70`, `5F0240`, `604460`, `604300`, and `6043B0` in PaintMan Win32. The implementation is in `include/retas/line_color.hpp`, `src/tools/line_color_tool.cpp`, `src/vector/edit/vector_line_color_cut.cpp`, `src/vector/edit/vector_line_color_face_cut.cpp`, `src/vector/geometry/vector_region_probe.cpp`, `src/vector/render/vector_region_stencil.cpp`, `src/vector/vector_material_edit.hpp`, and `src/cli/process.cpp`.

The 2026-10-24 GAP-V08 check built the six focused contract targets and `paintman_process`; all six entries in the command above passed (85.96 seconds), including 8,630 LCOL checks and the actual production CLI. Independent code and static-contract reviews cover the added admission, ownership and preserved history gates. No UI, original-runtime, Windows, mouse, pen or device verification was run. The native `5830F0` tail and `604460` history router were also rechecked statically (ASM lines 633922–633928 and 852860–852884); output admission is a modern reconstruction policy, not a claimed original gate.

The GAP-V09 static review used PaintMan 6.6.0 x86 ASM: LCOL `5830F0` acquires the current raw plane and calls history synchronously (633428–633447, 633922–633928); Brush dispatch and release call source copy and history synchronously (531647–531658, 530765–530784, 531277–531313). `60D270` constructs an `RCWaitCursor` under a plain global flag (868338–868359); it is not a Document mutex. These observations do not establish the whole original process's threading or message-reentry behavior. External serialization is the reconstruction API precondition, supported by the public mutable `DocumentData` and non-atomic generations in `include/retas/document.hpp`, not a claimed original concurrency guarantee.

For the 2026-10-24 GAP-V09 clarification, only documentation and code comments changed. Both focused `paintman_vector_brush_stroke_contracts` and `paintman_vector_line_color_tool_contracts` targets built and passed (19.31 seconds; 3,347,562 Brush and 8,630 LCOL checks). These are the existing bounded mutation/cancellation and functional cases, not new concurrency or structural-reentry acceptance tests. Independent source and static-contract reviews had no remaining required finding. No UI, original runtime, Windows, physical input, device or concurrent-mutation validation was run.
