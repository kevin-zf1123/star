#pragma once
#include "document.hpp"
#include "vector_face_render.hpp"
#include "vector_tool_selection.hpp"
#include <stop_token>

namespace retas {
enum class VectorFillMenuOperation { Fill, ChangeGray };
// Native menu runtime packet. owner_enabled maps the wrapper+1C runtime gate;
// it is not the saved busy or selection-marker lane. Immutable capture here
// is a modern headless ownership boundary; no new CEL/PFF fields are created.
struct VectorFillMenuRequest {
    VectorFillMenuOperation operation{VectorFillMenuOperation::Fill};
    std::uint64_t color{};
    std::uint32_t app_flags{1};
    bool owner_enabled{true};
};
struct VectorFillMenuResult {
    bool handled{}, accepted{}, performed{}, storage_changed{}, history_recorded{}, cancelled{}, stale{};
    // Native display damage differs from raw transaction context. Native
    // 6043B0 history depends on positive context even without any written Face.
    Rect dirty{}, document_damage{};
    VectorBounds context_dirty{}, changed_bounds{};
    std::string error;
};
// Native66D820/66D8C0 child/visibility gates plus modern owner-layout guards.
// Fill accepts exact22100001: native66D820 excludes22100002 even in mode4.
// Spatial requires nonzero selection state, marked
// requires plane.flags[3]. Gray also accepts native Line/Temp Vert-Line and
// Paint/Select Pure-Line or Vert-Line children, rejecting mode4. Native Gray
// query has no owner-family exclusion; ordinary active Pure is rejected here
// because its native public worker/history requires a missing Border layout.
// Modern consumer admission
// restricts actual execution to the bounded same-DPI32/64 ownership profiles.
// Busy lanes are not query gates. Modern consumer admission follows execution.
bool can_apply_vector_fill_menu(const DocumentData&, const VectorFillMenuRequest&,
                                const RegionSelection& = {}) noexcept;
// 66FD10 color projection: Fill retains complete Color64, except mode4 WORD
// luma->opaque gray. ChangeGray forces input alphaFFFF before old-solid-alpha
// preservation. Fill admits opacity100 Paint/Select owner1/4 and exact22100001
// child1/4. Only child4 projects the incoming color; saved modes remain unchanged.
// Ordinary image rendering uses stored colors; main preview stops below owner4.
std::uint64_t vector_fill_menu_color(std::uint64_t, int opacity_mode, VectorFillMenuOperation);
// Atomic candidate, no Document history. Nonspatial direct operations process
// native Face order/marks. Spatial uses the actual616950 packet: whole0 recolors
// private indication Faces then mapped copy; whole1 copies geometry with EMPTY
// PlaneMap and preserves alpha only on existing target Faces. State4 requires
// an actual frozen cache, never a mask reconstruction.
// Line Gray instead uses the actual state1/2 rectangle or state3/4 mask and
// never a Paint indication packet. Direct marked Line Gray partitions MC mark
// runs unless appbit0x20 skips that prepass; cleared selection or no child scope
// forces whole-Line writes. RGB48 is retained with alphaFFFF. Positive raw
// context owns Session history even when no selected LC/color write occurs.
VectorFillMenuResult apply_vector_fill_menu(DocumentData&, const VectorFillMenuRequest&, const RegionSelection& = {},
                                            const std::optional<FrozenVectorToolSelection>& = {},
                                            std::stop_token stop = {});
class VectorFillMenuSession {
    Document* document_{};
    const Plane* target_{};
    DocumentData captured_;
    RegionSelection selection_;
    // Retained immutable actual bits/allocated-zero blocks; selection_ keeps
    // original identity. C++ consumers must rebuild for this Session layout.
    RegionSelection immutable_selection_;
    VectorFillMenuRequest request_;
    std::optional<FrozenVectorToolSelection> packet_;
    std::uint64_t generation_{}, selection_generation_{};
    bool terminal_{};
    bool current() const noexcept;
    VectorFillMenuResult reject(const char*, bool stale = false);

public:
    VectorFillMenuSession(Document&, VectorFillMenuRequest);
    VectorFillMenuSession(Document&, VectorFillMenuRequest, FrozenVectorToolSelection);
    VectorFillMenuSession(const VectorFillMenuSession&) = delete;
    VectorFillMenuSession& operator=(const VectorFillMenuSession&) = delete;
    VectorFillMenuResult finish(std::stop_token stop = {});
    void cancel() noexcept;
    bool finished() const noexcept { return terminal_; }
};
VectorFillMenuResult execute_vector_fill_menu(Document&, const VectorFillMenuRequest&, std::stop_token stop = {});
VectorFillMenuResult execute_vector_fill_menu(Document&, const VectorFillMenuRequest&, const FrozenVectorToolSelection&,
                                              std::stop_token stop = {});
}  // namespace retas
