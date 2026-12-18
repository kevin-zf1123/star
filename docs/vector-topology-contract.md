# Vector Topology Kernels Contract

## 1. Scope & Ownership

This contract describes the private kernels that edit persistent vector graph topology inside a Paint, Select, Line, Vert-Line, or Temp owner. Public operations (Consecutive Fill, vector LCOL, JointLine, Smooth, the vector Eraser, the vector Paint menus, the vector Brush, and the Shape, Polyline, and LINE/CURV vector targets) compose these kernels; the public contracts link here for the shared rules. The kernels are not installed headers and have no CLI of their own.

Every kernel mutates a private candidate in place. A kernel never publishes: the caller stages a candidate archive, runs the complete pipeline, encodes the result, and only then assigns it to the Document. A kernel failure or cancellation can leave the candidate partly mutated, so the caller discards the whole candidate.

Two objects own the twelve sparse pools of one destination owner for the lifetime of a pipeline:

| Owner | Pools | Responsibility |
|---|---|---|
| `vector_graph_detail::Editor` | 0..5: Vertex, Scale (width node), SC, Model (MC), CrossPoint (CP), Line (LC) | Geometry allocation with the native lowest-free cursor and live $H$, splits, welds, normalization, endpoint repair, cache rebuilds |
| `vector_boundary_detail::Integrator` | 6..11: standalone Loop, Region, Face, GradNode, Gradation, Texture | Region and Face lifecycle, intrusive paint-plane lists, material sharing and release |

```text
caller candidate (private Stage)
    |
    v
Editor (pools 0..5)  <---- one live allocator view per pool ---->  Integrator (pools 6..11)
    |                                                                   |
    +-- source copy / mask sampling / gap repair / detach               |
    +-- boundary intersections (event trees, redirects)                 |
    +---------------------------------------------------------------> commit Regions
                                                                        |
                                                                  materialize pending
                                                                        |
                                                                  merge first exterior pair
    |
    v
caller encodes, runs output admission, publishes once
```

## 2. Data Layout & Memory

### 2.1 Native pool pages

The native allocator places records on fixed pages. A pointer-order comparison is reproducible only between records on the same page, because CEL files store IDs, not heap addresses.

| Pool | Records per native page |
|---|---|
| Model, Vertex, SC | 4,096 |
| Region | 32 (stride `0x68`) |
| Standalone Loop | 64 |
| SC page size | `0x34` stride, `0x34000` bytes |

Kernels that consume a native pointer comparison (sorting by pointer, final Region pointer sort, angle ties between SCs) admit only same-page operands and reject a cross-page comparison atomically. They never substitute ID order for heap order.

### 2.2 Shared resource profile

All kernels share the caller’s counters for archive bytes, graph records, references, storage and work. Consumed raw coordinates are bounded to $\pm134{,}217{,}727$ units. Each kernel charges work before the arithmetic it bounds and polls the caller's stop token.

### 2.3 Live allocator state

Each pool's live $H$ and cursor survive across kernels in one pipeline and are published to `Layer::runtime_vector_high_water` when the caller publishes. A release keeps the native cursor and $H$ rules described in the [Vector Line Width Contract](line-width-contract.md#44-width-pool-allocation-and-live-h). A Region slot that a pipeline retires keeps its page backing with cleared outer-member, hole, and Face lists until reuse.

## 3. Execution & State Machine

### 3.1 Graph edit primitives (`vector_graph_edit`)

| Primitive | Native | Contract |
|---|---|---|
| `BorderOwnerTag` | — | Identifies a genuine Paint Border owner. Its owner lists hold Border Vertices and Models; plane-specific publication on this owner rejects before writing, which protects Face references |
| Nearest split | `5B9880` | Distance snap and allocation gates, then delegation to the supplied-Vertex split |
| `split_at_vertex(model, SC, t, vertex)` | `5B9B70` | Splits at a supplied live Vertex without a nearest snap. A Vertex equal to an SC endpoint's coordinates welds into that endpoint first, also on a later no-cut return; the result carries the surviving identity. The parameter must be finite; $[0,1]$ is required only when an interior SC is actually split |
| Weld and release | `5B96D0` | Welds identities and releases the duplicate |
| `repair_vertex_endpoints` | `5B6E90` | Exactly one endpoint visit with the supplied Line-plane map; runtime $H$ and live identities survive |
| Normalization | `5BA580` | Stored-control recursive normalization, degenerate removal, acute Model cuts, general endpoint rebuild, and full Model/Line caches |
| Deep Line release | `59C4E0`, `5459F0` | Releases CP, profile, SC, orphan Vertex, Model, and Line records in native order |

