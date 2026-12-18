# Single-document SWF export contract

`can_export_swf` / `encode_swf` in `include/retas/swf_export.hpp` and the production `swf-export` CLI implement the complete non-UI single-document route of GAP-F03/N18. The native basis is PaintMan 6.6.0.0 x86 static assembly: serializer backend and vector material backend. The Chinese mirror is [单文档 SWF 导出合同](zh/swf-export-contract.zh.md).

## Selection and stage

The first visible exact Line root `0x22100000` or Paint root `0x21200000` wins, in stored order. Temp, Vert-Line, Select, Shape and raster roots do not match. An eligible root with no exported shapes still produces a white one-frame movie; it does not fall through to a later root. No eligible root returns empty bytes. Current selection, marks, busy, opacity and current layer/plane do not choose content.

The stage uses the document's paper dimensions minus its four blank margins, through native `RCLength::GetAsPixel` at BaseInfo DPI. It does not use the EPS bounds union or the camera frame. Let `px(i)` convert `base.lengths[i]` at `base.dpi`:

```text
L = px(6); T = px(7); R = px(0) - px(8); B = px(1) - px(9)
S = 1440 / (owner DPI * 16)
origin16 = ((owner.x - L) << 4, (owner.y - T) << 4)
stage = trunc(((R - L) << 4) * S), trunc(((B - T) << 4) * S)
point = trunc(wrap_i32(raw point + origin16) * S)
```

All DWORD additions, subtractions and shifts wrap explicitly. Coordinate conversion truncates toward zero; Length conversion has its separate native rounding rule. The stage header has a **fixed 16-bit RECT**, not a minimal-width RECT. Modern admission requires both stage dimensions in `1..32767` twips, avoiding native unchecked truncation into negative signed coordinates. Shape bounds use the positive saved LC/Face outer boxes, transformed independently; they need not fit the stage.

## Movie and geometry

The file has a fixed 21-byte `FWS` version-4 header, little-endian file size, fixed stage RECT, fractional FPS byte zero, FPS byte 12 and frame count one. Tags preserve stored child order: white SetBackgroundColor (9), each nonempty DefineShape3 (32) followed by PlaceObject2 (26), ShowFrame (1), End (0). PlaceObject2 contains `02`, depth and character ID, with no MATRIX. Coordinates have already been transformed. Depth starts at one and advances only for a published shape. A positive raw bounds box consumes a character ID even when every edge disappears; an empty raw bounds box does not. Each encode owns its counter, reproducing normal completed-export numbering without the native failed-export global residue.

Visible Pure/Vert Line aliases `0x21110001`, `0x21120001`, `0x21210001`, `0x21220001`, and Paint aliases `0x22100001`, `0x22100002` emit. Other child families are ignored. Nonempty LCs produce a Move and a line style; the first Model's fixed-width bit or the ordered raw Scale average sets the saved half-width, then width is doubled, scaled and truncated. The complete u32 width and complete packed Color32 form the style key. Serialized width retains its low 16 bits. Color32 takes each WORD's high byte; source alpha participates in the key, but output stroke alpha is 255.

SC coordinates and quadratic controls are quantized before edge classification. `Model.flags & 1` chooses straight edges; otherwise Q equal to either quantized endpoint becomes straight. Identical straight endpoints emit no edge. Quadratic records contain `Q - prior` and `end - Q`; this route does not convert to cubic. Nonzero selectors, including negative values, walk forward; zero walks backward. Each LC moves once. Each subsequent Model calculates its own direction start for relative deltas without adding another Move, preserving the original disconnected-member behavior.

A Paint shape first builds styles in its Face-list order, then traverses `Border.models` in stored order. `flags & 1` (solid) has priority over `flags & 2` (gradient). Solids deduplicate by complete Color32, retaining alpha; gradients deduplicate by descriptor identity. Each Model side resolves its Loop, parent Region and the first Face belonging to this child. Side 0 sets FillStyle0, side 1 sets FillStyle1. Equal styles skip the Model; different styles produce a Move and forward edges. `flags & 4` (texture) resolves to style zero: the native direct exporter does not emit a bitmap texture. This can leave a character-ID hole without a shape. Unknown loaded even flags whose gradient bit is set have no stored material pointer unless the exact low nibble is two; they reject instead of treating the codec's zero scalar as pool ID zero. Unknown loaded odd Face flags enter the solid branch with the codec's zero-initialized color unless their exact low nibble is one.

Gradients retain descriptor stop order. `flags & 1` alone selects linear type `0x10` or radial type `0x12`, including unknown low-nibble values. Stops use WORD `/257`, distinct from solid/stroke high-byte conversion; ratio is `trunc(Float32 position * 255)` with low-byte output and no clamp. The writer retains up to 255 stop records, matching the recovered byte field; more than eight stops, out-of-range ratios and unusual material flags are raw native serialization behavior, without a claim of standard SWF4 player acceptance.

Linear scale is axis length times S / 32768 on both axes, centered at the wrapped signed arithmetic-shift midpoint. Radial scale is axis length times S / 16384 on X and that value times the saved minor ratio on Y, translated to the saved start. Axis length uses wrapped i32 deltas; angle uses separately converted endpoint doubles and a Float32 degree result. Scale, Rotate and Transfer yield MATRIX fields in native order: m11, m22, m21, m12, Tx, Ty. The first four become fixed16.16 integers. HasScale and HasRotate remain set even for zero coefficients.

