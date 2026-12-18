# Score timeline SWF export contract

`export_score_swf` exports every column in the accepted Score banks through the associated CutFolder. It uses the vector geometry and material serializer described in the [single-document SWF contract](swf-export-contract.md). This contract defines the independent Score route recovered from PaintMan 6.6.0.0 x86 static assembly. The [Chinese mirror](zh/score-swf-export-contract.zh.md) follows this English contract.

## API and ownership

```cpp
std::vector<ScoreSwfColumnResult> export_score_swf(
    const ScoreDocument&, const CutFolderRoot&,
    const std::filesystem::path& output_root, ScoreSwfOptions,
    BatchImageCodecs = default_batch_image_codecs(), std::stop_token = {});
```

The caller supplies an already expanded CutFolder and keeps both owners stable until return. The exporter snapshots column markers/labels, group indexes and source paths before invoking a decoder. It reads source files and publishes output files, preserving Score/history and the existing in-memory root/CF06 indexes. It neither expands nor closes the supplied root. Codec adapters decode admitted memory and enforce their own allocation limits. A decoder exception propagates.

`ScoreSwfOptions` contains the accepted `key` and `inbetween` switches. Kind1 processes enabled Primary columns first, then enabled Derived columns, in stored order. Kind2 forces Derived only. Each considered column returns its bank, zero-based index, path, byte count and `generated` flag. A disabled column (`field == 0`) or unmatched group has an empty path and produces no file.

## Sources and output names

For kind1, group search visits BG/common before the selected Key or Inbetween set; Layout is excluded. Kind2 searches its Inbetween set once, including children named `-BG` or `-LO`. Group basename comparison is ASCII case-insensitive and the first matching group wins. Extra name flags do not change a group's set.

The group's `flags & 8` selects numeric matching; other groups compare the complete first-NUL label and stored CF06 `number`, case-sensitively. Numeric matching parses the rightmost decimal run, clamps positive values to6000 and retains up to two following suffix slots (`A..Z`, `0..9`, `+`, `-`) after ASCII uppercasing. An invalid suffix slot terminates the suffix; no number or zero has no match. Dots in a label are not stripped as extensions: `1.2` matches2. Entries remain in index order; the first matching stored number supplies its stored filename. `position` and filename-derived numbers do not participate.

```text
Primary: OUT/<Cut basename>/-Key/<Group basename>/<Group basename>.swf
Derived: OUT/<Cut basename>/<Group basename>/<Group basename>.swf
```

Two columns mapped to the same group publish the same path in column order, matching the native traversal. A column with no initialized movie leaves any prior file untouched.

## Frame state and geometry

Only exact marker1 selects a cel and exact marker8 clears placements. All other markers, including9, hold the current placements. Every row emits one ShowFrame, including missing and cleared rows. Marker1 caching uses the raw first-NUL eight-byte label, case-sensitively, so `1a`, `1A` and `0001` can define separate shapes even when numeric lookup resolves the same source.

A fresh missing entry/file or a loaded document without an eligible vector root clears old placements and caches `{first ID=0, depth count=0}`. A valid root with no emitting geometry initializes a blank movie and caches `{0,1}`. Cache reuse first clears old placements, restores the cached depth count, then places `first ID + depth - 1` for depths1..<count. Consequently a reused missing cache leaves live depth0 until the next clear. The exporter preserves the native continuous-ID replay behavior: an ID consumed by a positive-bounds child with no edges can lie between emitted shapes, and replay can reference that undefined ID. This is raw serializer parity, without a player rendering guarantee.

The first eligible root fixes the stage from its document Frame rectangle. With native Length conversion at BaseInfo DPI, `W=px(4)`, `H=px(5)`, `L=px(2)-trunc(W/2)`, `T=px(3)-trunc(H/2)`. Stage and points then use the single-document transform formula with these L/T/W/H values. Each newly loaded valid cel supplies its own origin and owner DPI/scale; later Frame dimensions do not replace or revalidate the stage. All eligible children use the shared serializer. FPS comes from Score and the header frame count includes all rows. If no root initialized the movie, no file is generated.

## Publication and modern safety profile

The exporter generates a complete column before creating its directories and atomically replacing its file. It retains existing directories and unrelated content. This intentionally replaces the native directory reset and direct truncating writes. A failure preserves that column's prior output; earlier completed files remain. There is no directory-wide transaction or rollback.

Paths use the bounded native ASCII profile, direct components, and ancestor symlink rejection, allowing only the existing macOS system aliases `/tmp` and `/var`. Before publishing any column, source identities include the SXF binding, root metadata/management, model bindings, every expanded child's CF06 and every indexed source path. Output aliases, including hardlinks to later sources, reject before the first publication. The exporter rechecks output ancestors, type, source equivalence and cancellation before atomic replacement. Concurrent filesystem mutation is outside the ownership guarantee.

Score dimensions retain their existing codec limits. Modern admission requires FPS1..255, an initial positive fixed16 stage, bounded numeric conversion and ASCII numbers instead of native unchecked truncation/overflow. The exporter accumulates source metadata, reads, decoded document storage, traversal, serialization and output across all columns. Each SWF length must fit its 32-bit field. The single-document wire/record/reference/bit-width limits still apply to every loaded cel. Ordinary image decoding can produce no matching vector root; the route does not render raster content into SWF.

## CLI and evidence boundary

```sh
build/macos-arm64/paintman_process CUT/CUT.sxf OUT score-export-swf \
  --swf-key 1 --swf-inbetween 1
```

Both bank switches are required as0/1 because original dialog defaults are not established. Output is a directory; `-` and unrelated operation flags reject. The existing Score workflow association options remain available. JSON returns `operation` and a `columns` array with `bank` (1/2), `column`, `path`, `generated` and `bytes`. Opening/closing that workflow can create missing CF06, publish pending index changes or generate model thumbnails, as defined in the [Score workflow contract](score-workflow-contract.md). Those association writes are separate from the const export API.

Static anchors in PaintMan Win32: independent dispatch `524B50` case0x12; outer `689C70`1076298–1076526; column `689370`1075343–1076087; clear `6870B0`1071958–1072024; RemoveObject2 serializer1340136–1340193; Frame `4FCCD0`411799–411904; group `4F76A0`402024–402223; entry `4F78A0`402231–402413; label parser `4C5910`320237–320547. The serializer backend's abbreviated pseudocode is subordinate to these instructions, including the initialized-root gate and raw cache keys.

Focused validation compares complete independently composed timeline bytes, native ID-hole reuse, exact markers, first-stage/later transforms, missing/blank movies, CF06 matching, kind2, source preservation, symlink/hardlink rejection, cancellation, partial failure and the actual CLI. Only reconstructed macOS CPU core/CLI tests run. Original execution, SWF player comparison, UI/UX, Windows, pen, mouse control and devices are outside validation. The [CutFolder direct-channel exporter](cut-folder-swf-export-contract.md) provides the separate no-cache CF06 route. The fresh direct-SWF package supplies output metadata/model-binding cloning, raw SXF copies and associated CoreRETASScore sidecars. The package also supplies optional Score row/cel white lists. Ordinary raster ScoreImage uses the separate [page export API and CLI](score-page-export-contract.md); QAction/dialog integration remains outside these headless routes.
