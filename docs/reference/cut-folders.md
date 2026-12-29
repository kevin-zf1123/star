# Open, create and refresh a RETAS cut

[简体中文](../zh/reference/cut-folders.zh.md) · [Documentation](../README.md)

Open the cut directory, its `.mn6`, or a specific `.sxf` in STAR. To find a drawing for an exposure, start with the sheet column, locate its drawing folder, then look up the stored number in `cfinfo.cf6`. The number, filename and film position are independent. A file called `A012.cel` can be registered as `7` at position 3.

## Find the project and its sheet

```text
CUT/
  CUT.mn6
  CUT.sxf
  CUT.sxf.retas.msgpack
  Layout/
  BG/
  Key Animation/A/
  Inbetween/A/
    cfinfo.cf6
    A012.cel
```

[STAR project loading](../../src/studio/project/storage.cpp) treats an MN6 selection as opening its parent. A folder with one SXF uses it. Without an SXF, STAR can use a single XDTS, then a single `.ats.json`. When the choice is ambiguous, open the intended sheet directly. Discovery skips symlinks and directories containing another cut. A loose sheet only grants access to adjacent artwork in recognized locations. A same-stem MN6 or a native animation directory widens the search to the cut.

STAR reads the original index bytes and uses the selected sheet's same-stem MN6 to infer the catalog language when the default encoding is UTF-8. For a cut without a sheet it checks the directory's own name. A matching MN6 can supply paper dimensions for a sheet without drawings. STAR saves additional project information beside the sheet in `<sheet>.retas.msgpack`. A folder without a sheet uses `retas-studio.msgpack`. See [timeline saving](../../src/studio/project/timeline_save.cpp) and [project delivery](../../src/studio/project/delivery.cpp).

[STAR packages](../../src/studio/project/package.cpp) use ZIP storage for `.star` and `.zip`. Put one SXF at the root or enclose the cut in a single folder with one direct SXF. A package without SXF needs artwork or an exchange sheet. The reader accepts stored and deflated entries, checks names and duplicate paths before extraction, and unpacks into a private directory. It checks the source again before replacing the package. Encrypted entries, links and paths escaping the root are rejected.

The [film panel](../../src/studio/app/film.cpp) can group drawings by timeline folder, including cameras and nested groups. Remaining Stylos drawings use their actual top-level directories. Unassigned root pictures in a directory or ZIP appear in **Other**. Browsing those files creates no exposure. A full native delivery creates the four directories shown above and writes indexes for the drawing banks. A partial track export keeps the complete SXF and omits empty indexes for excluded tracks. Registration order resolves duplicate numbers, while `position` controls display.

STAR stores cumulative drawing time in project metadata as `workTimeMs`. For `CUT.sxf` the companion file is `CUT.sxf.retas.msgpack`. A directory without a sheet uses `retas-studio.msgpack`. A ZIP or STAR project includes the metadata in its package. Reopening restores the counter. Saving time leaves native exposure cells unchanged.

## Add and rename tracks

Choose **Add track** in the film panel, exposure sheet or timeline. Enter a folder name and press Return. The new track starts empty. In a grouped CLIP file, adding a track from a group tab places the animation folder in that group.

Double-click the track name in the film panel or the column heading on the exposure sheet. On the timeline, right-click the track and choose **Rename track**. If the name is unavailable, STAR keeps the dialog open and selects the text so you can replace it. Use a name that the project encoding and the target file system can store. Avoid reserved Windows names, path separators and trailing spaces or periods.

Saving a native cut updates the paired SXF columns and their drawing folders. STAR preserves the filenames, registration order, exposures and other files inside a renamed folder. The same applies to ZIP and STAR packages. A CLIP file stores the name on its animation folder. If another program creates a conflicting destination before you save, STAR leaves it intact.

The film panel starts at the bottom of the CLIP layer stack. Use the order button to reverse the group tabs and track rows in that panel. The **Other** tab stays last. The order is saved with the workspace and leaves the drawings within each row, timing and layer stacking unchanged.

When the project has a matching ATS, saving also updates its track names and appends empty tracks. Existing people, task IDs, assignments and completion flags stay attached. STAR checks the project identity and track layout before applying the changes to the latest task data. If another editor changed the structure, resolve the conflict before saving. ATS v1 supports up to 32 tracks.

## Create a cut with a sheet

From the checkout, use an empty working directory and a built `build/core/paintman_process`. The commands below and in the related pages assume the program is on `PATH`. The nine hex strings label the nine category records in the [cut metadata](cut-metadata.md).

```sh
export PATH="$PWD/build/core:$PATH"
mkdir -p work
cd work
paintman_process - . score-cut-create --mn6-kind 1 --root-name CUT \
  --root-layers 2 --frames 24 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
paintman_process CUT/CUT.sxf - score-context
```

This creates 24 frames and two columns in each bank. Association opens six folders, including Layout and BG. The [workflow](../../src/workflow/score_workflow.cpp) commits the directory first and reports `created`, `score_created` and `error` separately. If sheet creation fails, the directory survives. `cut-root-create` creates just the directory tree and metadata. It takes the same root options without `--frames` and leaves CF06 creation to expansion.

