# Editing a STAR cut

[中文](editing.zh.md) · [Request protocol](operations.md) · [Advanced Time Sheet](advanced-time-sheet/README.md)

Start with `system.describe`. It filters method names by the caller's grants and the running host. The `methodGrants` object lists the base grants for each available method. Commands, file operations and some arguments impose further checks. The same method names work in a module's `star_host_v2::call` and the local [Python client](python/star_sdk.py). Pass `session` from `project.get` to every cut request. All positions are zero-based unless stated otherwise. An argument followed by `?` is optional.

## Choose the right snapshot

| Edit | Read first | Include in the write |
| --- | --- | --- |
| Active artwork | `document.get` | Whole `target`, including the view and mask stamps |
| Timing, films, media, paper | `project.get` | `timeline` and `revision` from `timingRevision`. Python `at_time(method, snapshot, **args)` supplies both |
| Stage | `stage.get` | Its `revision` |
| Light table | `light.list` | Its `revision` and optionally `owner` to check the active drawing |
| Production | `production.get` | `project`, a unique `request` and the required revision or field preconditions |
| Workbench | `project.get` | `navigationRevision` and any domain stamps below |

Re-read after changing the active drawing, undoing, switching timelines or receiving status 3. A drawing ID addresses pixels in this cut. A registration addresses one placement. An ATS key identifies a task across repeated exposures and number changes. Never substitute a row index or drawing number for one of these IDs. Keep the revision on subsequent pages, following `next` until it is null.

## Prepare light tables without moving the canvas

Use `timeline.read` for queries and also `timeline.write` for changes. The demo host example additionally needs `document.read` to resolve the drawing IDs.

Set a shared `STAR_SDK_TOKEN`, configure the Python path as in the [startup guide](README.md) and start `star_sdk_host --demo --sdk-port 41972 --sdk-grants document.read,timeline.read,timeline.write`.

```python
from star_sdk import Client

star = Client(41972, "inbetween")
star.context()
ids = {int(r["number"]): r["drawing"] for r in star.drawings() if r["track"] == "A"}
table = star.lights()
star.edit_lights(table, [
    dict(op="add", table=ids[n], scope="drawing", drawing=ids[source], set=dict(opacity=50))
    for n in (2, 3, 4) for source in (n - 1, 5)
])
print(star.lights(drawing=ids[3])["references"])
```

For a live rule on a fresh demo cut, recreate the client and ID map above and use the following transaction in place of the additions. It puts the previous drawing and A5 on each visited drawing's own table. A held frame does not consume an interval.

```python
star.edit_lights(star.lights(), [
    dict(op="follow", slot="before", mode="relative", offset=-1, set=dict(opacity=30)),
    dict(op="follow", slot="after", mode="fixed", drawing=ids[5], set=dict(opacity=50))
])
```

### Registrations and tracking

`light.get` and `light.list` accept `table?,owner?,scope?,offset?,limit?,revision?`. The default `table` is the active drawing. `owner` is a precondition on the current view, even when `table` names another drawing. Use zero to check a blank exposure. Both scopes include hidden rows, in panel order, with at most 1024 rows per page. `drawing` is local to the addressed table and `shared` belongs to the cut. A result includes `working`, the display settings, `references`, the caller's `follows`, `revision`, `total`, `next` and `cursor`.

`light.batch {revision,owner?,table?,operations}` applies 1–256 operations in order. One failure rolls back all registrations, order, styling, working-sheet settings and rules in that request. Each operation can override `table`. The response describes the outer table. For a single change omit `op` and use `light.add`, `light.update`, `light.replace`, `light.move`, `light.remove`, `light.set`, `light.clear`, `light.restore`, `light.follow` or `light.align`.

