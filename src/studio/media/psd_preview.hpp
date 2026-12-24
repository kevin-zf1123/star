#pragma once
#include "retas/document.hpp"
#include "retas/native_preference_host.hpp"

namespace retas::studio::media {
// The source index is zero-based and includes Photoshop's section dividers.
std::string_view psd_blend_key(std::uint8_t mode);
Bytes export_psd(const DocumentData&, NativePreferenceEncoding, std::span<const std::uint8_t> icc = {});
Bytes write_psd(const DocumentData&, std::span<const std::uint8_t> original, NativePreferenceEncoding);
Raster psd_reference(std::span<const std::uint8_t> bytes, std::size_t index);
DocumentData psd_drawing(std::span<const std::uint8_t>, NativePreferenceEncoding, bool& simplified);
}  // namespace retas::studio::media
