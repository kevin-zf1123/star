# Fit Camera Frame

`Document::fit_camera_frame` fits the page to the first Frame root's transformed child bounds and paper margins. It moves and crops every admitted root, settles floating content, clears selection indications and history, and publishes a dirty document. The [Chinese mirror](zh/fit-camera-frame-contract.zh.md) follows this contract.

## API and CLI

```cpp
// Declarations from retas/document_geometry.hpp and Document.
bool can_fit_camera_frame(const DocumentData&) noexcept;
std::optional<Rect> fit_camera_frame_target(
    const DocumentData&, std::stop_token stop = {});

class Document {
public:
    DocumentGeometryOutcome fit_camera_frame(
        bool confirmed = true, std::stop_token stop = {});
};
```

The query enables when any root has exact family `0x40001000`. It examines family presence only; child availability, visibility, locks, selection, pixels and geometry admission belong to execution. The target helper returns `nullopt` if no Frame exists. It selects the first Frame in stored order, even when that root has no children. Opaque or malformed selected payloads reject execution rather than falling through to a later Frame.

The production CLI accepts native public command `CEL_FITCAMERAFRAME` (40092/local1013) and alias `fit-camera-frame`:

```sh
paintman_process input.cel output.dga CEL_FITCAMERAFRAME
paintman_process input.cel output.cel fit-camera-frame --geometry-confirm 0
```

The only command option is `--geometry-confirm 0|1`, defaulting to 1 for explicit headless execution. Input and output are CEL/DGA. The CLI prepares and encodes the entire candidate before atomic replacement. Invalid arguments, unsupported geometry, cancellation and preparation failure preserve existing output. A no-op or declined confirmation still permits an explicit save of the unchanged candidate. Separate input bytes remain unchanged.

JSON uses the geometry command fields: `operation`, `geometry_changed`, `metadata_changed`, `floating_settled`, `modified_before_save`, `history_added`, `can_undo`, `can_redo`, target x/y/width/height and final width/height/DPI. Accepted Fit reports `history_added=0` and clears both history directions. `target` retains the computed world rectangle; the resulting page starts at `(0,0)`.

## Target calculation

For each child of the first Frame with `(family & 0xf000) != 0`, Fit obtains the four integer corners from the existing [Frame geometry](frame-move-contract.md). Supported typed children are Origin `0x40001008` and Camera `0x40002008`. The current-frame dimensions come from BaseInfo Lengths 4/5. Camera uses its local stored center; Origin projects BaseInfo Lengths 2/3 at document DPI and subtracts the Frame root offset. Geometry uses the raw scale and angle, including the Origin's stored scalars. The serialized Origin point is a getter cache.

Rotation and scaling operate in local coordinates; transformed corners truncate to signed pixels before union and before adding root XY. Fit unions nonempty integer AABBs, adds the Frame root's cached XY, then subtracts the left/top paper sides and adds right/bottom sides from Lengths 6–9. Side conversion follows native signed Length arithmetic and `rtDouble2Int`. Empty or zero-area child bounds leave a zero union: the result is the Frame root position expanded by the four sides, with no full-page fallback. Hidden children participate.

Only target width and height are compared with the current page dimensions. Equal dimensions return before floating settlement, indication clearing, geometry, dirty state or history changes, even when the target origin differs. Declined confirmation likewise leaves the live document unchanged. The target helper computes geometry without changing the document.

## Mutation and ownership

An accepted size change prepares a private document and frozen selection/floating sources. It settles ordinary floating content and clears active typed vector indication marks and the global latch. It then performs two complete stored-order loops over all admitted roots, regardless of visibility, locks, selection or current indices:

1. Move by `delta=(-target.x,-target.y)`, if delta is nonzero. Ordinary raster, vector and Text roots first apply the native expansion correction against the **old** page dimensions. Raster allocation pads negative edges in whole tiles; vector cache expansion moves its raw geometry by the padding. Frame roots instead call their SetPoint behavior without ordinary expansion.
2. Crop each root using `[0,0,target.width,target.height] - postMoveRootXY`. Fit passes this same local rectangle to vector pools, cache/material geometry, Border and ordinary children. Child edges truncate independently at `childDPI/rootDPI`. Ordinary roots reset cached XY; Frame/Text roots retain their moved XY. Frame/Text children replace common dimensions, including valid zero extents, while preserving child XY, position and specific bytes.

Fit uses the typed root families, raster depths and geometry workers listed in the [document geometry contract](document-geometry-contract.md), and also admits metadata-only Adjust owners `0x40000200` with children `0x40000010`, preserving their filter payloads and runtime tables. Its local vector crop is distinct from the existing Image Size/Trim adapter. The lower movement helper bypasses interactive LYMV eligibility and does not move attached temporary layers as artwork.

Loaded Frame roots have native runtime suppression zero. Each Frame move changes the document origin by delta. Its crop temporarily calls SetPoint(0) and then restores cached root XY, retaining the origin side effect. The wrapper adds delta once at the end. Thus, for all Frame roots, including those beyond the first target root:

```text
finalOrigin = pixels(oldOrigin, oldDPI) - sum(oldFrameXY) + delta
finalFrameXY = oldFrameXY + delta
```

This formula summarizes the successful path; the implementation preserves per-phase checked arithmetic and Length conversions. It writes page Lengths 0/1 and round-trip Lengths 14/15 as pixel units at unchanged document DPI, and normalizes origin Lengths 2/3. Current-frame Lengths 4/5, frame mode, document DPI, dialog DPI, scale, margins, insets and unrelated fields remain unchanged. Frame mode 0 does not substitute page dimensions or page center.

After successful geometry, the selection carrier becomes empty at the new page size/DPI, floating content is cleared, both history directions are discarded and the document modification counter advances. Attached temporary carriers and the paint-history binding are invalidated for subsequent reconstruction. Source generations, raw document/selection backing, indication state/preferences and attached-carrier identity/generation are checked before publishing the candidate. Exclusive Transform, Frame Move, Vanishing Move and Text Preview sessions reject the operation.

## Limits and evidence

Fit has no Image Size dialog restriction of 64–20000 pixels. The rebuilt execution requires positive target dimensions in the raw coordinate range and a representable area, signed-coordinate arithmetic, finite supported Frame parameters, and the existing typed geometry admission. Raster children require positive storage extents; metadata-only Frame/Text and vector children may truncate to zero. Preparation uses checked storage and work totals, with cumulative indication/movement/crop counters. Errors publish no partial live geometry. This atomic behavior is a reconstruction policy: the native worker can retain partial mutation after a family resize failure.

Static evidence comes from the English geometry analysis and PaintMan 6.6.0.0 x86 ASM: `443130` target, confirmation, two mutation loops and metadata; `61F0E0` child union; `636240` transformed corners; `440260`/`4401B0` floating and indication prelude; `61FD20`/`61FD70` old-page expansion; `61EFD0`/`61E9B0` Frame movement; `455CD0` local crop; `620690`, `61EE50`, `62B5E0`, `62E240`, `630BA0` family workers; `63B8D0` Frame/Text child dimensions; and `43C430`/`44ECF0`/`44ABA0` transient/history tail.

Focused checks cover first-match and empty unions, hidden/rotated/Origin children, dimension-only no-op, declined confirmation, seven raw raster depths, mixed DPI, all seven typed vector families and cache states, material/extension geometry, multiple Frame origin callbacks, history/floating/indication cleanup, allocation failures, stale state, actual CLI aliases and CEL/DGA reopen. Evidence is static recovery plus local macOS headless execution. Original-runtime, UI/dialog warnings, Windows, physical pen and mouse-control validation remain outside this delivery.
