# Native ABI and dispatch

[中文](zh/abi.md) · [Architecture](README.md) · [Editor operations](editor.md)

## Function tables

The ABI 2 header is `<retas/star.h>`. These declarations use the export and calling convention macros from `<retas/plugin.h>`. The entry has C linkage.

```c
typedef struct star_packet_v2 {
    const char *json;
    uint32_t length;
    const uint8_t *data;
    uint32_t bytes;
} star_packet_v2;
typedef int32_t (RETAS_CALL *star_reply_v2)(void *, const star_packet_v2 *);
typedef int32_t (RETAS_CALL *star_call_v2)(void *, const star_packet_v2 *,
                                            star_reply_v2, void *);
typedef struct star_host_v2 {
    uint32_t size, abi, capabilities;
    void *user;
    star_call_v2 call;
} star_host_v2;
typedef struct star_plugin_v2 {
    uint32_t size, abi;
    void *user;
    star_call_v2 invoke;
    void (RETAS_CALL *shutdown)(void *);
} star_plugin_v2;
RETAS_EXPORT int32_t RETAS_CALL
star_plugin_load_v2(const star_host_v2 *host, star_plugin_v2 *result);
```

Use ordinary platform alignment and a library built for the host architecture. Check ABI 2 and both table sizes before reading fields. The caller supplies the result capacity. The module fills its supported prefix and returns `RETAS_OK`. Future fields append to a table. Keep the host table through shutdown. A failed load owns its own cleanup. After successful negotiation, the host invokes shutdown once before releasing the library. Stop threads and detach callbacks before returning.

The caller borrows a packet to the receiver for one call. JSON is a strict UTF-8 object of 1 to 1,048,576 bytes, excluding any C terminator. The binary slice holds 0 to 16,777,216 bytes. A nonzero length requires a valid pointer. Reject duplicate keys, nested containers beyond 32 levels, invalid UTF-8, nonfinite numbers, integer overflow and out-of-range coordinates. Check sizes before allocation or multiplication. Strings used as IDs, paths and display labels exclude embedded NUL.

A call sends `{"method":"project.get","params":{}}`. A provider receives `{"method":"invoke","params":{"id":"ink","kind":"output","input":{}}}`. Replies contain the result object directly and optional data. On success call the reply sink exactly once before returning, and propagate a failed sink status. On failure return a status and optionally deliver one diagnostic object with `message` and `details`. Copy borrowed slices inside the sink. Keep C++ exceptions inside each callback. The host rejects missing, malformed or repeated successful replies.

| Code | Meaning and caller action |
| --- | --- |
| 0 `RETAS_OK` | Consume the reply. An accepted async write still needs its terminal result. |
| 1 `RETAS_INVALID` | Correct the method arguments or manifest. |
| 2 `RETAS_DENIED` | Check grants, callback phase, locks and destination. |
| 3 `RETAS_STALE` | Discard the old target or cursor and read fresh state. |
| 4 `RETAS_FAILED` | Inspect the diagnostic. Reconcile any publication before a retry. |
| 5 `STAR_CONFLICT` | Compare the returned fields or reread the changed file. |
| 6 `STAR_BUSY` | Wait for the current operation to settle, then revalidate. |
| 7 `STAR_UNSUPPORTED` | Query capabilities or use a supported representation. |
| 8 `STAR_CANCELLED` | Release the draft and any pending UI. |
| 9 `STAR_LIMIT` | Reduce the page, rectangle, nesting or number of jobs. |

## Discovery and activation

```json
{
  "abi": 2,
  "id": "studio.ink",
  "title": "Ink tools",
  "version": 1,
  "library": "ink.dll",
  "capabilities": ["ui", "commands", "document.read", "document.write", "tools"],
  "contributes": [
    {"id":"ink","kind":"output","title":"Ink","version":1},
    {"id":"check","kind":"command","title":"Inspect ink","version":1},
    {"id":"inspect","kind":"button","title":"Inspect","slot":"star.panel.layers.footer","command":"check"}
  ]
}
```

The desktop catalog reads loose `*.retas-plugin.json` files and the single manifest inside each managed `<archive SHA-256>.star-plugin` directory. A library is a regular sibling file. The host validates its path and manifest on discovery. At activation the loader checks the manifest and code fingerprint again and loads a private copy of the verified bytes. IDs contain 1–128 ASCII letters, digits, dots, underscores or hyphens. Contribution IDs are unique within a plugin. The catalog uses `(plugin,id)` for lookup.

