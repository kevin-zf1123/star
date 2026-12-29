# Position drawings on the light table

[简体中文](../zh/reference/light-table.zh.md) · [Documentation](../README.md)

Open STAR's **Light table panel** and drag a film thumbnail into **Cel light table** to use it on the current drawing. Drop it into **Shared light table** to keep it available as you change drawings. The panel also offers **Add selected** and **Pin file**. Moving a reference changes the project's viewing settings. Its source drawing and the exposures stay intact.

## Arrange the sheets

On the drawing canvas, the eye, opacity and halftone controls on **Current cel** apply to that cel alone, including through an active camera. Other tracks keep their own settings. Playback and export use the original exposure. An enabled correction layer supplies the paper tint for both live strokes and the finished view. Hiding the correction paper reveals the timeline paper again.

Drag a row by its thumbnail to reorder it or move it between sections. The **Current cel** row marks the drawing surface. Put a local reference above it to cover the drawing or below it to show through the drawing. Adjust the working row's visibility, opacity or halftone to inspect lines without changing layer opacity. **Toggle light table** hides the references while retaining the registrations.

- **Selected cel opacity** changes one row. **Overall opacity** scales the registered rows together. A row at 60% and a table at 50% give 30% effective opacity. Colour, mono, halftone, tint and multiply are per-row choices.
- On an inbetween linked to the current exposure, **Add matching key drawing** registers the matching key once. **Follow key** updates the match as you navigate. Toggle it again to stop. The [panel](../../src/studio/app/light_table.cpp) reports missing or ambiguous matches. Moving a tracked row to the shared section makes it a fixed reference.
- **Clear all light tables in this project** clears shared and local registrations and stops following. **Undo clearing light tables** restores the saved lists, working positions and follow state while both the light table revision and the drawing mapping generation still match. A later registration can invalidate this recovery.

Add a drawing repeatedly to compare poses or use it on both sides of the current sheet. Each placement has a separate eye, transform, opacity, tint and multiply setting. To reposition it, drag its existing row. To remove just one copy, use that row's close button.

The [project model](../../src/studio/project/project.cpp) shares pixels by drawing ID. [`ReferenceKey`](../../include/retas/studio/project.hpp) adds the registration number. Keep the key returned by `row.key()` when changing, moving or removing a specific row. Looking up a drawing ID alone returns the first match. The local sheet cannot reference itself. A [`WorkingSheet`](../../include/retas/studio/project.hpp) counts the local rows above it. Visible local rows precede shared rows. A matching manual placement takes priority over an automatic follow request.

[Project metadata](../../src/studio/project/light_archive.cpp) records the light table under `lightTable`. Project drawings are resolved by file key on reopen. A pinned file travels as a frozen revision, without a link to the originating workstation. Temporary previews of onion skin and paging settings are excluded from the saved display values. The [session tests](../../tests/studio/session.cpp) reopen a project with new drawing IDs and compare its registrations and display settings.

The [CLIP adapter](../../src/studio/media/clip_light.cpp) reads and writes overall visibility and opacity on the canvas and stores each placement in `Layer.LightTableInfo`. Repeated references to the same pinned image share one embedded image. In an animation the root holds the shared table and the corresponding cel holds its local table. [CLIP tests](../../tests/studio/clip.cpp) check that a save preserves order, working sheet position and transforms, and that edits made during an asynchronous save remain pending.

## Move and align references

Arrow keys nudge only the chosen axis. From `(1.5, 0.5)`, Down gives `(1.5, 1)`. The next Down gives `(1.5, 2)`. Pointer movement stays continuous for references, video and image materials. Use a point on the nine-position grid to restore the original size, clear rotation and flips and place that point on its canvas counterpart.

Expand the panel controls and drag the angle or scale value sideways, or tap to enter a number. For exact placement, open a row's **Position, rotation and scale**, enter scale in percent, angle in degrees or X/Y in pixels and press Return. Check several references and edit one checked row to move them together. Editing an unchecked row changes that reference alone. While the light-table transform frame is active, its rim and the panel's angle and scale controls share the cross as their pivot. With the frame closed, the panel uses the transformed centre of the edited reference. An X/Y edit adds the same displacement to every target.

