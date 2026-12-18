# Stored Vector Owner Rendering Contract

## 1. Scope & Ownership

This contract covers drawing persistent Line owners (Line `0x22100000`, Vert-Line `0x24400000`, Temp `0x20000200`), Ruler (`0x40004000`), and Shape (`0x40002000`) owners from their archived CEL bytes. The decoders read the owner's `specific` archive and its plane lists, project drawable Lines and Faces into transient geometry, and hand that geometry to the shared vector renderer. The renderer returns a transient owner raster that `DocumentData` places at the owner's translation during composition.

Rendering never changes the archive. Derived pixels are not assigned to `Plane::raster`, and save/reopen regenerates them from the archive. The raster SHAP tool, which draws transient Shape outlines into raster planes, is a separate path; Paint/Select Faces are covered by the [Vector Paint Contract](vector-paint-contract.md), and owner geometry changes by the [Document Geometry Contract](document-geometry-contract.md).

```text
CEL owner + planes
      |
decode extension archive (base pools, Face pools, extension pool, Border)
      |
admit the whole owner: every sibling, hidden planes, Border, intrusive lists
      |
project borrowed Lines (stored endpoint profiles) and first Region Faces
      |
build per-plane command lists in saved forward member order
      |
drop invisible planes (source reservation moves to a visible survivor)
      |
renderer: planes reverse -> per physical block -> commands -> flush -> resolve
      |
transient owner raster -> owner XY -> document composite
```

## 2. Data Layout & Memory

### 2.1 Extension archive

```cpp
struct VectorArchiveRuler {
    std::int32_t line{-1};          // negative: nullable pointer sentinel
    std::uint32_t flags{};
    std::int32_t x{}, y{}, length_20{}, length_24{};
    std::uint32_t angle_bits{};     // raw Float32
    std::int32_t field_2c{}, length_30{}, length_34{};
};
struct VectorArchiveShape {
    std::int32_t line{-1}, region{-1}; // ordinary pointers, not ownership
    std::uint32_t flags{};
    std::int32_t x{}, y{}, length_24{}, length_28{};
    std::uint32_t angle_bits{};
    std::int32_t field_30{};
};
struct VectorRulerArchive { VectorLineArchive base; std::int32_t high_water{-1};
    std::vector<VectorPoolRecord<VectorArchiveRuler>> rulers; Bytes header_suffix, body_suffix; };
struct VectorShapeArchive { VectorPaintArchive paint; std::int32_t high_water{-1};
    std::vector<VectorPoolRecord<VectorArchiveShape>> shapes; Bytes header_suffix, body_suffix; };

VectorRulerArchive decode_vector_ruler_archive(const Layer&);
Bytes encode_vector_ruler_archive(const VectorRulerArchive&);
VectorShapeArchive decode_vector_shape_archive(const Layer&);
Bytes encode_vector_shape_archive(const VectorShapeArchive&);
VectorExtensionPlaneReferences vector_extension_plane_references(const Plane&);
```

The Ruler owner wire order is BaseHeader, RulerHeader, BaseBody, RulerBody, owner suffix. The Shape core order is BaseHeader, FaceHeader, ShapeHeader, BaseBody, FaceBody, ShapeBody, core suffix, followed by the complete separate Border and the owner suffix. Each extension body holds one framed sparse pool. A Ruler leaf has 40 known bytes and a Shape leaf 36, each followed by a retained suffix.

The writers are lossless. They keep full flags, raw angle bits, every negative nullable sentinel, sparse identities (including an `INT_MAX` high-water mark, without allocating holes), record order, and every suffix. Native canonical save masks Ruler flags with `00F0FFFF` and Shape flags with `0000FFFF`; these typed writers intentionally do not apply those masks. The codecs check section lengths and signed record and reference counts. Writers check the combined base and extension envelope before encoding.

Combined Ruler planes (`0x40000001`) carry nested vertex/Model and Line lists plus a Ruler list. Combined Shape planes (`0x40000002`) carry nested Border vertex/Model/Region lists, Line lists, Paint Face/Gradation/Texture lists, and a Shape list. `vector_extension_plane_references()` extracts those lists only; suffix bytes stay in `Plane::specific`.

### 2.2 Projected geometry

```cpp
struct VectorEndpointProfile {
    std::uint32_t first_kind{}, second_kind{};
    VectorPoint point0, control0, middle, control1, point2;
    float first_trim{}, second_trim{};
};
struct VectorSpanProfiles { std::optional<VectorEndpointProfile> start, end; };

struct VectorRulerCommand {
    std::int32_t stroke{-1}, center_x{}, center_y{}, radius{}; // stroke < 0: circle
    VectorBounds gate;              // native outer Ruler gate
};
struct VectorRulerPlaneGeometry {
    std::uint64_t color{};          // child Common.color
    VectorLineGeometry lines;
    std::map<std::int32_t, VectorBounds> model_bounds; // saved MC stroke gates
    std::vector<VectorRulerCommand> commands;          // forward member order
    std::uint64_t reserved_storage{};
    std::vector<VectorSpanProfiles> line_profiles;     // empty: all NULL
};

struct VectorShapeCommand {
    std::int32_t stroke{-1}, face{-1}; // local indices; negative is NULL
    VectorBounds gate;                 // Line bounds if present, else Region bounds
};
struct VectorShapeTextureRecipe {
    std::uint32_t flags{};
    std::int32_t origin_x{}, origin_y{};
    std::uint32_t scale_x_bits{}, scale_y_bits{}, rotation_bits{}, shear_x_bits{};
    std::shared_ptr<const Bytes> leaf; // complete raw Texture leaf, not decoded
    std::size_t image_prefix_size{};
};
struct VectorShapeFaceGeometry {
    VectorFaceGeometry geometry;
    VectorBounds region_bounds;        // equals loop_bounds[geometry.outer_loop]
    std::vector<VectorBounds> model_bounds, loop_bounds; // saved inner gates
    std::shared_ptr<const VectorShapeTextureRecipe> texture_recipe;
};
struct VectorShapePlaneGeometry {
    VectorLineGeometry lines;
    std::map<std::int32_t, VectorBounds> model_bounds;
    std::vector<std::shared_ptr<const VectorShapeFaceGeometry>> faces;
    std::vector<VectorShapeCommand> commands; // saved forward member order
    std::uint64_t reserved_storage{};
    std::vector<VectorSpanProfiles> line_profiles;
};

std::vector<VectorRulerPlaneGeometry> decode_vector_ruler_geometries(const Layer&);
std::vector<VectorShapePlaneGeometry> decode_vector_shape_geometries(const Layer&);
// can_render_*, render_*, and *_pixel exist for both owner kinds.
```

