# Floating Selection Transform Contract

## Scope and ownership

The floating transform API models a document-owned modal session for transforming an admitted local raster selection. `Document` owns the session and exposes only immutable state plus a detached raster preview. The packet producers are stateless geometry helpers: they calculate a new quadrilateral and pivot without publishing pixels or recording an operation.

```cpp
enum class FloatingTransformOperation : std::uint32_t { Scale = 2, Rotate = 4 };
enum class FloatingTransformBegin { Started, NoSelection, NoUsablePayload, Unsupported };

struct FloatingTransformPoint { double x{}, y{}; };
struct FloatingTransformPacket {
    std::array<FloatingTransformPoint, 4> quad{};
    FloatingTransformPoint pivot{};
    std::int32_t angle{};
    std::uint32_t reversals{};
};

FloatingTransformPacket floating_transform_scale_packet(
    const FloatingTransformPacket&, double sx, double sy,
    FloatingTransformPoint fixed_anchor);
FloatingTransformPacket floating_transform_rotate_packet(
    const FloatingTransformPacket&, std::int32_t degrees,
    FloatingTransformPoint pivot);
FloatingTransformPacket floating_transform_translate_packet(
    const FloatingTransformPacket&, double dx, double dy);
Rect floating_transform_bounds(const std::array<FloatingTransformPoint, 4>&);

class Document {
public:
    FloatingTransformBegin begin_floating_transform(
    FloatingTransformOperation = FloatingTransformOperation::Scale,
    std::uint64_t origin = 0, std::stop_token = {});
    void preview_floating_transform(const FloatingTransformPacket&,
                                    std::stop_token = {});
    void release_floating_transform_scale(
    const FloatingTransformPacket&, std::uint32_t reversals = 0,
    std::stop_token = {});
    void release_floating_transform_rotate(
    const FloatingTransformPacket&, std::int32_t degrees,
    std::stop_token = {});
    void reverse_floating_transform(bool vertical, std::stop_token = {});
    FloatingTransformOutcome accept_floating_transform(
    const std::string& label, std::stop_token = {});
    void cancel_floating_transform();
};
```

The supported material profile is a local `General` floating payload over normal same-DPI 32-bit or 64-bit raster planes. The payload, owners, source planes, and destination planes require opacity 100 and mode 1. Admission validates the floating ownership relationship and every admitted owner/plane before materialization. Each payload maps to a distinct source owner, and each owner mapping lists distinct source planes. Explicit, foreign, vector, and unsupported topology payloads return `Unsupported`. With no existing floater, an active region selection or global vector indication admits command preparation; when both are inactive, Begin returns `NoSelection`. A fresh document with no selection does not implicitly select the whole canvas. State-zero capture of selected operable vector owners remains outside the raster profile and returns `Unsupported`. The current headless CLI creates an explicit rectangle or full-page selection before beginning.

Source capture requires each owner to be visible, selected and runtime-operable. Auxiliary owner families `0x40000200` and `0x40001000` are skipped individually. Eligible raster owners in the same selection still enter the session; an auxiliary-only selection returns `NoUsablePayload`. All selected owners participate in the count that controls child selection, including skipped auxiliary and inoperable peers. The final publication check also verifies runtime operability against its source snapshot.

New capture also requires a physical block in the rendered 32-bit helper after native Optimize. The helper uses document page dimensions and the payload's tight frame. Each helper block is optimized over its full logical tile; a surviving block with positive-area frame intersection admits the session. Raw payload alpha, including opaque content entirely outside the page, is insufficient. Beginning from an existing floating payload bypasses this probe.

Fresh capture refreshes vector indications exactly once after transferring source content and before probing the rendered helper. Successful Begin publishes the refreshed remainder and global latch with its session; helper failure publishes the same completed tail through `NoUsablePayload`. A fresh Transform floating payload retains the constructor's empty capture frame and records geometry in its tight bounds. The late selection coverage and cache are preserved during Begin. Beginning from a prior floating payload retains the current marks and latch because it bypasses source capture and this tail.

`NoUsablePayload` is a semantic failure with native command side effects. It publishes the completed source cut and one vector-indication tail refresh using current application flags. The selection remains unchanged, no floating payload or modal session is retained, and no Select or public history item is added; both existing history directions remain available. A raster source bind marks the document modified even if its pixels were already transparent. State-zero preparation with an active global indication can clear marks and reset the latch without cutting raster content. A subsequent save includes any completed source cut.

