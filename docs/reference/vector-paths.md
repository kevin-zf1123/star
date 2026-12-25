# Vector paths in CEL and DGA files

[简体中文](../zh/reference/vector-paths.zh.md) · [Documentation](../README.md)

Start with the layer family when a stroke disappears, changes width after a copy or produces different bytes after a save. The layer owns the records. Its child planes list which records to draw and in what order. For an edit, choose a [stroke tool](vector-strokes.md). To compare actual pixels, choose a [rendering path](vector-rendering.md).

## Read the right archive

This C++23 example reads the stored line IDs and base half-widths of an ordinary drawing layer. Pass an existing layer from a decoded document. The result includes unreferenced records, so its size can differ from the visible stroke count.

```cpp
#include "retas/vector_geometry.hpp"
#include <bit>
#include <cstdio>

void inspect_lines(const retas::Layer& layer) {
    const auto archive = retas::decode_vector_line_archive(layer);
    for (const auto& record : archive.lines) {
        const float half = std::bit_cast<float>(record.value.half_width_bits);
        std::printf("id=%d  base width=%.3f px\n", record.index, half / 8.0);
    }
}
```

| Layer family | Decoder | Where to find the geometry |
|---|---|---|
| Line `0x22100000`, Vert-Line `0x24400000`, Temp `0x20000200` | [`decode_vector_line_archive`](../../include/retas/vector_geometry.hpp) | Six pools in the layer's `specific` bytes |
| Paint `0x21200000`, Select `0x20800000` | [`decode_vector_paint_archive`](../../include/retas/vector_face_archive.hpp) | The same six pools in `base`, six more for regions and materials, and a separate Border |
| Ruler `0x40004000` | [`decode_vector_ruler_archive`](../../include/retas/vector_extension_archive.hpp) | A line archive in `base` plus Ruler records |
| Shape `0x40002000` | [`decode_vector_shape_archive`](../../include/retas/vector_extension_archive.hpp) | A Paint archive in `paint` plus Shape records |

Use `VectorPoolRecord::index` to look up an ID. The vector holds records in archive order, with gaps in the IDs. A pool containing IDs 2 and 90 has two elements. Indexing element 90 would go out of bounds. Keep each record's `suffix` with its ID.

The child family determines which lists to read. Pure Line uses `0x21110001` or `0x21120001`, Vert-Line uses `0x21210001` or `0x21220001`, and Paint uses `0x22100001` or `0x22100002`. For combined Ruler and Shape children, `vector_extension_plane_references` reads both the supporting lists and the extension list. Several extension records can refer to the same Line or Region. The [extension codec tests](../../tests/vector_extension_archive_contracts.cpp) cover these references and the separate Shape Border.

## Follow one stroke through the pools

The first six pools in file order are Vertex, Scale, Subcurve (SC), Model (MC), CrossPoint (CP) and Line (LC). Follow the plane's LC list to recover stroke order.

1. A Line stores an ordered list of Model IDs and selectors, a Float32 base half-width and a Color64 in `AAAABBBBGGGGRRRR` order. Selector zero traverses that member backwards. Preserve the original selector word on a round trip.
2. Each Model owns a chain of subcurves. Flag `0x1` selects straight segments and `0x2` selects fixed width. The first four `scalars` store center bounds and the last four store stroke bounds. Two optional CrossPoints describe the physical ends.
3. Each subcurve names two vertices, an integer quadratic control, its parent Model and its ordered Scale IDs. Vertex adjacency must agree with the subcurve endpoints. Two vertices at the same coordinates can have distinct identities. Closing a chain by identity requires the final endpoint to reference the starting vertex.
4. Each Scale stores Float32 bits for a parameter and a multiplier. At 16 raw units per owner pixel, a base half-width of 24 gives a 3 px stroke. A multiplier of 0.5 gives 1.5 px at that point. A fixed-width Model ignores the profile.

A Paint Border lists vertices, Models and Regions. A Region embeds its outer Loop and lists standalone hole Loops and Faces. Each Loop walks directed Model sides. A Face belongs to a Region and a Paint plane. Its low flag nibble selects solid color (1), Gradation (2) or Texture (4). Check both directions of material references when changing a Face. The six extra pools in order are Loop, Region, Face, GradNode, Gradation and Texture. [Archive fields](../../include/retas/vector_face_archive.hpp) and [ownership cases](../../tests/vector_face_archive_contracts.cpp) show where each list lives.

