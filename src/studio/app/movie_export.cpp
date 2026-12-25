#include "../../platform/publish_file.hpp"
#include "movie_export.hpp"
#include "../media/projected_image.hpp"
#include "../project/cut_io.hpp"
#include "../project/labels.hpp"
#include "../render/motion_stream.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <cstdio>
#else
#include <unistd.h>
#endif

namespace retas::studio {
namespace {
using State = MovieStatus::State;
using media::poll_export;
using Rgba = std::span<const std::uint8_t>;

media::MovieFormat format_of(const fs::path& file) {
    const auto ext = ascii_lower(utf8(file.extension()));
    for (auto format : {media::MovieFormat::Mp4, media::MovieFormat::Avi, media::MovieFormat::Mkv,
                        media::MovieFormat::Gif, media::MovieFormat::APng, media::MovieFormat::WebP})
        if (ext == media::movie_extension(format))
            return format;
    throw std::invalid_argument("movie.format_error");
}
class Staging {
    fs::path dir;

public:
    fs::path file;
    explicit Staging(const fs::path& target) {
        auto parent = target.parent_path();
        if (!fs::is_directory(parent))
            throw std::invalid_argument("movie.directory_error");
        std::random_device rng;
        do {
            dir = parent / (".star-movie-" + std::to_string(rng()) + "-" + std::to_string(rng()));
        } while (!fs::create_directory(dir));
        file = dir / "stream";
        file += target.extension();
    }
    ~Staging() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    Staging(const Staging&) = delete;
    fs::path publish(const MovieTarget& target) {
        auto name = target.file;
        for (std::uint64_t index = 2;; ++index) {
            // Publish with an exclusive filesystem operation. A queued job,
            // or another program, may have taken the suggested filename.
#ifdef _WIN32
            if (MoveFileW(file.c_str(), name.c_str()))
                return name;
            const auto err = GetLastError();
            if (err != ERROR_ALREADY_EXISTS && err != ERROR_FILE_EXISTS)
                throw std::runtime_error("movie.write_error");
#elif defined(__APPLE__)
            if (renamex_np(file.c_str(), name.c_str(), RENAME_EXCL) == 0)
                return name;
            if (errno != EEXIST)
                throw std::runtime_error("movie.write_error");
#else
            if (storage_detail::publish_new_file(file.c_str(), name.c_str()) == 0)
                return name;
            if (errno != EEXIST)
                throw std::runtime_error("movie.write_error");
#endif
            if (!target.number)
                throw std::runtime_error("movie.exists");
            name = target.file.parent_path() / path_of(utf8(target.file.stem()) + " (" + std::to_string(index) + ")" +
                                                       utf8(target.file.extension()));
        }
    }
};

class Inputs {
    std::map<std::uint64_t, std::unique_ptr<media::Decoder>> sources;

public:
    media::Decoder& get(const MediaClip& t) {
        auto& current = sources[t.id];
        if (!current)
            current = media::open(t.playback_file());
        return *current;
    }
};
std::int64_t sample_boundary(std::int64_t frame, unsigned fps) {
    return std::llround(double(frame) * media::rate / fps);
}
struct Mix {
    Inputs inputs;
    std::vector<float> bus, part;
    std::span<const float> read(std::span<const MediaClip> clips, std::size_t frame, unsigned fps) {
        // Always round absolute boundaries, including the start of a clipped
        // export. A non-integral sample interval must not accumulate drift.
        const auto length = sample_boundary(frame + 1, fps) - sample_boundary(frame, fps);
        bus.assign(std::size_t(length) * media::channels, 0);
        for (const auto& track : clips) {
            const auto seconds = track.at(frame, fps, true);
            if (!seconds || !track.gain)
                continue;
            part.resize(bus.size());
            inputs.get(track).audio(std::llround(*seconds * media::rate), part);
            for (std::size_t i = 0; i < bus.size(); ++i)
                bus[i] += part[i] * float(track.gain);
        }
        for (auto& v : bus)
            v = std::isfinite(v) ? std::clamp(v, -1.f, 1.f) : 0.f;
        return bus;
    }
};
struct Background {
    Inputs inputs;
    Bytes pixels, crop;
    Rgba compose(const MoviePlan& plan, std::size_t frame, Rgba drawing, std::stop_token stop) {
        const auto& view = plan.artwork.result;
        const auto gate = view.paper ? view.paper->gate : Rect{0, 0, view.width, view.height};
        const int w = gate.width, h = gate.height;
        if (w != view.width || h != view.height) {
            // A camera may extend past an edge of the fixed card.
            crop.assign(std::size_t(w) * h * 4, 0);
            const int x = std::max(0, gate.x), y = std::max(0, gate.y);
            const int right = std::min(view.width, gate.x + w), bottom = std::min(view.height, gate.y + h);
            for (int row = y; row < bottom && right > x; ++row) {
                const auto first = (std::size_t(row) * view.width + x) * 4;
                const auto dest = (std::size_t(row - gate.y) * w + x - gate.x) * 4;
                std::copy_n(drawing.data() + first, std::size_t(right - x) * 4, crop.data() + dest);
            }
            drawing = crop;
        }
        if (!plan.needs_alpha())
            return drawing;
        pixels.assign(drawing.size(), 255);
        if (plan.paper != std::array<std::uint8_t, 3>{255, 255, 255})
            for (std::size_t i = 0; i < pixels.size(); i += 4)
                std::copy(plan.paper.begin(), plan.paper.end(), pixels.begin() + i);
        for (const auto& track : plan.underlay) {
            auto seconds = track.at(frame, plan.fps);
            if (!seconds)
                continue;
            auto pic = inputs.get(track).video(*seconds);
            if (!pic)
                throw std::runtime_error("media.decode");
            auto pose = view.paper ? view.paper->video(plan.stage, track, double(frame))
                                   : plan.stage.video_sample(track, double(frame), plan.paper_width, plan.paper_height);
            if (view.paper)
                pose.placement = Homography::translate(-gate.x, -gate.y) * pose.placement;
            PreviewReferenceOptions mapping;
            if (const auto* node = plan.stage.video(track.id)) {
                mapping.mode = node->look.mode;
                const auto tint = node->look.tint.value_or(0);
                mapping.monotone_color = Pixel::rgba8(tint >> 16, (tint >> 8) & 255, tint & 255);
            }
            const media::ProjectedImage projected(pose.placement);
            auto [x, y] = pose.inset;
            projected.visit(
                {x, y, std::max(0, w - 2 * x), std::max(0, h - 2 * y)}, [&](int) { poll_export(stop); },
                [&](int i, int j, double u, double v) {
                    auto src = media::bicubic_pixel(*pic, u, v);
                    if (mapping.mode != PreviewReferenceMode::Color) {
                        const auto color = preview_reference_behind({}, {src[0], src[1], src[2], 255}, mapping);
                        src[0] = color.r;
                        src[1] = color.g;
                        src[2] = color.b;
                    }
                    auto* dst = pixels.data() + (std::size_t(j) * w + i) * 4;
                    const auto alpha = unsigned(std::lround(pose.opacity * src[3]));
                    for (int k = 0; k < 3; ++k)
                        dst[k] = std::uint8_t((alpha * src[k] + (255 - alpha) * dst[k] + 127) / 255);
                });
        }
        for (std::size_t i = 0; i < drawing.size(); i += 4) {
            const unsigned alpha = drawing[i + 3];
            for (int k = 0; k < 3; ++k)
                pixels[i + k] = std::uint8_t((alpha * drawing[i + k] + (255 - alpha) * pixels[i + k] + 127) / 255);
        }
        return pixels;
    }
};
}  // namespace

fs::path default_movie_folder(const Project& p) {
    if (p.packed())
        return p.source_path().parent_path();
    if (!p.sheet_path().empty())
        return p.sheet_path().parent_path();
    return p.root();
}
std::string movie_basename(const Project& project, std::span<const MotionTrack> tracks,
                           const MoviePreferences& options) {
    std::string name;
    auto add = [&](std::string part) {
        for (auto& c : part)
            if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
                c = '_';
        while (!part.empty() && (part.back() == '.' || part.back() == ' '))
            part.pop_back();
        if (part.empty())
            return;
        if (part.front() == '.')
            part.front() = '_';
        if (!name.empty())
            name += '_';
        name += part;
    };
    if (options.folder) {
        auto dir = project.packed() ? project.source_path().stem() : default_movie_folder(project).filename();
        add(utf8(dir));
    }
    add(options.base.empty() ? (project.sheet_path().empty() ? project.cut_name() : utf8(project.sheet_path().stem()))
                             : options.base);
    if (options.layers && project.sheet())
        for (auto [bank, track] : tracks) {
            const auto& rows = layers(project.sheet()->data(), bank);
            if (track < rows.size())
                add(decode_native_preference_text(rows[track].name, project.encoding()));
            else if (track - rows.size() < project.draft_tracks().size())
                add(project.draft_tracks()[track - rows.size()].name);
        }
    if (options.lo)
        add("LO");
    if (name.empty())
        name = "STAR";
    return name;
}

MoviePlan MoviePlan::capture(const Project& p, std::span<const MotionTrack> tracks, std::size_t first, std::size_t last,
                             const MoviePreferences& options, std::shared_ptr<FrameStore> store,
                             std::optional<MediaClip> native, std::span<const ExposureStyle> styles,
                             const TimelineStage* preview) {
    MoviePlan job;
    const auto source = options.timeline ? MotionSource::Display : MotionSource::Authored;
    job.artwork = MotionPlan::capture(p, tracks, first, last, true, source, styles, preview);
    job.show_shadow = options.show_shadow;
    job.output = options.output;
    job.stage = options.timeline && preview ? *preview : p.stage();
    job.paper_width = p.active_id() ? p.active().document->data.base.width() : job.artwork.result.width;
    job.paper_height = p.active_id() ? p.active().document->data.base.height() : job.artwork.result.height;
    if (auto& color = p.clip_paper(); color && color->visible)
        for (unsigned i = 0; i < 3; ++i) {
            auto a = color->opacity;
            job.paper[i] = std::uint8_t(((color->color[i] >> 24) * a + 255 * (256 - a) + 128) / 256);
        }
    job.fps = p.sheet()->data().general.fps;
    if (!job.fps)
        throw std::invalid_argument("movie.timing");
    job.package = p.package_;
    job.title = p.cut_name();
    job.cache = std::move(store);
    for (auto& clip : p.media().tracks()) {
        if (!media::animation(options.format) && options.sound && clip.info.audio && !clip.muted && clip.gain > 0)
            job.sound.push_back(clip);
        if (options.underlay && clip.info.video() && clip.opacity > 0 && clip.view == MediaView::Underlay) {
            const auto* node = job.stage.video(clip.id);
            const auto multiplier = node ? node->look.opacity : 100;
            if (multiplier && (node ? node->look.visible.value_or(clip.visible) : clip.visible)) {
                auto& copy = job.underlay.emplace_back(clip);
                copy.visible = true;
                copy.opacity *= multiplier * .01;
            }
        }
    }
    if (!job.stage.nodes.empty() && job.underlay.size() > 1) {
        std::map<std::uint64_t, std::size_t> order;
        for (auto id : job.stage.descendants(0))
            if (const auto* node = job.stage.find(id); node->kind == StageKind::Video)
                order[node->media] = order.size();
        auto rank = [&](const auto& t) { return order.contains(t.id) ? order.at(t.id) : order.size(); };
        std::stable_sort(job.underlay.begin(), job.underlay.end(),
                         [&](const auto& l, const auto& r) { return rank(l) < rank(r); });
    }
    if (options.sound && native)
        job.sound.push_back(std::move(*native));
    if (options.sound && job.sound.empty())
        throw std::invalid_argument("movie.no_audio");
    job.transparent_cache = job.artwork.result.paper.has_value() || job.needs_alpha();
    auto& result = job.artwork.result;
    if (job.cache) {
        std::map<DrawingId, DrawingKey> keys;
        for (auto k : result.sources) {
            job.cache->observe(k);
            keys.emplace(k.id, k);
        }
        const ThumbnailRequest full{result.width, result.height, true, false, job.needs_alpha(), job.show_shadow};
        for (auto& item : result.unique) {
            std::vector<DrawingKey> sources;
            for (auto id : item.drawings)
                sources.push_back(keys.at(id));
            job.keys.push_back(
                job.cache->exposure(sources, result.width, result.height, full, item.styles, item.samples));
        }
    }
    return job;
}

fs::path MoviePlan::write(const MovieTarget& target, MovieStatus& status, const fs::path& worker, unsigned threads) && {
    const auto stop = status.cancel.get_token();
    poll_export(stop);
    const auto format = format_of(target.file);
    Staging staging(target.file);
    auto& result = artwork.result;
    const auto first = result.first;
    const ThumbnailRequest full{result.width, result.height, true, false, needs_alpha(), show_shadow};
    const auto gate = result.paper ? result.paper->gate : Rect{0, 0, result.width, result.height};
    media::MovieSpec spec{gate.width, gate.height, fps, result.frames.size()};
    spec.output = output;
    Mix mix;
    if (!media::animation(format) && !sound.empty())
        spec.audio = [&](std::size_t local) { return mix.read(sound, first + local, fps); };
    auto output = media::movie_writer(staging.file, format, spec, stop);
    // Rendering unique exposures out of order would require retaining the
    // entire movie. Stream contiguous runs and reload a later repeat by key.
    struct Run {
        std::size_t source, begin, end;
    };
    std::vector<Run> runs;
    std::vector<MotionExposure> sequence;
    for (auto source : result.frames) {
        if (runs.empty() || runs.back().source != source) {
            const auto pos = runs.empty() ? 0 : runs.back().end;
            runs.push_back({source, pos, pos});
            sequence.push_back(result.unique.at(source));
        }
        ++runs.back().end;
    }
    result.unique = std::move(sequence);
    Background background;
    auto emit = [&](std::size_t i, Rgba pixels) {
        const auto& run = runs.at(i);
        for (auto n = run.begin; n < run.end; ++n) {
            poll_export(stop);
            auto rgba = background.compose(*this, first + n, pixels, stop);
            output->append(rgba, n != run.begin && underlay.empty());
            status.frames.store(n + 1);
        }
    };
    auto reuse = [&](std::size_t i) {
        if (!cache)
            return false;
        auto picture = cache->load_picture(keys.at(runs.at(i).source));
        if (!picture)
            return false;
        ++status.reused;
        emit(i, picture->rgba);
        return true;
    };
    auto publish = [&](std::size_t i, Thumbnail&& img) {
        if (!cache) {
            emit(i, img.rgba);
            return;
        }
        auto pic = std::make_shared<spiderui::Image>(img.width, img.height);
        pic->color_space = 1;
        std::ranges::copy(img.rgba, pic->rgba.begin());
        cache->publish(keys.at(runs.at(i).source), pic);
        emit(i, pic->rgba);
    };
    std::atomic_size_t done{};
    stream_motion(artwork, worker, threads, full, stop, done, cache, publish, reuse);
    output->finish();
    output.reset();
    // Cancellation wins up to the exclusive publication operation.
    auto expected = State::Running;
    if (!status.state.compare_exchange_strong(expected, State::Publishing))
        throw std::runtime_error("movie.cancelled");
    return staging.publish(target);
}
bool MovieStatus::stop() {
    auto expected = state.load();
    while (expected == State::Pending || expected == State::Running)
        if (state.compare_exchange_weak(expected, State::Stopping)) {
            cancel.request_stop();
            return true;
        }
    return false;
}
MovieQueue::~MovieQueue() {
    for (auto& item : jobs_)
        item.info->stop();
    if (writer_.valid())
        writer_.wait();
}
void MovieQueue::start() {
    if (writer_.valid() || jobs_.empty())
        return;
    auto& job = jobs_.front();
    auto state = State::Pending;
    if (!job.info->state.compare_exchange_strong(state, State::Running))
        return;
    try {
        writer_ = std::async(std::launch::async,
                             [plan = std::move(job.plan), target = std::move(job.target), info = job.info,
                              worker = job.worker, threads = job.threads, source = std::move(job.recording)]() mutable {
                                 if (source.valid()) {
                                     auto stop = info->cancel.get_token();
                                     auto snapshot = source.get();
                                     poll_export(stop);
                                     Staging stage(target.file);
                                     snapshot(stage.file, stop, info->frames, info->total);
                                     auto expected = State::Running;
                                     if (!info->state.compare_exchange_strong(expected, State::Publishing))
                                         throw std::runtime_error("movie.cancelled");
                                     return stage.publish(target);
                                 }
                                 return std::move(*plan).write(target, *info, worker, threads);
                             });
    } catch (const std::exception& ex) {
        job.info->error = ex.what();
        job.info->state = State::Failed;
    }
}
std::shared_ptr<MovieStatus> MovieQueue::submit_recording(std::future<media::RecordingExport> source,
                                                          MovieTarget target, std::string title, std::size_t count) {
    if (format_of(target.file) != media::MovieFormat::Mp4 || !source.valid())
        throw std::invalid_argument("movie.format_error");
    if (!target.file.is_absolute())
        throw std::invalid_argument("movie.directory_error");
    auto info = std::make_shared<MovieStatus>();
    info->title = std::move(title);
    info->file = target.file;
    info->total = count;
    jobs_.push_back({info, {}, std::move(target), {}, 0, std::move(source)});
    start();
    return info;
}
std::shared_ptr<MovieStatus> MovieQueue::submit(MoviePlan plan, MovieTarget target, fs::path worker, unsigned threads) {
    (void)format_of(target.file);
    if (!target.file.is_absolute())
        throw std::invalid_argument("movie.directory_error");
    auto info = std::make_shared<MovieStatus>();
    info->title = plan.title;
    info->file = target.file;
    info->total = plan.artwork.result.frames.size();
    jobs_.push_back(
        {info, std::make_unique<MoviePlan>(std::move(plan)), std::move(target), std::move(worker), threads});
    start();
    return info;
}
std::shared_ptr<MovieStatus> MovieQueue::poll() {
    if (jobs_.empty())
        return {};
    // Drop a cancelled pending snapshot without waiting behind a long export.
    for (auto it = std::next(jobs_.begin()); it != jobs_.end(); ++it) {
        if (it->info->state != State::Stopping)
            continue;
        last_ = it->info;
        last_->state = State::Cancelled;
        jobs_.erase(it);
        return last_;
    }
    auto job = jobs_.front().info;
    if (writer_.valid()) {
        if (writer_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return {};
        try {
            job->file = writer_.get();
            job->state = State::Complete;
        } catch (const std::exception& ex) {
            if (job->state == State::Stopping)
                job->state = State::Cancelled;
            else {
                job->error = ex.what();
                job->state = State::Failed;
            }
        }
    } else if (job->state == State::Stopping)
        job->state = State::Cancelled;
    else if (job->state != State::Failed) {
        start();
        return {};
    }
    jobs_.pop_front();
    last_ = job;
    start();
    return job;
}
}  // namespace retas::studio
