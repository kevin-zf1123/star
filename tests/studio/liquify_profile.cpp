#include "retas/studio/stroke_queue.hpp"
#include "retas/layer_plane.hpp"
#include "retas/brush/dga.hpp"
#include "../../src/tools/liquify_stack.hpp"
#include "support.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <thread>
#include <numeric>

using namespace retas;
using namespace retas::studio;

namespace {
using C = std::chrono::steady_clock;
double ms(C::duration t) {
    return std::chrono::duration<double, std::milli>(t).count();
}
struct Series {
    std::vector<double> data;
    void log(std::string_view label) {
        if (data.empty())
            return;
        std::ranges::sort(data);
        std::cout << " " << label << "=" << data[data.size() / 2] << "/" << data[int((data.size() - 1) * .95)] << "/"
                  << data.back();
    }
};
auto geometry(const DocumentData& d) {
    auto& layer = d.layers.at(d.current_layer);
    return brush::drawing_strokes(layer, layer.current_plane);
}
Project build(int width, int height, int n, bool material, bool mixed) {
    auto project = Project::create(width, height, 200, 1, true);
    auto& doc = *project.active().document;
    auto y = height / 2.;
    for (int j = 0; j < n; ++j) {
        StrokeOptions o;
        auto row = y + (j - (n - 1) * .5) * 13;
        if (!material) {
            o.tool = Tool::Figure;
            o.process = ProcessSettings::from(*recipe("studio/figures/line"));
            o.input_path =
                std::make_shared<const std::vector<ToolPoint>>(std::vector<ToolPoint>{{8., row}, {width - 8., row}});
        } else {
            o.tool = Tool::Ink;
            o.ink_style = brush::builtins()[1].style;
            o.ink_title = "Ink";
        }
        Gesture g(project, o, {{8., row}, .84});
        if (material)
            for (int x = 40; x < width - 10; x += 24)
                g.feed({{double(x), row + 7 * std::sin(x * .01)}, .78});
        require(g.finish({{width - 8., row}, .8}), "stroke setup failed");
    }
    if (mixed) {
        auto l = make_layer(doc.data.base, {});
        auto& pixels = *l.planes.at(l.current_plane).raster;
        for (int x = 0; x < width; ++x)
            pixels.set_pixel(x, int(y), Pixel::rgba8(255, 36, 19));
        doc.data.layers.push_back(std::move(l));
    }
    return project;
}
void bench(int w, int h, int dia, int packets, int lines, bool material, bool mixed, int hz) {
    auto project = build(w, h, lines, material, mixed);
    auto& doc = *project.active().document;
    StrokeOptions o;
    o.tool = Tool::Liquify;
    o.process = ProcessSettings::from(*recipe("studio/liquify/push"));
    o.process.diameter = dia;
    o.process.scope = mixed ? 3 : 0;
    o.process.gpu = false;
    auto original = geometry(doc.data);
    auto pt = [=](int i) {
        const double t = double(i) / packets;
        return VectorBrushStrokeSample{{w * .5 + dia * (t - .54), h * .5 + dia * .088 * std::sin(4 * t)}, .8};
    };
    auto spans = [](auto& lines) {
        return std::accumulate(lines.begin(), lines.end(), std::size_t{},
                               [](std::size_t n, auto& line) { return n + line.spans.size(); });
    };
    Series ink, display, arrival, submit;
    std::cout << w << "x" << h << " tip=" << dia << " packets=" << packets << " input_lines=" << lines
              << " textured=" << material << " mixed=" << mixed << " hz=" << hz << " spans=" << spans(original)
              << std::flush;
    const auto initial = doc.state_generation();
    std::size_t shown = 0;
    double first = 0, last = 0;
    StrokeQueue queue;
    auto begin = C::now();
    if (hz > 0) {
        std::vector<C::time_point> events{begin};
        auto q = queue.begin(project, o, pt(0), {}, "Warp");
        int i = 1;
        for (;;) {
            auto t = C::now();
            if (i <= packets && t >= begin + std::chrono::nanoseconds(std::int64_t(i) * 1'000'000'000 / hz)) {
                events.push_back(t);
                if (i == packets)
                    q->end(pt(i));
                else
                    q->feed(pt(i));
                ++i;
                submit.data.push_back(ms(C::now() - t));
            }
            auto u = q->poll(project);
            if (!u) {
                if (t - begin > std::chrono::seconds(60))
                    throw std::runtime_error("worker did not finish");
                std::this_thread::sleep_for(std::chrono::microseconds(100));
                continue;
            }
            require(u->packets > 0 && u->packets <= events.size(), "wrong packet count");
            if (u->patch) {
                if (!shown)
                    first = ms(C::now() - begin);
                ++shown;
                arrival.data.push_back(ms(C::now() - events[u->packets - 1]));
            }
            ink.data.push_back(u->work_ms);
            display.data.push_back(u->display_ms);
            if (u->complete) {
                require(u->changed && u->packets == std::size_t(packets) + 1, "incomplete stroke");
                last = ms(C::now() - events.back());
                break;
            }
            require(doc.state_generation() == initial, "preview touched history");
        }
    } else {
        LiquifyStack stack(doc, o, pt(0), {});
        for (int k = 1; k <= packets; ++k) {
            auto t = C::now();
            stack.append(pt(k), false);
            auto a = C::now();
            stack.flush(k == packets);
            ink.data.push_back(ms(a - t));
            display.data.push_back(ms(C::now() - a));
        }
        require(stack.commit(doc), "empty stroke");
    }
    auto result = geometry(doc.data);
    std::cout << " output_spans=" << spans(result) << " shown=" << shown << " first_ms=" << first << " up_ms=" << last
              << " total_ms=" << ms(C::now() - begin);
    require(original.size() == result.size() && result != original, "geometry changed count or did not move");
    submit.log("submit");
    ink.log(hz ? "geometry" : "input");
    display.log(hz ? "composite" : "fit");
    arrival.log("age");
    std::cout << std::endl;
    doc.undo();
    require(geometry(doc.data) == original, "undo mismatch");
    doc.redo();
    require(geometry(doc.data) == result, "redo mismatch");
}
}  // namespace
int main(int argc, char** argv) try {
    std::cout << std::setprecision(3) << std::fixed;
    if (argc == 9)
        bench(std::stoi(argv[1]), std::stoi(argv[2]), std::stoi(argv[3]), std::stoi(argv[4]), std::stoi(argv[5]),
              bool(std::stoi(argv[6])), bool(std::stoi(argv[7])), std::stoi(argv[8]));
    else
        for (int dia : {32, 192, 512})
            for (int n : {1, 8})
                bench(2520, 1680, dia, 64, n, false, n > 1, 125);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << std::endl;
    return 1;
}
