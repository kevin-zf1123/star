# Apply a compatibility filter

[简体中文](../zh/reference/filter-application.zh.md) · [Documentation](../README.md)

For an editable effect on a STAR layer or folder, use the [non-destructive filter stack](../spider-effects.md). The [STAR editor](../../src/studio/app/filter_editor.cpp) previews a draft and commits the stack. The compatibility functions in [`retas/filters.hpp`](../../include/retas/filters.hpp) write raster data. Use them to process a CEL, inspect native channel values or reproduce a Batch operation.

| Task | Entry point | Who owns Undo |
| --- | --- | --- |
| Change one raster or a rectangle in it | `apply_filter`, `apply_filter_region` on `Raster&` | Caller |
| Process the current layer in a data copy | Same functions on `DocumentData&` | Caller, optionally through `Document::transact` |
| Apply a filter using the document selection and marked planes | [`Document::apply_*_filter`](../../include/retas/document.hpp) or `capture_filter_preview` and `commit_filter_preview` | Document, for the recorded regions |
| Supply a tool range and mask in layer coordinates | [`apply_filter_tool`](../../include/retas/filter_tools.hpp) or `Document::apply_dust_tool` | Caller for the data function, Document for the Dust method |
| Process a file with a recipe | `paintman_process` with `batch-current` | Save the result to a separate file |

See [color and lookup tables](filter-color.md), [blur and sharpening](filter-kernels.md) and [Dust](filter-dust.md) for settings, depth limits and numerical examples.

## Run a soft blur on a CEL

From the repository root, use a build with BatchSet support. This example creates a recipe with one processing step, runs it on a sample drawing and renders the result in a fresh directory. The final `-` on the recipe command selects the default settings for item 7.

```sh
process=build/core/paintman_process
src=tests/fixtures/brush_b_guard_repair.cel
out=$(mktemp -d)
"$process" - "$out/recipe" batch-set-prefs --batch-input "$src" --batch-output "$out" --name Blur --batch-item 7 -
"$process" "$out/recipe" "$out/soft.cel" batch-current --document "$src"
"$process" "$out/soft.cel" "$out/soft.png" render
printf '%s\n' "$out/soft.png"
```

Expect three recipe entries including input and output. For this fixture, `batch-current` reports `items=1` and `native_status=1219`. A completed run with status 1 can mean the recipe skipped the layer. Check the layer family and its `select` and `check` flags in the item settings. A run that aborts with status 2 fails the CLI command.

| Batch item | Operation |
| --- | --- |
| 3, 4, 5, 6 | Contrast, AutoContrast, ToneCurve, Level |
| 7, 8, 9, 10 | BlurSoft, BlurHard, SharpSoft, SharpHard |
| 11 | Invert, available through Batch only |
| 15, 16, 17, 18, 21 | UnsharpMask, GaussianBlur, Hsv, ColorBalance, Dust |

These are [Batch factory IDs](../../src/workflow/batch_operation.cpp). Supply a matching item PFF in place of the final `-` to choose parameters and target families. Batch processes matching owners individually and bypasses the ordinary mark checks. For items 3, 5 and 6, `make_adjust` bypasses layer matching. It appends one plane to a topmost Adjust layer or creates a new Adjust layer on top. This returns status 1 and records a structural undo item. The [CLI](../../src/cli/batch_workflow.cpp) also supports file lists and sequences. Check the destination before running a file list because a recipe can replace its inputs.

## Filter a rectangle without history

This C++23 example links against `retas_core`. It darkens only the first pixel. A `Rect` holds x, y, width and height. Its right and bottom edges are exclusive.

```cpp
#include "retas/filters.hpp"

int main() {
    using namespace retas;
    Raster image(2, 1, 32, 144);
    image.set_pixel(0, 0, Pixel::rgba8(60, 80, 100));
    image.set_pixel(1, 0, Pixel::rgba8(60, 80, 100));
    const auto result = apply_filter_region(image, FilterKind::Contrast,
        ContrastSettings{0, -20}, Rect{0, 0, 1, 1});
    return result.modified() && result.changed_pixels == 1 &&
           image.pixel(0, 0) == Pixel::rgba8(40, 60, 80) &&
           image.pixel(1, 0) == Pixel::rgba8(60, 80, 100) ? 0 : 1;
}
```