**Transform refs** opens a control frame in the visible workspace. Drag inside to translate and drag the rim to rotate. Enable **Scale on rim** to scale. Drag the cross or use **Frame only** to reposition the controls without moving the reference. [STAR updates reference positions as you drag](../../src/studio/app/free_transform.cpp). Closing the controls or losing pointer capture keeps the last placement. Reset clears position, rotation, scale, warp and both flips for the target group.

To align two keys, check the two drawings and choose **Align inbetween**. In four-point alignment, mark two distinct points on each drawing in the same order. For a halfway position, use `1/2`. If both landmarks on the second sheet are 12 pixels to the right and 8 down, the first sheet moves by (6, 4) and the second by (-6, -4). The [alignment dialog](../../src/studio/app/alignment.cpp) accepts fractions from 0 to 1 with denominator 1–10,000. It adds missing references to the cel when you apply the alignment.

The [solver](../../src/studio/render/alignment.cpp) expresses final placements in common physical units measured from each paper centre. Let `A` and `B` map the first and last originals to the light table. Matching points satisfy `A(x) = B(y)`, so the relative map is `T = B⁻¹ A`. Translating, turning or uniformly scaling both papers together leaves that relation unchanged. Four-point alignment derives `q = (d-c)/(b-a)` and `T(z) = qz + c - qa` from ordered landmark pairs `a,b` and `c,d`.

Write this similarity as `T(z) = qz + h`. At fraction `t`, the two placements are `T^t` and `T^(t-1)`. With `q = 1` a point moves in a straight line. Otherwise the fixed centre is `h/(1-q)`. Rotation alone traces a circular arc, scaling alone moves along a radius and combined rotation and uniform scaling trace a logarithmic spiral. The cross controls each manual gesture. Two ways of reaching the same placements give the same inbetween, regardless of the handle position. [Geometry tests](../../tests/studio/projection.cpp) check these paths and common transforms.

## Composite the STAR canvas

[`Reference::matrix()`](../../include/retas/studio/project.hpp) applies `warp` first, then the pose `(a*u - b*v + x, b*u + a*v + y)`. The scale is `hypot(a,b)` and the angle is `atan2(b,a)`. `Project::configure_references` checks that the registration keys are distinct and that every row, opacity, tint and inverse matrix is valid before changing the group. A live transform checks the project, active drawing and light table revision as it updates.

The [canvas](../../src/studio/app/canvas.cpp) borrows cached pixels through [`ReferenceView`](../../include/retas/studio/render.hpp). Keep those pixels alive through `layer_references`. The [compositor](../../src/studio/render/service.cpp) maps destination pixel centers back to the source and applies flips in source coordinates. A transformed reference uses bilinear sampling. High-quality reduction takes four bilinear samples per destination pixel. Underlays composite front to back. Sheets above the current drawing composite in reverse order. Multiply has a separate blend path. [Workbench tests](../../tests/studio/workbench.cpp) check unchanged pixels before, during and after a stroke over rotated references.

## Prepare a CEL source with the compatibility API

Use [`retas/light_table.hpp`](../../include/retas/light_table.hpp) to build a CPU reference from a decoded CEL. This helper prepares a document-sized source with platform fonts and 2× sampling for directly drawn vectors, then renders a region at 50% row opacity.

```cpp
#include <retas/light_table.hpp>

retas::PreviewImage reference_patch(const retas::DocumentData& data, retas::Rect region) {
    retas::LightTableRow row;
    row.id = 1;
    row.source = std::make_shared<const retas::Raster>(retas::prepare_light_table_source(
        data, retas::LightTableSourceMode::All, retas::LightTableTextFonts::Platform,
        retas::LightTableVectorQuality::AA2, {}));
    row.options.effective_opacity_percent = 50;
    retas::LightTableScene scene(std::span(&row, 1));
    return scene.render(region);
}
```

[`prepare_light_table_source`](../../src/canvas/light_table.cpp) uses a private document copy and a transparent-white 32-bit page. The short overload selects `None` and `Normal1`. Select `Platform` for private [text masks](text.md) and the vector paths below. `AA2` requires that explicit selection. Hidden, filtered and empty text do not initialize fonts. The source pass visits the complete visible stack, including layers below modes 2 and 4. It leaves out the paper background.

