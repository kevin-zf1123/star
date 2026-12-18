# File workflow contract (GAP-W02)

The non-UI single-document `swf-export` core/production CLI now writes native FWS4 vector movies with one frame, white background and12 FPS, saved geometry/material order and protected atomic publication. The independent Score all-column timeline route is provided by `export_score_swf`/`score-export-swf`, including both banks, CF06 resolution, raw-label caching and per-file atomic publication; see the [Score SWF contract](score-swf-export-contract.md) and [Chinese mirror](zh/score-swf-export-contract.zh.md). The [CutFolder direct-channel exporter](cut-folder-swf-export-contract.md) supplies native mode2 movies with CF06 order and12 FPS. The fresh package API/CLI now clones MN6/MNG and model bindings, copies raw SXFs and creates associated TSF/empty CF06 sidecars. Optional Score row/cel white lists are connected through the package. The native mode2 page-SWF path has no matching bundled writer; ordinary raster-worker pages and QAction/dialog remain separate. See [SWF Export Contract](swf-export-contract.md) and its [Chinese mirror](zh/swf-export-contract.zh.md).

## Delivered routes

GAP-W02 development is complete for the file workflows below. The production Qt
menu calls the real document owners, writers and print devices:

- Cel/image, Chart and SXF open/save/close, Save All, shared views and quit;
- Score New/Open (`40219`/`40144`), SXF Save, and CSV/TSF Save As;
- selection-scoped LayerRevert (`20011`), recent files and close-time Save policy;
- combined Undo/Redo (`40227`), alongside direct Undo and Redo;
- Cel and Score print settings (`40264`), shared page setup (`40266`), page ranges,
  copies, native print-dialog cancellation and actual printer/PDF rendering.

EPS has a separate read-only core/production CLI (`eps-export`) with no-file and atomic-output protection; its QAction and dialog remain outside these delivered Qt routes. See the [EPS export contract](eps-export-contract.md).

`FILE_CLOSE_SAVE_POLICY` and `WINDOW_NEW_SCORE_VIEW` are rebuild controls, not new
native registry identities. `CommonElement::runtime_identity`, Document history
direction, Score history direction and the added C++ methods require consumers
to recompile. CEL/DGA/SXF/PFF wire schemas are unchanged.

## Native evidence and adaptations

The native evidence comes from the Win32 PaintMan 6.6.0 image `retas_win32/PaintMan/PaintMan.exe`, image base `0x400000`, and its exported ASM.

| Behavior | Native anchors |
| --- | --- |
| Saved root/plane IDs, selected-visible-unlocked roots, owner coordinates | `43EF50`, `60DBB0`, `43A670`; restore backend |
| Per-edge DPI scaling, integer-expanded mask, typed Copy/Blend | `61F770`, `5E8860`, `5E8700`, `5E7120`, `5EAC70`, CommonCopy3 |
| Combined history direction | `450A40`, manager `+0x3c`; undo aliases |
| Recent insertion, equality and even-numbered labels | `4265B0`, `4267A0`; recent lifecycle |
| Close-time ordinary Save | `46C5C0`, `525FF0`, `4859C0`, `4311B0`; shutdown §22A |
| Score New defaults/preferences and ordinary writer split | `4F56B0`, `4F5910`, `4F59C0`, `4FBF80`, `4FB4B0`, `4F9FB0`, `4FAA60`; Score lifecycle |
| Cel print sizing, family exclusion and Frame | `447DD0`, `447F80`, `448620`, `6D63D0`, `6366D0`, `6357D0`, `637B40`, `6370D0`, `635FD0`; print lifecycle |
| Score print spans, boxes, mapping and objects | `5003A0`, `5003F0`, `500540`–`5012F0`, `501480`, `5020F0`, `502490`, `502800`, `502EF0`, `503680`, `503B40`, `5041B0` |

Rebuild writes are atomic, and restore uses a private candidate. Failed writes keep the prior target and live state; failed whole reopen does not destroy the live document. This deliberately avoids legacy partial CSV writes, TSF target deletion and untracked partial restoration. Mapped GUI preferences use native PFF through the [application preference adapter](application-preferences-contract.md); modern layout remains in QSettings. The [native preference host](native-preference-host-contract.md) provides an ASCII directory lifecycle and native CLI routes for Shape, Polyline, Line, LineSmooth, Gradation, Stamp and an explicitly selected BFIL item leaf. Each Close atomically replaces its file; LineSmooth saves its base and derived fields in two separate Close stages. The native BatchSet interface also connects Input1/Output2/BFIL23 root/list/item leaves with compacted collections and per-leaf Close. The application preference contract describes the GUI owners, code pages and consumers. The MNG catalog contract covers platform-specific ordering. There is no timer save, crash marker, startup recovery scan or background recovery service.

