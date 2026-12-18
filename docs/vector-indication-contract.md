# Vector indication state and workers

```cpp
struct VectorIndicationUpdate {
    DocumentData data;
    bool active{}, redraw{};
};
VectorIndicationUpdate prepare_vector_indication_clear(
    const DocumentData&, bool active, std::stop_token stop = {});
VectorIndicationUpdate prepare_vector_indication_refresh(
    const DocumentData&, bool active, const RegionSelection&,
    std::uint32_t application_flags, double actual_carrier_dpi,
    std::stop_token stop = {});
bool Document::clear_vector_indications(std::stop_token stop = {});
bool Document::refresh_vector_indications(
    double actual_carrier_dpi, std::stop_token stop = {});
```

These headless workers own native `Doc+284` and the mark bit `0x10000` in MC, Face, Ruler and Shape records. The prepare functions return a private document candidate. `active` is the resulting global indication state; `redraw` is the old global state OR a new predicate hit. The two values can differ even when old primitive or summary markers remain.

The explicit Document methods publish the candidate and global state together. Refresh uses the current optional application vector flags, falling back to `region_selection.vector_flags`. Both methods preserve selection, floating content, attached temporary layers, ordinary artwork dirty state and the two history stacks. `set_region_selection` remains a raw setter. Command adapters can use these methods to control native clear/refresh ordering explicitly.

## Gated clearing

An inactive global indication state leaves all markers unchanged. An active state visits only the main document layer list. A marked owner with vector bit `0x20000000`, or exact Shape/Ruler family, enters its clear worker; owner visibility, selection, busy and runtime operability do not gate this pass. Unsupported raster owners retain their markers. The resulting global state is false.

| Owner | A child is visited when | Primitive marks cleared | Summary result |
| --- | --- | --- | --- |
| Line, Vert-Line, temporary Line, Paint/Select | Child summary is nonzero and child is a Line or Face plane | Only MCs in that child's LC chains, or Faces in its Face chain | Visited child summary and owner summary become zero |
| Shape/Ruler | Child summary is nonzero | Only records in that child's extension chain | Child summaries remain unchanged; owner summary becomes zero |

Pool records outside the visited chains retain their flags. Face clearing retains boundary MC marks. Clearing an owner never folds residual child summaries back into its marker. Known opaque vector envelopes or unsafe consumed references reject the private candidate.

## Refresh admission and marking

Refresh clears first. Cleared selection state or application bit 0 then ends the operation. Otherwise it counts owners satisfying `selected && visible && !busy`, before family and operability filtering. Each such owner must also have `common.runtime_operable` to enter a worker. When the candidate count is one, a child must be visible and selected; otherwise visibility alone is sufficient. Child busy and child operability do not gate refresh.

Ordinary vector owners use these application bits:

| Bits | Predicate and marked records |
| --- | --- |
| `0x100` and `0x10` | Test each MC separately; `0x10` takes priority over `0x20` |
| `0x100` and `0x20`, without `0x10` | Test the complete LC, then mark its members |
| `0x200` | Test each Face Region and mark the matching Face |
| `0x100` and `0x40` | Test each Face Region and mark eligible outer/hole MCs |
| `0x4` | Require all geometry rather than any geometry |

A per-MC query first applies its LC's saved bbox gate even for FullPlane, whose unconfigured scope bounds are zero. Whole-LC FullPlane queries bypass geometry. Face-boundary marking requires an MC with a live LC and an owning Line plane whose selected flag is nonzero; that Line plane may be hidden. A boundary mark also sets that Line plane's summary. A Face predicate hit still sets its own plane, owner and global summaries when its boundary has no eligible MC.

Shape/Ruler require application bit `0x400`; only bit `0x4` changes their geometry predicate. They mark extension records and retain MC/Face flags. Ruler queries its complete LC. Shape uses the Region of the first Face pointer in `Shape.region`; an absent or negative first Face pointer falls back to `Shape.line`. A Shape with neither source misses, including FullPlane. An unconfigured Ruler query succeeds even with a null LC; a configured query safely rejects that unsafe native dereference.