[CutFolderRoot::create](../../src/io/project/cut_folder_root.cpp) takes an existing parent and returns an empty optional for an existing target. It checks component names and the planned tree, creates directories and saves immediately. On failure it attempts to remove just the tree it created. A CT06 input in place of `-` supplies the kind and selected RootInfo fields. `--mn6-kind` overrides the kind. New roots start with `field_34=24`, fresh categories, no models and one empty pencil group.

An explicit `--root-name` wins. Otherwise `cut_folder_name` formats `text_04/10/1c/28` as prefix P and parts M1/M2/M3. Numeric prefixes get minimum widths 3/3/4, retaining suffixes. Empty parts count as zero, other text stays literal. For `Project/3/7/12` the `--root-name-kind` choices 0 through 3 give `C-007-0012`, `007-0012`, `003-007-0012` and `Project-003-007-0012`. Only the directory name gets padding.

Let `N` be `layer_count` and `B` be 1 if `omit_background` is nonzero, otherwise 0. The flag changes the upper bound.

- Kind 1 creates Layout, BG and both animation banks with labels 1 through `N-B` under each bank. Other kinds except 2 use this creation layout.
- Kind 2 creates `-LO` and labels 0 through `N-B`. For a label `A`, either flag creates `A/A`, `--root-key 1 1` adds `A/A+` and `--root-inbetween 1 1` adds `A/A-`. Empty flag arrays mean zero. Populated arrays must span all indices.
- `cut_folder_layer_name(0)` is `-BG`. For positive `i`, divide `i-1` by 26. Use the low byte of `0x40 + quotient` as a prefix if both the quotient and byte are nonzero, followed by `A + remainder`. This gives `26=Z`, `27=AA`, `702=ZZ`, `703=[A` and `4993=A`. Creation rejects unsafe results such as the separator in label 729.

## Associate a root and expand drawing folders

For a background read with [retas_core](../../include/retas/cut_folder_root.hpp), keep the root and its child views alive while consuming the index. This fragment assumes the example's working directory.

```cpp
#include "retas/cut_folder_root.hpp"

std::size_t count_folders() {
    retas::CutFolderRootLoadSettings options;
    options.model_root = R"(C:\CUT)";
    options.read_only = true;
    auto root = retas::CutFolderRoot::load("CUT/CUT.mn6", options);
    root.expand_children(0, {{"png", "tga"}});
    auto count = root.child_count();
    root.close();
    return count;
}
```

[Directory admission](../../src/io/project/cut_folder_root_load.cpp) considers visible direct regular files in host enumeration order. The last MN6 takes precedence over the last MNG. Admission loads the selected MN6 fully, returning its raw kind or kind 0 with a path and error on ordinary failure. An MNG alone yields kind 2 before parsing. No candidate yields kind 0 with an empty path. An explicit `load` interprets only a case-insensitive `.mng` suffix as management data. It binds that file and a same-stem MN6 target. For MN6 of kind other than 1 it binds the first visible MNG in the parent, regardless of stem.

Before saving with `cut-root-save`, run `cut-root-load` and check `model_failures` and `mng`. A save writes the loaded list before reporting failures. If a model failed to load, its entry will be missing from the saved MN6. A kind 2 cut also writes the bound MNG, which can have a different name. Use [mn6-copy](cut-metadata.md) to copy the archive without loading its models.

Ordinary admission and loading can write generated model thumbnails back to source images. Expansion can write indexes. `read_only` suppresses these automatic writes and skips the root save on close. Keep background callers on the read APIs since an explicit `save()` can still write. For inspection without binding any images, use `mn6-info` and `cf6-info`.

[Expansion](../../src/io/project/cut_folder_root_children.cpp) starts with empty groups on a fresh root. Kind 1 uses the low 16 bits of the mask. Zero there selects all groups. Otherwise it recognizes the following bits in view and close order. Exact role names are case sensitive.

| Mask | Directory opened | Flags |
| --- | --- | --- |
| 1 | `Layout` | `0x1001` |
| 4 | `Key Animation/<name>` | `0x1004` |
| 8 | `Inbetween/<name>` | `0x1008` |
| 2 | `BG` | `0x1002` |

Kind 2 ignores the mask and uses the Inbetween group. It skips the exact top-level `-Key`. Each visible directory contributes its visible child directories (`0x2018`) or, if there are none, itself (`0x2008`). Even a failed child open suppresses the outer fallback. Both kinds add bit 1 for final names `Layout` or `-LO` and bit 2 for `BG` or `-BG`. Other kinds have no expansion rule.

Each group sorts Layout/`-LO`, BG/`-BG`, Key Animation/`-Key`, Inbetween, then ordinary names. A `compare_paths` result orders ties, including an explicit zero for equality. Otherwise the encoded basename key folds ASCII case. CP1252 keeps unsigned high bytes, UTF-8 compares bytes, and the supported East Asian code pages pack a mapped double-byte character as one unit. Equal keys preserve discovery order. The comparison callback must preserve a strict weak order and leave the root and files alone.

