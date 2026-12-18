# CutFolder direct SWF channel export contract

`export_cut_folder_swf` and `cut-export-swf` export complete vector movies for the expanded CutFolder groups in selected channels. Geometry and materials follow the [single-document SWF contract](swf-export-contract.md); this route uses consecutive CF06 entries rather than the raw-label cache in the [Score timeline contract](score-swf-export-contract.md). The [Chinese mirror](zh/cut-folder-swf-export-contract.zh.md) follows this English contract.

## API and native profile

```cpp
std::vector<CutFolderSwfResult> export_cut_folder_swf(
    const CutFolderRoot&, const std::filesystem::path& output_root,
    std::uint32_t channels,
    BatchImageCodecs = default_batch_image_codecs(), std::stop_token = {});
```

The caller provides an already expanded root and keeps it stable through return. The exporter snapshots all group indexes and input paths before calling a codec, reads the indexed sources and publishes movies. Root metadata, in-memory CF06, source data and their histories remain owned by the caller. The exporter does not expand or close the root.

This is the native direct-vector mode2 channel route with the four Score-dependent gates disabled: `RegistedScore`, `EnableScoreLayer`, `CoreRETASScore` and `ScoreImage`. It represents an executable native branch, not the original dialog's default batch profile; native `CoreRETASScore` defaults to1. The API does not expose those gates. The package API below adds the outer metadata, model-binding, SXF, TSF and optional Score-filter lifecycle. Score images remain a separate route; successful movie generation alone does not imply a complete package.

Kind1 accepts mask bits1/2/4/8 and visits selected channels in that order, preserving each cached group's order. Mask0 selects none; other bits reject. Kind2 forces channel8 even for mask0. Name-derived flags on kind2 children such as `-LO` and `-BG` do not reclassify their channel.

| Channel | Source set | Output path |
| --- | --- | --- |
| 1 | Layout | `OUT/<Cut>/-LO/<raw group basename>.swf` |
| 2 | BG/common | `OUT/<Cut>/-BG/<raw group basename>.swf` |
| 4 | Key | `OUT/<Cut>/-Key/<raw group basename>/<raw group basename>.swf` |
| 8 | Inbetween; all kind2 groups | `OUT/<Cut>/<raw group basename>/<raw group basename>.swf` |

`-LO`, `-BG` and `-Key` are path components. The mode2 writer uses the original group basename directly; the raster filename helper's `Layout→LO`, `BG` and numbered-cel normalization does not run here. Each result reports channel, source folder, movie path, generated status, bytes and emitted frame count.

## Sequence and serialization

Every stored CF06 entry is visited in physical index order, including duplicate filenames. Its saved filename supplies the source path. The entry's number and position do not select, sort or deduplicate frames. A missing file or a successfully decoded document without a visible exact Line/Paint root contributes no frame and does not clear prior placements. Every eligible root contributes one frame, including valid empty geometry. A repeated CEL is loaded and defined again; this route has no cel cache.

The first eligible document initializes the stage from its Frame rectangle, including signed integer half-width/height truncation. Later documents keep that stage and calculate their own Frame origin, owner DPI and scale. Before each later eligible frame the writer removes all prior placements, defines all eligible children, places their characters and emits ShowFrame. The movie uses a white background, fixed12 FPS and only the emitted frames in its header. With no eligible root it returns no movie and preserves any prior file. Character numbering starts locally at zero for each group, matching normal completed native exports while excluding failed native global-counter residue.

Source files decode through the supplied `BatchImageCodecs`; the exporter uses the vector archive rather than rendering source pixels. Raw graph selection, child order, materials, ID holes, bit widths, numeric conversion and unsafe-reference rejection follow the shared serializer contract.

## Safety, publication and failure

The source snapshot, path admission and accounting are shared with Score timeline export. It protects root metadata/management, model bindings, every expanded CF06 and all indexed files, including unselected channels. Before the first decoder, all prospective outputs are checked against that complete source set. Direct file checks, ancestor symlink rejection, hardlink identity checks, cancellation and publication rechecks apply. Paths use the bounded native ASCII profile and the existing `/tmp` and `/var` system-alias exceptions. Concurrent filesystem mutation is outside the guarantee.

