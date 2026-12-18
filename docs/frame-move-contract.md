# Frame Move Contract

This contract covers the headless FRMV parameter editor for ordinary FrameLayer Origin and Camera planes. It models frame geometry, settings, presets, a caller-mapped drag session, and Document history; the Canvas overlay and pointer mapping remain separate application work.

## Scope and ownership

`Document` owns one exclusive `FrameMoveSession`. `Document::frame_move()` returns a `shared_ptr<const FrameMoveSession>` whose `state()` is an immutable value snapshot and remains readable after the owning modal session ends. The caller maps view/window input into integral view and document-world samples, then supplies those samples to the session. The session snapshots the document and runtime inputs that can affect its result, builds an immutable replacement, and publishes each accepted edit only after its checks and allocations succeed.

```cpp
// Public API excerpt; Document has additional operations outside FRMV.
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

namespace retas {
using Bytes = std::vector<std::uint8_t>;
struct Rect { std::int32_t x{}, y{}, width{}, height{}; };
struct FrameTarget { std::size_t layer{}, plane{}; };
struct FramePoint { std::int32_t x{}, y{}; };
struct FrameParameters { FramePoint point; double scale{100}, angle{}; };
struct FrameLength { double value{}; std::int32_t unit{}; double reference{144}; };
struct FrameSettingPacket {
    std::array<FrameLength, 2> position;
    double scale{100}, angle{};
};
struct FrameGeometry { Rect unscaled, scaled; std::array<FramePoint, 4> corners; };
enum class FramePreset { TopLeft, BottomLeft, Center, TopRight, BottomRight };
enum class FrameDragOperation { Translate, Scale, Rotate };
struct FrameDragPacket {
    FrameDragOperation operation{FrameDragOperation::Translate};
    FramePoint view, world, pivot;
};

FrameParameters decode_frame_parameters(std::span<const std::uint8_t>);
Bytes encode_frame_parameters(const FrameParameters&, std::span<const std::uint8_t> suffix = {});
struct DocumentData;
FrameParameters frame_parameters(const DocumentData&, FrameTarget, bool world = true);
FrameSettingPacket frame_settings(const DocumentData&, FrameTarget);
FrameGeometry frame_geometry(const DocumentData&, FrameTarget, bool world = true);

class Document;
struct FrameMoveState {
    FrameTarget target;
    FrameSettingPacket settings;
    FrameGeometry geometry;
    bool dragging{};
    std::uint64_t notifications{};
};
class FrameMoveSession {
public:
    FrameMoveState state() const;
    bool matches(const Document&) const noexcept;
};
class Document {
public:
    bool has_frame_move() const;
    std::shared_ptr<const FrameMoveSession> frame_move() const;
    void begin_frame_move(FrameTarget, std::stop_token stop = {});
    void begin_frame_drag(const FrameDragPacket&, std::stop_token stop = {});
    bool update_frame_drag(FramePoint view, FramePoint world, bool shift = false,
                           std::stop_token stop = {});
    void release_frame_drag(std::stop_token stop = {});
    void apply_frame_settings(const FrameSettingPacket&, std::stop_token stop = {});
    void apply_frame_preset(FramePreset, std::stop_token stop = {});
    void accept_frame_move(const std::string& label = "移动画框",
                           std::stop_token stop = {});
    void cancel_frame_move(std::stop_token stop = {});
};
} // namespace retas
```

`FrameDragPacket` coordinates are already mapped integers. It carries the view-space start point and pivot used for scale/rotation, plus the corresponding document-world start point used for translation. The core does not infer zoom, autoscroll, hit testing, snapping, or window-to-world conversion. A caller using an identity view can provide the same point in both spaces.

## Persistent data and coordinate ownership

The frame parameter payload starts with 24 big-endian bytes: two signed 32-bit point coordinates followed by binary64 scale and angle. The modern codec preserves any suffix after those bytes. Native serialization writes these four known fields and drops an unknown specific-data suffix; retaining that suffix is a modern lossless policy. The runtime values at `+0xc0`, `+0xc4`, and `+0xc8` are neither part of this payload nor part of the native frame-parameter clone.

Origin and Camera use different authoritative position fields:

| Plane family | World position | Stored plane point | Scale and angle |
| --- | --- | --- | --- |
| Origin `0x40001008` | `DocumentData::base.lengths[2..3]` at document DPI | Getter/cache in the 24-byte plane payload; relative to the current layer origin | Retained in the payload for geometry; Origin numeric settings and cancel project them to `100` and `0` |
| Camera `0x40002008` | Plane payload point plus current layer origin | Local point in the 24-byte payload | Binary64 values in the payload; numeric scale range is 10–1000 and angle range is -180–180 |

