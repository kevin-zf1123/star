# BatchSet directory and execution contract

The core and production CLI implement all 32 concrete PaintMan6.6.0.0 factory IDs, Input Source0–3 and Output0–2 without Batch-window UI. The [operation contract](batch-operation-contract.md) defines the29 general middle kinds; [Consecutive Fill](consecutive-fill-contract.md) defines23. [CEL sequence/playback](sequence-playback-contract.md) defines live Source2, CEL_PREVIEW and MotionCheck. C++ consumers must rebuild/relink against the expanded public structs; persisted PFF labels and CEL/DGA layouts remain compatible.

## Archive and native ownership

A recipe is a directory, not a flat BFF container: root `pref.pff` stores BatchSetCount/list kinds/OpenFolder; one-based BatchListN leaves store count/name/focus/item kinds; BatchItemN leaves store the41 common records followed by the subtype. Typed vectors are zero-based. `BatchSetArchive` captures every regular file and directory, raw records and filesystem identities, including unknown leaves, orphan files and stale ordinal directories. Missing directories remain absent ordinal slots; existing directories without a leaf create typed defaults. Missing raw Input path fields become empty entries, while the [native host interface](native-batch-set-preferences-contract.md) retains its original reused-string behavior and compacts actual objects.

ExactRaw saving preserves untouched duplicate labels, unknown records and opaque trees. Edited known records merge with unshadowed records. Optional nullopt fields omit pending writes; explicit empty strings write the native one-space sentinel. Resolving OwnSetting0 runtime globals does not edit the raw leaf. Native host saving uses ordered per-leaf Close, distinct from archive whole-tree publication.

## Driver and publication

`execute_batch_set_files`, `execute_batch_set_current` and `execute_batch_set_sequence` share actual-item validation. The first actual item must be Input1 and last Output2; selected middle items execute in stored order. Each return replaces the accumulator initialized to1219. Only2 stops;1 can mean skipped work or MakeAdjust mutation. ShowDialog requires an explicit accepted-settings provider; Cancel returns2. Raw OwnSetting0 requires a frozen global settings snapshot. Item selection and target family Select/Check are separate.

| Input | Discovery and save gate |
| --- | --- |
| Source0 | Explicit ordinary-image files in stored order. Force1 saves every completed candidate, including a final1 or no selected middle item. In-place formats require a writer; an explicit skip policy may omit unsupported inputs. |
| Source1 | Each root is freshly discovered when reached, after previous callbacks and saves. Directories precede regular files, with host enumeration order retained within each group. Category1 writer capability selects files; dot/attribute-hidden entries and `_`/`-` regular-file prefixes skip. Directories with those prefixes remain traversable. Final1219 alone enables Save and Wait. |
| Source2 | Borrow the current live CEL sequence over an explicit inclusive range. Native dirty settlement, navigation, per-item inner history and final restoration follow the sequence contract. Final1219 enables Save/Wait. |
| Source3 | The target Win32 branch is dormant: no plugin import, file load, output or wait. This is recovered no-op behavior, rather than an invented plugin implementation. |

An ordinary Open failure stops the complete loop, retaining prior publications. Source1 roots share runtime numbering; repeated or overlapping roots retain every occurrence and reopen currently saved bytes. All root identities are admitted up front as a modern safety policy, but later-root membership is discovered at its turn. An empty root schedules no output directories. Reached eligible roots prepare their discovered descendants only when the first actual save is ready.

Output2 replaces the current input and ignores directory/naming/catalog fields. Output1 uses input stem plus requested extension and preserves Source1 relative parents. Output0 writes flat numbered names into the resolved directory. Extension lookup is case-insensitive while generated filenames preserve supplied case. [Catalog and Divide](batch-set-catalog-contract.md) select directory/prefix. Main numbers have minimum four digits (five characters including a negative sign); NumberKind0 increments, other values decrement, and an already out-of-range main number advances to0. Divide appends `_01` through `_99`, wrapping without changing the main number. Only successful saves consume a number, and stored recipe counters remain unchanged.

