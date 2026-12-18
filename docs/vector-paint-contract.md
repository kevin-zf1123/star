# Vector Paint Archive and Rendering Contract

This document describes the bounded path for decoding solid, gradation, and embedded-texture faces from PaintMan vector-paint CEL data, deriving pixels for document composition together with the owner's Line and Vert-Line siblings, and retaining the original archive bytes. The archive codec preserves more content than the renderer can project. Unsupported faces keep their source data and saved preview instead of contributing guessed pixels.

## Scope and ownership

`VectorPaintArchive` is the typed owner of decoded face and border sections. `decode_vector_paint_archive` parses a layer's `specific` bytes; `encode_vector_paint_archive` serializes the typed records and retained suffixes. `project_vector_paint_planes` validates ownership across every active paint-plane list, including hidden siblings, and lowers supported solid, gradation, and embedded-texture faces into transient `VectorFaceGeometry` graphs. The production renderer uses the private native projection described in the [coordinate and topology contract](vector-coordinate-topology-contract.md#face-projection-and-rendering), with the same owner-wide material and resource admission. The public projection entry points additionally provide the optional geometric certificates below.

The `DocumentData` compositor creates those graphs from the raw CEL archive when it renders. It passes admitted planes to the face renderer, which creates a temporary owner raster. The derived raster is composed at the layer's translation and is not assigned to `Plane::raster`; the raw owner and plane bytes remain the saved representation.

```text
CEL layer bytes
      |
decode six base pools + six face pools + border
      |
validate all references and plane ownership
      |
project supported solid, gradation, and embedded-texture faces in forward face order
      |
validate owner metadata, hidden siblings, active material ownership and budgets
      |
decode each unique embedded image once -> private immutable snapshots
      |
reverse plane traversal -> fresh 2x sample scratch per plane
      |
compose each plane into one companion -> resolve once
      |
temporary owner raster -> layer translation -> document composite
```

## Public types and entry points

```cpp
struct VectorPaintArchive {
    VectorLineArchive base; // six existing vector pools
    std::array<std::int32_t, 6> face_high_water;
    std::vector<VectorPoolRecord<VectorArchiveLoop>> loops;
    std::vector<VectorPoolRecord<VectorArchiveRegion>> regions;
    std::vector<VectorPoolRecord<VectorArchiveFace>> faces;
    std::vector<VectorPoolRecord<Bytes>> gradnodes, gradations, textures;
    VectorArchiveBorder border;
    Bytes face_header_suffix, face_body_suffix, core_suffix, outer_suffix;
};

struct VectorGradationStop {
    std::uint64_t color;       // Color64 WORD lanes
    std::uint32_t position_bits; // raw float32 position
};
struct VectorGradationMaterial {
    std::uint32_t flags;       // low nibble 1 linear, 2 elliptic; F0 dither
    std::int32_t start_x, start_y, end_x, end_y;
    std::uint32_t minor_ratio_bits; // inactive for Type 1
    std::vector<VectorGradationStop> stops;
};
struct VectorTextureMaterial {
    std::uint32_t flags; // low nibble 1 repeat, 2 clamp; other bits retained
    std::int32_t origin_x, origin_y;
    std::uint32_t scale_x_bits, scale_y_bits, rotation_bits, shear_x_bits;
    Raster image; // embedded image DPI is metadata independent of owner DPI
};
struct VectorArchiveTexture {
    Bytes offscreen; // complete framed embedded image
    Bytes metadata;  // raw RCString bytes
    std::uint32_t flags;
    std::vector<std::int32_t> faces; // ordered nullable reverse face IDs
    std::int32_t origin_x, origin_y;
    std::uint32_t scale_x_bits, scale_y_bits, rotation_bits, shear_x_bits;
    Bytes suffix;
};
class VectorTextureSampler {
public:
    explicit VectorTextureSampler(const VectorTextureMaterial&, std::stop_token = {});
    void admit_rectangle(std::int32_t left, std::int32_t top,
        std::int32_t right, std::int32_t bottom) const;
    Pixel sample(std::int32_t raw_x, std::int32_t raw_y) const;
};

VectorPaintArchive decode_vector_paint_archive(const Layer&);
Bytes encode_vector_paint_archive(const VectorPaintArchive&);
VectorArchiveTexture decode_vector_texture(const Bytes&);
Bytes encode_vector_texture(const VectorArchiveTexture&);
std::vector<VectorPaintPlaneGeometry> project_vector_paint_planes(
    const VectorPaintArchive&, const Layer&, std::uint64_t reserved_storage = 0);

struct VectorFaceGeometry {
    std::vector<VectorFaceVertex> vertices;
    std::vector<VectorFaceModel> models;
    std::vector<VectorFaceLoop> loops;
    std::uint32_t outer_loop;
    std::vector<std::uint32_t> holes;
    std::uint32_t material_flags; // low nibble 1 solid, 2 gradation, 4 texture
    std::uint64_t color;          // solid AAAABBBBGGGGRRRR
    std::shared_ptr<const VectorGradationMaterial> gradation; // for type 2
    std::shared_ptr<const VectorTextureMaterial> texture; // for type 4
};

Raster render_vector_face_planes(
    std::span<const VectorFacePlaneView>, const VectorRenderContext&,
    std::stop_token = {});
```

Adding material pointers changes the C++ layout of `VectorFaceGeometry`; consumers must rebuild and relink. The serialized CEL grammar is unchanged. Archive records own their byte suffixes and opaque leaf payloads. Plane views borrow pointers to transient face graphs only for the duration of a render call. The renderer prepares a complete bounded plan before allocating the output raster; it does not retain those pointers or mutate the CEL archive.

## Wire archive and projection

The owner layer carries two nested sections: the core section and the border section. The core contains separate base and face high-water headers followed by their six pools each. Those pools hold vertices, scales, subcurves, models, crosspoints, lines, standalone loops, embedded region loops, faces, gradation nodes, gradations, and textures. The border section contains its own common element and a topology section with border vertex/model references and region references. Suffix bytes at each section, record, and common-element boundary are retained independently.

