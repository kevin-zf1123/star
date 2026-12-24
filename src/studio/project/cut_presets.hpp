#pragma once
#include "retas/studio/project.hpp"

namespace retas::studio::cut_presets {
struct Preset {
    std::string title;
    CutSpec spec;
    unsigned format{1};
};
CutStructure standard(unsigned tracks);
void normalize(CutStructure&);
Preset from_clip(const std::filesystem::path&, NativePreferenceEncoding);
ImportedAnimation instantiate(const CutSpec&);
Bytes encode(const Preset&);
Preset decode(std::span<const std::uint8_t>);
Preset read(const std::filesystem::path&);
void write(const std::filesystem::path&, const Preset&);
std::vector<std::filesystem::path> list(const std::filesystem::path& settings);
std::filesystem::path location(const std::filesystem::path& settings, std::string_view name);
}  // namespace retas::studio::cut_presets
