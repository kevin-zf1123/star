# Color State, Native Preferences and Replacement Contract

## Scope and ownership

`CurrentColorService` owns foreground, background and the raw UseAlpha word. Palette entries and Chart items receive value copies; they do not retain references to current colors. `ColorChartDocument` owns Chart history. `ColorReplaceTransaction` prepares replacements for an explicit set of live CEL documents and publishes their independent histories together.

The original selected for static analysis is PaintMan 6.6.0.0, x86 image base `0x400000`, with rcwCmn 6.5.8.0. Authority is PaintMan, rcwCmn, palette lifecycle, and Chart/replacement backend. The original replacement mutation driver is BatchItem kind22. The current/all-open-document transaction is a modern adapter over those workers; BatchSet item scheduling has its own owner.

These are numeric, untagged color values. Native PFF color state is independent from ICC profiles, monitor conversion and proofing. Locator/shared-dialog presentation and automatic application-wide preference loading belong to their UI/application owners. The explicit headless routes below read and write the native color owners without replacing the desktop's QSettings collections.

## Current colors and value copies

```cpp
CurrentColorService colors;
CurrentColorEvents events = colors.set_use_alpha(1);
events = colors.pick(palette, 3, CurrentColorSlot::Foreground);
bool accepted = colors.assign(chart, {0, 3}, CurrentColorSlot::Foreground);
```

The default foreground is opaque black, background opaque white, and UseAlpha is zero. A nonzero UseAlpha word permits alpha; its signed integer is retained without Boolean normalization. `color_state_word()` packs a color as `AAAABBBBGGGGRRRR`; PFF encodes the four big-endian WORDs in A, B, G, R order. Raw BGRA raster storage and the replacement lookup keys have separate layouts.

| Operation | State mutation | Returned messages |
|---|---|---|
| 64-bit foreground writer | Force alpha65535 if disabled; assign only if different | `3` if different, otherwise none |
| 64-bit background writer | Force alpha65535 if disabled; assign | `3`, including equal values |
| `set32(slot, AABBGGRR)` | Expand bytes by257; apply the same alpha gate | `3`, including equal foreground |
| `set_use_alpha(0)` | Store zero and force both alphas65535 | `3`, then `4` |
| `set_use_alpha(nonzero)` | Store the raw word; leave colors unchanged | `4` |

Changing an equal alpha flag still returns its messages. Re-enabling alpha does not restore discarded alpha. PFF loading directly restores the three stored fields and does not pass them through these setters. The service mutates its complete state before returning events and invokes no callbacks. Callers own notification dispatch.

Palette/Chart picks call the 64-bit service writer. Current-to-Palette assignment changes only that swatch, preserving CurrentSample and ColorMode. Current-to-Chart assignment preserves the raw name, rejects mode bit4, and records one typed history item even if the copied color equals the old value. Undo/Redo changes its modified counter accordingly. Ordinary `set_color()` continues to suppress equal edits. All allocating Chart change preparation completes before the first live item swap; allocation failure leaves content, counters and both histories intact.

## Native PFF owners

All paths below are relative to an explicitly supplied preference root. Typed fragments use [NativePreferenceHost](native-preference-host-contract.md), including first-match width checks, C-prefix/CR handling, ordered Close and preservation of unshadowed old records. The four root coordinators (`load_color_preferences`, `save_color_preferences`, `restore_color_chart_palette`, `save_color_chart_palette`) have overloads with a final `NativePreferenceEncoding`. Calls without that argument use ASCII20127; explicit calls use one policy for every read, leaf Close and failure-time writeback. Low-level fragments inherit their supplied host's policy. File existence is evaluated on the caller's filesystem.

| Owner | Relative key | Fields and defaults |
|---|---|---|
| Palette80 | `Data/ColorPalette` | CurrentSample:i32=0; ColorMode:u16=0x36; ColorCount:i32=80; Color1..Color80:u64 |
| AppColor | `Data/AppColor` | ForegroundColor:u64=opaque black; BackgroundColor:u64=opaque white; UseAlpha:i32=0 |
| Chart A–E | `ColorChartPalette/ColorChartPaletteA` through `E` | ColorChartPath:RCFilePath/string; `ColorChartPaletteVisivle`:i32=0 |
| ColorReplace fragment | Caller-selected BatchItem leaf | AddColumns:i32=1; DelColumns:i32=1; ListSize:i32; ColorSrc-i:u64, ColorDst-i:u64, Done-i:i32, zero-based |

Each key owns a `pref.pff` file. Palette defaults are black, red, green, blue, yellow, magenta, cyan, then white. Its canonical writer emits83 records/1565 bytes. The reader preserves current values for missing/wrong-width scalars, loads entries only for an exact-width count80, and stops at the first missing/wrong-width ColorN. A failed native ColorCount getter leaves an uninitialized temporary; the safe reader preserves entries in that case.

