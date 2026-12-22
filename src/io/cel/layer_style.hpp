#pragma once
#include "retas/document.hpp"
namespace retas::studio {
Bytes encode_appearance(const DocumentData&, bool live = false);
void apply_appearance(DocumentData&, std::span<const std::uint8_t>);
}  // namespace retas::studio
