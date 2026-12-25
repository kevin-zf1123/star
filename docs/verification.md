# Verifying STAR workflows

[中文](zh/verification.zh.md) · [Build and run](../README.md) · [Documentation](README.md)

Choose a test by the behaviour you need to verify. The Studio targets require `RETAS_BUILD_STUDIO=ON` and `PAINTMAN_BUILD_TESTS=ON`. The examples below use a single-configuration build in `build/studio`.

## Drawing files

The [cut checker](../tests/studio/cut_check.cpp) reads a cut, edits drawings in a private project and compares the reopened files. Pass the render worker first. Choose the legacy code page that matches the file names and labels in the cut.

```sh
cmake --build build/studio --target retas_cut_check
build/studio/retas_cut_check build/studio/retas_render_worker brush "$CUT" 932 --tablet
```

The brush case compares ordered curve data, effective widths and the rendered pixels before the paper background is added. These comparisons use the same renderer on both sides. To compare against another application, capture its output with the same source file, layer state, tablet packets, zoom and antialiasing settings.

## Select a focused test

| Behaviour | Executable and test source |
| --- | --- |
| Create a cut, transfer compressed tiles, compare concurrent reads, switch drawings, undo and reopen | [retas_studio_project](../tests/studio/project.cpp) |
| Import an active SUT variant, pressure curve, dual subtool and embedded monochrome, gray and RGB materials | [retas_studio_sut](../tests/studio/sut.cpp) |
| Retained drawing history, exact replay and undo branching | [retas_studio_drawing_history](../tests/studio/drawing_history.cpp) |
| Editable brush ink, pressure, material effects and DGA attachments | [retas_studio_ink](../tests/studio/ink.cpp) |
| Planar storage, sampling coordinates, nearest-site weights against exhaustive search and cancellation | [retas_studio_pixels](../tests/studio/pixels.cpp) |
| Exact rotated tip coverage, curve composition, cache refresh and reload | [retas_studio_brush_cache](../tests/studio/brush_cache.cpp) |
| Reassign tool inputs and outputs, keep shortcuts, flip through drawings, and restore the light table | [retas_studio_workbench](../tests/studio/workbench.cpp) |
| Closed regions, gradient stops, contour colors, selection, guides, reference boundaries, multi-layer erasure and liquify | [retas_studio_processing](../tests/studio/processing.cpp) |
| Masks, alpha locks, screen density, pattern phase across tiles, group compositing and labels | [retas_studio_appearance](../tests/studio/appearance.cpp) |
| Vector deformation against independently sampled points | [retas_studio_warp_curve](../tests/studio/warp_curve.cpp) |
| Layered images and editable animation imports | [retas_studio_layered](../tests/studio/layered.cpp) |
| Bézier spans, arc length and eraser modes | [retas_studio_brush](../tests/studio/brush.cpp) |
| Pen input queue, eraser contact, line editing, indexed undo, mask changes and fill gestures | [retas_studio_gesture](../tests/studio/gesture.cpp) |
| ZIP filename encoding, enclosing folders, edits and CF06 registration | [retas_studio_package](../tests/studio/package.cpp) |
| Scanned Xsheets, independent page zoom, project thumbnails and library folders | [retas_studio_workbench](../tests/studio/workbench.cpp) |
| Playback ranges, cues, panels and keyboard routing | [retas_studio_workbench](../tests/studio/workbench.cpp) |
| Native dialogue records, motion objects and ATS assignments | [retas_studio_production](../tests/studio/production.cpp) |
| Source offsets, audio timing and packaging | [retas_studio_media](../tests/studio/media.cpp) |
| Media seeking and reading stored CLIP images | [retas_studio_decoder](../tests/studio/decoder.cpp) |
| CPU and GPU exposure pixels, transparent reduction and full-cut ranges | [retas_studio_compute](../tests/studio/exposure_gpu.cpp) when the shader is built |
| RGB, Lab, CMYK, profile persistence and per-project display conversion | [retas_studio_colors](../tests/studio/colors.cpp) |
| Print layout, raster content and PDF object references | [retas_studio_print](../tests/studio/print.cpp) |
| Independent drawing histories and recovery | [retas_studio_session](../tests/studio/session.cpp) |
| Cache residency and eviction | [retas_studio_cache](../tests/studio/cache.cpp) |
| Plugin process lifetime and grants | [retas_studio_plugins](../tests/studio/plugins.cpp) |

