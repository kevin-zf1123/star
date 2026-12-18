# Document Geometry Contract

## 1. Scope & Ownership

Document geometry changes the page rectangle or the document resolution and rebuilds every admitted root and child against the new page. Image Size (placement onto a new canvas), Trim (crop to a helper rectangle), Image Resolution (resample to explicit pixel dimensions and DPI), [Fit Camera Frame](fit-camera-frame-contract.md), and [Paper Setting](paper-setting-contract.md) share one staged publisher. Fit and Paper have separate local-crop adapters and metadata contracts; the generic size/trim/resolution rules below do not override them.

`Document` owns the live `DocumentData`, the region selection carrier, the floating selection, history, the dirty generation, and page metadata. Each operation prepares a private candidate and publishes it only after the source generations and mutable aliases still match. Geometry admission is independent of drawing: a vector owner can pass geometry while the renderer still refuses to draw it.

Admitted root families:

| Root family | Children | Geometry handler |
|---|---|---|
| Raster roots `0x10000100`, `0x10010000`, `0x10000400`, `0x10008000`, `0x10020000`, `0x10040000`, `0x11000800`, `0x12000200`, `0x14002000`, `0x11001000`, `0x18004000` | Raster planes `0x10000001`, `0x11110002`, `0x11410001`, `0x11210001`, `0x11220001`, `0x11240001`, `0x12100001`, `0x12400001`, `0x11110001` | Raster crop or resolution kernel |
| Frame `0x40001000` | `0x40001008`, `0x40002008` | Typed metadata only |
| Text `0x40000800`, `0x48040800` | `0x40000004` | Typed metadata only |
| Line `0x22100000`, Temp `0x20000200`, Vert-Line `0x24400000` | Line planes `0x21110001`, `0x21120001`, `0x21210001`, `0x21220001` | Vector pool transform |
| Paint `0x21200000`, Select `0x20800000` | Line planes and Paint planes `0x22100001`, `0x22100002`, plus the separate Border | Vector pool, material, and Border transform |
| Ruler `0x40004000` | Line planes and combined plane `0x40000001` | Vector pool and Ruler extension transform |
| Shape `0x40002000` | Line planes, Paint planes, combined plane `0x40000002`, and the separate Border | Vector pool, material, Border, and Shape extension transform |

Every root is processed in stored order regardless of its lock, visibility, or current flags. Unknown or opaque roots, unknown child families, malformed raster backing, invalid metadata, and unrestored external content reject the whole operation before publication.

## 2. Data Layout & Memory

```cpp
struct ImageSizeRequest {
    Length width, height;
    int placement{9};               // 1..9 native anchors, 10 custom
    std::array<int, 2> custom{};
};

struct ImageResolutionRequest {
    Length width, height;           // dialog Lengths, persisted only
    double dpi{144};                // requested DPI
    int pixel_width{}, pixel_height{}; // explicit worker pixel dimensions
    bool resample{true};
};

struct TrimPacket {
    Rect candidate;                 // helper rectangle in carrier coordinates
    std::array<int, 2> carrier_origin{};
    std::int32_t state{};
};

struct DocumentGeometryOutcome {
    bool geometry_changed{}, floating_settled{};
    Rect target;
    bool metadata_changed{};        // set by every accepted Resolution request
};

class Document {
public:
    DocumentGeometryOutcome change_image_size(
        const ImageSizeRequest&, bool confirmed = true, std::stop_token stop = {});
    DocumentGeometryOutcome change_image_resolution(
        const ImageResolutionRequest&, bool confirmed = true, std::stop_token stop = {});
    DocumentGeometryOutcome trim_document(
        const TrimPacket&, bool confirmed = true, std::stop_token stop = {});
    DocumentGeometryOutcome trim_document(
        bool confirmed = true, std::stop_token stop = {});
};

TrimPacket trim_packet(const RegionSelection&);
bool can_trim_document(const TrimPacket&) noexcept;
Rect image_size_target(const BaseInfo&, const ImageSizeRequest&);
std::optional<Rect> trim_document_target(const BaseInfo&, const TrimPacket&);
```