A plane geometry owns its projected Lines, Faces, gates, and profile sidecar. Commands borrow strokes and Faces by local index; repeated references to one Line reuse its projection while each command still draws. `line_profiles` is either empty (all descriptors NULL) or holds exactly one entry per projected span in forward stroke/span order, regardless of the order in which planes and commands are drawn. `texture_recipe` is an alternative to an already decoded `geometry.texture`.

`VectorRulerPlaneGeometry::line_profiles`, `VectorShapePlaneGeometry::line_profiles`, and `VectorShapeFaceGeometry::texture_recipe` change the C++ layout of these structs; external consumers must rebuild. The native file format and version do not change.

## 3. Execution & State Machine

### 3.1 Owner admission

The decoders validate the complete owner before visibility filtering. For Line, Vert-Line, and Temp owners, and for Paint owners, a once-per-owner check first compares every live Vertex's nonnegative adjacency set with all SC endpoint references in the complete shared base archive (including empty Line lists, hidden siblings, and the Border); a nonreciprocal claim makes the owner unrendered while the codec keeps its bytes. Vertex, Model, Line, Region, Face, Gradation, Texture, and extension identities form separate intrusive domains across every ordinary and combined sibling, hidden planes, and the separate Shape Border. Competing, dead, or locally duplicated list identities reject. Ruler `line` and Shape `line`/`region` fields are ordinary pointers that several extension records may share.

Ordinary Line and Paint companions inside a Ruler or Shape owner participate in ownership but have no draw pass of their own. Only the extension records produce commands.

`DocumentData` uses one prepared owner for `has_unrendered_content`, full 32/64-bit composition, and `composite_pixel`. The owner must use the document DPI, depth 32 or 64, opacity 100 with mode 1, and a zero typed position. Child Common metadata contributes visibility (and color for Ruler); child raster dimensions, depth, DPI, XY, and opacity are not read on these normal-cache paths. The first hidden plane's source reservation transfers to the visible scene. Owner XY is applied once, with wide clipping, after the owner raster is produced.

An owner outside the supported domain stays unrendered and keeps its source bytes and saved preview. Color edits, Undo, and Redo derive new pixels from the archive.

### 3.2 Ruler draw order

```text
for plane in saved planes, reversed:
    for physical 256x256 block:
        material = plane Common.color
        for command in forward member order:          # 1x and 2x
            if command is a Line and its outer gate hits the block:
                material = that Line's color          # even with no spans
                draw spans that pass their MC gates
            if command is a circle and its gate hits the block:
                draw sampled circle with current material
    2x: flush the plane's scratch into the companion once
resolve the companion once for the owner
```

Material changes happen whenever a Line's outer gate intersects the block, even when the Line has no spans or its MC gates suppress every span. Later circles inherit that material; a gate miss leaves it unchanged. Alpha-zero writes are not skipped. Material resets at the next physical block. Non-circle commands require a live Line. A circle (flags bit 4) ignores its nullable Line and all inactive angle and extra parameters, so an ignored Line need not satisfy the Line projection rules.

