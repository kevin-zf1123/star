# Lines, curves and shapes

[简体中文](../zh/reference/drawing-tools.zh.md) · [Documentation](../README.md)

Choose **Shapes** in STAR to draw a straight line, bend a curve, place a polyline or drag out a rectangle. Select the destination plane first. For repeatable edits on a CEL or DGA file, use the [drawing commands](../../src/cli/process.cpp) in `paintman_process`. See [Raster strokes](raster-strokes.md) for freehand tools and [Fill and gradients](fill-and-gradients.md) for coloring an existing area.

## Place and finish a path

| Tool | Canvas input | Result |
| --- | --- | --- |
| Line | Drag from the start to the end | One straight segment |
| Curve with point input | Drag the chord or tap its endpoints, then position the control point | A quadratic curve. Finishing with just two points makes a line. |
| Polyline with point input | Tap successive corners. Double-tap the last point or choose **Finish path**. | An open path. After three points, tap the first point or choose **Close** to connect the ends. |
| Shape | Drag opposite corners | A rectangle whose center is the midpoint of the drag |

Right-click during point entry to drop the last point. With one point left, this cancels the path. When a polyline preset enables point editing, drag an interior point to move it or tap it to delete it. On straight spans you can also insert a point by pressing the segment. The [point editor](../../src/studio/app/point_input.cpp) keeps construction points in document coordinates and discards them if the drawing, selection or destination changes.

Choose the input and output separately in the [tool palette](../../src/studio/app/tool_orbs.cpp). For example, pair **Quadratic curve** with **Raster brush** to draw a three-point curve. **Direct drawing** works on visible, unlocked drawing and correction planes, both raster and vector. The selected output determines which tool draws the stroke.

On a single-ink raster, the stroke changes coverage in the plane’s own color. Pixel pens snap to drawing pixels even when the plane stores several samples per pixel. On a vector line plane, strokes remain editable. The [path renderer](../../src/tools/process_geometry.cpp) uses native geometry where supported and sends the same path to a figure brush for other writable rasters. The drawing stays on the selected plane and respects the selection.

## Coordinates, ink and width

The geometry APIs take coordinates relative to the layer that owns the plane. Subtract the layer origin in document pixels, then multiply by 16. A point at `(28, 18)` on a layer starting at `(20, 10)` becomes `(128, 128)`. Line and Curve accept fractional raw coordinates. Polyline vertices, shape centers and radii use integers. A shape angle is in degrees.

The CLI reads `--prefs` first, then applies explicit options. `--pen-px` and `--pen-mm` select independent width values. `--units px` or `--units mm` selects a stored value. Color64 hex is `AAAABBBBGGGGRRRR`, so `ffff00000000ffff` is opaque red. The low word holds red. For shape and polyline calls, [project the stored colors](../../include/retas/tool_preferences.hpp) for the destination before constructing a raster session. Line and Curve take the current color separately.

| Settings | Defaults and interpretation |
| --- | --- |
| [LineToolSettings](../../include/retas/line_tool_preferences.hpp) | Line and Curve share 5 px or 0.5 mm. Inlet and outlet tapers start disabled and each stores 50 px or 5 mm. `pattern_rect` requests a square tip. |
| [PolylineToolSettings](../../include/retas/polyline_tool.hpp) | Straight, open, black outline. `curve` fits quadratic spans and `close_shape` connects the ends. `create_fill` enables a separate color pass. |
| [ShapeToolSettings](../../include/retas/shape_tool.hpp) | `shape_type` 0, 1 and 2 select rectangle, ellipse and polygon. A polygon defaults to five vertices and needs at least three. The default is a black outline with fill off. |
| [ShapeGeometryPacket](../../include/retas/shape_tool.hpp) | Supply the resolved center, two radii and angle. The caller applies aspect, start-from-center and rotation constraints when constructing this packet. |

The raw Line, Curve and Polyline sessions require the caller to resolve snapping and angle constraints first and clear `magnet_on` and `angle_lock`. Editing preferences alone leaves drawing history untouched. The `line-prefs`, `polyline-prefs` and `shape-prefs` commands write the corresponding PFF fields.

The raw half-width is $H=8w_{\rm px}$ or $H=8\,\mathrm{dpi}\,w_{\rm mm}/25.4$, stored as a float. A 5 px stroke has $H=40$. The [line material builder](../../src/tools/line_curve_tool.cpp) accepts 0 through 65,536 raw units. A polyline outline requires a positive width. Taper lengths use the full pixel scale of 16. When their sum reaches the path length, the [curve builder](../../src/vector/geometry/vector_curve_path_builder.cpp) scales both to fit and uses sine samples to vary the width.

## How geometry becomes artwork

A quadratic with endpoints $A,E$ and control $C$ follows

$$
B(t)=(1-t)^2 A+2(1-t)tC+t^2 E,\qquad 0\le t\le1.
$$

The control pulls the arc toward it. For `curve` the CLI takes this point directly. A curved polyline instead uses adjacent midpoints as joins and the intervening input vertices as controls. The builder splits turns of at least 30 degrees at the midpoint. If the chord of either half is shorter than 8 raw units, it keeps one span with a midpoint control. A subsequent pass removes spans with squared chord at most 16. At a join angle below $\min(177,150+H/16)$ degrees, the builder starts a new group of spans. A closed two-point curved polyline produces no spans.

For a round Line or Curve, if both endpoint coordinates fall strictly inside the start coordinates plus or minus $10^{-8}$ raw units, the builder adds one raw unit to the end X before truncating toward zero. At large magnitudes the two floating-point bounds can coincide.

