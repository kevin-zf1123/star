#pragma once

#include <string_view>

namespace retas {
struct DocumentData;
struct ShortcutProfile;

// Returns a static mnemonic, including any trailing space, or an empty view
// for an unbound key. Repeating a single tool is handled by its UI provider.
std::string_view next_tool_shortcut(const ShortcutProfile& profile, char16_t key, std::string_view current,
                                    const DocumentData* document);
}  // namespace retas
