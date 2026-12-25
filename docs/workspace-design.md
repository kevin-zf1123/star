# STAR workspace design and decisions

[中文](zh/workspace-design.zh.md) · [Architecture](architecture.md) · [Studio guide](studio.md) · [Spider and effects](spider-effects.md) · [Output](exports.md)

## The working model

A drawing can appear in several windows and many exposures. STAR identifies the drawing once, gives each view its own transform and keeps personal comparisons separate from the published timing. A refactor must preserve which object a command edits, which pixels a view shows and what a recipient gets.

```text
window / surface / pointer
        │
        ├── focused drawing view ───── gesture → drawing transaction
        │                                        │
        ├── panel follow target ────── stage ─────┼── preview snapshots
        │                           /      \     │         │
        │                     workspace   authored         ├─ light table
        │                          │       │     │         ├─ motion check
        │                          └─apply─┘     │         └─ drawing record
        │                                  │     │
        └── files / gallery ─── import ────┴─────┴── save or detached export
```

### Identity before presentation

| Owner | Key and lifetime | Reason for keeping it separate |
| --- | --- | --- |
| [Session](../src/studio/app/app.hpp) | Project serial plus active or parked state | A file picker, render or write can finish after the user switches projects. |
| [Drawing](../include/retas/studio/project.hpp) | `DrawingId` and `DrawingKey::generation` inside a project | Several holds can refer to one drawing. Renaming the file does not replace drawing history. |
| [Document](../include/retas/document.hpp) | Layer and plane identities, group IDs, selection and content revisions | Rows move and names repeat. A pen release must still refer to the same editing target. |
| [Timing](../include/retas/score.hpp) | Timeline, bank, row, frame and exposure mapping | A hold has duration. The displayed filename, cel number and stored path can differ. |
| [Stage](../include/retas/studio/stage.hpp) | Stage node ID, parent, sibling order, motion and appearance | A folder can contain a track with the same name as one elsewhere. Cameras can affect a subset of the sheet. |
| [View](../src/studio/app/workspace.hpp) | Surface ID and panel instance ID | Duplicate views can share content yet scroll, resize, follow, filter and fold independently. |
| [Render](../src/studio/app/frame_store.cpp) | Input revisions, geometry and applicable preview options | A proxy for one pose or display policy cannot stand in for an exposure taken at another. |

Use a value copy to validate a proposed move. A frame consumer first routes the result to its owning project, then tests whether the active view can use it. The example uses the public C++23 types. It leaves history and publication to the owning application.

```cpp
#include "retas/studio/project.hpp"

using namespace retas::studio;

TimelineStage try_move(const TimelineStage& current,
                       std::span<const StageId> back_to_front,
                       StageId folder, StageId before) {
    TimelineStage proposed = current;
    proposed.move(back_to_front, folder, before);
    proposed.validate();
    return proposed;
}

bool may_present(const Project& owner, DrawingKey captured) {
    return owner.active_id() == captured.id && owner.current(captured)
           && !owner.blank();
}
```

`folder == 0` selects the root. `before == 0` appends in composition order. `move` rejects an empty move, repeated IDs, a destination within the moved subtree, a selected ancestor and descendant together, or a sibling anchor under another parent. Camera nesting is invalid. Reacquire node pointers after a successful change. The visible top row is often the last item composited. [The stage controller](../src/studio/app/stage_tracks.cpp) translates display order at the boundary and records committed composition in main undo.

## What each interaction changes

### Windows, canvas and glass

[spiderUI](../external/spiderUI/README.md) owns the scene, hit testing, pointer capture, text layout and presentation. STAR assigns view identities, supplies a layout and interprets events as commands. The graphics backend sees immutable pictures and drawing commands. Translated labels and shortcut legends describe actions. Use the action ID for dispatch. Native menu shortcuts and the in-app submenu system must ultimately choose the same command. A submenu opens beside its parent, retains the path and fits the available surface.

The root drawing paints under the title, status capsules and adjacent panels. Hit testing respects panel bounds. Separating the paint extent from input keeps a pen from drawing through a visible control. [`CanvasFrame::mapped`](../src/studio/app/canvas.cpp) starts from the saved fit rectangle. Docking a view, opening a side panel, entering focus or compact layout and resizing a window preserve the drawing scale. A smaller window clips the view. Explicit Fit establishes a new reference rectangle. During rotation lock, the implementation maps the saved rectangle from its original orientation, avoiding cumulative drift through four turns.

