# Draw, time and deliver a cut in STAR

[中文](zh/studio.zh.md) · [Build](../README.md) · [Architecture](architecture.md) · [Extension SDK](../sdk/README.md) · [Brush geometry](brush-geometry.md) · [Workspace decisions](workspace-design.md) · [Spider and filters](spider-effects.md) · [Export](exports.md)

The same workspace contains drawing and painting tools. Choose a tool and a plane. A blocked cursor means that the target cannot accept this operation. Check the layer, group and plane visibility, locks and type before drawing. Switching panels keeps your tool selection.

## Try the application

Start at **Recent**. Open a listed cut, create a new one or use **Continue last work** to recover the saved session. A path passed on the command line opens directly. On the home screen the × on a recent item removes its listing and keeps the file.

Hover over **STAR** on the home screen to see the version number. It fades out when the pointer leaves. Click or tap the title to keep the number visible, then click or tap again to hide it. **Reduce motion** makes the change immediate.

1. Open **File > Open sample**. On iPad, tap the canvas with four fingers to show the top menu. The sample has seven drawings with an independent history for each one.
2. Draw twice on A4. Move to A5 and back, then undo. Only the second stroke on A4 should disappear. Choose **Save project** to create a working copy or use the desktop drawing inspector to save a separate DGA.
3. Open **Xsheet**, change an exposure and undo again. This time only the sheet should change. Double-click or double-tap a cell to return to its drawing. Run the motion check from the timeline or the top menu.
4. Choose **File > Export > Export project** and select the bank for XDTS. Open the new directory to check the drawing and timing together. Opening a single DGA starts a separate drawing session.

## Create, open and save

Choose **New Drawing** on Home or in **File** to start without an Xsheet. Pick a vector or raster layer. The file selector offers `.clip` and `.spider`. For an editable single image, choose Spider explicitly. To animate a CLIP still, choose **File > Add timeline** to hold the original drawing from frame 1 and keep its undo history.

Choose a screen preset for fixed pixel dimensions or a paper size for a physical drawing. You can enter px, cm, mm, in or pt. The orientation button swaps width and height. At 300 dpi, A4 measures 2480 × 3508 px. At 600 dpi it measures 4961 × 7016 px. Changing the DPI of a pixel preset keeps its pixel count.

Set the initial expression to color, gray or monochrome. Choose a blank layer, a sketch and ink pair or five animation layers. Set the paper color with a swatch, the RGB sliders or a six-digit hex value. Turn **Paper color** off to see transparency on a checkerboard. CLIP and Spider store paper settings. DGA and CEL store a custom tint as a locked bottom layer. Choose an RGB ICC profile for the document if needed.

Enter a preset name and choose **Register** to reuse the setup. The arrow pointing into the tray imports a STAR paper preset from JSON. The outward arrow exports a preset. Importing a duplicate name adds a numbered copy. To delete a saved preset, select it and confirm removal.

**New cut** sets the cut name, scene and cut numbers, paper size in pixels, resolution, frame rate, duration, track count and initial exposure spacing. Choose a bank and the number of **Cels to create**. STAR remembers the track count after a successful creation. Choose a project folder, `.zip`, `.star` or `.clip` next to the cut name.

Enter **0** to start with empty animation tracks. The cut keeps the paper size and resolution. In **Sheet edit**, right-click the desired track and frame and choose **New drawing here**. A template's fixed artwork stays exposed.

With a positive count, the first cel starts on track A at frame 1 by default. Five drawings on twos start at frames 1, 3, 5, 7 and 9. The last holds to the end. Use a blank mark to end its exposure earlier.

Choose **Edit tracks** to add folders, cameras and drawing tracks. Select a folder before adding a child. Rename an item, reorder siblings or choose **Move to folder** to change its parent. Removing a folder keeps its tracks. If two folders contain a track named A, use the full path under **Exposure track** to choose where the new cels go.

Choose **From CLIP** to start with the structure of a file’s active timeline. STAR keeps folders, paper, frame guides and fixed artwork, including a solid backing cel held throughout the cut. It discards the original animation drawings and exposure keys. The new cut uses the cel count and hold length you enter. Keep the original paper size and DPI when the preset includes fixed artwork. A still CLIP provides folders and paper for a new empty animation track.

Choose **Apply** to use the layout for this cut. **Save preset** makes it available below the name field when creating another cut. Change its name before saving to make a copy. The outward arrow exports a `.starcut` file. The inward arrow imports one. The file includes the fixed artwork so it also works on another computer.

For **Sec + frames**, enter whole seconds and the remaining frames. At 24 fps, 7 seconds plus 12 frames gives 180 frames. Switching back to a frame count preserves the duration. The same choice is available when adding a timeline.

Use **Animation Paper Settings** when creating a cut or from **Edit** to set the base frame, drawing frame, anchor, offset, four outer margins and the action safe frame. The preview shows their positions on the sheet. STAR reads and writes these settings in the CLIP canvas records.

Choose **Edit > Change Canvas Size** for one drawing or **Resize All Cels** for the editable cels in a cut. Drag an edge or corner, drag inside the boundary to move it, or type dimensions and choose a fixed anchor. Hold Space and drag to pan. Press Enter to apply or Escape to cancel. The commands have no default shortcuts. Cels in one CLIP share a canvas. Resizing changes the boundary without scaling the drawing. On editable native layers, expanding the boundary can reveal content beyond the edge.

Open a JPEG, PNG or TIFF to draw directly on the RGB layer. **Save** preserves the source and uses a companion Spider document. For example, editing `Cover.JPG` can produce `Cover.spider`. An unrelated same-name file is protected. When a scan is registered on a sheet, the project binds its exposures to the editable companion without changing the drawing number. Keep the metadata and both files together.

For a supported RGB PSD or PSB, **Save** updates the original file with its pixel layers, groups, visibility, opacity, clipping and masks. Pixels outside the paper and layer transparency locks are preserved. When STAR must simplify Photoshop effects on import, it warns you and redirects edits to a separate working file. Choose **File > New from clipboard** to put the copied image above a locked white paper layer at the copied size.

Drop an external image or CLIP on the main canvas to open it. Drop it on **Layers** to insert the composite as an editable raster layer, or on the **Light table** to register it as a reference. Dragging from the gallery or filmstrip offers the light-table stack on the canvas.

Use **Insert image layer** in Layers, **Open image** in the gallery or **Choose image** under Background image to open a source picker. On mobile, choose **Photos** or **Files**. A **Folder** button appears when the target accepts directories. You can also drag onto the picker itself. The blue area turns solid when the pointer is inside. A background accepts one image. Dropping several files there leaves the current background intact.

On the desktop, open a `.star` or `.zip` project, a cut folder, a root MN6 file or its SXF. Opening a particular sheet selects it when a folder contains several sheets. STAR skips links, hidden directories and nested cuts. Registered artwork can have a leading dot, as in `BG/.bg.jpg` or `Layout/.lo.jpg`. A directly selected CEL or DGA opens on its own. When you edit a registered scan, saving the project keeps the original image and writes an editable CLIP beside it. The project metadata links the CLIP to the same cel, including holds on other timelines. Keep the metadata and both files together. Scanned Xsheets stay separate from the artwork. The filmstrip uses CF06 positions and the exposure resolver uses registered numbers before file-name inference.

Open a `.clip` from **File** to edit a still or a set of animation timelines. STAR follows the saved timeline order and resolves each cel by name within its animation folder. If the saved selection is a group, STAR looks for a visible animation track in that group. A held exposure reuses the same drawing. A blank clears that track while other visible tracks and footage continue. Light table snapshots and movie posters do not appear as extra drawings.

Use **File > Add timeline** or the plus sign in the timeline header to start animating a CLIP still. STAR exposes the original drawing on frame 1. When opening an animation template, STAR reads clipping layers together with the native timeline. A clipped layer keeps the alpha of its base.

Each drawing layer in a CSP cel appears separately in the layer panel, in the original stacking order. For example, you can hide the red layer while leaving the blue one visible. Different line colors within a single vector layer can still occupy separate planes of that layer.

When you save a Stylos drawing as CLIP, STAR writes each trace plane and main line of a multi-plane drawing layer to a separate CSP layer. You can hide, recolor or edit a single plane there. A CSP vector layer with several stroke colors keeps its identity when you save it back.

Choose **File > Add timeline** again to try different timing with the same artwork. Give the new timeline a name, duration and frame rate. Choose **Blank timeline** or **Copy current exposures**. A shorter copy drops exposures beyond its end. Switch using the timeline or Xsheet selector, or **File > Timeline**. Changes to a drawing appear on every timeline that uses it. Each timeline keeps separate exposures, draft tracks, locks, cursor and sheet undo history.

| Operation | Destination and effect |
| --- | --- |
| Save project | Updates the open project. In a native directory, `.star` or `.zip`, the selected Xsheet is the root SXF. The project metadata contains the additional sheets. Keep the metadata with the cut. |
| Save current drawing | After the first project save, writes the active CEL or DGA. A new unplaced drawing in a working cut uses the project save flow. Save As needs a new file. |
| Save as Spider | Stores the active standalone drawing, layers, groups, masks, profiles, time and filter graphs in `.spider`. In a cut the command exports one drawing without changing the working file. |
| Save sheet | Writes the active sheet to SXF. A separate SXF contains one timeline. |
| Export project | Creates a native directory, `.star`, `.zip` or `.clip` copy. A directory includes XDTS for the chosen bank. The copy captures edits at the start of export. |
| Save As CLIP | Creates a working `.clip` and directs subsequent saves there. Saves CSP layers and timelines, carries editable STAR overrides and keeps supported embedded media and linked paths from the original CLIP timelines. |
| Export > CLIP | Renders filters into raster layers on an independent copy. This copy omits reference media and their external paths. |
| Export > Single image | Choose format, content, profile, crop, resampling, alpha and compression. [Export targets](exports.md) covers stills, scenes, video, image sequences and timing. |

Use **Save** to update the open CLIP. STAR matches each drawing to its original CSP layer even when several cels use the same layer name. Saving keeps the paper color and its stored visibility, timelines, supported reference media and light tables. A document created without paper stays transparent. An external change stops an ordinary save so you can review it first.

The **Layers** panel shows nested CLIP folders and their color labels. A red cross identifies a disabled mask. Shift-click the mask thumbnail to toggle it without changing your selection. STAR saves color pixels and mask coverage separately. Editing only masks, labels or folders retains a native gradient fill. Painting over the fill saves the edited surface as a raster layer.

Eligible vector layers use CSP’s native stroke records. Export rasterizes layers with filters. A saved CLIP contains no second copy of the drawing in STAR format. STAR keeps unchanged stroke records and writes edited geometry, pressure response, opacity and the angle selected by the brush. A stylus direction brush uses the angle for tilt direction. A barrel rotation brush uses it for rotation around the pen axis.

Read **Drawing time** in the title or **Background tasks**. The counter belongs to the project, so switching cels keeps the same total. STAR skips playback, loss of focus and gaps longer than one minute. Saving a RETAS folder, `.zip` or `.star` stores the elapsed milliseconds in the project metadata. Keep that file with the cut. CLIP uses its native canvas record and Spider stores the counter with the drawing.

On a plain raster layer, each pixel keeps its own color and alpha. Layer opacity stays editable separately. Editing one part of a layer and saving preserves translucent edges elsewhere on the layer.

For further work on a single drawing, keep a Spider file or a supported layered source. Use **Export** to give other applications pixels with filters applied. Keep a STAR project for project-wide media, scanned sheets, assignments, STAR-specific brush settings and timing symbols.

When reopening a recent project, check the save location before drawing. A folder and a ZIP with the same name are independent. Saving an open ZIP updates that archive. Saving an extracted cut updates the directory. Wait for the write to finish before sending the archive or compressing the folder.

In **Settings > Saving > Save interval**, choose a preset, type a positive whole number of seconds or choose **Save after every edit**. The default is one minute. If a write is already running, pending edits share the next save. Undo still steps through individual edits. Under the default write-back policy, named drawings and sheets go to their project. Unsaved work gets a local recovery copy. A save requested while drawing includes the stroke when you lift the pen. Finish any open multi-point shape to commit it.

If **Could not replace file** appears, check the target and error. Release a lock and retry, choose **Save local backup** to keep a copy on this device, or **Save to a different file** to continue elsewhere. A local backup leaves the working path unchanged. On iPad, **Allow access to the original folder and retry** lets you grant access to the folder that contains the document. See **Background tasks** for the result.

Choose **Force replacement** only when the current work should take the place of the disk version. Confirm the filename first. Replacement can discard outside edits and CSP content that STAR cannot re-encode. STAR prepares the replacement before publishing it. Storage space, provider permissions and concurrent changes can still prevent publication. Keep the document open until you have a verified copy.

A `.star` or `.zip` can contain drawings and a scanned Xsheet without an SXF. Package one cut, either directly at the archive root or inside a single enclosing folder. If you include an SXF, put one at the cut root. Saving in place preserves the enclosing folder and the original MN6 name. If STAR reports an unreadable filename, repackage with UTF-8 names. If it reports insufficient space, check free space on the device where STAR is running.

### Hand off selected tracks

Choose **File > Export > Export project > Choose tracks**. Each row shows the number of drawings in a film folder, including registered drawings with no exposure. Select key animation and inbetweens separately. **Select pair** toggles both banks for the exact same name. For example, selecting B leaves Bup and B_go alone. Check the count, choose **Done**, then choose a new destination. The same picker is available when saving a separate project package.

The copy keeps both banks of the SXF, all frames, cues and the linked ATS, including assignments for omitted drawings. Only the selected film folders receive artwork and CF06 catalogs. A manual exposure link travels with its target drawing. An omitted track can still show numbers on the sheet without a matching image in the package. Reference media and scanned sheet pages follow the usual project export rules.

### Name exported drawings

In **Export project**, choose **Rename exported files** for a directory, STAR package or ZIP. In **Image sequence**, choose **Rename items** beside the output folder. The preview follows the current track and exposure filters. Apply a rule to the list, then select a row to give that drawing a different name. Reset a row to use the rule again, or reset the whole list to restore the original names. The output format determines the extension.

Resolve duplicate names within each destination folder before exporting. With CoreRETAS output on, each animation filename needs a distinct final number from 1 to 6000 on its track. For example, changing `C_0001` to `Cr_0005` makes the TSF reference 5. The SXF and CF06 keep the original cel number. Turn off TSF to use arbitrary names. These choices apply to this delivery only.

