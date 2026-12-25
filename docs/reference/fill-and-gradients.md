# Fill and gradients

[简体中文](../zh/reference/fill-and-gradients.zh.md) · [Documentation](../README.md)

Use **Fill** (Bucket) in STAR to paint from a seed, **Gradient** to place a color transition, or **Consecutive fill** in the batch panel to repeat an ordered set of seeds. The [area fill presets](../../src/tools/process.cpp) also support a lasso, enclosed regions and cleanup of small gaps. Select the drawing and destination plane before choosing a reference source.

## Fill the selection without a seed

**Edit > Fill with current color** paints the selected part of the active plane. With no selection it paints the part that overlaps the page. The bucket in the selection bar calls the same command. An empty intersection changes nothing. The command keeps the selection and records one undo step if pixels change.

**Edit > Advanced fill** opens a draft. Choose the main color, sub color, transparent ink or an independent custom color. Set opacity and blend mode. Transparent ink erases. The dialog keeps the last confirmed settings during the session. Cancel leaves the drawing and the last settings alone.

| Control | How to use it |
| --- | --- |
| Target colors | With enclosed areas off, fill all pixels, transparent pixels, black pixels, white or transparent pixels, or the complement of any of the three specific targets. Tolerance controls how close a pixel must be to the target. |
| Fill enclosed areas only | Select closed color regions, clear holes, black regions, areas surrounded by the chosen color, or silhouettes. The silhouette options differ in how they handle ink that crosses the selection edge. |
| Close gaps | Close openings up to the chosen size inside the reference snapshot. The source artwork stays intact. Use the image border as a boundary if the canvas edge should close a region. |
| Area scaling | A negative value pulls the edge in. A positive value grows it with a square or round footprint, or stops at the darkest part of a line. A selection still limits the final write. |
| Multiple references | Choose all visible layers, reference layers, the checked set or the current folder and its children. Exclude drafts, text, balloons, the destination, paper and frames, or locked layers. A vector centerline can bound the fill even on a thick stroke. |
| Antialiasing | Keep partial coverage along a soft boundary. Opacity and selection coverage each apply once. |

For example, put a raster below the outline, mark the outline as a reference and select the intended area. Choose **Transparent areas only**, enable enclosed areas and use **Reference layers**. Exclude the destination. Start with a zero gap and raise it only enough to close the opening. Use a small positive expansion to reach under the ink.

[The command](../../src/studio/app/area_fill.cpp) and area tools use the [same region solver](../../src/tools/process_area.cpp). A color raster can use all 19 region blend modes. A single-ink drawing plane keeps its own color. At 8×, a 50% weight on an empty pixel sets 32 of its 64 bits. On an editable layer, folder or filter mask, ink reveals and transparent ink conceals. A linked mask follows its source. The command leaves vector geometry alone. For vector paint faces, use the bucket below.

## Fill one area or sweep across several

On a normal click, [Project::bucket](../../src/studio/project/project.cpp) subtracts the layer origin from the document point. It passes a projected selection to `fill_document` for a raster and the actual region selection to `fill_vector_document` for a vector plane. A vector seed keeps subpixel precision until each coordinate multiplied by 16 is truncated toward zero.

With slide fill enabled, drag across the areas to paint. On 1-, 8-, 32- and 64-bit rasters, [SlideFill](../../src/tools/slide_fill.cpp) visits cells along every pointer segment. Starting on the same nonblank color switches the gesture to erasing that color. Otherwise the gesture skips occupied cells unless painting over them is enabled. A changed sweep is one undo step. For light-table sampling, the [canvas](../../src/studio/app/canvas.cpp) captures the first visible reference other than the active drawing. Slide fill maps the reference through its inverse pose and flips.

[FillSettings](../../include/retas/fill.hpp) holds two Bucket banks and separate Close Fill and Spread Fill settings. `active_bucket()` selects one bank. The [raster solver](../../src/tools/fill.cpp) interprets its fields as follows.

| Field | Effect |
| --- | --- |
| `color_margin` | From 0 to 255. Ordinary RGBA comparison allows each 16-bit channel to differ by at most `257 × margin`. One-bit coverage uses exact equality, eight-bit coverage compares alpha bytes. |
| `include.mode` | 0 follows matching seed color and line barriers. 1 allows enabled colors to support the fill. On normal color rasters, 2 protects listed colors and black boundaries and fills other reachable colors independently of seed tolerance. |
| `close_gap_on` | Close narrow openings using the active pixel or millimeter distance. The resolved raster radius must be 0–200 pixels. The low-level `fill_raster` takes pixels. |
| `stop_if_leaked` | Stop the flood when it reaches the left or right work edge. `fill_document` disables this option for a supplied selection. Inspect `leaked` separately from `changed`. |
| `fill_separated` | Visit matching islands across the work area. Normal flood treats selection holes as barriers. Separated fill checks each pixel independently, skips line evidence and bypasses gap closure. Both require a selected seed. |
| `use_light_line`, `use_light_color` | Use a prepared reference for boundaries or for the replacement color. Keep borrowed rasters and vector layers alive and unchanged until the call returns. |

