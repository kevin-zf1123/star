# Draw, time and deliver a cut in STAR

[中文](zh/studio.zh.md) · [Build](../README.md) · [Architecture](architecture.md) · [Extension SDK](../sdk/README.md) · [Brush geometry](brush-geometry.md)

Choose **Stylos · Draw** for drawing or **PaintMan · Paint** for painting. The combined workspace exposes both sets of tools experimentally. A visible, unlocked plane determines which tools can edit the active drawing. Each mode remembers its selected tool during the session.

## Try the application

Start at **Recent**. Open a listed cut, create a new one or use **Continue last work** to recover the saved session. A path passed on the command line opens directly. On the home screen the × on a recent item removes its listing and keeps the file.

Hover over **STAR** on the home screen to see the version number. It fades out when the pointer leaves. Click or tap the title to keep the number visible, then click or tap again to hide it. **Reduce motion** makes the change immediate.

1. Open **Project > Open sample**. On iPad, tap the canvas with four fingers to show the top menu. The sample has seven drawings with an independent history for each one.
2. Draw twice on A4. Move to A5 and back, then undo. Only the second stroke on A4 should disappear. Choose **Save project** to create a working copy or use the desktop drawing inspector to save a separate DGA.
3. Open **Xsheet**, change an exposure and undo again. This time only the sheet should change. Double-click or double-tap a cell to return to its drawing. Run the motion check from the timeline or the top menu.
4. Choose **Project > Export cut** and select the bank for XDTS. Open the new directory to check the drawing and timing together. Opening a single DGA starts a separate drawing session.

## Create, open and save

**New cut** sets the cut name, scene and cut numbers, paper size in pixels, resolution, frame rate, duration, track count and initial exposure spacing. Choose a bank and the number of drawings on A. For example, five drawings on twos start at frames 1, 3, 5, 7 and 9. The last holds to the end. Use a blank mark to end its exposure earlier.

On the desktop, open a `.star` or `.zip` project, a cut folder, a root MN6 file or its SXF. Opening a particular sheet selects it when a folder contains several sheets. The folder scan skips links, hidden files and nested cuts. A directly selected CEL or DGA opens on its own. Registered JPEG, PNG, BMP, TGA and TIFF images are read-only when their decoders are available. The filmstrip uses CF06 positions and the exposure resolver uses registered numbers before file-name inference.

Opening a supported CLIP animation from **File** creates an independent cut. Compare its frame rate, exposure changes and layer visibility with the source, then save to a new STAR project. The importer reconstructs supported vector cels and registers available images. It leaves the source CLIP file untouched. Dropping the same file on a sub view opens a reference instead.

| Operation | Destination and effect |
| --- | --- |
| Save project | A new cut uses a named `.star` ZIP archive. The project contains native drawings and a working SXF. A first working save keeps drawing histories. Saving an existing native folder updates its files in place. |
| Save current drawing | After the first project save, writes the active CEL or DGA. A new unplaced drawing in a working cut uses the project save flow. Save As needs a new file. |
| Save sheet | Writes SXF. Export an exchange file separately to share the timing. |
| Export project | Creates a separate native directory, `.star` or `.zip`. A directory includes an XDTS for the chosen bank. STAR captures unsaved edits at export and leaves the source paths, history and save state alone. |
| Export PNG | Creates a standard image from the current drawing. The editable file and history remain available. |

When reopening a recent project, check the save location before drawing. A folder and a ZIP with the same name are independent. Saving an open ZIP updates that archive. Saving an extracted cut updates the directory. Wait for the write to finish before sending the archive or compressing the folder.

In **Settings > Saving > Save interval**, choose a preset, type a positive whole number of seconds or choose **Save after every edit**. The default is one minute. If a write is already running, pending edits share the next save. Undo still steps through individual edits. Under the default write-back policy, named drawings and sheets go to their project. Unsaved work gets a local recovery copy. A save requested while drawing includes the stroke when you lift the pen. Finish any open multi-point shape to commit it.

If a write fails, open **Background tasks** and check the destination, the error and the recovery status. A local recovery copy cannot update the file you hand off. Retry after resolving a lock or use a separate destination. If recovery also failed, keep the project open while saving a copy. On iPad, look in **Files > On My iPad > STAR**. Working cuts are in `Cuts`, exports in `Exports`.

A `.star` or `.zip` file needs one SXF at the project root. You can compress the contents of the cut or the whole cut folder. In the second case the folder must be the only top-level item. Saving in place keeps that folder and its original MN6 name. If STAR reports an unreadable filename, repackage with UTF-8 names. If it reports insufficient space, check free space on the device where STAR is running.

### Hand off selected tracks

Choose **File > Export project > Choose tracks**. Each row shows the number of drawings in a film folder, including registered drawings with no exposure. Select key animation and inbetweens separately. **Select pair** toggles both banks for the exact same name. For example, selecting B leaves Bup and B_go alone. Check the count, choose **Done**, then choose a new destination. The same picker is available when saving a separate project package.

The copy keeps both banks of the SXF, all frames, cues and the linked ATS, including assignments for omitted drawings. Only the selected film folders receive artwork and CF06 catalogs. A manual exposure link travels with its target drawing. An omitted track can still show numbers on the sheet without a matching image in the package. Reference media and scanned sheet pages follow the usual project export rules.

### Close a project or switch views

The folder with an × at the end of the file controls opens **Close Current Project**. With several projects or views open, the same button appears beside the project selector. Check the project name in the prompt. Cancel keeps working. If changes are unsaved, save them and close after the write completes, or explicitly discard them. The next open project takes focus. Closing the last one returns to the home screen. On macOS **Command + W** closes the drawing tab or returns from the Xsheet to the drawing. The project stays open.

**Option + N** adds a canvas or Xsheet view in the supplied desktop profile. Each view remembers its own frame, zoom and rotation. The timeline follows the focused view. A detached view can be moved to another display. Other projects can continue saving and preparing previews. Drawings and the sheet each have their own undo history. In the same session STAR can reattach saved history when the same source bytes and brush data reopen.

Reopen a project from Home, **File > Open Recent** or the file picker to return to the last drawing and frame. Home shows the drawing name under the project title. A folder and its ZIP keep separate positions on this device. If someone changes the timing, STAR looks for the drawing again. A drawing without an exposure opens independently. If the drawing is missing, STAR falls back to the project's starting view.

### Organize project files

Open **Files** and choose **Split view** to browse two folders side by side. Each pane keeps its own selection and scroll position. Click the path above a pane to copy it. For a packaged cut the path starts with the archive name and location, followed by the folder inside it. Right-click a folder and choose **Open in other pane** to compare directories.

Drag a file or folder onto a folder, the parent or root button, or empty space in the other pane to move it within the cut. On a touch screen, start the drag on the item icon. A matching filename at the destination stops the move. Files dragged in from another application are copied, with an option to keep both copies.

STAR registers compatible drawings dropped into a track. When a single film moves to a track that already uses its number, STAR assigns a free number. A folder move stops if its numbers would conflict with another track. **Edit cel number** can give `1.jpg` the label `a0.5` while keeping the filename and sheet text.

To keep the numbers on the sheet but disconnect their images, select a file or folder and choose **Unlink from Xsheet** in the footer or context menu. Check the film and exposure counts before confirming. A folder includes its subfolders. **Keep links** leaves everything in place.

STAR records this choice in the project metadata immediately. The drawing files, registered numbers and SXF cells stay intact. Reopening the cut leaves the numbers unmatched, including repeated exposures and manual links to the selected files. To reconnect a number, right-click its cell on the Xsheet or timeline, choose **Assign film** and confirm the drawing. This restores matching for that number in the same bank and column.

Click an icon to select the item, then press **Delete** or choose **Delete** from its context menu. Confirming a folder removes its contents too. STAR protects project metadata, unsaved work and linked drawings. Move exposed drawings between tracks from the timeline. File operations update the folder or archive immediately.

On macOS, look for deleted items in the system Trash. On other platforms, or when the system Trash is unavailable, STAR keeps the original path under a hidden `.STAR-Trash` folder. Look inside the cut directory for a folder project or beside the archive for a packaged project.

## Xsheet and playback

The **Xsheet** tab replaces the drawing area with key-animation and inbetween columns. Both banks, the filmstrip and the docked timeline share the project cursor. Click a row to move there, drag to select a rectangle or use Shift with the arrow keys. When the window is narrow, **More** lists commands that do not fit in the toolbar. Touch pans by default. The Pan/Select control changes the finger gesture, while a pen can select directly.

