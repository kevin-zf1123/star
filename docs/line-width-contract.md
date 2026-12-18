# Vector Line Width Contract

This document defines the headless LineWidth paths for persistent vector Lines: the vector packet behind `apply_line_volume`, the full-frame `execute_line_volume` adapter, the explicit scoped adapter `execute_scoped_line_volume`, the native menu router `execute_line_volume_menu`, and the `paintman_process line-width` command. The raster Add/Sub kernel used by the LVOL tool and the `EDIT_LINEWIDTH` menu shares the same settings type; its range, mask, and radius behavior is summarized in the [feature plan](paintman-feature-plan.md) and is not repeated here.

## 1. Scope and ownership

The vector path rewrites the width state of Lines (LC) in the current owner. A Line stores one base half-width; each member Model (MC) owns a fixed-width bit, and each subcurve (SC) of a variable-width Model holds an ordered list of width nodes in the shared width pool. After the width rewrite, the worker rebuilds the endpoint descriptors (CP) that depend on those widths and the persistent Model and Line caches.

| Owner | Family | Edited planes |
|---|---|---|
| Line | `0x22100000` | pure Line `0x21110001`/`0x21120001`, Vert-Line `0x21210001`/`0x21220001` |
| Vert-Line | `0x24400000` | same four aliases |
| Temp | `0x20000200` | same four aliases |
| Paint / Select | `0x21200000` / `0x20800000` | same four aliases; Face siblings `0x22100001`/`0x22100002` stay untouched |

```text
current owner + visible/marked/nonbusy Line planes
          |
          v
decode Line (or complete Paint) archive, charge wire/graph/projection budgets
          |
          v
scope: full frame | owner-pixel rectangle | immutable mask | marked MCs
          |
          v
collect LC IDs in saved plane/member order
          |
          v
for each LC (gates read live, immediately before the edit):
    width rewrite (direct whole-LC, or per-node with gap insertion)
    -> publish Scale nodes
    -> endpoint CP rebuild for every logical end and retained descriptor
    -> full MC/LC cache rebuild for this LC
          |
          v
encode owner archive, publish live pool H, union per-plane dirty rectangles
          |
          v
publish history while preserving the current selection
```

The owner's `specific` archive is the only persistent output. Unrelated raw header values, plane reference lists, IDs, colors, record suffixes, and inactive CP fields keep their bytes. A Paint owner keeps its Face, Border, and opaque material leaves; only its base Line graph changes.

## 2. Public types and entry points

```cpp
struct LineVolumeSettings {
    FilterToolRangeSettings range;
    std::int32_t type{};            // 0 Add, 1 Sub, 2 Mult, 3 Div, 4 Const
    double add_mm{0.1};  std::int32_t add_px{1};
    double sub_mm{0.1};  std::int32_t sub_px{1};
    double mult{1.2}, div{0.8};     // both are direct scale factors
    double const_mm{0.5}; std::int32_t const_px{5}, whole_line{};
};
struct LineVolumeResult {
    bool handled{true}, performed{}, cancelled{}, history_recorded{};
    std::uint64_t changed_pixels{};
    Rect dirty{};
    std::string error;
};
struct LineVolumeMenuPacket {
    std::uint32_t application_flags{1};
    std::optional<bool> vector_indication;          // overrides owner flags[3]
    std::optional<Rect> reference_bounds;           // same-DPI pixels
    std::optional<std::array<int, 2>> reference_origin;
};

LineVolumeResult apply_line_volume(DocumentData&, const LineVolumeSettings&,
    bool use_millimeters, const std::optional<Rect>& bounds = {},
    const BinaryMask* mask = nullptr, const std::optional<Rect>& write_bounds = {},
    std::stop_token = {}, LineEditCaller = LineEditCaller::Tool,
    const std::optional<RasterSelection>& selection = {});
LineVolumeResult execute_line_volume(Document&, const LineVolumeSettings&,
    bool use_millimeters, std::stop_token = {});
LineVolumeResult execute_scoped_line_volume(Document&, const LineVolumeSettings&,
    bool use_millimeters, const std::optional<Rect>& bounds,
    const BinaryMask* mask = nullptr, const std::optional<Rect>& write_bounds = {},
    std::stop_token = {}, LineEditCaller = LineEditCaller::Tool,
    const std::optional<RasterSelection>& selection = {});
LineVolumeResult execute_line_volume_menu(Document&, const LineVolumeSettings&,
    bool use_millimeters, const LineVolumeMenuPacket& = {}, std::stop_token = {});
```

