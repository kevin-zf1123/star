# Score Sound Contract

This contract covers a bounded Score sound-file binding and metadata/waveform reader. `ScoreDocument` owns the current binding state, while SXF `FF06` stores a native path reference; the audio bytes remain external files. Playback and global command ownership are specified in the [PCM playback contract](score-sound-playback-contract.md).

## Public types and ownership

```cpp
enum class ScoreSoundFormat { Wave, Aiff };
enum class ScoreSoundBindMode { CopyIntoScoreFolder, Reference };
enum class ScoreSoundRemoveMode { OwnedCopyOnly, DeleteBoundFile };
struct ScoreSoundPathEncoding { std::uint32_t code_page{20127}; };

struct ScoreSoundMetadata {
    ScoreSoundFormat format{};
    std::uint16_t channels{}, bits_per_sample{};
    double sample_rate{}, duration_seconds{};
    std::uint64_t sample_frames{}, data_offset{}, data_bytes{};
    std::array<std::uint8_t, 10> aiff_rate{};
};
struct ScoreSoundBinding {
    std::filesystem::path path; // absolute physical file location
    ScoreSoundMetadata metadata;
    bool owned_copy{}; // modern provenance; not stored in FF06
};
struct ScoreSoundSample { std::uint8_t left{}, right{128}; };

ScoreSoundMetadata inspect_score_sound(std::span<const std::uint8_t>, ScoreSoundFormat);
ScoreSoundMetadata read_score_sound_metadata(const std::filesystem::path&);
Bytes score_sound_relative_reference(const std::filesystem::path& score_file,
                                    const std::filesystem::path& audio_file,
                                    ScoreSoundPathEncoding = {});
std::filesystem::path resolve_score_sound_reference(
    std::span<const std::uint8_t> reference, const std::filesystem::path& score_file,
    ScoreSoundPathEncoding = {});
std::optional<ScoreSoundSample> sample_score_sound(const ScoreSoundBinding&, std::uint32_t ticks600,
    std::optional<std::uint32_t> native_fixed_rate = {});
std::optional<ScoreSoundSample> sample_score_sound(const std::filesystem::path&, std::uint32_t ticks600,
    std::optional<std::uint32_t> native_fixed_rate = {});

bool ScoreDocument::bind_sound(const std::filesystem::path& source,
    ScoreSoundBindMode mode = ScoreSoundBindMode::CopyIntoScoreFolder,
    const std::function<bool()>& cancelled = {});
bool ScoreDocument::remove_sound(bool delete_owned_copy = true);
bool ScoreDocument::remove_sound(ScoreSoundRemoveMode mode);
const std::optional<ScoreSoundBinding>& ScoreDocument::sound_binding() const noexcept;
```

`inspect_score_sound` validates caller-owned bytes. `read_score_sound_metadata` reads container metadata and chunk headers without decoding the whole PCM stream. Binding records a resolved absolute physical path, cached metadata, and whether this process created an owned copy. The `owned_copy` bit is process provenance; reopening an SXF cannot recover it from `FF06`.

## Container profile and waveform projection

The accepted WAV profile is complete RIFF/WAVE with PCM format tag 1, mono or stereo, 8- or 16-bit samples, consistent block alignment and byte rate, and complete sample frames. The accepted AIFF profile is classic `FORM AIFF` with one 18-byte `COMM` and a valid `SSND` using block size zero; channel count and sample width are likewise mono/stereo and 8/16 bit. WAV requires an integer rate in `1..65535`; AIFF requires a finite rate in `(0,65536)`. Both require finite computed duration. Unknown chunks and odd-byte padding are walked; duplicate known metadata/data chunks, truncation, inconsistent lengths, and trailing bytes reject.