`DocumentGeometryOutcome::metadata_changed` extends the C++ layout of the outcome; binary consumers must rebuild.

The production CLI exposes the three operations as `paintman_process input.cel output.cel <operation> ...` on CEL/DGA input and output:

| Operation | Required arguments | Optional arguments |
|---|---|---|
| `image-size` | `--image-width value unit reference-dpi`, `--image-height value unit reference-dpi`, `--image-placement 1..10` | `--image-custom x y`, `--geometry-confirm 0\|1` |
| `trim` | `--trim-rect x y width height` | `--trim-origin x y`, `--trim-state int32`, `--geometry-confirm 0\|1` |
| `image-resolution` | `--resolution-pixels width height`, `--resolution-dpi value`, `--image-width value unit reference-dpi`, `--image-height value unit reference-dpi` | `--resample 0\|1`, `--geometry-confirm 0\|1` |

`image-resolution` is the explicit worker adapter, not the interactive dialog linkage: the caller supplies the pixel dimensions, and the dialog Lengths are stored without deriving those dimensions. The CLI writes the output CEL/DGA atomically and reports geometry and metadata acceptance separately in its JSON summary.

### Qt preference consumers

The Image menu routes `CEL_IMAGESIZE` and `CEL_IMAGERESOLUTION` to the staged Document operations. Their separate native owners are `Data/ChangeCelSizeDlg` and `Data/ChangeCelResoDlg`. Resolution reproduces the independent physical-Length, explicit-pixel and dialog-DPI fields; toggling resampling does not replace the worker packet with a newly inferred size. Unit normalization, aspect-dependent bounds, control truncation and rejected-OK behavior are described in the [application preference contract](application-preferences-contract.md). A stale document or closed target cannot receive the accepted result.

### Image Size and Trim requests

The target pixel dimensions come from `BaseInfo` conversion of the requested Lengths. Placement values 1 through 9 mean top-left, top-center, top-right, middle-right, bottom-right, bottom-center, bottom-left, middle-left, and center; 10 anchors the requested origin at the negated custom point. Center offsets use signed division toward zero, including for odd negative expansion deltas. Converted page dimensions must be 64 through 20,000 pixels.

`TrimPacket::candidate` is the helper rectangle in carrier coordinates. The worker intersects it with the page rectangle shifted by `carrier_origin`; it does not infer an alpha bounding box from raster pixels. Any nonzero `state` makes the trim query available. A forced worker call still computes from the packet when `state` is zero. The CLI requires an explicit rectangle because it has no live helper object.

### Image Resolution request

`change_image_resolution()` copies the caller's packet before any allocation, so a caller that mutates its packet from a callback cannot change the running operation. The packet is admitted when:

- `pixel_width` and `pixel_height` are positive, fit raw coordinates and have a representable pixel count.
- `dpi` and the current document DPI are finite and positive;
- both dialog Length values are finite and neither reference is a signaling NaN;
- the canonical page Lengths built from the pixel dimensions at the effective DPI read back as exactly those dimensions.

The effective DPI is `dpi` when `resample` is true and the current document DPI otherwise. `resample=false` keeps the document DPI but still resizes storage when the pixel dimensions change. These worker limits are independent of the dialog's own input limits.

### Page metadata

Image Size writes the requested Lengths into page fields 0 and 1. Image Resolution writes pixel-unit Lengths for the target dimensions at the effective DPI into fields 0 and 1, the dialog Lengths into fields 14 and 15, and the requested DPI into `dialog_dpi`; it then sets the document DPI to the effective DPI. Fields 12 and 13 are insets and are not written. Trim stores its pixel dimensions as pixel-unit Lengths and keeps the page DPI.

