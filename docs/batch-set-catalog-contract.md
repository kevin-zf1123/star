# BatchSet catalog routing and Divide

The [BatchSet file runner](batch-set-contract.md) resolves one output route for an entire execution. Source0 explicit registered image files and Source1 recursive folder inputs support Output0 numbered saves, Output1 basename mirrors and Output2 in-place saves. The recipe remains unchanged; runtime numbering belongs to this execution.

## Catalog ownership and route

```cpp
// Catalog fields of retas::BatchSetRuntime; other execution fields are omitted.
retas::BatchSetRuntime runtime;
runtime.catalog_options.image_extensions = {"tga"};
runtime.output_catalog = retas::MngOutputCatalog{}; // supplied empty snapshot

auto result = retas::execute_batch_set_files(set, list_index, runtime);
```

An absent `output_catalog` requests one [MNG catalog scan](mng-catalog-contract.md) of the configured Output0/1 Path. A supplied snapshot, including an empty one, bypasses discovery. The runner consumes only its management-found flag and ordered folder paths. Output2 ignores these two runtime fields. The runner freezes execution callbacks before catalog sorting or metadata writes; the scanner owns its options and comparator snapshot. A comparator may replace or destroy the caller's runtime without changing the frozen execution callbacks. The original recipe must remain alive; editing it from a callback makes execution stale before CEL publication.

The runner selects the first path whose complete basename equals CutFolderName. Comparison follows native case-sensitive `__mbscmp` under the frozen code page and includes the extension. Duplicate basenames retain their catalog order. Directory fallback and numbered-prefix selection are independent:

| Catalog state | Effective directory | Output0 prefix |
| --- | --- | --- |
| `management_found=false` | configured Path | LayerName |
| flag true, first exact basename match | that folder path | CutFolderName |
| flag true, empty catalog or no match | configured Path | CutFolderName |

An absent CutFolderName is consumed as empty. A true flag with an empty CutFolderName therefore produces names such as `0007.cel` even when the catalog has no matching folder. The resolved Output0 prefix may be empty and otherwise follows the printable single-component rule with lossless representation in the selected code page. Output1 uses the same directory selection but names files from the input stem and configured extension; LayerName, Number, NumberKind and Divide do not affect its names. Source1 additionally retains the input's relative parent directory. Output2 uses the current input pathname and actual registered codec identity.

For Output 0 or 1 with `management_found=true`, paths reached before the first match must be nonempty and free of NUL. The catalog checks counts, encoded strings and cumulative lookup work for representability. The selected directory then passes normal BatchSet filesystem checks. The runner resolves the route before file callbacks. Later catalog edits or newly created MNG files do not trigger a rescan.

## Numbering and publication

Output0 requires Number and a resolved prefix. With Divide zero it also requires NumberKind. Main-number formatting uses a minimum of four digits, or five characters including a negative sign: `7 -> 0007`, `-7 -> -0007`. NumberKind zero increments and every other value decrements; a current number outside `[-9999,9999]` advances to zero.

With nonzero Divide, names append a two-digit subnumber before the extension: main number -7 with prefix Shot produces `Shot-0007_01.cel`. The subnumber starts at one for each `execute_batch_set_files` call, advances through 99 and wraps to one. Number and NumberKind are unchanged and NumberKind may be absent. Both counters span ordered Source1 roots; empty roots consume no number. Output1 and Output2 consume neither counter.

The runner preflights destinations using its existing exclusive-output policy, once for Source0 and separately when each Source1 root is reached. Source1 discovers each root freshly in directories-first traversal order after preceding roots finish. A 100-file Divide run with one fixed main number repeats suffix 01 and rejects before the first CEL save. Existing files and case aliases also reject instead of overwriting. Per-execution counters, per-root namespace admission and exclusive atomic publication are modern policies; the original mutable Output object advances before save and can retain its subnumber across repeated executions of that object.

Catalog setup opens real CF06 children and closes pending metadata before file planning. A later input, naming, decoding or save failure retains those setup effects and any earlier completed image files. A per-file CEL save does not update CF06 again or write MNG/MN6. CEL/DGA output uses canonical encoding, the requested extension and the original document depth, layers and unrelated data. Cancellation after Save retains that saved file and stops the next one.

