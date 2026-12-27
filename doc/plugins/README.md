# STAR extension architecture

[中文](zh/README.md) · [Native contract](abi.md) · [Preferences and packages](../../sdk/settings.md) · [Production and synchronization](production.md) · [Editor and providers](editor.md) · [Delivery plan](plan.md) · [Installed SDK guide](../../sdk/README.md)

The editor owns the open cut, its histories and publication of results. A native extension, an external program and a batch client use the same operations on that cut. The contracts here specify the design target. Discover the operations available on a particular host with `system.describe` and use the installed headers for binary compatibility.

See [the installed methods](../../sdk/operations.md) for calls, grants and failure handling and [the provider reference](../../sdk/providers.md) for callback schemas and examples. The [remote drawing plugin](../../sdk/remote.md) consumes save events. It keeps transfer, branch history and merge decisions outside the editor.

## Where edits run

```text
  C / C++ library          local application or Python         headless client
    |         |                         |                           |
  helper    trusted module         opt-in loopback                  |
    |         |                         |                           |
    +-------- Plugins --------+         |                           |
                              v         v                           v
                     window thread / owner of a headless Project
                              |   grants, validation, session token
                    +---------+---------------+-------------------+
                    |                         |                   |
      ProjectSession.project            ProjectSession        job manager
         |           |                    .work_job               |
     Document    ScoreDocument         frozen ATS source     detached input
      history     sheet history           |                       |
         |           |                 file worker          provider helper
         |           |                    |                       |
         +-----------+---- refresh <--- finish or error     result or cancel
                                |                                 |
                         event journal <--- explicit checked edit-+
```

The [workbench](../../src/studio/app/app.hpp) moves a cut and its outstanding jobs together when switching views. Bind the SDK state to that cut. At dispatch the workbench lends its current Project and view coordinates to the owner thread. A request carries an opaque session token. Opening another cut, including another copy of the same ATS file, changes the token. A parked completion goes to the parked cut. A poll against another token returns stale.

[Project](../../include/retas/studio/project.hpp) resolves exposures, drawings and references. [Document](../../include/retas/document.hpp) owns editable layers, planes, selection and drawing history. [Production](../../include/retas/studio/production.hpp) retains the source bytes for conditional ATS publication. The SDK translates requests into those owners' operations. The render worker and file writer receive detached snapshots. The SDK keeps extension code out of both processes.

## Three ways to extend STAR

| Consumer | Entry and authority | Example |
| --- | --- | --- |
| Installed native module | A user enables a manifest. STAR loads the DLL, dylib or shared object in its own helper by default. The manager records approval for the local folder choice, exact code and manifest, grants and execution mode. An explicit CLI activation lasts for one launch. | A pressure processor and a layer inspector |
| External application | The user starts the local endpoint with a token and explicit grants. The application authenticates each JSON-RPC request. | A production sheet assigns drawings and consumes completion changes |
| Batch operator | A command-line host opens a project and executes the same methods without a window. A Python client can script either host. | Inspect every cut, run an operator and write a new delivery file |

Keep [ABI 1](../../sdk/include/retas/plugin.h) intact. Its controls, seven commands and DGA pen continue to use their existing callbacks. ABI 2 adds a length-delimited call interface, a catalog of contributions and binary payloads. The SDK package can ship both headers together. Package version, ABI version, method availability, extension version and stored data schema have separate meanings.

## Invariants

1. The application grants operations to a caller at activation or endpoint configuration. Only the receiving host establishes identity and authority. A contribution declaration cannot grant access.
2. One cut owns one stream of published changes. A client reads a snapshot and its cursor together, then consumes newer entries. A lost reply calls for reconciliation. Retrying a write without a precondition can duplicate an edit.
3. Address artwork by session, drawing ID, generation, layer and plane identities. Address production work by ATS project and task IDs. Address exposure changes by timeline, bank, track, frame and revision. A label or path alone identifies none of these.
4. Prepare a drawing edit on detached data. Validate every operation, target and capability before publication. One accepted batch on one drawing contributes one history item. Sheet edits and file writes have their own publication rules.
5. An extension returns data, a proposed operation or a UI description. The editor validates and applies it. A provider cannot convey a native pointer through a message. Only the editor can bind a result to a new revision.
6. A missing extension leaves its stored payload and last materialized appearance intact in a supporting container. Report loss before conversion to a format that lacks those fields.

## Boundaries and costs

Desktop native extensions run with the user's OS account. A helper limits crash propagation. File and network restrictions at the API boundary do not sandbox arbitrary machine code. A trusted library can still block or crash STAR. Mobile builds keep their embedded renderer and omit native loading and the external listener.

The callback path is synchronous. Input handlers need small bounded packets. Send heavy work to an isolated job and return control to the window. Copying and encoding large tiles costs memory and time. Use rectangular reads, paging and bounded jobs. Closing a module removes its contributions and cancels work for that activation. A committed change survives a later callback failure.

The stable contract excludes private C++ object layouts, window pointers, raw GPU resources, implicit conversion of native file formats and distributed locks. Publication checks a captured source locally. A remote service that needs leases must supply them. The [implementation gates](plan.md) distinguish interoperable SDK mechanisms from vendor-specific integrations.