When begin captures a rectangle, the native partial `ClrRect` uses its default transparent-white color: packed `00FFFFFF` for 32-bit and `0000FFFFFFFFFFFF` for 64-bit. For masked selection, both an absent mask block and an allocated block with no set bits also clear to transparent white. The paths still differ in physical backing, traversal, and optimization, so pixel equality does not imply identical storage topology. Full-plane capture uses its separate CopyAll path.

The session is exclusive to its document while active. Callers query `has_floating_transform()` and `floating_transform()` for immutable session state. `preview_raster()` builds a composite and returns a deep copy; `transformed_plane(layer, plane)` returns a deep copy of that plane's ordered record replay before normal target writeback. Neither API exposes writable admitted snapshots. The session retains private document, raw persistence baseline, selection, and floating payload snapshots until accept or cancel.

## Packet geometry and operation records

Scale transforms each quad point and the pivot about the supplied fixed anchor. The packet producer accepts finite nonzero scales; the CLI further restricts its scale factors to positive values. Negative scale components set the corresponding crossing bits (`0x10` horizontal and `0x20` vertical). Rotation applies the supplied signed integer angle around the pivot using binary64 arithmetic and clears crossing bits. Translation adds finite deltas to the quad and pivot.

Packet producers validate finite bounded coordinates and compute an outward integer rectangle from the quad using floor for left/top and ceil for right/bottom. The geometry is expressed in document coordinates; the materializer later maps the resulting bounds to raster storage.

Pure translation is a geometry operation for preview and packet adjustment. `Document::position_floating_transform(dx,dy,pivot)` applies integral document-space movement and an optional pivot to the released packet. Moving the content or pivot leaves the replay record count unchanged. The recovered move path updates displacement, helper geometry, damage, quad, and pivot without calling the local-record append routine. Consequently this headless CLI surface exposes scale, rotate, and reverse only; it does not synthesize a translation record that could alter scale-record coalescing.

Preview changes the visible session packet and does not append a release record. Scale and rotate release are separate operations with explicit release data. Scale records consume the packet's current geometry bounds; replay can coalesce consecutive scale records to the final recorded bounds. Rotation release records store the absolute angle from the start of the current uninterrupted rotation run, while the packet producer applies the relative angle for that release. Replay passes the negated record angle to the rotation kernel. The CLI accumulates consecutive relative rotation arguments with checked signed 32-bit bounds. A scale or reverse step resets that run. Reverse records a horizontal or vertical reflection. Adjacent matching replay flags follow the native skip/parity rules; ordering remains significant.

Accept materializes the admitted payload as one compound document history operation. Cancel restores the saved selection and any previous local floating payload, then restores only the bound source raster regions; it adds no history and preserves both existing history directions. While the modal session is active, ordinary history replay, save, selection changes, document edits, and runtime swaps are guarded; callers must accept or cancel before invoking them. A release packet should be passed to the matching release API rather than treating a preview as an implicit release.

## Raster materialization

Scale, rotation, and mirror create bounded private raster candidates. Target placement uses the owning layer's geometry; plane child `x/y` metadata is not used as an additional offset. Scale preserves source resolution and uses depth-specific sampling: the 64-bit path partitions global destination bins, while the 32-bit path partitions work by destination and backed source tiles. These mappings are not interchangeable. A same-size scale uses a raw-copy fast path. For resampled color bins, alpha is averaged over the full sample count and RGB is averaged over nonzero-alpha samples; depth-32 uses high-byte channels, while depth-64 uses full-word channels. Depth-1 materialization uses majority coverage. Scale checks signed-DWORD partition products before processing.

Rotation computes its output extent from the rotated source corners, quantizes sine and cosine to fixed-point scale 4096 for inverse sampling, and selects a nearest source pixel. Mirror preserves dimensions and reverses the requested axis. The transformed-plane API exposes this ordered intermediate output, including full 16-bit channel words. Normal destination writeback follows the recovered packed-word sampler and byte normalization path: sampled high bytes are expanded by 257 before the destination blend/alpha-copy step, so low channel words are not preserved in the final normal plane. `preview_raster()` materializes a private composite preview and returns a deep copy without publishing document content or appending release records. `accept_floating_transform()` materializes the accepted candidate and publishes it with one compound history operation. The ordinary packet preview call updates geometry only.

