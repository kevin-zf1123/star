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
    require(std::ranges::none_of(
                fs::directory_iterator(root),
                [](auto& file) { return file.path().filename().string().starts_with(".star-movie-"); }),
            "staging files retained");
}
} // namespace
int main(int argc, char** argv) try {
    require(argc == 2, "supply the render worker");
    Temporary tmp;
    verify(tmp.path, fs::absolute(argv[1]));
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
