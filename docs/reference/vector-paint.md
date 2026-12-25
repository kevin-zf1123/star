# Vector paint in CEL files

[简体中文](../zh/reference/vector-paint.zh.md) · [Documentation](../README.md)

A painted area has three parts. A Region describes the boundary and holes, a Face assigns a material to that Region, and a child plane lists the Faces to draw. Several planes can color the same Region. To diagnose a missing fill, follow those links from the plane and check the material before changing any vertices.

Use [Fill, ChangeGray and Clear](vector-paint-commands.md) to edit the graph or [color selection and recoloring](vector-color.md) to find matching strokes and cut out a patch. [Vector paths](vector-paths.md) covers the shared geometry and CEL save policies.

## Inspect a Paint layer

The following C++ function counts solid, gradient and texture records across a decoded Paint or Select layer, including hidden and unlisted Faces. To count the Faces drawn on one plane, follow that plane's first list instead. The [archive declarations](../../include/retas/vector_face_archive.hpp) and [decoder](../../src/io/cel/vector_face_archive.cpp) define both representations.

```cpp
#include "retas/vector_face_archive.hpp"
#include <array>

std::array<std::size_t, 3> material_counts(const retas::Layer& layer) {
    const auto graph = retas::decode_vector_paint_archive(layer);
    std::array<std::size_t, 3> counts{};
    for (const auto& record : graph.faces) {
        switch (record.value.flags & 15u) {
        case 1: ++counts[0]; break;
        case 2: ++counts[1]; break;
        case 4: ++counts[2]; break;
        }
    }
    return counts;
}
```

For the four rectangles from [`source()`](../../tests/vector_paint_menu_cli_fixture.hpp), the result is `{1, 2, 1}`. Two Faces point to the same gradient. Replacing one leaves the gradient live. Replacing the other removes the last backlink and releases the gradient and its exclusive stops.

### Layer and plane identifiers

| Role | Family | Data in `specific` |
|---|---|---|
| Paint or Select layer | `0x21200000`, `0x20800000` | Shared pools and a separate Border |
| Paint plane | `0x22100001`, `0x22100002` | Ordered Face, Gradation and Texture lists |
| Pure-Line plane | `0x21110001`, `0x21120001` | Line list. The Border owns the shared topology. |
| Vert-Line plane | `0x21210001`, `0x21220001` | Vertex and Model lists plus a Line list |

The outer section in `Layer::specific` holds the core followed by the Border. The core stores two headers with six high-water values each, then the two pool bodies. A record ID belongs to one pool. Look up records by ID because the array index can differ. The Border stores its Common fields first, then a topology section containing Vertex and Model lists, followed by the Region IDs. The renderer uses it to resolve ownership without drawing it as a child.

| Pool | Record | Fields to check |
|---|---|---|
| 0 | Vertex | Raw XY and incident subcurves |
| 1 | Scale | Width scale and parameter as raw 32-bit values |
| 2 | Subcurve (SC) | Endpoint IDs, control XY, parent Model and ordered scales |
| 3 | Model curve (MC) | Ordered SCs, flags, Line, two side kinds and IDs, eight cached scalars and two CrossPoints |
| 4 | CrossPoint | Endpoint profile words |
| 5 | Line (LC) | Ordered `(MC, selector)` pairs, half-width bits, Color64 and saved bounds |
| 6 | Loop | Standalone directed boundary, parent Region and saved bounds |
| 7 | Region | Embedded outer Loop, hole Loop IDs and ordered Face IDs |
| 8 | Face | Region ID, flags and a payload selected by the low four bits |
| 9 | GradNode | Color64 and the bits of a Float32 stop position |
| 10 | Gradation | Flags, stop and Face lists, axis endpoints and minor radius ratio |
| 11 | Texture | Framed image, raw RCString, flags, Face list, origin and four Float32 transform fields |

`decode_vector_paint_archive` checks section sizes, counts, IDs and typed references. `encode_vector_paint_archive` retains order, scalar bits, negative references and suffixes at their respective boundaries. The three material pools keep raw payloads until a consumer needs them. The codec can round-trip a malformed, unused material record. An active material needs a live same-plane owner, reciprocal Face links and exclusive gradient stops.

Only tag 1 stores inline `AAAABBBBGGGGRRRR` with four 16-bit channels. Tags 2 and 4 store a signed material ID. `store_vector_paint_archive` publishes the encoded bytes and the nonzero colors held for non-solid Faces in `Layer::runtime_vector_face_colors`. Retiring a Face or making it solid drops its entry. Saving leaves the live map intact and reopening starts with an empty map. See the [runtime color cases](../../tests/vector_face_latent_color_contracts.cpp).

## Follow a boundary

A nonzero selector follows SCs from A to B. Zero traverses them in reverse order from B to A with the original controls. The embedded outer and standalone hole Loops have separate identities. Each side of an MC must agree with its Loop. A single Loop can retain repeated occurrences in storage. Two different Loops cannot claim the same side. The set of nonnegative SC references at each Vertex must match the actual incident endpoints, including hidden siblings.

