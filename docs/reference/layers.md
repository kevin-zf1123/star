# Drawing layers and planes

[简体中文](../zh/reference/layers.zh.md) · [Documentation](../README.md)

Use **Drawing > New layer** to add artwork to the active drawing. Use **New plane** to add a main line, color trace or other channel inside a layer. The **Layers** panel controls the drawing on the canvas. Its folders group artwork within that drawing. Track folders and exposures belong to the timeline.

## Choose what an edit affects

Click a layer or plane to use it alone. The pencil over a wavy line marks the current layer, which stays selected. Shift-click a range. Command-click on Mac or Ctrl-click elsewhere to add or remove a row. Tap a check directly for the same operation without a keyboard. Start on a check and drag down the column to apply its new state to each row you cross. Hold near the top or bottom to scroll and continue.

The eye changes visibility. A hidden plane or a layer inside a hidden group cannot accept a stroke. A checked folder includes its descendants for [selection edits](selections.md) and [transforms](floating-selection.md). To exclude a plane, clear the enclosing folders, check the layer and clear the plane.

Shift-click a mask thumbnail to toggle its effect and keep the current selection. Click the mask to enable it, select its owner alone and paint the mask. A linked mask only turns on. Command-click or Ctrl-click the image thumbnail to select its raw alpha, ignoring the owner's mask and opacity. The same modifier on a mask thumbnail selects its coverage even if the mask is off.

STAR stores checks per drawing, using runtime layer and plane identities and folder IDs. With no checks, `selected_art` returns the eligible current plane. It skips hidden, fully transparent and undecoded objects. Copy can read locked artwork. Clear and Transform skip locked layers, locked folders, locked planes and layers with locked alpha. Transform also checks resolution and supported plane types.

**Layer properties** edits the name and opacity, and can set the paper tint on correction layers. **Plane properties** edits the name and, for fixed-color planes, the ink. Both name fields allow up to 255 bytes in the project encoding and reject embedded NULs. The panel's delete commands act on the current layer or current plane. STAR protects the last layer, locked targets and required plane roles.

## Create a drawing layer

In the New layer dialog, choose a name and type. A drawing with `DocumentData::dga` set has the choices below. Other drawings offer Raster in this dialog. **New Raster Layer** creates an ordinary raster directly.

| Type | Layer family | Initial contents |
| --- | --- | --- |
| Vector drawing | `0x22100000` | Color traces `0x21220001` and a selected main line `0x21210001`. The dialog lets you set the trace palette. |
| Raster | `0x10000100` | One ordinary raster plane `0x10000001`. |
| Raster drawing | `0x12000200` | Color traces `0x11220001` and main line `0x11210001` with 1-bit coverage. |
| Raster correction / Vector correction | `0x14002000` / `0x24400000` | Corresponding drawing planes, 50% layer opacity and a paper tint. |
| Shadow paint layer | `0x10040000` | Shadow fill `0x12400001` and boundary `0x11410001`, both in mode 5. Available once per drawing. |

For current layer index `i`, STAR normally inserts at `i + 1`. A new correction or shadow layer goes at `i`, as does a new layer when the current layer is a frame. Higher indices appear higher in the panel. The shadow command also requests boundary generation.

**New plane** requires an unlocked layer with an available plane type. Finish pending floating, text, frame or vanishing point edits first. The dialog remembers the last valid type on that layer and otherwise favors a color trace where available. A line plane can use a fixed ink.

| Current layer | Available plane types |
| --- | --- |
| Vector drawing or correction | Vector main line, vector color trace, raster detail line |
| Raster drawing or correction | Raster main line or color trace |
| Binary or gradation paint, raster indication | Ordinary raster |
| Vector paint | Vector main line, tone line, fill or ordinary raster |
| Frame or adjustment | Camera frame or adjustment helper, respectively |