| Task | Action |
| --- | --- |
| Enter consecutive numbers | Select the exposure length, type a label and press Return. A single-cell edit advances by the chosen number of frames. A rectangular edit fills the selected span in each selected column. |
| End an exposure or insert a mark | Enter `X` for blank, `/` for an inbetween, `-` for a reverse mark or a vertical bar for hold. Delete clears the selected cells to holds. A hold or mark uses the preceding drawing until an explicit blank. |
| Fill | Set the first and last frame, first and last drawing number, exposure length, increment and cycles. Descending ranges work too. Zero cycles fills the selected frame range. |
| Tweens and Transfer | Place inbetween marks followed by the next key drawing. For `1 / / 4 3 2`, appearance order gives `1 2 3 4 5 6` and key-number order gives `1 2 3 6 5 4`. Check the preview and affected range before confirming. |
| Repeat and copy | Repeat appends copies of the selected rectangle with its marks intact. Paste places the copied rectangle at the current cell. A batch edit has a single sheet undo. |
| Create cels | Check the missing count for the selection or all tracks of the active bank. Create blank DGA or CEL drawings only for unresolved labels. A sheet opened without artwork asks for a paper size. Undoing a timing change keeps the drawings. |

An orange dot marks an unmatched number. Opening that drawing offers a candidate list by default. Inspect the thumbnail and confirm a drawing from the same track or expand the search to the cut. The mapping applies to all uses of this label on the same track and bank. Save the project to preserve the link in `.sxf.retas.msgpack`. The SXF numbers and CF06 records remain intact. A blank has no candidate. During playback an unresolved exposure produces a diagonal warning instead of prompting for a choice.

Choose playback settings to select tracks from either bank, the first and last frame, and looping. The motion check captures unsaved drawings and timing at launch. It prepares each distinct combination once. During playback the factory bindings use Space to pause or resume, Left/Right to step exposures, Shift + Left/Right to step frames, Return to toggle the timeline and Escape to stop. Escape or a double-click on the preview returns to the last displayed frame, including a held frame.

A motion check starts at the playhead within the selected range by default. The back-paint option includes existing back paint and shadow planes. To deliver a preview, choose **Export motion preview**. The default is the whole sheet without sound. You can use the current range and include a reference soundtrack.

### Read a paper Xsheet alongside the grid

Open the cut folder or its `.star` file. STAR recognizes numbered scans such as `_sheet01.tga` and images inside a `sheet` folder. The page list follows numeric order, with the cut slip (`cut.tga`) last. These pages are read-only. They do not fill exposures automatically.

Choose **Reference** to see the scan on its own. **Split** keeps the editable grid beside it when the window is wide enough. Select a page by name or with the arrows. Drag to pan, pinch or scroll to zoom and use **Fit** to see the whole page. Choose **Xsheet** or the × beside the page controls to return to the grid alone.

In a sub view, choose **Xsheet > Reference**. You can keep that page open while drawing or read two different pages side by side. Each reader has its own page and zoom. Choose **Grid** or × to hide the reference in that sub view.

### Move exposures and use draft tracks

To clear one exposure, right-click its first frame or any held frame on the Xsheet or timeline and choose **Remove exposure**. The menu shows the affected frames. STAR marks that interval blank and keeps the drawing file and other occurrences of the same drawing. **Undo sheet** restores the interval. On the timeline, enable timing edits first. Draft tracks use the same command.

With **Enable timing edits** on, right-click a timeline cell and choose **Assign film** to place an existing drawing there. A right-click on the track name targets the playhead. Check the preview, expand the search to the entire cut if needed and confirm. If the number already identifies a different drawing on this track, enter an unused number. The new exposure lasts until the next drawing or blank.

Move the pointer to the start or end of an exposure. A double arrow points left and right on a horizontal timeline, or up and down on a vertical timeline. Drag to change that end. The opposite end stays fixed and at least one frame remains. Shortening leaves a blank. Extending into another exposure asks for confirmation and preserves the rest of that exposure. Release outside the grid to cancel. Use sheet undo for assignments and trims.

When a drawing number does not fit its first frame, STAR uses the space across the hold. If the whole number still does not fit, zoom in to see it. This applies to both timeline orientations.

1. Turn on **Enable timing edits** in the timeline. Select a drawing or extend the selection with the range and multi-select modifiers. On a touch screen, select a cell before dragging it. A drag starting on an unselected cell pans the strip.
2. Drag from the middle of a selected exposure along the track or onto another track. The preview preserves the length of each hold and the spacing between holds. Hold Option or Alt to make an independent copy. At an occupied destination, **Cancel** is the default. Confirming replaces just the overlapping exposures and keeps their existing film files.
3. Save the project to publish the change. Moving every exposure of A3 to B moves the film. If another exposure still needs A3, B gets a copy. STAR fills unused positive numbers first. With B1, B2 and B4 present, the next two drawings become B3 and B5.

Open **Track and sheet options** to lock one track or the whole sheet. A lock on either end prevents the move. **Add draft track** creates a row you can drag to and from. Drafts are saved with the project and can appear on the canvas and in motion checks. Production sheets and finished output exclude draft tracks.

With a cut open, press **Shift + D** or choose **File > Quick draft**. STAR creates a vector drawing for just the current frame. It uses a visible, unlocked draft track with a free cell when possible. Otherwise it adds a draft track. The playhead stays in place. Undo the new exposure in sheet history.

If a draft already covers the frame, the default action switches to it. In **Orbs & gestures > Gestures & Apple Pencil > Existing draft here**, choose **Add a layer** to work on the same drawing or **Add a draft track** to keep an independent drawing. Adding a layer uses drawing undo. The same settings page controls the three-finger upward swipe. In compact mode, hold the canvas and add a **Quick draft** orb for one-tap access.

Right-click or hold a cell and choose **Insert blank ×**. The drawing disappears from that frame until the next exposure. The shaded interval has one continuous cross. Its ends stay attached to the interval as you scroll or zoom.

### Compare versions of a drawing

Open **Film versions and assignments**, select the target film and choose a role. Use **Add image** to keep a read-only snapshot in the project, or choose another film in this cut and click **Link**. Each version has its own assignee and completion mark. Use **Make preferred** to choose the first version shown for that role. You can still switch to the others.

For a reference folder or a CLIP document, choose **Folders & CLIP** and link the source. Select a file and a timed track. **Follow** compares the same frame on the main sheet. If the cut has only a scanned sheet, open the read-only CLIP timing from the timeline. A blank stays blank. The source list is local to this device. Choose **Link this frame** and save the cut to carry that image to another device.

On the inbetween timeline, select a hold and click the stage selector or the arrow in the selected cell. A border marks a substitute. Supervisor corrections are yellow, chief corrections green and direction blue. Only this continuous exposure changes. Another occurrence of the same drawing keeps its own choice. The canvas and motion check show the chosen version. Finished output uses the authored sheet. Choose **Show the original film** to restore the hold.

### Control the timeline range

- The scrubber moves the playhead and the viewport together. With 21 frames and 11 visible, dragging to the middle shows frames 6–16 with the playhead on 11. Drag the playhead past either edge to continue scrolling. Use the zoom slider, type a visible frame count and press Return, or pinch on the timeline. Slider zoom follows the playhead as you drag.
- Toggle **View** on a timeline to play its visible interval. Turn it off to restore the manual interval. The ruler marks the effective endpoints. When the switch is on, the scrubber can still move the viewport past the previous manual endpoints. Each timeline remembers its switch. Hiding the timeline and resuming playback keeps the range and current frame. The playback dialog shows the effective start and end in both fields. Editing an endpoint switches back to manual playback with the other displayed endpoint intact. Toggling **View** off in the dialog restores the previous manual pair, including unsaved edits. Cancel discards the draft.
- Select cells, then press **Option + I** and **Option + O** on Apple keyboards or **Alt + I** and **Alt + O** elsewhere. These set the first or last frame of the selection and turn off visible-range playback. The canvas keeps its own shortcuts. Right-click or hold a cell to set either end or choose **New drawing here**.
- **All tracks** shows the other drawings exposed at the current frame while editing. The adjacent slider affects only their opacity. **Solo** hides them. Use timeline options to toggle thumbnails. Select playback tracks in the motion-check settings independently.
- Open **Track overlays** beside the opacity slider. Each eye, percentage and color mode affects one track while you draw on another. Master 50% and track 40% produce 20% visibility. **Full** keeps the original colors, **Mono** uses the chosen tint and **Half** mixes the tint with the source. Click a swatch for presets or **Use ink**. The local recent-project entry remembers both banks separately. These settings leave motion checks and export unchanged.
- Save a frame range, set of tracks and loop option to one of ten **Quick playback** slots. Calling an empty or incompatible slot opens its settings. A slot with a saved range plays that range independently of the current viewport.