## Convert coordinates once

Raw path points are local to the owning layer. For a native vector child, width, height and depth are zero and child DPI is 16 times owner DPI. With equal page and owner DPI, page point `(12, 9)` on a layer at `(4, -2)` becomes `(128, 176)` in the child. The editing and copy paths bound consumed raw coordinates to ±134,217,727. Keep negative values until the operation applies its own rounding.

| Input | Conversion |
|---|---|
| Selection rectangle for a Line packet | Add selection origin minus owner origin, then multiply by 16 |
| Bitmap selection | Compute `scale = (coordinate_dpi / bitmap_dpi) * 16`, then `floor((selection_origin - owner_origin) * scale)` per axis |
| Fresh gesture layer (Temp) | Use page DPI, the larger width and height on each axis, and `trunc(owner_origin * (temp_dpi / owner_dpi))` |
| Retained Stylos Temp | Keep its DPI and grow each axis independently on bind. Release clears temporary content and retains the size |

For bitmap selections, Smooth, node flags and Line packets use document DPI as the numerator. The Join and Width menus use owner DPI. The [mask binding code](../../src/vector/vector_native_mask_scope.hpp) checks the physical bitmap dimensions and keeps the active extent when the logical clip has no positive intersection. Region tests use a separate topology-to-bitmap DPI ratio for the actual edges. A 4x bitmap at matching page and owner DPI has four raw units per bitmap pixel.

[Temp placement](../../src/vector/geometry/vector_temporary_coordinates.hpp) matters when drawing on a displaced layer. A Polyline entering Temp gains `16 * (owner_origin - temp_origin)`. Direct Vert-Line and Shape packets keep their local coordinates. For example, a Width rectangle at `(8, 10)` with a Temp offset of `(-4, -2)` reaches raw `(64, 128)`. See the [mixed-DPI width cases](../../tests/vector_width_region_contracts.cpp).

### Copy between layers

[`between`](../../src/vector/geometry/vector_copy_coordinates.hpp) uses the actual source and destination children. Let `Ps` and `Pt` be their DPIs, `Ds` and `Dt` the owner DPIs, and `Os` and `Ot` the corresponding owner origins. For each axis the general mapping is

```text
rs = trunc(Ps / Ds)
rt = trunc(Pt / Dt)
q  = Pt / Ps
destination = trunc(q * source + ((Os * rs) * q - Ot * rt))
```

With matching child and owner DPI pairs, the translation is `(Os - Ot) * rt`. Equal origins in that branch omit the matrix. An explicit identity still rebuilds material fields and can change Float32 bits. Every mapped plane pair in a shared Paint copy must agree on the same optional matrix.

An affine copy transforms endpoints, active CrossPoint positions and quadratic controls. It rebuilds straight controls from the resulting integer endpoints and scales the base half-width by `sqrt(sx*sx + yx*yx)` before storing Float32. Profile multipliers stay unchanged. Reflection alone preserves the side and selector assignments. A [directed Line copy](../../src/vector/geometry/vector_boundary_source_copy.cpp) reverses selector-zero members, mirrors width parameters with `1 - t`, exchanges the endpoint descriptors and writes forward members. A copied Texture owns independent pixels at the original sampling density. Fresh copies leave behind the source record suffixes and texture metadata. [Source copy tests](../../tests/vector_boundary_source_copy_contracts.cpp) cover translations, direction and material ownership.

## Change topology without losing references

Use the public tool entry points for a complete edit. Inside a tool, the [Editor](../../src/vector/edit/vector_graph_edit.hpp) owns the six geometry pools of a private candidate. The [Integrator](../../src/vector/geometry/vector_boundary_integrate.hpp) owns the six Paint pools and the child lists. Keep both alive through the edit. If any step fails or is cancelled, discard the candidate.

