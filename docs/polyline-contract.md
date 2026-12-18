# Polyline Core Contract

This document describes the current `PolylineTool` core, its line and Curve geometry producers, the transient fill adapter, and the `paintman_process polyline` command. It distinguishes producer behavior from renderer admission and does not treat a source reconstruction or contract test as a PaintMan runtime golden.

## Scope and ownership

`PolylineToolSession` captures materialized owner-local points, settings, selection, target identity, document generation, and selection generation. The caller lowers pointer coordinates into signed raw 1/16-pixel coordinates before calling the session. The session does not own pointer/view conversion or a Canvas gesture.

The geometry builders create fresh in-memory vector graphs and optional transient endpoint profiles. They do not decode or rewrite persistent vector archives. The fill builder accepts one fresh source contour, checks that its graph represents a bounded simple loop, and creates a temporary face graph for rasterization. The public operation stages fill and outline against a copy-on-write raster candidate; a session publishes that candidate as one Document history item after rechecking its captured target.

The raster admission covers visible, marked, normal raster owners at matching DPI with 32- or 64-bit editable raster storage. It is a functional subset. Polyline remains absent from the selectable PaintMan tool entries, and the provider dialog, pointer lowering, and gesture UI are not connected.

On vector targets the same `apply_polyline` and `PolylineToolSession` persist native topology instead of pixels: Paint/Select owners receive fill-only, outline, or combined Faces through the native scratch-Paint and typed-copy route, and Vert-Line or pure-Line children receive persistent Line graphs when CreateLine is enabled. A frozen Paint selection overload supports Rectangle, Mask, and cached state-4 selections on Paint targets. A separate `FrozenVectorLineSelection` overload and session constructor support Rectangle, Mask, and bitmap-backed state-4 selections on Vert-Line and pure-Line children through the native paired Point and selected pure-Line copies; the default session prepares that Line packet at 1x for states 2 and 3. `PolylineToolResult::storage_changed` and `converter_dirty` report the storage and selected-history channels. `PolylinePaintMaskOptions` overloads and session constructors capture the app-global minimum-width preference (CLI `--minimum-width-on 0|1`, default 0); it is not a PFF field. Both packet members and the captured options change the `PolylineToolSession` layout, so C++ consumers must rebuild. The [Vector Tool Output Contract](vector-tool-output-contract.md#4-polyline) defines these routes; the rest of this document describes the raster path.

## Public API

```cpp
struct PolylineRawPoint { std::int32_t x, y; }; // owner-local raw 1/16 pixel
struct PolylineToolSettings {
    std::int32_t curve, close_shape, create_line;
    std::uint64_t pen_color;
    double pen_width_mm;
    std::int32_t pen_width_px, create_fill;
    std::uint64_t fill_color;
    std::int32_t magnet_on, magnet_power, angle_lock;
};

PolylineToolResult apply_polyline(
    DocumentData&, const PolylineToolSettings&,
    std::span<const PolylineRawPoint>, bool use_millimeters,
    const std::optional<RasterSelection>& = {}, std::stop_token = {});

PolylineToolResult apply_polyline_outline(
    DocumentData&, const PolylineToolSettings&,
    std::span<const PolylineRawPoint>, bool use_millimeters,
    const std::optional<RasterSelection>& = {}, std::stop_token = {});

VectorLinearPathContour polyline_outline_contour(
    const PolylineToolSettings&, std::span<const PolylineRawPoint>,
    double owner_dpi, bool use_millimeters, std::stop_token = {});

class PolylineToolSession {
public:
    PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters);
    PolylineToolResult append_raw_point(PolylineRawPoint, std::stop_token = {});
    PolylineToolResult finish_near_start(PolylineRawPoint, std::stop_token = {});
    PolylineToolResult escape();
    PolylineToolResult finish(std::stop_token = {});
    void cancel() noexcept;
};
```

`apply_polyline_outline()` is the outline-only compatibility entry: it requires `create_line` enabled and `create_fill` disabled. `apply_polyline()` supports outline, fill, or fill followed by outline. With a supported target and magnet/angle lock disabled, both output flags off return a handled no-op. The retained settings default to `curve=0`, `close_shape=0`, `create_line=1`, `create_fill=0`, black line/fill colors, `0.5 mm`, `5 px`, and disabled magnet/angle lock.

The geometry API also exposes `build_vector_linear_path_contour(...)`, `build_vector_curve_path_contour(...)`, `build_vector_linear_path_centerline(...)`, and `build_vector_curve_path_centerline(...)`. Fill conversion is `build_vector_path_fill_geometry(const VectorLineGeometry&, std::uint64_t, std::stop_token)`. It returns no face for a valid open contour or a pruned-empty graph.

The core expects line and fill colors already projected for the active plane. The CLI loads the Polyline preference owner, applies explicit command-line overrides, then projects its colors through the active-plane material mapping. `--fill-color64` selects a color; it does not enable fill by itself.

## Coordinates, width, and input limits

Input coordinates are signed integer raw units with 16 units per pixel. The public raw-point gate accepts coordinates in `[-2^30, 2^30]`. The stored line half-width is a positive `float` in the same raw coordinate space; the producer does not round it to an integer.

For pixel width `w_px`, the implementation stores `float(8 * w_px)`. For physical width `w_mm` and target resolution `dpi`, it stores:

$$
H_{raw} = \operatorname{float32}(dpi \cdot 16 \cdot w_{mm} \cdot 0.01968503937007874).
$$

The physical path uses deterministic binary64 operations before the float32 store. Width must be finite, positive, and at most 65,536 raw units. The renderer selects its thin path when `H_raw < 16`, which is below two full pixels; widths at or above 16 use the ordinary AA path.

The minimum-width option affects the Paint outline mask. Other admitted Polyline routes accept the same option while retaining their native output: raster widths below 16 use the integer path without `RVVectorDraw`; widths at or above 16 already exceed its `float32(16 * float32(0.6))` floor. Fill-only does not consume a line width, and Line targets persist the requested LC width rather than a display floor. Straight and Curve producers follow the same split. The session captures the option independently of the retained PFF settings.

The session checks point indices against their signed field. It accepts duplicate input events while appending consecutive equal points only once. Straight paths need distinct integerized endpoints. Curve normalization counts new graph records and work during subdivision. Pending curves are part of that graph. Antialiased and thin paths track samples, temporary storage and cumulative work before publication.

## Geometry construction

### Straight paths

The straight builder creates one linear subcurve and Model per edge. Adjacent edges share vertex identity and line members use selector 1. `close_shape` appends a separate final vertex whose coordinates equal the first point, producing the closing edge. If an open input already ends at the first coordinate, the straight contour's native seam finalizer still runs on the coordinate-equal endpoints; it does not add another edge.

The shared straight contour builder computes native endpoint profiles for corners. Polyline passes those profiles to the thin or AA renderer without placing them in the serialized graph. Rectangle/shape callers may use the same producer with different settings; this does not make all vector tools part of the Polyline UI.

### Curve paths

With `curve` enabled, the input nodes are converted to a chain of quadratic spans. Each adjacent pair first creates a midpoint using signed arithmetic-shift semantics (floor division by two for negative sums). Open paths begin at the first input point, pass through successive adjacent midpoints with each intervening input point as a control, and finish at the last input point. Closed paths also build the final and first midpoint spans. A closed two-node Curve produces no spans.

Each raw quadratic compares the float32 headings from its start-to-control and control-to-end vectors. A turn below 30 degrees is retained. Larger turns are split at one half, with the right half queued before the left so processing remains left-first. If either half has saturated squared chord length below 64 raw-square units, the source span is retained with a midpoint control instead of recursing. One forward prune pass removes spans whose squared endpoint distance is at most 16; it reattaches the following control to the retained vertex using the native intersection/projection rules. Coordinate-equal but identity-distinct vertices still participate in reattachment.

After pruning, a single ordered pass partitions Model ownership at joints whose normalized angular gap is below the stored float32 threshold:

$$
\tau = \operatorname{float32}(\min(177, 150 + H_{raw}/16)).
$$

The partitioner preserves span order and shared vertex identities; it does not normalize the graph a second time. Every Model is a quadratic Model2 (`flags = 2`), and its line member uses selector 1. Only the global first and last spans carry outer round-cap state.

At each partition joint, the producer derives transient endpoint profiles from the neighboring headings. The profile radius is `float32(max(0, H_raw - 0.0625))`. Equal float32 headings leave the profile empty. Every emitted half has zero trim and kind 0 or kind 2: kind 0 carries its P0/P2 endpoint with no control or middle point, while kind 2 carries the quadratic controls and midpoint. If both halves are kind 0, the producer leaves the whole endpoint profile null. Profile records travel beside the geometry and are not added to the archive. For a decorated fresh Model2 chain, the profiled AA admission path checks the actual Models, vertices, subcurves, line members, spans, and endpoint profiles, then reconstructs the group bounds from that graph rather than trusting cached rectangles. The thin renderer instead reads the original Model flag bits to choose linear versus quadratic stepping; coincident control aliases do not rewrite those original flags.

The geometry producer uses deterministic binary64/PC53 operation order and stores headings, widths, and selected intermediate values as float32 where the source does. This documents the current implementation's arithmetic. It does not prove the original runtime's floating-point control word or last-bit output on every host.

## Fill construction and raster behavior

Fill-only forces runtime closure while leaving the captured `close_shape` setting unchanged. It requires at least three input points and builds a fresh centerline with `H=0`; dormant pen width and pen color do not participate. The native constructor at `55AA30` starts its element width at zero, but `55ADD0` does not read width for FillOnly and a reused native tool can retain a prior width value. This stateless core path builds a fresh H=0 source graph and does not model that reusable-tool state. With fill and outline enabled, fill uses the same actual-width contour built for the outline. The fill adapter reads each fresh source Model's `flags & 3`: mode 3 denotes a straight span and mode 2 a quadratic span. It preserves those source modes and the source vertex/control relationships when creating a transient face graph.

A closed contour must pass bounded simplicity certification before fill. The adapter accepts integer raw coordinates through absolute value 134,217,727. It checks vertex, span and model counts, transient storage and certification work for overflow. It preserves the source Model's `flags & 3` mode and rejects collapsed individual spans, collinear quadratic backtracking, crossings, overlapping adjacent edges, and nonadjacent contacts that fail its conservative separation proof. For a linear Model, the proof uses the original endpoints `A/E`; for a quadratic Model, it uses the original `A/C/E` control hull. Native quadratic projection estimates a four-chord length `L4` at `t=0, 0.25, 0.5, 0.75, 1`, then uses `n=max(2,trunc(L4/64))`; it evaluates `t_i=F32(i*F32(1/n))`, floors those samples, projects onto each integer chord, and floors the projected point. The adapter expands each source hull by an outward-rounded per-axis envelope `2 + 8*R*2^-23`, where `R` is the largest absolute raw coordinate in the span, to cover that projection and flooring error under PC53 arithmetic. For a candidate normal `(nx, ny)`, the proof scales the per-axis envelopes by `abs(nx) + abs(ny)` before checking separation. Candidate axes include the coordinate axes and normals from the original hull edges; adjacent spans must prove that their only shared contact is the ordered common endpoint. This is a conservative admission proof over the original control hull, not recursive curve subdivision.

The proof also requires more than four raw units of axis separation where applicable. Four is a modern admission margin, not a single native near-touch epsilon. The adapter rejects source-span endpoint pairs and open-contour endpoints whose squared distance is at most 16; that conservative input gate does not identify a native endpoint-projection threshold. Static source research identifies two separate native checks: endpoint candidates at squared distance 4 (radius 2), and graph-vertex snapping at squared distance 16 (radius 4). The current adapter does not claim that those native tolerances are one shared threshold or that its normalizer is a complete native reimplementation. For closed contours, before loop orientation, the raw control-hull extent multiplied by 16 must fit the native signed 32-bit difference domain. Orientation then sums signed 64-bit area terms at 16x scale; each quadratic uses the exact scaled midpoint numerator `4 * (A + 2*C + E)`. Overflow and zero signed area reject the fill candidate. The current single-loop adapter has no general hole solver and does not substitute an even-odd approximation for an unresolved graph. A valid open contour, a pruned-empty Curve, or an empty source graph returns no finite fill region. In a combined operation this skips fill and allows the outline stage to continue. Invalid geometry, resource exhaustion, or cancellation aborts the staged operation before publication.

The host rebuilds the native line-collection bounds used for selection and capture gates from each source Model: linear Models use `A/E`, quadratic Models use `A/C/E`, and the box expands by `trunc(H_raw)`. Active endpoint-profile points are unioned into these bounds. The host does not use cached renderer span rectangles or cached Model scalar bounds for this gate. The fill pass renders at 1x and overwrites covered pixels with the projected Color64 value, including alpha-zero colors. A 32-bit raster receives the high-byte channels; a 64-bit raster receives the full channels. The adapter truncates the raw left/top/right/bottom edges by 16 toward zero, increments right/bottom, intersects that rectangle with selection bounds, then expands the admitted clip by two pixels within the raster. Before filling, it checks the native capture rectangle: with `M = 1 + trunc(H_raw / 4)` for an outline or `M = 0` for fill-only, the admitted edges are `trunc(left/16)-M`, `trunc(top/16)-M`, `trunc(right/16)+1+M`, and `trunc(bottom/16)+1+M`; each must fit the signed integer range. A selection-bounds miss skips only the fill pass; it does not abort a later outline. The renderer checks actual selection membership for each covered pixel.

The outline follows fill in the same candidate raster. For `H_raw < 16`, the thin path builds an integer mask and directly copies the pen over visited mask pixels; it applies the original Model flags and does not force aliasing quadratic spans into lines. For `H_raw >= 16`, the ordinary outline renderer uses a 2x scratch surface and blends into the already-filled candidate. Selection bounds clip both paths, with mask membership checked at write time.

Thin alpha-zero painting also performs native-style tile optimization inside its clip. It can remove latent RGB or canonical empty storage from a physical 256x256 tile even where no mask pixel was active. Therefore `changed_pixels == 0` can still mean the tile storage changed and the operation is performed. Ordinary AA2 logical-pixel no-ops create no history. The transaction compares tile presence and bytes as well as logical pixels before deciding whether to publish. An ordinary thick transparent stroke leaves live storage unchanged and stays a clean no-op; a later canonical Save still normalizes that storage through native Optimize, as described in the [Native Storage Optimize Contract](native-storage-contract.md).

## Session, history, and failure behavior

For a Stylos drawing, an unselected Vert-Line polyline binds its new line's raw bounding box to the active child. A selected polyline binds the converter's replacement bounds. The history binder inflates that window by 16 raw units on each edge. Separate display bounds preserve the native order of expansion and truncation near zero. All 126 drawings in a production cut supported a three-point polyline, save/reopen and restoration of the active child’s ordered line list on Undo and Redo.


The session holds a borrowed `Document*`; the Document must outlive it. Construction freezes the target, selection, settings, and current generations and rejects floating content or an unsupported target. Appending raw points changes only the session's point list. `Escape` removes the last stored point when more than one is present and cancels at one or zero points. `Enter` finishes using captured closure policy.

`finish_near_start()` is the normalized raw-point API for the native close gesture. After two stored points, it ignores a probe equal to the last stored point; otherwise a probe within 128 raw units (eight pixels) of the first point forces runtime closure. The probe is not appended, and the captured `close_shape` setting is unchanged. This helper does not provide pointer/view lowering or a full pointer modal lifecycle.

Finish stages the operation on a Document copy, commits one `Polyline` history item with current selection preserved, then rechecks the captured target before swapping the candidate into the live Document. A stale target, cancellation, invalid input, allocation failure, or budget failure discards the candidate and captured points without publishing partial pixels or history. A successful CEL save/reopen persists the raster result; transient points, endpoint profiles, and undo state are not written to the vector archive. The target must use ordinary marked raster owner `0x10000100` and active plane `0x10000001`, with plane opacity mode 1 and matching owner/document/raster DPI. Both owner and plane must be visible and marked. Positive raster dimensions must fit raw coordinates and the pixel count must fit the storage type. Curve normalization, face checks, antialiased drawing and thin mask rendering account separately for work, points and temporary storage. Errors leave the live document unchanged.

## CLI use

The CLI accepts `input output operation` and repeated raw point pairs:

```sh
build/macos-arm64/paintman_process input.cel output.cel polyline \
  --point-raw 64 64 --point-raw 192 64 --point-raw 192 192 \
  --curve 1 --pen-px 2 --color64 ffff00000000ffff
```

The command writes a CEL or DGA file according to the output extension. To add a fill pass, explicitly enable it and provide its color:

```sh
build/macos-arm64/paintman_process input.cel output.cel polyline \
  --point-raw 64 64 --point-raw 320 64 --point-raw 320 320 \
  --create-line 1 --create-fill 1 --fill-color64 ffff00000000ffff
```

Fill-only uses `--create-line 0 --create-fill 1`; it closes the contour and ignores pen width. `--close-shape 1` closes a line or Curve contour. `--pen-px` and `--pen-mm` select mutually exclusive width fields; `--units px|mm` selects the active field. `--prefs` loads the Polyline `pref.pff` settings before explicit options override them. The CLI projects colors against the active plane and atomically writes the resulting file.

## Boundaries

This contract covers the current headless raster core and CLI; vector targets are covered by the [Vector Tool Output Contract](vector-tool-output-contract.md). Polyline provider controls and persistence-window interaction, Canvas gesture handling, pointer/view coordinate lowering, magnet and angle lock, scaled-DPI mapping, other target families, variable-width strokes, archive decoding for transient endpoint profiles, persistent face archive decoding, and a complete planar topology solver are outside this surface. The current fill adapter accepts one certified simple loop without holes. Its conservative hull proof does not establish byte-preserving behavior for every native all-pairs intersection, graph mapping, or corner-repair path. Source-derived geometry and tests are not original PaintMan pixel goldens.

## Focused checks

The current CMake targets are `paintman_polyline_tool_contracts`, `paintman_vector_curve_path_builder_contracts`, `paintman_vector_path_fill_builder_contracts`, `paintman_vector_render_contracts`, `paintman_vector_thin_render_contracts`, and `paintman_process_cli_contracts`. A macOS focused run can use:

```sh
cmake --build build/macos-arm64 --target paintman_process \
  paintman_polyline_tool_contracts paintman_vector_curve_path_builder_contracts \
  paintman_vector_path_fill_builder_contracts paintman_vector_render_contracts \
  paintman_vector_thin_render_contracts paintman_process_cli_contracts
ctest --test-dir build/macos-arm64 -R '^(paintman_polyline_tool|paintman_vector_curve_path_builder|paintman_vector_path_fill_builder|paintman_vector_render|paintman_vector_thin_render|paintman_process_cli)_contracts$' --output-on-failure
```

No original-runtime UI interaction is part of these contract checks. The bounded contracts and source-derived checks do not establish full runtime pixel parity.

## Source references

The native ownership and input lifecycle are documented in the Polyline provider/session closure. The related Line and Curve backend, curve region conversion backend, and vector paint transaction layer provide source context for Model construction, endpoint profiles, fill dispatch, and session ownership. The checked-in headers and implementations listed above define the current public C++ behavior; these static reports do not turn the core implementation into a native-runtime pixel golden.
