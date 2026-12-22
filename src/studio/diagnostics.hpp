#pragma once
#include <filesystem>
#include <string_view>

namespace retas::studio::diagnostics {
// Opt-in local startup trace. Call sites supply fixed stage names only.
// No document bytes, hardware IDs, user paths, input or network information.
void begin(const std::filesystem::path& file);
bool enabled() noexcept;
void note(std::string_view stage) noexcept;
void failure(const std::exception&) noexcept;
void finish() noexcept;
}  // namespace retas::studio::diagnostics
