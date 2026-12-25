# Read SXF exposure sheets and export CSV or TSF

[简体中文](../zh/reference/exposure-sheets.zh.md) · [Documentation](../README.md)

Use SXF to retain both the key animation and inbetween columns, dialogue, annotations and the sound reference. STAR can [export the current timeline](../../src/studio/app/interchange.cpp) as SXF or a CSV of the selected bank. For CoreRETAS with matching artwork, use [STAR finish export](../../src/studio/app/finish_export.cpp) with its Core sheet option. For an independent file conversion, use the CLI below.

## Edit a cell and check the result

Start with the 24-frame, two-layer [cut example](cut-folders.md). Track and frame arguments start at zero. The CLI accepts ASCII for `--label`, layer names and direction text. The C++ `set_exposure` method accepts up to eight encoded bytes with no NUL. The following commands put `12ab` at the first frame of the first Derived column and leave later cells untouched.

```sh
paintman_process CUT/CUT.sxf marked.sxf score-exposure \
  --bank derived --layer 0 --frame 0 --count 1 --label 12ab
paintman_process marked.sxf rows.csv score-csv
paintman_process marked.sxf scene.tsf score-tsf
```

The CSV contains the literal label on frame 1. TSF carries that exposure through the remaining frames and packs `12AB` as `0x000c4241`. The CLI reports 24 frames, 3 pages, 3 items and 4 extras. Neither conversion copies drawings. See [playback and output](playback-and-output.md) for resolving a number to an image.

## SXF sections and record sizes

[ScoreData](../../include/retas/score.hpp) owns the decoded sheet. [decode_score and encode_score](../../src/io/score/score.cpp) use big-endian numbers. The header is `WBSC`, `u16 0x0100` and `u16 7`. Each section is a `u16` ID and a `u32` payload size followed by the payload. All seven IDs must appear once, with FF01 first. The codec preserves section order, extensions and the final file tail. A `str16` is a `u16` byte count and that many raw bytes.

| ID | Data in order |
| --- | --- |
| FF01 | General settings, dimensions and cursors, detailed below |
| FF02 | Direction as `str16`, optional `i32` mode, extensions only after mode |
| FF03 | One length-prefixed layer per Primary column |
| FF04 | One length-prefixed layer per Derived column |
| FF05 | `u32 voice_stride` and one record per frame, at least six bytes each |
| FF06 | External sound reference as `str16` |
| FF07 | Motion objects followed by pencil marks |

```text
FF01
  u16 visibility_count, i32 frame_count, i32 layer_count, u16 fps
  byte scene[8], byte cut[8], i32 current_frame, i32 current_layer
  u16 frame_display, u16 guide_line, u16 page, u16 settings_count
  u16 settings[settings_count], i32 visibility[visibility_count], suffix

FF03 or FF04 layer
  u32 payload_bytes
    str16 name, i32 field, u32 cell_stride
    frame_count × (u16 marker, byte label[8], byte extension[cell_stride - 10])
    suffix
```

A valid sheet has 4–6000 frames, 1–100 layers per bank, a positive FPS and in-range cursors. Scene and cut numbers contain a signed big-endian 32-bit number and four suffix bytes. Each cell has a fixed eight-byte label. The stride is at least ten. The reader checks counts against remaining bytes and the encoder checks section sizes before serializing. Layer names and direction retain native encoded bytes.

[FF07](../../src/io/score/score_objects.cpp) starts with an `i32` object count. Each `u16` tag precedes a length-prefixed common record with a 40-byte prefix. Masking the tag by `0xcfff` gives Arrow 1, Text 2, Fade In 4, Fade Out 8 or Overlap 16. Arrow has a further section with ten fixed bytes. Text has a further section with 16 fixed bytes and a `str16`. The editable projection requires matching inner and outer tags and excludes NUL inside Text. Exposure edits retain the full original object payload.

An `i32` pencil count follows. Each mark has a point section containing `i32 count, i32 width, u32 color, u16 coordinate_width` and x/y pairs, then a separate section with `u16 mode`. Width 2 uses unsigned 16-bit pairs, width 4 signed 32-bit pairs. `PreserveWire` keeps the width and requires exact representation. `NativeCanonical` selects width 2 when all signed values are at most 65535 and keeps only their low bits, so negative coordinates can change on reload.

