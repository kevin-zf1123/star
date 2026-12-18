# Vector Tool Output Contract

This document defines how the Shape, Polyline, and LINE/CURV tools write persistent vector geometry into vector owners: the target routes, the frozen selection packets, the output admission that guarantees the Document can draw the result, and the history rules. The raster behavior of these tools is described in the [Polyline Core Contract](polyline-contract.md), the [LINE/CURV Core Contract](line-curve-contract.md), and the Shape section of the [feature plan](paintman-feature-plan.md); the shared graph kernels are in the [Vector Topology Kernels Contract](vector-topology-contract.md).

Brush, Eraser, Fill, LINE, PLLN, Shape and Gradation publish vector content through scoped typed history while retaining each native history/storage gate. First execution does not add a global indication refresh. VecDraw/VecPaint replay refreshes after typed content and manager-baseline restoration; Ruler/Shape retain their separate replay route. See the [selection and clipboard workflow](selection-clipboard-workflow-contract.md). Public result layouts include raw history damage for LINE and Gradation; C++ consumers must rebuild.

The W03/V02 integration passed the 32-target [focused workflow validation](selection-clipboard-workflow-contract.md#focused-validation) on macOS arm64, including these tool callers, typed replay and failure/cancellation boundaries. This does not replace original-runtime or platform validation.

## 1. Scope and ownership

Every route builds the tool geometry in a private scratch graph, transfers it into a private copy of the current owner, admits the encoded result through the actual Document consumer, and only then publishes. No route draws pixels; the persistent archive is the output and `changed_pixels` stays zero.

| Tool | Target owner / current child | Output | Native route |
|---|---|---|---|
| Shape | Paint `0x21200000` or Select `0x20800000` / Paint `0x22100001`/`0x22100002` | Fill, outline ring, or both as Faces | `5603E0` fill or `560880` outline into scratch WorkPaint, then `5D4440` copy |
| Shape | Line `0x22100000` or Vert-Line `0x24400000` / Vert-Line `0x21210001`/`0x21220001` | Outline Line (CreateLine only) | Direct `5603E0` LC primitive; selected: temporary Vert-Line, then `543230` paired Point copy |
| Shape | Paint/Select / Border-owned pure Line `0x21110001`/`0x21120001` | Outline Line (CreateLine only) | Temporary Vert-Line, then `543230`/`5D58C0` conversion; selected: `5D7E90` extraction and `5D4F10` |
| Polyline | Paint/Select / Paint | Fill-only Faces | `55C6F0` -> `55C430` -> `5D58C0`/`5D52B0` -> `5D4440` |
| Polyline | Paint/Select / Paint | Outline Faces plus optional fill | `55C020` 4x one-bit mask, 8/50 sampler, `5D4440` |
| Polyline | Line/Vert-Line / Vert-Line | Persistent LC/MC/SC/CP graph | Direct emitter `55CF3D` after `55B4E0`; selected: temporary `55B4E0` source, then `543230` paired Point copy |
| Polyline | Paint/Select / pure Line | Persistent Line graph | `543C90` -> `543230`/`5D58C0`; selected: `5D7E90` extraction and `5D4F10` |
| LINE/CURV | Line/Vert-Line / Vert-Line | Persistent Line graph | Direct `553970` |
| LINE/CURV | Paint/Select / pure Line | Persistent Line graph | Temporary Vert-Line, then typed Line-to-Paint conversion |

```text
raw owner-local points + frozen settings + Color64
        |
        v
capture: metadata preflight, frozen selection packet, document snapshot budget
        |
        v
scratch geometry (temporary owner or scratch WorkPaint, fresh factory exterior)
        |
        +-- selection states 2/3/4 --> two-copy selected transfer
        |
        v
typed copy into the current child, intersections, Region commit, materialize
        |
        v
encode candidate -> output admission (actual Document consumer costs)
        |
        +-- positive converter dirty --> one PreserveCurrent history item
        +-- storage-only change      --> publish without history
        +-- failure / stale / stop   --> nothing published
```

### 1.1 Common eligibility

- The owner and current child are visible and unlocked (`Common.flags[1]` and `flags[0]` clear). Mark flags (`flags[2]`) are not a gate for these vector branches; `60D670` serializes the native `+28` visibility and `+2C` mark fields separately. Raster eligibility keeps its own mark gates.
- Owner DPI equals the document DPI; owner depth is 32 or 64. The current child has zero width, height, and depth and 16x the owner DPI. Supported siblings must decode.
- Input points are owner-local raw 1/16-pixel integers that are already view-lowered, within $\pm134{,}217{,}727$ units. Color64 values are runtime-frozen; the adapters do not repeat the native preference-to-pen coercions.
- Each stage shares the operation’s [storage and work accounting](resource-accounting-contract.md). The graph writer checks section lengths and count fields before encoding.

## 2. Public types and entry points

```cpp
struct ShapeToolResult {
    // ... existing fields; performed keeps its persistent-byte-difference meaning
    bool storage_changed{}, history_recorded{};
    VectorBounds converter_dirty{};          // raw 1/16 owner-local
};
ShapeToolResult apply_shape(DocumentData&, const ShapeToolSettings&, ShapeGeometryPacket,
    bool use_millimeters, const FrozenVectorToolSelection&, std::stop_token = {});
ShapeToolSession(Document&, ShapeToolSettings, bool use_millimeters,
    const FrozenVectorToolSelection&);
ShapeToolResult apply_shape(DocumentData&, const ShapeToolSettings&, ShapeGeometryPacket,
    bool use_millimeters, const FrozenVectorLineSelection&, std::stop_token = {});
ShapeToolSession(Document&, ShapeToolSettings, bool use_millimeters,
    const FrozenVectorLineSelection&);

struct PolylineToolResult {
    bool handled{}, accepted{}, performed{}, cancelled{}, stale{}, storage_changed{};
    VectorBounds converter_dirty{};
    // ...
};
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&,
    std::span<const PolylineRawPoint>, bool use_millimeters,
    const FrozenVectorToolSelection&, std::stop_token = {});
PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters,
    const FrozenVectorToolSelection&);
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&,
    std::span<const PolylineRawPoint>, bool use_millimeters,
    const FrozenVectorLineSelection&, std::stop_token = {});

// Captured runtime preference (globalPrefInfo+98); only Paint outlines change.
struct PolylinePaintMaskOptions { bool minimum_width{}; };
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&,
    std::span<const PolylineRawPoint>, bool use_millimeters,
    const std::optional<RasterSelection>&, PolylinePaintMaskOptions, std::stop_token = {});
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&,
    std::span<const PolylineRawPoint>, bool use_millimeters,
    const FrozenVectorToolSelection&, PolylinePaintMaskOptions, std::stop_token = {});
PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters,
    PolylinePaintMaskOptions);
PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters,
    const FrozenVectorToolSelection&, PolylinePaintMaskOptions);
PolylinePaintMaskOptions PolylineToolSession::mask_options() const noexcept;
PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters,
    const FrozenVectorLineSelection&);

LineCurveToolResult apply_line_curve_selected(DocumentData&, const LineCurveRawDraft&,
    const VectorLineCurveMaterial&, const FrozenVectorLineSelection&, std::stop_token = {});
LineCurveToolSession(Document&, VectorLineCurveKind, LineToolSettings,
    std::uint64_t current_color, bool use_millimeters, const FrozenVectorLineSelection&);

FrozenVectorToolSelection prepare_vector_tool_selection(const RegionSelection&,
    const CommonElement& document, double actual_mask_dpi, std::stop_token = {});
FrozenVectorToolSelection freeze_cached_vector_tool_selection(const Layer& actual208,
    std::array<int, 2> cached_origin, const RegionSelection& source, std::stop_token = {});
FrozenVectorLineSelection prepare_vector_line_selection(const RegionSelection&,
    double selection_document_dpi, double actual_mask_dpi, std::stop_token = {});

void Document::publish_prepared_without_history(DocumentData&& prepared,
    std::uint64_t expected_state_generation, std::stop_token = {});
```

The existing `apply_shape`, `apply_polyline`, `apply_line_curve`, and session constructors keep their signatures and also reach the vector routes for selection states 0 and 1. Their `RasterSelection` argument cannot express vector selection geometry; the frozen-packet overloads carry it. Shape and Polyline take `FrozenVectorToolSelection` on Paint children and `FrozenVectorLineSelection` on Line children; LINE/CURV takes only the Line packet. The new result fields and the sessions' optional packet members change the C++ layouts of `ShapeToolResult`, `ShapeToolSession`, `PolylineToolResult`, `PolylineToolSession`, and `LineCurveToolSession`: `ShapeToolSession` and `PolylineToolSession` now hold both an optional Paint packet and an optional Line packet, and their private delegating constructors changed. `PolylineToolSession` also holds the captured `PolylinePaintMaskOptions`. `ShapeToolSession` also holds an immutable copy of the captured selection and a private shared capture state (section 8.2); on macOS arm64 it measures 936 bytes with alignment 8. Source code that calls the existing overloads still compiles, and those overloads run with the minimum width off, but C++ consumers must rebuild. The 11-field `PolylineToolSettings` and the CEL and PFF formats are unchanged.

## 3. Shape

**Fill.** `5603E0` emits into a null Line sink: a rectangle or polygon becomes linear Model 3 edges and an ellipse one Model 2 with eight quadratic spans, sharing the closing Vertex identity, with a reversed exterior secondary Loop, a positive Region, and a flags-1 Face carrying the exact runtime Color64. No Line, CP, or Scale record is created. Fill-only ignores the dormant pen width.

**Outline and combined.** `560880` stores the Float32 half-width $H$, truncates it, and emits an outer primitive at radii $r + \lfloor H \rfloor$ and an inner primitive at $r - \lfloor H \rfloor$ only when both inset radii exceed 4. The Pen Face covering the ring precedes the inner allocations; CreateFill then appends a Face with the exact Fill Color64 to the inner Region. When an inset radius is at most 4, no inner Region exists and CreateFill adds nothing.

**Transfer.** The scratch WorkPaint has its factory exterior 0 first, Paint plane 0, pure-Line plane 1, and a Border at 16x DPI with zero dimensions and depth. `5D4440` queries the target with the saved secondary-Loop box (`5D0680`), copies all source geometry with the real Paint mapping in source-pointer Model order, runs boundary intersections and Region integration, runs the pending materializer (a null external selected array enables it, through `SETZ` at `5D4654`), and merges the first exterior pair once. Existing target material stays outside the new geometry; a same-color overlay dissolves its copied records and leaves the old graph intact apart from allocator history.

**Line targets.** On a Vert-Line child, the producer persists the Line first, every primitive Vertex plus a separate duplicate first Vertex, then native Model and SC identities through the pool cursors. Rectangles and polygons use flags 15 with the `5B7D70` corner fan, the `5B4470` seam, and `59B840` caches; ellipses use flags 2 with eight quadratic spans and no endpoint normalization. On a pure-Line child, a temporary `0x20000200` owner with a `0x21210001` child feeds the frozen `5D58C0`/`5D52B0` converter into the current child; Line and Border Regions, Loops, and old Paint material are kept and no Pen Face is stamped. Native `55DE30` rejects CreateFill on these Line children; CreateLine 0 with a previous operator material is outside this fresh-settings adapter.

**Selected Line targets.** With selection states 2 to 4, native `561040` cannot use the direct Vert-Line primitive. It builds the primitive in a temporary `0x20000200` owner through `5603E0` and runs `543C90(sourceBox, PenColor64*, history 1, redraw 1, option 0)` with the Line packet of section 6.2. The single generated LC holds four rectangle Models, N polygon Models, or one ellipse Model with eight quadratic SCs; every selected run of that LC is consumed in one call.

**Dirty.** The redraw rectangle is the source's saved raw box (the outer secondary Loop for Paint, the source LC for Lines, including the temporary LC on selected routes) divided by 16 with truncation and right/bottom `+1`, with no Polyline padding. The session adds the owner origin once.

## 4. Polyline

- **Fill-only.** CreateFill without CreateLine forces closure and never reads the dormant pen width. Curve uses the actual quadratic centerline builder; straight paths use the signed-midpoint builder. The source is a real temporary `0x20000200` Line owner (`43AD80`/`541250`), mapped into scratch WorkPaint plane 0 / pure-Line plane 1; the scratch converter runs with rerun enabled, and Faces with flags 1 and the raw Color64 are created for every nonempty outer Region of the completed Border, including both lobes of a self-intersecting path. The target transfer is the `5D4440` path of section 3.
- **Paint outline.** `55C020` renders the persistent stored source Line into a depth-1 mask at 4x the owner dimensions and DPI, with a trace clip from the saved LC bounds (toward zero, `±1`) and a draw clip inflated by 2, then traces it with the 8/50 contour sampler. Alpha WORD 0 clears mask bits and every nonzero alpha sets them, while the Faces keep the original Color64. Selected Regions receive the Pen Faces first; optional Fill stamps the remaining nonempty positive Regions without a Face. Open input stays open: CreateLine does not force `close_shape`.
- **Paint outline minimum width.** `PolylinePaintMaskOptions::minimum_width` carries the app-global minimum-width preference that native `55C020` reads at render time; it is not a PLLN PFF field, and the tool settings are not modified. Native `55C020` passes no scalar override to `62EFA0`, so the constructor's `+634`/`+638` floor governs, at the 4x mask's base scale 4: $T = \mathrm{f32}\bigl(4 \times \mathrm{f32}(0.6)\bigr) = 2.400000095367431640625$ raw units (`0x4019999a`). The 1x Eraser Circle value of 9.6 is never forced here, and no style multiplier is applied. Each width consumer applies $T$ as in the [Eraser minimum-width table](vector-eraser-contract.md#71-minimum-width-preference): original SC gates, CPs, and saved bounds stay original. The mask keeps forward LC order and no clear rectangle. All admitted Polyline targets accept ON. Raster output below H16 uses the integer path; at H16 and above the requested fixed width exceeds the normal raw9.6 floor. Fill-only and persistent Line geometry remain unchanged. A thin closed outline that produces no material with the option off can produce Pen Faces with it on; a short straight path can still sample to no positive Region and remain a no-op. The unselected thin output is the actual sampled and repaired trace, not an ideal stroked ring.
- **Line targets.** `55B4E0` allocates the persistent source (Line, Model, SC, Vertex order, curve midpoint first, open end caps, real `5BA580` normalization; only the straight arm calls the `5B4470` seam after `5B7D70`), keeps the Float32 half-width and raw Color64, and the direct emitter or the pure-Line conversion writes it. CreateLine must be enabled; Fill settings are dormant on Line targets, and no Paint Face is created.
- **Selected Line targets.** Native `55CFB7` builds a temporary owner (`541250`), allocates the `55B4E0` source in it with its sparse native record sequence, and runs `543C90(sourceBox, PenColor, 1, 1, 0)` -> `543230` -> `5DB5E0` with the Line packet of section 6.2. This route is separate from the `55C020` Paint mask and Paint two-copy selection.
- **Dirty.** The host redraw rectangle is the source LC's saved bounds divided by 16 toward zero (`55D252`), independent of the converter's query dirty. The unselected ordinary Vert-Line route pads it by two pixels (`x - 2`, right `+ 3`), matching the in-place inflation of its direct history rectangle. Unselected pure-Line and every selected route pad by one pixel (`x - 1`, right `+ 2`), because their history consumes a separate rectangle.
- Disabled output and fewer than two points are no-ops. Collapsed straight spans and arbitrary affine gesture packets reject. Caller-specific mixed-DPI behavior follows the [coordinate contract](vector-coordinate-topology-contract.md).

## 5. LINE and CURV

- **Admission.** Ordinary 221/244 owners with Vert-Line children and Paint/Select owners with Border-owned pure-Line children; the native `+20`/`+28` flags map to `Common.flags[0]`/`[1]`, and `flags[2]` is not a gate. The child's position is ignored, as the native code does; the current Paint consumer additionally needs child origin 0 (section 6).
- **Geometry.** The persistent allocation uses the Editor: fresh LC, Model, and SC records with reciprocal Vertex and Scale references, then the persistent normalizer for CURV. Width, Color64, taper scalar bits, sparse allocation and high water, Model partition, endpoint CPs, and full caches are kept; the transient builder's dense normalized result is not persisted. Near-coincident vector endpoints widen point A's x by $-3$ and point E's x by $+3$ before truncation toward zero (the raster frontend keeps its `E.x + 1` branch). LINE ignores the inactive control; CURV uses its quadratic control. Consumed seed points, including adjusted endpoints and the active control, must stay within $\pm134{,}217{,}727$.
- **Material.** Pure-Line aliases force opaque alpha; ordinary targets keep the alpha; opacity mode 4 uses the grayscale projection.
- **Dirty.** The direct route expands each raw source edge by 16, divides toward zero by 16, and adds 1 to right and bottom (`604300` -> `44D350`); the pure-Line source damage has no such padding. The owner origin is added once.
- A fully pruned quadratic is an atomic no-op in the rebuild; whether the native cleanup leaves in-memory pool cursors changed after such a no-op is not certified against a native saved CEL.

## 6. Selection packets

Selection states 0 and 1 (Cleared, FullPlane) bypass every packet. States 2 to 4 use one of two immutable packets, chosen by the native route of the target. Native `543230` makes this split by reading the document selection controller's state (`Doc+294`, field `+24`) and returning to the unselected route for 0 and 1; it does not count containers.

### 6.1 Paint packet (Shape and Polyline on Paint targets)

`FrozenVectorToolSelection` owns an immutable native 208 Paint0 indication graph. Copies share the graph; the input mask's bits and allocated-zero blocks are frozen independently, and `source_snapshot()` returns that deep copy, whose mask identity differs from the input.

| State | Preparation |
|---|---|
| 2 Rectangle | Un-clamped raw rectangle times 16; mask predicates are ignored |
| 3 Mask | Physical active extent intersected with the stored clip, `forward = (docDPI / offscreenDPI) * 16`, the native 32/200 contour trace; a normal carrier uses the document DPI and a 4x carrier `4 * DPI` |
| 4 VectorIndicated | `freeze_cached_vector_tool_selection` decodes an actual 208 Paint0 black indication cache with 16x geometry DPI, keeps its sparse runtime $H$, coordinates, materials, and origin, and never retraces the mask |

GRAD uses the same packet type through `prepare_gradation_vector_tool_selection`, which converts state 1 into the complete physical carrier rectangle, and a single selection-to-target copy instead of the two-copy transfer below; see the [GRAD Core Contract](gradation-contract.md#target-faces).

An empty state 2/3 conversion is unavailable (the native getter returns null) and skips the target copies; a valid empty state 4 cache stays available and still runs the exterior and prepass. The transfer (`5DBD80`/`5DB770`, `5D4770`) copies all selection geometry into the generated scratch with an empty Plane map and a nonnull selected Region array (rerun off), then copies the selected Regions into the current Paint child, completes missing sides with an unconditional fresh exterior, pre-materializes with a nonnull returned-Region collector, filters current live SC-bearing Models, intersects, commits with rerun on, and merges once. Selection black materials never replace the generated Color64.

Native `5BDD00` requires the complete saved box to enclose a Region before it is acquired. A curved inner ring whose saved control hull exceeds the selection therefore stays outside it even when its true quadratic extrema fit; the rebuild keeps this rule instead of tight curve containment.

### 6.2 Line packet (LINE/CURV, and Shape and Polyline on Line children)

`FrozenVectorLineSelection` freezes an actual raster indication for the `543230`/`5C77E0` route. State 2 keeps the un-clamped rectangle; states 3 and 4 both require the raster backing and its offscreen DPI. Line-packet state 4 is that bitmap-backed raster selection, read at its actual 1x or 4x carrier density; it is never retraced and never interpreted as the cached 208 Paint indication graph of section 6.1. The carrier density describes the input mask only, not an output antialiasing mode. The packet stores the base scope with `forward = (selectionDocDPI / offscreenDPI) * 16` and its inverse. When reserved for an operation, a rectangle shifts by `(selection_origin - target_origin) * 16`, and a mask shifts by `floor((selection_origin - target_origin) * forward)`.

The selected route is `553970` -> `543C90` -> `543230` -> `5DB5E0` -> `5DB0D0` -> `5DA9F0` with flags `0x101`:

- **Ordinary Vert-Line.** A real temporary Vert source runs the paired Point kernel (`5D74F0`, complement 0). Selected runs clone into the current child; outside runs stay in the scratch owner, and the scratch LC is deeply released.
- **Pure Line.** `5D7E90` (create 1) extracts the selected runs into temporary Lines in the same scratch owner, keeping the original member selectors; `5D4F10` converts their ordered occurrences into the current child; option 0 cleanup then clears the temporary members and `MC.line` backpointers and releases only the Line records (`59C5A0`), keeping Model, SC, CP, and Vertex geometry until the scratch owner is disposed.

On Paint212 owners, the Pure-Line route of the `EDIT_CLEAR` menu enters the same `5DB0D0` -> `5DA9F0` pair with flags `0x100` (plus bits `0x1`, `0x4`, and `0x10`) on the document's own selected pure-Line children, without a scratch owner or output Line, and its FullPlane branch enters `5DBAD0` instead; see the [Vector Paint Menu Contract](vector-paint-menu-contract.md#46-pure-line-route). Caller-enabled Select208 Pure-Line FullPlane instead invokes the generic child `646B00` reset: it retires every LC (empty members included), keeps shared Border geometry and marks, and publishes without a Clear history item; see [section4.9](vector-paint-menu-contract.md#49-select-pure-line-fullplane). Select marked Whole uses the generic pair with ANY MC marks, preserves unmarked/empty LCs and shared geometry, skips the Paint materializer and adds no Clear history (menu section4.10). Select Point uses ANY/ALL LC admission then the same carried-state `5D7E90` splitter and span detach, preserving split Border geometry/side membership and all materials without a Region materializer or Clear history (menu section4.11). Select marked Trim partitions unmarked MC runs into fresh LCs and rebuilds incoming endpoints, adding fresh-LC caches to context while generic document damage still uses old LC bounds; it likewise skips Region materialization and Clear history (menu section4.12). Select may have an active Paint child while these workers edit eligible Pure siblings; Paint children themselves fail the generic Line downcast. Only-Paint Select is a settled no-op, and Face/combined Clear are native Paint212-prelude branches rather than Select producers (menu section4.13). Its Vert-Line route enters the pair on the selected Vert-Line children of Line and Vert-Line owners and keeps the outside runs of each hit Line with the `5D74F0` Point copy (section 4.7).

Shape and Polyline reuse these two kernels after building their real temporary source. On the ordinary route the adapter first runs the native LC query admission (`5DA9F0`, any-hit); a source that misses the scope is a no-op. Both source and destination Editors share one storage and work ledger.

The selected history damage differs by route and is reported in `converter_dirty`:

| Route | History damage | Not used |
|---|---|---|
| Ordinary Vert-Line (`5D74F0`) | Union of the nonempty retained and copied replacement runs (`PairedPointResult::replacement_dirty`) | The kernel's context dirty, which includes the original source damage |
| Pure Line (`5D7E90` -> `5D4F10` -> `5DB0D0`) | The final converter's destination damage (`SelectedPureLineResult::destination_dirty`) | The extraction's context dirty |

`604460` selects the `604300` or `6043B0` history item by subtype and records it only for a positive rectangle. The history gate therefore depends on this damage, independently of whether the persistent bytes changed; `performed` and `storage_changed` keep their meanings.

For LINE/CURV, the selected display dirty is the temporary source's cached box, toward zero `/16` with right/bottom `+1`, without the direct route's `±16` padding. Shape and Polyline keep their source redraw rectangles from sections 3 and 4.

### 6.3 Session binding

Default Paint sessions prepare states 2 and 3 at the document's 1x DPI; default LINE sessions and default Shape and Polyline sessions on Line children prepare a Line packet for states 2 and 3 with a 1x carrier. State 4 and other carrier densities need the explicit packet constructors; a default session on a Line child rejects state 4 instead of guessing its backing. A packet matches its source by the original mask identity plus the captured state, bounds, origin, carrier size, and document DPI; each session also checks the Document selection generation, the target identity, allocator cursors, and metadata before candidate copying and again inside the publication callback. The packet is prepared before any scratch geometry, which is a modern ownership boundary: the native on-demand reset of its shared WorkLayer is not reproduced. Preparation and retention costs join the operation's ledger once; a reservation failure changes neither ledger. Shape and Polyline Line sessions admit the current `DocumentData` snapshots and the held packet in one aggregate storage budget, without allocation, at capture and again at finish before the candidate and rollback copies; old Revision data is never cloned.

## 7. Output admission

Before capture, a metadata gate limits each producer to its admitted profile: owner opacity 100 with mode 1; Paint owners with zero typed `Length` positions; every Paint child with zero x/y, zero `Length` positions (the valid unassigned `(0, -1, 0)` included), and opacity 100 with mode 1. Ordinary children may keep a nonzero origin. The Fill profile additionally admits Paint/Select owner mode 4 and child mode 4 on exact Paint `0x22100001`. The separate Brush profile admits Paint/Select owner density0..100 and modes1..5, and either Paint child alias with density0..100 and modes1..5. Brush projects white RGB with luma alpha only for child mode 4; other child modes retain the requested material. The ordinary Paint cache ignores child density/mode when drawing stored Faces. Fill retains its opaque-gray input rule and its narrower child admission. Default signatures keep the mode-1 profile for other producers (see the [Vector Paint Menu Contract](vector-paint-menu-contract.md#36-admission-and-resources)). The menu Line routes (ChangeGray on Lines, Pure-Line Clear, and Vert-Line Clear) use the default profile. The ordinary RGBA consumer renders Paint/Select owner modes 1 and 4 with the same terminal parameters; main-preview stack termination is a separate consumer rule. After encoding, the candidate passes the same consumer the Document will use:

| Encoded owner | Consumer costs |
|---|---|
| Ordinary Line/Vert-Line | Normal stored-Line preparation (dense whole-frame resolve estimate) |
| Paint/Select with any LC occurrence | Mixed Paint preparation: sparse Line execution plus every visible and hidden Face program and recipe |
| Paint/Select without LC occurrences | Face-only owner preparation, which certifies gradients over the whole owner rectangle |

The costs run the real preparation in the normal Color profile (base 16, depth 32/64, 1x or AA2) without allocating an output raster, and accumulate into the operation's storage and work ledgers. The two Paint consumers are not interchangeable: a small Face with an elliptic gradient whose minor ratio is $10^{-36}$ passes the mixed route but overflows Float32 in the Face-only route. A texture recipe may take ownership of a decoded leaf during admission, so the encoded bytes are produced first and never re-encoded afterwards.

Brush owner density below100 or modes2/3/5 additionally require the native whole-document image profile. After this layer preparation consumes any private Texture leaves, Brush reads the already encoded candidate through the whole native4 renderer, passing the same storage/work ledger and stop token. Complete sibling, page, material and resource validation precedes source/history publication. Metadata outside that whole-document profile rejects before capture. Other producers retain their narrower metadata gates.

A large sparse layer can contain a short editable line. Coordinates near $134{,}217{,}500$ can still overflow the renderer’s fixed-point scratch even when the resulting image is small.

A selected LINE/CURV rod, Shape or Polyline pure-Line output retains its complete original member walk in the active Face. The production consumer admits structurally valid internal trees, cycles, quadratic branches, outer antennas and mixed boundaries through the [native Face path](vector-coordinate-topology-contract.md#face-projection-and-rendering). Internal same-Loop Models skip emission but remain in Region queries and no-point block predicates; Line siblings retain their own outlines. The public simple-contour certificate APIs keep their independent narrower guarantees.

## 8. Publication and history

Vector routes stage only the current `DocumentData`, never cloning existing Undo/Redo Revisions; the live, captured, prepared, and rollback snapshots are charged to the storage total before copying. Publication rechecks the capture inside the transaction callback and polls cancellation there, after the rollback copy and before the prepared data moves in.

| Outcome | Publication |
|---|---|
| Unselected success | One `PreserveCurrent` history item |
| Selected, positive final converter dirty | One `PreserveCurrent` history item (native `561D57`/`6043B0` require a positive rectangle) |
| Selected, empty converter dirty with a storage change | `Document::publish_prepared_without_history` (no Polyline Line fixture with a storage change and zero damage is established) |
| Failure, stale capture, cancellation | Nothing |

`publish_prepared_without_history` requires settled ownership, the captured state generation, and unchanged layer and plane membership, family, and opaque status. It moves the prepared data in without allocating and advances only `state_generation`; the selection and its generation, the Grid, Guide, and Floating generations, Undo, Redo, the content and saved revisions, the modification counter, owner dirty latches, and the raw-save baseline are kept. Exact-save eligibility compares actual typed and opaque storage against the raw baseline, so a serialized graph change disables byte-exact save even without a dirty latch, and a change to an effective serialized pool $H$ also disables it. Materializing a runtime hint equal to the current archive header does not change eligibility; unused H lanes remain runtime-only. See [canonical vector saving](vector-canonical-save-contract.md).

`converter_dirty` reports the native target-converter damage in raw units; `dirty` and `document_damage` keep the source redraw rectangle; `storage_changed` and `history_recorded` report the two channels separately.

### 8.1 Stop-aware transaction

```cpp
// include/retas/document.hpp
void transact(const std::string& label, const std::function<void(DocumentData&)>& operation,
    HistorySelection selection, std::stop_token stop);
```

The four-argument overload publishes a prepared candidate with one history item and honors a stop request up to the last moment before publication. It requires settled artwork (no floating selection or transform). Before the operation runs it copies the rollback snapshot, copies the label, and reserves one more Undo slot, polling the stop token before and after that preparation; neither step edits live data, so a stop or allocation failure there cannot write the older snapshot over a newer live state. The operation then edits the live `DocumentData`. After the selection-layout check and the final stop poll, the transaction moves the snapshot into the reserved slot, trims Undo to 100 items, clears Redo, and advances the revision and state generation without allocating. A stop or exception after the operation started restores the snapshot and leaves Undo and Redo unchanged.

The operation may edit only its `DocumentData`; it must not call Document or history methods, and a callback that consumes the reserved Undo slot fails the transaction. The three-argument `transact` keeps its behavior, and `Document` occupies 1,232 bytes with alignment 8 on macOS arm64. The Shape session, the vector Brush release, the `EDIT_CLEAR` menu session, and the `EDIT_FILL`/`EDIT_CHANGEGRAY` menu session publish through this overload; other callers keep the three-argument form.

### 8.2 Shape session capture

`ShapeToolSession` captures, before any automatic selection producer runs, the state and selection generations, the original `RegionSelection` with its mask identity, and the target plane. It then freezes:

- the complete current `DocumentData`: metadata and value backing, retained originals, nested `original_content` up to depth 8, raster tile coordinates and backing, preview, dirty and runtime fields, and runtime $H$;
- an immutable copy of the selection whose mask bits and physically allocated zero blocks are deep-copied.

Currency compares all of them, and a state-4 selection still needs its actual packet. A change to the selection through the Document, an aliased mask edit included, makes the session stale.

**Raster targets.** The capture clones each distinct byte buffer once. The comparison checks each distinct pair of live and captured buffers, so rebinding an alias cannot hide different tile bytes. It preallocates the comparison table and counts shared bytes separately from tile metadata. `finish` stages the current `DocumentData` and leaves older revisions in place.

**Vector targets.** The capture counts logical tile bytes for each coordinate, even when a frozen buffer is shared. It includes original bytes and nested `original_content`. The private snapshot, comparisons and selection preparation contribute to cumulative storage and work before the scratch and target edits. Direct entry points start these counters at zero.

**Stylos drawing outlines.** Each preview computes its geometry against the frozen document. Release builds a private result against the same source and checks full currency at the final publication or no-op exit. The drawing witness compares every logical backing in unaligned 64-bit words, including the final partial word, and charges logical storage even when two tiles share backing. Only the edited drawing owner is replaced. A positive direct or selected history window binds one VecDraw item. A selected result with storage changes and an empty window preserves both history stacks.

**Publication.** `finish` checks currency after candidate preparation and before publication. Inside the transaction callback it detects a source change before it polls cancellation, moves the newer live data aside with `noexcept` moves, and restores it after the transaction rolls back. A stop or a throwing allocation during that window keeps the newer live state, the generations, and an executable old Undo and Redo. The census and the freezer bound recursion depth and backing references and reject null raster tiles, so an allocation callback that installs an original-content cycle or clears a tile ends in a bounded rejection. Allocation callbacks that add or remove container members after admission are outside this guarantee. Storage and work figures are ledger accounting, not resident-memory measurements.

### 8.3 Selection mask generation

```cpp
// include/retas/fill.hpp (excerpt)
class BinaryMask {
    int width_{}, height_{};
    std::size_t stride_{};
    std::vector<std::uint32_t> words_;   // logical bits
    std::vector<std::uint8_t> blocks_;   // physical 256x256 block presence
    std::uint64_t mutation_generation_{};
public:
    BinaryMask(const BinaryMask&);                 // copy starts its own generation
    BinaryMask& operator=(const BinaryMask&);      // copy into a candidate, then move in
    BinaryMask(BinaryMask&&) noexcept;             // allocation-free; empties the source
    BinaryMask& operator=(BinaryMask&&) noexcept;
    std::uint64_t mutation_generation() const noexcept;
};
```

`mutation_generation()` is a per-object counter that lets a capture detect that a live mask changed while it was being copied, without comparing the full bits again or allocating. The mask object advances its own counter when a logical bit actually changes (`set`), when a block becomes present (`set` or `materialize_block`) or is released (`release_block`, `optimize_blocks`), when `clear` meets a set bit or a present block, and on every successful copy or move assignment into it from a different mask object, even when the new value equals the old one. Self-copy and self-move assignment are no-ops and leave the counter unchanged. Writing a bit to its current value, or materializing a block that is already present, leaves the counter unchanged.

A copy-constructed mask starts its own counter at 0 and does not inherit the source counter, so a frozen witness is a separate identity. A move leaves the source empty (zero dimensions, no storage) and advances the source counter; it allocates nothing. A copy assignment that throws leaves the target value and counter unchanged.

The counter is runtime state: CEL, PFF, and selection history never store it, and it does not order operations across threads. Callers compare it only on the same thread. The `EDIT_CLEAR` direct route and session (see the [Vector Paint Menu Contract](vector-paint-menu-contract.md#45-admission-and-session)) and the vector Brush release (see the [Vector Brush Contract](vector-brush-contract.md#6-damage-publication-and-history)) combine it with the complete Document comparison:

1. Before any copy, the caller holds the live mask and reads its counter.
2. It freezes the complete current `DocumentData`, then clones the mask.
3. Every later currency check requires the same mask object with the captured counter, equal mask bits and blocks, and live `DocumentData` equal to the frozen copy.

The two guards cover different races, and both are required. A mask change made by an allocation callback during the Document freeze or the mask clone advances the counter that was captured first, so the counter check rejects it. A Document-only change made during the mask clone, such as an edit to runtime $H$ or the preview, leaves the counter unchanged; the complete comparison against the earlier frozen Document rejects it. Freezing the Document first matters: if the mask were cloned first, a Document change during that clone would already be part of the later Document baseline and would be accepted.

The guard covers value, bit, block, and replacement changes that an allocation callback makes on the same thread. An assignment into the same mask's backing vectors while that mask is itself being copied, structural reassignment of a container that holds the mask while that container is being copied, concurrent mutation from another thread, and counter wraparound are outside the guarantee.

On macOS arm64 `BinaryMask` is 72 bytes with alignment 8; the counter grew it from 64 bytes. Every C++ consumer that includes `include/retas/fill.hpp` must rebuild, including code that embeds a mask by value such as `FrozenVectorEraserStroke` (120 bytes, `bounds` at offset 72, `accepted_samples` at offset 96, `mask_dpi` at offset 112; see the [Vector Eraser Contract](vector-eraser-contract.md#2-public-types-and-entry-points)). `ShapeToolSession` (936 bytes) and `Document` (1,104 bytes), both alignment 8, keep their sizes, but code that includes the header still rebuilds against the new layout and the out-of-line copy and move members. The CEL and PFF formats are unchanged.

## 9. Command line

```sh
build/macos-arm64/paintman_process input.cel thin.cel polyline --point-raw 33 33 --point-raw 97 33 \
  --point-raw 97 97 --point-raw 33 97 --close-shape 1 --pen-mm 0.02 --units mm --minimum-width-on 1
build/macos-arm64/paintman_process input.cel ring.cel shape-ellipse --center-raw 1024 768 --radii-raw 512 256 \
  --pen-px 4 --create-line 1 --create-fill 1 --fill-color64 ffff00000000ffff --layer 1 --plane 0
build/macos-arm64/paintman_process input.cel fill.cel polyline --create-line 0 --create-fill 1 \
  --fill-color64 ffff0000ffff0000 --point-raw 32 32 --point-raw 96 32 --point-raw 96 96 --point-raw 32 96
build/macos-arm64/paintman_process input.cel line.cel line --start-raw 128 128 --end-raw 320 192 \
  --pen-px 2 --selection 0 0 16 16
```

The existing `shape*`, `polyline`, `line`, and `curve` commands reach these routes when the selected layer and plane are vector targets. `--selection x y width height` and `--selection-all` set the Document selection in document pixels before the session captures it, so a selection on a Line child reaches the selected Line routes through the default session's 1x packet; a selection that misses the new geometry is an atomic no-op; rectangles are not clamped, and positive page dimensions must fit raw coordinates and the mask storage type. The target adapter decides which selection paths are supported. `polyline --minimum-width-on 0|1` (default 0) sets `PolylinePaintMaskOptions` for the session. The option affects Paint outlines; raster, Line-child and fill-only routes retain the native output described in section 4. `vector-erase-stroke` parses the same option for its Circle mask.

## 10. Limitations and non-goals

- Mirrored and compound Shape targets and arbitrary affine gesture packets, and the Shape-plane and Ruler targets are not implemented. This rejection applies to the tool output routes; document-geometry crop and positive-diagonal Resolution handle child-DPI ratios separately (see the [Document Geometry Contract](document-geometry-contract.md)).
- Pointer and view lowering, magnet, angle lock, patterns, the alternate `+40C` material adapter, the LINE early view-event adapter, and UI previews are outside this contract. The selectable LINE and SHAP tools keep their older raster `paint_at` UI route, which does not call these sessions.
- Invalid ownership, disconnected or repeated model-side walks, positive stale saved boxes on empty Regions, consumed numeric overflow and bounded resource exhaustion reject before publication; geometric simplicity is not a production Face gate.
- The Polyline minimum-width option is a captured render preference, not a persistent Line width. Shape Paint outlines construct separate inner and outer primitives directly (`560880`) and do not consume the `RVVectorDraw` floor. The grouped Region Eraser forces its own raw 9.6 Circle floor independently of the preference; see the [Vector Eraser Contract](vector-eraser-contract.md#81-grouped-4x-masks).
- Cross-page native pointer order rejects (see the topology contract).
- The Shape capture guarantees cover value and shared-pointer changes made by allocation callbacks while container membership stays stable; concurrent container mutation and backing growth after the resource preflight are not supported. The selection mask generation of section 8.3 has the same same-thread, value-and-replacement scope.
- Evidence is static PaintMan 6.6.0 assembly and macOS executable contracts; native runtime pixels are not compared.

## 11. Validation and evidence

The Shape paint, Shape outline, Shape Line, Shape selection, Shape Line selection, Polyline paint, Polyline outline, Polyline selection, Polyline Line selection, LINE/CURV vector, LINE selection, selected copy, tool selection, selection binding, stored render costs, Document history, raster Shape/Polyline/LINE, and production CLI suites cover depths 32 and 64, both Paint owner aliases and both Paint child aliases, all Line aliases, rectangle, ellipse, polygon, straight, curved, open, and closed geometry, fill, ring, and combined output, crossings with solid, gradient, and texture targets, same-color dissolution, 1x, 4x, and cached state-4 packets with negative origins, Line packets in states 2, 3, and bitmap-backed 4 at 1x and 4x for Shape rectangles, ellipses, and polygons and for open, closed, and multi-run Polylines on both Line aliases, the saved-hull exception, bounded internal Line holes created by selected LINE, Shape half-ellipse, and bent Polyline output, the Polyline Paint minimum width with cached state-4 and both Paint aliases, storage-only publication, consumer refusals, complete CEL reopen and RGBA, one Undo/Redo, old Revision non-cloning, stale capture, and cancellation during allocation and rollback copying. Expected graphs are independent primitive literals; RGBA tables are portable regressions of the recovered writers, not original-runtime captures.

The Shape capture cases (`tests/shape_capture_fixture.hpp`) add null-tile, census, cycle, alias, source-currency, and snapshot tests and 672 allocation-callback currency cases across 32/64-bit Raster targets, Paint and Select owners, ordinary Vert-Line targets, and pure-Line targets, each ending normally, by stop, or by `bad_alloc`, with the old Redo replayed afterwards. Their expectations include the raw shared backing of existing Revisions instead of assuming that those Revisions are deeply frozen. The Document history suite covers the four-argument `transact` with a stop delivered at each allocation, a stop requested before the call, and a stop requested by the operation, comparing the complete state with a real old Redo, plus Undo/Redo after publication.

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^paintman_(vector_shape_(paint|outline|line|selection|line_selection)|vector_polyline_(paint|outline|selection|line_selection|minimum)|vector_zero_area_line_hole|vector_bit_mask_render|vector_line_curve_tool|vector_line_selection|vector_line_selected_copy|vector_tool_selection|vector_tool_selection_binding|vector_stored_render_costs|document_history|shape_tool|polyline_tool|line_curve_tool|process_cli)_contracts$'
```

Native evidence comes from PaintMan Win32561040`, `5603E0`, `560880`, `55DE30`, `55DF30`, `5CE0C0`, `5CE3F0`, `5CE6D0`, `5D4440`, `5D4770`, `5D0680`, `55C6F0`, `55B4E0`, `55C020`, `62EFA0`, `5E0340`, `5A7080`, `55C430`, `55CE1E`, `543C90`, `543230`, `5D58C0`, `5D52B0`, `5D4F10`, `553970`, `552930`, `553380`, `604300`, `6043B0`, `5DBD80`, `5DB770`, `5DB5E0`, `5DB0D0`, `5DA9F0`, `5D74F0`, `5D7E90`, `59C5A0`, `55CFB7`, `541250`, `604460`, `616750`, `616950`, `5C77E0`, `5C76E0`, `5C6A60`, `5BDD00`, and `60D670`. The implementation is in `include/retas/shape_tool.hpp`, `include/retas/polyline_tool.hpp`, `include/retas/line_curve_tool.hpp`, `include/retas/vector_tool_selection.hpp`, `include/retas/vector_line_selection.hpp`, `include/retas/document.hpp`, and the private `vector_shape_*`, `vector_polyline_*`, `vector_line_curve_tool`, `vector_line_selected_copy`, `vector_tool_selection*`, `vector_line_selection`, and `vector_tool_output_admission` sources under `src/vector` and `src/tools/vector`.