On an ordinary visible, marked 32- or 64-bit raster, use normal mode and matching document, layer and plane DPI. The [line renderer](../../src/vector/render/vector_integer_render.cpp) places integer circles along the path and overwrites covered pixels, with a minimum diameter of one pixel. The [square tip](../../src/tools/line_curve_square_mask.cpp) truncates points to pixels, extends right and down and omits tapering. On supported 8× one-bit detail planes, Line and Curve write fine-grid bits while testing the selection at document resolution.

[Polyline](../../src/tools/polyline_tool.cpp) and [Shape](../../src/tools/shape_tool.cpp) paint the fill first, then the outline. When $H<16$, the outline uses an integer mask and direct copy. At or above that threshold it uses a 2× surface and blends over the fill. Solid fills retain the high byte of each channel at depth 32 and the full word at depth 64.

A fill-only polyline closes automatically and ignores pen width. With both passes enabled, close the contour explicitly to obtain an interior. A valid open contour still draws its outline. The [raster fill builder](../../src/vector/geometry/vector_path_fill_builder.cpp) accepts one simple loop and rejects crossings, overlaps and ambiguous contacts before either pass is published. A selection-bounds miss skips the polyline fill pass, but skips both passes for a combined shape.

On [vector targets](vector-paths.md), a Vert-Line or pure-Line child stores editable line geometry. A Paint child can store regions and colored faces for shape and polyline fills and outlines. For a selected line use `FrozenVectorLineSelection`. For a selected Paint region use `FrozenVectorToolSelection`. A vector edit can change the saved geometry while `changed_pixels` stays zero.

## Session lifetime and undo

Keep the `Document` alive throughout a session. [LineCurveToolSession](../../include/retas/line_curve_tool.hpp) captures the target, selection, material and units. Call `begin_raw`, optionally `update_endpoint_raw`, then `release_endpoint_raw`. A line finishes there. For a quadratic, use `update_control_raw` to preview and `commit_control_raw` to finish.

For `PolylineToolSession`, call `append_raw_point` for each vertex, then `finish`. Consecutive duplicate points collapse. `escape` removes one point or cancels at one or fewer. The core helper `finish_near_start` can close after two stored points when the probe differs from the last and lies within 128 raw units of the first. STAR uses a screen-space tap tolerance for its own close gesture.

The `apply_line_curve`, `apply_polyline` and `apply_shape` functions edit `DocumentData` directly. Sessions recheck the captured target and publish at most one undo step. Cancellation or stale input discards the draft. On a raster, transparent ink can release a whole empty tile even when no visible pixel changes. Check storage and history alongside pixel counts.

## Try a closed outline and fill

From the repository root, use the [blank CEL](../../tests/fixtures/blank_001.cel) and put each result in a temporary directory. The line runs from pixel `(8, 8)` to `(40, 8)`. The curve shares those endpoints. The third command adds a red triangle below them.

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" tests/fixtures/blank_001.cel "$out/line.cel" line \
  --start-raw 128 128 --end-raw 640 128 --pen-px 5 --color64 ffff000000000000
"$p" "$out/line.cel" "$out/curve.cel" curve \
  --start-raw 128 128 --control-raw 384 640 --end-raw 640 128 --pen-px 3
"$p" "$out/curve.cel" "$out/triangle.cel" polyline \
  --point-raw 128 800 --point-raw 640 800 --point-raw 384 1280 \
  --create-line 1 --close-shape 1 --create-fill 1 --fill-color64 ffff00000000ffff
```

The [line tests](../../tests/line_curve_tool_contracts.cpp) cover detail planes and selection clipping. The [polyline tests](../../tests/polyline_tool_contracts.cpp) and [fill geometry tests](../../tests/vector_path_fill_builder_contracts.cpp) cover closure, clipping and rejected contours. The [STAR processing tests](../../tests/studio/processing.cpp) exercise the drawing routes.

## Sampling, correction and movement

The [eyedropper](../../src/studio/app/view_tools.cpp) samples a point or area from its configured source. For raw plane colors, [sample_spuit_planes](../../include/retas/spuit.hpp) accepts a document point and a selected or topmost plane source. A vector face can own a white or zero-alpha sample. Sampling leaves artwork unchanged.

Use the correction tools for joining ends, smoothing, changing width or pushing strokes. The [range input adapter](../../src/studio/app/drawing_tools.cpp) converts a swept gesture to coverage in the destination grid. The core also provides [raster line color](../../src/tools/line_color.cpp), [width](../../src/tools/line_volume.cpp) and [joint repair](../../src/tools/joint_line.cpp). A change of plane DPI affects each operation differently. Width changes scale the radius and work area, while higher-resolution joint repair traces contours before drawing connectors.

For a soft edge, [Blur](../../src/filters/filter_tools.cpp) reads neighboring pixels even outside the output mask. The range tool processes the current and marked visible planes and writes color at depths 32 and 64. Use [Dust](filter-dust.md) to remove isolated ink or fill small holes on marked planes.

Use Hand, Zoom or Rotate to change the view. Use Move for artwork. The [canvas](../../src/studio/app/canvas.cpp) maps input through the current view. The separate [NativeViewport](../../include/retas/viewport.hpp) represents rotation and flips on a 4096-unit scale. [move_layer_targets](../../include/retas/layer_move.hpp) prepares eligible selected layers together and includes the document's temporary pair when moving the current root. These temporary layers stay outside the CEL artwork. See the [sampling](../../tests/spuit_contracts.cpp), [movement](../../tests/layer_move_contracts.cpp) and [viewport](../../tests/viewport_contracts.cpp) cases.
