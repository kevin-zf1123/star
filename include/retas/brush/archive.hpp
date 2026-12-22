#pragma once
#include "engine.hpp"
namespace retas::brush {
Library read_library(const std::filesystem::path&);
// Older profile overrides inherit only missing parameters from a bundled
// preset with the same stable ID. Drawing attachments stay self-contained.
Library read_overrides(const std::filesystem::path&, std::span<const Preset> factory);
void save_library(const std::filesystem::path&, const Library&);
// A portable, optional Studio attachment. The DGA or CEL is a complete
// compatible image and never depends on the private preset library.
Bytes encode_ink(const DocumentData&, bool include_empty = false);
bool attach_ink(DocumentData&, std::span<const std::uint8_t>);
std::filesystem::path ink_path(const std::filesystem::path&);
}  // namespace retas::brush
