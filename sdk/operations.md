# STAR SDK methods

[中文](operations.zh.md) · [Editing a cut](editing.md) · [Build and launch](README.md) · [Provider contracts](providers.md) · [Remote tasks](remote.md)

## First call

Send a UTF-8 JSON object through `star_host_v2::call`. Use a nonempty object for the envelope and an object for `params`. Binary data is a separate slice. The reply sink receives a result object and optional bytes.

```json
{"method":"project.get","params":{}}
```

Use the returned `session` in every subsequent cut operation. `system.describe` needs no session. It reports grants, available methods, slots, edit operations and limits. A drawing request starts with `document.get`. Carry its complete `target` unchanged. An empty exposure, a different view, a changed drawing, layer, plane, mask or selection can invalidate work. For timing edits carry the current `revision` from `timeline.get` or `stage.get`.

The Python client automatically attaches its session to requests. The following example uses the demo host with `commands,document.read,document.write`. It performs a single reversible edit in memory. Set `PYTHONPATH` to the installed `share/star-sdk/python` directory and use the same `STAR_SDK_TOKEN` as the host.

```python
from star_sdk import Client

star = Client(41972, "demo.inspector")
drawing = star.request("document.get")
target = drawing["target"]
edit = star.request("document.edit", target=target, label="Set opacity",
                    operations=[{"op": "layer", "id": target["layer"], "opacity": 65}])
star.request("document.history", target=edit["target"], redo=False)
```

| Status | Meaning |
| --- | --- |
| 0–4 | `RETAS_OK`, `RETAS_INVALID`, `RETAS_DENIED`, `RETAS_STALE`, `RETAS_FAILED` |
| 5–9 | `STAR_CONFLICT`, `STAR_BUSY`, `STAR_UNSUPPORTED`, `STAR_CANCELLED`, `STAR_LIMIT` |

For status 3 discard the old target. For 5 reconcile the current state with the user's intended change. For 6 wait until the editor is available and recheck preconditions. An interrupted callback may have committed earlier operations. Inspect state before issuing a new write.

## Build a contribution

The manifest contains `abi:2`, `id`, `title`, `library`, `capabilities` and a nonempty `contributes` array. IDs use 1–128 ASCII letters, digits, dots, underscores and hyphens. Reserve `star` for native commands. Each of up to 512 contributions has a local `id`, a `kind`, a `title` and an optional positive `version` defaulting to 1. Set `public:true` to allow direct calls by other modules or local clients. UI and notification entries are private. Use `requires` for required or optional plugins. A service requirement also names its `id` and exact interface `version`. Package `ranges`, conflicts and numeric release versions are described in [Settings and packages](settings.md). Enable required providers first when running the batch host.

Each invocation has method `invoke` and `params:{id,kind,input,settings?}`. A module declaring `settings` receives its own resolved `{version,values}`. The optional `settings.changed` subscription needs `ui` and `events`. Its callback has no editor grants. `system.describe` reports the host's supported controls, declaration schema, byte limit and editor availability. The descriptor determines the callback's purpose. Commands and services can call the host within the intersection of their own and the initiator's permissions. Notifications and compute stages are read-only. Jobs cannot call the editor. Cycles and self-entry fail. Nested calls stop at depth eight.

| Grant | Registered kinds and integration |
| --- | --- |
| `commands` | `command` creates a stable menu, shortcut and auto-action target. Its optional `arguments` maps names to `{type,title,required,min,max,choices,default}`. Only type is mandatory. Supported types are `boolean,integer,number,string`. |
| `ui` | `panel,button,toggle,slider,dropdown,widget,overlay,cursor,menu,toolbar,shortcut`. Select a supported slot or a local panel ID. A control names a local `command`. An additive button can target a declared `settingsPanel` instead. A toggle sends a boolean `value`, a slider a number, and a dropdown a zero-based integer. |
| `tools` | `input,processor,ruler,output,brush,selection,vector`. Select stages in the workbench or assemble a synthetic chain. |
| `filters` | `filter,generator,blend,renderer`. The desktop filter menu previews the result on an ordinary RGBA8 plane. |
| `formats` | `format,codec,container,thumbnail,export`. Use the file menu for still images and `stream:true` on a codec or container for streaming. |
| `timeline.read` | `track,column,interpolation,playback,cue,review,onion,inbetween`. The timing menu supports preview and navigation. |
| `services` | `resource,service,check,workflow` supply application-specific operations such as a catalog, review, model inference or a delivery check. |
| `events` | `event` subscribes to one topic. Also request the matching domain read permission. |

