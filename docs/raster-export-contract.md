# Raster export document preparation

## Interface and ownership

```cpp
DocumentData prepare_raster_export(const DocumentData& source,
    const RasterExportOptions& options = {}, std::stop_token stop = {});
```

The function builds an independent, 32-bit export document from the source's saved owner stack. It consumes the source synchronously and returns complete artwork suitable for canonical CEL/DGA saving. The caller serializes source access. Source payloads, physical backing, selection, derived caches and history remain unchanged; the returned document has fresh raster owners and no retained original-file snapshot or preview.

The headless consumer is:

```sh
paintman_process input.cel prepared.cel raster-export
paintman_process input.cel prepared.dga raster-export --export-whole 1
paintman_process input.cel text.cel raster-export --text-font-backend qt
paintman_process prepared.cel output.png render
```

`raster-export` accepts CEL/DGA output and requires a distinct output file. It prepares and encodes the complete candidate before atomic replacement. A failed preparation or encoding preserves the existing output. The separate `render` operation consumes the saved candidate using the [native image output contract](native-image-output-contract.md). The export preparation API corresponds to `FILE_EXPORT_RASTER`'s document-building phase; image codecs, frame rasterization for other formats, export dialogs and batch path naming have their own consumers.

## Options and page geometry

`RasterExportOptions` contains a size mode, pixel width/height, DPI, `whole`, sixteen category switches, integer `trace_type`/`trace_value`, optional main-line recoloring, and `text_fonts` (`RasterExportTextFonts::None` or `Qt`). Text fonts default to `None`; `--text-font-backend qt` explicitly selects the Qt implementation. Category defaults match native profile0. Width/height/DPI zero select their source-document initial values; other supplied values must produce valid geometry. `whole` defaults to false. Trace defaults are type1 and value100; recoloring defaults to disabled, with opaque black as its stored color.

Let `px(L,D)` be native Length conversion, including `legacy_rt_double_to_int` rounding. BaseInfo is copied before changing the fields below. Dialog DPI, frame mode, scale, flags and unrelated Lengths retain their source values.

For a cropped export, integer margins are removed at the old document DPI:

```text
L0 = Length(px(L0)-px(L6)-px(L8), 0, oldDPI)
L1 = Length(px(L1)-px(L7)-px(L9), 0, oldDPI)
L2 = Length(px(L2)-px(L6),        0, oldDPI)
L3 = Length(px(L3)-px(L7),        0, oldDPI)
L6..L9 = Length(0,0,oldDPI)
```

Raster/vector source owners are temporarily translated by minus the old-DPI left/top margin. Their source objects remain untouched. Frame clones retain their stored position and payload; their frame geometry reads the output BaseInfo.

| Size mode | Output rule |
| --- | --- |
| Original | Keep old DPI and resulting Lengths |
| Resolution | Replace actual DPI, retaining Lengths |
| Pixels, whole | `newDPI = oldDPI * (width / px(source.L4,oldDPI))`; retain Lengths; height is unused |
| Pixels, cropped | Use the same new DPI; replace L1 with `Length(px(cropped.L1,oldDPI) * (height / px(source.L5,oldDPI)),0,newDPI)` |

The requested width is relative to the source frame width, rather than a direct replacement of page L0. The cropped vertical ratio is independent. These operations retain binary64 spill order. Materializer windows instead use checked truncation toward zero for their projected coordinates and dimensions.

CLI options are `--export-size original|pixels|resolution`, `--export-width`, `--export-height`, `--export-dpi` and `--export-whole 0|1`. The trace fields use `--export-trace-type` and `--export-trace-value`; both retain signed32 values. `--export-change-main-line-color 0|1` enables the stored `--export-main-line-color64` value.

## Categories, traversal and output owners

`--export-include category 0|1` changes a category. Repeated flags apply in order. The API uses `RasterExportCategory` to index `options.include`.

