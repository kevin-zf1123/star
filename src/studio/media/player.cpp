#include "player.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <thread>
#include <utility>

namespace retas::studio::media {
namespace {
struct Request {
    Transport time;
    std::uint64_t revision{};
    std::vector<MediaClip> tracks;
};
class Sources {
    struct Entry {
        std::filesystem::path path;
        std::unique_ptr<Decoder> source;
    };
    std::map<std::uint64_t, Entry> entries;
    std::uint64_t serial{};

public:
    void select(const Request& r) {
        if (serial != r.time.serial) {
            entries.clear();
            serial = r.time.serial;
        }
        std::erase_if(entries, [&](const auto& e) {
            auto it = std::ranges::find(r.tracks, e.first, &MediaClip::id);
            return it == r.tracks.end() || it->file != e.second.path;
        });
    }
    Decoder& get(const MediaClip& t) {
        auto& item = entries[t.id];
        if (!item.source) {
            item.path = t.file;
            item.source = open(t.file);
        }
        return *item.source;
    }
    void clear() { entries.clear(); }
};
constexpr int sample_bytes = channels * sizeof(float);
std::int64_t tick(std::int64_t f, unsigned fps) {
    return std::llround(double(f) * rate / fps);
}
class Output {
    SDL_AudioStream* stream{};
    bool initialized{};

public:
    ~Output() {
        if (stream)
            SDL_DestroyAudioStream(stream);
        if (initialized)
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    void prepare() {
        if (stream)
            return;
        if (!initialized)
            initialized = SDL_InitSubSystem(SDL_INIT_AUDIO);
        if (initialized) {
            SDL_AudioSpec spec{SDL_AUDIO_F32, channels, rate};
            stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        }
        if (!stream)
            throw std::runtime_error("media.device");
    }
    void stop() {
        if (stream) {
            SDL_PauseAudioStreamDevice(stream);
            SDL_ClearAudioStream(stream);
        }
    }
    int queued() const { return stream ? SDL_GetAudioStreamQueued(stream) / sample_bytes : 0; }
    void append(std::span<const float> input) {
        if (!SDL_PutAudioStreamData(stream, input.data(), int(input.size_bytes())) ||
            !SDL_ResumeAudioStreamDevice(stream))
            throw std::runtime_error("media.device");
    }
};
std::size_t next(const Transport& t, std::size_t f) {
    return f == t.last && t.loop ? t.first : f + 1;
}
class Sound {
    Output out;
    Sources sources;
    std::optional<Transport> previous;
    std::uint64_t revision{};
    std::size_t next_frame{};
    std::vector<float> mix, piece;

public:
    void silence() {
        previous.reset();
        out.stop();
        sources.clear();
    }
    void play(const Request& r, auto canceled) {
        auto& t = r.time;
        if (!t.playing || !t.fps ||
            std::ranges::none_of(r.tracks, [](auto& clip) { return clip.info.audio && !clip.muted && clip.gain>0; })) {
            if (previous)
                silence();
            return;
        }
        out.prepare();
        sources.select(r);
        if (!previous || previous->serial != t.serial || previous->origin != t.origin || previous->fps != t.fps ||
            revision != r.revision || next(*previous, previous->frame) != t.frame || out.queued() <= 0) {
            out.stop();
            next_frame = t.frame;
        }
        previous = t;
        revision = r.revision;
        // Buffer through the next frame. Round absolute sample boundaries to avoid
        // accumulating a fractional sample error at non-divisors of the mix rate.
        const auto required = std::max<std::int64_t>(1, tick(2, t.fps));
        auto pending = std::int64_t(out.queued());
        while (pending < required && next_frame <= t.last && !canceled()) {
            auto count = tick(next_frame + 1, t.fps) - tick(next_frame, t.fps);
            mix.assign(count * channels, 0.f);
            for (auto& item : r.tracks) {
                if (!item.gain || !item.at(next_frame, t.fps, true))
                    continue;
                const auto start =
                    tick(std::int64_t(next_frame) - item.sound_start.value_or(item.start) + item.trim, t.fps);
                piece.resize(mix.size());
                sources.get(item).audio(start, piece);
                for (std::size_t j = 0; j < mix.size(); ++j)
                    mix[j] += piece[j] * static_cast<float>(item.gain);
            }
            if (canceled()) {
                silence();
                return;
            }
            for (auto& sample : mix)
                sample = std::clamp(sample, -1.f, 1.f);
            out.append(mix);
            pending += count;
            next_frame = next(t, next_frame);
        }
    }
};
} // namespace
struct Player::Impl {
    std::mutex lock;
    std::condition_variable_any changed;
    std::shared_ptr<const Request> latest;
    std::shared_ptr<const VideoFrames> ready;
    std::string audio_error;
    std::function<void()> wake;
    std::jthread video, sound;
    explicit Impl(std::function<void()> w)
        : wake(std::move(w)), video([this](std::stop_token stop) { decode(stop); }),
          sound([this](std::stop_token stop) { mix(stop); }) {}
    ~Impl() {
        video.request_stop();
        sound.request_stop();
        changed.notify_all();
    }
    void signal() {
        if (wake)
            wake();
    }
    bool get(std::stop_token stop, std::shared_ptr<const Request>& request, bool sound_loop=false) {
        std::unique_lock guard(lock);
        auto fresh = [&] { return latest != request; };
        // A one-frame loop has a stationary visual playhead. Refill the audio
        // queue without waking the UI or redrawing the same frame.
        if (sound_loop && request && request->time.playing && request->time.loop &&
            request->time.first == request->time.last && request->time.fps &&
            std::ranges::any_of(request->tracks, [](auto& c){return c.info.audio && !c.muted && c.gain>0;}))
            changed.wait_for(guard,stop,std::chrono::duration<double>(1./request->time.fps),fresh);
        else
            changed.wait(guard,stop,fresh);
        request = latest;
        return !stop.stop_requested() && bool(request);
    }
    void decode(std::stop_token stop) {
        std::shared_ptr<const Request> r, owner;
        std::shared_ptr<const VideoFrames> active, prepared;
        Sources sources;
        while (get(stop, r)) {
            sources.select(*r);
            const auto& t = r->time;
            const bool same_source = owner && owner->time.serial == t.serial && owner->time.fps == t.fps &&
                                     owner->revision == r->revision && owner->tracks == r->tracks;
            if (!same_source) {
                active.reset();
                prepared.reset();
            }
            owner = r;
            auto picture = [&](std::size_t frame) {
                auto result = std::make_shared<VideoFrames>();
                result->serial = t.serial;
                result->revision = r->revision;
                result->frame = frame;
                result->fps = t.fps;
                for (const auto& clip : r->tracks) {
                    auto at = clip.at(frame, t.fps);
                    if (!at)
                        continue;
                    try {
                        if (auto img = sources.get(clip).video(*at))
                            result->pictures.emplace(clip.id, std::move(img));
                    } catch (const std::exception& e) {
                        result->error = e.what();
                    }
                    if (stop.stop_requested())
                        break;
                }
                return result;
            };
            if (prepared && prepared->frame == t.frame)
                active = std::move(prepared);
            else if (!active || active->frame != t.frame)
                active = picture(t.frame);
            if (stop.stop_requested())
                return;
            {
                std::lock_guard guard(lock);
                if (r != latest)
                    continue;
                ready = active;
            }
            signal();
            // Keep the decoder sequential during playback. Only the next
            // project frame is speculative. A new seek takes precedence,
            // and an edit or a rate change invalidates the pair.
            const auto future = next(t, t.frame);
            if (!t.playing || !t.fps || !t.prefetch_bytes || future > t.last || future == t.frame) {
                prepared.reset();
                continue;
            }
            if (prepared && prepared->frame == future)
                continue;
            prepared.reset();
            auto bytes = t.prefetch_bytes;
            bool fits = true, has_video = false;
            for (const auto& clip : r->tracks) {
                if (!clip.at(future, t.fps))
                    continue;
                const auto pixels = std::uint64_t(clip.info.width) * clip.info.height;
                if (pixels > bytes / 4) {
                    fits = false;
                    break;
                }
                bytes -= 4 * pixels;
                has_video = true;
            }
            if (!fits || !has_video)
                continue;
            {
                std::lock_guard guard(lock);
                if (r != latest)
                    continue;
            }
            prepared = picture(future);
        }
    }
    void mix(std::stop_token stop) {
        Sound output;
        std::shared_ptr<const Request> r;
        bool healthy = true;
        while (get(stop, r, healthy)) {
            try {
                healthy = true;
                output.play(*r, [&] {
                    std::lock_guard guard(lock);
                    return stop.stop_requested() || !latest->time.playing ||
                           latest->time.serial != r->time.serial || latest->time.origin != r->time.origin ||
                           latest->revision != r->revision;
                });
            } catch (const std::exception& e) {
                healthy = false;
                output.silence();
                {
                    std::lock_guard guard(lock);
                    if (latest->time.serial == r->time.serial)
                        audio_error = e.what();
                }
                signal();
            }
        }
    }
};
Player::Player(std::function<void()> w) : impl_(std::make_unique<Impl>(std::move(w))) {
}
Player::~Player() = default;
void Player::update(Transport state, const MediaTimeline& media,const std::optional<MediaClip>& sheet_audio) {
    auto& p = *impl_;
    std::lock_guard guard(p.lock);
    const auto& tracks=media.tracks();
    if (p.latest && p.latest->time == state && p.latest->revision == media.revision() &&
        p.latest->tracks.size()==tracks.size()+std::size_t(bool(sheet_audio))&&
        std::equal(tracks.begin(),tracks.end(),p.latest->tracks.begin())&&
        (!sheet_audio||p.latest->tracks.back()==*sheet_audio))return;
    auto request=std::make_shared<Request>(Request{state,media.revision(),tracks});
    if(sheet_audio)request->tracks.push_back(*sheet_audio);
    // Only results for this request may be consumed after update().
    p.ready.reset();
    p.latest=std::move(request);
    p.changed.notify_all();
}
std::shared_ptr<const VideoFrames> Player::poll(std::string& error) {
    auto& p = *impl_;
    std::lock_guard guard(p.lock);
    error = std::exchange(p.audio_error, {});
    return std::exchange(p.ready, {});
}
} // namespace retas::studio::media
