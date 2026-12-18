#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace retas::android {
std::string convert(std::string_view bytes, const char* source, const char* target);
void sha256(std::span<const std::uint8_t> input, std::span<std::uint8_t, 32> output);
void export_project(std::string_view path, std::string_view success, std::string_view failure);
}  // namespace retas::android
