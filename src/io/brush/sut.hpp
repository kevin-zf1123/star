#pragma once
#include "retas/studio/process.hpp"
#include "retas/joint_line.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "retas/line_volume.hpp"
#include "retas/stylos_line_push.hpp"
#include <variant>
#include "retas/brush/engine.hpp"

namespace retas::brush::sut {
struct RegisteredTool {
    std::string id,title;
    const studio::ToolRecipe* recipe{};
    studio::ProcessSettings settings;
    std::variant<std::monostate,JointLineSettings,LineSmoothToolSettings,LineVolumeSettings,LinePushSettings> correction;
};
struct Collection {
    Library brushes;
    std::vector<RegisteredTool> tools;
};
Collection read_collection(const std::filesystem::path&,bool multiply_to_normal,double dpi);
// Import the active variants only. Embedded materials stay inside the
// source file and are never extracted to a destination on disk.
Library read(const std::filesystem::path& file, bool multiply_to_normal);
} // namespace retas::brush::sut