```sh
cmake --build build/studio --target retas_studio_ink retas_studio_gesture
ctest --test-dir build/studio --output-on-failure -R '^retas_studio_(ink|gesture)$'
```

The [test registration](../tests/studio.cmake) supplies companion executables and plugin paths. Run the ink executable with a private brush library as its only argument to exercise those presets in addition to the built-in test cases.

### Check a drawing and a playback range

Use a working copy. The first command exercises raster pen input and deletion, adds a crossing vector to an existing DGA, and compares rectangle and lasso deletion against a complete owner edit. It checks the retained endpoints, rendered pixels and undo. Choose a DGA with an editable line plane and a profile that maps Delete and Command + Backspace. The second command loads all selected tracks, seeks to a one-based frame and exits at that position. Supply a new directory for the captured PPM files.

```sh
D=build/studio
cmake --build "$D" --target retas_studio_workbench
"$D/retas_studio_workbench" "$D/retas_render_worker" --drawing "$DGA" "$PROFILE"
"$D/retas_studio_workbench" "$D/retas_render_worker" --motion "$CUT" 24 "$CAPTURE_DIR"
```

The drawing check reports the full graph edit and the interval from the shortcut to publication separately. The latter includes input dispatch, waiting for the editing worker and updating the view. It ends before display scanout. The rectangle follows a new stroke. The lasso follows undo. Compare each operation with the same sequence and drawing on the other build.

On a GPU build, run `"$D/retas_studio_compute" "$D/retas_render_worker" "$CUT" 1 24` to compare the first 24 frames. Check the reported compute count so a CPU fallback cannot be mistaken for hardware execution. Compare output with and without a transparent background. Use a range inside the cut.

### Compare a paper Xsheet with electronic timing

Choose a cut with at least two readable reference pages, including an image at the project root. The test opens both readers, changes pages, zooms, returns to the grid and opens a thumbnail at full size. It verifies that viewing references keeps the selected drawing, timing and playhead unchanged. Use a separate output directory for the PPM images.

```sh
D=build/studio
cmake --build "$D" --target retas_studio_workbench
"$D/retas_studio_workbench" "$D/retas_render_worker" --sheet-pages "$CUT" "$CAPTURE_DIR"
```

### Check enclosed artwork and editable tools

```sh
D=build/studio
cmake --build "$D" --target retas_studio_processing retas_studio_workbench retas_studio_pixels
"$D/retas_studio_pixels"
"$D/retas_studio_processing"
"$D/retas_studio_processing" --enclose 5
"$D/retas_studio_workbench" "$D/retas_render_worker"
```

The pixel tests compare reachability against a separate queue traversal. The processing test checks staggered openings, a slit, isolated marks and real enclosed details. It compares scalar and parallel masks around vector and band boundaries. The timed run reports the first and subsequent masks at three resolutions. Its input image is already in memory. It excludes gesture handling, writing paint and presentation.

The workbench registers copies in both editors, changes a second output, reopens settings and restores the registered gesture. It also checks a point edit on an ordinary line, an opacity edit, splitting and undo. These runs use synthetic contacts. Measuring tablet delivery and display latency requires the actual devices.

The workbench also edits the input and output of imported tools in a private profile, reopens it and checks the registered defaults. This checks settings independently of the drawing result. The processing test compares a stored cubic against the polynomial at 4,097 positions and checks clipping, undo, redo and DGA reload. On the iPad simulator, `testPlaceCurveWithoutKeyboard` changes the input of an existing tool in compact mode, backs up one point, commits a cubic and checks undo and redo. The test enables finger drawing only in its temporary profile.

The same workbench exercises grid movement, moving a tone without moving a layer, and editing circular text through an undo and save cycle. To test one or more real eraser presets, run the workbench with `--eraser-tools "$CAPTURE_DIR" "$ERASER_SUT"` after the worker path. Each input must be an SUT containing one eraser. The test reopens the independent preset, applies and undoes a stroke, and repeats with a simulated inverted stylus.

### Compare a stamp, a vector path and a displayed frame

```sh
D=build/studio
cmake --build "$D" --target retas_studio_warp_curve star_brush_profile star_warp_profile star_vector_warp_profile
"$D/retas_studio_warp_curve" run
"$D/star_brush_profile" "$BRUSH_LIBRARY"
"$D/star_brush_profile" --pressure
"$D/star_brush_profile" --circles
"$D/star_brush_profile" --large 5
"$D/star_warp_profile" --verify-stroke
"$D/star_warp_profile" 2520 1680 384 125 2 1 125 4
"$D/star_vector_warp_profile" 3840 2160 256 540 6 1 1 125
```

