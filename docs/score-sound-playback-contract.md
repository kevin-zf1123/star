# Score PCM playback

`ScoreSoundPlayer` owns a prepared PCM clip and one output provider. All Score windows and MotionCheck sessions in a host share the same player; `global_score_sound_player()` supplies the device-backed process owner. The host serializes calls on its event thread and stops output before shutdown. Sound playback changes no Score bytes, history or dirty state.

```cpp
retas::ScoreSoundPlayer player(output);
auto score = retas::ScoreDocument::open("CUT/CUT.sxf", {932});
retas::execute_score_sound_command(41042, score, player, {1, 2, 5});
auto audio = retas::make_score_motion_audio(player, score.sound_binding());
// Pass audio to ScoreMotionCheckSession; player outlives that session.
player.stop();
```

## Command and output ownership

`query_score_sound_command` enables41042 when the backend is available, the Score has a binding and selection mode is neither0 nor16. It permits replay while sound is already playing.41043 checks backend availability and the shared output's playing state, independently of the current Score binding. A positive global guard disables both.

`execute_score_sound_command` returns false for unknown commands or a positive guard. A recognized command is consumed even when disabled or empty. Play stops existing global output, prepares the selected PCM and invokes the output provider. Stop ends global output if playing. Preparation, cancellation and output failures leave output stopped. Provider callbacks must not reenter or destroy the active player; these guards do not synchronize threads.

For41042, normalize boundaries to `a=min(first,last)` and `b=max(first,last)`. Equal endpoints replace `b` with Score frame count, retaining `a`. The worker computes integer `q=600/FPS`, then Play mode1 with `[a*q,b*q)`. There is no extra final frame. FPS29 and boundaries2/5 request ticks40..100; equal2/2 on a ten-frame Score requests40..200. Invalid ranges and FPS0 reject. FPS above600 retains the native zero-length result.

The underlying `ScoreSoundPlayRequest::mode` is0 for the complete data chunk or1 for a half-open range in600Hz ticks. It is not playback speed. Mode0 ignores ticks. The output owns a shared immutable clip while it consumes bytes; completion clears playing state and releases its buffer. A new start destroys the old Qt sink before publishing a replacement, so completion from an older sink cannot clear the new owner.

## PCM and time arithmetic

`decode_score_sound_pcm` uses the binding's cached metadata and current file bytes. It reads no bytes outside the selected complete frames and does not reparse or silently rebind changed files. Truncated, special or directly symlinked source files reject. The container profile is WAV PCM1 or classic AIFF, mono/stereo8/16; metadata and file-lifecycle rules remain in the [binding contract](score-sound-contract.md).

For unsigned16.16 rate `R` and frame size `F=channels*(bits/8)`, both playback and waveform sampling compute:

```text
B = floor(uint64(R) * F / 65536)
offset(t) = (t / 600) * B + floor((t % 600) * B / 600)
offset(t) -= offset(t) % F
```

Playback clamps each offset to the cached data length. Begin greater than or equal to end produces an empty clip. PCM length uses checked 64-bit arithmetic. Frame conversion divides before multiplying and preserves the remainder. WAV export checks that the RIFF length, including an odd-byte pad, fits the 32-bit field. A sub-Hz rate can truncate `B` to zero, retaining offset0. Waveform still returns its first complete frame when present.

WAV8 remains unsigned8 and WAV16 remains signed little-endian16. AIFF8 adds128 modulo256; AIFF16 swaps each pair into little-endian order. AIFF8 playback differs from the historical waveform projection, which uses subtract255 for negative bytes.

WAV integer rates become `rate<<16`. AIFF retains its original80-bit rate and binary64 container metadata. The portable default truncates `sample_rate*65536`; `native_fixed_rate` overrides it with observed QuickTime bits. Existing static materials end at the external QuickTime ParseAIFFHeader dispatcher, so its80-to16.16 rounding is unresolved. The default is an explicit rebuild policy. For600.5Hz mono8 at tick1200, byte-rate truncation selects byte1200, rather than1201.

