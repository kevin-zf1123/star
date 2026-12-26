# Editor, project and rendering boundaries

[中文](zh/architecture.zh.md) · [Studio guide](studio.md) · [Documentation](README.md) · [Workspace decisions](workspace-design.md) · [Document and effects](spider-effects.md) · [Export](exports.md)

Each open cut owns an editing session with separate histories for the drawings and the sheet. Canvas and Xsheet views follow a session by ID while background workers consume immutable snapshots. A view can switch drawings and reuse imagery without changing document identity or history.

## Desktop data flow

```text
  spiderUI widgets and input                  extension process or trusted module
          |                                            |
  retas_studio_frontend <------------------------- host callbacks
          |
  editing thread -> Project -> ScoreDocument -> SXF / XDTS
          |             |            |
          |             |       ATS assignment by drawing ID
          |             |
          |       Drawing A1, A2, ... -> Document + per-drawing history
          |             |                              |
          |       render snapshot                 save snapshot
          |             |                              |
          |       coordinator thread           encode on a background thread
          |             |                              |
          |      shared memory + control channel       +--> CEL, DGA, CLIP, Spider
          |             |                              |
          |       retas_render_worker                  |
          |         /     |     \                      |
          |      band    band    band                  |
          |         \     |     /                      |
          +---- accept by drawing ID and generation ---+
          |
  preview, references, background -> GPU presentation
              └─ filter draft → device passes → retained glass backdrop
```

The input thread appends ordered samples and a release marker to the [stroke queue](../src/studio/project/stroke_queue.cpp). A worker applies those samples to a private [gesture](../src/studio/project/gesture.cpp). For an incremental preview it hands an immutable scene and the changed rectangles to a separate display worker. If another scene arrives before composition starts, the newer job inherits the rectangles from the superseded scene. Input packets remain ordered. The window receives the resulting pixels and submits the frame. Release checks the drawing, current generation, layer, plane and selection before publishing the edit. Cancellation drops the draft. The worker renders the settled document. The window keeps an earlier display image available while the next committed preview is pending.

## Interfaces and ownership

The session allocates a `DrawingId` independently of file paths and cel numbers. A [drawing key](../include/retas/studio/project.hpp) pairs the ID with a content generation. In this C++23 example, editing drawing 17 or switching to drawing 18 makes the requested key unsuitable for the active view.

```cpp
#include "retas/studio/project.hpp"

using retas::studio::DrawingKey;

constexpr DrawingKey requested{.id = 17, .generation = 4};
static_assert(requested == DrawingKey{17, 4});
static_assert(requested != DrawingKey{17, 5});
static_assert(requested != DrawingKey{18, 4});
```

The application serializes edits on its window thread. A `Drawing` keeps a strong reference to its `Document`. Selecting a different exposure changes the active ID, the cursor and the view. A held exposure resolves back to the earlier drawing, so both locations edit the same artwork. An unresolved or empty exposure blocks edits even while the project retains a previously selected ID. A file name, displayed label or exposure index never serves as a render result key.