Expansion prunes missing paths in selected groups and reuses existing owners by encoded relative path within each group. It leaves the cache intact when the root disappears. To pick up new images or external CF06 edits, call `clear_children(mask)` before expanding again. `child_folders()` returns borrowed views stable across sorting and insertion. Pruning, clearing or closing can invalidate them.

A failed child open adds a `child_failures()` diagnostic and skips that child. Ordinary enumeration failure closes the selected groups before propagating the error. Sorting commits one group at a time. Cancellation or resource exhaustion preserves admitted owners and completed writes. Calls are synchronous. Serialize access to owners, files and the shared `CelFolderBudget`, which accumulates work and allocation estimates across calls, including failures.

## Refresh CF06 and save changes

[CelFolder::open](../../src/io/project/cel_folder.cpp) removes only rows whose files disappeared. It keeps duplicates, positions, labels and order for every surviving path, even hidden paths and directories. It appends visible direct regular files in discovery order, skipping symlinks, `.lnk` and `.tsf`. Filename comparison is case sensitive. Supply other readable image extensions without dots. CEL/DGA get a separate probe for `CCEL`/`CDGA`, a version through `0x01ff`, two skipped sections and the layer list. Finding family `0x10040000` or completing the scan admits the file.

An empty index starts at position 0. Later entries increment the last position and raise `field_70` to one beyond it when needed, with signed 32-bit wrap. `set_position` requires a free, nonnegative position below `INT32_MAX` and stably sorts after a move. Automatic labels take the last decimal run in the stem, remove leading zeros, cap positive numbers at 6000 and keep up to two suffix slots for uppercase ASCII letters, digits, `+` or `-`. Zero gives an empty label. Double-byte suffix characters skip a slot assignment. `A001a.cel` becomes `1A`, CP932 `A12ソb.cel` becomes `12B` and `A12!b.cel` becomes `12`.

A missing index is written on ordinary open, even in an empty folder. Changes to an existing index wait for `close()`. An unchanged index retains all bytes. A read-only file suppresses writing, clears dirty state and sets `write_suppressed()`. Root `save()` writes metadata even when clean, first MN6 then a bound kind 2 MNG. A read-only MN6 suppresses both. Files are replaced atomically one by one. If MNG fails, the new MN6 and the previous dirty state survive.

Root `close()` saves dirty metadata then closes children, even when the MN6 write was suppressed. A failure leaves the failed and later owners for retry. Successful close is idempotent. Destruction and move assignment perform no implicit writes.

## Share a root or build an output catalog

The [root manager](../../src/io/project/cut_folder_root_manager.cpp) compares absolute request spellings with each cached `archive_path()` in acquisition order, ignoring ASCII case and trailing slashes. It preserves `.` and `..`. Two acquisitions of `shot.mng` can create separate owners with the same `shot.mn6` target. A subsequent MN6 request returns the first, even if the file is absent. A hit reuses settings and pending changes. Pair each `acquire` with `release`. A successful release clears that pointer. Last release closes first, retaining the pointer and one reference on failure. Manager close invalidates all completed entries irrespective of reference count.

[BatchSet catalog scanning](../../src/io/project/cut_folder.cpp) opens each visible direct MNG separately in discovery order. It applies kind 2 discovery, sorts each root, appends its paths and closes it. The Windows adapter can use Shell ordering. Two MNGs can list the same path twice. `management_found` can be true with no accepted folders. A missing scan path or a regular file gives an empty catalog.

`load_native_batch_set_environment` replaces a missing, empty or nonexistent Output path with the supplied absolute Documents path and skips scanning that fallback. Existing paths are scanned regardless of SourceKind or DivideFlag. The first folder's full basename replaces CutFolderName, while an empty catalog keeps the stored name. Runtime paths and flags stay outside PFF. Invalid encoding or an unmapped Windows path raises an error.

```sh
paintman_process CUT/Inbetween/A - cf6-refresh --cf6-image-extension png --pref-code-page 932
paintman_process CUT - mng-catalog --cf6-image-extension png --pref-code-page 932
```

The example kind 1 cut has no MNG, so the second command returns an empty catalog. For `cut-root-load`, `cut-root-save`, `cut-root-children` and `cut-root-cache`, pass an MN6 or MNG, output `-`, `--model-root 'C:\CUT'` and the nine labels above. `cut-root-admit` takes a directory. Repeat `--root-child-mask 4`, `--root-child-clear-mask 4` and `--root-child-mask 4` to reopen Key Animation. Cache actions start at lease 0 and accept `--root-cache-acquire path`, `--root-cache-expand lease mask` and `--root-cache-release lease` in order. Output `-` selects JSON and still allows file writes.

See the tests for [creation](../../tests/cut_folder_root_contracts.cpp), [loading](../../tests/cut_folder_root_load_contracts.cpp), [child reuse](../../tests/cut_folder_root_children_contracts.cpp), [references](../../tests/cut_folder_root_manager_contracts.cpp), [refresh](../../tests/cel_folder_contracts.cpp), [catalogs](../../tests/cut_folder_contracts.cpp), [packages](../../tests/studio/package.cpp) and [delivery](../../tests/studio/delivery.cpp). Continue with [exposure sheets](exposure-sheets.md).
