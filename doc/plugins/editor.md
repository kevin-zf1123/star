# Editor methods and provider contracts

[中文](zh/editor.md) · [ABI](abi.md) · [Production](production.md) · [Delivery plan](plan.md) · [Editing methods and arguments](../../sdk/editing.md)

## Requests to the editor

A method consumes an object, plus an optional byte slice on the native channel or in an authenticated loopback packet. The owner validates integers without narrowing, finite coordinates in document pixels and string lengths before accessing editor structures. All methods targeting an open cut after `project.get` require its `session`. A successful call returns an object. Use `system.describe` to negotiate available methods and slots. A provider contract describes data exchanged with a plugin. It does not give that provider direct access to the underlying native structure.

| Method | Additional arguments | Result and preconditions |
| --- | --- | --- |
| `document.get` | none | `target,width,height,dga,layers,selection,editable`. Read grant. Layers include identity, title, visibility, opacity, lock, active plane and plane descriptors. |
| `document.read` | `target,x,y,width,height` | A bounded rectangular tile, its dimensions and encoding. Reject out-of-bounds or unsupported planes. |
| `document.edit` | `target,label,operations[]` and optional bytes | New target. Require read and write. One accepted drawing batch is one undo step. |
| `document.stroke` | `target,points,color,width` | Commit one pen gesture through Project. Each point is `[x,y,pressure]` and pressure lies in [0,1]. |
| `document.history` | `target,redo` | Undo or redo on this drawing. Reject unavailable history. |
| `timeline.get` | `bank,track,first,count` | `revision,timeline,timelines,rate,frames,tracks,cells`. Each cell includes authored mark, label and resolved drawing or null. |
| `timeline.edit` | `revision,timeline,bank,track,frame,op,drawing?` | Apply `assign`, `blank` or `remove` to the authored sheet using native locks and timing history. |
| `timeline.select` | `timeline` | Switch the current page and invalidate stale targets. |
| `stage.get`, `stage.key` | Query or `revision,node,axis,frame,value,interpolation` | Read the authored stage or update one motion channel of a camera or other node. |
| `light.get`, `light.list`, `light.page` | Optional table, owner and snapshot parameters | Inspect registrations including hidden rows, the working sheet, tracking rules or paging transforms. |
| `light.batch`, `light.follow`, `light.align` | `revision` and operation fields | Address registrations across drawings and shared tables, track adjacent or fixed drawings and split relative placements at an inbetween ratio. |
| `document.content`, `document.setContent`, `document.transform` | `target` and typed fields | Use native text, frame, vanishing-point and artwork transforms. |
| `timeline.editSheet`, `timeline.writeCells`, `film.edit`, `media.update` | `timeline,revision` and operation fields | Use native sheet, film version and media editors. |
| `workspace.get`, `workspace.action` | Query or `navigationRevision,id` and domain stamps | Only enabled, authorized desktop actions are available. |
| `commands.list`, `commands.run` | Query or `command,args` | Descriptors with enabled state, or a native or contributed operation. Require `commands` and the destination's grants. |
| `actions.run` | `steps:[{command,args}]` | Execute up to 256 commands in order. Stop on first failure and identify the step. Earlier publications remain. |
| `storage.get`, `storage.set` | `scope,key` and on write `schema,value` | Namespaced data for this caller. A null value deletes the entry. |
| `file.import`, `file.export` | `plugin,id,version,path,options` | Probe a bounded input or encode to a new path. Require `formats`, the file grant and destination read or write grants. |
| `events.read` | `cursor?,limit?` | Read the [journal](production.md). Providers consume events after publication, outside the original edit. |
| `project.drawings` | `offset?,limit?,revision?` | A revision-checked page of drawings, including unused artwork. |
| `timeline.media`, `timeline.preview` | Window and optional provider request | Cue metadata, annotations, sampled values, reference frames or a playlist. |
| `timeline.plan`, `timeline.move`, `timeline.newDrawing` | Page, revision, bank and operation-specific coordinates | Use whole authored spans for moves. Copy, relocation and the corresponding history require document grants. |
| `image.start`, `image.apply` | Provider, target and rectangle, then job ID | Isolated compute followed by one checked publication to a paint plane. |
| `file.probe`, `file.thumbnail` | Provider, path, optional options and thumbnail bounds | Signature confidence or bounded RGBA8 thumbnail. |
| `stream.open`, `stream.read`, `stream.write`, `stream.apply`, `stream.close`, `stream.cancel` | Mode and spec, then stream identifier and packet parameters | Decode or encode bounded video frames or PCM samples. Only a successful close can publish a new file. |
| `services.call`, `resources.list`, `resources.read`, `checks.run`, `workflow.plan` | Versioned provider and inputs | Service result, versioned resources, findings or command proposals. |