The [production projector](../../src/io/cel/vector_face_projection.hpp) follows the stored walk. It checks connected spans, closure by Vertex ID, side ownership and numerical bounds. Only MC bit 0 selects a linear span (set) or quadratic span (clear). The temporary Model uses `(flags & 1) | 2`. Linear controls become the first endpoint in the temporary graph. Quadratic controls must lie within ±134217727 raw units. Width and mark bits stay in the archive.

An empty outer with an empty or inverted saved box describes the exterior. Region queries cover the complement of its holes, while that Face contributes no pixels. A positive saved box on an empty chain fails validation. When both sides of an MC belong to the same Loop, scan conversion skips that edge. A Region query still sees it. A block without routed points can therefore miss its fill when its center lands on an internal line. A Line plane can still draw the stroke there.

### Optional contour checks

Use `project_vector_paint_plane` or `project_vector_paint_planes` when the caller needs a stronger check on drawn contours. Both validate ownership across planes. The second returns a slot per child in saved order and leaves non-Paint slots empty. A contour that renders in a document can still fail these checks. The [archive tests](../../tests/vector_face_archive_contracts.cpp) and [native traversal tests](../../tests/vector_native_face_topology_contracts.cpp) exercise the distinction.

A simple boundary needs at least two spans and nonzero signed area. For endpoints $A,B$ and control $C$, the checker accumulates six times the signed area in signed 128-bit arithmetic. Each term is a two-dimensional cross product.

$$
6S = \sum_{\mathrm{line}}3(A\times B)
   + \sum_{\mathrm{quadratic}}(A\times B+2A\times C+2C\times B).
$$

Two curves can enclose a lens even when their chords enclose zero area. The checker separates control hulls, subdividing ambiguous nonadjacent pairs exactly at dyadic midpoints to depth 16. Containment uses chord parity where the query point lies outside the closed control hulls. An unresolved test, a backtracking collinear quadratic, a crossing or an overlap fails. Temporary subdivisions leave saved paths intact.

| Contour | Additional rules |
|---|---|
| Ordinary holes | Strictly inside the outer, mutually disjoint and unnested |
| One repeated outer Vertex | No explicit holes. The two simple cycles nest, have opposite orientation and meet with nonalternating tangent rays. |
| Internal line traversed twice | Each Model occurs once per direction. Linear edges form one connected tree with $E=V-1$. A curved component must be an unbranched open path. |
| Real hole with internal branches | Each attached linear tree has one root on the hole. Every other endpoint stays inside the outer and outside all real holes. |
| Undrawn neighboring Loop | Requires structural closure and reciprocal sides. It may revisit a joint or return along the same rod. |

## Sample materials and composite planes

[`VectorGradationSampler`](../../src/vector/vector_gradation.cpp) copies a nonempty, finite, nondecreasing sequence of stops. It preserves ties and positions outside $[0,1]$. Type 1 projects onto the axis. A zero axis gives parameter zero before dithering. For squared lengths below `INT_MAX` the dot product saturates at ±2147483647. At or above that boundary it uses binary64 projection. Type 2 measures radius in rotated elliptical coordinates and needs a nonzero axis and a finite positive minor ratio.

The 16 by 16 dither table uses Float32 coefficient bits `0x37a7c5ac`, `0x38a7c5ac` and `0x399d4952` for `flags & 0xf0` equal to `0x10`, `0x20` and `0x40` respectively. Other values add zero. The sampler clamps to endpoint colors outside the stop range. Between positions $p_0,p_1$ it truncates $65536(p_1-t)/(p_1-p_0)$ to obtain the lower color's weight. Each 16-bit channel uses the complementary weights and a final right shift by 16.

[`VectorTextureSampler`](../../src/vector/render/vector_texture.cpp) needs a complete, nonempty 1-, 32- or 64-bit image with every tile present. Its DPI is metadata. The sampler subtracts the origin, reverses rotation, reverses X shear and divides by each scale in binary64. The scales must be finite and nonzero. Shear and rotation must be finite. `rotation_bits` stores a single-precision angle in degrees. The sampler negates it, converts it to radians and checks that its magnitude is below $2^{63}$. Neither origin coordinate can be `INT32_MIN`. It truncates coordinates toward zero within the signed 32-bit range. Mode 1 repeats with corrected negative remainders. Mode 2 clamps to the edge. A prepared sampler owns a deep copy, shared for repeated uses of that material.

The [document compositor](../../src/document/document.cpp) prepares the complete owner, including hidden planes. Its ordinary AA2 cache accepts a 32- or 64-bit layer at document DPI, opacity 100, mode 1 or 4 and zero typed position. Child XY and typed positions must be zero. Children may match the layer's dimensions and depth, or have depth zero with dimensions both zero or both 16 times the layer's. Their resolution must be finite and positive. The editing commands impose stricter 16x metadata checks.

Paint children accept modes 1 through 5 and opacity 0 through 100. Saved materials supply their colors even in mode 4. Line siblings use mode 1, opacity 100, stored LC colors and saved LC/MC bounds. The normal cache applies the layer translation at placement. The main preview stops below an owner in mode 4, while document image output continues down the stack.

