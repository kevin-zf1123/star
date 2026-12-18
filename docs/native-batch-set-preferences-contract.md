# Native BatchSet preferences

```cpp
struct NativeBatchSetDefaults {
    std::optional<std::string> open_folder, layer_name, output_path;
    std::optional<std::int32_t> number_kind, number;
};
BatchSet load_native_batch_set_preferences(
    const std::filesystem::path& preference_root,
    const NativeBatchSetDefaults& defaults = {}, std::stop_token stop = {});
void save_native_batch_set_preferences(
    const std::filesystem::path& preference_root, const BatchSet&,
    std::stop_token stop = {});
```

These functions project and save all 32 native factory kinds (1 through 35 except 12, 13 and 14) through the [native preference host](native-preference-host-contract.md). Their root is the global preference directory. Leaves live at `BatchSet/pref.pff`, `BatchSet/BatchListN/pref.pff` and `BatchSet/BatchListN/BatchItemN/pref.pff`, with one-based physical indices. The [BatchSet archive and file execution interface](batch-set-contract.md) owns a separate complete directory snapshot with ExactRaw records and whole-tree publication.

## Explicit encoding and filesystem paths

The load, environment-load and save functions have overloads with a final `NativePreferenceEncoding`, after the stop token. Existing overloads use ASCII20127. The policy is fixed for all root/list/item/global-provider hosts, raw string conversion, label comparison and Close. `BatchSet` and `NativeBatchSetDefaults` retain native ACP bytes; pure projection/copy does not decode paths, inspect their existence or replace incomplete characters. Raw directory archives keep their independent ASCII editing profile.

```cpp
retas::NativePreferenceEncoding encoding{932};
auto set = retas::load_native_batch_set_preferences(root, {}, {}, encoding);
retas::save_native_batch_set_preferences(destination, set, {}, encoding);
retas::BatchSetRuntime runtime;
runtime.text_encoding = encoding;
auto result = retas::execute_batch_set_files(set, 0, runtime);
```

Only consumed filesystem fields cross the strict ACP/Unicode bridge. Existing stored Output paths decode before the existence test; conversion or mapping errors reject rather than triggering Documents fallback. The host Documents path and first catalog basename encode back into ACP before entering the returned model. Source file/folder paths, numbered prefixes, mirrored stems and sequence paths use the same policy. Callback and catalog paths are Unicode host paths. File execution freezes the encoding with its handles; Output2 ignores unused output fields, Source3 performs no path consumption, and current-document execution ignores Input/Output paths.

The bridge rejects invalid/lossy conversions, NUL/CR and control characters in filesystem paths. On POSIX, decoded backslashes, colons and leading `//` require an external Windows-path mapping and reject before filesystem access. CP932 `83 5C` remains the character `ソ`, not a separator. Existing resource, symlink, identity, stale-state and per-file publication rules still apply. Explicit encoding does not supply arbitrary Windows filesystem equivalence.

Environment loading passes its encoding into the MNG and CF06 owners. Stored names retain their ACP bytes through refresh and Close. Catalog ordering, reserved roles, encoded-unit fallback and the Windows Shell adapter are described in the [MNG catalog contract](mng-catalog-contract.md).

## Loading a collection

Each count starts at zero before its first native lookup. Missing or wrong-width counts, and signed counts at or below zero, produce no iterations. A missing list or item directory is skipped. An existing directory without `pref.pff` creates an actual object with the admitted defaults. Kind lookup precedes child Open, but kind admission happens only after Open succeeds. An existing item outside the native factory rejects explicitly; an unsupported kind whose directory is absent is skipped.

The returned vectors contain actual objects in their original traversal order. Absent directories do not leave ordinal slots. Appending an actual item sets `BatchList.focus` to its new zero-based position, so a nonempty list ends with `focus = items.size() - 1`. A list with no actual items retains its loaded focus or the default of -1.

Input reads its common fields, `SourceKind`, both focus fields, both focus-top fields and `ADFFlag`, then the file paths and folder paths. A single string is reused across both path loops. A missing field retains its previous successful value, including across the file-to-folder transition. A successful single-space value clears that string. Each path append sets its group's focus to the appended index; an empty group retains its loaded focus. Focus-top fields remain unchanged. For example, `FileCount=2` with only `FilePath1=A`, and `FolderCount=2` with only `FolderPath2=B`, loads files `[A,A]`, folders `[A,B]`, and group focus values 1 and 1.

Generic Input/Output common defaults are selected1, focused0, show-dialog0, own-setting1, make-adjust0 and zero for all 18 layer-rule pairs. Show-dialog loads as one only for an exact stored value of one. Input's missing `SourceKind` is 3 for list kind 0 and 2 for other list kinds. BFIL uses its separate constructor defaults, dynamic row loading and seven-row padding.

