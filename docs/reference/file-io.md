# Open, save and restore CEL and DGA drawings

[简体中文](../zh/reference/file-io.zh.md) · [Documentation](../README.md)

In STAR, save the project to keep editing the drawing in context. For a standalone CEL or DGA, `paintman_inspect` reports the stored layers and can write either an exact copy or a new native file. Use [image output](image-output.md) for a flattened image and [exposure sheets](exposure-sheets.md) for SXF and TSF files.

## Inspect a drawing and check the copy

Run these commands from the repository root after building `paintman_inspect`. They write to a fresh temporary directory.

```sh
out=$(mktemp -d)
src=tests/fixtures/brush_b_guard_repair.cel
build/core/paintman_inspect "$src" --exact "$out/copy.cel"
cmp "$src" "$out/copy.cel"
build/core/paintman_inspect "$src" --canonical "$out/saved.cel"
build/core/paintman_inspect "$out/saved.cel"
```

The [fixture](../../tests/fixtures/brush_b_guard_repair.cel) is 2340 × 1654 with one 32-bit raster plane and two allocated tiles. `cmp` prints nothing for identical files. The [inspector](../../src/cli/inspect.cpp) prints JSON for its **input** before writing. Check its exit status and inspect the output separately. It returns 1 for a read, decode or write failure and 2 for invalid usage.

`--exact` copies the original bytes after decoding. `--canonical` re-encodes the input family, even when the output suffix differs. For a format change, use `Document::save`, which selects DGA for a case-insensitive `.dga` suffix and CEL otherwise.

## Save through the library

The following C++23 functions use the [document API](../../include/retas/document.hpp). Call the first for a new drawing. Call the second when preserving an unchanged file byte for byte matters.

```cpp
#include <retas/document.hpp>

void new_drawing(const std::filesystem::path& path) {
    retas::Document doc(retas::make_document(1280, 960, 32, 144));
    doc.save(path, retas::SavePolicy::LegacyCanonical, 6);
}

bool copy_original(retas::Document& doc, const std::filesystem::path& path) {
    if (!doc.can_save_exact())
        return false;
    doc.save(path, retas::SavePolicy::ExactRaw);
    return true;
}
```

`can_save_exact()` compares the live contents with the saved baseline and checks for active editing operations. A document can be unmodified and still fail this check. A page stored only inside a container lacks an independent original. `ExactRaw` skips compression and preview options, leaves the document path and baseline alone and rejects a floating selection. I/O errors propagate to the caller.

[Ordinary save](../../src/document/document.cpp) validates the compression level and settles floating content before taking a private snapshot. It optimizes the snapshot, prepares the encoded file and a separate saved baseline, then checks the document generation, path and contents again before replacing the destination. Only a successful replacement installs the optimized tiles and marks the document saved.

On failure, the previous file remains and the optimized copy stays unpublished. Floating content may already have been settled. Serialize edits to the document and any shared tile buffers with saving. When a background save finishes, `accept_saved_snapshot` returns false if newer edits exist. The file association advances, and the newer artwork stays modified. See [history and snapshot tests](../../tests/document_history_contracts.cpp).

## Read the native layout

The [CEL codec](../../src/io/cel/native_cel.cpp) uses [big-endian archive fields](../../include/retas/archive.hpp). Each section starts with a `u32` byte count excluding the count itself. A `FormatError` includes the offset of the failed read.

| File order | Stored content |
| --- | --- |
| Header | `CCEL` or `CDGA`, then `u16` version. Canonical output writes `0x0100`. The reader rejects a high byte above 1. |
| Preview section | Each `u16` key precedes a raster. Key 1 fits 128 × 96 and key 2 fits 64 × 48. CEL adds key 4 fitting 160 × 120. |
| Base section | Canvas size, resolution, frame geometry and other `BaseInfo` fields |
| Layers section | `i32` count, `i32` current layer, then a `u32` family and a section per layer. The reader keeps the remaining bytes. |
| Tail | Preserved trailing data and optional STAR effects. Readers that skip the effects see the underlying artwork. |