### Record work and sheet cues

In an inbetween column, select one or more drawings and use **Completion** on the sheet or timeline. Repeated holds count once. A green check or dot marks a completed drawing. If every selected drawing is complete, applying the command again clears the marks. This writes the linked ATS. With no sidecar, STAR can create one from the sheet. Check the **Drawing assignments** panel for locked items and conflicts.

In the canvas header, use the check mark for the current drawing. In the filmstrip, select several inbetweens and use the completion control to change them together.

Open **Show cue lanes** to edit dialogue, camera instructions, direction and sound. Separate dialogue frames with a vertical bar and type `\|` for a literal bar. A cell holds six encoded bytes. Check the affected frames before replacing existing dialogue. Camera cues include notes, motion arrows, fades and dissolves. Changes to the sheet have their own undo history. A sound linked in the source sheet can also be opened as reference audio.

The filmstrip separates key animation, inbetweens and layout. Scroll an individual track without moving the playhead. Drag a drawing to a timeline cell to set its exposure, to the canvas to switch drawings, or to a light-table section to register a reference. Switching to the drawing preserves the prior artwork and history.

## Reference media and sub views

Choose **Reference video and audio > Import media** or the timeline context menu. Select **Embed in project** to include the source when saving the cut, or **Link external file** to leave it in place. Relink a missing file to a source with the corresponding streams. Removing a link keeps the original.

Drag the strip to move its start or enter a one-based frame number. **Skip source frames** trims the beginning in project-frame units. The initial video appears behind the drawing. Adjust opacity or send it to a sub view. The original soundtrack plays in sync. Use mute, drag the volume control or enter a value from 0 to 100. Choose **Independent audio** to change the sound start separately. A video with sound uses one source file. During a motion check, the reference and drawing advance together, even when one drawing is held through several video frames. A late seek keeps the previous pair on screen until both images are ready.

### Browse images in a sub view

Each sub view can independently show a drawing, the Xsheet, a still image or a video. Choose **Image** to browse numbered thumbnails. Use the menu above the grid to filter by project, source folder or personal library. The slider adjusts thumbnail size. Open a picture to zoom or pick a color, then use the grid button to return. The arrows step through the current folder without moving the project playhead.

On iPad, **Photos** and **Files** are separate imports. Pinch with two fingers over a drawing in the sub view to zoom around their midpoint. With the eyedropper off, drag with one finger to pan.

Opening a cut lists its images without adding them to your personal library. Choose **Copy to library** to keep a picture after closing the project. To add external references, drag files or a folder onto the panel or use **Open image** and **Import folder**. A folder import takes the supported images directly inside that folder. Choose links or copies for future imports. Temporary files require a permanent copy.

Use **Organize library** to create a folder, move a picture or dissolve the selected folder. Dissolving a folder returns its pictures to **Unfiled**. The library is kept in the application support directory. While the eyedropper is on, hold Space to pan with the pointer.

**Find and replace colors** starts on the current drawing. To work on several drawings select their cells in the timeline and use **Timeline selection**. Run **Find** before **Replace**. Repeated exposures share one edit and each affected drawing has its own undo. For slide fill, choose which lines and color to sample from the light table before dragging across regions.

Image support depends on the linked decoders. STAR reads DGA, CEL, TGA, JPEG, PNG, PSD composites and supported CLIP reference images. For a layered PSD, PSB or CLIP file, use the layer selector to inspect an available layer independently of the composite. Platforms with the corresponding codecs can also read RGB and CMYK TIFF, OpenEXR, HEIF, AVIF and WebP. For CLIP the reader uses the saved canvas, layer imagery and current cel where supported, then falls back to the saved preview. It does not activate external movie links or import an editable CLIP project from a sub-view drop.

## Workspaces and input profiles

The macOS main window centers the project, active file, dimensions, proof profile when enabled, and application version. In the Apple profile an assigned shortcut can take precedence over a native window command. For example, if Option + Command + M starts a motion check, it will leave the work window open. Reassigning the chord in the shortcut editor releases it.

Choose **Add panel** to create another view. Drag a floating title outside the main window to detach it on desktops that support global placement. On Wayland choose **Separate window** and use the title region to move the panel. The compositor chooses its initial position. Drag its header to float, split at the edge of a group or stack on a tab strip. Pause over the drop target for the default floating-window snap. Immediate and free placement are available in preferences. Use the panel menu to fold, move, close or duplicate the view. A side timeline runs vertically and a top or bottom timeline runs horizontally.

Press **Shift + Tab** to enter compact mode and press it again to leave. A TourBox button needs only this one keystroke. Desktop windows keep their title bar. In the standard workspace **Tab** hides or shows panels. In compact mode **Tab** opens or closes the top menu. To change the shortcuts, open **Keyboard shortcuts > Main menu > View**. The three entries are **Toggle compact mode**, **Focus canvas** and **Top menu**.

Switching between the standard, focused and compact workspaces preserves the scale and the point at the centre of the visible canvas. A zoom drag holds the point where the drag started, including in the grey area outside the paper. A modifier assigned to rotate the canvas gives continuous rotation. To snap to an angle, add a separate snapping modifier or enable angle steps on the rotation tool.

On a normal desktop quit, STAR remembers the main window's size, position and maximised state in the local settings file. Quitting while minimised or in full screen preserves the last windowed size. When the display is missing or smaller, STAR fits the window to an available desktop. On Wayland the compositor chooses the position. iPadOS manages its own windows. A launch with `--window-size` uses the supplied dimensions for that run and leaves the saved position alone.

Use the orientation button in a floating timeline or filmstrip header to switch between horizontal and vertical. A standalone window turns around its center. In a group, only the current view changes direction. In a vertical filmstrip, the up arrow selects the previous drawing and the down arrow selects the next.

Drag a divider between panels to adjust the layout. The pointer shows a left-right arrow for column widths and an up-down arrow for row heights. It keeps that direction until you release the divider.

Pin a floating panel from its header menu to keep it visible when Tab hides the rest of the workspace. Unpin it to follow the other panels. A panel shortcut can expand a collapsed floating view.

Duplicate views share artwork, tools, colors and timing. They can have different positions, tabs, density and channel models. **Workspace layouts** saves named arrangements. Studio also records the current arrangement after changes. Text, menus and tool captions switch between Simplified Chinese, Japanese and English in preferences. Save settings to retain the language.

On macOS, **Command + Shift + Option + K** opens the shortcut editor in the supplied presets. Its five sections cover main menu commands, pop-up panels, tool options, tools and auto actions. Expand a tool and bind a preset directly. For example, assign B, N and M to three pens after checking the existing bindings. The editor offers reassignment or cycling for compatible tools. The dock, filmstrip and playback hints show the active assignments. An imported entry marked **binding only** retains its key for inspection or reassignment. Assign a numbered quick-play entry to invoke a saved playback slot.

Click **Find shortcut** and press a key combination. STAR searches the open draft across all five categories, expands the parent group and scrolls to the matching row. A key can have several uses. For example, Right Arrow can have separate assignments during playback and on the Xsheet. Click the match counter to visit the next one. Double-click a command, tool or preset to add a shortcut alongside its existing assignments. **Edit shortcut** replaces the selected binding.

The default **Modifier keys** shortcut is Command + Shift + Option + Y on Mac and iPad, or Ctrl + Shift + Alt + Y on Windows. Use K with the same modifiers for **Keyboard shortcuts**. The editor lists **Start playback** and **Playback · Pause or resume** separately. The latter only applies during a motion check. Holding Space for a temporary tool while drawing does not start playback.

Expand the combined pen group to see native and material presets together. The group shortcut restores the last pen used, just like the toolbar icon. A shortcut for an individual preset selects that preset directly. Existing material-only bindings remain available in the same list.

A modifier rule can target a tool or an individual preset. Choose a source tool, a layer family or a combination, hold a modifier and select the temporary target. A subtool override can take Shift from the parent pen and select eraser 1 instead of eraser 2. **Inherit again** removes just the override. **Key mapping** changes Command handling, Space, light-table paging, selection and drag modifiers.

Press the modifiers together in **Modifier keys** to select their combination. The selection stays in place when you release the keys. You can also click the individual buttons. STAR remembers the last scope, including **Common**, independently of changes to the bindings.

