# Score CutFolder and MotionCheck workflows

ScoreWorkflow owns a ScoreDocument and its nonpersistent parent CutFolder association. create_score_cut_folder connects New Cut to SXF creation. ScoreMotionCheckSession produces immutable playback frames, voice text and sound requests. These are headless APIs and production CLI routes; windows, input handling and widgets remain UI scope.

~~~cpp
auto score = retas::ScoreWorkflow::open("/work/CUT/CUT.sxf", load_settings);
if (const auto* folder = score.cut_folder()) {
    retas::ScoreMotionCheckSession player(score.document(), *folder, settings);
    auto event = player.tick(0);
    auto stop_requests = player.close();
}
score.close();
~~~

## CutFolder association and creation

Open parses SXF first, then admits its parent directory through the existing MN6/MNG loader. Only kinds1/2 establish an association. Admission, root load and expansion share the existing CutFolder budget. Ordinary context failure retains the opened Score and a diagnostic. Cancellation, allocation failure and resource exhaustion propagate. Loading may publish missing model thumbnails or a newly created CF06, following the [root-load](cut-folder-root-load-contract.md) and [child-owner](cut-folder-children-contract.md) contracts.

Save publishes SXF before replacing its association when the path changes. Same-path ordinary Save retains the child cache. Explicit SXF Save As refreshes even for the same path. CSV/TSF Save As retains the source SXF binding and refreshes that original context after publication. Explicit refresh releases and rebuilds the association. Last release closes pending CF06 owners; publication failure retains the old owner for retry. Close is explicit and idempotent. Destruction performs no filesystem writes. Moving transfers the owner; copying and move assignment are disabled. Session construction snapshots descriptors and retains no document/root references. Construction and owner operations require serialized access.

The rebuild uses CutFolderRootManager as its portable ownership adapter. It does not reproduce process-global Browse identity, Shell aliases or window refresh. Default resource labels are empty unless the caller supplies all nine machine strings. An empty extension list selects registered readable image codecs. Model paths retain the existing loader's native-root and location settings. With no native root supplied, Windows uses the Score parent path; portable hosts use virtual C:\ScoreCut mapped to the metadata parent.

New Cut commits its root before creating the optional root-basename SXF. CreateScore defaults true. The caller supplies accepted Length; LayerCount comes from the root layout. Their original missing-preference dialog defaults are not established. The Score uses FPS24, FrameDisp8, GuideLine6, Page144, accepted background flag, and Scene/Cut from metadata text_1c/text_28. Existing New Score limits remain4..6000 frames and1..100 layers; the unproven sixth setting remains0.

The RCNumber adapter accepts positive decimal1..9999 and up to three ASCII letters, uppercased. Invalid text becomes number0 because the native caller ignores the parser result. Int32 overflow rejects. An existing root skips the whole workflow through the existing rebuild creation gate; the native outer caller does not check the root creator result. Ordinary Score failure reports score_error and retains the committed CutFolder. Atomic SXF publication avoids the native empty precreation residue. Cancellation/resource failures can also leave the already committed root.

## Exposure and source resolution

The range is zero-based and inclusive. Only(0,0) means whole Score. Other equal endpoints represent a single-frame worker range; the selected-command adapter requires distinct boundaries and normalizes their order. No two-frame or nonempty-child gate is added. Whole playback inherits ScoreDocument's existing4..6000-frame input profile; the original worker itself also admits a one-frame whole document.

ShowScoreLayer1 selects FIRST/Primary; other values select SECOND/Derived data. Source groups are available only for selectors1/2. A visible column has nonzero field. Source lookup compares projected layer name and directory basename without ASCII case sensitivity. In kind1, BG precedes Key Animation for FIRST or Inbetween for SECOND. Layout is excluded. Kind2 has only Inbetween sources, including names with special BG/Layout flags; FIRST/common remain empty.

Scanning frame0 through the current frame, marker bit1 replaces held exposure with its first-NUL label; otherwise bit8 clears it; other markers hold it. Empty exposures and unmatched groups contribute nothing. FIRST compares the CF06 stored number exactly, including case. SECOND parses both labels: the rightmost positive decimal run clamps to6000, followed by at most two uppercase suffix positions. Label parsing does not strip filename extensions. First matching CF06 entry wins; its stored filename supplies the path.

