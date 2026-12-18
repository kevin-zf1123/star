# TSF 5600 Contract

This document describes the raw TSF 5600 codec and the bounded SXF-to-TSF scaffold exposed by `retas_core`. It is an English contract for the current implementation. The format evidence comes from the PaintMan writer's exported ASM and a 45,000-byte native TSF; the codec behavior comes from the checked-in C++ implementation and tests.

## Scope and ownership

The TSF codec owns an in-memory typed representation of the raw stream. It reads and writes bytes supplied by its caller; it does not discover companion files, open a native Save As workflow, or launch CoreRETAS. `make_tsf_score_scaffold()` creates a new, lossy model from selected fields in an already-decoded `ScoreData`.

PaintMan's native SWF export can write TSF sidecars beneath a selected CutFolder. Static analysis also identifies a CoreRETAS File > Open path that admits `.tsf` and dispatches a raw 5600 document reader. This establishes a reachable native consumer path, not a verified interactive CoreRETAS rendering result. The native PaintMan writer and CoreRETAS consumer communicate through a filesystem file; there is no in-memory handoff in the examined writer path.

The command-line operation `score-tsf` decodes an SXF input, builds the scaffold, encodes TSF, and atomically writes the caller-selected `.tsf` output path. It does not copy or materialize external assets. This operation is separate from PaintMan's CutFolder UI and its sibling-file naming lifecycle.

## Wire layout

The stream begins at byte zero. `CRTS` and `CRDT` are file-service metadata, not an eight-byte file prefix.

| Order | Encoding | Contents |
| --- | --- | --- |
| Header | fixed bytes `15 e0` | The codec reads these as big-endian API value `0x15e0` (logical version 5600). The native little-endian read first sees `0xe015` and its archive byte-swap yields `0x15e0`. |
| Prologue | four big-endian `u32` | Preserved producer values; canonical scaffold values are `(0, 0, min(page_count + 1, 4), min(source_count, 24))` |
| Main | big-endian `u32` length, then payload | Counts, canvas and timing values, ten counted strings, comment, 94 opaque bytes, retained suffix |
| Fixed control | big-endian `u32` length, then payload | Two `u32`, three `u16`, four `u32`, retained suffix |
| Source folder | big-endian `u32` length, then payload | Two counted strings, `u32` metadata-width marker `72`, 72 opaque bytes, tail `u32`, suffix |
| Global source | big-endian `u32` length, then payload | Name, fixed header fields, one 108-byte record per source, suffix |
| Pages | one length-prefixed payload per page | Name, 62-byte fixed block, one 121-byte cell per frame, per-frame mode pairs, tail `u32`, suffix |
| Items | one length-prefixed payload per item | Name and path, width marker `72`, 72 metadata bytes, child count and records, three tail `u32`, suffix |
| Extras | one length-prefixed payload per extra | Name, color `u32`, one 99-byte transform per source, suffix |
| Tail | remaining bytes | Preserved file-level trailing bytes |

Each segment length is an unsigned big-endian `u32`. Segments have no type tag; their positions and the four counts in Main determine their families. The fixed segment order is Main, fixed control, source folder, global source, all pages, all items, then all extras. The reader rejects truncation, count disagreement, unsupported metadata widths, and malformed known record layouts.

The wire begins with the fixed signature bytes `15 e0`; the codec reads that pair as big-endian `0x15e0`. Native archive code reads the pair as little-endian `0xe015` and swaps it to the same logical version. All following integer fields and IEEE-754 binary64 bit patterns are big-endian. Counted strings use a big-endian `u16` byte length followed by exactly that many raw bytes. The ten Main header strings are limited to 63 bytes by the known writer profile; the comment can use the full `u16` transport range of 0..65535 bytes. Folder, file, item, child, and family names use the corresponding bounded writer profiles. The codec preserves string bytes; it does not decode or normalize a legacy Japanese character encoding.