Click **Import Stylos**, choose `shortcut.rac` and review the counts before accepting. The importer keeps custom modifiers, direct subtool bindings and conflicting STAR-specific keys. The Apple importer maps source Ctrl to Command and source Alt to Option under the independent key mapping. Use the key-mapping page to change that mapping. Modifier actions also allow dragging to rotate the view, zoom or resize the active brush. The following table compares factory bindings with an optional CrossOver profile.

| Operation | Factory preset | Example CrossOver preset with Command as Alt |
| --- | --- | --- |
| Pen, eraser, inspection | X, E, C | B, E, Shift + C |
| Previous and next drawing | Left and Right | Comma and period, or Left and Right |
| Undo and redo | Ctrl + Z and Ctrl + Shift + Z | Ctrl + Z and Ctrl + Shift + Z |
| Start playback | Ctrl + M | Ctrl + Command + M |
| Pause or resume during playback | Space | Space |
| Playback settings | Ctrl + Shift + M | Ctrl + Shift + M |
| Save drawing, Save As | Ctrl + S and Ctrl + Shift + S | Ctrl + S and Ctrl + Shift + S |

Studio ships its [factory input](../resources/studio/default-input.json) independently from user settings. The [importer](../tools/macos/import_stylos_input.py) reads a CrossOver bottle and writes a new input file. Use a fresh settings location to test it alongside an existing configuration.

```sh
python3 tools/macos/import_stylos_input.py "/path/to/bottle" "/tmp/stylos-input.json" --command-mapping alt
build/studio/STAR --demo --input /tmp/stylos-input.json --settings /tmp/retas-trial/settings.json
```

The other mapping choices are `control` and `independent`. The UI stores edits in `settings.input.json` next to `settings.json`. This saved profile takes precedence over an imported preset. Reset in the shortcut editor restores the session's starting preset on confirmation. CrossOver preferences stay separate.

### Comparing settings and backups

Close a settings window with **×**, Esc or a click outside the panel. If a shortcut search or recording is waiting for a key, Esc is itself a valid key. Click the active search or recording button to stop listening. When settings have changed, **Save and close** keeps the changes for future sessions, **This session** applies them until STAR quits, and **Don’t save** restores the values from when the panel opened. Closing the confirmation returns to editing.

Open **Edit > Configuration backups** to choose a folder, enter a title and create a backup. A blank title uses the category and time. The initial folder is `Backups` beside `settings.json`. Choose a category to filter the list. To rename a STAR backup, select it, enter the new title above the list and click **Rename**. Deletion requires confirmation. The backup button in the shortcut editor and the history icon in preferences work with the open draft. Review the draft again before saving it.

Double-click a version to compare it with the current settings. Click a setting name for details. Select a value on the left to load it or a value on the right to keep the current setting. The column headers select that side for all available differences, including rows hidden by the filter. Click a selected cell again to clear its choice. Resolve duplicate assignments within the same scope by choosing an owner, sharing a key among compatible tools or skipping the conflicting group. Choices and resolutions stay in the comparison until **Apply**.

For temporary settings, open **Edit > Session settings**. The left column reverts a change and the right column saves it. You can mix both decisions in one application. Unselected changes stay temporary.

Saving settings from the close prompt keeps the selected options without starting playback, printing or exporting. STAR keeps saved playback ranges and track selections with the recent project. Temporary onion-skin colors and light-table display choices stay out of project files and recovery checkpoints.

Choose **Tool groups** to transfer a palette in one `.starbackup` file. It includes group membership and order, selected subtools, cycling order, tool shortcuts and tool-specific modifiers. Each subtool retains its name, visible properties, registered input and output, and settings for each output. The file also carries the vector selection mode, fill options and SUT import setting. Panel positions, gestures and global key assignments stay local.

**Tool groups** and **All settings** include brush tips, paper textures and secondary brushes. Click a tip or texture name in the comparison to inspect the images. When restoring a tool that uses a brush missing from this device, select the brush too. Backups labelled **Tool input and output** use local materials and leave group order and key assignments unchanged.

An **All settings** backup also contains preferences and the workspace background, shortcuts and actions, modifier rules and extension enablement. A backup carries no extension binaries or folder access grants. Restoring an enabled extension uses the locally discovered extension in a separate process. The manager also reads supported Stylos shortcuts and modifier rules from `.rac`, `.skeys`, `.smods` and the corresponding `.rbackup` archives. Unavailable targets are marked in the comparison.

## iPad compact mode

Four fingers toggle the top menu. It stays open for repeated undo, redo and drawing switches. Tap the canvas or retract the menu to hide it. A long press on a navigator orb also leads to the top-menu command. **Project** contains save, export and close controls.

- The large orb represents a tool group. Tap or swipe the first ring to choose a subtool. Long-press the main orb to change groups. The final **…** opens panel commands. Tapping back from the eraser restores the last brush, including material presets.
- In **Orbs & gestures**, pin extra tool groups and order the groups, members and tap cycle independently. Drag the inner brush arc for size and the outer arc for opacity.
- **Modifier orb** has four keys around the keyboard button. Hold a key while drawing. Slide onto the other keys with the same finger, or start dragging one key and tap additional keys with a second finger. Release the dragging finger to release the chord. If neither finger drags, you can release each key separately. Tap the keyboard button to edit the bindings. Space only acts as a modifier. The orb uses Command and Option on Apple devices, Ctrl and Alt elsewhere.
- Hold on the canvas to add an orb at the contact. Drag the center to move an orb or its rim to resize. Long-press a panel header to add its orb. Use **Add orb** for another view. Drag the timeline orb toward an edge to expand it with a gap. A horizontal flick selects a horizontal edge, a vertical flick selects a side. An expanding panel moves other floating panels and orbs out of its way when space permits. Retracting it lets them return to their anchors. On a narrow side panel the scope and zoom controls share a separate row.
- The color orb opens the ring. Register or remove the active color and switch between hues and favorites.
- Palm rejection reserves drawing for the pen. Fingers still operate the UI, pan, pinch and rotate. A quick inward pinch fits the paper. A quick spread restores the prior view. Two and three finger taps undo and redo, or move between drawings if configured. Swipe up with three fingers for a quick draft or down for clipboard actions.
- Apple Pencil double-tap switches pen and eraser by default. The setting also allows the configured cycle or no action. A toggle during a stroke waits for release. With all touch disabled, use the pen or a mouse to restore touch input.

### Draw while flipping

Drag the timeline orb away from the edges to open the **Track flipper**. Move it by the grip. The button at the upper right changes orientation around the centre. Flick along the strip to switch drawings. Swipe across it to find the corresponding stage at the current sheet frame. Turn on **Switch only this exposure** to stay on the inbetween track and change just the displayed version for the hold.

Slowly drag the thumbnails and keep a finger down while drawing with the pen. The edit belongs to the drawing under the centre thumbnail. After the stroke ends, the flipper steps from the release point to the starting drawing. For example, drag from 3 to 8 and back to 6. Releasing at 6 shows 5, 4 and 3. Tap the grip to choose **Return directly** or **Stay here**.

In **Flipping & revision suffixes**, enter the suffixes for correction, chief correction and direction, separated by commas. A trailing retake R or r is separate from the stage. For example, with `ss` set for chief correction, `A2_ss_R` still belongs to that stage. **Multiply background** can follow the frame or use the chosen background.

Drag the flipper by its grip towards the light-table orb. Release when the orb lights up to browse the registered references and the starting drawing. Drag the flipper away and it keeps showing the light table. To return to the timeline, drop it on the timeline orb or use the switch at the top of the flipper. Closing a detached flipper removes it. The original timeline orb stays in place.

Drag a thumbnail from a floating filmstrip directly onto the light-table flipper to register it for the current drawing. Dropping the same drawing again keeps its opacity and placement. **Add neighbors** registers surrounding drawings. The two buttons beside the light-table orb open **Align inbetween** and **Transform refs**.

Tap **Auto-select line color**, sweep across an editable line and lift the pen. This selects the matching plane and restores the previous tool. Hidden groups and lines hidden by a layer mask do not participate. Choosing a swatch changes only the drawing color. The motion-check orb starts and stops playback. To resize an open compact panel, drag the corner grip.

## Drawing and color

Start a stroke on the grey area and continue onto the paper. Crossing the edge twice in one stroke still takes one undo. A bucket fill or a colour sample needs a point on the paper.