`FF06` remains a length-prefixed native byte string followed by any retained section suffix. The path adapter uses an explicit `ScoreSoundPathEncoding`, with ASCII as the compatibility default and numeric ACP choices for non-ASCII names. It decodes whole characters before separator validation, preserving DBCS trail bytes such as CP932 `83 5C`. Colon separates relative components; `..` ascends, and resolution uses the physical Score directory. Empty/control components, slash/backslash within a decoded component, absolute Windows/UNC paths and oversized references reject. These are portable adapter policies; native FF06 has no encoding tag and can contain an absolute fallback. Raw decode/encode retains unsupported strings. See [path encoding](score-sound-playback-contract.md#path-encoding).

The reader validates file size, chunk framing and the number of chunks as it scans. AIFF keeps its original 80-bit rate bytes in metadata. AIFC/compressed AIFF, other codecs, multichannel/high-bit-depth PCM, and native QuickTime rounding are outside the accepted profile. Successful metadata parsing proves neither playback nor a valid host QuickTime installation.

Waveform sampling selects one sample frame at a 1/600-second tick. It computes the byte offset from the cached format/rate/alignment, then rounds down to the beginning of a complete frame. WAV 8-bit samples remain unsigned values. AIFF 8-bit follows the observed legacy `128 + (sample > 127 ? sample - 255 : sample)` projection. Sixteen-bit PCM is interpreted signed, divided by 256 toward zero, then biased by 128. Mono returns right-channel value 128. Fractional rates use unsigned16.16 quantization, then truncate the byte rate before tick arithmetic and frame alignment. AIFF defaults to a documented portable floor conversion; an optional native Fixed override supplies observed QuickTime bits. Overflow and out-of-data return `nullopt`. Sampling reads the current file at the bound absolute path and does not silently rebind metadata if the file has changed.

## Binding, removal, and save behavior

`bind_sound` requires a Score with an established document path. It validates the selected file before publication and reveals the Sound lane. `CopyIntoScoreFolder` copies a file from another directory into the Score's current folder; a source already in that folder is referenced in place. A destination collision with an unrelated file rejects. `Reference` leaves the source file where it is. Copy mode stages and revalidates the copy before publishing the new binding. A failed or cancelled operation preserves the current binding; replacement of a prior owned file uses an identity check before deletion. For the CLI, the current folder is the input Score's folder, even when the output Score path names another directory.

On Windows, identity is the 64-bit volume serial number and complete 128-bit file ID returned by `GetFileInformationByHandleEx(FileIdInfo)`. The older 64-bit file index is insufficient for ReFS identity. Failure to obtain the full identity rejects a new binding; best-effort OPEN retains the opaque reference. Directory and reparse-point entries are not deletion or copy-publication targets. Staging uses `CreateFileW(CREATE_NEW)` in the Score folder and bounded `WriteFile` calls. A new destination is published by an exclusive same-folder hard link; the Score folder's filesystem must support hard links. A verified same-name owned replacement uses `MoveFileExW(MOVEFILE_REPLACE_EXISTING)` after the final callback and identity check. Deletion opens the target with `DELETE` access while denying delete sharing, verifies identity on that handle, and marks that handle for deletion using `SetFileInformationByHandle(FileDispositionInfo)`. Sharing violations, read-only files, unavailable identity, or unsupported publication reject without publishing Score state. Cleanup attempts only files with this operation's captured identity; cleanup I/O failures are best-effort and can leave a temporary file. Like the POSIX adapter, copy publication and same-name replacement assume serial filesystem access; this is not protection against hostile concurrent directory mutation. These rules follow the [Windows file identity API](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-file_id_info) and [handle-based deletion API](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfileinformationbyhandle).

`ScoreDocument` retains the runtime path policy and owned-file identity in its C++ layout. Existing direct calls use default parameters; binary consumers must rebuild against the current symbols and layout. `ScoreMotionAudioAction::mode` identifies whole/range playback. SXF/FF06 wire bytes, copy/reference defaults, dirty/history and file provenance behavior remain unchanged. Runtime codepage selection and fractional waveform sampling are specified separately from the wire grammar.

Adding, replacing, or removing a binding marks the Score modified without adding or truncating Undo/Redo history. Existing history snapshots do not roll back the live sound binding or `FF06` reference. `remove_sound(true)` and `remove_sound(OwnedCopyOnly)` delete only a verified modern owned copy; an unowned or reopened binding is detached and its file is retained. `remove_sound(false)` always detaches without deleting. `DeleteBoundFile` explicitly requests deletion of the bound file, including a reopened or referenced file, and requires the captured file identity to still match. A deletion error retains the binding; an external replacement is never deleted as if it were the captured file. When OPEN retained an unsupported or dangling opaque `FF06` without a resolved binding, clear removes that known reference and keeps its suffix without touching any file; DeleteBoundFile has no validated target in that case. Removing audio does not automatically hide the Sound lane.

On OPEN, Score decoding retains raw `FF06` bytes. The modern document then resolves the relative reference and inspects supported metadata best-effort; missing, unsupported, or malformed audio leaves the opaque reference available while no resolved binding is exposed. When saving a resolved binding to a different Score directory, the writer recomputes a relative `FF06` path to the same physical audio file; it does not move that file. An unresolved opaque reference may be saved in the same physical parent directory, but relocation rejects because the destination reference cannot be safely reconstructed.

Native PaintMan sound replacement/deletion is not an Undo operation and can perform file deletion before all higher-level publication succeeds. The traced command lifecycle is documented in the Score public-command closure; OPEN's relative `FF06` path handling is described in the Score file lifecycle closure. The modern adapter adds owned-file identity, collision checks, staging, and atomic Score save as explicit data-safety policy; it does not claim native side-effect parity. `ScoreDocument`'s C++ layout changes for live binding metadata, so C++ consumers must rebuild. The SXF section grammar and `FF06` wire representation remain unchanged.

The production CLI exposes these routes:

```sh
paintman_process input.sxf output.sxf score-sound-bind --sound audio.wav [--sound-mode copy|reference]
paintman_process input.sxf output.sxf score-sound-clear [--sound-delete-file 0|1]
paintman_process input.sxf - score-sound-info [--sound-tick600 tick --sound-fixed-rate uint32]
```

Binding defaults to `copy`, and CLI clear defaults to deleting a verified owned copy while detaching reopened/unowned files; `--sound-delete-file 0` detaches without deleting, while `--sound-delete-file 1` explicitly requests removal of the validated bound file. The info route reads without saving and may include a waveform sample; out-of-range sample positions return JSON `null`. Binding and clear first modify the in-memory Score and then publish the requested SXF path. These filesystem effects are not one transaction: a later SXF write failure cannot restore an audio file already deleted by clear or replacement. When a bind's SXF publication fails, the CLI removes only the new verified owned copy; it does not delete an external/reference file.

All three routes accept `--sound-code-page` for the runtime ACP policy. Info also accepts the native Fixed override shown above. All three routes emit JSON with `operation`, `changed`, `bound`, `modified_before_save`, `history_added` (always zero), `audio_file`, `format`, `channels`, `bits_per_sample`, `sample_rate`, `duration_seconds`, `sample_frames`, `data_offset`, `data_bytes`, `tick600`, and `sample`. An absent binding yields null path/metadata fields. `sample` is either null or `{ "left": byte, "right": byte }`; `modified_before_save` describes the in-memory state before an SXF write and is false for read-only info.

## Limits

PCM playback, global Play/Stop, portable resampling and the optional Qt output adapter are defined in the [playback contract](score-sound-playback-contract.md). Audio UI, native QuickTime runtime comparison and AIFC/compression support remain outside this binding contract. The accepted classic AIFF profile follows explicit container bytes and source-derived projection rules; it does not establish that the original application accepts every such file.

## Windows behavior checks

Portable regressions cover destination collisions, callback replacement of an owned file, rollback when prior-owned deletion fails, and multi-buffer byte-exact copying. Windows reader-lock fixtures check same-name replacement, publication rollback, deletion refusal and deletion after closing the reader. CLI fixtures cover wide paths, Windows-valid punctuation and unresolved-reference relocation.

`tools/windows/test-score.ps1` builds the current Score and file-storage sources with `/fp:strict`. ScoreDocument symlink fixtures require Windows Developer Mode or suitable privilege; Sound reports a skipped symlink fixture if that privilege is denied.

To reproduce the Windows core tests from the checkout in a Visual Studio-equipped host:

```powershell
powershell.exe -NoProfile -File tools/windows/test-score.ps1 -TempDirectory C:/Users/Public/score-中文-temp
```

The production Sound CLI checks cover bind/info/clear, WAV/classic AIFF samples, same/different-directory output, collision/cancellation and output failure, ownership cleanup and Windows sharing locks.

Document history prepares Raster slots before publication and exchanges fields/tile maps afterward; single-plane history uses a zero/one-element vector. Revision noexcept assertions remain enforced. C++ Document/Score consumers must rebuild; CEL/DGA wire formats are unchanged.

The maintained Score CLI script selects Score/Document/Plane/vector suites; `tools/windows/test-batch-set.ps1` selects BatchSet core/archive/production CLI and Sound regression. See [BatchSet Windows checks](batch-set-contract.md#windows-behavior-checks).

Run the CLI checks with the root of the MSVC Qt installation.

```powershell
powershell.exe -NoProfile -File tools/windows/test-score-cli.ps1 -QtRoot C:/Qt/6.9.1/msvc2022_64 -TempDirectory C:/Users/Public/score-中文-temp
```

The script builds the actual CMake production library/CLI and the focused contract executables, then prints `WINDOWS_SCORE_PRODUCTION_CLI_OK` only when all pass. It accepts `-Project` and `-BuildDirectory` for an existing source staging directory. ReFS/SMB behavior, original PaintMan runtime, UI, FreeBSD, package and release validation remain unverified; this is not a full Windows application build or full CTest result.