In frame mode 0, each operation also writes the page dimensions into fields 4 and 5 and sets fields 2 and 3 to the integer page center in pixel units. Other frame modes preserve the current-frame and origin Lengths.

Every Length assignment follows the native `RCLength` field-copy rule: the value always copies; the unit copies unless it is `-2`; the reference DPI copies only when it is positive. Zero, negative, and quiet-NaN references therefore retain the destination field's previous reference, and page and frame fields keep their own prior references independently. Signaling-NaN references are rejected by the modern numeric guard.

## 3. Execution & State Machine

```text
request
  -> validate request, helper rectangle, target, packet
  -> privately freeze document, selection, grid, guides, floating payload
  -> stage floating-selection finalization, when a floating selection exists
  -> validate every root, child family, metadata, raster storage, vector graph
  -> transform each root and child in stored order
  -> clear helper selection, floating selection, both history directions
  -> recheck generations, runtime state, and deep source contents
  -> atomically publish the prepared Document

rejection / allocation failure / cancellation / stale source
  -> discard the private candidate; live state stays unpublished
```

An unconfirmed request publishes nothing. Image Size with unchanged pixel dimensions is a geometry no-op even when its placement differs; when confirmed, it can still publish a staged floating-selection finalization. Trim returns without staging when its clipped target is empty, unconfirmed, or has the page's dimensions; a shifted same-size trim is also a no-op.

Image Resolution changes geometry when the pixel dimensions differ, or when `resample` is true and the DPI differs. Any other accepted request is metadata-only: the root handlers are skipped, as in the native worker, but the dialog metadata is written, the document becomes dirty, Undo and Redo are cleared, and the selection and floating helpers are cleared. `metadata_changed` reports this acceptance.

A changed geometry replaces the region selection with an empty carrier sized to the new page, clears the floating selection, clears Undo and Redo, and marks the document dirty. No geometry history item is created. If an accepted, unchanged Image Size request stages an existing floating selection, only that ordinary floating edit is published and its normal history can remain.

The modern staging deliberately differs from native ordering in three places. Native Image Size settles floating content before its confirmation warning, and native warning cancellation can retain that floating prelude; here a declined confirmation or later failure publishes neither the geometry nor the prelude. Native failed Resolution rollback can normalize attempted root DPIs to the old document DPI; here a failed preparation leaves the complete live state unchanged.

## 4. Algorithms & Math

### 4.1 Raster crop (Image Size and Trim)

For each raster root, the operation subtracts the root's current point from all four target edges. It converts each edge independently to plane pixels using `plane_resolution / root_resolution`, binary64 multiplication, and truncation toward zero.

$$
x_{plane}=\operatorname{trunc}_0\left((x_{target}-x_{root})\frac{dpi_{plane}}{dpi_{root}}\right),\qquad
y_{plane}=\operatorname{trunc}_0\left((y_{target}-y_{root})\frac{dpi_{plane}}{dpi_{root}}\right).
$$

Negative extents, non-finite or out-of-range products, signed-coordinate overflow, and a raster plane with zero width or height reject. Root dimensions become the target. Frame and Text roots keep their outer origin; other roots reset their stored origin to `(0, 0)`. Frame and Text children update their dimensions and keep their parameter payload, suffix, and typed position.

The crop copies raw samples from the clipped source region. Packed 1-bit and 2-bit samples use most-significant-bit order; 8-, 16-, 24-, 32-, and 64-bit samples copy their complete bytes without converting through `Pixel`. An unaligned 2-bit copy normalizes undefined code 1 to code 0, as the native fast getter does; an aligned copy and the full-raster identity case keep it. Missing source samples in a materialized block use default bytes: zero for depths 1, 2, 8, and 16; `FF FF FF` for depth 24; transparent white in BGRA order for depth 32; and `FFFF FFFF FFFF 0000` channel words for depth 64. The full-raster identity case keeps every physical tile byte, including bytes outside the logical image.