| Stage | Ordinary AA2 behavior |
|---|---|
| Prepare | Validate geometry and routed material queries before output allocation. Mixed Line/Face rendering defers texture decoding until it has checked the combined cost. |
| Sample | Estimate quadratic length with four chords. For 1x and 2x, the raw step is `trunc(binary64(binary64(dpi * 16) * 0x1.0204081020408p-5))`. At 144 DPI this gives 72. Curves use at least two subdivisions and Float32 parameters. |
| Address | Each axis uses `logical_sample * 8 + origin * 16` without a half-pixel offset. A partial trailing edge still queries `floor(right)` when the write cursor has advanced. Include zero-coverage tails in the range check. |
| Draw | Visit visible planes in reverse order and each plane's LCs or Faces in forward order. Full samples overwrite scratch even at zero alpha. A transparent fractional sample leaves scratch unchanged. |
| Blend | Composite each plane once into shared samples. At 32 bits, a gradient edge blends twice with intermediate byte truncation, a texture edge once. At 64 bits, fractional products and sums wrap at 32 bits. Mixed-alpha composition narrows to low bytes, while an empty destination receives full words. |
| Resolve | Resolve each 2 by 2 group once. RGB weights use byte alpha at depth 32 and the high alpha byte at depth 64. At depth 64, sum the four full alpha words and shift right by two for output alpha. |

[`render_vector_face_geometry`](../../include/retas/vector_face_render.hpp) handles a single solid at 1x and returns coverage, including transparent writes. `render_vector_face_planes` borrows its Face pointers through the call and produces a temporary AA2 raster. The [mixed renderer](../../src/vector/render/vector_render.cpp) works on the union of occupied Line and Face blocks. The derived pixels stay out of `Plane::raster`. [Vector rendering](vector-rendering.md) describes the other output paths.

## Restore layer content with Undo and Redo

The [Paint history manager](../../src/document/vector_paint_history.hpp) maintains a working copy of one bound layer, independent of the history stack. `Manager::ensure` reuses it by runtime identity and family. Switching owners or forcing a refresh creates a fresh baseline. Select needs explicit `select_paint` or a matching enabled binding. Whole-layer Select replacement invalidates that binding. Switching between drawing and painting on a compatible layer can transfer the cached pools, including retired slots.

1. `Manager::bind` captures the undo item from the baseline, then updates that window from the edited layer. It returns the layer with temporary marks consumed, the edit and an updated manager. The document publishes them together.
2. An absent damage rectangle selects all active pools. A supplied rectangle expands by 16 raw units on each edge with overflow checks. Even `{0,0,0,0}` describes a partial window, `{-16,-16,16,16}`. A nonpositive expanded window retains partial ordering but passes no effective rectangle to the walkers.
3. Partial capture walks Border MCs, Regions and child lists in order. It uses saved boxes, original spans and temporary `0x10000000` material marks. It saves complete LC ordering even outside the window. An independent Vert-Line child contributes all its geometry, including isolated vertices. The packet can refer to surviving records outside itself.
4. On first replay, `Edit::replay` captures the opposite state in the same window. It clears the receiving window and copies active records in pool order and ascending ID. Restored entries follow survivors. Partial replay verifies LC membership and restores complete order. Only a bound receiver with matching child count and per-index families also updates the baseline.

| Field | Value after typed replay |
|---|---|
| Common fields, suffixes, RCString | Keep receiving properties and existing suffixes. Fresh slots start with empty suffixes. |
| Vertices and MCs | Keep active Vertex coordinates, restore adjacency, copy coordinates for newly activated vertices. A null source side retains the receiving MC side. Negative nullable references normalize to `-1`. |
| Flags and colors | MC, Face, Gradation and Texture copy the low 16 flag bits. Only solid Faces copy the source color. Untouched non-solid Faces retain their live colors. |
| Material data | Partial baseline updates replace backlinks on existing materials while keeping their style. Full texture copies preserve sparse holes, present zero blocks and edge padding. An absent source image leaves an existing image intact. |
| Allocation | Release and reactivate fixed IDs on the receiver. Runtime high-water values follow these operations. Cached retired records can still supply references to a surviving Loop. |

The [implementation](../../src/document/vector_paint_history.cpp) rejects ambiguous reordered children, changed owner identity, conflicting ownership, malformed consumed references and limits exceeded during capture or merge. Active and retained slots count together against [`capacity::count`](../../include/retas/capacity.hpp). Callers stage the result privately and check the live document before publishing. A rejected or cancelled preparation leaves the existing history usable.

For an unexpected result, compare [material samples](../../tests/vector_gradation_contracts.cpp), [texture coordinates](../../tests/vector_texture_contracts.cpp), [coverage](../../tests/vector_face_render_contracts.cpp), [document pixels and reopened CELs](../../tests/vector_paint_document_contracts.cpp) and [history fields](../../tests/vector_paint_history_contracts.cpp) at the stage where the values first diverge.
