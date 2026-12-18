# EPS export contract

`can_export_eps` and `encode_eps` in `include/retas/eps_export.hpp`, and the production `eps-export` CLI, provide read-only EPS output for GAP-F03/N17. The authoritative native basis is PaintMan EPS Export Backend, PaintMan 6.6.0.0 x86 static assembly. The Chinese reader mirror is [EPS 导出合同](zh/eps-export-contract.zh.md).

## Selection and page

The query finds the first visible exact Line root `0x22100000` or Paint root `0x21200000` in stored order. It does not inspect saved bounds. Vert-Line `0x24400000`, Select `0x20800000`, Temp and raster roots are excluded; a later root cannot replace an eligible first root with an empty page. Current layer/plane, marks, busy, opacity, document selection, paper/camera geometry and owner XY do not choose or translate the exported content.

Visible Pure/Vert Line children (`0x21110001`, `0x21120001`, `0x21210001`, `0x21220001`) contribute every referenced LC's positive saved bounds. Visible Paint children (`0x22100001`, `0x22100002`) contribute every referenced Face Region's positive saved outer bounds, regardless of Face flags. Holes do not enlarge the page. Other child families do not emit. An empty LC or inactive Face may therefore establish a page without a drawn path.

Negative left/top alone are rebased to zero, shifting right/bottom by their negations. DWORD arithmetic wraps explicitly as in the original. A degenerate normalized page returns empty bytes. No file is created or replaced, and the exporter does not try a later root. Point scale is `72 / (16 * owner DPI)`.

Integer Vertex transformation preserves the original DWORD operation order:

```text
X = wrap_i32(shiftX + x) * scale
Y = wrap_i32(((page.bottom - shiftY) - y) + page.top) * scale
```

Cubic controls use floating arithmetic in the distinct original order: `(shiftX + x) * scale` and `((page.bottom - (shiftY + y)) + page.top) * scale`.

## Paths, color and width

Children, child LC/Face lists, LC/Loop members, holes and SC lists retain stored order. A path emits one `moveto` from its first member; later Models do not add a new `moveto`, even if disconnected. A nonzero selector, including a negative value, traverses a Model's SCs forward; zero traverses them backward. Only `Model.flags & 1` chooses `lineto` versus `curveto`. Saved endpoint decorations and the raster renderer's geometry certificates are not consulted.

For a quadratic SC with physical endpoints A/B and saved control Q, the cubic controls are `wrap_i32(A + 2*Q) * stored_one_third` and `wrap_i32(B + 2*Q) * stored_one_third`, component by component. Reverse traversal swaps the two controls. The stored binary64 constant has bits `0x3fd5555555555555`; this is multiplication after DWORD wrapping, not division of an unbounded double sum by 3.

Nonempty LCs emit RGB, width and path. RGB consumes full unsigned WORD R/G/B lanes, multiplying by the stored reciprocal with bits `0x3ef0001000100010`; alpha is ignored. Width uses only the first member Model's fixed bit (`flags & 2`). Fixed width is the LC's saved Float32 half-width. Otherwise, every raw width-node Scale occurrence across every member/SC is summed in physical order, multiplied by the LC half-width, then divided by the node count. Later Models' flags, selectors, Scale parameters and CrossPoints do not change this average. The emitted width doubles the result and multiplies by point scale. Every LC emits `stroke\n\n`, including an empty LC, which skips RGB/width/path entirely.

A Face tests bit 0. When set, it emits RGB, then its outer path and `closepath` if the outer is nonempty; only then does it emit each nonempty hole and `closepath`. Empty outers skip all holes. Every Face emits `fill\n\n`. Flags 2/4 normally produce only this empty fill. The loaded archive codec initializes color to zero unless the low nibble is 1; odd unknown loaded flags can therefore enter bit0 EPS emission with black RGB. This is the loaded-object behavior, not an EPS recoloring rule or a claim about arbitrary native live union state.

The envelope uses LF, `%!PS-Adobe-3.0 EPSF-3.0`, the native single-percent `%Creator: PaintMan`, a four-number `%%BoundingBox`, and final `%%EOF\n`. Numbers have three fractional digits. There is no `newpath`, `showpage`, alpha, gradient, texture, raster, clipping or extra line-style output. Ordinary nonzero-winding `fill` consumes the stored hole orientations.