Choose **View > Camera frames, crop guides and peg holes** to show or hide the paper guides together. The origin frame carries a central round hole and two slots. The crop follows the paper margins. A saved camera frame keeps its position, angle, scale and safe area. These guides follow the canvas view and stay out of the drawing and playback.

In a selection tool's properties, **Vector lines** controls which parts of a drawing or correction line are selected. **Only parts inside** cuts at the selection boundary. **Whole lines that touch** includes a crossing line from end to end. **Fully enclosed lines** excludes it. Switch modes after drawing a marquee or lasso to see the highlighted lines change without redrawing the selection. Move, transform, copy, cut and delete use that choice. Deleting ink on a translucent correction layer preserves the paper colour and opacity.

**Ctrl + V** pastes onto a new plane when copying one vector drawing plane to a compatible layer. Other artwork goes onto new layers. **Ctrl + Shift + V** pastes directly onto the active plane. Pasting onto a fixed-color drawing plane uses the destination ink. Each paste takes one undo. The factory Apple profile also accepts Command in place of Ctrl.

Use `[` and `]` to step through brush sizes. A material brush in pixels starts at 0.5 and uses a reversible sequence such as 10, 12, 15, 18, 20. Native pixel tools use whole pixels. Tools set in millimetres keep their physical increments.

The layer panel selects a plane. Use its eye icon to change visibility. Double-click a fixed-color line plane to choose a color directly or apply the current drawing color. Undo restores the prior color. A frame guide at 2.1 carries no paint surface. Use **New raster layer** to add one. Drawing with a compatible material pen on a vector plane keeps that plane selected. View mirroring, zoom and light-table placement leave the drawing unchanged.

Use **New plane** to add a trace color, including yellow, cyan or a custom swatch. Saving a swatch adds a choice for the next plane. Drag rows to reorder layers, or drag planes inside their layer. **Apply to shadow** creates the first boundary from visible drawing lines. With synchronisation on, completing a vector stroke refreshes the unlocked boundary in the background. Existing paint remains separate.

In **Display**, choose **Raw pixels** to check individual line pixels. **Anti-aliasing** softens the editing preview without changing the drawing, playback or final output. Glass controls are below the preview.

Use the shared pen group to choose native line work or a material subtool. In **Brush manager**, edit a preset or register it under a new name. See [Brush geometry](brush-geometry.md) for editable lines and texture attachments. Keep the adjacent `.ink.msgpack` when copying a drawing outside a STAR archive. A plain DGA reader can use the paths and widths. Also export PNG to share the rendered ink.

Choose **Brush manager > Import brush** to open an SUT file or a STAR brush library. You can also drop several SUT files at once. Turn off **SUT · Multiply to Normal** before importing if the subtool needs its original Multiply mode.

Under **Pen pressure**, draw with varying force and adjust the response curve. **Tilt calibration** adjusts the amount of tilt while preserving its direction. A physical brush size uses the paper resolution. Changes to a preset affect subsequent strokes. In the selection tools, Delete or Command + Backspace clears the selected area and cuts editable vector lines at the boundary. Erase to intersection removes a whole line if it cannot find a usable intersection.

### Edit a tool or make a copy

Open the **Sub Tool** panel to browse a toolbox. Each panel can follow the current tool or stay pinned to a particular toolbox. Drag a subtool onto another toolbox or tool to move it. Hold Option or Alt while dragging to copy it. Moving an enclosed fill into the pen toolbox keeps its fill behaviour. The compact orb uses the same order.

Use the panel controls to create, import, duplicate, rename or remove a subtool. The wrench opens **Sub Tool Detail**. Choose the input gesture and output family, then the operation within the family. For an enclosed fill, adjust the target colours, gap, reference layers and ink in that tool. Use the visibility control beside a setting to show it in **Tool properties**. Each subtool keeps its own set of visible controls.

Open **Edit > Tool input and output** or the gear beside the subtool name. On iPad, tap the canvas with four fingers and choose **Tool setup**. Search by name or select a group. The dialog can edit a tool even when its output cannot be used on the current plane. **OK** applies changes immediately. **Cancel** discards changes and copies made in the dialog.

Choose an existing subtool in **Tool properties**. **Input** controls the gesture and **Output** selects the operation. For example, choose a pen and change its input to **Ellipse** to draw the outline with that pen. Change its output to a selection to select the interior. Revisit the pen output to restore its settings. **Restore original input and output** returns to the registered combination. The original shortcut and group stay attached to the subtool. A new copy resets to the combination it had at registration. Give the copy its own shortcut in **Tools**.

Edits in **Tool properties** take effect on the next stroke. After you stop adjusting the controls, STAR saves these changes in the background. It also finishes pending settings writes when the app enters the background or quits normally.

Choose **Brush drawing** as the output of a different tool to bind a specific material brush. Changing its local size leaves the material preset intact. Use the name field and registration button in the processing options to create a separate subtool. You can import supported SUT tools here, including fill, selection, shapes, erasers and rulers. A tool with an unsupported operation can be declined even if its database opens.

To turn a copy of the hand tool into a drawing scrubber, register a copy first. Choose **Scrub drawings** and **Drag vertically**. Set the drag distance per step and reverse the direction if needed. **Scrub frames** visits each frame, including holds. A drawing scrubber advances by exposure change. Both stop at the release position. For a spring return, use the compact flipper.

Choose **Pick displayed colour** to sample the canvas, or **Pick from active layer** to exclude the other layers. With a point, set the sample diameter. With a box or ellipse, draw the region and release to take its average. Transparent pixels have no weight when sampling the active layer. Switching drawings or choosing another color discards a pending sample.

Select **Pick from filtered layers** to exclude draft, locked, text or paper layers. The result comes from the remaining layers of the active drawing. Use **Pick displayed colour** to include visible reference drawings.

The eraser's **Erase through layers** switch is independent of the vector cutting method. Choose all visible editable planes in the current layer, the nearest enclosing group including its subgroups, or the whole drawing. Group scope on an ungrouped layer affects that layer only. Hidden layers, locked content and alpha locks stay protected. On vectors, choose touched portions, whole lines or up to intersections. Referring to other layers for crossings does not make those layers writable. A combined erase undoes in one step.

Choose **Raster tip** for a round or material tip. Pick a texture from fine grain, rough grain, canvas weave or a loaded brush. Adjust density, scale, angle, pressure and per-stamp application in the texture controls. Raster erasers remove only the touched pixels. Choosing **Basic round** clears the texture on this preset. The brush manager's texture page can also add paper to a brush that came without one.

Changing size with **[**, **]**, a size modifier, a slider or the inner orb arc shows the nib outline at the pointer. Away from the drawing surface, the preview uses the last canvas position. A multi-tip brush uses a stable first tip. This overlay does not affect the drawing or consume a random stamp.

An imported SUT eraser appears in the eraser group. Choose it there and open **Brush manager** to adjust its tip. The pen and eraser groups remember their most recent selection separately, including when switching with an Apple Pencil double tap. A drawing brush set to an erasing blend mode stays in its drawing group.

### Place points without a keyboard

Choose **Polyline**, **Quadratic curve** or **Cubic Bézier** as the input on a compatible pen, ruler, figure or region tool. Leave **Place points** on for separate contacts. Turn it off to draw in one drag. A copy remembers this choice when you register it.

| Input | On the canvas |
| --- | --- |
| Polyline | Tap to add vertices. Double-tap the last point or tap **Finish path** to leave the line open. Tap the first point or **Close** to join the ends. A selection or fill needs at least three vertices. |
| Quadratic curve | Place the two ends, or drag from one end to the other. Drag once more to move the control and release to apply. |
| Cubic Bézier | Place the ends first. Place the control near the start and then the control near the end. The last release applies the path. |

Tap **Back** to remove one point. **Cancel** discards the pending path without changing drawing history. After you commit the path, undo removes the whole edit. The default keys are Return to finish and Backspace to remove a point. To change them or assign a key to close the path, open **Keyboard shortcuts** and find **Placing points**.

The available gestures depend on the output. **Center to rim** makes a circular ruler from a radius. **Drag to set text height** places text at the top left of the drawn box and converts its height to points at the page resolution. A rectangular or elliptical layer pick selects the top visible plane with paint in the region. **Pick on release** lets you aim a node deletion before lifting the pen. On the light table, choosing a horizontal or vertical drag restricts translation and keeps the ring available for rotation and scaling.

### Move the grid or screen tone

**Move grid** shows a guide over the drawing. Drag the origin, set the main spacing in millimeters and choose the number of divisions. Use **Reset** to return the origin to the top left. The guide belongs to the open drawing session and does not appear in exports.

