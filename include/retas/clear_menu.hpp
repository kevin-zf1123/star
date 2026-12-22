#pragma once
#include "document.hpp"
namespace retas {
struct ClearMenuOptions {
    std::optional<std::uint32_t> application_flags;
};
struct ClearMenuResult {
    bool handled{}, performed{}, storage_changed{}, history_recorded{}, cancelled{}, stale{};
    std::size_t raster_items{}, vector_items{};
    std::uint64_t erased_faces{}, erased_lines{};
    Rect document_damage;
    std::string error;
};
// Default LAYP query: marked/visible/operable registry owners, visible children.
// Raster query needs a nonzero selection but does not require child selection.
bool can_clear_menu(const DocumentData&, const RegionSelection&, std::uint32_t application_flags) noexcept;
// Settled66E730: physical owner/child order, actual bitmap carrier, one compound
// history and one indication refresh. The active mode4 child selects the global
// current-child AlphaCopy route. No UI or pointer/device control is performed.
ClearMenuResult execute_clear_menu(Document&, const ClearMenuOptions& = {}, std::stop_token = {});
}  // namespace retas