The editor's own simplification releases the old Model at the end of a split; the native caller `5BBE40` performs that release separately.

### 3.2 Line detach (`vector_line_detach`, native `5B59D0`)

```cpp
struct LineDetachResult {
    bool detached{}, source_released{};
    int source_line{-1}, created_line{-1}; // created_line: native nullable new LC
};
LineDetachResult detach_model_from_line(vector_graph_detail::Editor&, int model,
    std::map<int, std::size_t>& line_planes,
    std::vector<int>* mirrored_owner_lines = nullptr);
```

- A Model with a null Line is a no-op. A Model missing from its Line's members returns native null without changing its Line pointer or cache.
- Removing a middle member allocates a fresh Line with the exact source width bits and Color64 and no record suffix. Following members keep selectors and order and point at the new Line, which is inserted immediately before the source Line in its actual Line plane (`5B80C0`). A caller appends `created_line` to its temporary pointer array separately. The optional mirrored owner list is checked against the actual source owner list before edits and synchronized afterwards.
- Removing a head or tail member shortens the Line; removing the last member soft-releases the Line and erases its plane membership while keeping Model, SC, CP, and width geometry.
- Line bounds are recomputed from saved Model outline bounds with `59B840(false)`; no Model geometry, profile, or CP is refreshed.
- A source Line whose members repeat one Model identity rejects before any persistent, allocator, or counter change, because no safe persistent detach strategy is recovered for that codec-valid state.

### 3.3 Curve queries (`vector_curve_query`)

| Entry | Native | Behavior |
|---|---|---|
| `nearest` | `596730` | Native integer polyline point with strict internal ties |
| `cross` | — | Raw three-argument crossing query kept for existing callers; preserves duplicate records and suffix-first adaptive traversal |
| `cross_mode0` | `593A70` mode 0 | Typed linear/Bezier dispatch without scaling; a linear target with a Bezier probe swaps roles and then swaps the target/probe $t$ |
| `cross_obstacle` | `593A70` mode 0, forced | The target is always treated as a Bezier and its saved control is consumed; a linear probe uses its forced-straight midpoint chord and ignores its control |
| `cross_mode1` | `593A70` mode 1 | Two linear operands bypass scaling. With a Bezier, every consumed input coordinate is multiplied by 4 with DWORD wrap before mode-0 recursion; output points shift right arithmetically by 2 and $t$ is unchanged |
| `collect_model_locations(first, second)` (intersections module) | `5BBE10` -> `5BB1F0` mode 0 | Read-only paired raw LOCATION records in physical SC order. A same-Model scan starts at the next SC and appends the reciprocal pair; physically adjacent shared endpoints are skipped; equal geometry and endpoint-nearest augmentation keep occurrence order and duplicates. No welding, allocation, or splitting |

Numeric traversal keeps half-open control boxes, LIFO target pieces, forward peer order, stored Float32 extremum roots, integer De Casteljau floors, micro-grid line intersections, Float32 $t$ remapping, the global first fallback gate, and duplicate hits. Consumed coordinates are admitted at magnitude at most 536,870,908 (after DWORD scaling in mode 1, so wrap-to-small aliases are allowed); ignored linear controls are not checked. The bounds keep every difference, coefficient, and side/dot product below the signed 64-bit limit.

### 3.4 Boundary intersections (`vector_boundary_intersections`, native `5D2A00`)

```cpp
struct OrderedRegionPair {
    int first{-1}, second{-1};          // first Region supplies material first
    std::vector<int> vertices;
};
struct RepairState {
    bool events_found{};
    std::vector<OrderedRegionPair> region_pairs;
    std::map<int, int> redirected_models;            // old MC -> surviving MC
    std::vector<int> visited_vertices, global_vertices; // global keeps repeated visits
    VectorBounds context_dirty;
};
```