A hit ORs the primitive mark and sets the hit plane and owner summaries to one. A miss preserves every old primitive and summary field. The new global state reflects actual predicate hits, independently of those residual fields.

## Selection coordinates and topology DPI

FullPlane is unconfigured. Each Rectangle bounds edge uses `(bounds edge + selection origin - owner origin) * 16` on its axis. Mask and VectorIndicated states consume the actual immutable bitmap and explicit carrier DPI through the [frozen Line selection packet](../include/retas/vector_line_selection.hpp). The state4 indication cache is a separate object and does not replace that bitmap.

Masked selection bbox and origin mapping use `document DPI / carrier DPI * 16`. A Face stencil has a second scale, `Region topology-owner DPI / carrier DPI`. Ordinary Paint/Select Regions obtain this DPI from their independent Border. Shape Regions obtain it from the owning Shape plane or independent Border, following the target `Face.region`. The sampling step also uses topology-owner DPI. FullPlane and rectangle predicates do not consume that DPI.

The stencil supports independent selection and geometry scales of 4 or 16. Its bbox clip retains the selection scale. Its geometry matrix truncates `-mapped_origin / geometry_scale` toward zero before transferring integer pixels. For document/carrier DPI 144, a raw square `(16,16)` to `(48,48)` and mask bit `(2,2)`, topology DPI 2304 produces a hit; topology DPI 576 produces a miss. Existing internal callers that omit the explicit geometry scale retain their equal-scale admission and reject fractional transfer.

## Runtime operability

`CommonElement::runtime_operable` models native `CElement+1C`, separately from the five persisted common flags. Fresh elements start true. PaintMan CEL load derives the value from owner family and propagates it to loaded children. The nonzero families are `11000800`, `11001000`, `21200000`, `18004000`, `40001000`, `40020000`, `40000200`, `10008000` and `10000100`. Loaded Line/Vert-Line, Select, Shape and Ruler owners are therefore inoperable for this refresh, although global clearing can still visit them. The field and global indication state are runtime data and add no CEL fields. Public C++ consumers must rebuild for the changed object layouts.

## Failure, limits and integration boundary

Vector sources share storage and work counters. Each section, child list and reference chain must fit its count or size field. Bitmap dimensions and pixel counts must fit their representation. Unsupported scales, unsafe references, opaque consumed envelopes, invalid consumed DPI, resource exhaustion and observed cancellation throw before publication.

The Document adapter captures generations, selection, application flags, floating identity and owning metadata/vector bytes. It checks the live receiver before a nonthrowing candidate swap. A newer selection delivered during allocation survives and invalidates the candidate. Callers serialize structural mutations and borrowed raster/mask writes; these methods do not provide synchronization for concurrent public-field mutation or structural allocator reentry.

## Selection commands and history

Without floating content, `Document::select_region` prepares the new selection and its global indication refresh together. It uses the live application flags, falling back to the previous selection's flags, rather than adopting flags from the supplied candidate. Every admitted call records one selection-only history item, including an equal result. Ordinary artwork dirty state stays unchanged, while persisted primitive marks and owner/plane summaries can change.

Unpaired `RegionSelectionEdit` Undo/Redo restores the saved selection coverage and carrier binding, then recomputes indications from the current artwork and preferences. The [selection carrier rules](selection-carrier-contract.md) normalize saved state four to Mask, discard its cache and retain live DPI when dimensions match. State-zero replay still clears old indications when the live global gate is active. An inactive gate preserves residual marks and summaries; bit 0 suppresses new hits after clearing old active indications.

The private candidate combines the effects of native clearing before selection restoration and refreshing afterward. The source capture owns metadata and vector bytes. All history allocation, source checks and modal admission checks finish before history, selection, marks or the global latch publish. A text preview that acquires the document during allocation invalidates publication even though it does not increment document generation. Allocation failure or a newer selection, application flag or latch leaves the prepared candidate unpublished and preserves both live history directions.

Floating offset history also refreshes indications when replaying its saved selection. Native mode 2 owns the floating delta; its accompanying Select item owns this refresh. Undo restores the delta before Select replay; Redo replays Select before the delta. The rebuild prepares both results privately, then publishes the delta, selection, marks and global latch together after the final source and modal checks. The indication worker consumes the remainder and restored selection independently of floating delta. Carrier DPI, state four normalization and current preferences follow the same selection rules, including a cleared opposite selection captured lazily at first Undo.