## Selection restoration

`DocumentFileState::saved_rasters` binds process-local live identities to the IDs
in the last opened or successfully saved file. Reorder and history retain IDs;
new/imported/converted/foreign-pasted siblings get fresh identities. Successful
ordinary Save refreshes the binding; failed Save and ExactRaw copy do not.

LayerRevert requires a dirty document, active selection and an eligible selected
raster root. The UI settles edits, confirms, checks owner/generation/selection/
file-binding currency, reloads with the original import options, and restores
matched roots/planes. Missing IDs skip. Incompatible families, undecoded or
noncanonical storage, invalid masks and invalid arithmetic reject atomically.
All seven decoded depths (1/2/8/16/24/32/64), cross-depth copy and mixed DPI are
implemented. Child x/y is not another offset; owner x/y positions the carrier.

The native arithmetic is intentionally not a raw masked memcpy:

- Plane Common DPI / owner DPI scales each source and destination rectangle edge
  with truncation. Terminal Copy uses pixel offsets without another resampling.
- Raster DPI / selection DPI independently expands the mask by its truncated
  integer factor. A lower-DPI mask pass does no work; incomplete final scaled
  cells are excluded. Mask-clear and copy domains can differ.
- The source is staged in its own depth. Partial Copy can materialize typed
  tile defaults; aligned absent 32-bit blocks retain physical absence. Both
  source and live AreaMask passes optimize visited backed tiles, including the
  full-tile 2-bit `byte & 0xaa` rule. Outside-domain tiles are untouched.
- 32/64-bit destinations use native byte-normalized Blend (64-bit source low
  channel bytes are discarded); low depths use Copy/old-behind/Copy conversion.
  A mask hole therefore follows typed copy/mixer semantics, rather than a
  universal promise to retain every hidden RGB byte.

One selection-preserving history item publishes an admitted operation, including
sample-equal operations. No match/overlap publishes nothing. Undo/Redo, shared
refresh and ordinary save/reopen use Document publication. Processing is limited
to representable pixel visit counts and checked finite coordinates. Opaque formats and
unimplemented content decoders remain their format gaps, not silent fallbacks.

## Score file ownership

A real `ScoreEditor` exposes both exposure banks through a table backed by a
shared `ScoreDocument`. Labels encode as CP936 and are limited to eight native
bytes. Save, Save All, print, undo and close explicitly commit active delegates;
Save All settles all views of each owner before deciding whether it is dirty.
Shared nonfinal closes do not save. Last-view close and quit use the ordinary
SXF writer, generation checks and the same Save/Discard/Cancel policy as Cel and
Chart. I/O failure or cancellation retains the view and its data.

New uses the recovered defaults: 48 frames, six total layers, 24 FPS, Scene/Cut
1, FrameDisp 8, GuideLine 6 and Page 144. Accepted parameters and AddBGLayer
persist under `Data/NewScoreDlg`; Cancel keeps the loaded preferences. Scene
and Cut are stored as SXF big-endian `ScoreNumber` bytes in this QSettings
adapter, rather than native little-endian registry memory. The unproven sixth
General setting is explicitly zero in the rebuild; native-known first five
settings and seven visibility slots are installed by `ScoreDocument::create`.

SXF Save binds its destination, updates the saved revision and retains history.
Duplicate SXF open activates the existing owner. Cross-owner target collisions
reject. CSV/TSF Save As uses the selected format, including extensionless names
and the dialog's final-target overwrite confirmation. Successful interchange
Save clears dirty but retains the source SXF path, live content, sound binding
and history, matching `4FB4B0`. It is not the stateless CLI export lifecycle.
Both extensions are excluded from Recent. Failed/cancelled output leaves the
baseline unchanged.

`make_tsf_score` implements the standalone native `4F9FB0` branch without a
CutFolder host: 720×540/72 DPI defaults, all Derived holds/names, Scene/Cut,
direction, FPS and guide, complete TSF 5600 families, native CP936 byte strings,
archive CR expansion and DBCS-skipping exposure suffixes. The native branch does
not read Primary, Voice, Sound or FF07, so their omission here is its conversion
rule. The earlier ASCII `make_tsf_score_scaffold` CLI API remains unchanged.
The fresh direct-SWF [package route](cut-folder-swf-export-contract.md) now supplies associated CutFolder TSFs with original Score data, output-root metadata and raw SXF copies. Score white lists are also connected through the package; Ordinary raster-worker ScoreImage pages and remaining project/UI flows retain their separate GAP-F02/F03/W13 scope; mode2 page-SWF has the native no-writer boundary described in the package contract.

