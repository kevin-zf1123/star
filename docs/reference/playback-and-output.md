# Preview animation and deliver pages or SWF movies

[简体中文](../zh/reference/playback-and-output.zh.md) · [Documentation](../README.md)

Use [STAR Motion Check](../../src/studio/app/motion.cpp) to review the open project. Its frame fields start at 1. Choose a range or follow the visible portion of the active timeline, then choose the tracks to play. [STAR finish export](../../src/studio/app/finish_export.cpp) takes the actual sheet and composition, including the order of animation tracks for the Core sheet. Use the commands below to reproduce a particular compatibility workflow outside STAR.

| Goal | Entry point | Source of timing |
| --- | --- | --- |
| Navigate a sequence | `sequence-preview` | One navigation per step |
| Preview a list of CELs | `motion-check` | Frame order and FPS preset |
| Resolve held exposures | `score-motion-check` | SXF frames and FPS |
| Print a raster sheet | `score-export-pages` | Fixed sheet layout |
| Export vector columns | `score-export-swf` | One movie frame per SXF frame |
| Export vector folders | `cut-export-swf`, `cut-export-swf-package` | Eligible CF06 entries at 12 FPS |

## Preview a sheet or a sequence

Use the [sample cut](cut-folders.md) for the first command. The other two take existing CEL files. When you supply `--frame`, only the paths given with that option form the sequence. Include the first drawing explicitly. Each CLI step advances a logical clock by `--tick-ms` after the first tick at zero. Repeated `--command` values run in order on the last requested tick. A PNG captures the final displayed frame, including the blank colour during a pause.

```sh
paintman_process CUT/CUT.sxf frame.png score-motion-check \
  --stylos --metadata-code-page 936 --steps 3 --tick-ms 41
paintman_process A.cel - sequence-preview --frame A.cel --frame B.cel --steps 3
paintman_process A.cel cel.png motion-check --frame A.cel --frame B.cel \
  --steps 3 --tick-ms 41
```

[ScoreMotionCheckSession](../../include/retas/score_motion_check.hpp) requires an associated cut. Its range is zero-based and inclusive. Only `(0,0)` selects the whole sheet. `--selected a b` sorts two distinct endpoints. `--first` and `--last` also permit a single nonzero frame. `--stylos` opens the cut read-only, uses Stylos pixel arithmetic and reads the two-byte `ShowScoreLayer` preference in big-endian order. Ordinary PaintMan playback reads that value little-endian and can refresh [drawing indexes](cut-folders.md).

The [sheet renderer](../../src/workflow/score_motion_check.cpp) snapshots column labels, CF06 entries, paths, voice, settings and codec descriptors at construction. It reads files lazily. Independent `render_frame` jobs can share the frozen plan. Keep `tick` and `close` serialized and separate from these jobs.

1. `ShowScoreLayer=1` selects Primary, 2 selects Derived. Skip columns with zero `field`. Match folder names ignoring ASCII case. Kind 1 checks BG before Key Animation or Inbetween. Kind 2 supplies only Inbetween folders, including `-BG` and `-LO`.
2. Scan from frame 0 using the [SXF hold rules](exposure-sheets.md). Primary compares the stored CF06 number exactly. Derived compares the last positive decimal run capped at 6000 with up to two uppercase suffix slots. Dots remain part of the label, so `1.2` matches 2. The first matching record supplies the filename.
3. Empty labels, unparseable animation numbers and absent groups add nothing. A matched group missing its entry or file draws crossed diagonals, blue in PaintMan and red in Stylos. A decoding error aborts playback.
4. Use frame lengths 4 and 5 at main DPI. Crop each source at its frame centre minus integer half-size and align the crop to the upper left. `ShowAll` scans source pages for the maximum width and height, falling back to the cut frame. It copies whole pages without cross-DPI resampling.
5. Composite visible columns from last to first over transparent white. Darken takes RGB minima and maximum alpha for nontransparent sources. Stylos converts the white-backed complement to straight colour and uses eight-bit shifts. PaintMan skips transparent sources and opaque destinations. It copies an opaque source directly into a transparent destination. For other cases, the following integer expressions use byte channels.

```text
weight = floor(sourceAlpha * (255 - destinationAlpha) / 255)
alpha = 255 - floor((255 - sourceAlpha) * (255 - destinationAlpha) / 255)
channel = max(0, destinationChannel - floor((255 - sourceChannel) * weight / 255))
```

Frames with the same visible held labels, ignoring ASCII case, share a cache even when separated. Cache IDs start at 1. Voice and FF07 do not change that key. `ShowVoice` retains the last nonempty six-byte dialogue prefix. The sheet worker leaves camera and pencil annotations to page output.

