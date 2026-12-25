#include "ipc.hpp"
#include "exposure_groups.hpp"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <set>
#include <thread>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace retas::studio {
struct RenderService::State {
    struct Job {
        RenderKey key;
        DocumentData data;
        std::shared_ptr<RenderCache> cache;
        std::uint64_t epoch;
    };
    const std::filesystem::path program;
    unsigned threads;
    std::mutex mutex;
    std::condition_variable cv;
    std::shared_ptr<RenderCache> cache;
    std::function<void()> wake;
    std::deque<Job> pending;
    std::deque<Result> completed;
    std::uint64_t epoch{};
    DrawingId running{};
    bool discard_running{};
    std::exception_ptr fatal;
    std::jthread coordinator;
    State(std::filesystem::path path, unsigned n)
        : program(std::move(path)), threads(n), coordinator([this](std::stop_token stop) {
              try {
                  work(stop);
              } catch (...) {
                  {
                      std::lock_guard lock(mutex);
                      fatal = std::current_exception();
                  }
                  cv.notify_all();
              }
          }) {}
    ~State() {
        {
            std::lock_guard lock(mutex);
            coordinator.request_stop();
        }
        cv.notify_all();
        coordinator.join();
    }
    void work(std::stop_token stop) {
        std::unique_ptr<ipc::Child> child;
        for (;;) {
            std::unique_lock lock(mutex);
            cv.wait(lock, [&] { return stop.stop_requested() || !pending.empty(); });
            if (stop.stop_requested())
                return;
            auto job = std::move(pending.front());
            running = job.key.drawing.id;
            discard_running = false;
            pending.pop_front();
            lock.unlock();
            Result result;
            result.key = job.key;
            try {
                if (!job.cache || !job.cache->read(result)) {
                    if (!child)
                        child = std::make_unique<ipc::Child>(program);
                    std::stop_callback abort(stop, [&] { child->interrupt(); });
                    auto render = job.key;
                    if (job.cache && render.thumbnail)
                        render.thumbnail->only = false;
                    result = child->render(render, job.data, threads);
                    result.key = job.key;
                    if (job.cache && result.error.empty())
                        job.cache->retain(result);
                    if (job.key.thumbnail && job.key.thumbnail->only)
                        std::vector<PreviewPixel>{}.swap(result.pixels);
                }
            } catch (const std::exception& e) {
                child.reset();
                result.error = e.what();
            }
            lock.lock();
            running = 0;
            std::function<void()> signal;
            if (!discard_running && job.epoch == epoch) {
                if (completed.empty())
                    signal = wake;
                completed.push_back(std::move(result));
            }
            lock.unlock();
            cv.notify_all();
            if (signal)
                signal();
        }
    }
};
RenderService::RenderService(const std::filesystem::path& worker, unsigned threads)
    : state_(std::make_unique<State>(std::filesystem::absolute(worker), threads)) {
}
RenderService::~RenderService() = default;
void RenderService::on_result(std::function<void()> wake) {
    std::lock_guard lock(state_->mutex);
    state_->wake = std::move(wake);
}
void RenderService::cache(std::shared_ptr<RenderCache> next) {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    s.cache = std::move(next);
}
void RenderService::submit(const RenderKey& key, const Document& doc, bool foreground) {
    if (key.thumbnail && (key.thumbnail->width <= 0 || key.thumbnail->height <= 0))
        throw std::invalid_argument("Invalid thumbnail size");
    if (key.drawing.generation != doc.state_generation() || doc.has_floating_selection() || doc.has_text_preview() ||
        doc.has_floating_transform() || doc.has_frame_move() || doc.has_vanishing_point_move())
        throw std::logic_error("Render requires a current, settled document");
    // DocumentData owns layer bytes and shares immutable tile backing via
    // Raster copy-on-write. Do not borrow raw writable aliases across submit.
    DocumentData data;
    data.encoded_reference = doc.data.encoded_reference;
    data.version = doc.data.version;
    data.base = doc.data.base;
    data.dga = doc.data.dga;
    data.layers = doc.data.layers;
    data.groups = doc.data.groups;
    data.current_layer = doc.data.current_layer;
    data.unrestored_external_content = doc.data.unrestored_external_content;
    auto& s = *state_;
    {
        std::lock_guard lock(s.mutex);
        if (s.fatal)
            std::rethrow_exception(s.fatal);
        std::erase_if(s.pending, [&](const auto& q) {
            if (q.key.drawing.id != key.drawing.id)
                return false;
            if (q.key.drawing != key.drawing || q.key == key)
                return true;
            if (!q.key.thumbnail || !q.key.thumbnail->only || !key.thumbnail || key.thumbnail->only)
                return false;
            auto upgraded = q.key;
            upgraded.thumbnail->only = false;
            return upgraded == key;
        });
        State::Job job{key, std::move(data), s.cache, s.epoch};
        if (foreground)
            s.pending.push_front(std::move(job));
        else
            s.pending.push_back(std::move(job));
    }
    s.cv.notify_all();
}
void RenderService::prioritize(const RenderKey& key) {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    auto it = std::ranges::find(s.pending, key, &State::Job::key);
    if (it != s.pending.end() && it != s.pending.begin())
        std::rotate(s.pending.begin(), it, std::next(it));
}
std::optional<Result> RenderService::poll() {
    auto& s = *state_;
    std::lock_guard guard(s.mutex);
    if (s.fatal)
        std::rethrow_exception(s.fatal);
    if (s.completed.empty())
        return {};
    auto r = std::move(s.completed.front());
    s.completed.pop_front();
    return r;
}
Result RenderService::wait() {
    auto& s = *state_;
    std::unique_lock lock(s.mutex);
    s.cv.wait(lock, [&] { return s.fatal || !s.completed.empty(); });
    if (s.fatal)
        std::rethrow_exception(s.fatal);
    auto r = std::move(s.completed.front());
    s.completed.pop_front();
    return r;
}
void RenderService::discard_pending() {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    ++s.epoch;
    s.pending.clear();
    s.completed.clear();
}
void RenderService::discard_pending(const Project& closing) {
    std::set<DrawingId> ids;
    for (const auto& d : closing.drawings())
        ids.insert(d.id);
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    if (ids.contains(s.running))
        s.discard_running = true;
    const auto belongs = [&](const auto& item) { return ids.contains(item.key.drawing.id); };
    std::erase_if(s.pending, belongs);
    std::erase_if(s.completed, belongs);
}
namespace {
PreviewPixel compose_reference(PreviewPixel front, PreviewPixel sample, const ReferenceView& ref) {
    const auto opacity = unsigned(ref.options.effective_opacity_percent);
    if (opacity > 100)
        throw std::invalid_argument("Invalid reference opacity");
    if (!opacity || !sample.a)
        return front;
    if (ref.blend == ReferenceBlend::Native)
        return preview_reference_behind(front, sample, ref.options);
    if (ref.blend == ReferenceBlend::Over)
        return preview_cache_behind(preview_reference_behind({}, sample, ref.options), front);
    if (ref.options.mode != PreviewReferenceMode::Color) {
        auto mapping = ref.options;
        mapping.effective_opacity_percent = 100;
        mapping.see_through = true;
        const auto alpha = sample.a;
        sample.a = 255;
        sample = preview_reference_behind({}, sample, mapping);
        sample.a = alpha;
    }
    // A preview already includes the source coverage against white. Scaling
    // the RGB deficit by alpha again would thin every anti-aliased edge.
    if (ref.blend == ReferenceBlend::Under) {
        const auto fade = [opacity](unsigned channel) {
            return std::uint8_t(255 - ((255 - channel) * opacity + 50) / 100);
        };
        const auto alpha = std::uint8_t((sample.a * opacity + 50) / 100);
        return preview_cache_behind(front, {fade(sample.r), fade(sample.g), fade(sample.b), alpha});
    }
    const auto shade = 255u - std::min({sample.r, sample.g, sample.b});
    if (!shade)
        return front;
    const auto multiply = [&](unsigned ink, unsigned paper) {
        return std::uint8_t(((front.a ? ink : 255) * (25500 - (255 - paper) * opacity) + 12750) / 25500);
    };
    return {multiply(front.r, sample.r), multiply(front.g, sample.g), multiply(front.b, sample.b),
            std::uint8_t(front.a + ((255 - front.a) * shade * opacity + 12750) / 25500)};
}
}  // namespace
void layer_references(std::span<PreviewPixel> pixels, Rect region, std::span<const ReferenceView> refs) {
    if (region.x < 0 || region.y < 0 || region.width < 0 || region.height < 0 ||
        std::size_t(region.width) * region.height != pixels.size())
        throw std::invalid_argument("Invalid reference target");
    if (!refs.empty() && refs.front().blend == ReferenceBlend::Working) {
        const auto& opt = refs.front().options;
        if (opt.effective_opacity_percent < 0 || opt.effective_opacity_percent > 100)
            throw std::invalid_argument("Invalid drawing opacity");
        const ExposureStyle style{ScoreBank::Derived, unsigned(opt.effective_opacity_percent), opt.mode, 0xffffff};
        for (auto& pixel : pixels)
            pixel = exposure_groups::styled(pixel, style);
        refs = refs.subspan(1);
    }
    if (!refs.empty() && refs.front().track) {
        const auto end = std::ranges::find_if(refs, [](const ReferenceView& v) { return !v.track; });
        const auto tracks = refs.first(std::size_t(end - refs.begin()));
        if (region.width && region.height && std::ranges::any_of(tracks, [](const auto& v) {
                return !v.pixels.empty() && v.warp != Homography{};
            })) {
            auto placed = std::vector<ReferenceView>(tracks.begin(), tracks.end());
            std::vector<std::vector<PreviewPixel>> scratch;
            for (auto& row : placed) {
                if (row.pixels.empty() || row.warp == Homography{})
                    continue;
                auto map = row.warp.inverse() * Homography::translate(region.x - double(row.offset_x),
                                                                    region.y - double(row.offset_y));
                StageSample sample;
                std::copy_n(map.m.begin(), 6, sample.inverse.begin());
                auto& tile = scratch.emplace_back(pixels.size());
                resample_exposure(row.pixels, row.width, row.height, tile, region.width, region.height, sample);
                row.width = region.width;
                row.height = region.height;
                row.offset_x = region.x;
                row.offset_y = region.y;
                row.pixels = tile;
            }
            exposure_groups::mix(pixels, region, std::span<const ReferenceView>(placed));
        } else
            exposure_groups::mix(pixels, region, tracks);
        refs = refs.subspan(std::size_t(end - refs.begin()));
    }
    for (auto& ref : refs) {
        if (ref.width <= 0 || ref.height <= 0 || std::size_t(ref.width) * ref.height != ref.pixels.size())
            throw std::invalid_argument("Invalid reference surface");
        auto source_pixel = [&](int x, int y) {
            if (ref.flip_x)
                x = ref.width - 1 - x;
            if (ref.flip_y)
                y = ref.height - 1 - y;
            return ref.pixels[std::size_t(y) * ref.width + x];
        };
        if (ref.pose != ReferencePose{} || ref.warp != Homography{}) {
            const auto inverse = ref.pose.inverse();
            const bool warped = ref.warp != Homography{};
            const auto projection = warped ? (ref.pose.matrix() * ref.warp).inverse() : Homography{};
            const auto sample = [&](int x, int y) {
                return x < 0 || x >= ref.width || y < 0 || y >= ref.height ? PreviewPixel{} : source_pixel(x, y);
            };
            // A gesture patch must sample a given paper pixel identically to
            // a full-frame draw. Evaluate absolute texel centres in double
            // precision rather than restarting an increment at each strip.
            auto source_at = [&](double x, double y) -> std::optional<ContinuousViewPoint> {
                const ContinuousViewPoint p{x - ref.offset_x, y - ref.offset_y};
                return warped ? projection.project(p) : std::optional{inverse.map(p)};
            };
            auto bilinear = [&](double x, double y) -> PreviewPixel {
                const auto point = source_at(x, y);
                if (!point)
                    return {};
                const double u = point->x - .5, v = point->y - .5;
                if (!(u > -1 && v > -1 && u < ref.width && v < ref.height))
                    return {};
                const int x0 = int(std::floor(u)), y0 = int(std::floor(v));
                const auto tl = sample(x0, y0);
                if (u == x0 && v == y0)
                    return tl;
                const auto tr = sample(x0 + 1, y0), bl = sample(x0, y0 + 1), br = sample(x0 + 1, y0 + 1);
                if (!(tl.a | tr.a | bl.a | br.a))
                    return {};
                // Cache channels are already weighted by coverage against white.
                auto channel = [&](auto member) {
                    const auto a = std::lerp(double(tl.*member), double(tr.*member), u - x0);
                    const auto b = std::lerp(double(bl.*member), double(br.*member), u - x0);
                    return std::uint8_t(std::lround(std::lerp(a, b, v - y0)));
                };
                return {channel(&PreviewPixel::r), channel(&PreviewPixel::g), channel(&PreviewPixel::b),
                        channel(&PreviewPixel::a)};
            };
            const bool reduce = ref.high_quality && std::hypot(inverse.a, inverse.b) > 1.01;
            for (int y = 0; y < region.height; ++y) {
                for (int x = 0; x < region.width; ++x) {
                    auto& pixel = pixels[std::size_t(y) * region.width + x];
                    if (pixel.a == 255 && ref.blend != ReferenceBlend::Multiply && ref.blend != ReferenceBlend::Over)
                        continue;
                    const double px = double(region.x) + x + .5, py = double(region.y) + y + .5;
                    PreviewPixel incoming;
                    if (reduce) {
                        const auto a = bilinear(px - .25, py - .25), b = bilinear(px + .25, py - .25);
                        const auto c = bilinear(px - .25, py + .25), d = bilinear(px + .25, py + .25);
                        auto mean = [&](auto channel) {
                            return std::uint8_t((a.*channel + b.*channel + c.*channel + d.*channel + 2) / 4);
                        };
                        incoming = {mean(&PreviewPixel::r), mean(&PreviewPixel::g), mean(&PreviewPixel::b),
                                    mean(&PreviewPixel::a)};
                    } else
                        incoming = bilinear(px, py);
                    if (incoming.a)
                        pixel = compose_reference(pixel, incoming, ref);
                }
            }
            continue;
        }
        const auto ox = std::int64_t(region.x) - ref.offset_x, oy = std::int64_t(region.y) - ref.offset_y;
        const auto x0 = std::max<std::int64_t>(-ox, 0), y0 = std::max<std::int64_t>(-oy, 0);
        const auto w = std::min<std::int64_t>(region.width, ref.width - ox),
                   h = std::min<std::int64_t>(region.height, ref.height - oy);
        for (auto y = y0; y < h; ++y)
            for (auto x = x0; x < w; ++x) {
                const auto incoming = source_pixel(int(x + ox), int(y + oy));
                auto& pixel = pixels[std::size_t(y) * region.width + x];
                if (incoming.a &&
                    (pixel.a != 255 || ref.blend == ReferenceBlend::Multiply || ref.blend == ReferenceBlend::Over))
                    pixel = compose_reference(pixel, incoming, ref);
            }
    }
}
void display_rgba(std::span<const PreviewPixel> src, std::span<std::uint8_t> out,
                  std::optional<PreviewPixel> background) {
    if (out.size() != src.size_bytes())
        throw std::invalid_argument("Wrong RGBA buffer size");
    if (background) {
        const auto bg = Pixel::rgba8(background->r, background->g, background->b);
        for (std::size_t i = 0; i < src.size(); ++i) {
            auto p = preview_display(src[i], bg);
            out[4 * i] = p.r >> 8;
            out[4 * i + 1] = p.g >> 8;
            out[4 * i + 2] = p.b >> 8;
            out[4 * i + 3] = 255;
        }
        return;
    }
    std::size_t i = 0;
    // Complement-on-white is already the display RGB when alpha is nonzero.
    // Missing pixels must become opaque white, including noncanonical RGB.
#if defined(__ARM_NEON)
    for (; src.size() - i >= 16; i += 16) {
        auto rgba = vld4q_u8(reinterpret_cast<const std::uint8_t*>(src.data() + i));
        auto empty = vceqq_u8(rgba.val[3], vdupq_n_u8(0));
        for (unsigned k = 0; k < 3; ++k)
            rgba.val[k] = vorrq_u8(rgba.val[k], empty);
        rgba.val[3] = vdupq_n_u8(255);
        vst4q_u8(out.data() + i * 4, rgba);
    }
#elif defined(__SSE2__) || defined(_M_X64)
    for (; src.size() - i >= 4; i += 4) {
        auto p = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src.data() + i));
        auto empty = _mm_cmpeq_epi32(_mm_srli_epi32(p, 24), _mm_setzero_si128());
        p = _mm_or_si128(p, _mm_or_si128(empty, _mm_set1_epi32(-16777216)));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out.data() + 4 * i), p);
    }
#endif
    for (; i < src.size(); ++i) {
        const auto p = preview_display(src[i]);
        out[4 * i] = p.r >> 8;
        out[4 * i + 1] = p.g >> 8;
        out[4 * i + 2] = p.b >> 8;
        out[4 * i + 3] = 255;
    }
}
}  // namespace retas::studio
