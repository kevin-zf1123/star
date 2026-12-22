#include "exposure_gpu.hpp"
#include "exposure_groups.hpp"
#include "ipc.hpp"
#include "retas/stylos_pixel.hpp"
#include "../../vector/vector_byte_sink.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <optional>
#include <stdexcept>
#include <utility>
#ifdef STAR_GPU_EXPOSURE
#include "compute_buffers.hpp"
#endif

namespace retas::studio {
namespace {
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Playback canceled");
}
Thumbnail serial(std::span<const ExposureLayer> layers, int width, int height, ThumbnailRequest limit,
                 std::stop_token stop) {
    std::vector<PreviewPixel> out(std::size_t(width) * height);
    if (!layers.empty() && layers.front().track) {
        exposure_groups::mix(out, {0, 0, width, height}, layers, stop);
    } else
        for (const auto& layer : layers) {
            for (int y = 0; y < layer.height; ++y) {
                poll(stop);
                for (int x = 0; x < layer.width; ++x) {
                    const auto& s = layer.pixels[std::size_t(y) * layer.width + x];
                    if (!s.a)
                        continue;
                    auto& d = out[std::size_t(y) * width + x];
                    if (d.a == 255)
                        continue;
                    const auto straight = vector_render_detail::byte_sink::straight(Pixel::rgba8(s.r, s.g, s.b, s.a));
                    d = stylos260::behind(d, PreviewPixel{std::uint8_t(straight.r >> 8), std::uint8_t(straight.g >> 8),
                                                          std::uint8_t(straight.b >> 8), s.a});
                }
            }
        }
    poll(stop);
    return ipc::reduce({reinterpret_cast<const std::uint8_t*>(out.data()), out.size() * sizeof(PreviewPixel)}, width,
                       height, {}, limit);
}
#ifdef STAR_GPU_EXPOSURE
#include "star_exposure.hpp"
using namespace compute;
#endif
}  // namespace

