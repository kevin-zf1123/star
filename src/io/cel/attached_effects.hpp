#pragma once
#include "retas/document.hpp"

namespace retas::fx {
bool attached(const DocumentData&) noexcept;
bool visible(const DocumentData&) noexcept;
Bytes encode_layers(const DocumentData&);
void read_layers(DocumentData&, std::span<const std::uint8_t>);
void read_trailer(DocumentData&);
void write_trailer(Writer&, const DocumentData&);
}  // namespace retas::fx