Each page stores all 121-byte cell records first. It then stores an eight-byte pair for each frame, interleaved as `mode1[j], mode3[j]`, followed by the next frame's pair. A cell is not 129 bytes: the cell is 121 bytes, and its associated eight-byte mode pair brings the combined per-frame page data to 129 bytes. The mode values are not encoded as two whole arrays.

The payload fields have these exact orders:

| Payload | Field order |
| --- | --- |
| Main | Four counts (`source`, `page`, `extra`, `item`) as `u32`; width, height, DPI as `u32`; `flag0` as `u16`; FPS as `u32`; `flag1` as `u16`; step and guide as `u32`; ten `str16` header strings; one `str16` comment; 94 raw tail bytes; suffix |
| Fixed control | Two `u32`; three `u16`; four `u32`; suffix |
| Source folder | `str16` folder and filename; `u32(72)`; 72 raw metadata bytes; tail `u32`; suffix |
| Global source | `str16` name; two `u32`; one `u16`; three `u32`; `source_count` records; suffix |
| Page | `str16` name; seven `u32`; three `u16`; seven `u32` (62-byte fixed block); `source_count` 121-byte cells; `source_count` interleaved pairs of `u32`; tail `u32`; suffix |
| Item | `str16` name and path; `u32(72)`; 72 raw metadata bytes; child count `u32`; two `u32`; child records; three tail `u32`; suffix |
| Extra | `str16` name; color `u32`; `source_count` transform records; suffix |

The global source record is a transform (three groups of three `u64` values plus three flag bytes, then two anchor `u64` values and two flags), followed by a final `u64` and flag byte: 108 bytes total. Each page cell adds exposure `u32`, a 99-byte transform, percent `u64` plus flag, and final `u64` plus flag, for 121 bytes. Each extra transform is the same 99-byte transform without a final scalar. An item child contains a `str16` name, two `u32`, one `u64`, then two `u32`; its size is 26 bytes plus the name bytes.

## Public C++ API

```cpp
TsfData decode_tsf(std::span<const std::uint8_t> bytes);
Bytes encode_tsf(const TsfData& data);
TsfData make_tsf_score_scaffold(const ScoreData& score);
```

`decode_tsf()` and `encode_tsf()` implement a typed transport round-trip. The data model retains the raw prologue, opaque fields, per-record flags, section suffixes, and final file tail. A caller can edit represented fields and serialize the rest unchanged. The format version must be `0x15e0`; folder and item metadata-width markers must be 72, and family record counts must agree with Main.

The TSF reader checks file size and decoded storage separately. Source, page, item, extra and child counts must fit their unsigned 32-bit fields and the remaining input before allocation.

`make_tsf_score_scaffold()` requires 4..6000 frames, 1..100 layers, a positive FPS, and exactly one Derived row per layer. It builds `source_count = frames`, `page_count = layers + 1`, `item_count = layers + 1`, and `extra_count = layers + 2`. The first page and item use `-BG`; page names for the remaining pages come from Derived rows, while item names are allocated independently as `A` through `CV`. Extras are `CAM`, `-BG`, then `#01` onward; the non-camera extras use the literal `u32` cycle `{0x00ffcc33, 0x0000ff00, 0x00ff0000, 0x0099ff99, 0x0000ffff, 0x00ff00ff, 0x003399ff, 0x00cc99ff}`.

The scaffold uses a 720x540 canvas at 72 DPI, Main flags `1` and `3`, step `144`, fixed-control values `(0, 0; 4, 3, 1; 0, 1, 1, 0x00ffffff)`, and global name `CAM`. It emits default transform bit patterns with the three group flag triplets and two anchor flags set to one. The middle transform group stores binary64 `100.0` in all three slots. The CAM extra stores `{360.0, 270.0, 500.0}` in its first group and `{360.0, 270.0}` in its anchors; this contract leaves those raw values semantically unnamed. Other emitted records use the current zero/identity defaults. Score settings, visibility, cursors, Primary cells, and other Score metadata are not projected.

