#pragma once
#include "document.hpp"
#include "vector_face_render.hpp"
#include "vector_tool_selection.hpp"
#include <stop_token>
namespace retas {
// Bounded EDIT_CLEAR/local4 Paint212 Face/Pure-Line and Line221/Vert244/Temp20000200 Vert
// routes, Temp20000200 Pure FullPlane1 with only ineligible Vert siblings, and
// caller-enabled Select208 Pure-Line
// FullPlane1, marked Whole/Trim and Point. Paint uses Face bit0x200, Pure-Line
// bit0x100 or their joint0x300. Bit0 selects
// actual spatial selection. Layer+1c is
// runtime state, not a serialized Common flag; caller captures it explicitly.
struct VectorClearMenuOptions {
    std::uint32_t application_flags{0x200};
    bool runtime_enabled{true};
    bool operator==(const VectorClearMenuOptions&) const = default;
};
struct VectorClearMenuResult {
    bool handled{true}, performed{}, storage_changed{}, history_required{}, history_recorded{}, cancelled{}, stale{};
    std::uint64_t erased_faces{};
    // Retired original Line identities; a retained Pure partial cut can be0.
    // C++ consumers must rebuild for this
    // result layout; the on-disk CEL/PFF format is unchanged.
    std::uint64_t erased_lines{};
    VectorBounds immediate_dirty, context_dirty;
    Rect document_damage;
    std::string error;
};
// Paint212/current Paint child only, visible/marked/enabled owner, native32/64
// same-DPI Paint siblings. Bit0 clear requires owner scope marker; bit0 set
// requires nonzero selection. FullPlane1 marks every selected Paint child's
// Faces and sets its persisted scope marker, then uses the marked Region route.
// Other bit0-clear states use ANY Face mark to select whole Regions. Spatial
// 2/3 converts the actual rectangle/1x mask once, with EMPTY PlaneMap and a
// nonnull returned-Region collector, then deletes/materializes those same IDs.
// State4 requires an explicit immutable real208 cache, never a mask reconstruction.
// A strict logical footprint miss precedes preparation/snapshots/history. Once
// the Paint prelude is admitted, history is unconditional, including NULL2/3,
// empty actual4 cache, no selected Paint children or identical stored data.
// performed reports deletion only. immediate_dirty is deletion, context_dirty
// is converter/materializer damage; document_damage unions both. This compatible
// split differs from native op+78, which includes deletion as well.
// This headless policy preserves selection state and does not run native global
// Doc+284 scope-mark refresh or promote states2/3 to4. Ordinary flags0x100 uses
// selected visible/marked Pure2111/2112 children with busy==1 excluded. ANY MC
// mark selects the complete LC; bit0 uses actual state2 rectangle/state3/4 mask,
// without616950. Geometry remains until one aggregate original-Region repair.
// This route also owns unconditional Paint-prelude history. FullPlane1 marks
// selected Pure MCs and child scope, seeds original ANY-Face marked Regions,
// and soft releases marked LCs before one aggregate Region repair. Low4 adds
// the ALL predicate to actual Point admission; marks ignore it. Low0x10 groups
// marked MC Trim, with Point taking priority when bit0 is set. Mode4 remains
// excluded for the Paint route. Explicit Paint
// selection packets reject for Pure-Line even on coarse misses.
// Combined0x300 uses one Border context: Face removal precedes Pure-Line
// marked-MC Trim or native208 Region-based removal, then one final materializer.
// FullPlane marks both selected Face and Pure children. Spatial2/3 uses the
// native conversion;4 needs an explicit real208 cache, as for Face-only Clear.
// Low4/0x10 do not alter the combined spatial Region worker. A current Pure
// or Paint child is admitted, with unconditional Paint-prelude history.
// Vert2121/2122 siblings use actual state2 rectangle/state3/4 raster scope,
// including native failed-clip extent retention, without616950/208 conversion.
// High0x100/0x200 flags do not select a Vert route. Visible/marked children
// require their scope marker only for bit0-clear commands; busy is ignored.
// ANY MC mark selects a complete LC; bit0 enables Point with optional low4 ALL.
// Point takes priority over low0x10. Marked paired Trim replays the actual scope
// against visible Vert peers, including unmarked peers and the current Line.
// FullPlane1 resets each eligible child's physical MC, residual Vertex and LC
// lists, preserving saved cache damage in context_dirty, Common fields and all
// other siblings. It performs even on an empty eligible child.
// Vert history requires an eligible child and either FullPlane1 or positive
// actual scope bounds, independently of BOOL/storage change. Unconfigured-scope
// marked deletion publishes storage without history and retains old Redo.
// Caller-enabled Vert execution is a bounded headless profile; the original
// default query registry does not expose Line221/Vert244/Temp20000200 owners.
// Temp20000200 also admits this generic FullPlane1 reset with a current Pure or
// Vert child, at least one Pure, and every Vert ineligible under this request.
// All siblings require native same-DPI32/64 metadata, no raster/opaque payload.
// It only retires LCs and clears MC.line: all geometry, marks and raw tails stay.
// Busy and low4/low0x10/high flags do not select FullPlane; child scope is required
// only with bit0 clear. Empty eligible children perform without manufacturing H.
// Damage uses the generic truncation below; context and Clear history stay empty,
// and storage-only publication preserves old Redo. A selected Vert, even empty,
// rejects this profile; nonFull mixed/Pure still reject. Vert ownership lists and
// geometry remain; a Vert-owned MC used by a cleared Pure loses only MC.line.
// The query is a cheap current-child gate; execution validates all siblings.
// Select208 FullPlane1 is a separate generic child reset. It accepts current
// Paint22100001/2 or Pure2111/2112; it edits Pure siblings only. They require flags3 unless app
// bit0 is set. Busy and high0x100/0x200 flags do not gate this route. Every
// eligible child performs, even with no LCs; empty-member LCs also retire.
// MC.line links clear, all shared Border geometry/materials/marks stay raw.
// immediate_dirty unions saved LC bounds; context_dirty remains empty. Damage
// uses native trunc(raw/16) for L/T/B and1-trunc(-R/16) for R, plus owner XY.
// Settled execution publishes storage without a Clear history item and keeps
// old Redo. No Paint packet, marking prelude, materializer or global indication
// refresh runs. This explicit headless profile does not enable the original
// default query registry, which omits208. NonFull marked Whole accepts states
// 0/2/3/4 with app bit0 and low0x10 clear. It still binds actual scope/masks,
// but ANY MC0x10000 selects a whole LC irrespective of spatial hits or low4.
// Empty LCs and no marks do nothing; accepted LCs require both side Loops; a NULL secondary parent is safe.
// Whole retains all geometry/materials/marks and unselected LC occurrence order;
// immediate/context dirty both union accepted old LC boxes. It also publishes
// without Clear history. NonFull bit0 Point (states2/3/4) uses actual scope;
// low4 requires ALL before the same splitter, and Point wins over low0x10.
// Selected spans detach from LCs; split shared geometry/side memberships and
// materials remain, with no materializer or Clear history. Empty LCs stay.
// NonFull marked Trim (bit0 clear, low0x10 set) requires child scope and ANY
// MC mark, ignores low4 and partitions unmarked runs into new LCs. Incoming
// endpoints rebuild at transitions; context adds fresh LC caches while document
// damage still uses old LC boxes. It also skips materialization/Clear history.
// Paint children are skipped by the native Line RTTI gate, even on FullPlane.
// An only-Paint Select request is a handled no-op in this settled profile.
// Face/combined Clear are native Paint212-prelude branches, not Select gaps.
bool can_clear_vector_menu(const DocumentData&, const VectorClearMenuOptions& = {},
                           const RegionSelection& = {}) noexcept;
bool can_clear_vector_menu(const DocumentData&, const VectorClearMenuOptions&, const RegionSelection&,
                           const FrozenVectorToolSelection&) noexcept;
VectorClearMenuResult apply_vector_clear_menu(DocumentData&, const VectorClearMenuOptions& = {},
                                              const RegionSelection& = {}, std::stop_token stop = {});
VectorClearMenuResult apply_vector_clear_menu(DocumentData&, const VectorClearMenuOptions&, const RegionSelection&,
                                              const FrozenVectorToolSelection&, std::stop_token stop = {});
VectorClearMenuResult execute_vector_clear_menu(Document&, const VectorClearMenuOptions& = {},
                                                std::stop_token stop = {});
VectorClearMenuResult execute_vector_clear_menu(Document&, const VectorClearMenuOptions&,
                                                const FrozenVectorToolSelection&, std::stop_token stop = {});
// Captures scalar ordinal/DPI/page/epochs before producer allocations and keeps
// the complete current DocumentData, including unrelated layers/preview/H and
// deeply frozen retained originals/nested originals/raster backing, plus mask
// bits/blocks. Currency compares all current data before staged publication.
// Explicit packets match ORIGINAL selection identity and origin, while currency
// compares immutable bits, never a substituted deep-mask pointer. Auto preparation
// and explicit packets both validate the mask and snapshot before publication.
// Source graph/metadata and known joint costs precede snapshots;
// dynamic contour costs precede their allocations. No retained Undo/Redo copies.
// finish consumes the capture on success/failure; cancel makes it terminal.
class VectorClearMenuSession {
    struct State;
    std::unique_ptr<State> state_;

public:
    VectorClearMenuSession(Document&, VectorClearMenuOptions = {});
    VectorClearMenuSession(Document&, VectorClearMenuOptions, std::stop_token);
    VectorClearMenuSession(Document&, VectorClearMenuOptions, const FrozenVectorToolSelection&,
                           std::stop_token stop = {});
    ~VectorClearMenuSession();
    VectorClearMenuSession(const VectorClearMenuSession&) = delete;
    VectorClearMenuSession& operator=(const VectorClearMenuSession&) = delete;
    VectorClearMenuResult finish(std::stop_token stop = {});
    void cancel() noexcept;
};
}  // namespace retas
