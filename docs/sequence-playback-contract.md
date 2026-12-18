# CEL sequence and MotionCheck contract

`CelSequence` models one live CEL document over immutable ordered frame paths, with explicit load, dirty-settlement and save providers. `run_cel_preview` implements command20012; `MotionCheckSession` implements the CEL MotionCheck cache, clock and command backend. Neither API owns widgets, input devices or a Windows event loop. Score playback uses the separate [Score MotionCheck contract](score-workflow-contract.md); the Previewer window shares the sequence model and selection, renders numbered 68 × 52 thumbnail cells and follows the active frame.

## Navigation and Source2 Batch

Navigation to the same index returns Unchanged before dirty settlement. For a different index, a modified document requires explicit Save/Discard/Cancel. Save publishes through its provider; Discard loads the target; Cancel retains the current document. Failed Open leaves the current index and document intact. Providers return nullopt for ordinary Open failure and propagate other failures. Successful navigation installs a fresh document only after settlement and loading succeed.

Source2 Batch uses an inclusive one-based range; zero endpoints select the full sequence, reversed endpoints swap, and the last endpoint clamps to the sequence. In-place writer capability is checked before navigation. Explicit `skip_unwritable_inputs` removes unsupported formats. The first forced settlement runs only if the first accepted target equals the original index or original range start. A clean first document stays live; a modified first Discard reloads the current file. First Cancel exits without restoration or reload.

Middle items operate on the actual live sequence document with outer history0. Final1219 permits Save and Wait; final1 skips both;2 aborts. Output2 uses the sequence save provider. Output0 changes the document path to the numbered destination after successful publication. Output1 keeps its original binding after a copy save. Both clear dirty state after publication. The native Output0 binds before writing and ignores writer failure; delayed binding and checked save results are deliberate reconstruction safety policies.

After a begun loop, cleanup attempts navigation to the original index even on cancellation. Any non-Moved result, including Unchanged and Cancel, falls back to reloading the current file. It does not force the original index. Failed fallback makes the result incomplete while retaining prior saved files. An entirely skipped/empty range has no cleanup side effects, a modern empty-task policy.

`CurrentLease` rejects navigation, reload and save while a runner borrows the live document. Settings, BFIL factories, loaders, settlement and encoders are synchronous read-only providers. Deep data/path/generation/transient-session witnesses reject raw-alias changes as well as ordinary mutations. A detected newer live edit suppresses destructive cleanup. Encoders receive private data snapshots. Save bookkeeping is prepared before I/O, and successful publication uses nonallocating state installation. These guards assume serialized access; they are not thread synchronization.

## CEL_PREVIEW

`run_cel_preview` immediately navigates next, wraps at the end, and leaves the last reached index active. It has no FPS, timer or lazy image cache. A single-frame sequence stops at Unchanged. Headless calls require at most one million steps and can supply an exit pump.

Preview navigation enables native LAYP inheritance. Source state scans material owners in stored order, preferring a visible draw plane over visible line planes within an owner. The first decisive owner selects draw or line mode. The first exact gray Paint owner additionally supplies a first exact line/color visibility value, normalized to0/1. The target updates matching child visibility and current selection in stored order; the last matching target wins, with the native Paint-plane override. Gray inheritance changes only its selected first exact visibility target. Batch navigation does not request this inheritance.

## MotionCheck preferences and frame construction

PFF preferences preserve ordered exact-width fields: Scale(binary64); Pause, PauseTime, ShowLightTable, SelectedArea, BGColor, BlankColor(four bytes); ShowScoreLayer(two bytes); ShowVoice, PlaySound, Darken, FPSIndex, ShowShadowLayer, ShowAll(four bytes). Constructor values are Scale100, Pause0, PauseTime1, BG white, BlankC0C0C0, ShowScore2 and FPSIndex2. Other switches start0. Wrong-width first matches retain constructor values; raw preference transport does not clamp values. Execution requires finite Scale in(0,10000], FPSIndex0..5 and PauseTime0..3600.

The strict inclusive playback range contains at least two frames. The current live document is frozen when the session starts, including unsaved content. Other frames load lazily into temporary data without sequence navigation; each cache is built once. An ordinary unavailable frame becomes a background frame. Loader/render exceptions invalidate the session and do not persist preferences. LightTable input must be valid editable-order32-bit storage; its backing is validated, frozen and charged with the cache.

The fixed region is the initial page or selected region bounds including origin. ShowAll uses each loaded frame's full page. Scale below100 reduces cache dimensions using native rounding; Scale100 or greater retains unscaled cache dimensions, leaving presentation scaling to a view. Before allocating a cache or a fallback frame, the player checks dimensions and storage size.