Bucket and Close Fill accept canonical 1/2/8/16/24/32/64-bit raster formats. Depth 8 Bucket writes inverse red. At depths 2, 16 and 24 these workers can finish without writing pixels. Separated fill can still allocate a tile. Check `handled`, `error` and `cancelled` first, then distinguish `performed`, `storage_changed` and `changed_pixels`.

## Close gaps inside a mask or spread a sample

The lower-level [mask operations](../../include/retas/fill.hpp) consume an already rasterized `BinaryMask` matching the target dimensions. Bounds are half-open and local to the destination plane.

- `close_fill_document` expands the request bounds by one pixel. `only_transparent` restricts eligible areas. The selection removes request bits before solving. Include mode 1 can restore support beyond those bits. Mode 2 uses the no-list rule. A nonempty solution reports its full damage even for identical writes.
- `spread_fill_document` takes the color sampled at press and a work rectangle already expanded by width plus two pixels. Zero sample alpha ends the operation. The worker reads a fixed occupancy snapshot, so an accepted pixel cannot seed another during that pass. Effect 1 requires at least three occupied orthogonal neighbors. Effects 2 and 3 accept more patterns in a 5×5 neighborhood.

On Paint and Select vector owners, [the vector workers](../../src/tools/consecutive_fill.cpp) use the actual regions and faces. Close Fill requires full containment. An existing face counts as occupied even with zero alpha. For Spread Fill capture the face with `capture_vector_spread_fill_face`. A white or transparent face is a valid source. Only empty, fully contained regions qualify. Either positive dimension must be strictly below 32, 80 or 128 raw units for effect 1, 2 or 3. Copied gradient and texture faces share the source material and gain reciprocal links.

## Record and replay fill points

In the [batch panel](../../src/studio/app/batch_panel.cpp), add **Consecutive fill** and turn on **Record fill points on canvas**. Select a color and tap each seed in order. Choose a drawing range, select **Prepare changes**, inspect the scope and choose **Apply**. STAR adds a row for each recorded point and enables the ordinary raster layer rule for a new step.

For the file and directory commands, see [Batch processing](batch-processing.md).

The [core item](../../include/retas/consecutive_fill.hpp) starts with seven inactive rows. `record_consecutive_fill_point` updates an existing `current_row`. A nonzero `done` activates a row. The position is in **document pixels**. For each eligible layer, subtract its origin once. Each row sees earlier edits, so reversing the rows can change the result.

- A visible layer must match one of the 18 families with both `select` and `check` set. The last matching plane wins, regardless of its current, marked or visible state. Ordinal 1 is a general raster layer and 10 is a Paint layer.
- Each layer receives one Bucket configuration. Shift disables Include for the current row. The batch worker ignores the document selection, leak stopping and separated fill. Light Color takes the first prepared color with nonzero alpha. A provider must keep its references alive for the full call and avoid reentering the document.
- A normal raster needs matching DPI and depth 32 or 64. A seed inside the document's inner frame uses that frame, otherwise the worker uses the physical raster. A chosen frame extending outside the raster is invalid. The worker can allocate every tile in the reported rectangle, including holes.
- On a vector Paint layer, an empty seed region can receive boundary geometry from translated Paint references. The last matching region after that copy wins. A positive raw gap can create connectors. A negative gap runs the region query and cleanup without adding connectors. Zero skips that pass. The first matching region after gap processing gets the face color.
- Include 1 also recolors linked eligible lines matching the previous face color or an enabled key in all 64 bits. `whole_vector = 0` first splits visible lines into runs by region membership. A nonzero value keeps their topology. Include 2 skips line recoloring on vectors. Unmarked common boundaries without outlines can dissolve when the complete ordered face chains agree.

`apply_consecutive_fill` edits a `DocumentData` candidate. `execute_consecutive_fill` publishes one undo step when it visits an eligible layer, even with no active row or matching plane. A stale provider, cancellation or invalid target discards the entire candidate. Vector edits contribute to storage changes and leave the raster count at zero.

The [PFF item codec](../../src/io/preferences/consecutive_fill_archive.cpp) stores batch type 23 in `45 + 4N` records. The indexed labels are `Color-N`, `TargeX-N`, `TargeY-N` and `Done-N`, starting at zero. `ShowPos` is display state. The row tail and `current_row` stay in memory. Loading pads short lists to seven rows. `consecutive-fill-prefs` writes the item fields. The first explicit `--fill-row` or `--fill-family` replaces the corresponding loaded list or family table.

## Place a gradient in STAR

Drag a nonzero axis with **Foreground to background**, **Foreground to transparent**, **Radial gradient** or **Reflected gradient**. Tap a gap on the color strip to insert a stop. Set its position, color source, opacity and mixing curve to the next stop. Foreground to transparent starts with two foreground stops and zero opacity at the second.