#ifdef STAR_GPU_EXPOSURE
struct ExposureMixer::Gpu {
    Device owner = create_device();
    SDL_GPUDevice* device = owner.get();
    Pipeline pipeline;
    Buffer straight;
    Pair source, destination;
    Gpu() {
        pipeline = kernel(device, shader_code, sizeof(shader_code), 2);
        // Preserve the legacy reciprocal rounding at all 65,536 byte pairs.
        // Neither a shader float division nor integer division is equivalent.
        Pair lut;
        lut.reserve(device, 256 * 256 * sizeof(Uint32), true);
        {
            Mapped map(device, lut);
            for (unsigned a = 0; a < 256; ++a)
                for (unsigned c = 0; c < 256; ++c)
                    map.data[a * 256 + c] = vector_render_detail::byte_sink::straight(Pixel::rgba8(c, c, c, a)).r >> 8;
        }
        Command cmd(device);
        lut.copy(cmd, lut.capacity, true);
        cmd.submit();
        straight = std::move(lut.buffer);
    }
    Thumbnail run(std::span<const ExposureLayer> layers, int width, int height, ThumbnailRequest limit,
                  std::stop_token stop) {
        auto [tw, th] = ipc::reduced_size(width, height, limit);
        const auto w = std::size_t(width), h = std::size_t(height);
        const auto count = ((w + tw - 1) / tw) * ((h + th - 1) / th);
        // The Shader uses uint for source addresses, box sums and unpremultiplication.
        const bool grouped = !layers.empty() && layers.front().track.has_value();
        const std::size_t stride = grouped ? 6 : 4;
        if (std::endian::native != std::endian::little || w * tw > UINT32_MAX || h * th > UINT32_MAX ||
            count > UINT32_MAX / (255 * 256) || layers.size() > UINT32_MAX / (stride * 4))
            throw std::length_error("Exposure needs the full-width CPU accumulator");
        Thumbnail result{tw, th, Bytes(std::size_t(tw) * th * 4)};
        // Stream in rows of the drawing's existing 256-pixel tile grid.
        // Output row boundaries are exact, including non-integral reductions.
        const int step = std::max(1, int(std::size_t(Raster::tile_side) * th / h));
        for (int top = 0; top < th; top += step) {
            poll(stop);
            const auto rows = std::min(step, th - top);
            const auto first = top * h / th, last = (top + rows) * h / th;
            std::size_t words = layers.size() * stride;
            auto elements = [&](const auto& l) {
                return (std::min(last, std::size_t(l.height)) - std::min(first, std::size_t(l.height))) * l.width;
            };
            for (auto& layer : layers) {
                if (elements(layer) > UINT32_MAX / 4 - words)
                    throw std::length_error("Exposure transfer overflow");
                words += elements(layer);
            }
            const auto output = std::size_t(rows) * tw * 4;
            source.reserve(device, words * 4, true);
            destination.reserve(device, output, false);
            {
                Mapped mapped(device, source);
                std::size_t offset = layers.size() * stride;
                auto* p = mapped.data;
                for (const auto& layer : layers) {
                    const auto n = elements(layer);
                    *p++ = Uint32(layer.width);
                    *p++ = Uint32(layer.height);
                    *p++ = Uint32(offset);
                    *p++ = Uint32(first);
                    if (layer.track) {
                        const auto& style = *layer.track;
                        *p++ = style.opacity | (Uint32(style.mode) << 8) |
                               (Uint32(style.bank == ScoreBank::Primary) << 16);
                        *p++ = style.tint;
                    }
                    if (n)
                        std::memcpy(mapped.data + offset, layer.pixels.data() + first * layer.width, n * 4);
                    offset += n;
                }
            }
            Command cmd(device);
            source.copy(cmd, Uint32(words * 4), true);
            const std::array<Uint32, 8> settings{Uint32(width),
                                                 Uint32(height),
                                                 Uint32(tw),
                                                 Uint32(th),
                                                 Uint32(top),
                                                 Uint32(rows),
                                                 Uint32(layers.size()),
                                                 Uint32(limit.transparent) | (Uint32(grouped) << 1)};
            SDL_PushGPUComputeUniformData(cmd.cmd, 0, settings.data(), sizeof(settings));
            SDL_GPUStorageBufferReadWriteBinding dst{};
            dst.buffer = destination.buffer.get();
            auto* pass = check(SDL_BeginGPUComputePass(cmd.cmd, nullptr, 0, &dst, 1));
            SDL_BindGPUComputePipeline(pass, pipeline.get());
            SDL_GPUBuffer* inputs[]{straight.get(), source.buffer.get()};
            SDL_BindGPUComputeStorageBuffers(pass, 0, inputs, 2);
            SDL_DispatchGPUCompute(pass, (tw + 7) / 8, (rows + 7) / 8, 1);
            SDL_EndGPUComputePass(pass);
            destination.copy(cmd, Uint32(output), false);
            cmd.submit();
            Mapped read(device, destination);
            std::memcpy(result.rgba.data() + std::size_t(top) * tw * 4, read.data, output);
        }
        return result;
    }
};
bool ExposureMixer::available() {
    return true;
}
#else
struct ExposureMixer::Gpu {};
bool ExposureMixer::available() {
    return false;
}
#endif
ExposureMixer::ExposureMixer(bool enable) : enable_(enable) {
}
ExposureMixer::~ExposureMixer() = default;
Thumbnail ExposureMixer::mix(std::span<const ExposureLayer> layers, int width, int height, ThumbnailRequest limit,
                             std::stop_token stop) {
    poll(stop);
    if (width <= 0 || height <= 0 || std::size_t(width) * height > capacity::bytes / sizeof(PreviewPixel))
        throw std::invalid_argument("Invalid exposure dimensions");
    for (auto& layer : layers)
        if (layer.width <= 0 || layer.height <= 0 || layer.width > width || layer.height > height ||
            layer.pixels.size() != std::size_t(layer.width) * layer.height ||
            layer.track.has_value() != layers.front().track.has_value() ||
            (layer.track && (layer.track->opacity > 100 || layer.track->mode > PreviewReferenceMode::Halftone)))
            throw std::invalid_argument("Invalid exposure input");
    last_gpu_ = false;
#ifdef STAR_GPU_EXPOSURE
    if (enable_ && !layers.empty()) {
        try {
            if (!device_)
                device_ = std::make_unique<Gpu>();
            auto image = device_->run(layers, width, height, limit, stop);
            last_gpu_ = true;
            return image;
        } catch (const std::exception& error) {
            poll(stop);
            error_ = error.what();
            device_.reset();
            enable_ = false;
        }
    }
#endif
    return serial(layers, width, height, limit, stop);
}
}  // namespace retas::studio