The implementation uses macOS `std::sin`/`std::cos` for floating geometry and the rotation sampler. The original x86 source uses x87 transcendental instructions and fixed-point sampling; last-bit agreement across those runtimes has not been established.

The service snapshots document content, raw baseline, selection, and any prior local floating payload before publication. It verifies that the source state, including each layer's live vector allocator state (`Layer::runtime_vector_high_water`), still matches its admission snapshot, and it observes the stop token during bounded copy and raster loops. Begin and Accept also verify the live application flags and indication latch after their final preparation allocation. A metadata-only allocator change rejects acceptance. Explicit Cancel prepares against the current receiver and preserves that allocator state, unrelated owners, live common properties, and pixels outside the captured raster regions. The session checks cumulative storage and work under [resource accounting](resource-accounting-contract.md). Begin admits eight retained source-graph and metadata equivalents plus two working equivalents for cancellation. Any additional backing created for missing 64-bit payload or primary-history blocks is charged before publication, including the payload copies retained by the session. Unsupported profiles, resource errors, stale state, cancellation and allocation failures before publication leave the document unpublished. These rejected preparations are distinct from the completed source cut and tail carried by `NoUsablePayload`.

The helper probe reserves temporary storage against the remaining Begin budget before rendering. Its admission counts all visible input tile maps, visits from each source independently, the complete clipped frame, the union of helper tile allocations, and the full logical area of every block passed to Optimize. Rendering and Optimize poll cancellation at row or block boundaries. Temporary helper storage is released after the probe; its work remains charged to the same Begin operation.

## Cancellation and raster ownership

A fresh session binds each captured source plane by runtime owner and plane identity, with the admitted indices as lookup hints. Its primary raster snapshot has the full plane dimensions and sparse backing copied only for the selection rectangle intersected with that plane. FullPlane uses its stored bounds for this history binding, independently of capture's full-plane cut. Selection origin and owner origin map these bounds into plane coordinates. The supported profile has equal document and plane DPI.

The raster snapshot and restoration use the SDK's same-coordinate Copy semantics. A full-image copy transfers all sparse and latent block bytes while retaining the live target descriptor DPI. Partial 32-bit copies narrower than one block can allocate a block at the final row cursor; a missing 64-bit source can allocate at the final column cursor. Restoration consumes the prepared offscreen, so a 64-bit block created while binding is present when Cancel reads it. Replacing this two-stage operation with a direct copy from the original complete raster changes the resulting backing.

Cancel restores selection coverage through the selection-history carrier rules: saved state four becomes Mask, its cache is discarded, equal carrier dimensions retain live DPI, and changed dimensions restore saved DPI. It refreshes indications using the current application flags and global latch before restoring the cut raster regions. A previous floating payload is restored through the Float1 snapshot rules, which omit its capture frame and preserve live receiver provenance. Cancel has no additional indication refresh after raster restoration.

Cancellation can release a session made stale by a direct public-field change. It preserves the current receiver outside the bound raster regions, including vector archives, allocator cursors, owner geometry and common properties. A reordered owner or plane is resolved by identity through one bounded index. A changed receiver requires unique target identities; a missing or ambiguous target rejects cancellation. An unchanged admitted receiver can use its captured slots, including manually constructed sources whose copied elements already shared an identity. The operation freezes the live receiver and prepares all changes privately. Allocation failure, resource rejection or a source/selection/preference/latch change during preparation leaves the candidate unpublished and the session available for retry. Snapshot and region operations share the session’s storage and work counters. The discarded cancellation group does not retain an opposite raster snapshot.

## Accepted history and replay

Accept records one compound history item. A fresh capture orders its typed source-raster edits before Select and the paste edits. A prior floater orders Select and Float1 before the paste edits. Each expanding owner contributes Size before its raster paste. Accept then refreshes indications once using the current selection carrier, application flags and global latch, and publishes the resulting latch together with the accepted document.

A paste raster edit saves the mapped source plane's physical-block extent, clipped to the target plane. Size saves the owner's x/y/width/height and every raster sibling's complete offscreen. Undo runs these entries in reverse order; Redo runs forward. The first Undo lazily captures each raster or Size edit's opposite from the current receiver. Raster replay restores only ROI backing and preserves the live descriptor DPI. Size replay restores the saved owner geometry and each raster sibling's width, height, depth, DPI and backing; other common properties remain live. An unbound owner or pixels outside every bound raster region survive replay. Float1 restores its payload and delta with an empty capture frame and live receiver provenance. Its saved source identities are remapped into the current owner/plane order; missing or ambiguous bindings reject the whole replay. Select applies its own carrier restoration and indication refresh at its position in the group; the group has no additional tail refresh.