| Operation | Fields and behavior |
| --- | --- |
| `add` | `drawing,scope,set?,gap?,above?`. A drawing cannot register itself on its own table. |
| `update` | `scope,drawing,registration,set`. Change only specified properties. |
| `replace` | Same three identifiers and `replacement`. Preserve the registration and pose. Use another unpinned drawing on the same track and bank. |
| `move` | Same identifiers and `to,gap,above?`. Count the insertion gap before removing the row. At the working-sheet gap, `above:true` puts the row above the drawing. |
| `remove` | Same identifiers. Other placements of the drawing remain. |
| `clear`, `restore` | `scope` clears one list. Omit it on the current drawing to clear both visible lists including their hidden rows. `all:true` clears all tables. Restore that snapshot only while `canRestore` is true. |
| `set` | Patch `working:{above,opacity,visible,half}`. On the current table also set `opacity,hidden,showAll,onion,colorOnion,earlier,later,steps,followOriginal,originalOpacity`. Use distinct signed nonzero onion steps. |
| `follow` | `slot,mode,scope?,set?`. Declare on the current drawing. The default scope is `drawing`. |
| `align` | `pair,fraction,points?`. Preview with `light.alignment` before applying. |

Row `set` accepts `opacity` (0–100), `visible`, `flipX`, `flipY`, `mode` (`color`, `monotone` or `halftone`), `tint` (RGB24), `multiply` (boolean or null for the default), `pose:[a,b,x,y]` and `warp` (nine row-major coefficients). The pose maps a point `(u,v)` after the warp to `(a*u-b*v+x,b*u+a*v+y)`. Both maps must be invertible. `light.page {table,registration?,opacity?,revision?,offset?,limit?}` reports the paging transform and composited reference placements for the current working drawing.

`light.import {revision,table?,owner?,scope,path,gap?,opacity?,above?}` requires `file.read`. It pins a decoded copy of an external image and returns its `drawing` and `registration`. Import is a separate operation.

Each tracking slot belongs to the caller and activation. Use `fixed` with `drawing`, `relative` with signed `offset` and optional `bank,track`, or `original` with optional `track`. An explicit bank or track permits offset zero. In an unbound view, a relative slot without a track or bank uses the adjacent drawings. Unavailable endpoints, self-references and duplicates do not create rows. Supply `scope,drawing,registration` to explicitly bind an existing row. An unrelated manual placement is never adopted. `mode:"off"` stops a slot. Add `removeGenerated:true` to remove surviving placements created by that rule. Stop before changing scope. Rules expire on unload or cut closure. Stored placement data follows the native save policy.

For alignment, pass two ordered `{scope,drawing,registration}` entries and `fraction` in [0,1]. With no points, STAR uses the final placements in paper-centred physical units. A common translation, rotation or uniform scale cancels. Rotation follows the shorter arc, scale varies geometrically and their combination follows a logarithmic spiral. With `points:[[x0,y0],[x1,y1],[x2,y2],[x3,y3]]`, mark two distinct source-pixel landmarks on each drawing in matching order. The preview returns both placements without modifying the cut. Apply against its revision.

## Edit artwork

Queries need `document.read`. Writes also need `document.write`. Each method below takes the active `target` unless stated otherwise. Use stable IDs from `document.get` for groups, layers and planes. Read the returned target before another write. An open modal, uncommitted gesture, protected owner or unsupported format can prevent publication.

