#pragma once

#include <cstdint>
#include <span>
#include <optional>
#include <vector>
#include <string>
#include <string_view>

namespace retas::android {
void window_presented(int width, int height, bool lock_orientation) noexcept;
void image_target(std::string_view path, float left = 0, float top = 0, float right = 0, float bottom = 0,
                  bool multiple = false, bool folders = false, bool images = true);
void choose_images(int source);
std::optional<std::string> picked_images();
std::uint64_t clipboard_revision();
std::optional<std::string> clipboard_uri();
std::vector<std::int32_t> clipboard_bitmap(std::string_view);
std::string convert(std::string_view bytes, const char* source, const char* target);
void sha256(std::span<const std::uint8_t> input, std::span<std::uint8_t, 32> output);
void choose_csp_folder(bool materials, std::string_view language);
std::optional<std::string> picked_csp_folder();
std::string csp_folder_title(bool materials);
std::optional<std::vector<std::uint8_t>> csp_material(std::string_view root, std::string_view file);
void export_project(std::string_view path, std::string_view success, std::string_view failure);
}  // namespace retas::android
