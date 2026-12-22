#include "retas/score_sound_playback.hpp"
#ifdef RETAS_HAS_SDL_AUDIO
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_timer.h>
#include <thread>

namespace retas {
namespace {
struct Device {
    SDL_AudioStream* stream{};
    std::thread::id owner{std::this_thread::get_id()};

    ~Device() { close(); }
    void check() const {
        if (owner != std::this_thread::get_id())
            throw std::logic_error("Score sound output changed event thread");
    }
    void close() noexcept {
        if (!stream)
            return;
        SDL_DestroyAudioStream(stream);
        stream = nullptr;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    [[noreturn]] void failed() {
        auto message = std::string("Score audio output failed: ") + SDL_GetError();
        close();
        throw std::runtime_error(message);
    }
    bool playing() {
        check();
        if (!stream)
            return false;
        const int pending = SDL_GetAudioStreamQueued(stream);
        const int buffered = SDL_GetAudioStreamAvailable(stream);
        if (pending < 0 || buffered < 0)
            failed();
        if (pending || buffered)
            return true;
        close();
        return false;
    }
    void stop() {
        check();
        close();
    }
    void start(std::shared_ptr<const ScoreSoundPcm> source) {
        check();
        close();
        if (!source || !source->fixed_rate || (source->channels != 1 && source->channels != 2) ||
            (source->bits_per_sample != 8 && source->bits_per_sample != 16) || source->bytes.empty() ||
            source->bytes.size() > score_sound_max_file_bytes || source->bytes.size() > INT_MAX ||
            source->bytes.size() % (source->channels * (source->bits_per_sample / 8)))
            throw std::invalid_argument("Invalid Score audio device PCM");
        // SDL converts integer input rates to the device format. The file
        // rate is 16.16, so quantize fractional rates only through our PCM adapter.
        if (source->fixed_rate & 65535)
            source = std::make_shared<const ScoreSoundPcm>(resample_score_sound_pcm(*source, 48000));
        if (source->bytes.size() > INT_MAX)
            throw std::length_error("Score audio stream is too long");
        SDL_AudioSpec format{};
        format.format = source->bits_per_sample == 8 ? SDL_AUDIO_U8 : SDL_AUDIO_S16LE;
        format.channels = source->channels;
        format.freq = int(source->fixed_rate >> 16);
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
            failed();
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, nullptr, nullptr);
        if (!stream) {
            const auto reason = std::string("Cannot open Score audio device: ") + SDL_GetError();
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            throw std::runtime_error(reason);
        }
        if (!SDL_PutAudioStreamData(stream, source->bytes.data(), int(source->bytes.size())) ||
            !SDL_FlushAudioStream(stream) || !SDL_ResumeAudioStreamDevice(stream))
            failed();
    }
};
}  // namespace
bool score_sound_device_available() noexcept {
    return true;
}
ScoreSoundOutput make_score_sound_device_output() {
    auto state = std::make_shared<Device>();
    return {[state](auto clip) { state->start(std::move(clip)); }, [state] { return state->playing(); },
            [state] { state->stop(); }};
}
void play_score_sound_device(std::shared_ptr<const ScoreSoundPcm> pcm, std::stop_token stop) {
    if (!pcm || pcm->bytes.empty())
        return;
    if (stop.stop_requested())
        throw std::runtime_error("Score audio output cancelled");
    auto output = make_score_sound_device_output();
    struct Finish {
        ScoreSoundOutput& output;
        ~Finish() {
            try {
                output.stop();
            } catch (...) {
            }
        }
    } finish{output};
    output.start(std::move(pcm));
    while (output.is_playing()) {
        if (stop.stop_requested())
            throw std::runtime_error("Score audio output cancelled");
        SDL_Delay(5);
    }
}
}  // namespace retas
#else
namespace retas {
bool score_sound_device_available() noexcept {
    return false;
}
ScoreSoundOutput make_score_sound_device_output() {
    return {[](auto) { throw std::runtime_error("Score audio device support was not built"); }, [] { return false; },
            [] {}};
}
void play_score_sound_device(std::shared_ptr<const ScoreSoundPcm>, std::stop_token) {
    throw std::runtime_error("Score audio device support was not built");
}
}  // namespace retas
#endif
