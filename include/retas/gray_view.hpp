#pragma once
#include "document.hpp"
namespace retas {
struct GrayViewQuery {
    // Native query values:1 enabled,5 enabled/checked,2 disabled.
    int state{2};
    std::uint32_t token{};
    std::optional<std::size_t> layer, plane;
};
// First exact11001000 owner, then first11110001/12100001 companions.
// Uses that owner's current plane, independent of document.current_layer.
GrayViewQuery query_gray_view(const DocumentData&) noexcept;
}  // namespace retas
