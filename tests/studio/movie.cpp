#include "movie_export.hpp"
#include "support.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <thread>
#include <iostream>
using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto animation = ScoreBank::Derived;
using State = MovieStatus::State;
const std::array<MotionTrack, 1> tracks{{{animation, 0}}};
void drain(MovieQueue& queue) {
    const auto start = std::chrono::steady_clock::now();
    while (queue.busy()) {
        queue.poll();
        if (std::chrono::steady_clock::now() - start > std::chrono::seconds(45)) {
            for (auto& job : queue.jobs())
                job->stop();
            throw std::runtime_error("Export did not finish");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
void finished(const MovieStatus& output) {
    if (output.state != State::Complete)
        throw std::runtime_error(output.error.empty() ? "Export incomplete" : output.error);
    require(output.frames == output.total && fs::file_size(output.file) > 0, "unpublished frames");
}
Project sample(int width = 320, int height = 180) {
    CutSpec spec;
    spec.name = "Scene";
    spec.width = width;
    spec.height = height;
    spec.frames = 24;
    spec.fps = 24;
    spec.hold = 6;
    spec.drawings = 2;
    spec.vector = false;
    auto p = Project::create_cut(spec);
    int count = 0;
    for (const auto& drawing : p.drawings()) {
        auto* layer = drawing.document->data.active_plane();
        auto color = count++ ? Pixel::rgba8(15, 210, 35) : Pixel::rgba8(210, 15, 25);
        for (int y = 0; y < height / 2; ++y)
            for (int x = 0; x < width / 2; ++x)
                layer->raster->set_pixel(x, y, color);
        layer->pixels_changed = true;
    }
    set_exposure(*p.sheet(), animation, 0, 12, {Mark::Blank, {}}, p.encoding());
    set_exposure(*p.sheet(), animation, 0, 18, {Mark::Drawing, "1"}, p.encoding());
    return p;
}
MediaClip tone(const fs::path& path) {
    std::ofstream f(path, std::ios::binary);
    constexpr auto rate = media::rate;
    auto le = [&](std::uint32_t v, int n = 4) {
        for (int i = 0; i < n; ++i)
            f.put(char(v >> (8 * i)));
    };
    f.write("RIFF", 4);
    le(36 + 4 * rate);
    f.write("WAVEfmt ", 8);
    le(16);
    le(1, 2);
    le(2, 2);
    le(rate);
    le(rate * 4);
    le(4, 2);
    le(16, 2);
    f.write("data", 4);
    le(rate * 4);
    for (int i = 0; i < rate; ++i) {
        le(std::uint16_t(std::int16_t(16000 * std::sin(2 * 3.141592653589793 * 440 * i / rate))), 2);
        le(0, 2);
    }
    f.close();
    require(f.good(), "wave generation");
    MediaClip clip;
    clip.name = "Tone";
    clip.file = path;
    clip.info = media::inspect(path);
    clip.start = 8;
    clip.trim = 1;
    clip.gain = .5;
    return clip;
}
void compare(const fs::path& file, int width, int height, std::size_t first, std::size_t count, bool sound) {
#if defined(__APPLE__)
    auto reader = media::open(file);
    auto info = reader->info();
    require(int(info.width) == width && int(info.height) == height && info.audio == sound &&
                std::lround(info.seconds * 24) == long(count),
            "MP4 dimensions, timing or audio");
    for (std::size_t i = 0; i < count; ++i) {
        auto frame = reader->video((i + .25) / 24.);
        require(bool(frame), "unreadable frame");
        auto pixel = frame->rgba.data() + (std::size_t(height / 4) * width + width / 4) * 4;
        const auto t = first + i;
        if (t < 6 || t >= 18)
            require(pixel[0] > pixel[1] && pixel[0] > pixel[2], "red exposure or repeated hold missing");
        else if (t < 12)
            require(pixel[1] > pixel[0] && pixel[1] > pixel[2], "green exposure missing");
        else
            require(pixel[0] == pixel[1] && pixel[1] == pixel[2] && pixel[0] > pixel[3] / 2,
                    "blank did not retain time");
    }
    if (!sound)
        return;
    // Reference starts at project frame 8, including a non-zero export origin.
    auto energy = [&](int n) {
        std::array<float, 1024> a{};
        reader->audio((n - int(first)) * media::rate / 24 + 500, a);
        double sum = 0;
        for (auto x : a)
            sum += double(x) * x;
        return sum;
    };
    require(energy(10) > energy(5), "audio offset or mute handling");
#else
    const auto data = read_file(file);
    require(data.size() > 12 && std::string(data.begin() + 4, data.begin() + 8) == "ftyp", "MP4 signature");
#endif
}
void camera_exports(const fs::path& root, const fs::path& worker) {
    using enum StageAxis;
    auto p = sample();
    TimelineStage stage;
    StageNode a;
    a.title = "A";
    auto a_id = stage.add(a);
    auto lens = stage.group(std::array{a_id}, "Camera", 160, 90);
    auto& camera = *stage.find(lens);
    camera.motion[PositionX].set({0, 80, Interpolation::Linear});
    camera.motion[PositionX].set({5, 240, Interpolation::Hold});
    camera.motion[PositionY].base = 45;
    p.set_stage(stage);
    CachePolicy policy;
    policy.directory = root / "camera-cache";
    auto cache = std::make_shared<FrameStore>(policy);
    cache->register_project(p);
    auto capture = [&] { return MoviePlan::capture(p, tracks, 0, 5, {}, cache, {}); };
    MovieQueue queue;
    auto plan = capture();
    require(plan.artwork.result.width == 160 && plan.artwork.result.height == 90 && plan.keys.size() == 6 &&
                plan.keys[0] != plan.keys[1] && plan.artwork.result.unique[3].samples[0].inverse[2] == 96,
            "camera motion reused a stationary cel or lost the gate");
    auto shot = queue.submit(std::move(plan), {root / "shot.mp4"}, worker, 2);
    auto duplicate = queue.submit(capture(), {root / "shot-repeat.mp4"}, worker, 2);
    MoviePreferences display;
    display.timeline = true;
    auto shared = MoviePlan::capture(p, tracks, 0, 5, display, cache, {}, {}, &stage);
    const auto& frames = shared.artwork.result;
    require(frames.paper && frames.width == 320 && frames.height == 180 && frames.paper->gate == Rect{80, 45, 160, 90},
            "a camera replaced the logical workspace paper");
    require(frames.unique[0].samples[0].inverse[2] == -80 && frames.unique[5].samples[0].inverse[2] == 80,
            "the gate followed the moving source");
    auto workspace = queue.submit(std::move(shared), {root / "workspace.mp4"}, worker, 2);
    auto repeated = queue.submit(MoviePlan::capture(p, tracks, 0, 5, display, cache, {}, {}, &stage),
                                 {root / "workspace-repeat.mp4"}, worker, 2);
    camera.motion[PositionX].set({5, 80});
    p.set_stage(stage);
    auto parked = capture();
    require(parked.keys.size() == 1, "static camera recomposed an unchanged hold");
    auto still = queue.submit(std::move(parked), {root / "locked.mp4"}, worker, 2);
    drain(queue);
    for (auto& result : {shot, duplicate, still, workspace, repeated})
        finished(*result);
    require(repeated->reused == 6, "workspace export did not reuse the six logical exposures");
    require(duplicate->reused == 6 && still->reused == 1, "per-frame camera cache did not reuse equal transforms");
#ifdef __APPLE__
    auto decoder = media::open(shot->file);
    auto workspace_decoder = media::open(workspace->file);
    for (int frame : {0, 3, 5}) {
        auto pixels = decoder->video((frame + .25) / 24.);
        require(pixels && pixels->width == 160 && pixels->height == 90, "encoded camera gate");
        auto preview = workspace_decoder->video((frame + .25) / 24.);
        require(preview && preview->width == 160 && preview->height == 90, "workspace export lost camera crop");
        for (auto x : {24, 130}) {
            const auto i = 4 * (160 * 43 + x);
            require(std::abs(int(pixels->rgba[i]) - int(preview->rgba[i])) < 10 &&
                        std::abs(int(pixels->rgba[i + 1]) - int(preview->rgba[i + 1])) < 10,
                    "workspace exposure and camera export disagree inside the crop");
        }
        auto red = [&](int x) {
            auto px = pixels->rgba.data() + 4 * (pixels->width * 43 + x);
            return px[0] > px[1] + 70;
        };
        require(red(24) == (frame < 5) && red(130) == (frame == 0),
                "camera movie used an incorrect per-frame exposure");
    }
#endif
}
void independent_cameras() {
    using enum StageAxis;
    TimelineStage stage;
    auto lane = [&](int i) {
        StageNode n;
        n.row = i;
        n.title = "track";
        return stage.add(n);
    };
    auto bg = lane(0), a = lane(1), b = lane(2);
    auto first = stage.group(std::array{a}, "A1");
    auto c1 = stage.group(std::array{first}, "L1", 4, 4);
    auto c2 = stage.group(std::array{b}, "L2", 4, 4);
    stage.find(c1)->value(PositionX, 0, 2, true, Interpolation::Hold);
    stage.find(c1)->value(PositionX, 2, 4, true);
    stage.find(c2)->value(PositionX, 0, 6, false);
    auto pose = [&](StageId id, int frame) { return stage.sample(stage.find(id), frame, 8, 4); };
    auto source = std::vector<PreviewPixel>(32);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 8; ++x)
            source[8 * y + x] = {std::uint8_t(20 * x), 80, 175, 255};
    std::array<PreviewPixel, 16> output{};
    auto sample = [&](StageSample sample) {
        resample_exposure(source, 8, 4, output, 4, 4, sample);
        return output[5];
    };
    require(sample(pose(bg, 1)).r == 60 && sample(pose(a, 0)).r == 20 && sample(pose(b, 0)).r == 100 &&
                sample(pose(a, 2)).r == 60 && pose(bg, 0) == pose(bg, 2) && pose(b, 0) == pose(b, 2),
            "nested cameras moved another branch or stationary background");
    const ExposurePaper workspace{8, 4, {2, 0, 4, 4}};
    auto placed = [&](StageId id, int frame) {
        return workspace.sample(stage, stage.find(id), frame, 8, 4).placement().map({4, 2});
    };
    require(placed(bg, 0) == ContinuousViewPoint{4, 2} && placed(bg, 2) == placed(bg, 0) &&
                placed(a, 0) == ContinuousViewPoint{6, 2} && placed(a, 2) == ContinuousViewPoint{4, 2} &&
                placed(b, 0) == ContinuousViewPoint{2, 2} && placed(b, 2) == placed(b, 0),
            "workspace camera moved the gate or a separate track");
    stage.find(first)->value(PositionX, 0, .5, false);
    require(std::abs(int(sample(pose(a, 2)).r) - 50) <= 1, "bicubic half-pixel interpolation of a linear ramp");
    stage.find(c2)->value(Angle, 0, 90, false);
    auto turning = sample(pose(b, 0));
    require(turning.r == 120 && turning.a == 255, "camera rotation failed to pivot at the gate center");
    stage.find(c1)->value(Opacity, 0, 50, false);
    require(std::abs(int(sample(pose(a, 2)).a) - 128) <= 1, "camera opacity not applied exactly once");
    auto duplicate = stage;
    refused([&] { stage.move(std::array{c1}, c2); }, "nested camera accepted");
    require(stage == duplicate, "rejected nesting changed the tree");
    refused([&] { stage.move(std::array{c1}, first); }, "cyclic group accepted");
    auto empty = stage;
    empty.dissolve(c1);
    empty.dissolve(c2);
    require(!empty.camera() && empty.find(first)->parent == 0 && empty.find(a)->parent == first,
            "ungroup removed a drawing or its own subgroup");
}
void timeline_exports(const fs::path& root, const fs::path& worker) {
    auto p = sample();
    const auto red = p.drawings()[0].id, green = p.drawings()[1].id;
    require(p.display_as(0, 0, FilmStage::Supervisor, green), "timeline replacement");
    CachePolicy policy;
    policy.directory = root / "timeline-cache";
    auto cache = std::make_shared<FrameStore>(policy);
    cache->register_project(p);
    MovieQueue queue;
    MoviePreferences options;
    auto submit = [&](std::string name, DrawingId expected, std::span<const ExposureStyle> styles = {}) {
        auto plan = MoviePlan::capture(p, tracks, 0, 2, options, cache, {}, styles);
        require(plan.artwork.result.unique.front().drawings == std::vector<DrawingId>{expected},
                "incorrect exposure captured for export");
        return queue.submit(std::move(plan), {root / name}, worker, 2);
    };
    auto source = submit("original.mp4", red);
    options.timeline = true;
    auto playback = submit("preview.mp4", green);
    const ExposureStyle style[]{{animation, 55, PreviewReferenceMode::Monotone, 0x0000ff}};
    auto tinted = submit("tint.mp4", green, style);
    auto same = submit("repeat.mp4", green, style);
    require(p.display_as(0, 0, FilmStage::Animation, red), "clear timeline override");
    drain(queue);
    for (const auto& video : {source, playback, tinted, same})
        finished(*video);
    require(same->reused > 0 && !tinted->reused, "timeline style missing from the exposure cache key");
#ifdef __APPLE__
    auto pixel = [&](const MovieStatus& movie) {
        auto image = media::open(movie.file)->video(.01);
        require(image && image->width == 320 && image->height == 180, "timeline export frame size");
        auto px = image->rgba.data() + (45 * image->width + 80) * 4;
        return std::array<int, 3>{px[0], px[1], px[2]};
    };
    auto original = pixel(*source), override = pixel(*playback), style_frame = pixel(*tinted);
    require(original[0] > original[1] + 70 && override[1] > override[0] + 70 && style_frame[2] > style_frame[0] + 25 &&
                style_frame[0] > 80 && style_frame[1] > 80 && pixel(*same) == style_frame,
            "movie pixels lost the override, tint, opacity or cached style");
#endif
}
void verify(const fs::path& root, const fs::path& worker) {
    auto p = sample();
    MoviePreferences opt;
    require(!opt.range && !opt.sound && !opt.underlay && opt.ask, "initial preview options");
    auto audio = tone(root / "timing.wav");
    p.media().add(audio);
    auto silent = audio;
    silent.file = root / "unavailable.wav";
    silent.muted = true;
    p.media().add(silent);
    CachePolicy policy;
    policy.directory = root / "frames";
    auto cache = std::make_shared<FrameStore>(policy);
    cache->register_project(p);
    auto snap = [&](std::size_t a = 0, std::size_t b = 23) {
        return MoviePlan::capture(p, tracks, a, b, opt, cache, {});
    };
    MovieQueue queue;
    auto first = queue.submit(snap(), {root / "movie.mp4"}, worker, 2);
    opt.sound = true;
    auto second = queue.submit(snap(4, 16), {root / "movie.mp4"}, worker, 2);
    auto pending = queue.submit(snap(), {root / "never.avi"}, worker, 2);
    require(pending->stop(), "queued cancellation refused");
    // Edit the live sheet and drawing after posting. Both outputs must use
    // the captured red/green/blank timing and original tile contents.
    set_exposure(*p.sheet(), animation, 0, 6, {Mark::Blank, {}}, p.encoding());
    p.active().document->data.active_plane()->raster->set_pixel(80, 45, Pixel::rgba8(0, 0, 255));
    drain(queue);
    finished(*first);
    finished(*second);
    require(second->file.filename() == "movie (2).mp4" && second->reused > 0, "numbering or warm exposure reuse");
    require(pending->state == State::Cancelled && !fs::exists(pending->file), "cancelled movie published");
    compare(first->file, 320, 180, 0, 24, false);
    compare(second->file, 320, 180, 4, 13, true);
    const auto previous = read_file(first->file);
    auto clash = queue.submit(snap(), {first->file, false}, worker, 1);
    drain(queue);
    require(clash->state == State::Failed && read_file(first->file) == previous, "existing video was replaced");
    auto cancel = queue.submit(snap(), {root / "cancel.mkv"}, worker, 1);
    require(cancel->stop(), "active cancellation refused");
    drain(queue);
    require(cancel->state == State::Cancelled && !fs::exists(cancel->file), "active cancellation left a movie");
    auto uneven = sample(321, 179);
    uneven.media().add(audio);
    for (auto ext : {".mp4", ".mkv", ".avi"}) {
        const auto target = root / ("odd" + std::string(ext));
        auto job = queue.submit(MoviePlan::capture(uneven, tracks, 0, 23, opt, cache, {}), {target}, worker, 2);
        drain(queue);
        finished(*job);
        if (target.extension() == ".mp4")
            compare(target, 321, 179, 0, 24, true);
        else {
            auto b = read_file(target);
            if (target.extension() == ".avi")
                require(std::string(b.begin(), b.begin() + 4) == "RIFF", "AVI signature");
            else
                require(b[0] == 0x1a && b[1] == 0x45 && b[2] == 0xdf && b[3] == 0xa3, "MKV header");
        }
    }
    require(
        std::ranges::none_of(fs::directory_iterator(root),
                             [](auto& file) { return file.path().filename().string().starts_with(".star-movie-"); }),
        "staging files retained");
}
}  // namespace
int main(int argc, char** argv) try {
    require(argc == 2, "supply the render worker");
    Temporary tmp;
    verify(tmp.path, fs::absolute(argv[1]));
    independent_cameras();
    camera_exports(tmp.path, fs::absolute(argv[1]));
    timeline_exports(tmp.path, fs::absolute(argv[1]));
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
