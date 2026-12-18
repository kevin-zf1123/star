# Vector coordinates and native Face topology

This contract distinguishes the production Face consumer from the optional geometric certificate APIs. It also defines affine block and source-copy transforms, selection-mask DPI binding, gesture carriers, ordinary display terminals, and direct image contexts. Persistent CEL records remain the source of geometry; derived rasters and admission decisions do not rewrite them.

## Face projection and rendering

The private `vector_archive_detail::project_native_paint_faces` prepares Paint/Select Faces for Document composition and tool output admission. Mixed Line/Face, Shape, clipboard Shape borrows and batch Region projections use the same structural lowering. The public `project_vector_paint_plane` and `project_vector_paint_planes` retain their stricter geometric guarantees described under [Contour certification](vector-paint-contract.md#contour-certification).

Production lowering validates live typed references, reciprocal side ownership, connected SC and member chains, identity closure, unique normalized model-side occurrences, active materials, and bounded coordinates and collection sizes. A single identity-closed span is structurally admissible. It preserves the complete closure graph, original selectors and member order. Numeric overflow, malformed ownership, duplicate model-side occurrences and resource exhaustion reject before publication.

The production renderer consumes zero-area outer walks, doubled internal cycles, quadratic branch trees, outer antennas, multiple boundary roots, crossings, overlaps, coordinate-alias contact, nested or overlapping holes, and arms entering a real hole. These classes do not require a simple-contour proof. The renderer still checks every consumed numerical domain and prepares a bounded complete scanline program before allocating output.

Native `5987E0` gates a Face by its outer bounding box. Holes do not enlarge the set of visited physical blocks. Within a visited block, `5A2150` emits the outer followed by every hole in saved order. `59D350` flushes at a Model whose two sides belong to the same Loop instead of emitting that Model. Every internal member remains available to Region queries.

The distinction between emission and queries is observable. Routed edges enter one sorted crossing stream, paired into spans by `5DEB60`. Nested or overlapping real holes can therefore produce an XOR island inside a block containing routed points. A block with no routed points uses the `5DFC00` center query: `5A1CF0` requires an outer hit and excludes a hit on any hole. That path can omit an entire block when its center hits an internal Line. The renderer retains this physical-block behavior for clipped and single-pixel requests. A uniform polygon-union or even-odd replacement would change it.

Paint derives its gates from coordinates under its existing cache policy. Shape, clipboard borrows and explicit Region query packets retain their saved Region, Loop and Model gates. An empty outer with a positive stale saved gate remains outside admission. The archive, cached words, sparse identities, suffixes and selector values are unchanged by either projection path.

The source-derived scanline implementation retains the native quadratic sampling, original-span probes and 24.8 crossing arithmetic. It rejects an odd number of crossings instead of reproducing the original unchecked `active[i + 1]` access. This is a modern safety boundary. The shared graph, sampled-point, work and storage limits remain in force; exhausting a mathematical simplicity proof is no longer a production rendering gate.

## Affine block bounds

The affine `VectorRenderContext` supplies a forward matrix and its inverse. `clipboard_transform_bounds` applies the matrix to the rectangle corners in LT, RT, LB, RB order, stores binary64 point results, takes the four extrema and truncates each bound toward zero. Rotation, reflection and shear therefore use all four corners. Nonfinite corners and conversions outside signed 32-bit range reject. Returned raw-block edges and quantized points additionally require absolute values below `2^30`, keeping neighbor probes and signed point differences in range.

For destination block `B`, the router computes the inverse bound `R`, then the forward bound `Q` of the whole `R`. The common halo is:

```cpp
base = depth < 8 ? 0 : trunc(base_scale * (mode == 4 ? .75 : mode == 2 ? .5 : 0));
halo = base + (Q.right < B.right || Q.bottom < B.bottom ? 1 : 0);
R.right += halo;
R.bottom += halo;
```

Both additions are checked. Left and top are unchanged. Matrix quantization, material queries and cache-consumer selection retain their separate contracts. This block transform does not make every public editing tool or source-copy route accept arbitrary affine inputs.

## Selection and gesture carriers

The native selection binding distinguishes the coordinate DPI from the actual bitmap DPI. Smooth, NodeFlags, Clear, Gray, COPY/MoveImage and frozen Line-tool selections use document DPI. JointLine and LineWidth menus use the current owner DPI. Their common `5C76E0` scope stores:

```cpp
forward = b64(b64(coordinate_dpi / actual_mask_dpi) * 16);
offset = floor(b64((selection_origin - owner_origin) * forward));
```

Each axis is evaluated independently. Explicit carrier dimensions must match the actual bitmap. `GetExtentRect` supplies the active extent; a positive intersection with the logical clip replaces it, while a failed SDK intersection retains that extent. State 2 retains integer translation followed by multiplication by 16. States 0/1 and marked branches bypass bitmap binding. Explicit owner-local bounds/mask overloads keep their fixed-16 input contract.

Editing commands admit finite positive owner DPI independently of document DPI, with native16 children and their existing family, scalar and resource limits. JointLine and LineWidth physical parameters use owner DPI. LINE/CURV, Shape and Polyline command widths use document DPI; their explicit geometry builders still consume the DPI supplied by their caller. Damage converts the native child/owner ratio and applies owner placement once.

A fresh gesture Temp retains document DPI and child DPI `b64(document_dpi*16)`. Its dimensions are the componentwise maximum of page and owner dimensions. Its origin is `trunc(owner_origin * b64(document_dpi/owner_dpi))`. Brush/Eraser samples still subtract the target owner origin. Polyline packets entering a Temp receive the extra raw translation `16*(target_origin-Temp_origin)`; direct Vert output and Shape packets keep their target-local coordinates.

In Stylos the pen, vector eraser and drawing filter tools bind the document's existing Temp. Each axis grows independently to the maximum of its retained and active-owner sizes. The retained DPI scales the current owner's position on each bind. Release clears temporary geometry and pixels while keeping the grown size. Reopening the DGA recreates the attachment from the page. The main bitmap belongs to the vector Temp and is independent of the document's TempRaster. Win32 binds at `0x53D1A0` and Mac i386 at `0x25B050`.

For interactive Join and Width, a bitmap range uses `owner_dpi / temp_dpi × 16` and a raw origin of `floor((temp_xy − owner_xy) × scale)`. Smooth uses the same scale with a zero origin. An axis-aligned rectangle without an active selection binds raw edges directly for Join and Smooth. Width adds the Temp-to-owner position difference before multiplying by 16. A rectangle with a selection copies actual selection pixels into the Temp and follows the bitmap branch. Hand-drawn ranges use integer DPI ratios when intersecting selection bits.


Brush and grouped Paint Eraser create an actual bitmap at four times owner dimensions and DPI. Ordinary/Select Eraser borrows the fresh Temp bitmap. Drawing and tracing use `b64(b64(TempDPI/bitmapDPI)*16)`. Brush/Polyline clip edges use a separate staged `trunc(raw_edge * b64(bitmapDPI/TempChildDPI))`, then the native halo; division by the rounded drawing scale is not interchangeable.

Region mask queries retain two scales: the saved-box mapping uses the selection scope, while geometry uses `b64(topologyDPI/bitmapDPI)`. With zero raw offset the renderer uses the NULL-matrix reciprocal path. Otherwise it scales by the reciprocal, then translates by `trunc(b64(-offset*b64(1/geometryScale)))` pixels, preserving the matrix even when that translation is zero. Inverse block bounds retain the roundtrip right/bottom halo; curve sampling stores `b64(bitmapDPI*geometryScale)` before the step constant. Explicit legacy raw4/raw16 stencil calls retain their integer-transfer profile.

Selection cleanup compares actual bitmap DPIs. A lower destination DPI skips cleanup. Otherwise the integer replication factor is `trunc(b64(destinationDPI/selectionDPI))`. Only the intersected source working rectangle and physical carrier are visited; a zero source pixel clears its mapped integer tile in already allocated destination blocks. Empty mapped blocks are then optimized. Brush uses Temp origin and its bitmap clip divided by four for this caller rectangle; Eraser uses target owner origin. The cleanup factor is independent of the drawing scale.

`VectorEraserPacket` borrows a mask with independent physical dimensions. Its appended `mask_dpi` field supplies the actual DPI; zero defaults to owner DPI times `mask_scale`. Bounds still convert to bitmap pixels using the explicit 1x/4x `mask_scale`. `FrozenVectorEraserStroke` retains the producer's actual DPI. These C++ layouts require consumers to rebuild; CEL/PFF wire layouts are unchanged.

Grouped Eraser retains the original converter context as the history creation gate and reported damage. When history exists, its typed snapshot scope also includes the old/new saved bounds of actually changed Model records. This modern publication safeguard prevents a captured Region from referencing deleted geometry outside the original context. The generic partial-history collector and empty-context no-history behavior are unchanged.

## Source-copy matrices

`63B950` builds one optional matrix from the actual source and target child/owner pair. For child DPIs `Ps/Pt`, owner DPIs `Ds/Dt`, and origins `Os/Ot`, the general branch uses:

```text
rs = trunc(Ps / Ds), rt = trunc(Pt / Dt), q = b64(Pt / Ps)
p' = q*p + b64((Os*rs)*q) - Ot*rt
```

Integer products and coordinates have checked bounded domains. Equal child and owner DPI pairs use only `(Os-Ot)*rt`; equal origins return an absent matrix. An explicit identity remains present because it reconstructs materials and width fields. Shared Paint copies require every mapped child pair to produce the same optional matrix; otherwise native Plane pointer order is unavailable and the operation rejects atomically. Ordinary Vert/Ruler/Shape copies use their actual per-child pair. Foreign clipboard import retains its separate native retag behavior.

General copy matrices transform endpoints, quadratic controls and active CP points before final truncation. Straight controls are rebuilt from the transformed integer endpoints. LC half-width is `f32(old_width * sqrt(sx*sx + yx*yx))`; width-profile payloads retain their original values. Reflection alone does not reverse selectors, sides or CP lanes. Directed selector-zero copying retains its independent reversal rules. Query rectangles transform all four corners of the original saved-box union; fresh output caches are rebuilt from copied geometry.

Gradation and Texture copies use the recovered material transform, including degenerate axes, sampled radial reconstruction, F32 stores and fresh material ownership. Texture pixels are independently copied without resampling. Finite singular matrices may enter copy leaves that need no inverse; inverse-based rendering retains its separate nonsingular admission. The selected Temp release callers that pass a NULL matrix keep raw geometry and widths, even when source and target DPI differ.

Ordinary Line/Vert owners containing a Pure child use a whole-content snapshot for floating writeback history. Native VecDraw only restores Vert child lists and would retain the newly pasted Pure curves. The snapshot preserves the owner pools, child lists and allocator H together, while Common properties stay live. Publication and replay rebuild the same-owner history baseline. This is a bounded reconstruction safeguard, not a claim about native Pure Undo behavior.

## Display and image consumers

Ordinary `PreviewScene` without floating, reference or MotionCheck prepares color caches at actual owner dimensions, depth and DPI. Line/Vert uses its formal Raster8/Common-color producer; Paint/Select/Temp and Ruler/Shape use their corresponding cache producer. Complete hidden-child, geometry and resource admission precedes the terminal. Matching DPI transfers normally; nonmatching color32/64 DPI writes no destination pixels because native scaled `63E860` branches consume source1. Lower layers remain visible.

Direct `62F4A0` image consumers use page dimensions, actual output depth and `b64(b64(ownerDPI/targetDPI)*16)`. Nonzero owner XY enters the staged matrix/inverse, followed by transfer at XY zero. Existing Line image requests retain their 1x/4x sampling and root terminal. The normal2 `DocumentData::composite` path admits mixed-DPI Line/Temp/Paint/Select with the joint Line/Face program; `composite_pixel` uses the same material phase and complete physical-block sampling with a one-pixel publication clip. Normal2 Line/Vert/Temp composition applies owner density0..100 once with the typed BYTE/WORD alpha multiply, then uses its existing straight-over stack; the single-pixel path uses the same terminal. Capability checks follow this composition profile; resource output retains its separate native request profile. Missing direct carriers, malformed hidden records and exhausted budgets fail rather than silently omitting an admitted layer.

Ruler and Shape image output still uses owner-local caches and the nonmatching-DPI no-write terminal. Explicit reference output, MotionCheck, floating overlays, public generic render profiles, and the separate Paint image flag/family matrix keep their own contracts.

## Retained boundaries and evidence

The editing domain retains native16 child metadata, bounded coordinates and existing target-family/scalar limits. Copy leaves and imported sources admit actual finite child DPI through the per-pair matrix. A fresh document initializes its Temp from the page. CEL stores artwork independently of transient gesture geometry and pointer samples. A caller with an existing bitmap can supply its actual size and DPI through the frozen Eraser packet. UI and original-runtime parity remain separate acceptance requirements.

Cross-pool-page operations that depend on native pointer order reject atomically. `562DD0` derives an address from an independently allocated page base and a slot; CEL stores the identity but not that page base. Sorting serialized IDs cannot recover heap-address order. Release order can change runtime allocator H and pending Region processing, so it cannot be substituted without a separate order-independence proof.

Static sources are PaintMan 6.6.0 x86 PaintMan and SDK ASM: Face `5987E0`, `5A2150`, `59D350`, `59F640`, `5DEB60`, `5DFC00`, `5A1CF0`; affine `5E0340`, `5DCF20`, `5DCE60` and SDK `RCMatrix2D::MultiplyBound`; scope `5C77E0`/`5C76E0`/`5C7F90`/`53A570`; carrier `541250`/`543560`/`53B9B0`, cleanup `5E8700`/`5E7BD0`; copy `63B950`/`5D16B0`/`5D17A0`/`5D1190`/`5D0400` and SDK `GetScale`; display/image `651080`/`62D940`/`63E860`/`440500`/`62F4A0`; pool access `562DD0`.

Behavioral coverage lives in `vector_coordinate_routes_contracts`, `vector_boundary_source_copy_contracts`, `vector_native_face_topology_contracts`, `vector_affine_context_contracts`, `vector_zero_area_line_hole_contracts`, `vector_mixed_hole_contracts`, `vector_line_cache_contracts`, `vector_node_flags_contracts`, `vector_line_smooth_command_contracts`, `vector_brush_stroke_contracts` and `vector_eraser_stroke_contracts`. Independent geometry and sample-grid literals check complete RGBA; constructed CELs check member, cache and wire preservation, saved/reopened output and public tool behavior. Typed Undo/Redo has its own receiver-owned suffix, H and Border discovery-order rules. These are reconstruction tests against static evidence, not original-runtime pixels or x87, UI, Windows or FreeBSD acceptance.
