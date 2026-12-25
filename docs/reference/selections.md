# Select and edit part of a drawing

[简体中文](../zh/reference/selections.zh.md) · [Documentation](../README.md)

Choose **Selection area** and a sub tool on the drawing canvas. Set **Selection mode** to New, Add, Subtract or Intersect. The selection defines the area of the edit. The current plane and the checks in [Layers](layers.md) determine which artwork the edit reaches.

## Make and adjust a selection

| Task | Tool or command |
| --- | --- |
| Outline an area | Drag a rectangle or ellipse, draw a lasso, follow edges with Magnetic lasso or place points with Polyline selection. |
| Refine an edge | Paint with Selection pen or Erase selection. |
| Select connected pixels | Click with Select editing layer or Refer all layers. In the reference options you can limit the source to checked layers, reference layers or a group. |
| Find enclosed areas or specks | Draw a lasso with Shrink selection or Select specks. These tools inspect the artwork inside the lasso. |
| Move the image and selection together | Enable **Interlock selection and image** on a non-brush Selection area tool. In New selection mode, start the drag inside the existing selection. |
| Move only the boundary | Choose **Move selection outline** in the transform tool. The image stays in place. |

**Edit > Select all** covers the page. **Deselect** removes the constraint. **Clear selected area** erases artwork and keeps the area selected. **Invert selection** (`EDIT_SELECTINVERT`) reverses the current coverage. For copying and pasting, see [Clipboard and floating selections](floating-selection.md).

Command-click a layer thumbnail on Mac or Ctrl-click on other desktops to select the layer's raw alpha. Click the mask thumbnail with the same modifier to read its grayscale coverage. The selection bar follows the transformed area. Its bucket calls [Fill with current color](fill-and-gradients.md#fill-the-selection-without-a-seed). The bar's settings are independent of the main command bar.

In Settings, **Without a selection** defaults to **Leave unselected**. Choose **Entire canvas** to let Copy, Cut, Clear and artwork transforms use the page when no area is active. A real selection takes precedence over this fallback. The setting is stored as `useCanvasWithoutSelection`. STAR applies the fallback privately so there is no extra Select all step to undo.

### Decide how much of a vector line to edit

For a DGA drawing, use **Vector lines** to choose what happens to a stroke crossing the boundary. The highlight previews the affected portions. Changing this preference keeps the existing mask and artwork.

| Choice | `lineSelection` | A line crossing the boundary |
| --- | --- | --- |
| Only parts inside | `0x321` (default) | Edit the spans inside the area. |
| Whole lines that touch | `0x322` | Edit the entire line. |
| Fully enclosed lines | `0x324` | Leave the crossing line alone. |

Copy, Cut, Clear and transforms use this choice on drawing lines. STAR can queue a partial line deletion against the drawing's spatial index. For whole lines it prepares the marks on a private copy before copying or deleting them.

## Read the selection in code

`retas::RegionSelection` belongs to the live `Document`. Its **carrier** is the physical surface that holds the selection bitmap. In [selection.hpp](../../include/retas/selection.hpp), `bounds` and `mask` use carrier coordinates. Add `origin` to obtain document coordinates, or use `document_bounds()` and `contains_document(x, y)`. A moved carrier may extend beyond the page.

| `SelectionLayerState` | Coverage |
| --- | --- |
| `Cleared = 0` | No active selection. |
| `FullPlane = 1` | Entire plane for operations such as Clear. The stored bounds still matter for history. |
| `Rectangle = 2` | Rectangular bounds. A bitmap may already exist. |
| `Mask = 3` | Immutable mask with a bit for nonzero coverage and optional 8-bit values. Its bounds may include unselected pixels. |
| `VectorIndicated = 4` | Bitmap plus a separate vector cache and `vector_cache_origin`. Raster operations read the bitmap. |

`carrier_size` stores the physical width and height. The size resolver uses the page for `{0,0}` and requires any supplied mask to match. When the incoming selection omits both dimensions and mask, `select_region` first inherits the live dimensions. A zero `carrier_dpi` resolves from the document. An explicit DPI must be finite and positive. `project_selection` translates onto a target with the same pixel grid. Check the DPI before using it.

