#pragma once
#include "document.hpp"
#include "stamp_tool_preferences.hpp"
#include <stop_token>

namespace retas {
struct StampPoint {
    std::int32_t x{}, y{};
    bool operator==(const StampPoint&) const = default;
};
struct StampToolResult {
    bool handled{}, accepted{}, performed{}, cancelled{}, stale{};
    Rect dirty{}, document_damage{};
    // Logical colors different within dirty, not repeated writes; target1/8
    // compares coverage, target2/16/24 uses native color (codes0/1 transmit on2).
    // Pure zero-block presence and equivalent raw-code changes do not count.
    // White24 COW can change colors even when a mask skips every source sample.
    std::uint64_t changed_pixels{}, dabs_emitted{};
    std::string error;
};
class StampToolSession;
// Headless integer owner-local coordinates in the owner/document DPI grid.
// Capture anchors and destination events each FTOL once to their plane grid;
// Canonical source/target1/2/8/16/24/32/64 neighborhoods remain1:1
// without resampling across mixed DPI. Targets1/2/8/order0 use source alpha BYTE,
// optionally Gaussian-filtered. Target1 sets/clears at>127, target2 writes black3
// or transmit0 at>=127, and target8 stores the byte. Both copy terminals ignore
// RGB and independent opacity pressure for those writers. Targets16/24 consume
// unweighted source RGB, ignoring source alpha, opacity and Gaussian weights;
// target16 writes alpha255 and gray floor((R8+4G8+2B8)/7), target24 opaque BGR.
// New target16 tiles are zero, target24 tiles white; missing Get64 is zero.
// Canonical save Optimize may discard all-logical-black24 tiles, changing
// Get64 alpha from opaque to transmit. Sessions/history do not Optimize.
// Source1/order0
// reads raw black/opaque or zero/transmit. Source2 MSB code3 is black/opaque,
// code2 white/opaque, code0/1 zero/transmit. Source8 is raw alpha with RGB0;
// source16 stores alpha/gray bytes; source24 stores opaque BGR bytes.
// Source1/2/8/16 requires order0 and source24 order4, without a display LUT. Capture
// on source1/2/8/16/24 must bind a present tile; any used unbound sample rejects
// atomically under this bounded modern profile. Pattern0
// square (forces hardness100) or Pattern1 integer circle, H0..100 Gaussian,
// pixel or millimeter width, size/opacity pressure, and target modes1/4/5.
// Any nonzero MaskMode enables a live target predicate: begin-point RGBA32
// reference for normal mode1, alphaBYTE reference for AlphaOnly4. Both alpha0
// bytes compare equal irrespective of RGB. Mode5 also equates two high-byte
// white RGB colours regardless of alpha and uses ordinary WeightCopy.
// Begin uses the read-only Get64 contract: missing tile/outside returns
// BLACK/A0 (clone missing-source32/64 fallback remains WHITE/A0).
// Every stroke samples a fresh
// target reference; persistent alignment is independent. No Shift lock or AA.
// Selection state0 ignores backing. Active states consume actual bitmap bits
// regardless of stored bounds; compact Full/Rectangle null backing is a modern
// canonical bounds-intersect-carrier materialization. Null Mask/Vector rejects.
// Selection uses ordinary doc-DPI, zero-offscreen-origin backing; unknown
// external offscreen origins/resolutions are not modeled. X uses FTOL, Y uses
// native rtDouble2Int after raw selection-owner minus target-owner offset.
// Shared Document ownership is a modern lifetime adapter. Capture binds one
// stable source plane object; every begin freezes its CURRENT pixels privately.
// Same-plane sampling uses that stroke's preimage. Captured source/target plane
// replacement invalidates the binding; capture again after structural replay.
// Alignment persists for the same destination Document/plane, and resets on
// capture or destination Document change. Changing plane in the same Document
// rejects rather than emulating the native view's old-plane marker mapping.
// Calls/Document edits are serialized by the caller; no concurrent access.
class StampTool {
    struct State;
    std::shared_ptr<State> state_;
    friend class StampToolSession;

public:
    StampTool();
    void capture(std::shared_ptr<Document> source, std::size_t layer, std::size_t plane, StampPoint anchor);
    void clear() noexcept;
    bool has_source() const noexcept;
    std::unique_ptr<StampToolSession> begin(std::shared_ptr<Document> destination, const StampToolSettings&, StampPoint,
                                            std::stop_token stop = {});
    // Native event DOUBLE is stored as F32 only when either raw pressure flag
    // is nonzero. Active event pressure must be finite[0,1] (modern bound).
    // Raw flags normalize nonzero to1; size/opacity independently apply that
    // normalized boolean. Inactive pressure and
    // inactive width unit and Pattern0 hardness are not validated or read.
    std::unique_ptr<StampToolSession> begin_sample(std::shared_ptr<Document> destination, const StampToolSettings&,
                                                   StampPoint, double pressure, bool millimeters = false,
                                                   std::stop_token stop = {});
};
// Begin only seeds. Update/finish walk inclusive integer grid pairs with native
// spacing carry; duplicate moves do nothing, finish always visits its pair.
// Clone sourceStart uses expanded pressured radius before clipping. Square
// RectFill gets the clipped rectangle as its source origin; CircleFill retains
// its original integer circle origin. Neither adjusts source RGBA by pressure.
// For32/64, opacity/Gaussian modify the independent terminal weight. For1/2/8,
// Gaussian filters source alpha BYTE and independent opacity is ignored.
// For16/24, those weights are ignored; pressured/soft geometry still applies.
// Each source row initially binds only inside logical bounds. NextX reads the
// full bound256 block's right padding until crossing256, then checks logical
// bounds again. Unbound/absent source32/64 is transparent white; source1/2/8/16/24
// rejects those used samples. Every row rebinds,
// so vertical padding is not sampled. Allocated alpha0 RGB is copied.
// Any nonempty geometric damage commits one history item, even identical or
// fully masked pixels. Selection RW queries retain newly present-zero blocks.
// Paired content/selection history restores exact bits/state/block presence,
// an explicit modern policy beyond native target-only raster history.
// Cancellation, stale metadata/content (including mutable tile/Original aliases),
// or resource/allocation failure publishes no pixels/history. This transaction
// is a modern safety policy, not a native exception rollback claim. Logical
// aliases count separately in work estimates. Each distinct backing is
// frozen once per document. Snapshot chains must be acyclic. Projected
// coordinates and source offsets must fit int32. The signed F32 diameter
// must fit int32 with one extra entry for the Gaussian map. A soft map needs
// a positive size. Pressure drift is preserved. Gaussian uses binary64/libm
// exp. Positive Interval uses native .01, nonpositive uses zero.
// Row-end DST NextX and circle NextY/initial old-X MoveCursor can materialize
// unpainted tiles; these are charged before allocation. History restores the complete modern snapshot, without
// claiming native sparse Undo parity. No alpha prune. Stop is checked after
// preparing publication, immediately
// before the final raster/history publication section.
class StampToolSession {
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class StampTool;
    explicit StampToolSession(std::unique_ptr<Impl>);

public:
    ~StampToolSession();
    StampToolSession(const StampToolSession&) = delete;
    StampToolSession& operator=(const StampToolSession&) = delete;
    StampToolResult update(StampPoint, std::stop_token stop = {});
    StampToolResult update_sample(StampPoint, double pressure, std::stop_token stop = {});
    // Release ignores incoming pressure: endpoint sample0 with either raw
    // pressure flag nonzero, otherwise1. Same-point release uses prior sample.
    StampToolResult finish(StampPoint, std::stop_token stop = {});
    void cancel() noexcept;
    // Detached deep copy: shared_ptr<Bytes> in Raster is publicly mutable.
    Raster raster() const;
};
}  // namespace retas
