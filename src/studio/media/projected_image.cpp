#include "media/projected_image.hpp"
#include "../../canvas/process.hpp"
#include <cmath>
#include <memory>
#include <stdexcept>

namespace retas::studio::media {
std::array<std::uint8_t, 4> bicubic_pixel(const spiderui::Image& img, double u, double v) {
    if (!(u >= 0 && u < 1 && v >= 0 && v < 1) || !img.width || !img.height)
        return {};
    const double x = u * img.width - .5, y = v * img.height - .5;
    int l = int(std::floor(x)), t = int(std::floor(y));
    const auto& kernel = canvas::cubic_weights();
    const auto& wx = kernel[unsigned((x - l) * canvas::cubic_phases + .5)];
    const auto& wy = kernel[unsigned((y - t) * canvas::cubic_phases + .5)];
    std::array<float, 4> sum{};
    for (int j = 0; j < 4; ++j) {
        if (!wy[j])
            continue;
        const auto row = std::size_t(std::clamp(t + j - 1, 0, int(img.height) - 1)) * img.width;
        for (int i = 0; i < 4; ++i) {
            if (!wx[i])
                continue;
            auto src = img.rgba.data() + 4 * (row + std::clamp(l + i - 1, 0, int(img.width) - 1));
            float w = wx[i] * wy[j] * src[3];
            for (int c = 0; c < 3; ++c)
                sum[c] += src[c] * w;
            sum[3] += w;
        }
    }
    std::array<std::uint8_t, 4> dst{};
    if (sum[3] >= .5f) {
        dst[3] = std::uint8_t(std::min(255.f, sum[3] + .5f));
        for (int i = 0; i < 3; ++i)
            dst[i] = std::uint8_t(std::clamp(sum[i] / sum[3] + .5f, 0.f, 255.f));
    }
    return dst;
}
spiderui::Picture material_texture(const Raster& raster) {
    if (raster.depth != 32 || !raster.can_edit() || raster.width <= 0 || raster.height <= 0 ||
        static_cast<std::uint64_t>(raster.width) * raster.height > 128ull * 1024 * 1024)
        throw std::invalid_argument("transform.invalid");
    auto image = std::make_shared<spiderui::Image>(raster.width, raster.height);
    image->color_space = 1;
    auto* out = image->rgba.data();
    for (int y = 0; y < raster.height; ++y) {
        for (int x = 0; x < raster.width;) {
            const auto row = raster.read_row8(x, y);
            for (int i = 0; i < row.count; ++i) {
                const auto p = row.at(i);
                *out++ = std::uint8_t(p.r >> 8);
                *out++ = std::uint8_t(p.g >> 8);
                *out++ = std::uint8_t(p.b >> 8);
                *out++ = std::uint8_t(p.a >> 8);
            }
            x += row.count;
        }
    }
    return image;
}
std::shared_ptr<const Raster> material_raster(const spiderui::Image& image, double dpi) {
    auto raster = std::make_shared<Raster>(static_cast<int>(image.width), static_cast<int>(image.height), 32, dpi);
    const auto* p = image.rgba.data();
    for (int y = 0; y < raster->height; ++y)
        for (int x = 0; x < raster->width; ++x, p += 4)
            if (p[3])
                raster->set_pixel(x, y, Pixel::rgba8(p[0], p[1], p[2], p[3]));
    return raster;
}
Raster place_material(const spiderui::Image& source, const Homography& placement, const Raster& target) {
    Raster raster(target.width, target.height, target.depth, target.resolution);
    const int width = static_cast<int>(source.width), height = static_cast<int>(source.height);
    ProjectedImage(placement).visit(
        {0, 0, target.width, target.height}, [](int) {},
        [&](int x, int y, double u, double v) {
            const auto sx = u * width - .5, sy = v * height - .5;
            const auto left = static_cast<int>(std::floor(sx)), top = static_cast<int>(std::floor(sy));
            double alpha = 0, color[3]{};
            for (int j = 0; j < 2; ++j) {
                const auto py = std::clamp(top + j, 0, height - 1);
                for (int i = 0; i < 2; ++i) {
                    const auto px = std::clamp(left + i, 0, width - 1);
                    const auto* p = source.rgba.data() + 4 * (std::size_t(py) * width + px);
                    const double weight = (1 - std::abs(sx - (left + i))) * (1 - std::abs(sy - (top + j))) * p[3];
                    alpha += weight;
                    for (int k = 0; k < 3; ++k)
                        color[k] += p[k] * weight;
                }
            }
            if (alpha >= .5) {
                const auto c = [&](int i) { return std::uint8_t(std::lround(color[i] / alpha)); };
                raster.set_pixel(x, y, Pixel::rgba8(c(0), c(1), c(2), std::uint8_t(std::lround(alpha))));
            }
        });
    return raster;
}
void align_film_page(DocumentData& data, const BaseInfo& page) {
    // PNG pixels-per-metre tags round the original DPI. For matching RGB
    // pages keep the pixels, layer coordinates and native resolution ratios.
    const auto prior = data.base.dpi;
    if (!data.dga && prior != page.dpi) {
        for (auto& l : data.layers) {
            if (l.common.resolution == prior)
                l.common.resolution = page.dpi;
            for (auto& p : l.planes) {
                if (p.raster && p.common.resolution == prior && p.raster->resolution == prior) {
                    p.common.resolution = page.dpi;
                    p.raster->resolution = page.dpi;
                }
            }
        }
    }
    data.base = page;
}
DocumentData fit_film(const spiderui::Picture& image, const BaseInfo& page, const std::string& name,
                      NativePreferenceEncoding encoding) {
    if (!image || !image->width || !image->height)
        throw std::invalid_argument("film.invalidDrop");
    auto out = make_document(page.width(), page.height(), 32, page.dpi);
    out.base = page;
    auto& layer = out.layers.front();
    try {
        auto encoded = encode_native_preference_text(name, encoding);
        if (!encoded.empty() && encoded.size() <= 255)
            layer.common.name = std::move(encoded);
    } catch (const std::exception&) {
        // The CLIP cel name remains Unicode even on a legacy code page.
    }
    const auto scale = std::min({1., double(page.width()) / image->width, double(page.height()) / image->height});
    const double w = image->width * scale, h = image->height * scale;
    auto place = Homography::translate(std::floor((page.width() - w) * .5), std::floor((page.height() - h) * .5)) *
                 Homography::scale(w, h);
    auto& plane = layer.planes.front();
    plane.raster = place_material(*image, place, *plane.raster);
    plane.pixels_changed = true;
    return out;
}
}  // namespace retas::studio::media