In **Layers**, use the grid icon beside the tint control to enable **Screen tone**. Tap **Move tone pattern** below it. Choose dots, lines, diamonds or crosses. Frequency uses lines per inch at the drawing resolution. Density can be fixed or depend on the Lab lightness or opacity of the source. Dragging moves the pattern while the image and mask stay in place. Large pages preview the area near the pointer during dragging and update the full result on release.

### Arrange text on a circle

In the text group, select **Circular text**. Drag out a radius from the center, draw a bounding box or tap to enter the radius. Set the direction, start angle and arc length. Only the part of the first line that fits the arc is visible. **Space evenly** distributes any remaining space between characters.

On an editable text layer, drag the cross to move the center, the square to resize the circle and the blue dots to set the ends. Drag the orange dot along the circle to rotate the layout. Move it inside to reverse the direction. Use the text editor to change the words or turn off the circular layout. Rasterizing the text removes these controls.

Use STAR 0.5.40 or later to exchange editable circular text and tone patterns. Keep the ink attachment with the drawing, or send the STAR archive. Ordinary CEL or DGA text keeps its original characters. A reader without these effects may show straight text or the original colors.

### Edit a vector line

Choose a control point subtool on an editable vector plane. Tap a span to add a point or split a line. Drag an endpoint to move it. Use an interior node to remove a point or change the corner. **Adjust point width** and **Adjust point opacity** use a horizontal drag starting on a node. Each release makes one undoable edit. Keep the ink attachment when sharing a line with varying opacity.

The connection, width, smoothing and pinch tools keep separate settings in each copy. Use **Pair nearby endpoints** when a single sweep should connect several pairs. You can simplify after connecting. With pinch enabled, the radius is measured along the line. The pressure option varies the affected length.

After erasing the middle of a material stroke, cover both cut ends with **Connect lines**. Set the gap large enough to reach both ends. The surviving parts keep their pressure and tilt information. Keep the brush attachment with the DGA when moving it to another STAR installation. The DGA also contains the editable native curves.

### Gradients and boundary colors

On a color raster, drag a line to place the gradient. Select a stop below the gradient bar, drag to move it, or tap a gap to insert the current drawing color. Each stop can follow the main color, follow the sub color or keep a fixed color. The graph controls how that stop blends with its right neighbor. **New raster layer** paints the result above the active layer. Undo removes the new layer in the same step. The result contains pixels and the tool keeps its editable stops.

For a freeform gradient, draw two differently colored boundaries without antialiasing and tap between them. Choose how black and transparency participate. The tool uses the two colors with the most boundary pixels in each connected region. To ignore the black outline, set **Black boundary** to **Boundary only**. A short stroke of a third color can be excluded by the two-color limit.

### Underpaint enclosed artwork

1. Work on an editable color raster below the line art. In **Layers**, check just the trace planes to use as boundaries, or check a whole layer or folder to include its eligible planes.
2. Choose **Fill area > Enclose and underpaint · checked layers**. This preset excludes the editing layer, locked layers and paper. Turn off the locked-layer exclusion to trace a locked drawing.
3. Draw around the intended silhouette. The lasso includes the line art and enclosed transparent holes. A gap open to the outside can leave the interior unfilled. Reduce **Close gap** if adjoining spaces merge. Change the target color category to handle a white background differently.
4. For **Enclose and erase**, mark the source as a reference layer. Erasing affects the active raster. To use the same checked layers for both operations, change the reference source.

**Close gap** also handles staggered line ends. Check the opening at drawing resolution. The checked-layer preset starts at 20 pixels. If a thin air channel fills in, reduce the gap or compare the result with **Fill narrow passages** off. A small blank entirely enclosed by real ink remains part of the silhouette.

### Layers, masks and liquify

The layer label colors the row. A fixed-color trace plane starts with its line color as the label. **Monochrome layer color** uses CIELAB lightness (L\*, D50) after combining all visible planes. Black maps to the chosen tint and white stays white. It preserves opacity and the original plane colors. Turn it off to see the original colors again. The reference, draft, layer lock and transparency lock controls are independent. A draft stays available while drawing and is omitted from a motion check. Hover over the blending mode or label and turn the mouse wheel, or swipe the closed selector with a finger or pen. Open the list to choose directly.

The toolbar stays above the scrolling rows. Collapse a folder or a vector layer to hide its children. A single ordinary raster plane shares its layer row. Open the row settings to rename a layer. Use **New empty folder** and drag items into it, or group adjacent unlocked layers and folders at the same level. Dragging with Option or Alt copies a supported item. **Pass through** lets the members blend with artwork below the folder. A different blend mode combines the members first. **Merge down** produces a raster. **Transfer** also keeps an empty upper layer.

New raster and vector correction layers cycle through cyan, pink and yellow paper at 50% opacity. The paper is part of the correction layer.

Creating a mask uses the current selection, or reveals the entire layer if there is no selection. With **Edit mask** active, paint to reveal and erase to hide. Tap it again to return to the artwork. You can disable, invert, replace or remove the mask. Check the command label before applying it. **Apply mask and rasterize** converts the result to raster pixels. Save the drawing with its attachment to retain editable layer settings.

Choose **Mask from drawing, layer or folder** and select another drawing in the cut, a layer or a folder in this drawing. Use alpha, Lab lightness or one RGB channel. The lightness mask uses D50 L\* divided by 100. Lightness and RGB include the source alpha once. **Invert** reverses the resulting coverage. **Live link** follows edits to the source. Turn it off for a snapshot, or choose **Bake mask** later to keep the current coverage as an editable mask. If the source goes missing, STAR keeps the last result.

Check a mixture of folders, layers and individual vector planes to edit them together. To leave a black line alone, check only the colour planes in its layer. **Liquify** and **Free transform** offer **Inside selection** and **Entire canvas**. The latter ignores the selection boundary for this operation. To let selection commands such as delete, copy and cut use the whole drawing whenever there is no selection, set **Settings > Workspace > Without a selection > Entire canvas**. This preference is off by default.

For **Liquify**, choose the editing plane, the current layer, selected layers or all visible unlocked layers. Check layers before using the selected scope. Drag to push, expand, pinch, move sideways or twirl. Vector detail controls how closely new quadratic spans fit the deformation. Start at 1/16 px for fine lines. The coarser settings usually generate fewer spans. Raster and vector changes made in one gesture undo together. The automatic backend chooses between CPU and GPU sampling when both are available.

### Calibrate a tablet and check latency

Open **Brushes > Pen pressure** or **Tilt calibration** in preferences. **Auto-switch** follows the tablet over the test pad. Plugging in a device while the panel is open refreshes the list. Choosing an entry manually locks the selection until you re-enable automatic switching. **Apply** saves the edited curves and side-button choices from the current visit. **Cancel** discards the edits. A recognised model uses its own response, then a vendor curve if present, then the generic curve. The device list and the availability of a driver version depend on the operating system.

Test the pen end and side buttons over the pad. **Eraser · Driver setting** honours the reported eraser. A driver that sends a bare side button can use the hold options. Press it before touching down to erase for that contact. A side button mapped to a keyboard key by the driver follows the keyboard binding. A dash beside barrel rotation indicates that the event supplied no usable rotation information.

Switching between visible, unlocked vector drawing layers reuses coverage tiles for the current drawing in both antialiased and pixel views. The line index follows the selected layer. Showing a hidden layer changes the composite and requires a new preview. These edit buffers belong to the active drawing.

To compare latency, draw twice with pen stabilization off and twice at your usual level on the same canvas. Use **Brushes > Input details > Export CSV**. Each row reports one contact, newest first. The first-ink interval starts at press dispatch. Packet-to-submit timing starts at enqueue and ends at the corresponding canvas submission. The screen scanout and any driver activity before the native event are outside that interval. Stage maxima can occur on different frames. The CSV omits file paths, pen positions and pressure samples.

Use **Color chart** to edit swatches or import an RCC or CCF. Use the batch panel to choose drawings in the active project and review the computed changes before applying them. If a drawing changed while the job was running, preview again. In page settings choose paper and scale for the drawing or Xsheet. Printing uses the system dialog on Apple platforms and Windows. The Unix print path opens the exported PDF in a viewer.

Color sliders support HSV, HSL, RGB, Lab and CMYK. Changing a view's model preserves the active color. Lab uses D50. With a supported CMYK proof profile, the CMYK sliders use its transform. Without one they show a mathematical estimate, unsuitable for press approval.