The scaffold projects FPS, guide line, the signed numeric prefixes and permitted suffixes of Scene/Cut, the direction comment, Derived row names, and Derived exposure labels. Exposure labels are scanned through their final decimal run; the projected value is capped at 6000. Up to two immediately following ASCII letters, `+`, or `-` are retained in the native packed suffix, with lowercase letters uppercased; scanning stops at the first other byte. Bytes after the first NUL in the fixed label are outside this projection. A keyed Derived cell updates the held label; marker bit 8 clears it, while other unkeyed cells keep the prior label. It ignores Primary row contents, row fields, cursors, settings, visibility, frame-display/page values, voice, sound references, and FF07 objects. It does not mutate the input. Thus the scaffold is not a lossless SXF conversion or a full native TSF document editor.

The source-profile checks are deliberately narrower than the independent transport codec. Scaffold strings must contain ASCII bytes only and may not contain NUL or carriage return. Direction is limited to 32,767 bytes, matching the recovered native signed-size boundary. Scene and Cut suffix bytes after their four-byte signed big-endian number must reach a NUL terminator; the bytes before that terminator must satisfy the scaffold's ASCII rule. The generic TSF codec can still transport a comment of up to 65,535 bytes because it does not apply native C-string semantics. Main header strings are at most 63 bytes; folder, filename, source, page, item, child, and extra names are at most 255 bytes in the represented writer profile.

## CLI use

The production CLI accepts the input path, output path, and operation in that order:

```sh
build/macos-arm64/paintman_process input.sxf output.tsf score-tsf
```

The output path must have the `.tsf` extension. On success the command prints a JSON summary containing the operation and projected frame, page, item, and extra counts. The CLI writes through its atomic file-save path: it builds and encodes the complete output before publishing the requested target. Invalid SXF, an invalid scaffold input, an encoding failure, or an invalid output extension returns an error without publishing partial TSF bytes.

## Native behavior and evidence boundary

The native PaintMan writer creates and writes the requested target directly. If model construction or writing throws, the outer `sub_4F9FB0` catch-all checks whether the target exists and calls `RCFilePath::Delete(0)` before rethrowing (PaintMan Win32, especially `407847-407866`). The delete call is not checked, so the source proves an attempt to remove an existing target, not that the operating system always removes it; exact bytes after each failure point are unverified. The inner `sub_4F3620` writer has no temporary sibling or atomic rename (`394780-395046`). The export wrapper's TSF branch calls the builder without checking a success result (`409119-409129`). A later sidecar failure does not roll back earlier completed outputs.

The archived writer handoff note's statement that no target delete occurs in `sub_4F9FB0` is superseded by the catch-all ASM path above; inspecting only the inner `sub_4F3620` writer misses this outer cleanup. The modern CLI encodes the complete stream and publishes it through `write_file_atomic()`. Before a successful rename, a CLI error removes its temporary file and leaves the prior target untouched. This is intentionally safer than the native builder's delete-attempt behavior, not a claim of native failure parity.

The native export path obtains TSF source entries from its CutFolder/SWF export workflow and derives sibling `.tsf` paths. The fresh direct-SWF package route now discovers direct SXFs, clones output-root metadata and projects the associated empty output groups; the standalone APIs retain their original scope. The package does not drive the UI lifecycle. CoreRETAS's statically reachable open path reads the raw stream, but an original-runtime pixel comparison and complete end-to-end import/render test have not been established here.

## Focused validation

The codec contract target is `paintman_tsf_contracts`. The CLI integration target is `paintman_process_cli_contracts` when Qt Core is available. On a configured macOS build:

```sh
cmake --build build/macos-arm64 --target paintman_process paintman_tsf_contracts paintman_process_cli_contracts
ctest --test-dir build/macos-arm64 -R '^(paintman_tsf_contracts|paintman_process_cli_contracts)$' --output-on-failure
```