### Close a project or switch views

The folder with an × at the end of the file controls opens **Close Current Project**. With several projects or views open, the same button appears beside the project selector. Check the project name in the prompt. Cancel keeps working. If changes are unsaved, save them and close after the write completes, or explicitly discard them. The next open project takes focus. Closing the last one returns to the home screen. On macOS **Command + W** closes the drawing tab or returns from the Xsheet to the drawing. The project stays open.

**Option + N** adds a canvas or Xsheet view in the supplied desktop profile. Each view remembers its own frame, zoom and rotation. The timeline normally follows the focused view. Click the chain icon in a floating view to break the link. You can draw there while the timeline, sub view and layer panel stay with the previous view. Click the broken chain to resume following it. Use **Dock as a main canvas tab** or drop the floating header on the main tab strip. Select a tab to switch views. Drag it out to float it again. A detached view can be moved to another display. Other projects can continue saving and preparing previews. Drawings and the sheet each have their own undo history. In the same session STAR can reattach saved history when the same source bytes and brush data reopen.

Reopen a project from Home, **File > Open Recent** or the file picker to return to the last drawing and frame. Home shows the drawing name under the project title. A folder and its ZIP keep separate positions on this device. If someone changes the timing, STAR looks for the drawing again. A drawing without an exposure opens in its project without moving the playhead. If the drawing is missing, STAR falls back to the project's starting view.

For a moved file or folder, STAR checks the saved file identity and updates the recent entry when it locates the original. If automatic lookup fails, select **Locate** on the entry and choose the file or project folder. This may be necessary after a move across volumes or when the original drive is offline.

### Organize project files

Open **File browser** on Home to work with local files before opening a cut. Right-click a folder and choose **Open folder as project**. An empty folder can receive drawings or its first Xsheet. In a cut, use **Browse local folders** in either pane to switch to the filesystem. The home icon returns to the cut root.

Double-click an image in **Files** or a sub view to open it in the main canvas. On a touchscreen, double-tap it. Right-click for **Open in main canvas** and **Open in floating canvas**. At the root of a project folder or ZIP, a still opens on the project's canvas and stays off the Xsheet. A CLIP with its own timeline opens as a separate project.

Save an editable still CLIP, PSD or Spider file in place. JPEG, PNG and other flat images keep their original pixels. STAR writes a companion `.spider` beside the source, remembers the association and chooses a free name if the default is taken. Inside a ZIP, STAR checks for conflicts before updating the archive.

Local panes support creating folders, renaming, copying, moving and deleting. A drag between a cut and a local folder copies the selection. To import local files, select the files inside their folder. For an open cut, use its own **Files** tab to keep the catalog and in-memory paths synchronized.

When a CLIP is open, **Files** lists its layer groups, animation folders, cels and layers. Expand a folder and double-click a cel or layer to open it on the main canvas. Choose **Browse disk folder** to switch to disk files. Choose **CLIP contents** to return.

Drop images from another application onto a track in the **Filmstrip** or in the CLIP file tree. Each image becomes a separate unexposed cel, even when names repeat. You can also select the destination and choose **Add unexposed cels**. Dropping on an ordinary folder or the root keeps the cels outside tracks. Find root cels under **Other**. Importing keeps the source files, active cel and existing exposures intact. Fixed artwork tracks cannot receive cels.

Open **Files** and choose **Split view** to browse two folders side by side. Each pane keeps its own selection and scroll position. Click the path above a pane to copy it. For a packaged cut the path starts with the archive name and location, followed by the folder inside it. Right-click a folder and choose **Open in other pane** to compare directories.

Click an item, then Shift-click the end of a range. Command-click on Mac or Ctrl-click on Windows toggles individual items. Press Command+A or Ctrl+A to select the folder contents. Hold Option or Alt during a drag to copy the selection.

Press F2 to rename the selection. You can combine text replacement and a numeric offset in one preview. For example, select `C_0001` through `C_0096`, replace `C_` with `Cr_`, choose **Offset numbers**, and enter `+4`. Leave **Digits** blank to keep the four-digit width. Check that the preview runs from `Cr_0005` to `Cr_0100` before applying.

Drag a file or folder onto a folder, the parent or root button, or empty space in the other pane to move it within the cut. On a touch screen, start the drag on the item icon. A matching filename at the destination stops the move. Files dragged in from another application are copied, with an option to keep both copies.

You can move or rename an open drawing or its folder. The file operation takes effect immediately. STAR keeps the drawing open with its edits and undo history. The next save writes to the new path. Existing exposures, light-table references and correction links continue to use that drawing.

In a folder project, moving a linked movie or audio file within the cut also updates its location on the other timelines. STAR keeps pending edits to timing and volume in memory. Embedded media and the sound bound to the SXF have managed locations. Use their media or sheet controls to change them.

STAR registers compatible drawings dropped into a track. When a single film moves to a track that already uses its number, STAR assigns a free number. A folder move stops if its numbers would conflict with another track. **Edit cel number** can give `1.jpg` the label `a0.5` while keeping the filename and sheet text.

To keep the numbers on the sheet but disconnect their images, select a file or folder and choose **Unlink from Xsheet** in the footer or context menu. Check the film and exposure counts before confirming. A folder includes its subfolders. **Keep links** leaves everything in place.

STAR records this choice in the project metadata immediately. The drawing files, registered numbers and SXF cells stay intact. Reopening the cut leaves the numbers unmatched, including repeated exposures and manual links to the selected files. To reconnect a number, right-click its cell on the Xsheet or timeline, choose **Assign film** and confirm the drawing. This restores matching for that number in the same bank and column.

Click an icon to select the item, then press **Delete** or choose **Delete** from its context menu. Confirming a folder removes its contents too. STAR protects project metadata, unsaved work and linked drawings. To move the exposure itself, drag its interval on the timeline.

When file undo is enabled, deleted items stay in session storage until you clear file history or quit. With file undo off on macOS, look in the system Trash. On other platforms, or when the system Trash is unavailable, STAR keeps the original path under a hidden `.STAR-Trash` folder. Look inside the cut directory for a folder project or beside the archive for a packaged project.

### Record drawing steps

Choose **File > Record Drawing > Record**. STAR adds one frame for each completed drawing step whose full-resolution exposure cache is ready for that version. It skips missed renders. Changing cels or changing layer visibility starts a keyframe. All cels in a cut share one recording. Turn **Record** off to pause and back on to resume.

Clear **Keep Undone Steps** to remove the undone steps of the affected cel. Steps on other cels stay in order. STAR repairs inter-frame dependencies when removing a frame. **Clear Drawing Record** removes the project's recording after confirmation and leaves the drawings and their undo history intact.

STAR stores video segments in a `作画记录` folder beside the project and keeps the edit index on this device. If the folder cannot be written, it uses local application storage. Leave the segments in place for the next session. On Apple devices STAR requests variable-rate HEVC at 60 fps and uses QuickTime Animation when HEVC is unavailable. Canvas size changes start a new segment. **Export Drawing Record** creates one MP4 with the largest width and height in the recording. Smaller frames are centered at their original scale.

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

Click the drawing with three peg holes along its top edge to start or pause a motion check. The top two sheets lift together and settle one after the other. The timeline, compact menu and playback orb show the same part of the loop, even when you open a panel during playback. **Reduce motion** replaces the moving playback symbol with a pause icon.

Choose playback settings to select tracks from either bank, the first and last frame, and looping. The motion check captures unsaved drawings and timing at launch. It prepares each distinct combination once. Pause to edit the frame that actually reached the screen, including the exact frame within a hold. During playback you can pan, zoom and rotate with the trackpad or your configured temporary tools. Use Left/Right to step exposures, Shift + Left/Right to step frames and Return to toggle the timeline. Escape or a double-click on the preview also returns to editing.

A motion check starts at the playhead within the selected range by default. The back-paint option includes existing back paint and shadow planes. To deliver a preview, choose **File > Export > Video**. The default is the whole sheet without sound. You can use the current range and include a reference soundtrack.

**Picture source** and frame range are independent. **Original Xsheet** uses authored exposures. **Timeline playback** follows the motion check's selected tracks, displayed substitutes, visible drafts, tint and opacity. In combined playback the composited keys multiply over the inbetweens. Finished-cut export still follows the authored sheet.

With automatic encoding on Windows, MP4 exports of motion previews and drawing records use Media Foundation for H.264 video and optional AAC audio. STAR uses Motion JPEG and optional PCM audio under Wine, for odd pixel dimensions, or when the system rejects a stream format before encoding starts. These files can be larger. An error after encoding starts still stops the export.

### Read a paper Xsheet alongside the grid

Open the cut folder, `.star` or `.zip` file. STAR recognizes numbered scans such as `_sheet01.tga` and `_sheet/SHEET0022.tga`. The page list follows numeric order, with the cut slip (`cut.tga`) last. Scans remain read-only references.

If a scan is the only timing source, choose **Add timeline** beside the scan, in the timeline panel or in **File**. Set the name, frame count and frame rate. STAR starts a blank grid with columns for the existing drawing tracks. Enter exposures while consulting the scan. Use the timeline selector to switch sheets or add a blank or copied sheet. **Save project** keeps every timeline with the scans and artwork.

Choose **Reference** to see the scan on its own. **Split** keeps the editable grid beside it when the window is wide enough. Select a page by name or with the arrows. Drag to pan, pinch or scroll to zoom and use **Fit** to see the whole page. Choose **Xsheet** or the × beside the page controls to return to the grid alone.

In a sub view, choose **Xsheet > Reference**. You can keep that page open while drawing or read two different pages side by side. Each reader has its own page and zoom. Choose **Grid** or × to hide the reference in that sub view.

### Choose which timeline to change

In either workspace, use the single switch at the top of the timeline. The left position shows punched paper for **Preview**. The right position shows a camera lens for **Sheet edit**. The paper on the switch also flips during playback. Use the separate paper button to start or pause.

| Mode | What a track drag changes |
| --- | --- |
| **Preview** (default) | The workspace timeline controls the canvas and motion check. You can try another order or camera assignment without changing exposures, saved groups or finished output. |
| **Sheet edit** | The exposure timeline shows the authored order and groups. Dragging changes the project. You can also move exposures and adjust hold lengths. Return to Preview to see your workspace arrangement again. |

To keep a preview arrangement, choose **Apply workspace to exposure timeline** beside the switch. This copies order, groups, camera assignments, visibility, tint and opacity as one undoable edit. Cel numbers, exposure intervals and keyframes stay in place. Saving a CLIP writes its native hierarchy. For other projects STAR keeps group data in project metadata, outside the timing files.

Right-click an unselected cell to select it and open its menu. Right-click inside a selection to act on that selection.

### Move exposures and use draft tracks

To clear one exposure, right-click its first frame or any held frame on the Xsheet or timeline and choose **Remove exposure**. The menu shows the affected frames. STAR marks that interval blank and keeps the drawing file and other occurrences of the same drawing. **Undo sheet** restores the interval. On the timeline, switch to **Sheet edit** first. Draft tracks use the same command.

In **Sheet edit**, right-click a timeline cell and choose **Assign film** to place an existing drawing there. A right-click on the track name targets the playhead. Check the preview, expand the search to the entire cut if needed and confirm. If the number already identifies a different drawing on this track, enter an unused number. The new exposure lasts until the next drawing or blank.

Move the pointer to the start or end of an exposure. A double arrow points left and right on a horizontal timeline, or up and down on a vertical timeline. Drag to change that end. The opposite end stays fixed and at least one frame remains. Shortening leaves a blank. Extending into another exposure asks for confirmation and preserves the rest of that exposure. Release outside the grid to cancel. Use sheet undo for assignments and trims.

One continuous line crosses consecutive hold cells. It runs left to right on a horizontal timeline and top to bottom on a vertical one. A new cel, a blank or another mark ends the line. With glass enabled, the ruler, cells and unused area share the timeline panel’s backdrop.

When a drawing number does not fit its first frame, STAR uses the space across the hold. If the whole number still does not fit, zoom in to see it. This applies to both timeline orientations.

1. Choose **Sheet edit** in the timeline. Select a drawing or extend the selection with the range and multi-select modifiers. On a touch screen, select a cell before dragging it. A drag starting on an unselected cell pans the strip.
2. Drag from the middle of a selected exposure along the track or onto another track. The preview preserves the length of each hold and the spacing between holds. Hold Option or Alt to make an independent copy. At an occupied destination, **Cancel** is the default. Confirming replaces just the overlapping exposures and keeps their existing film files.
3. Save the project to publish the change. Moving every exposure of A3 to B moves the film. If another exposure still needs A3, B gets a copy. STAR fills unused positive numbers first. With B1, B2 and B4 present, the next two drawings become B3 and B5.

Open **Track and sheet options** to lock one track or the whole sheet. A lock on either end prevents the move. **Add draft track** creates a row you can drag to and from. Drafts are saved with the project and can appear on the canvas and in motion checks. Production sheets and finished output exclude draft tracks.

With a cut open, press **Shift + D** or choose **File > Quick draft**. STAR creates a vector drawing for just the current frame. It uses a visible, unlocked draft track with a free cell when possible. Otherwise it adds a draft track. The playhead stays in place. Undo the new exposure in sheet history.

If a draft already covers the frame, the default action switches to it. In **Orbs & gestures > Gestures & Apple Pencil > Existing draft here**, choose **Add a layer** to work on the same drawing or **Add a draft track** to keep an independent drawing. Adding a layer uses drawing undo. The same settings page controls the three-finger upward swipe. In compact mode, hold the canvas and add a **Quick draft** orb for one-tap access.

Right-click or hold a cell and choose **Insert blank ×**. The drawing disappears from that frame until the next exposure. The shaded interval has one continuous cross. Its ends stay attached to the interval as you scroll or zoom.

### Compare versions of a drawing

Right-click a drawing in **Files** or the filmstrip and choose **Assign as correction for another track**. Choose a stage, the target track and the target cel. In split view, you can select the target in the opposite pane first.

On the Xsheet, in its sub view or on the timeline, right-click a drawing or a held frame. Choose **Add supervisor correction** or **Add chief correction**. Link a **Project cel**, use **Import image** for a snapshot, or choose **New correction** to draw on a blank vector layer with the target cel on its light table. Each choice keeps the exposure and its number.

To assign a whole track, right-click its folder in **Files** or its header on the timeline and choose **Assign track stage**. Right-clicking an Xsheet column heading opens the same dialog. Choose **Set this track’s stage only** to label the track, or choose a target under **Link to**. Check the pairs and click **Apply track**. Save the project to keep the links.