| Operation | Records to follow |
|---|---|
| Split or weld | A supplied vertex coincident with an endpoint can weld even if no interior split follows. Continue with the surviving ID. For cuts at original parameters 0.25 and 0.75, the second cut is at `(0.75 - 0.25) / (1 - 0.25)` on the remaining right segment |
| [Detach a Model](../../src/vector/edit/vector_line_detach.cpp) | A middle removal creates a Line for the trailing members immediately before the source in its plane. It inherits width and color. Removing the last member retires the Line. Paint can still need the underlying geometry |
| [Repair intersections](../../src/vector/geometry/vector_boundary_intersections.hpp) | Preserve repeated occurrences and ordered Region pairs. The first Region supplies material first. A freed slot can be reused during the same pass |
| Rebuild Regions | Complete missing sides with an exterior first. Commit intersections, materialize the pending Regions and merge the first two exteriors when the caller requests it. A missing selection array and a present empty array select different paths |
| Replace a material | Detach the old backlink. Release a shared material and its owned stops only after its final consumer leaves. Publish Faces, plane lists and material references together |

A full stroke-box rebuild expands the center box by `trunc(half_width * maximum_scale)` on each side. An incremental update unions the span with one extra raw unit of expansion. At zero width those boxes can differ. A neighboring Model can change while its Line box stays untouched. Preserve these saved bounds when reading or copying raw records.

Native operations that depend on pointer order can reject comparisons across allocator pages. For example, a Region page contains 32 records. The file contains slot IDs and lacks heap page addresses. Sorting IDs would invent an order for those comparisons. See [intersection cases](../../tests/vector_boundary_intersections_contracts.cpp) and [Region integration cases](../../tests/vector_boundary_integrate_contracts.cpp).

## Save and reopen

Use [`Document::can_save_exact()`](../../include/retas/document.hpp) before requesting `SavePolicy::ExactRaw`. The [low-level encoder](../../src/io/cel/native_cel.cpp) trusts the caller's `unchanged` argument and returns the retained original bytes when it is true. Passing true after an edit can silently return the old artwork. Use the default `LegacyCanonical` for edited CEL and DGA files.

| Stage | What changes |
|---|---|
| Decode a layer archive directly | Typed codecs retain raw scalar bits, negative sentinels, record order and suffixes |
| Load a document | `decode_cel` retains the input bytes and builds the live state. Each pool's high-water mark becomes its greatest occupied ID, or -1 for an empty pool. The first and last Scale parameters become 0 then 1, so a singleton ends at 1 |
| Write a canonical document | The writer sorts pool records by ID while preserving list order. Nullable negative references become -1. A null Model target becomes kind 0, ID -1. Model, Face, Gradation, Texture and Shape flags keep `0x0000ffff`. Ruler flags keep `0x00f0ffff` |
| Reopen | The loader reconstructs the allocator again. An unused high slot can disappear from the header even when the stroke geometry and pixels agree |

On load, Common position unit -2 becomes -1 and a reference that fails `reference > 0` becomes zero. The stored position value and cached coordinates survive. On ordinary drawings a unique Line membership supplies the live Model parent when the incoming parent was negative or named another live Line. Competing owners fail typed validation. See the [drawing loader](../../src/io/cel/vector_geometry.cpp) and [geometry cases](../../tests/vector_geometry_contracts.cpp).

The [canonical writer](../../src/io/cel/native_vector_canonical.cpp) works on a private archive. A live `runtime_vector_high_water` value overrides the matching header and must cover every occupied slot. For example, a pool with only slot 0 occupied can retain a high-water mark of 64 after release. A save writes 64, a reload reconstructs 0 and a second canonical save writes 0. Exact saving of the unchanged reopened file retains 64. The [canonical save tests](../../tests/vector_canonical_save_contracts.cpp) exercise both policies.

A non-solid Face can retain a live color in `Layer::runtime_vector_face_colors`. Use `store_vector_paint_archive` or `store_vector_shape_archive` to update both the bytes and this map. CEL stores an inline color only for a solid Face, so a reopened Texture or Gradation loses that extra color. Embedded Texture pixels, padding, compression and metadata remain part of the material.

If the typed decoder raises `FormatError`, the document reader or canonical writer can carry the untouched layer payload. A normal save can retain a previous preview when rendering is unsupported. A v5 quality preview requires a supported producer, and resource failures propagate. Check the [rendered output](vector-rendering.md) independently before delivering an image.
