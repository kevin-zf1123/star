#pragma once
#include "retas/archive.hpp"
#include <span>
#include <vector>

namespace retas::studio::media {
// A cel designation is a name within its animation folder. Empty names are
// explicit gaps and never select a neighboring layer by lexical order.
std::vector<std::string> cel_sequence(std::span<const std::uint8_t> mixer,
                                      double fps,int first,int count);
} // namespace retas::studio::media