AppColor getters independently preserve missing/wrong-width fields. Palette file import changes only entries. It leaves the palette view state, current colors, CEL dirty state and histories alone.

Chart profile reading begins with empty path and visibility0. An absent file clears the reference but retains raw visibility; restoration creates a blank independent Chart. Every slot receives its own document, including two slots referencing the same file. Existing CCF files use the legacy loader; every other extension uses RCC loading. RCC open failure clears the reference, CCF failure retains the existing path. The failing owner attempts to persist its reference and visibility, then propagates the open error. The adapter preserves that primary error even if writeback preparation or Close fails; the original guard suppresses destructor Close errors only. Ordinary explicit preference saves report Close errors. Reading a missing reference does not immediately rewrite the PFF. The native extension rule uses the last dot, including the filename `.ccf`, and removes terminal backslashes before deciding CCF versus RCC.

`save_color_chart_palette(root, slot, state)` takes the attached document's path as authoritative. A disappeared file clears both the document path and reference before saving, without changing visibility, contents, dirty state or history. Aggregate `save_color_preferences()` stores the supplied Palette/AppColor/A–E snapshots, clearing missing saved references. All five references undergo encoding, length and existence admission before the first leaf is written. A rejected request creates no output tree. Subsequent Close/I/O failures retain earlier completed leaves; there is no tree-wide atomic commit.

`ColorChartReference.path` holds the original ACP C-prefix bytes. The coordinators decode those bytes strictly into a Unicode host path, preserving the spelling of existing references. A saved attached document supplies `path.u8string()` for strict encoding back to ACP. Invalid or unrepresentable text rejects before live path/reference mutation; it is distinct from a missing file and does not trigger failure-time path clearing. Path prefixes are limited to32767 bytes, reject control characters and must round-trip through the chosen codec without substitutions. These are modern safety limits; they do not reproduce the original260-byte stack buffer. Raw host label/string APIs retain their separate byte contracts.

Relative Chart paths resolve against the process working directory, including `..`; they are not preference subkeys and are not rebased to the preference root. On POSIX, decoded backslashes, colons and leading `//` require an external path mapping and reject before filesystem access. A CP932 trail byte5C inside `ソ` remains part of the character. The adapter does not invent a Windows drive/UNC mapping. On Windows, the decoded host path uses `PathIsRootW` for the save-time root exception, with non-root terminal backslashes removed from the saved copy. Forward slashes, `.` and `..` are otherwise left unchanged. This corresponds to native `RCFilePath::GetFullPath`, which copies the spelling rather than making it absolute; the attached document's existing path is not normalized by saving its reference. Device-prefix behavior and version-specific equivalence between the original Shlwapi ANSI predicate and this Unicode adapter remain unverified.

ColorReplace has no invented `Data/ColorReplace` owner. The fragment preserves common/unknown records in the caller-selected BatchItem leaf; it neither creates a complete kind22 BatchItem nor schedules BatchSet execution. AddColumns and DelColumns are list preferences and never enter pixel matching. Missing ListSize means zero, followed by padding to seven disabled white-to-white rows. Done is a raw signed integer; every nonzero value enables its row. Retained initialized rows preserve missing/wrong-width fields. Newly added rows beyond the initialized prefix require all three fields, because the native extra POD slots have no known initialized fallback. Negative counts reject; the row-count gate is65535, with the shared host's record/byte/scan limits applying independently.

## Replacement transaction

```cpp
std::vector<std::shared_ptr<Document>> targets = {first, second};
ColorReplaceTransaction job(targets, rules);
job.execute(stop);  // private candidates; may run on a worker thread
job.publish(stop);  // serialized caller thread
```

Capture and publication must be serialized with live document writes. Both require settled content: no text preview, floating selection/transform, frame move or vanishing-point move. Targets are deduplicated by Document identity in first-input order. Capture freezes raw raster backing and source content while retaining independent candidate documents and their existing histories.

Execution uses the existing native color workers: all eligible owners participate, including hidden owners; owner depth selects the32/64-bit target cast. The word branch stops plane enumeration at its first failed raster cast, then continues metadata processing. Byte-only Nonwhite/RGB-keep-alpha branches, opacity-mode5 white handling, transparent sentinels, earliest-enabled-rule precedence and non-cascading replacement retain the worker contract. Paint vector color metadata participates in the same candidate.

Every modified candidate receives one PreserveCurrent history item. No-op targets retain their live dirty state, redo and generation. Before publication the job checks every target's generation, path, owner identities and full source content, including raw tile bytes. It prepares all latest selection/runtime adoption before the first live swap, then checks every source and cancellation again. All live swaps are nonthrowing and contain no callbacks or further cancellation points. Cancellation, exceptions or a stale target before that point publish nothing. A failed or published job cannot be reused. Region selection, grid, guides and attached runtime belong to the live document and are adopted at publication; subsequent history replay preserves current selection.