1. `5BBCF0` snapshots each source Model's saved box once before its affected loop; peer boxes stay live.
2. `5BBE40` keeps the last same-Float32-$t$ event per original SC, splits in original SC and $t$ order, and relocates successive events into the live right residual with $\mathrm{f32}((t - t_{prev}) / (1 - t_{prev}))$.
3. Coincident Models are ranked by the unrounded width product; the stored best width is Float32.
4. Exact local endpoint visits reuse the shared endpoint engine instead of a broad Line rebuild.
5. Fan expansion repeats over current Vertex fans until a fixpoint, keeping initial Region pairs apart from later visited-Vertex work. A missing side 1 admits side 0 in its place, as in the native code.

`intersect_pass` exposes the raw `5D38E0` phase with a shared self tree or separate source/peer trees; it registers no Region pairs and runs no fan expansion. Released Model cells stay phase-private: a split transfers SC and CP heads before release, so a retired slot keeps an empty SC chain, flags, owner pointers, and saved bounds until reuse, and a live reused cell at the same identity takes precedence. Temporary Model arrays therefore keep repeated occurrences; deduplicating them produces a different graph. More than one Line-plane identity at a repaired Vertex rejects. The kernel itself adds no dirty; the Integrator owns damage.

### 3.5 Region integration (`vector_boundary_integrate`)

| Operation | Native | Contract |
|---|---|---|
| `commit_regions` | `5C2410` over `5C08C0`, `5BEC60`, `5C0DA0`, `5C0F00` | Ordered Region-pair walk, generic incidence walk, redirect and visited-Vertex parents. Events traverse in descending signed key with reverse insertion on ties. Consumes the three repair trees and clears temporary Model markers. Null and present-empty `selected`/`output` arrays differ |
| `commit_regions` with frozen Color64 | `5BE350`, `5990A0` | Optional Brush MaskMode merge: preserve the six-argument default entry; conditionally overwrite the first same-plane solid destination in place, test only the reciprocal physical head for removal, and copy old target Faces before conditional Brush Faces on fresh Regions. Full flags, Face identity and material backlinks follow native order |
| `complete_missing_sides` | `5BF690`, `5BEEC0` | Appends a fresh empty exterior first, even when no side is missing, then positive Regions in discovery order, then negative groups in descending signed wrapped `width + height` with reverse discovery order on ties. A negative group's origin is its first Model's head SC point A, tested with mode-1 containment without the enclosure gates |
| `region_contains_double` | `5A1D50`, `59D710` | Floors only the saved Loop box gate; queries at `+0.01` with stored Float32 roots and binary64 curve positions. Integer fill seeds keep the `+0.125` profile |
| Face cloning | `5BE2A0` | Skip-owner precedence over remove-prior; removes only the first matched destination Face; keeps full flags and ordered plane and Region lists. Same-owner gradations and textures are shared with appended backlinks before old consumers are released |
| `materialize_regions` | `5C1E10` over `5C14D0` | Ordered unique pending set with related-Region suppression. Retired slots are empty no-ops; a live reused slot materializes. An optional collector appends returned Regions without clearing its prefix; related Regions erase both pending and collected entries. Returns converter-context dirty only |
| `replace_face_gradation`, `erase_orphan_gradation` | `5F3430` material pass; orphan release `599800`/`599720` | GRAD material replacement: detach the old material, reset material slot caches, store flags `(old & 0xFFFFFFF2) \| 2`, attach the new same-plane Gradation. Shared old material survives; the last consumer releases exclusive GradNodes or the Texture list entry. An orphan with no Face consumers releases in forward stop order, keeping runtime $H$ |
| `replace_face_solid` | `53F910`, `5EDA20`, `5EDB80` | Fill and ChangeGray solid write: detach the old material through its first backlink, deep-release exclusive stops, GradNodes, or the Texture list entry at the last consumer, reset material slot caches, store flags `(old & 0xFFFFFFF1) \| 1` and the caller's whole Color64. With `preserve_alpha`, only an exact solid (type 1) with alpha below `0xFFFF` keeps its old alpha. Returns whether persistent storage changed; native performed and history are caller gates |
| `erase_face` | `5A2260`, `5A2A70` | Removes the Face's actual Paint plane and Region memberships, detaches its material, and releases the Face through this context's synchronized allocator and list caches, keeping sparse runtime $H$ |
| Grouped Face delete (`vector_grouped_face_detail::delete_region_faces`) | `5DA0B0`, `5D8430` | Delete-only helper for Clear and the grouped Region Eraser. Takes ordered Region IDs and unique selected Paint child indices; when the selected count equals the count of all Paint children (hidden and unmarked included), every Face of each Region is erased, otherwise only selected-plane Faces, in physical Region Face order without a Face-mark filter. Reports erased Faces, a delete result, and the union of the saved outer bounds of Regions that lost a Face. Region occurrence storage is admitted before copying. The caller materializes the original Region IDs and publishes |
| `merge_exteriors_once` | `5D15F0` | Moves the second empty-outer Region's holes into the first, releases only the second Region and its Face chain, and returns before a third exterior |