Enabling `NativePreviewOptions::v5_compatible` prepends a full-size quality preview under key 8. It fails if that preview cannot be rendered. Ordinary save can retain an existing preview for unsupported content. `match_dga_preview` tries to reproduce saved preview pixels when the minimum line width setting is unknown and returns `nullopt` if no setting matches. See [preview geometry](../../tests/native_cel_interop_contracts.cpp).

Compression accepts -1 through 9. Zero writes raw tile blocks and -1 selects the zlib default. A supplied level forces re-encoding of modeled CEL rasters. Omitting it allows unchanged CEL sections to keep their bytes. DGA always writes raster planes at -1 and uses the chosen level for previews. A rewritten plane retains its family extension and suffix.

## Explain a change in tile count

[`Raster::optimize_storage`](../../src/canvas/raster/raster.cpp) validates every tile before removing any. It checks only logical pixels inside each allocated 256 × 256 tile. One qualifying sample keeps the whole tile, including hidden colors and padding. A Stylos one-bit line plane can be eight times the page dimensions on each axis, with 8192 bytes per unpacked tile. Absent tiles need no allocation during cleanup.

| Depth | A tile survives when at least one sample meets this condition |
| --- | --- |
| 1 or 8 | Nonzero bit or byte |
| 2 | Full tiles require `byte & 0xAA`, meaning code 2 or 3. Partial edge tiles also keep code 1. |
| 16 | Alpha at byte 0 is nonzero |
| 24 | Any B, G or R byte is nonzero |
| 32 | Alpha at byte 3 is nonzero |
| 64 | The little-endian alpha at bytes 6–7 is nonzero |

For example, an all-black 24-bit tile disappears and an all-white tile survives. Hidden RGB alone cannot keep a fully transparent 32-bit tile. Optimization skips 24-bit color orders other than 4 and 32/64-bit orders other than 3. [Storage tests](../../tests/native_storage_contracts.cpp) cover edge tiles, failed writes, independent baselines and DGA compression.

## Restore saved pixels or retry a save

In STAR, [revert](../../src/studio/app/paper_actions.cpp) reads the saved snapshot attached to the drawing. Reverting the whole drawing clears the selection. Reverting a layer uses its persistent runtime identity. With an active selection, STAR restores just the selected raster region. For a layer containing ink data, clear the selection to restore the whole layer.

Library callers capture `saved_raster_bindings(data, false)` for file IDs on load or pass `true` for one-based IDs after canonical save. [`revert_raster_selection`](../../src/workflow/file_workflow.cpp) needs a modified document with an active selection and a selected, visible, unlocked raster layer. Finish floating edits, frame moves and vanishing point moves first. Missing IDs or absent overlap produce no edit. Duplicate IDs, incompatible matched layers and invalid masks abort the private copy. An accepted copy keeps the selection and adds one undo step even for equal samples.

For mixed DPI, the layer supplies the origin. Each plane scales and truncates its rectangle edges by plane DPI divided by layer DPI. The mask expands independently by the integer part of raster DPI divided by page DPI. Ratios below one skip that mask pass. Pixel copying uses offsets without another resize. Destinations of 32 or 64 bits use byte-normalized blending. Lower depths use typed pixel conversion.

If STAR reports a [save problem](../../src/studio/app/save_problem.cpp), check the named destination. Retry after restoring access, or save separately to preserve both copies. Replacing a recognized project target requires confirmation. On iPad, a folder access request must select the file's parent directory.

For headless applications, [`CloseSavePolicy`](../../include/retas/file_workflow.hpp) accepts a clean document or a nonfinal view immediately. A modified final view prompts unless its document kind enables automatic saving and its path is eligible. `prepare_score_close` writes SXF, returns false on cancellation, a stale answer or an unnamed save, and propagates write errors.