A package `version` is a positive integer or one to three unsigned numeric components separated by dots. A contribution version is an independent positive integer, default 1. Each `requires` entry names a plugin and can narrow the selection with release ranges or a published service ID and exact service version. Required providers activate first. An unmet optional requirement leaves its consumer active, while calls to the incompatible service return `STAR_UNSUPPORTED`. The [manifest guide](../../sdk/settings.md) defines range endpoints, conflicts and display metadata.

A `command` can set `requiresGrants` to a subset of its module's declared capabilities. The host requires that subset in addition to `commands` for discovery and execution. The same check applies to actions, service calls that delegate to a command and direct invocation. For example, a remote binding command can require file write permission even when its only editor request reads a document.

Before activation the desktop manager shows the requested mode and grants. Its local `pluginManager` record ties the approval to the folder selection, plugin ID, joint fingerprint of the normalized manifest and native code, full grant set and execution mode. A change to any of these requires approval. The automatic macOS folder follows the running bundle. An explicit folder selection uses its canonical path. Restoring a backup supplies the desired state, never execution authority. The CLI checks the explicit startup allowlist independently.

A failed scan preserves live modules. A successful scan unloads them. The desktop manager reactivates approved entries in dependency order. The helper verifies the parent’s manifest, fingerprint, ABI and grants. The parent owns contribution registration and capability checks. Each activation has its own identity. Disable, rescan and detected disconnection withdraw its contributions. Management operations are rejected during activation.

The installer locks the selected directory across verification, file staging, activation, profile publication and rollback. It holds the old modules until the replacement catalog can load. Before publishing the profile it checks the identity of every installed entry, including disabled packages. If a load or write fails, the host restores the catalog and attempts to move each original back in reverse order. If another writer occupies a rollback path, the host retains the staging directory and reports its location. The transaction covers the host's files and activations. It cannot undo arbitrary native code side effects or recover automatically from abrupt process termination.

| Grants | Purpose |
| --- | --- |
| `ui`, `ui.override` | Add UI or explicitly replace a supported native region. Replacement requires both. |
| `commands`, `draw`, `tools` | Register or run allowed commands, use legacy pen callbacks, provide tool stages. |
| `document.read`, `document.write` | Read artwork or submit a checked drawing edit. |
| `timeline.read`, `timeline.write` | Query timing or change authored exposures, cameras and references. |
| `production.read`, `production.write` | Inspect work or update ATS fields. Writes require both. |
| `events`, `services`, `storage` | Read permitted events, call providers or use private data. |
| `filters`, `formats`, `jobs` | Offer compute or format providers, start and collect isolated jobs. |
| `file.read`, `file.write` | Request named import or new export through the host. A path requires the corresponding grant. |
| `companion` | Issue a restricted connection to an identified ATS from an active plugin. |
| `workspace` | Use desktop workbench methods, subject to command-specific grants. |
| `protection` | Change group, plane, sheet, track and media protection with the matching read and write grants. |
| `project.save`, `system.clipboard` | Authorize native save and system clipboard actions separately. Detached exports and private clipboards use their own domain grants. |

A capability limits calls through STAR. Raw device, GPU, process and network access by a native library falls under its OS identity. Expose those facilities through owned adapters when the host can enforce their lifecycle. The public interface uses data packets for inputs and outputs.

## Preferences

The host reads a module's optional `settings` declaration during discovery. The [declaration and examples](../../sdk/settings.md) define the panel, section, typed field and UX objects. A declaring provider receives `params.settings:{version,values}` alongside `id,kind,input`. All values belong to that plugin. The editor owns the draft and validation, and publishes the snapshot after the user accepts it. Jobs and streams retain the opening snapshot. An additive button with `settingsPanel` opens the named local page.

The private `settings.changed` subscription requires `ui` and `events`. The host dispatches it once when a live module's resolved snapshot changes, outside cut event replay and with zero editor grants. `system.describe` exposes supported control names and the snapshot limit. The C function tables are unchanged.

## Execution, services and jobs

Use `system.describe {}` to query ABI, grants, methods, limits and slots. `extensions.list {kind?}` returns enabled descriptors. `extensions.invoke {plugin,id,version,input}` calls a matching provider. The caller needs the relevant grant, and a service request also needs `services`. A descriptor must opt in with `"public":true` for direct invocation by a client or a different module. Reject direct invocation of UI controls and events. Only the host sends lifecycle, input capture, notification and UI events. A public tool stage accepts caller-supplied data without any authority to inject input into a live gesture.