Complete group generation precedes directory creation and atomic replacement. Existing directories and unrelated content survive. No emitted movie creates no new directory, and leaves any existing output untouched. This deliberately differs from native `NoCreateNoImageFolder`, whose directory gate uses the raw CF06 entry count, not the eventual emitted-frame count. A modern decoder, serializer, resource or publication failure stops the call; the current group's prior file and earlier completed files remain. Native ordinary-error logging/continuation with partially accumulated tags and global IDs is not reproduced. There is no whole-directory transaction.

All groups share storage and work accounting for metadata, reads, decoded documents, traversal, serialization and output. Each group checks its index count and the 16-bit movie frame count. The initial positive fixed16 stage, wire, graph, style, coordinate and character-ID limits of the shared serializer apply. Codec adapters enforce their own memory limits.

## CLI and validation boundary

```sh
build/macos-arm64/paintman_process CUT/CUT.mn6 OUT cut-export-swf \
  --swf-channels 15 --model-root 'C:\ScoreCut' \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41 \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41 \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41
```

The channel mask, model root and nine accepted resource labels are required. `--model-location native-path host-path` and `--cf6-image-extension ext` may repeat; otherwise readable codec extensions populate discovery. The CLI loads MN6/MNG, expands all groups, runs the const exporter and explicitly closes the root. Root loading and Close retain existing thumbnail/CF06 housekeeping writes. JSON reports `operation` and `movies`; output paths are escaped. `-`, repeated singleton options, unknown mask bits and unrelated operation options reject.

Static evidence is PaintMan6.6.0.0 x86 exported ASM: `684D40`1068313–1069393 for source order, channel paths and mode2 dispatch; `6891D0`1075182–1075335 for Frame initialization and per-cel frames; `6857D0`1069878–1070185 for channel order and the separate wrapper/sidecar phases; `6813D0`1062896–1062922 for the four-gate source-list preparation. rcwCmn `operator+=`62493–62600 and64151–64189 insert a path delimiter. Native ordinary-error continuations are1068797–1068863 and1069171–1069204; finalizer ID reset is1354099.

Focused tests compare independently composed complete sequence bytes, mixed owner DPI, no-cache redefinition, missing/non-vector skips, valid blank frames, all channel paths, kind2, duplicate/unsorted CF06, output/input aliases, cancellation, failures within and after a group, and the actual production CLI. They also retain the Score timeline and single-document suites as consumers of the shared serializer. Validation runs only reconstructed macOS CPU core/CLI; it does not execute original software, SWF players, Windows, UI/UX, pens, mouse control or devices.

## Fresh direct SWF packages and CoreRETAS sidecars

`export_cut_folder_swf_package(root, OUT, options, codecs, stop)` completes the native mode2 outer branch with `ScoreImage` disabled. Its optional Score filters are described below. Options contain the channel mask, `export_whole`, `core_retas_score`, `no_create_no_image_folder`, and the native Win32 spelling of the output CUT directory. Source native spelling comes from the loaded root. The API defaults `export_whole=false` and `core_retas_score=true`, matching the recovered constructor values. The CLI requires the three existing boolean flags explicitly; the new white-list flags default to off. This route requires `OUT/<Cut>` to be absent; it rejects an existing CUT before decoding or publication. Native destructive removal/replacement of an existing CUT is outside this safety profile.

The exporter discovers visible direct regular `.sxf` files, matching the extension without case and preserving host enumeration order. It does not recurse or sort. Native discovery follows Win32 enumeration and the hidden attribute; portable discovery also treats leading-dot names as hidden. It snapshots and protects all discovered paths and raw bytes before image codec callbacks. Successful SXF decoding supplies the TSF list; malformed SXFs receive a per-source load error and are still copied byte for byte. No Score Save As, sound binding resolution, SXF re-encoding or history mutation occurs. Source discovery is frozen once for deterministic portable execution; the native worker independently enumerates again for copying. Filesystem enumeration/read failures stop the modern call, whereas the native enumeration catch keeps a prefix and the shell copy may ignore failures.

