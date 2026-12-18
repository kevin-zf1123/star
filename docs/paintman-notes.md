# PaintMan implementation notes

These notes collect feature descriptions from different stages of the rebuild. For supported routes use the [contract index](README.md), [workspace contract](workspace-ui-contract.md) and [resource accounting rules](resource-accounting-contract.md). The [CLI examples](command-line.md) use repository-relative paths.

## Selection, drawing and vector operations

Vector coordinate routes use caller-specific document/owner/mask DPI, native fresh Temp carriers, optional source-copy matrices and separate cache/display versus direct-image terminals. See the [coordinate and topology contract](vector-coordinate-topology-contract.md). C++ Eraser packet layouts include actual mask DPI; CEL/PFF layouts are unchanged.

GAP-T05 development is closed for the bounded fill/vector/low-depth workers,
mixed-DPI raster filters and line correction, raw vector Spuit, cached and
attached layer movement, and quantized Zoom/Hand paths. Original Windows mouse
viewport observations are paired with regression tests. Hardware tablet acceptance requires a separate driver and input check. Public C++
consumers must rebuild; CEL/DGA/PFF formats are unchanged. See the
[GAP-T05 contract](gap-t05-tool-contract.md) and its
[Chinese translation](zh/gap-t05-tool-contract.zh.md).

Native C++23 / Qt 6 reconstruction of the documented PaintMan 6.6.0 behavior,
targeting macOS arm64 and Windows x64. Development primarily runs on macOS,
with native Windows core and CLI validation for the documented workflows. Generated command, tool and format registries
identify target scope; their entry counts are not implemented-feature counts.

