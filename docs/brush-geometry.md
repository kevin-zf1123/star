# Brush geometry and editable delivery

[中文](zh/brush-geometry.zh.md) · [Studio guide](studio.md) · [Stylos pen](stylos-vector-pen.md) · [Canonical save](reference/vector-paths.md#save-and-reopen)

STAR stores editable geometry and rendered appearance separately. Choose the Stylos pen for native line work or a material subtool for textured strokes. Both appear in the same tool group.

## Data and ownership

```cpp
#include <retas/brush/csp_path.hpp>
#include <retas/brush/dga.hpp>

void inspect(const retas::Layer& owner, std::size_t plane) {
    auto lines = retas::brush::drawing_strokes(owner, plane);
    for (const auto& line : lines) {
        for (const auto& span : line.spans) {
            // Source endpoints, control coordinates and width nodes are values.
            (void)span;
        }
    }
}
```

[The native projection](../src/vector/geometry/dga_strokes.cpp) reads an ordinary drawing or correction child. It resolves sparse line, model, subcurve, vertex and width identities by ID. Each span retains its original endpoint order, selector, quadratic control point and ordered width keys. The first and last width parameters use their native load values. A singleton receives the final value 1. The result owns copies for inspection. Mutating it cannot edit the source layer.

The [inspection panel](../src/studio/app/inspection.cpp) uses `nearest_span` in the owner grid. Linear spans ignore their inactive control. For quadratics the solver splits the squared distance derivative at its turning points and compares the minima with both endpoints. A tie follows the original plane order. Width keys follow the stored parameter direction. Fixed-width spans ignore any retained scale data. Line push and eraser keep their own native hit rules.

The [point editor](../src/tools/vector/point_edit.cpp) acts on ordinary and material strokes. Moving a shared endpoint updates its incident spans. Insertion and splitting transfer width and material keys. An edit that would detach a shared vertex from an unrelated line is rejected. The history transaction restores both the graph and the material.

The desktop binds a [gesture](../src/studio/project/gesture.cpp) to one drawing, layer, plane and selection. The pen, line push, line width and eraser reuse the native tool transactions. On vector history replay the receiving child applies its own color to the affected line list. Reopening reconstructs the allocator's high-water marks from active IDs. A comparison must check the specified replay color and load normalization independently from the curve coordinates.

The desktop dispatches a physical press to Begin and then Move at the same position for both the pen and vector eraser. A drag raises zero mapped pressure to 1/256. A tablet release sends its original mapped value before Up. Held previews and commits use the same input profile. The macOS desktop selects the Mac i386 arithmetic path. Other desktops use Win32. Tests compare synthetic contacts with explicit callbacks. Physical device polling and operating system event coalescing need separate verification.

## Change what a subtool does

The [tool registry](../src/tools/process.cpp) separates the input gesture, output operation and any region processing. For example, a lasso can select a region, fill it directly or identify closed areas in the circled artwork. The [input profile](../src/studio/app/input.cpp) keeps the slot ID and tool group when the artist changes the operation. Shortcuts, held modifiers and pinned tools refer to that slot. Returning to an output restores its own options. If a gesture cannot supply a required seed or path, the inspector chooses a compatible input and reports the change.

An imported tool keeps its registered form. In **Tool properties**, choose **Restore original input and output** to return to that combination. A material brush bound to another tool supplies the tip. Resizing it in that tool changes a local override. **Use original brush size** resumes following the preset. Changing the active brush elsewhere leaves the binding intact.

[Point placement](../src/studio/app/point_input.cpp) keeps anchors in document coordinates until confirmation. A change of drawing, plane or selection discards the unfinished path. The stroke queue receives the finished path and interpolated pressure and pen pose. Control handles follow the order of the curve. Timing follows the two endpoints so placing the handles later cannot send the pen backward in time.

For a figure on an unselected editable vector plane, the [geometry builder](../src/tools/process_geometry.cpp) writes a quadratic directly on the 1/16 pixel grid. It approximates a cubic with a chain of quadratics through the endpoints and midpoint of each interval. If the cubic coefficient is D, the maximum deviation before quantization is bounded by ‖D‖ / (12√3 n³) for n equal intervals. The builder reserves √2 / 32 pixel for rounding within a 0.1 pixel budget. Coincident grid endpoints and selection clipping use the sampled outline path. Material strokes use the selected brush engine.

## Material brushes

Use **Brush manager** to edit a subtool, register a copy or import a library. Choose **Import brush** or drop one or more `.sut` files into the editor. The [SUT reader](../src/io/brush/sut.cpp) reads the active variant, dynamics, dual brush and [embedded materials](../src/io/brush/sut_material.cpp) on a background worker. Reimporting a subtool creates a new identity and leaves earlier shortcut destinations and uncommitted edits intact.

The reader keeps the original input gesture for drawing and eraser tips. Selecting a different gesture in the app only changes that slot. The brush library stores the registered gesture. The local input profile stores later edits and the settings of the other outputs.

Some embedded materials contain both a preview and a larger image. A page can align at both 1 KiB and 4 KiB. The readers check which page size places the final cell at the page boundary, including the link to overflow pages. They choose the largest nonempty raster within that layout. Missing referenced material fails the import. An empty list of image links is a separate case.

**SUT · Multiply to Normal** is on by default. Turn it off before importing to keep Multiply. Other blend modes retain their source value. The option does not change brushes already registered or the source file.

A dropped SUT supplies its own tip and texture assets. STAR reads its embedded data without following file paths from the archive. **Import from CLIP STUDIO PAINT** separately reads the [installed catalog](../src/io/brush/sut_catalog.cpp) and resolves the chosen tool's local materials. The [private library converter](../tools/brushes/import_csp.py) and the desktop importer use the same [field mapping](../resources/studio/brush-import.json). An enabled but empty tip list produces a warning and a procedural tip.

The [SUT writer](../src/io/brush/sut_write.cpp) keeps the current variant and its registered defaults separate. It preserves fields it does not edit and includes available tip and texture resources. The [operation mapping](../src/io/brush/sut_operations.cpp) uses the input, output and range together. A lasso can select an area, fill a region or define the boundary for a different operation.

[Pressure evaluation](../src/tools/brush/response.cpp) folds constant response curves into the channel. Unit factors skip the multiplication. The size lookup combines device calibration and brush pressure at the 4,097 calibration samples. Between samples the engine evaluates the brush curve at the interpolated device pressure. This preserves nonlinear controls. Tilt, direction, speed and random variation still use the current sample.

**Rebuild tip cache** prepares coverage for several scales, angles and aspect ratios. Choose **Apply** to save the prepared entries with the brush. **Clear cache** removes them. The [cache](../src/tools/brush/tip_cache.cpp) keys coverage by the actual transform, sampling origin, tip, antialiasing and flow. A colour tip keeps its gray or RGB values before applying the current foreground and secondary colours. Ribbons, oversized entries and cache misses use direct sampling. Entries have an 8 MiB limit, with 16 MiB per tip cache and 64 MiB shared by the process. A cached mask contains no paper, selection or underlying artwork.

**Use tip colors** is available for grayscale and RGB tips. On a colour raster, black in a grayscale tip uses the main ink and white uses the secondary ink. An RGB stamp keeps the material colours. Alpha remains independent. Switching the option off uses the tip's darkness to control coverage. A vector or single-ink plane keeps its line colour. Brushes that pick up wet paint use the tip's alpha with the mixed pigment. Paper texture always controls coverage.

| Stage | Behaviour |
| --- | --- |
| [Input](../src/tools/brush/input_filter.cpp) | Speed-sensitive stabilization uses the distance between packets or the recent direction and speed of a tablet stroke. Velocity curves use the pen-down scale. With a valid device clock they can also account for elapsed time. |
| [Path](../src/tools/brush/csp_path.cpp) | The sampler limits distant neighbours and evaluates two quadratic pieces per spline interval. It carries distance to the next dab across joins. Device packets, knots and dabs can have different counts. |
| [Correction](../src/tools/brush/revision.cpp) | Corner sharpening limits the influence of knots beyond a turn. Optional post-correction simplifies the stroke once on release. Speed and display scale can change the fit. The Bézier option fits quadratics and transfers pressure landmarks to the new path. |
| [Endpoint controls](../src/tools/brush/taper.cpp) | Choose fixed lengths, fractions of the completed line, or fade. Enable targets separately. Vector size changes become native width nodes. An endpoint defined as a fraction of the entire path can change as the stroke grows. |
| [Coverage](../src/tools/brush/plot.cpp) | The engine stores Q15 coverage on 256 × 256 tiles. It resolves material order, mirrors, pressure and tilt before applying the selection and paper texture. |
| [Ink](../src/tools/brush/mixing.cpp) | The brush samples the covered footprint before depositing pigment. Blend carries a reference colour along the path. Bleed filters nearby colours using their alpha. Glaze changes the pigment ratio. Perceptual mode uses a quantized LMS transform with five brightness settings. |
| [Spray and colour](../src/tools/brush/scatter.cpp) | A stroke stores both drawing colours and a random seed. Each particle has a position and its own tip controls. Explicit point patterns retain their ordering. |
| [Ribbon](../src/tools/brush/ribbon.cpp) and continuous painting | A ribbon maps the tip along joined strips. Stationary sprays record timed deposits separately from device packets. |
| [Second tip and edges](../src/tools/brush/effects.cpp) | Dual brushes share a path and keep separate spacing and coverage. Combine coverage alone or apply the second brush to RGB. Watercolour edges use a separate mode. Applying an edge on release intentionally changes the result at pen-up. |

The [attachment writer](../src/io/brush/archive.cpp) stores input, geometry bindings and material data in `.ink.msgpack` next to the drawing. A STAR archive includes these attachments. Version 4 records the material sampler per stroke. Version 5 also carries stationary timer events and ribbon settings. Version 6 records the input device and canvas scale for strokes that need them. A vector key can carry a measured speed. Several packets that map to one DGA coordinate share an endpoint, including its accumulated spray events. Older attachments retain their original sampling rules. A drawing can contain earlier stroke samplers alongside new ones. Changing the current preset does not modify existing strokes. Assigning a new brush to an existing vector line updates its material sampler and preserves its path, widths and line colour.

A library with grayscale or RGB tips uses version 2. The corresponding drawing attachment uses at least version 7. Each such image includes a separately compressed colour plane with one or three bytes per pixel. The attachment records whether the drawing used a fixed ink. Earlier readers can still open the native drawing, but need a newer STAR to edit these tip materials. An old preset that only stores a coverage mask requires a fresh import to recover its original colours.

### Reference boundaries and erasure

**Snap & refer** controls guide snapping, attraction to the current vector layer and reference boundaries. A magnetic contact first looks for line endpoints, then the closest point on a line or quadratic. It tracks the captured line until the tip leaves the radius. Reacquisition uses a quarter of that radius. The screen distance stays constant as the canvas zoom changes.

With reference protection enabled, the brush [samples the marked layers](../src/tools/brush/reference.cpp) within each dab. Four-way connectivity and the colour tolerance determine which pixels belong to the seed under the centre of the tip. The current selection further limits the result. Crossing the reference changes the seed. A vector centreline can act as the boundary even on a thick stroke. Expansion can use a square, a disk or a front that stops before alpha decreases on the far side. The signed adjustment is limited to 256 drawing pixels after unit conversion.

Version 8 of the ink attachment stores the sampled reference tiles in the drawing plane's coordinates. Editing the reference later cannot change the saved stroke. Only the worker preparing a contact can request missing tiles. Releasing the pen discards the source scene and empty entries.

When a vector stroke has a key with opacity below one, version 9 stores one fraction per key in `pointOpacity`. Each value must be in the range 0 to 1. Missing arrays mean full opacity. Positions and widths stay in the DGA. If the line had no material, the first opacity edit adds its appearance to the attachment. Earlier readers can still open the drawing geometry.

In **Eraser**, a vector brush can remove the touched part, cut to crossings or remove a whole line. In intersection mode, visible peer layers can supply crossings even when locked. With no reliable intersection the entire line is removed. With a page-resolution selection and cross-layer intersection detection, a cut stops at the nearer of the next crossing and the selection boundary. A hole in the selection protects that interval. **Erase across editable layers** controls the write set separately. Raster brush erasure preserves the material's opacity on editable colour planes. Vector cuts use the swept centre and tip size. All affected planes share an undo step.

For a material eraser the [diameter response](../src/tools/brush/eraser_size.hpp) uses calibrated pressure, the brush curve, tilt and velocity. The indexed vector cutter interpolates this radius between packets. It tests a continuous disk sweep, so individual transparent holes in a textured tip do not become separate vector cuts. At drawing resolution, each connected portion of the selection limits the cut, including whole-line mode. Raster color planes receive the original material samples. On a mask, an erasing brush conceals without deleting color.

In **Brush manager**, choose the correction settings for the selected subtool. **Flick** limits how quickly pen pressure falls. On an unpressurized pointer it tapers a long stroke and keeps the peak pressure of a dot. Preview and commit use the same endpoint calculation. To preserve the shape you saw before release, leave post-correction off.

For vector drawings, the DGA retains editable paths and widths. A reader that ignores the attachment sees the native line representation. Export a PNG as well when the recipient needs the rendered texture and colour. On a stale binding STAR keeps the native drawing and reports the mismatch.

## Exact representation

An ordinary native coordinate is a signed integer in sixteenths of an owner pixel. `exact_centerline` admits a line or quadratic on that grid. For a cubic, degree reduction checks equality of the two possible quadratic controls before dividing their integer numerators. For a prepared spline, it evaluates the midpoint and both half-segment controls with integer weights. A nonintegral result rejects this direct mapping.

```cpp
#include <cstdint>

// p0 ... p3 are the coordinates of one axis in signed sixteenths.
bool reducible(std::int32_t p0, std::int32_t p1, std::int32_t p2, std::int32_t p3) {
    const auto first = 3LL * p1 - p0;
    const auto last = 3LL * p2 - p3;
    return first == last && first % 2 == 0 &&
           first / 2 >= INT32_MIN && first / 2 <= INT32_MAX;
}
```

`exact_half_width` checks whether eight times the full pixel width round-trips through a positive finite binary32 value. This check describes the storage field. Concrete tools and renderers impose their own supported domains. No generic pixel tolerance is used for either check.

### Liquify on short bends

[WarpedCurve](../src/tools/vector/warp_curve.cpp) estimates each control point on the storage grid. A control can round onto the chord beyond an endpoint. The two legs then point in opposite directions, leaving a zero tangent inside the curve. The fitter tests nearby integer controls against the same error bound and subdivides the interval when necessary. A control coinciding with an endpoint represents a straight segment. Live preview and release use the same acceptance rule.

## Limits and cost

[SUT tests](../tests/studio/sut.cpp) exercise sparse tiles with separate alpha, grayscale and BGRx planes. [Ink tests](../tests/studio/ink.cpp) check nontransparent colour averaging, crossing tile boundaries, preview versus commit, replay, mixtures and native reopening. [Geometry tests](../tests/studio/brush.cpp) check stored coordinates and sampler rules. Input checks include a paused contact, reversal, release at the current point, subpixel tablet motion and repeated timer deposits. They compare live and reopened pixels for the same input. These checks cover individual brush effects. Exact CSP pixel parity remains unverified. The classic edge uses a procedural grain pattern. Its [edge window](../src/tools/brush/edge_window.cpp) computes the peak coverage and the squared distance to transparent pixels in separate row and column passes. Tests compare these values to direct enumeration for every binary 3 × 3 pattern, graded coverage, clipped image edges and missing tiles. The CLIP importer uses saved images for references and can also reconstruct supported animation tracks and editable vector cels.

The [gesture tests](../tests/studio/gesture.cpp) check that the editable drawing survives an independent PNG export, control displacement, width changes, erasing, undo and DGA reopening. The [cut checker](../tests/studio/cut_check.cpp) compares the active plane's ordered geometry and effective width keys alongside full-page pre-background pixels. Large drawings require additional space for these comparisons. A rendered PNG cannot recover the editable controls or the input stream.