| Method | Arguments beyond the target |
| --- | --- |
| `document.families` | Query the allowed creation and conversion codes in `layers,planes,convertLayers,convertPlanes` for the current document and layer. |
| `document.layer` | `op:"create"` with `name,family?,gap?,depth?,color?`. Use `convert` with `family,name?,keep?,depth?` or `mergeSame,mergeDown,transferDown,mask.apply,monochrome.toggle`. `tone` takes `set:{enabled?,shape?,source?,frequency?,density?,degrees?,offset?}`. |
| `document.plane` | Create with `name,family,color?,gap?`. `rename,color,visible,opacity,label` take `value`. `move,duplicate` take `gap` and optional destination layer ID `destination`. Also supports `delete,mergeDown,mergeSame,convert`. |
| `document.group` | `create` takes `name,parent?,empty?`. Existing groups take `id`. Use `move,duplicate` with `parent,gap`, `ungroup` or `rename,opacity,blend,label,visible,mask.enabled,mask.inverted` with `value`. Root parent is 0. |
| `document.protect` | Also requires `protection`. Supply `kind` (`layer,plane,group`), `locked` and the group ID as `group` when appropriate. A child cannot unlock its parent. |
| `document.guides`, `document.guide` | Query guides and grid. `add` takes `vertical,position`, `move` takes `index,position`, `remove` takes `index`. `grid` accepts `spacingMm,subdivisions,origin:[x,y]`. |
| `document.canvas` | `flipX,flipY,rotateLeft,rotateRight` act on the page. `trim,fitCamera,resize,resolution` can clear history and require `discardHistory:true`. For the last two supply `width,height`. Resize accepts `anchor` (1–9) or `offset:[x,y]`. Resolution takes `dpi,resample`. |
| `document.transform` | `matrix` is a row-major 3×3 map in document pixels. Transform the selected region or set `whole:true`. Optional `planes:[[layer,plane],…]` addresses several planes. `duplicate:true` retains the source. Supply an optional undo `label`. |
| `document.clipboardInfo`, `document.clipboard` | The query needs no target. A private clipboard belongs to this caller and cut. Use `copy,cut,clear` with `scope` of `plane` or `layer`. Use `paste,pasteHere,convertPaste` or `release`. Conversion accepts `family,layer`. System clipboard commands require separate permission. |

### Typed plane content

Read `document.content` and pass `kind` and changed fields to `document.setContent`. Frame and perspective edits use the active plane. Unknown content remains opaque. A frame `position` or text `anchor` is a two-integer pixel pair.

- `frame` accepts `position` and, for camera frames, `scale` in percent and `angle` in degrees. Alternatively pass `preset` 0–4 for top left, bottom left, center, top right or bottom right.
- `perspective` accepts `angleStep` (1, 5, 10, 15 or 30), `color,opacity` and up to ten `points:[{position,selected?}]`.
- `text` takes `op` of `create,append,indication,update,bake`. Creation needs `text`. Optional fields are `font,size,color,anchor,line,lineAnchor,lineColor,width,height,reading,style,arc`. Text and line colors use native COLORREF order. Query `style` for the supported typography keys. Set `arc` to null or supply `radius,start,sweep,inward,justify`. Baking paints the active raster. The other operations retain editable text.
- `adjustment` exposes `name,helper,editable,parameters`. Use `document.filter` to edit native adjustment planes.

### Selection, strokes and effects

`document.selection` requires `op,label`. Use `ellipse` or `box` with `center:[x,y],radii:[x,y],angle?`. `mask` takes `x,y,width,height` and one binary byte per pixel in row order. Zero clears and any nonzero value selects in the input mask. For all three, `combine` 0–3 means replace, add, subtract or intersect. `move` takes integer `dx,dy`. `expand,shrink` take `radius` in pixels. `color` takes `mode,rgba,additive?,minimumWidth?`. Use `fromLayer,toLayer,addLayer,subtractLayer` for selection layers. Read a rectangular tile with `document.selectionMask {target,x,y,width,height}` via `Client.packet` to obtain `mask8` coverage.

`document.vector` accepts `line,label,spans`. Edit 1–4096 spans by unique `index`. Set any of `start,end,control` in layer pixels or `widths:[[parameter,scale],…]`. Positions round to sixteenths. Shared endpoints must agree. Give at least two increasing parameters in [0,1] and nonnegative scales. There are at most 16,384 width keys per edit. Whole-line `width` is independent. Do not combine absolute span edits with `dx,dy`.

With `tools`, inspect `tools.list` and `tools.describe {recipe,input?,settings?}`. Only recipes reporting `gesture:true` can run without live editor input. The descriptor exposes the applicable native field names, enabled state and settings. Use `document.gesture {target,points,recipe,settings?,parameters?,width?,color?,secondary?,mask?}`. A `brush` ID from the built-in list replaces `recipe` for a preset. Each of 1–8192 points is `[x,y,pressure?]`. `document.erase` takes `points,width,mode?,pattern?,pressure?`. `document.fill` takes `x,y,rgba,gap?,margin?,stopIfLeaked?,separated?`. Ink colors are packed native 64-bit values. `rgba` uses four 8-bit channels.

