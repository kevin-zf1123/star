# Clipboard and floating selections

[简体中文](../zh/reference/floating-selection.zh.md) · [Documentation](../README.md)

For a whole drawing layer or folder, check it in **Layers** and choose **Edit > Copy**. This works without a selection, even with implicit canvas selection disabled. To copy or cut part of the drawing, make a [selection](selections.md) first. Switch to the destination drawing and choose a paste command.

## Choose a paste destination

| Command | What STAR does |
| --- | --- |
| **Paste as new layer or plane** | Adds independent layers. A single vector main line or color trace from a matching drawing or correction layer can become a new plane on the active layer. STAR clears the panel checks after this command. |
| **Paste to current plane** | Writes to the current layer and plane, clipping to the target. Show and unlock both first, including the containing group and alpha lock. |
| **Convert and paste** | Opens a dialog to name the destination and choose from compatible new layers and planes. STAR checks that the drawing is still current, applies the conversion on a copy and finishes the paste before replacing the drawing. |
| **File > New from clipboard** | Creates a separate picture. If the system clipboard revision still matches the STAR copy, STAR flattens its packet to a 32-bit picture sized to the capture frame. Otherwise it requests an image from the system clipboard. |

The first two commands use `Document::paste_settled` or publish a prepared drawing plane through the same history transaction. Creation, selection and writeback form one undo step. For example, copy part of the main line in a vector drawing. Pasting as new creates a sibling plane on a compatible active drawing layer. Undo removes that plane. To color the copied lines with an existing trace ink, select that trace plane and paste to the current plane.

The drawing paste commands use STAR's stored packet. Copying an image in another application does not replace that packet. While the timing sheet is open, Cut, Copy and Paste act on cells and use a separate clipboard.

## Move or transform artwork

Choose **Inside selection** or **Entire canvas**, then Move selected pixels, Scale or Rotate. While moving a layer or a selection, the preview snaps to whole canvas pixels. If every target is an 8× drawing plane, it snaps to eighths. Mixed targets use whole pixels. Release keeps the preview position. An arrow key first snaps the affected axis in the direction of travel, then moves one canvas pixel per press. Scaling and rotation use the center. The flip buttons reflect horizontally or vertically. Choose **Move selection outline** to move only the boundary.

Use **Edit > Free Transform** to adjust a preview before committing.

1. Drag inside the frame to move the content. Drag a handle to scale uniformly. Drag the cross to change the pivot.
2. Use **Handles** to move a corner for perspective or a side handle for an entire edge. Keep the frame convex. **Frame only** lets you adjust the controls without moving artwork. The blue rotation control turns the content and the orange control turns the frame.
3. Apply with Return, or cancel with Escape. A change to the drawing, selection or targets can invalidate the preview. Reopen Free Transform on the intended drawing if this happens.

STAR prepares the free-transform preview from a snapshot in a background job. It checks the drawing key, selection generation and targets before applying the result. With no panel checks, it uses the current plane and any eligible siblings marked together with it. With checks, it resolves the [checked artwork](layers.md). It can transform editable raster planes at document DPI, supported line bitmaps and DGA drawing lines. Whole-canvas transforms keep the existing selection. An area transform moves the selection with the content.

Simple operations on a selected raster without panel checks use the floating raster session below on a copy of the document. STAR swaps in that copy only after successful acceptance. Checked artwork, whole-canvas operations and vector drawings use the [artwork transform](../../src/studio/project/transform_art.cpp) directly.

## Keep an editable copy in memory

The [clipboard API](../../include/retas/clipboard.hpp) distinguishes an exported `SelectionCopyPacket` from a live [`FloatingSelection`](../../include/retas/floating.hpp). A packet owns independently cloned layers and raster tiles. It records the capture rectangle (`capture_frame`), content bounds (`tight_bounds`) and optional source identities. A live floating selection also records movement in `delta`, a local source map or an explicit target. A live image counts toward `Document::modified()` before writeback.

For an existing `retas::Document& doc` with an editable raster target, this copies the current selection into a packet and pastes it on the active plane as one settled edit.