Output receives known defaults `SourceKind=2`, `DivideFlag=0`, `WaitTime=0`, extension `cel`, empty cut-folder name and `WARN=1` for list kinds 1, 2, 3 or 5, otherwise zero. Caller-supplied `NativeBatchSetDefaults` fill missing machine-dependent fields. Present wire fields override those values. `load_native_batch_set_preferences` projects stored Output fields. The separate environment interface applies filesystem normalization with explicit host inputs.

Numeric, string, BFIL and operation lookups share a cumulative work counter. The host's `string_value` overload updates it on return and on exceptions. Declared counts, projected strings, files and metadata use their wire and container ranges. A missing list directory contributes no live list. The loader validates the kind of every present item. It leaves orphan files beyond the declared counts alone. [Resource accounting](resource-accounting-contract.md)

Generic item fields follow the [operation contract](batch-operation-contract.md), including ordered exact widths, inactive ToneCurve points and variable column lists. OwnSetting0 resolves the corresponding global Filter owner once during loading; an absent global owner explicitly retains constructor state. Native save writes the resolved typed item through per-leaf Close, while raw archive transport preserves its original leaf.

## Output environment

```cpp
NativeBatchSetResolved load_native_batch_set_environment(
    const std::filesystem::path& preference_root,
    const NativeBatchSetEnvironment& environment,
    const NativeBatchSetDefaults& defaults = {}, std::stop_token stop = {});
```

The environment supplies the host Documents path and MNG catalog options. Missing wire Path first becomes empty, then missing/nonexistent paths fall back to Documents without scanning it. Existing file/directory paths scan regardless of SourceKind/DivideFlag; a nonempty catalog replaces CutFolderName with its first basename, while an empty one retains the name. The result owns normalized preferences and per-Output runtime catalogs. Options, defaults and root path are frozen before provider callbacks. Existing directory scans first apply BatchSet path admission, rejecting caller symlink/reparse ancestors before any CF06 creation; macOS protected `/tmp` and `/var` aliases remain admitted. Existing regular files retain the empty-catalog behavior. [MNG catalog ownership and evidence](mng-catalog-contract.md) defines discovery, sorting, CF06 side effects, limits and modern failure policies.

## Saving and failure

Saving requires explicit `OpenFolder` and every optional field of each present Output item. Thus each Output emits all ten subtype fields after the 41 common records. Missing machine state rejects before filesystem writes; an explicit empty string is valid and writes the native single-space sentinel. Caller-provided absent list/item slots omit their kind and child writes while retaining the declared vector count, matching the guarded save traversal. Native-loaded collections contain actual objects and therefore save with compacted one-based indices.

The writer validates the complete typed plan, string widths, counts, subtype identities and aggregate limits before opening output directories. It then opens the root, each list and each item through `NativePreferenceHost`. Each item closes before its list, and each list closes before the root. Pending root records are count, ordered list kinds, then OpenFolder. List records are item count, name, focus, then ordered item kinds. Each subtype follows its documented native field order.

Each Close atomically replaces one file after merging that destination's current old records. Unknown records from a different input root are not copied. Unshadowed destination records undergo native label conversion; zero/nonpositive old payload counts and empty labels stop the old scan. Stale directories and unrelated files remain in place. A later Close or cancellation failure retains already closed children and leaves that failing node's previous file intact. The writer provides per-leaf publication rather than a whole-tree transaction. Explicit errors propagate instead of reproducing original exception swallowing or invalid factory-pointer access.

Text values use the host's C-prefix, selected-code-page, CR conversion and empty-string rules. OpenFolder, Input file/folder paths and Output Path additionally use the recovered `RCFilePath::GetFullPath` behavior: reading preserves their text; saving removes trailing backslashes from ordinary non-root paths, preserving a single backslash root and an ASCII drive root such as `C:\`. Forward slashes, case and dot components are retained. The native double-byte probe protects trail5C: CP932 `83 5C` stays unchanged, while `83 5C 5C` loses only its final independent separator. CutFolderName is an ordinary string and keeps its trailing backslash. The documented non-root `\\server\` loses its trailing separator. Legacy `PathIsRootA` classification for trailing UNC share/device separators and repeated UNC separators is unresolved, so those variants reject explicitly. Ordinary UNC values without a trailing separator pass unchanged. The documented root examples come from the [official PathIsRootA source](https://github.com/MicrosoftDocs/sdk-api/blob/docs/sdk-api-src/content/shlwapi/nf-shlwapi-pathisroota.md); newer PathCch behavior is a different API.