A direct client uses `extensions.list {kind?}` and `extensions.invoke {plugin,id,version,input}`. A command can declare `requiresGrants` with additional permissions drawn from its manifest. The caller must hold every listed grant even when invoking through an action or another service. The host filters command discovery by these grants.

### UI and actions

A toolbar entry without a slot goes to the tools panel. Desktop menu and control commands with missing required arguments open a form using the declared titles, types, choices and defaults. The user can cancel, and switching cuts or unloading the module discards the form. A desktop auto-action pauses at a required prompt and leaves subsequent steps unexecuted. An API request supplies its own arguments and receives a validation error for missing fields.

Slots are `star.panel.tools`, `star.panel.inspector`, `star.panel.layers.header`, `star.panel.layers.footer`, `star.panel.timeline.header`, `star.panel.assignments.footer`, `star.canvas.overlay` and `star.workspace.statusbar`. Use `ui.override` and `replace:true` for a replaceable tools, inspector or layer region. The layer header owns appearance controls and the footer owns layer actions. A missing plugin or failed replacement restores native controls. Docked extension panels remember their plugin and panel IDs. Shortcut defaults use one character and a modifier mask. User bindings have priority.

A widget receives `bounds:[0,0,width,height]`, scale, phase, x, y and modifiers. Respond to paint with `{primitives:[{kind,points,rgba}]}`. Draw at most 1024 clipped lines or filled rectangles using `line` or `rect`, two endpoint pairs and a packed RRGGBBAA integer. Return `{capture:true}` on down and a local `command` on up. Overlay coordinates are local to the canvas viewport.

`commands.list` reports command references. `commands.run` takes `command:{plugin,id,version}` and `args`. Native version 1 commands are `previous,next,undo,redo,pen,eraser,bucket`. Tool switching requires a workbench. `actions.run` executes up to 256 `{command,args}` steps, retaining earlier edits on failure. The error identifies the zero-based failing step.

## Drawing, animation and files

All methods below take `session`. Drawing methods require `document.read`, plus `document.write` for modification. Coordinates use pixels, intervals are half-open and indices start at zero. A target is a revision guard. It is unrelated to the ATS task ID. Use [Editing a cut](editing.md) for native tool parameters, plane content, masks, frames, exposure sheets, films, media and workbench methods.

