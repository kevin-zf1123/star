#pragma once
#include "retas/capacity.hpp"
#include "retas/document.hpp"
#include "retas/numeric.hpp"
#include "retas/viewport.hpp"
#include <cmath>

namespace retas::vector_temporary_detail {
// The tools consume a physical distance at the active raw-coordinate DPI.
// Win32 multiplies by a stored reciprocal. The Mac i386 code divides by 25.4.
inline double raw_millimeters(double mm, double raw_dpi, StylosInputPlatform platform) {
    const double scaled = numeric_detail::binary64(mm * raw_dpi);
    return platform == StylosInputPlatform::MacI386 ? numeric_detail::binary64(scaled / 25.4)
                                                    : numeric_detail::binary64(scaled * (1. / 25.4));
}

// Stylos 53D1A0 / 25B050 keeps the bound Temp's DPI and grows its axes independently.
inline CommonElement common(const CommonElement& owner, const BaseInfo& page, const CommonElement* previous = nullptr) {
    CommonElement out;
    out.depth = previous ? previous->depth : 1;
    out.width = std::max(owner.width, previous ? previous->width : page.width());
    out.height = std::max(owner.height, previous ? previous->height : page.height());
    out.resolution = previous ? previous->resolution : page.dpi;
    if (out.width <= 0 || out.height <= 0 || out.width > retas::capacity::extent ||
        out.height > retas::capacity::extent || !std::isfinite(out.resolution) || out.resolution <= 0 ||
        !std::isfinite(owner.resolution) || owner.resolution <= 0 ||
        !std::isfinite(numeric_detail::binary64(out.resolution * 16)))
        throw std::invalid_argument("Invalid drawing Temp geometry");
    const double ratio = numeric_detail::binary64(out.resolution / owner.resolution);
    const auto xy = [&](int v) {
        const double n = std::trunc(numeric_detail::binary64(v * ratio));
        if (!std::isfinite(n) || std::abs(n) > 134217727)
            throw std::invalid_argument(previous ? "Retained Temp origin exceeds bounded domain"
                                                 : "Fresh Temp origin exceeds bounded domain");
        return int(n);
    };
    out.x = xy(owner.x);
    out.y = xy(owner.y);
    return out;
}
inline const CommonElement* attached(const std::shared_ptr<const AttachedTemporaryLayers>& layers) {
    return layers && layers->vector ? &layers->vector->common : nullptr;
}
inline CommonElement common(const Document& doc, const CommonElement& owner) {
    const auto layers = doc.attached_temporary_layers();
    return common(owner, doc.data.base, attached(layers));
}
inline void retag(Layer& temp, const CommonElement& c) {
    temp.common.width = c.width;
    temp.common.height = c.height;
    temp.common.resolution = c.resolution;
    temp.common.x = c.x;
    temp.common.y = c.y;
    for (auto& p : temp.planes)
        p.common.resolution = numeric_detail::binary64(c.resolution * 16);
}
inline void retag(Layer& temp, const CommonElement& owner, const BaseInfo& page) {
    retag(temp, common(owner, page));
}

// Cleared, transient attachment prepared before a gesture publishes any artwork.
std::shared_ptr<const AttachedTemporaryLayers> cleared(const Document&, const CommonElement& geometry, int depth,
                                                       bool clear_raster);
std::shared_ptr<const AttachedTemporaryLayers>
held(const AttachedTemporaryLayers& clear, std::shared_ptr<const Raster> bitmap, const Layer* drawing = nullptr);
inline void publish_if_current(Document& document, const std::shared_ptr<const AttachedTemporaryLayers>& prepared,
                               std::uint64_t generation) noexcept {
    if (document.attached_temporary_generation() == generation)
        document.publish_attached_temporary_layers(prepared);
}
}  // namespace retas::vector_temporary_detail
