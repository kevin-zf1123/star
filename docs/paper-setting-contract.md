# Paper Setting

Paper Setting applies canvas size, resolution percentage and Frame placement in that order, then publishes one document candidate. The command clears selection indications and history on acceptance, including a placement-only acceptance with unchanged coordinates. [中文镜像](zh/paper-setting-contract.zh.md) follows this contract.

## API and command

`retas/paper_setting.hpp` declares the packet, backup policy, result and queries. `Document` supplies these overloads:

```cpp
struct PaperSettingRequest {
    double ratio_x{1}, ratio_y{1};
    int canvas_anchor{9};
    double scale_percent{100};
    int frame_position{1};
    bool backup{};
};

bool can_change_paper_setting(const DocumentData&) noexcept;
PaperSettingRequest paper_setting_defaults(const DocumentData&);

class Document {
public:
    PaperSettingOutcome change_paper_setting(
        const PaperSettingRequest&, bool confirmed = true,
        std::stop_token stop = {});
    PaperSettingOutcome change_paper_setting(
        const PaperSettingRequest&, const PaperSettingBackup&,
        bool confirmed = true, std::stop_token stop = {});
};
```

Query requires an exact Frame root `0x40001000`, regardless of visibility, lock, selection or child availability. A forced execution without any Frame returns `accepted=false`. `confirmed=false` returns before preparing a candidate or writing a backup. Exclusive Text Preview, Transform, Frame Move and Vanishing Move sessions reject execution.

`paper_setting_defaults` reads all Lengths at the current document DPI. It derives `ratio_x=(pageWidth-leftSide-rightSide)/currentFrameWidth`, likewise Y, and uses the current `BaseInfo::scale`; anchor is 9, placement is 1 and backup is false. Positive current-frame dimensions are required to derive ratios. Defaults are not clamped. Accepted requests require finite ratios 1–10, anchor 1–9, finite percentage 10–100 and Frame placement 1–5. Existing document DPI and percentage must be finite and positive.

`PaperSettingOutcome::canvas_target` records the first stage's anchored rectangle, before resolution scaling. `frame_position_applied` records an actual position setter; it can be false while `accepted` is true for a missing Origin. An empty `backup_path` means no backup file was published.

The native command is `CEL_PAPERSETTING`, public 40097/local 1014. The CLI also accepts `paper-setting`:

```sh
paintman_process input.cel output.dga paper-setting --paper-ratio 2 3 --paper-anchor 9 --paper-scale 50 --paper-frame-position 5 --paper-backup 1
paintman_process input.cel output.cel CEL_PAPERSETTING --geometry-confirm 0
```

Options are `--paper-ratio x y`, `--paper-anchor 1..9`, `--paper-scale 10..100`, `--paper-frame-position 1..5`, `--paper-backup 0|1` and `--geometry-confirm 0|1`. Omitted values use the derived defaults. Explicit ratio arguments bypass ratio derivation, allowing a caller to supply a meaningful packet independently of defaults. CLI input/output are CEL/DGA; backup uses the input path. The complete output is encoded before atomic replacement. JSON reports `accepted`, `canvas_changed`, `resolution_applied`, `frame_position_applied`, `floating_settled`, `history_added=0`, `modified_before_save`, final width/height/DPI/scale and `backup_path`.

## Three stages

The candidate first settles ordinary floating content and clears active typed vector indication marks and the global latch. Grid/Guide state and unrelated runtime preferences remain unchanged.

### Canvas

Current-frame Lengths 4/5 and each paper side in Lengths 6–9 are converted separately to integer pixels at the old DPI. For X:

```text
W1 = rtDouble2Int(currentFramePixelWidth * ratio_x) + leftPixels + rightPixels
```

Y is analogous. `rtDouble2Int` is the shared recovered helper: it quantizes fractional magnitude to thousandths, keeps exact-half ties toward zero, and retains its signed near-integer branch. It is not `std::round`. Ratios multiply the already converted integer Frame size before adding sides.

The canvas stage runs only when target dimensions differ. The nine anchors are TL, TC, TR, MR, BR, BC, BL, ML and center; middle offsets use signed division toward zero. Every admitted root participates, including hidden and inhibited roots. Each root receives `target - rootXY`; vector pools, materials, Border and child crop use this local rectangle. Paper performs no Fit Camera Frame pre-move. Frame crop retains the SetPoint(0) origin adjustment, then restores its cached root XY; Text retains its cached XY. Metadata-only Frame/Text/Adjust children preserve specific bytes and accept DPI-truncated zero extents. Raster storage remains positive.

The stage writes pixel-unit page Lengths 0/1 at the old DPI. In frame mode 0 it also writes current-frame Lengths 4/5 and centers origin Lengths 2/3. It leaves round-trip Lengths 14/15 and `dialog_dpi` unchanged. An equal-size canvas skips this metadata write even if a different anchor was requested.

### Resolution percentage

If the requested percentage differs from the current percentage, use the actual page dimensions after the canvas stage:

```text
factor = oldPercent / newPercent
W2 = rtDouble2Int(actualPagePixelWidth * factor)
H2 = rtDouble2Int(actualPagePixelHeight * factor)
D2 = (actualDPI / newPercent) * oldPercent
```

Binary64 stores preserve this operation order. The existing resolution kernels resample only if W2, H2 or D2 differs from the actual geometry. Distinct percentages can produce identical computed geometry; in that case the operation skips every root worker and still runs the metadata tail. `resolution_applied=true` means this percentage stage ran, not that pixels changed.

The tail writes page Lengths 0/1 as `{W2/H2, pixel, D2}`, updates document DPI, updates current-frame dimensions and center only in mode 0, and writes the same pixel Lengths to 14/15 plus D2 to `dialog_dpi`. Only after success does it store the requested percentage. Other margins, insets and frame mode retain their values and units; later placement evaluates them at the new DPI.