See [provider schemas](../../sdk/providers.md) for complete request and result contracts.

### Command identity

Represent a command as `{plugin,id,version}`. Reserve plugin ID `star` for native commands. Plugin IDs and local IDs never concatenate for lookup. Menus, action steps, shortcuts and recordings retain the same triple. A control in its own manifest may abbreviate the link to a local ID resolved at scan. Bindings remain unavailable when a required version is missing. Command descriptors declare `arguments` as a map from argument name to `{type,title?,required?,min?,max?,choices?,default?}`. Types are `boolean,integer,number,string`. Validate defaults and supplied values before dispatch. Reject unknown fields, missing required values, invalid ranges and unsupported versions. The built-in commands for previous, next, undo, redo, pen, eraser and bucket use empty argument maps. The caller's effective grants apply to every step. A desktop command missing a required argument opens a form. API callers supply all required values directly.

### Drawing edits

A target contains `session,drawing,generation,layer,plane` plus a selection stamp. Obtain it with `document.get`. Include an opaque view epoch in the selection stamp. Track the live document owner, region selection generation and mask mutation counter, navigation including A to B to A, and timeline changes. A switch, revision, layer or plane change, or a changed selection invalidates prior input. Reject an empty exposure, a reference-only drawing, a locked target, a floating edit or competing native gesture. Query `editable` before beginning work and recheck when committing.

```json
{
  "method":"document.edit",
  "params":{
    "session":"s1",
    "target":{"session":"s1","drawing":17,"generation":4,"layer":31,"plane":34,"selection":6},
    "label":"Set two layer properties",
    "operations":[
      {"op":"layer","id":31,"opacity":75},
      {"op":"layer","id":32,"visible":false}
    ]
  }
}
```

Prepare up to 256 operations on one detached drawing. `layer` accepts existing identities and changed fields `name,visible,opacity,blend,alphaLocked,reference,draft,clipped,monochrome,tint,label,opacityMode,offset,translate`. `pixels` takes `x,y,width,height,offset` into the packet. Rectangles have positive extent and half-open ends. The portable tile format is straight RGBA8, tightly packed top to bottom, stride `4 * width`. Validate every row and range before copying. A conversion that loses precision needs an explicit choice or an unsupported response. `effect` supplies a supported operation name and validated parameters. Keep node order consistent with the [effect stack](../../docs/spider-effects.md). For text, masks, selection, layer creation and vector topology use native operations that understand the destination. Advertise each supported operation and reject an unknown one atomically.

Publish the prepared data through [document history](../../src/document/document.cpp) after the target check. Restore the old data on preparation or commit failure. Recompute affected previews. For structural changes restore selection with the corresponding history. A multi-drawing action reports one result per drawing. It cannot pretend that ATS publication, drawing edits and timing share a rollback boundary.

The native terminal and `document.stroke` require DGA and document read/write grants. Use width 1-100 pixels and a 64-bit unsigned color with 16-bit red, green, blue and alpha from low to high. Return unsupported for other terminals. For `document.history`, require document read/write and check the actual drawing history destination and coordinate the desktop's history cursor. Reject if the next replay would affect another domain. Do not dispatch a global undo. Test an interleaved workspace edit with only drawing permissions.

