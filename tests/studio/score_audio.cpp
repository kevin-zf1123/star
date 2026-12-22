#include "retas/score_sound_playback.hpp"
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
void check(bool ok, const char* what) {
    if (!ok)
        throw std::runtime_error(what);
}
}  // namespace

int main() try {
    using namespace retas;
    check(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE), "Select dummy output");
    auto output = make_score_sound_device_output();
    check(!output.is_playing() && !SDL_WasInit(SDL_INIT_AUDIO), "Output creation opened a device");
    auto stereo = std::make_shared<ScoreSoundPcm>(ScoreSoundPcm{48000u << 16, 2, 16, Bytes(48000 * 4)});
    output.start(stereo);
    const auto* driver = SDL_GetCurrentAudioDriver();
    check(driver && std::string_view(driver) == "dummy" && output.is_playing(), "Start stereo playback");
    auto wrong_thread = std::async(std::launch::async, [&] {
        try {
            output.stop();
        } catch (const std::logic_error&) {
            return true;
        }
        return false;
    });
    check(wrong_thread.get() && output.is_playing(), "A foreign event thread stopped playback");
    auto fractional = std::make_shared<ScoreSoundPcm>(ScoreSoundPcm{(600u << 16) + 32768, 1, 8, Bytes(600, 128)});
    output.start(fractional);
    check(output.is_playing(), "Replace stereo with fractional-rate mono");
    output.stop();
    output.stop();
    check(!output.is_playing() && !SDL_WasInit(SDL_INIT_AUDIO), "Stopping left the device open");

    output.start(stereo);
    bool invalid = false;
    try {
        auto broken = std::make_shared<ScoreSoundPcm>(*stereo);
        broken->bytes.pop_back();
        output.start(broken);
    } catch (const std::invalid_argument&) {
        invalid = true;
    }
    check(invalid && !output.is_playing() && !SDL_WasInit(SDL_INIT_AUDIO), "Invalid replacement left audio running");
    std::stop_source cancel;
    cancel.request_stop();
    bool interrupted = false;
    try {
        play_score_sound_device(stereo, cancel.get_token());
    } catch (const std::runtime_error&) {
        interrupted = true;
    }
    check(interrupted && !SDL_WasInit(SDL_INIT_AUDIO), "Cancelled output opened a device");
    auto short_clip = std::make_shared<ScoreSoundPcm>(*fractional);
    short_clip->bytes.resize(30);
    play_score_sound_device(short_clip);
    check(!SDL_WasInit(SDL_INIT_AUDIO), "Finished playing without releasing the device");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