`apply_line_volume` dispatches to the vector path when the current layer is one of the owners in section 1. Bounds, mask, write bounds, and projected selection use current-owner pixel coordinates. The mask is borrowed for the call and is never rewritten.

`execute_line_volume` applies a Menu-caller full-frame packet to a private Document candidate and commits one `PreserveCurrent` history item named "Line width" when the result performs. It passes no selection, so the current Document selection is neither consumed nor changed.

`execute_scoped_line_volume` takes an explicit owner-pixel scope (bounds, mask, write bounds, caller, and projected coverage) and groups the edit into one undo step. On a DGA drawing with Vert-Line children, each child with nonempty raw damage contributes a VecDraw item in saved plane order. The step preserves the Document selection and does not infer menu flags or gesture state; the caller binds coverage explicitly.

`execute_line_volume_menu` reproduces the native menu router (`66DEE0`): it derives the scope from application flags, the owner's vector-indication latch, and the saved selection, then runs the same worker. Section 6 gives the routing table.

`Layer::runtime_vector_high_water` holds the live native allocator state per vector pool: indices 0 to 5 are the base pools (vertex, width node, subcurve, Model, crosspoint, Line), and 6 to 11 are the Face-extension pools. The width path reads and publishes the width-node pool (1) and, when endpoint rebuilding allocates or releases descriptors, the crosspoint pool (4). The array changes the C++ layout of `Layer`; consumers must rebuild. No CEL, DGA, or PFF field changes.

## 3. Admission

| Area | Requirement |
|---|---|
| Owner | A family from section 1; not opaque; visible (`Common.flags[1]`); `Common.resolution` equal to the finite positive document DPI; depth 32 or 64; positive width and height representable in sixteenth-pixel coordinates. A Tool caller also rejects a busy owner (`Common.flags[0]`) |
| Current plane | Present; `opacity_mode` other than 4. A Tool caller requires a visible current Line plane. A Menu caller accepts a hidden current plane and edits the selected siblings. A current Face plane refuses the query |
| Selected planes | Every visible, marked, nonbusy sibling (`flags[1]`, `flags[2]`, `!flags[0]`) that is a Line alias must be native: not opaque, no raster, width/height/depth 0, resolution `binary64(DPI * 16)`. Marked Face siblings skip preflight, execution, and damage, matching native `66DE50` and `5866C0` |
| Lines | Connected open or closed Model chains under the native stored policy: raw flags `& 3` select linear and fixed width, saved CPs and retention bits are consumed, and Vertices may be shared across Models with reciprocal stored adjacency |
| Coordinates | Consumed raw coordinates stay within $\pm134{,}217{,}727$ units, independently of the owner frame |
| Variable width | A variable-width Add or Sub Line needs a nonzero base width |

The combined owner and plane payload must fit a section. Plane counts must fit their signed fields. The tool checks cumulative records, references, storage and work under [resource accounting](resource-accounting-contract.md).

## 4. Width arithmetic

### 4.1 Delta conversion

Add, Sub, and Const read their pixel or millimeter field; Mult and Div read their factor directly. For the Win32 worker, $d$ is the owner DPI. The length modes convert to a raw half-width delta in binary64 steps and store one Float32 value. The i386 Mac conversion is described under Stylos platform arithmetic below.

$$
p = \begin{cases} \mathrm{b64}(\mathrm{b64}(d \cdot mm) \cdot 0.03937007874015748) & \text{millimeters} \\ px & \text{pixels} \end{cases},\qquad
\delta = \mathrm{f32}\Big(\mathrm{b64}\big(\mathrm{b64}(\mathrm{b64}(p / d) \cdot \mathrm{b64}(16 d)) \cdot 0.5\big)\Big).
$$