All selected movies are prepared before publication. Directory creation follows the native raw CF06 entry-count gate: when `no_create_no_image_folder` is false every group admitted by the Score gate gets its directory; when true, a positive source entry count still creates it even if no frame is emitted. Zero-count groups are omitted. A generated movie always has its directory. The channel-only API retains its existing emitted-movie policy.

The output MN6 is a native runtime clone, with version0100, kind2, fresh `field_54=1` and selected model0. Root text fields, fields34/38, paper, every category and child, and every pencil group/stroke/point are retained through the existing native save profile. Category names are the loaded runtime names, not regenerated resource defaults. When `export_whole=false`, lengths6..9 become positive zero with unit1 while their reference DPI bits remain current; other paper fields are unchanged. The serializer uses the native pencil canvas/coordinate-width rules. MNG tags1/2 use Frame lengths4/5 at the main DPI, tag3 truncates that DPI, tag4 retains field38, and tags5..8 contain text04/10/28/1c. Movie FPS12 does not replace root timing fields.

Models retain their records and external bindings; image payload files are never copied. The native case-insensitive substring gate and relative/remake arithmetic rebase a source-root match onto the new root. The existence check occurs after movie/directory generation and before SXF copying: a generated movie or directory can preserve a rebound reference; an absent candidate clears only that binding. An empty relative path denotes the new root itself. The portable implementation admits candidates under the new root and unchanged external locations with a known host identity; ambiguous remapped drive/parent locations reject. The MN6 serializer then writes the binding with its ordinary native relative-path rules.

For each decodable Score when `core_retas_score` is enabled, the sidecar keeps the original source basename and replaces its extension with `.tsf` beneath the output CUT. It uses the original Score data and the output root association. `make_tsf_swf_sidecar` projects Frame width/height, truncated DPI, text04/text10 after output MN6 Save/reload string projection, Score FPS/Scene/Cut/direction and Derived exposures. CAM centers and anchors use integer `width >> 1` and `height >> 1` before conversion to double. The folder segment remains empty with zero metadata/tail.

A fresh output contains only SWF movies in its image groups. Flash's native descriptor flags0x22 do not satisfy the readable image registry's required0x10 flag, so no SWF becomes a CF06 child. The package projects kind2 expansion of its planned directories: exact root `-Key` is skipped, names sort by the existing reserved rank and ASCII case-insensitive fallback, and every admitted group receives an empty native CF06 when at least one TSF is requested. No successfully loaded Score means no output CF06 side effect. TSF excludes exact `-LO`/`-BG` from both the item count and fill loop. It sets `item_count=max(L+1, eligible_groups+1)`; every empty eligible group overwrites item1's name without advancing the ordinal. The last eligible name wins, and other items keep their constructor names. Child/path/metadata/tail fields stay zero. Default names retain native byte-prefix wrapping, including indices4993..5018 returning to single letters. No SWF metadata reader or fabricated child dimensions are introduced.

Initial metadata, movie, SXF and TSF names, directory/file conflicts and native case aliases are registered before the first image decoder. Derived empty-CF06 targets are added after movie preparation; every target is checked before the first publication. Complete preparation precedes the first directory creation. Publication is movies, MN6, MNG, raw SXFs, empty output CF06 files, then TSFs, using atomic files and source-identity rechecks. Later I/O failures retain the completed prefix and created directories; there is no rollback. Generation/validation/cancellation failures during preparation publish nothing. Storage and work accumulate across groups. SWF, SXF, TSF and the individual image codecs check their own fields and buffers.

```sh
build/macos-arm64/paintman_process CUT/CUT.mn6 OUT cut-export-swf-package \
  --swf-channels 15 --model-root 'C:\Source\CUT' \
  --output-model-root 'C:\Output\CUT' \
  --export-whole 0 --core-retas-score 1 --no-create-no-image-folder 1 \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41 \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41 \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41
```

Existing model-location and image-extension options also apply. JSON adds `directory`, `mn6`, `mng` and per-source `scores` containing source/copied paths, optional `tsf_path`, and `load_error`. As with the channel CLI, source root load/expansion/explicit Close retain their established housekeeping behavior. The exporter owns no live output root or pending child owners on return.

