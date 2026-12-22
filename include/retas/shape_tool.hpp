#pragma once
#include "vector_render.hpp"
#include "vector_face_render.hpp"
#include "vector_tool_selection.hpp"
#include "vector_line_selection.hpp"
#include <stop_token>

namespace retas {
// The retained 16-field settings structure, including hidden type3. Colors
// are stored Color64 values after preference load; call
// project_shape_tool_material for the active plane before creating a raster
// session. Shape pref.pff load/store and projection are available through
// tool_preferences.hpp; pointer/view lowering and UI gesture ownership remain
// external.
// The raster adapter admits rectangle/ellipse/polygon fill and
// outline independently, including their ordered fill-then-outline operation.
struct ShapeToolSettings {
    std::int32_t shape_type{}, polygon_points{5}, create_line{1};
    std::uint64_t pen_color{0xffff000000000000ull};
    double pen_width_mm{0.5};
    std::int32_t pen_width_px{5}, create_fill{};
    std::uint64_t fill_color{0xffff000000000000ull};
    std::int32_t magnet_on{}, magnet_power{2}, hv_rate_lock{};
    double rate_width{1}, rate_height{1};
    std::int32_t start_center{}, use_rotate{}, angle_lock{};
    auto operator<=>(const ShapeToolSettings&) const = default;
};
// Already normalized target-owner-local geometry: integer 1/16-pixel center
// and radii, float32 angle in degrees. View mapping, pointer drag, ratio,
// center/rotation constraints and mirror/compound target adapters are external
// to this entry; the provider's gesture fields are retained, not interpreted.
struct ShapeGeometryPacket {
    std::int32_t center_x{}, center_y{}, radius_x{}, radius_y{};
    float angle_degrees{};
    auto operator<=>(const ShapeGeometryPacket&) const = default;
};
struct ShapeToolResult {
    bool handled{}, accepted{}, performed{}, cancelled{}, stale{};
    // performed retains its persistent-byte-difference meaning. Selected
    // native converters can execute pool edits without a final byte change.
    bool storage_changed{}, history_recorded{};
    // Native raw history damage: selected Paint/conversion damage, or the
    // ordinary Point union of all nonempty retained/copied replacement runs.
    // Session history depends on its positive area, independently of dirty.
    VectorBounds converter_dirty{};
    // Raw rectangle submitted to VecDraw before its one-pixel expansion.
    VectorBounds drawing_history{};
    std::size_t changed_pixels{};
    Rect dirty{}, document_damage{};
    std::string error;
};
// Current functional raster admission: marked, visible, normal mode1 raster
// owner, same-DPI 32/64-bit source and target, with bounded dimensions/storage.
bool can_apply_shape_outline(const DocumentData&) noexcept;
// Compatibility ellipse geometry for the generic AA2 renderer: eight
// integerized control spans, one fixed-width model, duplicate-first endpoint,
// frozen Color64 and float32 raw half-width. Positive-length control/end-point
// aliases are exposed with the legacy linear fallback. This builder does not
// create rectangle/polygon endpoint profiles or solid-fill geometry; the
// production thin path instead reads the original quadratic Model records.
VectorLineGeometry shape_outline_geometry(const ShapeToolSettings&, ShapeGeometryPacket, double owner_dpi,
                                          bool use_millimeters);
// Coupled transient geometry and native endpoint decorations. Decorations
// follow saved stroke/span order and must accompany the geometry when rendered.
// The ellipse compatibility function above remains ellipse-only so a caller
// cannot accidentally discard rectangle/polygon corner profiles.
// Polygons require at least three points. Integerized zero-length edges,
// zero-length seam directions and integer-sum overflow are rejected. Native
// kind 0/1/2/3/4 endpoint profiles retain their order, quadratic controls,
// float32 trim parameters and active-point bounds.
// Invalid geometry throws invalid_argument; cancellation throws std::exception
// before a contour is returned. No document state is accessed or mutated.
struct ShapeOutlineContour {
    VectorLineGeometry geometry;
    std::vector<VectorSpanProfiles> profiles;
};
ShapeOutlineContour shape_outline_contour(const ShapeToolSettings&, ShapeGeometryPacket, double owner_dpi,
                                          bool use_millimeters, std::stop_token stop = {});
// Native solid-fill transient graph: shared first-vertex identity, standalone
// reverse loop plus forward region loop, Model3 linear or Model2 quadratic.
// Requires CreateFill, ignores pen width and outline corner-profile admission.
VectorFaceGeometry shape_fill_geometry(const ShapeToolSettings&, ShapeGeometryPacket, double owner_dpi,
                                       std::stop_token stop = {});
// Native CommonCopy3 + RCPixelMixerBlend for AA2 outlines. Even 64-bit ink is
// sampled through high bytes before writeback; destination precision and
// rounding stay distinct.
// A 32-bit destination must have canonical byte-expanded lanes (multiples of
// 257); a 64-bit destination admits all lane values. Invalid inputs throw.
// The 32-bit partial-alpha branch preserves recovered reciprocal operation
// order using deterministic binary64 arithmetic. The original effective x87
// control word and parity under other significand widths remain unverified.
Pixel shape_outline_blend_pixel(Pixel destination, Pixel emitted, int target_depth);
// Normal marked-visible same-DPI 32/64 raster only. Fixed raw half-width below
// 16 uses the native mode1 integer-mask path and direct destination overwrite;
// width 16 or greater uses a fresh AA2 surface followed by native Blend. The
// thin path preserves source Model flags; endpoint profiles expand bounds but
// are not drawn as profile curves. It skips absent tiles for effective alpha
// zero, and applies alpha-only physical-tile Optimize within its clip,
// which can remove latent RGB outside the active mask bits. Selection clips
// stored bounds and gates visited carrier bits. Raster changes
// publish atomically; this data-level function does not add history. Input and
// retained output account for shared
// COW backing separately at every coordinate, like CEL decode.
ShapeToolResult apply_shape_outline(DocumentData&, const ShapeToolSettings&, ShapeGeometryPacket, bool use_millimeters,
                                    const std::optional<RasterSelection>& selection = {}, std::stop_token stop = {});
// Native solid fill overwrite (32-bit high bytes, 64-bit exact words, including
// alpha-zero coverage), followed by an optional outline. Fixed outline width
// below 16 uses direct thin-mask overwrite; width 16 or greater uses blank AA2
// plus native Blend. A selection-bounds miss against the raw fill Model bounds
// exits the whole combined operation before either outline path. Both passes
// then gate actual destination writes by selection. Final differences are
// counted once. Publication is atomic
// across both passes. Both flags off explicitly reject in this slice.
// Vector Paint/Select owners212/208 with active Paint22100001/2 additionally
// admit fill via native5603E0 and outline/combined output via560880 Scratch
// Paint, then5D4440 typed Border copy, intersection and Region materialization.
// Outline emits distinct outer/inner primitives with raw radii±trunc(F32 half
// width), using Pen Color64 on the ring. Both inset radii must exceed4 to emit
// the inner Region; only then does CreateFill append its exact Fill Color64.
// The current owner/child must be visible and unlocked; their mark flags do
// not gate this native vector branch. Color64 is already runtime-frozen.
// Fill-only ignores dormant pen width.
// Dirty is the original outer saved raw box divided by16 with truncation and
// right/bottom+1; changed_pixels stays zero. The RasterSelection argument
// cannot express vector indication geometry; use the frozen overload below.
// Paint sessions admit actual selected states2/3 and explicit cached4 while
// preserving selection. Line sessions use the actual raster Scope below.
// Ordinary221/244 Vert-Line21210001/2 and
// Border-owned212/208 pure-Line21110001/2 additionally admit CreateLine
// alone. The native55DE30 mode gate rejects CreateFill on those children.
// CreateLine0 retaining a previous native operator material is outside this
// fresh settings adapter. The supplied Pen Color64 is runtime-frozen.
// Their exact5603E0 LC primitive retains separate closing Vertex identities
// on ordinary Vert-Line; pure-Line uses541250 temporary Vert-Line then
// 543230/5D58C0 conversion with live Border topology, without a Paint Face.
// Vector output must also fit the current Document consumer's normal-mode,
// opacity100 metadata and coordinate range. A Stylos drawing uses sparse AA2.
// Failure or cancellation preserves the original target and history.
ShapeToolResult apply_shape(DocumentData&, const ShapeToolSettings&, ShapeGeometryPacket, bool use_millimeters,
                            const std::optional<RasterSelection>& selection = {}, std::stop_token stop = {});
// Paint-only selected vector path. The frozen packet owns native indication
// geometry and its actual DPI/cache, not a raster clipping predicate. It is
// prepared before tool Scratch geometry to avoid shared WorkLayer aliasing;
// native on-demand prelude ordering remains outside this ownership adapter.
// States2/3 use real double-copy201; state4 needs the actual cache factory.
// Empty2/3 conversion skips target copying; a valid empty cache still runs.
ShapeToolResult apply_shape(DocumentData&, const ShapeToolSettings&, ShapeGeometryPacket, bool use_millimeters,
                            const FrozenVectorToolSelection&, std::stop_token stop = {});
// Ordinary Vert-Line and Paint-owned pure Line selected path: native543230
// flags101 consumes a raster Scope, using paired Point copying for Vert-Line
// and create1 extraction followed by typed Line conversion for pure Line.
// The packet freezes actual backing and DPI for states2/3/4; state4 here is
// raster backing, not the Paint indication cache. Scope binds to owner origin
// once. This data-level entry does not add history; sessions use the native
// positive context-dirty gate. RasterSelection cannot express this contract.
ShapeToolResult apply_shape(DocumentData&, const ShapeToolSettings&, ShapeGeometryPacket, bool use_millimeters,
                            const FrozenVectorLineSelection&, std::stop_token stop = {});

// Borrows its Document, which must outlive the session and all update/finish
// calls. Settings, target identity, the complete current DocumentData and
// selection bits/allocated-zero blocks are frozen for that lifetime. Raster
// witnesses preserve sharing between coordinates of the same private backing.
// Source changes during preparation or rollback capture retain the newer live
// data and both history stacks. C++ consumers must rebuild this class layout.
class ShapeToolSession {
    struct Capture;
    Document* document_{};
    const Plane* target_{};
    DocumentData captured_;
    RegionSelection selection_;
    RegionSelection immutable_selection_;
    std::shared_ptr<Capture> capture_state_;
    ShapeToolSettings settings_;
    bool metric_{}, terminal_{};
    std::uint64_t generation_{}, selection_generation_{};
    std::optional<ShapeGeometryPacket> geometry_;
    std::optional<FrozenVectorToolSelection> vector_selection_;
    std::optional<FrozenVectorLineSelection> line_selection_;
    ShapeToolSession(Document&, ShapeToolSettings, bool, std::optional<FrozenVectorToolSelection>,
                     std::optional<FrozenVectorLineSelection>);
    bool current() const noexcept;
    ShapeToolResult reject(const char*, bool stale = false);

public:
    ShapeToolSession(Document&, ShapeToolSettings, bool use_millimeters);
    // Default Paint sessions prepare states2/3 at document1x DPI. An explicit
    // packet supports actual offscreen DPI or native cached state4. Its source
    // metadata/mask identity and selection generation must stay current.
    ShapeToolSession(Document&, ShapeToolSettings, bool use_millimeters, const FrozenVectorToolSelection&);
    // Default Line sessions bind states2/3 at document1x. State4 or other
    // offscreen density requires this actual raster-backing packet. Its
    // original mask identity/metadata, document DPI and generation stay current.
    ShapeToolSession(Document&, ShapeToolSettings, bool use_millimeters, const FrozenVectorLineSelection&);
    ShapeToolSession(const ShapeToolSession&) = delete;
    ShapeToolSession& operator=(const ShapeToolSession&) = delete;
    // Transient geometry replacement; no pixels or history before finish.
    ShapeToolResult update(ShapeGeometryPacket, std::stop_token stop = {});
    ShapeToolResult finish(std::stop_token stop = {});
    void cancel() noexcept;
    bool active() const noexcept { return !terminal_ && geometry_.has_value(); }
    bool finished() const noexcept { return terminal_; }
    const std::optional<ShapeGeometryPacket>& geometry() const noexcept { return geometry_; }
    const ShapeToolSettings& settings() const noexcept { return settings_; }
};
}  // namespace retas