```cpp
#include <retas/clipboard.hpp>
#include <retas/floating.hpp>

void paste_on_current_plane(retas::Document& doc) {
    const auto packet = doc.copy_selection();
    if (packet && packet->layers && !packet->layers->empty() && doc.data.active_plane()) {
        const auto layer = static_cast<std::size_t>(doc.data.current_layer);
        const auto plane = static_cast<std::size_t>(doc.data.layers.at(layer).current_plane);
        const retas::FloatingTarget target{layer, plane};
        doc.paste_settled(*packet, "Paste", &target);
    }
}
```

A null packet means Copy was unavailable. A packet without layers means the operation found no transferable content. Copy leaves source pixels in place and adds no artwork history. Copying existing floating content clones all children, preserves the original frame and omits the current displacement. Cutting a live image exports it and removes it without painting it back.

### Determine which planes contribute

For a large ordinary vector plane, the [Studio clipboard worker](../../src/studio/app/drawing_clipboard.cpp) reads a private snapshot. It uses the stroke index to collect connected lines near a selection and splits them at its boundary. When cutting, it prepares both the packet and the remaining artwork before publishing either. The editor checks the cut, drawing revision, layer, plane and selection again on the window thread. A changed target invalidates the result. A queued paste waits for the preceding clipboard operation.

For whole drawing layers, the [drawing clipboard](../../src/document/selection/clipboard_stack.cpp) keeps the native graph and the selected folder tree. A plane-only copy follows the chosen lines to their models, vertices and width records. When appending to a populated layer, STAR shifts incoming IDs and rebinds material strokes. Pasting a stack assigns fresh layer and folder IDs. Internal mask references follow the new IDs. A mask whose local source was omitted keeps its captured pixels.

For a partial selection, the default copy path counts selected layers before checking visibility and operability. With one selected layer it copies selected visible planes. With several, all visible planes of eligible layers can contribute. STAR uses `SelectionCopyOptions::explicit_planes` to limit a checked copy to marked planes. `current_plane_only` further restricts the source. Nonempty text requires a `text_fonts` backend.

Full-plane raster copy preserves physical tiles and hidden RGB. Partial copy on a 32-bit mode-5 plane turns white transparent. The 64-bit path retains the alpha words. For binary paint (`0x11000800`), nonzero `copy_paint_and_line` folds the first main line (`0x11110002`) into the copied color plane (`0x12100001`) if that line is visible and unselected. The fold runs before white removal and masking. Black at alpha 128 over white at alpha 128 gives RGBA `(85,85,85,192)`. STAR turns the fold off for checked artwork.

## Control capture and writeback in code

Use `begin_floating_selection_move` to capture a selection, `move_floating_selection(dx, dy)` to update the image and selection, and `finalize_floating_selection` to write the image back. A new capture records the old selection, source edits in layer and plane order, and the floating image if present. Undo replays them in reverse. Moving an existing floating image shares its immutable data.

Raster capture maps each edge using `trunc((edge + selectionOrigin - layerOrigin) * planeDPI / layerDPI)`. Mask transfer uses integer replication for a higher plane DPI. Below the layer DPI it can copy the rectangle without cutting through the mask. Writeback uses the layer origin and displacement. Child position adds no second offset.

Vector capture transfers geometry, references and materials. For a vector paint owner, `FloatingCapture::paint_source_history` can contain an entry even when conversion yields no floating content. Its `layer` is an index in the source snapshot. The optional `raw_damage` uses layer-local units of 1/16 pixel. An absent rectangle denotes the whole layer. A present zero rectangle grows by 16 units on every side during history binding. For line-only capture, selection bit `0x1` chooses spatial runs. Otherwise bit `0x10` selects only marked runs, and clearing it takes the full line containing a mark.

### Import a packet and select its contents

`paste_clipboard` takes an explicit same-document flag. During writeback it can resolve the original owner and plane by runtime identity, reuse a compatible destination or create new objects. `prepare_plain_paste` imports a foreign copy, resets displacement and rebases an out-of-page frame by subtracting its top-left corner. Layer DPI becomes the receiving document DPI. Plane DPI becomes `oldPlaneDPI / firstSourceLayerDPI * targetDPI`. This retags the stored pixels and geometry without resampling.

`PasteSelection::SourceFrame` selects the imported rectangle by default. `PasteSelection::Content` scans the prepared 32-bit preview inside the tight bounds, preserving the stored image and carrier size. The new mask starts at origin zero.