The title row provides a permanent move target and visible window controls. On macOS, AppKit supplies the window contour and shadow. The scene fills the transparent title region and receives input there. A double-click maximizes or restores. Green toggles full screen, with Option or Alt selecting maximize. Window placement uses the monitor's work area to keep the controls reachable. The screen edge remains available to compact orbs. Menus, interactive controls and photo pickers account for the platform's safe area separately. A detached panel uses its own backing scale, coordinates and display profile.

A primary glass surface samples the scene beneath it. A secondary control adds blur and sets tint opacity. An accent raises that opacity by 80% of the remaining headroom. A scrollable list paints the material once across the visible viewport. Alternating rows use translucent stripes. The selected row has a separate tint. Painting an opaque panel behind a nested control would hide the drawing that the control should sample. Title and status capsules use a single ink color for the active theme. White text on the dark theme and black text on the light theme stay consistent as the drawing moves behind the glass. Text, icons, swatches and the actual rendered image have separate color roles. Apply the document proof to drawing colors, plane samples and the working color controls. The gallery retains the source appearance.

### Switching workspaces

[Layouts](../src/studio/app/workspace.hpp) keeps a default workspace, named layouts and the snapshot used at launch. A panel position and its visibility travel together. The optional fields are the pair of command bars and the preferred brush unit. A skipped field retains its live value while the destination keeps its stored value. This separation allows an artist to borrow a panel arrangement without overwriting its commands. Shortcuts belong to the input profile.

[The workspace switch](../src/studio/app/panel_menu.cpp) captures the outgoing state before changing the active name. Automatic writes wait for a pause between gestures. Switching immediately after a drag still captures its final position. With automatic writing off, only **Update active workspace** replaces the registered snapshot with the live layout. Creating a workspace copies the live state. Layout undo follows its workspace, while drawing undo follows the drawing.

[Command bars](../src/studio/app/command_bar.cpp) store ordered entries. A repeated command has a separate slot. Each slot contains an action ID, a tool or subtool ID, a color group with its current entry, or a divider. An absent list loads the default. A present empty list keeps an intentionally empty bar. The [palette](../src/studio/app/command_palette.cpp) resolves available actions from the menu and input profile. File paths and transient document IDs never become command slots.

A regular drag pans the controls. Command or Ctrl reserves a drag for editing. Holding on a touch screen reserves it after 400 ms and lifts the item. Insertion uses the active axis and the current scroll offset. The center of a color accepts another color. Its two ends accept neighboring slots. The launcher uses the projected corners of the selection to stay near the artwork after a pan, flip or rotation. Its grip changes the display offset for this selection.

### Focus, floating views and compact input

- An additional drawing view can follow the active project or remain independent. In the independent case a stroke edits the focused drawing. Timeline and sub-view commands still address their follow target. Tab docking changes placement. Activating the floating view keeps the main drawing beneath other panels.
- The [input router](../src/studio/app/shortcuts.cpp) gives native text entry, a modal or a captured control priority over normal shortcuts. An activating pen tap on macOS is consumed through lift. The next contact can draw. A Cocoa window with a native tablet monitor ignores duplicate SDL pen events. On mobile, suspending the surface cancels pointer capture. A new press starts a fresh contact even if the system omitted the previous release. A held hand action keeps ownership until lift even when the modifier is released first. Cancel and focus loss terminate a transient gesture.
- Four-finger tap controls menu access on touch devices. The downward swipe enters compact mode and upward swipe leaves it. A shortcut or button changes layout directly. The persistent return control keeps the workspace accessible without a keyboard. In compact mode, Tab toggles the top strip and starts the edge animation.
- [Orbs](../src/studio/app/liquid.cpp) store resting positions independently of temporary collision displacement. Reduced edge bounds participate in collision checks. A panel retains its controls and reserved space until the orb retracts. The panel returns near full expansion. Separate thresholds keep it stable during partial hover or a change of direction. Hovering inside the panel or dragging one of its controls keeps the orb expanded. A touch or pen tap can recall a tucked control without hover. The [picker](../src/studio/app/bubbles.cpp) computes the size and lift of neighboring choices from continuous pointer distance. Hit testing uses fixed positions so that the enlarged icon never displaces the next target. Holding the pointer at an edge advances the list. A user can choose through both levels without reversing the drag direction.
- A pointer starts with a candidate action. Movement must pass the device-specific threshold to reorder a panel. A playhead, scrollbar, slider or layer control can claim the gesture earlier. The hand scrolls over artwork, track headers, empty regions and reference media. A wheel gesture already scrolling a page keeps that owner while a dropdown passes under the pointer. Mouse, pen and touch can use different distances while preserving the same command semantics.

### Editing, tools and color