| Method | Additional parameters and behavior |
| --- | --- |
| `document.get` | Returns dimensions, DGA flag, layers, groups, planes, mask, effect and selection state, editability, history flags, target and cursor. |
| `document.read` | `target,x,y,width,height,surface?` reads an active RGBA8 raster rectangle or a `composite`. Rows run top to bottom, straight alpha, four bytes per pixel. |
| `document.capture` | `timeline,revision,sources` reads up to eight `{bank,track,frame,x,y,width,height,halo,surface?}` records. Requires `timeline.read`. Return data uses offset and byte length for each input. |
| `document.snapshot` | `target` returns a Spider snapshot with materialized artwork. Private provider objects are omitted. |
| `document.edit` | `target,label,operations,inputs?` commits at most 256 operations on one detached drawing. For derived edits supply the capture metadata as `inputs`. Failure of any operation rejects the entire batch. |
| `document.history` | `target,redo` replays just the drawing history. The workbench refuses to step past a different history owner. |
| `document.stroke` | `target,points,color,width` applies one native DGA pen stroke. Each point is `[x,y,pressure]`. Color uses the ABI 1 packing. |
| `document.layer` | `target,op`. Use `select` with layer and plane IDs, `create` or `group` with name, `move` or `duplicate` with parent and gap, `lock` with boolean value or `delete`. Mask operations are `mask.add,mask.update,mask.toggle,mask.invert,mask.remove`. Other toggles are `alpha.toggle,reference.toggle,draft.toggle`. |
| `document.selection` | `target,label,op`. Use `all,clear,invert` or `rectangle` with x, y, width and height. |
| `document.vectors` | `target,offset?,limit?` returns DGA lines and spans in layer pixels and width keys as parameter/scale pairs. Line IDs are local to that drawing revision. |
| `document.vector` | `target,line,label` and optional `dx,dy,width,spans` update an existing line through native vector history. |
| `tools.run` | Requires `tools`. Supply `target,phase,chain,points,modifiers,parameters,color,width`. Use begin, update and end with new samples, or cancel. The chain contains up to 16 versioned references. A native terminal is `{plugin:"star",id:"pen",version:1}`. |

For a layer operation use `{op:"layer",id,name?,visible?,opacity?}`. For a pixel write use `{op:"pixels",x,y,width,height,offset}` into the accompanying byte slice. Alpha locks and unsupported formats reject replacement. The caller supplies the intended replacement pixels, including any selection coverage. An `effect` operation adds a built-in node by name and an array of parameter values. It requires `filters`.

For a provider object use one `object` operation on a single ordinary Spider paint plane. Request `storage` as well. Create with `action:"create",type,schema,value,offset`. Offset points to a full replacement raster. Read the binding ID from `document.get`. Use `object.get {target}` as the owning caller to fetch the parameters and original bytes. Update by ID with new parameters and a full fallback. Detach by ID to keep only the visible raster. The table is limited to 128 MiB. Each object can retain 16 MiB of source and 256 KiB of JSON. Working conversions that cannot store the binding are rejected. Explicit raster delivery copies can lose the binding.

Try the Drawing lab panel on a single-plane RGBA8 Spider drawing. Set **Spider negative (%)** to 100, save, disable the plugin and reopen the file. The negative remains visible. Enable the plugin and set the slider to zero to recover the original colors. The sample uses the `negativeMix` command. It always computes from the stored source, including after a save without the plugin.

Live pen stages receive one initial sample followed by ordered batches and an end marker. Return one point for every input point. Live output or brush stages set color and width at begin and keep both stable. The editor owns release, preview and cancellation. Each sample in optional `axes` is `[tiltX,tiltY,rotation,timeNs]`. When present, preserve one axis record per point. Providers receive `interaction`, the captured `target` and paper dimensions in `paper`.

A synthetic chain or a live selection or vector terminal receives the accumulated samples. Use at most 8192 samples. Return `{selection:{op:"rectangle",x,y,width,height}}` or use `all,clear,invert` as the selection operation. A vector terminal returns `{vector:{line,dx?,dy?,width?,spans?}}` for a checked path edit or `{points,color,width}` for a new DGA stroke. Synthetic outputs also accept `{operations}` with bytes. The host publishes only at the end of a valid gesture.

### Timing

`timeline.read` covers timing, stage and light-table queries. Mutations also require `timeline.write`. Use bank `primary` or `derived`. Preview substitutions do not change authored cells.

Use [the provider guide](providers.md) for `project.drawings`, `timeline.media`, `timeline.preview`, `timeline.plan`, `timeline.move` and `timeline.newDrawing`, including copy and resize permissions.

