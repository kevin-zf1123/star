# Move CEL frames, fit paper and edit vanishing points

[简体中文](../zh/reference/frames-and-guides.zh.md) · [Documentation](../README.md)

For a camera that moves during playback, use [timeline cameras](../studio.md#group-tracks-and-animate-a-camera). The operations here edit the guides stored on a CEL or DGA page. Moving a guide changes its parameters. Fitting the page can also crop artwork.

## Move a frame

Look for a Frame layer (`0x40001000`). Select its Origin or Camera plane with a zero-based [`FrameTarget`](../../include/retas/frame_move.hpp). A layer may contain both.

| Plane | Authoritative position | Available motion |
| --- | --- | --- |
| Origin `0x40001008` | Page lengths 2 and 3 at document DPI. The point in the plane is a local cache. | Translate. The numeric controls present scale 100 and angle 0. |
| Camera `0x40002008` | Local point in the plane plus the layer offset | Translate, uniformly scale from 10% to 1000%, rotate from −180° to 180° |

The plane payload starts with two big-endian signed 32-bit coordinates and two binary64 values for scale and angle. The codec preserves trailing bytes. `frame_parameters` returns world coordinates by default. Use `frame_geometry` for the four corners and `frame_print_geometry` for the outline, safe area and registration marks in [print output](printing.md).

This C++ example moves a frame 24 pixels right and 8 pixels up. Call it with a settled document and an existing frame target. The example uses an unscaled view.

```cpp
#include <retas/document.hpp>

void offset_frame(retas::Document& doc, retas::FrameTarget target) {
    using namespace retas;
    const FramePoint from{40, 50}, to{64, 42};
    doc.begin_frame_move(target);
    try {
        doc.begin_frame_drag({FrameDragOperation::Translate, from, from, {}});
        doc.update_frame_drag(to, to);
        doc.release_frame_drag();
        doc.accept_frame_move();
    } catch (...) {
        if (doc.has_frame_move())
            doc.cancel_frame_move();
        throw;
    }
}
```

[The drag handler](../../src/tools/frame_move.cpp) measures translation from the starting world point. Each update uses the total displacement. A zero displacement skips the setter, so use Cancel to restore a prior edit. For a transformed view, supply the real view and world points separately.

The Camera's 8 × 8 corner handles scale around the pivot. Its interior translates and its exterior rotates. Scaling uses the ratio of the current and initial view distances to the pivot. The starting distance must be positive. Shift truncates the change in heading to a multiple of 45°. Presets 0 through 4 align the scaled, unrotated rectangle to top left, bottom left, center, top right or bottom right.

Release ends one drag. Accept closes the session and adds one undo item even if the value stayed the same. Cancel restores the dialog values and closes without adding an item. The target remains marked for saving. Undo of an Origin reuses the layer offset at replay time.

## Fit the sheet or change paper settings

`fit_camera_frame_target` reads the first Frame layer in storage order. It combines nonempty bounds of the transformed Origin and Camera planes, including hidden guides. It then adds the layer position and extends the four sides using `BaseInfo::lengths[6..9]`. If the first layer has no usable corners, the target is just the margins around its position. An equal width and height leave the page unchanged, even if the origin differs.

[`change_paper_setting`](../../include/retas/paper_setting.hpp) processes three steps in sequence.

1. Multiply each current frame dimension by its requested ratio (1–10), round it, and add the two margins. Place the result using [anchors 1–9](canvas-geometry.md#anchor-and-trim-coordinates).
2. Apply the requested percentage (10–100). Dimensions scale by `oldPercent / newPercent`. DPI is calculated as `(oldDpi / newPercent) × oldPercent`. For example, changing 100 to 50 doubles the dimensions and DPI, keeping physical size constant.
3. Align the frame to the inner paper. Positions 1 through 5 mean top left, top right, bottom right, bottom left and center. Frame mode 0 always centers. Other modes use the first Frame's Origin. With no such plane, check `frame_position_applied` separately from `accepted`.

The [worker](../../src/document/document_geometry.cpp) prepares the whole change privately. Fit moves layers before cropping in layer-local coordinates. An accepted paper change clears the selection and both undo directions, including placement-only changes. The [backup writer](../../src/document/paper_setting.cpp) runs when requested and a geometry change needs it. It encodes the live pre-resize drawing, including unsaved work. For an existing regular file, it checks the containing folder and its two parents for a project marker. It writes under `Backup` at the first match, or under `Backup` beside the file if it finds none. Supply `PaperSettingBackup::unnamed_destination` when the drawing has no path or the source file is missing. A published backup survives a later failure. Read its location from `backup_path` on success.

## Place vanishing points

[Vanishing points](../../include/retas/vanishing_point_move.hpp) belong to layer `0x40020000` and plane `0x40000080`. Each point stores an X length, a Y length and a selection flag. The header records count, angle step, color and optional opacity. The [reader](../../src/tools/vanishing_point_move.cpp) checks the count against the available 44-byte point records. When editing begins, a 12-byte header defaults to 50% opacity. Unsupported angle steps become 5°. The codec retains the header, point-list and outer suffixes.

- A press tests the projected centers in list order, using an 8 × 8 rectangle centered on each point. The first hit wins. Alt-click removes it.
- Pressing empty space adds a point while the list has fewer than ten. Existing points beyond ten remain editable. The first drag update selects the point being moved.
- For a zoomed view, pass projected centers in point order to `begin_vanishing_point_drag_projected`. Release before applying numeric settings. Accept records all point parameters as one history item. Cancel restores the effective parameters from the start of the session.

## Command line

These examples expect an input that contains the indicated layer and plane. Replace the indices with those from your document. Use a different output path to keep the original.

```sh
p=build/core/paintman_process
"$p" frame.cel moved.cel frame-move --layer 1 --plane 0 --frame-drag translate 40 50 64 42
"$p" frame.cel fitted.cel fit-camera-frame
"$p" frame.cel paper.cel paper-setting --paper-ratio 2 2 --paper-anchor 9 --paper-scale 100 --paper-frame-position 5
"$p" guides.cel points.cel vanishing-point-move --layer 1 --plane 0 --vp-click 120 80 0
```

The [frame command cases](../../tests/frame_move_process_cli_contracts.cpp) and [vanishing-point command cases](../../tests/vanishing_point_move_process_cli_contracts.cpp) construct standalone inputs. [Fit](../../tests/fit_camera_frame_contracts.cpp) and [paper settings](../../tests/paper_setting_contracts.cpp) have separate geometry and publication checks.