### Time and identity

Use `timeline.editSheet` with `op: "track.append"` and `name` to add an empty column. The optional `parent` is a folder or camera ID from `stage.get`. Use `op: "rename"`, `track` and `name` to rename an existing column. Both operations accept `bank` (default `derived`) and require the current `timeline` and `revision`. Read `timeline.get` again after the edit. Use its track index for addressing, since separate CLIP folders can share a display name.

Track names must be valid folder names. Saving the project updates the associated folders. If an ATS is attached, both operations also require `production.read` and `production.write`. STAR updates the ATS structure at project save and keeps assignments keyed by their existing task IDs. A conflicting project identity or track layout stops publication.

Combine sheet generation, mapping, timing, page, media and stage revisions in the timing token. Publish desktop stage keys with the composition history owner (`App::commit_composition` or equivalent). Use `primary` or `derived` banks and zero-based coordinates. Query a maximum of 512 frames at once. A hold resolves to its source drawing, a blank resolves to null. Changing shared artwork affects all uses. Assigning another drawing changes the exposure. To make an independent drawing, create a copy through the project owner and assign its new ID. A command that changes preview order updates workspace state only. Authored changes require a timeline write grant and an explicit revision. A native sheet lock takes precedence. A preview overlay or provider-owned track may decorate a sheet without editing its exposures.

The light-table revision changes with the current drawing, registrations and display settings. A failed batch restores its affected tables and rules. Preview with `light.alignment` and publish the same parameters and revision with `light.align`. The desktop and SDK share the [alignment calculation](../../src/studio/render/alignment.cpp). Tracking slots belong to a caller and activation. Navigation retains rollback data for the current page and shared list only.

## Contributions

Each descriptor declares `kind,id,title,version?`. A call to the provider supplies that local ID and kind with `input`. Its return data has the shape below. The host consumes supported shapes at named integration points. Other plugins and batch clients can use the same contracts by calling `extensions.invoke`. A provider is discoverable independently of whether a particular editor surface offers automatic routing.

| Family and grant | Input | Result and use |
| --- | --- | --- |
| `input`, `processor`, `ruler` with `tools` | `phase,points,modifiers,parameters` | New sample list. Phases are begin, update, end and cancel. Pressure, tilt, time and device metadata travel with samples when available. |
| `output`, `brush`, `selection`, `vector` with `tools` | Processed points, brush parameters and target | Proposed stroke, region, path or edit. The host revalidates the original target before applying it. |
| `overlay`, `cursor`, `widget` with `ui` | Bounds, scale, state and optional hit or drag | Bounded drawing primitives in local or document coordinates and named actions. |
| `filter`, `generator`, `blend`, `renderer` with `filters` | RGBA8 tile, absolute origin, dimensions, parameters, optional frame and halo | Output tile of the declared extent. Keep input immutable. Validate byte count before preview, apply or export. |
| `format`, `codec`, `container`, `thumbnail`, `export` with `formats` | `operation,media,options` plus bytes | Probe confidence, decoded metadata and bytes, or encoded bytes. A format owns container structure. A codec consumes or produces samples. |
| `track`, `column`, `interpolation`, `playback`, `cue`, `review`, `onion`, `inbetween` with `timeline.read` | Authored and resolved cells in a bounded window, options and cue metadata as applicable | Markers, sampled values, a playback list, reference suggestions or proposed exposures. Use a separate checked edit to publish timing. |
| `resource`, `service`, `check`, `workflow` with `services` | Provider operation, query, page and version | Resource records, service-specific result, findings or proposed steps. Consumers choose whether to commit results. |
| `command` with `commands` | Typed arguments and context | Result or diagnostic. Use the same ID in shortcuts, action steps and batch calls. |
| `event` with `events` | A permitted journal entry matching the declared topic | Acknowledgment. Defer edits to a later user command and suppress self-echo. |