| CLI category | Source owner families | Default |
| --- | --- | --- |
| draw | `12000200`, `22100000` | on |
| paint | `11000800`, `11001000`, `21200000` | on |
| raster | `10000100` | on |
| draft | `10000400` | off |
| modify | `14002000`, `24400000` | off |
| indicate | `18004000` | on |
| shadow | `10010000`, `10040000` | on |
| select | `10008000` | off |
| mask | `20000100` | on |
| text | `40000800` | on |
| frame | `40001000` | on |
| shape | `40002000` | on |
| ruler | `40004000` | off |
| grid | `40008000` | off |
| guide | `40010000` | off |
| vanishing | `40020000` | off |

`48040800` requires both text and indicate; Adjust `40000200` always passes the category test. Other families are excluded. An invisible owner is excluded unless `family & 03000000` is nonzero. Invisible children are excluded except `11110002`, `11110001` and `12100001`. Selection, locks and runtime operability add no export gates. Owners and children execute in forward saved order.

Output `11001000` retains its primary/color pair; `10040000` retains its shadow primary/color pair. Source `11000800/12000200/21200000/22100000` produces a `11000800` pair. Other admitted owners produce a General `10000100` sink, while `40001000` is cloned. A child with bit `10000` enters the primary sink when that sink exists; other children enter the ordinary/color sink. Adjust children perform no pixel operation, leaving an empty General shell after their tables have been baked into other owners.

Fresh raster owners use output page dimensions/DPI, depth32, zero origin, opacity100, normal mode, no fixed color, empty owner name and default position Lengths `{0,-1,0}`. Plane labels use the existing factory's localized labels. Optional main-line recoloring affects only the last created primary sink: it materializes its logical blocks, changes RGB where alpha is nonzero and preserves alpha. Finally, the first production owner (`family & 01000000`) becomes current; otherwise the last owner becomes current. Empty output is a supported modern result with current index−1.

## Materialization and Adjust

The function prepares immutable [Adjust owner tables](adjust-render-contract.md) from the complete saved source stack before filtering categories or changing positions. Hidden and excluded owners therefore still consume a pending one-owner scope. Only BYTE tables produced by the active Adjust binders are present on this public path.

Ordinary raster children use `5EC960`'s policy. Equal owner DPI, absent tables, no fixed color and opacity100 permit direct copying at the owner offset. Otherwise, ChangeResolution2 first creates a destination-sized, depth32 temporary. Its source window uses `sourceOwnerDPI / targetOwnerDPI`; projected dimensions and target origin are truncated before subtracting source origin. Child DPI does not replace that ratio. The existing [resolution raster contract](resolution-raster-contract.md) defines the native sampling shortcuts and typed getters.

Postprocessing runs in this order:

1. A fixed plane RGB is mapped through the tables, or each sampled RGB is mapped through them.
2. Owner opacity below100 multiplies alpha with integer division by100.
3. CommonCopy3 blends the temporary into the sink; source mode5 tests mapped exact white.

RGB postprocessing skips alpha0 and preserves alpha. Fixed color does not replace coverage. The public caller passes AlphaCopy=false, including for source mode4. The native display terminal's high-byte lookup and white-key ordering are separate from this staged export policy.

Vector, Ruler and Shape children render a destination-sized temporary using the existing certified affine materializers. TraceType0 uses weighted 4× resolve; any nonzero type uses modal 4× resolve. Resolve precedes RGB lookup. A vector/Ruler/Shape owner below100 opacity collects its children into separate primary/color aggregates, then scales each aggregate's alpha and blends it into the final sink. Raster children in such an owner retain both their own raster density pass and the aggregate density pass, as in the native call chain.

Special bitmap line children use the original one-bit backing and an integer child/owner DPI multiplier. Differing owner DPI first creates a one-bit ChangeResolution2 temporary. Each physical source span is scanned as complete groups of eight columns and eight rows; residual samples do not add a partial group. The 64-sample sum gives coverage `floor(255*setBits/64)`, including127 for32 set bits and131 for33. Writers may touch owned temporary padding; final blending remains restricted to logical output samples and never copies a complete temporary block into output padding.