`set_region_selection` assigns runtime state. Use `select_region` to record an edit and settle pending floating content in the same undo step. Selection-only history leaves the ordinary artwork dirty flag alone, although refreshing vector indications can update marks. On replay, state 4 becomes Mask and drops the vector cache. The document uses the current vector settings. It keeps the live DPI for a same-size bitmap and restores the saved DPI when rebuilding a differently sized one. Replaying Cleared retains the live size and DPI. Paired artwork edits through `commit_raster_selection` retain the exact selection, cache and DPI.

## Change coverage through the document API

Read `coverage_document(x, y)` for a value from 0 to 255 in document coordinates. `contains_document` answers the geometric membership question. Add takes the larger coverage, Intersect the smaller, Subtract clamps the difference at zero and Invert uses `255 - coverage`. Raster painting and erasing scale their effect by coverage. Deleting an entire vector stroke or cutting it at intersections uses the geometric rule.

These [document operations](../../include/retas/document.hpp) are useful to callers that already have a selection. The radius-based operation, color commands and selection-layer conversions below are library entry points. The lasso tools above have their own input and reference settings.

- `combine_selection_mask` takes a carrier-sized incoming mask and a local request. Replace and Add can retain request or union bounds even with zero set bits. Subtract and Intersect normally tighten to the selected pixels and clear an empty result. For an in-page request on a cleared or full-plane selection, Intersect uses Replace. In that case the request bounds can survive even when all bits are zero.
- `invert_region_selection` turns FullPlane into Cleared. Otherwise it inverts the page inside the carrier, then clears any strips of the old bounds outside the page. If all four old edges were strictly inside the page, the result uses page bounds. Otherwise the worker measures the remaining set bits across the carrier.
- `morph_region_selection` accepts Rectangle, Mask and VectorIndicated with a nonnegative integer radius. Expand uses a square OR window and Shrink uses AND. Both scan vertically and then horizontally. Expand pads the work bounds by the radius, Shrink by one pixel. They intersect the work area with the translated page when the two overlap. The work area must fit the carrier. Samples outside it are ignored, so a solid page-sized Rectangle can survive a large shrink.

With an open `retas::Document& doc` and an eligible selection, convert millimeters using the carrier DPI. At 72 DPI, 0.1 mm resolves to zero pixels. Even zero radius records an admitted edit.

```cpp
#include <retas/document.hpp>
#include <retas/selection.hpp>

bool expand_selection(retas::Document& doc) {
    const auto dpi = retas::selection_carrier_dpi(doc.region_selection, doc.data.base.dpi);
    const int radius = retas::selection_morphology_radius(0.1, dpi);
    return doc.morph_region_selection(
        retas::SelectionMorphology::Expand, radius, "Expand");
}
```

### Match a color

`Document::select_color` requires a visible current layer and plane and excludes layer types with bit `0x40000000`. It settles floating content before resolving the plane to scan. `Color` and `NotColor` replace the selection, `ColorAdd` adds matches, and `ColorSpace` accepts an explicit additive flag. A true return means the command was recorded, even if it found nothing. Empty raster replacement clears the selection and empty addition preserves it.

The [raster scan](../../src/document/selection/selection_color.cpp) covers the page intersected with the source bitmap. It translates by layer origin minus carrier origin without DPI resampling or a connectivity test. For a stored pixel the comparison depends on its depth.

| Depth | Equality with the reference `Pixel` |
| --- | --- |
| 1 | Bit equals whether reference alpha is nonzero. |
| 8 | Byte equals `255 - (reference.r >> 8)`. |
| 2, 16, 24 | No stored pixel matches. |
| 32 / 64 | Exact RGBA, including RGB under transparent pixels. Use the high bytes for 32 and full words for 64. |
| 32 / 64 in mode 4 | Alpha equals `(4897*R + 9611*G + 1876*B) >> 14` at that precision. |

A missing block matches a transparent reference. At depth 32 in mode 5, a white reference also matches a missing block, and a transparent or white reference matches stored white RGB. `NotColor` complements that result.