Current gaps are tracked in the [gap ledger](paintman-gap-audit.md#当前整体审计), with priorities, status, source anchors and acceptance conditions. Windows BatchSet provides directory snapshots, file identity checks and staged publication with rollback; Score Sound supports cross-folder owned copies, replacement and identity-checked deletion. The `EDIT_JOINTLINE` menu publishes legal storage-only Paint Region results with converter-damage history; `CEL_PREVIEW` has no player. See the [BatchSet contract](batch-set-contract.md) and [Score Sound contract](score-sound-contract.md).

The 13 raster FILTER kinds consume the current rectangle or mask during preview, direct execution and repeat on same-DPI 32/64-bit targets. Convolution and Unsharp keep full source neighborhoods, AutoContrast uses the full source histogram, and Dust filters components before choosing neighboring colors. See the [Filter Selection Contract](filter-selection-contract.md).

The selection and resident clipboard workflow includes production COPY/CUT, local and foreign Paste, ConvertPaste, selection-layer combination and typed indication history. It preserves original source identities, independent payload backing and atomic grouped Undo/Redo. See the [workflow contract](selection-clipboard-workflow-contract.md) and its [Chinese translation](zh/selection-clipboard-workflow-contract.zh.md). The W03/V02 implementation is closed with 32 focused CTest targets passing on macOS arm64 and both production targets building. Original-runtime and platform/device acceptance remain separate.

Selection inversion is available through `Document::invert_region_selection`, including physical-mask ownership, translated carrier coordinates and grouped floating-content history. See the [Selection Invert Contract](selection-invert-contract.md) and its [Chinese translation](zh/selection-invert-contract.zh.md).

Selection history retains the live carrier DPI for equal dimensions and restores saved DPI when rebuilding a carrier. Empty selection replay keeps the live carrier; vector caches and application preferences follow independent ownership. See the [Selection Carrier Contract](selection-carrier-contract.md) and its [Chinese translation](zh/selection-carrier-contract.zh.md).

Standalone selection Expand/Shrink is available through `Document::morph_region_selection`, with explicit pixel radii, carrier-DPI metric conversion, native work bounds and physical cursor allocation. See the [Selection Morphology Contract](selection-morphology-contract.md) and its [Chinese translation](zh/selection-morphology-contract.zh.md).

`PasteSelection::Content` creates a selection from the prepared floating helper, retains visited empty mask blocks, and groups prior floating settlement with paste history. Empty content records selection history without creating a new floater. See the [Paste Content Selection Contract](paste-content-selection-contract.md) and its [Chinese translation](zh/paste-content-selection-contract.zh.md).

`Document::select_raster_color` implements the raster Color, NotColor, ColorAdd and ColorSpace commands with depth-specific equality, missing-block rules and native YIQ thresholds. It scans settled artwork and publishes selection history atomically. See the [Raster Color Selection Contract](raster-color-selection-contract.md) and its [Chinese translation](zh/raster-color-selection-contract.zh.md).

`Document::select_vector_color_bitmap` generates current-plane Line/Vert-Line/Face bitmap selections from exact object colors or raw material ColorSpace predicates. It retains per-object clipping, page scratch and independent carrier dimensions. Primitive-mark selection and indication replay have a separate contract. See the [Vector Color Bitmap Selection Contract](vector-color-bitmap-selection-contract.md) and its [Chinese translation](zh/vector-color-bitmap-selection-contract.zh.md).

`prepare_vector_color_primitive_selection` prepares direct LC/Face color marks, exact Replace/Add selection state and global indication summaries without rendering geometry. Admitted zero-hit scans also activate the global state. Publication and command history remain the caller's responsibility. See the [Vector Color Primitive Selection Contract](vector-color-primitive-selection-contract.md) and its [Chinese translation](zh/vector-color-primitive-selection-contract.zh.md).

`Document::clear_vector_indications` and `refresh_vector_indications` expose the global indication workers with an independent `Doc+284` state, owner/member gates, actual bitmap DPI and topology-owner DPI. The explicit workers publish marks atomically without adding history. Standalone selection commands, unpaired selection Undo/Redo and floating offset replay also refresh marks from current preferences while preserving ordinary artwork dirty state. Tool floating capture consumes live marks before one remainder refresh, publishing even an empty capture with selection-only history. Command capture, native resident clipboard settlement and typed content replay follow the [workflow contract](selection-clipboard-workflow-contract.md). See the [Vector Indication Contract](vector-indication-contract.md) and its [Chinese translation](zh/vector-indication-contract.zh.md).

The `INVERT` menu uses the actual selection mask on same-DPI decoded 32/64-bit rasters, preserving holes, outer corners and alpha. Empty masks retain the clean state and Redo; selections with different document, layer or raster DPI are rejected. See the [INVERT selection contract](paintman-gap-audit.md#invert-选区合同).

The Canvas raster stroke tools Pencil (`PNCL`), Brush (`BRSH`), Airbrush (`ABRS`) and Eraser (`ERAS`) paint decoded raster planes at every canonical depth (1, 2, 8, 16, 24, 32 and 64 bits) through one captured session per target. All four tools follow per-view Ruler, Guide and Grid constraints, AlphaOnly and white-key planes, and bounded mixed document, layer and plane DPI. Sampling and the provider reference-color MaskMode belong to Brush and Airbrush only; Pencil uses a fixed packet and keeps its preview seed separate from its final color. ERAS erases every selected, visible, non-busy sibling plane (only the current plane when it uses AlphaOnly); one unconstrained target is erased directly, while several targets or one constrained target use the deferred native mask. Only a primary-button release finishes a stroke: a secondary release publishes nothing and a middle release only ends panning. Color copyback scales its rectangle but never stretches coverage. Native no-write branches, such as single-target ERAS on 16/24-bit planes, are kept as intended behavior. Opaque payloads and noncanonical color orders are still rejected. CEL, DGA and PFF formats are unchanged; C++ consumers must rebuild against the changed stroke headers. General positive mixed-DPI UI strokes, multi-plane CEL reopen combinations, original-runtime pixel comparison, physical tablets, Windows and FreeBSD were not tested. See the [Raster Stroke Contract](raster-stroke-contract.md).

The five active selection tools include marked Ruler/Shape, mixed Paint/Pure, an owned State4 indication cache, the global Vector Selection Type dialog and all recovered typed clipboard target families. Native no-op slots, unsafe low-depth backing rejection and existing consumer limits are explicit. The app and affected core/UI tests are covered by the [Selection Tool Contract](selection-tool-contract.md); original-runtime and platform acceptance remain separate.

`LTMV` and `TEXT` have dedicated Canvas handlers and option panels. Light-table gestures update manager settings without CEL history. Text supports provisional editing, raster bake or editable layers, anchor movement, typed history and UI save/reopen. See the [Light-table and Text Tools Contract](light-table-text-tools-contract.md) and [Chinese translation](zh/light-table-text-tools-contract.zh.md) for native evidence, resource limits and validation commands.

Current headless commands include LINE/CURV, Shape, Polyline, GRAD, vector Line Width, vector JointLine, vector LCOL, vector Smooth and node side flags, vector Eraser, vector Brush, vector Fill/ChangeGray and Clear menus, Consecutive Fill, BatchSet directory operations, Stamp, floating Transform, Frame Move, Vanishing Point Move, Trim, Image Size, Image Resolution, Score Sound, and Score CSV export. Trim consumes an explicit helper rectangle and carrier origin; Image Resolution consumes explicit pixel dimensions, DPI, and dialog Lengths. All three geometry operations rebuild raster planes at the seven normal offscreen depths, Frame/Text metadata, and the Line, Temp, Vert-Line, Paint/Select, Ruler, and Shape vector owners including their Gradation and Texture materials; they save CEL/DGA through the production CLI and have no UI route. Geometry admission is separate from rendering, so a vector owner can change geometry while the renderer still refuses to draw it. See the [Document Geometry Contract](document-geometry-contract.md) and [Resolution Raster Contract](resolution-raster-contract.md). Stamp clones between canonical raster planes of any storage depth (1, 2, 8, 16, 24, 32, or 64 bits, as source and as target) in Normal, AlphaOnly, or white-key target modes, using the native per-depth source getters and destination writers. It supports square/circle dabs, pressure and pixel/millimeter widths, bitmap-backed selection clipping, and nonzero live target-mask modes; low-depth sources must have stored tiles at every used sample; document and plane DPI may differ through explicit coordinate mapping. Transform provides explicit selection capture, ordered scale/rotate/reverse records, and one compound accept history. Frame Move edits bounded Origin/Camera parameters; Accept adds one history item and Cancel applies its projected backup without adding history. Vanishing Point Move edits ordinary point planes through an exclusive modal session; the ten-point cap applies only to adding, and release does not accept. Score Sound exposes binding, clearing, info, and bounded waveform-sample routes over FF06 references; it does not play audio. See the [Stamp Tool Contract](stamp-contract.md), [Floating Selection Transform Contract](floating-transform-contract.md), [Frame Move Contract](frame-move-contract.md), [Vanishing Point Move Contract](vanishing-point-move-contract.md), [Score Sound Contract](score-sound-contract.md), and [Score CSV Export Contract](score-csv-contract.md). These headless APIs do not add selectable UI tools; the tool panel remains at 25/34 selectable entries.

Canonical CEL/DGA saves run native storage Optimize on every normal raster offscreen at depths 1, 2, 8, 16, 24, 32, and 64, including planes that were not edited. Optimize deletes whole tiles whose logical samples are empty for their depth and never rewrites survivor bytes; a successful `Document::save()` installs the optimized topology as the live document. ExactRaw byte export stays a separate branch. Tool results such as GRAD or BFIL hidden-RGB changes therefore describe the live candidate, not necessarily the saved file. See the [Native Storage Optimize Contract](native-storage-contract.md); specialty offscreens and full native-format parity remain outside it.

Paint/select owners retain their vector CEL records and render solid, gradation and embedded-texture Faces through the native member traversal, together with Line siblings. Structural validation, numeric domains and resource bounds remain enforced; nonsimple contours and internal Line walks keep their original emission and Region-query behavior. The public simple-contour projection APIs retain their separate certificates. Affine block bounds use four corners; Smooth/NodeFlags consume actual mask DPI; Brush/Eraser use actual owner dimensions; ordinary Line display prepares nonmatching-DPI caches before a no-write terminal. Remaining editing and image-output profiles are listed in the [coordinate and topology contract](vector-coordinate-topology-contract.md) and its [Chinese translation](zh/vector-coordinate-topology-contract.zh.md).

Persistent vector editing runs mostly headless on same-DPI 32/64-bit owners with native 16x planes, each operation in one private candidate and one Undo/Redo item. The limited existing UI entry points are the plane-properties color controls for eligible propagating families and the vector subsets of the `EDIT_JOINTLINE` and `EDIT_LINEWIDTH` menus. Both menus run with no selection or a rectangle selection; their Mask/VectorIndicated coverage adapter requires `plane.raster` and rejects vector targets, so nonrectangular and state-4 menu selections are not adapted. These menus are not full original UI acceptance:

- **Consecutive Fill** on Paint owners queries Regions through original spans (empty outer gates select the exterior), writes full raw Color64 into the first target-plane Face or a new lowest-free Face, splits Include 1 Lines into consecutive Region-membership runs with rebuilt endpoint profiles, runs LightColor, vector LightLine source copies, and positive close-gap repair, and dissolves material-equivalent unoutlined boundaries; see the [Consecutive Fill Contract](consecutive-fill-contract.md).
- **Line Width** (`line-width`) edits Lines in Line, Vert-Line, Temp, and Paint/Select owners in all five modes over the full frame, an owner-pixel rectangle or mask with per-node insertion, or the native menu routing, and rebuilds shared and retained endpoint descriptors and caches; see the [Vector Line Width Contract](line-width-contract.md).
- **JointLine, Smooth, and node side flags** (`joint-line`, `line-smooth`, `line-smooth-command`, `line-smooth-prefs`, `node-flags`) cover vector Gather, ordinary Join with width plateaus, the native menu reference context, the contour Smooth kernel and local 9009 command with its preference file, and local 9010/9011. On Paint `0x21200000` owners, JointLine closes Region gaps with ordered Border connectors (`extra = 1`, ordinary connector flags `0x41`) through the direct, menu, and new captured `JointLineSession` routes; a target cut may change storage and record history while `performed` stays false. The Document adapter and MainWindow `EDIT_JOINTLINE` menu publish that case with one history item when converter damage is positive. See the [Vector Line Edit Contract](vector-line-edit-contract.md).
- **LCOL** (`line-color`) recolors whole Lines and Faces, cuts Line runs, and intersects partial Face patches from rectangles or sampled masks; see the [Vector Line Color Contract](vector-line-color-contract.md).
- **Eraser** (`vector-erase-point|whole|trim` with a rectangle, and `vector-erase-stroke` or the C++ gesture producer with ordered samples) releases Point, Whole, or Trim hits on Vert-Line and Paint pure-Line targets and repairs adjacent Regions. Gestures render the native 1x Square or Circle mask; the global minimum-width preference widens Circle only. On a Paint child of a Paint `0x21200000` owner whose children are all Paint, `vector-erase-stroke --erase-mode whole` or `--erase-mode trim` renders a true 4x mask (Square half-radius clamped to 2 mask pixels after pressure, Circle floor forced to raw 9.6), deletes the current child's Faces of every Region the mask meets, and records history from the raw context rather than the delete result; Whole and Trim run the same Region worker there and report `mode_bits` `0x222` and `0x212`, while rectangle packets and Point reject on such targets. This grouped route rejects a source above 4,096 graph records or 8,192 references before copying it. `VectorEraserResult` gains `erased_faces` and grows from 112 to 120 bytes, so C++ consumers must rebuild. See the [Vector Eraser Contract](vector-eraser-contract.md).
- **Brush** (`vector-brush-stroke`, `execute_vector_brush_stroke`) paints a Paint child of a Paint or Select owner by geometry: one release replays the client samples into an independent Temp owner, renders a hard Square or Circle 4x pattern mask at the configured interval (1 to 1000, default 15, `--interval`), traces it into a private Work Paint graph, and copies the traced Regions into the target plane as new Faces with the exact requested Color64, alpha 0 included. Selection states 2 to 4 clean the mask with the actual 1x selection backing. Size pressure (`pressure_on`, `--pressure-on 1`) tapers the Temp Line from the sample pressures with the native BRSH packet rules, so the dab size and spacing follow it. Sampling (`sampling_on`, `--sampling 1`) averages the newest five raw points with truncating signed division and the newest five strengths as a Float32 mean before the duplicate test, holds one extra pending packet, and sets the Temp accuracy to the square of SamplingLevel (1 to 20, `--sampling-level`, default 4). A positive raw converter context records one history item even when the RGBA is unchanged. The profile requires opacity pressure and fade OFF, hardness 100, and a bounded 32/64-bit owner with native16 children and independent page/owner DPI; the 1 to 1000 interval range is a modern bound that matches the shared Airbrush option range, since the Brush dialog has no recovered Interval control. MaskMode 0/1 (`--mask-mode`) freezes Click Color64 at Down and conditionally merges material while retaining native geometry and history. The release captures the live selection mask and its new `BinaryMask::mutation_generation()` before admission, so a mask edit made by an allocation callback during capture makes it stale. That counter grows `BinaryMask` from 64 to 72 bytes on macOS arm64, and `FrozenVectorEraserStroke`, which also retains actual mask DPI, is 120 bytes; every C++ consumer of `include/retas/fill.hpp` must rebuild, while CEL and PFF formats are unchanged (see the [Vector Tool Output Contract](vector-tool-output-contract.md#83-selection-mask-generation)). The command adds no selectable tool. See the [Vector Brush Contract](vector-brush-contract.md).
- **Fill, ChangeGray, and Clear menus** (`vector-fill`, `vector-change-gray`, `vector-clear`) recolor Paint Faces with the native material and alpha rules, through marked Faces or a spatial selection copy, and delete every selected-plane Face of each Region chosen by Face marks, by a FullPlane selection (which first marks every Face on the selected planes and persists their scope marker), or by a spatial selection copy (app bit 0, `--vector-app-flags 513`). Fill also runs on Paint `0x22100001` planes with opacity mode 4, storing the opaque WORD-luma gray, and the renderer draws saved Faces on such planes with their stored colors. ChangeGray also recolors Lines on the Vert-Line children of Line and Vert-Line owners and the pure-Line children of Paint and Select owners: it splits marked Lines into native mark runs (app bit `0x20` skips that partition) or cuts the original Lines with the actual selection rectangle or mask, and writes the opaque color with the caller's RGB48. Clear's Pure-Line route (app bit `0x100`) works on the selected pure-Line children: FullPlane (`--selection-all`) marks their Models and scope markers and soft-releases every Line, adding the Regions of marked Faces; the marked route releases each Line with a marked Model (256), or with bit `0x10` (272) keeps its unmarked runs as new Lines; and app bit 0 with a rectangle or mask (257) detaches the selected spans, carrying the inside state across each Line's Models, with bit `0x4` (261) first requiring the whole Line inside. All branches repair their side Regions with one materializer and report `erased_lines`. Clear materializes the same Regions and records one history item for every run past its coarse footprint test, including empty and NULL selection packets, and keeps the Document selection as it was. On Line and Vert-Line owners, Clear runs on the Vert-Line children: `--selection-all` resets each selected child (FullPlane), the default app flags release every Line that has a marked Model, and app bit 0 with a rectangle or mask keeps the outside runs of the Lines it hits (bit `0x4` requires containment); this route records history only for FullPlane or a positive actual selection, so a state-0 marked delete publishes its storage without history and keeps Redo. It needs the caller-enabled runtime gate, because the original default menu query does not offer Clear on these owners. The Fill and ChangeGray session publishes through the stop-aware `Document::transact`, as Clear does, so a stop requested during its Undo-slot allocation restores the content and keeps the old Redo. Fill and ChangeGray record history from a positive raw context, so an equal-color write, or a Line cut that selects nothing, can record history without a performed write or storage change. A mask selection whose stored bounds fail to intersect its active extent keeps the whole extent, as native `5C76E0` does. All three reject a source above 4,096 graph records or 8,192 references (hidden Vert-Line sibling lists included) before copying it, sessions freeze the complete current document, and a source or current-owner change that races the history rollback copy leaves the newer live document and its Redo branch in place. `VectorFillMenuSession` grows from 744 to 800 bytes and `VectorClearMenuResult` from 88 to 96 bytes on macOS arm64, so C++ consumers must rebuild; CEL and PFF formats are unchanged. See the [Vector Paint Menu Contract](vector-paint-menu-contract.md).
- **Shape, Polyline, and LINE/CURV** write persistent Faces or Line graphs into vector targets, including selected Paint fills and outlines, selected Shape and Polyline output on Vert-Line and pure-Line children, and selected LINE/CURV areas, after checking that the Document renderer can draw the result. Selected Line output inside an active Face is admitted when it forms a bounded linear-tree or open-spine hole. `ShapeToolSession` freezes the complete current document and an immutable selection copy, keeps the newer live document and its Redo branch when the source changes during preparation or rollback, and publishes through the stop-aware `Document::transact` overload; it grows from 864 to 936 bytes on macOS arm64, so C++ consumers must rebuild, while `Document` stays 1,104 bytes. `polyline --minimum-width-on 1` applies the captured app-global minimum width (raw 2.4 at the native 4x mask scale) to the Polyline Paint outline only. The Line selection packet and the captured mask options add members to `ShapeToolSession` and `PolylineToolSession`, so C++ consumers must rebuild; CEL and PFF formats are unchanged. See the [Vector Tool Output Contract](vector-tool-output-contract.md).
- **GRAD** (`gradation`) on Paint `0x21200000` owners with a Paint child writes one new Gradation material into the target Faces instead of pixels: spatial selection through a single selection copy (application flag bit 0, default), every nonempty-outer Region, or marked Faces. Vector Add is dormant, and a whole or marked run with zero targets can leave orphan GradNode high-water as a storage-only change without history. `GradationToolResult` grew from 72 to 88 bytes and `GradationToolSession` from 760 to 792 bytes on macOS arm64, so C++ callers must rebuild. See the [GRAD Core Contract](gradation-contract.md#vector-paint-targets).

The shared Region integration, intersection, source-copy, gap, detach, and mask-conversion kernels are described in the [Vector Topology Kernels Contract](vector-topology-contract.md). Apart from the limited `EDIT_JOINTLINE` and `EDIT_LINEWIDTH` menu subsets, these operations have no UI route; the tool panel stays at 25/34 selectable entries.

```sh
ctest --test-dir build/macos-validation --output-on-failure \
  -R '^paintman_(vector_pure_(fullplane|contained|marked_trim)_clear|vector_pure_line_clear|vector_menu_pure_clear|vector_menu_vert_clear|vector_clear_menu|vector_fill_menu|vector_menu_line|vector_brush_stroke|vector_eraser_(stroke|admission)|shape_tool|vector_shape_selection|fill|selection|document_history|process_cli)_contracts$'
```

BatchSet applies selected BFIL entries to explicit CEL/DGA inputs, saving in place or publishing preflighted flat numbered outputs; folder inputs can overwrite each discovered file in place, mirror relative paths, or publish flat numbered files with one counter shared across ordered roots. For numbered folder runs, eligible roots also create their discovered descendant directories before their first output. Raw unknown PFF records and the directory tree remain available through the copy path. See the [Consecutive Fill Contract](consecutive-fill-contract.md) and [BatchSet Contract](batch-set-contract.md) for the fields, commands, and publication boundaries. LINE/CURV has a shared 12-field provider, raw owner-local input, taper/curve graph construction, a bounded integer-circle raster path, persistent vector targets, and a one-step document session; its UI and pointer adapter are not connected. See the [LINE/CURV Core Contract](line-curve-contract.md). Polyline supports ordered partitioned quadratic Curves, fill-only and combined fill/outline, and separate `.pff` settings with active-plane material projection. Fill certification uses original control-point hulls expanded by a conservative projection-error envelope; it accepts a bounded simple-loop subset and is not a full native contour normalizer. The generic `shape` command reads `ShapeType`; explicit `shape-*` commands force their named type.

The vector Line Width and BFIL material/sparse-Face extensions add `Layer::runtime_vector_high_water`, the live native allocator $H$ for twelve vector pools, and `LineVolumeResult::history_recorded`. Both change the exported C++ layouts of `Layer` and `LineVolumeResult`, so C++ consumers must rebuild; CEL, DGA, and PFF schemas are unchanged and the live $H$ is never serialized.

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^(paintman_stamp_tool_contracts|paintman_stamp_process_cli_contracts)$'
```

Run the Score CSV/BatchSet behavior checks with:

```sh
ctest --test-dir build/macos-arm64 --output-on-failure \
  -R '^(paintman_score_csv_contracts|paintman_score_codec_contracts|paintman_score_document_contracts|paintman_score_objects_contracts|paintman_batch_set_contracts|paintman_batch_set_archive_contracts|paintman_score_csv_process_cli_contracts|paintman_batch_set_process_cli_contracts|paintman_process_cli_contracts|paintman_stamp_process_cli_contracts)$'
```

## Workspace and color

The application opens CCEL/CDGA raster documents, edits sparse tiles, maintains
document history, and saves reopenable native files. Shared views have independent
zoom/pan, incremental damage updates, MDI layouts and detachable desktop windows;
pixels, dirty state and undo/redo belong to the shared document. The final view
owns the save prompt. Brush and Airbrush use tablet pressure for size; Pencil
remains pressure-neutral. Physical tablet/driver validation is still separate
from synthetic Qt input tests.

The production workspace now includes:

- Color Palette collections with 80-slot banks, primary/alternate colors,
  digit/Tab selection, Alt/Option registration, reorder and `.scs/.cpf` I/O.
- Standalone `.rcc/.ccf` Color Charts with 10 × 128 entries, A–E resident
  palettes, paging, search, naming, clipboard, extraction, save policies and
  document history, with tested host focus/routing and preview cancellation.
- Sub Palette references with pixel picking, navigation, previous-image
  autoload, zoom/pan synchronization and recovered preference keys.
- Folder sequences with natural filename ordering, asynchronous thumbnails,
  current/all save and first/previous/next/last navigation. Browsing retains
  document history and does not autosave. This is not native CutFolder support.
- Bucket include-color options, two preset banks, raster close-gap processing,
  CLFL/SPFL prepared-mask kernels, display-only color check and recovered Zoom
  behavior. SPFL uses delayed UndoTime with cross-gesture history and shared-view
  handoff; separated fill does not consume ordinary line evidence.
  CLFL/SPFL now have O/U tool buttons, configurable/disabled RAC shortcuts and
  scoped parameter controls with typed provider query/execute routing.
  CLFL now routes all four PenTypes through its dedicated solver; exact
  stroke/fill pixels and target
  families remain incomplete. Twenty-three tools are selectable, with eleven tags
  still lacking dedicated active-tool handlers; availability is not completion.
- Filter kernels and dialogs for contrast, curves, levels, auto contrast,
  sharpening/USM, blur/Gaussian, HSV, color balance and dust removal, with preview,
  cancellation, target gates, settings and repeat. Chart filtering is also
  routed through its document history. Full settings and native pixel parity
  remain separate acceptance work.

Light Table has per-view sets, load/reload/delete, sequence navigation,
transforms, visibility, opacity, layer filters and monochrome/halftone source
modes. SWAP now retains the same Canvas/model/zoom, compensates all rows and
reuses an already-open modified target, with modal/state/lifetime guards. Native
metadata uses continuous coordinates and mirrors after rotation; generic images
remain untransformed at 1:1 without DPI scaling. Nonidentity native-cache sampling,
SeeThrough composition and libm/x87 final-bit differences remain parity limits.

Color batch replacement supports ordered enabled rules, capture/swap controls,
current/all-open/sequence application and cancellation. Native `.src` uses
sectioned big-endian WBRC with full 16-bit RGBA and signed Done values; compact
`.crf` V2 retains high-byte RGB and reloads opaque alpha. `.ColorReplace` remains
a compact-format alias. Native `.src` imports retain the full u16 row capacity;
manual additions and generated two-Cel rules stop at 255. Two-image generation
compares equal-size flattened 32-bit images by coordinate, keeps the first
encountered destination per source and sorts by the native unsigned source key.
The generator saves before loading rules into the batch window.

Raster replacement preserves earlier-enabled-rule precedence and the recovered
32/64-bit alpha/white rules. Vector-paint layers additionally rewrite bounded
RVLCurve line colors and RVFace fill colors while retaining geometry bytes;
metadata-only changes participate in dirty state, persistence and undo/redo.
The document is committed only after all passes succeed. This metadata patcher
is not a full vector graph validator or renderer. Unsafe/unclosed legacy rule
families and the general native batch output modes remain unsupported. The bounded BatchSet runner is documented separately.

## Image input and output

Still-image I/O uses a shared registry and bounded legacy codecs:

| Format family | Current application support |
| --- | --- |
| BMP/DIB, JPEG/JPG, PNG, TIFF/TIF, TGA, SGI, SOFTIMAGE PIC | Read and write supported subsets |
| PICT/PCT | Read portable PICT v2 raster records and identity-mapped QuickTime Animation; write DirectBitsRect |
| LIF | Read legacy RLE and zlib payloads |
| SKF | Read two compressed oversampled sketch passes |
| PSD | Read merged RGB or a selected raster layer on the full canvas |
| RLA | Read RGB/matte and Object ID/coverage filtering |
| RAW, YUV | Write only |
| SVD | Unimplemented; requires vector rendering |

These entries do not imply every variant or export setting. BMP supports
BI_RGB 1/4/8/24/32-bit; TIFF supports uncompressed chunky 8-bit RGB/RGBA;
SGI supports 8-bit raw/RLE; PIC supports version 3 mixed RLE. PSD supports
8-bit raw/PackBits raster data, not an effects compositor. RLA Z data is exposed
by the codec but lacks document/UI integration. PICT v1, general vector drawing,
transformed/matted QuickTime and other codecs are rejected. Original Windows
PICT export remains unavailable: app-local QuickTime loading/initialization
succeeded, but the original PICT plugin still did not enter the writer list.

Export controls include BMP 24/32-bit, JPEG quality, TGA depth/RLE, SGI RLE and
YUV field order. RAW64 exists in the core; the current document compositor
exports 32-bit rasters by default. The PNG 16-bit option asks the host for a
64-bit compositor output even when the document is 32-bit, then encodes RGBA16;
the document depth does not change. The codec writes 16-bit output only for a
64-bit input with the option enabled. PNG also exposes the recovered row filter.
JPEG uses Qt's codec, so IJG-version pixel parity is not asserted.

Standard image export, `paintman_process render`, and the CEL save thumbnail first try a native document output path that follows PaintMan's output requests 322 and 61. It covers documents made of ordinary Line, Vert-Line, and Temp owners and General raster owners, after excluding selection (and, for export, shadow) layers. General planes of all seven depths participate through the native per-depth leaves: RGBA transfers with owner density, child fixed alpha and white key, opaque owner mode 2, 1-bit and byte masks, RGB24 lookahead coverage, default skips for pairs without a native leaf, and 2x/4x/8x high-DPI one-bit planes. Line owners render with plain 1x or fractional 4x sampling, and the root finishes with one background resolve or normalization. Any other family or metadata uses the legacy composite for the whole document. The native requests produce 32-bit output; 64-bit output is an explicit extension. See the [Native Image Output Contract](native-image-output-contract.md).

RETAS appended-resource I/O restores ff01 mainline membership and ff06 grouped
shadow masks, and rewrites known resources with bounded directory handling.
Standard-image export excludes shadow designation from its base and carries it
separately in ff06. Unchanged ff06 pixels retain the existing payload; unsupported
marks/resources prevent a compatible overwrite. Unknown ff03/ff04/ff07 semantics
and other unrendered content remain explicit compatibility limits.

## Layer, view and tool behavior

The layer tree has fixed eye/edit-target/name columns: a name selects the editing target without changing visibility; a left-pointer press/release on the same eye cell or explicit native
accessibility activation toggles that row while preserving floating content and Redo without adding history. Space in the layer tree is suppressed; Canvas Space is unchanged.
Shadow aliases are display-only and preserve stored names and existing visibility
semantics. Shadow remains separate from ordinary Color-plane fill closure.

Detached drawings now have a client-area drag handle and return button that reuse
the same MDI host, Canvas, document/history, zoom/pan and Light Table model.
Passive panel activation preserves the detached command owner; explicit document
selection remains separate. Right-side collapse/expand arrows mirror the left.
The public QObject-backed accessibility tree targets semantic nodes for Focus/SelectionAdd/SelectionRemove. The test-only QtGuiPrivate harness requires matching Qt SDK private headers; production uses no private Qt API.

LYMV now has a palette button, I/RAC shortcut routing and its own parameter
tab/public 2504 target cycle. Supported selected raster layers can be dragged
with Shift axis locking or nudged by one view pixel (ten with Shift). The
first real arrow-key release commits repeated key presses as one group;
the common pointer pump delivers a fresh final move before tool release. Different raw points still
commit history when their mapped document delta is zero. All MainWindow views
share the tool's retained raw phase.
The gesture freezes its view mapping and target identities. Ordinary integer
states that exactly match the visible Canvas projection call `NativeViewport`
and its native 20.12 `NativePointMap`, including wrapping arithmetic and
`rtMulDiv`. Fractional or out-of-range Canvas pan uses a frozen inverse plus
legacy rounding as an explicit rebuild extension. Existing pointer-anchored
Zoom, Reference synchronization and SWAP keep their continuous view state.
View changes, lost input, errors and cancellation restore the complete move
snapshot; callback-created gestures and newly created views cannot acquire
overlapping snapshots. Successful raster movement uses `PreserveCurrent` history.
Native capture and platform acceptance remain separate from offscreen event injection.

The Grid target is now connected to LYMV drag/Shift/arrow sessions and native
`VIEW_GRID` (40145). Each document owns a runtime Grid outside `DocumentData`:
0mm X/Y origins, 10mm major spacing and four subdivisions at document DPI.
Visibility remains per view; the support gate is shared. Drawing uses typed
origins and the native adaptive spacing rule, including its `100*zoom` factor
and legacy pixel rounding. Colors and Qt line rendering remain rebuild styling.
Grid movement records cached-point delta replay in the shared undo stack,
without changing the saved-content token, artwork or CEL serialization.
Regular content/structural history preserves Grid; Save keeps it live,
close/open resets it, and Revert retains runtime fields while clearing history.
SWAP projects the retained view flag onto the destination's support gate.

LayerTree now supports selecting movement members by clicking or dragging its
second column. The current owner cannot be deselected. Activating a child of
the current owner preserves the layer multi-selection; activating another
owner replaces it. These choices create no history, generation or dirty state.
Loading selects the saved current layer/plane, clears earlier markers, and
preserves later raw markers. AX exposes root checkboxes and read-only child
pencil markers; viewport mouse-grab loss cancels a pending selection or eye click.
Pixel edits and metadata edits that retain the same objects use
`HistorySelection::PreserveCurrent`: commit, Undo and Redo retain the current
layer, plane and selection markers, including changes made after painting.
Structural commands retain snapshot selection. Native timing of selection-marker serialization during async
sequence saves remains unverified.

One-bit rendering now supports exact 1/2/4/8 sampling. At 1x, Color64 high-byte
RGB supplies the line color; owner opacity replaces its alpha, and owner mode
2 forces full opacity. Plane opacity and mode 5 do not alter these one-bit
samples. Without tone tables, mode 2 fills missing blocks with opaque white,
while zero bits inside a present block remain transparent.
`LegacyCanonical` applies native one-bit Optimize rules: zero and padding-only
tiles are removed, while surviving tiles retain their complete backing.
Thus a mode 2 transparent hole may become white after canonical reopen, even
for an unedited decoded plane. `ExactRaw` replays the original archive only
when current content matches the snapshot paired with the last loaded/saved
bytes. Native dirty counters do not prove this: clean Property/Add/Delete Undo
may still change the archive. Target selection is ignored, while metadata,
visibility, unknown payload and sparse tile bytes remain part of the comparison.
Save prepares the snapshot before atomic replacement and publishes it only after
success; pixel/floating replay retains the newest raw byte identity. Decoders
establish the original-content pair; constructing a Document from edited values
does not create a new pair. Snapshots share COW raster storage, so direct tile
writers must detach shared Bytes before mutation, as required by pixel history.
Canonical re-encoding preserves family bytes after the offscreen section;
internal opaque extensions and native save-time live topology changes remain
unmodeled. Pure serialization does not modify the caller's raster.

Guide now has its own non-CEL document runtime, public `VIEW_GUIDE` (40129),
and LYMV movement, including empty-store movement and shared-view redraw.
Lines span the drawable client outside the artwork. Movement translates cached
origin and each record Length while retaining common typed origins and metadata.
Individual Guide history is implemented in the core: Created lazily captures
opposite records once, Removed replays original indices forward, and Modified
copies Length only. Record edits latch a separate document dirty state until
normal Save; Guide Undo/Redo does not change that latch, including after Save.
This differs from clean LYMV movement and from primary artwork history.
Guide preview rollback preserves unrelated pixel commits and redraws its old
owner after view rebind. Batch/sequence publication freezes target owners,
settles existing gestures, rejects new in-flight work and safely handles
callback destruction. Post-write runtime transfer performs no allocation.
Public `VIEW_MEASURE` (40128) now reserves 22px rulers at the top/left.
Millimeter ticks use `BaseInfo::dialog_dpi` and the typed Grid origin even
when Grid is hidden, with native step selection, integer wrap and rounding.
Drawing, damage, zoom, LYMV and SWAP use the same drawable geometry; SWAP
rejects ruler-layout changes during its modal handoff.
Left ruler drags create Guide records on the first delivered move, using
continuous mapping and actual document DPI. Release validates only the raw
perpendicular axis and commits the last move; no-move clicks add nothing.
Native corner/default-axis and reveal/gate exceptions are retained. Cleanup
on Escape, focus/capture loss, destruction and stale/rebound targets is a
safe rebuild extension that preserves unrelated document edits.
Windows/native goldens remain open.
Qt ruler fonts, Retina pixel styling, native cache timing and capture
behavior are not covered by offscreen event injection.

SLOB now has its Y/RAC entry and a dedicated Guide editing session. It hits
shared enabled Guides even when hidden in that view, marks the chosen line
red, moves its absolute coordinate, and commits Modified/Removed history
according to the native drawable/axis bounds. An outside drop that remains
within the relevant axis keeps the live coordinate without history. Other
marked records participate in the native pending snapshot. Safe cancellation
preserves newer artwork and marker changes. Held keys are consumed; idle
Delete remains raster selection clearing. GuideColor is user-configurable,
preserves native 64-bit values, and displays channel high bytes.
The common SLOB/LYMV pointer pump supplies a final move before release;
the independent ruler-create path retains its last delivered move.

`EDIT_SNAP_GUIDE` (40272) and `EDIT_SNAP_GRID` (40273) now toggle independent
per-view request bits, initially off including in duplicate views. Hidden or
disabled overlays suppress candidates without clearing the requests. The
reducer preserves native typed lengths, candidate order, two-axis tie rules,
zoom radius and integer client roundtrips. LINE/SHAP/SLRC retry each allowed
stage; Shift bypasses their later snap, and their release uses a fresh point.
PNCL/BRSH/ABRS/ERAS bypass this adapter: their captured sessions resolve
Ruler, Guide and Grid constraints on the native raw packets, locking the hit
type at the first point (see the [Raster Stroke Contract](raster-stroke-contract.md#53-constraints)).
SLOB, LYMV, ruler creation and fill/filter tools do not consume this adapter.
Mixed-DPI transforms and complete angle/ratio constraints for LINE/SHAP/SLRC,
remaining consumers, rotated/flipped Canvas and Windows/native capture still
remain open.

Native cache blend rounding, tone tables, other material/depth/DPI paths,
different-DPI editing and native/Windows goldens remain open. LYMV vector,
attached targets and rotated/flipped Canvas sessions remain
unimplemented; unsupported targets are rejected before movement. The UI lifecycle keeps
the document owner/generation baseline, settles shared document views before
menu execution, aborts outer editing on callback destruction, rebind, extra
commit or new gesture, and permits a valid SPFL self-commit; both rebind
directions refresh the original document's views after rollback.
SPUI now has its own four-source `Tool/SpuitTool` provider and `EDIT_USEALPHA`
setting: raster 32/64-bit sampling preserves exact RGBA16 when enabled, while
disabled inputs are opaque. After UseAlpha normalization, same-colour results
suppress duplicate foreground refreshes and QSettings writes; initialization
and UseAlpha changes still force refresh and correct palette alpha mirroring.
Native row-source identity and Qt blend/cache behavior have no original
runtime golden yet.
LCOL connects raster PenType 0–3 to its own options,
J/custom shortcuts and completed-scope masked recoloring, preserving source alpha
and atomic history. Freehand, extent rectangle, polygon and lasso have separate input lifecycles;
the interactive tool keeps vector targets guarded (headless vector LCOL is in the [Vector Line Color Contract](vector-line-color-contract.md));
original scratch-pixel parity and Windows validation remain open. Sidebar panel
drags now float over the central canvas or detached drawings when no docking
target is hit. All six Bucket/Close include colors are editable and persist
independently; fresh profiles use B/G/R/M/W/W. The first three colors use a
rebuild-only settings namespace, preserving the three legacy CustomColor keys.
These changes have focused macOS tests; current status and native-validation
limits are in [the feature plan](paintman-feature-plan.md).

LVOL Line Volume now has its own button, J-cycle entry, range options and all
15 persisted provider fields. The enabled default J group cycles JINT → LVOL → LCOL;
custom and disabled RAC bindings are honored. Same-DPI 32/64-bit Add/Sub run
across visible marked sibling planes, with four range gestures and one grouped
history entry. Finalization uses current arithmetic/units and the range width
captured on press. A nonzero-radius operation with a nonempty work rectangle
creates native history even if no pixels change; default AddPx=1 truncates to
zero and does not execute. Selection limits final writes, while freehand and
point-list ranges retain their original morphology work rectangle. The core
preserves native tile order, depth-specific copy and transparent hidden RGB
rules. Mult/Div/Const and WholeLine settings are retained; vector execution runs
through the headless `line-width` path and a limited `EDIT_LINEWIDTH` menu
subset (no selection or a rectangle; vector mask/state-4 menu selections are
not adapted), while the interactive vector gesture,
low-depth/mixed-DPI adapters and
original-runtime pixel/native-capture/Windows validation remain open. Provider
persistence is tested QSettings behavior, not byte-compatible pref.pff output.
The raster width tool accepts radii through 4096 pixels. It checks coordinate and work arithmetic before editing. A cancelled or unrepresentable operation keeps the prior drawing. See [resource accounting](resource-accounting-contract.md) for storage and allocation failures.

JINT Joint Line now has a dedicated four-range session and 14-field provider.
It freezes Gap, connector width and units at press; later option changes apply
to the next gesture. Public gap/connector-width commands, custom or disabled
RAC bindings, shared-view refresh and grouped history are connected. Same-DPI
32/64-bit targets use fixed occupancy snapshots, ordered endpoint searches,
direction-sensitive Bresenham or square-cap polygon strokes, and accumulated
scratch. Endpoint masks gate only the two endpoints; connector interiors may
cross outside them. A plain rectangle can find q on its inflated outer ring,
while a selected rectangle gates both endpoints to the intersection. The
exact main-line sibling can supply 1/2/8/16/32/64-bit evidence with native raw
rules, while editable targets remain 32/64-bit. Hidden Smooth/Gather fields
persist without added UI writers; the reset button changes visible fields only.
Width zero after conversion can still create connector history; Gap zero cannot.
The shared polygon scanline kernel was moved into retas_core for this operation.
Gap/width are limited to 4096 pixels, with aggregate and per-gesture resource
budgets as explicit rebuild limits. Original pixel/native-capture/Windows
validation, interactive vector routing and scaled-region execution remain open;
headless vector JointLine is in the [Vector Line Edit Contract](vector-line-edit-contract.md).
The `EDIT_JOINTLINE` menu reaches a limited vector subset (no selection or a
rectangle; vector mask/state-4 menu selections are not adapted). A Paint Region
cut-only candidate with `storage_changed=true` is published even when `performed`
is false; positive converter damage records one history item.

Remaining work includes full vector editing/rendering and SVD, Score editing/playback UI and audio-device acceptance,
Batch/Previewer UI, low-depth editing, unfinished tool/filter/format
variants and broader cross-platform original-application comparisons. See the
[feature plan](paintman-feature-plan.md) for the current acceptance boundaries.

## Build and deployment notes

macOS (Apple Clang, Ninja, Qt 6.9.1 at /opt/homebrew/opt/qt):

```sh
cmake --preset macos-arm64
cmake --build --preset macos-arm64
ctest --preset macos-arm64 -R '^paintman_' --output-on-failure
```

On Windows the Qt application uses Visual Studio 2022 C++ tools. [Setup](../tools/windows/setup.ps1) installs Qt into an ASCII path to accommodate qmake relocation. The [build helper](../tools/windows/build.ps1) invokes CMake from an ASCII working directory and passes the source and build directories explicitly.

The [remote helper](../tools/remote_windows.py) uses Paramiko and an existing SSH host key. Specify `--host HOST --user ACCOUNT` before the subcommand. The helper asks for the password interactively. For example, `python3 tools/remote_windows.py --host HOST --user ACCOUNT build` builds the remote checkout. The `sync` subcommand transfers a Git bundle from a clean checkout. Review its contents before using it.

Deployment uses `python3 tools/macos/deploy.py` on macOS and the remote helper's
`deploy` command on Windows. Outputs are `dist/macos/PaintMan.app` and
`dist/windows/PaintMan.exe` with its companion DLLs/plugins. Deployment scripts
exercise canvas input against bundled Qt with development search paths removed.
The macOS script also checks actual dynamic-loader paths and applies a local
ad-hoc signature. Chinese standard Qt dialogs use the packaged Qt translation.

The canvas contracts additionally save an edited CEL through the UI's Chinese
path adapter, reopen it, and compare PNG/TIFF export pixels after reopening.
These are reconstruction tests; original PaintMan interoperability is a
separate acceptance requirement and remains unfinished.

## Core, editing and preview notes

retas_core contains bounded archive I/O, sparse raster storage, native document
structures, editing operations and legacy profile/text codecs. The Qt frontend
owns presentation, input and native dialogs. Native names use CP936, while
filesystem paths use each platform's Unicode APIs.

The [command registry](../include/retas/registry.hpp) lists the command
identifiers, tool tags and default keys. The [table importer](../tools/import_reference_tables.py)
accepts separate defaults and command tables.

The core tests distinguish preserved native fixture bytes from synthetic
algorithm and persistence contracts. Passing these tests is not proof of
complete original-product parity.

The Edit → Line Correction submenu now executes `EDIT_JOINTLINE` (40078)
and `EDIT_LINEWIDTH` (40080) directly using the persistent tool parameters
and global units. Neither menu opens a parameter dialog or changes the active
tool. Cleared/full/rectangle selections map from document to owner coordinates;
JointLine permits the destination endpoint on the rectangle's inflated outer
ring. Menu target gates are distinct from interactive tools: a busy/hidden
current plane does not prevent eligible siblings from being edited, and raster
menu JointLine ignores Gather without changing its saved value. Both commands
commit one undoable operation when the native worker reports performed,
including qualifying zero-pixel changes. LVOL now skips busy siblings in
preflight and execution, while owner busy disables only its tool entry.

Numeric popup steps now match the static control bindings: LVOL arithmetic
uses .1/.5 for double small/large steps and 1/5 for pixels; two-decimal text
input remains available. JINT Gap uses 10-tick large steps and connector Width
uses 5; inherited range width keeps 10. Direct menus, parameter UI, history and
shared-view behavior are covered by offscreen tests. Original pixel goldens,
vector/low-depth/mixed-DPI execution,
native capture and Windows validation remain open.

Region selections now belong to the shared document. SLRC keeps its rectangle
preview in the initiating view, publishes a page-clipped selection on release,
and restores the old selection on cancellation. Simple rectangle selection
works without an editable raster; an empty page intersection still records a
selection history item while retaining the old selection. Select All records
full-plane state, and Deselect is disabled when cleared. Selection-only history
preserves pixels and file-clean state; pixel history preserves the current
selection. Whole-document Revert clears the selection service.

The selection core stores state, bounds, owner point, physical carrier dimensions
and immutable masks. Replace/Add/Subtract/Intersect admit requests against the
page translated into carrier coordinates, while physical storage remains
independent. Clear and saved-state0 history retain live carrier dimensions;
nonzero history restores the saved size. These public C++ type and signature
changes require consumers to rebuild; the file format is unchanged.

SLLA is now available from the tool panel and R shortcut. Its independent
seven-field provider supports freehand and polyline capture, four persisted
combine modes, Shift/Alt overrides and four selection types. It commits
FillPolygon(flag0) masks to shared selection history without changing artwork
or file-clean state. MoveImage=0 moves the selection with native carrier
padding and begin-time history; MoveImage=1 now captures local floating content
after preview preflight, supports repeated drags and retains it on release. The outline uses a bounded viewport image rather than allocating
an edge path for every selected source pixel. Tool availability in this historical snapshot was 21/34;
this is reachability, not complete compatibility.

Source-aware validation currently handles same-DPI 32/64-bit raster targets
and equal-size companion planes. Unsupported embedded targets, mixed DPI,
unequal companion dimensions and undefined native Fast reads reject
atomically. Guide/Grid snapping for SLLA, SLWD/SLTR,
general drawing/editing/clipboard mask consumers, native input and original
Windows runtime validation remain open.

The floating core now supports local same-DPI 32/64-bit capture, live offsets
and writeback to original source planes. Capture, offset and materialization
have compound undo/redo, including settlement after capture history eviction.
Ordinary core transactions and normal saves settle pending content first;
selection commands combine settlement and selection replacement into one step.
Failed save I/O retains the undoable settlement, and successful save resets
the native content-dirty latch. Layer expansion preserves whole backing tiles
and uses their allocated extent; writeback uses native depth-specific blend,
white-key and red-to-alpha rules. New public C++ types change the binary ABI
and require rebuilding consumers; the persistent file format is unchanged.

Runtime selection masks retain independent 256x256 block ownership, so absent
and allocated-zero blocks survive copies, movement and selection history
distinctly. Replace, Add, Subtract, Intersect and source-aware validation apply
their native allocation/cleanup rules. Source review corrected the earlier
floating-capture interpretation: rectangular partial clears and both missing
and allocated-zero mask holes produce transparent-white RGBA values. Their
physical backing, cursor traversal, and pruning behavior still differ; equal
pixel values do not make the storage states equivalent. Earlier focused-test
counts remain historical, but the old raw-zero assertion does not validate
this corrected contract. This public BinaryMask layout change requires
consumer rebuilds.

Local Canvas MoveImage=1 and kind-specific preview are connected. Remaining
scope includes foreign paste/target routing, persistent selection-layer import,
vector/low-depth/mixed-DPI paths and native runtime validation. Runtime mask
coverage does not establish complete floating-tool or persisted offscreen
compatibility.

New lasso selections now generate and validate against staged floating
writeback, publishing both in one history step. Ordinary pixel edits and
staged filters/batches settle before capturing their source. Notifying refreshes
freeze selection generation, editing targets and selected membership, and stop
stale actions after reentrant callbacks. Row-eye visibility is dirty but has no
history item and retains floating content; hidden-target activation reveals
cleanly, and pixel/floating replay retains current visibility. Saved disk state
is independent of a later view-refresh failure; new dirty edits still block
close. Clipboard/export/revert and
native object identity across conversion remains open.
New and Duplicate now use layer-existence history: New inserts after the current
layer, Duplicate appends the current live layer remainder and its child metadata,
adding the original Chinese suffix. Pending floating pixels remain bound to the
original sources. Undo detaches the added layer; Redo restores its retained data,
reveals it and makes it current. This uses a shared document modification counter
with Order and Guide commands, including bounded Add undo after Save. The New
entry still uses the existing 32-bit blank-layer builder; its full native family
and settings dialog remains open.
Layer Property and Rename preserve pending floating content. Property applies
name, percent and mode together, but native history retains only the last
changed field (mode > percent > name); earlier changes are not extra Undo steps.
Property pushes the shared document counter once, with no replay counter change.
Row-eye dirty state now follows its live layer/plane, so hiding an added layer
and undoing Add leaves no detached visibility contribution in the document.
Property dialogs guard against stale targets and parent destruction.
Selected and invisible layer deletion now detach an entire candidate group into
one existence-history item. Undo restores original positions and reveals the
restored objects; survivor properties remain live. Native floating writeback
precedes candidate enumeration and has its own Undo step. The one-layer guard
runs first; delete-all rejection retains its native document dirty token.
Current-plane Copy now appends a retained raster-plane clone without settling
floating content. Public admission follows the native owner-family exclusions
and protects line/paint planes; ordinary/draw raster payloads are supported,
while non-raster clone workers remain open. The cloned mode uses the constructor
default rather than copying the source's temporary mode. AddPlane history moves
the same modeled plane through Undo/Redo, preserving later hidden state and
remapping pending floating sources. Redo does not force plane visibility.
Selected-plane Delete now groups local floating writeback and plane removal
into one Undo/Redo step. Its native family protection checks the current plane,
not every selected sibling; zero/all-selected rejection retains the floater.
Detached history preserves opaque records and later survivor visibility.
Compound allocation failure publishes neither half of the operation.
Layer/plane ordering now has permutation-only history and atomically remaps
local floating source indices. Replay preserves live object properties and the
current object; ordering marks dirty once and its replay does not change that
latch, including after Save. Existing layer up/down controls use this path.
The merged tree now supports stable selected-group dragging for layers and
planes, with current-owner plane marker selection and accessibility actions.
Selected-row clicks defer selection collapse until release; dragging uses the
native 20-by-20 admission box and neighboring insertion boundaries. Blank-area
sampling retains the previous candidate; outside release cancels while vertical
autoscroll remains available. Row heights and parent boundaries follow the
merged Qt tree, with Escape/right-click/grab-loss cancellation as adaptations.
The up/down buttons remain rebuild extensions; native platform input validation
and the remaining structure operations are still open.

A separate typed preview core now models the native complement-on-white
cache, front-to-back raster composition, owner density, raw-white keys,
opaque-layer termination, and local kind1/kind2 floating helpers. Prepared
helpers retain their original page clipping and are shared across movement
and matching PaintMono owners; scene snapshots support the same full and
damage rendering semantics. Preview and materialization now share local
source-map validation. Canvas now uses this cache for covered raster paths,
including an existing floating payload, regional refresh and document handoff.
MoveImage=1 prepares capture/offset previews and initiating-cache writes before
publishing pixels or offsets. Repeated drags reuse the payload, including with
MoveImage disabled; release/cancel retain the last accepted offset. Shared views
refresh the clipped old/new frame union after acceptance. A peer refresh failure
does not roll back the accepted document. This is not native runtime acceptance.

The preview stages now expose content before background, 32-bit LightTable
row/set pixel composition, and pre-display ColorCheck mapping. Set-cache RGB
is not attenuated by source alpha again; non-see-through mapped reference
colors retain the native squared weight. ColorCheck filters auxiliary layers
without renumbering floating source maps, and primary-color quantization uses
the stored binary64 reciprocal. Canvas composes per-view references before
background and converts cache RGB separately for display. ColorCheck sampling
reads its filtered color cache before black/white conversion. Low-depth and
partially restored documents retain the earlier readable-format path, while
pending floating content cannot fall back to a base-only image. Native
reference-cache preparation, transformed sampling and remaining format paths
still require completion.

Bucket, Close Fill and Spread Fill now consume shared immutable selection masks
through a same-DPI owner-coordinate view. Bucket checks the mask before seed
and color classification; selected live fills disable StopIfLeaked while the
raw worker keeps its explicit flag. Close Fill cleans request coverage before
solving and allows its support-color pass to regenerate cleared bits. Spread
Fill retains outside-selection occupancy evidence, samples its press color
outside selection, and limits candidate writes to the mask. Its held/delayed
session detects selection replacement without overwriting the newer selection.

Selection hit testing, stored bounds and physical backing have separate rules:
state1 point hits are unrestricted, but Bucket still uses its full backing and
bounds. Shared filter-tool geometry and Spread Fill bypass state1 cleanup.
State2 Bucket uses stored bounds; mask cleanup additionally clips those bounds
to the physical selection surface before translating. Mixed-DPI selection
projection is rejected. The fill API now accepts RasterSelection, with source
conversion from Rect/optional<Rect>; C++ consumers must rebuild for the changed
ABI. Drawing, editing and clipboard consumers use shared masks within their documented target profiles.

`CEL_PLANE_PROPERTY` edits parsed plane names and native fixed-color metadata
without settling floating pixels, including non-raster planes whose property
change does not propagate into vector-line payloads. One property item records the last
changed field (color supersedes name); pixel replay preserves later plane
properties. The dialog follows native high-byte RGB conversion, opaque alpha,
and hidden-color defaults. Specific payloads remain byte-preserved. Adjust planes display their archived
filter type read-only; this does not decode filter parameters or implement LUT
rendering. Opaque objects and full Adjust parameter editing remain unsupported. Document's C++ ABI
changed; persistent CEL fields are unchanged.

Vector-line archive support now reads the pure-line, vertex-line and ruler
reference wrappers and can update specified live RVLCurve pool records with
an exact 64-bit color. Pool framing, record bounds and requested liveness are
checked before any bytes change; record order, geometry bytes and suffixes are
retained. This is the persistence primitive for plane-color propagation; the owner adapter now locates the line pool in all seven known vector-layer
envelopes and preserves sibling pools and embedded BorderPlane bytes. The primitive validates owner framing and the targeted line pool; eligible plane-property UI routes integrate color propagation with Document history. Full graph ownership validation remains separate.