The [CutFolder management file API](management-file-contract.md) provides raw `.mng` records, native first-tag queries and byte-positioned edits, plus atomic headless creation/copy/edit CLI routes. It writes the complete tag0–8 management sequence from explicit caller values. The [CelFolder API](cel-folder-contract.md) supplies raw CF06 transport, native ASCII projection and subfolder refresh with Open/explicit Close writes through core and CLI. The [MNG catalog interface](mng-catalog-contract.md) connects mode-2 discovery/sorting and explicit native BatchSet Output environment normalization, including CF06 side effects. The [MN6 archive API](mn6-archive-contract.md) supplies complete CT06 raw transport, explicit resource-label defaults and headless copy/info/create. The [new-root owner](cut-folder-root-contract.md) creates the native directory layout and saves MN6/MNG through core and headless CLI. The [existing-root loader](cut-folder-root-load-contract.md) adds MN6-priority admission, MNG profile2, runtime projection, portable model bindings and automatic thumbnail writeback. [Persistent children](cut-folder-children-contract.md) add masked expansion, owner reuse and retryable CF06 Close. The [root reference manager](cut-folder-root-manager-contract.md) adds acquire/release reuse and final-release publication. Both have headless CLI routes; catalog file execution and runtime Shell/alias providers remain separate.

## Recent and close policy

Save/Save As/copy success, raster export and successful nonempty Chart close
promote Recent. New, Open, recent click, failed/cancelled writes and printing do
not. Existing Cel/image, Chart, SXF and SCS/CPF targets route to real owners;
palette imports do not bind a document path. A missing target removes only its
selected entry; existing unsupported targets remain.

Insertion excludes TSF/CSV case-insensitively, promotes the first equal entry,
and evicts the final entry only when the old count is exactly ten. Equality
case-folds spelling after trailing backslashes, without canonicalizing paths.
`AppPath/RecentPathCount` and `RecentPath0`, `RecentPath2`, etc. preserve startup
order and duplicates, stop at a missing label, and do not reopen documents.
The reader admits at most 4096 entries; saturation cannot fail a committed save.
Orderly quit writes the count and live labels without deleting unreachable old
labels. Unicode case folding is a QSettings adaptation of native comparison.

`PrefInfo/AutoSaveCel`, `AutoSaveScore`, `AutoSaveChart` default to signed zero.
Nonzero selects ordinary Save only for a dirty last view with an existing
nonempty admitted path. Clean and nonfinal closes do not prompt. Unnamed,
missing or inadmissible targets prompt normally. Quit deduplicates owners and
rejects stale approvals or dirty/pending Score views created during later
modals, including resident Chart handling.

## Cel and Score printing

One `PrintWorkflow` owns shared printer/page state. Page setup publishes only
accepted temporary-printer settings. Cel stores SizeType (fit/physical), PosType
(five anchors), and family exclusions under `CelPrintSetting`. Unchecked Frame
stores `0x40001000`; Cancel persists loaded values and discards edited controls.
Printing freezes settled data and changes no file, dirty state, history or MRU.

Cel uses the existing complement-of-white compositor, then draws Frame outlines,
40-point rounded safe areas and six registration marks at one output-pixel line
width. Native Frame colors use RGB high bytes; helper alpha is 64 with the
native behind mixer, not ordinary foreground SourceOver. Safe insets come from
BaseInfo lengths 10..13; corner radius is .25 cm and marks use .5 cm. Frame
family exclusion still applies. Missing Text/Adjust or uncertified vector
renderers reject complete output (GAP-V10), instead of silently omitting ink.