Sparse output also reflects the native Copy cursor's final advance. A complete, aligned 256-by-256 missing source block stays absent at depths 1, 2, 8, and 32; depths 16, 24, and 64 materialize it. Missing partial blocks materialize. The final cursor can allocate an adjacent default-filled output tile:

| Depth | NextX allocation, present source | NextX allocation, missing source | Aligned X rows: extra NextY tile |
|---|---|---|---|
| 1, 2, 32 | Crop X origin unaligned | None | Yes, except when both offsets are aligned and the source slice is 256 pixels wide |
| 8 | Crop X origin unaligned | Crop X origin unaligned | No |
| 16, 24 | None | Crop X origin unaligned | No |
| 64 | None | At an output tile edge, for either X alignment | No |

For example, cropping a 255-by-1 source to a shifted 257-by-64 canvas can allocate tile `(1, 0)` for a present source at depths 1, 2, 8, or 32, and for a missing source at depths 8, 16, 24, or 64. These allocations follow the per-depth copy path; they do not represent sampled source pixels.

### 4.2 Raster resolution

For each raster plane, the ratio `r = binary64(plane_dpi / root_dpi)` is computed from the old values. The worker then derives:

```cpp
// Preconditions: r finite and positive; each truncation fits int32.
const int width  = trunc(binary64(pixel_width  * r));
const int height = trunc(binary64(pixel_height * r));
const double dpi = binary64(effective_dpi * r);
const Rect source{
    -root.x - plane.x,                    // cached origins, not scaled by r
    -root.y - plane.y,
    trunc(binary64(old_page_width  * r)),
    trunc(binary64(old_page_height * r))};
```

The plane is resampled from `source` to `width` by `height` with the shared kernel described in the [Resolution Raster Contract](resolution-raster-contract.md); the plane origin becomes `(0, 0)`. The internal worker dispatch accepts a source extent that truncates to zero and installs an empty plane of the positive target size. Text roots keep their XY; every other root resets XY to zero and takes the target pixel dimensions and effective DPI.

### 4.3 Frame and Text under Resolution

Serialized Frame owners load with the native runtime suppression value zero; this is not a serialized visibility or lock flag. Before the worker publishes the new DPI, the Frame owner shifts page origin fields 2 and 3: each field is converted to pixels at the old document DPI, the owner's cached origin is subtracted, and the result is stored as a pixel-unit Length referenced to the old DPI. Frame mode 0 then overwrites fields 2 and 3 with the new page center.

The origin conversion follows the signed Frame Length branches. Unit 0 with reference 0 yields 0; otherwise unit 0 uses `value / reference * dpi`. Units 1, 2, 3, 5, and 6 multiply `dpi * value` by `0.3937007874015748`, `0.03937007874015748`, `1`, `0.01388888888888889`, and `0.00984251968503937`. Unit 4 and unknown units take the native zero branch, and inactive references are not read. The product is rounded with the recovered `rtDouble2Int` rule. Frame and Text children keep their specific bytes, child XY, and typed positions.

### 4.4 Vector crop

Vector children receive the global target edges, not root-relative edges, so the unused old-root subtraction is not evaluated. Each child edge is converted by its DPI ratio and truncated independently. A vector child may end with zero width or height.

Crop translates every live record by $(-16\,x_{target}, -16\,y_{target})$ in raw 1/16-pixel units: vertices, subcurve controls, both Model cached rectangles, all five Crosspoint point pairs, Line bounds, standalone Loop bounds, embedded Region outer bounds, Gradation endpoints, Texture origins, and Ruler/Shape extension XY. Orphan records that no plane owns are translated too. Pool identities and order, nullable sentinels, parameters, colors, flags, and suffixes stay as stored. Material Crop interprets only the typed leaf fields it moves; inactive scalar bits and embedded image bytes are not normalized.