A tool chain runs input, ordered processors, constraint and output. Each stage uses a versioned `{plugin,id,version}` reference. Stop at the first failure and discard preview on cancel. A stroke is published only on release. Allow the native pen as the terminal output. An operator that only changes pressure can therefore drive the native pen. Do not issue a synchronous round trip per hardware packet for expensive processing. Send a batch or use a trusted low-latency handler.

Use `tools.run {session,target,phase,chain,points,modifiers,parameters,color,width}` for a single interaction. Synthetic interactions require `tools` and document read/write grants. Keep their capture separate per caller and session from live input. A chain is an ordered array of versioned provider references ending with an output or `{plugin:"star",id:"pen",version:1}`. The owner captures one target and immutable chain at begin, uses the same binding on update and end, and drops it on cancel, capture loss, module disable or target mismatch. Points are ordered `[x,y,pressure]` triples. A processor returns `{points}`. A terminal output proposes `{points,color,width}` or `{operations}` plus bytes for a checked drawing edit. Reject a mixed reply. Bound the accumulated gesture to 8192 points and a chain to 16 stages. Interactive preview is disposable. Never apply the same samples twice.

Live and synthetic chains can end in a `selection` or `vector` provider. Pass optional `axes` aligned with the points. A selection terminal can return `{selection:{op:"rectangle",x,y,width,height}}`. A vector terminal can return a stroke or `{vector:{line,dx?,dy?,width?,spans?}}`. The workbench previews proposals in document coordinates, applying the same view transform as the pen. Release submits the proposal through the native owner.

Use `document.capture {session,timeline,revision,sources}` with `document.read` and `timeline.read` for up to eight sources. Each source is `{bank,track,frame,x,y,width,height,halo,surface?}`, with a nonnegative halo in pixels. The owner resolves the authored exposure and captures its active raster plane or `composite` including the requested halo. Reject blanks, unavailable planes, out-of-range padding or a total size above the binary limit. Return tightly packed tiles in request order with a `sources` array of `{target,offset,bytes,width,height,surface}` and echo the timing revision. The owner passes this snapshot to the job. Jobs need no host callback. For a derived edit supply `inputs:{timeline,revision,sources}` using those source descriptors. Recheck the timing revision, every captured drawing generation and layer, plane and selection stamp before publication. A missing or stale dependency rejects the entire result.

An image provider can implement a kernel using PhotoSpider or its own code. STAR embeds a [selection of PhotoSpider components](../../cmake/PhotoSpider.cmake). Keep external kernels behind the packet boundary and avoid installing a second compiler or registry in the editor. A multi-frame provider receives each input by explicit frame, caches by source revision and invalidates dependent previews on edits. Video, audio, printing and capture adapters can use stream operations `open,read,write,close` with provider-owned handles, timestamps and bounded chunks. Close handles on cancellation and unload.

## Workbench surfaces

A UI contribution uses a semantic slot. Commands remain available through the extension browser if the workspace hides the slot. A button, slider, dropdown or toggle supplies a local command. Sliders require finite `min,max,value` and an ordered range. Dropdowns require a nonempty `items` array with a zero-based index. The host owns focus, input capture, layout, scale, accessibility labels, translations and theme. Custom widgets return drawing primitives and receive normalized events.

| Slot or kind | Meaning |
| --- | --- |
| `star.panel.tools`, `star.panel.inspector` | Extend native tools and property controls. |
| `star.panel.layers.header`, `star.panel.layers.footer` | Attach controls around the native layer list. |
| `star.panel.timeline.header`, `star.panel.assignments.footer` | Add track and production operations. |
| `star.canvas.overlay`, `star.workspace.statusbar` | Paint transient geometry or expose status. |
| `panel` | Named panel with controls addressed by its local ID. Persist placement by plugin and panel IDs. |
| `menu`, `toolbar`, `shortcut` | Refer to a stable command and optional binding. Respect user overrides. |