- `timeline.get {bank,track,first,count}` reads up to 512 cells, page names, frame rate, track locks and revision. `timeline.edit {revision,timeline,bank,track,frame,op,drawing?}` supports assign, blank and remove. `timeline.history {revision,timeline,redo}` uses timing history.
- `timeline.select {timeline}` changes page. `timeline.create {revision,name,frames,fps,copy,bank}` creates and selects a page.
- `stage.get {}` returns the authored tree. `stage.key {revision,node,axis,frame,value,interpolation}` sets a key. Axes are `x,y,scale,angle,opacity,scaleY,pivotX,pivotY`. Interpolation is `hold,linear,bezier`. `stage.edit` takes a revision and operation. Add a named folder, camera with width and height or artwork with bank and track. Move a node with parent and before, or dissolve a folder.
- See [Editing a cut](editing.md) for per-drawing and shared registrations, batch editing across drawings, interval tracking, landmark alignment, import and `light.changed`. Address a row with `scope,drawing,registration` and pass the light-table revision on writes.

### Jobs, files and state

`job.start {plugin,id,version,input}` takes the provider's grant and `jobs`. A fresh helper receives the data. Use `job.poll {job}` for state and terminal output. Cancel or release with `job.cancel` or `job.release`. Keep at most four jobs per cut including retained results. After 300 seconds without collection the owner expires the job when polled. Apply a result only against its original target.

`file.import` and `file.export` take `plugin,id,version,path,options`. Both need `formats`. Import requires `file.read` and document read/write. The provider probes the first 4096 bytes, then decodes the file to a straight RGBA8 tile matching the active plane. Export requires `file.write` and document read. It encodes that plane to a new path. Binary input or output cannot exceed 16 MiB. Existing files are preserved.

`storage.get {scope,key}` and `storage.set {scope,key,schema,value}` require `storage`. Use a positive schema number and an ID key. Null deletes a value. Session values expire with the cut. User values need a preferences directory. Persistent data bound to a drawing uses Spider objects. Unsupported scopes return status 7.

For persistent per-project data use `scope:{kind,project,owner}` with `production.read`. The project ID must match the attached ATS. For `project` the owner is that same ID. For `person` or `task` use an existing person or a unique matched task ID. Storage stays private to the caller under local preferences. The headless host accepts `--sdk-state directory` to opt in. Use IDs up to 120 UTF-8 bytes for persistent path components. Each value, including its schema wrapper, permits 256 KiB.

[Provider contracts](providers.md) cover `image.start`, `image.apply`, `file.probe`, `file.thumbnail`, `stream.open`, `stream.read`, `stream.write`, `stream.apply`, `stream.close`, `stream.cancel`, `services.call`, `resources.list`, `resources.read`, `checks.run` and `workflow.plan`. Use `job.poll` with `metadataOnly:true` in JSON clients.

## Production and external synchronization

`production.read` enables `production.get` and `production.resolve`. The snapshot includes project ID, revision, cursor, people, tasks and totals. Holds and repeats share a task. Resolve up to 512 explicit cells with `revision,timeline,bank,cells:[{track,frame}]`. Use `project.seek` with a runtime drawing ID or bank, track and frame. It needs `commands`. `project.get` includes the visible drawing, selection and matched task when permitted.

Request `production.write` for changes. Use `production.attach {path?,project?}` with `file.read` to attach a sidecar. The optional project ID must match the file. Omit the path to reload the identified sidecar with its current ID. A byte-identical reload preserves its revision. Create with `production.create {request,path?}`, adding `file.write` for an explicit path. Use `production.identify {request,revision}` for a sidecar without a project ID. `production.people` requires project, request, revision and one of `person:{id,name,color}` or `remove:id`. A person with an active or retired assignment cannot be removed.

```python
from star_sdk import Client

star = Client(41972, "sheet")
snapshot = star.production()
person = snapshot["people"][0]["id"]
tasks = [row for row in snapshot["tasks"] if row["matched"]][:15]
if tasks:
    star.patch(snapshot, {row["id"]: {"assignee": person} for row in tasks})
```