Document origin values are `Length` records. Geometry converts them using the document DPI. Layer origin comes from the layer's cached integer `x/y`. Public Origin queries use the BaseInfo lengths as the source of world position and do not refresh the embedded point cache. Session begin refreshes that cache once through its primary getter, and the first Undo refreshes it once when capturing the lazy opposite snapshot; live setters, presets, numeric position updates, and later Undo/Redo do not refresh it. The cache remains a derived local point, not the authoritative world position.

The ordinary frame geometry uses BaseInfo lengths 4 and 5 for frame width and height, centered at the current world point. Native center-point calculations add signed 32-bit endpoints before dividing by two with truncation toward zero. The modern adapter rejects a geometry whose intermediate center sum would exceed signed 32-bit range. Its axis-aligned unscaled rectangle is `[center - trunc(size/2), size]`; the scaled rectangle uses `trunc(scale * size * 0.01)` independently for width and height. The four source corners are ordered top-left, bottom-left, bottom-right, top-right. The transform applies rotation about the center and then scale about the center; it forms radians by multiplying degrees by binary64 `0x3f91df46a2529d39` and truncates each final corner coordinate toward zero. The `scaled` rectangle remains axis-aligned and does not include the rotated bounds.

Five presets align the scaled axis-aligned rectangle with the effective page rectangle. The page uses BaseInfo pixel width and height minus the stored right and bottom margins, with the stored left and top margins as its origin. Presets select top-left, bottom-left, center, top-right, or bottom-right. They update position only and ignore rotation when choosing the alignment.

## Session, publication, and history

`begin_frame_move` admits an ordinary FrameLayer with an Origin or Camera plane, a non-raster plane, and at least the known 24-byte payload. It snapshots document content and the relevant runtime state, records the primary frame parameters, and marks the target plane's frame state dirty before any drag or settings change. A floating selection blocks begin.

`begin_frame_drag` latches one operation and its mapped start points. `update_frame_drag` prepares a new immutable candidate and publishes it only after source/generation, stop-token, and resource checks. It returns whether the session emitted a change notification. `release_frame_drag` ends the active drag only; it does not accept, cancel, or create history.

`accept_frame_move` adds one Frame history item even when no value changed, clears redo, and releases the modal owner. `cancel_frame_move` applies the dialog backup and releases the modal owner without adding a history item. Camera cancellation restores its four known values through the dialog's world-pixel position packet when the backup is in the admitted raw range. Origin cancellation restores the backed-up world position but projects it to document-DPI pixel `Length` values and resets its hidden scale/angle to `100/0`; it is not an exact raw snapshot restore. A bind has already marked the owning plane dirty; cancel keeps that dirty state, including when the visible values return to their starting values.

Frame history stores the target plane family and primary frame parameters rather than a whole-document snapshot. The first Undo lazily captures the opposite parameters. Camera replay applies point, scale, and angle. Origin replay applies only its saved local point, converting it through the layer origin that exists at replay time; it does not restore Origin scale or angle and does not rewrite the getter cache after every save or replay. Undo and Redo preserve the plane's dirty marker. A successful normal save clears frame dirty state.

Generic Document transactions that change Frame fields record that ownership in their history entry. A pixel-only or other transaction that did not change Frame fields preserves later Frame values when it replays, so undoing an older raster edit does not roll back newer frame metadata.

## Native arithmetic and modern admission

Translation uses the captured world position plus the current mapped world delta:

$$
P_{new} = P_{captured} + (W_{current} - W_{start}).
$$

The native path tests whether the delta from the start sample is nonzero. A repeated nonzero sample still updates from the captured position; returning to the start sample skips the setter, even if a prior sample left the live point displaced. Origin supports translation only. Camera supports translation, scale, and rotation.

For Camera scale, the core uses the captured scale and the ratio of current to starting view-space distances from the pivot, in this operation order:

$$
S = \operatorname{clamp}_{[10,1000]}\left(\operatorname{rtDouble2Int}\left(\frac{r_1}{r_0} \times 100 \times S_0 \times 0.01\right)\right).
$$

Distance is computed as the square root of the ordered binary64 sum of squared integer deltas. The scale conversion uses the legacy `rtDouble2Int` path. The start radius must be nonzero. Camera heading uses `atan2(dy, dx)` multiplied by binary64 `0x404ca5dc1a63c1f8` and truncates toward zero through FTOL; negative results become absolute values, while nonnegative results are subtracted from 360. Thus right/down/left/up map to 360/270/180/90 degrees. The drag computes the signed heading delta from the starting and current view samples; Shift truncates that delta toward zero to a multiple of 45 degrees. The result is `trunc(capturedAngle) - delta`, with one wrap correction at `-180` or `180`. It does not round the final angle to a 45-degree multiple.

The current core uses macOS binary64 math for distance and heading. Static source evidence establishes the native operation sequence and constants, but a macOS result is not an x87 or original-runtime bitwise golden. The adapter rejects non-finite values, unsafe integer conversions, unsupported target families, malformed short payloads, and out-of-profile settings.