For nonzero trace type, the temporary uses black coverage; alpha at least `uint8_t(255-uint8_t(trace_value))` becomes the plane's fixed color, or opaque black. Other samples become transparent white. Type0 uses the fixed color during coverage accumulation, then converts complement RGB with `trunc(255 - ((255-channel)*255)*(1/alpha))` for alpha1..254, retaining explicit binary64 reciprocal, multiplication and subtraction. It leaves alpha unchanged. Both paths apply optional owner density afterward and ignore Adjust RGB tables. At alpha127, cached RGB `(137,145,154)` becomes `(18,34,52)`, distinguishing the final truncation order.

## Text mask materialization

With `text_fonts=Qt`, ordinary Text `40000800` and Indication `48040800` owners consume exact `40000004` children through native `642010`. Category and visibility gates run before parsing Text or constructing the optional font runtime. Excluded malformed Text therefore does not require fonts. An admitted request follows the [font backend's main-thread and application lifetime rules](text-font-backend-contract.md#runtime-and-resource-ownership); a QCore-only host rejects. Display caches are neither required nor consumed, and no cache pointer is published to the source.

Each child builds independent binary glyph and optional leader masks at the **source document DPI**. The shared bounded font adapter retains native ReadString mutation, point-size conversion and line layout. Measured zero width/height become one before layout. Unlike ordinary display, this terminal does not suppress an empty Text's enabled leader. Owner width/height and DPI do not define Text geometry. Child DPI must be finite and positive; document/font limits remain those of the font backend. For each anchor component, it first adds the local anchor to the crop-shifted owner origin with a signed32 check, then multiplies the whole sum by `sourceDocumentDPI / childDPI` and truncates. This order matters for mixed DPI and cropped pages.

A fresh 32-bit temporary uses the old cropped page dimensions captured before the output size/DPI switch. Glyph coverage executes first, then leader coverage on the same complement-on-white backing. Only owner density contributes alpha: `legacy_rt_mul_div(255,density,100)`, giving 3 at 1% and 127 at 50%. Child density, mode and fixed color, owner mode, Adjust RGB tables and Trace settings do not modify this Text terminal. COLORREF uses its low R/G/B bytes; its high byte supplies no alpha.

For ink with source alpha `sa` and destination alpha `da`, partial coverage uses two distinct truncated divisions:

```text
weight = sa * (255-da) / 255
newAlpha = 255 - (255-sa) * (255-da) / 255
newChannel = max(0, oldChannel - (255-sourceChannel) * weight / 255)
```

Zero coverage or alpha leaves pixels unchanged; opaque destination pixels remain unchanged. An opaque source over alpha0 directly copies RGB and alpha255, replacing latent RGB. Thus red50 followed by blue50 on transparent white produces RGBA `(192,65,128,191)`. Merging glyph and leader into one opaque display cache would lose this overlap arithmetic. The temporary allocates block `(0,0)` unconditionally and all blocks visited by the clipped mask rectangle, even for white masks or density0; preparation preserves these physical white blocks. Canonical saving can subsequently optimize them.

The caller then applies ChangeResolution2/Copy1 to the old cropped width/height, clipped independently against the output page. Native approximate 4×/2× shortcuts precede the identity check, including tiny equal-sized pages. The ordinary identity route preserves complete sparse blocks and physical padding. Copy overwrites transparent samples as well as ink: a later Text child can erase an earlier child's pixels, while an enlarged output retains existing pixels outside the old-page prefix. This is an overwrite operation rather than an alpha blend.

## Errors, limits and evidence

The source must have bounded, restored content. Consumed opaque owners/children, malformed physical blocks, invalid numeric geometry and unsupported vector consumers reject. Admitted Text rejects by default; explicit Qt selection enables the ordinary Text/Indication terminal above. Text under other owner families remains unsupported. A disabled/unavailable backend rejects only when an admitted Text requires it. Grid/Guide/Vanishing and other child kinds without a native materializer leave their admitted sink empty. These rules preserve existing renderer boundaries rather than silently emitting missing Text pixels.

Source metadata and map nodes are admitted before copying. Page metadata, Adjust tables, source validation, sampling temporaries, vector preparations, COW blocks and merges share cumulative byte and work counters. Dimensions and pixel counts must fit the renderer and its backing type. Physical line writes outside owned temporary backing reject. Cancellation and all exceptions discard the whole candidate; no live source, history or existing CLI output is partially published.

Text authority is `681A30 → 642010` at PaintMan ASM1064321–1064370, with old-page capture at1063717–1063737, crop-shifted owner writes at1064124–1064156 and glyph/leader mask production at `6418F0/641A90`. `640770` defines the raw 32-bit terminal; rcwCmn ChangeResolution2 and Copy1 define sampling and overwrite.

The static targets are PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan connects public40261 through `46E780`, `682CC0`, `681A30` and `680B10` at12458–12469,179939–179958,1065563–1065705 and1062040–1062093. `67D350` and `67CB20` define category gates/defaults; `67D580` and `681A30` define geometry, output lists and density groups. `5EC960/5EC4A0/5EBFA0/5EC6A0` define raster staging; `5ECD60/64BBA0/650B10` define bitmap rendering; `5ED450/5DD2D0/648FD0/64A620` define vector sampling and post-resolve mapping. `680B80/680E10` define last-primary recoloring and current-owner selection. Frame derivation follows `6366A0/6354D0` with the output BaseInfo.

`raster_export_contracts.cpp` covers independent mapped pixels, category/visibility rules, scope, sinks, page geometry, threshold ties, complement arithmetic, sampling modes, padding, source identity, allocation refusal and cancellation. `raster_export_cli_contracts.cpp` executes the real CLI, saves/reopens CEL/DGA, compares complete PNG output from the saved candidate and checks output preservation. `text_raster_export_contracts.cpp` adds 67 checks for literal mask arithmetic, physical white blocks, mixed-DPI/crop order, empty Text and blank lines, ignored modifiers, lazy admission, overlapping children, tiny-page sampling shortcuts, enlarged/shrunken pages, cancellation and actual CEL/DGA CLI failure preservation. On macOS arm64, seven focused suites pass: Text Raster Export67, Text font22142, unavailable2, Raster Export80, Raster Export CLI39, Resolution Raster182 and Document History6018.

```sh
cmake --build build/macos-arm64 --target paintman_text_raster_export_contracts paintman_text_font_backend_contracts paintman_text_font_unavailable_contracts paintman_process paintman_raster_export_contracts paintman_raster_export_cli_contracts paintman_resolution_raster_contracts paintman_document_history_contracts -j8
ctest --test-dir build/macos-arm64 -R '^paintman_(text_raster_export|text_font_(backend|unavailable)|raster_export(_cli)?|resolution_raster|document_history)_contracts$' --output-on-failure -j2
```

The public C++ options layout changed; consumers must rebuild. CEL/DGA schema is unchanged. Static evidence and rebuilt tests do not establish original runtime pixel goldens, arbitrary floating-control states, other versions, UI/UX, Windows or physical input behavior.

## GUI preference route

`FILE_EXPORT_RASTER` now calls this preparation API with row0 of `Data/ExportRasterFileDlg`, then passes the prepared document to the selected image codec. Settings and destination must both be accepted before the148-field profile is saved. Other channel rows and inactive fields retain their values; WhiteBack in this owner is not a pixel-background switch. The separate image-file-dialog policy owns white output. See the [application preferences](application-preferences-contract.md#connected-owners-and-interaction).