SECOND numbers use the recovered ASCII profile and255-byte safe parser limit. Overflow, unsafe CF06 components, direct symlinks and special source files reject. Unsupported decoders, malformed images and renderer exceptions invalidate playback instead of following the native unchecked Open result. Raw SXF/CF06 retain their separate encoding contracts.

## Frames and caches

Default dimensions are CutFolder Frame lengths4/5 at main DPI. ShowAll takes maximum source page width/height across the bank, visible columns and closed range; empty results use the root Frame. Zero/invalid dimensions reject instead of consulting the original global animation-paper fallback.

Sources use the existing Motion request: target32, scale1, AA2 Line, optional Shadow, no selection/LightTable. ShowAll copies the page. Otherwise Frame position minus truncated half Frame size gives the source crop; its upper-left maps to destination0,0. Copying stops at crop/destination bounds, without centering or cross-DPI resampling. Out-of-page reads are transparent and retain destination padding.

Columns composite last to first into transparent white. Darken skips transparent source and applies RGB minima/alpha maximum. Ordinary mode skips source alpha0 and opaque destinations, and copies opaque source into transparent destination. Otherwise each8-bit channel follows:

~~~text
weight = floor(sourceAlpha * (255 - destinationAlpha) / 255)
alpha = 255 - floor((255 - sourceAlpha) * (255 - destinationAlpha) / 255)
channel = max(0, destinationChannel - floor((255 - sourceChannel) * weight / 255))
~~~

Missing entries/files add two width2 DrawSegment diagnostics in packed0xFF0000FF, rendered opaque blue through recovered six-vertex polygons and the shared inclusive scanline worker. Missing groups, empty exposures and unparseable SECOND exposures do not add diagnostics.

The completed complement cache uses the shared Motion terminal: explicit BG with8-bit shift, physical256-pixel intersections,12-bit reduction and native Stretch phase. Scale below100 reduces dimensions with native rounding; scale100 or greater leaves pixels unchanged for presentation enlargement. Existing Text/font and vector consumer restrictions remain independent gaps and reject explicitly. The original Score worker does not consume FF07 Motion/Pencil or Camera lane.

Cache identity compares visible resolved labels without ASCII case sensitivity across the range. Nonadjacent matches share their first cache and lazy rendering; Voice/FF07 do not affect identity. Event IDs are one-based. Paths, CF06 entries, exposures, voice, settings and codec descriptors are frozen; files are read when reached, including ShowAll's dimension prepass.

Dimensions must be positive and fit raw coordinates. Input, decoded data, metadata, preview preparation, column rendering and session caches share checked storage and work totals. ShowAll charges cumulative temporary reads/decodes after release, rather than peak live memory. Each frame has fresh work admission seeded by retained storage. Codec callbacks own their internal allocations and must return valid data. Recursive tick/close rejects; callbacks must not destroy the active session. Guards are not thread synchronization.

## Clock, voice and audio

Initial FPS is the Score's positive uint16 FPS; FPSIndex is ignored. Integer periods are1000/FPS. Automatic advancement occurs at most once per tick without catch-up and resets the epoch. Explicit command batches produce a display iteration before automatic advancement on a later tick. FPS changes and pause/resume preserve the old epoch, so the next tick can immediately be due. The caller supplies a monotonic clock; the session does not sleep or own an event loop.

HUD starts on. Navigation1..6 during playback first pauses the current frame without moving; a later paused command performs the navigation. Warm-up accepts only Exit10/Escape27. The first visit to the last frame already permits configured BlankColor pause; blank accepts only Exit. At expiry, playback wraps and completes warm-up.

| Command | Meaning after warm-up, while paused |
| --- | --- |
| 1 / 2 | Previous / next distinct cache, wrapping; pause |
| 3 / 4 | Previous / next individual frame, wrapping; pause |
| 5 / 6 | First / last frame; pause |
| 7 / 8 | Play / pause; resuming advances first |
| 9 / 10 | HUD toggle / exit |
| 11..16 | Temporary30/25/24/12/10/8 FPS and play |
| 17 | Restore Score FPS and play |
| Space32 / Escape27 | Toggle play/pause / exit |