The current layer stays in the checked set. A layer thumbnail samples raw alpha before the owner's mask and opacity. A mask thumbnail supplies the mask's own coverage. [The selection worker](../src/tools/layer_selection.cpp) snapshots the source. Publication checks the drawing and active selection before accepting the result. A mask contact cannot fall through to the underlying artwork when the owner becomes unavailable.

[The selection carrier](../include/retas/fill.hpp) keeps nonzero bits for geometric tests. Only blocks with partial values need an extra byte per pixel. Painting and erasing apply coverage to the result of the operation once. [Single-ink bitmap fills](../src/tools/coverage_fill.hpp) distribute fractional coverage on the existing sample grid. A native 8× drawing needs no intermediate 8× RGBA surface.

Tool class, toolbox and subtool are separate objects. A shortcut can select any of the three. A toolbox shortcut resolves a child and can therefore choose a different preset from a direct subtool shortcut. A drag onto a new or existing class moves the toolbox. New subtools pair an input, an output and a name. Adding a factory tool copies its settings and leaves the catalog intact. Imported SUT brushes, brush images and input profiles have separate storage and transfer paths.

1. Resolve the contact device, the shortcut and temporary tool or modifier. A modifier that changes selection combination is available to any tool whose **output** is a selection. A geometric input can feed ink, selection or plane picking.
2. Map the tip from the display to the logical paper, then into the active cel through the inverse of its stage or light-table placement. Check the current layer, group and plane against the output. An invalid target shows a blocked cursor, including an already selected hidden layer. Do not silently redirect a stroke. A configured shadow-layer tool change is a separate explicit preference.
3. Evaluate size, pressure, speed, tilt, falloff, correction, spacing and brush tip from the selected preset. Physical width uses the owning layer's DPI. The display and compact sliders use that tool's units. The size lock belongs to the subtool. It blocks base-size edits before the gesture evaluates pressure or tilt. Fixed-color vector planes own the line color in both saved brush data and rendering. Imported raster brushes can retain their own alpha and wet behavior.
4. [The stroke queue](../include/retas/studio/stroke_queue.hpp) preserves ordered pen packets and release. The worker owns the gesture and supplies immutable damage to the presenter. A missed preview may be coalesced with a newer one. Revalidate the drawing generation, selection, layer, plane and mask before the document transaction. A stale worker cannot redirect ink to a new target.
5. Apply one coherent edit to the intended drawing. Undo routes and save snapshots refer to this settled state. Screen feedback, drawing history, exposure generation and recording are distinct events. [Brush geometry](brush-geometry.md) specifies the geometry, not the persistence policy.