The Paint and Shape Border derives its own extent from the global edges at its DPI ratio `r = border_dpi / root_dpi`:

```cpp
border.width  = trunc(binary64((x + w) * r)) - trunc(binary64(x * r));
border.height = trunc(binary64((y + h) * r)) - trunc(binary64(y * r));
```

Signed edge conversion checks the truncated integer, so a finite fractional product whose truncation fits int32 is accepted. Coordinate overflow at either end of the int32 range rejects.

### 4.5 Vector resolution

The worker builds a positive diagonal matrix from the old document pixel dimensions:

$$
S_x=\frac{W_{new}}{W_{old}},\quad S_y=\frac{H_{new}}{H_{old}},\qquad
t_x=\operatorname{round}_{\pm\infty}(16\,x_{root}\,S_x),\quad t_y=\operatorname{round}_{\pm\infty}(16\,y_{root}\,S_y),
$$

where $\operatorname{round}_{\pm\infty}$ rounds half away from zero. Each point maps as `x' = trunc(binary64(binary64(x * Sx) + tx))`, with one signed truncation per coordinate. All live pool coordinates are visited, including orphans.

Every live Line scales its half-width through Float32: `half' = float(binary64(half * Sx))`; a negative, non-finite, or Float32-overflowing result rejects. The Line then recomputes the cached rectangles of its member Models:

- The center rectangle unions each endpoint and, for quadratic Models (flags bit 0 clear), each control point, each as a one-pixel box.
- The stroke rectangle inflates the center by `trunc(half * scale)`, where `scale` is 1 for fixed-width Models (bit 1 set) and the maximum active width-node scale otherwise. It then unions Crosspoint points: P0 and P4 always; P2 for kind 1 or 4; P1 and P2 for a first-side kind 2; P3 and P2 for a second-side kind 2. The two raw Float32 Crosspoint fields are not read.
- Only Model flag bits 0 and 1 affect this recomputation. An empty Model keeps its old bounds, and a Model referenced by no Line or Loop keeps its old cached rectangles.

Line bounds are reset and become the union of member stroke rectangles. All standalone and embedded Loops then recompute their member Models and union the center rectangles. Renderer restrictions such as custom profiles or retained flags do not exempt orphan Lines from this persistence update.

The Border ratio is computed against the new root DPI, after the root DPI is published: `r = border_dpi / new_root_dpi`, `border_dpi' = new_root_dpi * r`, and the Border extent is `trunc(target_pixels * r)`. This typically keeps the old Border DPI and changes its extent differently from ordinary children. The Border point, position, depth, and suffixes persist.

### 4.6 Material resolution

All live Gradation and Texture leaves transform, including hidden and orphan records. Each material's transform work is charged before numeric evaluation. Angles use the native rounded Float32 degree multiplier `57.2957763671875` and the native radian constant; the host libm stands in for trigonometry and `atan`.

- **Collapsed Gradation** (start equals end): the leaf returns with its entire original tail, including origin and inactive scalar bits.
- **Linear Gradation** (flags bit 0): the worker transforms the axis and its perpendicular normal, projects the transformed axis onto the perpendicular of the transformed normal, and computes the final endpoint from the transformed origin before that origin is truncated. It does not simply transform the stored end point. Unused minor-ratio bits remain exact, including NaN.
- **Radial Gradation**: the worker samples 36 ellipse directions at 0, 5, ..., 175 degrees, derives a Float32 axis angle, applies strict extrema comparisons with first-maximum tie behavior, truncates the endpoints once, and stores `float32(sqrt(minDistanceSquared / maxDistanceSquared))` as the minor ratio. The radius uses checked signed-DWORD `A - B` subtraction, so an `INT_MIN` endpoint is admitted when the difference fits; the angle helper converts each endpoint to binary64 before subtracting.
- **Texture**: the worker transforms the integer origin first, then the complete rotated and sheared basis vectors, and decomposes their lengths, angle, and shear. A zero basis vector updates only the origin and keeps all four scalar fields. Nonzero parallel bases produce scale Y 0 and keep the old shear. No cosine clamp or determinant-sign reconstruction is added.