### Frame placement

In frame mode 0, placement always sets the integer page center. In other modes it finds the first Frame root and that root's first exact Origin child `0x40001008`. Missing Origin does not fall through to a later Frame and causes no position write, but the accepted nonzero placement still counts as success.

Placements 1–5 align the raw current-frame rectangle to the inner paper's TL, TR, BR, BL and center. This rectangle uses BaseInfo origin and current-frame dimensions at the post-resolution DPI. Owner XY, child scale, angle and cached point do not enter this calculation. Centering adds signed rectangle edges before division by two, including for negative odd rectangles, then writes the center of the translated frame. Origin becomes a pixel-unit Length at current DPI. Child parameters remain unchanged.

## Publication and limits

All stages use one private candidate. Acceptance installs an empty selection carrier at final dimensions/DPI, clears floating content and both history directions, increments the document modification counter once, and invalidates attached temporary carriers and the paint-history binding. Existing dynamic Adjust rendering rebuilds its per-owner RGB mapping when consumed; Paper preserves filter payloads and runtime tables instead of rebinding filters to the cleared selection.

Source document and selection backing, generations, path, indication latch/preferences, Grid/Guide state and attached-carrier identity/generation are checked before publication. The final guard also rechecks modal ownership, including ownership acquired from a custom encoding callback. A failure or cancellation leaves the live candidate unpublished. This outer transaction is a reconstruction policy; native phase-local rollback can leave a completed earlier phase or floating prelude behind.

Paper uses the existing raster and typed vector geometry families, plus Frame, Text and metadata-only Adjust `0x40000200` / `0x40000010`. It does not impose Image Size's 64–20000 dialog range. Result dimensions must be positive and fit the raw coordinate and pixel count types. Signed arithmetic, raster layout and typed graph validation retain their existing limits. Geometry stages share cumulative storage/work accounting; backup marker staging and encoded bytes also consume that accounting. Existing encoder-specific admission and temporary storage limits still apply.

## Backups

`PaperSettingRequest::backup` requests one recovery file when at least one canvas/resolution geometry worker runs. Placement-only and metadata-only percentage changes do not attempt a backup. The candidate freezes the live pregeometry document after floating settlement and indication clearing, so the backup includes unsaved artwork. It does not copy the previous on-disk file.

`PaperSettingBackup` supplies an optional explicit `unnamed_destination`, a `BatchImageContext` containing image options/resources, optional shared `BatchImageCodecs`, and a timestamp defaulting to the current time. A named source is an existing regular file at `Document::path`. The containing directory and its parent and grandparent are searched, at most three directories total. The nearest recognized project folder supplies `Backup`; otherwise the source folder supplies it.

The read-only marker scan skips dot-hidden entries and nonregular files. Within each directory, the lexically last MN6 has precedence over MNG. MN6 must decode with kind 1 or 2; with no MN6, an MNG file identifies a project folder. Lexical ordering and dot-hidden handling define the portable policy rather than relying on native directory enumeration order. Malformed, oversized or over-budget markers reject instead of loading a workspace or generating thumbnails. Before reading a marker, the loader accounts for the source bytes and space needed for decoding.

Named backup files use local time `YYYYMMDDhhmmss_original.ext`. A collision retries `1_YYYYMMDDhhmmss_original.ext`, then increasing prefixes, up to 10000 attempts. For an unnamed or missing-source document, an explicit destination is required and is used directly without a timestamp; an existing destination is never replaced. Ordinary directories are required. Filesystem publication holds the directory and staging file, verifies their identities after the source guard, and atomically creates a nonreplacing link. Filesystems that cannot provide that operation reject safely. A failed attempt may leave a newly created empty Backup directory.

The chosen source extension selects the actual registered writer. Default CEL/DGA and admitted image writers use the existing codec implementation and RETAS-resource context; an absent writer, empty encoding or unsupported image profile rejects the whole operation. In particular, this does not extend existing image-renderer admission to nonempty Frame drawing: a source outside that profile needs a suitable supplied codec, and is never silently flattened with missing content. The held codec owner and copied registry remain valid across reentrant provider calls.

File publication occurs only after every geometry stage and encoding has prepared successfully, immediately before the guarded live swap. Thus an earlier stage failure creates no new backup file. Once a backup has been published, a later cancellation/stale failure retains it for manual recovery. Paper never rebinds the live path, changes MRU, marks the live document saved, prunes backups or scans them automatically. This differs deliberately from native helpers that can ignore writer failure, temporarily adopt the backup path or delete a selected file on failure.

## Evidence and checks

Static PaintMan 6.6.0.0 x86 anchors are `435370` defaults, `445020` wrapper, `43E960` staged solver, `43D660` canvas, `43DD50` resolution, `447BD0`/`61F060`/`638BF0` placement, `43FE40` Adjust mapping, and `43BDF0`/`43BFB0` plus `4CC610` backup discovery. See the English geometry analysis and PaintMan. The numerical helper's recovered thousandth/half-tie behavior governs the formulas, rather than the analysis document's older `round_away` wording.

Focused checks cover defaults, controls, every canvas anchor and Frame placement, seven raster depths, typed vector families, Adjust, metadata-only resolution, floating/history cleanup, allocation rollback, marker depth/precedence, live-snapshot backup contents, CEL/DGA and admitted PNG resources, collision and write failure, codec-owner reentry, modal ownership, directory/stage replacement, actual CLI aliases and file preservation. Validation is static reverse engineering plus local macOS headless execution; no original Windows, UI, physical pen or mouse-control validation is claimed.