With `filters`, inspect `filters.list`. Call `document.filter {target,name,parameters,label?,op?}`. The default `apply` runs an ordinary filter. On an adjustment layer, `insert` creates a configurable plane and `update` changes the current helper's settings. `execute` and `accept` invoke the native filter or settings dialog result directly, subject to the native binding restrictions.

| Filter | Parameters |
| --- | --- |
| `contrast`, `hsv`, `balance` | `contrast,brightness` or `hue,saturation,brightness` or `red,green,blue,keepLuminosity?` |
| `level`, `toneCurve` | `channels:[[low,high,gamma,outputLow,outputHigh],…]` or `interpolation,curves` with arrays of `[x,y]` pairs |
| `unsharp`, `gaussian`, `dust` | `range,contain,strength` or `pixels,mm?` or `mode,pixels,mm?` |
| `autoContrast,sharpHard,sharpSoft,blurHard,blurSoft` | Empty object |

In `document.edit` a `layer` operation can also change `blend,alphaLocked,reference,draft,clipped,monochrome,tint,label,opacityMode,offset,translate`. Use `offset:[x,y]` for the absolute layer origin or `translate:[dx,dy]` for a native move. A move can expand the raster by full tiles, changing the backing origin. An `effect` operation takes `action` of `add,update,move,duplicate,remove`. Address an existing node by `index`. Supply `to` for a move or duplicate. Creation and updates accept `name,parameters,enabled,opacity,stops,mask,maskEnabled,maskInverted` as applicable. Effect opacity ranges from 0 to 1. Stops are `[position,rgb]` pairs.

## Edit the exposure sheet and stage

Timing queries require `timeline.read`. Changes add `timeline.write`. Use `primary` for keys and `derived` for animation. Native sheet, track and protected number checks still apply.

| Method | Fields beyond the snapshot |
| --- | --- |
| `timeline.sheet`, `timeline.report` | Read layout, direction, visibility, history or unresolved exposure statistics. Page missing drawings with `offset,limit`. |
| `timeline.mapping`, `timeline.adjacent` | `bank,track,frame` returns the resolved drawing, displayed substitute, manual association, original and match status. Mapping adds candidates with optional `allTracks`. Adjacent adds distinct previous and next exposures. |
| `timeline.map` | `bank,track,frame,drawing` assigns a drawing ID. Pass null to clear the association. |
| `timeline.writeCells` | `bank,track,frame,columns`. Supply a rectangle of up to 16,384 cells, column first. `mark` is 0 hold, 1 drawing, 2 inbetween, 4 reverse or 8 blank. Only mark 1 takes a nonempty `label`. |
| `timeline.transcription`, `timeline.transcribe` | Preview or apply the conversion to animation with `track,frame,tracks,frames,order?`. Choose `appearance` or `keyNumber`. Preview at most 8192 cells. |
| `timeline.drafts`, `timeline.draft` | Query all draft lanes, or include `track` for its keys. `add` takes `name`. For a draft track use `show` with `visible`, `set` with `frame,drawing` (null for blank), `removeKey` with `frame` or `remove`. |
| `timeline.newDraft` | Create artwork with `track,frame,name?`. Also requires document read and write. |
| `timeline.protect` | Requires `protection`. Set `locked` with `bank,track` for one track or omit both for the sheet. |
| `timeline.annotations`, `timeline.annotation` | Read with `offset?,limit?`. Use `set` with `kind,first,last,lane,track?,box?,index?` and `text` for text or `width` for arrows. `remove` takes `index`. `draw,erase` take `mode,width,points` and `color` or `height` respectively. |

`timeline.editSheet` selects one operation. `voice` takes `first,values`. `direction` takes `text,mode?`. `lane` takes `lane,visible`. `rename` takes `track,name`. `format` patches `frames,tracks,fps,guide,page,frameDisplay`. `frames.insert` and `frames.remove` take `first,count,adjustMotion?`. Use `track.insert` with `track,name`, `track.remove` with `track` and `track.order` with a permutation `order`. `autoInput` takes `bank,track,lastTrack,first,last,start,end,spacing,repeats`. Structure changes require independent, unlocked tracks without linked production or drafts. Resolve stage references before removing or reordering their tracks.