Redirected Model release calls the Line detach of section 3.2 and then releases CP, SC, Scale, orphan Vertex, and Model records. Detach can create residual Lines, so every consumer reads `line_planes()` again before the next kernel. A rerun of the pending materializer invalidates cached allocator live sets while keeping runtime $H$.

### 3.6 Source copy (`vector_boundary_source_copy`)

**Mapped Paint copy** (`5D16B0`, `5D17A0`, `5D0400`, `5D1C10`, `5D1100`, `5D2080`, `5D2230`, `5D2570`, `5D26C0`, `5D27D0`):

- `SourceCopySettings` maps source child planes to destination child planes, a checked raw integer translation or an optional affine matrix, an optional physical Region array, a filtered mode, and the all-source selection subset. Missing plane keys skip Line and Face payloads; a null Region array differs from a present empty one.
- All-source traversal follows Border physical Model order; selected traversal follows outer, hole, and member order; filtered traversal uses a marked Model or a marked Face on either side.
- Endpoint CPs reconstruct the active native setter fields; start and end clones allocate separately; inactive descriptor words and record suffixes restart empty. Pure Line aliases `0x21110001`/`0x21120001` copy full selectors, Color64, and Float32 width, then rebuild Model and Line caches.
- Gradation and Texture identity maps span all copied Regions. A fresh Gradation allocates before cloning its stop order. A Texture image clone charges decompression, backing, and compression scratch first, copies the whole live tile backing (CopyAll) into an independent Raster without storage Optimize, keeps known depths 1/2/8/16/24/32/64 and their canonical orders, retains the image dimensions, depth, and DPI, and discards the source image suffix and RCString metadata.
- The result maps every typed source object, including one-to-many auxiliary occurrences; Region and Face clone occurrences stay pairs.
- `CenterPoint` wraps the edge sum to signed 32 bits and then divides toward zero. The target candidate query follows saved Loop/Model bounds, strict overlap, outer containment fallback, and physical occurrence order; selector-0 hits admit Regions without appending Models.

**Directed Line copy** (`5D1190`, `5D0D30`, `5D0400`, `5A7F00`, `5A5AC0`):

```cpp
struct LineSourceCopyResult : SourceCopyResult {
    // Directed-copy occurrences, including repeated input LC/MC/SCs and
    // carried endpoints reused across LC members.
    std::multimap<int, int> vertex_clones, model_clones, subcurve_clones, line_clones;
    std::vector<int> copied_lines;                // creation/input occurrence order
    std::map<int, std::size_t> line_planes;       // actual target Line planes
};
LineSourceCopyResult copy_line_occurrences(vector_graph_detail::Editor&,
    const VectorLineArchive&, const Layer& source_owner,
    const std::vector<int>& ordered_lines,
    const std::map<std::size_t, std::size_t>& planes,
    std::array<std::int32_t, 2> translation = {},
    std::optional<vector_copy_detail::Matrix> matrix = {});
```

Each member occurrence receives a fresh Model. A selector-0 member reverses its Model flags, SC direction, profile, and CP order; the previous output endpoint carries across all members of one Line; every SC end is fresh; linear midpoint controls are reconstructed from transformed integer endpoints and nonlinear controls use the supplied matrix. Reversed profiles exchange payloads across unchanged new node identities with Float32 `1 - t`; a reversed CP swaps the endpoint choice and complements the active kind-1 scalar without swapping lanes. Copied members use selector 1. Repeated and empty occurrences allocate fresh Lines. The typed source owner is an ordinary 221/244 or Paint 212/208 owner with pure-Line or Vert-Line children. `copy_directed_model` exposes the same engine for one Model inside the Editor's own archive.