## Native preferences and CLI

`batch-set-run-native` performs the full [native environment load](native-batch-set-preferences-contract.md), including Documents fallback and catalog normalization for every actual Output, even an Output2. The loader replaces CutFolderName with the first catalog basename when nonempty. The runner selects the state whose compacted list/item indices identify the chosen list's actual last present Output. Middle Output states and absent physical directories do not shift that association. The supplied resolved snapshot prevents a second scan.

Environment loading admits existing directory paths before scanning, rejecting caller symlink/reparse ancestors before CF06 writes while admitting the protected macOS `/tmp` and `/var` aliases. Missing Path uses explicit absolute Documents without scanning it; an existing regular file produces an empty catalog. The loader preserves the stored Path text while using an admitted canonical path for discovery. These path checks assume externally coordinated directories; they do not provide a transaction against concurrent ancestor replacement.

```sh
paintman_process - recipe batch-set-prefs \
  --batch-input Take.cel --batch-output /path/to/output \
  --batch-prefix L --batch-number 7 --batch-divide 1 \
  --batch-cut-folder Shot
paintman_process recipe - batch-set-run --cf6-image-extension tga
paintman_process native-preferences - batch-set-run-native \
  --batch-documents /path/to/Documents --cf6-image-extension tga
```

Creation accepts signed `--batch-divide` and `--batch-cut-folder` text. NumberKind is optional only for nonzero Divide. An explicit file input with an output directory and no numbering group selects Output1. Empty prefix text is valid; a literal single space rejects because native PFF uses it as the empty-string sentinel. Native run also accepts OpenFolder/LayerName/Number/NumberKind defaults; present wire values take precedence. Documents must be supplied if any Output needs fallback. Raw run discovers from stored Path without that native normalization step.

## Static evidence and validation scope

Saved PaintMan 6.6.0.0 x86 PaintMan establishes first-match directory selection at `6C1350` (1166234–1166304), prefix selection at `6C06B0` (1164942–1164964), Divide formatting (1165000–1165007, 1165061–1165070), subnumber initialization (1166010–1166015) and advance at `6C08A0` (1165139–1165178). Output1 construction and counter bypass are in `6BA9A0` (1155570–1155721); Source0 and Source1 call it at 1159214–1159226 and 1159860–1159871. Output load `6C1910` calls catalog `6C1580`, which appends sorted child paths before destroying each temporary root and closing dirty CF06 (1166573–1166648). `RCString::operator==` reaches `__mbscmp` in rcwCmn at 12878–12917.

`paintman_batch_set_catalog_contracts` checks literal output names, exact matching and fallback, duplicate basename order, CEL/DGA save/reopen, empty prefixes, Divide 99/wrap, cross-root counters, setup metadata effects, callback replacement/destruction, stale recipe edits, snapshot-comparison work admission with empty input, native sparse-index association and actual raw/native CLI execution. The core, archive, native-preference, CutFolder and CLI suites exercise the affected surrounding behavior. This establishes reconstructed headless behavior against static evidence. Original execution, Windows, UI/UX, mouse and physical-pen validation are unrun. UI settings, WARN interactions, native Shell PIDL comparison and full locale case folding retain their separate implementation boundaries.

Source2 uses the live CEL sequence and the same resolved catalog route; Source3 follows the dormant native no-op branch. Current-document execution ignores Output. The [BatchSet contract](batch-set-contract.md) and [sequence contract](sequence-playback-contract.md) define their history, callback and cleanup boundaries.

Path and naming consumers use `BatchSetRuntime::text_encoding`. Host catalog basenames encode strictly into ACP before matching; selected paths retain Unicode host identity. Source2 dispatch through the file runner retains explicit catalogs and comparators. MNG supports CP1252 C-locale byte fallback; equal-rank DBCS/UTF8 non-ASCII sorting requires a provider; see the [encoding contract](native-batch-set-preferences-contract.md#explicit-encoding-and-filesystem-paths).
