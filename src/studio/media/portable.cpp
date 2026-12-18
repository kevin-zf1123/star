#include "decoder.hpp"
#include "isom.hpp"
#include "yuv.hpp"
#include "retas/score_sound.hpp"
#include "../paths.hpp"
#include "../project/labels.hpp"
#include <SDL3/SDL_audio.h>
#ifdef STAR_OPENH264
#include <wels/codec_api.h>
#endif
#ifdef STAR_FDK_AAC
#include <fdk-aac/aacdecoder_lib.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <limits>
#include <stdexcept>
namespace retas::studio::media {
#ifdef STAR_MINIAUDIO
std::unique_ptr<Decoder> audio_file(const fs::path&);
#endif
namespace {
using iso::require;
using iso::supported;
using Frame = std::array<float, 2>;
class Wave final : public Decoder {
    MediaInfo info_{};
    iso::File data_;
    ScoreSoundMetadata format_;

public:
    explicit Wave(const fs::path& path) : data_(path), format_(read_score_sound_metadata(path)) {
        info_.audio = true;
        info_.seconds = format_.duration_seconds;
    }
    MediaInfo info() const override { return info_; }
    spiderui::Picture video(double) override { return {}; }
    void audio(std::int64_t first, std::span<float> out) override {
        std::ranges::fill(out, 0.f);
        auto& spec = format_;
        if (out.empty() || first < 0 || double(first) / rate >= info_.seconds)
            return;
        const auto stride = spec.channels * spec.bits_per_sample / 8;
        const auto scale = spec.sample_rate / rate;
        const auto start = std::uint64_t(std::floor(double(first) * scale));
        const auto end = std::uint64_t(
            std::min(double(spec.sample_frames), std::ceil((double(first) + out.size() / 2) * scale) + 1));
        if (start >= end)
            return;
        auto raw = data_.read({spec.data_offset + start * stride, (end - start) * stride});
        auto load = [&](std::uint64_t index, std::size_t channel) -> float {
            if (index >= end)
                return 0;
            auto pos = std::size_t((index - start) * stride + channel * (spec.bits_per_sample / 8));
            const auto a = raw.at(pos);
            const bool be = spec.format == ScoreSoundFormat::Aiff;
            if (spec.bits_per_sample == 8)
                return (be ? int(std::bit_cast<std::int8_t>(a)) : int(a) - 128) / 128.f;
            auto b = raw.at(pos + 1);
            return std::bit_cast<std::int16_t>(std::uint16_t(be ? (a << 8) | b : a | (b << 8))) / 32768.f;
        };
        for (std::size_t i = 0; i < out.size() / 2; ++i) {
            const double relative = (double(first) + i) * scale;
            auto ix = std::uint64_t(relative);
            if (ix >= spec.sample_frames)
                break;
            for (unsigned c = 0; c < 2; ++c) {
                auto j = c % spec.channels;
                out[2 * i + c] = std::lerp(load(ix, j), load(ix + 1, j), float(relative - ix));
            }
        }
    }
};
// SDL also accepts WAV variants outside the narrow legacy sheet profile.
class OtherWave final : public Decoder {
    std::vector<float> pcm_;

public:
    explicit OtherWave(const fs::path& path) {
        std::uint8_t* samples = nullptr;
        std::uint32_t size{};
        SDL_AudioSpec from{}, to{SDL_AUDIO_F32, channels, rate};
        auto ok = SDL_LoadWAV(utf8(path).c_str(), &from, &samples, &size);
        std::unique_ptr<void, decltype(&SDL_free)> bytes(samples, SDL_free);
        supported(ok && size && size <= std::numeric_limits<int>::max());
        std::uint8_t* result = nullptr;
        int count = 0;
        ok = SDL_ConvertAudioSamples(&from, samples, int(size), &to, &result, &count);
        std::unique_ptr<void, decltype(&SDL_free)> decoded(result, SDL_free);
        supported(ok && count > 0 && count % (2 * sizeof(float)) == 0);
        auto* first = reinterpret_cast<const float*>(result);
        pcm_.assign(first, first + count / sizeof(float));
    }
    MediaInfo info() const override { return {double(pcm_.size() / 2) / rate, 0, 0, true}; }
    spiderui::Picture video(double) override { return {}; }
    void audio(std::int64_t first, std::span<float> out) override {
        std::ranges::fill(out, 0.f);
        if (first < 0 || std::uint64_t(first) >= pcm_.size() / 2)
            return;
        std::size_t index = 2 * std::size_t(first);
        std::copy_n(pcm_.data() + index, std::min(pcm_.size() - index, out.size()), out.data());
    }
};
#ifdef STAR_OPENH264
struct ReleaseVideo {
    void operator()(ISVCDecoder* reader) const {
        reader->Uninitialize();
        WelsDestroyDecoder(reader);
    }
};
class Avc {
    std::unique_ptr<ISVCDecoder, ReleaseVideo> reader;
    std::size_t next{}, last{}, start{};
    std::map<std::size_t, spiderui::Picture> ready;
    spiderui::Picture recent;
    Bytes annex;
    void start_at(std::size_t key) {
        reader.reset();
        ISVCDecoder* raw = nullptr;
        supported(!WelsCreateDecoder(&raw) && raw);
        reader.reset(raw);
        SDecodingParam options{};
        options.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
        options.eEcActiveIdc = ERROR_CON_DISABLE;
        supported(reader->Initialize(&options) == 0);
        start = next = key;
        ready.clear();
        recent.reset();
    }
    static spiderui::Picture image(const iso::Track& track, const SSysMEMBuffer& frame, unsigned char* planes[]) {
        supported(planes[0] && planes[1] && planes[2] && frame.iFormat == videoFormatI420);
        supported(frame.iWidth > 0 && frame.iHeight > 0 && unsigned(frame.iWidth) == track.width &&
                  unsigned(frame.iHeight) == track.height && frame.iStride[0] >= frame.iWidth &&
                  frame.iStride[1] >= (frame.iWidth + 1) / 2);
        return iso::yuv420(track, planes, frame.iStride[0], frame.iStride[1]);
    }

public:
    spiderui::Picture read(iso::File& file, const iso::Track& track, double seconds) {
        if (!std::isfinite(seconds) || seconds < track.begin || seconds >= track.begin + track.seconds)
            return {};
        const auto wanted = track.locate(seconds);
        if (recent && last == wanted)
            return recent;
        const auto& sample = track.samples[wanted];
        std::erase_if(ready, [&](auto& picture) { return track.samples[picture.first].pts < sample.pts; });
        if (auto f = ready.extract(wanted); !f.empty()) {
            last = wanted;
            recent = std::move(f.mapped());
            return recent;
        }
        if (!reader || !recent || sample.pts <= track.samples[last].pts || sample.key > next)
            start_at(sample.key);
        for (;;) {
            SBufferInfo output{};
            unsigned char* planes[3]{};
            DECODING_STATE result;
            if (next < track.samples.size()) {
                const auto& s = track.samples[next];
                annex.clear();
                if (next == start)
                    annex = track.config;
                iso::annex_b(annex, file.read(s.data), track.length_size);
                require(annex.size() <= std::numeric_limits<int>::max());
                output.uiInBsTimeStamp = next + 1;
                result = reader->DecodeFrameNoDelay(annex.data(), int(annex.size()), planes, &output);
                ++next;
            } else {
                int end = 1;
                reader->SetOption(DECODER_OPTION_END_OF_STREAM, &end);
                result = reader->FlushFrame(planes, &output);
                if (!output.iBufferStatus)
                    break;
            }
            supported(result == dsErrorFree || result == dsFramePending);
            if (output.iBufferStatus != 1)
                continue;
            require(output.uiOutYuvTimeStamp && output.uiOutYuvTimeStamp <= track.samples.size());
            const auto i = std::size_t(output.uiOutYuvTimeStamp - 1);
            if (i == wanted) {
                last = i;
                recent = image(track, output.UsrData.sSystemBuffer, planes);
                return recent;
            }
            // A decoder may release a reference picture before the B-frames
            // it predicts. Keep that picture until its composition time.
            if (track.samples[i].pts > sample.pts)
                ready.emplace(i, image(track, output.UsrData.sSystemBuffer, planes));
            if (track.samples[i].key > sample.key)
                break;
        }
        throw std::runtime_error("media.decode");
    }
};
#endif
#ifdef STAR_FDK_AAC
class Aac {
    using Handle = std::unique_ptr<std::remove_pointer_t<HANDLE_AACDECODER>, decltype(&aacDecoder_Close)>;
    Handle reader{nullptr, aacDecoder_Close};
    std::size_t next{};
    std::int64_t base{};
    int frequency{};
    std::vector<Frame> pcm;
    void reset(const iso::Track& track, std::size_t offset) {
        reader.reset(aacDecoder_Open(TT_MP4_RAW, 1));
        supported(bool(reader));
        auto config = track.config;
        UCHAR* data = config.data();
        require(config.size() <= UINT_MAX);
        UINT size = UINT(config.size());
        supported(aacDecoder_ConfigRaw(reader.get(), &data, &size) == AAC_DEC_OK);
        supported(aacDecoder_SetParam(reader.get(), AAC_PCM_MAX_OUTPUT_CHANNELS, 2) == AAC_DEC_OK);
        next = offset;
        pcm.clear();
        frequency = 0;
    }
    bool append(iso::File& file, const iso::Track& track) {
        if (next >= track.samples.size())
            return false;
        auto packet = file.read(track.samples[next].data);
        UCHAR* src = packet.data();
        UINT length = UINT(packet.size()), valid = length;
        supported(aacDecoder_Fill(reader.get(), &src, &length, &valid) == AAC_DEC_OK && !valid);
        std::array<INT_PCM, 2 * 2048> decoded;
        supported(aacDecoder_DecodeFrame(reader.get(), decoded.data(), int(decoded.size()), 0) == AAC_DEC_OK);
        const auto* meta = aacDecoder_GetStreamInfo(reader.get());
        supported(meta && meta->frameSize > 0 && meta->frameSize <= 2048 && meta->sampleRate > 0 &&
                  (meta->numChannels == 1 || meta->numChannels == 2));
        if (!frequency) {
            frequency = meta->sampleRate;
            const auto pos = track.time(next) * frequency;
            require(std::abs(pos) < double(INT64_MAX));
            base = std::llround(pos) - meta->outputDelay;
        }
        supported(frequency == meta->sampleRate);
        for (int j = 0; j < meta->frameSize; ++j) {
            auto* f = decoded.data() + j * meta->numChannels;
            pcm.push_back({f[0] / 32768.f, f[meta->numChannels - 1] / 32768.f});
        }
        ++next;
        return true;
    }

public:
    void read(iso::File& file, const iso::Track& t, std::int64_t first, std::span<float> out) {
        if (out.empty() || first < 0 || double(first) / rate >= t.begin + t.seconds)
            return;
        const auto a = std::max(t.begin, double(first) / rate),
                   b = std::min(t.begin + t.seconds, (double(first) + out.size() / 2) / rate);
        if (b <= a)
            return;
        if (!reader || a * frequency < base || a * frequency > base + std::int64_t(pcm.size())) {
            auto sample = t.locate(a);
            // Rebuild the filterbank from the previous access unit. Include
            // the complete track priming interval when the file declares one.
            const auto overlap = std::max<double>(double(t.samples[sample].duration), double(t.skip)) / t.timescale;
            auto preroll = t.locate(std::max(t.begin, a - overlap));
            reset(t, std::min(preroll, sample ? sample - 1 : 0));
            supported(append(file, t));
        }
        const auto required = std::int64_t(std::ceil(b * frequency)) + 1;
        while (base + std::int64_t(pcm.size()) < required && append(file, t)) {
        }
        const auto get = [&](std::int64_t index, int c) {
            return index < base || std::uint64_t(index - base) >= pcm.size() ? 0.f
                                                                             : pcm[std::size_t(index - base)][c];
        };
        for (std::size_t i = 0; i < out.size() / 2; ++i) {
            const auto time = (double(first) + i) / rate;
            if (time < t.begin || time >= t.begin + t.seconds)
                continue;
            const auto pos = time * frequency;
            const auto index = std::int64_t(std::floor(pos));
            for (int c = 0; c < 2; ++c)
                out[i * 2 + c] = std::lerp(get(index, c), get(index + 1, c), float(pos - index));
        }
        const auto keep = std::int64_t(std::floor(b * frequency)) - 1;
        if (keep > base) {
            auto drop = std::min<std::size_t>(pcm.size(), std::size_t(keep - base));
            pcm.erase(pcm.begin(), pcm.begin() + drop);
            base += drop;
        }
    }
};
#endif
class IsoDecoder final : public Decoder {
    iso::File file_;
    iso::Movie movie_;
    MediaInfo info_{};
#ifdef STAR_OPENH264
    Avc avc_;
#endif
#ifdef STAR_FDK_AAC
    Aac aac_;
#endif
public:
    explicit IsoDecoder(const fs::path& path) : file_(path), movie_(file_) {
        info_.seconds = movie_.duration;
        auto& t = movie_.video;
        info_.width = t.width;
        info_.height = t.height;
        if (t.rotation == 90 || t.rotation == 270)
            std::swap(info_.width, info_.height);
        info_.audio = !movie_.audio.samples.empty();
#ifndef STAR_OPENH264
        if (info_.video())
            throw std::runtime_error("media.h264_missing");
#endif
#ifndef STAR_FDK_AAC
        if (info_.audio)
            throw std::runtime_error("media.aac_missing");
#endif
    }
    MediaInfo info() const override { return info_; }
    spiderui::Picture video(double seconds) override {
#ifdef STAR_OPENH264
        if (info_.video())
            return avc_.read(file_, movie_.video, seconds);
#endif
        return {};
    }
    void audio(std::int64_t first, std::span<float> out) override {
        std::ranges::fill(out, 0.f);
#ifdef STAR_FDK_AAC
        if (info_.audio)
            aac_.read(file_, movie_.audio, first, out);
#endif
    }
};
} // namespace
std::unique_ptr<Decoder> open(const fs::path& path) {
    if (!fs::is_regular_file(path))
        throw std::runtime_error("media.missing");
    const auto ext = ascii_lower(utf8(path.extension()));
    try {
        if (ext == ".wav" || ext == ".wave" || ext == ".aif" || ext == ".aiff") {
            try {
                return std::make_unique<Wave>(path);
            } catch (const std::exception&) {
                if (ext == ".wav" || ext == ".wave")
                    return std::make_unique<OtherWave>(path);
                throw;
            }
        }
#ifdef STAR_MINIAUDIO
        if (ext == ".mp3" || ext == ".flac")
            return audio_file(path);
#endif
        if (ext == ".mp4" || ext == ".mov" || ext == ".m4v" || ext == ".m4a")
            return std::make_unique<IsoDecoder>(path);
        throw std::runtime_error("media.decode");
    } catch (const FormatError&) {
        throw std::runtime_error("media.invalid");
    }
}
} // namespace retas::studio::media
