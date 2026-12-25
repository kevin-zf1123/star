# Inspect a drawing and run a command

[简体中文](zh/command-line.zh.md)

Use `paintman_inspect` to read a CEL or DGA and list its layers, planes and allocated tiles. Use `paintman_process` to edit drawings, render images, change exposures or run a batch recipe. For STAR's window, settings and tablet options, see the [desktop command line](studio.md#desktop-command-line).

## Build the tools

Start in a [recursive checkout](../README.md#get-the-source) with CMake, Ninja and a C++23 compiler. The examples use a POSIX shell and write under a fresh temporary directory.

```sh
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/core --target paintman_inspect paintman_process
build/core/paintman_process --help
```

These targets link [`retas_core`](../CMakeLists.txt). For commands that need system fonts, configure with `-DSTAR_PLATFORM_TEXT=ON` and a [spiderUI SDK](../README.md#use-a-prebuilt-sdk), then pass `--text-font-backend system` to the command. See [text rendering](reference/text.md) for supported operations.

## Draw a line and export a small PNG

```sh
p=build/core/paintman_process
inspect=build/core/paintman_inspect
src=tests/fixtures/blank_001.cel
out=$(mktemp -d)
"$inspect" "$src"
"$p" "$src" "$out/line.cel" line --start-raw 128 128 --end-raw 640 128 \
  --pen-px 5 --color64 ffff000000000000
"$p" "$out/line.cel" "$out/crop.cel" trim --trim-rect 0 0 64 64
"$p" "$out/crop.cel" "$out/line.png" render --png-filter paeth
"$inspect" "$out/crop.cel"
printf '%s\n' "$out/line.png"
```

The [blank cel](../tests/fixtures/blank_001.cel) has one 32-bit plane and zero stored tiles. The line command takes coordinates in **sixteenths of a pixel**. It draws from (8, 8) to (40, 8) and reports 181 changed pixels. Trim takes **pixels**, measured from the upper left. The second inspection should report 64 × 64 with one tile.

To see the full page, run `"$p" "$out/line.cel" "$out/page.png" render --png16` in the same shell. To compare bytes before and after saving, follow [Exact and canonical copies](reference/file-io.md).

## Edit an exposure

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" tests/fixtures/score_synthetic.sxf "$out/timed.sxf" score-exposure \
  --bank derived --layer 0 --frame 0 --count 2 --label 12
"$p" "$out/timed.sxf" "$out/rows.csv" score-csv
"$p" "$out/timed.sxf" "$out/longer.sxf" score-frame-insert --index 2 --count 2
```

Track and frame arguments are zero-based. The first command writes label 12 into the first two cells of inbetween track A. The [fixture](../tests/fixtures/score_synthetic.sxf) has six columns in each bank and 24 frames. The CSV labels the first frame 1. Open this sample's CSV as CP936 to read its Chinese headings. The last command inserts two frames before the third frame and reports 26 frames.

The Primary and Derived banks hold key drawings and inbetweens respectively. An inserted layer adds a pair of columns. `score-copy` derives inbetween numbers from the primary exposures. To duplicate a file byte for byte, use a file copy. See [SXF, CSV and TSF](reference/exposure-sheets.md) for holds, blanks and exported labels.

## Find an operation

| Task | Start with |
| --- | --- |
| Create a cut or refresh a drawing index | [`score-cut-create` and `cf6-refresh`](reference/cut-folders.md), [MN6, CF6 and thumbnails](reference/cut-metadata.md) |
| Change margins, resolution or guides | [Resize, trim and rotate](reference/canvas-geometry.md), [frame and paper settings](reference/frames-and-guides.md) |
| Paint a line, shape or gradient | [Drawing commands](reference/drawing-tools.md), [pressure and cloning](reference/raster-strokes.md), [fill and gradients](reference/fill-and-gradients.md) |
| Edit vector strokes and regions | [Stylos pen](stylos-vector-pen.md), [width and eraser](reference/vector-strokes.md), [vector paint](reference/vector-paint-commands.md) |
| Copy artwork or change layers | [Selections](reference/selections.md), [floating transforms](reference/floating-selection.md), [layer conversion](reference/layers.md), [plane transfers](reference/plane-commands.md) |
| Apply a saved setup | [Preferences](reference/preferences.md), [color replacement](reference/color.md), [filter recipes](reference/filter-application.md), [batch processing](reference/batch-processing.md) |
| Deliver a drawing or a run of frames | [PNG, EPS and SWF](reference/image-output.md), [motion check, audio and sheet export](reference/playback-and-output.md) |

## Use results in a script

The [processor](../src/cli/process.cpp) expects `input output operation [options]`. A dash has a command-specific meaning. For example, `color-replace-rules` can start from defaults with `-` as input, and `score-context` can use `-` as output for a JSON report.

- Check the exit status before using standard output. The [inspector](../src/cli/inspect.cpp) can print its input description before an output write fails. The processor returns 2 for invalid arguments and 1 for other exceptions.
- Read the operation's JSON fields. A successful command can leave the image unchanged. `performed`, `changed_pixels`, `history_recorded` and `generated` answer different questions.
- Give edits their own output paths. A batch recipe can write back to its sources. Check its input list, numbering and destination on a working copy first.