The separate [CEL print consumer](text-font-backend-contract.md#pure-text-cel-print-image) now admits Ruler32/64 with finite positive owner DPI within cache context bounds under the same combined-child/Line-companion certificate and a private normal2 cache. Hidden owners print, child visibility remains, and only Ruler extension commands draw. At matching DPI, owner raw XY and density or opaque mode2 apply once through the typed32 print terminal; typed owner position is ignored, mode4 continues below, and Adjust maps once. Each logical cache block retains fresh-load white A0 backing and padding for opaque present-sample table arithmetic; null caches skip after full admission. LAYP-on, minimum-width/style and original dynamic-cache history remain separate; exact2/4/8x follows the linked higher-DPI print profile. Static anchors, independent paper literals, actual QImage checks and validation commands are in the linked print contract. Cost preparation directly borrows source geometry with cancellation and cumulative storage/work seeds, including empty batches; render preparation, blank initialization and outer visits share the same print ledger.

The explicit Qt [LightTable source profile](light-table-render-contract.md#ruler-reference-caches) also admits Ruler32/64/document DPI/effective-density0..100/modes1..5 with shared preparation costs and cancellation. Its private normal2 cache retains fresh white A0 blocks before the native typed normal/copy terminal. Ruler remains excluded from root counting while consuming the Text-triggered global copy flag, including A0 overwrites. Raw owner XY and one Adjust lookup precede the whole source's final copy/straight decision and later row/set opacity. The legacy None route and model/UI default remain independent.

### 3.3 Shape draw order

```text
for plane in saved planes, reversed:
    for command in members (1x: reversed, 2x: forward):
        skip unless the command gate intersects the physical block
        draw the borrowed Line          -> 2x: flush into companion
        draw the first Region Face      -> 2x: flush into companion
resolve the companion once for the owner
```

The command gate is the Line's saved bounds when a Line is present and the Region's saved bounds otherwise, tested as a nonempty intersection with the physical block. Each command draws its Line and then only the first Face of its Region. An empty Region Face list is a no-op; a negative first Face, or a command whose Line and Region are both NULL, rejects. At 1x the flush is a no-op, and both the Line and the Face compose under prior alpha, including the native mixed 64-bit low-byte narrowing. At 2x each Line and each Face flushes separately into the shared companion before the single owner resolve. Line and Face fractional writers are different routines.

The separate [CEL print consumer](text-font-backend-contract.md#pure-text-cel-print-image) admits Shape32/64 with finite positive owner DPI within cache context bounds, combined children and all six ownership-only Line/Face companions. It regenerates this certified normal2 cache with saved profiles, gates and solid/gradation/Texture materials, then, at matching DPI, applies raw owner XY, density or opaque mode2 and Adjust once. Hidden owners print; children retain visibility after full admission. Child Common color and raster-only metadata do not select the cache. Fresh white A0 blocks and padding preserve opaque present-sample arithmetic; null caches skip after admission. Cost preparation borrows geometry and accepts cancellation plus exact additive preceding storage/work seeds before material snapshots or Texture decompression, including empty collections. LAYP-on, minimum-width/style and original dynamic-cache/runtime pixels remain separate; exact2/4/8x follows the linked higher-DPI print profile. Static anchors, paper literals and focused validation are in the linked print contract. The same print target may now include the independent forward Frame postpass; it retains content alpha until Frame helpers draw and the final paper finish.

The explicit Qt [LightTable source](light-table-render-contract.md#shape-reference-caches) consumes the same bounded Shape32/64/document-DPI normal2 cache at owner effective-density0..100/modes1..5, with complete hidden admission, deferred materials and shared preceding costs. Shape participates in root counting even with empty/null caches. The typed cache consumes the resulting copy flag, including fresh white A0 samples, after one Adjust lookup; source straight finish precedes row opacity. None/model/UI defaults retain their separate routes.

### 3.4 Line owners

Line, Vert-Line, and Temp owners use a private stored-Line source (`StoredLinePlane`) that holds the projected strokes, the saved Line (LC) and Model (MC) bounds, the flat profile sidecar, the source reservation, and the plane's `Common.color`. The decoder validates all six pools and every ordinary and vertex-line sibling (`0x21110001`, `0x21120001`, `0x21210001`, `0x21220001`) before visibility filtering, keeps saved plane-reference order and suffix bytes, and projects with the stored-profile policy of section 4.3. Repeated wire validation, commands, spans, nodes, and combined storage are bounded before projection.

The following consumers read this source with distinct terminals:

| Consumer | Owners | Material | Sampling |
|---|---|---|---|
| `DocumentData` RGBA composite, `composite_pixel`, legacy CLI/thumbnail fallback | Temp, Line, Vert-Line | Saved LC color and alpha | Normal 2x (the rebuild's bounded normal2 policy) |
| `PreviewScene` normal display cache | Line, Vert-Line | Per-plane Raster8 coverage mask, colored by the plane's `Common.color` | Normal 2x per plane, then one owner normalization |
| Explicit Qt LightTable reference | Line, Vert-Line, Temp, owner32-or64/finite-positive DPI within the reference context certificate/effective-density0..100/modes1..5 | Saved LC color and alpha, then source root copy/straight and later row opacity | Document-sized Normal1/AA2 redraw; four Pure/Vert aliases |
| CEL print ordinary Line/Vert-Line | Line, Vert-Line, owner32/64, finite positive owner DPI within cache context bounds | BYTE normalized Common cache; WORD source8 default skip retains fresh white/A0; outer typed32/64→32 | Bounded normal2 regeneration; native print consumes settings-selected normal1/2 |
| CEL print Temp32/64 | Temp, owner32/64, finite positive owner DPI within cache context bounds, four Pure/Vert aliases | Saved LC at actual cache precision, then outer typed32/64→32 transfer; no cache normalization | Native normal1, reverse LC, no AA2 companion; higher-DPI color cache skips |
| `DocumentData` mixed Paint composite | Paint, Select | Saved LC color and alpha, sharing one AA2 scratch with the Faces | See the [Vector Paint Contract](vector-paint-contract.md#mixed-line-and-face-composition) |

The RGBA renderer draws planes in reverse saved order; within a plane, it traverses LC in reverse at 1x and forward at 2x, and flushes the companion once per plane, including the zero-alpha overwrite behavior at 2x. Both LC and MC use the original raw four-comparison gates, so collapsed in-block rectangles are admitted. No Ruler circle or color inheritance applies. Hidden sources are fully admitted before they are removed, and the source reservation moves to a visible survivor. When 32-bit admission succeeds but the 64-bit target budget fails, full 64-bit composition throws `length_error` instead of silently omitting the owner. Native image and CEL preview output for these owners use a different request-driven path; see the [Native Image Output Contract](native-image-output-contract.md).

The formal display cache is limited to owners with `Common.depth` 32 or 64, opacity 100 with mode 1, finite positive owner DPI within the cache context bounds, and canonical vertex-line planes `0x21210001` and `0x21220001`. Native cache dimensions follow the owner's archived `Common.depth`; child width, height, depth, DPI, XY, and opacity do not size the cache or change material alpha, while child visibility and `Common.color` RGB do. An actual64 formal cache retains native Raster8-to-WORD no-write and remains white/A0. In ordinary display without a floating overlay, reference source or MotionCheck, a nonmatching owner DPI completes cache preparation before a source1-only/default transfer skip; lower content remains visible. See the [display DPI contract](vector-coordinate-topology-contract.md#display-and-image-consumers). The scene validates every hidden sibling and charges wire bytes times plane count, cumulative storage and work (including previously generated cache snapshots), and a second preparation allowance before building masks, then feeds the actual-depth cache into the main Preview stage once with owner XY applied once. The cache is an immutable snapshot; full and damage updates use the same kernels.

The [CEL print consumer](text-font-backend-contract.md#pure-text-cel-print-image) also consumes this ordinary Line/Vert-Line cache at owner32/64 with finite positive owner DPI within cache context bounds and exact Vert siblings. BYTE targets retain Common color; fresh WORD targets skip the native Raster8 transfer and remain white/A0. Full hidden-graph and source reservations precede visibility filtering. In the same-DPI terminal, raw owner XY and density are applied once by the outer General32 transfer; mode2 forces opaque100% while mode4 keeps lower owners. A missing runtime owner cache skips. The rebuild privately generates bounded normal2; native printing consumes its existing settings-selected normal1/2 cache. Ordinary-Line Pure siblings and LAYP-on retain independent profiles. Temp32/64 separately uses the actual-depth normal1 LC cache for all four Pure/Vert aliases: reverse children/LC, no Common-mask normalization, source-alpha0 preservation, then the same outer typed transfer. App-global minimum-width/style remains disabled. For same-DPI caches, the print Adjust planner maps each resolved ordinary Line/Temp cache once at the outer typed terminal. Its private cache emulates complete-load first refresh, materializing every logical tile with transparent-white backing and full padding without changing existing ink or Optimizing. Mode2 with any nonnull table, including identity, uses the present-sample terminal even at blank logical samples; a null cache skips first. This fresh policy does not reproduce later original partial-refresh edge history. General opaque uses its real raster tile topology. Paint/Select owner32/64 with finite positive owner DPI within cache context bounds is also admitted with its certified AA2 LC/Face cache, saved materials, one outer density/XY transfer and complete hidden-graph admission; at matching DPI all modes consume Adjust once, and fresh private caches retain transparent-white backing in every logical block for opaque present-sample arithmetic. The linked contract retains the original dynamic-cache boundary.

The explicit Qt [LightTable Temp source](light-table-render-contract.md#temp-reference-redraw) uses the independent `62F4A0` document-sized redraw, bounded to normal1/owner32-or64/finite-positive DPI within the reference context certificate/effective-density0..100/modes1..5. Raw owner XY enters its geometry context and the outer terminal receives XY0, so owner dimensions do not clip in-page LC. Complete hidden graphs and shared costs precede visibility filtering; absent runtime carriers reject safely instead of borrowing print null-cache skipping. Root copy, fresh white A0, single Adjust lookup, whole-source straight and later row opacity retain their independent stages. The [quality overload](light-table-render-contract.md#explicit-direct-vector-quality) also selects AA2 for the direct redraw; default overloads retain Normal1. The same [reference redraw](light-table-render-contract.md#ordinary-line-reference-redraw) applies to ordinary Line/Vert-Line with all four Pure/Vert aliases; their LC material is independent of the Common/Raster8 display-cache consumer.

The explicit Qt [Paint/Select reference](light-table-render-contract.md#paint-and-select-reference-redraw) uses document-sized normal1 scratch with reverse LC and forward all Faces composing directly, independently of the ordinary AA2 cache. The explicit quality overload also selects AA2 target redraw with the same deferred reference preparation. It shares full hidden/material/query admission and deferred Texture preparation even for Face-only owners; root copy, resolved Adjust, source finish and later rows follow the source contract.

The shared [reference owner terminal](light-table-render-contract.md#vector-reference-owner-density-and-modes) applies effective density0..100 and numeric modes1..5 once after resolve/Adjust. Owner2 forces opaque100 and ignores root copy only at the leaf; modes1/3/4/5 retain normal child-mode1 transfer. Global copy/straight, complete density0 admission, Paint212 density100 override and later row opacity retain their separate roles.

The [depth64 direct source](light-table-render-contract.md#direct-reference-owners-with-depth64) redraws Line/Vert-Line/Temp/Paint/Select owner32/64 into actual target32 in either quality. Material high BYTEs and the typed leaf follow that target, independently of saved child depth or the old carrier backing. Target32 costs, hidden admission, scalar/Adjust/root/row behavior remain shared; Ruler/Shape use their distinct actual-depth stored-cache certificate; Direct-owner mixed DPI follows the linked geometry/material certificates.

The [stored cache64 reference](light-table-render-contract.md#stored-reference-caches-with-depth64) admits Ruler/Shape32/64 and preserves actual WORD material/flush/resolve before a single64DE10 transfer to target32. A32768 at owner50 gives A63, unlike BYTE A128→A64. Eight-byte backing and fresh white A0 share cumulative preparation costs; normal copy/opaque, null skipping, root finish and later rows retain separate roles. Other consumers and mixed DPI keep their own certificates.

The [translated Paint/Select reference](light-table-render-contract.md#translated-paint-and-select-material-queries) recovers global target material queries through the native nonzeroXY affine context. Its gradient phase and Texture matrix order differ from owner-local stored-cache sampling. Ruler/Shape continue to sample their local cache before the outer XY transfer; Line/Vert/Temp solid placement remains equivalent.

The [Ruler/Shape WORD print consumer](text-font-backend-contract.md#cel-word-caches-for-ruler-and-shape) also uses actual32/64 normal2 caches, then a noncopy transfer to target32 and raw white-paper finish. WORD A32768/owner50 gives paper192 rather than BYTE191. Hidden content owners, null skipping, one Adjust lookup, eight-byte shared costs and retained alpha through Frame follow the print contract; LightTable root copy/straight is not reused.

### 3.5 Failure

Admission completes all graph, numeric, storage, and work checks before allocating the output. Unsupported structure throws `invalid_argument`, exhausted limits throw `length_error`, and cancellation throws before publication. The Document adapter converts these failures into unrendered content; production image export then refuses rather than export a partial composite.

## 4. Algorithms & Math

### 4.1 Gates

Three gate policies coexist and are intentionally different:

| Gate | Source | Test |
|---|---|---|
| Ruler and Shape command outer gate | Ruler: Line `archived_bounds`, or the circle box; Shape: Line or Region saved bounds | Nonempty `RCRect`-style intersection with the physical block |
| Line and Model walker gate | Line `archived_bounds` (LC) and Model scalars 4..7 (MC stroke rectangle) | Original four-comparison predicate, which admits collapsed or inverted in-block rectangles |
| Shape Face inner gates | Region top gate, Loop bounds, Model center bounds (scalars 0..3) | Region: nonempty intersection; Loop and Model: four-comparison emission gates plus the saved original-span predicate |

The circle outer gate is exactly `[x - r, y - r, x + r, y + r]` with the original integer radius, without `+1` inflation; integer overflow rejects. The renderer reads saved gates and never rebuilds them. A saved far MC gate suppresses only the Line; a saved far LC gate suppresses both the Line and, for Shape, its Face.

### 4.2 Ruler sampled circle

The renderer samples the circle with Float32 radius $r$:

$$
N = 2\left\lfloor \frac{\mathrm{f32}(r)}{16}\right\rfloor + 4,\qquad
\Delta = \mathrm{f32}\!\left(\frac{360}{N}\right),\qquad i = 0, 1, \dots, N.
$$

Each angle converts to radians with the native Float32 constant. The cosine product is formed in binary64 before `floor`; the sine product is stored to Float32 before `floor`. Admission limits the radius to 65,536 raw units and bounds the center coordinates; in that range the native post-floor cosine stored as Float32 is exact. The samples go through the ordinary Line point router, polygon scan converter, inclusive-edge cleanup, and attenuating fractional writer; they are not replaced by ideal disk coverage. When routing produces no points, the whole scratch block is filled only if the center lies inside the original physical raw clip, including the AA2 right/bottom `+8`. This is neither the Line nearest-point fallback nor an ideal containment test.

### 4.3 Stored Line projection

Two stored policies exist. Line, Vert-Line, and Temp owners and the Line siblings of Paint/Select owners use the **native stored** policy; Shape Lines and non-circle Ruler Lines use the stricter **stored-profile** policy. Both read saved descriptors without running edit-time reconstruction. The default ordinary projection and the public fresh endpoint-profile admission keep their stricter domains: the public `decode_vector_line_geometry()` projects isolated open chains from pure-line planes and validated vertex-line aliases `0x21210001` and `0x21220001`, without saved descriptors, closed chains, or retained flags.

**Model class.** The native stored policy consumes only `raw.flags & 3`: bit 0 selects linear, bit 1 selects fixed width, and every other bit (retention `0x10`/`0x20`, side bits `0x4`/`0x8`, marks) is ignored. The stored-profile policy uses `raw.flags & ~0x30`, which must be 0 through 3, so retention bits are admitted and other unknown bits such as `0x4`, `0x8`, or `0x40` reject. Raw archive flags stay full DWORDs. A linear span's control is inactive: the transient carrier normalizes it to the start point, and the archive keeps the raw words.

**Topology.** Under the native stored policy, a Line projects from locally connected Model chains: open or closed, with Vertices that may be shared across Models when the stored adjacency is reciprocal. Under the stored-profile policy, a Line projects from an isolated connected Model chain that is identity-open, or identity-closed when only the final endpoint repeats the first vertex identity, with at least two subcurves; every vertex of a closed chain has exactly two globally live incidences from the same Model, and cross-Model attachments reject. Raw endpoints and consumed controls are bounded to $\pm134{,}217{,}727$; coincident-coordinate endpoints are refused by core admission.

**Width.** A variable-width span that has a descriptor, retention bits, or a closed chain needs at least two effective width nodes per subcurve. The loader stores effective parameters 0 and 1 for the first and last nodes while the raw endpoint parameter words, including NaN, stay in the archive. Interior parameters must be finite and nondecreasing; equal parameters keep their saved order. A linear span consumes every node at the same $t$, and a quadratic span selects the last equal-$t$ left node at the first right node with $t$ greater than the sample (native `5A7080`). Scales and widths must be nonnegative and bounded. The fresh and open-only projections keep strictly increasing parameters. Quadratic width interpolation divides the weighted scale numerator before multiplying by the half-width $H$ and stores the result as Float32; this ordering also applies to unprofiled variable rendering. Bounds and deferred-span selection use the original $H \cdot \max(\text{scale})$; the no-point fallback uses the unrounded analytic scale, not the Float32 body width.

**Endpoint descriptors.** Each Model end may carry a saved CrossPoint descriptor reference. Descriptor 0 attaches to the start of the member's first subcurve; descriptor 1 attaches to the end of its last subcurve, within each member occurrence. A signed Line selector changes caps but never descriptor direction or order. A NULL descriptor uses the ordinary round or simple caps chosen by the selector; this holds for closed seams as well, so the seam renders with the native caps and no synthetic join. A non-NULL descriptor always overrides the cap, including kind 0/0.

The descriptor wire is fourteen DWORDs: kinds at words 0 and 1, Float32 trims at words 2 and 3, then signed int32 pairs for `point0` (word 4), `control0` (6), `middle` (8), `control1` (10), and `point2` (12). Projection copies only active fields:

| Kind of a half | Copied fields | Rendered as |
|---|---|---|
| 0 | `point0`, `point2` | Straight cap from `point0` to `point2` |
| 1 | `point0`, `point2`, `middle`, that half's trim | Middle point plus body trim |
| 2 | `point0`, `point2`, that half's control and middle | Sampled quadratic half |
| 3 | `point0`, `point2` | Same points as kind 0 |
| 4 | `point0`, `point2`, `middle` | Middle point |

Unused controls, middles, and trims are canonicalized only in the transient projection; the archive keeps the raw words, including NaN and negative-zero trims. Unknown kinds reject.

**Kind 1 body trim.** An active kind 1 trim must be finite and inside $[0, 1]$; equal or reversed windows and signed zero are valid. After the renderer computes each original body sample's position, tangent $(d_x, d_y)$, and width $H$ at parameter $t$, it keeps the two offset sides independently:

| Side | Point | Kept when |
|---|---|---|
| Forward | $(+d_y H, -d_x H)$ | $\ell_{\text{head,second}} < t < u_{\text{tail,first}}$ |
| Reverse | $(-d_y H, +d_x H)$ | $\ell_{\text{head,first}} < t < u_{\text{tail,second}}$ |

Each bound is active only when the corresponding descriptor half is kind 1; an inactive bound does not filter. No sorting, complement, clamping, curve splitting, or new trim endpoint is introduced. The original body length, subdivision count, Float32 reciprocal, and `f32(i * reciprocal)` parameters stay unchanged, fixed linear spans have no interior samples, and reverse points replay in their original reverse order. When all body samples are removed and the descriptor edges miss the clip, the no-point fallback still queries the original untrimmed curve and can fill the whole block.

**Context.** The renderer uses the normal 1x/2x context with minimum width and profile style scaling disabled. Document composition does not apply the native app-global minimum-width setting, and no Model flag enables it; only the Eraser 1x Circle mask and the Polyline Paint 4x outline mask consume that preference (section 4.6).

### 4.4 Formal Line display cache arithmetic

Each vertex-line plane renders into its own depth-8 coverage mask with a byte sink:

- A full sample writes byte 255, independent of LC alpha and color. Union and overwrite both apply.
- A partial sample with zero source coverage leaves the byte unchanged. The ordinary LC partial flag is 1 for linear and quadratic spans and for endpoint aliases; the effective linear flag is a different descriptor field.
- Same-floor spans advance the physical write pointer as in the RGBA writer.
- The 2x mask resolves four bytes by `sum >> 2`.

The owner accumulates planes in reverse order. For each plane, the mask scales that plane's opaque `Common.color` RGB onto a transparent-white cache with the complement-on-white terminal; after all planes, one PC53 reciprocal/multiply/subtract normalization runs once for the owner. For example, two independently owned masks produce cache RGBA `(85, 1, 170, 191)`, and alpha 75 with raw 185 normalizes to 16 rather than the exact-rational 17.

### 4.5 Shape Faces

The Shape decoder projects only the first Face of each borrowed Region, by explicit identity, without imposing Paint's separate Border membership or same-plane material ownership. Face contours use the structural closure and original member traversal of the [native Face contract](vector-coordinate-topology-contract.md#face-projection-and-rendering), including nonsimple boundaries and internal Line walks; the saved Region, Loop, and Model gates still decide what Shape owners draw. The transient Face class is `(raw.flags & 1) | 2`, the same bit-0 projection that Paint Faces use: only the linear bit selects the span class, retained and other width or endpoint bits neither admit nor reject a Face, and the original controls draw unchanged. Stored Line profile rendering keeps its own Model-class admission in section 4.3. A shared Model can provide both a Line descriptor and the Face's original quadratic curve; descriptor points never replace Face controls.

Materials:

- **Solid (1).** Uses the Face's inline Color64.
- **Gradation (2).** Resolves a live nonnegative Gradation from the owner pool regardless of plane. Positive reverse references must match the Face's material type and identity; negative sentinels and same-Gradation repeats remain; each selected Face needs a reciprocal occurrence. When any Gradation is selected, every live Gradation's stop-identity prefix is scanned first, rejecting negative, dead, repeated, or shared stop identities, because the native loader relinks all chains. Inactive colors, numeric fields, and tails stay raw. Stops must be finite and nondecreasing; ties and positions outside $[0, 1]$ are kept and not reordered.
- **Texture (4).** Resolves a live Texture leaf with the same reverse-reference rule. The decoder moves the raw leaf into a `VectorShapeTextureRecipe` and checks framing, graph, transform, and the dense image header without decompressing. The renderer admits nonempty, fully present, dense canonical 1/32/64-bit images and decodes each unique recipe once per preparation, then builds one immutable sampler. Embedded image DPI is independent of the owner DPI.

Material queries use raw coordinates `q * (16 / mode) + origin * 16`, where `mode` is 1 for normal 1x and 2 for AA2:

| Context | Queried columns |
|---|---|
| Normal 1x | `I .. J-1` |
| AA2 rectangle | `I .. J-1` |
| Ordinary AA2 span | `I .. J`, including a zero-coverage tail before physical-pointer rejection |

A same-floor tail writes the next physical cell while sampling logical column `J`. Admission certifies the same actual row intervals.

Writers differ by material and depth. Full 1x samples compose under prior alpha; full AA2 samples overwrite. Gradient 32-bit full samples take each WORD's high byte; its partial writer keeps the WORD source and runs two RGB passes. Texture 32-bit partial writes use the native single-pass byte writer. Both 64-bit partial writers keep WORD/DWORD arithmetic. Depth-32 scratch converts to and from canonical `byte * 257` only at written samples.

A Face whose routing produces no points fills the block only when the saved Region rectangle covers the full raw clip and the original-span region predicate holds at its center.

### 4.6 One-bit stored Line masks

Private one-bit profiles render a stored Line source into a `BinaryMask` instead of RGBA. All are tool inputs, not Document composition:

| Profile | Context | LC order | Caller |
|---|---|---|---|
| `BitMask` (native `55C020`/`62EFA0`) | depth 1, actual bitmap dimensions/DPI, raw scale `b64(b64(TempDPI/bitmapDPI)*16)`, oversample 1, zero origin; optional captured global minimum width at raw 2.4 (`render_stored_line_circle_mask_4x`) | forward | Polyline Paint outline: 4x owner dimensions and DPI; see the [Vector Tool Output Contract](vector-tool-output-contract.md#4-polyline) |
| `BitCircle1x` (native `62E820`) | depth 1, base scale 16 for a fresh Temp, oversample 1, zero origin, actual Temp dimensions and DPI; optional global minimum width | reverse | Vector Eraser Circle gesture; see the [Vector Eraser Contract](vector-eraser-contract.md#7-1x-circle-stored-line-mask) |
| Square 1x, `render_stored_line_square_mask_1x` (native `5414F0` -> `540B90`) | same context as `BitCircle1x`; fresh hardness-100/spacing-1 Square brush, NULL pressure scalar | forward | Vector Eraser Square gesture; see the [Vector Eraser Contract](vector-eraser-contract.md#8-1x-square-stored-line-mask) |
| `BitMask` forced 9.6, `render_stored_line_circle_eraser_mask_4x` (native `62EFA0`) | the `BitMask` context at 4x owner dimensions and DPI; width floor forced to raw Float32 `0x4119999a` regardless of the global preference | forward | Grouped Region Eraser Circle gesture; see the [Vector Eraser Contract](vector-eraser-contract.md#81-grouped-4x-masks) |
| Square 4x, `render_stored_line_square_eraser_mask_4x` (native `53B9B0` -> `537420`) | depth 1, actual Temp/bitmap raw scale, oversample 1, zero origin, 4x owner dimensions and DPI; pressure scalar 2 clamps the mask half-radius after pressure | forward | Grouped Region Eraser Square gesture; see the [Vector Eraser Contract](vector-eraser-contract.md#81-grouped-4x-masks) |

`BitMask` and `BitCircle1x` are `ContextProfile` values of the RGBA polygon pipeline and use the writer described below. The Square renderers are a separate leaf that stamps SDK `RectFill` squares with black ink along sampled Bresenham paths and clears its clip once, at the actual context scale (16 or 4 when document/owner DPI match); the Eraser and coordinate contracts describe the caller profiles. The polygon-pipeline bit writer overwrites covered bits: an LC whose alpha WORD is 0 clears them, and any nonzero alpha sets them; RGB and alpha magnitude do not matter. It shares polygon generation, scanline fill, and block routing with the RGBA renderer and allocates no RGBA intermediate. The trace clip and the draw clip are separate: the caller's clip comes from the saved LC bounds projected toward zero with `±1`, and drawing inflates it by 2 before intersecting the physical offscreen.

Block materialization follows the SDK. Enumerating a clipped 256x256 block allocates nothing; span and rectangle writes and direct-span cursor moves materialize blocks, including transparent clearing writes and all-zero neighbors reached by the cursor. Low-depth spans include the clip's right column (limited by the offscreen width), so a right endpoint can materialize an adjacent block; RectFill stays exclusive at right and bottom, and equal-Y passes exclude the clip bottom. A routed outline with no points fills the clipped block through RectFill. Dense mask backing and every possible block's metadata are charged before allocation.

### 4.7 Admission costs without output

`stored_line_planes_costs`, `stored_paint_planes_costs`, and `stored_face_planes_costs` (private, `src/vector/render/vector_stored_render_costs.hpp`) run the same preparation as `can_render`/`render` in the normal Color profile (base 16, depth 32/64, 1x or AA2) and return cumulative storage and work, including a caller's previous ledger, without building an output raster. The ordinary Line function prepares stored Lines with the dense whole-frame resolve estimate; the full Paint function prepares sparse Lines, every Face program and recipe, and the union of execution blocks; the Face-only function prepares the Face owner, certifying gradients over the whole raw owner rectangle and snapshotting textures. Stop requests propagate, errors leave the source unchanged, and an empty batch keeps the prior storage. The tool and Eraser adapters use these functions for output admission; see the [Vector Tool Output Contract](vector-tool-output-contract.md#7-output-admission).

## 5. Limitations & Non-Goals

- Public generic contexts are normal same-DPI 1x/2x at depth 32 or 64. The formal ordinary Line display cache prepares actual owner32/64 and retains the source8-to-WORD default skip at64. Nonmatching color-cache DPI uses the no-write terminal above. Direct image DPI contexts and normal2 composition are defined in the [coordinate contract](vector-coordinate-topology-contract.md#display-and-image-consumers); other opacity modes, marked/overlay passes and plane-view masks retain their separate admission.
- Cross-Model attachments on Shape and Ruler Lines, editor descriptor reconstruction during rendering, single-node new variable profiles, non-normal profile scaling, and the optional minimum-width context in Document composition are not implemented.
- Persistent Faces with invalid structure or consumed numeric domains, sparse, empty, or other-depth textures, and other root modes stay unrendered. Geometric complexity follows the native Face path rather than the public simple-contour certificate.
- Texture decoding has no mid-zlib cancellation; cancellation is checked before and after image decode and per snapshot tile. Corrupt compressed data is detected only by the actual decode, and the Document then refuses without changing bytes.
- Rendering uses host libm and PC53 arithmetic. Original x87/FPU-state equivalence and original-runtime pixel goldens are not established.

Resources are admitted jointly before output allocation: source reservations, commands, strokes, spans, width nodes, raw archive and gate maps, profile sidecars (charged at twice their bytes plus prefix offsets), temporary copies, polygons and routing, scratch and companion, Face plans and material snapshots, logical output storage, and work. [Resource accounting](resource-accounting-contract.md) covers buffers, outline points, collection counts and repeated stop occurrences. Every command occurrence charges its complete profile, sample, and material query cost; duplicate use never reduces cost. Whole-source and per-stroke validation probes charge work even for sources with no draw commands. Circle work is charged over complete 256-pixel physical blocks, and texture sources are charged at their complete tile backing (8,192, 262,144, or 524,288 bytes per tile for depths 1, 32, and 64) before decoding. `UINT64_MAX` reservations reject without wrapping.

Static evidence comes from PaintMan 6.6.0.0: the Ruler dispatcher `626390` → `639770` with `5A2E00`, `5A2CC0`, `5E13D0`, `59C2F0`, `59F4C0`, `5DD1C0`, and `59FF00`; the Shape dispatcher `626610` → `639980` → `5A86F0` with `5987E0`, `59D350`, `59F640`, `59D4E0`, `59E950`, `5DFC00`, `5A1CF0`, and `5A6980`; the descriptor path `597DB0`, `598040`, `597F60`, `5A53F0`, and `5A7080`; material writers `647DC0`, `648180`, `648280`, `6483C0`, `648540`, and `6487D0`; and archive load `4438A0` → `620ED0` → `62EDC0` → `633830`. The rebuild targets PaintMan 6.6.0.

Line-owner evidence includes `6453C0`, `62FC10`, `62D220`, `645890`, `63B280`, `63C4A0`, `64C020`, and `650B10`. The implementation surface is `src/vector/render/vector_stored_line.hpp`, `src/io/cel/vector_stored_line.cpp`, `src/vector/vector_byte_sink.hpp`, `src/canvas/preview.cpp`, `include/retas/vector_extension_archive.hpp`, `include/retas/vector_ruler_render.hpp`, `include/retas/vector_shape_render.hpp`, `src/io/cel/vector_extension_archive.cpp`, `src/io/cel/vector_ruler_render.cpp`, `src/io/cel/vector_shape_render.cpp`, `src/io/cel/vector_geometry.cpp`, `src/io/cel/vector_face_archive.cpp`, `src/vector/render/vector_render.cpp`, `src/vector/render/vector_face_render.cpp`, and `src/document/document.cpp`. Behavior tests are `tests/vector_stored_line_contracts.cpp`, `tests/vector_line_cache_contracts.cpp`, `tests/vector_document_contracts.cpp`, `tests/vector_extension_archive_contracts.cpp`, `tests/vector_ruler_render_contracts.cpp`, `tests/vector_shape_render_contracts.cpp`, and `tests/vector_document_geometry_process_cli_contracts.cpp`, with primitive wire fixtures in `tests/vector_document_geometry_fixture.hpp`.

The [Paint/Select WORD print profile](text-font-backend-contract.md#cel-word-caches-for-paint-and-select) separately uses owner-sized actual32/64 normal2 caches, saved Paint212/Select208 density, WORD per-child flush and pre-Texture eight-byte reservation before the target32 paper terminal. The direct LightTable source remains target32 with its own owner preprocessing.

The [Temp WORD print cache](text-font-backend-contract.md#cel-word-normal1-cache-for-temp) separately consumes owner-sized actual32/64 normal1 LC pixels. Its private WORD producer retains compose-created A0 RGB for opaque/Adjust transfer, while direct LightTable target32 and other output publication policies remain independent. Eight-byte backing uses the shared Plain1x cost plan.

The [Line/Vert WORD print dispatch](text-font-backend-contract.md#cel-word-cache-dispatch-for-line-and-vert-line) has an independent actual64 fresh-cache certificate: real Raster8 masks take the native target64 default skip, leaving white/A0 for the ordinary or opaque/Adjust terminal. It retains full preparation and eight-byte costs; normal display remains32-only, and direct LightTable redraw uses its separate target32 LC material path.

The [Temp higher-DPI print profile](text-font-backend-contract.md#cel-temp-caches-at-higher-dpi) prepares owner32/64 caches at actual owner DPI before the exact2/4/8x scaled source-depth skip. It preserves lower content even in mode2; same-DPI output and direct LightTable redraw retain their independent terminals, and full admission/resources/cancellation still precede the skip.

The [Line/Vert higher-DPI print profile](text-font-backend-contract.md#cel-line-and-vert-line-caches-at-higher-dpi) retains actual owner DPI for both Raster8 preparation and formal cache32/64, then takes the outer exact2/4/8x color-cache skip. It leaves lower content visible even in mode2, while same-DPI terminals, display and direct LightTable retain their own profiles; complete resource and cancellation behavior remains active.

The [Ruler/Shape higher-DPI print profile](text-font-backend-contract.md#cel-ruler-and-shape-caches-at-higher-dpi) prepares the actual owner-sized32/64 cache at owner DPI, retaining local raw8 material queries and complete resource admission. The outer exact2/4/8x wrapper skips that color cache in every mode, leaving lower content and the Frame postpass independent. LightTable and same-DPI print retain their own terminals.

The [Paint/Select higher-DPI print profile](text-font-backend-contract.md#cel-paint-and-select-caches-at-higher-dpi) prepares actual32/64 owner-sized caches at owner DPI while retaining strict owner-relative child metadata, local material queries and eager/deferred Texture admission. Exact2/4/8x outer wrappers skip the color cache without opaque fill or cache table lookup. Same-DPI print, direct LightTable redraw, lower content and Frame keep their separate terminals.

The [complete vector print DPI selector](text-font-backend-contract.md#cel-vector-caches-with-the-complete-dpi-selector) admits finite positive owner DPI within each existing cache-context/graph/material/resource certificate. Exact same-DPI color transfer remains independent; every nonmatching-DPI actual32/64 cache completes preparation before a source1-wrapper skip or native default no-write path. Source1 General sampling, LightTable, display and dynamic cache histories retain their own boundaries.

The explicit [General LAYP print session](text-font-backend-contract.md#general-layp-print-session) selects the current mode4 raster and its independent BYTE/WORD alpha-gray leaf. It preserves actual-format fragment cursors, owned padding reads and strict physical bounds, while ordinary Text colors, Frame and complete Adjust planning remain separate. Existing overloads keep Color; the explicit QImage route works without fonts for General-only graphs and rejects unsupported producers instead of falling back.

The same explicit [Line/Temp LAYP print dispatch](text-font-backend-contract.md#line-and-temp-layp-print-dispatch) fully prepares the certified caches, then omits ordinary Line/Vert transfer while Temp retains colored normal1 LC output. Active child selection does not gate these families; complete hidden/null admission, actual32/64 costs and cancellation, DPI default skips, single Adjust and real QImage/font-capability branches remain intact. Paint/Select/Ruler/Shape uses the independent activity/RTTI gate below.

The [Paint/Select/Ruler/Shape LAYP print gate](text-font-backend-contract.md#paint-select-ruler-and-shape-layp-print) admits their existing actual32/64 cache certificates, fully prepares safe branches and omits final transfer. Active invalid selection or mode4 vector children reject before cache-null/visibility because their native RTTI cannot produce a Raster plane. Complete materials, hidden admission, resources and cancellation remain shared; General gray, Temp color, Text and Frame keep independent terminals.

The [bounded NotPrint span](text-font-backend-contract.md#notprint-membership-with-original-source-indices) selects output by full owner family while preserving original indices and complete Adjust binding. Excluded certified vectors still prepare caches; excluded Text avoids font production and excluded Frame creates no plan. Safe full-list membership is an explicit modern repair of the native first-entry loop; CPU and actual QImage share costs, cancellation and retained-owner Color/LAYP terminals.

The [stored LightTable cache DPI dispatch](light-table-render-contract.md#stored-reference-cache-dpi-dispatch) prepares Ruler/Shape32/64 at actual owner WH/depth/DPI, then omits every nonmatching-DPI RGBA transfer within the existing producer bounds. Complete resources/cancellation, global copy, Shape-versus-Ruler root counting, whole-source straight and later row mapping remain independent; None/model and the separate direct-vector redraw certificates remain independent.

The [Line/Vert/Temp mixed-DPI LightTable redraw](light-table-render-contract.md#line-and-temp-reference-dpi-redraw) uses target-sized32 geometry with staged owner/target scale, native NULL or affine conversion and scaled raw XY. Saved LC material/profiles, full hidden admission, shared resources/cancellation and scalar/Adjust/root/row order remain certified; generic/display/print admission stays independent; Paint/Select uses its separate material certificate below.

The [Paint/Select mixed-DPI LightTable redraw](light-table-render-contract.md#paint-and-select-reference-dpi-redraw) shares target32 geometry scaling with Line/Temp, while global material queries preserve the native reciprocal stages even at zeroXY. NonzeroXY Texture retains fixed1/16 context-inverse composition before its material inverse. Full hidden/deferred/query/resource admission, cancellation and scalar/Adjust/root/row order remain intact; None/model, generic/display/print and stored Shape consumers stay independent.