### CEL navigation and rendering

[CelSequence](../../src/workflow/cel_sequence.cpp) owns one live document over ordered paths. Navigating to the current index returns unchanged. Changing frames settles unsaved work through Save, Discard or Cancel. Only a successful load replaces the current document. `sequence-preview` advances immediately and wraps, leaving the last reached index active. It inherits the first decisive visible drawing or line mode and the first matching grey Paint visibility. A single frame stops on unchanged.

`batch-sequence` uses zero-based `--current` and one-based inclusive endpoints. A zero endpoint requests all frames. Reversed endpoints swap and the last clamps to the available count. The runner checks writer support before navigation and borrows the live document exclusively. Final status 1219 allows saving and waiting, 1 skips both, 2 aborts. Output 2 uses the sequence writer, 0 binds a numbered destination after success, 1 keeps the source binding. After work starts, cleanup attempts the original index and otherwise reloads the current file. A newer live edit prevents destructive cleanup.

[MotionCheckSession](../../src/workflow/motion_check.cpp) requires at least two frames in a one-based inclusive range. It freezes the current document, including unsaved edits, and any 32-bit light table. It loads other images lazily without moving the sequence. An unavailable image uses the background. A loader or render exception invalidates the session. The sequence must outlive it.

The initial page or selection bounds fix the crop unless `ShowAll` uses each page. The renderer excludes the selection layer, optionally includes shadows and renders lines into a 32-bit AA2 target. Use `--text-font-backend system` for visible nonempty text and indication layers. It composites the light table and background before scaling. Below 100%, reduction restarts 12-bit bins at each physical 256-pixel tile and averages integer channels. Empty bins use the background. At 100% or above the cache keeps the original resolution.

### Clock and commands

Supply monotonic milliseconds. Each tick automatically advances at most once, using integer `1000 / FPS` periods. CEL uses `FPSIndex` 0–5 for 30, 25, 24, 12, 10 or 8 FPS. Score starts at its stored FPS. CEL restarts the deadline on Play or a speed change. Score keeps the previous epoch and displays a command batch before a later automatic advance.

| Command | After the first cycle |
| --- | --- |
| 1 / 2 | Previous / next distinct cache for Score, previous / next frame for CEL |
| 3 / 4, 5 / 6 | Previous / next frame, first / last |
| 7 / 8, 32 | Play / pause, toggle. Resume advances first |
| 9, 10, 27 | Toggle overlay, exit, Escape |
| 11–16, 17 | Play at a preset speed, restore Score FPS |

While Score plays, commands 1–6 first pause in place. The first cycle and blank pauses accept exit only, with CEL accepting only Escape there. CEL wraps once before a configured pause. Score can pause on the first visit to the last frame. `Scale` must be finite in `(0,10000]` and `PauseTime` in 0–3600 seconds. CEL `close` returns updated PFF records. `motion-check --prefs file.pff` writes them back to the supplied file, including when the output is `-`. Use a copy to keep that file unchanged. Sheet playback leaves preferences untouched. `score-motion-settings` cancels on result 2, saves other results and requests whole playback on 1219 when a cut is associated.

## Bind sound and export a range

Use an existing PCM file called `voice.wav`. This example references it in place, samples the waveform at 0.1 seconds, writes a WAV and then detaches without deleting the source.

```sh
paintman_process CUT/CUT.sxf timed.sxf score-sound-bind --sound voice.wav --sound-mode reference
paintman_process timed.sxf - score-sound-info --sound-tick600 60
paintman_process timed.sxf selected.wav score-sound-play --sound-first 2 --sound-last 5
paintman_process timed.sxf silent.sxf score-sound-clear --sound-delete-file 0
```

[Sound binding](../../src/workflow/score.cpp) needs an established SXF path. Default copy mode stages the audio in the input sheet's directory, referencing an existing local source in place. A collision with an unrelated file fails. Binding reveals the Sound lane. Changing the binding marks the sheet modified without adding undo history. Detaching leaves the lane visible. Undo and redo preserve the live binding.

**`--sound-delete-file 1` can delete referenced audio, including a reopened file.** The default clear only deletes an owned copy with verified file identity. Ownership is local to the process and disappears on reopen. A deletion failure keeps the binding. Windows uses the volume serial and 128-bit file ID, checks identity on the deletion handle and requires hard-link support for publishing a new copy. A later SXF save failure cannot undo an earlier audio deletion.

[FF06 references](../../src/io/score/score_sound_path.cpp) use colon-separated components relative to the physical sheet directory. `..` climbs a directory. Select `--sound-code-page` 20127 (default), 932, 936, 949, 950, 1252 or 65001. Windows also accepts 0 for its ACP. Whole characters decode before splitting, preserving CP932 `83 5c`. Unresolved references remain as raw bytes. Saving in a different directory recomputes a resolved path and leaves audio in place. An unresolved reference prevents relocation.