The transaction checks target and rule counts against their integer representation. The `.src` writer separately checks its 16-bit rule count. The transaction accounts for current and frozen payloads, worst-case output tiles and logical pixel visits. Capture or allocation failure leaves all live targets unchanged.

## Headless production routes

`paintman_process input output operation` supports:

| Operation | Input/output and behavior |
|---|---|
| `color-prefs-native` | Explicit root or `-` defaults → root or `-` JSON; palette import/export, scalar edits and ordered value-copy options |
| `color-replace-prefs-native` | Explicit root or defaults → root or JSON; requires `--pref-subkey`; rule file import/export and raw list fields |
| `palette-convert` | SCS/CPF files; `--save-policy safe\|native\|exact` |
| `color-chart-convert` | RCC/CCF files; same policy names |
| `color-chart-current` | Chart file → Chart file; `--color64`, optional `--use-alpha`, `--slot`, `--item page item` |
| `color-chart-extract` | CEL/DGA → Chart; empty extraction creates no output |
| `color-chart-palette-restore` | Root → optional destination root or `-` JSON; `--slot A..E` |
| `color-replace-rules` | SRC/CRF or defaults → SRC/CRF; optional repeated `--replace-row source64 destination64 done` |
| `color-replace-generate` | Source CEL/DGA → SRC/CRF; `--reference destination.cel` |
| `color-replace` | CEL/DGA pairs; `--rules file` or `--rules-from-prefs root --pref-subkey leaf`, repeated `--target input output` |

`color-prefs-native`, `color-chart-palette-restore` and `color-replace-prefs-native` accept `--pref-code-page number`; `color-replace` accepts it with `--rules-from-prefs`. The code pages and default20127 match the host contract. CLI `--chart-ref` and `--pref-subkey` text is UTF8 and is explicitly encoded before use; other file paths remain Unicode host paths. Encoding selection precedes PFF loading even when the option appears after color actions. Actions retain their original order, and option-looking path values remain values. Pure file conversion routes reject this PFF-only option. Chart item names and their codec encoding are independent of the path policy.

Color64 arguments use `AAAABBBBGGGGRRRR` hexadecimal words. Positions are zero-based. Color preference edits apply in argument order, so enabling alpha before assigning a translucent color preserves its alpha. Exact Chart output uses the document's original-format/content baseline; an equal current-color history item does not itself invalidate unchanged serialized content. Native CPF/CCF/CRF conversions intentionally lose the precision/alpha fields their codecs cannot store. Safe policies reject unsupported loss before file replacement.

```sh
paintman_process - ./prefs color-prefs-native --use-alpha 1 \
  --foreground64 800000000000ffff --assign-palette 3 foreground \
  --palette-out ./palette.scs --save-policy native
paintman_process - ./prefs color-prefs-native --pref-code-page 932 \
  --chart-ref A ./ソ.rcc 1
paintman_process ./a.cel ./a-out.cel color-replace --rules ./rules.src \
  --target ./b.cel ./b-out.cel
```

Multi-file replacement validates input/output aliases and parents, then loads, computes and encodes every target before the first file save. Encoded inputs, retained decoded sources and encoded outputs have separate byte counters. The reader checks the decoded total before loading the next file. Existing filesystem identities/canonical paths and conservative ASCII case folding reject duplicate destinations. Full Unicode filesystem alias semantics remain a platform boundary. Output extension chooses CEL/DGA format; JSON reports format conversions separately from color modifications. A no-op with unchanged format copies the original bytes exactly. Each file save is atomic; a later I/O failure retains earlier completed outputs. There is no cross-file rollback or native selective Batch history claim.

## Validation boundary

The Chart path lifecycle derives from PaintMan `487DE0`/`487ED0`/`487FF0` (ASM222689–223120), CCF open `486B60`, and rcwCmn `RCFilePath::GetFullPath` (60648–60737), `GetFileName` (60320–60366), `RCRegKey::SetValue(RCFilePath&)` (120997–121061) and generic document-open failure (54278–54371).

`paintman_color_workflow_contracts` covers CP932/936 file paths, all seven leaf encodings, missing/corrupt RCC/CCF references, preflight failures, relative paths and history preservation, plus independent PFF byte literals, field fallbacks, color event order, Chart owner lifecycle/history, stale identities/backing, cancellation and allocation failures. `paintman_color_workflow_cli_contracts` invokes the production process for explicit encoding, non-ASCII BatchItem rule sources, ordered argument parsing, profile/file interop, precise value copies, exact-save admission, extraction, rule generation and multi-target replacement, including format, alias and decoded-budget failures. Palette, Chart, replacement, native-host and Document-history suites cover the reused behavior. Desktop adapters are compiled; this contract's validation does not execute UI, the original application, physical pen input, mouse control or Windows.