Static PaintMan evidence: `4CD350`333165–333343 clones categories/models/pencils/RootInfo and writes metadata; `4C52C0`319544–319589 excludes field54; `4CA750`328689–328934 rebases model bindings; `6857D0`1069996–1070100 orders margin changes, metadata and raw SXF copying; `680FF0`1062538–1062615 supplies Score gating/naming; `4F9FB0`406929–407795 supplies association, fields, groups and release. `4CCE40`332708–332774 and `4C8A20`325855–325879 establish initial empty CF06 and Open-time publication. `4CD890`333852–334075 supplies kind2 directory expansion/sorting. `684D40`1068582–1068599 supplies the raw entry-count directory gate. rtwUtl16540–16580 supplies wrapped default item names.

Focused package tests check raw malformed/valid SXF copies, discovery, model existence timing, metadata/margins/pencils/categories, independent empty-CF06 bytes, associated TSF fields/holds/empty-item behavior, sidecar-off behavior, callback snapshots, pre-cancellation, codec failure, fresh-target/name rejection and the actual CLI. TSF tests extend an independent literal scaffold and check wrapped constructor names and resource boundaries. All execution remains reconstructed macOS CPU core/CLI; original software, Windows, UI/UX, devices and CoreRETAS import/render remain unrun. Ordinary raster-worker ScoreImage output uses the separate [page export API and CLI](score-page-export-contract.md); the mode2 no-writer boundary below excludes a page-SWF encoder requirement.

## Score white lists for direct channels

Package options `registed_score` and `enable_score_layer` default to false,
retaining the preceding package profile. The CLI accepts optional
`--registed-score 0|1` and `--enable-score-layer 0|1`; this preserves the original
native spelling. Either filter prepares the source Score list even when
CoreRETASScore is off. If that list is empty, including when every SXF fails
loading, both filters are bypassed. Layout/BG channels1/2 always bypass them.
Kind2 still forces Inbetween/channel8, including groups named `-LO` or `-BG`;
TSF's separate reserved-name exclusion does not apply to these filters.

For Key/channel4 the bank is Primary; for Inbetween/channel8 it is Derived.
The group basename is compared with runtime Score row names without ASCII case.
`enable_score_layer` takes each Score's first same-name row, then admits the
group if any such row has a nonzero field. A later enabled duplicate in the
same Score cannot replace its first disabled match. Failure skips the entire
group before directory creation and decoding; its result reports
`filtered=true`, `generated=false` and zero bytes/frames.

`registed_score` admits an individual CF06 entry only when its nonempty runtime
number equals some raw label in any same-name row of any loaded Score, ignoring
ASCII case. It searches every duplicate row and every frame regardless of row
field, marker or exposure hold. It does not parse numeric values or use the
group's numeric-match flag: `001` differs from `1`. A label ends at its first
NUL or at all eight wire bytes. The native twelve-byte in-memory cell has two
zero padding bytes after those eight; wire cell extensions are skipped and do
not continue the label. A raw label containing CR is not expanded; the already
loaded CF06 number may contain CRLF, and these do not compare equal.

The two predicates are independent: one Score may supply the enabled row and
another the registered number. Group admission precedes the native raw-entry
count directory gate. Entry rejection precedes the image decoder and emits no
frame; a positive original CF06 count can still create an empty directory when
every entry is rejected. The source paths and both Score banks are frozen
before codec callbacks, with the existing cumulative budgets. Comparison uses
the bounded modern ASCII profile: every scanned bank row name passes the
native ASCII archive string projection; matched-row raw-label prefixes and
candidate CF06 numbers must be ASCII. Unsupported
non-ASCII comparison inputs reject before publication. Non-ASCII text used only
by the TSF branch keeps that branch's existing contract.

The result's `filtered` flag identifies whole-group rejection; it remains false
for an admitted group with no surviving frames. CLI JSON includes this field
for every movie. TSF/model-binding preparation sees the directories and movies
that survive group admission. Raw SXF copying continues to include all
visible discovered files, independent of either filter.

