#pragma once
#include "archive.hpp"
#include "registry.hpp"
namespace retas {
struct ToolBinding {
    std::uint32_t tag;
    std::uint8_t key;
};
struct ShortcutProfile {
    std::vector<Accelerator> commands;
    std::vector<ToolBinding> tools;
    Bytes original;
};
std::uint32_t shortcut_command_id(std::string_view name);
std::string_view shortcut_command_name(std::uint32_t id);
ShortcutProfile default_shortcuts();
ShortcutProfile decode_shortcuts(std::span<const std::uint8_t> bytes);
Bytes encode_shortcuts(const ShortcutProfile& profile);
}  // namespace retas
