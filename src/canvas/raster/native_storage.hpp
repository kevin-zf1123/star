#pragma once
#include "retas/document.hpp"

namespace retas::storage_detail {
Bytes encode_live_offscreen(const Raster&);
#ifdef RETAS_IOS_PROVIDER
void replace_provider_archive(const std::filesystem::path&, const std::filesystem::path&,
                              const std::function<void()>& validate);
bool write_provider_document(const std::filesystem::path&, std::span<const std::uint8_t>,
                             const std::function<void()>& validate);
#endif
void write_checked(const std::filesystem::path&, std::span<const std::uint8_t>,
                   const std::function<void()>& before_replace);
void write_new_checked(const std::filesystem::path&, std::span<const std::uint8_t>,
                       const std::function<void()>& before_publish);
// Null expected bytes require exclusive creation. Existing files are
// compared again after the replacement file is ready.
void write_matching(const std::filesystem::path&, std::span<const std::uint8_t>, const Bytes* expected,
                    const std::function<void()>& guard = {});
inline void optimize(DocumentData& data) {
    for (auto& layer : data.layers)
        if (!layer.opaque)
            for (auto& plane : layer.planes)
                if (!plane.opaque && plane.raster)
                    if (plane.raster->optimize_storage())
                        plane.pixels_changed = true;
}
}  // namespace retas::storage_detail