## Interpret exposures and save edits

The [STAR exposure adapter](../../src/studio/project/exposure.cpp) interprets the low four bits as a single mark. The raw codec retains other combinations. Consumers can apply different tests to those bytes.

| Mark | STAR meaning | MotionCheck and TSF |
| --- | --- | --- |
| 0 | Hold | Continue the previous exposure |
| 1 | Drawing | Replace the held label with the prefix before NUL |
| 2, 4 | Inbetween, reverse | Keep the held label |
| 8 | Blank | End the exposure |

MotionCheck and TSF test bit 1 before bit 8. Marker 9 therefore selects a drawing there, fails the STAR single-mark conversion and holds in the SWF timeline writer. [ScoreDocument](../../src/workflow/score.cpp) sets marker 1 on **every** cell in `set_exposure`. Labels accept up to eight non-NUL encoded bytes. `clear_exposure` sets marker 0 and leaves the label bytes intact. Use marker 8 to interrupt a hold. `replace_exposures` changes a rectangle in one history step and preserves destination extensions.

New sheets require six settings and seven visibility slots. Creation sets the first five settings to `1,4,8,2,16`, retains the sixth, clears both cursors and initializes visibility to `1,1,1,0,1,1,1`. Background occupies the first pair of columns when enabled. `score-cut-create` supplies 24 FPS, frame display 8, guide 6 and page 144. Scene and cut come from `text_1c` and `text_28`. Valid values are 1–9999 with up to three letters, uppercased on import. Invalid text becomes zero and integer overflow fails.

Layer insertion, renaming and deletion operate on pairs. Frame edits cover both banks and Voice. `--index -1` appends or deletes from the end. The editor limits the count to the available range and 4–6,000 frames. Even with `--adjust-motion 0`, shortening the sheet drops an FF07 motion whose two anchors lie past the new end. A single outlying anchor moves to the new last frame.

`score-copy` derives numbering on enabled Derived rows from positive Primary anchors and relative steps. Repeated anchors reuse their mapping. A downward step below 1 can raise earlier numbers to keep them positive. Acceptance records one cell revision even when values match. Cancellation publishes nothing. Cursor movement adds no revision. Locks, undo attachments and exchange templates stay outside SXF.

[ScoreWorkflow](../../src/workflow/score_workflow.cpp) opens SXF before trying to associate its parent with a kind 1 or 2 cut. A normal association error leaves the sheet available with `association_error()`. A same-path `save` keeps the child cache. A changed path or explicit `save_as` refreshes the association after writing. `save_interchange` writes CSV or TSF, marks the document clean, preserves history and the SXF path, then refreshes that original association. Explicit `close()` releases the root and flushes pending indexes. Opening or refreshing can write [cut metadata and thumbnails](cut-metadata.md).

## Choose a CSV representation

STAR exports the selected bank as UTF-8 with a BOM, a `Frame` column, one-based rows and expanded holds. Blank ends the hold. Inbetween and reverse display ○ and ●. The [compatibility CSV encoder](../../src/io/score/score_csv.cpp) writes both complete banks around one Voice column, using CRLF, no BOM and the stored bytes at each frame, including retained labels under marker 0. Visibility and layer fields do not filter its output.

For one layer, the compatibility header ends with a comma. For multiple layers it pads with quoted empty cells. The second line holds layer names with empty Frame and Voice fields. For example, a Primary mark 2, dialogue `Hi"!` and Derived label `7` give this layout when decoded.

```text
"Frame","原画","台词","动画",
"","A","","A"
"1","○","Hi""!","7"
```

Default header bytes are `D4 AD BB AD`, `CC A8 B4 CA` and `B6 AF BB AD`. Primary tests bits 2, 4, 8 in that order for `A1 F0`, `A1 F1` and `A1 C1`. Derived checks only bit 8. Otherwise each bank uses the raw label. Names, labels and the first six Voice bytes stop at NUL. Only Voice doubles embedded quotes. `score-csv` rejects CR in a consumed layer name. `score-context` with a CSV destination applies [CP936-aware string expansion](../../src/io/score/score_native_text.hpp) to names, converting CR to CRLF while protecting double-byte pairs.

## Read TSF 5600

