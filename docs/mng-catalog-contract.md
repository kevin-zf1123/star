# MNG CutFolder catalogs and Output environment

```cpp
#include "retas/cut_folder.hpp"
#include "retas/batch_set_archive.hpp"

// Signatures are in namespace retas.
MngCutFolder open_mng_cut_folder(
    const std::filesystem::path& management_file,
    const MngCatalogOptions& options = {}, std::stop_token stop = {});
MngOutputCatalog scan_mng_output_catalog(
    const std::filesystem::path& directory,
    const MngCatalogOptions& options = {}, std::stop_token stop = {});
NativeBatchSetResolved load_native_batch_set_environment(
    const std::filesystem::path& preference_root,
    const NativeBatchSetEnvironment&,
    const NativeBatchSetDefaults& defaults = {}, std::stop_token stop = {});
```

These interfaces discover mode-2 CutFolder subdirectories through `.mng` files and apply the native BatchSet Output load-time path rules. `MngCutFolder` owns its decoded management fields and live [CelFolder](cel-folder-contract.md) children. `MngOutputCatalog` owns discovered paths and rejected-child diagnostics. `NativeBatchSetResolved` owns the normalized preference collection and a runtime catalog for each Output, indexed by its compacted list/item positions. Calls are synchronous; directory mutation by other writers requires external coordination.

## MNG fields and directory admission

`decode_mng_cut_folder_info` reads native first-match tags in order 3, 1, 2, 5, 6, 8, 7, 4. Width, height, DPI and rate are signed decimal-prefix integers; the four narrow text fields retain their object-offset identities. The [management-file rules](management-file-contract.md) supply C-prefix lookup and byte limits. Tag zero and record order are unrestricted, and unused malformed trailing bytes can remain unreachable. This typed interface requires all eight tags and numeric conversion for tags 1–4. It rejects the original loader's uninitialized-local and stale-buffer cases explicitly.

`open_mng_cut_folder` binds the supplied MNG path and a same-stem `.mn6` companion path. It enumerates the MNG's parent directory, considering visible direct subdirectories except the exact case-sensitive name `-Key`. For each outer directory it considers visible inner directories. Any visible inner directory suppresses the outer candidate, including when every inner Open fails. If there are no visible inner directories, the outer itself is the candidate. Hidden-only inner directories therefore leave the outer eligible. Expansion stops at this depth; ordinary files inside an outer directory do not change this choice.

Before opening a candidate, the loader compares its complete path with successfully admitted paths in this MNG. ASCII comparison ignores case. A duplicate skips Open and its file side effects. Failed candidates do not reserve an identity. Different parent paths with the same basename remain distinct. The loader records CF06 format or filesystem failures in `rejected_folders` and continues; modern parameter/resource errors and cancellation propagate.

Every admitted candidate opens its real `cfinfo.cf6`, including refresh of existing metadata. Missing CF06 is created during child Open. Existing dirty CF06 waits for `MngCutFolder::close()`, which closes children in sorted order and supports retries after a later child fails. Destruction and move assignment perform no implicit writes. An exception retains files already created or closed; pending existing-child changes have only their owner's lifetime.

## Ordering and flags

Each MNG sorts its successful children using these exact case-sensitive role ranks:

| Basename | Rank | Extra flags |
| --- | --- | --- |
| `Layout`, `-LO` | -4 | `1` |
| `BG`, `-BG` | -3 | `2` |
| `Key Animation`, `-Key` | -2 | `0` |
| `Inbetween` | -1 | `0` |
| other | 0 | `0` |

The flags also contain `0x2008` for an outer candidate or `0x2018` for an inner candidate. Equal ranks use an optional `MngCatalogOptions::compare_paths` provider. A provider result supplies a signed comparison, including zero; `nullopt` uses the recovered CRT fallback described below. In the byte fallback, `Z10` precedes `Z2`. Providers must define a consistent strict weak order and avoid filesystem edits. The operation owns a validated options snapshot, including its callback; replacing or destroying the caller's options during that callback leaves the active snapshot alive. Equal comparisons retain discovery order as a modern deterministic policy.