**Match by exposure** follows the drawings visible at the same frame, including holds. A blank has no match. **Match by cel number** pairs registered numbers even when their timing differs. For example, assign **Correction cleanup** to inbetween Ar. Link key Ar to it as supervisor corrections by exposure. Link key A to the same target by cel number to pair A7 with Ar7.

Open **Film versions and assignments**, select the target film and choose a role. Use **Add image** to keep a read-only snapshot in the project, or choose another film in this cut and click **Link**. Each version has its own assignee and completion mark. Use **Make preferred** to choose the first version shown for that role. You can still switch to the others.

For a reference folder or a CLIP document, choose **Folders & CLIP** and link the source. Select a file and a timed track. **Follow** compares the same frame on the main sheet. If the cut has only a scanned sheet, open the read-only CLIP timing from the timeline. A blank stays blank. The source list is local to this device. Choose **Link this frame** and save the cut to carry that image to another device.

On the inbetween timeline, select a hold and click the stage selector or the arrow in the selected cell. A border marks a substitute. Supervisor corrections are yellow, chief corrections green and direction blue. Only this continuous exposure changes. Another occurrence of the same drawing keeps its own choice. The canvas and motion check show the chosen version. Finished output uses the authored sheet. Choose **Show the original film** to restore the hold.

### Control the timeline range

Click the track selector in the timeline or choose **Show tracks**. Use **Folders** for the layer hierarchy or **Roles** for key animation, inbetweens, supervisor, chief supervisor, direction, layout and other stages. Check a group or expand it to pick tracks. The right column lists only selected tracks. Remove one with × and click **Apply**. **Reset** restores the default selection. With both banks selected, STAR composites the key tracks and multiplies that result over the inbetweens. Track visibility, tint and opacity affect drawing and motion checks. Finished output follows the authored sheet.

- The scrubber moves the playhead and the viewport together. A drag that starts on the ruler or scrubber keeps its target when the pointer crosses another row. Horizontal and vertical compact timelines follow the frame while scrubbing, stepping or playing. With 21 frames and 11 visible, dragging to the middle shows frames 6–16 with the playhead on 11. Drag the playhead past either edge to continue scrolling. Drag the zoom slider to scale the ruler around the playhead, or pinch on the timeline. To enter an exact number of visible frames, open timeline settings, type the count and press Return.
- Toggle **View** on a timeline to play its visible interval. Turn it off to restore the manual interval. The ruler marks the effective endpoints. When the switch is on, the scrubber can still move the viewport past the previous manual endpoints. Each timeline remembers its switch. Hiding the timeline and resuming playback keeps the range and current frame. The playback dialog shows the effective start and end in both fields. Editing an endpoint switches back to manual playback with the other displayed endpoint intact. Toggling **View** off in the dialog restores the previous manual pair, including unsaved edits. Cancel discards the draft.
- Select cells, then press **Option + I** and **Option + O** on Apple keyboards or **Alt + I** and **Alt + O** elsewhere. These set the first or last frame of the selection and turn off visible-range playback. The canvas keeps its own shortcuts. Right-click or hold a cell to set either end or choose **New drawing here**.
- Open **Track overlays** to switch between **All tracks** and **Solo**. In a single bank, **All tracks** shows other exposed drawings and reference videos behind the active drawing. The timeline slider adjusts their opacity. **Solo** hides them. In a CLIP document, **BG** toggles stationary layers and videos together. Use timeline options to toggle thumbnails in exposure cells. Select playback tracks in the motion-check settings independently.
- Click an eye to toggle a track or group. Command-click on Apple or Ctrl-click elsewhere to show all. Option-click or Alt-click to isolate one. Hold both modifiers to show all members of the group. These shortcuts leave paper alone. Double-clicking a cel on a hidden track in the timeline or filmstrip shows the track before opening the drawing.
- In **Track overlays**, set the color mode and opacity. A 50% master and 40% track give 20% of the original opacity. **Full** preserves color, **Mono** applies a tint and **Half** mixes the tint with the source. In Preview these settings affect the workspace. In Sheet edit they change the authored appearance.
- Drag a track label to the center of a folder or camera row to move it inside. Drop on an edge to insert between rows. The insertion mark names the destination. Use **Up one level** or **Top level** to move out. Moving a folder moves its children together. **Track overlays > Xsheet order** restores the workspace order and grouping while keeping eye and tint settings.
- Use **Paper color**, its eye and the opacity control at the bottom of the timeline. STAR saves the paper in project metadata or the native CLIP paper layer. The individual DGA files keep their original contents.
- Scroll horizontally or vertically in the timeline and filmstrip, or pan with the Hand tool, Space-drag or the middle button. In the filmstrip, scrolling moves the page and leaves the active drawing unchanged.
- Save a frame range, set of tracks and loop option to one of ten **Quick playback** slots. Calling an empty or incompatible slot opens its settings. A slot with a saved range plays that range independently of the current viewport.

### Group tracks and animate a camera

Switch to **Sheet edit**. Select track headers with Ctrl or Command, or extend the selection with Shift. Open **Camera and keyframes > Group selected tracks**. On a touch screen, **Group multiple tracks** lets you choose the rows first. Tap a group header to collapse or expand it. Use **Move to folder** to change membership. These edits use the main undo history, including when optional workspace undo is off.

Right-click a group and choose **Ungroup**. Its children move up one level in place. An empty group disappears. **Timing sheet > Ungroup** lists groups by path, including groups hidden by a filter or a collapsed parent.

In a Stylos cut, choose **Timing sheet > Rebuild track groups from project folders** to separate tracks such as `Key Animation/A` and `Inbetween/A`. The command keeps the drawing files and exposure cells in place. In **Preview**, both commands affect only the workspace. Use **Track overlays > Xsheet order** to discard the preview arrangement. In **Sheet edit**, either command makes one undoable change to the saved hierarchy.

Choose **New camera folder** for the selected tracks. To pan over artwork A while keeping the background still, put A inside the camera and leave BG outside. Camera folders can move independently. Each camera translates, rotates and scales uniformly. A camera cannot contain another camera.

1. In **Camera and keyframes**, set the frame width and height. Drag the frame to move it, drag a corner to scale or drag the round handle to rotate. **Camera view** shows the result through the lens.
2. Scrub to a frame. Click the diamond beside a property to add or remove a key. With **Auto-key** on, editing a value sets a key at the playhead. A property with keys continues to animate when you adjust it.
3. Choose **Hold**, **Linear** or **Bézier**. In **Value graph**, drag a key or adjust a tangent. Hold Shift while dragging a tangent to match both slopes. Click **Apply**. Use **Apply motion** to suspend or resume a transform while keeping its keys.

For **Quick align**, choose a drawing track or camera and click one of the nine points in **Camera and keyframes**. The corresponding corner, edge midpoint or center of the cel or camera frame moves to that point on the cut paper at 100% scale and zero rotation. The pivot and opacity stay intact. Arrow keys adjust position. Alignment and nudges follow the current frame and Auto-key setting. Use the editor’s undo, **Apply** or **Cancel** to keep or discard the change.

Enable **Camera on canvas** in **Show tracks** to draw through the camera. The canvas and playback keep the cut’s full paper size. You can still see the artwork between the camera frame and the paper edge. Pan, zoom and rotate the view as usual. STAR maps your pen back to the original cel. Workspace movie export takes the camera crop.

Without a camera, the animation paper sets the cut size. For a cut with mixed drawing sizes and no paper setting, STAR uses the most common size on the drawing tracks. A scan of the timing sheet at the root can still appear on a track without changing the paper size.

A held drawing can move on every frame. The stopped canvas, motion check and motion check export share the same workspace exposure for a given composition and frame. The export crops it to the first enabled camera with content. Other cameras fit inside that frame. Turn off **Camera on canvas** to see the original drawing without changing the camera keys.

A project keeps its composition separately from the Xsheet. CLIP uses native folders and timeline curves. SXF, XDTS and ATS carry no STAR track groups.

### Record work and sheet cues

In an inbetween column, select one or more drawings and use **Completion** on the sheet or timeline. Repeated holds count once. A green check or dot marks a completed drawing. If every selected drawing is complete, applying the command again clears the marks. This writes the linked ATS. With no sidecar, STAR can create one from the sheet. Check the **Drawing assignments** panel for locked items and conflicts.

In compact mode, changing frames in a cut with ATS assignments briefly shows the frame number, file name, assignee and completion status in one glass capsule. It folds to a small checkbox. Hover to read the details. Tap anywhere in the capsule, including its text or the folded checkbox, to toggle completion for the current drawing. The timeline selection stays intact.

In the canvas header, use the check mark for the current drawing. In the filmstrip, select several inbetweens and use the completion control to change them together.

Open **Show cue lanes** to edit dialogue, camera instructions, direction and sound. Separate dialogue frames with a vertical bar and type `\|` for a literal bar. A cell holds six encoded bytes. Check the affected frames before replacing existing dialogue. Camera cues include notes, motion arrows, fades and dissolves. Changes to the sheet have their own undo history. A sound linked in the source sheet can also be opened as reference audio.

In CLIP, the filmstrip follows top-level timeline folders. In a Stylos directory, ZIP or STAR package, each top-level drawing directory has its own tab, even if a timeline group spans multiple directories. The flipper follows the workspace timeline. Open a tab to expand its nested folders. A camera icon identifies a camera folder. **Other** holds ungrouped tracks and loose images at the root of a project folder or ZIP. Double-click a still to edit it in the current project. The Xsheet keeps its tracks, numbering and exposures.

In **Sheet edit**, drag a cel onto a timeline cell to assign an exposure. Drop a cel on the canvas to add it to the light table. Hold Alt or Option during the drop to open that drawing instead. The size control beside the tabs offers presets and **Fit artwork**.

## Reference media and sub views

Choose **Reference video and audio > Import media** or the timeline context menu. Select **Embed in project** or **Embed in CLIP** to include the source when saving, or **Link external file** to leave it in place. Removing a link keeps the original.

The timeline shows blue video strips and green sound strips in the same grid as artwork. All rows share the frame ruler and zoom. Switch timelines before importing footage for a different sheet. Click a strip to edit it. Use the lock in **Reference video and audio** or right-click its header and choose **Lock position** to prevent accidental drags. Unlock it before moving the strip.

When you open a CLIP document, each timeline has its own movie and sound tracks. STAR reads local links and embedded media. It applies the clip’s start, end and source offset at the timeline’s frame rate. A movie placed 12 frames before the timeline starts shows source frame 13 at frame 1. The separate CSP audio track supplies the sound, so the movie’s soundtrack does not play twice.

While scrubbing, STAR keeps the previous complete view until the drawing and the video tracks for the requested frame are ready. It caches recent sets of frames together and uses the lookahead setting for nearby frames. Switching timelines, changing the frame rate or editing a media track invalidates those sets.

On a rotated canvas, STAR clips each overlapping movie to the paper. Drawing, panning and zooming reuse the crop for the current frame. Moving the movie on the paper or changing the frame updates the crop.

If a link is missing, choose the corresponding track under **Reference video and audio** and select **Relink**. STAR also looks for a file with the same name beside the document. An unsupported track or playback curve can leave the media incomplete. Keep the original file in that case. Dropping a CLIP on a sub view loads a reference image without opening linked media.

On mobile, relinking an external CLIP asset remembers the granted location on that device for all segments that use the same source. The saved document keeps the authored path for other computers. If access expires or the source moves again, select the file again.

Drag the strip to move its start or enter a one-based frame number. **Skip source frames** trims the beginning in project-frame units. The initial video appears behind the drawing. Adjust opacity or send it to a sub view. The original soundtrack plays in sync. Use mute, drag the volume control or enter a value from 0 to 100. Choose **Independent audio** to change the sound start separately. A video with sound uses one source file. During a motion check, the reference and drawing advance together, even when one drawing is held through several video frames. A late seek keeps the previous pair on screen until both images are ready.

### Browse images in a sub view

Zoom, rotate, flip and pan over the image in the sub view. View shortcuts follow the pointer, including over a scanned Xsheet. Move the pointer back to the main canvas to navigate it again. Each sub view keeps its own pose.

Each sub view can independently show a drawing, the Xsheet, a still image or a video. Choose **Image** to browse numbered thumbnails. Use the menu above the grid to filter by project, source folder or personal library. The slider adjusts thumbnail size. Open a picture to zoom or pick a color, then use the grid button to return. The arrows step through the current folder without moving the project playhead.

In **Sort and filter gallery**, choose **Current project** or **All open projects**. Each sub view remembers its own choice. Turn off **Include subfolder contents** to see only pictures directly inside the selected folder. Dragging a drawing from another open project onto the light table adds a snapshot that includes unsaved strokes.

In the gallery, the source picker accepts several images at once. Pinch with two fingers over a drawing in the sub view to zoom around their midpoint. With the eyedropper off, drag with one finger to pan.

Opening a cut lists its images without adding them to your personal library. Choose **Copy to library** to keep a picture after closing the project. To add external references, drag files or a folder onto the panel or use **Open image** and **Import folder**. A folder import includes supported images in subfolders and preserves the folder hierarchy. Hidden entries and symbolic links are skipped. Choose links or copies for future imports. Temporary files require a permanent copy.

Choose **Browse folder without importing** to view a directory in place. For a managed collection, use **Personal library location** in the gallery menu or **Settings > Display**. Choose **Copy library and switch** to move your workflow to another drive while retaining the old library, or **Switch library folder** to open a different collection. Selecting a folder that already contains a library opens that library. Linked originals stay in place.

Open **Folders** and right-click to create, rename or nest folders. Drag a folder to change its parent. Drag pictures into a folder to move them, or choose **Also add to folder** to file a picture in several places. **New folder with selection** groups the selected pictures. Dissolving a folder moves its contents up one level.

Use **Sort and filter gallery** to order by filename, date created or date modified. **Natural filename order** puts A2 before A10. With **Manual order**, drag thumbnails to arrange them. Choose **Use globally** for a shared rule, or **Inherit parent or global settings** to remove a local override. Prefix, suffix and keyword filters work together. For example, filter for names ending in `_总作` and turn on **Follow the current drawing number**. Switching to A2 can then show `A0002_总作.png`.

**Find and replace colors** starts on the current drawing. To work on several drawings select their cells in the timeline and use **Timeline selection**. Run **Find** before **Replace**. Repeated exposures share one edit and each affected drawing has its own undo. For slide fill, choose which lines and color to sample from the light table before dragging across regions.