```cpp
// Preconditions: d finite and positive; setting finite and nonnegative.
double v = metric ? b64(b64(dpi * mm) * 0.03937007874015748) : double(px);
v = b64(b64(b64(v / dpi) * b64(dpi * 16)) * 0.5);   // modes 0, 1, 4 only
const float delta = f32(v);                           // rejects NaN, Inf, negative
```

One pixel becomes 8 raw half-width units. A nonfinite or negative setting, or any Float32 store that produces NaN, infinity, or a negative value, rejects the operation before publication.

### 4.2 Direct modes (whole Line)

The direct path rewrites every node of an eligible LC, including members outside the scope. The FIRST member Model's fixed bit (`0x2`) selects the Add/Sub branch for the whole Line. Let $b$ be the Line's stored base half-width.

| Mode | Fixed first member | Variable first member |
|---|---|---|
| Add (0) | $b' = \mathrm{f32}(b + \delta)$ | each node $s' = \mathrm{f32}(s + q)$ with $q = \mathrm{b64}(\delta / b)$; normalization below |
| Sub (1) | $b' = \mathrm{f32}(\max(1, b - \delta))$ | each node $s' = \mathrm{f32}(s - q)$; a strictly negative result stores $+0$ |
| Mult (2), Div (3) | $b' = \mathrm{f32}(b \cdot \delta)$ | same |
| Const (4) | $b' = \delta$ | same |

The quotient $q$ stays binary64 until each node store. Sub at amount 0 leaves a stored $-0$ node unchanged. Div multiplies by its factor exactly like Mult.

**Add normalization.** When the largest Add result exceeds 5, the worker computes $n = \mathrm{f32}(5 / \max)$, multiplies every node of every member by $n$ with a Float32 store, clears the fixed bit on every member Model, and sets $b' = \mathrm{f32}(b / n)$. A subcurve with an empty profile receives two new nodes, $(n, 0)$ and $(n, 1)$, in lowest-free width-pool slots.

**Const.** Const sets $b' = \delta$, sets the fixed bit on every member Model, releases every width node owned by the members' subcurves, and clears those lists.

### 4.3 Per-node modes (Tool WholeLine 0)

A Tool caller with `whole_line == 0` runs the native region-aware worker `585DE0`. It changes only nodes whose position the scope selects:

1. If the first member is fixed, the worker converts every member of the LC to a variable profile, creating only missing endpoint node chains and keeping existing raw endpoint words and suffixes.
2. For each SC, the point/SC Any/All query (section 5) decides whether the span participates. In each original parameter gap of a participating span, the worker inserts width samples at refined length/256 steps, compares the right parameter before the Float32 store, interpolates from already-rounded live neighbors, and allocates lowest-free Scale slots. Duplicate parameters stay in their saved order.
3. All five modes rewrite the accepted nodes with the formulas of section 4.2. The worker tracks the maximum of the rewritten Float32 values only. When that maximum $M$ exceeds 5, it normalizes the entire LC, including nodes outside the scope and empty profiles.

Nodes publish before the endpoint rebuild and the full cache rebuild. Stored node parameters may be nondecreasing: the stored-profile renderer consumes every same-$t$ linear node, and a quadratic span selects the last equal-$t$ left node.

### 4.4 Width-pool allocation and live H

Node allocation follows the native runtime pool, not the archived high-water marker. On first use the worker builds the live ID set, takes $H$ from `runtime_vector_high_water[1]` when present (it must be at least the maximum live ID and at least $-1$) or otherwise from the maximum live ID, and sets the cursor to the lowest free ID.

```cpp
int allocate() {                 // native 545180 rule
    const int id = cursor;
    live.insert(id);
    if (cursor == high + 1) { high = cursor; ++cursor; }
    else cursor = lowest_free();
    return id;
}
void release(int id) {           // native 5A15A0 rule
    if (!live.erase(id)) return;
    if (cursor > id) { cursor = id; if (high == id) --high; }
}
```

After a release, live $H$ can remain above the maximum live ID. The worker writes $H$ into the archive header only when the pool changed structurally, and stores it in `runtime_vector_high_water` when the operation performs. Snapshots, Undo, Redo, later commands, and ordinary saves keep that live value; it is never serialized. A freshly decoded file reconstructs $H$ from the maximum live ID at its first structural edit, so reopening a saved file can produce a different allocation sequence from continuing the live document. The same rules apply to the crosspoint pool used by the endpoint rebuild.