[The tool guide](studio.md#edit-a-vector-line) distinguishes classic and intelligent connections. A true endpoint near a segment and a sufficient angle are required for a T. Crossings and distant extrapolations do not qualify. Shared corner geometry preserves close sharp points. Other eligible pairs can use the smooth fit. Dynamic correction previews the participating original ranges across the contact. An unselected reference plane can provide a target without being edited. Both drawing and correction planes need the same target checks. Liquify, transforms and erasure also respect the active selection and locked targets.

A fill examines the selected reference set and exclusions. Enclosed fill separates barrier construction from evaluating original ink so closing a gap cannot change the source. Base color, trace planes, shadow designations, back paint and masks are separate destinations. On a shadow designation the switch-plane action finds the nearest favorite color. Editable layer masks and per-filter masks keep separate ownership. Planes, document-layer folders and timeline folders are different namespaces.

### Timing, groups and review

[Camera and keyframe editing](../src/studio/app/stage_editor.cpp) uses the current frame and the same pending transform for a drag, a nine-point alignment or a key press. A quick alignment restores original size and orientation, then compensates for the parent transform so the chosen points coincide on the logical canvas. An arrow first reaches the next coordinate on its own axis. A move of 8× planes alone uses an eighth-pixel grid. Once aligned, each tap moves one canvas pixel.

| Interaction | Workspace timeline | Exposure timeline |
| --- | --- | --- |
| Drag a row, reorder a group, enter or leave a folder or camera | Retain the personal arrangement for the view. Canvas and motion check use it. | Validate the new composition, record main undo and use it for authored output. |
| Ungroup or rebuild groups from project folders | Keep folder and parent overrides for this view. Applying a folder change retires its matching override. | Commit the complete hierarchy once, preserving the score and exposure bindings. |
| Change frame cells or hold lengths | Preview and navigate. | Edit the actual sheet and its exposure bindings. |
| Hide, tint, change opacity | Feed the view, flipper and playback preview. | Keep authored appearance in the stage. |
| Restore sheet order | Drop the personal order and return to authored placement. | Source for restoration. |
| Apply workspace | Read the complete hierarchy, including folded rows. | Copy order, parents, camera membership, visibility, tint and opacity as one edit. Preserve drawing numbers, timing and keyframes. |

Both panel layouts use [the same listing](../src/studio/app/stage_view.hpp). A right-click outside a selection selects that cell before building actions. Double-clicking a cel opens its track's eye without toggling an already visible track off. Eye modifiers can reveal all, isolate one item or reveal its group. Paper has its own eye and opacity. A hand gesture pans the panel regardless of the row's media type. The shared ruler and playhead keep horizontal and vertical timelines synchronized with playback. A brief Space release can toggle playback within 100 ms. A longer hold or a pan uses the modifier. Pause returns to drawing without a separate editing state.

[The film catalog](../src/studio/app/film.cpp) reads the CLIP hierarchy for CLIP tabs and the physical top-level directories of Stylos cuts for other tabs. The flipper reads the workspace hierarchy. Directory regrouping matches tracks by bank and column, including empty catalog folders. A track with no unique directory keeps its parent. Cameras, transformed groups and media keep their own branches.

A zero-cel cut takes its paper dimensions and resolution from the MN6 root or the CLIP canvas. The first drawing uses that page. A standalone sheet without a page still needs drawing dimensions.

Filmstrip tabs use the original folder names. Nested folders expand within each tab. A camera is identified by its kind. **Other** can contain ungrouped tracks and loose root images. Opening a still [attaches the drawing](../src/studio/project/storage.cpp) to the project without assigning a bank, track, registration or exposure. Its source path identifies the tab. The editable file may be a separate Spider companion. A CLIP timeline owns a separate project. Dragging external files onto a track explicitly creates independent unexposed cels. The CLIP browser also accepts loose drawings at its root. A preset created from a CLIP can retain its structure, fixed artwork, paper and frames while generating the requested new drawings and holds.

The [flipper](../src/studio/app/pager.cpp) resolves the workspace hierarchy at the playhead. It can cycle named groups without inferring a production stage from a filename. Manually assigned roles and versions remain selectable. The selected column determines the center thumbnail and the starting point of the next drag. An eye changes the composite and can suggest a landing track in another group. It cannot move the current selection. A vertical flip isolates the destination group and updates the workspace eyes. A hold-local override applies only within its hold. A solid, full-duration cel used as group paper follows its group even when translucent. Its manual eye still wins. An ungrouped camera guide keeps its own visibility. Tap the selected source to pin the landing, with yellow on the selected cel. An ordinary drag returns to its origin after pending ink commits.

[Stage evaluation](../src/studio/project/stage.cpp) evaluates motion at the output frame. The first enabled nonempty camera sets the target size. Each track inherits applicable transforms and opacity from its own ancestry. Map output pixel centers back to the original source and resample there. A held drawing can move on every frame. Independent tracks and an unparented background stay independent. Include all relevant inputs and the pose in a cached exposure. Media locks block accidental edits without changing playback. [MotionPlan](../include/retas/studio/motion.hpp) distinguishes authored and display sources.

[ExposurePaper](../include/retas/studio/motion.hpp) keeps the card size and the output rectangle separate. An explicit animation paper sets the card size. Otherwise STAR counts width and height as a pair, preferring drawing tracks over fixed artwork and root files. Equal counts favor the larger area. For example, a wide layout and a tall scan cannot combine to make a page that neither uses.

Nine-point alignment places each cel on the card before the track transform. The camera gate stays fixed on the base frame or paper. STAR maps camera tracks into that rectangle. Independent tracks keep their own positions on the card. The view applies pan, zoom and rotation after projection.

[The canvas](../src/studio/app/canvas_exposure.cpp), playback and workspace video export reuse one full-card exposure for matching drawing generations, styles and track samples. The editor displays the entire card, including artwork outside the camera frame. Live ink maps back to the active cel. The encoder crops the card to the camera rectangle and composites the reference footage and paper separately.

### Light table, gallery and files

The [compositor](../src/studio/render/service.cpp) maps destination pixel centers back to the source in double precision. Transformed sheets use bilinear interpolation. High-quality reduction averages four samples. During a stroke, a changed tile can contain unchanged pixels. The live patch preserves the existing composite at those pixels so a rotated reference does not appear twice or shift at a tile boundary.

The light table combines per-drawing registrations and a shared list. A folded section keeps its state. The top row is nearest the artist. In the downward page fan the nearest insertion gap lies at the **bottom** of the screen. Directly dropping onto the panel shows an insertion line. The current sheet can change position, visibility, opacity and half display, and stays present. Reference poses belong to the originating table. Flipping and drawing use inverse transforms so a mark remains under the tip when the user returns.

Numeric inspection builds a temporary sequence starting with the original drawing. Append each visible local placement and then each visible shared placement. A drawing can occur several times. The placement key selects the matrix for both drawing and display. An automatically tracked key is last. Interleaving puts the original between consecutive references. The inspection sequence stays stable during the hold even if the current sheet has a different depth. The eye on a reference and the pin on a panel have different lifetimes.

The gallery can link a directory or copy assets to a chosen personal library. Selection and sorting belong to the folder or its global preference. Natural order compares numeric parts so A2 comes before A10. A prefix, suffix and keyword can narrow the candidates before automatic cel-number matching. A sub view only takes navigation from a pointer targeting that view. Its CLIP tree and two-level track picker own preview visibility, camera use and the scrub position. Treat external media access tokens as scoped resources. A remembered authorization can outlive the panel without changing the path written to the CLIP.

A file drop has a destination and a phase. Hover highlights an insertion area and leave removes it. An external file dropped directly onto the main artwork opens a drawing. Dropping onto Layers inserts artwork, onto the light table registers a reference, and onto a film track creates a cel. A gallery drag inside STAR can open the page fan over the drawing. A source picker accepts only its supported file count and directory type. A delayed platform callback must still match the original picker and project.

### Storage, undo and performance

A save snapshots drawing time along with artwork. The project metadata stores cumulative milliseconds in `workTimeMs`. A delayed writer merges the larger value and preserves the other metadata fields. Loading an older file without a time starts at zero.

- A project directory, ZIP member, standalone file and personal library item have different durable owners. A recent item follows file identity when possible. If the identity cannot be recovered, locating the file explicitly avoids opening an unrelated replacement. Preserve external revisions, security scopes and the final archive path. Editing a source scan can bind a companion without changing the exposure. Network volumes suppress automatic writes.
- [Main and optional history](../src/studio/app/edit_history.hpp) use an ordered route containing the edit kind, session, drawing and timeline context. Composition edits always participate. Optional categories record changes to canvas dimensions, light-table and material placement, panels, orbs, environment, bindings, tools, files, timing or display. Applying a disabled category clears its entries. A reversible delete retains the file in the session's temporary area. Browsing and selecting do not consume history.
- [The recorder](../src/studio/app/recording.cpp) waits for the matching completed exposure. A missing or superseded image cannot be replaced by a later drawing. One [store writer](../src/studio/app/recording_store.hpp) orders the cut's completed events. Undo can remove only the affected drawing's events. Preserve valid decode dependencies when cutting through a predicted sequence. Resolution changes start a new segment. Export reads a stable completed boundary.
- Measure pen latency from packet acquisition by the software through queueing, geometry and display submission. Measure filter frames through GPU completion. Report cold initialization separately. Recording rate, input packet rate, UI refresh and display scanout describe different resources. Keep the document dimensions, layer family, device, operation, input profile, precision, percentile and active queue explicit when comparing results.

## Boundaries and tests

A personal timeline does not change delivered exposure timing until an explicit apply. SXF, ATS and XDTS cannot own the STAR stage tree. The [document codec](spider-effects.md) covers a single drawing. The [delivery pipeline](exports.md) can merge a dependent adjustment and the content it reads. Native application effects, fonts, color transforms and video hardware have distinct compatibility boundaries. A correct internal round trip alone cannot establish external visual fidelity.

| Boundary | Exercise | Observe |
| --- | --- | --- |
| Input and window | [Workbench](../tests/studio/workbench.cpp), [tablet](../tests/ipad/RSUITests.swift) | Rotation, panel moves, pen capture, compact controls and keyboard focus preserve the edit target. |
| Track and camera | [Timeline](../tests/studio/timeline_move.cpp), [exposure](../tests/studio/exposure.cpp) | Authored timing survives a personal move. Moving a camera changes only its descendants. |
| Drawing and effects | [Gesture](../tests/studio/gesture.cpp), [effects](../tests/studio/effects.cpp), [appearance](../tests/studio/appearance.cpp) | Compare the committed image, masks and undo result, including a crop at a tile boundary. |
| Persistence | [Spider](../tests/studio/spider.cpp), [CLIP](../tests/studio/clip.cpp), [package](../tests/studio/package.cpp) | Reopen actual bytes. Check IDs, ownership, outside edits, sparse tiles and preserved native fields. |
| Output | [Recording](../tests/studio/recording.cpp), [movie](../tests/studio/movie.cpp), [interchange](../tests/studio/output.cpp) | Decode the produced files, check frame counts, alpha, holds and pixel order, and compare the source after export. |