Static evidence: PaintMan `684D40`1068503–1068546 supplies the group gate and
1068662–1068711 the entry gate; `6815C0`1063115–1063146 and
`4F73E0`401745–401793 establish first-match row fields; `681620`1063160–1063245
and `4F9470`405589–405657 establish literal raw-label white lists. The old
reverse-engineering note calling these helpers collision checks is superseded
by these callers and consumers. `4F6AD0`400624–400644 reads marker plus eight
raw bytes and skips wire extensions. `4FCB80`411547–411551 and the rtAlloc
VirtualAlloc path establish the zero-padded native twelve-byte cell.

Focused tests cover all four flag combinations, independent banks and Scores,
first duplicate versus all duplicates, marker0/8 and disabled rows, leading
zeros, case, full eight bytes, NUL suffixes, wire extensions, raw CR, empty
numbers, no/all-failed Scores, kind2 reserved names, raw-count directories,
callback snapshots, decoder call counts, sidecar interaction and actual CLI
flags. These are reconstructed core/CLI checks against static original
behavior, with the same excluded runtime/platform/device validation as above.

## Native mode2 ScoreImage writer boundary

The original mode2 ScoreImage branch is not a missing page-SWF encoder. In the
bundled registry, a page that reaches its ordinary Save call has no compatible
writer and produces no file. This result is limited to the examined mode2
caller and installed descriptors. It is not a claim that the complete native
ScoreImage function always succeeds or always behaves as a no-op.

`6857D0` fixes the mode2 output extension to the C string `swf` at PE address
`0x9E7370` (PaintMan ASM1069520–1069533), then passes it to `6824A0`
(1070172–1070185). The latter visits the already loaded source Scores, uses the
source SXF basename and names one page `name.swf`, or multiple pages
`name_1.swf` onward, directly in the output CUT (1064752–1064764,
1064931–1064980). It calls ordinary document Save `445560`, which dispatches to
`443B90` (111484–111489). That function queries
`7522B0(path, category=1, required_flags=0x20)` (109164–109175).

The descriptor filter requires both `(category & descriptor_flags) != 0` and
all required flag bits (1399851–1399857). Bundled Flash advertises flags0x22
(Flash Win32), so its category bit1 is absent even
though0x20 is present. No matching descriptor means `443B90` returns0 without
entering image/plugin writing (109289–109302). `445560` restores its prior path
and returns0 (111490–111504,111710–111711). `6824A0` ignores that return and
continues to the next page (1064977–1064989). The direct vector movie writer
is a separate path and remains functional; it is not selected for this raster
page document. Adding a bitmap SWF, changing the extension to PNG or invoking
the Flash plugin would invent a new route rather than fill this native gap.

Before reaching Save, native ScoreImage calculates page bounds through
`501210`, creates a32-bit bitmap, white-fills and draws through the same
`504530` used by ordinary printing, then wraps the bitmap as a144-DPI
`0x10000100` raster document (1064767–1064850,424999–425054). `681120` copies
bottom-up bitmap rows into clipped raster blocks, forces alphaFF and copies BGR
without mixing (1062744–1062804). Source title/episode belongs to the source
Score association, not the cloned output root. These preparation steps do not
prove a successfully written page file.

The examined `5001A0` constructor initializes its document and three fonts,
but leaves print fields+0x38/+0x3c unwritten (418131–418209). ScoreImage then
reads those fields for paging and geometry without the settings assignment
present in ordinary printing (418316,420069,1064735–1064766). The PE
instructions confirm this uninitialized-state domain. Thus neither a fixed
six-second layout nor AllFrame=false can be recovered as its deterministic
default, and font/GDI/allocation or other preparation failures may precede
Save. The branch must not be simplified into an unconditional successful
no-op.

The current package profile keeps `ScoreImage` off. No generated page-SWF is required for parity with this bundled mode2 writer path. Ordinary raster-worker ScoreImage output with a compatible extension uses the separate [page export API and CLI](score-page-export-contract.md), with explicit layout inputs and a portable font renderer. Its Qt output does not establish an original GDI/font golden. The mode2 boundary is established by static ASM and PE bytes; original runtime, UI, Windows and device validation remain outside it.