| Source mode | Visibility and direct copy |
| --- | --- |
| `All` | Use saved visibility. One counted visible layer with exactly one saved plane enables direct copy. Hidden planes count toward the plane total. [The count](../../src/canvas/preview.cpp) excludes Adjust, Frame, Ruler and other guide families. Shape counts. |
| `OnlyLine` | Select layers with bit `0x01000000` and planes with bit `0x00010000`, replacing saved visibility. The last matching layer controls direct copy if it has exactly one matching plane. |
| `OnlyPaint` | Use the same layer bit and plane bit `0x02000000`. Any matching layer with exactly one matching plane enables direct copy. |

Both filters fall back to `All` without a material layer. Layers with the material bit use 100% density. Direct copy preserves the resulting channels. Otherwise `light_table_straight` converts each partially transparent channel from white-backed RGB. It computes `r = 1.0 / A`, then `m = ((255 - C) * 255) * r`, then truncates `max(0, 255 - m)`. Keeping the binary64 reciprocal step gives 16 for channel 185 and alpha 75. Alpha 0 and 255 keep their channels.

## Match vector geometry and opacity

[Line, Vert-Line and Temp](../../tests/line_reference_dpi_contracts.cpp) and [Paint and Select](../../tests/paint_reference_dpi_contracts.cpp) redraw into a page-sized 32-bit raster even with a 64-bit owner. For owner DPI `Do` and page DPI `Dt`, set `S = (Do / Dt) * 16`, then `k = 1 / S`. Each raw sixteenth-pixel coordinate scales by `k`. The X translation is `(ownerX * 16) * k`, with the same rule for Y.

Gradient queries use global sample coordinates. At sampling factor `f`, compute `step = 1 / (f * k)` before taking `floor(sample * step)`. For 140/144 DPI at 1×, X = 18 queries 279. Replacing the reciprocal steps with multiplication by `S` gives 280. For nonzero layer offsets, texture mapping composes the inverse geometry scaled by a fixed 1/16 with the material inverse. [Quality tests](../../tests/light_table_quality_contracts.cpp) show another difference. Two overlapping lines on one plane can accumulate at 1×, while 2× lets the later line replace samples on that plane.

[Ruler and Shape](../../tests/vector_reference_cache_dpi_contracts.cpp) prepare stored caches at the owner's dimensions, depth and DPI. Unequal DPI skips transfer after preparation. At matching DPI, for byte density `D = legacy_rt_mul_div(255, percent, 100)` the normal alpha transfer is `(A8 * (D + 1)) >> 8` or `(A16 * (257 * D + 1)) >> 24` using a wide product. At 50%, the [depth cases](../../tests/vector_reference_cache_depth_contracts.cpp) give 63 for 32,768 and 64 for 128. [Owner mode 2](../../tests/vector_reference_opacity_contracts.cpp) forces opaque transfer locally. Row opacity still applies after source preparation. Hidden vector data and zero-density layers can still consume resources or fail validation.

## Sample CPU rows and caches

The [CPU scene](../../src/canvas/light_table.cpp) normalizes readable rasters to 32-bit BGRA. Supply rows frontmost first. Pass a previous scene to reuse normalized sources when the ID, geometry, depth, DPI, colour order and tile pointers still match. Serialize preparation with writes, then use copy-on-write raster mutators. Writes through retained mutable tile pointers bypass snapshot isolation.

`light_table_matrix` accepts 5–1,600% scale. For this API the transformed corners locate a rounded bounding rectangle. Each row reads the original raster at the destination coordinate minus the rectangle origin. A 3 × 2 source placed at (4, 3) at 200% has 6 × 4 bounds, but (7, 3) already falls outside its source pixels. `render_sparse` returns patches clipped to 256-pixel document tiles and accounts for all intersecting rows, including empty spans.

[`preview_reference_behind`](../../src/canvas/preview.cpp) uses effective row opacity on a 256 scale. Mono derives darkness from `255 - (R + 4*G + 2*B)/7` using integer division. Halftone adds the separately halved source and tint channels. With `see_through` off, mapped colours square the weight while ordinary colour uses it directly. The separate 64-bit row function tests the high byte of destination green, shifts source bytes left by eight and squares the weight in all colour modes when `see_through` is off. `light_table_cache_behind` advances by the cache's pixel size and stride even when depths differ. It rejects an unsafe physical span before returning a changed raster. The [CPU tests](../../tests/light_table_render_contracts.cpp) include explicit placement and mixed-depth samples.
