# Trace a STAR control from input to drawing

[简体中文](../zh/reference/workbench.zh.md) · [Documentation](../README.md)

Start with the action you can reproduce. For a command that works in a panel but fails from a shortcut, inspect the binding and focus first. For a command that reaches the wrong drawing, check the view and project before tracing the tool. [Workspace design](../workspace-design.md) explains which state belongs to each.

## Follow one command

[Find and replace colors](color.md) has several entrances and one dialog. Use its command ID `STUDIO_REPLACE` to follow the route.

| Entry | Where to look |
| --- | --- |
| Menu | [`App::update_menus`](../../src/studio/app/menu.cpp) gives the item its label and enabled state. `menu_action` checks for active gestures, input capture, dialogs and pending opens before dispatch. |
| Keyboard | [`App::keyboard` and `dispatch_shortcut`](../../src/studio/app/shortcuts.cpp) resolve the binding in context. On macOS, `claims_shortcut` also tells the system which keys belong to the editor. A focused text field keeps typing in the field. |
| Panel | The [color chart button](../../src/studio/app/color_chart.cpp) invokes `open_replace` directly. It can reach the same handler without looking up a key. |
| Result | [`open_replace`](../../src/studio/app/replace.cpp) initializes the rules. `replace_preview` captures the selected drawings. `publish_replacement` commits the results and invalidates the affected previews. |

[`App::run`](../../src/studio/app/main.cpp) supplies window callbacks to spiderUI. Key and menu events received during stroke release can be deferred. Follow [`App::idle`](../../src/studio/app/app.cpp) when a command appears one frame late. Check [touch routing](../../src/studio/app/touch.cpp) for multi-finger actions and [canvas input](../../src/studio/app/canvas.cpp) for a pen drag.

## Keep panel copies independent

[`StudioLayout`](../../src/studio/app/workspace.hpp) gives each panel instance a view ID. Two sub views can show the same kind of panel while retaining different scroll positions and images. View zero is the permanent central drawing tab. Use the view ID when looking up its state.

[`App::layout`](../../src/studio/app/layout.cpp) saves scroll positions, clears the scene and rebuilds the controls. `App::put` maps each panel's local control IDs to scene IDs, remaps parents and translates coordinates for detached windows. A scene ID can be reused on the next layout. To update a shared value across copies, `sync_value` and `sync_text` resolve the current controls for a local ID. For a purely visual change, `redraw` invalidates those controls.

- [Docking](../../src/studio/app/docking.cpp) places tabs, grips and panel content. The compact layout in [`liquid.cpp`](../../src/studio/app/liquid.cpp) also uses `panel_contents` for ordinary panel bodies. Test both containers when changing a shared control.
- [Document focus](../../src/studio/app/documents.cpp) distinguishes the active drawing from the view followed by panels. With independent drawing enabled, a pen mark can go to the floating view while timeline actions still belong to the main view.
- [`position_paper`](../../src/studio/app/canvas.cpp) provides the mapping for the displayed drawing, live ink and pointer coordinates. When flipping a transformed light-table sheet, check the same reference point on screen and in the stored stroke.

## Check an edge panel

Dock an open orb at a window edge. Its panel remains open while the orb is visible. Retract it, then bring the pointer back and move it from the orb into the panel. Drag a slider outside the panel and release. The slider should retain capture during the drag.

`DropPose::advance` tracks how much of the orb has retracted. The panel hides when both the target and the actual fraction reach 98%. It returns at 10% or less, or when the orb leaves the edge. The gap between thresholds prevents flicker on reversal. `edge_fold` gives the pointer 260 ms to cross the gap and keeps the panel open while a child control holds capture. An attached flipper uses its owner's state. A hidden panel contributes neither a hit target nor a collision rectangle.

## Run the focused checks

Use a [Studio build](../../README.md#build-and-run-studio) with tests enabled. Each invocation writes its captures to the directory you supply.

```sh
D=build/studio
cmake --build "$D" --target retas_studio_workbench
out=$(mktemp -d)
for case_name in controls orbs paths files stage-ui desk
do
    mkdir "$out/$case_name"
    "$D/retas_studio_workbench" "$D/retas_render_worker" "--$case_name" "$out/$case_name" || exit 1
done
```

Choose a [workbench case](../../tests/studio/workbench.cpp) for the interaction under test.

| Case | Coverage |
| --- | --- |
| `--controls` | Size locks, input focus, flippers, drawing through references and timeline panning |
| `--orbs` | Compact shortcuts, swipes, edge positioning and continuous picker magnification |
| `--detail` | Copy checked folders and vector planes, undo and reopen, discard a stale line highlight |
| `--paths` | Plane and layer menus, brush paths and reference alignment |
| `--files` | Root images, file operations, CLIP and archive editing |
| `--stage-ui` | Camera and track projection, pen coordinates, workspace order and flipper focus |
| `--desk` | Docked panels, light-table placement, repeated film drops, gallery navigation and compact completion |

See [Verification](../verification.md) for device and rendering checks.