Paired raster-and-selection history retains its explicit prepared-storage policy and skips this indication refresh. Automatic refresh in this contract covers standalone selection publication, unpaired selection-only replay and the selection portion of floating offset replay. Live floating capture follows the transfer-and-tail ordering below. Floating settlement, typed content-history items and primitive color-command publication have separate ordering. Raw selection assignment remains independent of refresh. The bitmap color producer has its [separate contract](vector-color-bitmap-selection-contract.md).

## Live floating capture

```cpp
FloatingCapture prepare_live_floating_capture(
    const DocumentData&, const RegionSelection&, bool indication_active,
    std::stop_token stop = {});
```

This entry consumes existing primitive and plane marks before refreshing the remainder exactly once. Its `indication_active` result is the new global latch; `indication_redraw` is the old latch OR a new hit. An empty capture still returns the refreshed remainder. The two-argument `prepare_floating_capture` is a separate standalone convenience: it first performs selection-tool activation from an inactive latch, then invokes the same transfer and tail. Activation preserves marks skipped by the inactive clear gate. Callers carrying live state use the explicit entry.

`Document::begin_floating_selection_move` retains the tool's state-nonzero admission and uses current application flags. It publishes source cuts, payload, selection and the tail's marks/latch together. Its history group contains Select, ordered source content items and an optional Float. A capture without payload still retains admitted Paint source items; without source items it records only Select. An existing floater records Select and offset history. Final history allocation, source/witness checks and modal admission precede publication. Paint source binding and replay use the persistent manager described in [Paint floating capture](floating-paint-capture-contract.md), and each Paint replay refreshes live indications after its typed content and baseline mirror.

Capture counts all selected owners before visible-owner filtering. Ordinary Vert children use `bit0 ? active selection : plane summary`; marked transfer does not require the current Line category bit. FullPlane copies all LCs after this gate and succeeds even for an empty LC chain. Partial transfer succeeds when an LC predicate is admitted, including a trim that emits no new curve. Paint212 uses its owner-summary gate in object mode and its `0x100/0x200` categories; its lower Face/LC workers determine success. Ruler/Shape require plane summaries and marked extension records, independently of `0x400`, bit0 and selection state. Raster transfer requires active selection and succeeds independently of payload alpha or block presence.

Paint212 source binding is independent of payload success. A visible, selected, runtime-operable owner reaches the binding prelude when bit0 has an active selection with positive-area owner-frame intersection, or object mode has an owner summary. Object mode can bind outside the selection frame. Owner and child busy flags and child operability add no binding gate. Once admitted, `source_history` remains true when both category bits are disabled, no child qualifies, or the lower worker returns false. Select208 retains its separate capture behavior. The current capture API represents the native default LAYP mode; it has no parameter for current-owner/current-child restrictions or temporary Paint20000100 carriers.

The low-level entry can consume state-zero marked vector content; the separate command-level begin admission is not supplied by the Tool method. For ordinary vector payloads, the live frame unions each owner's visible LC and Face-Region cached raw bounds, divides the combined edges by16 toward zero, adds owner origin, and unions the original selection frame. `capture_frame` retains that original rectangle. The extension frame path in the original has an unsafe type/layout boundary; Ruler/Shape retain the existing selection frame rather than claiming a recovered geometric-frame oracle.

The standalone capture entry and its tail share storage and work counters. It charges metadata while sharing COW raster backing and immutable original-file witnesses. Document capture and recursive history replay share a separate storage counter and freeze source backing for publication checks. The `FloatingCapture` and `Document` C++ layouts require consumers to rebuild. CEL/DGA/PFF formats are unchanged. The workflow contract defines command capture, settlement, clipboard and typed replay integration.

## Evidence and validation