The codec validates framing, count limits, high-water identities, unique pool identities, and typed references before it returns an archive. It preserves raw scalar/float payloads, flags, negative sentinels, pool order, and suffix bytes. Gradient-node, gradation, and texture pools retain their raw payloads in the archive. Active type-2 gradations and type-4 textures are parsed only when their owning face references make them active; unrelated raw leaves stay uninterpreted.

An embedded region outer loop and a standalone loop are different identities even when their members match. A loop member is the pair `(model index, selector)`. The codec retains repeated same-loop pairs, order, and selectors byte-for-byte; simple-face projection rejects a repeated model-side traversal. A model side cannot be claimed by different loops. Each projected boundary must close by vertex identity and agree with the model's reciprocal side owner.

The projector admits the paint/select owner families `0x21200000` and `0x20800000` and paint-plane families `0x22100001` and `0x22100002`. A face with low-nibble material 1 uses its inline Color64 value; material 2 resolves a same-plane gradation reference and reciprocal face list; material 4 resolves a same-plane texture leaf and reciprocal reverse-face list. A projected face must reference a border-owned region. Face geometry consumes only bit 0 of each closure Model's raw flags, as the native containment (`59E950` -> `5A55C0`) and emission (`59F640` -> `5A6980`) paths do: bit 0 set selects a linear span and clear selects a quadratic span. The fixed-width, endpoint, retention, and marked bits belong to Line width state, not to the Face geometry class, so they neither admit nor reject a Face. The transient packet carries `(raw & 1) | 2`, the renderer's fixed linear or quadratic class, while the archive keeps the full raw DWORD, controls, scales, widths, and saved gates. The projector derives Face bounds from graph coordinates; archived rectangle fields do not drive Face rendering for Paint owners, except the canonical empty-outer gate described under [Certification extensions](#certification-extensions). Line siblings use their saved gates. Shape owners instead keep their saved Region, Loop, and Model gates; see the [Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md).

The public certificate projector certifies simple, identity-closed contours built from linear and quadratic spans, with strictly contained, mutually disjoint holes, plus the bounded internal Line holes described under [Certification extensions](#certification-extensions). These public APIs reject Faces outside their geometric profile while preserving the source archive. Unsupported material values and invalid reciprocal ownership also reject production rendering. This certification belongs to the public certificate APIs. Production consumers validate structure and numerical domains and execute the native member walks without requiring geometric simplicity or containment.

### Contour certification

This section and the following certification extensions apply to the public certificate APIs. Document, tool-output, Shape, clipboard and batch consumers use the [native structural projection](vector-coordinate-topology-contract.md#face-projection-and-rendering).

The projector extracts ordered directed spans from the loop members. A nonzero selector follows the Model's SC order from each span's A endpoint to its B endpoint; a zero selector walks the SCs in reverse order from B to A, which exchanges each span's endpoints and keeps its original control point. A contour needs at least two spans, connected and identity-closed endpoints, and unique endpoint identities except for the closing occurrence. Repeated model sides reject. An internal edge, a Model whose two sides belong to the same loop, rejects on the outer boundary and in any hole except a bounded internal Line hole. [Certification extensions](#certification-extensions) lists the bounded exceptions for closure walks that are not drawn and for one class of pinched outer boundaries.

Each span must have distinct endpoints. A noncollinear quadratic interior lies strictly inside its control triangle and is injective. A collinear quadratic is admitted only when its control lies on the endpoint segment, which makes it monotone; a control equal to an endpoint stays a Model 2 span. Linear spans ignore their control for the geometric hull.

Interiors are proven disjoint by weak separation along convex-hull edge normals; every examined axis charges its projected vertex count before evaluation. Every span pair is checked, including adjacent pairs and spans on different loops. Endpoints may coincide only at legal adjacent identity joints, and a two-span lens may share both joints. Triangle/segment contact is checked separately, and segment/segment interior intersection or positive-length overlap rejects. Shared control vertices are valid because a quadratic interior never reaches its control vertex.

The projector rejects zero signed area. It computes three times the signed double area exactly in signed 128-bit accumulation:

$$
3\,\mathcal{A}_{\text{linear}} = 3\,(A\times B),\qquad
3\,\mathcal{A}_{\text{quadratic}} = (A\times B) + 2\,(A\times C) + 2\,(C\times B),
$$

where $A$ and $B$ are the span endpoints and $C$ is the control. The coordinate bound of $\pm134{,}217{,}727$ raw units keeps each orientation term below $2^{57}$. A two-span lens has nonzero curved area even though its chord polygon has none.

Containment uses a real endpoint that lies outside every closed control hull of the queried boundary, then applies endpoint-polygon parity. Each arc-to-chord deformation stays inside its hull and avoids that query point, so the parity of the chord polygon equals the parity of the curved boundary. When no safe endpoint exists, the projector rejects conservatively. Holes must lie strictly inside the outer boundary, touch no boundary, and be mutually disjoint and non-nested; a lens with a hole whose hulls overlap stays outside this profile.

Certification does not rewrite the graph. Original controls, endpoint identities, loop sides, and selector order reach the production renderer unchanged, together with the bit-0 span class, which samples the original curves with the native quarter-chord subdivision described below. The proof concerns the continuous original curves; it does not prove that the Float32 sampled trace preserves topology.

### Certification extensions

The projector separates two certificates. **Structural** certification applies to every closure loop it visits: ordered SC and member connectivity, nonempty chains, final identity closure, unique reciprocal model-side occurrences, and live ownership. **Simple** certification adds the geometric rules above and applies only to a drawn Face's outer boundary and holes.

- **Retained closure loops.** Lowering keeps the complete closure of both sides of every Model, including the exterior and adjacent Region loops. A loop that no drawn Face uses needs only structural certification, so it may visit one Vertex identity more than once (a self-touching exterior, as in a normalized bow-tie) or traverse a same-owner open rod forward and back (`(MC0, 1), (MC0, 0)`), as native `5BEC60` does: its walk terminates on a visited model side and has no unique-Vertex gate.
- **Canonical empty outer.** A Region whose embedded outer has no members is the native exterior. Its Region query is infinite minus its holes, but its Face produces no pixels: native `5987E0` intersects the empty or inverted saved outer box with the block and returns before material setup. The renderer keeps such a Face in the packet with an empty draw plan, so other Faces on the plane still draw. An empty member chain with a positive saved outer box rejects as an unsupported stale cache; an empty or inverted box on a nonempty chain is not reinterpreted as infinite. Undrawn holes of the empty outer need only structural certification.
- **Half-hull fallback.** When the original weak separation fails for a pair of nonadjacent edges, each quadratic is split once exactly at $t = 1/2$ (integer scale 4 for half controls and the quarter midpoint; a linear edge stays one scaled segment), and every child pair must pass strict separation. Split work is charged first (18 units per quadratic, 4 per line). Adjacent edges keep the original gate, and new child endpoints never become allowed joints.
- **Adaptive depth-16 certificate.** A pair that still fails recurses with strict all-child separation down to depth 16 in fixed dyadic scale $4^{16}$ (int64 coordinates, int128 determinants; coordinates stay below $2^{59}$ and determinants below $2^{121}$, so every halving is exact). At most 32 splits are stacked, and traversal, splitting and predicates contribute to the same checked work count. Ambiguous containment uses chord parity only for leaves whose closed control hull excludes the queried endpoint; an unresolved leaf leaves the contour uncertified. Strictly disjoint curves with a tiny algebraic gap can still fail at depth 16, and a ring at the maximum coordinate radius exceeds the work cap; both reject.
- **Single pinch.** A drawn outer with no explicit holes may repeat exactly one Vertex identity twice when every other identity is unique. The projector splits the walk transiently into two nonzero simple cycles of opposite orientation, requires one strictly inside the other, and certifies the four transition rays at the pinch as non-alternating by integer tangent sorting (a zero derivative at a quadratic end uses the other endpoint's direction). Only child pairs whose endpoints both contain the pinch may use weak separation; every other pair keeps strict separation. Multiple pinches, same-orientation lobes, zero or collinear same-direction rays, alternating matches, and explicit holes reject.
- **Internal Line hole (linear tree or open spine).** An explicit hole may consist only of internal Models, each with both reciprocal Loop sides equal to that hole, as a selected LINE/CURV, Shape, or Polyline Line drawn inside an active Face produces. Each Model's zero and nonzero selector lanes must occur exactly once. The unique physical spans of the hole are certified by one of two profiles:
  - *Linear tree.* When every span is linear, the spans must form one embedded tree: counted by Vertex identity, the span count is the identity count minus one ($E = V - 1$), and a separate iterative walk proves that the spans are connected. A shared Vertex identity may have any bounded degree, such as a four-way fan or two opposite collinear arms. Spans may touch only at shared Vertex identities of the same tree; coordinate-equal different identities, collinear positive-length overlap, crossings, and collapsed spans reject.
  - *Open spine.* A hole with any quadratic span keeps the simple-path profile: exactly two Vertex identities of degree one, every other identity of degree two, and one connected chain. Native walks may start at an interior Model (a half ellipse stores `MC4+, MC4-, MC5-, MC5+`); only the transient proof starts at a degree-one end, and neither the saved nor the lowered member order is rewritten. Adjacency along the spine never wraps from last to first, and curved pairs use the bounded exact dyadic certificate above with the same collapsed and backtracking span gates. Branched quadratic graphs reject.

  Every physical span pair is checked with the original curve and segment hull gates. The tree or spine may not touch the outer boundary, a real hole, or another internal hole. A physical endpoint must lie inside the outer boundary and outside every real hole; because the component is connected and strictly separated from every boundary, that endpoint certifies the whole component. Traversal shares the projection’s work and record counters. Zero-area outers, doubled closed cycles, outer antennas, mixed holes outside the rooted-forest profile below, components outside, crossing, or touching boundaries, branched quadratic graphs, and unresolved or budget-exhausted proofs still reject.
- **Boundary hole with attached linear forests.** A hole may mix a simple real boundary with doubled internal linear Models, as combined spatial Clear produces when it removes Face material and a middle Line span together. Each internal Model must have both sides owned by that hole and exactly one zero and one nonzero selector occurrence. The reduced boundary must be a simple identity-closed nonzero cycle. Every connected internal component must be an embedded tree with exactly one boundary Vertex identity as its root; all other intersections, overlaps, equal-coordinate different identities and additional roots reject. Every nonroot endpoint must lie inside the outer boundary and outside every real hole, and all span pairs must be certified disjoint except an approved shared tree identity or its own exact boundary root. Checking every arm matters: a single rooted tree can have both an outward and an inward arm. Quadratic branches, cycles, collapsed spans, ambiguous proofs and work-limit exhaustion reject. The reduction exists only for certification; original mixed walks, selectors, saved boxes and native query packets remain unchanged. Same-loop branches are omitted by native Face emission but remain visible to boundary queries and the no-point block predicate. Line siblings retain their separate outline/cap contribution.
- **Collinear backtracking.** An active quadratic whose collinear control lies outside its endpoint segment rejects at the projection gate (`Backtracking quadratic face edge`); its archive bytes are kept.

None of these certificates rewrites the archive or the renderer geometry: no loop, hole, SC split, cache, flag, CP, or model-side order is synthesized. In particular, an internal Line hole reaches the renderer with every hole, Model, span, selector, and member order intact, so native Region queries and the no-point block predicate still see it. A query point on the tree or spine gets a boundary answer, and a block without routed points whose center query hits it contributes no Face pixels, because native `5DFC00` evaluates the actual Region predicate at that center. That transparency describes the Face contribution only: a stored Paint owner usually keeps the Line siblings that drew the hole, and their inclusive Line edge writer (`5DFD30`) still draws inside such a block, unlike the Face's skipped internal edges. The native emitter suppresses same-Loop Model emission (`59D350`), so routed scanlines fill across the tree or spine and a small rod leaves the filled pixels unchanged, while the Region query visits every member (`59D070` -> `59E950`); the rebuild keeps both behaviors. They are modern admission certificates around the recovered rendering pipeline, not recovered native collision algorithms.

An active texture leaf stores one complete framed `RCVOffscreen`, raw `RCString` metadata bytes, full flags, an ordered nullable reverse-face list, integer origin, four raw float32 transform fields, and a suffix. The archive codec retains the text bytes without recoding. Projection admits embedded images with dense canonical 1-bit, 32-bit, or 64-bit tile storage; image resolution is metadata and need not equal the owner DPI. Every required image tile must exist and have its canonical byte size. Empty images, sparse or missing tiles, unknown address modes, zero or nonfinite scales, nonfinite rotation or shear, and cursor conversions outside the signed integer domain reject projection while preserving the source archive for save.

The sampler constructs the inverse transform in source operation order: `S^-1 H(-shear) R(-degrees) T(-origin)`. Rotation and shear inputs remain float32 bit patterns; the angle uses the exact binary64 radians factor `0x1.1df46a2529d39p-6`, and the reciprocal of each float32 scale is formed in binary64 without an intermediate float32 reciprocal. Matrix coefficients and transformed coordinates use binary64 operations. Native `RCMatrix2D::MultiplyPoint` converts transformed coordinates toward zero before addressing the image. Repeat corrects negative signed remainders into the image extent; clamp clips to the nearest edge. The sampler deep-copies the image into a private snapshot after owner admission, so a writable source alias cannot change a running render. Faces sharing one material use one immutable prepared snapshot.

The x87 `FSIN`/`FCOS` argument-reduction C2 branch leaves the input value in the x87 stack when the absolute radian argument is at least `2^63` (Intel SDM Vol. 2A, `FCOS` p. 440 and `FSIN` p. 490). The modern projector rejects that angular domain before calling the host math library and retains the raw CEL leaf. For the stored rotation float32 field, `0x61e52ee0` is below the boundary and its adjacent bit pattern `0x61e52ee1` is above it. This is a defined modern admission boundary; it does not simulate the original x87 branch or claim an extreme-angle pixel result. [Intel SDM Vol. 2A](https://cdrdv2-public.intel.com/868140/253666-089-sdm-vol-2a.pdf).

Texture queries use the global AA2 logical sample coordinate multiplied by eight plus the owner origin multiplied by sixteen. They have no half-pixel offset. Admission follows actual routed row intervals, including zero-coverage tail queries and the `floor(right)` query used when the physical partial-edge write pointer advances. It does not substitute the whole context rectangle or an advanced physical pointer for the native logical query coordinate. The document path certifies and budgets active materials and faces across the owner before decoding each unique image once.

An active gradation leaf carries raw flags, integer raw-coordinate endpoints, a float32 minor-radius ratio, and an ordered list of stop references. Each stop supplies four Color64 WORD channels and a raw float32 position. Type 1 is linear; Type 2 is elliptic and requires a nonzero axis and positive finite ratio. Stops must be nonempty, finite, and nondecreasing; equal positions and positions outside `[0, 1]` are retained. Type 1 ignores the ratio. The sampler preserves full Color64 WORD channels and does not sort or clamp stops.

The sampler validates the source material, then stores a private immutable copy of the flags, endpoints, ratio bits, and complete ordered stop chain. A caller may keep a mutable alias and edit or clear its material after construction; that cannot change the prepared sampler. Stop order, raw float32 position bits, and Color64 word values remain significant for typed equality and sampling. Owner preflight bills both the supplied stop occurrence and the immutable sampler copy before expansion, then bills each face occurrence against the aggregate stop limit.

The sampler uses binary64 operations with explicit float32 stores and the source-derived 16x16 dither table. Dither selections `0x10`, `0x20`, and `0x40` use float32 coefficient bits `0x37a7c5ac`, `0x38a7c5ac`, and `0x399d4952`; other high-nibble values add no dither coefficient. For Type 1, squared axes at or above `INT_MAX` use a full binary64 projection path; smaller axes use the recovered integer dot product saturated to `[-INT_MAX, INT_MAX]`. Type 2 uses the recovered angle/radius operations, including float32 degree constant bits `0x42652ee0` and the binary64 radians factor `0x3f91df46a2529d39`. These calculations are checked against literal source-derived cases, but the original Windows floating-point and trigonometric runtime pixel output is not verified.

## Face sampling and owner composition

The direct geometry renderer accepts fixed-linear Model flags `3` and fixed-quadratic flags `2`. It checks vertex and model references, connected spans, identity-closed loops, side ownership, finite bounded coordinates, and checked integer coefficients. It does not prove that caller-supplied contours are planar, simple, or correctly nested.

For each quadratic span, the renderer estimates its length from four chords evaluated at `t = 0.25, 0.5, 0.75, 1`. Its shared 1x/2x sampler step is `trunc(binary64(binary64(DPI * 16) * 0x1.0204081020408p-5))`; the binary64 hexadecimal literal is the exact source value of native constant bits `0x3FA0204081020408`. It chooses at least two subdivisions from that step, then computes float32 `h = 1/n` and float32 `t_i = i*h`. Replacing the literal with the shorter decimal `0.03149606299212598` compiles to adjacent bits ending in `0x0407`; at 3.96875 DPI that substitution changes the subdivision count. This does not establish a pixel difference between the native literal and the separate `4/127` approximation.

The direct AA1 geometry API is solid-only. It writes each covered integer pixel directly and returns a coverage mask; an alpha-zero pigment still overwrites that covered pixel. Gradation and texture materials are admitted by the ordinary owner-plane AA2 API, which creates fresh scratch for each plane, visits planes in reverse order, and composes each painted scratch into one companion surface. Full-sample assignments overwrite scratch, while the partial-edge writer returns without changing the old sample when the incoming alpha is zero. The owner resolves each final 2x2 group once into a single raster and skips alpha-zero scratch samples between planes.

The AA2 owner arithmetic is depth-sensitive. At depth 32, pixels are byte-expanded RGBA. At depth 64, cross-plane composition operates on words; its mixed-alpha sample path retains the original low-byte truncation behavior, while the empty-destination shortcut copies the full source words. During AA resolve, depth 32 weights samples by the alpha byte and depth 64 weights them by the alpha high byte; the resolved alpha separately sums the full sample alpha words before shifting by two. This is not a simple four-sample average. The resulting raster stores only nonzero-alpha pixels, so its tile presence is not a substitute for a per-sample overwrite mask.

The owner renderer receives an already admitted context with the same DPI, base scale 16, oversample 2, and output depth 32 or 64. The normal-cache document adapter requires owner opacity mode 1 or 4 and full owner opacity. Paint children accept modes 1 through 5 and density 0 through 100; their saved materials supply the rendered colors independently of those child settings. The adapter requires owner family `0x21200000` or `0x20800000`, matching owner and document DPI, and a 32/64-bit owner. The owner must pass the zero-`Length` position check. Every sibling plane, including hidden siblings, is validated before rendering: supported face aliases must have no raster and zero position; a plane may match owner dimensions/depth/resolution, or carry the native ratio-16 tuple: depth zero, resolution `binary64(DPI * 16)`, and width and height either both zero (constructor state) or exactly 16 times the owner dimensions (state after a Document geometry worker). These tuples are valid for planes with nonempty faces as well as empty planes. Only after validation are invisible face planes excluded from publication. A Paint `0x22100001` plane with opacity mode 4 renders exactly like a mode-1 plane: native `62FC10` -> `646E20` -> `5987E0` draws its saved solid, Gradation, and Texture materials with their stored colors, and the grayscale projection of native `66FD10` applies only to new Fill input (see the [Vector Paint Menu Contract](vector-paint-menu-contract.md#32-color-projection-and-the-face-write)). The `has_unrendered_content`, full composite, and `composite_pixel` routes share this prepared owner. Both Paint aliases `0x22100001` and `0x22100002` follow this material rule. Owner modes 2, 3 and 5, or non-full owner density, use the complete [native image output](native-image-output-contract.md) route; `has_unrendered_content()` validates that route independently of Fill editing admission. Line siblings retain their density-100, mode-1 normal-cache certificate. Owner mode 4 uses the same normal RGBA terminal as mode 1 (`63C4A0`); document image output continues below it, while the main Preview stops after drawing it. The separate stack and cache-construction boundaries are defined in the [Vector Paint Menu Contract](vector-paint-menu-contract.md#361-ordinary-image-and-main-display-consumption). Pure-line (`0x21110001`, `0x21120001`) and vertex-line (`0x21210001`, `0x21220001`) siblings may carry Lines; see [Mixed Line and Face composition](#mixed-line-and-face-composition).

The owner renderer queries a gradient at `logical_sample * 8 + owner_origin * 16` in raw coordinates. It uses no half-pixel center offset. Depth 32 adapts complete Color64 samples from their high bytes; depth 64 retains the WORD lanes. For a fractional span, the physical write pointer advances after the first partial sample, even when both ends have the same floor; the final material query still uses `floor(right)`. Fractional depth-32 gradient writes use `648280`: each RGB channel passes through two blend rounds, with the intermediate truncated to a byte. Fractional depth-64 writes use `6483C0` DWORD arithmetic, including 32-bit unsigned product/add wrap; a wider 64-bit sum changes the result. These writers differ from the solid partial-face routine. Gradient stop occurrences are charged before material expansion, including chains referenced by multiple faces.

Paint planes retain their native ratio-16 metadata even after they contain face geometry: the adapter accepts depth zero with resolution `binary64(DPI * 16)` and either zero dimensions or owner dimensions times 16, and also a tuple matching the owner dimensions, depth, and document DPI. Its position check accepts the native null `Length` value `(0, -1, 0)` or zero values with supported units and finite positive references. It validates raw archive and border references, but the border collection is stored at a separate owner location and is not walked as an ordinary paint plane during normal composition. Face-associated border regions still participate in graph ownership and active-face topology certification; unrelated border vertex/model pools are not rejected merely for being nonempty. Owner translation is applied only when the derived raster is placed into the document composite. A hidden owner contributes no pixels.

For material type 4, depth-32 edges use the standard single-pass byte writer `648180`; depth-64 edges use `6483C0` DWORD arithmetic with its unsigned 32-bit wrap. These differ from depth-32 gradation's two-pass `648280` writer. The 64-bit writer is not widened to a 64-bit accumulator, and texture image DPI does not scale the sampled image.

## Mixed Line and Face composition

Paint (`0x21200000`) and Select (`0x20800000`) owners render their nonempty Line and Vert-Line siblings together with their Faces. `DocumentData::composite`, `composite_pixel`, the production image fallback, CEL previews, and PNG 8/16 output all consume the same mixed graph.

```text
validate complete owner base graph once (Line, Vert-Line, Border, Faces, materials)
        |
reverse saved planes, one AA2 scratch + companion for the owner
        |
   per plane: forward LC occurrences and Face occurrences in saved order
        |      LC color from the LC record; saved LC/MC four-comparison gates
        |
   one flush per plane into the companion
        |
one final owner resolve
```

- **Admission.** The owner projects its retained Paint base once and validates complete Line, Vert-Line, and Border ownership. A plane with an empty reference list skips full-graph projection; a nonempty plane precharges its record-index work. Hidden children take part in full certification; publication filters by visibility. Child metadata, transforms, opacity, and owner bounds keep the rules above.
- **Lines.** The LC color comes from the LC record, not the plane Common color. Line and Model gates are the exact saved raw four-comparison gates, including collapsed or inverted in-block rectangles; saved CPs are read without reconstruction (the stored-profile policy of the [Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md#43-stored-line-projection)).
- **Faces.** Faces keep the derived router support domain of the Face renderer; Shape owners keep their separate saved gates and per-command flush.
- **Resources.** The executor charges the union of the real physical Line and Face blocks, so a short Line and a small Face on a large owner stay cheap; whole-frame resolve accounting is omitted, while boundary-admission tile and point work stays charged. Logical tiles, the native mask envelope, scratch, expanded geometry, routing, and per-plane composition share the modern work and storage caps before output publication. Texture inverse ownership is validated before raw leaves move into owning recipes, and image decompression happens after the combined admission.
- **Attachments.** Before projecting any Line plane, the decoder compares each live Vertex's nonnegative adjacency set with all SC endpoint references in the complete shared base archive, including hidden siblings, empty Line lists, and the separately stored Border; a Face-only Paint owner runs the same check. Negative sentinel slots and repeated same-identity slots keep their stored meaning, and endpoints shared across different Models are legal. A Vertex claiming adjacency to an SC that does not end at it makes the owner unrendered; the codec still keeps and saves the bytes.
- **Controls.** A linear SC's control is inactive: transient Line and Face carriers normalize it to the start point while the archive keeps every raw control word, including `INT_MIN` and `INT_MAX`. Consumed quadratic controls must stay in the bounded raw domain.

At depth 64, full-sample composition (`648000`) truncates WORD channels and alpha to their low byte, the fractional writer (`6483C0`) keeps WORD data, and the resolve (`649290`) weights samples by `alpha >> 8`; the four-sample result therefore differs from a word average.

## Geometry and rendering admission

Document geometry (Image Size, Trim, Image Resolution) and the renderer admit Paint owners under separate policies; see the [Document Geometry Contract](document-geometry-contract.md). Geometry validates every plane's topology lists, including hidden siblings and the separately archived Border, in independent vertex, Model, Line, Region, Face, Gradation, and Texture identity domains. A Face and its material need not share a plane for geometry. Geometry also applies a strict reciprocal-reference check: every Face with a positive material pointer needs a matching reverse occurrence in that material.

The renderer is narrower. It still requires the owner and plane metadata, opacity, same-plane material ownership, and certified topology described above. A successful geometry change therefore does not make an owner drawable; an owner the renderer refuses keeps its archive and saved preview.

Image Resolution transforms Gradation endpoints and Texture origins and bases before the renderer sees them. It rewrites only typed coordinate and scalar fields; the framed embedded image, its RCString metadata, flags, reverse-face lists, GradNodes, and suffixes stay byte-identical. Embedded images are not decoded or canonicalized by geometry and are serialized without host Optimize.

## CEL print cache consumption

The independent [CEL print consumer](text-font-backend-contract.md#pure-text-cel-print-image) admits Paint/Select at owner32/64 with finite positive owner DPI within cache context bounds and the same six child families and geometry/material certificate. It regenerates an owner-sized normal2 cache with minimum-width/style disabled, then, at matching DPI, applies raw owner XY, density or opaque mode2 once through the print actual32/64→32 typed terminal. Hidden owners participate, hidden children skip only after whole-graph admission, and modes2/4 never stop lower owners. Typed owner position is not a print placement input. Border remains validation-only. The final white-paper transfer retains nonzero-alpha complement RGB.

A throwing private preparation path is shared with the compositor, whose original full-density/mode1-or4/zero-position admission and optional failure policy remain. Print passes cumulative storage into material projection before eager texture decoding and adds a conservative work allowance for the renderer's repeated preparation. Face-only and mixed LC backends keep their distinct query bounds. Costs, rendering and bounded projection boundaries propagate cancellation without changing the saved graph, runtime cache extent or history.

The static print slot is `62E720`; the normal cache producer is `62E800→62FC10`, independently of ordinary Line's Common-mask path. Original normal1/2 AA selection and dynamic cache history are outside this bounded producer policy. At matching DPI, every mode maps the resolved cache once; opaque transfer also retains present-sample arithmetic at blank samples because the private first-load cache owns white A0 backing in every logical block, including padding. Normal2 compose1 preserves that initial white when resolved alpha is zero. Missing blocks are completed without changing existing renderer tiles or applying Optimize. Exact static anchors, literal colors, actual QImage tests and validation commands are maintained in the linked print contract.

## LightTable normal1 reference source

The explicit Qt [LightTable source](light-table-render-contract.md#paint-and-select-reference-redraw) has an independent private Line/Face program with default Normal1 and explicit AA2 quality. It admits Paint/Select owner32-or64/finite-positive owner DPI within the reference context certificate/effective-density0..100/modes1..5 and the six child families, validates the complete hidden graph and Border, and uses the same structurally validated native Face walks and materials1/2/4. In either reference quality, only child visibility selects rendering; its raster-only Common fields do not size, place, recolor or modulate the target. Ordinary AA2 document/print metadata admission stays unchanged.

`62F4A0` redraws document-sized target32 scratch with raw owner XY inside geometry, then transfers it at XY0. With Normal1 selected, reverse children, reverse LC and forward all saved Faces compose under existing alpha directly, including within one child. Normal1 A0 leaves prior pigment unchanged; per-child AA2 overwrite/companion/resolve and the solid-only direct AA1 coverage API are separate. Paint does not inherit Shape's first-Region-Face rule. Material query steps are raw16 at normal1 and raw8 at AA2, with no half-pixel shift. The stored router/LC gates and bounded topology certificate remain in force.

Both reference qualities route Face-only, mixed and empty owners through the joint preparation path. Raw Texture leaves remain deferred recipes until complete Line/Face/query/resource admission; the existing eager Face-only AA2 path is unchanged. Scratch dimensions, block routing and work charges follow the selected sample factor; AA2 calculations/flush behavior retain their previous formulas. Normal1 is limited to target32; its WORD target remains outside admission. A missing runtime carrier rejects safely after full admission. A conservative second preparation allowance, dense tile metadata and initialized white A0 backing/padding join preceding owners in the shared ledger. Cancellation and failure publish no source; native bytes/runtime caches/history remain unchanged. Root copy, Adjust, source normalization and later rows are defined in the linked LightTable contract, with exact static anchors and focused validation. The [explicit quality overload](light-table-render-contract.md#explicit-direct-vector-quality) selects the native flag200 AA2 branch; app preference wiring and original runtime pixels remain separate. PreviewOptions gains a public field and C++ consumers must rebuild; native schemas are unchanged.

The shared [reference owner terminal](light-table-render-contract.md#vector-reference-owner-density-and-modes) applies effective density0..100 and numeric modes1..5 once after resolve/Adjust. Owner2 forces opaque100 and ignores root copy only at the leaf; modes1/3/4/5 retain normal child-mode1 transfer. Global copy/straight, complete density0 admission, Paint212 density100 override and later row opacity retain their separate roles.

The [owner64 direct source](light-table-render-contract.md#direct-reference-owners-with-depth64) also redraws serialized Paint/Select64 in actual target32, using the same joint deferred Line/Face program in both qualities. Material precision, costs and the typed transfer follow actual target32; saved owner64 and child raster metadata do not promote this temporary to WORD output. The distinct [Ruler/Shape WORD reference](light-table-render-contract.md#stored-reference-caches-with-depth64) preserves actual64 cache materials and resolve before typed32 transfer; it does not borrow this direct redraw format. Mixed DPI and other cache consumers retain their own admission.

The [translated reference material profile](light-table-render-contract.md#translated-paint-and-select-material-queries) uses the native affine context at nonzero owner XY. Geometry moves by owner XY, gradients query global target raw coordinates, and Texture composes the context inverse before its material inverse in native order. XY0 retains its no-matrix path. Both owner depths/qualities and Face-only/mixed programs share complete deferred query/resource admission; stored-cache consumers and mixed DPI remain independent.

The [Ruler/Shape WORD print consumer](text-font-backend-contract.md#cel-word-caches-for-ruler-and-shape) independently admits actual32/64 stored caches before a target32 paper transfer. It retains its first-Face/extension draw policy and separate finish. The independent [Paint/Select WORD print profile](text-font-backend-contract.md#cel-word-caches-for-paint-and-select) preserves all-Face/per-child flush and actual-depth accounting; printing uses saved Paint212 density rather than its reference-source override.

The [Temp WORD print cache](text-font-backend-contract.md#cel-word-normal1-cache-for-temp) separately consumes owner-sized actual32/64 normal1 LC pixels. Its private WORD producer retains compose-created A0 RGB for opaque/Adjust transfer, while direct LightTable target32 and other output publication policies remain independent. Eight-byte backing uses the shared Plain1x cost plan.

The [Line/Vert WORD print dispatch](text-font-backend-contract.md#cel-word-cache-dispatch-for-line-and-vert-line) has an independent actual64 fresh-cache certificate: real Raster8 masks take the native target64 default skip, leaving white/A0 for the ordinary or opaque/Adjust terminal. It retains full preparation and eight-byte costs; normal display remains32-only, and direct LightTable redraw uses its separate target32 LC material path.

The [Temp higher-DPI print profile](text-font-backend-contract.md#cel-temp-caches-at-higher-dpi) prepares owner32/64 caches at actual owner DPI before the exact2/4/8x scaled source-depth skip. It preserves lower content even in mode2; same-DPI output and direct LightTable redraw retain their independent terminals, and full admission/resources/cancellation still precede the skip.

The [Line/Vert higher-DPI print profile](text-font-backend-contract.md#cel-line-and-vert-line-caches-at-higher-dpi) retains actual owner DPI for both Raster8 preparation and formal cache32/64, then takes the outer exact2/4/8x color-cache skip. It leaves lower content visible even in mode2, while same-DPI terminals, display and direct LightTable retain their own profiles; complete resource and cancellation behavior remains active.

The [Ruler/Shape higher-DPI print profile](text-font-backend-contract.md#cel-ruler-and-shape-caches-at-higher-dpi) prepares the actual owner-sized32/64 cache at owner DPI, retaining local raw8 material queries and complete resource admission. The outer exact2/4/8x wrapper skips that color cache in every mode, leaving lower content and the Frame postpass independent. LightTable and same-DPI print retain their own terminals.

The [Paint/Select higher-DPI print profile](text-font-backend-contract.md#cel-paint-and-select-caches-at-higher-dpi) prepares actual32/64 owner-sized caches at owner DPI while retaining strict owner-relative child metadata, local material queries and eager/deferred Texture admission. Exact2/4/8x outer wrappers skip the color cache without opaque fill or cache table lookup. Same-DPI print, direct LightTable redraw, lower content and Frame keep their separate terminals.

The [complete vector print DPI selector](text-font-backend-contract.md#cel-vector-caches-with-the-complete-dpi-selector) admits finite positive owner DPI within each existing cache-context/graph/material/resource certificate. Exact same-DPI color transfer remains independent; every nonmatching-DPI actual32/64 cache completes preparation before a source1-wrapper skip or native default no-write path. Source1 General sampling, LightTable, display and dynamic cache histories retain their own boundaries.

The explicit [General LAYP print session](text-font-backend-contract.md#general-layp-print-session) selects the current mode4 raster and its independent BYTE/WORD alpha-gray leaf. It preserves actual-format fragment cursors, owned padding reads and strict physical bounds, while ordinary Text colors, Frame and complete Adjust planning remain separate. Existing overloads keep Color; the explicit QImage route works without fonts for General-only graphs and rejects unsupported producers instead of falling back.

## Resource and failure behavior

The codec validates section sizes and signed counts for pools and references. Projection checks expanded vertices, spans and members per plane. The document adapter includes hidden siblings in its checks. Rendering accounts for the Face graph, materials, routed points, tiles, masks, scratch data and work. Texture source and snapshot bytes are both counted before copying. Dimensions and pixel counts follow [resource accounting](resource-accounting-contract.md).

The renderer prepares geometry, scanline routing, and bounds before output allocation. It polls the stop token while preparing and painting; cancellation throws from the lower API. Invalid structure or unsupported profile throws `invalid_argument`; exhausted limits throw `length_error`. The document adapter converts those admission failures into “unrendered content” so callers can retain the saved preview rather than emit an incomplete composite.

## Current integration and boundaries

Several operations mutate Paint archives; each has its own admission, which is narrower than or different from rendering:

| Operation | Contract |
|---|---|
| Consecutive Fill: Face writes, Include 1 Line runs, LightLine and gap prepasses, common-boundary materialization | [Consecutive Fill Core Contract](consecutive-fill-contract.md#vector-paint-targets) |
| LCOL: whole-object recolor, Line cuts, Partial Face patches | [Vector Line Color Contract](vector-line-color-contract.md) |
| LineWidth on the Paint base Line graph | [Vector Line Width Contract](line-width-contract.md) |
| Vector Eraser Point, Whole, Trim on pure-Line children, from rectangle packets or Square and Circle gesture masks; grouped Whole and Trim Region Face delete on Paint children from actual 4x gesture masks | [Vector Eraser Contract](vector-eraser-contract.md) |
| `EDIT_FILL` (including mode-4 Fill on `0x22100001`) and `EDIT_CHANGEGRAY` Face recolor; `EDIT_CHANGEGRAY` pure-Line recolor; marked, FullPlane, and spatial `EDIT_CLEAR` grouped Face delete; Pure-Line `EDIT_CLEAR` (FullPlane, marked Whole and Trim, Point, and ALL Point) with one Region repair | [Vector Paint Menu Contract](vector-paint-menu-contract.md) |
| Vector Brush release: hard Square or Circle 4x pattern mask traced into new Faces of the target Paint plane | [Vector Brush Contract](vector-brush-contract.md) |
| Shape, Polyline, and LINE/CURV output, including selected pure-Line output | [Vector Tool Output Contract](vector-tool-output-contract.md) |
| GRAD: one new Gradation material replacing target Face materials | [GRAD Core Contract](gradation-contract.md#vector-paint-targets) |
| JointLine on Paint `0x21200000` owners: ordered Border Region connectors | [Vector Line Edit Contract](vector-line-edit-contract.md#36-paint-region-jointline) |

Production Face projection keeps its active-material admission, structural validation and bounded native scanline preparation after such an edit: an owner whose remaining materials or contours fall outside this contract keeps its archive and saved preview. The tool and Eraser adapters run the actual consumer costs before publishing, so they refuse such an output instead of publishing an unrendered owner.

`DocumentData::has_unrendered_content` admits the owner only when the whole owner, active materials, and siblings pass bounded projection and render-plan checks. `DocumentData::composite` derives temporary pixels on demand. Production image export checks for unrendered content and rejects an incomplete document rather than silently exporting only the supported subset. CEL save preserves the original owner and plane sections; the derived face raster is not written back into those source fields.

GUI interaction and original PaintMan runtime pixels are not claimed; nonempty texture faces have no original-runtime comparison. The product target is PaintMan 6.6.0, the version of the available original static binary (6.6.0.0).

Implementation entry points are `include/retas/vector_face_archive.hpp`, `src/io/cel/vector_face_archive.cpp`, `include/retas/vector_face_render.hpp`, `include/retas/vector_texture.hpp`, `src/vector/render/vector_face_render.cpp`, `src/vector/render/vector_texture.cpp`, `src/document/document.cpp`, and `src/cli/process.cpp`. Relevant suites are `tests/vector_face_archive_contracts.cpp`, `tests/vector_native_face_topology_contracts.cpp`, `tests/vector_zero_area_line_hole_contracts.cpp`, `tests/vector_face_render_contracts.cpp`, `tests/vector_texture_contracts.cpp`, `tests/vector_paint_document_contracts.cpp`, `tests/vector_stored_line_contracts.cpp`, `tests/vector_document_geometry_process_cli_contracts.cpp`, and `tests/process_cli_contracts.cpp`. These suites use independent constructed archive literals and source-derived expected pixels; they are not original-runtime golden comparisons.

The same explicit [Line/Temp LAYP print dispatch](text-font-backend-contract.md#line-and-temp-layp-print-dispatch) fully prepares the certified caches, then omits ordinary Line/Vert transfer while Temp retains colored normal1 LC output. Active child selection does not gate these families; complete hidden/null admission, actual32/64 costs and cancellation, DPI default skips, single Adjust and real QImage/font-capability branches remain intact. Paint/Select/Ruler/Shape uses the independent activity/RTTI gate below.

The [Paint/Select/Ruler/Shape LAYP print gate](text-font-backend-contract.md#paint-select-ruler-and-shape-layp-print) admits their existing actual32/64 cache certificates, fully prepares safe branches and omits final transfer. Active invalid selection or mode4 vector children reject before cache-null/visibility because their native RTTI cannot produce a Raster plane. Complete materials, hidden admission, resources and cancellation remain shared; General gray, Temp color, Text and Frame keep independent terminals.

The [bounded NotPrint span](text-font-backend-contract.md#notprint-membership-with-original-source-indices) selects output by full owner family while preserving original indices and complete Adjust binding. Excluded certified vectors still prepare caches; excluded Text avoids font production and excluded Frame creates no plan. Safe full-list membership is an explicit modern repair of the native first-entry loop; CPU and actual QImage share costs, cancellation and retained-owner Color/LAYP terminals.

The [stored LightTable cache DPI dispatch](light-table-render-contract.md#stored-reference-cache-dpi-dispatch) prepares Ruler/Shape32/64 at actual owner WH/depth/DPI, then omits every nonmatching-DPI RGBA transfer within the existing producer bounds. Complete resources/cancellation, global copy, Shape-versus-Ruler root counting, whole-source straight and later row mapping remain independent; None/model and the separate direct-vector redraw certificates remain independent.

The [Line/Vert/Temp mixed-DPI LightTable redraw](light-table-render-contract.md#line-and-temp-reference-dpi-redraw) uses target-sized32 geometry with staged owner/target scale, native NULL or affine conversion and scaled raw XY. Saved LC material/profiles, full hidden admission, shared resources/cancellation and scalar/Adjust/root/row order remain certified; generic/display/print admission stays independent; Paint/Select uses its separate material certificate below.

The [Paint/Select mixed-DPI LightTable redraw](light-table-render-contract.md#paint-and-select-reference-dpi-redraw) shares target32 geometry scaling with Line/Temp, while global material queries preserve the native reciprocal stages even at zeroXY. NonzeroXY Texture retains fixed1/16 context-inverse composition before its material inverse. Full hidden/deferred/query/resource admission, cancellation and scalar/Adjust/root/row order remain intact; None/model, generic/display/print and stored Shape consumers stay independent.