Copy matrices transform endpoint and active CP coordinates, width by SDK GetScale, and Gradation/Texture leaves from their original values. Saved query unions transform all four corners before target lookup. An absent matrix preserves raw material fields; an explicit identity runs reconstruction. Translation and a matrix are mutually exclusive. The per-child DPI/origin matrix and shared Paint mapping agreement rules are defined in the [coordinate contract](vector-coordinate-topology-contract.md#source-copy-matrices). An owner with one source Paint child rejects multiple candidate destination Paint children for its native override.

### 3.7 Mask contour sampling (`vector_mask_contour`, native `5C9860`)

The sampler traces a frozen `BinaryMask` into a temporary Line graph. It uses two-bit working pixels (black 3, white 2, transmit 0), 256-pixel tile order with the literal raw-left carry gate, an eight-neighbor walk, a window-2 filter, raw integer packet coordinates, sparse selection, and a terminal duplicate gate before the geometry flush. The fixed-width branch skips variable-width profile generation.

| Profile | Accuracy / max perpendicular | Caller |
|---|---|---|
| `FaceColor` | 32 / 200 | Partial Face LCOL, Paint selection conversion |
| `PolylineOutline` | 8 / 50 | Polyline and Shape Paint outline masks, vector Brush pattern masks |

Both profiles skip the normalized-direction branch that native `5C9B70` takes only for accuracy at most 4. Corner tests keep strict `perpendicular > max` and `dot <= 0`; chords need length at least the accuracy, both saturated integer squared distances above `trunc(4 * accuracy^2)` (256 and 4,096), and a strict perpendicular above the accuracy. The 200-packet pending flush is independent of the perpendicular limit. Mapped raw points stay within $\pm134{,}217{,}727$. A rectangle selection uses the direct four-Model constructor (`5C95E0`/`5CE0C0`) instead of sampling.

### 3.8 Mask Region conversion (`vector_mask_region`)

`5D38E0` runs ordered per-Line self passes, freezes each Line's saved box before normalization, recruits later Line and Model candidates with that box, and regathers source Models after self changes. The directed fan walk accepts repeated Vertex visits until an already visited directed Model side, which produces a legal self-touching exterior. Grouping follows section 3.5. Classified losing Models are detached through section 3.2 after loop installation and before selected-Region filtering.

The temporary Line array follows the native slot/link/tombstone model: original array entries survive when their slot is freed or reused, every occurrence is processed against the current physical slot, and repeated aliases write old links, clear the bitmap, lower the cursor and $H$, and decrement the raw Line-plane count. The cleanup result carries the raw head, tail, and count, the original array, released and reused identities, and an ordered release journal. A native scratch file with a negative cached count would fail the native serializer; the modern carrier serializes only surviving Paint geometry and live identity lists.

The retaining entry used by the Line-to-Paint converter emits raw new Region arrays and creates no Faces; the LCOL entry selects Regions by comparing the first embedded outer member's selector with its source Line member and gives each selected Region one flags-1 Face with the exact Color64.

### 3.9 Line-to-Paint conversion (`vector_line_paint_convert`, native `5D4F10`/`5D52B0`)

The converter takes ordered source Line occurrences (sparse identities allowed; the source stays immutable), unions the frozen source Line boxes, and queries the target before cloning (`5D0B50`). It clones with the directed Line copy, reads each current slot for every retained array occurrence (`5D0950`), groups with the retaining Mask Region entry, runs target intersections and `5C2410` when affected Regions exist, and always performs one exterior merge. An empty source Line is a no-op in the single-Line wrapper; the array wrapper still allocates an empty Line and groups. Result Line occurrences and Region arrays may name retired or reused slots, so consumers read final topology from the Integrator. Cloned Line identities must form a contiguous 72-byte same-page run (`5C1170`).

### 3.10 Region probe and stencil

The probe and stencil live in `vector_region_probe` and `vector_region_stencil`. `PaintGraph::matches` answers Region Any/All rectangle and mask queries in original root order with duplicates, `+0.125` biased axis crossings, the orthogonal 0/1/2 boundary fallback, holes, the zero-root early return, and empty-outer complement semantics. It performs no material expansion or geometric certification.

`PaintGraph::stencil` reproduces `5C7F90` for masked queries: independent selection-bbox and topology/bitmap DPI scales, the inverse saved Region box intersected with the full original carrier as draw domain, the selection clip gating only the initial query, raw Loop/Model strict gates, side-owner equality flush 0, four-chord indexed Float32 quadratic samples, DWORD subtraction wrap before signed floor mapping (`53A570`), and DWORD addition wrap before the signed halving of the no-point RectFill center. The edge-flag-0 one-bit scanner ignores horizontal edges, emits `floor(left)..floor(right)-1`, and keeps native cursor allocations after the inclusive final column and each eligible row; a center-confirmed no-point RectFill materializes only touched blocks. Any intersects active bits after physical envelope gates; All first requires nonempty allocated envelopes with the stencil envelope contained, then a logical subset. An absent stencil is false.

## 4. Algorithms & Math

### 4.1 Cache inflation

Two native cache rules coexist and are not interchangeable:

$$
\text{full }(59E5E0):\ \mathrm{stroke} = \mathrm{center} \pm \lfloor H \cdot s_{\max} \rfloor,\qquad
\text{incremental }(59E460/5A53F0):\ \mathrm{stroke} \mathrel{\cup}= \mathrm{SC} \pm (\lfloor H \cdot s_{\max} \rfloor + 1),
$$

where $H$ is the Line base half-width and $s_{\max}$ the largest finite width node (1 for a fixed Model). At zero base width the full stroke box equals the center box, while the incremental union still adds one unit.

### 4.2 Event ordering

`5C61A0` inserts an equal signed `width + height` key to the right, and `5C2410` walks from the rightmost entry leftward, so equal keys run in reverse insertion order (type 2, then 1, then 0).

## 5. Limitations & Non-Goals

- Cross-page pointer-order comparisons, repeated Model members in one source Line, and multiple Line-plane identities at one repaired Vertex reject instead of guessing native heap behavior.
- Shared Paint copies whose mapped child pairs produce different matrices reject because native Plane pointer order is unavailable. Copy leaves accept finite singular matrices when they need no inverse; inverse-based renderers retain their own nonsingular domain.
- The kernels give no rollback; atomicity comes from the caller's private candidate.
- The ordinary gap driver accepts nonzero signed raw radii: a negative radius returns the original seed Region without a connector because `5B1290` compares a nonnegative distance with that signed radius before appending obstacles. BFIL still requeries and materializes that Region. Direct zero-radius calls reject as a modern precondition, and the raster connector requires a positive radius.
- The gap driver `5B22C0` is exposed for the BFIL packet and, with `extra = 1`, for Paint JointLine, where an ordinary `5B0330` connector Model stores flags `0x41` instead of 1 and the special `5B0640` replacement keeps copying the source flags, Line material, Scale, and CP behavior. Branch and gather modes and `5B2030` are not exposed.
- Arithmetic follows explicit binary64/Float32 storage on macOS. Original x87 control-word behavior, FPATAN versus host libm edge cases, and native runtime pixels are not verified.

Evidence comes from the complete PaintMan 6.6.0 PaintMan Win32 bodies named above and the rcwCmn SDK exports (`CenterPoint`, `MultiplyPoint`, `RCVOffscreen::Write`, `CopyAll`). Behavior tests are `tests/vector_boundary_graph_helpers_contracts.cpp`, `vector_line_detach_contracts.cpp`, `vector_curve_obstacle_contracts.cpp`, `vector_boundary_intersections_contracts.cpp`, `vector_boundary_integrate_contracts.cpp`, `vector_boundary_source_copy_contracts.cpp`, `vector_boundary_gap_contracts.cpp`, `vector_fill_boundary_contracts.cpp`, `vector_mask_contour_contracts.cpp`, `vector_mask_region_contracts.cpp`, `vector_line_paint_convert_contracts.cpp`, and `vector_region_probe_contracts.cpp`. Their expected graphs are complete primitive literals derived independently of the kernels under test; they are macOS functional checks, not original-runtime goldens.