`stage.get` returns node hierarchy, appearance, visibility keys and motion channels. `stage.sample {node,frame,camera?,revision?}` evaluates a frame. `stage.edit` accepts `add,update,move,group,dissolve,remove`. Patch a node with `node,set`. Optional fields are `name,enabled,width,height,uniform,visible,opacity,tint,mode,eye:{first,end,visible},changes`. `changes` replaces the visibility keys with `[frame,state]` pairs. `move` and `group` accept one `node` or multiple `nodes`. `stage.key` takes `node,axis` and `op` of `base` with `value`, `remove` with `frame` or `set` with `frame,value,interpolation` and optional `incoming,outgoing,left,right`. The camera always uses uniform scaling.

## Manage film versions, media and production

The film and media methods use the timing snapshot and grants.

- `film.get {owner?,frame?,offset?,limit?}` returns versions and related drawings. `film.track {bank,track}` returns the assigned role and matched pairs. `film.assignTrack` takes the same address and `role:{stage,target?,byNumber?}` or null. A target is `{bank,track}`.
- `film.edit` can `bind` an `owner,image,stage`, `update` an `id` with `set:{primary?,complete?,stage?,person?,name?}` or `unbind` an `id`. `film.correction {owner,stage}` creates a correction drawing with document read and write access. `film.import {owner,stage,path}` adds an image with `file.read`. `film.display` accepts `track,frame,stage,image,version` or `clear:true`. Display changes leave authored numbering intact.
- `media.get` takes `id` or pagination. `media.add` takes `path,set?,pageOnly?`. `media.relink` takes `id,path`. Both need `file.read`. Desktop STAR inspects the file. A headless caller supplies `info:{seconds,width,height,audio}` from its own probe. `media.update` takes `id,set`. Writable fields include `name,start,trim,trimFraction,duration,soundStart,visible,muted,opacity,gain,view,rect,transform,embedded,replacesSheetAudio`. `view` is `underlay` or `subview`. `rect` is `[x,y,width,height]`. Opacity and gain range from 0 to 1. Embedding requires `file.read`. `media.protect {id,locked}` also needs `protection`. `media.remove {id}` removes the clip from the cut.

Production uses independent revisions and receipts. With `production.read`, `production.get` includes source and native labels, while `production.report {track?,revision?}` returns workload totals, per-track assignments and optionally transfer hints. `production.metadata {request,project,revision,note?,mouth?}` also requires `production.write`. Set `mouth` to distinct `{track,enabled}` entries. Follow the same publication and recovery rules as [task assignments](operations.md). An accepted write is pending until the receipt reports completion.

## Inspect and deliver a project

`project.info` and `project.locate {drawing,bank?}` require `document.read`. Get cut type, dirty state, working time, drawing dimensions, neighboring IDs and pin state. `timeline.read` enables exposure positions. `file.read` enables paths when available. The ATS path also requires `production.read`.

- `project.paper` and `project.setPaper` use the timing grants. Patch `paper:{name?,visible?,opacity?,rgb?,color?}` (opacity 0–256, RGB24 or three 32-bit channels), `frames` for animation paper or `alignment:{light?,image?,video?,track?}` with anchors 0–8. A null paper or frames value removes that item. Read the current frame dimensions, offsets and margins before editing.
- `project.importSheet {path,bank,table?}` loads an XDTS table. `project.importDrawing {path,bank,track,name?,parent?}` adds unexposed artwork. `project.updatePin {drawing,path?,version?}` applies an available version or provides the source for a newer version. Follow the returned drawing ID. These use the timing write contract and `file.read`. The last two also require document read and write. `project.editPicture {target}` enters editing for a supported picture with document read and write.
- `project.export {format,path,…}` requires `jobs,file.write` and a new path. Use a drawing `target` and `document.read` for `png,native,spider`. Use `timeline,revision,bank` and `timeline.read` for `sxf,xdts,clip,cut`. SXF, CLIP and cut deliveries require `file.read`. CLIP and cut deliveries additionally require `document.read`, plus `production.read` with linked production. A cut optionally takes `tracks:[{bank,track}]`. Private provider data remains owner-scoped.
- Poll the returned `job` with `job.poll`, then call `job.release`. Python `finish_export(job)` handles both steps. If a wait times out, poll the same job. Publication cannot be cancelled once started. Exporting a copy keeps the working cut's save destination.