The [audio reader](../../src/io/score/score_sound.cpp) accepts mono or stereo, 8 or 16 bits. WAV requires RIFF/WAVE PCM 1 at 1–65535 Hz with consistent alignment, byte rate and complete frames. Classic AIFF requires an 18-byte COMM, SSND with block size zero and a finite rate in `(0,65536)`. The reader accounts for unknown chunks and odd-byte padding, rejecting duplicate data or format chunks and truncation. It retains the AIFF 80-bit rate. Playback uses cached metadata and current file bytes.

[Standalone playback](../../src/workflow/score_sound_playback.cpp) orders the endpoints, replacing an equal end with the frame count. For `q = floor(600 / FPS)`, the interval is `[first*q, last*q)` ticks. At 29 FPS, boundaries 2 and 5 give ticks 40 to 100, excluding 100. Sheet MotionCheck instead truncates each frame index times `600.0 / sheetFPS`, even during a temporary speed change. It requests sound after warm-up and on resume, and requests a conditional stop on pause, exit or error. The headless motion command reports requests without opening a device.

For unsigned 16.16 rate `R = floor(rate * 65536)` and bytes per sample frame `F`, [byte offsets](../../src/io/score/score_sound_math.hpp) use integer arithmetic. `--sound-fixed-rate` overrides R. Playback clamps to the data extent. Waveform queries beyond it return null.

```text
B = floor(R * F / 65536)
offset = floor(t / 600) * B + floor((t % 600) * B / 600)
offset = offset - offset % F
```

WAV uses unsigned 8-bit or signed little-endian 16-bit PCM. AIFF playback adds 128 modulo 256 to 8-bit bytes or swaps 16-bit pairs. The AIFF 8-bit waveform uses `128 + (b > 127 ? b - 255 : b)`. Signed 16-bit samples divide by 256 toward zero and add 128. Mono reports right channel 128. Fractional rates use sample hold at 48000 Hz for WAV unless `--sound-output-rate` selects another integer.

The process-wide `ScoreSoundPlayer` retains an immutable clip and stops the previous stream before replacement. Commands 41042 and 41043 play and stop in that process. With `RETAS_BUILD_STUDIO=ON`, `score-sound-play` with output `-` and `--sound-device 1` opens the [SDL3 adapter](../../src/io/score/score_sound_device.cpp). Start, status and stop run on the creating thread. The CLI waits for drain or cancellation. A separate invocation has its own player.

## Render sheet pages

```sh
paintman_process CUT/CUT.sxf pages score-export-pages \
  --three-seconds 1 --all-frames 0 --image-format png
```

[Layout](../../include/retas/score_page_export.hpp) requires both flags. For `L` layers take `g = ceil(L / group)` and `r = group * g`. Each column holds `72*g` frames regardless of FPS. Page count rounds up. `all_frames` extends the final drawing range to capacity. At eight layers in the two-column layout, a 145-frame sheet produces two 1351 × 1885 pages.

| `three_seconds` | group | Columns | Width | Height |
| --- | --- | --- | --- | --- |
| 1 | 16 | 1 | `52*r + 484` | `301 + 1584*g` |
| 0 | 8 | 2 | `104*r + 519` | `301 + 1584*g` |

[Page drawing](../../src/workflow/score_page_draw.cpp) uses the source cut's title and episode, scene, cut, time, page and direction above the two banks, voice and camera lanes. The grid stays visible when annotations are hidden. Motion objects precede pencils. Primary labels use 9-point bold, other small text 9-point regular and metadata 18-point regular. Hold lines consider nearby marks within three frames. Voice consumes six bytes.

[Rasterization](../../src/workflow/score_page_raster.cpp) uses the optional spiderUI font backend (`STAR_PLATFORM_TEXT=ON`). Pure layout works independently. Defaults are MS UI Gothic, 96 font DPI and 96 screen DPI. The output is a 144 DPI 32-bit page with opaque logical pixels and transparent white tile padding. [Page export](../../src/workflow/score_page_export.cpp) uses the first extension of an ordinary image writer, falling back to CEL. SWF is rejected. The page name comes from the SXF stem. For `CUT.sxf`, one page uses `CUT.ext` and multiple pages start at `CUT_1.ext`. Existing regular output files can be replaced. Inspect each JSON `saved` and `error` even on exit 0. Ordinary encoding or write failures allow later pages to continue. Preparation, safety and resource errors or cancellation stop the job.

## Export vector movies and packages