**Color profiles & preview** assigns RGB working data and optionally simulates a proof profile. macOS uses ColorSync and the current display profile, with a separate transform for UI controls. Windows and Linux target sRGB and can use Little CMS when linked. Choose an intent, black-point compensation and preview state. Session preview is temporary. **Save with project** stores the ICC bytes and options in the project metadata. PNG export embeds the saved working profile when present. Proof colors stay out of native drawing pixels.

Choose the control-point inspector and click a span on the visible drawing plane. Blue circles mark endpoints, the orange square marks a quadratic control and the purple ring marks a selected variable-width key. Use the tool property arrows to step through lines, spans and keys. The inset fits the centerline and its controls independently of page zoom so short spans stay legible. Coordinates are in sixteenths of a pixel from the layer origin. The panel shows the raw half-width bits and multiplies the base width by the key scale to display local width. Inspection works on visible locked planes, leaves history unchanged and keeps the markers out of PNG and DGA output.

### Correct lines and transform a selection

**Connect lines**, **Smooth line** and **Line width** accept a freehand brush, rectangle, polygon or lasso in **Tool properties**. Brush pressure changes the covered width. View synchronisation holds the on-screen diameter constant. To finish a polygon, tap the first vertex, double-click, press Return or use the confirmation button on the canvas. Between vertices, Escape or a secondary click removes the last point.

| Tool | Controls |
| --- | --- |
| Connect lines | Cover the two ends. Set gap and connector width, or gather the ends to one point. Adjust the reach of width blending and optionally smooth the result. |
| Smooth line | Set strength, corner smoothing and whether to process the entire line. This edits an existing stroke independently of pen stabilization. |
| Line width | Add or subtract a width, multiply or reduce by a factor, or set the target width. The whole-line option extends an edit beyond the selected section. |
| Push line | Set the grab radius and strength. Fix both ends, fix the far end or free the ends. Moving the entire line disables the strength control. |

The DGA eraser can cut the touched area, delete a stroke or trim to intersections. A lost focus cancels the active gesture. **Batch edit lines** applies the selected width, smoothing or color operation to a group of drawings. Use **File > Export finished cut** to create a separate delivery with per-track images such as Targa and a CoreRETAS sheet.

Choose **Edit** beside a drawing category. **Drawing** shows the source on the left. **Output preview** on the right updates as you change the drawing method, line width, exported layers or main ink. Motion checks, drawing previews and finished images use each drawing plane's color. A main ink override applies only to the output.

Scroll or pinch over either image to zoom about that point. Drag to pan both views together. The slider runs from 50% to 3200% relative to the fitted page, doubling the zoom every sixth of its length. Double-click either image or use the fit control to return to the whole page. At high zoom you can inspect the delivered raster pixels. Plain vector pages redraw the visible region at display resolution.

In **Free transform**, all eight handles scale uniformly. Hold Command on Apple platforms or Ctrl on Windows to move a corner for perspective or move a whole edge by its midpoint. Keep the quadrilateral convex. The blue handle rotates the artwork. The orange handle adjusts the frame orientation. Drag the cross to move the pivot independently. Option or Alt adjusts only the frame. The on-screen controls also work without a keyboard.

Set these keys under **Key mapping**. A handle or rim has priority when hit. Elsewhere a configured temporary action still works. Panning leaves the transformation open. An editing gesture on transformed artwork commits the transformation first, so the two edits can be undone separately.

Saving a drawing captures a revision for background encoding. If another stroke arrived during the write, save the new version too. A file changed outside the editor requires a separate destination. **Export PNG** uses the [standard image output](native-image-output-contract.md) at 32 bits per pixel. It excludes selection, shadow guides, the light table and UI effects. A visible correction layer can supply the background color. The output keeps the source editable and its saved state unchanged. Choose a new filename.

**Settings > Workspace > DGA minimum width** affects the previews embedded in a DGA save. Automatic mode reads the original full-page tag, then checks the original drawing before edits. It renders with the minimum width off. If the decoded pixels differ, it tries the native minimum. The second choice requires equality for every embedded image. The default remains off when both settings work, when neither works or when there is no usable preview. The first save performs this work on its background thread. Further saves reuse that drawing’s setting. Choosing an explicit value skips the comparison. This preference changes neither editable widths nor PNG output.

## Exposure formats and production

The native working format is SXF. Use **Undo sheet** and **Redo sheet** for exposure history. Saving or exporting a drawing does not save the sheet.

