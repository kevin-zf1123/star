#include "decoder.hpp"
#include "../paths.hpp"
#define MA_NO_DEVICE_IO
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
#include <algorithm>
#include <stdexcept>

namespace retas::studio::media {
namespace {
class AudioFile final : public Decoder {
    ma_decoder reader{};
    ma_uint64 frames{}, current{};

public:
    explicit AudioFile(const fs::path& path) {
        auto config = ma_decoder_config_init(ma_format_f32, channels, rate);
        if (ma_decoder_init_file(utf8(path).c_str(), &config, &reader) != MA_SUCCESS)
            throw std::runtime_error("media.decode");
        if (ma_decoder_get_length_in_pcm_frames(&reader, &frames) != MA_SUCCESS || !frames ||
            ma_decoder_seek_to_pcm_frame(&reader, 0) != MA_SUCCESS) {
            ma_decoder_uninit(&reader);
            throw std::runtime_error("media.invalid");
        }
    }
    ~AudioFile() override { ma_decoder_uninit(&reader); }
    MediaInfo info() const override { return {double(frames) / rate, 0, 0, true}; }
    spiderui::Picture video(double) override { return {}; }
    void audio(std::int64_t first, std::span<float> out) override {
        std::ranges::fill(out, 0.f);
        if (first < 0 || std::uint64_t(first) >= frames || out.size() < channels)
            return;
        if (current != ma_uint64(first) && ma_decoder_seek_to_pcm_frame(&reader, ma_uint64(first)) != MA_SUCCESS)
            throw std::runtime_error("media.decode");
        ma_uint64 got{};
        auto result = ma_decoder_read_pcm_frames(&reader, out.data(), out.size() / channels, &got);
        if (result != MA_SUCCESS && result != MA_AT_END)
            throw std::runtime_error("media.decode");
        current = ma_uint64(first) + got;
    }
};
}  // namespace
std::unique_ptr<Decoder> audio_file(const fs::path& path) {
    return std::make_unique<AudioFile>(path);
}
}  // namespace retas::studio::media