The session snapshots and compares document data, selection state, grid, guide state, target identity, and generations to detect stale edits. The operation counts the logical source, frozen copy, preparation storage and comparison work. Stop checks and allocation failures before publication leave the previous candidate in place. Raw public-data mutation can stale the session; a stale cancel releases modal ownership and refuses to overwrite the external change. API use is serialized by the caller.

## Commands and limits

The headless CLI edits one selected Frame target and writes the specified CEL/DGA output:

```sh
paintman_process input.cel output.cel frame-move \
  --frame-position 130 80 \
  --frame-drag translate 100 50 120 70 \
  --frame-preset 0 \
  --layer 1 --plane 0
```

`--layer` and `--plane` are zero-based and default to the input document's current target. Position and drag samples are integral pixels. Drag syntax is `--frame-drag operation start-x start-y end-x end-y`, where operation is `translate`, `scale`, or `rotate`; the CLI uses identity view mapping, so its view and world samples are equal. Repeat position, scale, angle, preset, and drag actions in the order they should run. `--frame-shift 0|1` applies to rotation deltas. `--frame-cancel` cancels after applying the listed actions; without it the CLI accepts the session. Preset values `0..4` mean top-left, bottom-left, center, top-right, and bottom-right. Origin accepts position, translation, presets, and cancel; Camera also accepts scale `10..1000` and angle `-180..180`.

The CLI accepts `.cel` or `.dga` output paths. When the paths differ, it preserves the input file; when they are the same, a successful command replaces that path. Its JSON summary reports `accepted`, `modified_before_save`, `history_added`, `notifications`, and final `x`, `y`, `scale`, and `angle`. `modified_before_save` records the in-memory dirty state before output serialization; writing the output does not call `Document::mark_saved`. The notification count is sampled before accept/cancel. A failed admission or edit reports a diagnostic and leaves the specified output untouched.

FRMV has no private PFF preference keys, option dialog, or default public shortcut; its registry factory key is `0`. The direct frame editor admits targets by their typed FrameLayer/Origin/Camera data and does not add a busy/visibility query gate; any outer UI lock policy remains unmodeled. The CLI selects the requested layer/plane in its output document. These document APIs do not add a selectable tool entry or a Canvas overlay, handle hit test, autoscroll, or frame drawing/export path.

The public C++ layout changes with the Document runtime session/history state and the plane dirty field, so C++ consumers must rebuild and relink. The CEL wire grammar remains based on the existing frame-plane payload; the runtime dirty marker is not a new serialized field.

## Independent CEL print consumer

The [CPU/QImage print contract](text-font-backend-contract.md#pure-text-cel-print-image) consumes this existing geometry for exact ordinary Origin/Camera children. It draws a separate forward Frame postpass with owner/child visibility, opaque one-pixel outlines and alpha64 safe-area/registration helpers behind retained content alpha. Geometry uses authoritative Origin lengths or Camera local point plus raw owner XY; density, modes, raster metadata, Adjust and current identities do not select the Frame terminal. Headless colors use existing defaults; the application passes preference WORD high bytes through a private adapter. No Frame getter cache or source bytes are refreshed. Plans, output backing, traversal and cancellation share the print ledger. Final-size QImage scaling precedes Frame stamping; native device/resolution algorithms and x87 runtime pixels remain outside the profile. Focused commands and results are recorded in the linked print contract.

## Validation boundary

The host assembly anchors are `sub_639120` and `sub_639340` for Origin/Camera binding (P:941364–941596, 941605–941841); `sub_637370`, `sub_6373F0`, `sub_637460`, and `sub_637570` for Origin's cached/local and authoritative world point (P:938490–938537, 938545–938585, 938593–938694, 938702–938808); `sub_635230`, `sub_635240`, and `sub_635310` for Camera position and geometry (P:935265–935570); `sub_547C90`, `sub_547DC0`, and `sub_5481C0` for drag begin, move, and release (P:539028–539209, 539141–539516, 539524–539549); `sub_44A140`, `sub_44A1B0`, `sub_44A240`, and `sub_44EBF0` for dirty counters and frame history (P:119161–119210, 119216–119278, 119286–119300, 127657–127791); and `sub_68BCD0`, `sub_68BB60`, `sub_68C0A0`, and `sub_68BFA0` for projected modal backup and cancellation (P:1080224–1080267, 1080073–1080197, 1080638–1080663, 1080533–1080630). Geometry and preset paths are `sub_6354D0`, `sub_635630`, `sub_6357D0`, and `sub_68BD30` (P:935578–935714, 935722–935873, 935882–936056, 1080276–1080519). Numeric helper behavior is in rtwUtl Win32 (`rtPointLength`, `rtGetPositionAngle`, and `rtDouble2Int`) and shared rounding/matrix behavior is in rcwCmn Win32. The PaintMan 6.6.0.0 host image and runtime libraries provide static evidence for the 6.6.0 reconstruction target; no original runtime comparison establishes parity.