Replay resolves targets by runtime identity. The captured identity layout permits admitted index hints, including manually constructed copies sharing an identity. A changed layout requires unique identities. The operation freezes the current document, prepares the whole group and lazy opposite snapshots privately, then checks the current source, selection, history direction and modal ownership after its final allocation. Rejected preparation preserves both history directions and any newer receiver change. Persistence baseline references remain attached to the live document.

Transform payload expansion, paste-history snapshots, writeback and the Accept indication tail share one storage/work budget and stop token. Group replay shares its budget across raster entries and the Select refresh. Expansion charges temporary tile maps and polls at child/tile boundaries. These are rebuild resource limits. The recovered native plane modification notifications and history-manager state do not establish the complete original document savepoint/IsModified observer behavior.

## CLI and current boundary

The generic `transform` process command uses explicit operation arguments for scale, rotate, and reverse. It accepts `--selection x y width height` or `--selection-all`, followed by ordered `--transform-scale sx sy anchor-x anchor-y`, `--transform-rotate degrees pivot-x pivot-y`, and `--transform-reverse horizontal|vertical` arguments. It optionally routes to `--layer` and `--plane`. Scale factors are positive finite values; rotation arguments are signed 32-bit integers. The selection rectangle must lie on the document page. Capture maps its pixels through owning-layer geometry; plane child positions do not add a second offset. The CLI applies the ordered releases to a document candidate and writes only after successful acceptance. There is no translation switch. Its JSON result reports `changed`, `history`, and `records`.

The four native public commands and their friendly CLI aliases use the separate [Transform command contract](transform-command-contract.md), with a [Chinese mirror](zh/transform-command-contract.zh.md). That adapter defines local query versus Handled, released-corner reconstruction, immediate acceptance of fresh Reverse, and the normal `NoSelection`/`NoUsablePayload` return paths.

The contract is limited to local same-DPI raster materialization. The transform session and its preparing-state guard add fields to the public C++ `Document` layout. `set_region_selection` and `swap_runtime` are no longer `noexcept` and may throw while the modal session owns the document; other guarded document edits also require accept or cancel. Consumers that instantiate `Document` must rebuild and relink against the updated headers and library. CEL wire grammar and persisted fields are unchanged; capture's hidden transparent RGB now follows native white defaults.

The Qt controller maps pointer input on the origin canvas into document coordinates. It shares the real raster preview with the other document views. Mixed-DPI, explicit/foreign payloads and vector/topology Transform remain separate materialization profiles. The pure packet helpers are geometry functions, not proof of the original UI's hit testing or event ordering.

## Source and validation boundary

The static basis is the floating-selection Transform analysis, covering public command/session lifecycle, interactive controls, materialization, and finalization. Relevant PaintMan Win32 anchors include `sub_61DCC0`/`sub_61C6F0` for begin and finalization, `sub_618A00` for ordered record replay, `sub_61B560`/`sub_616B30` for translation geometry, `sub_61AE30` for local-record append, and `sub_63EF00`/`sub_671930` for normal target writeback. Cancel ordering follows `61C6F0`, reverse MultiUndo `44EA30`, SelectUndo `44AA70`, and source RasterPlane bind/Undo `449570`/`44C4E0`/`44C690`. Accept paste/Size binding follows `620BD0`, `63EF00`, `44C4E0` and `44CB50`; replay follows `44C8F0`, `44CDD0`, `63EC90` and `449930`. `61C6F0` refreshes the live selection after committing the group; MultiUndo/MultiRedo preserve the Select position. The same-coordinate copy branches are in rcwCmn Win32, including Copy32 at lines 218789-219395 and Copy64 at lines 197280-197806; ordinary CopyAll transfers block storage without assigning the live descriptor DPI. The translation correction is specific: the interactive move bridges `sub_573D90`/`sub_615740` update delta, helper geometry, damage, quad, and pivot without calling `sub_61AE30`; the Qt controller commits movement through the independent position operation.

This reconstruction targets PaintMan 6.6.0, the version of the available original static/runtime binary (6.6.0.0); it was not run for this validation, and no original runtime parity or cross-runtime libm/x87 golden is claimed. Tests validate the bounded implementation on macOS only.
