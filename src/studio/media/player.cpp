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
    std::uint64_t stream{};
};
class Sources {
    struct Entry {
        std::filesystem::path path;
        std::shared_ptr<const MediaResource> resource;
        std::shared_ptr<const PlaybackFile> scope;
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
            return it == r.tracks.end() || it->playback_file() != e.second.path || it->resource != e.second.resource;
        });
    }
    Decoder& get(const MediaClip& t) {
        auto& item = entries[t.id];
        if (!item.source) {
            item.path = t.playback_file();
            item.resource = t.resource;
            item.scope = t.local;
            item.source = open(t.playback_file());
        }
        return *item.source;
    }
    void clear() { entries.clear(); }
    void drop(std::uint64_t id) { entries.erase(id); }
};
constexpr int sample_bytes = channels * sizeof(float);
std::int64_t tick(std::int64_t f, double fps) {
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
    void play(const Request& r, auto canceled, std::string& unavailable) {
        auto& t = r.time;
        if (!t.playing || !t.fps || std::ranges::none_of(r.tracks, [](auto& clip) {
                return clip.info.audio && !clip.muted && clip.gain > 0;
            })) {
            if (previous)
                silence();
            return;
        }
        out.prepare();
        sources.select(r);
        const bool changed = !previous || previous->serial != t.serial || previous->origin != t.origin ||
                             previous->fps != t.fps || previous->first != t.first || previous->last != t.last ||
                             previous->loop != t.loop || revision != r.revision;
        auto buffered = out.queued();
        // Frame presentation may cross more than one tick. Keep a continuous
        // audio queue while the requested frame is still within that queue.
        const auto gap = changed                      ? 0
                         : t.frame >= previous->frame ? t.frame - previous->frame
                         : t.loop                     ? (t.last - previous->frame) + 1 + (t.frame - t.first)
                                                      : t.last + 1;
        if (changed || buffered <= 0 || (gap > 1 && gap > std::size_t(std::ceil(.22 * t.fps)) + 1)) {
            out.stop();
            next_frame = t.frame;
        }
        previous = t;
        revision = r.revision;
        // A short lead absorbs a late presentation without delaying a manual
        // seek (which resets the stream). Round absolute sample boundaries.
        const auto required = std::max<std::int64_t>(rate / 8, tick(2, t.fps));
        auto pending = std::int64_t(out.queued());
        while (pending < required && next_frame <= t.last && !canceled()) {
            auto count = tick(next_frame + 1, t.fps) - tick(next_frame, t.fps);
            mix.assign(count * channels, 0.f);
            for (auto& item : r.tracks) {
                const auto seconds = item.at(next_frame, t.fps, true);
                if (!item.gain || !seconds)
                    continue;
                const auto start = std::llround(*seconds * rate);
                piece.resize(mix.size());
                try {
                    sources.get(item).audio(start, piece);
                } catch (const std::runtime_error& e) {
                    // One offline reference must not silence other tracks.
                    unavailable = e.what();
                    continue;
                }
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
}  // namespace
struct Player::Impl {
    std::mutex lock;
    std::condition_variable_any changed;
    std::shared_ptr<const Request> latest;
    std::shared_ptr<const VideoFrames> ready;
    std::string audio_error;
    std::function<void()> wake;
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
    bool get(std::stop_token stop, std::shared_ptr<const Request>& request, bool sound_loop = false) {
        std::unique_lock guard(lock);
        auto fresh = [&] { return latest != request; };
        // A one-frame loop has a stationary visual playhead. Refill the audio
        // queue without waking the UI or redrawing the same frame.
        if (sound_loop && request && request->time.playing && request->time.loop &&
            request->time.first == request->time.last && request->time.fps &&
            std::ranges::any_of(request->tracks, [](auto& c) { return c.info.audio && !c.muted && c.gain > 0; }))
            changed.wait_for(guard, stop, std::chrono::duration<double>(1. / request->time.fps), fresh);
        else
            changed.wait(guard, stop, fresh);
        request = latest;
        return !stop.stop_requested() && bool(request);
    }
    struct Saved {
        std::shared_ptr<const VideoFrames> frame;
        std::uint64_t bytes{}, used{};
    };
    std::map<std::size_t, Saved> recent;
    std::uint64_t used_bytes{}, clock{};
    std::shared_ptr<const VideoFrames> current;
    bool backwards{};
    std::uint64_t stream{};
    bool relevant(const Request& r, std::size_t frame) const {
        if (!latest || latest->stream != r.stream)
            return false;
        const auto& t = latest->time;
        if (frame == t.frame)
            return true;
        if (!(r.time.playing && t.playing) || t.origin != r.time.origin || frame < t.first || frame > t.last ||
            t.frame > t.last)
            return false;
        if (frame > t.frame)
            return frame - t.frame <= t.prefetch_frames;
        return t.loop && t.last - t.frame + 1 + (frame - t.first) <= t.prefetch_frames;
    }
    std::jthread video, sound;
    // All fields above are accessed under lock. Only complete sets of
    // simultaneous tracks can become visible or be reused by the UI.
    void trim(std::uint64_t budget) {
        while (!recent.empty() && (used_bytes > budget || recent.size() > 120)) {
            auto victim = std::ranges::min_element(recent, {}, [](const auto& v) { return v.second.used; });
            used_bytes -= victim->second.bytes;
            recent.erase(victim);
        }
    }
    std::shared_ptr<const VideoFrames> find(std::size_t frame) {
        auto it = recent.find(frame);
        if (it == recent.end())
            return {};
        it->second.used = ++clock;
        return it->second.frame;
    }
    void keep(const std::shared_ptr<const VideoFrames>& result, std::uint64_t budget) {
        if (!budget || !result->error.empty() || recent.contains(result->frame))
            return;
        std::uint64_t bytes = sizeof(VideoFrames);
        for (auto& [_, image] : result->pictures) {
            if (!image || image->rgba.size() > budget)
                return;
            bytes += image->rgba.size();
            if (bytes > budget)
                return;
        }
        if (bytes > budget)
            return;
        recent.emplace(result->frame, Saved{result, bytes, ++clock});
        used_bytes += bytes;
        trim(budget);
    }
    void decode(std::stop_token stop) {
        std::shared_ptr<const Request> r;
        Sources sources;
        while (get(stop, r)) {
            sources.select(*r);
            const auto& t = r->time;
            auto picture = [&](std::size_t frame, bool speculative) {
                auto result = std::make_shared<VideoFrames>();
                result->serial = t.serial;
                result->revision = r->revision;
                result->fps = t.fps;
                result->frame = frame;
                bool complete = true;
                for (const auto& clip : r->tracks) {
                    auto at = clip.at(frame, t.fps);
                    if (!at || (clip.view == MediaView::Underlay && !clip.opacity))
                        continue;
                    {
                        std::lock_guard guard(lock);
                        if (stop.stop_requested() || (r != latest && !relevant(*r, frame)))
                            return false;
                    }
                    try {
                        auto img = sources.get(clip).video(*at);
                        // Reposition an exhausted reader once. A miss on one
                        // track must never leave that track parked at EOF.
                        if (!img && !speculative) {
                            sources.drop(clip.id);
                            img = sources.get(clip).video(*at);
                        }
                        if (img)
                            result->pictures.emplace(clip.id, std::move(img));
                        else
                            complete = false;
                    } catch (const std::exception& e) {
                        sources.drop(clip.id);
                        result->error = e.what();
                        complete = false;
                    }
                }
                bool publish = false;
                {
                    std::lock_guard guard(lock);
                    // A prefetch can become the foreground request halfway
                    // through decoding its tracks. Finish that same set once.
                    if (stop.stop_requested() || (r != latest && !relevant(*r, frame)))
                        return false;
                    if (complete)
                        keep(result, latest->time.prefetch_bytes);
                    publish = latest->time.frame == frame && (!speculative || complete);
                    if (publish)
                        ready = current = result;
                }
                if (publish)
                    signal();
                return complete;
            };
            bool hit, reverse;
            {
                std::lock_guard guard(lock);
                if (r != latest)
                    continue;
                hit = bool(current);
                reverse = backwards && !t.playing;
            }
            if (!hit && !picture(t.frame, false))
                continue;
            if (!t.fps || !t.prefetch_bytes || !t.prefetch_frames || t.frame < t.first || t.frame > t.last)
                continue;
            // Speculation runs outside the UI lock and yields to a newer
            // playhead between tracks. Always reserve space for the current
            // set before evicting a recently seen frame for a prediction.
            std::size_t wanted = t.frame;
            auto remaining = t.prefetch_bytes;
            {
                std::lock_guard guard(lock);
                if (auto it = recent.find(t.frame); it != recent.end())
                    remaining -= std::min(remaining, it->second.bytes);
            }
            for (unsigned n = 0; n < std::min(24u, t.prefetch_frames); ++n) {
                if (reverse) {
                    if (wanted <= t.first)
                        break;
                    --wanted;
                } else {
                    if (wanted == t.last && !t.loop)
                        break;
                    wanted = next(t, wanted);
                }
                if (wanted == t.frame || wanted > t.last)
                    break;
                bool available = false;
                {
                    std::lock_guard guard(lock);
                    if (stop.stop_requested() || r != latest)
                        break;
                    // A prefetched frame may be older in the LRU than several
                    // just-presented images. Promote the entire upcoming window
                    // before admitting its tail, or the very next tick can evict
                    // itself, forcing the reader to rewind across a GOP.
                    if (auto found = recent.find(wanted); found != recent.end()) {
                        if (found->second.bytes > remaining)
                            break;
                        remaining -= found->second.bytes;
                        found->second.used = ++clock;
                        available = true;
                    }
                }
                if (available)
                    continue;
                std::uint64_t required = sizeof(VideoFrames);
                if (required > remaining)
                    break;
                for (const auto& clip : r->tracks)
                    if (clip.at(wanted, t.fps) && (clip.view == MediaView::Subview || clip.opacity)) {
                        auto count = std::uint64_t(clip.info.width) * clip.info.height;
                        if (count > (remaining - required) / 4) {
                            required = remaining + 1;
                            break;
                        }
                        required += count * 4;
                    }
                if (required > remaining)
                    break;
                remaining -= required;
                if (!picture(wanted, true))
                    break;
            }
        }
    }
    void mix(std::stop_token stop) {
        Sound output;
        std::shared_ptr<const Request> r;
        bool healthy = true;
        while (get(stop, r, healthy)) {
            try {
                healthy = true;
                std::string unavailable;
                output.play(
                    *r,
                    [&] {
                        std::lock_guard guard(lock);
                        return stop.stop_requested() || !latest->time.playing ||
                               latest->time.serial != r->time.serial || latest->time.origin != r->time.origin ||
                               latest->revision != r->revision;
                    },
                    unavailable);
                if (!unavailable.empty()) {
                    std::lock_guard guard(lock);
                    if (latest == r)
                        audio_error = std::move(unavailable);
                }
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
void Player::update(Transport state, const MediaTimeline& media, const std::optional<MediaClip>& sheet_audio,
                    const std::vector<MediaClip>* preview) {
    auto& p = *impl_;
    std::lock_guard guard(p.lock);
    const auto& tracks = preview ? *preview : media.tracks();
    if (p.latest && p.latest->time == state && p.latest->revision == media.revision() &&
        p.latest->tracks.size() == tracks.size() + std::size_t(bool(sheet_audio)) &&
        std::equal(tracks.begin(), tracks.end(), p.latest->tracks.begin()) &&
        (!sheet_audio || p.latest->tracks.back() == *sheet_audio))
        return;
    auto request = std::make_shared<Request>(Request{state, media.revision(), tracks});
    if (sheet_audio)
        request->tracks.push_back(*sheet_audio);
    const bool same = p.latest && p.latest->time.serial == state.serial && p.latest->time.fps == state.fps &&
                      p.latest->revision == request->revision && p.latest->tracks == request->tracks;
    if (!same) {
        ++p.stream;
        p.recent.clear();
        p.used_bytes = 0;
        p.current.reset();
        p.backwards = false;
    } else if (p.latest->time.frame != state.frame) {
        p.backwards = state.frame < p.latest->time.frame;
        p.current.reset();
    }
    request->stream = p.stream;
    p.trim(state.prefetch_bytes);
    if (!p.current)
        p.current = p.find(state.frame);
    // A cached pair is delivered in the same UI tick as the seek.
    p.ready = p.current;
    p.latest = std::move(request);
    p.changed.notify_all();
}
std::shared_ptr<const VideoFrames> Player::poll(std::string& error, bool recall) {
    auto& p = *impl_;
    std::lock_guard guard(p.lock);
    error = std::exchange(p.audio_error, {});
    if (!p.ready && recall)
        return p.current;
    return std::exchange(p.ready, {});
}
}  // namespace retas::studio::media