The [region functions](../../src/filters/filters.cpp) read the source and stage output privately. `Raster` takes local bounds and coverage. `DocumentData` takes document bounds and layer-local coverage. It subtracts the layer origin once. Passing bounds or coverage requires equal document, layer, plane and raster DPI for each target. A rejected or cancelled target discards the entire set of staged changes.

On supported layers, `DocumentData` normally visits visible raster planes. If the current plane uses opacity mode 4, it selects only that plane. Gaussian processes the visible current plane of a visible layer. For AutoContrast and Dust, a current mode 4 plane on a primary execution family rejects the request. The fixed presets also admit family `0x14002000` here.

Use `FilterResult::modified()` to decide whether to publish a data edit. It tests for `Applied`. A new transparent tile or a write to padding can give zero changed pixels. Dust can report a completed scan with identical storage. `Unchanged` leaves the input intact. Check `cancelled()` and `rejected()` separately and read `error` on rejection.

## Prepare and commit a document edit

On a fresh `make_document`, mark both the layer and its plane with `common.flags[2] = 1`. Use the direct method, such as `doc.apply_contrast_filter({0, -20})`, for an ordinary edit. To try several settings on the same source, capture once and call `run` for each candidate. This function expects settled artwork in an eligible document. Capture can throw, so the calling command must handle exceptions.

```cpp
#include "retas/filters.hpp"

retas::FilterDriverResult darken(retas::Document& doc, std::stop_token stop) {
    using namespace retas;
    auto preview = doc.capture_filter_preview(FilterKind::Contrast, stop);
    auto result = preview.run(ContrastSettings{0, -20}, true, stop);
    if (!preview.ready())
        return result;
    return doc.commit_filter_preview(preview, stop, "Darken");
}
```

The [capture](../../src/document/document.cpp) owns a deep copy of the artwork and selection. Keep the originating document alive. Serialize calls across all copies of the preview and join any worker before checking `ready()` or committing. Each accepted run starts from the original capture and replaces the previous candidate. Cancelling or rejecting that computation leaves it unready. Discarding the preview leaves the live document unchanged.

Commit checks the originating document, artwork, plane identities, selection, generations and history again after preparing storage. A successful commit consumes every alias. Cancellation or an allocation failure during commit leaves a ready candidate available for retry. Recapture after a source change. Invalid inputs, unsafe tile accesses, overflow and exhausted work or storage limits discard private edits. `FilterPreview::resources()` returns cumulative storage and work for the prepared operation, including history after commit.

### Choose the planes

The [document driver](../../src/filters/filter_document.cpp) separates command availability from raster execution. For a raster owner, `can_apply_document_filter` needs a decoded visible layer, a valid current plane and at least one marked, visible, operable plane. Check `document_filter_executes_on_layer` for the chosen kind and layer family before capture.

| Layer family | Ordinary raster execution |
| --- | --- |
| `0x10000100`, `0x11000800`, `0x11001000`, `0x18004000` | All 13 ordinary kinds |
| `0x10000400` | Query admits ordinary kinds. Only Dust executes on the raster |
| `0x10008000`, `0x12000200`, `0x14002000` | Dust only, including current mode 4 |
| `0x40000200` | Contrast, Level and ToneCurve use the separate [Adjust path](adjustments.md) through their direct methods |

On the first two rows, query excludes a current mode 4 plane for Dust and AutoContrast. A marked mode 4 sibling can still run when another mode is current. For execution, the layer must be marked, visible and operable. A visible current mode 4 plane runs alone, even if unmarked. Other modes visit marked visible planes in stored order. Once the query succeeds, individual busy and operability flags do not suppress these visits.