Motion renders the whole eligible stack through the native output request, excluding the selection owner and optional shadow. OnlyLine changes child visibility; hidden vector owners remain hidden. Binary Paint follows the native forced production visibility/opacity behavior. Formal Line uses page-sized target32 AA2 temporary output, including64-bit owners, with negative owner XY in the request. Paint/Select and Temp use the same request geometry; Shape/Ruler retain their admitted ordinary helper profile. Unsafe ordinary Line/Pure pairings reject explicitly. Ordinary Text/Indication uses the explicit `MotionFrameRequest::text_fonts=MotionTextFonts::Qt` provider; default None rejects visible nonempty Text. Private positive-placement masks admit mixed child DPI and owner density0..100, with glyph before leader, no owner2/4 stack stop, and no child density/mode/fixed-color or Adjust RGB modifiers. Hidden/OnlyLine-excluded and empty Text do not initialize fonts. Visible nonempty density0/off-page Text still validates fonts. External display caches are ignored, and session snapshots discard their references recursively. See the [Text font contract](text-font-backend-contract.md#cel-motioncheck-text).

The root cache stores complement-on-white RGB. LightTable is inserted with its native separate alpha multiplication. Explicit BG resolution uses the integer shift terminal before reduction. Source physical256-pixel tile intersections map into the complete destination extent; clipping uses the source intersection as the denominator. If destination tile width is smaller,12-bit bin steps use truncation and integer channel means, restarting per source tile and retaining native dropped-tail behavior. Otherwise Stretch uses the native quotient/remainder error phase. Empty source intersections and empty reduction bins produce explicit BG rather than unchecked original behavior.

Source snapshots, existing session caches, LightTable, result backing, PreviewImage, private Text font/mask production and vector helper admission share checked storage counters. Work includes preparation and rendering. These totals do not measure peak process memory. The existing worker-specific graph and material certificates remain applicable.

## Clock, commands and persistence

The caller supplies monotonic nonnegative milliseconds. FPSIndex0..5 maps to30,25,24,12,10,8; integer frame periods are1000/FPS. Automatic clock advancement occurs at most once per tick and never catches up; explicit commands execute in their supplied order. The deadline is established before loading/rendering. During the first cycle only Escape27 is accepted. Completing that cycle enables commands and wraps immediately. Later cycles enter a BlankColor pause for PauseTime seconds when Pause is enabled. Ordinary commands are ignored during that blank phase.

| Command | Effect after warm-up |
| --- | --- |
| 1/3,2/4 | Previous/next with wrapping; pause |
| 5,6 | First/last; pause |
| 7,8 | Play/Pause; Play from paused advances immediately before resuming |
| 9,10 | Toggle HUD/Exit |
| 11–16 | Set FPSIndex0..5 and play |
| 32 | Toggle play/pause; resuming advances immediately |
| 27 | Exit, including warm-up/blank |

Play and FPS changes restart the next deadline from the supplied clock. Recursive tick/close calls reject; a failed tick invalidates the session, preventing a subsequent null-frame event. `close` is the sole persistence point and returns updated PFF records; an embedding application can store them under Data/MotionCheckDlg. CEL does not consume Score/voice/sound/Darken fields as playback functionality.

## Production CLI and evidence

```sh
paintman_process recipe - batch-sequence --frame A.cel --frame B.cel \
  --current 0 --first 1 --last 2 --dirty discard
paintman_process A.cel - sequence-preview --frame A.cel --frame B.cel --steps 3
paintman_process A.cel frame.png motion-check --frame A.cel --frame B.cel \
  --steps 3 --tick-ms 41 --prefs motion.pff --text-font-backend qt
```

`--text-font-backend qt` explicitly enables the modern Qt Text adapter on the application main thread; it adds no PFF field. Unknown/repeated providers fail before PNG/preferences publication. `--current` is zero-based; range endpoints are one-based. The default dirty decision is Cancel. `--tick-ms` supplies a headless logical clock rather than sleeping or synthesizing input. A blank event exports BlankColor. `--command` supplies native command integers on the last requested tick. Preferences are written only after successful normal close. `batch-current`/`batch-files` and accepted numeric settings are documented in the [BatchSet contract](batch-set-contract.md).

Static anchors in PaintMan6.6.0.0 x86 ASM include Source2 range/settlement1158182–1158602 and cleanup1158684–1158712; navigation `46D700`178309–178667; LAYP201995–202572 and206110–206328; Motion `440500` with flags0x201/0x203 at1082784/1084393; AA2 dispatch105231–105253,926231–926255 and794581–794594; cache reduction `68C6D0`. `paintman_batch_driver_contracts` and `paintman_batch_workflow_cli_contracts` cover literal pixels, clock transitions, preferences, live ownership, failure and real production command execution. No original execution, UI/UX, real pen/mouse or Windows validation was performed in this round.

The Text extension passes ten focused macOS arm64 suites: Text MotionCheck9049, Text View DPI8778, Text Image DPI49319, Text Density9314, Text font22142, unavailable backend2, Preview6425, Batch driver77, Batch workflow CLI48 and Score MotionCheck68 checks. The new suite covers both Text owner families, mixed DPI and density0/1/50/100, independent BYTE/BG arithmetic, LightTable order, reverse stack/child order, owner2/4 continuation, ignored Adjust, negative/subregion coordinates, Scale50 bins, default/invalid/duplicate providers, QCore-only lazy initialization, cancellation, shared retained budgets, raw-cache alias isolation and actual two-frame CLI PNG pixels. Public C++ request/Preview option layouts changed and require rebuilding consumers; CEL/DGA/PFF schemas are unchanged.
