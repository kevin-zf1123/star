#pragma once
#include "retas/studio/media.hpp"
namespace retas::studio {
void carry_media_access(const std::filesystem::path& settings, const std::filesystem::path& source,
                        const std::filesystem::path& destination, const MediaTimeline&);
}