## 5. Scope and eligibility

Eligibility uses the saved caches and original curves, not the new widths. The worker collects LC IDs in saved plane and member order and reads each LC's saved LC/MC gates immediately before editing it. An earlier LC's rebuild can therefore enlarge a later peer's cached gate and make that peer eligible. Eligibility does not compare old and new values: an eligible LC performs and records history even when no width changes.

| Scope | Selection rule |
|---|---|
| Full frame (`execute_line_volume`, or bounds equal to the owner frame) | An LC whose saved bounds overlap the raw frame `[0, 16W) x [0, 16H)` and at least one of whose members' saved center rectangle overlaps it |
| Rectangle | Point/SC/MC/LC Any/All query (native `5C7A00`/`5C7E70`/`5C7F00`) against the raw rectangle, with saved gates read raw |
| Mask | The mask binds its whole active-bit extent first and then intersects the clip; it never rescans only the clip. Mask samples accumulate Float32 $t$ without clamping; width-node positions clamp to the endpoints. Quadratic roots are filtered as binary64 intervals before the Float32 store and keep duplicate roots and order |
| Marked MCs (menu) | Any LC containing a Model with flag `0x10000`, independently of saved LC/MC caches; section 6 |

Coordinates of the rectangle and mask are owner pixels at 16 raw units per pixel. A same-DPI mapper uses the target plane DPI over the owner DPI; a mask's scale is the owner DPI over the mask DPI times 16.

## 6. Native menu routing

`execute_line_volume_menu` snapshots the application flags and the active owner's vector-indication latch. When `vector_indication` is absent, the router reads the persisted owner `Common.flags[3]`; an explicit value overrides it. The latch is independent of plane edit markers and of Model flags, and the menu does not clear it.

| Condition | Mode |
|---|---|
| `application_flags & 1` | `settings.whole_line` chooses direct or per-node, with the ordinary scope query |
| otherwise, indication set | Marked-MC mode; `application_flags & 0x20` selects the direct rewrite |
| otherwise, flag `0x20` | Direct rewrite with the selection scope |
| otherwise, active selection | Handled with no work |
| otherwise, Cleared selection | Direct rewrite of the full frame |

The selection scope comes from the saved carrier. States 1 and 2 read the saved bounding box, including FullPlane, without changing it into the frame. States 3 and 4 bind the original immutable mask carrier with a carrier-local clip, scale 16, and offset `(reference_origin - target_owner_origin) * 16`. A Cleared selection uses the carrier's physical dimensions and origin, including a moved or expanded carrier; `reference_bounds` and `reference_origin` override them.

In marked mode the direct path rewrites the whole LC, including unmarked members. The per-node path leaves the native query unconfigured with raw bounding box 0, still gates each marked Model's saved center against that zero box, and rewrites only marked Model profiles without insertion or sampling. A first fixed Model converts the entire LC before these gates. An LC admitted by the gate rebuilds caches, performs, and records history even when no width changes.

Signed 32-bit raw and origin arithmetic is checked, and immutable carrier ownership plus setup and mutation work use checked cumulative counters. Errors and cancellation preserve content, live $H$, selection, and prior history.

## 7. Endpoint rebuild and persistent caches

After an LC's widths publish, the worker rebuilds its endpoint descriptors with the native engine (`5B7D70` driver over `5B6E90` and `5B4E30`):

- The driver visits the logical start, then every logical end in member order, including repeated vertices of closed chains, and then the retained first and tail descriptors.
- At each vertex, `5B6E90` gathers same-plane saved adjacency, sorts it by angle (a later duplicate angle replaces an earlier one), applies the degree 0/1/2 rules, and writes slot A then slot B. Corners with distinct endpoint widths use `5B5290`: Float32 guards and spills, thresholds 185/210/330, physical-side markers 4/8, and modes 0/2/3/4. Automatic corners do not set retention bits.
- A retained descriptor uses `5B4E30`: endpoint minus the raw SC control, existing kind-1 sampling or conversion to kind 3, and live aliases for a same-CP companion.
- New CPs are zero-initialized; reused descriptors keep inactive fields and raw suffixes. Releasing a non-null CP clears its retention bit; a null CP leaves flags unchanged. Deleting a CP shared by another Model rejects the whole candidate instead of publishing a dangling reference.

