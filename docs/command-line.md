# Headless processing

Run the examples from the repository root. Batch operations can replace their inputs. Use a separate output directory for material you need to keep. See [build targets](../README.md) and [Stylos pen input](stylos-vector-pen.md).

`paintman_process` provides functional commands over existing CEL/DGA, SXF and
tool preference files. It has no GUI dependency. CEL edits write a new CEL or
DGA, PNG rendering writes a PNG, Score edits write an SXF, and preference
commands write a `.pff` file. Successful commands print a JSON summary; invalid
arguments return status 2 and runtime failures return status 1. The CMake target
is `paintman_process`.

For CEL text, build with `STAR_PLATFORM_TEXT=ON` and pass `--text-font-backend system` to `render`, `raster-export`, `layer-convert` or `motion-check`. The [platform font backend](text-font-backend-contract.md) uses the installed fonts. With a Studio build, `score-sound-play` can send PCM to the default audio device. Supply `-` as the output and `--sound-device 1`. A WAV output path keeps playback offline. See [Score sound output](score-sound-playback-contract.md#device-adapter-and-cli).

`trim`, `image-size`, and `image-resolution` edit CEL/DGA document geometry. Image Size accepts typed width and height lengths plus a placement; Trim requires an explicit helper rectangle because the headless process has no live selection helper. Image Resolution requires `--resolution-pixels`, `--resolution-dpi`, `--image-width`, and `--image-height`, and accepts `--resample 0|1`; it is the explicit worker adapter, not the interactive dialog. See the [Document Geometry Contract](document-geometry-contract.md) and [Resolution Raster Contract](resolution-raster-contract.md).

```sh
cmake --build build/macos-arm64 --target paintman_process
build/macos-arm64/paintman_process - shape.pff shape-prefs --pen-px 5 --create-line 1
build/macos-arm64/paintman_process - polyline.pff polyline-prefs --curve 1 --pen-px 5
build/macos-arm64/paintman_process - line.pff line-prefs --pen-px 5 --in-on 1 --in-length-px 50
build/macos-arm64/paintman_process input.cel output.png render --png16 --png-filter paeth
build/macos-arm64/paintman_process input.cel softened.cel airbrush-effect --px 3
build/macos-arm64/paintman_process input.cel sampled.cel airbrush-samples --px 3 --point 24 36 --point 42 51
build/macos-arm64/paintman_process - gradation.pff gradation-prefs --gradient-type 1 --add 0 --dither 2 --stop64 ffff000000000000 0 --stop64 ffffffffffffffff 1
build/macos-arm64/paintman_process input.cel gradient.cel gradation --start-raw 0 0 --end-raw 1600 0 --prefs gradation.pff --layer 0 --plane 0
build/macos-arm64/paintman_process input.cel wider.cel line-width --width-type add --px 2
build/macos-arm64/paintman_process input.cel scaled.cel line-width --width-type mult --width-factor 1.2
build/macos-arm64/paintman_process input.cel nodes.cel line-width --width-type mult --width-factor 1.2 --width-whole 0 --width-rect 10 10 40 20
build/macos-arm64/paintman_process input.cel joined.cel joint-line --px 4
build/macos-arm64/paintman_process paint.cel spatial.cel gradation --start-raw 0 0 --end-raw 512 0 --selection 0 0 16 16
build/macos-arm64/paintman_process paint.cel thin.cel polyline --point-raw 33 33 --point-raw 97 33 --point-raw 97 97 --point-raw 33 97 --close-shape 1 --minimum-width-on 1
build/macos-arm64/paintman_process input.cel recolored.cel line-color --color64 ffff00000000ffff --whole-vector 0 --color-rect 8 8 16 12
build/macos-arm64/paintman_process input.cel smoothed.cel line-smooth --smooth-level 5 --smooth-corner 1
build/macos-arm64/paintman_process input.cel erased.cel vector-erase-whole --erase-rect 8 8 16 16
build/macos-arm64/paintman_process input.cel stroked.cel vector-erase-stroke --erase-mode whole --pattern 0 --pen-px 4 --erase-sample 0 8 1 --erase-sample 32 8 1
build/macos-arm64/paintman_process paint.cel filled.cel vector-fill --color64 ffff0000ffff0000 --selection 0 0 16 16
build/macos-arm64/paintman_process paint.cel gray.cel vector-change-gray --color64 ffff808080808080 --vector-app-flags 0
build/macos-arm64/paintman_process paint.cel cleared.cel vector-clear --layer 0 --plane 1
build/macos-arm64/paintman_process paint.cel spatial-clear.cel vector-clear --vector-app-flags 513 --selection 0 0 16 16 --layer 0 --plane 1
build/macos-arm64/paintman_process paint.cel pure-clear.cel vector-clear --vector-app-flags 256
build/macos-arm64/paintman_process line.cel gray-line.cel vector-change-gray --color64 123456789abcdef0 --vector-app-flags 512
build/macos-arm64/paintman_process paint.cel brushed.cel vector-brush-stroke --color64 ffff00000000ffff --pattern 0 --interval 100 --pen-px 4 --brush-sample 8 8 1 --brush-sample 40 8 1
build/macos-arm64/paintman_process - bfil.pff consecutive-fill-prefs --fill-row ffff00000000ffff 20 30 1 --fill-family 1
build/macos-arm64/paintman_process input.cel filled.cel consecutive-fill --prefs bfil.pff --color-margin 0 --include-fill 0

# Create a BatchSet directory with an explicit ordered file list and BFIL item.
build/macos-arm64/paintman_process - batch-set batch-set-prefs \
  --batch-input frame-01.cel --batch-input frame-02.dga \
  --fill-row ffff00000000ffff 20 30 1 --fill-family 1

# Number recursively discovered files into one flat output namespace.
build/macos-arm64/paintman_process - batch-numbered batch-set-prefs \
  --batch-folder scan-A --batch-folder scan-B --batch-output numbered-output \
  --batch-prefix A --batch-number 7 --batch-number-kind 0 --fill-family 1

# Run the first list; selected BFIL items save each completed input file in place.
build/macos-arm64/paintman_process batch-set - batch-set-run --batch-list 0
build/macos-arm64/paintman_process input.cel paint.png render --png16 --png-filter paeth
build/macos-arm64/paintman_process input.sxf exposure.sxf score-exposure --bank primary --layer 0 --frame 0 --count 1 --label A1
build/macos-arm64/paintman_process input.sxf copied.sxf score-copy
build/macos-arm64/paintman_process input.sxf inserted.sxf score-layer-insert --index 0 --name X
build/macos-arm64/paintman_process inserted.sxf deleted.sxf score-layer-delete --layer 0
build/macos-arm64/paintman_process input.sxf frames-inserted.sxf score-frame-insert --index 1 --count 2 --adjust-motion 1
build/macos-arm64/paintman_process frames-inserted.sxf frames-deleted.sxf score-frame-delete --index -1 --count 1 --adjust-motion 1
build/macos-arm64/paintman_process template.sxf new-score.sxf score-new --frames 24 --layers 6 --add-bg 1
build/macos-arm64/paintman_process new-score.sxf general.sxf score-general --fps 24 --scene-number 1 --cut-number 2 --page 17 --frames 48 --layers 8
build/macos-arm64/paintman_process input.cel ellipse.cel shape-ellipse --center-raw 1024 768 --radii-raw 512 256 --angle 0 --pen-px 5 --color64 ffff00000000ffff
build/macos-arm64/paintman_process input.cel typed-shape.cel shape --shape-type 1 --center-raw 1024 768 --radii-raw 512 256 --prefs shape.pff --units px
build/macos-arm64/paintman_process input.cel rectangle.cel shape-rectangle --center-raw 192 192 --radii-raw 128 128 --angle 0 --pen-px 5
build/macos-arm64/paintman_process input.cel polygon.cel shape-polygon --polygon-points 16 --center-raw 192 192 --radii-raw 128 128 --angle 0 --pen-px 5
build/macos-arm64/paintman_process input.cel filled.cel shape-rectangle --center-raw 192 192 --radii-raw 128 128 --angle 0 --pen-px 5 --create-fill 1 --create-line 0 --fill-color64 ffff000000000000
build/macos-arm64/paintman_process input.cel path.cel polyline --point-raw 32 32 --point-raw 320 32 --point-raw 320 320 --close-shape 1 --pen-px 5
build/macos-arm64/paintman_process shape.pff shape-next.pff shape-prefs --pen-mm 0.5
build/macos-arm64/paintman_process input.cel curved.cel polyline --point-raw 32 32 --point-raw 192 32 --point-raw 320 160 --curve 1 --prefs polyline.pff --units px
build/macos-arm64/paintman_process exposure.sxf direction.sxf score-direction --text "Camera: 1 -> 2" --mode 2
build/macos-arm64/paintman_process direction.sxf renamed.sxf score-name --layer 0 --name BG
```

For `render`, the host follows the normal RETAS still-image export policy: it
excludes selection and shadow-designation helper layers and renders binary and
gradation paint families as visible at full owner opacity. `--png16` requests a
64-bit compositor even from a 32-bit document. `airbrush-samples` accepts
repeated document-coordinate clicks; moves do not add samples, and fewer than
two points or a zero radius produce no effect. Score command indices start at
zero; label/direction CLI strings are ASCII-only, while core Score APIs accept encoded native
byte strings. Sound paths use an explicit ACP policy. Lane indices follow native storage order: 0 key animation,
1 inbetween, 2 voice, 3 sound, 4 camera, 5 direction, 6 info.

The current ABEF admission gate covers marked, visible, normal, same-DPI 32/64-bit rasters. This is a core subset, not a complete native query-gate claim; ABEF remains unselectable and the tool count stays 25/34. SXF core preserves its seven native sections and supports exposure, restricted layer-name/order, paired layer insertion/deletion, bounded frame insertion/deletion, direction, lane visibility, history, atomic save, headless New from an input General template, same-dimension General metadata updates and guarded frame/layer dimension changes on an existing Score. Independent structural commands have no PaintMan UI route; Score New/Open/Save and exposure editing use the file workflow UI. `score-new` can override frame/layer counts using the input General template. Score New/default behavior is described in the [File Workflow Contract](file-workflow-contract.md); headless CutFolder creation/association and Score MotionCheck are available through the [Score Workflow Contract](score-workflow-contract.md); PCM playback, explicit ACP paths, global Play/Stop and the optional device adapter follow the [Score Sound Playback Contract](score-sound-playback-contract.md); device execution remains unverified. A bounded `score-tsf` headless operation writes a TSF 5600 scaffold from Derived exposures and selected General fields; it is not the native CutFolder sidecar workflow or a full Score conversion. See [TSF 5600 Contract](tsf-contract.md) for its byte layout and limits. Typed FF07 support covers five Motion types and the second Pencil collection; preserving reads/writes remain available for opaque records that fail semantic projection.

The vector document path renders Line, Vert-Line, and Temp owners from connected stored chains, Ruler and Shape owners, and Paint/Select owners with Faces and Line siblings, in normal 32/64-bit contexts at matching DPI with 100% owner opacity and mode 1; a Paint `0x22100001` child may also use opacity mode 4, and its saved Faces draw with their stored colors. When native point routing emits no points, an analytic whole-block fallback covers the bounded profiles. Document and CLI checks use constructed CEL archives and verify that native vector bytes remain unchanged by rendering; derived pixels do not populate `Plane::raster`. Owners outside the certified profile, sparse texture images, malformed ownership, and unsupported metadata keep the saved preview, and production image export refuses an incomplete document. Native auxiliary-mask mapping and caller runtime pixel goldens remain unverified. See the [Vector Paint Contract](vector-paint-contract.md) and the [Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md).

`paintman_process` provides `render`, `airbrush-effect`, `airbrush-samples`,
`line`, `curve`, `line-prefs`, `shape`, `shape-ellipse`, `shape-rectangle`,
`shape-polygon`, `shape-prefs`, `polyline-prefs`, `polyline`, `gradation`, `gradation-prefs`, `line-width`, `joint-line`, `line-color`, `line-smooth`, `line-smooth-command`, `line-smooth-prefs`, `node-flags`, `vector-fill`, `vector-change-gray`, `vector-clear`, `vector-brush-stroke`, `vector-erase-point`, `vector-erase-whole`, `vector-erase-trim`, `vector-erase-stroke`, `consecutive-fill`, `consecutive-fill-prefs`, `batch-set-prefs`, `batch-set-copy`, `batch-set-run`, and the `score-*` operations, including `score-copy`, `score-new`,
`score-general`, `score-layer-insert`, `score-layer-delete`, `score-frame-insert` and `score-frame-delete`. `score-copy` takes an SXF
input and output path with no extra options; it copies native numbering into
enabled derived exposure rows while preserving primary rows. It records one
history step and marks the document dirty even if the derived bytes already
match. `score-new` uses the input file's General as a template and writes a fresh SXF;
optional frame/layer counts and a `-BG` layer can be supplied. `score-general`
updates FPS, scene/cut number prefixes, frame display, guide line and page while
preserving each raw scene/cut suffix. `score-layer-insert` adds a paired primary/derived row at a gap (`--index -1` appends; `0..N` selects a gap), and `score-layer-delete` removes the pair at `--layer index`. A new row uses field 1, stride 10 and empty cells; existing rows and unrelated SXF sections remain intact. The CLI accepts ASCII layer names and strictly validates options and indices before saving. `score-frame-insert` and `score-frame-delete` accept `--index`, positive `--count`, and optional `--adjust-motion 0|1` (default 0). Index `-1` appends inserted frames or removes the final capped slice; inserted zero records enter both cell banks and voice. The native 4..6000 frame limits cap the actual count. Frame insertion preserves opaque FF07 bytes; unadjusted frame deletion requires typed FF07 projection and adjusts only FIRST Motion anchors, leaving SECOND Pencil records unchanged. Opt-in Motion adjustment is available through the three-argument core overload and CLI flag; it uses the raw int32 request for anchor arithmetic, keeps the legacy two-argument overload behavior, and records anchor plus frame edits as one history operation. The [resource contract](resource-accounting-contract.md) covers storage accounting. A nonempty sound binding remains subject to the output-folder save guard.
`shape` and the explicit `shape-ellipse`, `shape-rectangle` and `shape-polygon` commands render fill, outline, or fill followed by outline into new CEL files. The generic command uses `ShapeType` from preferences or `--shape-type`; explicit shape commands select their named type. Geometry uses an owner-local center/radii packet in 1/16-pixel units. Polygon count is stored/defaulted by the generic command, validated in the 3..100000 range, and can be overridden with `--polygon-points`; `shape-polygon` requires that option when no `--prefs` file supplies it. Rectangle and polygon retain separate native endpoint profiles, including curved kind-2 corners; `shape_outline_geometry()` remains ellipse-only. The profile renderer supports native curved kind-2 endpoint profiles, including a 16-point polygonal ellipse and anisotropic four-point line cases in 32/64-bit fill or combined fill/outline paths. Rectangle/polygon outlines reject collapsed integerized edges and out-of-domain geometry; the fixed thin ellipse path retains its original eight quadratic models, including collapsed spans. For fixed uniform Hraw below 16 (full width below 2 pixels), SHAP uses the native same-DPI integer-mask path and overwrites covered pixels: 32-bit ink comes from high bytes and 64-bit ink keeps full words. Effective alpha zero skips missing tiles and applies whole-physical-tile alpha-only Optimize inside the clip. The generic AA2 path remains for Hraw at least 16. In thin mode, endpoint-profile records expand native bounds but do not draw profile curves; variable-width and scaled-DPI profiles are not covered. The legacy `shape_outline_geometry()` adapter retains its earlier positive-span AA2 contract. Type 0/2 renderer bounds include endpoint profile points, while the no-point whole-block analytic predicate still uses the stored span geometry. Ellipse positive-length spans with endpoint-aliasing controls use native linear fallback and its bounds-only source path. Set `--create-fill 1 --create-line 0|1 --fill-color64 HEX` to enable fill; a color alone does not enable it. Fill uses frozen runtime Color64 to overwrite covered pixels, including transparent colors, then optionally uses the thin direct-write path or blends the AA2 outline. With a selection, the combined operation first tests the raw face-model bounds; a bounds miss exits before either outline path. Active-plane material projection applies the source-derived depth-1 white-RGB alpha clear to enabled line and fill colors; this does not admit depth-1 raster editing. A committed operation publishes one atomic document history step. The thin path treats tile presence or full tile-byte changes as performed work, so it can record history and mark the document dirty with `changed_pixels == 0`; a no-op ordinary AA2 path creates no history. These headless paths do not add UI routes or selectable PaintMan tools. `polyline` takes repeated owner-local `--point-raw x y` pairs in 1/16-pixel units. Its Curve producer builds a signed-midpoint quadratic chain, normalizes and partitions it into ordered shared-vertex Models, and supplies transient endpoint profiles. For fixed half-width Hraw below 16 (full width below 2 pixels), the outline uses the integer-mask direct-write path; Hraw at least 16 uses the 2x AA renderer and Blend. Fill-only forces closure and builds this stateless core operation with a fresh H=0 source graph, ignoring dormant pen width; combined fill uses the actual-width source graph. A reused native tool may retain an earlier E4 width because FillOnly does not read that field; this core does not model that cross-operation state. The bounded fill adapter accepts one certified simple loop without holes; an open or pruned-empty contour skips fill while allowing the outline to continue. `--create-fill 1` enables fill; a fill color alone does not. `--close-shape 1` requests runtime closure, while the straight contour also retains the coordinate-equal endpoint seam when its flag is off. Escape removes the last point, Enter commits one history item, and near-start finish forces closure within 8 pixels after two stored points without appending the probe. Magnet, angle lock, scaled-DPI mapping, pointer/view lowering and the PLLN UI route remain unsupported. See the [Polyline Core Contract](polyline-contract.md) for widths, admission limits, selection, cancellation and history behavior. `shape-prefs` and `polyline-prefs` manage separate bare-key settings owners, while `line-prefs` manages the shared 12-field LINE/CURV provider. `--prefs` loads the matching file before explicit command-line overrides, and `--units px|mm` selects the active width field. The LINE/CURV provider does not persist current color; the session projects it from the selected target. Its raw-coordinate and material contract is in [LINE/CURV Core Contract](line-curve-contract.md). The PFF codec format, width-mismatch behavior and native lifecycle limits are described in the [feature plan](paintman-feature-plan.md). The checks cover source-derived contracts and
native-file behavior, not original PaintMan byte/pixel parity. No UI interaction
tests were run.
