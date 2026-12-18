# Score raster page export

`export_score_pages` renders ordered, registered Score sources into ordinary image files. It implements the page producer used by PaintMan's ordinary CutFolder raster worker. The [Chinese mirror](zh/score-page-export-contract.zh.md) follows this contract. Vector timelines and the mode2 `page.swf` writer boundary remain in the [CutFolder SWF contract](cut-folder-swf-export-contract.md).

## Interface and ownership

```cpp
struct ScorePageSettings { int three_seconds, all_frames; };
struct ScorePageFont {
    std::string family{"MS UI Gothic"};
    int dpi{96}, screen_dpi{96};
};
ScorePageLayout score_page_layout(const ScoreData&, int page, ScorePageSettings);
DocumentData render_score_page(const ScoreData&, int page, ScorePageSettings,
    const ScorePageMetadata&, const ScorePageFont&, std::stop_token = {});
std::vector<ScorePageResult> export_score_pages(
    std::span<const ScorePageSource>, const std::filesystem::path& output_directory,
    ScorePageSettings, const ScorePageFont&, std::string_view format,
    BatchImageCodecs = default_batch_image_codecs(), std::stop_token = {});
```

Page indices are zero-based. `ScorePageSource` borrows a `ScoreData`, supplies its source filename and source-associated title/episode, and lists any additional files to protect. The exporter copies every Score, metadata value, protection path and font environment before the first font or codec callback. Input owners must remain stable during that initial copy. The standalone renderer borrows stable inputs until return. Neither API edits source Score data or history.

The layout flags are required inputs; any nonzero integer enables the branch. The original `CScorePrint` constructor leaves both fields uninitialized, and ScoreImage does not assign the settings used by ordinary printing. There is consequently no recovered deterministic ScoreImage default. The API represents an explicitly accepted state of those fields.

## Pages and drawing

For layer count L, set `group = three_seconds ? 16 : 8`, `g = (L + group - 1) / group`, and `r = group * g`. A column contains `72*g` frames. A page contains one column in three-second mode and two otherwise. The fixed72 is independent of Score FPS. Page count is `(frame_count - 1) / capacity + 1`. AllFrame extends the last page's drawing range to its capacity without increasing page count.

| Layout | Width | Height |
| --- | --- | --- |
| Three-second | `52*r + 484` | `301 + 1584*g` |
| Six-second | `104*r + 519` | `301 + 1584*g` |

The page contains title/episode, scene/cut, seconds/remainder, page/count and direction, followed by Primary, voice, Derived and camera lanes. Numeric ASCII episodes use the bundled `第 %d 话` resource. A nonempty episode adds one space before the title; an empty episode adds none. Metadata comes from the source root's `text_04` and `text_10`. An unassociated Score has empty title/episode. The bundled CP936 resources supply lane and metadata labels, including `摄像机`.

The drawing stream preserves the metadata boxes and their y16 dividers, separate numeric halves and line separators, header positions, actual-layer dividers, even absolute frame numbers and distinct ordinary/guide/second/final-frame lines. Primary exposure labels use9-point bold; Derived and other small labels use9-point regular; metadata values use18-point regular. Marker priority is text, open circle, filled circle, clear cross for Primary and text, clear cross for Derived. Carry begins with the native scan through the column's first frame. Hold strokes use the nearest markers within three frames. Voice text consumes only its first six raw bytes.

Direction, layer names and motion Text are wire RCStrings. Their private drawing projection applies the native ReadString byte mutation before first-NUL decoding: a CR checks byte `i+2`, conditionally shifts the following C-string bytes, and overwrites `i+1` with LF. For example, `A\rB` projects to `A\r\n`; a former NUL can expose retained suffix bytes. Cell labels and voice bypass this transformation. Associated root metadata is already runtime text and also bypasses it. CP936 decoding remains the portable text profile. The page-only object reader retains Text NUL suffixes without relaxing the public editable object codec. Every ScoreData input follows its documented wire-byte contract, including values provided by editing callers; CRLF content is not used to guess a runtime provenance. Expanded text remains in memory and is not re-encoded through a16-bit string length.

Lane visibility controls annotations, not the exposure grid. Motion objects precede pencils within a lane's body clip; the Primary clip excludes the frame-number column. Text retains its optional background/frame, foreground and inset rectangle. Fade/Overlap retain unsorted endpoints. Arrow heads use the native angle constants, two integer rotations and truncated shaft midpoint. Ordinary line endpoints extend each nonzero delta component by its sign before LineTo; Arrow shafts use raw LineTo. Pencil endpoints are extended from each original adjacent pair, and the next segment continues from the extended endpoint.

## Font and raster adapter

Actual rendering requires the optional Qt font backend and its main-thread/offscreen application lifecycle. Pure layout remains available without Qt. `dpi` supplies the font DC DPI; `screen_dpi` supplies the native dialog scaling input with base96. Signed logical height follows `-MulDiv(points,dpi,72)`, signed16 conversion and the recovered HiDpi conversion. Fixed fonts therefore request heights-12/-24 in the96/96 profile.