Cache updates follow native timing. The edited LC receives a full `59B840(1)` rebuild: each member's center rectangle (scalars 0..3) covers its endpoints, plus controls for quadratic Models, and its stroke rectangle (scalars 4..7) inflates the center by `trunc(half_width * scale)`, where `scale` is 1 for a fixed Model and the largest finite node value otherwise. A neighbor LC touched by a shared endpoint updates only the affected SC's Model cache by the incremental `59E460` union, which inflates by `trunc(width * maximum) + 1`; its Line bounds are not refreshed.

## 8. Dirty rectangle, cancellation, and history

The dirty rectangle follows the native per-plane runner `5866C0`. For each selected plane, the worker unions the raw old and new bounds of its eligible Lines. Each plane rectangle becomes a pixel rectangle by truncating every edge divided by 16 and adding one to right and bottom, and the result is the union of those rectangles. A selected plane with no eligible Line contributes the native origin rectangle `{0, 0, 1, 1}` when another sibling performs. `changed_pixels` stays zero on the vector path.

`apply_line_volume` stages the complete edit in a private copy and assigns it to the supplied `DocumentData` only after every Line, pool, cache rebuild, and archive encoding succeed. A stop request yields `cancelled` with no change; an admission or arithmetic failure yields `handled = false` with an error string and no change. The `execute_*` adapters require settled document sessions (no active floating selection, floating transform, Frame Move, or Vanishing Point Move) and commit history only when the result performs.

The stale-candidate guards of Consecutive Fill, Stamp, and floating Transform compare `runtime_vector_high_water` together with the archive bytes, so a metadata-only change during preparation also invalidates their pending publication.

## 9. Command line

```sh
build/macos-arm64/paintman_process input.cel wider.cel line-width --width-type add --px 2
build/macos-arm64/paintman_process input.cel thinner.cel line-width --width-type sub --mm 0.1 --layer 0 --plane 1
build/macos-arm64/paintman_process input.cel nodes.cel line-width --width-type mult --width-factor 1.2 \
  --width-whole 0 --width-rect 10 10 40 20
build/macos-arm64/paintman_process input.cel marked.cel line-width --width-type const --px 3 \
  --width-menu-flags 0 --width-vector-indication 1 --selection 0 0 64 64
```

`--width-type` takes `add`, `sub`, `mult`, `div`, or `const`. `--px` or `--mm` sets the amount for Add, Sub, and Const; `--width-factor` sets the factor for Mult and Div. `--width-whole 0|1` sets the Tool WholeLine value; `--width-rect x y width height` gives an owner-pixel scope. Without scope options the command keeps the full-frame direct behavior of `execute_line_volume`.

`--selection x y width height` or `--selection-all` (document pixels), `--width-menu-flags uint32`, and `--width-vector-indication 0|1` route through `execute_line_volume_menu`. Without the latch option the command follows the saved owner `flags[3]`. Combined with menu flags, `--width-rect` stays owner-local by binding the reference origin explicitly. A selection together with `--width-rect` is rejected as conflicting scope input.

Invalid types, conflicting options, negative sizes, raw-coordinate overflow, and negative or nonfinite values fail before the destination is published. The JSON summary reports `performed`, `history_recorded`, and `changed_pixels`. For raster owners the same command runs the existing Add/Sub raster kernel.

## 10. Limitations and non-goals