An ordinary raster or selection layer has no additional plane type. The insertion rule appends types with bit `0x10000`, puts types with bit `0x20000` or ID `0x22100001` first, and otherwise inserts after the current plane.

## Copy or rearrange artwork

Check a layer or a folder and choose **Edit > Copy**. Each **Paste as new layer or plane** inserts an independent copy at the top of the destination stack. A complete drawing folder keeps its name, child order, visibility, masks and effects. Nested folders and hidden children travel with it. Copy a single plane instead to add it to a compatible layer. See [clipboard and selection rules](floating-selection.md).

- **Duplicate plane** appends a plane with a fresh identity, mode 1 and ordinal `field_14 = -1`. For eligible raster planes it copies the pixels. For vector drawing lines, rulers and shapes it copies the common properties into an empty plane.
- Drag a plane in its own layer to reorder it. To move it to another editable vector drawing or correction layer, drop it on the destination header or between its planes. The header accepts a drop even when folded. STAR opens the layer and selects the new front plane. A line marks an insertion gap. Hold the pointer near the top or bottom to scroll.
- A moved plane remains independent even when the destination already has the same ink. STAR preserves the plane color, shifts the geometry into the destination’s coordinate system and rebinds material strokes. Both layers need matching resolution and depth. The source keeps an empty plane if its last plane moves. Undo reverses the entire move.
- To duplicate **strokes**, hold the configured drag-to-duplicate modifier while dragging. The original remains in place. STAR assigns independent line IDs and brush data to the copy. Raster drag-copy within a layer supports the three dedicated line types.
- To group artwork, check whole layers or folders under a common parent and choose **Group checked layers**. A single plane cannot be grouped separately. Use **Ungroup** to keep the contents at the parent level.
- Drag a layer or folder by its row with a pen or the primary mouse button. On touch, start at the grip on the right. A highlighted folder accepts the item at the top, even when collapsed. A line inserts at that gap alongside the indicated row. Drop below the last row to return to the root. STAR rejects cycles.

The document keeps a flat `layers` array and a `groups` table. A layer's `appearance.group` identifies its parent. The [appearance codec](../../src/io/cel/layer_style.cpp) writes folder ID, parent, position (`gap`), name, blend mode, opacity and visibility. The extended folder record also stores labels, collapse and lock flags, clipping and masks. A folder can be empty without adding a drawing layer.

## Merge down in the Layers panel

Right-click the source row. A plane targets the next plane below it in the same drawing or correction layer. A layer targets the next sibling below it in the same folder. Hidden or locked targets cannot receive artwork. Undo restores the original objects and their selection.

| Source and target | Result |
| --- | --- |
| Vector plane onto vector plane | The lower plane receives the curves and supplies their color. Material brushes retain their paths, pressure and tips. |
| Vector layer onto vector layer | Each distinct pair of plane type and color gets a plane. Main lines and trace lines stay separate even if their colors match. The lower layer supplies the layer settings. |
| Vector layer onto ordinary raster | The visible result becomes editable pixels. A bitmap cannot merge into a vector layer. |
| Line art onto an 8× drawing or correction raster | For compatible sheets, STAR renders lines directly on the 1-bit subpixel grid and keeps colors on separate planes. A composite requiring full color uses ordinary pixels. |

[`layer_merge`](../../src/tools/layer_merge.cpp) remaps line IDs before binding material paths. A mask or effect that cannot be transferred onto a vector destination disables the merge. [Layer tests](../../tests/studio/appearance.cpp) cover brush colors, offsets, undo and DGA reopening.

## Build or convert layers in code

The [layer API](../../include/retas/layer_plane.hpp) exposes additional families. `new_layer_families(document)` filters its catalog by the file extension and existing owners. An existing frame excludes a second frame. An existing paint layer or a DGA path excludes all three paint families. A drawing layer also excludes them on unnamed and other-image paths. The STAR dialog uses its own choices above.