The [SWF exporters](../../src/workflow/score_swf_export.cpp) use the [single-image vector serializer](image-output.md). The first eligible visible Line or Paint root fixes the stage. Its frame origin is `(px(2) - trunc(px(4)/2), px(3) - trunc(px(5)/2))` with lengths converted at the source DPI. Later drawings keep that stage and supply their own origins, DPI and scale. Check `generated` in the JSON. A valid vector root with empty geometry can initialize a blank movie. A cut with only raster drawings can complete without writing any movie.

```sh
paintman_process CUT/CUT.sxf out score-export-swf --swf-key 1 --swf-inbetween 1
```

The [timeline route](../../include/retas/score_swf_export.hpp) requires both switches and 1–255 FPS. Kind 1 visits Primary then Derived in stored order. Kind 2 forces Derived. Disabled or unmatched columns get no path. A group with flag bit 8 uses numeric lookup, other groups require an exact number. Every frame emits ShowFrame. Only exact marker 1 selects a drawing and exact 8 removes placements. Cache keys use case-sensitive label bytes through NUL. Two columns mapped to the same folder publish the same path in order.

A missing drawing or ineligible root clears placements and caches `(firstID,depthCount)=(0,0)`. Empty geometry caches `(0,1)`. Reuse clears old placements and replays `firstID + depth - 1` for depths 1 through `depthCount-1`. A child with bounds but no edges can consume an ID and leave a gap in this sequence.

The [direct route](../../include/retas/cut_folder_swf_export.hpp) walks CF06 in registration order, including duplicate filenames. It reloads each source. Missing files or ineligible roots emit no frame. Each eligible root replaces prior placements and emits one frame at 12 FPS on white. Only generated movies create directories in `cut-export-swf`. Kind 1 visits selected channels in the order below. Mask 0 selects none. Kind 2 forces channel 8. The timeline route uses the same paths for channels 4 and 8.

| Channel | Source | Path for group G |
| --- | --- | --- |
| 1 | Layout | `OUT/CUT/-LO/G.swf` |
| 2 | BG | `OUT/CUT/-BG/G.swf` |
| 4 | Key Animation | `OUT/CUT/-Key/G/G.swf` |
| 8 | Inbetween | `OUT/CUT/G/G.swf` |

For a new package, `package/CUT` must be absent. To request only movies, change the operation to `cut-export-swf` and omit `--output-model-root` and the three package switches.

```sh
paintman_process CUT/CUT.mn6 package cut-export-swf-package \
  --swf-channels 15 --model-root 'C:\Source\CUT' --output-model-root 'C:\Output\CUT' \
  --export-whole 0 --core-retas-score 1 --no-create-no-image-folder 1 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

The package copies visible direct SXFs byte for byte. It decodes them when filters or TSF output need them. A malformed sheet can have a `load_error` and still be copied. Both optional filters default off. With no readable sheets both are bypassed. They apply only to Key and Inbetween channels and compare ASCII without case.

- `--enable-score-layer 1` requires at least one sheet whose first same-name row is enabled. A rejected group reports `filtered=true` and creates no directory.
- `--registed-score 1` requires a nonempty CF06 number matching a raw label in any same-name row, irrespective of marker, hold or enabled state. `001` and `1` differ. Each filter can match a different sheet. With `--no-create-no-image-folder 1`, the original CF06 count controls directory creation even if all entries are filtered out.

The package clones a kind 2 root with `field_54=1` and selection 0. `--export-whole 0` zeros lengths 6–9 in unit 1 and retains their reference DPI. Model paths are rebound against planned output files and directories before SXF copying. Model images stay external. When at least one [TSF sidecar](exposure-sheets.md) is requested for a readable sheet, eligible output groups receive empty CF06 indexes because the movies are outside the image registry.

The library borrows an expanded root and snapshots paths and indexes before codec callbacks. Keep the owners and filesystem stable. Output checks protect source files, including hard links. Both sheet and folder SWF exports can overwrite ordinary destination files. A skipped movie leaves any existing file in place. Check `generated` for each movie. Packages prepare all data first, then publish movies, MN6, MNG, copied SXFs, indexes and TSFs in that order. Each replacement is atomic. An I/O failure can leave completed files. CLI opening and closing may also write source thumbnails or indexes.

See [sequence tests](../../tests/batch_driver_contracts.cpp), [sheet playback](../../tests/score_motion_check_contracts.cpp), [audio binding](../../tests/score_sound_contracts.cpp), [PCM playback](../../tests/score_sound_playback_contracts.cpp), [pages](../../tests/score_page_export_contracts.cpp), [timeline SWF](../../tests/score_swf_export_contracts.cpp) and [direct SWF](../../tests/cut_folder_swf_export_contracts.cpp).