## Control the desktop editor

Only a desktop editor exposes `workspace.*`. Every method requires `workspace`. Use `workspace.get` to inspect view and ink, and `project.get` to refresh `navigationRevision` for changes. A cut switch invalidates both requests. The batch host cannot draw panels or drive the editor.

| Method | Controls and additional grants |
| --- | --- |
| `workspace.panels`, `workspace.panel` | List native panel IDs and instances. Send `id` with `op` of `show,hide,toggle,add`. |
| `workspace.actions`, `workspace.action` | Require `commands`. The live menu supplies available `id` values, enabled state and additional grants. For document writes include `target` when a drawing is active. For timeline writes include `timingRevision`. A save action requires `project.save` and `file.write`, and a native clipboard action requires `system.clipboard`. The normal UI may ask for a destination. Dispatch does not confirm disk publication. |
| `workspace.view`, `workspace.color` | Set `zoom,pan:[x,y],angle,flipX,flipY,compact,panelsHidden,reset` or `slot,rgb,opacity` respectively. Slot 2 is transparent and takes no RGB. |
| `workspace.profile`, `workspace.setProfile` | Require `document.read` and for edits `document.write`. Query `space` of `working` or `proof` to retrieve ICC bytes. Supply a packet or `clear:true` with that space to replace or reset it. Set `intent,preview,compensateBlack`. `persist:true` additionally needs `project.save,file.write`. |
| `workspace.tool` | `tools`. Choose a selectable subtool by `id` and optionally set `width`. |
| `workspace.checks` | `document.read`. Supply `target` and lists `layers,groups,planes`. Each plane is a `[layer,plane]` pair. An empty set unchecks everything. |
| `workspace.pickPlane` | Document read and write plus `timeline.read`. Pass `target,x,y` in drawing pixels and optional `scope,diameter,nearest,light`. |
| `workspace.selection` | `timeline.read`. Supply `selectionRevision,timingRevision` and `cells:[[track,frame],…]` in timeline view or `rectangle:[firstTrack,firstFrame,lastTrack,lastFrame]` on the sheet. |
| `workspace.playback` | `timeline.read`. Use `range` with `first,last,loop?`, `start,pause,stop`, `seek` with `frame` or `next,previous` with optional `byExposure`. |

## Exchange binary packets and follow changes

Use `Client.packet` for pixels, masks, document snapshots, ICC profiles, streamed frames and audio. It returns a pair of JSON metadata and raw bytes. This example reads the top-left pixel of an editable RGBA8 plane.

```python
doc = star.request("document.get")
header, pixels = star.packet("document.read", target=doc["target"], x=0, y=0, width=1, height=1)
print(header["format"], list(pixels))
```

On loopback, include `params.bytes` in the authenticated JSON-RPC header, even for zero input bytes. Append exactly that many bytes after the newline. A successful response has `result:{json,bytes}` and the indicated number of bytes immediately after its newline. Errors have no body. The JSON line limit is 1 MiB, the binary limit is 16 MiB per direction. Without `bytes` the normal JSON-only envelope remains in effect.

With `events` and the matching read grant, follow `project.navigationChanged,project.selectionChanged,light.changed,film.changed,media.changed,timeline.changed` with `timeline.read`, `project.drawingsChanged,document.changed` with `document.read` and `production.changed,production.receipt` with `production.read`. A reset, expired cursor or follow error requires reading the affected state again. Use the actual event origin to ignore your own updates. Treat host events as invalidations and keep the first page's cursor during a snapshot.