This write example requires an attached, identified ATS with at least one person. It assigns the first 15 matching tasks. Use `{"assignee": None}` to unassign and `{"complete": False}` to uncheck. For raw `production.patch` send `project,request,changes`. Each change is `{id,if,set}` with identical field sets in `if` and `set`. Compare only changed fields. A conflicting value rejects the batch. Use 1–500 distinct task IDs and at most 128 KiB of serialized publication intent. Query `production.status {request}` until complete or failed. Keep your request key for recovery. The most recent 128 terminal receipts are retained per cut.

Use `IdMap` from the Python client to bind native project, person and task IDs to the peer's identifiers. Save its `rows()` in the peer and pass them to the constructor to restore. Import rejects ambiguous inverse mappings. After a renumber keep the same task ID and load matching timing. An obsolete session cannot write through a newly opened copy.

The listener accepts one UTF-8 line per TCP connection, limited to 1 MiB. Send a JSON-RPC 2.0 object with ID, method and `params:{token,client,args}`. For binary input or output, add `bytes` to `params` and follow the [packet framing rules](editing.md#exchange-binary-packets-and-follow-changes). Subscribe through `events.read {cursor?,limit?}`, or `Client.changes`. The journal contains 256 records. Handle status 3 by reading a new snapshot. `Client.reconcile` checks the project identity before returning refreshed data. The originating client can recognize `client:<name>`. Native controls use `star` and modules use `plugin:<id>`. An inverse edit gets its own request ID.

When a Python publication loses its reply, `UncertainPublication` retains `request_id` and `session`. Query `Client.receipt` with that request ID and the original session before resubmitting. A new session requires reconciliation.

### Open a companion for one cut

An active plugin with `companion`, `file.read` and `production.read` can call `companion.open {session,client,reuse?,operations?}` for a saved, identified ATS outside a package. The host binds an ephemeral IPv4 loopback port and returns `{port,token,session,project,path,sheet}`. Pass the credential privately to the intended application. Keep it out of command lines, logs, settings and public command results. The [Advanced Time Sheet plugin](advanced-time-sheet/README.md) supplies a child-only environment and clears it on startup.

Use the specified client name and JSON-RPC envelope. Defaults include `system.describe,project.get,project.drawings,project.seek,production.get,production.resolve,production.attach,timeline.get` and the light-table methods except import. The companion may reload only the linked ATS. The optional `operations` array can delegate `events.read,light.import,production.patch,production.people,production.metadata,production.status` individually. Each method still requires its normal grants from the initiating plugin. Companions cannot run arbitrary commands or edit exposure timing. Event origins use `companion:<activation>:<client>`.

The host accepts four companion connections per cut, one per plugin activation. Opening another replaces the previous credential. With `reuse:true`, the host returns `{existing:true}` for the same live link without returning its credential. A new link allows 60 seconds for first contact, then 15 minutes of inactivity. Call `companion.close {session}` to revoke it. Disabling the plugin, closing the cut or changing the attachment also ends the link. A CLI client cannot create a companion.

## Save events and remote tasks

Set `STAR_REMOTE_OUTBOX` to a private directory. Enable [Remote drawing tasks](examples/remote.cpp) with `ui,commands,document.read,events,file.read,file.write`. Bind the current drawing to a personal branch through the desktop form or the version 1 `bind` command with `asset,branch,base`.

A normal drawing save sends `document.checkpoint` to subscribed modules. A begin message freezes the asset binding. A worker encodes an independent Spider snapshot. Chunk events carry `id,session,drawing,generation,offset,size,final` with at most 1 MiB of data each. The cut holds up to four queued captures. A checkpoint reports a save intent, independent of local file publication. Unload and shutdown can interrupt an unfinished capture. Consume only folders with a complete `checkpoint.json`.

The plugin stores `drawing.spider` and `checkpoint.json`. Manual commit or 30 seconds of inactivity after a delivered save queues `commit.json` separately. A newer observed edit suppresses that commit until saved. The [local reference peer](remote.md) demonstrates acknowledgments, offline replay, branching, checked merges and restoration. A network adapter supplies its own authentication and transport.
