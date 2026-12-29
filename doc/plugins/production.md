# Production, synchronization and external applications

[中文](zh/production.md) · [Architecture](README.md) · [Dispatch](abi.md)

The [Advanced Time Sheet plugin](../../sdk/advanced-time-sheet/README.md) by richard uses the same ATS as the native work panel. A producer assigns A1 through A15 once. STAR displays the assignment in its existing canvas, Xsheet, timeline and work panel. Checking or unchecking A3 in STAR updates the other application. On Windows the editor and STAR check the same session, project ID and sidecar. Other desktop platforms can reload a saved sidecar from the plugin panel.

## Identity and snapshots

| Key | Source and lifetime |
| --- | --- |
| `session` | Opaque token for the open cut. Obtain from `project.get` on each connection and after a focus change. |
| `project` | ATS `ProjectId`. Remains stable on move or rename. An independent fork needs a new ID and explicit remapping. |
| `person` | ATS `People[].Id` within the project. Name and color can change. |
| `task` | ATS `Layers[].Drawings[].Value.Id` referenced by `DrawingAt`. A new label for the same ID keeps the binding. |
| `drawing` | Runtime DrawingId for the artwork. Resolve from a matching exposure. Several assignments can share one file. |
| `cursor` | Pair `{epoch,seq}` for an in-memory journal. Persist at the consumer after applying an event. |

A peer with different identifiers stores a one-to-one mapping keyed by peer, project, kind and native ID. Validate the inverse when importing. Never infer a match from the visible number. An old sidecar without a project ID can be inspected locally. Synchronization writes require an explicit `production.identify` to persist an ID through the conditional writer. If a rename changes the displayed number without updating the sheet, mark the task unmatched until the sidecar and sheet agree. Do not silently reassign work.

Use [Production::tasks](../../src/studio/project/production.cpp), [WorkReport](../../include/retas/studio/production.hpp) and the native [work panel](../../src/studio/app/work_panel.cpp) as the definitions of task membership, counts, original/inbetween classification and completion. Holds and repeated appearances of the same ID count once. Distinct IDs with the same label retain distinct records. A physical drawing with multiple candidate task IDs needs an exposure or explicit task selection.

## API

All project operations after `project.get` take `session`. Any enabled caller can bootstrap with `project.get`. Return only `session` by default. Add drawing identity and blank state for `document.read`, `timeline.read`, `production.read` or `commands`, timing and selection for `timeline.read` or `production.read`, and ATS identity and current task only for `production.read`. Navigation needs `commands` and returns the same filtered context. Production reads need `production.read`, writes also need `production.write`. The host checks focus, busy jobs and the affected sheet. The table lists additional parameters. Unknown fields on writes fail validation.

| Method | Parameters | Result |
| --- | --- | --- |
| `project.get` | `offset?,limit?,selectionRevision?` | `session,drawing,blank,timeline,frame,track,bank,selection,project,task`. Selection describes sheet bounds or selected timeline cells. Empty and unbound positions are explicit. |
| `project.seek` | `drawing` or `bank,track,frame` | Current context. Requires navigation through `commands`. |
| `production.get` | `offset?,limit?,revision?` | `project,revision,cursor,people,tasks,totals,note,total,next`. Limit defaults to 100 and caps at 500. Later pages require the same revision. |
| `production.resolve` | `revision,timeline,bank,cells:[{track,frame}]` | Resolve 1-512 cells in order through the current assignment grid. Return `state,id` per cell. |
| `production.report` | `revision?,track?` | Read per-track workload, assignee totals and transfer hints for an optional track. |
| `production.metadata` | `project,request,revision,note?,mouth?` | Publish note and mouth-track changes through the same conditional ATS writer. |
| `production.attach` | `path?,project?` | Validate timing, layer order and the optional project ID before binding. Without a path, reload the current identified ATS. An identical reload keeps the revision. Requires `file.read`. |
| `production.create` | `request,path?` | Create from the current sheet at a new sidecar location. A specified path requires `file.write`. |
| `production.identify` | `request,revision` | Assign a generated project ID only if none exists. |
| `production.people` | `project,request,revision` and one of `person:{id,name,color}` or `remove:id` | Add, rename, recolor or remove an unused person. Color is `#RRGGBB`. |
| `production.patch` | `project,request,changes` | Update 1-500 distinct tasks in one conditional publication. |
| `production.status` | `request` | Caller-scoped receipt with `state,status` and diagnostic or new revision. |
| `events.read` | `cursor?,limit?` | `cursor,events,more`. Requires `events` and the read grant of each delivered domain. |