- Canvas passes completed LVOL ranges to the vector width worker on admitted targets. The Qt gesture test edits two stored Lines with Const width, then checks Undo and Redo. The native progress window remains outside this implementation.
- The drawing worker requires each vector plane to have 16 times its owner’s DPI. Interactive Stylos width reads the selection at release. A masked range binds the Temp bitmap to the active owner using its actual DPI and translated origin. An unselected axis-aligned rectangle adds the same saved-position difference before converting its edges to raw child units. See the [coordinate contract](vector-coordinate-topology-contract.md#selection-and-gesture-carriers).
- Deleting a CP shared across Models rejects instead of reproducing a native dangling state.
- Native application flags, the selection state, and the vector-indication latch are inputs to the menu router; the rebuild does not observe them from a live host.

### Stylos platform arithmetic

For an ordinary DGA drawing, `line-width --stylos-platform win32|mac-i386` selects the native width arithmetic. The macOS canvas uses the i386 profile. The Mac worker at `4A9730` converts millimetres by dividing the DPI-scaled length by 25.4, then converts half the result to child units. For whole variable-width lines, `4A9030` rounds the increment divided by the LC half-width to binary32 before updating each node. The Win32 worker at `588390 → 587270` retains the quotient until the node store. With half-width 24, node scale 0.5 and a one-pixel addition, Win32 writes `0x3F555555` and Mac writes `0x3F555556`.

For a partial edit, Mac `4A92A0` rounds a candidate parameter before comparing it with the next existing node. `1451A0` also rounds each interpolation step to binary32. Region membership uses the integer point from the platform's curve evaluator. A width key close to a pixel boundary can fall on different rows on Win32 and Mac. [Drawing width contracts](../tests/vector_width_region_contracts.cpp)

## 11. Validation and evidence

On a production DGA with 141,242 base records, a 17 × 17 px scope selected two lines in the active drawing child. Setting their width to 7 px changed each stored raw half-width from about 9.448819 to 56. Both changes survived save and reopen. The edit changed 2,487 full-page pixels. With per-child VecDraw history, Undo and Redo restored all six owner pools byte for byte and preserved a live owner rename. Undo differed from the original at four pixels and Redo differed from the edited image at fourteen. All residuals fell outside the 17 × 17 px tool rectangle and changed an eight-bit channel by one. Restoring only the child’s LC order removed both image differences. The Windows tool finalizer `0x588CC0` calls `0x588860`, whose nonempty Vert-Line branch binds the plane and its raw damage at `0x44DB70`. The Mac i386 path is `0x4AD9E0 → 0x4ACFE0 → 0x3F8CD0`. A second scope on the same page changed 1,709 pixels across children 23 and 26. Undo and Redo restored both six-pool archives and both full-page images. The image comparisons use the rebuild renderer.

The LineVolume, vector edit profile, vector probe, vector width region, stored Line, Shape/Ruler render, and production CLI suites cover all five modes across the five owner families and four Line aliases at depths 32 and 64: literal Float32 results, normalization with node creation in sparse pools, per-node insertion, duplicate parameters, unequal-width corner CPs, dynamic peer eligibility, closed seam vertices, retained-descriptor aliases, full versus incremental cache ordering, every menu routing row and selection state, marked Face skipping, complete CEL save/reopen, Undo/Redo, runtime $H$, and atomic failure and cancellation. CLI tests run the real executable as a subprocess and protect source and destination bytes. These are macOS functional checks built from constructed fixtures and source-derived arithmetic; they are not original PaintMan runtime or pixel goldens.

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^paintman_(line_volume|vector_edit_profile|vector_probe|vector_width_region|vector_stored_line|vector_document_geometry_process_cli)_contracts$'
```

Native evidence is in linewidth operation and PaintMan Win32vector width path `5861F0`, region worker `585DE0`/`584580`, direct Add/Sub `5850D0`, Const `5B6080`, normalization `5B60E0`, first-fixed conversion `5B5F00`, sampling `591CD0`/`5927B0`, scope queries `5C7A00`/`5C7E70`/`5C7F00` and mask binding `5C76E0`, saved nodes `5A6C70`/`5A7080`, endpoint rebuild `5B7D70`, `5B6E90`, `5B5290`, and `5B4E30`, caches `59B840`, `59E5E0`, and `59E460`, per-plane dirty runner `5866C0`, menu routing `66DEE0` and `66DE50`, owner latch propagation `62DD70`/`645170`, and width-pool allocation `545180` and release `5A15A0`. The implementation is in `include/retas/line_volume.hpp`, `src/tools/line_volume.cpp`, `src/vector/vector_edit_profile.cpp`, `src/vector/geometry/vector_probe.cpp`, `src/document/vector_document_geometry.cpp`, and `src/cli/process.cpp`.
