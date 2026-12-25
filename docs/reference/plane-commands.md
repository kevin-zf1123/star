# Move selected pixels or toggle a companion plane

[简体中文](../zh/reference/plane-commands.zh.md) · [Documentation](../README.md)

In a CEL paint layer, the line and color planes share a page. Use `move-plane` to transfer raster content and `gray-view` to show or hide the companion while you work. For operations on the whole page, see [Canvas geometry](canvas-geometry.md).

## Read the command result

Run these commands from the repository root after [building the CLI](../command-line.md). The blank cel has no matching paint layer. Both commands still write output. This is a quick way to check how a batch script handles drawings that lack the requested planes.

```sh
p=build/core/paintman_process
src=tests/fixtures/blank_001.cel
out=$(mktemp -d)
"$p" "$src" "$out/transfer.cel" move-plane --selection-all
"$p" "$src" "$out/visibility.cel" gray-view
```

The first result includes `handled=true` and `performed=false`. The second gives `query_state=2` and `token=0`. To try a region on a paint layer, substitute its file and use `--selection 10 20 30 40` for a 30 × 40 rectangle at (10, 20).

## Move selected pixels

[`can_move_plane`](../../include/retas/move_plane.hpp) checks the **current** layer. It needs a selection, a decoded binary or gradation paint layer (`0x11000800` or `0x11001000`) and a decoded current plane other than the base raster. This query leaves destination selection to [`Document::move_plane`](../../src/tools/move_plane.cpp).

The command settles ordinary floating content and clears vector indication marks. It chooses the **first** matching paint layer in storage order. Within it, the current captured plane supplies the pixels and the last other captured plane receives them. When `performed` is true, C++ callers can inspect `layer`, `source_plane` and `destination_plane` in `MovePlaneOutcome`. The CLI reports the number of captured planes in `raster_items`. A missing matching layer, cleared selection or empty intersection can still leave the floating content settled. A matching layer with a missing source or destination raises an error.

| Selection | How the command moves pixels |
| --- | --- |
| Entire plane | Copies tiles when the two capture buffers match in width, height and depth. It then clears the source capture, even when the copy skipped a mismatch. Check those three fields before choosing this option. |
| Rectangle | Offsets the selection by its origin minus the layer position, clips to the layer and scales the edges by the source-to-layer DPI ratio. It copies the rectangle, converting depth as needed, then clears it in the source. |
| [Bitmap mask](selections.md) in the document API | Keeps the covered part in the destination capture and the uncovered part in the source. The carrier size and DPI determine which mask samples map to each plane. |

The partial transfers convert white to transparent on a 32-bit destination capture when the source uses mode 5. Writeback composites the captured area into the original destination. Rounding the area through layer coordinates can enlarge it by a pixel.

A completed transfer marks the document modified. One history item covers all captured raster planes using the original selection bounds plus its origin, clipped per raster. At different DPIs this undo region can differ from the written area. Floating settlement has its own item. A rejected or cancelled preparation leaves the live document untouched. See [transfer cases](../../tests/move_plane_contracts.cpp).

## Show or hide the companion

`GrayView` changes a visibility flag. All pixel samples retain their colors. The [query](../../include/retas/gray_view.hpp) searches the first gradation paint layer for the first Line (`0x11110001`) and Color (`0x12100001`) planes. With Line active it targets Color and vice versa. For another active plane it prefers Line, then Color. An absent current plane compares equal to an absent companion. A missing or undecoded target disables the command.

```cpp
#include <retas/gray_view.hpp>

bool toggle_companion(retas::Document& doc) {
    const auto choice = retas::query_gray_view(doc.data);
    return doc.execute_gray_view(choice.token);
}
```

| Query state | Line token | Color token | New `common.flags[1]` |
| --- | --- | --- | --- |
| 1, hidden | `0x101` | `0x102` | `0x100` |
| 5, visible | `0x201` | `0x202` | `0` |
| 2, disabled | `0` | `0` | Unchanged |

[Execution](../../src/canvas/gray_view.cpp) looks up the plane named by the token. Switching the active plane after querying keeps that target. A write advances the document generation. The return value reports a change in the flag. The command leaves undo and the modified flag alone, so save explicitly to retain visibility. The [GrayView tests](../../tests/gray_view_contracts.cpp) cover cached tokens, rendering and save/reopen.
