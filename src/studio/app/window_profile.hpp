#pragma once
#include <filesystem>
#include <spiderui/placement.hpp>

namespace retas::studio {
spiderui::WindowPlacement read_window_placement(const std::filesystem::path&);
void save_window_placement(const std::filesystem::path&, const spiderui::WindowPlacement&);
int run_desktop(const spiderui::WindowOptions&, spiderui::Callbacks, const std::filesystem::path& profile);
}  // namespace retas::studio