For an explicit derived exposure, resolve holds through `Production::progress` and return `matched` with the task ID, `blank` for empty timing or `unmatched` for an inconsistent binding or primary bank. Return `ambiguous` for a film-only lookup with competing task IDs. Return null IDs for unresolved results. For the current task require a bound, matching active film at the cursor. Report an unbound view explicitly. An Xsheet selection is a rectangle with inclusive endpoints. Page sparse timeline selections using `project.get {offset,limit,selectionRevision}` with a maximum of 512 pairs and a `next` offset. Reject a changed selection between pages.

A task includes `id,label,track,name,first,uses,starts,matched,role,nativeLabel,origin,sources,redraw,assignee,complete,locked,ambiguous`. Track and frame coordinates start at zero. Roles are `key`, `inbetween` or `unknown`. Locked pins numbering during conversion. Matching tasks still allow assignment and completion changes. Omit or page long start lists with an explicit continuation. Never truncate silently.

The production revision covers ATS source and binding, selected timeline, sheet content and film mappings. A page switch, remap, undo or reload invalidates older pages and appends a reset on a changed view. A snapshot beyond the reply limit returns `STAR_LIMIT` even at the minimum page size if the people, note or a single task still cannot fit. Never treat that error as an empty roster.

A production patch carries the former and desired value of each changed field. The following request updates two tasks. Supply actual IDs and the current session.

```json
{
  "method":"production.patch",
  "params":{
    "session":"s1","project":"cut-17","request":"assignment-41",
    "changes":[
      {"id":"task-1","if":{"assignee":null},"set":{"assignee":"artist-2"}},
      {"id":"task-3","if":{"complete":true},"set":{"complete":false}}
    ]
  }
}
```

Omission preserves the property. A null assignee removes the assignment. A nonempty assignee must exist. Completion accepts only booleans. Require exactly the same nonempty set of fields in `if` and `set`. Validate every task against the current source and native sheet. Accept the desired value as an idempotent no-op. If any other current value differs from the supplied former value, return `STAR_CONFLICT` with the affected ID, field and current value before writing anything. Concurrent edits to different fields compose. A full file change outside STAR triggers the existing conditional file check even for disjoint fields. Reattach and reconcile.

## Publication and recovery

```text
  native work controls --------+
                               +--> validate -> one work_job per cut
  SDK patch -> check receipt --+                      |
           |                                  frozen source + edits
           +-- duplicate -> prior state               |
                                          conditional ATS write
                                           /                 \
                                  disk conflict             finish_production
                                    or error                 /             \
                                     |                source changed    installed
                                failed receipt             |               |
                                                    reload required     event + receipt
```

Apply the same comparison to delayed native assignment choices. Capture both original fields by stable task ID when the draft selection is made. Validate only touched fields against the current source immediately before starting the worker. An incoming change to a touched field invalidates the draft unless already at the desired value. Keep disjoint changes. Invalidate a draft when its selected person ID no longer matches the selected row or its ATS binding changes. When a native write wins first, the peer must recheck its former values. Test both orders.

Extend `WorkEdits` with a map from ATS task ID to optional assignee and completion changes, separate from its uniform native batch, and a conditional initial project ID. Expose the stored ID from `Production`. Reject mixed uniform and per-task edits, validate the union of touched IDs, and apply all fields to one copy of the source. Validate the resulting ATS before writing. Conditional ID initialization checks the revision and requires an absent or empty ID.

Capture all edits into one [Project::save_production_async](../../src/studio/project/storage.cpp) request. Preserve unknown ATS properties and retired entries. The owner calls `finish_production`, updates the native filters and repaints. A returned `pending` means the job was accepted. A successful file write followed by a changed in-memory source requires reconciliation. Report a failed receipt instead of replaying it. Refuse another writer while the cut is busy. A write to a packaged project follows normal STAR package publication rules.

Scope request keys to session and authenticated client or module. Retain at least 128 recent receipts per cut and every pending receipt. A duplicate with identical arguments returns the existing receipt. Different arguments under the same key conflict. After eviction, restart or loss of the session, read state before deciding whether a new patch is needed. The client must retain its intended changes until terminal publication.