## Production CLI

```sh
paintman_process - preferences-root batch-set-prefs-native \
  --batch-input frame.cel --name Fill --fill-family 1 \
  --fill-row ffff00000000ffff 20 30 1
paintman_process input-root output-root batch-set-copy-native
paintman_process preferences-root - batch-set-run-native --batch-list 0 \
  --batch-documents /path/to/Documents
paintman_process preferences-root - batch-set-resolve-native \
  --batch-documents /path/to/Documents
```

The four native commands accept `--pref-code-page`, default20127. CLI recipe text/defaults are UTF8 and encode to ACP before native storage; resolve JSON decodes raw fields to UTF8. `batch-files`, `batch-current` and `batch-sequence` also accept the option with `--native`. Pure archive commands reject it.

Creation accepts the same recipe options as `batch-set-prefs`, plus `--batch-open-folder`. It creates one kind6 list with Input1, ordered middle items and Output2. Repeated `--batch-item KIND PFF|-` selects any of the 29 generic operations or BFIL23; without explicit items, the existing BFIL options create BFIL23. `--batch-source 0..3` selects the stored input source (folder arguments require Source1). The CLI explicitly initializes absent output naming/path fields to empty strings, number and number kind to zero, WARN to zero, extension to `cel` and cut-folder name to empty; OpenFolder defaults to empty. These are choices for the new recipe, not recovered machine defaults. An optional raw `--prefs` fragment supplies typed BFIL values; only those typed fields enter the native writer. Generic items use their own PFF argument.

Copy loads the native collection and saves it to a global preference root, including an existing destination or the same root. `--batch-open-folder`, `--batch-output`, `--batch-prefix`, `--batch-number` and `--batch-number-kind` supply defaults for absent machine-dependent fields. They do not override present wire values. A copy that still lacks required state rejects before writes. Run performs the full environment load before feeding the normalized collection into the codec-registry file runner. `--batch-documents` is required when any Output needs Documents fallback, including an Output2. Run accepts `--cf6-image-extension` and the OpenFolder/LayerName/Number/NumberKind defaults. It selects the catalog by the compacted list index and actual last present Output item index. [Catalog execution](batch-set-catalog-contract.md) defines route freezing, Divide, publication and failure boundaries.

Resolve loads through the explicit environment interface. Output `-` reports normalized fields and catalogs as JSON; a directory output saves the normalized preference collection through per-leaf Close. Optional OpenFolder/LayerName/Number/NumberKind defaults can resolve fields required for saving. Catalog loading can create or close CF06 files before a preference-save validation failure. Copy uses the field-projection route. Run and resolve use environment loading; their catalog side effects can precede file-run admission failures.

## Evidence and checks

Saved PaintMan 6.6.0.0 x86 evidence establishes root load/save `6AE680` / `6AE890`, list load/save `6AE280` / `6AE420`, Input load/save `6BFAD0` / `6BFCF0`, path append `6BEDE0`, list append `6ACE60`, and Output load/save `6C1910` / `6C0380`. Root/list publication order is visible in PaintMan Win32 lines 1135799–1135905 and 1136347–1136449. Input string reuse and append-adjusted focus follow lines 1163595–1163783 and 1162271–1162286. The folded list loader is supplemented by the saved IDB at `6AE357`–`6AE39B`. rcwCmn Win32 lines 59080–59158 and 60691–60737 establish path delimiter removal and the legacy root test.

`paintman_native_batch_set_preferences_contracts` checks independent BE field literals, native versus archive projection, sparse directory compression, string inheritance and focus, destination Close merging, subtype order, required state, work limits, cancellation and partial publication. It also invokes the actual CLI to create/copy/reopen a tree and run BFIL through raster mutation and CEL save/reopen. `paintman_cut_folder_contracts` exercises environment normalization, real catalog/CF06 loading, callback snapshots and normalized native CLI saves. Original execution, Windows, UI, mouse and physical-pen behavior are unverified. Locale-specific catalog ordering, global owners outside the admitted operations and complete machine-default resolution remain open. Generic operation and sequence checks are documented in the [operation contract](batch-operation-contract.md) and [sequence contract](sequence-playback-contract.md). `paintman_batch_set_catalog_contracts` exercises catalog-routed saves, Divide, compacted Output association and callback lifetime through core and production CLI paths.

`paintman_batch_locale_contracts` covers CP932/936 path fields and leaf Close, raw DBCS delimiter literals, Source0/1 × Output0/1/2, Source2 catalog forwarding, frozen encoding, MNG/CF06 refresh, Documents fallback, foreign-path rejection and actual native CLI raster output. These are static reconstruction and local headless checks.
