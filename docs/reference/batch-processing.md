# Run and store batch recipes

[简体中文](../zh/reference/batch-processing.zh.md) · [Documentation](../README.md)

Use STAR's Batch panel to preview changes to open drawings. Use `paintman_process` to run a saved recipe on files, folders or a CEL sequence. **Always specify `--batch-output` when creating a recipe for separate output.** Omitting it selects in-place replacement, including files discovered recursively.

## Preview a recipe in STAR

1. In the [Batch panel](../../src/studio/app/batch_panel.cpp), choose the recipe tab. Add a step or load the directory containing `pref.pff` and `BatchList1`. To save a recipe, choose a parent folder. STAR writes its `BatchSet` subdirectory.
2. Choose the current drawing, selected exposures, drawings exposed on the current track, the project, a film selection or the whole track. Repeated exposures of one drawing count once. Choose editable drawings. The recipe rejects pinned or reference-only drawings, mismatched ink data and planes with ink data.
3. Preview runs the steps on copies in the background. Check the number of changed drawings, then apply or discard the result. If a target changed while you reviewed it, preview again. Apply updates the open documents. Save the project to keep the edits.

STAR uses the selected drawings and ignores file paths stored in the recipe. The separate line processing tab can skip protected drawings.

## Rotate a file into a new directory

From the repository root, create a list with one operation, `30` for rotate left. The `-` after `30` selects default parameters. The `-` in the output position of `batch-files` tells the CLI to use the recipe's destination.

```sh
out=$(mktemp -d)
src=tests/fixtures/brush_b_guard_repair.cel
mkdir "$out/images"
build/core/paintman_process - "$out/recipe" batch-set-prefs \
  --batch-input "$src" --batch-item 30 - --batch-output "$out/images" \
  --batch-prefix A --batch-number 7 --batch-number-kind 0
build/core/paintman_process "$out/recipe" - batch-files --list 0
build/core/paintman_inspect "$out/images/A0007.cel"
```

Expect `saved_files` to be 1 and the output to measure 1654 × 2340. To try the same recipe on one explicit document and write a different file, run the next command in the same shell.

```sh
build/core/paintman_process "$out/recipe" "$out/single.cel" batch-current --document "$src"
```

Repeat `--batch-item KIND PFF` in execution order. Without explicit items, creation inserts consecutive fill and accepts `--prefs`, `--fill-row` and `--fill-family`. Choose one way of specifying steps. Use `--list` for `batch-files`, `batch-current` and `batch-sequence`, or `--batch-list` for `batch-set-run` and `batch-set-run-native`. Both selectors start at zero. See [CLI examples](../../tests/batch_workflow_cli_contracts.cpp) and the [argument parser](../../src/cli/process.cpp).

## Choose the input and understand when it saves

The [driver](../../src/workflow/batch_set.cpp) requires Input (kind 1) first and Output (kind 2) last among present items. It starts at status `1219`. Each selected middle step replaces that status. Only `2` stops the list. A final `1` can mean skipped work or a successful adjustment layer insertion. Use `saved` on each `BatchFileOutcome` to check what reached disk.

| Input `SourceKind` | Selection and save rule |
| --- | --- |
| 0 | Repeat `--batch-input` for explicit files in order. Save every completed candidate, even with no selected step or final status 1. |
| 1 | Repeat `--batch-folder` for recursive roots. Discover each root when reached, directories first, retaining host order within each group. Save only on final 1219. |
| 2 | Create with `--batch-source 2` and a file input. Run `batch-sequence` with repeated `--frame` paths. Save only on final 1219. |
| 3 | The file driver returns success without processing files or waiting. |

Folder discovery considers files with a category 1 writer. It skips hidden entries and files beginning with `_` or `-`. Directories with those prefixes remain eligible. Overlapping roots may process a file again. Empty roots consume no numbers. For a sequence, `--current` is zero-based. `--first` and `--last` are inclusive and one-based. Either endpoint zero selects the full sequence. Check the restore fields on [`BatchSetResult`](../../include/retas/batch_set.hpp) after cancellation.

`execute_batch_set_current` ignores the recipe's Output and wait time. [`batch-current`](../../src/cli/batch_workflow.cpp) can then save the document to the explicit CLI output. Use `-` to skip this write. The command can overwrite an existing file at the explicit output path. Both `batch-current` and `batch-sequence` compare bytes before saving when the path matches one they opened. They reject a symbolic link as the destination.