Open a CLIP, PSD or PSB in **Image** and select **Composite** above the picture to expand the layer tree. Use a disclosure arrow to open a group. Choose its name to preview its visible contents or select a single layer to view it in isolation, including a hidden one. Selecting an animation folder uses its saved exposure. Select a different cel inside the folder to inspect it without changing the project playhead. Choose **Composite** to restore the whole image.

When the CLIP has timelines, choose one above the picture and drag the frame slider. In **Show tracks**, filter by folder, role or individual track. Turn off **Apply camera** to see the full canvas with the track animation intact. Each sub view has its own playhead, filter and camera switch. Existing paper stays behind the composite even when every track is unchecked.

The thumbnail grid can use a saved preview. Opening a CLIP image renders the full canvas from its embedded artwork, including supported masks and clipping groups. **Saved preview** indicates that an unsupported document required the embedded preview instead. This operation leaves external movies closed. Other supported sources include DGA, CEL, TGA, JPEG and PNG. Depending on the platform, the decoders also support RGB and CMYK TIFF, OpenEXR, HEIF, AVIF and WebP.

## Workspaces and input profiles

The main drawing stays visible under translucent panels during drawing and playback, even when a floating view has focus. Panel controls receive input above the paper. Folding, opening or moving a panel preserves the drawing position. On a tablet, orientation lock keeps the paper aligned with the physical screen during rotation.

In the standard desktop workspace the image and background extend behind the title. On Windows and other desktops where STAR draws the header, each menu has its own glass capsule on the left. The title is centered in the remaining space before the window buttons. macOS uses the system menu bar. The title and status controls sit in glass capsules above the canvas. The whole caption stays white in the dark theme and black in the light theme. When the app follows the system, the captions switch with the interface. Drag an empty title area to move the window or double-click to maximize or restore it. Resizing crops or reveals more of the canvas at its current scale. Use Fit to choose a new scale. Focus and compact modes keep the outer edge clear.

In the standard workspace, the glass window buttons sit at the upper left on macOS and upper right on other desktops. Windows shows green, yellow and red from left to right. Red closes the window and yellow minimizes it. Green toggles full screen. Option-click green on macOS or Alt-click it elsewhere to maximize or restore. Drag an edge or corner to resize. Desktops without custom hit testing use system borders.

When STAR is in the background on macOS, tapping the canvas activates the window. Lift the pen and start a new stroke to draw. Hold Space and drag with a pen to pan. If you release Space first, the pan lasts until the pen lifts.

In the Apple profile an assigned shortcut can take precedence over a native window command. For example, if Option + Command + M starts a motion check, it will leave the work window open. Reassigning the chord in the shortcut editor releases it.

On macOS, STAR follows the scroll direction delivered by the system. If you use a utility to reverse only the mouse wheel, the trackpad can keep its own direction.

Choose **Add panel** to create another view. Drag a floating title outside the main window to detach it on desktops that support global placement. On Wayland choose **Separate window** and use the title region to move the panel. The compositor chooses its initial position. Drag its header to float, split at the edge of a group or stack on a tab strip. Pause over the drop target for the default floating-window snap. Immediate and free placement are available in preferences. Use the panel menu to fold, move, close or duplicate the view. A side timeline runs vertically and a top or bottom timeline runs horizontally.

Click **Use compact mode** on the command bar to enter compact mode. Press **Shift + Tab** to enter or leave it. A TourBox button needs only this one keystroke. In the standard workspace **Tab** hides or shows panels. In compact mode it toggles the top menu and starts the motion of the edge orbs. To change the shortcuts, open **Keyboard shortcuts > Main menu > View**. The three entries are **Toggle compact mode**, **Focus canvas** and **Top menu**.

Open a submenu with the arrow beside an item. The parent menu stays open so you can move back to another command. If space is tight, the next column can open on the other side.

Switching between the standard, focused and compact workspaces preserves the scale and screen position of the artwork. Compact mode hides the window title and buttons. You can draw in the space they occupied and dock orbs against any of the four window edges. A zoom drag holds the point where the drag started, including in the grey area outside the paper. A modifier assigned to rotate the canvas gives continuous rotation. To snap to an angle, add a separate snapping modifier or enable angle steps on the rotation tool.

On a normal desktop quit, STAR remembers the main window's size, position and maximised state in the local settings file. Quitting while minimised or in full screen preserves the last windowed size. When the display is missing or smaller, STAR fits the window to an available desktop. On Wayland the compositor chooses the position. iPadOS manages its own windows. A launch with `--window-size` uses the supplied dimensions for that run and leaves the saved position alone.

Use the orientation button in a floating timeline or filmstrip header to switch between horizontal and vertical. A standalone window turns around its center. In a group, only the current view changes direction. In a vertical filmstrip, the up arrow selects the previous drawing and the down arrow selects the next.

Drag a divider between panels to adjust the layout. The pointer shows a left-right arrow for column widths and an up-down arrow for row heights. It keeps that direction until you release the divider.

Move past the drag threshold before dragging a panel or reordering a row. The thresholds are 5 logical points for a mouse, 7 for touch and 9 for a pen tip or eraser. While the panel scrolls, dropdowns passing under the pointer keep their values. Pause for more than 280 ms to start a new scroll over a dropdown.

Pin a floating panel from its header menu to keep it visible when Tab hides the rest of the workspace. Unpin it to follow the other panels. A panel shortcut can expand a collapsed floating view. The leading icon stays in place when you fold and reopen the header. A pencil over a straight line means **Rename**.

### Workspaces and command bars

Choose a name in **Window > Workspace** to switch layouts. The check marks the active workspace. **New workspace** copies the current arrangement and activates the copy. Rename keeps the arrangement. Reset restores the standard layout for this workspace. Delete returns to the default workspace. Choose **Window > Panel layout** to add or reveal individual panels.

**Automatically update active workspace** is on by default. When it is off, layout changes last until you switch or reload. Choose **Update active workspace** to keep them. **Workspace loading options** always loads panel positions and visibility. You can also load the two command bars and the default brush size unit, or ask for confirmation at each switch. Keyboard shortcuts remain with your input profile.

Open **Window > Customize command bar** or use the sliders at the end of the bar. Search by command name or choose a category. Click a tile to insert it after the selected item, or drag it to a gap on the bar or in the preview. The same command can appear several times. The controls along the bottom add a divider or a drawing color. You can also drag them onto the bar.

- Hold **Command** on Mac or **Ctrl** on other desktops and drag an existing item. On a touch screen, hold until the item lifts. Drop between items to move it, or outside the bar to remove it. A regular drag scrolls.
- Drop a color on the center of a swatch to group the two colors. Drop beside it to keep separate swatches. Open a group to choose a color or drag a single entry back out.
- Use the wheel, a two-finger trackpad gesture, a swipe or the end arrows to reach offscreen controls. Choose **Vertical** or **Horizontal** from the bar's panel menu. Docking at either side places the commands in a column. Each view keeps its own direction and scroll position.
- The selection bar appears beside the selected area. Drag the small grip below it to move it. Choose its sliders or **Window > Customize selection bar** to edit its own layout. Turn off **Window > Show selection bar** to hide it while keeping the selection.

Duplicate views share artwork, tools, colors and timing. They can have different positions, tabs, density and channel models. When enabled, panel and orb undo histories stay with their workspace. Switch text, menus and tool captions between Simplified Chinese, Japanese and English in preferences. Save settings to retain the language.

On macOS, **Command + Shift + Option + K** opens the shortcut editor in the supplied presets. Its five sections cover main menu commands, pop-up panels, tool options, tools and auto actions. Expand a tool class and a toolbox to bind an individual tool. Each of the three levels accepts a shortcut. For example, assign B, N and M to three pens after checking the existing bindings. The editor offers reassignment or cycling for compatible tools. The dock, filmstrip and playback hints show the active assignments. An imported entry marked **binding only** retains its key for inspection or reassignment. Assign a numbered quick-play entry to invoke a saved playback slot.

Main menu groups start collapsed. When you reopen **Keyboard shortcuts**, STAR restores the last category, expanded groups, selection and scroll position. Choose **Find command**, enter part of a name and press Return or click **Find**. Use the match counter to step through the results. When a text field has focus on iPad, hardware keys edit its text.

Click **Find shortcut** and press a key combination. STAR searches the open draft across all five categories, expands the parent group and scrolls to the matching row. A key can have several uses. For example, Right Arrow can have separate assignments during playback and on the Xsheet. Click the match counter to visit the next one. Double-click a command, tool or preset to add a shortcut alongside its existing assignments. **Edit shortcut** replaces the selected binding.

Choose **Share and cycle** to assign one shortcut to several tools or presets. If you switch to another tool, press the shortcut to return to the last member you used, including one you picked in the palette. Press again to advance through the group. STAR saves each shortcut’s choice in your input profile. If there is no saved choice or the binding was removed, the shortcut starts with the first available member.

The default **Modifier keys** shortcut is Command + Shift + Option + Y on Mac and iPad, or Ctrl + Shift + Alt + Y on Windows. Use K with the same modifiers for **Keyboard shortcuts**. The editor lists **Start playback** and **Playback · Pause or resume** separately. On an animation canvas, press and release Space within 100 ms to start or pause playback. Hold Space to use a temporary tool immediately. Using the tool or holding the key longer than 100 ms cancels the tap. A custom binding for Space takes precedence.

The pen class shortcut restores its last tool. A toolbox shortcut selects the last tool used in that box, even after you move the box to another class. A shortcut for an individual preset selects it directly.

A modifier rule can target a tool or an individual preset. Choose a source tool, a layer family or a combination, hold a modifier and select the temporary target. A subtool override can take Shift from the parent pen and select eraser 1 instead of eraser 2. **Inherit again** removes just the override. **Key mapping** changes Command handling, Space, light-table paging, selection and drag modifiers.

Press the modifiers together in **Modifier keys** to select their combination. The selection stays in place when you release the keys. You can also click the individual buttons. STAR remembers the last scope, including **Common**, independently of changes to the bindings.

Click **Import Stylos**, choose `shortcut.rac` and review the counts before accepting. The importer keeps custom modifiers, direct subtool bindings and conflicting STAR-specific keys. The Apple importer maps source Ctrl to Command and source Alt to Option under the independent key mapping. Use the key-mapping page to change that mapping. Modifier actions also allow dragging to rotate the view, zoom or resize the active brush. The following table compares factory bindings with an optional CrossOver profile.

| Operation | Factory preset | Example CrossOver preset with Command as Alt |
| --- | --- | --- |
| Pen, eraser, inspection | X, E, C | B, E, Shift + C |
| Previous and next drawing | Left and Right | Comma and period, or Left and Right |
| Undo and redo | Ctrl + Z and Ctrl + Shift + Z | Ctrl + Z and Ctrl + Shift + Z |
| Start playback | Ctrl + M | Ctrl + Command + M |
| Play or pause on release | Space | Space |
| Playback settings | Ctrl + Shift + M | Ctrl + Shift + M |
| Save drawing, Save As | Ctrl + S and Ctrl + Shift + S | Ctrl + S and Ctrl + Shift + S |

Studio ships its [factory input](../resources/studio/default-input.json) independently from user settings. The [importer](../tools/macos/import_stylos_input.py) reads a CrossOver bottle and writes a new input file. Use a fresh settings location to test it alongside an existing configuration.

```sh
python3 tools/macos/import_stylos_input.py "/path/to/bottle" "/tmp/stylos-input.json" --command-mapping alt
build/studio/STAR --demo --input /tmp/stylos-input.json --settings /tmp/retas-trial/settings.json
```

The other mapping choices are `control` and `independent`. The UI stores edits in `settings.input.json` next to `settings.json`. This saved profile takes precedence over an imported preset. Reset in the shortcut editor restores the session's starting preset on confirmation. CrossOver preferences stay separate.

### Undo changes outside the drawing

In **Settings > Undo**, enable **Undo non-drawing edits** and select the categories to remember. It is off by default. You can select or clear all categories at once. Applying a disabled category clears its undo and redo entries. Cancelling the preferences dialog leaves the live history intact.

Use the usual undo and redo commands. For example, draw a stroke, move a light-table reference and draw again. With light-table history enabled, undo first removes the last stroke, then restores the reference position. Other categories cover canvas size, reference material, layouts, floating controls, preferences, key bindings, tools, file operations, timing and display. Browsing folders, selecting a cel and navigating a view do not add steps.

### Comparing settings and backups

Close a settings window with **×**, Esc or a click outside the panel. If a shortcut search or recording is waiting for a key, Esc is itself a valid key. Click the active search or recording button to stop listening. When settings have changed, **Save and close** keeps the changes for future sessions, **This session** applies them until STAR quits, and **Don’t save** restores the values from when the panel opened. Closing the confirmation returns to editing.

Open **Edit > Configuration backups** to choose a folder, enter a title and create a backup. A blank title uses the category and time. The initial folder is `Backups` beside `settings.json`. Choose a category to filter the list. To rename a STAR backup, select it, enter the new title above the list and click **Rename**. Deletion requires confirmation. The backup button in the shortcut editor and the history icon in preferences work with the open draft. Review the draft again before saving it.

Double-click a version to compare it with the current settings. Click a setting name for details. Select a value on the left to load it or a value on the right to keep the current setting. The column headers select that side for all available differences, including rows hidden by the filter. Click a selected cell again to clear its choice. Resolve duplicate assignments within the same scope by choosing an owner, sharing a key among compatible tools or skipping the conflicting group. Choices and resolutions stay in the comparison until **Apply**.

For temporary settings, open **Edit > Session settings**. The left column reverts a change and the right column saves it. You can mix both decisions in one application. Unselected changes stay temporary.

Saving settings from the close prompt keeps the selected options without starting playback, printing or exporting. STAR keeps saved playback ranges and track selections with the recent project. Temporary onion-skin colors and light-table display choices stay out of project files and recovery checkpoints.

Choose **Tool groups** to transfer a palette in one `.starbackup` file. It includes custom classes, toolbox assignments, icons and their backgrounds, selected subtools, cycling order, tool shortcuts and tool-specific modifiers. Each subtool retains its name, visible properties, registered input and output, and settings for each output. The file also carries the vector selection mode, fill options and SUT import setting. Panel positions, gestures and global key assignments stay local.

