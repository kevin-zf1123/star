# Vanishing Point Move Contract

This contract covers the headless VPMV editor for an ordinary `VanishingPointLayer` (`0x40020000`) containing a `VanishingPointPlane` (`0x40000080`). It owns modal parameter edits, point hit/drag behavior, and one Document history item; Canvas handles and window-to-view coordinate mapping are outside this API.

## Scope and ownership

`Document` owns one exclusive `VanishingPointMoveSession`. Begin materializes the target plane's effective parameters, publishes their canonical encoding, and marks the plane dirty before the first gesture. The session keeps immutable primary parameters for Cancel and history, a private snapshot of relevant Document and runtime state for stale checks, and immutable replacement candidates for each operation.

```cpp
struct VanishingPointTarget { std::size_t layer{}, plane{}; };
struct VanishingPoint {
    FrameLength x{0, 1, 0}, y{0, 1, 0};
    std::int32_t selected{};
};
struct VanishingPointParameters {
    std::vector<VanishingPoint> points;
    std::int32_t angle_step{5};
    std::uint32_t color{0x00808080};
    std::int32_t opacity{50};
    bool legacy_header{};
    Bytes header_suffix, points_suffix, suffix;
};

struct VanishingPointSample { FramePoint view, world; };
struct VanishingPointMoveState {
    VanishingPointTarget target;
    VanishingPointParameters parameters;
    bool dragging{};
    std::uint64_t notifications{}, redraws{};
};

void Document::begin_vanishing_point_move(VanishingPointTarget, std::stop_token = {});
bool Document::begin_vanishing_point_drag(VanishingPointSample, bool alt = false,
                                          std::stop_token = {});
bool Document::begin_vanishing_point_drag_projected(
    VanishingPointSample, std::span<const VanishingPointPixel> centers,
    bool alt = false, std::stop_token = {});
bool Document::update_vanishing_point_drag(VanishingPointSample, std::stop_token = {});
void Document::release_vanishing_point_drag(std::stop_token = {});
void Document::apply_vanishing_point_parameters(const VanishingPointParameters&,
                                                 std::stop_token = {});
void Document::accept_vanishing_point_move(const std::string& label, std::stop_token = {});
void Document::cancel_vanishing_point_move(std::stop_token = {});
```

Samples already contain integral view and world coordinates. The convenience begin method projects point centers with the Document DPI and uses identity view coordinates. `hit_vanishing_points` and begin perform first-hit testing against projected centers in point order using an 8-by-8 half-open region. A caller with a zoomed or scrolled view supplies mapped samples and projected centers; the API does not map window/Canvas coordinates into view coordinates. It rejects a projected center when any `center - 4` or `center + 8` edge calculation falls outside signed 32-bit range.

## Native point payload

The plane's `specific` payload contains a header section, a point-record section, and optional suffix bytes. A modern header has 16 payload bytes: big-endian `u32 count`, `i32 angle_step`, `u32 color`, and `i32 opacity`. The compatible legacy header has 12 bytes and omits opacity. Each point record is 44 bytes: two 20-byte `RCLength` triples (`f64 value`, `i32 unit`, `f64 reference`) followed by an `i32 selected` value. The canonical outer payload size is `24 + 44 * count` bytes for a modern header.

The raw codec preserves floating-point bit patterns, the legacy-header form, all three suffixes, and the selected integer. Begin applies native load/materialization rules to the active parameter copy: legacy opacity defaults to 50, angles outside `{1, 5, 10, 15, 30}` become 5, unit `-2` becomes unit `1`, and a reference that is not positive becomes zero. The first Begin writes a canonical 16-byte header. Cancel restores this effective materialized copy, so it does not restore raw sentinels or the old legacy header. Active signaling NaNs and non-finite/out-of-range pixel conversions are rejected by the modern adapter; raw encode/decode remains available for transport.

`VanishingPointLayer` and `VanishingPointPlane` must be ordinary typed nodes: layer family `0x40020000`, plane family `0x40000080`, no raster, and a valid positive Document DPI. The modern codec caps point count at 100,000 and checks section lengths before allocation. Before publishing an edit, the session checks storage for the original and frozen data, copied parameter aliases and cumulative verification work.