Destination namespace validation is per Source1 root, or the explicit Source0 list. It conservatively preflights possible output names, rejecting existing files, duplicate names, case aliases, actual filesystem aliases and file/directory conflicts. A conflict in a later root preserves earlier files. Numbered outputs and mirrors publish exclusively through a staged file and pinned parent identity. Output2 checks the current source identity, generation and every byte before checked atomic replacement. Symlinks/reparse points and special members reject rather than escaping traversal. Current source changes are never overwritten. Namespace checks and exclusive publication are deliberate modern policies; the original advances before Save and ignores its result.

`BatchFileOutcome.path` identifies the input. `output_path` is the actual destination, `saved` reports publication and `native_status` is the last native result. Each file publishes independently. Failure or cancellation preserves earlier files and prepared directories. After a successful save, the runner calls the completion callback and waits for a positive `WaitTime`, converting signed seconds to 64-bit milliseconds. Nonpositive values skip the wait. The default waiter checks cancellation at intervals of up to 50 ms.

Current-document execution ignores Output and Wait. It retains each item's native history rather than creating one snapshot of the complete list. File/sequence execution passes outer history0; individual filter and line workers still record their native inner history. Per-owner and per-item publication boundaries are defined by the operation contract.

Providers are read-only synchronous callbacks. Recipe and function handles are frozen; exact content/path/generation/transient-session checks protect live document borrowing, including raw tile aliases. A new live edit rejects publication and suppresses cleanup that would discard it. Serialized access is required; these checks are not concurrent mutation support.

## Codec capability

`BatchImageCodecs` supplies actual read/write callbacks, category and ordinary-CEL eligibility. Built-ins provide CEL/DGA, BMP/DIB, TIFF, TGA, SGI, PIC and PICT/PCT read/write; LIF/SKF/SVD read only; RAW/YUV write only; PNG output always. When libpng and8-bit libjpeg are available together, PNG/JPEG decoding and JPEG encoding work without a UI application. CMake prefers matching pkg-config targets, then package targets. With UI Qt and no native pair, available Qt image handlers supply decoding only; JPEG writing is not advertised without the recovered native quality contract. Without either decoder backend, unsupported read capabilities remain absent. Extension registration alone does not claim a reader.

JPEG quality uses `force_baseline=FALSE`, allowing16-bit quantization at low quality. Writer density remains default unitless1×1; it does not copy image DPI. PNG decoding takes high bytes from16-bit samples and retains available resolution. Native C error unwinding frees buffers without longjmp across C++ destructors; ancillary PNG allocations have separate bounded allocation/chunk limits.

Raster image import restores supported RETAS mainline/shadow resources and retains opaque resource context. The importer accounts for auxiliary rasters, FF01 split surfaces, FF06 payloads, shadows and the base image before recovery. Unknown/unrestored semantics reject compatible image saving. SVD decodes the WCEL drawing with the import settings captured by the codec registry. Unsupported face effects fail before output publication. Text/font and vector renderer certificates remain independent GAP-F01/V10 boundaries. Output2 preserves the successfully opened native CEL/DGA identity; explicit Output0/1 encoding follows the requested extension.

## Production CLI

```sh
paintman_process - recipe batch-set-prefs --batch-input A.cel \
  --batch-item 28 - --batch-item 35 visibility.pff
paintman_process recipe result.cel batch-current --document A.cel
paintman_process recipe - batch-files --global 3 contrast.pff --settings 1 accepted.pff
paintman_process recipe - batch-set-run --batch-list 0
paintman_process recipe copied-recipe batch-set-copy
paintman_process - sequence-recipe batch-set-prefs --batch-source 2 \
  --batch-input A.cel --batch-item 28 -
paintman_process sequence-recipe - batch-sequence --frame A.cel --frame B.cel
```