Each bound or processed raster must match its plane's width, height and depth. DPI values must be positive and finite. Dust also requires the plane and raster DPI to match. A physical tile contains 256 × 256 samples including padding. Canonical color order is 0 for depths 1, 2, 8 and 16, 4 for RGB24 and 3 for RGBA32/64. Missing tiles that need storage start at zero below RGB24, white BGR at RGB24 and transparent white at RGBA depths.

### Map the document selection

The [selection state](../../include/retas/selection.hpp) belongs to the document. Repeating with saved settings requires a fresh capture to use the latest selection. For color, Unsharp and fixed convolution, [the point test](../../src/filters/filter_table_selection.hpp) uses the full raster for `Cleared` (0) and `FullPlane` (1). For the remaining states, compute the following in each axis. DPI here comes from the layer and plane Common records.

```text
delta = selection.origin - layer.origin
R = intersect(selection.bounds + delta, raster page)
q = trunc0(pixel * (layerDPI / planeDPI))
```

`Rectangle` (2) requires q inside R. `Mask` (3) and `VectorIndicated` (4) also require the original mask bit at `q - delta`. Plane origin, raster DPI and mask DPI add no transform. With layer DPI 100, plane DPI 200 and zero offset, a rectangle spanning x in [1, 2) admits columns 2 and 3. Intersect the unscaled rectangle with the raster before this test. An empty intersection differs from a nonempty rectangle containing zero set bits.

Selection restricts output centers. Convolutions can read outside the selection and AutoContrast computes statistics across the source. [Gaussian](filter-kernels.md) derives a page limit from the selection carrier. [Dust](filter-dust.md) maps edges per plane and removes excluded component points before choosing neighbors.

### Interpret status and Undo

| Ordinary result | What reaches the document |
| --- | --- |
| `Applied` (1219) | One history item and cleared Redo, even for identical pixels or zero recorded regions |
| `Skipped` (1) | Any dirty flags set while preparing history. Both history directions survive |
| `WorkerFailed` (2) | Execution stops at that plane. Earlier completed writes and prepared dirty flags survive. No new history item |
| `Cancelled` (0) or `Rejected` (-1) | No candidate changes to artwork or history |

**Ordinary execution** prepares history before processing. State 0 binds each plane's whole page. For states 1–4 it translates the stored bounds by `delta`, multiplies each edge by `plane0DPI / layerDPI`, truncates toward zero and clips to plane 0. An empty result skips all bindings. Otherwise every plane receives this common window clipped to its own page, including hidden planes and individually empty intersections.

**Cached execution** (`run(settings, true)`, the default) defers history until commit. It maps each raster plane's window using that plane's own DPI and skips empty windows. A ready `Skipped` or `WorkerFailed` candidate commits as `Applied`, including any completed writes. Pass `false` to retain the ordinary status and history rules.

[Undo and Redo](../../src/document/raster_history.hpp) resolve the captured plane identities and copy only the bound regions. Undo captures the opposite region for Redo on demand. Later selection, marks and visibility survive. Writes or tile allocations outside the recorded regions can survive Undo. Binding or replay sets `raster_modified` until Save. An empty history item can leave an unbound edit in a clean document. Check `status`, `storage_changed` and `changed_pixels` separately.

An exact whole-page history copy replaces the set of tiles and includes their padding. Partial copies retain raw codes and hidden color. A complete 256 × 256 block at depth 1, 2, 8 or 32 copies all its bytes or disappears when absent in the source. Other missing samples receive the depth's clear value. A partial-width copy at depth 1, 2 or 32 can allocate the tile immediately below the final row. A missing source at depth 64 can allocate the next tile to the right. Such extra allocations stay inside the target page. [Canonical CEL/DGA saving](../../src/canvas/raster/raster.cpp) separately removes empty coverage or fully transparent tiles and all-black RGB24 tiles.

The [selection tests](../../tests/filter_selection_contracts.cpp), [preview tests](../../tests/filter_dust_preview_contracts.cpp), [history tests](../../tests/filter_dust_history_contracts.cpp) and [Batch CLI tests](../../tests/batch_workflow_cli_contracts.cpp) exercise these paths.