`scan_mng_output_catalog` processes visible direct `.mng` files in host discovery order. Each temporary MNG expands and sorts separately, appends all its paths, then explicitly closes its children. There is no global sorting or deduplication: two MNG files in the same directory can append the same group twice. `management_found` becomes true after a MNG successfully expands, even with zero admitted children. A missing scan path or an existing regular file produces an empty catalog; the scan path is retained in the result.

## Encoding propagation

`MngCatalogOptions::text_encoding` defaults to ASCII20127, freezes with the options snapshot and propagates to each CF06 owner. MNG/child basenames strictly encode from Unicode host paths into ACP before entering native fields. Component checks inspect decoded text, protecting DBCS trail5C. The MN6 companion uses the native last-dot rule, including `.mng -> .mn6`. Root paths, returned catalogs and callback arguments remain Unicode host paths.

Windows first compares paths through Shell PIDLs unless the caller supplied `compare_paths`. Equal directory ranks with an unavailable Shell result use an encoded-unit key. ASCII letters fold to lowercase. CP1252 high bytes retain their unsigned values. For CP932, CP936, CP949, CP950 and CP1361, a double-byte character maps to uppercase and compares as one unsigned packed unit. Windows uses NLS mapping and the portable implementation provides fixed case mappings for round-tripping characters. A terminal lead byte ends the key. The same key handles duplicate relative paths within one root. UTF-8 uses unsigned UTF-8 bytes with ASCII folding as a deterministic portability policy. Exact legacy NLS version equivalence has not been established.

The native BatchSet encoding overload applies its policy to MNG/CF06. Stored Output paths decode strictly before existence checks, and Documents/first basenames encode strictly back into the model. Invalid text or unmapped Windows paths reject rather than triggering Documents fallback. `batch-set-resolve-native --pref-code-page` applies to loading, JSON text preparation and saving; JSON decoding completes before the first preference write. The standalone `mng-catalog` CLI also accepts `--pref-code-page`, default20127, and passes it through the same MNG/CF06 chain.

### CP1252 comparison evidence

The selected rcwCmn6.5.8.0 binary's `__setmbcp_lk` at `105808BB` sets the multibyte flag to zero for `MaxCharSize<=1` (`10580908`/`10580A13`). `__mbsicmp` at `1057CFF9` then delegates to `_stricmp` at `10581284`. Its locale handle test (`105812A0`) selects the C-locale loop at `105859E0–10585A2C`, which folds only ASCII and returns -1/0/+1 from unsigned byte comparison. The static locale pointer `105C80C4` targets `105C8070` with a zero LC_CTYPE handle; inspected references read or compare that pointer. These binary observations establish the CP1252 branch without invoking a host locale. Microsoft separately documents [the C-locale default and `_stricmp`'s dependence on LC_CTYPE](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/stricmp-wcsicmp-mbsicmp-stricmp-l-wcsicmp-l-mbsicmp-l).

Consequently `Z` precedes `€` (7A<80), `€` precedes `Æ` (80<C6), and `Æ2` precedes `æ1` (C6<E6). A Unicode sort or Unicode case folding would not preserve both latter decisions. The DBCS branch instead calls the runtime NLS mapping wrapper with flag0x200 and is not established by this SBCS loop. The65001 profile also enters the multibyte initialization path, so it does not inherit the CP1252 rule. Its initializer requests NLS conversion with flags1 and ignores failure while consuming uninitialized local tables; no native UTF8 folding guarantee is inferred, including for ASCII-only inputs.

`paintman_batch_locale_contracts` checks byte literals, C-prefixes, explicit/nullopt/zero comparator precedence, reserved ranks, actual MNG CLI ordering, native Output's raw first-basename field and real BatchSet numbered output under that selected directory. Static reconstruction and these local checks do not constitute original or Windows execution.

## Native Output environment

`NativeBatchSetEnvironment` supplies a Documents directory and catalog options. Documents represents the caller's equivalent of `SHGetFolderPathA(CSIDL_PERSONAL, CURRENT)`, including any host redirection. The loader owns snapshots of the preference-root path, defaults and environment before invoking providers. The separate `load_native_batch_set_preferences` interface remains a field projection with explicit constructor defaults.