## API, CLI and safety policy

```cpp
bool can_export_eps(const DocumentData&) noexcept;
Bytes encode_eps(const DocumentData&, std::stop_token = {});
```

```sh
build/macos-arm64/paintman_process input.cel output.eps eps-export
build/macos-arm64/paintman_process input.dga output.EPS eps-export
```

The CLI accepts no options and requires an `.eps` output, case-insensitively. Its JSON reports `operation`, `generated` and `bytes`. Empty generation succeeds with `generated:false` and leaves both an existing destination and an absent destination unchanged. An equivalent input/output file, including a hardlink, rejects. Successful bytes are fully generated before the existing atomic file writer publishes them. Errors leave prior output intact. The original Windows exporter directly truncates its final path; atomic replacement is a deliberate reconstruction safety policy.

Generation never changes the source document's bytes, preview, cache, path, dirty state, selection or Undo/Redo. This is a const-data encoder, not a UI session or save-dialog implementation. Source mutation concurrent with encoding is outside this API's ownership contract.

EPS export checks input sections, children, live records and repeated geometry, Border and child references. The output section and cumulative work must be representable. A borrowed framing scan applies before owning decoding; sparse H does not allocate holes. Material leaves stay raw and are not rendered or expanded. The typed decoder validates the whole archive, and recognized hidden siblings also pass framing and direct child LC/Face ownership checks. This is broader safety validation than the native query. Malformed consumed references, an empty first Model, nonfinite output numbers, nonpositive/nonfinite DPI or a degenerate point scale, variable width without nodes, cancellation and budget exhaustion throw without publishing bytes. Native zero-count variable width divides by zero unchecked; it is not a native normal-false result.

Formatting uses locale-independent `to_chars` and explicit binary64 arithmetic at reconstruction operation boundaries. Native helpers use x87 intermediates and process-global CRT formatting; halfway rounding, wider precision and non-C locale byte equivalence are not claimed. No PostScript interpreter, original executable, UI, Windows, pen, mouse-control or device validation is required or performed for this unit. EPS QAction/dialog integration, SWF and Score sidecars remain separate gaps; CEL/DGA/PFF schemas and existing public type layouts stay unchanged.

## Evidence and validation

Native anchors in PaintMan Win32: selector/query1054996–1055083; bounds/rebase1055092–1055234; integer/control transforms1054268–1054331; path1054623–1054990; cubic controls658596–658626; width674350–674411; LC writer1055253–1055375; Face writer1055381–1055500; no-file1055700–1055719; scale/header/body/EOF1055806–1055936. Loaded Face zero initialization and exact-low-nibble color reads are668878–668896 and668980–668985. These are static findings, not original-runtime output captures.

The focused core and actual CLI suites compare complete independently authored EPS bytes for linear/quadratic paths, both directions and negative selectors, first-Model and averaged raw widths, consumed versus unused NULL endpoints, repeated members, controls equal to endpoints, DWORD wrap, signed and positive-only bounds, six child aliases, inactive/empty records, holes and odd loaded flags. Mixed Paint/Line children and reversed child/Face order fix physical traversal order. They also cover first-root/no-file behavior, source/history preservation, cancellation, pre-owning record/reference/wire rejection, bounded expansion, protected output failures and equivalent-file rejection. Expected files are literals, not output from the exporter or renderer.

```sh
cmake --build build/macos-arm64 --target paintman_eps_export_contracts paintman_eps_export_cli_contracts paintman_process -j 8
ctest --test-dir build/macos-arm64 -R '^paintman_eps_export(_cli)?_contracts$' --output-on-failure
```

On 2026-10-24, the named macOS arm64 targets built and both focused suites passed: core 855 checks (0.20s), actual production CLI 1,356 checks (5.30s), total 5.51s. Independent code/static-contract reviews closed the wire-initial-value limit and consumed-endpoint findings with allocation sentinels and full byte oracles retained. Local links in this contract, its Chinese mirror and the affected file-workflow pair resolved successfully. No original-runtime, UI, Windows, pen, mouse-control, PostScript-interpreter or device validation was performed.