Certified General, ordinary Text/Indication, actual32/64 Line/Vert-Line/Temp/Paint/Select/Ruler/Shape, Frame and safe Adjust graphs use the [CPU/QImage print contract](text-font-backend-contract.md#pure-text-cel-print-image). Color and explicit LayerPalette keep their separate native terminals. Private vector caches retain complete fresh-load white-A0 blocks, actual-depth costs, saved geometry/material certificates, child visibility and null-cache rules. Content visits owners in reverse beyond modes2/4; Text uses zero-placement target-DPI masks. Frame uses a separate forward postpass with original visibility and final-output one-pixel stamping. Raw complement RGB survives until paper finish; fonts, Frame, source/cache and QImage buffers share storage and work counters and a cancellation token. Original AA selection, dynamic partial-cache history, device scaling and original runtime pixels remain separate.

The [NotPrint span](text-font-backend-contract.md#notprint-membership-with-original-source-indices) accepts up to4096 complete owner-family entries. QImage forwards existing settings to this route without deleting or reindexing source layers. Complete Adjust prebinding includes excluded owners, so excluding Adjust retains its effects and excluding non-Adjust still consumes one-shot restore. Excluded certified vectors complete cache admission but omit output/LAYP selection; excluded visible Text decodes payloads without fonts; excluded Frame produces no segment plan and selects the existing opaque-before-scale path. Retained Frames still stamp after scaling unfinished content. Exact families, duplicates, unknown entries and all-excluded white paper follow the bounded modern membership contract.

Core-font availability selects the Qt Text producer. Font-disabled Color keeps the legacy display-cache fallback when Text/Indication remains, while nonempty lists excluding every Text family can use the None core producer. Explicit LayerPalette uses the certified route or rejects; producer errors propagate. Other source domains retain the prior Color fallback. No UI controls, native formats or persisted settings layouts change.

Bounded family `std::find` is a deliberate modern repair. Native `448620` only reads the first NotPrint entry and loops on a nonmatch without advancing or checking abort (ASM116048–116059, confirmed PE448698 bytes). Native nonempty termination is established only when every primary owner matches that first family; duplicate/unknown/full-list membership is not an original-runtime claim. Source indices, complete Adjust bindings and original reverse-content/forward-Frame order are preserved independently of that repair.

Score settings retain the native key typo
`Data/ScorePringSettingDlg/{ScorePrint3Sec,ScorePrintAllFrame}`. With `g` equal to
ceil(layer count / 8) in ordinary mode or /16 in three-second mode, page spans
are `144*g` or `72*g`, respectively. Ordinary pages have two `72*g` columns;
three-second pages have one. AllFrame retains the full nominal grid beyond the
stored last frame; otherwise the final body stops at its last actual frame.
Native source bounds retain height `301+22*72*g`, not double height. For six
layers, the two source sizes are 1351×1885 and 1316×1885.

Headers preserve Scene/Cut suffixes, total seconds/remaining frames, page count
and direction. Standalone Score has no CutFolder title. Primary and Derived
have separate 26-unit layer columns, 22-unit rows, circle/filled-circle/cross
and hold-line rules; Voice reads its first six bytes; Camera provides its
native blank annotation grid and second/guide lines. Five Motion kinds (Arrow,
Text, FadeIn, FadeOut, Overlap) and Pencil render with native lane visibility,
frame/layer mapping, clipping and BGR colors. Text uses point sizes; Qt font
substitution and GDI raster endpoint parity are separate runtime questions.

Copies use the printer engine or repeated pages. Score supports selected page
ranges. Start/page/end errors and cancellation are reported. Default printer
origin is already the printable area's upper-left. Physical drivers, Windows
spooling, original pixel/x87/font results and exact native UI appearance were
not validated by static analysis or rebuilt PDF tests.

## Validation

The focused File Workflow target exercises actual MainWindow actions, table
QLineEdit delegates, shared Save All, real SXF/CSV/TSF I/O, mixed-DPI/depth restore,
Frame pixels, Score layout/annotation pixels, settings, failure/cancellation,
close/quit, native macOS print-dialog cancellation and PDF rendering. Related
suites cover history, native ordinals, conversion, geometry, floating selection,
preview, resources, Chart, Score/CSV/TSF/objects and production UI.

The fixture modes `--print-fixture` and `--score-print-fixture` use the production renderers for PDF page-count, raster placement and layout checks. Build and CTest commands are listed in the [file workflow ledger](paintman-gap-audit.md#文件工作流与验收边界). Physical drivers, Windows spooling and original-runtime pixel/font acceptance remain separate.

## Image dialog preferences

Image open dialogs consume native `OpenFilePreview` without loading a CEL/DGA body when a cached preview is available. Accepted Save As remembers `SaveFileWhiteBack` in the document file state; subsequent Save reuses it. The native/plugin gate follows `AppColor/UseAlpha`, independently of the dormant RasterExport148 `WhiteBack` field. StandardImage white output retains native Shadow and visible11001000 rules. See the [application preference lifecycle](application-preferences-contract.md#connected-owners-and-interaction).