For each Output, environment loading uses the stored Path field, or an empty string when that field is absent, even if the caller supplied a constructor Path default. An empty or nonexistent path becomes Documents and skips catalog scanning of that fallback. This branch requires a nonempty absolute Documents path, but creates or checks no such directory. An existing path enters catalog scanning regardless of SourceKind or DivideFlag. Before scanning an existing directory, the environment loader applies the shared BatchSet path admission: caller symlink/reparse ancestors reject before CF06 creation, with protected macOS `/tmp` and `/var` aliases admitted. Existing regular files complete with an empty catalog. The first nonempty catalog path replaces CutFolderName with its full basename, including any extension; a zero-entry catalog retains the loaded name. Runtime catalog flags and paths live in the returned state rather than the PFF wire format.

## CLI

```sh
paintman_process /path/to/output - mng-catalog --cf6-image-extension png --pref-code-page 932
paintman_process preferences-root - batch-set-resolve-native \
  --batch-documents /path/to/Documents
paintman_process preferences-root normalized-root batch-set-resolve-native \
  --batch-documents /path/to/Documents --batch-open-folder '' \
  --batch-prefix P --batch-number 1 --batch-number-kind 0
```

`mng-catalog` requires output `-` and accepts repeated `--cf6-image-extension` values for the explicit native image registry collection. Its JSON reports `management_found`, ordered `folders` as Unicode host paths and the rejected-child count. `--pref-code-page` selects the native basename and CF06 string policy. The CLI uses the same Shell and encoded-unit comparison paths. Scanning can write CF06 metadata.

`batch-set-resolve-native` requires `--batch-documents` and accepts those extension values plus defaults for OpenFolder, LayerName, Number and NumberKind. Output `-` reports normalized Output paths, CutFolderName values and runtime catalogs as JSON. A directory output saves the normalized collection through native per-leaf Close; all required constructor fields must be resolved for that save. Catalog side effects occur during load, before preference-save validation. SourceKind2 paths are normalized during load even when a later file runner would ignore them.

## Bounds and evidence

One catalog load accounts for file reads, options, metadata, sorting, directory identities and CF06 loading. The `CelFolderBudget` overload carries consumed counts across related roots. The environment loader shares it across Output catalogs. Paths and names follow the [CelFolder profile](cel-folder-contract.md). Discovery skips new symlinks. A directly selected MNG symlink rejects. Cancellation is checked before admission, between entries and before child publication.

The runtime loader propagates item failures to the caller; the original list loader can discard a failing provisional item and continue. MNG and CF06 metadata require regular files before stream Open; special existing Close targets reject before replacement. Explicit Close, atomic files, stable ties, absolute paths for discovered children, safe names and resource limits are modern policies. The Windows adapter uses Shell PIDLs for equal-rank sorting. [Root loading](cut-folder-root-load-contract.md), [root creation](cut-folder-root-contract.md) and [BatchSet catalog execution](batch-set-catalog-contract.md) have separate owners and contracts. `batch-set-run-native` uses full environment loading and passes the matching runtime catalog into the file runner. Native Shell PIDL comparison, DBCS/NLS mapping and other locale case folding, plugin exception paths, Windows filesystem validation and concurrent directory mutation remain outside these catalog checks.

Saved PaintMan 6.6.0.0 x86 ASM establishes MNG load `4CBAB0` (330781–330965), expansion `4CD890` (333844–334075), child flags/Open `4CD740` (333676–333746), local path lookup `4CAC80` (329259–329278), sorting `4C8960/4C6060/4A7950`, catalog `6C1580` (1166433–1166765) and Output load `6C1910` (1166773–1166875). Saved rcwCmn Win32 establishes ASCII path equality (60180–60240), literal SetFullPath (59681–59721), existence (62292–62327) and Documents (59730–59761). `paintman_cut_folder_contracts` uses independently framed MNG/PFF bytes, real CF06 files, provider lifetime cases and actual CLI creation/normalization/save. These checks establish rebuilt headless behavior and agreement with the recovered static contract; original execution, UI, mouse, physical pen and Windows validation are unrun.