On every host call, intersect the activation grants, the initiating caller's effective grants and the callback phase mask. Propagate the intersection through commands, actions, service chains and jobs. Resolve the acting owner from the module stack, ignoring claims in the payload. A native user gesture starts with the selected module's grants. A provider reached from a read-only client cannot write through a more privileged module. At load, shutdown and inside isolated jobs the phase mask is empty. Restrict event and pure compute callbacks to read-only queries or local computation. Enforce this in the parent, including for remote callbacks. Allow cross-module calls on the owner thread up to eight levels. Reject self-entry, cycles, nested module management and calls from foreign threads or outside a live callback.

Each helper uses the private channel in [bridge.cpp](../../src/studio/plugins/bridge.cpp) with a bounded frame and separate payload bytes. A channel failure removes the affected module. Completed host requests retain their effects. Never replay a request implicitly. Trusted callbacks execute directly on the owning thread. Keep interactive callbacks short. Jobs carry detached data to a fresh helper with host requests disabled, so compute code can also run without a GUI.

Synchronous tools, widgets, overlays and cursors have a 400 ms helper deadline. Other synchronous calls and loading have ten seconds. This bounds a stalled helper, not the duration of an editor operation the host has already begun. Detach a disconnected activation before notifying the UI. Abort its gesture and deliver cancellation to surviving stages. A stream gets a private helper for its lifetime, while each image job uses a new cancellable helper.

| Method | Parameters | Reply |
| --- | --- | --- |
| `job.start` | `plugin,id,version,input` and optional binary input | `{job}` scoped to caller and session |
| `job.poll` | `job` | `{state:"running"}` or terminal `{state,status,result}` and output bytes |
| `job.cancel` | `job` | Terminal cancellation or the already completed state |
| `job.release` | `job` | `{}` after terminal state |

Bound outstanding work to four jobs per session, including retained results. After 300 seconds without an owner poll, cancel abandoned work and expire its result. Report stale on later access. Cancel and drain workers before releasing their channels at teardown. A cancelled result cannot publish. The caller must apply returned edits with their original preconditions. A provider that ignores cancellation in its own code must be terminable in the helper. Give the job owner an independent means of terminating the child while the I/O thread is waiting. Force termination on cancelled jobs and reap the child before destroying process state. A synchronous in-process fault has no recovery guarantee.

## Subscriptions

Declare `{kind:"event",id,title,topic}` for `production.changed`, `production.receipt`, `document.changed`, `timeline.changed`, `project.navigationChanged`, `project.selectionChanged`, `project.drawingsChanged`, `light.changed`, `media.changed`, `film.changed`, `project.focus` or `job.finished`. The owner observes committed revisions, including native edits and undo, and journals changes after settlement. Include a cursor with document and timeline snapshots. Coalesced changes carry a reset. Deliver matching records on a later owner turn outside the originating stack. Check event and domain grants. A callback receives the journal payload in `input` and returns `{}`. Suppress self-origin changes for automatic delivery, while keeping them available to polling clients.

The native `document.checkpoint` subscription requires `events` and `document.read`. It uses direct save callbacks outside the replay journal. At the save intent the editor synchronously sends `phase:"begin"` with the checkpoint ID, session, drawing, generation and cursor. Bind the request to these values before returning. STAR asynchronously encodes a frozen Spider snapshot and sends ordered `phase:"chunk"` callbacks with `offset,size,final` and at most 1 MiB of bytes each. An encoding failure includes `error`. Accept a snapshot only when every offset is contiguous and the final length matches the announced size. An interrupted delivery leaves no complete checkpoint. See [the plugin contract](../../sdk/operations.md) and [the reference outbox](../../sdk/remote.md).

Cap delivery grants by the initiating effective authority. Test completion without another interaction, loss and resnapshot, and unloading before delivery. Deliver terminal job and production receipts, including failures, only to a matching initiating activation that subscribed. Keep parked completions on the owning cut until it regains focus. Drop delivery on session destruction or activation replacement. Private receipts remain queryable by their owner. Notification callbacks are read-only. A subsequent write or explicit job collection can run in a new user command invocation. The host never turns a notification result into an edit.

## Language and tool boundaries

Keep the C ABI independent of editor headers. Supply a C++ wrapper that owns copied responses, a Python client for the external protocol and an installed standalone CMake target. Rust can bind the C layout. Lua and JavaScript adapters can target the same messages. A language binding must preserve 64-bit identities and distinguish null from an absent field. Provide a manifest checker, sample modules, a catalog inspector, event watch and a command-line runner. Reload by a successful rescan and explicit activation.