| Format | Supported behavior | Boundary |
| --- | --- | --- |
| SXF | Both banks, labels, holds, blank and inbetween symbols. Preserve native sections during exposure edits. | A cell stores at most eight encoded bytes. Choose the correct code page. |
| [XDTS](https://www.celsys.com/en/xdts/) | Direct open projects the selected table into both banks. **Import XDTS** updates only the selected bank. Standard export reuses that bank's template when available, including other tables, camera, dialogue and marks. | Bank import requires matching duration, ordered track names and an explicit exposure field. **Export fresh XDTS** writes one fresh version 10 table. Native audio and drawing assets stay outside it. |
| ATS v1 | Open `.ats.json` explicitly, associate a same-stem sidecar next to a sheet or choose **Link ATS**. **Drawing assignments** filters by track, person, role or status. It counts unique drawings, supports batch assignment and completion, and can save the ATS or a copy. | An assignment copy retains the source timing. Save current exposure edits separately as SXF. An incompatible sidecar leaves the native sheet usable. ATS references to other projects are not opened. |

XDTS uses zero-based table selection and a default playback rate of 24 fps for a new sheet. Studio projects imported timing into the native range of up to 100 tracks and 6,000 frames. A shorter-than-four-frame source opens with blank padding. Export through the template preserves the original duration. Choose an independent export after editing the padding. Ambiguous tracks, duplicate JSON keys and unsupported combinations of native marks reject the conversion. Studio preserves supported JSON field values. Integer tokens must fit a signed or unsigned 64-bit field. Decimal and exponent tokens use binary64. Spacing and the lexical form of numbers can change.

## Light table and review

The upper light-table list belongs to the active drawing. It includes references that follow the sheet. The lower list is shared across drawings. Choose one reference or all and drag horizontally over the opacity value. Use the registration controls for neighboring drawings and the settings for initial opacity, falloff and how to handle existing references. Extra onion-skin slots are available on the timeline.

Drag thumbnails to reorder references or move them between the drawing and shared sections. Check the rows to transform together. The eye controls visibility independently. **Multiply light-table references** is on by default.

Select a reference and choose **Mono** or **Halftone** in the expanded toolbar. Click the colour chip beside the mode to preview a tint with the wheel, sliders, swatches or a six-digit RGB value. **OK** applies it to that reference. **Cancel** restores the previous view. Returning to full colour keeps the chosen tint for the next switch. The drawing colour and other references stay unchanged.

Turn on **Show all** in the panel or flipper to keep other references visible while flipping, including number-key paging. The drawing at the front is displayed at 100%. The starting drawing joins the other references in the background. Each reference keeps its own tint and opacity. Turn the option off for one drawing at a time. With numeric paging enabled in **Key mapping**, the first number selects the starting drawing and the rest select references.

Save the project to retain the light table, reference transforms, onion-skin colors and registered offsets with the sheet. Personal panel arrangements and gesture choices stay in application settings.

Select **Move, rotate and scale light table** in the toolbar or press **L**. Drag inside the small frame to translate the checked references. Drag the circle to rotate, or hold Command or Ctrl while dragging the circle to scale. The eight handles also scale uniformly. Drag the centre cross to reposition the frame and pivot together. Option or Alt moves the frame alone. The expanded reference row shows each drawing's actual X, Y, angle and scale while you drag. Release to keep the placement. Closing the controls, pressing Escape or switching tools preserves completed drags. A cancelled pointer restores the start of that drag. The tool preserves the proportions of each reference and leaves the drawing unchanged.

Follow-original uses the current exposure and the original binding recorded for it. When a manual ATS path refers to a moved cut, STAR looks for an unambiguous match among the loaded drawings. Verify missing or ambiguous links before aligning.

With **Set opacity automatically** enabled, a newly followed key uses the initial percentage for each drawing. A manually adjusted follow row keeps its own opacity when you switch drawings or restore the session. The table-wide percentage still applies. Registering previous and next drawings uses the falloff for each successive distance.

For rotation and scale alignment, choose two references when the table contains more than two. The default uses their current placement. Enable **Four-point alignment** to mark two corresponding landmarks on each drawing, preview the interpolated placement and apply it to the references.

In **Settings > Light table**, enable **Apply 1/2 without choosing a ratio** to place the two references halfway between their current positions. Four-point alignment still requires the four landmarks and applies the midpoint after the last one. With the option off, edit **Inbetween ratios** to add, replace, delete or reorder fractions. The first three appear as shortcuts where space permits. The complete list is in the dropdown. For example, adding `2/6` selects an existing `1/3`. The list accepts up to 64 distinct values from 0 through 1, with denominators from 1 to 10,000.

**Light table > Pin file** attaches a read-only CEL or DGA snapshot. For a shared folder, use a path already mounted on the computer. On focus return and **Check now**, a background task compares the external bytes with the last version seen. **Update** replaces the pinned version explicitly. An unreadable or invalid replacement leaves the prior version available. File version numbers describe this editing session.

[ReviewBoard](../include/retas/studio/review.hpp) implements concurrent proposals, per-asset grants and explicit review in memory. A submission retains its base version. Publishing requires review against the current head. A diverged branch needs an explicit replacement decision. This API expects a caller to supply authenticated principals. It does not provide a network listener, authentication service, persistent repository or a distributed writer lock.

## Preferences and command-line options

In **Settings > Display**, choose a **Background image** and adjust its opacity. STAR scales and crops the image around its center to fill the workspace. Use the trash button beside the picker to clear it. **Save settings** stores a local PNG copy with a maximum long edge of 4,096 pixels. The original image stays in place.

**Xsheet color** follows the application theme by default. Choose **Light**, **Dark** or **Custom color** to set the grid independently. For a custom paper color, use a swatch, the RGB sliders or a value such as `#DFF5EA`. The main sheet and sub views share this choice. Scans, artwork and exports keep their original colors. Choose **This session** to try either setting until you quit.

**Settings > Performance** sets separate memory limits for film and motion sources, composited exposures and thumbnails across open projects. Set a value to zero for automatic sizing. Automatic film and exposure limits follow paper size, prefetch distance and frame rate. A manually entered limit takes precedence. Configure the disk cache directory here. During motion playback, a missing disk image triggers a render of that exposure alone. The previous picture stays visible while the replacement is prepared. The default Mac cache is `~/Library/Caches/STAR`.

**GPU playback compositing** applies to newly prepared exposures. STAR mixes layers and reduces the result on a supported GPU. It falls back to a CPU implementation if the compute pipeline is unavailable. Check the count for the latest batch in performance settings. A reused exposure requires no new dispatch.

The default full-resolution set includes the active drawing, visible references and adjacent exposures. **Entire cut** requests additional previews within the available budget. Opening a large cut can require more memory than the cache limits. Native tiles, history, active surfaces and in-flight work have separate owners. Closing a project releases its disposable previews. Unchanged disk entries can still speed up a later open.

The settings directory is `~/Library/Application Support/STAR` on macOS, `%APPDATA%\STAR` on Windows and `$XDG_CONFIG_HOME/STAR` on Linux and FreeBSD, with `~/.config/STAR` as the fallback. It holds preferences, layouts and session data.

Click **Full / Thumbs** in the status strip to see retained full images, thumbnails, pending jobs and pixel payload sizes. The full-size count includes raw preview pixels and their display RGBA buffers. Thumbnails have their own total. Documents, history, shared memory, temporary compositions and GPU textures are outside both counts. You can change residency here and persist it through **Settings > Save settings**. An explicit `--preview-bytes` takes precedence.

The **Memory** readout in the footer combines the app and available renderer process figures. It opens background tasks for the breakdown. Shared pages may contribute to both processes. On iPad the renderer runs in the app process.

**Settings > Display > Glass** applies to tool and inspector panels and overlays by default. The initial frost is 2.5 pt, index difference 0.128, caustic intensity 0 and bevel radius 16 pt. **Rim tension** controls the raised edge. A value of zero gives a round edge. **Daylight spectrum** samples the white component at 3, 5 or 15 bands. Use **Fast** for fewer samples, **Balanced** for a finer transition or **Realistic** to separate narrow highlights. Set the index difference to zero to turn off dispersion. Glass affects only the interface. **This session** keeps changes in memory. **Save settings** writes them to the local settings file.

### Desktop command line

Run the desktop executable next to `retas_render_worker` and `retas_extension_host`. Windows uses `.exe` suffixes. The macOS app contains all three. Launching without a path opens the home screen. With session restoration enabled, use **Continue last work** there.

```sh
build/studio/STAR --demo
build/studio/STAR "/path/to/cut" --vertical --light
build/studio/STAR "/path/to/cut.xdts" --table 0
build/studio/STAR --demo --plugins build/studio/sdk/examples/plugins --enable-plugin studio.sample.guides
```

| Option | Effect |
| --- | --- |
| `--compact`, `--language zh-Hans`, `--input path` | Select compact mode, an initial language (`zh-Hans`, `ja` or `en`) or an input preset. |
| `--vertical`, `--light`, `--combined` | Override the initial view or mode |
| `--inspect` | Start with inspection on supported drawing planes. Can be combined with `--demo`. |
| `--stylos-platform win32` or `--stylos-platform mac-i386` | Select arithmetic for the pen, vector eraser, line push and width. Defaults to Mac i386 on macOS and Win32 elsewhere. |
| `--vulkan`, `--no-vsync` | Request Vulkan or immediate presentation when supported |
| `--threads N` | Set the worker's maximum band count. Zero uses hardware concurrency. |
| `--preview-bytes N` | Target for unpinned full-size previews together with the visible working set. Pinned images can exceed it. |
| `--code-page N`, `--table N` | Select the native text encoding, default UTF-8, or the zero-based XDTS table |
| `--history N` | Explicit undo depth per drawing and for the sheet. Zero disables recording. |
| `--settings path` | Choose the application preference file. The default uses the platform's app configuration directory. |
| `--plugins directory` | Scan a folder of extension manifests |
| `--enable-plugin id`, `--trusted-plugin id` | Enable one specified module in its own process or explicitly opt in to running it inside the editor |
| `--capture new.ppm` | Render a hidden window and read back one frame to a new PPM path |

## Check a local cut

```sh
cmake --build build/studio --target retas_cut_check
build/studio/retas_cut_check build/studio/retas_render_worker registrations "/path/to/cut"
build/studio/retas_cut_check build/studio/retas_render_worker cut "/path/to/cut"
build/studio/retas_cut_check build/studio/retas_render_worker brush "/path/to/cut"
build/studio/retas_cut_check build/studio/retas_render_worker brush "/path/to/cut" --tablet --stylos-platform mac-i386
build/studio/retas_cut_check build/studio/retas_render_worker thumbnails "/path/to/cut"
build/studio/retas_cut_check build/studio/retas_render_worker delivery "/path/to/cut"
build/studio/retas_cut_check build/studio/retas_render_worker embedded "/path/to/cut"
build/studio/retas_cut_check build/studio/retas_render_worker exchange "/path/to/cut"
build/studio/retas_cut_check build/studio/retas_render_worker images "/path/to/images"
```

`thumbnails` checks drawings and registered references in a cut. Both thumbnail-only and full-plus-thumbnail requests must match downsampling a serial full image after pixel-by-pixel display conversion.

`cut`, `brush` and `delivery` accept `--stylos-platform` and `--tablet`. The latter simulates the final tablet packet before release. The check uses remapped pressures and does not read a physical device. Put an optional code page before these flags.

`brush` adds a pressure-sensitive test stroke to an editable plane in each supported DGA. It translates the stroke by 7 pixels, sets a width of 7 pixels, erases the whole stroke and switches away and back when another drawing exists. It undoes erasure and width, redoes width, saves to a temporary directory and reopens the result. The check compares ordered endpoints, controls and width keys, verifies rendered pixels across reopening and confirms that saving preserved the eraser redo. The displacement and width are test inputs.

The optional final argument selects a native code page for cut and sheet checks. `registrations` reports each unresolved number and its first frame. `cut` compares the parallel and serial previews and exercises a visible editable DGA line plane when a second drawing is available. It checks line IDs, control points, widths and native replay color, then compares the reopened drawing and its preview. `delivery` also decodes a freshly exported PNG and compares all channels with the reopened DGA’s standard image. It needs a PNG decoder. `embedded` works on the source without editing and counts drawings with a matching saved preview. Its `minimum` count covers only drawings that needed the minimum width enabled. `exchange` checks each bank through XDTS and compares SXF fields. `images` checks decoded images recursively. The checks use temporary destinations and keep input files intact. These comparisons evaluate the rebuild. They do not run the original painting application.
