#pragma once
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace retas::cli_detail {
bool color_operation(std::string_view);
int color_process(const std::filesystem::path& input, const std::filesystem::path& output, std::string_view operation,
                  std::span<const std::string> arguments);
}  // namespace retas::cli_detail
