#pragma once
#include "eraser_stroke.hpp"
#include "viewport.hpp"
#include "fill.hpp"
#include "vector_geometry.hpp"

namespace retas {
// Frozen release geometry, already normalized to the active owner pixels.
// Rectangle is the square-pattern predicate. Circle/pressure/view sampling
// supplies its actual immutable mask; this adapter does not build a gesture.
// mask_scale converts bounds to actual mask pixels (native1x or4x).
// The mask owns its actual dimensions; mask_dpi=0 uses owner DPI*mask_scale.
struct VectorEraserPacket {
    Rect bounds{};
    const BinaryMask* mask{};
    std::int32_t mask_scale{1};
    double mask_dpi{};
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
};
// Grouped Whole/Trim uses Paint212 actual4x or Select208 actual1x mask,
// physical Region order,
// and raw context dirty as the native history gate independently of performed.
struct VectorEraserResult {
    bool handled{true}, performed{}, storage_changed{}, cancelled{}, history_recorded{};
    std::size_t erased_lines{}, erased_faces{};
    std::uint32_t mode_bits{};
    VectorBounds immediate_dirty{}, context_dirty{};
    // Half-open owner-pixel coverage of context_dirty, before host refresh
    // inflation. Layer origin is applied only to document_damage.
    Rect dirty{}, document_damage{};
    std::string error;
};
// Native53B9B0 modes Point0/seed1, Whole1/seed0x22, Trim2/seed0x12
// ->5DB0D0/5DA9F0. Ordinary221/244 Vert-Line2121/2122 Point copies
// retained directed spans before deep release; Trim extends the hit to peer
// intersections or LC endpoints. Paint212/208 pure-Line2111/2112 Point
// detaches selected split spans; Trim partitions whole MC members. Both
// Paint lanes retain live side topology for5C1E10 pending Region repair.
// The adapter admits native16x32/64 targets and one active Line
// plane. Whole retires matched complete LCs. Source suffixes and untouched
// geometry are retained. Missing side ownership, other backing/prelude
// routes are outside this packet. Whole/Trim Paint212/Select208 accepts its
// owner-specific actual mask and deletes Paint-child Faces in physical Region order; all owner
// children must be typed Paint, including hidden children in ALL counting.
// Unrelated layers remain untouched. Point/Trim repeated source MC members
// reject atomically.
// Circle requires an actual mask; width/pressure settings were consumed by
// the producer of the frozen packet. Failure/cancellation publishes nothing.
// Modern Document output must satisfy its actual normal RGBA consumer profile,
// including hidden siblings.
VectorEraserResult apply_vector_eraser(DocumentData&, const EraserSettings&, const VectorEraserPacket&,
                                       std::stop_token = {});
// One private candidate. Line hits record a PreserveCurrent item; grouped
// Whole/Trim uses positive raw context dirty independently of delete BOOL.
// Changed storage with empty context publishes without history, preserving Redo.
// Floating/transform/frame/vanishing sessions must be settled first.
VectorEraserResult execute_vector_eraser(Document&, const EraserSettings&, const VectorEraserPacket&,
                                         std::stop_token = {});
}  // namespace retas