**Tool groups** and **All settings** include brush tips, paper textures and secondary brushes. Click a tip or texture name in the comparison to inspect the images. When restoring a tool that uses a brush missing from this device, select the brush too. Backups labelled **Tool input and output** use local materials and leave group order and key assignments unchanged.

An **All settings** backup also contains preferences, including per-plugin values, the workspace background, shortcuts and actions, modifier rules and extension enablement. A `.starbackup` file carries no extension binaries or execution approvals. Restoring enabled states opens a draft in **Plugin Manager**. Review the affected plugins and apply changes there. The manager also reads supported Stylos shortcuts and modifier rules from `.rac`, `.skeys`, `.smods` and the corresponding `.rbackup` archives. Unavailable targets are marked in the comparison.

### Desktop plugins

Open **Plugin Manager** on Home or from the **Window** menu. The factory shortcut is **Command + Shift + J** on macOS and **Ctrl + Shift + J** on other desktops. You can install a ZIP, review versions, tags, authors and dependencies, remove plugins or back them up. Double-click an enabled plugin with preferences to open its pages. On macOS keep `plugins/` beside the running `STAR.app`. See [Manage desktop plugins](reference/preferences.md#manage-desktop-plugins) for the difference between settings and full backups, selective restore and recovery.

## Compact mode on iPad and Android

The four-finger swipe is on by default. To change it, open **Orbs & gestures** and select **Gestures & Apple Pencil** on iPad or **Gestures & stylus** on Android. Enable finger input first. If an upward swipe opens the iPad app switcher, use the return orb or turn off four- and five-finger app switching in the iPad’s **Multitasking & Gestures** settings.

On iPad and Android, swipe down with four fingers to enter compact mode. Swipe up with four fingers or tap **Return to full workspace** to leave. The switch takes effect as soon as the swipe is recognized. Only the downward swipe animates the transition. **Reduce motion** skips the effect. The toolbar button and **Shift + Tab** switch immediately.

Tap with four fingers or press **Tab** to toggle both the top menu and the edge orbs. The menu stays open as you draw and change cels. On a tablet, use **File > Export** to choose a delivery format or **Filter** to edit a layer stack. The wide toolbar also has a direct **Export** button. Drag the center of an orb to move it or flick it toward an edge to dock it. Drag the rim to resize it in the direction of the double arrow.

Docked orbs spread along the screen edge and meet both edges at a corner. Drag, resize or throw an orb into its neighbours to push them aside. The contact face flattens, the sides expand and a crowded group can slide along the edge. When the obstruction moves away, the other orbs spring back to their saved locations. **Reduce motion** makes the adjustment immediate. Touch and drag follow each visible contour.

An open panel stays visible while the orb docks. The panel hides and frees its space only when the orb has retracted into the edge. Hover over that spot or tap it with a finger or pen. Once the orb has expanded, its open panel returns. Move into the panel to keep it open. With direct input, lift and tap again to operate it.

- The large orb represents a tool class. Open the choices with a long press, a right-click or a double tap. Slide across the choices. As the pointer moves between two orbs, the first shrinks and the second grows. The same gesture works on the brush arc. Moving past the row lets the enlarged item shrink smoothly. Slide back during that motion and it follows the pointer again within half a second. Hold at either end to bring more choices into view, then release to select. This works at both levels. The final **…** opens panel commands. Tapping back from the eraser restores the last brush, including material presets.
- In **Orbs & gestures**, pin tool groups and set the tap cycle. The inner arc adjusts size and the outer arc adjusts opacity or strength when the tool supports it. Hover or drag to read the value in the tool’s own units. Erasers, curves and other tools with physical widths support 0.01 mm steps.
- **Modifier orb** has four keys around the keyboard button. Hold a key while drawing. Slide onto the other keys with the same finger, or start dragging one key and tap additional keys with a second finger. Release the dragging finger to release the chord. If neither finger drags, you can release each key separately. Tap the keyboard button to edit the bindings. Space only acts as a modifier. The orb uses Command and Option on Apple devices, Ctrl and Alt elsewhere.
- Hold on the canvas to add an orb at the contact. Drag the center to move an orb or its rim to resize. Long-press a panel header to add its orb. Use **Add orb** for another view. Drag the timeline orb toward an edge to expand it with a gap. A horizontal flick selects a horizontal edge, a vertical flick selects a side. An expanding panel moves other floating panels and orbs out of its way when space permits. Retracting it lets them return to their anchors. On a narrow side panel the scope and zoom controls share a separate row.
- Open the color ring to manage favorites. Tap the center for the color wheel. Use the header button to switch between the wheel and palette in place.
- Palm rejection reserves drawing for the pen. Fingers still operate the UI, pan, pinch and rotate. A quick inward pinch fits the paper. A quick spread restores the prior view. Two and three finger taps undo and redo, or move between drawings if configured. Swipe up with three fingers for a quick draft or down for clipboard actions.
- Apple Pencil double-tap switches pen and eraser by default. The setting also allows the configured cycle or no action. A toggle during a stroke waits for release. With all touch disabled, use a pen or mouse to restore touch input.
- With Sidecar, enable Apple Pencil double-tap in the Mac’s display settings. Direct multi-finger input requires macOS 27 and iPadOS 27 or later. On Android, a pen that reports side buttons can use a double-click of the primary button for the same toggle. The secondary button opens the tool panel.

### Draw while flipping

Choose **Window > Cel flipper** in the standard workspace. In compact mode, long-press the timeline orb and choose **Track flipper** or drag the timeline away from an edge. Both use the last compact flipper size. Drag the lower-right corner to resize, drag the top grip to move and tap the orientation button to swap width and height. The standard workspace remembers its own position, size and orientation.

Flick along the strip to change cels. Swipe across it to cycle through workspace folders that have an exposure at the playhead, regardless of their names. The flipper stays on the selected track when you change an eye, even if you hide that track. Select a track in the timeline or the flipper header to change the browsing target. Swiping to another group shows that group and hides the others. The eye buttons update in both directions. Turn on **Switch only this exposure** to limit the change to the current hold.

A solid paper cel held for the whole shot follows its group, even if the paper is translucent. Manually hiding it still takes priority. Camera guides and other artwork outside groups retain their workspace visibility. You can still pick a track from the flipper header or use manually assigned corrections.

Drag slowly and hold the flipper while drawing. The edit belongs to the center thumbnail. By default, releasing steps back to the starting drawing after the stroke finishes, however long you hold. Tap the already selected timeline or light-table segment to keep the cel where you release. The switch and center cel outline turn yellow. Tap the same segment again to restore spring return. Tapping the other segment changes the source. Tap the header for **Choose track** or a different return policy. Choosing a track keeps the current frame.

Cels keep their aspect ratio and fill the strip vertically in a horizontal flipper or horizontally in a vertical one. The strip clips any overflow. If adjacent cels are out of sight, swipe or use the arrows. A solid yellow bulb with an orange rim marks light-table references here and on the timeline, filmstrip and Xsheet.

In **Flipping & revision suffixes**, enter the suffixes for correction, chief correction and direction, separated by commas. A trailing retake R or r is separate from the stage. For example, with `ss` set for chief correction, `A2_ss_R` still belongs to that stage. **Multiply background** can follow the frame or use the chosen background.

Drag the flipper by its grip towards the light-table orb. Release when the orb lights up to browse the registered references and the starting drawing. Drag the flipper away and it keeps showing the light table. To return to the timeline, drop it on the timeline orb or use the switch at the top of the flipper. Closing a detached flipper removes it. The original timeline orb stays in place.

Drag a thumbnail from a floating filmstrip directly onto the light-table flipper to register it for the current drawing. Each drop adds a separate placement. Drag an existing light-table row to move just that placement. **Add neighbors** registers surrounding drawings. The two buttons beside the light-table orb open **Align inbetween** and **Transform refs**.

Tap **Auto-select line color**, sweep across an editable line and lift the pen. This selects the matching plane and restores the previous tool. The default scope uses visible ink in the current layer and the original colors of registered light-table sheets. Configure the source under **Settings > Light table > Hover plane picker**. Choosing a swatch changes only the drawing color. The motion-check orb starts and stops playback. To resize an open compact panel, drag the corner grip.

## Drawing and color

Start a stroke on the grey area and continue onto the paper. Crossing the edge twice in one stroke still takes one undo. A bucket fill or a colour sample needs a point on the paper.

Choose **View > Camera frames, crop guides and peg holes** to show or hide the paper guides together. The origin frame carries a central round hole and two slots. The crop follows the paper margins. A saved camera frame keeps its position, angle, scale and safe area. These guides follow the canvas view and stay out of the drawing and playback.

In a selection tool's properties, **Vector lines** controls which parts of a drawing or correction line are selected. **Only parts inside** cuts at the selection boundary. **Whole lines that touch** includes a crossing line from end to end. **Fully enclosed lines** excludes it. Switch modes after drawing a marquee or lasso to see the highlighted lines change without redrawing the selection. Move, transform, copy, cut and delete use that choice. Deleting ink on a translucent correction layer preserves the paper colour and opacity.

In **Modifier keys**, choose a tool or subtool with selection output. Set the held key to replace, add, subtract, intersect or toggle add/subtract. Hold the key before putting the pen down. The selection mode stays fixed through the gesture and returns to the preset for the next selection.

A pencil over a wavy line marks the drawing target. On a multi-plane layer the pencil appears on the active plane. Check the parent row to include every eligible plane, even with the layer folded. Uncheck a child to refine the selection, or clear the parent check to return to the active plane. Click a row to work on it alone. Shift-click to select a range or Command-click on Mac and Ctrl-click elsewhere to add or remove rows. You can also tap the check column or sweep along it to mark or clear a run of rows. Hold near the top or bottom edge to scroll while marking. Changing checks leaves the brush on the active plane.

For large vector planes, STAR prepares the clipboard in the background. You can press **Paste** immediately after **Copy**. STAR applies the commands in order and checks the drawing and selection before committing. Undo restores the previous artwork and selection together.

To copy several layers, check them or their folders in **Layers**, press **Ctrl + C**, switch drawings and press **Ctrl + V**. You can paste into several drawings from the same copy. A checked folder keeps its nesting and order. Checking the folder and one of its children copies the child once. Each paste takes one undo. On Apple platforms the factory profile also accepts Command in place of Ctrl.

With the check column clear, **Copy** and **Clear** act on the active vector plane. Checking a layer includes its eligible planes even when it is the only checked row. You can combine layer, folder and plane checks. **Clear** keeps the layer structure. Pasting a single vector plane into a compatible drawing or correction layer creates a sibling plane. Use **Ctrl + Shift + V** to write to the active plane and apply its line color.

Choose **px**, **mm** or **Default** in the tool properties. Brush-like tools such as Liquify and line correction keep their own unit. **Default** follows the brush preference. A millimeter size uses the resolution of the active paper.

Click the padlock beside the size slider to **Lock tool size**. In compact mode the lock sits beside the inner arc. The selected subtool keeps its base size across restarts. The slider, size field, resize gesture and shortcuts cannot change it while locked. Pressure and tilt still vary the stroke, and the opacity and strength controls stay available.

Use `[` and `]` to step through brush sizes. A material brush in pixels starts at 0.5 and uses a reversible sequence such as 10, 12, 15, 18, 20. Native pixel tools use whole pixels. Tools set in millimetres keep their physical increments.

For a fixed ratio, select **Settings > Brushes > Size steps > Exponential steps**. Set **Size multiplier** between 1.01 and 3.00. Each step uses the original size times the multiplier raised to the step number. The displayed value is rounded only after this calculation. In a material brush's size dynamics, **Tilt > Maximum (%)** can reach 1000%. At 200%, the top of the curve doubles the diameter before other dynamics apply.

Select a plane in **Layers**. The eye and selection boxes line up on the left. Use the arrow at the right to expand a layer or folder. If a brush, eraser or fill tool cannot write to the selected surface, its cursor shows a circle with a slash. The tool stays selected. Unlock or show the layer, or select a compatible plane to draw. Double-click a fixed-color line plane to choose a color directly or apply the current drawing color. Undo restores the prior color. A frame guide at 2.1 carries no paint surface. Use **New raster layer** to add one. Drawing with a compatible material pen on a vector plane keeps that plane selected. View mirroring, zoom and light-table placement leave the drawing unchanged.

Hiding a layer, group or plane stops edits even if that row is still selected. Use the same eye shortcuts as on the timeline. Command or Ctrl shows all, Option or Alt isolates one and both keys together show the group. These shortcuts preserve paper visibility.

Use **New plane** to add a trace color, including yellow, cyan or a custom swatch. Saving a swatch adds a choice for the next plane. Drag a plane within a layer to reorder it. Drop it on another vector layer’s title to move it to the front, or use the insertion line between two planes. The plane keeps its ink and brush strokes. Hold the duplicate modifier to keep a copy in the source layer. **Apply to shadow** creates the first boundary from visible drawing lines. With synchronisation on, completing a vector stroke refreshes the unlocked boundary in the background. Existing paint remains separate.

Choose **New shadow guide layer** on the command bar. Selecting that layer activates the bucket by default. In **Display > Tool on shadow selection**, choose another subtool or turn off automatic switching. On a shadow guide, the plane picker selects the favorite closest to the sampled color. On fixed-color vector planes, new strokes store the plane color in both the line geometry and the brush record.

When creating a vector drawing layer, choose **Last used** or **From layer**. Keep the main line and add, recolor, remove or reorder trace planes. The swatch controls also let you register a custom color or remove it from the palette.

In **Display**, choose **Raw pixels** to check individual line pixels. **Anti-aliasing** softens the editing preview without changing the drawing, playback or final output. Glass controls are below the preview.

Use the shared pen group to choose native line work or a material subtool. In **Brush manager**, edit a preset or register it under a new name. See [Brush geometry](brush-geometry.md) for editable lines and texture attachments. Keep the adjacent `.ink.msgpack` when copying a drawing outside a STAR archive. A plain DGA reader can use the paths and widths. Also export PNG to share the rendered ink.

Choose **Brush manager > Import brush** to open an SUT file or a STAR brush library. You can also drop several SUT files at once. Turn off **SUT · Multiply to Normal** before importing if the subtool needs its original Multiply mode.

Under **Pen pressure**, draw with varying force and adjust the response curve. **Tilt calibration** adjusts the amount of tilt while preserving its direction. A physical brush size uses the paper resolution. Changes to a preset affect subsequent strokes. In the selection tools, Delete or Command + Backspace clears the selected area and cuts editable vector lines at the boundary. Erase to intersection removes a whole line if it cannot find a usable intersection.

### Edit a tool or make a copy

Choose a tool on the toolbar. **Sub Tool** follows the active tool, including changes made with shortcuts. The pen icon opens the drawing tools. Choose a toolbox such as **Pen**, **Ink**, **Pencil** or **Brush** at the top, then choose a preset below. Switching back to a toolbox restores its last selection. A small panel uses a dropdown when the tabs do not fit.

Use the pin to keep a tool class visible in one panel. Unpin it to resume following the active tool. Drag a subtool onto a toolbox tab or a toolbar icon to move it. Hold Option or Alt while dragging to copy it. Moving an enclosed fill into the pen toolbox keeps its fill behaviour.

To move a whole toolbox, drag its tab onto a tool class in the toolbar. Drop it on the new-class target or empty toolbar space to create a class. You can also right-click the tab and choose **Move to new tool class**. The original class no longer contains the moved box. Right-click a class icon, toolbox tab or tool row to choose **Tool icon** or **Icon background**.

Choose **New subtool** in a toolbox. Name the tool and select its input and output. **Add default tool** lets you choose a built-in group and tool, then add an independent copy to the current toolbox. Changes to your copies leave the factory settings intact.

The wrench opens **Sub Tool Detail**. Choose the input gesture and output family, then the operation within the family. For an enclosed fill, adjust the target colours, gap, reference layers and ink in that tool. Use the visibility control beside a setting to show it in **Tool properties**. Each subtool keeps its own set of visible controls.

The wrench opens a separate panel that can float or dock beside **Tool properties**. **Set as default** records the current settings for this subtool. **Reset to default** restores them. In a dual brush, **2 - Brush shape** enables the secondary brush. Its tip, spray, stroke and texture have separate controls.

Choose **CSP** in **Sub Tool**. **Auto-detect** looks for a local tool library. Use **CSP folder** to choose an installation for its factory tools, a CELSYS user folder or a copied `Tool` folder containing `EditImageTool.todb`. Choose **Materials folder** for a separate `CLIPStudioCommon/Material` directory. On iPad and Android, select the folders you copied to a location accessible in Files. A materials directory alone needs an associated tool database.

Search by name or group and double-click a subtool to import a copy. STAR keeps its toolbox name and leaves the original catalog unchanged. The folder choices stay on this device. Choose **Export sub tool (.sut)** to use a configured copy in CSP. If a tip or texture is unavailable, import a self-contained SUT from CSP. The 3D object options travel with the subtool for use in CSP. STAR does not provide a 3D scene editor.

For text, choose the drag action that selects text and drag across the desired captions. Switch to moving the selection and drag inside a frame. A single undo restores the entire move. Use the corner, edge and rotation handles according to the selected transform mode.

Open **Edit > Tool input and output** or the gear beside the subtool name. On iPad, tap the canvas with four fingers and choose **Tool setup**. Search by name or select a group. The dialog can edit a tool even when its output cannot be used on the current plane. **OK** applies changes immediately. **Cancel** discards changes and copies made in the dialog.

Choose an existing subtool in **Tool properties**. **Input** controls the gesture and **Output** selects the operation. For example, choose a pen and change its input to **Ellipse** to draw the outline with that pen. Change its output to a selection to select the interior. Revisit the pen output to restore its settings. **Restore original input and output** returns to the registered combination. The original shortcut and group stay attached to the subtool. A new copy resets to the combination it had at registration. Give the copy its own shortcut in **Tools**.

To draw a curve on raster correction paper, select a visible, unlocked line plane. Choose **Raster brush** under **Direct drawing** and **Quadratic curve** under **Input**. Drag between the endpoints, then tap to set the bend. The stroke uses the selected plane’s ink. The same gesture on a vector line plane creates an editable stroke. See [Lines, curves and shapes](reference/drawing-tools.md).

Edits in **Tool properties** take effect on the next stroke. After you stop adjusting the controls, STAR saves these changes in the background. It also finishes pending settings writes when the app enters the background or quits normally.

Choose **Brush drawing** as the output of a different tool to bind a specific material brush. Changing its local size leaves the material preset intact. Use the name field and registration button in the processing options to create a separate subtool. You can import supported SUT tools here, including fill, selection, shapes, erasers and rulers. A tool with an unsupported operation can be declined even if its database opens.

To turn a copy of the hand tool into a drawing scrubber, register a copy first. Choose **Scrub drawings** and **Drag vertically**. Set the drag distance per step and reverse the direction if needed. **Scrub frames** visits each frame, including holds. A drawing scrubber advances by exposure change. Both stop at the release position. For a spring return, use the compact flipper.

Choose **Pick displayed colour** to sample the canvas, or **Pick from active layer** to exclude the other layers. With a point, set the sample diameter. With a box or ellipse, draw the region and release to take its average. Transparent pixels have no weight when sampling the active layer. Switching drawings or choosing another color discards a pending sample.

Select **Pick from filtered layers** to exclude draft, locked, text or paper layers. The result comes from the remaining layers of the active drawing. Use **Pick displayed colour** to include visible reference drawings.

Choose **Switch plane** as a tool or as the output of a compatible gesture. Choose the current layer, visible layers, reference layers, checked layers, the current group or all layers including hidden ones. Use a point or stroke to find the nearest line. For a box, ellipse or lasso, **Most coverage** favors the plane with the most ink in the region. **Match original light table colors** is on by default for new plane pickers. It samples registered ink at its transformed location and chooses the nearest eligible ink color before the display tint is applied.

Hold **F8** above the drawing to open **Hover plane picker**. Release the key to accept a match or press **Esc** to cancel. In **Settings > Light table > Hover plane picker**, choose the target layers, hit test and sample diameter in logical screen pixels. The hover area stays the same size on screen when you zoom. Both local and shared registrations use their displayed position, including rotation, mirroring and perspective. You can exclude the current layer when searching several layers, and filter out draft, locked, text, paper, guide and balloon layers. Turning off **Match original light table colors** keeps the references visible and samples the drawing alone. Tool presets retain their own settings.

The eraser's **Erase through layers** switch is independent of the vector cutting method. Choose all visible editable planes in the current layer, the nearest enclosing group including its subgroups, or the whole drawing. Group scope on an ungrouped layer affects that layer only. Hidden layers, locked content and alpha locks stay protected. On vectors, choose touched portions, whole lines or up to intersections. Referring to other layers for crossings does not make those layers writable. A combined erase undoes in one step.

Choose **Raster tip** for a round or material tip. Pick a texture from fine grain, rough grain, canvas weave or a loaded brush. Adjust density, scale, angle, pressure and per-stamp application in the texture controls. Raster erasers remove only the touched pixels. Choosing **Basic round** clears the texture on this preset. The brush manager's texture page can also add paper to a brush that came without one.

Changing size with **[**, **]**, a size modifier, a slider or the inner orb arc shows the nib outline at the pointer. Away from the drawing surface, the preview uses the last canvas position. A multi-tip brush uses a stable first tip. This overlay does not affect the drawing or consume a random stamp.

A CSP brush can draw or erase on an 8× Stylos raster drawing or correction plane. The brush works on the fine grid and stores coverage in the native one-bit plane. The plane supplies the display color. A selection still limits the affected area.

An imported SUT eraser appears in the eraser group. Choose it there and open **Sub Tool Detail** to adjust its tip. The pen and eraser groups remember their most recent selection separately, including when switching with an Apple Pencil double tap. A drawing brush set to an erasing blend mode stays in its drawing group.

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

To exchange editable circular text and tone patterns, keep the ink attachment with the drawing, or send the STAR archive. Ordinary CEL or DGA text keeps its original characters. A reader without these effects may show straight text or the original colors.

### Edit a vector line

Choose a control point subtool on an editable vector plane. Tap a span to add a point or split a line. Drag an endpoint to move it. Use an interior node to remove a point or change the corner. **Adjust point width** and **Adjust point opacity** use a horizontal drag starting on a node. Each release makes one undoable edit. Keep the ink attachment when sharing a line with varying opacity.

The connection, width, smoothing and pinch tools keep separate settings in each copy. Use **Pair nearby endpoints** when a single sweep should connect several pairs. You can simplify after connecting. With pinch enabled, the radius is measured along the line. The pressure option varies the affected length.

**Connect lines (Smart)** is the default. It starts with a 5 mm brush, an 8 mm gap and a 5 mm correction distance. Choose **Connect lines (Classic)** for the original connection controls.

Under **Correct joins > Connect to**, choose visible vector planes, this layer, selected planes, reference layers, the current group or the current plane. Sweep over both tips. On drawing and vector correction layers the active line extends to an unchecked guide. To adjust both sides, check the other plane in **Layers** before starting. Each line keeps its own color, width and brush. A locked plane can guide the join. Hidden planes and raster planes, including correction paper details, do not participate.

Enable **Correct joins** to fit a smooth cubic curve between tips within the pairing gap. STAR preserves a V by fitting its sides separately only if both tips are within four pixels of each other and their forward extensions meet within four pixels of each tip. More distant intersections use the smooth fit. For a T junction, the branch must reach the interior of the other line within four pixels in the forward direction at an angle of at least 30°. A line that has already crossed the other is left in place. **Correction distance** limits how much of each centerline STAR refits. Increase **End weight** to favor the original shape at the outer ends. STAR removes overlapping tips and inserts editable points along the fit.

On a single plane, **Connect lines (Smart)** joins two strokes into one editable line. STAR reads the width after pressure and other brush dynamics. When a tip tapers, it follows the stroke back to a steady section and uses that width at the join. A short correction can restore a longer taper without moving its centerline. Pressure changes farther along each stroke remain in place. If the brushes differ, the merged line uses the brush of the retained stroke, so texture and darkness can change.

Click the sliders icon beside **Join distance**, **Correction distance** or **End weight** to set an independent response to pressure, tilt, speed or random variation. Enable each input you need and adjust its minimum or curve. With **Correct joins** enabled, the highlighted portions of the original lines show the range that will be fitted. Keep the tip down and change pressure to adjust all selected pairs together. Lift to apply the change in one undo step. Cancel to keep the original lines.

Developer builds include **Developer > Pen pressure IR**. Distribution builds keep the pressure response and hide this panel. The panel shows the pressure weighting curve and a six-second trace of input and filtered pressure. Press in the test pad or drag the mouse vertically. You can use linear or logarithmic scales independently for time and amplitude. The default weight falls to −3 dB at 3 seconds, then drops by 20 dB per second. STAR normalizes the weights over the elapsed contact time, so steady pressure works even on a short tap. Bypass uses the unfiltered pressure for joins.

Adjust the two sliders to try a different response. **Save** keeps the settings for the next launch. **Set default** stores the current values separately. **Reset** recalls that default, or the factory values if you have never set one.

After erasing the middle of a material stroke, cover both cut ends with **Connect lines**. Set the gap large enough to reach both ends. The surviving parts keep their pressure and tilt information. Keep the brush attachment with the DGA when moving it to another STAR installation. The DGA also contains the editable native curves.

### Fill the selection or canvas

Choose **Edit > Fill with current color** or tap the bucket on the selection bar. With no selection, the command uses the page inside the active plane. Transparent color erases. A 50% selection applies half the normal effect. On a drawing bitmap, the plane supplies the line color. On a paintable mask, color reveals and transparency hides.

Choose **Edit > Advanced fill** to set the ink, opacity, blend, antialiasing, target colors, tolerance and area scaling. Enable **Fill enclosed areas only** for holes and broken outlines. Set the maximum gap in pixels. **Multiple references** can use visible layers, reference layers, checked material or the current folder. The extra layers supply boundaries. Only the destination changes. [Fill and gradients](reference/fill-and-gradients.md) explains the target choices and the difference between this command and the bucket tool.

### Gradients and boundary colors

On a color raster, drag a line to place the gradient. Select a stop below the gradient bar, drag to move it, or tap a gap to insert the current drawing color. Each stop can follow the main color, follow the sub color or keep a fixed color. The graph controls how that stop blends with its right neighbor. **New raster layer** paints the result above the active layer. Undo removes the new layer in the same step. The result contains pixels and the tool keeps its editable stops.

For a freeform gradient, draw two differently colored boundaries without antialiasing and tap between them. Choose how black and transparency participate. The tool uses the two colors with the most boundary pixels in each connected region. To ignore the black outline, set **Black boundary** to **Boundary only**. A short stroke of a third color can be excluded by the two-color limit.

### Underpaint enclosed artwork

1. Work on an editable color raster below the line art. In **Layers**, check just the trace planes to use as boundaries, or check a whole layer or folder to include its eligible planes.
2. Choose **Fill area > Enclose and underpaint · checked layers**. This preset excludes the editing layer, locked layers and paper. Turn off the locked-layer exclusion to trace a locked drawing.
3. Draw around the intended silhouette. The lasso includes the line art and enclosed transparent holes. A gap open to the outside can leave the interior unfilled. Reduce **Close gap** if adjoining spaces merge. Change the target color category to handle a white background differently.
4. For **Enclose and erase**, mark the source as a reference layer. Erasing affects the active raster. To use the same checked layers for both operations, change the reference source.

**Close gap** also handles staggered line ends. Check the opening at drawing resolution. The checked-layer preset starts at 20 pixels. If a thin air channel fills in, reduce the gap or compare the result with **Fill narrow passages** off. A small blank entirely enclosed by real ink remains part of the silhouette.

### Attach filters to a layer or group

Read the name beside the layer icon. Select its filter button or choose **Filter > Layer filters**. Open a row for its controls, drag sliders to preview, choose discrete options from the list and use the color wheel for tints. Curve and gradient nodes have movable stops. Disable a node to compare results or change the order to run the top item first. Apply commits one undoable change. Cancel leaves the drawing intact.

Use the mask control in each expanded row to paint coverage or select a linked source. A mask created from a selection limits the effect to that region. Disable or invert that mask independently of the layer mask. A filter on a folder changes the composited contents. **New adjustment layer** operates on the image below it. The [graph guide](spider-effects.md) explains which data survives a working save and when the preview can reuse earlier operations.

### Layers, masks and liquify

The layer label colors the row. A fixed-color trace plane starts with its line color as the label. **Monochrome layer color** uses CIELAB lightness (L\*, D50) after combining all visible planes. Black maps to the chosen tint and white stays white. It preserves opacity and the original plane colors. Turn it off to see the original colors again. The reference, draft, layer lock and transparency lock controls are independent. A draft stays available while drawing and is omitted from a motion check. Hover over the blending mode or label and turn the mouse wheel, or swipe the closed selector with a finger or pen. Open the list to choose directly.

The frontmost trace plane appears first. Drag a row toward the top to move it in front. The toolbar stays above the scrolling rows. Collapse a folder or a vector layer to hide its children. A single ordinary raster plane shares its layer row. Open the row settings to rename a layer. Use **New empty folder** and drag items into it, or group adjacent unlocked layers and folders at the same level. Dragging with Option or Alt copies a supported item. **Pass through** lets the members blend with artwork below the folder. A different blend mode combines the members first.

Right-click a vector plane to delete it or **Merge plane down**. The lower plane supplies the ink for the incoming lines. On a layer row, choose **Merge down**. Vector layers combine matching plane types and colors and keep other planes separate. **Rasterize and merge down** puts vector artwork onto a lower raster. Merging a raster onto a vector is disabled. **Transfer** keeps the upper raster layer empty. [Layer details](reference/layers.md) cover drawing and correction bitmaps.

Drag a layer or folder opacity slider to preview the change on the canvas. Releasing the slider creates one undo step. Inside Layer properties, **OK** applies the preview and **Cancel** restores the original. Hiding the drawing layer keeps the shadow button in place.

New raster and vector correction layers cycle through cyan, pink and yellow paper at 50% opacity. The paper is part of the correction layer.

Create a mask from the selection or start with the entire layer revealed. Click the mask thumbnail to enable it, select only its owner and paint the mask. Paint reveals and the eraser hides. Click the artwork to return to it. Shift-click the mask to toggle visibility without switching the drawing target or changing checks. A linked mask can be enabled this way. Bake it to paint on it. **Apply mask and rasterize** converts the visible result to pixels.

Command-click or Ctrl-click a layer thumbnail to select its original alpha, ignoring its own mask and opacity. Use the mask thumbnail to take the mask coverage, even when disabled. A 50% selection applies half the stroke or erasure to color pixels and opacity-aware ink. An 8× one-bit layer distributes coverage across its 64 samples per pixel. The vector eraser still cuts paths using the selected geometry rule.

Choose **Mask from drawing, layer or folder** and select another drawing in the cut, a layer or a folder in this drawing. Use alpha, Lab lightness or one RGB channel. The lightness mask uses D50 L\* divided by 100. Lightness and RGB include the source alpha once. **Invert** reverses the resulting coverage. **Live link** follows edits to the source. Turn it off for a snapshot, or choose **Bake mask** later to keep the current coverage as an editable mask. If the source goes missing, STAR keeps the last result.

Check a mixture of folders, layers and individual vector planes to edit them together. To leave a black line alone, make a color plane current before checking other color planes. **Liquify** and **Free transform** offer **Inside selection** and **Entire canvas**. The latter ignores the selection boundary for this operation. To let selection commands such as delete, copy and cut use the whole drawing whenever there is no selection, set **Settings > Workspace > Without a selection > Entire canvas**. This preference is off by default.

For **Liquify**, choose the editing plane, the current layer, selected layers or all visible unlocked layers. Check layers before using the selected scope. Drag to push, expand, pinch, move sideways or twirl. On an 8× raster drawing or correction layer, these operations move the original one-bit samples and preserve each plane’s line color and the correction paper. Vector detail controls how closely new quadratic spans fit the deformation. Start at 1/16 px for fine lines. On repeated pushes, STAR can split a tight bend into several editable curves to keep it within tolerance. The coarser settings usually generate fewer spans. Raster and vector changes made in one gesture undo together. The automatic backend chooses between CPU and GPU sampling when both are available.

### Calibrate a tablet and check latency

Open **Brushes > Pen pressure** or **Tilt calibration** in preferences. **Auto-switch** follows the tablet over the test pad. Plugging in a device while the panel is open refreshes the list. Choosing an entry manually locks the selection until you re-enable automatic switching. **Apply** saves the edited curves and side-button choices from the current visit. **Cancel** discards the edits. A recognised model uses its own response, then a vendor curve if present, then the generic curve. The device list and the availability of a driver version depend on the operating system.

Test the pen end and side buttons over the pad. **Eraser · Driver setting** honours the reported eraser. A driver that sends a bare side button can use the hold options. Press it before touching down to erase for that contact. A side button mapped to a keyboard key by the driver follows the keyboard binding. A dash beside barrel rotation indicates that the event supplied no usable rotation information.

Double-tap with the pen tip when using Rotate to reset the angle. **Reset rotation on double shortcut press** is also on by default. Two presses of the Rotate shortcut within half a second reset the rotation.

Switching between visible, unlocked vector drawing layers reuses coverage tiles for the current drawing in both antialiased and pixel views. The line index follows the selected layer. Showing a hidden layer changes the composite and requires a new preview. These edit buffers belong to the active drawing.

Open **Brushes > Input details** after a continuous stroke. On iPad and Android, **OS sample rate** counts points including those coalesced into a single delivery. **OS delivery rate** counts batches. **History / samples** shows the extra points and the total. A pen can supply two measured points per callback, so 120 callbacks per second can contain 240 points. Predictions and interpolated points are excluded. If the platform supplies no batch counts, the tab shows the event rate. **Presentation rate** measures canvas updates separately. These values alone cannot establish the sensor's maximum sampling rate.

To compare latency, draw twice with pen stabilization off and twice at your usual level on the same canvas. Use **Brushes > Input details > Export CSV**. Each row reports one contact, newest first. The first-ink interval starts at press dispatch. Packet-to-submit timing starts at enqueue and ends at the corresponding canvas submission. The screen scanout and any driver activity before the native event are outside that interval. Stage maxima can occur on different frames. The CSV omits file paths, pen positions and pressure samples.

Use **Color chart** to edit swatches or import an RCC or CCF. Use the batch panel to choose drawings in the active project and review the computed changes before applying them. If a drawing changed while the job was running, preview again. In page settings choose paper and scale for the drawing or Xsheet. Printing uses the system dialog on Apple platforms and Windows. The Unix print path opens the exported PDF in a viewer.

Color sliders support HSV, HSL, RGB, Lab and CMYK. Changing a view's model preserves the active color. Lab uses D50. With a supported CMYK proof profile, the CMYK sliders use its transform. Without one they show a mathematical estimate, unsuitable for press approval.

**Color profiles & preview** assigns RGB working data and optionally simulates a proof profile. macOS uses ColorSync and the current display profile, with a separate transform for UI controls. Windows and Linux target sRGB and can use Little CMS when linked. Choose an intent, black-point compensation and preview state. Session preview is temporary. **Save with project** stores the ICC bytes and options in the project metadata. PNG export embeds the saved working profile when present. Proof colors stay out of native drawing pixels.

The hue wheel, drawing swatches, line colors and layer tints follow the artwork preview. Gallery thumbnails and interface settings use the display color space independently. Use **Choose color** to edit a swatch with the wheel and triangle, RGB sliders or a six-digit hex value. Motion checks reuse a GPU lookup table derived from the active display transform for large images.

Choose the control-point inspector and click a span on the visible drawing plane. Blue circles mark endpoints, the orange square marks a quadratic control and the purple ring marks a selected variable-width key. Use the tool property arrows to step through lines, spans and keys. The inset fits the centerline and its controls independently of page zoom so short spans stay legible. Coordinates are in sixteenths of a pixel from the layer origin. The panel shows the raw half-width bits and multiplies the base width by the key scale to display local width. Inspection works on visible locked planes, leaves history unchanged and keeps the markers out of PNG and DGA output.

### Correct lines and transform a selection

**Connect lines**, **Smooth line** and **Line width** accept a freehand brush, rectangle, polygon or lasso in **Tool properties**. Brush pressure changes the covered width. View synchronisation holds the on-screen diameter constant. To finish a polygon, tap the first vertex, double-click, press Return or use the confirmation button on the canvas. Between vertices, Escape or a secondary click removes the last point.

| Tool | Controls |
| --- | --- |
| Connect lines | Cover the two ends. Set gap and connector width, or gather the ends to one point. Adjust the reach of width blending and optionally smooth the result. |
| Smooth line | Set strength, corner smoothing and whether to process the entire line. This edits an existing stroke independently of pen stabilization. |
| Line width | Add or subtract a width, multiply or reduce by a factor, or set the target width. The whole-line option extends an edit beyond the selected section. |
| Push line | Set the grab radius and strength. Fix both ends, fix the far end or free the ends. Moving the entire line disables the strength control. |

The DGA eraser can cut the touched area, delete a stroke or trim to intersections. A lost focus cancels the active gesture. **Batch edit lines** applies the selected width, smoothing or color operation to a group of drawings. Use **File > Export > Image sequence** to create a separate delivery with per-track images such as Targa and a CoreRETAS sheet.

In **Batch > Lines**, select the target planes and turn on **Change plane visibility**. Choose **Show** or **Hide**, then **Matching** or **Others**. To hide color traces and keep the main lines, target the main lines and choose **Hide** and **Others**. Locked planes stay unchanged. Leave width, color and smoothing off to change visibility alone. Review the preview before applying.

Choose **Edit** beside a drawing category. **Drawing** shows the source on the left. **Output preview** on the right updates as you change the drawing method, line width, exported layers or main ink. Motion checks, drawing previews and finished images use each drawing plane's color. A main ink override applies only to the output.

Scroll or pinch over either image to zoom about that point. Drag to pan both views together. The slider runs from 50% to 3200% relative to the fitted page, doubling the zoom every sixth of its length. Double-click either image or use the fit control to return to the whole page. At high zoom you can inspect the delivered raster pixels. Plain vector pages redraw the visible region at display resolution.

In **Free transform**, all eight handles scale uniformly. Hold Command on Apple platforms or Ctrl on Windows to move a corner for perspective or move a whole edge by its midpoint. Keep the quadrilateral convex. The blue handle rotates the artwork. The orange handle adjusts the frame orientation. Drag the cross to move the pivot independently. Option or Alt adjusts only the frame. The on-screen controls also work without a keyboard.

When you move a layer or selection, the preview snaps as you drag. It uses whole pixels if any 1× artwork is selected and eighths of a pixel for an 8× bitmap alone. Rotation and scaling stay continuous. In a transform, an arrow first aligns only its own axis in the direction pressed. Once aligned, each press moves one canvas pixel. For example, Down moves (1.5, 0.5) to (1.5, 1) on the whole-pixel grid, then to (1.5, 2).

After you release a handle, STAR prepares the current transform in the background. Drag again to revise it. Choose **OK** to apply the result or **Cancel** to leave the drawing unchanged. The preview remains visible until the full-resolution drawing is ready.

Set these keys under **Key mapping**. A handle or rim has priority when hit. Elsewhere a configured temporary action still works. Panning leaves the transformation open. An editing gesture on transformed artwork commits the transformation first, so the two edits can be undone separately.

For a project on a network volume, save explicitly to publish your edits. Automatic recovery can keep a local checkpoint without writing back to the share.

When saving, STAR captures the current revision for background encoding. A stroke added during a write belongs to the next save. If another program edited the original, compare the versions before replacing it. For a rendered copy choose **File > Export > PNG**. The [output settings](exports.md) control the selected region, included layers, alpha, profile and scale. The light table and interface stay outside the image.

**Settings > Workspace > DGA minimum width** affects the previews embedded in a DGA save. Automatic mode reads the original full-page tag, then checks the original drawing before edits. It renders with the minimum width off. If the decoded pixels differ, it tries the native minimum. The second choice requires equality for every embedded image. The default remains off when both settings work, when neither works or when there is no usable preview. The first save performs this work on its background thread. Further saves reuse that drawing’s setting. Choosing an explicit value skips the comparison. This preference changes neither editable widths nor PNG output.

## Exposure formats and production

Use **Undo sheet** and **Redo sheet** for the active timeline. Saving an individual drawing or exporting an image leaves the Xsheet unsaved. Save the project to keep every timeline.

| Format | Supported behavior | Boundary |
| --- | --- | --- |
| SXF | Both banks, labels, holds, blank and inbetween symbols. Preserve native sections during exposure edits. | A cell stores at most eight encoded bytes. Choose the correct code page. |
| CLIP | A still has no timeline. Animation folders hold shared cels, and each timeline has its own start, duration, frame rate and exposure keys. | STAR preserves the original fractional playback rate while the SXF grid uses whole rates. Shots shorter than four frames have extra grid cells. The CLIP retains the original duration until an exposure uses those cells. |
| [XDTS](https://www.celsys.com/en/xdts/) | Direct open projects the selected table into both banks. **Import XDTS** updates only the selected bank. Standard export reuses that bank's template when available, including other tables, camera, dialogue and marks. | Bank import requires matching duration, ordered track names and an explicit exposure field. **Export fresh XDTS** writes one fresh version 10 table. Native audio and drawing assets stay outside it. |
| ATS v1 | Open `.ats.json` explicitly, associate a same-stem sidecar next to a sheet or choose **Link ATS**. **Drawing assignments** filters by track, person, role or status. It counts unique drawings, supports batch assignment and completion, and can save the ATS or a copy. | An assignment copy retains the source timing. Save current exposure edits separately as SXF. An incompatible sidecar leaves the native sheet usable. ATS references to other projects are not opened. |

XDTS uses zero-based table selection and a default playback rate of 24 fps for a new sheet. Studio projects imported timing into the native range of up to 100 tracks and 6,000 frames. A shorter-than-four-frame source opens with blank padding. Export through the template preserves the original duration. Choose an independent export after editing the padding. Ambiguous tracks, duplicate JSON keys and unsupported combinations of native marks reject the conversion. Studio preserves supported JSON field values. Integer tokens must fit a signed or unsigned 64-bit field. Decimal and exponent tokens use binary64. Spacing and the lexical form of numbers can change.

## Light table and review

Use the eye in the panel toolbar or **Ctrl + T** to toggle all light-table references. The factory Apple profile also accepts **Command + T**. In the standard workspace, **Light table flipper** opens and closes the strip of registered references. **Follow key** uses the Xsheet icon in the light-table toolbar. The pin in the header controls the panel itself.

**Clear all light tables in this project** removes both shared and per-drawing registrations and turns off automatic following. Click the same button again to undo the clear before changing the registrations or file mappings. Drawing files and correction links stay intact.

The upper light-table list belongs to the active drawing. It includes references that follow the sheet. The lower list is shared across drawings. Choose one reference or all and drag horizontally over the opacity value. Use the registration controls for neighboring drawings and the settings for initial opacity, falloff and how to handle existing references. Extra onion-skin slots are available on the timeline. In the standard and compact panels, the chevron beside either heading folds just that list. Folding leaves registrations, visibility and numbering intact.

The nearest sheet is at the top of the list. Drag **Current cel** to position it among the references. Its row stays in the list and has independent visibility, **Half** and opacity controls. Each drawing remembers its own settings. New references start behind the current cel. Use **Multiply light-table references** on the toolbar to set the default blend. It starts on. A row switch overrides that default for just this placement.

Click a reference name or thumbnail to select it alone. Command-click or Ctrl-click to add or remove one registration. Shift-click selects a range in list order. Hold Command or Ctrl with Shift to extend the selection. The range can span both expanded sections and skips the working sheet. You can also use the checkboxes. Press **L** to transform the selected references together. You can place the same cel or pinned image several times. Within a section, the panel numbers repeated rows in display order. Moving, hiding or deleting one placement leaves the others alone. Editing the source drawing updates every placement.

Drag a cel or gallery image from STAR onto the canvas or Layers. The canvas shrinks before the sheets fan downward. The bottom gap on screen inserts the new sheet at the top of the list, closest to you. The top gap places it behind the stack. Aim between two named sheets for an intermediate position. Dropping or cancelling restores the original view. Dragging directly onto the light-table panel shows only an insertion line. You can also move a reference between the drawing and shared sections.

Select a reference and choose **Mono** or **Halftone** in the expanded toolbar. Click the colour chip beside the mode to preview a tint with the wheel, sliders, swatches or a six-digit RGB value. **OK** applies it to that reference. **Cancel** restores the previous view. Returning to full colour keeps the chosen tint for the next switch. The drawing colour and other references stay unchanged.

As you flip through the light table, each cel keeps its position, rotation, scale and mirror setting on the starting drawing. Draw where you see the line. STAR saves the stroke in that cel’s own coordinates. When you return to the starting drawing, the new stroke lines up with the other references.

Turn on **Show all** in the panel or flipper to keep other references visible while flipping, including number-key paging. The drawing at the front is displayed at 100%. The starting drawing joins the other references in the background. Each reference keeps its own tint and opacity. Turn the option off for one drawing at a time. With light-table inspection bound to Alt or Option, **1** always means the starting drawing. **2** and higher walk each visible placement in the per-drawing list and then the shared list. Repeated placements use their own transforms. The automatically followed key goes last. Interleaving inserts the starting drawing between references. Moving the current sheet in the stack changes depth but keeps **1** assigned to it.

CLIP stores the shared and per-cel light tables with native layer identifiers. The order, current sheet, opacity, visibility and placement travel with the document. STAR stores additional settings such as per-reference Multiply in the same file. Other editors may discard these settings on save.

Save the project to retain the light table, reference transforms, onion-skin colors and registered offsets with the sheet. Personal panel arrangements and gesture choices stay in application settings.

### Position a reference

Press **O** to move an image material layer. To move a video behind the drawing, go to a frame where it is visible and choose its V track in **Tool properties**. Drag a corner of the blue frame to scale proportionally. With **Keep ratio** off, drag the middle of an edge to change the width or height along the material’s own axes. Drag the blue handle outside the frame to rotate.

Press **L** to move the checked light table drawings as a group, or pick a visible image material or video from the list. Drag the circle to rotate, or hold Command or Ctrl while dragging the circle to scale. The eight handles also scale uniformly. Drag the cross to reposition the small frame and pivot together. Option or Alt moves the frame alone.

Dragging a reference, image material or video allows fractional placement. Use the arrow keys for single-pixel steps. If the chosen axis is between pixels, the first press moves to the next whole coordinate in that direction. The other axis stays where it was.

In **Tool properties > Quick align**, tap one of the nine points. A corner, an edge midpoint or the center of the source meets the same point on the paper. The source returns to 100% size with no rotation, flips or perspective. Each checked sheet aligns using its own size. **Reset** restores the placement from the start of the tool session.

Choose default positions in **Settings > Light table > Default alignment**. Light table, reference video, image layer and drawing tracks each have their own grid. A default applies to new placements and leaves existing reference positions alone. Drawing tracks use the chosen point when cels have different sizes. Centering a 3340-pixel cel on 3486-pixel paper leaves 73 pixels on each side. An odd difference leaves the extra pixel at the right or bottom. This keeps the linework on whole pixels.

In either tool, use **Tool properties** to choose what dragging and clicking do. You can move or rotate by dragging and set the pivot with a click. Enable two-finger move, scale and rotation separately. When all three are off, two fingers navigate the canvas. Use the controls below to flip the reference, set the pivot, adjust horizontal and vertical scale, enter an angle or X and Y position, or fit the reference to the canvas or camera frame.

The last visible position stays in place when you release, lose contact, press Escape, close the controls or switch tools. **Reset** returns to the placement at the start of the current adjustment. Moving a video leaves its timing and source file unchanged. Save the working project to retain the placement.

### Follow and align references

Follow-original uses the current exposure and the original binding recorded for it. When a manual ATS path refers to a moved cut, STAR looks for an unambiguous match among the loaded drawings. Verify missing or ambiguous links before aligning.

With **Set opacity automatically** enabled, a newly followed key uses the initial percentage for each drawing. A manually adjusted follow row keeps its own opacity when you switch drawings or restore the session. The table-wide percentage still applies. Registering previous and next drawings uses the falloff for each successive distance.

For rotation and scale alignment, choose two references when the table contains more than two. The default uses their current placement. Enable **Four-point alignment** to mark two corresponding landmarks on each drawing, preview the interpolated placement and apply it to the references.

In **Settings > Light table**, enable **Apply 1/2 without choosing a ratio** to place the two references halfway between their current positions. Four-point alignment still requires the four landmarks and applies the midpoint after the last one. With the option off, edit **Inbetween ratios** to add, replace, delete or reorder fractions. The first three appear as shortcuts where space permits. The complete list is in the dropdown. For example, adding `2/6` selects an existing `1/3`. The list accepts up to 64 distinct values from 0 through 1, with denominators from 1 to 10,000.

**Light table > Pin file** attaches a read-only CEL or DGA snapshot. For a shared folder, use a path already mounted on the computer. On focus return and **Check now**, a background task compares the external bytes with the last version seen. **Update** replaces the pinned version explicitly. An unreadable or invalid replacement leaves the prior version available. File version numbers describe this editing session.

[ReviewBoard](../include/retas/studio/review.hpp) implements concurrent proposals, per-asset grants and explicit review in memory. A submission retains its base version. Publishing requires review against the current head. A diverged branch needs an explicit replacement decision. This API expects a caller to supply authenticated principals. It does not provide a network listener, authentication service, persistent repository or a distributed writer lock.

## Preferences and command-line options

Choose **Follow system** to switch the light and dark themes with the device. On iPad and Android, **Lock canvas orientation** is the first switch in **Settings > Display**. The artwork stays in the same physical direction while the panels turn with the device. STAR holds the previous view at its original proportions during the transition.

Under **Background image**, choose an image and click **Adjust background image**. Drag the crop frame or its preview and scroll or pinch to zoom. Adjust blur, image opacity, overlay color and overlay opacity. A black overlay darkens the background. Use the trash button to clear it. **Save settings** keeps a local PNG up to 4,096 pixels on the long side and leaves the original file intact.

Choose a glass tint and opacity for each appearance. **Extra control blur** adds to the panel blur. **Control glass opacity** sets the tint strength for tabs, switches and rows. Selected items retain an accent. Short icon switches have a fixed track. Technical labels sit beside the switch.

Under **Thumbnails**, set the size for the filmstrip, layers, timeline and gallery separately. **Fit artwork** enlarges the area with painted pixels, leaving a small margin. Turn it off to compare whole pages.

**Xsheet color** follows the application theme by default. Choose **Light**, **Dark** or **Custom color** to set the grid independently. For a custom paper color, use a swatch, the RGB sliders or a value such as `#DFF5EA`. The main sheet and sub views share this choice. Scans, artwork and exports keep their original colors. Choose **This session** to try either setting until you quit.

**Settings > Performance** sets separate memory limits for film and motion sources, composited exposures and thumbnails across open projects. Set a value to zero for automatic sizing. Automatic film and exposure limits follow paper size, prefetch distance and frame rate. A manually entered limit takes precedence. Configure the disk cache directory here. During motion playback, a missing disk image triggers a render of that exposure alone. The previous picture stays visible while the replacement is prepared. The default Mac cache is `~/Library/Caches/STAR`.

**GPU playback compositing** applies to newly prepared exposures. STAR mixes layers and reduces the result on a supported GPU. It falls back to a CPU implementation if the compute pipeline is unavailable. Check the count for the latest batch in performance settings. A reused exposure requires no new dispatch.

The default full-resolution set includes the active drawing, visible references and adjacent exposures. **Entire cut** requests additional previews within the available budget. Opening a large cut can require more memory than the cache limits. Native tiles, history, active surfaces and in-flight work have separate owners. Closing a project releases its disposable previews, including cropped video frames. The renderer finishes its current job and exits. A remaining project can start a new renderer as needed. Its open drawings and undo history stay available. Unchanged disk entries can still speed up a later open.

The settings directory is `~/Library/Application Support/STAR` on macOS, `%APPDATA%\STAR` on Windows and `$XDG_CONFIG_HOME/STAR` on Linux and FreeBSD, with `~/.config/STAR` as the fallback. It holds preferences, layouts and session data.

Click **Full / Thumbs** in the status strip to see retained full images, thumbnails, pending jobs and pixel payload sizes. The full-size count includes raw preview pixels and their display RGBA buffers. Thumbnails have their own total. Documents, history, shared memory, temporary compositions and GPU textures are outside both counts. You can change residency here and persist it through **Settings > Save settings**. An explicit `--preview-bytes` takes precedence.

The **Memory** readout in the footer combines the app and available renderer process figures. It opens background tasks for the breakdown. After closing a project, the operating system can continue to count freed memory until it reclaims those pages. Shared pages may contribute to both processes. On iPad the renderer runs in the app process.

Under **Settings > Display > Glass**, the default **Docked panels and pop-ups** lets the background show through panels such as **Sub Tool**, **Tool properties** and **Layers**. Choose **Pop-ups only** for opaque docked panels. The initial frost is 2.5 pt, index difference 0.128, caustic intensity 0 and bevel radius 16 pt. **Rim tension** controls the raised edge. A value of zero gives a round edge. **Daylight spectrum** samples the white component at 3, 5 or 15 bands. Use **Fast** for fewer samples, **Balanced** for a finer transition or **Realistic** to separate narrow highlights. Set the index difference to zero to turn off dispersion. Glass affects only the interface. **This session** keeps changes in memory. **Save settings** writes them to the local settings file.

Set glass color and opacity separately for the light and dark themes. At 0% the background still refracts. At 100% the surface takes the chosen solid color.

### Measure pen submission in a development build

Configure Studio with `-DRETAS_STUDIO_NAVIGATION_BENCH=ON`. Run `STAR --benchmark-pen folder` with a copy of a cut and a `pen.json` manifest in that folder. Use filenames relative to that directory, with no subdirectories. Supply a local input profile and brush library. The preset IDs must exist in the profile and the material brushes must be available.

```json
{
  "project": "sample.zip",
  "drawing": "A0001.dga",
  "input": "input.json",
  "brushes": "brushes.msgpack",
  "presets": ["stylos/PEN/0", "stylos/PEN/1", "stylos/PEN/2"],
  "layers": ["vec", "rgb", "draw", "fix"],
  "count": 641,
  "rate": 200,
  "result": "stroke-times.csv"
}
```

The runner opens a fresh working copy in memory for each combination. The targets are vector, RGB raster, 8× one-bit drawing and 8× one-bit correction. Use a new output name. Each row records the time in milliseconds from enqueueing a simulated pen point to the first GPU submission that includes its ink. Points sharing a submission keep their own start times. Group rows by `run` and compute percentiles from `elapsed`, including the press and release. This measures the software path through the drawing engine and renderer. Physical input delivery and display scanout require separate measurements.

### Desktop command line

Run the desktop executable next to `retas_render_worker` and `retas_extension_host`. Windows uses `.exe` suffixes. The macOS app contains all three. Launching without a path opens the home screen. With session restoration enabled, use **Continue last work** there.

```sh
build/studio/STAR --demo
build/studio/STAR "/path/to/cut" --vertical --light
build/studio/STAR "/path/to/cut.xdts" --table 0
build/studio/STAR "/path/to/shot.clip"
build/studio/STAR --demo --plugins build/studio/sdk/examples/plugins --enable-plugin studio.sample.guides
```

| Option | Effect |
| --- | --- |
| `--compact`, `--language zh-Hans`, `--input path` | Select compact mode, an initial language (`zh-Hans`, `ja` or `en`) or an input preset. |
| `--vertical`, `--light` | Override the initial layout or theme |
| `--inspect` | Start with inspection on supported drawing planes. Can be combined with `--demo`. |
| `--stylos-platform win32` or `--stylos-platform mac-i386` | Select arithmetic for the pen, vector eraser, line push and width. Defaults to Mac i386 on macOS and Win32 elsewhere. |
| `--vulkan`, `--no-vsync` | Request Vulkan or immediate presentation when supported |
| `--threads N` | Set the worker's maximum band count. Zero uses hardware concurrency. |
| `--preview-bytes N` | Target for unpinned full-size previews together with the visible working set. Pinned images can exceed it. |
| `--code-page N`, `--table N` | Select the native text encoding, default UTF-8, or the zero-based XDTS table |
| `--history N` | Explicit undo depth per drawing and for the sheet. Zero disables recording. |
| `--settings path` | Choose the application preference file. The default uses the platform's app configuration directory. |
| `--plugins directory` | Select an extension directory for this launch, overriding the saved or automatic folder. |
| `--enable-plugin id`, `--trusted-plugin id` | Enable one specified module in its own process or explicitly opt in to running it inside the editor |
| `--capture new.ppm` | Render a hidden window and read back one frame to a new PPM path |
| `--check-playback N` | With a temporary profile, present N animation frames and report frame rate, skipped frames and presentation intervals. Without a path this uses the sample cut. |

## Check a local cut

Use a local copy to compare a cut before and after delivery. For example, run `--check-playback 240` on a 24 fps clip to measure ten seconds of presentations. A skipped frame means the playhead advanced past an exposure frame before it was presented. For exchange checks, also open the output in the receiving application.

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