Static evidence is PaintMan 6.6.0 in PaintMan Win32: global clear `4401B0`, refresh `615390`, ordinary clear `62DD70` with `645170`/`646DA0`, MC/LC/Face queries `5C8F80`/`5C94E0`/`5C8FF0`, boundary marks `5A1C80`/`59CFD0`, Shape/Ruler queries `5C90B0`/`5C9130`, extension clearing `6396D0`/`639940`, Region DPI and geometry mapping `5C8078` through `5C81FA`, constructor `60D370`, and load `620ED0` with family table `4346C0`.

Selection replay uses `6159B0` at line 882849, its clear call at lines 882880-882885, and the trailing `615390` calls in `44AA70`/`44AAB0` at lines 120416-120418 and 120442-120444. Global clear's inactive gate is at lines 103697-103699; refresh's clear-first, state-zero and current-flag gates are at lines 882260-882272.

Floating offset Undo `61D720` and Redo `61D870` are at lines 895167-895366. Their mode 2 branches restore saved delta fields; preview setter `60D8C0` at lines 869058-869069 only writes its point. The tool appends Select then Float2 at lines 590657-590695. Group Undo `44EA30` visits items in reverse at lines 127432-127445; Redo `44EA60` visits them forward at lines 127465-127481. The associated Select item supplies the indication refresh.

Capture static anchors are Tool admission `61C430` at lines893248-893274, the unconditional `672300` tail at1041036-1041059, and the Tool Select/group publication at590657-590716. Vert plane admission and FullPlane success are at1040201-1040274; partial predicate success is at785149-785169 and785397-785431. Paint success is the OR of its Face/LC deletion workers at786522-786605; extension record gates are at943473-943489 and943882-943894. Ordinary payload frame collection is `61B790` at892169-892200 with `644FF0` and `646CC0`.

Paint source binding uses `672813` at lines1039279-1039286: it sets the owner latch before testing categories. The lower false result reaches `673750` at1040637-1040642; the latch and nonnull history argument still select `450B10`/`450C30` and append at1040708-1040776. The bind calls the source owner's modification hook at131579-131586 independently of public history commit.

Behavioral tests use independent marker literals and complete encoded CEL comparisons, ordinary aliases, candidate counting, hidden selected boundary planes, extension priority/null pointers, actual masks and DPI, loaded/fresh operability, attached carriers, and allocation-delivered failures, cancellation and stale selection. Shared Region and bitmap-color suites cover default stencil consumers.

`paintman_selection_indication_history_contracts` exercises actual standalone publication, inversion, morphology and raster color commands, current-preference Undo/Redo, same-size live carrier DPI, state four normalization, global/owner/orphan gates, paired raster exclusion and CEL reopen. Floating offset cases use a physical raster payload beside an independent vector owner and compare the restored delta, selection and marks. Live-capture cases cover marks outside the selection, empty-capture tail publication, state-zero transfer, current category gates, loaded/fresh operability, cached payload frames and large COW backing. Select, selection Undo/Redo, offset Undo/Redo and successful/empty capture allocation sweeps compare current state and executable history, including floating state, after failures, modal ownership changes, newer selection, flags or latch, and metadata mutation at the final history allocation.

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_selection_indication_history_contracts paintman_vector_indication_contracts paintman_vector_region_probe_contracts paintman_selection_vector_color_contracts paintman_selection_target_contracts paintman_floating_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_indication_history|vector_indication|vector_region_probe|selection_vector_color|selection_target|floating|document_history|native_cel_interop)_contracts$'
```

The evidence combines original-code static analysis and local core execution. Original-runtime, Windows, mouse-control and physical-pen validation are outside this scope.


Command capture and resident COPY/CUT, native target settlement, typed content replay and production selection menus use the shared workflow coordinator. Ordinary finalization has no blanket tail; selection commands refresh their final result, and VecDraw/VecPaint replay refreshes after content. Ruler/Shape retain independent replay behavior. Clear refreshes on no-live coarse misses and keeps state2/3 unchanged. See [workflow](selection-clipboard-workflow-contract.md).

Paint212 materializer-only empty-damage history uses the bounded non-NULL footprint repair documented in the [workflow contract](selection-clipboard-workflow-contract.md). Actual vector movement, including cache expansion that leaves owner XY unchanged, refreshes on both Undo and Redo.