Non-finite active scalars, radial subtraction overflow, trigonometric arguments in the x87 C2 range, int32 coordinate overflow, and Float32 narrowing overflow reject the whole staged Document. Material codecs rewrite only typed coordinate and scalar fields. Pool identities, order, high-water markers, full flags, nullable and duplicate references, GradNodes, every suffix, Texture framed offscreen bytes, and RCString bytes are kept. Embedded images are neither decoded nor canonicalized.

### 4.7 Ruler and Shape extension records

Ruler and Shape owners inherit all base geometry; Shape also inherits the Face, material, and Border transforms. Their extension leaves add fields that the worker transforms separately:

| Operation | Ruler leaf (40 known bytes) | Shape leaf (36 known bytes) |
|---|---|---|
| Crop | XY translated by $(-16x, -16y)$; lengths, angle, other fields bit-exact | Same |
| Resolution: XY | Matrix point transform | Same |
| Resolution: primary lengths | `length_20`, `length_24` scaled by `float(Sx)`, then checked truncation | `length_24`, `length_28` scaled the same way |
| Resolution: extra lengths | `length_30`, `length_34` scaled by binary64 `Sx` | None; `field_30` unchanged |
| Resolution: angle | `float(angle + 0)`, then one `+360` or `-360` correction, not modulo | Same |
| Unchanged | `field_2c` | `field_30` |

For example, with `Sx = 64/96` a length of 33,554,432 becomes 22,369,622 through the Float32 primary path and 22,369,621 through the Ruler binary64 extra path. Angles 720 and -721 become 360 and -361. A non-finite active angle rejects Resolution; Crop keeps a NaN angle because it never interprets it.

### 4.8 Vector admission

Geometry admission decodes the full owner archive and validates ownership across every plane, including hidden siblings, before any transform:

- Vertex, Model, Line, Region, Face, Gradation, Texture, and extension identities form separate intrusive domains. The same numeric identity in different pools is legal. Plane lists claim identities exclusively within a domain; a dead identity, a competing claim, or a local duplicate rejects. Lists need not cover every live record, and Model topology ownership is independent of Line membership.
- The Paint and Shape Border participates in these claims although it is stored outside the ordinary plane list.
- Ruler and Shape `line` and `region` fields are ordinary nullable pointers, not ownership claims; several extension records may reference the same live Line or Region, while a dead positive pointer rejects.
- Every Gradation stop identity must be live, nonnegative, and claimed by only one stop chain. Positive reverse-face references must name a live Face whose material type and identity match; negative sentinels, same-leaf duplicates, and order are kept. A Face with a positive material pointer needs at least one reciprocal reverse occurrence. Faces and materials need not share a plane, and orphan materials remain valid. GradNode colors, positions, ordering, and counts are not inspected.

The reciprocal-occurrence check is a strict modern policy; the native loader and worker do not perform it. Because Crop shares this admission, Image Size and Trim apply it as well. Raw archive codecs still retain bounded inactive malformed leaves, so successful geometry does not prove that an entire archive is natively loadable.

Vector geometry rewrites only the owner's `specific` archive and the children's Common metadata; it introduces no persistent format change, and the native file version stays `0x0100`.

## 5. Limitations & Non-Goals

- Raster planes must have positive dimensions that fit raw coordinates and a representable logical pixel count. The seven admitted depth/color-order combinations are depths 1, 2, 8, and 16 with order 0, depth 24 with order 4, and depths 32 and 64 with order 3. `Raster` has no field for the native Specialty mode or palette-format marker, so those source variants are outside this contract rather than explicitly rejected.
- Specialty offscreens, palette-aware external reader conversion, hidden Frame suppression runtime state, the interactive Resolution dialog linkage, and UI appearance are not implemented.
- Geometry support does not imply rendering support. Archived custom profiles, closed or branched attachments, opacity tuples, and materials that the renderer refuses still report unrendered content after a successful geometry change.
- General reflected or sheared owner matrices and the full reverse-reference lifecycle are outside the positive-diagonal Resolution profile.
- The CLI trim state is a supplied query value, not an inferred UI state.