The [STAR ramp](../../src/tools/gradient.cpp) takes 2–1024 ordered stops in $[0,1]$. Choose a straight, mirrored, circular or elliptical shape. A mirrored shape takes the absolute projection along the axis. For radial shapes, **Start from center** uses the first point as center. Otherwise the midpoint is the center. Angle steps constrain the drag direction. **New raster layer** places an ordinary color gradient on its own layer through the [area processor](../../src/tools/process_area.cpp).

For a parameter of 1.25, extending the ends gives 1, repeating gives 0.25, reflecting gives 0.75 and clipping gives transparency. Reversing the ramp exchanges the ends. The dither pattern follows document coordinates across tiles.

## Apply a gradient to CEL data

[GradationToolSession](../../include/retas/gradation_tool.hpp) borrows a document and captures the type, dither setting, angle lock and selection. Resolve angle constraints before entry and set `angle_lock` to zero. `update` stores an axis in integer sixteenths of a layer pixel. `finish(provider)` reads the latest stops and Add setting. `finish()` uses the captured settings throughout. `apply_gradation` edits data directly without recording history.

For an axis vector $d$ and an offset $q$ from its start, type 1 uses $t=(q\cdot d)/(d\cdot d)$. A collapsed axis gives zero. Below `INT_MAX` squared length, the [sampler](../../src/tools/gradation_tool.cpp) saturates the numerator to ±`INT_MAX`. Longer axes use binary64 products. For type 2, rotate into axis coordinates $(u,v)$ and use

$$
t=\sqrt{(u/L)^2+(v/(kL))^2}.
$$

Here $L$ is the nonzero axis length and $k$ is the positive finite `minor_ratio`. A 100 px axis and a ratio of 0.5 give radii of 100 and 50 px. Dither choices 1–3 adjust the parameter from a 16×16 table before lookup. Choice 0 disables dithering.

The [gradation profile](../../include/retas/gradation_tool_preferences.hpp) defaults to black at 0 and white at 1. Drawing requires at least one stop with finite, nondecreasing positions. The limit `gradation_max_stops` is `(preference_archive_max_records - 5) / 2` because the [archive](../../include/retas/preference_archive.hpp) uses five fixed records and two per stop. Duplicates and positions outside the unit interval are valid. One stop produces a constant. Interior samples use the first upper stop at or above the parameter, with integer weights summing to 65,536 per Color64 channel. The PFF stores `NodeNum`, indexed colors and positions, type, angle lock, Add and dither choice.

| Destination | What changes and when Undo is recorded |
| --- | --- |
| Visible, marked, normal raster at matching DPI | Depth 32 keeps the high bytes, 64 keeps all words. `--add 0` overwrites selected pixels. The default `--add 1` composites the entire clipped rectangle, using transparent white in mask holes. This can change partially transparent pixels there. A nonempty rectangle records one step even for equal colors. |
| [Paint or Select](../../src/tools/vector/vector_gradation_tool.cpp) | With `--vector-app-flags 1`, the selection determines the regions. A cleared selection covers all nonempty outer loops. Full-plane selection uses the whole physical carrier. Vector indication requires an actual frozen cache. With bit 0 clear, a scoped plane uses marked faces and an unscoped plane uses all eligible regions. The faces share one gradient. Positive history damage records a step. Storage alone can change without a step. |
| [Shape](../../src/vector/vector_shape_gradation.cpp) | A scoped combined child visits marked shapes and replaces the first face per occurrence with a separate material. The face and old material must belong to that child. Use `--shape-mark-all` to prepare marks. Nonzero scope records a step even with no qualifying faces. |

The axis determines the colors. Selection and marks determine the targets. Both vector routes ignore Add and report zero raster pixels. Cancellation, a changed source or invalid material ownership leaves the original document intact.

## Try two fills and a gradient

Run from the repository root. The first row fills the [blank 2340 × 1654 CEL](../../tests/fixtures/blank_001.cel) red and the next turns the same area blue. The count includes both passes, giving `7,740,720` changed pixels. The gradient replaces a 101 × 20 rectangle, from black at pixel 0 to white at pixel 100.

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" tests/fixtures/blank_001.cel "$out/filled.cel" consecutive-fill \
  --fill-family 1 --fill-row ffff00000000ffff 20 30 1 \
  --fill-row ffffffff00000000 80 30 1 --include-fill 0
"$p" "$out/filled.cel" "$out/ramp.cel" gradation \
  --start-raw 0 0 --end-raw 1600 0 --gradient-type 1 --add 0 \
  --stop64 ffff000000000000 0 --stop64 ffffffffffffffff 1 \
  --selection 0 0 101 20
```

See the [Bucket and mask tests](../../tests/fill_contracts.cpp), [batch rows and vector materials](../../tests/consecutive_fill_contracts.cpp), [STAR ramps](../../tests/studio/processing.cpp), [raster gradients](../../tests/gradation_tool_contracts.cpp), [Paint gradients](../../tests/vector_gradation_tool_contracts.cpp) and [Shape gradients](../../tests/vector_shape_gradation_contracts.cpp).
