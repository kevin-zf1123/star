# Implementation and acceptance plan

[中文](zh/plan.md) · [Architecture](README.md) · [ABI](abi.md) · [Production](production.md) · [Editor](editor.md)

Each gate delivers a usable path from an independently built client to a real host. These are acceptance criteria for the design. The installed [SDK guide](../../sdk/README.md) documents the shipping surface. Keep an unsupported operation absent from discovery until its owner, permission check, failure handling and behavior test exist.

## 1. Host, production and external synchronization

The Production API owns people, tasks and ATS changes. The Synchronization API owns identities, conditional updates, receipts and replay. The External API serves these operations to independent applications.

1. Install C and C++ headers alongside ABI 1. Extend [manager](../../src/studio/plugins/manager.cpp) and [bridge](../../src/studio/plugins/bridge.cpp) with size negotiation, strict manifests, capability checks, bounded packets and provider dispatch. Keep the helper default and test explicit trust separately.
2. Add a per-cut dispatcher and journal. Connect the desktop's [ProjectSession](../../src/studio/app/app.hpp) and a headless project to the same operations. Bind the local JSON-RPC server explicitly. Supply a Python client with polling and reconciliation.
3. Route work edits through [Production](../../include/retas/studio/production.hpp), the conditional [writer](../../src/studio/project/storage.cpp) and both active and parked completion paths. Keep native filtering, completion markers and saved ATS fields in agreement.
4. Exercise [the 高级律表 scenario](production.md#acceptance) with independent client and server processes. Test origin, deduplication, same-field conflict, disjoint changes, reverse operations, stale pages, gaps and bad credentials. Record separately whether the peer application itself was available.

A prerequisite for every further gate is that an ABI 1 sample still loads, draws and unloads. A failed ABI 2 load must leave it active. Test rejecting grants, failed scans, disconnected helpers and session switches.

## 2. Documents, actions and workspace

Provide checked queries, typed command descriptors, execution, event reads and per-owner state. Integrate command lookup into menus, shortcuts and recorded actions. Extend the tools, inspector, layers, timeline and assignment panel by semantic ID. Provide an independent panel, custom widget and reversible native region replacement. Resolve duplicate bindings and hidden slots without disabling the extension manager.

Exercise a layer inspector that edits two properties in one undo step. Attempt an invalid second edit and verify both originals remain. Test insufficient grants, navigation away and back during a job, locks, selection and generation races, undo, redo and switching drawings during a draft. Disable the replacement and verify native controls return. Run the same command in an action and through the headless interface where applicable.

Use [declarative settings](../../sdk/settings.md) for a pressure curve, an audio packet size and a remote outbox. Switch pages, search, edit a conditional control, restore one plugin's configuration and cancel. Check that a failed native validation or disk write publishes no draft. Verify that valid edits reach both isolated and trusted callbacks once and that existing jobs and streams keep their snapshots.

## 3. Input, drawing and interactive providers

Connect [ToolRecipe](../../include/retas/studio/process.hpp), ordered samples and the [gesture queue](../../src/studio/project/stroke_queue.cpp) to configurable input, processor, ruler and output providers. Provide a native terminal stroke, brush and path adapters, temporary overlays and cancellation. Keep capture and final publication on the editor side.

Drive the native pen through an independent pressure processor. Exercise a second output, invalid pressure, lost capture, cancel, locked planes, stale selection and a slow provider. Verify one undo step on release and no commit on cancellation. Check view transforms and pixel coordinates with zoom and rotation.

## 4. Timing, stage and review

Expose timeline enumeration, exposure reads, authored edits, references and stage channels using [Project](../../include/retas/studio/project.hpp). Supply provider contracts for extra columns and tracks, onion skin, playback lists, interpolation, audio cues, review overlays and inbetween proposals. Treat preview-only results separately from authored edits.

Build a sheet inspector that reads holds and blanks, reassigns an exposure, changes pages and checks a camera key. Verify shared drawings remain shared, a locked sheet rejects writes, preview leaves authored timing untouched and a stale timing edit cannot overwrite new work. Check undo through the same timing owner as the native action.

## 5. Compute, files and media

Offer isolated jobs with progress by state, cancellation and result disposal. Connect tile operators, generator and blend providers to validated preview and explicit apply. Separate codec, container, thumbnail and export operations. A developer can implement a PhotoSpider-backed operator without passing private render resources across the boundary.

Run a filter in a separate helper, compare known pixels, cancel another job and reject a stale result after an intervening edit. Exercise a non-native file round trip, wrong signature, malformed dimensions, oversized payload, attempted overwrite and plugin failure. Verify the UI remains available during asynchronous work.

## 6. Persistent objects, services and distribution

Bind versioned state to stable owners. Integrate a Spider fallback, dependency discovery and service calls. Exercise resource enumeration, project checks, review or delivery steps and a missing service. Package the SDK with standalone examples, manifest validation, discovery, event inspection and batch tooling. Verify an install-prefix-only build with a third-party compiler invocation.

Save a provider-owned object, reopen without the module, render its fallback, save again, reinstall and recover the source and parameters. Verify other extensions survive. Test incompatible versions, a dependency cycle, a missing provider, an abandoned job and repeated enable/disable.

Import a single ZIP, a multi-file drop and a nested collection. Check required and optional version ranges, conflict recovery, linked activation, filtering and the complete review list. Cancel during approval and verify that no package or approval changed. Upgrade, downgrade, uninstall and restore one plugin and a complete set. Verify original ZIP bytes, settings and enabled states independently. Test a damaged package, a second writer and a failed activation. Restart with the same profile, then change a grant, mode or installation directory and verify that consent is requested again. Move the macOS application and its sibling `plugins/` together.

## Behavior tests

| Scope | Executable or script |
| --- | --- |
| Native activation, grants, drawing operations, history, objects and checkpoint delivery | [star_sdk_contracts](../../tests/studio/sdk.cpp) |
| Real window, gesture cancellation, failed helpers, command forms, native production controls and cut switching | [star_sdk_desktop](../../tests/studio/sdk_desktop.cpp) |
| Plugin preference pages, draft isolation, validation, session scope and restore | [star_sdk_preferences](../../tests/studio/sdk_preferences.cpp) |
| Window controls, multi-file import, drag and drop, authorization and selective restore | [star_sdk_manager](../../tests/studio/sdk_manager.cpp) |
| Dependency selection, bounded archives, original packages, directory locking and rollback | [star_sdk_packages](../../tests/studio/sdk_packages.cpp) |
| Operators, streams, timing providers and service dependencies | [star_sdk_providers](../../tests/studio/sdk_providers.cpp) |
| JSON-RPC, 高级律表 scenarios, conditional ATS publication, reconnection, stable storage and export | [star_sdk_peer](../../tests/studio/sdk_peer.py) |
| Independent local repository, replay, fork, merge and restore | [star_sdk_remote](../../tests/studio/sdk_remote.py) |

## Integration boundaries

The SDK supplies contracts for external hardware, tablet transforms, brush materials, color transforms, print, video and audio codecs, scanners, font and asset catalogs, remote storage, review workflows, model inference, collaboration and business systems. Each adapter owns its device SDK, model, remote protocol, licensed codec or company policy. Host tests use deterministic local providers. Third-party application interoperability, a platform-specific runtime sandbox, dedicated Rust/Lua/JavaScript packages and vendor hardware certification require separate validation. The manager installs local packages. Distribution through a remote service or marketplace remains outside the host.

Use focused SDK, production, document, timeline, file and desktop behavior tests at their respective gates. Verify the new headers from an installed prefix and exercise both isolated and trusted calls. Run checks on available platforms and distinguish them from untested targets. A public interface change updates the English contract and its Chinese mirror in the same change.
