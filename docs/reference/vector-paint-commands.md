# Fill, recolor and clear vector artwork

[简体中文](../zh/reference/vector-paint-commands.zh.md) · [Documentation](../README.md)

In a STAR drawing saved as DGA, choose the rectangle selection tool. In the [tool properties](../../src/studio/app/inspector.cpp), set [Vector lines](../../src/studio/app/selection_ui.cpp) to **Only parts inside**, select the middle of a stroke and choose **Edit > Clear selected area**. Both ends remain. See [selection options](selections.md) to target whole strokes.

[STAR's Clear command](../../src/studio/app/drawing_tools.cpp) uses the current drawing and checked targets. On a single DGA drawing plane a partial cut can run through the [indexed stroke queue](../../src/studio/project/gesture.cpp). Whole-line selection prepares marked strokes on a private copy. The [gesture test](../../tests/studio/gesture.cpp) checks that cutting one stroke preserves the order of unaffected lines and Undo restores the original order.

STAR's [Fill Region and Gradient tools](../../src/tools/process_area.cpp) write to an editable raster. Use the following core commands for [CEL Face materials and Line records](vector-paint.md). For a brush-sized patch or a whole object intersecting an owner-local rectangle, use [`line-color`](vector-color.md).

## Try the commands on a CEL

Run these commands from the repository root with the core build configured in `build/core`. Use a Paint layer with a visible `0x22100001` plane. The first example needs marked Faces and a plane scope mark. The last example assumes layer 0 and plane 0 identify the Paint target. Each command reads the same input and writes a separate result.

```sh
cmake --build build/core --target paintman_process
build/core/paintman_process paint.cel filled.cel vector-fill --color64 4567abcd23451234 --vector-app-flags 0
build/core/paintman_process paint.cel recolored.cel vector-change-gray --color64 4567abcd23451234
build/core/paintman_process paint.cel cleared.cel vector-clear --vector-app-flags 513 --selection-all --layer 0 --plane 0
```

With the [four-rectangle sample](../../tests/vector_paint_menu_cli_fixture.hpp), Fill writes `4567ABCD23451234` to all four Faces. ChangeGray leaves the solid Face at `1234ABCD23451234` and converts the three other Faces to `FFFFABCD23451234`. Both remove the unused gradient and texture. Clear reports `erased_faces=4` and `erased_lines=0`.

| [CLI option](../../src/cli/process.cpp) | Meaning |
|---|---|
| `--color64` | Required hexadecimal `AAAABBBBGGGGRRRR` for Fill and ChangeGray |
| `--layer`, `--plane` | Zero-based indices, defaulting to the current target. Explicit indices also set the corresponding `common.flags[2]` without clearing other selections or setting `flags[3]`. |
| `--selection x y width height`, `--selection-all` | Choose one rectangle in document pixels or the entire page. Omitting both starts with a cleared selection. |
| `--vector-app-flags` | Decimal unsigned 32-bit value. Fill and ChangeGray default to 1. Clear defaults to 512. |
| `--vector-target-enabled` | 1 enables the runtime target by default. 0 rejects the request. |

The CLI saves an accepted result atomically, even when the operation leaves the bytes unchanged. A parse, target or output validation failure leaves an existing destination intact. The separate `clear` command uses the [document dispatcher](../../include/retas/clear_menu.hpp) for raster and vector targets. `vector-clear` addresses the current vector owner directly.

## Choose a command and scope

| Command | Active plane and owner | Effect |
|---|---|---|
| `EDIT_FILL` / `vector-fill` | Paint `0x22100001` on Paint or Select | Fill marked Faces or transfer new Faces from the selection |
| `EDIT_CHANGEGRAY` / `vector-change-gray` | Both Paint aliases and all four Line aliases on Paint or Select. Vert-Line on Line `0x22100000`, Vert-Line `0x24400000` or Temp `0x20000200`. | Recolor existing Faces, whole strokes or selected stroke runs |
| `EDIT_CLEAR` / `vector-clear` | Paint routes by category. Select, Line, Vert-Line and Temp use their eligible Line children. | Delete Faces, detach runs or reset Line planes |

The core requires decoded vectors on a 32- or 64-bit layer with positive dimensions. For these CEL edits, children use zero dimensions and depth with resolution `ownerDPI * 16`. Face transfers use a Border on the same grid. Hidden siblings participate in validation. The [output check](../../src/vector/vector_tool_output_admission.cpp) also validates the edited owner's geometry and remaining materials. A successful target query alone cannot guarantee that the result will render.

| Selection state | Face geometry for spatial operations | Actual Line scope |
|---|---|---|
| 0 Cleared | Marked Fill only. ChangeGray with bit 0 set processes all. Clear with bit 0 set rejects. | No active scope |
| 1 FullPlane | Fill and ChangeGray take the full carrier. Clear runs its reset or marking pass first. | ChangeGray uses the stored rectangle. Clear gives FullPlane priority. |
| 2 Rectangle | Construct a rectangular selection graph | Stored rectangle |
| 3 Mask | Trace the actual bitmap into a temporary selection graph | Actual bitmap |
| 4 VectorIndicated | Supply the real cached Select graph in a [`FrozenVectorToolSelection`](../../include/retas/vector_tool_selection.hpp) | Actual bitmap, even with a cache |

Spatial commands compare the selection bounds to the layer footprint with four strict inequalities. Edge contact misses. A zero-width box strictly inside can pass. With equal DPI, convert a rectangle edge to raw coordinates as `16 * (edge + selectionOrigin - ownerOrigin)`. For a [Line mask](../../src/vector/vector_native_mask_scope.hpp), use `16 * documentDPI / carrierDPI`. Only a positive intersection with the stored bounds narrows the active bitmap extent. Disjoint, touching or degenerate bounds leave that extent in effect.

## Fill and ChangeGray

[`VectorFillMenuRequest`](../../include/retas/vector_fill_menu.hpp) carries the operation, Color64, `app_flags` and `owner_enabled`. Both commands require the current layer and plane to be visible. Busy flags do not decide eligibility. With bit 0 clear, Fill requires `plane.common.flags[3]` and processes Faces marked `0x10000`. ChangeGray uses marks when that plane summary is set and processes the whole plane when it is clear. With bit 0 set and an active selection, both use spatial coverage.

[Fill](../../src/vector/edit/vector_fill_menu.cpp) accepts owner and target modes 1 or 4 at opacity 100. It writes all four incoming channels. Only target plane mode 4 projects the input to opaque gray, leaving all other saved colors unchanged. The code uses `(4897ull * r + 9611ull * g + 1876ull * b) >> 14` on 16-bit channels. For `4567ABCD23451234`, the result is `FFFF2DCD2DCD2DCD`.

ChangeGray accepts normal mode and keeps the supplied RGB. It forces alpha to `FFFF` for Lines and for Faces converted from gradients or textures. An existing solid Face keeps its alpha, including zero. Both operations set the material tag to 1, preserve upper flag bits and detach the old material by its first matching backlink. The last consumer releases the material and any exclusive stops.

- **Spatial Faces.** Fill colors a private copy of selection plane 0 and [maps it to the target](../../src/vector/edit/vector_fill_menu_transfer.cpp). ChangeGray transfers boundaries with an empty plane map and colors the first target-plane Face of each selected Region. A blank Region stays blank. Both reconcile the resulting Regions once. An empty selection Face list skips the transfer.
- **Marked Lines.** One marked Model admits a Line. [Direct ChangeGray](../../src/vector/edit/vector_gray_line_direct.cpp) splits it into consecutive runs of equal mark state unless `0x20` is set. Marks `0,1,1,0` yield `[0]`, `[1,2]`, `[3]`. Only the middle run changes color. With `0x20`, all four Models stay on the recolored Line. A split preserves width and member direction, rebuilds the junctions and retires the source Line.
- **Spatial Lines.** [The cutter](../../src/vector/edit/vector_gray_line_spatial.cpp) walks each original Line once, splits at crossings and recolors the selected runs. It updates shared side references while retaining Face materials. Pure-Line cutting needs the Paint or Select Border. Every child of an ordinary Line or Vert-Line owner must be Vert-Line. Temp permits Pure siblings when the active child is Vert-Line.

## Clear Faces and strokes

[`VectorClearMenuOptions`](../../include/retas/vector_clear_menu.hpp) supplies `runtime_enabled` and `application_flags`. The layer must be enabled, visible and selected. The active child chooses which operations are possible. The [collector](../../src/vector/edit/vector_clear_menu.cpp) can edit several eligible siblings in file order. Clear rejects an active plane in mode 4.

On Paint, each target child must be visible, selected and have `flags[0] != 1`. Busy value 2 still qualifies. With bit 0 clear, the layer needs `flags[3]`. Setting bit 0 requires an active selection. Face-only Clear requires a Paint plane. Pure-Line or combined Clear can start on a Paint or Pure-Line plane. The table gives decimal CLI values for a Paint owner.

| `--vector-app-flags` | With a rectangle or mask | With `--selection-all` |
|---|---|---|
| 512 / 513 | 512 selects Regions by Face marks. 513 converts the selection to Regions. | Mark all eligible Faces, then delete by Region. |
| 256 / 260 | Remove a whole Line if any MC is marked. | Mark MCs and detach nonempty Lines. |
| 272 / 276 | Trim marked MCs and keep each unmarked run as a new Line. | Same Pure-Line reset. |
| 257 / 273 | Cut selected spans when any part hits. | Same Pure-Line reset. |
| 261 / 277 | Require full containment before cutting spans. | Same Pure-Line reset. |
| 768 / 769 | 768 deletes marked Regions' Faces then trims marked MCs. 769 uses the same converted Regions for both phases. | Mark both categories, delete Faces, then detach Lines. |

**Face grouping.** Any marked Face in a Region selects that Region, even on a hidden plane. [Grouped deletion](../../src/vector/edit/vector_grouped_face_delete.cpp) then removes all its Faces on the eligible planes without rechecking individual marks. Selecting all Paint children, counting hidden children too, permits removing every Face in the Region. Spatial Clear copies only geometry. A missing selection graph skips conversion. A real but empty state-4 graph still participates in exterior merging.

**Pure-Line cuts.** FullPlane leaves empty LCs in place and includes Regions with marked Faces in the final repair. [Marked Trim](../../src/vector/edit/vector_pure_marked_trim_clear.cpp) appends an unmarked prefix at the end of the list and inserts later surviving runs before the original. It rebuilds incoming endpoints at transitions. [Point cuts](../../src/vector/edit/vector_pure_line_clear.cpp) carry the inside state from the first logical endpoint across consecutive Models, reversing traversal for selector zero. A mask hole can leave residual spans even after a full-containment hit. [Combined Clear](../../src/vector/edit/vector_combined_clear.cpp) shares one Border and runs one final Region repair after both phases. Bits `0x4` and `0x10` do not change its joint operation.

### Other layer families

For these owners, high bits `0x100` and `0x200` do not choose a category. Eligible children are visible and selected. They also need their own `flags[3]` when bit 0 is clear. Busy flags have no effect. FullPlane takes priority, followed by spatial Point (bit 0), marked Trim (`0x10`) and marked Whole. Only Point uses `0x4` to require containment.

| Layer | Behavior and history |
|---|---|
| Select | A current Paint or Pure-Line plane allows editing Pure siblings only. A Paint-only layer has no applicable Lines. FullPlane releases even empty LCs and clears `MC.line`. Partial operations keep shared geometry, materials and marks. There is no Region repair or Pure-Line history item. |
| Line and Vert-Line | [FullPlane](../../src/vector/edit/vector_line_fullplane_reset.cpp) releases owned Models, remaining vertices and Lines. [Point](../../src/vector/edit/vector_ordinary_vert_clear.cpp) copies outside runs with selector 1, then releases the original. Whole releases each marked Line. Paired Trim extends cuts to crossings with visible peer Lines, including unmarked peers. Exact shared endpoints suppress a crossing. |
| Temp | FullPlane can reset both kinds of child. Pure-Line releases only LCs and membership. Vert-Line performs the full reset. Undo restores only the collected Vert-Line content. Outside FullPlane an eligible nonempty Pure list rejects the operation because Temp lacks a Border. |

## Interpret damage and history

`performed` reports a write, deletion, accepted stroke or reset. `storage_changed` tracks actual changes, including topology and allocator state. `erased_lines` counts original LC identities retired. A partial Pure cut can report zero, while the same cut on a Vert-Line child retires the source. `history_required` is Clear's decision and `history_recorded` reports publication.

| Operation | History condition | Damage in pixels |
|---|---|---|
| Fill or ChangeGray | Positive raw `context_dirty`, including equal-color writes or a cut that only changes topology | For a performed write, truncate `changed_bounds` edges divided by 16 toward zero, pad by two pixels and add the layer origin. |
| Paint Clear | Every accepted run past the footprint test, including no eligible plane or no removed Face | Union `immediate_dirty` and `context_dirty`, floor each edge divided by 16 and add one to right and bottom before translation. |
| Vert-Line Clear | At least one eligible Vert child and either FullPlane or positive actual scope. The undo window includes old and new stroke bounds. | Same union and floor rule as Paint. |
| Select Pure-Line or Temp Pure-only reset | Storage changes keep both history directions without adding a Clear item. | Use immediate bounds. Truncate each edge divided by 16 toward zero and add one only to the right edge, then translate. |

The [Vert-Line history collector](../../src/document/vector_draw_history.cpp) follows LC dependencies. Isolated geometry removed by FullPlane stays absent after Undo. Restored strokes use the receiving plane's current color. Paint Clear can expand an empty history window from the old and new graph when Region repair changes storage. See [typed Paint replay](vector-paint.md).

The `apply_vector_fill_menu` and `apply_vector_clear_menu` functions edit `DocumentData` without history. The corresponding `execute_vector_fill_menu` and `execute_vector_clear_menu` functions open a single-use session on a settled `Document`. Finish floating, transform, frame and vanishing-point edits first. Keep the document and borrowed inputs stable. Sessions freeze the source and mask, check them again before publication and discard stale or cancelled results. Both `finish` and `cancel` end the session.

[Document Clear](../../src/document/document.cpp) also refreshes indications with current preferences, even on a footprint miss. That miss advances the runtime generation and keeps the selection and both history directions. The direct worker omits this refresh. Compare the [Fill](../../tests/vector_fill_menu_contracts.cpp), [combined Clear](../../tests/vector_menu_combined_clear_contracts.cpp), [Select](../../tests/vector_select_active_paint_clear_contracts.cpp), [Vert-Line](../../tests/vector_menu_vert_clear_contracts.cpp) and [CLI](../../tests/process_cli_contracts.cpp) cases.