[TsfData](../../include/retas/tsf.hpp) represents a big-endian stream beginning at byte zero with `15 e0` (5600), then four `u32` prologue words. `CRTS` and `CRDT` are external metadata. Every following segment has a `u32` payload length and a positional type. [decode_tsf and encode_tsf](../../src/io/score/tsf.cpp) preserve prologue words, binary64 bits, flags, opaque fields, segment suffixes and the file tail. They check counts, remaining bytes and decoded storage before allocating.

In the table, `F` is the source count, `s` is `str16` and `u32[n]` means n consecutive words. Main header strings hold up to 63 bytes each, the comment up to 65535 and other strings up to 255.

| Segment in order | Payload before suffix |
| --- | --- |
| Main | `u32[4]` counts for source, page, extra, item, `u32[3]` width, height and DPI, `u16 flag0, u32 fps, u16 flag1, u32 step, u32 guide, s[10], s comment`, 94 bytes |
| Control | `u32[2], u16[3], u32[4]` |
| Source folder | `s folder, s filename, u32(72), byte[72], u32 tail` |
| Global source | `s name, u32[2], u16, u32[3]`, F records of 108 bytes |
| Each page | `s name, u32[7], u16[3], u32[7]`, F cells of 121 bytes, F pairs of `u32 mode1, u32 mode3`, `u32 tail` |
| Each item | `s name, s path, u32(72), byte[72], u32 child_count, u32[2]`, children, `u32[3]` |
| Each extra | `s name, u32 color`, F transforms of 99 bytes |

A transform has three groups of `u64[3], byte[3]` followed by `u64[2], byte[2]` anchors. Global records append a `u64` and one flag. A page cell contains `u32 exposure`, a transform and two `u64` values each followed by a flag. All cells precede all mode pairs. Each child holds `s name, u32[2], u64, u32[2]`.

### Convert a sheet to TSF

With `L` layers and `F` frames, the standalone writer creates `L+1` pages and items, `L+2` extras and prologue `0, 0, min(L+2,4), min(F,24)`. Page and item zero are `-BG`. Remaining pages take Derived names, while items use `A` through `CV`. Extras are `CAM`, `-BG`, `#01` onward. Non-camera colours cycle through `ffcc33, 00ff00, ff0000, 99ff99, 00ffff, ff00ff, 3399ff, cc99ff`.

The standalone canvas is 720 × 540 at 72 DPI. Main flags are 1 and 3, step 144. Control values are `(0,0) (4,3,1) (0,1,1,0xffffff)`. Transform flags are one and the middle triple holds 100.0. The CAM extra starts with `(360,270,500)` and anchors `(360,270)`. Source folder and filename stay empty. FPS, guide, scene, cut, direction and Derived holds come from SXF. Primary, Voice, Sound, visibility and FF07 stay outside this conversion.

Take the last decimal run of each held label and cap it at 6000. Missing or zero numbers yield zero. Without a suffix use the number directly. Up to two following letters or `+`/`-` pack as `(number << 16) | (second << 8) | first` after uppercasing. `score-tsf` uses `make_tsf_score_scaffold` with ASCII input excluding NUL and CR. `score-context` with a TSF target uses `make_tsf_score`, expands CP936 strings and skips double-byte suffix characters. Both require a NUL within the four scene/cut suffix bytes and at most 32767 direction bytes.

A fresh SWF package supplies the output frame, integer DPI, title and episode to `make_tsf_swf_sidecar`. CAM uses truncated half-dimensions. Excluding exact `-LO` and `-BG`, `G` eligible empty groups give `max(L+1,G+1)` items. Each group overwrites item 1 without advancing, so the last group wins. STAR finish export then has its own material mapping for image deliveries. It orders Derived pages by the actual project stage, aligns items with pages, fills image names, dimensions and DPI, and appends unexposed folders after timing columns. Missing drawings remain blank in this projection.

See [SXF fixtures](../../tests/score_codec_contracts.cpp), [editing and undo](../../tests/score_document_contracts.cpp), [objects](../../tests/score_objects_contracts.cpp), [CSV bytes](../../tests/score_csv_contracts.cpp), [TSF records](../../tests/tsf_contracts.cpp) and [STAR delivery tests](../../tests/studio/finish.cpp).