Current-document operations retain their individual history entries. File and sequence runs disable outer history, while filters and line operations still record their own edits.

## Predict output names

| Output `SourceKind` | Options and result |
| --- | --- |
| 0 | `--batch-output` with prefix, number and number kind writes flat numbered files. Number kind 0 increments, all others decrement. |
| 1 | `--batch-output` alone uses the input stem and chosen extension. Folder input preserves relative parent paths. |
| 2 | Omitting `--batch-output` replaces the input using its codec. `batch-files` checks file identity and contents before replacement. |

The output directory must exist. A separate destination defaults to `.cel`, even for DGA input. `--batch-extension` requires a separate destination and a supported writer. Number 7 becomes `0007` and -7 becomes `-0007`. A number outside the range -9999 to 9999 advances to zero after use. With nonzero `--batch-divide` the main number stays fixed, `--batch-number-kind` is optional and the suffix cycles from `_01` through `_99`. Only successful saves advance counters. Counters span roots and restart on each run.

For outputs 0 and 1, the runner scans the output directory for an MNG catalog once unless the caller supplied `runtime.output_catalog`, even an empty one. With no management file, numbered output uses `LayerName`. When management data exists, it uses `CutFolderName` and picks the first folder whose complete basename matches that name, including case and extension. Without a match it keeps the configured path and still uses `CutFolderName`. A scan can update CF06 metadata before any image is saved. See [routing tests](../../tests/batch_set_catalog_contracts.cpp).

## Select operations and supply settings

[Item parameters](../../src/io/preferences/batch_operation_preferences.cpp) follow 41 common records. Four fields select and focus the item and set `ShowDialog` and `OwnSetting`. Then come 18 layer family pairs and `MakeAdjust`. For operations that filter by family, both `Select` and `Check` must be nonzero for the exact family. Enabling the step alone may leave no target.

| Kind in order | Action and relevant parameters |
| --- | --- |
| 3–6 | Contrast, auto contrast, tone curve, levels. The curve stores four counts and 128 eight-byte points. Only active points run. |
| 7–11 | Soft blur, hard blur, soft sharpen, hard sharpen, invert. Invert changes RGB where alpha is nonzero, or alpha alone in mode 4. |
| 15–18 | Unsharp mask, Gaussian blur, HSV, color balance. `use_millimeters` selects metric or pixel Gaussian radius. |
| 19–21 | Line width, line smoothing, dust removal. Width works on whole eligible lines regardless of marks. Smoothing processes visible vector line planes. |
| 22–25 | Color replacement, consecutive fill, restricted airbrush, split or send. Rows run in stored order. |
| 26–27 | Change size or resolution. Size unit 0 uses `ViewWidth` and `ViewHeight`. Resolution uses explicit pixel dimensions without resampling. Keep the label `ViewResolutiont`. |
| 28–31 | Mirror horizontally or vertically, rotate left or right. Apply to the whole page including hidden layers. Rotation swaps width and height. |
| 32, 34 | Convert to Paint or normal raster. `LeaveSrc` preserves the source. DGA mode 2 skips conversion. |
| 33 | Change margins. Changing the canvas size moves the origin and clears history. Changing resolution also clears history. |
| 35 | Set layer visibility. Marks visibility dirty without adding undo history, even for an unchanged value. |

For kinds 3, 5, 6, 15–18 and 21 with `OwnSetting=0`, provide `--global KIND PFF` for raw recipes. Native loading reads the corresponding `Filter` settings once. `ShowDialog=1` needs an accepted packet via `--settings ITEM PFF`, where ITEM is the zero-based position including Input. `--global` and `--settings` apply to `batch-files`, `batch-current` and `batch-sequence`. With no settings provider, a requested dialog fails before processing. A provider missing a particular item cancels that step with status 2. The driver applies accepted parameters to a private copy.

[Restricted airbrush](../../src/workflow/batch_columns.cpp) averages only listed color classes, using a frozen source for each row. Vector regions share an embedded texture per row and plane. Send copies four bytes per step even on 64-bit storage, then clears the source to `00FFFFFF`. A column operation publishes after all rows succeed. [Filters](../../src/workflow/batch_operation.cpp) commit each owner separately, so a later failure can leave earlier edits in a live document. See [operation tests](../../tests/batch_operation_contracts.cpp).

## Read or copy a recipe directory