Resources are shared across all roots of one operation. The candidate accumulates work and storage for document and source data, output raster backing, helper data, vector staging, and scratch. Vector staging charges 16 times the owner's wire bytes and twice its wire bytes in work before the first pool decode. Selection masks and floating-selection finalization are accounted for separately. These counters do not measure peak process memory. The operation polls the stop token during preparation and at the final stale-source check. Counter overflow, malformed input, cancellation, allocation failure, or stale source throws and leaves the live state unpublished.

Geometry is not undoable. `Document::save()` writes the changed CEL/DGA and establishes its saved baseline; the process CLI writes the prepared document to its output path. Callers that need a rollback point should keep their input. In-memory raster kernels keep hidden samples and padding; canonical Save can later delete a tile whose logical samples are all empty, as described in the [Native Storage Optimize Contract](native-storage-contract.md).

Static anchors from PaintMan 6.6.0.0 and rcwCmn 6.5.8.0 include the Trim workers `sub_442AD0` and `sub_17D730`, Image Size worker `sub_43D660`, raster crop `sub_63F630`, Resolution queries `43DD50`, `444B40`, `63F940`, `6207F0`, and `61E9B0`, ChangeResolution `10570B00`, and vector anchors `62E240`, `62E2F0`, `6310E0`, `631770`, `631A10`, `632130`, `630CB0`, `5CDEC0`, and `599C90`. The reconstruction target is PaintMan 6.6.0, the same version as this evidence; the numeric literals in tests are independently derived static contracts, not original-runtime captures. Background material is in the Document Trim backend, the page image geometry backend, and the native CEL/DGA format.

The implementation surface is `include/retas/document_geometry.hpp`, `src/document/document_geometry.cpp`, `src/document/vector_document_geometry.cpp`, `src/vector/geometry/vector_material_geometry.cpp`, `include/retas/vector_extension_archive.hpp`, and the CEL/DGA routes in `src/cli/process.cpp`. Behavior tests are `tests/document_geometry_contracts.cpp`, `tests/document_resolution_contracts.cpp`, `tests/vector_document_geometry_contracts.cpp`, `tests/vector_material_geometry_contracts.cpp`, `tests/vector_extension_archive_contracts.cpp`, and the matching `*_process_cli_contracts.cpp` targets.

## Batch page transformations

`Document::transform_page(kind, stop, label)` supplies MirrorH, MirrorV, RotateLeft and RotateRight for Batch IDs28–31. It stages all admitted roots independently of marks or visibility, transforms allocated raster samples at all seven depths, and transforms typed vector/material/Shape/Ruler geometry. Quarter turns exchange page extents. Inverse geometry and selection history preserve later live Common metadata. Unsupported graphs and opaque content reject before publication. Numerical rules and native evidence are defined in the [Batch operation contract](batch-operation-contract.md#page-transformations); `paintman_page_geometry_contracts` exercises this path independently of rendering. C++ public structs and overloads added by the batch integration require consumers to rebuild; CEL/PFF layouts are unchanged.

The same native page worker is exposed by the standalone `mirror-horizontal`, `mirror-vertical`, `rotate-left` and `rotate-right` CLI operations and their native `CEL_MIRRER_*`/`CEL_ROTATE_*` aliases. These operate on the complete admitted document without a current-plane requirement. Command ownership, atomic output and the separate GrayView presentation transition are described in the [page command contract](page-command-contract.md) and its [Chinese mirror](zh/page-command-contract.zh.md).