Shape RECT, Move and MATRIX widths use one sign bit plus the magnitude bit width, including the extra bit for negative powers of two. Straight and quadratic edges use the same rule with a minimum two-bit domain. Style arrays use the extended `FF + UI16` count at 255 and preserve first-created order.

## API, publication and safety

```cpp
bool can_export_swf(const DocumentData&) noexcept;
Bytes encode_swf(const DocumentData&, std::stop_token = {});
```

```sh
build/macos-arm64/paintman_process input.cel output.swf swf-export
build/macos-arm64/paintman_process input.dga output.SWF swf-export
```

The CLI accepts no options, requires `.swf` case-insensitively, rejects an equivalent input/output including hardlinks, and reports `operation`, `generated`, `bytes` in JSON. A missing root leaves an existing output untouched and does not create an absent one. A valid root with empty geometry atomically replaces the output with the complete blank movie. Full generation precedes atomic publication; malformed input, cancellation or filesystem failure preserves prior output. Native direct `wb` truncation and partial-tag failure residue are deliberately replaced by local RAII ownership and atomic publication.

The encoder never changes source content, preview, caches, sparse H, dirty state, selection or Undo/Redo. Concurrent mutation of the supplied document is outside its ownership contract. No raster or texture image is decompressed.

Before decoding, the loader checks owner and child section lengths, child and pool counts, and each occurrence of geometry, Border, child and Gradient references. All Gradation stop references, including unexported descriptors, must exist and have globally exclusive ownership: native loading relinks the node bodies themselves, so a duplicate can cycle and an unused descriptor can rewrite an exported chain. This is a modern safety admission rule, not a native explicit rejection gate. Sparse H never allocates holes. The writer checks the output length as a 32-bit field and counts cumulative work. Style indices use up to 15 bits, edge deltas up to 17 and RECT, Move and MATRIX values up to 31. Actual consumed malformed references, nonfinite values, invalid DPI, variable widths without nodes, unsafe NULL Paint side chains or scanned NULL Faces, and exhausted budgets reject. Unscanned Face-list tails remain unconsumed. Raw gradient descriptors and nodes are read without copying their unused suffixes per occurrence.

The reconstruction uses explicit binary64 operation boundaries and platform libm. Native x87 and transcendental rounding equivalence at quantization boundaries has not been established. This contract does not claim an original-runtime golden or SWF player rendering comparison. The independent Score all-column timeline route and raw-label cel reuse are defined by the [Score SWF contract](score-swf-export-contract.md). The [CutFolder direct-channel contract](cut-folder-swf-export-contract.md) defines the no-cache CF06 sequence route. The fresh direct-SWF package supplies metadata/model-binding cloning, raw SXF copies and associated TSF sidecars. The package also supplies optional Score row/cel white lists. ScoreImage and QAction/dialog remain separate work.

## Static anchors and validation

In PaintMan Win32: post-preflight single route1075024–1075076; stage1072207–1072371; BaseInfo blank rectangle93960–94061 and838959–838977; owner origin95120–95142; point/bounds1071701–1071805; Line1073286–1073888; Paint1073896–1074631; quadratic path1072379–1072653; gradient1072660–1073101; fixed header1353921–1354102; Shape3 constructor1348549–1348690; tag framing1356770–1356840; record serializers1346124–1346277 and1347158–1347265; magnitude width1355810–1355910. The normal caller's background seed is `0xFFFFFF`; the older serializer document's `0xFFFF` example is not this caller's argument. Intrusive stop loading is671214–671216 and673044–673071; the SWF next walk is1072811–1072814.

Focused suites compare complete independently authored bytes for straight/reversed/quadratic paths, raw widths, six aliases, solid/linear/radial materials, unknown flags, child order, style deduplication and ID holes. They exercise paper margins, mixed document/owner DPI, signed origins, DWORD wrapping, no-root versus blank output, source/history preservation, consumed malformed references, resource limits and actual production CEL/DGA CLI publication failures.

```sh
cmake --build build/macos-arm64 --target paintman_swf_export_contracts paintman_swf_export_cli_contracts paintman_process -j 8
ctest --test-dir build/macos-arm64 -R '^paintman_swf_export(_cli)?_contracts$' --output-on-failure
```

Only reconstructed macOS CPU core/CLI checks are used. No original executable, Windows, real pen, mouse control, UI automation or device verification is performed.

On 2026-10-24 the named macOS arm64 targets built. The final SWF core suite passed837 checks (0.09s), and the actual production CLI passed1,257 checks (5.28s), total5.38s. Related EPS suites passed855 core checks (0.16s) and1,356 actual CLI checks (6.13s). Independent code and static-contract reviews closed the suffix-copy, intrusive-stop, loaded-Face and ledger findings. Two7-MiB padded-material allocation sentinels prove no per-use suffix copies; repeated/unused shared stops reject before owning decode. Wire, long-tag/style-count and stop-count boundaries, bounded expansion, protected publication and existing Redo remain covered. Local links in this contract, its mirror and the affected file-workflow pair resolve.
