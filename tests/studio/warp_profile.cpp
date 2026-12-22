#include "retas/studio/stroke_queue.hpp"
#include "../../src/tools/warp_stroke.hpp"
#include "../../src/studio/render/warp_gpu.hpp"
#include "retas/studio/render.hpp"
#include "support.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string_view>
#include <thread>
#include <numeric>
#include <iomanip>

using namespace retas;
using namespace retas::studio;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
namespace {
double ms(Clock::duration t) {
    return std::chrono::duration<double, std::milli>(t).count();
}
struct Timings {
    std::vector<double> values;
    void add(Clock::duration t) { values.push_back(ms(t)); }
    void print(const char* name) {
        if (values.empty())
            return;
        std::sort(values.begin(), values.end());
        auto percentile = [&](double p) { return values.at(std::size_t(std::ceil(p * values.size())) - 1); };
        std::cout << " " << name << "=" << percentile(.5) << "/" << percentile(.95) << "/" << values.back();
    }
};
void paper(Raster& r, int center_x, int center_y, int size) {
    const int right = std::min(r.width, center_x + size + 200);
    for (int y = std::max(0, center_y - size); y < std::min(r.height, center_y + size); ++y)
        for (int x = std::max(0, center_x - size - 200); x < right;) {
            auto row = r.writable_row8(x, y);
            int n = std::min(row.count, right - x);
            for (int i = 0; i < n; ++i) {
                row.r[i] = (x + i + 7 * y) & 255;
                row.g[i] = y & 255;
                row.b[i] = ((x + i) ^ y) & 255;
                row.a[i] = 128 + ((x + i + y) & 127);
            }
            x += n;
        }
}
VectorBrushStrokeSample point(int i, int n, int x, int y) {
    auto a = double(i) * 6.283185307179586 / std::max(1, n);
    return {{x + 100 * std::cos(a), y + 56 * std::sin(2 * a)}, .6 + .33 * std::cos(a)};
}
void verify_stroke() {
    auto sampler = std::make_shared<WarpSampler>(true);
    constexpr int moves = 125, diameter = 384;
    unsigned checked = 0, previews = 0;
    for (const auto& item : recipes()) {
        if (item.tool != Tool::Liquify)
            continue;
        auto project = Project::create(2520, 1680, 200, 1, false);
        auto& doc = *project.active().document;
        // Alternate between the middle and a corner where the brush crosses
        // the page boundary. Exercise a selection in both positions.
        const bool edge = checked % 2;
        const int x = edge ? 125 : 1260, y = edge ? 112 : 840;
        paper(*doc.data.active_plane()->raster, x, y, diameter);
        if (checked == 1 || checked == 4)
            doc.region_selection = rectangle_selection({x - 80, y - 100, 267, 230});
        auto original = *doc.data.active_plane()->raster;
        StrokeOptions opt;
        opt.tool = item.tool;
        opt.process = ProcessSettings::from(item);
        opt.process.diameter = diameter;
        opt.process.automatic = false;
        opt.process.gpu = true;
        opt.process.parallel = true;
        opt.process.anti_alias = true;
        opt.process.pressure = true;
        opt.tablet = true;
        auto sample = [&](int i) { return point(i, moves, x, y); };
        WarpStroke accelerated(doc, opt, sample(0), sampler);
        opt.process.gpu = false;
        WarpStroke cpu(doc, opt, sample(0));
        opt.process.parallel = false;
        WarpStroke uninterrupted(doc, opt, sample(0));
        auto result = [](const WarpStroke& stroke) -> const Raster& { return *stroke.data().active_plane()->raster; };
        auto verify = [&](bool equal, int i, std::string_view phase) {
            if (!equal)
                throw std::runtime_error(std::string(item.id) + " " + std::string(phase) + " at sample " +
                                         std::to_string(i));
        };
        for (int i = 1; i <= moves; ++i) {
            auto p = sample(i);
            accelerated.append(p);
            cpu.append(p);
            uninterrupted.append(p);
            if (i != 1 && i % 5 != 0 && i != moves)
                continue;
            accelerated.flush(i == moves);
            cpu.flush(i == moves);
            verify(result(accelerated).same_pixels(result(cpu)), i, "GPU and CPU pixels differ");
            ++previews;
        }
        uninterrupted.flush(true);
        if (!accelerated.accelerated())
            throw std::runtime_error(std::string(item.id) + " did not use GPU " + sampler->fallback());
        verify(result(accelerated).same_pixels(result(uninterrupted)), moves, "preview cadence changed result");
        verify(doc.data.active_plane()->raster->same_pixels(original), moves, "preview changed document");
        verify(accelerated.commit(doc), moves, "commit rejected");
        verify(doc.data.active_plane()->raster->same_pixels(result(cpu)), moves, "commit pixels differ");
        doc.undo();
        verify(doc.data.active_plane()->raster->same_pixels(original), moves, "undo pixels differ");
        doc.redo();
        verify(doc.data.active_plane()->raster->same_pixels(result(cpu)), moves, "redo pixels differ");
        ++checked;
        std::cout << "device=" << sampler->device() << " tool=" << item.id << " matched" << std::endl;
    }
    require(checked != 0, "no liquify tools");
    std::cout << "tools=" << checked << " paired_previews=" << previews << std::endl;
}
void bench(int w, int h, int diameter, int count, int gpu, bool threaded, int hz, int repeats) {
    auto project = Project::create(w, h, 200, 1, false);
    auto& doc = *project.active().document;
    paper(*doc.data.active_plane()->raster, w / 2, h / 2, diameter);
    auto original = *doc.data.active_plane()->raster;
    StrokeOptions o;
    o.tool = Tool::Liquify;
    o.process = ProcessSettings::from(*recipe("studio/liquify/push"));
    o.process.diameter = diameter;
    o.process.gpu = bool(gpu);
    o.process.automatic = gpu == 2;
    o.process.parallel = threaded;
    o.process.pressure = true;
    o.tablet = true;
    auto sampler = std::make_shared<WarpSampler>(gpu);
    StrokeQueue queue;
    auto pt = [&](int i) { return point(i, count, w / 2, h / 2); };
    if (gpu) {
        std::vector<std::uint32_t> a(256, 0x44332211), b(256);
        std::vector<SamplePoint> q(256);
        auto t = Clock::now();
        sampler->sample(a, 16, 16, q, b);
        if (!sampler->accelerated())
            throw std::runtime_error("no GPU: " + sampler->fallback());
        std::cout << "device=" << sampler->device() << " init_ms=" << ms(Clock::now() - t) << std::endl;
    }
    for (int run = 0; run < repeats; ++run) {
        std::cout << "run=" << run << " size=" << w << "x" << h << " diameter=" << diameter << " gpu=" << gpu
                  << " threads=" << threaded << " hz=" << hz << " packets=" << count + 1;
        Timings submit, process, render, delivery, composite;
        auto started = Clock::now();
        if (!hz) {
            WarpStroke stroke(doc, o, pt(0), sampler);
            std::size_t blocks = 0;
            for (int i = 1; i <= count; ++i) {
                auto start = Clock::now();
                stroke.append(pt(i));
                auto sent = Clock::now();
                auto roi = stroke.flush(i == count);
                submit.add(sent - start);
                process.add(Clock::now() - sent);
                blocks += roi.size();
            }
            std::cout << " changed_regions=" << blocks << " gpu_used=" << stroke.accelerated();
            require(stroke.commit(doc), "empty displacement");
        } else {
            std::vector<Clock::time_point> sent;
            auto stroke = queue.begin(project, o, pt(0), {}, "Pan");
            sent.push_back(started);
            submit.add(Clock::now() - started);
            int next = 1, frames = 0;
            unsigned cpu_batches = 0, gpu_batches = 0;
            std::size_t used = 0, bytes = 0;
            std::map<TileCoord, std::shared_ptr<const TilePatch>> live;
            std::vector<std::uint8_t> view;
            double first = 0, last = 0;
            while (true) {
                const auto now = Clock::now();
                if (next <= count && now >= started + std::chrono::nanoseconds(std::int64_t(next) * 1000000000 / hz)) {
                    sent.push_back(now);
                    if (next == count)
                        stroke->end(pt(next));
                    else
                        stroke->feed(pt(next));
                    ++next;
                    submit.add(Clock::now() - now);
                }
                auto update = stroke->poll(project);
                if (!update) {
                    if (next > count && now - sent.back() > 60s)
                        throw std::runtime_error("queue timeout");
                    std::this_thread::sleep_for(100us);
                    continue;
                }
                cpu_batches = update->cpu_batches;
                gpu_batches = update->gpu_batches;
                used = update->packets;
                require(used && used <= sent.size(), "invalid input count");
                if (update->patch) {
                    auto begin = Clock::now();
                    auto show = [&](std::span<const PreviewPixel> pixels) {
                        if (pixels.empty())
                            return;
                        view.resize(pixels.size() * 4);
                        display_rgba(pixels, view, {});
                        bytes += view.size();
                    };
                    show(update->patch->pixels);
                    for (auto& [id, tile] : update->patch->tiles) {
                        if (live[id] == tile)
                            continue;
                        live[id] = tile;
                        show(tile->pixels);
                    }
                    auto at = Clock::now();
                    if (!frames)
                        first = ms(at - started);
                    ++frames;
                    render.add(at - begin);
                    delivery.add(at - sent[used - 1]);
                }
                process.values.push_back(update->work_ms);
                composite.values.push_back(update->display_ms);
                if (update->complete) {
                    require(update->changed && used == std::size_t(count + 1), "worker dropped packets or stroke");
                    last = ms(Clock::now() - sent.back());
                    break;
                }
            }
            std::cout << " updates=" << frames << " display_bytes=" << bytes << " first_ms=" << first
                      << " up_ms=" << last << " cpu_total=" << cpu_batches << " gpu_total=" << gpu_batches;
        }
        std::cout << " elapsed_ms=" << ms(Clock::now() - started);
        submit.print("input");
        process.print(hz ? "worker" : "resample");
        composite.print("composite");
        render.print("to_rgba");
        delivery.print("newest_to_rgba");
        std::cout << std::endl;
        doc.undo();
        require(original.same_pixels(*doc.data.active_plane()->raster), "profile stroke undo mismatch");
    }
}
}  // namespace
int main(int argc, char** argv) try {
    const bool verify = argc == 2 && std::string_view(argv[1]) == "--verify-stroke";
    if (!verify && argc != 9) {
        std::cerr << "--verify-stroke | width height diameter moves gpu parallel input_hz_or_zero repeat\n";
        return 2;
    }
    std::cout << std::fixed << std::setprecision(3);
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        throw std::runtime_error(SDL_GetError());
    struct Exit {
        ~Exit() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }
    } exit;
    if (verify) {
        verify_stroke();
        return 0;
    }
    bench(std::stoi(argv[1]), std::stoi(argv[2]), std::stoi(argv[3]), std::stoi(argv[4]), std::stoi(argv[5]),
          std::stoi(argv[6]), std::stoi(argv[7]), std::stoi(argv[8]));
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