| Owner | Responsibility |
| --- | --- |
| [studio/project](../src/studio/project) | Cut discovery, resident drawings, exposure lookup, exchange formats, production assignments, tool sessions and save snapshots |
| [studio/app](../src/studio/app) | Workspace layout, command availability, input mapping, timeline orientation, film strip, preview residency, dialogs and presentation |
| [studio/media](../src/studio/media) | Drawing codecs, CLIP attachments, baked export copies, movie and image encoding, gallery snapshots, presentation timestamps and audio output |
| [studio/render](../src/studio/render) | Job queue, process lifetime, shared memory, parallel CPU drawing, SIMD display conversion and optional GPU exposure assembly |
| [SDK](../sdk/README.md) and [extension host](../src/studio/plugins) | Discovery, capability negotiation, editor methods, provider callbacks, local clients and isolated jobs |
| [document](../src/document) | Layers, planes, selection, floating content, revisions and [typed undo](reference/vector-paint.md#restore-layer-content-with-undo-and-redo) |
| [tools](../src/tools) | Tool-specific constraints, sample interpretation and editing operations including the [Stylos pen](stylos-vector-pen.md) |
| [canvas](../src/canvas) | Sparse raster storage, view transforms, guides, previews, light-table composition and image output |
| [vector](../src/vector) and [filters](../src/filters) | Vector geometry and topology, graph mutations, renderers and image operators |
| [workflow](../src/workflow) | Sequences, batch operations, exposure editing, shortcut resolution and playback |
| [io](../src/io) and [platform](../src/platform) | Archive and image codecs, native preference formats, operating-system paths and fonts |
| [cli](../src/cli) | Headless inspection, conversion and workflow commands built on the core |

The [build graph](../cmake/Studio.cmake) links the installed `spiderUI::spiderUI` target to the frontend. Only the frontend translates widget IDs and input events into application actions. The editing and rendering code shares `retas_core`. The [plugin contract](../doc/plugins/README.md) keeps application objects and window pointers inside the editor. ABI 1 exposes controls, commands and a DGA pen. ABI 2 passes bounded JSON and byte slices through a C table. An opt-in loopback endpoint and the headless host call the same [dispatcher](../src/studio/plugins/session.cpp).

Each open cut retains its own session token, journal, job ownership and production receipts. The editor checks the calling module, the initiating grants and the operation before publishing on the owner thread. An isolated computation gets detached data and returns a result for explicit application. The workbench rechecks the target after a tool, filter or file dialog. Provider objects bind a source and versioned parameters to a materialized Spider layer. Local recovery retains this data. Read-only snapshots shared with other modules contain the visible artwork.

The [remote task example](../sdk/examples/remote.cpp) binds a save intent to a personal branch and queues a checkpoint outside the editor. A commit is a separate request. STAR owns capture and delivery to the plugin. The [local reference peer](../sdk/remote.md) uses SQLite for immutable snapshots and conditional branch updates. A site-specific consumer owns network access, authentication and merge policy.

[PhotoSpider](../cmake/PhotoSpider.cmake) supplies storage and selected image operations. Initialize it with `git submodule update --init -- external/photospider` before configuring a fresh checkout. STAR builds a static target from an explicit source list. [The canvas adapter](../src/canvas/process.cpp) calls the allocator, blend and transform primitives, flood fill, gap closing, mask morphology and the Euclidean distance transform. The [freeform gradient](../src/tools/gradient.cpp) collects boundary colors separately for each connected region. It reuses the nearest-site workspace to measure both distances. Adding an operation requires adding its implementation dependencies to that target. The application does not enumerate the full operator catalogue.

The [effect host](../src/canvas/effect_graph.cpp) owns a PhotoSpider `GraphContext`. It validates named operators and storage bindings before preparing a sequence of passes on straight RGBA8 buffers. [The device adapter](../src/studio/render/effects_gpu.cpp) can reuse the prefix before an edited operation and submit the rest of the graph through spiderUI. This division keeps shader bytecode and program lifetimes with the application. A document carries typed operations and their data. [Graph ownership](spider-effects.md) specifies mask order, limits and cache invalidation.

[Enclosed fill](../src/tools/closed_fill.cpp) builds a byte mask inside the lasso. It traces the exterior using temporary clearance barriers and then follows the original ink boundary to refine the result. Parallel workers classify independent bands. Column sweeps use NEON or SSE2 for complete blocks and scalar processing at the edges. Spans in a flood queue have a single owner. Binary masks and float masks with at least 65,536 pixels use a run-based flood. Smaller float masks use the general flood kernel.

[Editable colour tiles](../src/canvas/planar_tile.hpp) use one page-aligned allocation in channel, row, column order. The row stride equals the tile's valid width in samples. A cropped row can start at an unaligned address. Native codecs and old byte-oriented callers still consume packed data. The [tile backing](../src/canvas/raster/tile.cpp) provides that representation at the boundary. The CEL and DGA formats do not require the editor to keep the packed representation in memory at all times.

Both 8× 1-bit line families keep the global `Raster::tile_side` of 256 samples. Their logical grids grow by eight on each axis for an aligned region. Empty tile addresses require no encoded stream. The [Spider directory](../src/studio/media/spider_blocks.cpp) uses a physical grid and validates its pitch against the actual drawing plane.

The [workspace](../src/studio/app/workspace.hpp) stores a distinct view ID for each panel instance. A panel instance owns layout and view settings such as its channel model. Duplicates share the active project, ink and tool state. The docking tree and the compact orb layout both use these view IDs. The Xsheet, floating timeline and docked timeline read one `ScoreDocument`. Undo in the main Xsheet targets its timing history. Returning to the paper restores drawing undo.

The [canvas](../src/studio/app/canvas.cpp) has a full-window painting extent and a distinct input rectangle. A layout change preserves the paper transform. A resize clips the visible region until the user requests a new fit. The scene paints the drawing, glass panels and controls in depth order. The client title and the status capsules sample the same scene. Only controls at the top of the input stack can claim a pointer. [Workspace decisions](workspace-design.md) covers focus, compact layout and detached views.

On desktop, [run_desktop](../src/studio/app/window_profile.cpp) passes a separate `spiderui::WindowPlacement` to the window host. At clean exit it updates only `mainWindow` in the local settings. The client rectangle and monitor work area use the same desktop coordinates. The host restores the saved logical size using the destination content scale and applies maximisation separately. Where the compositor owns placement, the host requests the saved size alone.

[Home](../src/studio/app/home.cpp) keeps an optional last drawing in each local recent-project record. A member name matches only an entry already loaded from the same source. The member never supplies a path for file access. STAR checks the displayed drawing at the recorded exposure before restoring the playhead. Reopening an archive therefore works across extraction directories. Session recovery takes precedence when the user chooses **Resume session**.

The [modifier orb](../src/studio/app/modifier_pad.cpp) tracks contacts by device and pointer before pen priority and multi-touch gestures. A drag collects keys along its path. Additional taps join that drag until the initiating contact ends. The held flags use the active input profile and are cleared on focus loss. Only the orb placement is saved.

[Input profiles](../src/studio/app/input.cpp) store shortcuts, modifier rules, named subtools and action sequences. Source rules can match the subtool and layer together, then the subtool, tool and layer together, layer, tool or common scope. A temporary target specifies a tool and optionally a particular preset. Starting a stroke copies the resolved settings. The window thread also polls the [translation service](../src/studio/app/text.cpp) for complete MessagePack catalogs and rebuilds labels when the language changes.

### Active strokes and native surfaces

[Pen geometry](../src/tools/vector/ink_stream.cpp) retains emitted spans. Smoothing, attachment, brush spacing and endpoint profiles determine which suffix can still change. For example, a fixed-length taper can settle the portion outside its reach. A taper specified as a percentage of the final length can still change earlier widths. The [material renderer](../src/tools/brush/drawing.cpp) stores coverage in 256 × 256 tiles. A preview and a saved stroke use the same path and sampler. The [spatial index](../src/tools/vector/drawing_index.cpp) narrows a swept edit to candidate spans. The editing tool checks overlap and expands the operation to connected spans or a full line when its mode requires it.

The [eraser](../src/tools/vector/vector_sweep.cpp) tests the sweep between successive packets against the width along each curve. Erasing to an intersection uses centreline crossings. It checks stationary points for tangencies and includes the turn of a collinear quadratic that doubles back. When there is no usable intersection, the whole line is removed.

At each [interactive cut](../src/studio/project/gesture.cpp), the renderer tracks the affected region within each tile. A temporary endpoint can change the coverage of an edge that matches the original again at release. The final projection starts from the settled drawing, so it must also repaint the union of all provisional changes. Splitting a sweep across different display batches must produce the same pixels as a full render.

The [indexed editor](../src/tools/vector/drawing_index.cpp) retains each plane's original paint order independently of the numeric line IDs. When the eraser splits a line, both the preview and the committed plane place the retained pieces at the parent's position. Native point deletion appends the retained pieces after the original list. Explicit parent mappings preserve material bindings when a freed pool ID is reused. Changing the order at a crossing can change the last bit of antialiasing even outside the selected area.

[Liquify](../src/tools/liquify_stack.cpp) applies one gesture to the chosen editable planes and records one undo step. The raster path accumulates displacements and samples the original pixels. The optional [GPU sampler](../src/studio/render/warp_gpu.cpp) interpolates those pixels using eight fractional bits per axis. The adaptive mode can use CPU sampling when transfer and dispatch cost more than a CPU batch. [Vector fitting](../src/tools/vector/warp_curve.cpp) evaluates the deformation along each affected source span, fits quadratic pieces on the native grid and tries to merge neighbours within the requested error. The saved result contains the edited paths. The deformation field lasts only for the gesture.

[Layer appearance](../src/io/cel/layer_style.cpp) includes blending, group membership and opacity, display tint, masks, reference and draft flags, alpha locks and labels. The renderer composes a pass-through group against the underlying image. An isolated group first composites its members on a transparent surface. The group opacity acts once on the group result. A colour label affects only panel presentation.

The writer selects the smallest SLY representation that covers the appearance. SLY 1–4 cover basic style, tone, circular text, named folders and mask sources. SLY 5–8 represent source image placement, drawing destinations, clipping and folder labels, state and masks. The loader validates the layer and plane layout before installing any settings. [Text rendering](../src/studio/render/lettering.cpp) uses separately shaped character clusters and samples their masks in tangent coordinates. Loading or undoing an arc edit invalidates the text raster even if the native text bytes are unchanged. The compositor evaluates the screen in layer coordinates before applying the layer mask and tint. A tone drag renders at most 640 × 640 drawing pixels on a worker and coalesces pending positions. Release commits one edit.

A [linked mask](../src/studio/project/mask_links.cpp) selects another registered drawing, a layer or a folder. A worker reads snapshots and computes coverage from alpha, Lab lightness or one RGB channel. The [lightness conversion](../src/canvas/lab_lightness.hpp) removes white-backed coverage, decodes sRGB and evaluates the D50 Y component before applying the CIELAB transfer. Layer color, brightness screens and linked lightness masks use the same normalized L\* before applying coverage. The editor checks every input revision before publishing the result. A missing source leaves the previous coverage in place. Baking removes the link and keeps its current pixels as an editable mask. The renderer receives the same folder tree as the editing surface.

The [stroke queue](../src/studio/project/stroke_queue.cpp) reuses the prepared composite while the document, drawing generation and antialiasing setting match. The active drawing retains coverage for visible, unlocked vector drawing layers on its pixel grid. Each edit copies the selected layer’s tile directory and shares untouched tiles. The window thread gives the contact a snapshot of the selected layer’s index or pending index. A later layer switch can replace that index without changing the contact. Making a hidden layer visible changes the drawing generation and invalidates the old composite.

The [selection command](../src/document/document.cpp) reports whether it changed only the mask. In that case the [workbench](../src/studio/app/drawing_tools.cpp) can keep a matching preview, and the stroke queue can reuse its drawing surface and curve index. Selection history still advances. A contact that started under the previous mask cannot commit. Updating native vector marks or settling floating content can change the drawing and requires a fresh preparation.

For the most recent indexed stroke, the queue can retain the preceding surface and index. Both versions share unchanged tiles and curves. Undo and redo replay document history first. The queue exchanges the projections only when the document, drawing generation, layer and replay direction still match. The next edit replaces the pair. Discarding the prepared drawing releases both projections.

[Drawing history](../src/document/history_snapshot.cpp) shares immutable 4 KiB pages across adjacent content revisions. A vector archive starts a fresh run at each pool so that appending vertices leaves unchanged curve data shareable. The snapshot also shares raster tile maps when the tile backing is unchanged. Replaying a step reconstructs the requested data and prepares the opposite step before swapping the live drawing. Each step owns its pages directly. Dropping a redo branch or discarding an old step releases the blocks with no other owners.

A [stack paste](../src/document/selection/clipboard_stack.cpp) records the insertion point and prior selection. Undo moves the new layers and folders into the redo entry. Redo returns them to the drawing with their IDs and mask links intact. The unchanged stack stays in the document. For a large vector selection, [highlighting](../src/studio/app/selection_ui.cpp) runs on a snapshot of the requested layers. The UI accepts the result only for the matching drawing, revision, selection mode and targets.

The [canvas history preview](../src/studio/app/paint_history.cpp) holds before and after pixels for recent strokes on the active drawing. It uses up to 64 edits and the smaller of 32 MiB and one eighth of the film budget. The window thread restores affected regions after document replay, then composites the current references and media. A generation mismatch, a different display recipe or a large edit falls back to the background render. Evicting these pixels leaves the document's undo steps intact.

[Material replay](../src/tools/brush/repaint.cpp) follows a changed footprint forward in paint order to find later wet strokes that can carry its pigment. It then walks backward from the affected tiles to find the earlier ink those strokes can sample. Only the destination tiles are replaced. Reordering retained lines, changing the plane dimensions, missing footprint records or a legacy wet sampler can require a full replay.

The [brush attachment](../src/io/brush/archive.cpp) marks reversed model runs that follow the directed DGA path with `modelOrder`. An unmarked reversed run retains its stored order. The ordinary drawing compositor keeps native coverage separate from the material alpha on each plane. Updating a material changes the composite only where coverage changes. The native DGA still carries the editable line geometry.

The host associates each independent window with a surface ID. Its children share local coordinates, a backing scale and an output profile. [Display conversion](../src/studio/app/display.cpp) caches transformed pixels per source and output. A full redraw can release copies outside the current view, even when the film cache still owns their source. A partial redraw preserves unaffected copies. An inactive canvas can use its own project's working and proof profiles. The active canvas receives presentation notifications from its own surface.

The [spiderUI compositor](../external/spiderUI/src/backdrop.hpp) tracks a drawing by its immutable image and transform. A clear lens can sample the original image through its inverse transform. For an isolated image over a solid background, a frosted lens can also reuse a filtered copy while the image pans. A zoom, new image or new background invalidates the filtered copy. Overlapping controls that contribute to the lens use the composited surface in draw order. Presentation can proceed asynchronously. An explicit pixel capture waits for GPU completion.

### Scheduling and memory

[RenderService](../src/studio/render/service.cpp) copies the renderable fields of a settled document. Raster backings use copy-on-write. A caller must avoid direct writes through retained aliases. The coordinator places foreground jobs at the front, removes superseded queued jobs for the same drawing and sends one request at a time to the worker. A new job does not preempt the running job. Changing focus keeps jobs attached to their owning project. Closing a project drops its queued and completed requests, rejects its late results and releases its speculative stroke scene. The coordinator signals the window when the first unconsumed result arrives.

[IPC](../src/studio/render/ipc.cpp) passes an unlinked shared-memory descriptor over a local socket on POSIX. On Windows it duplicates a mapping handle into the worker and signals it with pipes. The private protocol carries a header, a snapshot and output space for pre-background pixels. Both binaries must come from the same build. The worker constructs one immutable [PreviewScene](../include/retas/preview.hpp), writes disjoint row ranges and joins all threads before acknowledging completion. The window rejects stale replies and composes references before applying the native background.

[iPad](../src/studio/render/embedded.cpp) replaces the child renderer with a local renderer on the coordinator thread. It builds a preview from the same document snapshot and checks cancellation before and after rendering. A running render can delay cancellation. The iPad target excludes the native extension host. [Motion checks](../src/studio/render/motion.cpp) capture selected tracks and drawing generations, prepare distinct exposure combinations in the background and reuse them for holds. A change to the source drawings or sheet invalidates playback.

[GPU compositing](../src/studio/render/exposure_gpu.cpp) accepts rendered source layers and a target extent. It composites in track order, then reduces to display pixels with the selected background policy. The CPU path supplies the same output if the compute stage is unavailable. Playback can reuse an exposure with the same sources, placement, output geometry and transparency. At shutdown the window thread cancels outstanding requests and waits for the active, parked and retiring sessions before the video runtime releases its devices.

Each [filter editor](../src/studio/app/filter_editor.cpp) owns an immutable drawing snapshot, a draft stack and at most one preparation task. The editing thread checks the drawing key, layer identity or group, and the requested generation. CPU jobs observe cancellation on newer input. A published preview bridges the time until the ordinary scene is ready. [Export](exports.md) captures another immutable source and skips UI controls, temporary preview ordering and display proofing unless the selected source explicitly requests playback appearance.

Under the default policy, distant drawings deliver only thumbnails to the window. The coordinator reads the completed shared mapping row by row, composites the display background and [averages source areas](../src/studio/render/thumbnail.cpp). Reduction needs row buffers, column totals and the thumbnail. The worker still renders the complete requested region. The editor avoids retaining full-page raw and display copies of distant drawings. Switching to a queued drawing promotes a full request or upgrades a thumbnail request. The window checks generation, region and result type together so a late thumbnail cannot overwrite a full preview.

[FrameStore](../src/studio/app/frame_store.cpp) shares two least-recently-used lists across projects. One holds drawing previews and motion sources, the other holds composited exposures. Each entry tracks all contributing drawing IDs and generations. A new drawing generation invalidates every mix using the prior one. Unmodified files identify their disk entries by content and path, including the brush data when present. A packaged member uses the archive path and relative member name. A modified drawing uses a session-specific identity.

Evicted frames can spill to the selected cache directory. The store can serialize the exact background and nonuniform runs directly. It also reads earlier dense records. A miss or corrupt entry falls back to a fresh render. The UI pins the current drawing and visible references separately. Thumbnail retention uses a single budget across open projects.

For a native project the [tile reader](../src/canvas/raster/raster.cpp) validates the full deflate stream as it opens each plane. When the stream is smaller than its decoded bytes, the [tile backing](../src/canvas/raster/tile.cpp) can keep it in memory. Each snapshot then owns a reference to that tile independently of the file. The desktop transfers cold tiles directly to the worker. On iPad the render job expands them in a private snapshot. Neither path requires reopening a drawing.

The mapped type of `Raster::tiles` is [RasterTile](../include/retas/raster.hpp). Use `byte_size()` to inspect the uncompressed size without accessing the pixels. Readers that dereference a shared tile get the same buffer. Call `detach()` before writing through a shared handle. `Raster::set_pixel` does this automatically. Once a mutable pointer has escaped, worker transfers use the live bytes, including hidden colour and edge padding. Canonical saves still apply their own offscreen optimization and compression.

Imported single-plane JPEG and PNG references retain immutable encoded bytes. A cache miss decodes the snapshot in the renderer, including any supported RETAS resources. On macOS [the native cut reader](../src/studio/project/storage.cpp) can use anonymous virtual memory for large buffers. Their last owner releases the pages, including when a render or editable snapshot outlives the window. Explicit byte-storage policies take precedence. On the first edit of an eligible scan, `Project::edit_picture` materializes RGB storage and chooses a separate `.spider` path in the same directory or archive. The metadata binds the existing drawing to this path. The underlying photograph and all exposure IDs survive.

[Sheet references](../src/studio/app/sheet_images.cpp) share decoded pages among readers in the current project. Each reader owns its page number and transform. The [picture browser](../src/studio/app/picture_browser.cpp) reuses film previews by drawing ID and decodes loose files for visible thumbnails and open pictures on demand. Before changing projects the application detaches these views from the preview queue. A late image result must match the active project and a visible request. Personal folders and image records live in the [gallery index](../src/studio/media/gallery.cpp) under application support.

[ScoreDocument](../include/retas/score.hpp) owns both exposure banks. Horizontal and vertical strips read the same cells. Each bank may retain a source template for XDTS export. A successful bank import updates the cells and template in one undoable change. Template bytes live outside the SXF stream. The [ATS adapter](../src/studio/project/production.cpp) uses an immutable source document to resolve assignments. The drawing assignment panel edits people, task states and notes asynchronously. The editor checks the affected fields of delayed assignment drafts and the destination revision before publication. A numbering lock allows assignment and completion changes. A conflicting edit rejects the batch. The same work queue handles [external changes](../doc/plugins/production.md) and updates native controls on completion.

The [timeline editor](../src/studio/project/timeline_edit.cpp) plans a move against the original holds. It checks both track locks, allocates unused drawing numbers, and retains a source drawing when an exposure still uses it. The score history holds the corresponding file and registration changes. On save, [publication](../src/studio/project/timeline_save.cpp) verifies the current files, stages replacements and writes the archive or project directory. Directory rollback only replaces files that still match this operation's output.

[Quick draft](../src/studio/app/timing_edit.cpp) creates a registered vector drawing and an exposure in a draft lane as one timing edit. The exposure ends at the next frame unless a key already exists there. Creating a layer on an existing draft uses that drawing's own undo history. Repositioning a light-table reference updates its view transform on release and leaves the drawing pixels intact.

The application serializes saves per drawing and rejects competing destinations in its own save queue. It freezes a snapshot, performs native optimization and encoding on a background thread, checks the prior file bytes before replacement and installs the saved reference on the editing thread. If a newer edit arrived, the latest artwork remains dirty. Sheet saves and automatic checkpoints also run in the background.

A save request during a drawing contact waits for the release. In per-edit autosave mode, the writer coalesces queued edits to the latest revision. The document keeps each undo step. The welcome screen distinguishes archive paths from extracted folders, and write failures keep the affected file visible in background tasks.

### Saving and delivering a whole cut

[Project::publish_cut](../src/studio/project/delivery.cpp) snapshots the sheet, resident drawings, registrations, reference-image bytes, selected XDTS template and local metadata. The background job writes a temporary sibling directory and publishes it under an unused name with an exclusive rename. A first working save attaches paths to resident drawings through `finish_cut`. Newer edits remain dirty. A delivery also writes the selected XDTS bank and leaves working paths unchanged. Subsequent saves of an existing working cut update individual files. An error late in that sequence can leave earlier files saved.

[`publish_spider`](../src/studio/project/spider_project.cpp) captures one drawing, paper, color profile, time, light table and optional thumbnail. The background job verifies the expected bytes before replacing a file or archive member. An attached save binds the path after publication. A copy from a cut leaves the binding intact. Layered interchange uses [a separate snapshot](../src/studio/media/bake.cpp) so the exporter can rasterize dependent effects without modifying editable pixels.

The [media manifest](../src/studio/project/media.cpp) appends `.media.msgpack` to the sheet name. An embedded source is stored once under `Media`. Video placement, sound timing, gain, trim and the destination view are separate fields. A linked source depends on an accessible external file. A sub-view gallery is an application preference and has an independent lifetime.

[StarPackage](../src/studio/project/package.cpp) opens a ZIP archive in a private working directory. The durable file is the opened `.star` or `.zip` archive. Saving unchanged members can reuse the compressed payload. A writer stages a replacement, verifies the saved size and modification time and publishes the new archive. External changes require a separate destination. Session restoration and history lookup resolve relative member paths under the current extraction root.

An archive contains one SXF at its root or inside its sole top-level directory. The reader honours the UTF-8 flag. For unflagged entries it accepts a version 1 Unicode Path field when its CRC matches the raw name. Without that field it tries UTF-8 and then the explicitly selected legacy encoding. It checks the resolved relative paths for invalid components and duplicates before writing each member. Saving in place retains the enclosing directory, existing MN6 name and untouched CF06 records. Adding a drawing appends its registration to the catalog.

[Closing a cut](../src/studio/app/documents.cpp) waits for pending writes. The session history holds only eligible saved drawings and sheets with undo or redo entries. Reopening checks the saved bytes, including brush data, before adopting a history. The window can release a retired session on a background thread. A running cleanup or a failed thread launch leaves synchronous disposal available.

[Project metadata](../src/studio/project/profile.cpp) stores embedded ICC data and relative exposure bindings in MessagePack. When a sheet exists, the sidecar appends `.retas.msgpack` to its filename. On reopen, bindings match only known drawings and the recorded track name and index. Color preview transforms run downstream of editing and composition. The macOS frontend tags the Metal surface with the output profile when it supplies display RGB. Working-space colors and soft-proof output remain separate.

The [light-table record](../src/studio/project/light_archive.cpp) stores shared and per-drawing references, registration transforms, tint, opacity and onion-skin settings alongside the project metadata. A working cut addresses its drawings by relative path. A recovery session uses local IDs. A pinned external reference carries a frozen image, so reopening the cut never follows a saved path outside it. A view change advances its own revision without adding an artwork undo step.

The same record holds `filmVersions` for role, preferred version, assignee and completion, and `editorTracks` for sheet locks, track locks and draft exposures. A [display substitution](../src/studio/project/film_versions.cpp) applies to one continuous hold. Canvas and motion previews use the selected version. The authored exposure bank remains the source for final artwork export.

## Boundaries

- The settled artwork renderer runs on the CPU. Frame presentation, exposure compositing interactive raster warping and filter drafts have separate GPU paths. Each has its own pixel and timing checks.
- The [font adapter](../src/platform/text_font_backend.cpp) uses spiderUI when `STAR_PLATFORM_TEXT` is enabled. The [score playback adapter](../src/io/score/score_sound_device.cpp) uses SDL3 in Studio builds. Headless builds without those capabilities report them as unavailable.
- A generation is a runtime identity within the current process. The local file check is not a network lease, distributed lock or version server. On desktop, an extension normally runs in its own local process with a synchronous callback channel. Trusted in-process loading requires an explicit choice. Neither mode restricts native OS access.
- The [Studio guide](studio.md) lists the tools and input formats connected to the new desktop. A supported archive envelope alone gives no assurance that all of its editing semantics are available.

## Costs and failure handling

Resident documents, histories, save snapshots, full-size previews and GPU textures can coexist. Studio prepares every drawing and retains full-size previews of the current drawing, visible references and adjacent exposures by default. The user can also retain all previews or set a byte target. Eviction preserves pinned images and editing data. Thumbnails have a separate limit. The total process memory can exceed that target. Compare the same sequence of strokes at the same undo depth when measuring memory. [Drawing history tests](../tests/studio/drawing_history.cpp) measure retained buffers and check the result of undo, redo and branching. [Resource accounting](reference/capacity.md) describes representation checks and allocation failures.

An unavailable worker produces a failed preview, leaves the document intact and can be restarted on a subsequent request. Retrying an already submitted edit would duplicate it. A save conflict leaves the external file untouched and lets the user choose a fresh destination. Local replacement cannot exclude a separate writer that changes a file after the final check.
