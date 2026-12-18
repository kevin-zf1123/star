# LINE and CURV Core Contract

This document describes the current headless LINE/CURV path from typed settings and owner-local points to raster pixels. The core can build transient vector geometry, rasterize it into a supported CEL plane, and publish one document edit. The Qt pointer and display-coordinate adapter calls this core; its native preference consumers are described in the [application contract](application-preferences-contract.md).

On vector targets (ordinary Line/Vert-Line owners with Vert-Line children, and Paint/Select owners with Border-owned pure-Line children) the same entry points and session persist native Line graphs instead of pixels, and `apply_line_curve_selected` adds the selected-area route. Those routes, their selection packet, output admission, and history rules are defined in the [Vector Tool Output Contract](vector-tool-output-contract.md#5-line-and-curv); this document covers the raster path.

## Scope and ownership

`LineToolSettings` represents the shared LINE/CURV provider stored under `Tool/LineTool/pref.pff`. `LineCurveToolSession` borrows a `Document` for its lifetime and snapshots the target, settings, active units, current color projection, selection, and source generations when it starts. The session owns its captured document copy and transient draft; the caller must keep the borrowed `Document` alive.

The draw path builds a temporary graph and sends it to the integer-circle renderer. The graph and its endpoint profiles are not added to the CEL archive. Only the resulting raster tiles become document content.

```text
settings + current color + target DPI
                 |
                 v
         material projection
                 |
raw points -> endpoint nudge -> integer points
                 |
       taper -> normalize CURV -> Model partitions
                 |
      transient graph + endpoint profiles
                 |
          source/resource gates
                 |
    integer-circle candidate raster
                 |
      compare tiles and logical pixels
                 |
       one history publication or reject
```

The graph producer and raster consumer use bounded raw coordinates measured in sixteenths of an owner-local pixel. The renderer works on integer destination pixels; owner translation is applied when it reports document damage. Raster edits use copy-on-write tiles so a failed build, cancellation, stale session, or allocation limit does not partially replace the source.

## Public API

The public data passed through the core is compact:

```cpp
struct LineCurveRawPoint { double x, y; }; // owner-local raw units, 1/16 pixel

struct LineCurveRawDraft {
    VectorLineCurveKind kind; // Line or Quadratic
    LineCurveRawPoint start, control, end;
};

struct VectorLineCurveMaterial {
    float raw_half_width;
    float raw_inlet_length;
    float raw_outlet_length;
    std::uint64_t runtime_color;
    bool pattern_rect;
};

VectorLineCurveMaterial line_curve_material(
    const LineToolSettings&, std::uint64_t current_color,
    double owner_dpi, bool use_millimeters,
    ToolMaterialEnvironment environment = {});

VectorCurvePathContour line_curve_contour(
    const LineCurveRawDraft&, const VectorLineCurveMaterial&,
    std::stop_token stop = {});

LineCurveToolResult apply_line_curve(
    DocumentData&, const LineCurveRawDraft&, const VectorLineCurveMaterial&,
    const std::optional<RasterSelection>& selection = {},
    std::stop_token stop = {});
```

`line_curve_material` validates the active unit values and returns float32 runtime dimensions. `line_curve_contour` produces a temporary `VectorLineGeometry` plus span-ordered `VectorSpanProfiles`. `apply_line_curve` gates the destination, builds and rasterizes a candidate, then replaces the active raster only when tile storage or logical pixels changed. It does not create document history by itself; use `LineCurveToolSession` when the caller needs the document history transaction.

The session accepts raw points in stages:

```cpp
LineCurveToolSession(Document&, VectorLineCurveKind, LineToolSettings,
                     std::uint64_t current_color, bool use_millimeters);
LineCurveToolResult begin_raw(LineCurveRawPoint);
LineCurveToolResult update_endpoint_raw(LineCurveRawPoint);
LineCurveToolResult release_endpoint_raw(LineCurveRawPoint);
LineCurveToolResult update_control_raw(LineCurveRawPoint);
LineCurveToolResult commit_control_raw(LineCurveRawPoint);
void cancel() noexcept;
```

LINE publishes at endpoint release. CURV endpoint release enters the control stage; the next control commit publishes. Updates remain transient. Each successful session creates at most one history item. Explicit cancellation terminates the modern session and releases its snapshot.

## Provider settings and color

The PaintMan provider stores twelve bare ASCII keys in this order: `PenWidthMm`, `PenWidthPx`, `InOn`, `InLengthMm`, `InLengthPx`, `OutOn`, `OutLengthMm`, `OutLengthPx`, `MagnetOn`, `MagnetPower`, `AngleLock`, and `PatternRect`. Integer fields use signed 32-bit big-endian payloads; floating fields use binary64 payloads. Provider loading examines the first exact-label record. If its payload has the wrong width, the current field value remains unchanged and a later duplicate is not searched. The merge path can retain unshadowed records from the previous archive. Stylos stores the first eleven and uses a round tip. [Stylos Line and Curve](stylos-vector-pen.md#line-and-curve-endpoint-angles)

Defaults are 0.5 mm / 5 px pen width, disabled inlet and outlet tapers, 5 mm / 50 px for each taper length, magnet disabled with power 2, angle lock disabled, and pattern rectangle disabled. There is no curve-mode or color field in this provider. The draw caller supplies the current `Color64`; the session projects and freezes it at construction.

At 144 DPI, the default pixel width produces a raw half-width of 40, equivalent to 2.5 pixels. In pixel mode the core computes `PenWidthPx * 8`. In millimeter mode it computes the binary64 product `(DPI * 16 * PenWidthMm) * 0.01968503937007874`, then stores the result as float32. The active half-width is bounded to `[0, 65536]` raw units. Enabled taper lengths use `pixels * 16` or `(DPI * 16 * millimeters) * 0.03937007874015748`, also stored as float32 and bounded to `[0, 2^30]` raw units. Any nonzero `InOn` or `OutOn` enables its corresponding length; an inactive length is not read. The active half-width may be zero.

The color projection follows the captured target context. Opacity mode 4 produces opaque weighted gray and returns before the normal depth-1 white rule. For other modes, families `0x21110001` and `0x21120001` force alpha to opaque. A depth-1 pure-white RGB value then becomes transparent white. The projection is a runtime material, not persisted provider state.

DGA drawing and correction layers require valid pool counts, references and representable archive sections. Visible unlocked Vert-Line children support Line and Curve at drawing-layer opacity. Each tool appended one line to every drawing of a 126-file production cut, survived save/reopen, and restored the respective child line order on Undo and Redo. Four examples also exercised selection-clipped output. A 3,606-pixel source stroke clipped to a 12 × 9 selection produced a new LC bounded to 272 raw units horizontally. The converter also retained the two outside portions in its temporary owner, so the history window spanned 57,681 raw units. Undo and Redo preserved line membership and changed child list order on this wider window.

## Coordinates and seed construction

Each input point is a finite double in owner-local raw units, where 16 units equal one pixel. Each coordinate has magnitude at most `2^30`. This API starts after view-to-owner conversion: it does not accept screen points, viewport matrices, scroll, zoom, snapping, or pointer events.

Before integerization, the producer evaluates the source's strict binary64 interval tests: `r(A.x - 1e-8) < E.x < r(A.x + 1e-8)` and the same relation for `y`, where `r` is the binary64 operation barrier. If both axes pass, it adds one raw unit to `E.x` using the same binary64 operation order. This is not interchangeable with an absolute-difference test: at large magnitudes both rounded bounds can equal `A`, so the strict test may not nudge. The producer then truncates each coordinate toward zero. CURV truncates the supplied control point directly to `C`; LINE ignores its control field and obtains its inactive Model control by signed arithmetic-shift midpoint. Coordinates are checked again after the nudge, and signed-32 midpoint/difference or later bounds overflow is rejected. A negative fractional endpoint can still collapse to the same integer coordinate after a nudge while retaining separate endpoint identities.

Native CURV's first-release epsilon is tested in view/world space before conversion to owner-local raw coordinates. Native LINE also has a click-without-drag branch that may commit an immediate straight line. The raw API has neither that view/world adapter nor pointer history, so a raw CURV endpoint release always arms the control stage, including when its endpoints coincide. A UI adapter must resolve these event rules before calling the raw API. The raw API rejects nonzero magnet and angle-lock settings: the Qt pointer adapter resolves them before constructing the session. PatternRect selects the square-mask raster branch.

## Taper and curve graph construction

The producer constructs endpoint taper nodes before normalizing a quadratic. A LINE uses its endpoint chord length `G`; CURV estimates `G` by summing four chords through the quadratic at `t = 0.25, 0.5, 0.75, 1`. If the segment count implied by `trunc(G / 64)` exceeds four, the producer recomputes the length over that many samples using float32 `h = 1/n` and float32 `t_i = i*h`.

For inlet and outlet lengths `Li` and `Lo`, the producer stores their float32 sum `S`. When `S >= G`, it scales both lengths so their total fits the segment. Otherwise the inlet endpoint is `Li/G` and the outlet start is `1-Lo/G` for enabled tapers. Taper node count is `1 - trunc(-0.03125 * effectiveLength)`. Node parameters and scales are stored as float32 values; the scale is generated from the native sine-angle progression. At each step the producer adds the float32 step to the preceding stored float32 angle in binary64, evaluates sine using that unrounded sum, then stores the angle as float32 for the next step.

Quadratic normalization compares the float32 endpoint headings of each quadratic half. A turn below 30 degrees keeps the span. Larger turns split the span at one half unless a resulting half-chord has squared length below 64; in that short-span case the original span remains with a midpoint control. Split coordinates use signed floor arithmetic, and taper nodes are split with the native seam epsilon `0x3A83126F`. The previous knot's snap test takes priority when both seam tests are near a knot.

After normalization, a single forward pass removes spans whose endpoint chord squared is at most 16 and reattaches their controls to the surviving graph. It does not reparameterize surviving width nodes. CURV spans are then grouped into Models at turns below the float32 threshold `min(177, H * 0.0625 + 150)`. The threshold is stored as float32. There is no second normalization after partitioning.

The generated graph preserves endpoint vertex identities and forward selector-1 membership. LINE Models use flags 3 for fixed width and 1 for variable width. CURV Models use flags 2 for fixed width and 0 for variable width. “Fixed” means both taper lengths are zero; otherwise the producer emits variable-width nodes. The projection's `span.linear` field recognizes endpoint-control aliases, but the integer sampler selects its branch from the original Model bit 0. Thus a CURV Model with flags 2 or 0 remains on the quadratic sampling path even when a span's control equals an endpoint; bit 1 selects fixed width.

The producer emits transient endpoint profiles for CURV Model joins. Profile trim values are zero. Kind 0 contributes only its two endpoint points; kind 2 contributes the quadratic half and its control/middle point. A profile set with both halves of kind 0 is omitted. Active profile points expand the stroke bounds; they do not become extra integer-circle samples. Span bounds use A/E for a Model whose original bit 0 marks LINE, otherwise A/C/E; the renderer expands that box by `trunc(H * maximumScale) + 1`. The separate Model pre-gate expands by `trunc(H * modelMaximumScale)` and unions active profile bounds.

## Raster contract

The consumer admits a bounded, isolated fresh source graph: one shared pen, unique line/model/subcurve/scale/vertex ownership, reciprocal adjacency, forward selector-1 Models, open identity-distinct contour endpoints, null targets and crosspoints, and only Model flag bits 0 and 1. It reconstructs bounds from source fields and active profiles before sampling; cached archive rectangles are not trusted. A whole-Model bounds test runs before each independently bounded subcurve test. A rejected Model or subcurve gate does not advance spacing. Once a subcurve passes those gates, the renderer walks its full sample path even when some dabs lie outside the raster clip; clipping and selection-carrier membership constrain mask writes, not spacing or traversal.

The renderer samples fixed LINE Models at their two endpoints and variable LINE Models at their width-node parameters. A quadratic uses at least two subdivisions; its count comes from the four-chord length divided by the target-resolution sampling denominator. It computes float32 `h = 1/n`, then float32 `t_i = i*h`, evaluates each point, rounds raw positions by `trunc(value + 0.5)`, and converts raw units to destination pixels with signed truncation by 16. Variable-width scales are interpolated from the stored float32 node values.

For each accepted sample pair, an integer Bresenham walk places filled integer-circle dabs. A single spacing accumulator carries across accepted spans of a `Line` and resets at the next `Line`. The first dab always emits; later dabs compare the native integer conversion of distance since the previous dab against `F32(2*r) * widthScale * 0.01`, where `r = F32(H / 16)`. The dab diameter is at least one pixel, so `H == 0` still paints a one-pixel dab. All supported widths use this integer direct-overwrite path; there is no 16-unit transition to the antialiased outline renderer.

Depth-32 targets store the high byte of each packed 16-bit color word. Depth-64 targets store the complete 16-bit words. The renderer overwrites destination color; it does not alpha-blend these LINE/CURV dabs. A packed color whose effective alpha is zero skips allocation of missing tiles. It also applies the native whole-physical-tile alpha optimization inside the effective clip, which can delete a tile even when no logical pixel changed. That storage-only change is still reported as performed and can create history.

The selection's stored bounds restrict the effective raster clip, and its native carrier is checked for each candidate mask write. Once a Model and subcurve pass their bounds gates, the full accepted path continues through spacing even when clip or carrier checks suppress its writes. A masked selection without backing storage is rejected. Selection holes prevent writes; they do not change the captured document or selection state. The renderer preserves the source raster and builds a candidate before publishing.

## Square pattern rasterization

Nonzero PatternRect selects a separate mask builder. Points are divided by16 and truncated to owner pixels before construction; this branch ignores taper and the ordinary coincidence nudge. Width is `max(1, trunc(raw_half_width * 0.125))`. Width1 uses an endpoint-inclusive Bresenham line. Larger widths use the original six-vertex polygon, with each square extending right and down from its point, and the native inclusive polygon rasterizer.

A quadratic uses four-chord length, `n=max(2,trunc(length*0.25))`, float32 `h=1/n` and float32 sample parameters. Integer sample points use floor. Segments accumulate into one fresh binary mask before one color transfer. Depth32 keeps each word's high byte; depth64 keeps all words. The selection's logical extent clips transfer; a masked selection visits only its physical carrier, so pixels outside that carrier remain unvisited by the cleanup predicate. Alpha-zero transfer optimizes complete physical tiles intersecting the native expanded transfer clip, even when selection removes every mask bit.

This branch retains normal same-DPI32/64 admission, atomic candidate publication, cancellation and one history item. Mask, source and candidate storage are counted with work and quadratic samples under [resource accounting](resource-accounting-contract.md). Static anchors are PaintMan553970/543C90/540420/540EE0 and rcwCmn1056F920. The Qt gesture uses the same core for committed output; its outline preview does not certify the native temporary pixel cache.

## Session publication and limits

For raster targets, session construction requires a marked, visible, normal raster target with same-DPI owner and target metadata, a supported raster depth of 32 or 64, valid dimensions, a settled document without a floating selection, and zero busy flags (`flags[0]`) on both the active owner and target. This busy check belongs to the LINE/CURV frontend; the shared SHAP target predicate does not provide it. The target and selection are captured when the session begins. Each later stage checks document/selection generations, active layer and plane, metadata, target identity, and captured tile contents; a stale session terminates without replacing newer content.

The operation checks dimensions, raster and archive storage, temporary and copy-on-write buffers, source pools, references, generated nodes and sample counts. Construction and normalization also check coordinate arithmetic and cumulative work. Cancellation is polled during construction, sampling, tile processing, and before publication. Invalid input throws `invalid_argument`, resource exhaustion throws `length_error`, and a requested stop throws `runtime_error` from the lower builders/renderers; session results classify a requested stop as cancelled.

The session renders into a copied document, compares both tile presence/bytes and logical pixels, computes damage in owner coordinates, and commits one history entry only when the final storage or pixels differ. A normal pixel-identical redraw creates no history. A storage-only alpha optimization does create history. On failure, cancellation, or stale capture, the original document remains in place.

## Command-line use and boundaries

`paintman_process` provides headless `line`, `curve`, and `line-prefs` operations. Its point options use the same raw owner-local units as the core API. For example:

```sh
paintman_process - output-line.pff line-prefs \
  --pen-px 5 --in-on 1 --in-length-px 50

paintman_process input.cel line.painted.cel line \
  --start-raw 128 128 --end-raw 320 192 \
  --pen-px 5 --color64 ffff000000000000 --layer 0 --plane 0

paintman_process input.cel curve.painted.cel curve \
  --start-raw 128 128 --control-raw 128 192 --end-raw 192 192 \
  --pen-px 5 --color64 ffff000000000000 --layer 0 --plane 0
```

The examples describe the current command surface, not native screen gestures. A caller using `--prefs` loads provider settings before explicit options override them. Preferences store active and inactive unit values separately; a draw command selects one unit system for material conversion.

```sh
ctest --test-dir build/macos-arm64 \
  -R '^(paintman_line_tool_preferences|paintman_vector_integer_render|paintman_vector_line_curve_path_builder|paintman_line_curve_tool|paintman_vector_curve_path_builder|paintman_polyline_tool|paintman_vector_path_fill_builder|paintman_tool_preferences|paintman_document_history|paintman_selection|paintman_process_cli)_contracts$' \
  --output-on-failure --parallel 8
```

This evidence is macOS functional validation only. The focused Qt preference contracts additionally exercise the actual square-pattern and magnetic LINE gestures. Original-runtime, Windows and FreeBSD execution remain unrun; it does not establish complete native pixel/cache parity.

The Qt controller maps view positions into raw owner coordinates. Its private one-bit LINE/CURV preview renders before selection clipping. On supported 8× DetailLine planes the temporary AA option selects 1× or 8× coverage. Final output modifies covered target bits within the document-DPI selection. A nonmatching selection carrier DPI is rejected. Exact GDI feedback, display-space immediate-LINE behavior and native runtime pixels remain unverified. Original Windows runtime behavior has not been executed in this validation environment; the project target is PaintMan 6.6.0, the version of the available original static binary (6.6.0.0).

## Code and source references

The public surface is declared in `include/retas/line_curve_tool.hpp`, `include/retas/vector_line_curve_path_builder.hpp`, `include/retas/vector_integer_render.hpp`, and `include/retas/line_tool_preferences.hpp`. The corresponding implementations are `src/tools/line_curve_tool.cpp`, `src/vector/geometry/vector_curve_path_builder.cpp`, `src/vector/render/vector_integer_render.cpp`, and `src/io/preferences/line_tool_preferences.cpp`; command parsing lives in `src/cli/process.cpp`.

Relevant contract tests are `tests/line_tool_preferences_contracts.cpp`, `tests/vector_integer_render_contracts.cpp`, `tests/vector_curve_path_builder_contracts.cpp`, `tests/vector_line_curve_path_builder_contracts.cpp`, `tests/line_curve_tool_contracts.cpp`, `tests/polyline_tool_contracts.cpp`, and `tests/process_cli_contracts.cpp`. Static evidence describes the original binary; it is not original-runtime execution or a golden-image comparison.