`make_stylos_vector_drawing_layer` creates a 32-bit owner with empty vector pools and high-water marks of −1. It reads `ColorTracePlaneNum`, takes `ColorTraceColorN` in descending index order modulo six, then appends the main line with `MainLineColor`. Vector children have zero width, height and depth and 16 times the owner DPI. The three raster line types `0x11210001`, `0x11220001` and `0x11240001` use eight times the width, height and DPI. A 100 × 80 drawing at 144 DPI therefore has an 800 × 640 line bitmap at 1152 DPI.

`make_layer` accepts 32- or 64-bit creation depth. Binary and gradation paint start with color `0x12100001` followed by `0x11110002` or `0x11110001`. Vector paint starts with `0x22100001` and `0x21110001` plus its own border. The [selection layer](selections.md) overrides the creation depth to 1. [Adjustment planes](adjustments.md) store a big-endian 32-bit kind and a length-delimited payload. Use `Document::set_adjust_parameters` to record edits to the helper independently of common properties.

Use `Document::edit_layer_plane` for an undoable conversion or merge. For example, with an open `retas::Document& doc` and a selected, visible, unlocked vector drawing layer, this requests a 64-bit raster copy.

```cpp
#include <retas/layer_plane.hpp>

bool copy_as_raster(retas::Document& doc) {
    retas::ElementConvertOptions options;
    options.family = 0x10000100;
    options.depth = 64;
    options.keep_source = true;
    return doc.edit_layer_plane(
        retas::LayerPlaneOperation::ConvertLayer, options, "Raster copy");
}
```

| Operation | Source and result |
| --- | --- |
| `ConvertLayer` | Collects selected, visible, uninhibited layers in storage order. General accepts 32 or 64 bits. Binary paint, gradation paint and indication use 32. A single source excludes its own type. Drawing layers and unselected paint layers prevent conversion to paint. Paint-to-paint conversion removes the source. |
| `ConvertPlane` | Appends the result to the current layer. Ordinary raster inherits the layer depth. Vector-to-vector removes the source. A single default raster paint role stays in place. |
| `MergeLayers` | Scans the whole document for equal families, including hidden and nonadjacent layers. The earliest survives. Families with bit `0x40000000` are excluded. |
| `MergePlanes` | Scans the current layer for equal families. Types with bit `0x00200000` must also match the full 64-bit color. The earliest survives. |

Merging can grow a layer to include allocated tiles, even empty ones, or the published vector cache extent. Vector layer merges remap the graph's IDs and references together. Converting raster lines to ordinary pixels uses 8 × 8 coverage with threshold 127. For text and indication layers, set `options.text_fonts = retas::ElementConvertTextFonts::Platform` to render glyph and leader masks at the destination DPI with a built platform font backend.

The [CLI](../../src/cli/process.cpp) can run the same conversion on layer zero of a vector drawing. Use `--text-font-backend system` when converting supported text layers.

```sh
paintman_process input.dga copy.dga layer-convert --layer 0 --convert-family general --depth 64 --keep-source 1
```

The document groups pending floating writeback with the structural edit. The free conversion and merge functions operate on `DocumentData` without history. Outside batch mode, an active mode-4 plane triggers a reset of all mode-4 planes to mode 1 before staging, except when merging planes on a layer with bit `0x40000000`. That reset survives a failed conversion and has no undo item. Serialize access to the document while preparing and publishing the edit.

## Source and tests

- [STAR layer panel](../../src/studio/app/layers.cpp), [folder and copy operations](../../src/tools/layer_actions.cpp) and [target filtering](../../src/studio/project/artwork.cpp). [Workbench tests](../../tests/studio/workbench.cpp) exercise folder drops, trace creation and DGA reopening.
- [Factories, conversion and merging](../../src/document/layer_plane.cpp), [document history](../../src/document/document.cpp), [layer tests](../../tests/layer_plane_contracts.cpp) and [text conversion tests](../../tests/text_layer_conversion_contracts.cpp).