For a widget or overlay send `{bounds:[x,y,w,h],scale,phase,x,y,modifiers}` where phase is paint, down, move, up or cancel. Return `{primitives,capture?,command?}`. Support at most 1024 finite, clipped line or rectangle records `{kind,points:[x1,y1,x2,y2],rgba}` using unsigned 32-bit RRGGBBAA. Only a down event inside its bounds can acquire capture. The host sends the same owner subsequent move and up, cancels on focus loss and drops capture on unload. Only a permitted user event can trigger a checked command. Paint never edits.

Start with additive placement. A descriptor with `replace:true` requires `ui.override` and a replaceable slot advertised by this host. Reject competing replacements. Preserve the native layout and restore it on unload, failure or user reset. Exclude emergency management and trust prompts from replacement. Full panel replacement uses the same region contract when the panel is explicitly replaceable. Dialogs, drag and drop, clipboard flavors, contextual menus, tooltips, palettes and icon packs use host-mediated data. They must never require native window pointers.

## Storage and fallback

Key data by caller, scope and local key. `scope:"session"` expires with the cut. `scope:"user"` stores local preferences. For `scope:{kind,project,owner}` require `production.read` and the attached ATS project ID. A `project` scope uses the same ID as owner. A `person` or `task` scope requires an existing person or exactly one matched task with the specified ID. Labels can coincide. Store values under the caller's local preferences, outside the ATS file. Each persisted value carries a schema number. Unbound scopes and runtime ordinals cannot identify persistent data. For layer-specific payloads use Spider objects.

Use a reserved, versioned application extension in [SpiderFile](../../src/studio/media/spider.hpp) for a namespaced object map. Preserve unrelated extensions and unknown payloads byte-for-byte. Store a materialized fallback layer and the original parameters for a third-party object or effect. Keep the original image or reversible source separately from its fallback. When the provider is absent, show the fallback and mark it as unavailable for parameter editing. Explicit rasterization can discard the binding. Report unsupported persistence for other containers before a destructive conversion. A successful save must retain the payload through reopen and a second save with the provider disabled.

### Object binding and save races

Within `document.edit`, use `{op:"object",action:"create",type,schema,value,offset}` on an eligible active RGBA plane. The host generates the persistent object ID and binds its plugin owner from the current caller. `value` is the provider's opaque versioned data. `offset` identifies the complete materialized replacement plane. Capture the original RGBA source and the binding together on the layer in the detached DocumentData. `action:"update"` requires matching `id` and owner, replaces parameters and fallback together and retains the original source. `action:"detach"` retains the visible pixels while dropping the binding. `object.get {session,target}` returns the owner's ID, type, schema and value plus the source bytes. Other consumers can see only binding metadata and the fallback. Require storage and document grants. Reject oversized originals or invalid replacement data before mutation.

The object and fallback enter the same drawing history item, dirty generation, undo/redo and save snapshot. Reordering carries the binding with its layer. Duplication must mint a new object ID or explicitly duplicate only the raster fallback. Reject duplicate owner/ID pairs on encode and decode. Store a versioned map in Spider XTRA index `0x5354415253444b32`. Each record maps a persistent ID to the layer's ordinal in this frozen snapshot only. Rebind while decoding. Rebuild this one index from the captured data at each save, including when the last object was detached. Preserve other indexes. Reject an incompatible occupied index without overwriting it. A late save can advance the stored snapshot but cannot mark a subsequent edit clean. Test undo after detach, save during an update, reordered layers, duplicate IDs and the absent provider case.

## Failure boundaries

Only advertise routes installed by the current host. A headless host excludes workbench operations. A provider returning an unknown shape, a larger tile, NaN, a stale result or an invalid path cannot publish it. A supported synchronous filter may delay input. Use a cancellable job for large regions. Native layer, timing, production and provider operations each keep their own undo and publication scope.