The `ColorSpace` command is unavailable when the current plane uses mode 4. If settling a floating selection switches to a mode 4 plane after this check, the accepted command runs on it. The next query sees the new mode. Below 32 bits it records history without changing the raster selection. At 32 or 64 bits it tests nonzero-alpha pixels in [YIQ space](../../src/document/selection/selection_color_math.hpp). With `C = sqrt(I*I + Q*Q)`, it selects pixels where `Y + C > 1.05` or `Y - C < -0.2`. For vector data, bit 0 of the application selection flags chooses bitmap rendering when set and direct primitive marks when clear. Selection replay recomputes indications from the restored bitmap and current preferences.

## Save a selection as a layer

CEL and DGA store artwork layers. To persist the runtime mask, call `doc.selection_to_layer("Save selection")`. The command appends a selection layer (`0x10008000`, opacity 50) with one 1-bit plane (`0x10000001`, fixed color `0xffff00007fff0000`). It preserves the live selection and floating image. Undo removes the layer and keeps subsequent selection changes. A cleared selection returns false.

The export copies the complete carrier size, DPI and origin. A materialized bitmap supplies every stored bit, even outside the bounds. Each 256 × 256 tile owns 8192 bytes, most significant bit first. For example, pixels at `(255,255)` and `(256,255)` use the low bit of byte 8191 in tile `(0,0)` and the high bit of byte 8160 in tile `(1,0)`. Export preserves allocated empty tiles. Canonical CEL encoding can discard them.

- `layer_to_selection` binds the current selection layer before settling floating content. It reads its single plane at the original pixel coordinates, retains live DPI and grows the carrier as required. Left and top padding round up to multiples of 256. For an 8 × 8 page and carrier, layer origin `(4,-2)` yields a 264 × 11 carrier at `(-252,-2)`. Source bit `(2,1)` maps to document point `(-250,-1)`. An empty source clears the selection and still records history.
- `combine_selection_layer(false, label)` adds coverage. Pass `true` to subtract it. Transfer replicates pixels by the truncated ratio of carrier DPI to source bitmap DPI. Ratios below one transfer no pixels. The layer must have consistent 1-bit metadata and zero padding outside its logical edges.

## Clear artwork through the core or CLI

`execute_clear_menu` requires settled artwork. It processes visible, selected, operable layers and their eligible children. For raster planes, FullPlane releases all tiles. Rectangle releases only completely covered 256 × 256 tiles. Mask and VectorIndicated use actual bitmap DPI, skip transfer below a destination-to-source ratio of one and optimize the affected blocks. An active plane in mode 4 restricts the entire operation to that plane. For each set bit, [alpha copy](../../src/document/raster_clear_menu.cpp) writes 1, 3, 255, 255 or black at depths 1, 2, 8, 16 or 24 respectively. On 32- and 64-bit images it clears alpha while keeping RGB.

Raster history clips the transformed selection bounds to each plane. For each edge, compute `trunc((edge + selectionOrigin - layerOrigin) * planeDPI / layerDPI)`. Even full-plane deletion binds this stored rectangle, so callers should supply the full bounds. Check `performed`, `storage_changed` and `history_recorded` separately. An empty region can have a history item without a pixel change.

The [command-line processor](../../src/cli/process.cpp) takes an explicit document-space rectangle in pixels or `--selection-all`. The first example saves a mask. The second clears selected artwork on a separate output.

```sh
paintman_process input.cel mask.cel selection-to-layer --selection 255 255 2 1
paintman_process input.cel cleared.cel clear --selection 10 20 30 40
```

## Source and tests

- [Tool presets](../../src/tools/process.cpp), [selection controls](../../src/studio/app/process_options.cpp), [drawing commands](../../src/studio/app/drawing_tools.cpp) and [STAR interaction tests](../../tests/studio/workbench.cpp).
- [History](../../src/document/document.cpp), [carrier tests](../../tests/selection_carrier_contracts.cpp), [inversion](../../tests/selection_invert_contracts.cpp), [morphology](../../tests/selection_morphology_contracts.cpp) and [color tests](../../tests/selection_color_command_contracts.cpp).
- [Selection layer conversion](../../src/document/selection/selection_layer_bridge.cpp), [export tests](../../tests/selection_layer_bridge_contracts.cpp), [import tests](../../tests/layer_selection_bridge_contracts.cpp), [Clear](../../src/document/clear_menu.cpp) and [Clear tests](../../tests/clear_menu_contracts.cpp).