[`BatchSetArchive`](../../include/retas/batch_set_archive.hpp) takes the directory shown below. Native commands take its **parent**, the global preference root. Files and key suffixes use one-based positions.

```text
BatchSet/
  pref.pff
  BatchList1/
    pref.pff
    BatchItem1/pref.pff
    BatchItem2/pref.pff
    BatchItem3/pref.pff
```

The root stores `BatchSetCount`, `BatchListKindN` and `OpenFolder`. A list stores `BatchListCount`, `BatchListName`, `BatchListFocus` and `BatchItemKindN`. Input includes `SourceKind`, focus fields, `ADFFlag`, `FileCount` and `FilePathN`, then `FolderCount` and `FolderPathN`. Output stores `SourceKind`, `LayerName`, `DivideFlag`, `Path`, `NumberKind`, `WARN`, `Number`, `Extension`, `CutFolderName` and `WaitTime` in that order.

- [Raw directory copies](../../src/io/preferences/batch_set_archive.cpp) via `batch-set-copy` preserve unknown files, unused directories, duplicates and gaps. Missing input paths become empty. Typed edits use ASCII. An omitted optional value leaves the previous field in place. An explicit empty string writes one space.
- [Native loading](../../src/io/preferences/native_batch_set_preferences.cpp) skips absent directories and uses defaults for existing directories without a file. Nonempty lists focus the last present item. Missing input paths reuse the previous value across the file and folder lists. If only `FilePath1=A` and `FolderPath2=B` exist with both counts set to 2, the lists become `[A,A]` and `[A,B]`. A single space clears the carried value.
- `batch-set-copy-native` needs `OpenFolder` and every Output field. Supply missing defaults with `--batch-open-folder`, `--batch-output`, `--batch-prefix`, `--batch-number` and `--batch-number-kind`. Present fields win. The writer validates first and closes each item before its list, then closes the root. Earlier leaves survive a later failure. See [native preference rules](preferences.md) and [tests](../../tests/native_batch_set_preferences_contracts.cpp).

## Resolve the native output directory

Continue in the same shell. This example creates a native recipe for horizontal mirroring, inspects the resolved path and runs it.

```sh
build/core/paintman_process - "$out/native" batch-set-prefs-native \
  --batch-input "$src" --batch-item 28 - --batch-output "$out/images" --pref-code-page 65001
build/core/paintman_process "$out/native" - batch-set-resolve-native \
  --batch-documents "$out" --pref-code-page 65001
build/core/paintman_process "$out/native" - batch-set-run-native \
  --batch-documents "$out" --pref-code-page 65001
```

Resolve requires an absolute `--batch-documents`. Both resolve and native run process every present Output, including in-place output. A missing or nonexistent path uses Documents without scanning that fallback. An existing directory with a nonempty catalog supplies its first basename as `CutFolderName`. Resolve to `-` reports JSON and may still update CF06. Resolve to a directory writes the normalized preferences.

The native recipe retains code-page bytes. The default is ASCII 20127. Use `--native` with `--pref-code-page` for the three `batch-files`, `batch-current` and `batch-sequence` workflows. Paths must convert losslessly. On POSIX, map Windows paths before running. The writer removes trailing backslashes from ordinary paths while retaining drive roots and double-byte characters such as CP932 `83 5C`. See [locale and path tests](../../tests/batch_locale_contracts.cpp).

## Recover after a conflict or cancellation

`batch-files` checks separate output names before starting the explicit file list or each recursive root. Existing targets, duplicate names, case aliases, symlinks and special files can stop the run. For example, 100 files under one fixed main number repeat `_01` in a single root. Split the work across different main numbers or output directories.

[Each file](../../tests/batch_driver_contracts.cpp) is saved independently. After a save, the driver calls `file_completed` with the input path and waits for positive `WaitTime` in seconds. A callback error, cancellation or later open failure leaves completed files in place. Check `path`, `output_path`, `saved` and `native_status` before retrying. Keep the recipe and borrowed sequence alive and serialize changes while callbacks run.

For an existing raw archive, write back only to its unchanged source root or choose a new destination. macOS and Linux require atomic directory exchange. Windows and FreeBSD use two renames with a brief gap. If rollback fails, the error identifies the backup. Preserve it and check whether a new target appeared before restoring. A cleanup error may report that publication already succeeded. See [archive tests](../../tests/batch_set_archive_contracts.cpp).