The TSF direct contract test uses independently assembled literal wire data and checks byte-exact decode/encode behavior plus malformed/resource-boundary rejection. The 3,396-byte source-derived literal is not a native runtime golden. The 45,000-byte fixture comes from an earlier PaintMan capture; the current macOS direct run also decoded and byte-exactly re-encoded that fixture. This validates the captured artifact against the codec, not a new native-runtime run. The CLI contract checks the production subprocess path. These checks establish codec and command behavior on macOS; they do not establish Windows/FreeBSD execution, native UI behavior, or complete PaintMan 6.6.0 parity.

## Standalone Score Save As

The production Score window now offers TSF Save As through
`ScoreDocument::save_interchange()` and `make_tsf_score()`. This is the recovered
standalone `sub_4F9FB0` branch with no CutFolder host. It constructs the same
native default 720×540/72-DPI model and families described above, consumes all
Derived exposure holds/names, General numbers/FPS/guide and direction, and
writes the complete 5600 stream. It does not read live Primary/Voice/Sound/FF07;
the defaults are the native conversion rule, rather than substituted transforms
for those collections. `4F39D0` leaves model `+1072` empty, so `4F1620` emits empty
folder/filename strings in this standalone branch. The destination filename
passed to the temporary constructor does not establish a live Score binding.

The new projection accepts native CP936 bytes, expands stored RCString CR to
runtime CRLF, preserves DBCS pairs, and skips DBCS suffix characters before
packing up to two ASCII exposure suffix slots. Checked string/resource limits
still reject unsafe native buffer domains. `make_tsf_score_scaffold()` and the
stateless CLI retain their original strict ASCII contract.

Successful ordinary TSF Save As clears dirty while preserving the SXF path,
live content, sound binding and undo/redo. It is excluded from Recent. The modern
writer atomically replaces the target; it intentionally preserves an old target
on failure instead of reproducing the legacy delete-attempt path. CutFolder
asset discovery and sidecar export remain separate workflows. Current focused
UI/I/O validation is recorded in the [file workflow contract](file-workflow-contract.md).

## Fresh direct-SWF sidecars

`make_tsf_swf_sidecar(score, context)` is the associated branch used by
[`export_cut_folder_swf_package`](cut-folder-swf-export-contract.md). Its context
contains output Frame width/height, truncated DPI, runtime title/episode and the
sorted output group names. The package applies output MN6 Save/reload string
projection before supplying title/episode, including edits containing CR.
It consumes the original Score's General/direction/Derived content through the
same native byte-string rules as standalone Save As. Source data is unchanged;
Primary, Voice, Sound and FF07 remain outside the native projection.

Fresh SWF folders have no readable image children. Exact `-LO` and `-BG` are
excluded from item counting/filling; `item_count=max(L+1,eligible_groups+1)`.
Each empty group overwrites item1.name without advancing the native ordinal,
so the final eligible group wins. Remaining items use constructor names; all
paths/children/metadata/tails, including the source-folder segment, stay zero.
CAM uses integer half-Frame dimensions before double conversion. Default item
prefixes retain byte wrapping: index4992 is FF5A,4993 is A,5018 is Z,5019 is
0141 and9999 is C04F. Up to9999 eligible groups are admitted; reserved names do
not consume that limit. Source SXF discovery, raw copy, sibling naming,
output empty CF06 creation and explicit lifecycle are owned by the package.

This is the complete fresh direct mode2 CoreRETASScore branch. The package also supplies optional Score white lists.
ScoreImage generation and UI remain separate work; it does not establish
original CoreRETAS import/render or Windows/device validation. Focused tests
extend the independent literal scaffold with associated fields, group counts,
empty-item behavior, integer centers and wrapped names, and run the actual
package CLI alongside the existing TSF transport suite.