Repeated `--batch-item KIND PFF|-` supplies the ordered middle list. `-` chooses a constructor packet; otherwise the PFF fragment is loaded. With no explicit items creation retains the original implicit BFIL options (`--prefs`, `--fill-row`, `--fill-family`), which cannot mix with explicit item packets. Raw creation retains supplied leaf records; native creation writes typed fields via native Close. `--batch-source` selects0..3, with folder arguments required for1 and file-form recipe arguments for the other kinds. Live Source2 frame paths come from the execution command.

Repeated `--batch-input` creates Source0; repeated `--batch-folder` creates Source1. No output directory selects Output2; `--batch-output` selects mirror, or numbered output with prefix/number and non-Divide number-kind. Divide and CutFolderName keep their existing options. Output directories must exist at execution, and extensions must name a registered writable category1 codec. `batch-files`, `batch-current` and `batch-sequence` accept `--native`, zero-based `--list`, `--global KIND PFF` and `--settings ITEM PFF`; settings item ordinals are zero-based stored positions and each file reuses that accepted packet. Missing requested packets cancel. New commands emit JSON on success and fail with a diagnostic; the older batch-set-run retains its completed/cancelled/stale/saved_files/executed_items/changed_pixels JSON even on execution failure. Native run/resolve retain their explicit Documents/environment/catalog interface. Native Batch commands accept `--pref-code-page`; `batch-files/current/sequence` require `--native` with this option. Recipe text remains ACP while frame/document options are Unicode host paths. See the [native encoding contract](native-batch-set-preferences-contract.md#explicit-encoding-and-filesystem-paths).

Both `batch-set-run` and `batch-set-run-native` pass signed close-gap settings to the shared [BFIL worker](consecutive-fill-contract.md#signed-close-gap). Pixel text must fit int32 and be at most200; metric text must be finite. Inactive rows and ineligible owners do not resolve either unit. Active vector rows admit a negative effective raw radius, retaining the seed and materialization path without a connector; active raster rows keep their nonnegative radius limits. Runtime overrides leave recipe PFF records unchanged.

## Limits and evidence

Archive parsing and file traversal check representable node counts, field widths, buffer sizes and accumulated work. Repeated input occurrences count again. Consumed typed strings use `BatchSetRuntime::text_encoding`, default ASCII 20127, with strict round-trip conversion at filesystem boundaries. The filesystem checks path and component lengths. A directory scan closes its iterator before descending and checks the active chain for a repeated directory identity. Independent roots can visit the same folder. See [resource accounting](resource-accounting-contract.md).

The original factory is6AC140; driver6BA9A0 establishes final-result replacement and save gates (ASM1155262–1156229). Source0/1 loops and failed Open exits are1159178–1159950; recursive directories-first/category1-WRITE discovery is6BEE90,1162345–1162842. Source3 dispatch8008 reaches dormant6BDD30,1160049–1160272. Source2 and playback evidence are in the sequence contract. These are static PaintMan6.6.0.0 findings, not original runtime checks.

Focused reconstructed macOS checks cover archive/native PFF, all generic operations, page transforms, file/current/sequence drivers, actual CLI calls, clock/pixels and callback failures. UI/UX, original runtime, real pen, mouse control and Windows validation were not performed this round. Historical Windows checks below apply only to the earlier file/archive implementation and do not validate these new paths.

## Archive publication safety

Saving a BatchSet tree pre-encodes the complete candidate and prepares its paths before creating a same-parent staging directory. For an existing destination, the caller must provide the archive captured from that same root and the full directory/file identity snapshot must remain unchanged. Existing read-only directories and immutable or append-only entries reject before staging. On macOS, immediately after `mkdtemp`, an empty-stage guard owns the directory before any allocating `path` conversion; if that conversion fails, the guard removes the empty stage and leaves the destination untouched. On macOS the completed staged tree is exchanged with the destination atomically; a different existing destination is rejected. The writer preserves raw orphan and stale files as part of the tree. It admits `/tmp` and `/var` system aliases while rejecting other symlinks, special files, member traversal, and symlinks inside the tree. Cancellation before exchange leaves the destination intact. After publication, the old exchanged stage is removed; a cleanup error reports that the new tree was already published. Before publication, cleanup errors report that the candidate was not published.

On Windows, the writer creates its private candidate exclusively in the destination parent, pins it with a handle, writes and flushes every leaf, and rechecks the captured tree and parent identity. Existing-tree cleanup admission requires deletion access and rejects read-only members before staging. Child handles are closed before the directory rename: NTFS can reject a directory rename while a child is open even when the child allows delete sharing. The writer first moves the original root to a random same-parent backup, then moves the candidate to the root. A failed second rename attempts to restore the original through its held handle. If restoration fails, the error names the backup containing the complete original tree; a foreign root appearing meanwhile is preserved. After successful publication the old backup is removed; a cleanup error explicitly reports that publication already occurred. A post-directory-creation allocation failure is covered by an immediate, allocation-free empty-directory guard.

Windows replacement is not an atomic directory exchange: the root is briefly absent between renames, and process termination or power failure can leave a backup requiring recovery. The profile assumes no concurrent directory mutation and provides no crash transaction or arbitrary hostile-writer guarantee. Windows new file outputs use exclusive `CreateHardLinkW`; identity checks combine the volume serial number and both 64-bit words of `FILE_ID_INFO`, plus size, last-write time and an exact-byte comparison for runner inputs. Existing-input saves use the shared checked atomic writer; an open reader can block `MoveFileExW` replacement even with delete sharing. That failure preserves the current input and previously completed files, and a fresh run can retry after the reader closes. The shared Windows atomic writer still uses `GetTempFileNameW` for its stage; an Output2 input with a parent path longer than the API limit of `MAX_PATH - 14` characters rejects safely. New linked outputs support the tested 255-character basename in a short parent.

Windows archive roots and opaque relative members use UTF-16 paths. Typed recipe strings use the explicit runtime encoding; executable host paths use Unicode, with ASCII20127 as the default recipe profile. Reparse points and their ancestors, stream paths containing `:`, trailing dots/spaces, Win32 invalid characters and reserved device names are rejected. Archive name admission also rejects case aliases using `CompareStringOrdinal`. The snapshot retains ordinary files' unnamed-stream bytes and tree membership; it does not capture named alternate streams, ACLs, extended attributes or general filesystem metadata. Ordinary files that already have alternate streams are not detected or promised to preserve those streams.

## Historical Windows behavior checks

The Windows checks cover Source0/Output0/2 and Source1/Output0/1/2, independent literal PFF framing, 32/64-bit CEL/DGA reopen checks, unknown/orphan tree retention, hidden attributes, exact full file identity and restored-time byte mutation, sparse-file admission, case aliases, native reserved descendant names, device/stream member paths, reader locks with retry, exclusive linked output and input overwrite at a 255-character basename. Deterministic test-executable import hooks inject failure only around real Win32 calls: successful rollback, failed rollback preserving the original backup, and a foreign root surviving failed restoration are checked. An allocation probe fires after a real stage directory is created. These are production behavior checks, not original PaintMan runtime comparisons. Catalog routing, Divide, Source0/Output1 and native-run environment integration have macOS headless checks and static original evidence; Windows validation for those features is unrun.

Reproduce from PowerShell with the maintained entry point:

```powershell
./tools/windows/test-batch-set.ps1 `
  -Project (Get-Location).Path `
  -BuildDirectory "$PWD/build/windows-msvc-x64" `
  -QtRoot C:/Qt/6.9.1/msvc2022_64 `
  -TempDirectory C:/Users/Public/retas-batch-temp
```

The entry point sets `VSLANG=1033` so Ninja can parse MSVC header dependency output, configures and builds actual production targets, and runs the seven focused suites. The long-path fixtures require `LongPathsEnabled=1`. The CLI fixture removes its owned long-filename tree through an extended path because Qt's automatic remover could not clean that fixture.
The focused checks do not establish full application, packaging, FreeBSD, ReFS/SMB, device, original-runtime or crash-recovery behavior.