ShowVoice exposes the last nonempty six-byte row text through the current frame. Empty rows hold it. Raw bytes are returned; glyph layout/highlighting remain presentation work.

PlaySound plus a bound sound requests Play(1,trunc(frame*600/ScoreFPS),trunc(last*600/ScoreFPS)) at the range start after warm-up. The first warming loop bypasses Play. Resume requests Play after advancing; wrapping to first can produce the native duplicate. A playing display iteration at first can repeat Play, including navigation/pause that ends that iteration paused. With PlaySound and a bound sound, every paused display iteration requests StopIfPlaying; paused navigation does not start sound. Temporary FPS does not change audio timebase. Pause requests conditional global Stop; the sink performs IsPlaying. Exit, error and destruction dispatch global StopIfPlaying once, independently of PlaySound and sound binding. Without a sink, actions remain observable in events/Close. `make_score_motion_audio` connects these actions to the shared PCM player; standalone41042/41043 and device ownership follow the [sound playback contract](score-sound-playback-contract.md). QuickTime/hardware timing remains outside static equivalence.

Playback changes no Score history, dirty state or preferences. The41002 settings adapter cancels on result2; every other result saves accepted MotionCheck records while preserving unknown preferences. Result1219 also requests Whole only when enabled before the dialog.

## CLI and evidence

~~~sh
paintman_process CUT/CUT.sxf - score-context
paintman_process CUT/CUT.sxf frame.png score-motion-check \
  --prefs motion.pff --steps 5 --tick-ms 41
paintman_process CUT/CUT.sxf saved.pff score-motion-settings \
  --prefs motion.pff --accepted accepted.pff --result 1219
~~~

Context accepts output - or an SXF/CSV/TSF Save As path. Playback accepts - or PNG; blank exports BlankColor. Selected normalizes distinct boundaries; first/last pass the closed worker range. Commands execute on the final requested tick. Playback never saves PFF. Settings Cancel preserves its output;1219 saves before starting actual headless playback. JSON counts sound requests without opening an audio device.

score-cut-create uses cut-root-create metadata/layout options and nine explicit labels, plus --frames Length, --create-score 0|1 and --add-bg 0|1. Length and --root-layers are required when Score creation is enabled; missing dialog defaults are not invented.

Static evidence is PaintMan6.6.0.0 x86: public50AD50/524B50; New423F40/421DD0; association4F6600 with New/Open/SaveAs callers; groups4F76A0; exposure4F8DA0; voice4F9010; equivalence4F91F0; dimensions4F9530; frame4F9720; playback68EAA0 and terminal68C6D0. The paired rcwCmn6.5.8.0 x86 exports provide RCNumber10525D70, DrawSegment/FillPolygon and out-of-page cursor reads.

On macOS arm64, paintman_score_motion_check_contracts passed68 checks and paintman_score_workflow_cli_contracts passed71 checks. All16 affected CTest suites passed, covering Score codecs/editing/sound/interchange, Preview, Batch and CutFolder ownership. The existing paintman_ui target compiled without executing the UI. Original runtime, UI/UX, pen, mouse control, Windows and physical audio were not run.

The independent all-column SWF exporter uses this association through `score-export-swf`; see the [Score SWF contract](score-swf-export-contract.md). It exports Primary/Derived columns with native frame/cache semantics and atomic publication per file. Workflow Open/Close retains the association housekeeping writes described here, while the const export API consumes an already expanded root without changing its indexes.

## Stylos 2.6 renderer

Use `score-motion-check --stylos` to select the Stylos pixel pipeline and the native big-endian score-bank preference. It converts each cel from its complement-on-white cache to straight channels before score composition. Partial coverage uses the Stylos eight-bit shift at the ink and score stages. Missing exposures draw red diagonals. The frame epoch, sound and editing state remain with the foreground application. A read-only CutFolder can supply an immutable exposure plan to independent `render_frame` calls.

On Windows, editable text and indication leaders use monochrome GDI masks at the document resolution. Frame, grid, guide and vanishing-point overlays do not contribute pixels to a Stylos motion-check frame.

For localized cel names, pass the project code page with `--metadata-code-page`, for example `936` for simplified Chinese. The Stylos CLI mode opens the cut folder read-only.