| `FloatingKind` | Selected preview pixels |
| --- | --- |
| `General = 1`, `TargetedPaintMono = 3` | Nonzero byte alpha in the flattened preview, including opaque white. |
| `PaintMono = 2` | Nonzero byte alpha and nonwhite RGB in either the color or line preview. |

Kind 2 requires a single binary paint source with at most two planes, no ordinary raster plane, and a binary paint layer in the destination. Targeting its color plane gives kind 3. The byte test matters for 64-bit sources. Alpha `0x00ff` becomes zero and `0x0100` becomes one. An empty content result records selection history, clears the selection and creates no new floating image. A preview validator runs only for a nonempty result. Keep validators read-only and serialize access to the document and borrowed storage.

## Run a floating raster transform

`Document::begin_floating_transform` supports local General content with distinct source bindings and editable 32- or 64-bit raster planes at document DPI, opacity 100 and mode 1. The document owns the session. Finish it before saving, replaying history or making another edit.

| Begin result | What the caller should do |
| --- | --- |
| `Started` | Preview, release operations, then accept or cancel the session. |
| `NoSelection` | Supply an active selection or relevant vector indication before starting a fresh capture. |
| `Unsupported` | Check provenance, target bindings, depth, DPI and material modes. |
| `NoUsablePayload` | Inspect the document before saving. A fresh capture can already have cut source pixels or refreshed indications when the rendered preview has no usable tile. It leaves no session and adds no undo item. |

`FloatingTransformPacket` holds the four corners, pivot, angle and scale crossing bits (`0x10` horizontal and `0x20` vertical). Preview changes geometry. Release records the scale or rotation. Position changes the displacement or pivot without appending a record. Consecutive scale records can collapse to the final bounds. Each rotation packet uses a relative angle, while its release takes accumulated degrees since the last scale or flip. Rotation samples with sine and cosine quantized to 4096 units.

`preview_raster()` returns a detached composite. `transformed_plane(layer, plane)` returns the released result before writeback, including 16-bit channel values. Normal writeback expands the sampled high bytes by 257, so the final 64-bit pixels can differ. Accept groups the source edits, selection, any layer growth and destination writes. Cancel restores the previous selection, prior floating image and bound source regions without adding history.

The [command adapter](../../src/tools/transform_command.cpp) exposes `transform-scale` (40084), `transform-rotate` (40085), `transform-reverse-horizontal` (40087) and `transform-reverse-vertical` (40082). Its query returns 1 for an active selection or vector indication with an available current plane outside mode 4, otherwise 2. A recognized command can have `handled = true` even when no session starts. A fresh flip accepts immediately. During a session, changing modes or flipping discards unreleased geometry and uses the last released bounds and pivot.

For an eligible raster CEL, the [CLI](../../src/cli/process.cpp) accepts ordered scale, rotate and flip steps. Use positive finite scale factors and signed 32-bit integer degrees. A standalone flip takes no additional steps.

```sh
paintman_process input.cel scaled.cel transform-scale --selection 1 1 2 2 --transform-scale 2 2 1 1
paintman_process input.cel flipped.cel transform-reverse-horizontal --selection-all
```

## Source and tests

- [Drawing commands](../../src/studio/app/drawing_tools.cpp), [conversion dialog](../../src/studio/app/paper_actions.cpp), [transform controls](../../src/studio/app/selection_ui.cpp), [free transform](../../src/studio/app/free_transform.cpp) and [workbench tests](../../tests/studio/workbench.cpp).
- [Copy](../../src/document/selection/selection_copy.cpp), [import](../../src/document/selection/clipboard.cpp), [content masks](../../src/canvas/preview.cpp), [clipboard tests](../../tests/selection_clipboard_workflow_contracts.cpp), [paint copy tests](../../tests/selection_copy_paint_contracts.cpp) and [paste tests](../../tests/paste_content_contracts.cpp).
- [Document commands](../../src/document/document.cpp), [paint capture tests](../../tests/floating_paint_capture_contracts.cpp), [raster transforms](../../src/tools/floating_transform.cpp), [session tests](../../tests/floating_transform_contracts.cpp) and [command tests](../../tests/transform_command_contracts.cpp).