Use `--verify-stroke` with a working GPU before timing liquify. The test runs each mode on a 2520 × 1680 page, alternating between a central stroke and one that crosses an edge. It compares concurrent CPU and GPU previews at the first move and every fifth move through move 125. It also checks a single final render on the serial CPU path, the original drawing during preview and the pixels after commit, undo and redo. The check fails if a mode never uses the GPU. It does not measure monitor latency.

The curve test compares straight and curved inputs at four resolutions with five brush diameters and seven modes. It rechecks the encoded result at 16,385 positions per path. Compare `peak_px` with `grid_unit / 16` and check `parts` to see how many quadratic segments the fit needed. This is a sampled error bound.

The [brush runner](../tests/studio/brush_profile.cpp) accepts a single MessagePack library or a directory of libraries. It compares live, uninterrupted and uncached results. If the short stroke leaves no mark, it tries a longer path and reports the seed separately. The two mix comparisons change one setting at a time. A match between two STAR paths establishes internal consistency. Cross-application comparisons require separate reference pixels.

Use `--pressure` to compare four ways of calculating diameter. Route 0 runs device calibration and the brush response directly. Route 1 uses the combined table. Routes 2 and 3 start with calibrated values and compare the prepared response with direct evaluation. Each run checks agreement before reporting time in nanoseconds per sample. Grid 0 uses arbitrary floating-point samples. Use `--circles` for repeated 16, 64 and 384 px round brushes, or `--large 5` for five repetitions of each 512 px material and mixing case. These two modes report milliseconds per stroke and compare pixels across repetitions.

Both stroke runners take width, height, brush diameter and move count first. The [raster runner](../tests/studio/warp_profile.cpp) then takes backend (0 CPU, 1 GPU, 2 adaptive), parallel processing (0 or 1), input frequency and repeat count. A frequency of zero measures the deformation and sampling stages directly. With paced input, record the device name, CPU and GPU batch counts, first frame, newest input to RGBA, and release separately. Report the first run alongside warm runs. The [vector runner](../tests/studio/liquify_profile.cpp) takes line count, material brush flag, additional raster layer flag and input frequency after the move count. It measures CPU deformation and time until the pixel patch reaches the caller. Neither interval includes display scanout.

## Device and display checks

A replay can verify the samples delivered to the engine. A tablet measurement additionally needs the hardware, the driver and a time series from the input callbacks. Keep event rate, queue delay, rendering time and display latency separate.

After drawing on the canvas, open **Settings > Brushes > Input details**. The four tabs show the latest four pen contacts handled by the brush worker, newest first. The report stays in memory. Draw the same turn in a window and in full screen using the same brush, zoom and tablet. Compare the largest sample gap, event delivery time, queue wait, batch processing time and presentation interval separately. Peaks may come from different packets.

Each tab shows the event rate (`event_hz`). The timestamp rate (`hz`) counts only advances of the input clock. Both rates divide the number of intervals by the time between the first and last timestamps. For example, 201 events over one second with 65 distinct increasing timestamps give 200 events/s and 64 Hz. Axis notifications can share a timestamp. The CSV lists repeated, out-of-order and missing timestamps separately. An out-of-order or missing time leaves the event rate blank. Neither rate includes interpolated points or stationary brush ticks. Queue totals include ticks.

The [SDK build](../tools/ci/dependencies.py) includes [pen input changes for SDL](../tools/ci/sdl-pen.patch). Windows reads the coalesced pen positions in chronological order and uses the performance counter when available. Android reads the history of each stylus move before its current position. On macOS STAR assigns sequence numbers when it receives pen packets. Gaps can reveal a discontinuity after receipt. Measuring the hardware scan rate requires a separate device trace.

Compare a fast U-turn with **Fill drag gaps** on and off. On a straight drag the option inserts a midpoint when the time between moves exceeds 10 ms. At a sharp turn STAR uses screen distance and the stabilization level to add up to three points along the outgoing segment. With stabilization off, the freehand curve keeps its original turn samples. A dash means no measurement is available. Frame submission time excludes display scanout.

Exercise floating panels on both sides of the primary screen. Move a panel while the scale changes, collapse it, drag the collapsed header and expand it on the destination display. Check the drop outline and legibility with the system's transparency preference on and off. A headless renderer can check texture alpha and geometry. The desktop compositor controls the appearance of other windows behind a detached surface.