## Path encoding

FF06 stores native bytes without an encoding tag. `ScoreSoundPathEncoding` chooses20127 for the existing ASCII default, or932/936/949/950/1252/65001 explicitly. Codepage0 selects Windows ACP on Windows; portable hosts require an explicit supported page. Conversion checks valid input, representability and exact round trips. The document retains its choice through bind, copy/move, assignment, save and relocation; opening the same bytes with another policy can leave a clean opaque reference without a live binding.

The adapter decodes complete characters before splitting colon-separated components. CP932 `83 5C` therefore remains one character rather than a path separator. Empty/control components and Unicode slash/backslash/colon characters reject. Absolute Windows/UNC paths remain outside this portable adapter. Native MakeRelativePath can fall back to an absolute path on incompatible roots; the rejection is a rebuild policy, not an FF06 grammar rule. No encoding identifier is added to SXF.

## Device adapter and CLI

When Qt Multimedia is available, `make_score_sound_device_output()` creates a lazy provider. Its factory does no device enumeration; start requires QCoreApplication and its owning event thread. Start selects the default audio output and sends unsigned8 or native-endian signed16 through [QAudioSink](https://doc.qt.io/qt-6/qaudiosink.html). Unsupported or fractional device rates use the portable floor-index/zero-order-hold resampler at48000Hz, then44100Hz if needed. Unsupported channel/sample combinations or backend errors report failure. `play_score_sound_device` owns the CLI application/event loop and waits for completion or cancellation. Without Qt Multimedia, device start reports unavailable; PCM and WAV APIs remain available.

```sh
paintman_process CUT/CUT.sxf selected.wav score-sound-play \
  --sound-first 2 --sound-last 5 --sound-code-page 932
paintman_process CUT/CUT.sxf - score-sound-play --sound-device 1
paintman_process - - score-sound-stop
```

The default CLI decodes and publishes WAV without opening a device. A fractional-rate WAV uses48000Hz unless `--sound-output-rate` selects an integer rate. `--sound-fixed-rate` supplies native unsigned16.16 bits. Repeated `--sound-command 41042|41043` exercises one process player. Each CLI invocation has its own process owner; Stop does not control another process. Device output requires explicit `--sound-device 1` with output `-`. Output cannot replace the input Score or bound audio. Bind/info/clear and Score workflow commands accept `--sound-code-page`; info also accepts `--sound-fixed-rate` for waveform sampling.

The original41044 information dialog displays filename, update date, duration and format. Its recovered controls provide no audio editor, and its control flow does not stop global playback. The existing info CLI remains read-only. Internal audio editing is not an observed original capability.

## Static authority and validation scope

Original inputs are PaintMan6.6.0.0 x86 and paired rcwCmn6.5.8.0 x86. Public query/execute are50AD50/524B50; standalone range calculation is507BE0. In the existing PaintMan ASM export, these appear at436869–437277,478083–478098 and431623–431706. The rcwCmn export contains Play1053FA90 at126588–126848, Stop1053F0F0 at125426–125444, completion1053EFE0 at125272–125302, and waveform1053F750 at126257–126308. DBCS-aware path conversion1051B390/1051B440 appears at58880–59020. Info517600 and dialog132 are separate from generic Browse ShellExecute.

`paintman_score_sound_playback_contracts` checks literal PCM, native offsets, fractional byte rates, path encodings, global commands and MotionCheck integration. `paintman_score_sound_process_cli_contracts` exercises actual bind/info/play/stop and WAV output. Validation is CPU/CLI plus device-adapter compilation; original runtime, Qt audio-device execution, physical audio, UI/UX, Windows, pen and mouse control are not covered. QuickTime's rate rounding, hardware resampling and physical completion timing remain outside static equivalence.