The Qt adapter uses the requested family, bold state, no antialiasing, top-aligned text, end ellipsis for single lines and word wrapping for rectangles. It maps a nonzero logical height to its absolute pixel size, and height0 to12 pixels. This is an explicit portable font mapping: GDI's positive cell-height matching, default-font selection, DRAFT quality, installed font substitution and exact glyph/edge coverage are not reproduced or certified. Flat-cap paths retain line endpoint intent. CPU trigonometry retains staged integer conversion and the recovered constants, without an original x87 last-bit guarantee.

The result is a144-DPI,32-bit General raster document. Base and dialog DPI are144; frame mode and flags are0; centers use integer `width/2` and `height/2`. The owner and sole child have native resource names, selected flags `{0,1,1,0,0}`, mode1/density100, and zero positions with Length unit-1/reference0. Logical pixels copy BGR and force alpha255. Every touched256-square tile retains white/alpha0 outside the logical page. A1351×1885 page has center675/942 and48 tiles, with a71×93 logical region in tile{5,7}.

## Selection, publication and failure

The output directory is the current output CUT directory itself. A single page uses `source-basename.ext`; multiple pages use `source-basename_1.ext` onward. Sources and pages retain input order. Format selection uses an ordinary category1 descriptor with an encoder, then its first registered extension. Empty, unmatched or non-writer selections fall back to CEL. An explicit SWF request rejects: this API does not synthesize a bitmap SWF or substitute another format for the mode2 caller.

All planned filenames and protected input identities are checked before rendering the first page. The bounded ASCII path policy rejects caller symlinks, source aliases including hardlinks, case-insensitive output collisions and unsafe components. Existing unrelated files and directories are retained. Output identity, cancellation and source equivalence are checked again before atomic replacement. Callers own filesystem stability across the operation; the checks do not provide a concurrent-filesystem transaction.

Each page is prepared completely before its writer runs. Ordinary encoder or I/O failures populate that page's `error`, leave `saved=false`, and allow later pages to continue, matching the native ignored Save result. A successful page reports its source index, zero-based page, path and byte count. Preparation errors, cancellation, allocation/resource failures and safety rejection abort; previously published pages remain. Resource propagation and atomic files are modern safety policies, rather than the original plugin's allocation-exception swallowing and truncating writes.

Storage and work totals cover snapshots, drawing commands, bitmap and tile preparation, glyph estimates, primitive traversal and encoded output. Counters and buffers follow [resource accounting](resource-accounting-contract.md). Each codec checks its own format. The native Score model has 4 to 6,000 frames and 1 to 100 layers. A zero guide divisor is invalid. The page adapter accepts metadata strings up to 65,535 bytes, annotation sizes and widths up to 4,096, font pixels up to 8,192, font DPI 1 to 600, screen DPI 96 to 600 and drawing coordinates within ±1,000,000. These last ranges describe this adapter.

## CLI and verification boundary

```sh
build/macos-arm64/paintman_process CUT/CUT.sxf OUT/CUT score-export-pages \
  --three-seconds 1 --all-frames 0 --image-format png \
  --font-family 'MS UI Gothic' --font-dpi 96 --screen-dpi 96
```

Both layout flags and an output directory are required. Image format defaults to CEL; the font environment defaults to the explicit96/96 profile above. Existing Score association options remain available. The CLI reads title/episode from the source association and protects its metadata, model bindings, CF06 and indexed files. Opening/closing the workflow retains the [Score workflow](score-workflow-contract.md) housekeeping behavior. JSON returns `pages` with one-based `page`, `saved`, `bytes`, `path` and `error`; exit0 can therefore include failed page saves, while an aborted operation returns a failure status.

Static sources are PaintMan6.6.0.0 x86 and its bundled RCW library/resources. PaintMan ASM anchors: ordinary worker `6832E0→6857D0`, extension selection1069536–1069662, ScoreImage `6824A0`1064660–1064989, bitmap transfer `681120`1062623–1062856, page/layout `500350..501210`, drawing `501480..504530`, source metadata302020–302099/420867–421030, and integer centers115243–115286. RCW anchors: font65746–66123 and13995–14318; line67772–68203; ReadString20334–20384; offscreen clear144229–144345. `retas_win32/PaintMan/share.sys`810–820 and1004/1028 provide the label/name bytes.

Focused contracts exercise literal drawing commands, partial/full pages, strings, fonts, annotations, actual offscreen pixels, CEL reopening, PNG headers, callbacks, cancellation, resource/path failures, save continuation, the unavailable backend and actual CLI association. They establish reconstructed core/CLI behavior against static evidence. Original execution, original GDI/font goldens, UI/UX routing, Windows, real pens, mouse control and device validation remain outside this contract.
