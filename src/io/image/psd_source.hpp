#pragma once
#include "retas/geometry.hpp"
#include "retas/image_codecs.hpp"
#include <optional>
#include <string_view>
#include <vector>

namespace retas::psd_detail {
// Channel spans borrow the file buffer. A group preview parses the layer
// records once and decompresses only the children it actually displays.
using View = std::span<const std::uint8_t>;
struct Channel {
    int id;
    std::uint64_t size;
    View data;
};
struct Mask {
    Rect bounds;
    unsigned outside{}, flags{}, density{255};
};
struct LayerRecord {
    PsdLayerInfo info;
    std::vector<Channel> channels;
    std::string_view mode;
    bool clipped{}, rendered_effects{}, lock_alpha{};
    std::optional<Mask> mask;
};
struct Psd {
    int width{}, height{};
    unsigned channels{}, bits{};
    double dpi{144};
    bool large{}, gray{};
    std::vector<LayerRecord> layers;
    View composite;
    Raster blank() const { return Raster(width, height, static_cast<int>(bits) * 4, dpi); }
};
Psd read(View);
// Previews use the page. Editable layers may also retain pixels beyond its edges.
Raster layer(const Psd&, std::size_t index, Rect surface = {});
std::optional<Raster> mask(const Psd&, const LayerRecord&);
}  // namespace retas::psd_detail