On each successful production publication, append `production.changed` with `seq,origin,request,revision` and changed records or `reset:true` for a full refresh. Native controls use origin `star`. Origins use `client:<client>` and `plugin:<id>` for those callers. A native `event` contribution declares `topic:"production.changed"` or `topic:"production.receipt"` and follows the [delivery rules](abi.md#subscriptions). A subscriber acknowledges its own origin without sending the event back. Inverse edits, including unchecking a task, are new publications with their own IDs. File publication is outside drawing undo. To reverse an assignment send the inverse conditional patch using the last published values as preconditions.

Keep 256 recent events per cut. A read without cursor starts at the current tip. On a gap, wrong epoch, future sequence or changed cut, fetch a new snapshot. Paginate against the same revision and consume events after the first page's cursor. If the snapshot becomes stale, discard the partial pages. Advance past unauthorized entries without returning their data. Long-offline consumers reconcile by ID, including removals. Native sheet remapping and ATS attachment invalidate prior matches and trigger refresh. The transport implements subscription by cursor polling, allowing the client to disconnect between reads.

## Plugin-launched applications

An activated plugin with `companion`, `production.read` and `file.read` requests a private listener with [`companion.open`](../../sdk/operations.md#open-a-companion-for-one-cut). The cut owns the listener. The host grants one client access to the same identified sidecar for task reads, guarded reload, drawing navigation and light table registration within the caller's permissions. It records the origin as `companion:<activation>:<client>`. Only the native caller receives the temporary credential. The plugin revokes the connection with `companion.close` or by unloading. The launcher can explicitly delegate `events.read`, `light.import`, `production.patch`, `production.people`, `production.metadata` and `production.status`. The caller’s grants still bound every operation.

The Windows editor saves the ATS through its revision-checked writer. STAR reloads only that path and verifies its project ID before replacing the in-memory source. The editor checks the resulting snapshot against the disk revision. A no-op task receipt describes the in-memory value. It cannot certify that an external writer left the file unchanged.

## Local protocol

Enable a desktop or headless listener explicitly with `--sdk-port N --sdk-grants production.read,production.write,commands,events`. Supply an unpredictable shared secret of at least 32 bytes in `STAR_SDK_TOKEN`. Read and remove the token from the process environment at startup before any module load, rendering helper or worker spawn, even with the listener disabled. Child environments must exclude it. Test the absence in both normal helpers and isolated jobs. Bind IPv4 loopback only. Reject missing credentials and unknown grants at startup. Keep credentials out of command arguments, responses and logs. Use the listener only with trusted local clients. All holders share the configured authority. Client names partition receipts and identify echoes. They do not authenticate separate users.

Use JSON-RPC 2.0 with one request and one response per TCP connection. Send a newline-terminated UTF-8 header of at most 1 MiB with string or integer ID, method and `params:{token,client,args,bytes?}`. Client names and request keys follow the native ID grammar. Echo the ID with `result` or `error:{code,message,data}`. Application errors use `-32000 - status` and include `data.status`. Omit `bytes` for plain JSON. Otherwise use [packet framing](../../sdk/editing.md) with up to 16 MiB per direction. Authenticate and receive the complete packet before dispatch. Drop notifications without IDs and reject batch requests. The editor polls without blocking and limits idle time and concurrent clients.

Treat the endpoint as disabled by default. The desktop only serves the focused cut. The headless host operates on the project selected at launch. The peer can use the same protocol from Python, a native plugin can call the same methods through its host table, and a vendor adapter can translate a different peer protocol.

## Acceptance

Start with 15 distinct tasks, one repeated A3 exposure and two people. Assign the range in one request, filter by owner in STAR, reassign one task and unassign another. Check then uncheck A3 through native controls. Verify both peer updates, correct totals and no duplicate echo. Rename A3 while retaining the ID and reload matching timing. Race assignment against completion, then race two different assignees. Disconnect, publish changes, resume from cursor, overflow the journal and recover by full snapshot. Test a parked cut, a stale file, a removed person, a mixed assignment/completion batch with an invalid member and failure after the file writer completes. Add an ABI 2 subscriber, a failed job receipt, a conflicting native draft, a disjoint native edit and two clients reusing the same request key. Run the same host contract with a loopback peer before testing against Richard's application.