## Gesture and modal state

The editor tests points in list order using a centered half-open 8-by-8 region, `[x-4, x+4) × [y-4, y+4)`. The first matching point wins. Alt over a point deletes it; a regular hit selects it for dragging. An empty-space press adds a point while the list has fewer than ten points. Ten is only the empty-space add cap: loaded points above ten remain hittable and editable.

| Press result | Session behavior |
|---|---|
| Existing point, no Alt | Latch the point and pointer; do not change selection yet. |
| Existing point, Alt | Remove that point and compact later records. |
| Empty space, below ten | Append an unselected point at the supplied world coordinate. |
| Empty space, ten or more | Remain neutral; later move events are inert. |

The first move of a latched point drag saves its effective pixel position, clears every selected flag, and selects the dragged point. The position then follows the saved point plus the total world displacement from the press sample, so event frequency does not accumulate drift. If a later sample returns the total displacement to zero, the native path skips the setter and keeps the last position written by a nonzero sample. A click followed by release without a move leaves point bytes and selection unchanged. A zero-displacement first move may change selection and notify observers without moving or repainting the point.

Release clears the gesture latch. It requests redraw when a hit state was active, including a point click with no move; releasing a neutral empty-space press leaves redraw count unchanged. Release never accepts the modal or creates history. Accept always appends one complete-parameter history item, even when values are unchanged, and clears redo. Cancel restores the complete effective Begin parameters, creates no history item, and keeps the dirty marker established by Begin. A stale Cancel releases modal ownership but refuses to overwrite the external edit. Ordinary Document mutations, save publication, Undo, Redo, and competing modal sessions are blocked while this session owns the Document.

The first Undo lazily captures the current known parameters as the opposite history state. Undo/Redo replay the known header and point fields, but retain the target plane's current `header_suffix`, `points_suffix`, and outer suffix. Replay marks the plane dirty. Pixel-only Document history preserves later Vanishing Point parameters; a generic transaction that edits the plane payload owns its full Document snapshot.

## API use

```cpp
document.begin_vanishing_point_move(target);
document.begin_vanishing_point_drag({view_point, world_point}, alt_pressed);
document.update_vanishing_point_drag({next_view, next_world});
document.release_vanishing_point_drag();
document.accept_vanishing_point_move(); // or cancel_vanishing_point_move()
```

For numeric dialog edits, copy `document.vanishing_point_move()->state().parameters`, change the requested fields, and call `apply_vanishing_point_parameters`. Apply settings only after releasing a drag. The returned state owns its values, so changing it cannot mutate the live Document.

The `vanishing-point-move` command applies up to 4,096 ordered `--vp-press x y alt`, `--vp-move x y`, `--vp-release`, `--vp-click x y alt`, `--vp-settings angle-step COLORREF opacity`, and `--vp-set index x y selected` actions to a CEL input and writes a CEL/DGA output. CLI settings constrain angle step to `{1, 5, 10, 15, 30}` and opacity to `0..100`; the typed core packet can carry other signed header values. `--layer` and `--plane` select zero-based target indices; omitted values use the current target. `--vp-cancel` cancels instead of accepting. The JSON summary reports acceptance, pre-save dirty state, history presence, notification/redraw counts, point count, angle step, color, and opacity. Output writing does not mark an in-memory Document saved.

## Validation boundary

The implementation targets PaintMan 6.6.0 using static PaintMan 6.6.0.0 evidence. Native registration uses factory key 0 and a generic base `CToolParam`; VPMV has no private PFF settings or default shortcut. The authoritative host lifecycle and gesture source is the VPMV modal/history closure; the plane's section grammar is covered by the VanishingPointPlane archive closure. This headless implementation does not establish native dialog behavior, exact cursor pixels, Canvas geometry, zoom/autoscroll mapping, or original-runtime parity.

The new Plane dirty marker and Document-owned session/history state change the C++ object layout; C++ consumers must rebuild. The CEL section grammar is unchanged. Accepting or saving does not add a tool preference record.
