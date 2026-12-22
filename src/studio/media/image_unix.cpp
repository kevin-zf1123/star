#include "image.hpp"
#include "retas/document.hpp"
#include "../project/labels.hpp"
#ifdef STAR_WEBP
#include <webp/decode.h>
#endif
#ifdef STAR_AVIF
#include <avif/avif.h>
#endif
#ifdef STAR_TIFF
#include <tiffio.h>
#endif
#include <algorithm>
#include <climits>
#include <stdexcept>

namespace retas::studio::media {
#ifdef STAR_HEVC
spiderui::Picture read_heif(const fs::path&);
#endif
namespace {
void check(bool ok) {
    if (!ok)
        throw std::runtime_error("reference.invalid");
}
[[maybe_unused]] std::shared_ptr<spiderui::Image> allocate(unsigned w, unsigned h) {
    check(w && h && w <= INT_MAX / 4 && h <= INT_MAX);
    auto out = std::make_shared<spiderui::Image>(w, h);
    out->color_space = 1;
    return out;
}
#ifdef STAR_TIFF
spiderui::Picture tiff(const fs::path& file) {
    auto input = std::unique_ptr<TIFF, decltype(&TIFFClose)>(TIFFOpen(utf8(file).c_str(), "r"), TIFFClose);
    check(bool(input));
    std::uint32_t width{}, height{};
    check(TIFFGetField(input.get(), TIFFTAG_IMAGEWIDTH, &width) &&
          TIFFGetField(input.get(), TIFFTAG_IMAGELENGTH, &height));
    std::uint16_t orientation = ORIENTATION_TOPLEFT;
    TIFFGetFieldDefaulted(input.get(), TIFFTAG_ORIENTATION, &orientation);
    const bool swap = orientation >= ORIENTATION_LEFTTOP && orientation <= ORIENTATION_LEFTBOT;
    auto out = allocate(swap ? height : width, swap ? width : height);
    std::vector<std::uint32_t> pixels(std::size_t(width) * height);
    check(TIFFReadRGBAImageOriented(input.get(), width, height, pixels.data(), ORIENTATION_TOPLEFT, 1));
    // TIFF's RGBA helper returns associated alpha for non-opaque samples.
    // Convert it to the same straight RGBA used by the pen and picker.
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x) {
            auto pixel = pixels[std::size_t(y) * width + x];
            auto dst = out->rgba.data() + 4 * (swap ? std::size_t(x) * height + y : std::size_t(y) * width + x);
            unsigned a = TIFFGetA(pixel);
            auto straight = [&](unsigned v) { return std::uint8_t(a ? std::min(255u, (v * 255 + a / 2) / a) : 0); };
            dst[0] = straight(TIFFGetR(pixel));
            dst[1] = straight(TIFFGetG(pixel));
            dst[2] = straight(TIFFGetB(pixel));
            dst[3] = std::uint8_t(a);
        }
    return out;
}
#endif
#ifdef STAR_AVIF
spiderui::Picture avif(const fs::path& file) {
    std::unique_ptr<avifDecoder, decltype(&avifDecoderDestroy)> decoder(avifDecoderCreate(), avifDecoderDestroy);
    std::unique_ptr<avifImage, decltype(&avifImageDestroy)> frame(avifImageCreateEmpty(), avifImageDestroy);
    check(decoder && frame);
    check(avifDecoderReadFile(decoder.get(), frame.get(), utf8(file).c_str()) == AVIF_RESULT_OK);
    auto out = allocate(frame->width, frame->height);
    avifRGBImage image{};
    avifRGBImageSetDefaults(&image, frame.get());
    image.depth = 8;
    image.format = AVIF_RGB_FORMAT_RGBA;
    image.alphaPremultiplied = AVIF_FALSE;
    image.pixels = out->rgba.data();
    image.rowBytes = 4 * frame->width;
    check(avifImageYUVToRGB(frame.get(), &image) == AVIF_RESULT_OK);
    return out;
}
#endif
}  // namespace
spiderui::Picture system_image(const fs::path& file) {
    auto ext = ascii_lower(utf8(file.extension()));
#ifdef STAR_WEBP
    if (ext == ".webp") {
        auto bytes = read_file(file);
        int w{}, h{};
        check(WebPGetInfo(bytes.data(), bytes.size(), &w, &h));
        auto out = allocate(w, h);
        check(WebPDecodeRGBAInto(bytes.data(), bytes.size(), out->rgba.data(), out->rgba.size(), w * 4) != nullptr);
        return out;
    }
#endif
#ifdef STAR_TIFF
    if (ext == ".tif" || ext == ".tiff")
        return tiff(file);
#endif
#ifdef STAR_AVIF
    if (ext == ".avif")
        return avif(file);
#endif
#ifdef STAR_HEVC
    if (ext == ".heic" || ext == ".heif")
        return read_heif(file);
#endif
    return {};
}
}  // namespace retas::studio::media
