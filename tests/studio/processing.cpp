#include "retas/studio/stroke_queue.hpp"
#include "../../src/studio/project/stroke_surface.hpp"
#include "../../src/tools/process_geometry.hpp"
#include "../../src/tools/closed_fill.hpp"
#include "../../src/tools/gradient.hpp"
#include "../../src/tools/layer_actions.hpp"
#include "../../src/studio/project/transform_art.hpp"
#include "../../src/tools/warp_stroke.hpp"
#include "../../src/canvas/stroke_projection.hpp"
#include "../../src/canvas/parallel.hpp"
#include "../../src/tools/vector/vector_sweep.hpp"
#include "../../src/vector/edit/vector_graph_edit.hpp"
#include "../../src/tools/brush/reference.hpp"
#include "../../src/document/selection/selection_raster.hpp"
#include "../../src/document/selection/clipboard_stack.hpp"
#include "retas/brush/archive.hpp"
#include "retas/brush/dga.hpp"
#include "retas/brush/pressure.hpp"
#include "retas/brush/engine.hpp"
#include "retas/layer_plane.hpp"
#include "retas/retas_resources.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "support.hpp"
#include <iomanip>
#include <thread>
#include <algorithm>
#include <iostream>
#include <set>
#include <cmath>

using namespace retas;
using namespace retas::studio;
using namespace std::chrono_literals;
namespace {
StrokeOptions options(std::string_view id) {
    auto* entry = recipe(id);
    require(entry != nullptr, "missing input/output pair");
    StrokeOptions o;
    o.tool = entry->tool;
    o.process = ProcessSettings::from(*entry);
    o.color = 0xffff00000000ffffull;
    o.secondary_color = 0xffffffff00000000ull;
    o.pen.input_platform = desktop_input_platform;
    o.ink_title = entry->title;
    return o;
}
StrokeQueue::Update edit(Project& p, StrokeOptions o, std::vector<ToolPoint> path, bool geometry = true) {
    StrokeQueue q;
    auto packet = [](auto v) { return VectorBrushStrokeSample{{v.x, v.y}, v.pressure}; };
    if (geometry)
        o.input_path = std::make_shared<const std::vector<ToolPoint>>(path);
    auto stroke = q.begin(p, o, packet(path.front()), {}, "Tool");
    if (!geometry)
        for (std::size_t k = 1; k + 1 < path.size(); ++k)
            stroke->feed(packet(path[k]));
    stroke->end(packet(path.back()));
    const auto deadline = std::chrono::steady_clock::now() + 20s;
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto update = stroke->poll(p); update && update->complete)
            return std::move(*update);
        std::this_thread::sleep_for(1ms);
    }
    throw std::runtime_error("stroke worker timeout");
}
// Recompose only the pixels handed to the presenter. A correct stored file
// alone would miss both a late first frame and dirty rectangles that trim a
// fractional edge, a shifted layer or the neighbour of a 256-pixel seam.
void quick_pixels() {
    const Rect page{0, 0, 538, 281};
    for (bool aa : {true, false})
        for (bool vector : {false, true}) {
            auto p = Project::create(page.width, page.height, 144, 1, vector);
            auto& doc = *p.active().document;
            auto& layer = doc.data.layers.at(doc.data.current_layer);
            layer.common.x = 7;
            layer.common.y = -3;
            if (!vector)
                layer.common.flags[2] = doc.data.active_plane()->common.flags[2] = 1;
            PreviewOptions display;
            display.drawing_vector_antialias = aa;
            auto image = [&](const DocumentData& d) {
                return PreviewScene(d, nullptr, nullptr, display).render_layers(page);
            };
            auto run = [&](StrokeOptions o, const ToolPath& path, bool shape = true) {
                o.live_antialias = aa;
                auto before = image(doc.data);
                auto shown = before;
                Document whole(doc.data);
                whole.region_selection = doc.region_selection;
                const auto report = edit(p, o, path, shape);
                const auto type =
                    std::to_string(int(o.tool)) + (aa ? " AA" : " pixel") + (vector ? " vector" : " raster");
                if (!report.changed || !report.patch || report.patch->tiles.empty())
                    throw std::runtime_error("No committed tiles for " + type);
                for (auto& [_, tile] : report.patch->tiles) {
                    auto r = tile->area;
                    for (int y = 0; y < r.height; ++y)
                        for (int x = 0; x < r.width; ++x)
                            shown.set_pixel(x + r.x, y + r.y, tile->pixels.at(std::size_t(y) * r.width + x));
                }
                const auto after = image(doc.data);
                if (shown.pixels() != after.pixels())
                    throw std::runtime_error("Delayed pixels outside patch for " + type);
                if (vector && shape) {
                    o.input_path = std::make_shared<ToolPath>(path);
                    require(apply_paths(whole, o), "native whole-layer construction failed");
                    auto lines = [](const DocumentData& d) {
                        const auto& owner = d.layers.at(d.current_layer);
                        return brush::drawing_strokes(owner, owner.current_plane);
                    };
                    if (lines(whole.data) != lines(doc.data) || image(whole.data).pixels() != after.pixels())
                        throw std::runtime_error("Retained geometry differs from whole-layer operation for " + type);
                }
                doc.undo();
                require(image(doc.data).pixels() == before.pixels(), "undo changed a different area");
                doc.redo();
                require(image(doc.data).pixels() == after.pixels(), "redo changed a committed edge");
            };
            auto s = options("studio/figures/line");
            s.line.pen_width_px = 4;
            s.line.in_on = 1;
            s.line.in_length_px = 37;
            s.line.out_on = 1;
            s.line.out_length_px = 29;
            s.tool = Tool::Line;
            run(s, {{18.5, 23.25}, {528, 260.875}});
            s.tool = Tool::Curve;
            run(s, {{31.625, 230.25}, {232.2, -127.25}, {526.5, 256.1}});
            run(options("studio/figures/bezier"), {{234, 26}, {378, 242}, {190, 233}, {400, 35}});
            if (vector) {
                StrokeOptions erase;
                erase.tool = Tool::Eraser;
                erase.eraser.width_px = 27;
                erase.eraser.vector_eraser_type = 0;
                run(erase, {{251, 19}, {263, 265}}, false);
            } else {
                auto box = ToolPath{{246, 162}, {271, 162}, {271, 202}, {246, 202}};
                run(options("studio/fillRegion/lasso"), box);
                auto paint = options("studio/fillRegion/active");
                paint.color = 0xffff0000ffff0000ull;
                run(paint, {{254, 193}});
                paint.tool = Tool::Bucket;
                paint.color = 0xffffffff00000000ull;
                paint.fill_over = true;
                run(paint, {{254, 193}}, false);
                paint.slide_fill = false;
                paint.color = 0xffffeeee00005555ull;
                run(paint, {{254, 193}}, false);
            }
        }
}

void filtered_line_art() {
    // Compare the actual colour bytes, including partial coverage at
    // crossings, against an independent full visibility-filtered composite.
    for (bool textured : {false, true}) {
        auto p = Project::create(580, 330, 144, 1, true);
        auto& doc = *p.active().document;
        auto& data = doc.data;
        const auto layer = std::size_t(data.current_layer);
        auto& l = data.layers.at(layer);
        l.common.x = 13;
        l.common.y = -9;
        const auto primary = std::size_t(l.current_plane);
        const auto color = std::size_t(std::ranges::find(l.planes, 0x21220001u, &Plane::family) - l.planes.begin());
        require(color < l.planes.size() && color != primary, "missing colour plane");
        p.select_plane(layer, primary);
        auto line = options("studio/figures/line");
        require(edit(p, line, {{40.5, 8.25}, {531, 280.5}}).changed, "main line");
        p.select_plane(layer, color);
        if (textured) {
            StrokeOptions pen;
            pen.tool = Tool::Ink;
            pen.ink_style = brush::builtins()[1].style;
            pen.ink_title = "Pencil";
            require(edit(p, pen, {{41, 250}, {209, 170}, {405, 80}, {537, 34}}, false).changed, "colour brush line");
        } else
            require(edit(p, line, {{42.25, 254}, {532, 27}}).changed, "colour outline");
        auto above = make_layer(data.base, {});
        above.planes.at(above.current_plane).raster->set_pixel(252, 141, Pixel::rgba8(52, 91, 36));
        doc.insert_layer(data.layers.size(), std::move(above), "Paint");
        PreviewOptions full;
        full.drawing_vector_antialias = true;
        auto fast = full;
        fast.retain_edit_buffers = true;
        const PreviewScene base(data, nullptr, {}, fast);
        for (auto visible : {1, 2, 3}) {
            auto filtered = data;
            filtered.layers.back().common.flags[1] = 0;
            auto& chosen = filtered.layers[layer].planes;
            chosen[primary].common.flags[1] = bool(visible & 1);
            chosen[color].common.flags[1] = bool(visible & 2);
            const PreviewScene reference(filtered, nullptr, {}, full);
            for (auto crop : {Rect{0, 0, 580, 330}, Rect{229, 93, 120, 63}, Rect{500, 281, 80, 49}}) {
                auto result = StrokeProjection::reference(base, data, filtered, crop, {});
                require(result.pixels() == reference.render_layers(crop).pixels(),
                        "filtered plane changed native coverage");
            }
        }
    }
}

void gradients() {
    const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255), green = Pixel::rgba8(0, 255, 0);
    auto p = Project::create(108, 65, 144, 1, false);
    auto& doc = *p.active().document;
    auto raster = [&]() -> Raster& { return *doc.data.active_plane()->raster; };
    auto o = options("studio/gradient/linear");
    auto& r = o.process.ramp;
    r.stops.insert(r.stops.begin() + 1, RampStop{.25, RampInk::Fixed, {0, 65535, 0}});
    std::vector<ToolPoint> line{{30.5, 32.5}, {70.5, 32.5}};
    auto stamp = [&] { require(edit(p, o, line).changed, "gradient produced no edit"); };
    auto mid = [&](int x) { return raster().pixel(x, 32); };
    r.edge = RampEdge::Repeat;
    stamp();
    require(mid(0) == green && mid(40) == green && mid(80) == green && mid(70) == red,
            "gradient period or negative edge");
    doc.undo();
    r.edge = RampEdge::Reflect;
    stamp();
    require(mid(20) == green && mid(40) == green && mid(70) == blue && mid(100) == green, "reflect edge");
    doc.undo();
    r.edge = RampEdge::Clip;
    r.reverse = true;
    stamp();
    require(!mid(18).a && mid(30) == blue && mid(60) == green && mid(70) == red && !mid(72).a,
            "reverse clipped gradient");
    doc.undo();
    r.reverse = false;
    r.shape = RampShape::Circle;
    r.new_layer = true;
    auto layers = doc.data.layers.size();
    auto original = raster();
    stamp();
    require(doc.data.layers.size() == layers + 1 && raster().pixel(30, 22) == green && mid(30) == red && !mid(75).a,
            "radial stops or create layer");
    doc.undo();
    require(doc.data.layers.size() == layers && raster().same_pixels(original) && !doc.can_undo(),
            "one undo for new layer");
    r.new_layer = false;
    r.shape = RampShape::Ellipse;
    r.center = false;
    line = {{10.5, 10.5}, {90.5, 50.5}};
    stamp();
    require(raster().pixel(50, 30) == red && raster().pixel(50, 35) == green && raster().pixel(90, 30) == blue &&
                !raster().pixel(90, 50).a,
            "ellipse drag frame");
    doc.undo();
    auto fade = options("studio/gradient/alpha");
    fade.process.erase = true;
    for (int x = 0; x < 108; ++x)
        raster().set_pixel(x, 32, green);
    require(edit(p, fade, {{2.5, 32.5}, {62.5, 32.5}}).changed && !mid(2).a && mid(32).a > 31800 && mid(32).a < 33600 &&
                mid(65) == green,
            "eraser ignored gradient alpha");
    doc.undo();
    auto simple = options("studio/gradient/linear").process.ramp;
    auto sample = [&](double t) { return Ramp(simple, red, blue).preview(t); };
    require(sample(.5).r == 32768 && sample(.5).b == 32768, "standard color interpolation");
    simple.mix = RampMix::Linear;
    require(std::abs(int(sample(.5).r) - 48192) < 4, "linear light sample");
    simple.mix = RampMix::OKLab;
    auto lab = sample(.5);
    require(lab.r > 35000 && lab.r < 36500 && lab.g > 20800 && lab.g < 22000 && lab.b > 41000 && lab.b < 42500,
            "OKLab midpoint");
    simple.mix = RampMix::Perceptual;
    require(sample(.5) != lab && sample(.5).r != 32768 && sample(0) == red && sample(1) == blue, "perceptual mix");
    auto first = sample(.3);
    simple.luminance = 0;
    require(sample(.3) != first, "perceptual luminance ignored");
    simple.luminance = 5;
    refused([&] { sample(.3); }, "out of range luminance");
    simple.luminance = 3;
    simple.mix = RampMix::Standard;
    simple.stops.front().rate = {{0, 0}, {1, 0}};
    require(sample(.98) == red && sample(1) == blue, "step gradient");
    simple.stops.front().rate.clear();
    simple.dither = true;
    Ramp grain(simple, red, blue);
    auto c = grain.sample(.47, 0, 257, 194);
    require(c == grain.sample(.47, 0, 257, 194) && c != grain.sample(.47, 0, 256, 194),
            "dither noise jumped between previews");
    simple.stops.back().at = -.2;
    refused([&] { sample(0); }, "out of bounds gradient node");
}
void contour_gradients() {
    auto p = Project::create(114, 54, 144, 1, false);
    auto& doc = *p.active().document;
    auto raster = [&]() -> Raster& { return *doc.data.active_plane()->raster; };
    const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255), black = Pixel::rgba8(0, 0, 0);
    for (int y = 0; y < 54; ++y) {
        raster().set_pixel(7, y, red);
        raster().set_pixel(107, y, blue);
    }
    for (int x = 7; x <= 107; ++x) {
        raster().set_pixel(x, 6, black);
        raster().set_pixel(x, 48, black);
    }
    auto o = options("studio/fillRegion/tone");
    o.process.all_layers = false;
    auto at = [&](int x, int y = 23) { return raster().pixel(x, y); };
    auto seed = [&] { require(edit(p, o, {{57, 25}}).changed, "freeform gradient empty"); };
    seed();
    require(at(7) == red && at(107) == blue && at(57).r == at(57).b && at(57).a == 65535 &&
                at(32) == Pixel::rgba8(191, 0, 64) && at(82) == Pixel::rgba8(64, 0, 191) && !at(4).a &&
                at(57, 48) == black,
            "boundary weights or black exclusion");
    doc.undo();
    raster().set_pixel(57, 6, Pixel::rgba8(0, 255, 0));
    seed();
    require(at(57, 7).r == at(57, 7).b && !at(57, 7).g, "a one-pixel boundary displaced a dominant color");
    doc.undo();
    raster().set_pixel(57, 6, black);
    o.process.ramp.density = {{0, 0}, {.45, .91}, {1, 1}};
    seed();
    require(at(57).r > at(57).b, "density profile lost");
    doc.undo();
    o.process.ramp.density.clear();
    o.process.ramp.black = BoundaryInk::Primary;
    o.color = 0xffff0000ffff0000ull;
    seed();
    require(at(52, 7).g > 61000 && at(52, 6) == black, "black mapped to drawing color");
    doc.undo();
    for (int y = 7; y < 48; ++y)
        raster().set_pixel(107, y, {});
    for (int y = 7; y < 48; ++y)
        for (int x = 8; x < 107; ++x)
            raster().set_pixel(x, y, Pixel::rgba8(255, 255, 255));
    o.process.ramp.black = BoundaryInk::Ignore;
    o.process.ramp.clear = BoundaryInk::Primary;
    seed();
    require(at(57).r == at(57).g && !at(57).b && at(57).a && !at(107).a, "transparent color substitution");
    doc.undo();
    o.process.ramp.clear = BoundaryInk::Include;
    seed();
    require(at(57).r == 65535 && !at(57).b && !at(57).g && at(57).a > 32000 && at(57).a < 33500,
            "including a transparent boundary on a solid fill did not fade the interior");
    doc.undo();
    o.process.opacity = 50;
    seed();
    require(at(57).a > 48200 && at(57).a < 50000 && at(57).g > 42800 && at(57).g < 44500,
            "partial opacity did not preserve the original color during fade");
    doc.undo();
}
void separate_boundaries() {
    const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255), green = Pixel::rgba8(0, 255, 0);
    BinaryMask area(304, 64);
    for (int y = 5; y < 41; ++y)
        for (int x = 12; x < 269; ++x)
            if (x != 68 && x != 244)
                area.set(x, y);
    auto paint = [&](int x, int y) {
        if (y < 5 || y >= 41)
            return Pixel{};
        if (x == 11 || x == 68)
            return red;
        if (x == 244)
            return blue;
        if (x == 269)
            return green;
        return Pixel{};
    };
    ContourRamp ramp({12, 5, 257, 36}, area, 304, 64, {}, red, paint, {});
    require(ramp.color(15, 15) == red && !ramp.color(68, 15) && ramp.color(240, 15)->b > 63000 &&
                ramp.color(249, 15)->r == 0 && ramp.color(268, 15)->g > 62000 && !ramp.color(270, 31),
            "separate flood components borrowed each other's contours");
}
void region() {
    auto p = Project::create(356, 74, 144, 1, false);
    auto& doc = *p.active().document;
    auto raster = [&]() -> Raster& { return *doc.data.active_plane()->raster; };
    auto ink = Pixel::rgba8(0, 0, 0), red = Pixel::rgba8(255, 0, 0);
    for (int y = 0; y < 74; ++y)
        raster().set_pixel(289, y, ink);
    auto fill = options("studio/fillRegion/active");
    require(edit(p, fill, {{12, 22}}).changed && raster().pixel(280, 57) == red && raster().pixel(289, 5) == ink &&
                !raster().pixel(290, 54).a,
            "flood crossed closed line or stopped at storage boundary");
    require(!edit(p, fill, {{22, 4}}).changed, "identical flood recorded a step");
    doc.undo();
    require(!raster().pixel(4, 2).a && !doc.can_undo(), "undo flood");
    fill.process.contiguous = false;
    require(edit(p, fill, {{12, 22}}).changed && raster().pixel(291, 15) == red && raster().pixel(289, 15) == ink,
            "global matching failed outside the connected area");
    doc.undo();
    fill.process.contiguous = true;
    fill.process.grow = 2;
    fill.process.corners = 2;
    require(edit(p, fill, {{12, 22}}).changed && raster().pixel(289, 15) == red && !raster().pixel(290, 15).a,
            "flood should extend to the line and stop there");
    doc.undo();
    fill.process.grow = -1;
    require(edit(p, fill, {{12, 22}}).changed && !raster().pixel(288, 15).a && raster().pixel(287, 15) == red,
            "shrink did not respect negative radius");
    doc.undo();
    fill.process.grow = 0;
    raster().set_pixel(289, 45, Pixel{});
    fill.process.gap = 1;
    require(edit(p, fill, {{41, 5}}).changed && !raster().pixel(321, 26).a, "gap closure");
    doc.undo();
    fill.process.gap = 0;
    require(edit(p, fill, {{41, 5}}).changed && raster().pixel(321, 26).a, "open passage");
    doc.undo();
    auto oval = options("studio/selectRegion/ellipse");
    require(edit(p, oval, {{15, 8}, {55, 48}}).changed && doc.region_selection.contains_document(40, 20) &&
                !doc.region_selection.contains_document(15, 9),
            "ellipse mask");
    auto brush = options("studio/selectRegion/remove");
    brush.process.diameter = 5;
    require(edit(p, brush, {{1, 24}, {67, 24}}).changed && !doc.region_selection.contains_document(35, 24) &&
                doc.region_selection.contains_document(35, 18),
            "selection trace");
    doc.undo();
    require(doc.region_selection.contains_document(35, 24), "undo selection");
    auto gradient = options("studio/gradient/linear");
    require(edit(p, gradient, {{20.5, 16}, {40.5, 16}}).changed, "linear gradient");
    auto mid = raster().pixel(30, 18);
    require(!raster().pixel(2, 18).a && raster().pixel(20, 24) == red && mid.r == mid.b && mid.r > 0 && !mid.g &&
                mid.a == 65535 && raster().pixel(41, 20) == Pixel::rgba8(0, 0, 255),
            "gradient coordinate or mask");
    doc.undo();
    doc.undo();
    require(!doc.region_selection.active(), "undo mask removal");
    auto lasso = options("studio/fillRegion/lasso");
    lasso.process.blend = 1;
    raster().set_pixel(30, 27, Pixel::rgba8(0, 255, 0));
    require(edit(p, lasso, {{0, 0}, {70, 9}, {50, 70}, {0, 64}}).changed && raster().pixel(30, 27) == ink &&
                raster().pixel(15, 20) == red && !raster().pixel(81, 20).a,
            "multiply over straight and transparent pixels");
    doc.undo();
    auto select = options("studio/selectRegion/wand");
    doc.data.active_plane()->common.flags[0] = 1;
    require(edit(p, select, {{30, 27}}).changed && doc.region_selection.contains_document(30, 27) &&
                !doc.region_selection.contains_document(31, 27),
            "locked plane selection");
}
void oblique_openings() {
    const auto base = options("studio/fillRegion/checked").process;
    auto run = [&](int shift, int width, int limit, bool mirror, bool swap, bool diagonal, bool narrow = true) {
        ProcessSettings s = base;
        s.gap = limit;
        s.diagonal = diagonal;
        s.narrow = narrow;
        constexpr int n = 201;
        auto contour = [&](int x, int y) {
            if (swap)
                std::swap(x, y);
            if (mirror)
                x = n - 1 - x;
            return (x == 21 && y >= 25 && y <= 173) || (x == 177 && y >= 25 + shift && y <= 173) ||
                   (y == 173 && x >= 21 && x <= 177) || (y == 25 && x >= 21 && x <= 92) ||
                   (y == 25 + shift && x <= 177 && x > 92 + width) || (y == 80 && x >= 80 && x <= 120) ||
                   (x == 92 && y >= 66 && y <= 98);
        };
        return solve_color_area(
            {0, 0, n, n}, {-20, -20, n + 40, n + 40}, s,
            [](int x, int y) { return x >= 5 && y >= 5 && x < 196 && y < 196; },
            [&](int x, int y) { return contour(x, y) ? Pixel::rgba8(0, 0, 0) : Pixel{}; }, {});
    };
    for (bool mirror : {false, true})
        for (bool swap : {false, true})
            for (bool diagonal : {false, true}) {
                auto hole = run(2, 5, 4, mirror, swap, diagonal);
                auto closed = run(2, 5, 5, mirror, swap, diagonal);
                require(!hole.at(110, 120), "a slanted opening wider than the closure setting was sealed");
                require(closed.at(110, 120) == 255 && closed.at(75, 60) == 255,
                        "missed a short offset gap with no horizontal, vertical or diagonal bridge");
                require(!closed.at(15, 15) && !closed.at(191, 192), "a closure extended to the lasso");
                require(!run(2, 6, 5, mirror, swap, diagonal).at(110, 120), "six-pixel opening was closed at five");
                auto big = run(6, 20, 20, mirror, swap, diagonal);
                require(big.at(119, 111) == 255 && !big.at(15, 15), "large closure lost its enclosed area or escaped");
                require(!run(6, 21, 20, mirror, swap, diagonal).at(110, 120), "twenty-one-pixel channel was blocked");
            }
    auto s = base;
    s.gap = 20;
    auto all = [](int, int) { return true; };
    Rect box{0, 0, 300, 137}, paper{-10, -10, 352, 180};
    auto ink = Pixel::rgba8(0, 0, 0);
    auto mark = solve_color_area(box, paper, s, all,
                                 [&](int x, int y) {
                                     if ((x == 69 || x == 75) && y >= 32 && y <= 88)
                                         return ink;
                                     if ((x == 130 && y == 40) || (x == 133 && y == 42))
                                         return ink;
                                     if (x >= 205 && x <= 215 && (y == 74 || y == 83))
                                         return ink;
                                     if (y >= 74 && y <= 83 && (x == 205 || x == 215))
                                         return ink;
                                     return Pixel{};
                                 },
                                 {});
    require(mark.at(69, 51) && !mark.at(72, 51) && !mark.at(132, 41),
            "a short open slit or two dust pixels became a filled patch");
    require(mark.at(211, 79) == 255, "isolated closed detail below the residual area threshold was removed");
    for (int width : {1, 16, 17, 18, 255, 256, 257, 271, 272, 273, 529})
        for (int gap : {1, 10, 11, 20, 64}) {
            Rect area{0, 0, width, width > 500 ? 289 : 77};
            auto pattern = [](int x, int y) {
                auto dx = (x % 121) - 48, dy = (y % 73) - 37;
                auto n = dx * dx + dy * dy;
                bool arc = (n >= 600 && n < 739 && (dx < -11 || dx > 6 || dy > 4));
                return arc || ((x + 3 * y) % 101 == 0) ? Pixel::rgba8(0, 0, 0) : Pixel{};
            };
            auto lasso = [&](int x, int y) { return y >= 2 && y < area.height - 3 && x > 0 && x < area.width - 1; };
            s.gap = gap;
            s.parallel = false;
            auto simple = solve_color_area(area, area, s, lasso, pattern, {});
            s.parallel = true;
            require(simple.coverage == solve_color_area(area, area, s, lasso, pattern, {}).coverage,
                    "vectorized enclosure changed the fringe or channel selection");
        }
    std::stop_source cancellation;
    cancellation.request_stop();
    refused([&] { solve_color_area(box, paper, s, all, [](int, int) { return Pixel{}; }, cancellation.get_token()); },
            "cancelled enclosure continued");
}
void profile_silhouette(int n) {
    using Clock = std::chrono::steady_clock;
    auto cfg = options("studio/fillRegion/checked").process;
    constexpr auto ink = Pixel{1024, 4096, 4096, 65535};
    for (auto bounds : {Rect{0, 0, 512, 360}, Rect{0, 0, 1920, 1080}, Rect{0, 0, 3840, 2160}}) {
        auto width = bounds.width, height = bounds.height;
        std::vector<Pixel> reference(std::size_t(width) * height);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                int u = x % 300, v = y % 310;
                double dy = 140 + .12 * (u - 136);
                auto r = std::hypot(u - 145, v - dy);
                if ((r > 108 && r < 112 && !(v < 142 && u >= 143 && u < 155)) || (r > 32 && r < 34) ||
                    (std::abs(v - dy) < 1 && u > 50 && u < 242))
                    reference[std::size_t(y) * width + x] = ink;
            }
        std::vector<std::uint8_t> expected;
        for (int k = 0; k < n; ++k) {
            auto start = Clock::now();
            auto out = solve_color_area(
                bounds, {-8, -8, width + 16, height + 16}, cfg,
                [&](int x, int y) { return x >= 4 && y >= 4 && x < width - 4 && y < height - 4; },
                [&](int x, int y) { return reference[std::size_t(y) * width + x]; }, {});
            double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            require(out.at(90, 100) == 255 && out.at(10, 20) == 0 && out.at(145, 140) == 255,
                    "incorrect enclosure result");
            if (k)
                require(expected == out.coverage, "enclosure coverage changed on replay");
            else
                expected = out.coverage;
            std::cout << std::fixed << std::setprecision(3) << "pass=" << k << " size=" << width << "x" << height
                      << " gap=" << cfg.gap << " mask_ms=" << ms
                      << " covered=" << std::ranges::count(out.coverage, std::uint8_t(255)) << std::endl;
        }
    }
}
void closed_areas() {
    auto p = Project::create(330, 160, 144, 1, false);
    auto& doc = *p.active().document;
    auto& d = doc.data;
    const auto current = d.current_layer;
    for (auto& item : d.layers)
        if (&item != &d.layers.at(current))
            item.common.flags[1] = 0;
    auto target = [&]() -> Raster& { return *d.active_plane()->raster; };
    auto make = [&] {
        auto layer = make_layer(d.base, {});
        layer.common.flags[2] = 1;
        layer.appearance.reference = true;
        d.layers.push_back(std::move(layer));
        return d.layers.size() - 1;
    };
    auto line = make();
    auto paper = make();
    auto plane = [&](auto i) -> Raster& {
        auto& l = d.layers[i];
        return *l.planes[l.current_plane].raster;
    };
    auto ink = Pixel::rgba8(10, 20, 30), white = Pixel::rgba8(255, 255, 255);
    auto red = Pixel::rgba8(255, 0, 0);
    auto ring = [&](int l, int t, int r, int b, int gap = 0) {
        for (int x = l; x <= r; ++x) {
            if (x < (l + r) / 2 || x >= (l + r) / 2 + gap)
                plane(line).set_pixel(x, t, ink);
            plane(line).set_pixel(x, b, ink);
        }
        for (int y = t; y <= b; ++y) {
            plane(line).set_pixel(l, y, ink);
            plane(line).set_pixel(r, y, ink);
        }
    };
    for (int y = 0; y < 160; ++y)
        for (int x = 0; x < 330; ++x)
            plane(paper).set_pixel(x, y, white);
    d.layers[paper].common.flags[0] = 1;
    ring(25, 18, 117, 121);
    ring(45, 38, 97, 101);
    ring(160, 18, 300, 121, 5);
    plane(line).set_pixel(142, 30, Pixel::rgba8(18, 12, 96, 51));
    plane(line).set_pixel(142, 40, Pixel::rgba8(18, 12, 96, 52));
    plane(line).set_pixel(120, 70, white);
    std::vector<ToolPoint> box{{12, 8}, {316, 8}, {316, 143}, {12, 143}};
    auto fill = options("studio/fillRegion/checked");
    auto original = plane(line);
    fill.process.gap = 4;
    require(edit(p, fill, box).changed, "underpaint produced no pixels");
    require(target().pixel(25, 36) == red && target().pixel(68, 66) == red && target().pixel(30, 20) == red &&
                target().pixel(120, 70) == red && !target().pixel(145, 114).a && !target().pixel(185, 90).a,
            "open gap, white stroke, outer contour or nested transparent center");
    require(!target().pixel(142, 30).a && target().pixel(142, 40) == red && plane(line).same_pixels(original),
            "tolerance or reference layer changed");
    doc.undo();
    fill.process.gap = 5;
    require(edit(p, fill, box).changed && target().pixel(260, 42) == red && target().pixel(231, 18) == red &&
                !target().pixel(240, 12).a,
            "closing 5 px slit at block boundary");
    doc.undo();
    fill.process.narrow = false;
    require(edit(p, fill, box).changed && target().pixel(260, 42) == red && !target().pixel(231, 18).a,
            "ignoring narrow apertures should keep the slit clear");
    doc.undo();
    fill.process.narrow = true;
    fill.process.closed = ClosedTarget::Transparent;
    require(edit(p, fill, box).changed && target().pixel(64, 80) == red && !target().pixel(25, 92).a,
            "transparent-only target included line art");
    doc.undo();
    d.layers[line].common.flags[2] = 0;
    refused([&] { edit(p, fill, box); }, "empty checked scope silently used unrelated layers");
    fill.process.source = FillSource::References;
    require(edit(p, fill, box).changed && target().pixel(175, 25) == red, "reference flag not consulted");
    doc.undo();
    d.layers[paper].common.flags[0] = 0;
    fill.process.closed = ClosedTarget::Silhouette;
    fill.process.source = FillSource::All;
    require(edit(p, fill, box).changed && target().pixel(140, 100) == red && !target().pixel(4, 10).a,
            "opaque reference did not cover lasso or escaped lasso");
    doc.undo();
    d.layers[paper].appearance.draft = true;
    fill.process.omit_draft = true;
    require(edit(p, fill, box).changed && !target().pixel(140, 100).a, "excluded draft still used");
    auto restore = target();
    auto erase = options("studio/fillRegion/eraseClosed");
    erase.process.omit_draft = true;
    require(edit(p, erase, box).changed && !target().pixel(54, 84).a && !target().pixel(25, 36).a, "silhouette eraser");
    doc.undo();
    require(target().same_pixels(restore), "erase underpaint undo");
    doc.undo();
    auto initial = options("studio/fillRegion/silhouette");
    require(edit(p, initial, box).changed && !target().pixel(25, 75).a && target().pixel(26, 75) == red,
            "negative area scale did not pull in one pixel");
    doc.undo();
    initial.process.grow = 2;
    initial.process.corners = 1;
    require(edit(p, initial, box).changed && target().pixel(23, 75) == red && !target().pixel(22, 75).a,
            "positive disk scale outside requested support");
    doc.undo();
    auto selected = options("studio/selectRegion/shrink");
    selected.process.omit_draft = true;
    selected.process.omit_self = true;
    require(edit(p, selected, box).changed && doc.region_selection.contains_document(63, 77) &&
                !doc.region_selection.contains_document(189, 77),
            "shrink to enclosed region");
}
void target_colors() {
    auto cfg = options("studio/fillRegion/lasso").process;
    const Rect bounds{0, 0, 8, 5};
    const auto blank = Pixel{}, black = Pixel::rgba8(0, 0, 0), white = Pixel::rgba8(255, 255, 255);
    auto draw = [&](int x, int) {
        if (x == 0 || x == 7)
            return blank;
        if (x == 1)
            return black;
        if (x == 2)
            return white;
        if (x == 3)
            return Pixel{6553, 6553, 6553, 65535};
        if (x == 4)
            return Pixel{6555, 6555, 6555, 65535};
        if (x == 5)
            return Pixel::rgba8(121, 121, 121);
        return Pixel::rgba8(0, 0, 0, 128);
    };
    auto all = [](int, int) { return true; };
    cfg.color_margin = 10;
    cfg.tolerance = 26;
    cfg.anti_alias = false;
    std::array<std::string_view, 7> expected{"11111111", "10000001", "01111110", "01010000",
                                             "10101111", "10100001", "01011110"};
    for (unsigned k = 0; k < expected.size(); ++k) {
        cfg.closed = ClosedTarget(k);
        auto field = solve_color_area(bounds, bounds, cfg, all, draw, {});
        for (int x = 0; x < 8; ++x)
            require(field.at(x, 2) == (expected[k][x] == '1' ? 255u : 0u), "direct target or high precision tolerance");
    }
    cfg.closed = ClosedTarget::Transparent;
    cfg.anti_alias = true;
    auto edge = solve_color_area(bounds, bounds, cfg, all, draw, {});
    require(edge.at(6, 2) == 127 && !edge.at(5, 2), "fill antialias lost edge opacity");
    cfg.anti_alias = false;
    cfg.grow = -1;
    cfg.corners = 0;
    cfg.closed = ClosedTarget::Colors;
    auto smaller = solve_color_area(bounds, bounds, cfg, all, draw, {});
    require(!smaller.at(0, 0) && smaller.at(1, 1) && !smaller.at(7, 2), "rectangular selection failed to contract");
    cfg.grow = 0;
    cfg.area = AreaRule::Enclosed;
    cfg.closed = ClosedTarget::Transparent;
    auto empty = [](int, int) { return Pixel{}; };
    cfg.image_border = false;
    auto open = solve_color_area(bounds, bounds, cfg, all, empty, {});
    cfg.image_border = true;
    auto closed = solve_color_area(bounds, bounds, cfg, all, empty, {});
    require(!open.at(3, 2) && closed.at(3, 2), "image boundary had no effect on an open page");
    auto p = Project::create(16, 12, 144, 1, false);
    auto& doc = *p.active().document;
    auto select = options("studio/selectRegion/ellipse");
    select.process.input = Form::Box;
    select.process.antialias_level = 3;
    select.process.anti_alias = true;
    require(edit(p, select, {{2.75, 3}, {10.5, 9}}).changed, "antialiased selection was empty");
    const auto& s = doc.region_selection;
    require(s.coverage_document(2, 6) == 64 && s.coverage_document(3, 6) == 255 && s.coverage_document(10, 6) == 128,
            "fractional selection edge became binary");
}
void selection_fills() {
    auto p = Project::create(84, 53, 144, 1, false);
    auto& doc = *p.active().document;
    auto& d = doc.data;
    const int owner = d.current_layer;
    d.layers[owner].common.x = 7;
    d.layers[owner].common.y = -3;
    auto dst = [&]() -> Raster& { return *d.active_plane()->raster; };
    auto mask = std::make_shared<BinaryMask>(84, 53);
    mask->set_coverage(12, 9, 64);
    mask->set_coverage(13, 9, 128);
    mask->set(14, 9);
    mask->set(12, 10);
    doc.region_selection = rectangle_selection({12, 9, 3, 2}, {4, 2}, {84, 53});
    doc.region_selection.mask = mask;
    doc.region_selection.state = SelectionLayerState::Mask;
    const auto original = doc.region_selection;
    auto op = options("studio/fillRegion/lasso");
    op.selection_fill = true;
    op.process.closed = ClosedTarget::Colors;
    auto paint = [&](const StrokeOptions& what) { return edit(p, what, {{16, 11}}).changed; };
    const auto red = Pixel::rgba8(255, 0, 0), black = Pixel::rgba8(0, 0, 0), white = Pixel::rgba8(255, 255, 255);
    auto alpha = [&](int x) { return (dst().pixel(x, 14).a + 128) / 257; };
    const auto clear = dst();
    require(paint(op) && alpha(9) == 64 && alpha(10) == 128 && dst().pixel(11, 14) == red && !dst().pixel(10, 15).a &&
                doc.region_selection == original,
            "direct fill squared selection weight, shifted its origin, or filled a hole");
    doc.undo();
    require(!doc.can_undo() && dst().same_pixels(clear) && doc.region_selection == original, "selection fill undo");
    op.process.opacity = 50;
    require(paint(op) && alpha(9) == 32 && alpha(10) == 64 && alpha(11) == 128, "command opacity lost gray weights");
    doc.undo();
    auto flood = options("studio/fillRegion/active");
    require(paint(flood) && alpha(9) == 64 && alpha(10) == 128 && !dst().pixel(10, 15).a, "flood ignored partial mask");
    doc.undo();
    auto ramp = options("studio/gradient/linear");
    require(edit(p, ramp, {{16, 11}, {24, 11}}).changed && alpha(9) == 64 && alpha(10) == 128 && alpha(11) == 255,
            "gradient discarded soft selection");
    doc.undo();
    dst().set_pixel(9, 14, black);
    dst().set_pixel(10, 14, white);
    dst().set_pixel(11, 14, black);
    op.process.opacity = 100;
    op.process.erase = true;
    require(paint(op) && alpha(9) == 191 && alpha(10) == 127 && !alpha(11),
            "transparent fill lost inverse gray weights");
    doc.undo();
    op.process.erase = false;
    op.process.closed = ClosedTarget::Black;
    require(paint(op) && dst().pixel(9, 14) == Pixel::rgba8(64, 0, 0) && dst().pixel(10, 14) == white &&
                dst().pixel(11, 14) == red && !dst().pixel(9, 15).a,
            "black-only command targeted white or transparent pixels");
    doc.undo();
    op.process.closed = ClosedTarget::SurroundedByBlack;
    require(paint(op) && dst().pixel(9, 14) == black && dst().pixel(10, 14) == Pixel::rgba8(255, 127, 127) &&
                dst().pixel(11, 14) == black && dst().pixel(9, 15) == red,
            "non-black complement was not restricted to selection");
    doc.undo();
    doc.region_selection = {};
    op.process.closed = ClosedTarget::Colors;
    op.process.blend = 1;
    require(paint(op) && dst().pixel(9, 14) == black && dst().pixel(10, 14) == red && dst().pixel(0, 3) == red &&
                !dst().pixel(77, 10).a && !dst().pixel(4, 2).a && !doc.region_selection.active(),
            "no-selection command changed a hidden margin, created a selection or ignored multiply");
    doc.undo();
    op.process.blend = 0;
    d.layers[owner].common.x = d.layers[owner].common.y = 0;
    dst() = clear;
    doc.region_selection = rectangle_selection({5, 5, 72, 42});
    auto line = make_layer(d.base, {});
    auto& src = *line.planes[line.current_plane].raster;
    for (int y = 12; y <= 36; ++y)
        for (int x = 18; x <= 66; ++x)
            if (x == 18 || x == 66 || y == 36 || (y == 12 && x != 42))
                src.set_pixel(x, y, black);
    line.appearance.reference = true;
    d.layers.push_back(std::move(line));
    op.process.area = AreaRule::Enclosed;
    op.process.all_layers = true;
    op.process.source = FillSource::References;
    op.process.omit_self = true;
    op.process.image_border = false;
    op.process.anti_alias = false;
    op.process.closed = ClosedTarget::Transparent;
    require(!paint(op), "an open ring counted as a closed region without gap closing");
    op.process.gap = 1;
    for (auto target : {ClosedTarget::Transparent, ClosedTarget::Colors, ClosedTarget::Soft}) {
        op.process.closed = target;
        require(paint(op) && dst().pixel(34, 24) == red && !dst().pixel(34, 7).a,
                "gap did not close in command target");
        doc.undo();
    }
    op.process.closed = ClosedTarget::Transparent;
    op.process.grow = -2;
    require(paint(op) && !dst().pixel(20, 22).a && dst().pixel(21, 22) == red,
            "negative expansion did not contract the fill");
    doc.undo();
    op.process.grow = 2;
    op.process.corners = 1;
    require(paint(op) && dst().pixel(17, 22) == red && !dst().pixel(16, 22).a, "round expansion radius");
    doc.undo();
    op.process.area = AreaRule::Direct;
    op.process.grow = 0;
    op.process.gap = 0;
    op.process.closed = ClosedTarget::SurroundedByClearOrWhite;
    require(paint(op) && dst().pixel(18, 18) == red && !dst().pixel(34, 18).a, "white and transparent complement");
    doc.undo();
    op.process.closed = ClosedTarget::SurroundedByClear;
    auto& ref = d.layers.back();
    ref.appearance.group = 32;
    d.layers[owner].appearance.group = 31;
    d.groups = {{31, 0, 0, "main"}, {32, 31, 0, "nested"}};
    op.process.source = FillSource::Group;
    require(paint(op) && dst().pixel(18, 18) == red && !dst().pixel(34, 18).a,
            "nested reference in active folder missing");
    doc.undo();
    d.layers.back().appearance.group_locked = true;
    op.process.omit_locked = true;
    refused([&] { paint(op); }, "locked folder supplied a reference despite exclusion");
    d.layers.back().appearance.group_locked = false;
    d.layers.back().appearance.group = 0;
    d.layers[owner].appearance.group = 0;
    d.groups.clear();
    doc.region_selection = {};
    for (int y = 0; y < 53; ++y)
        for (int x = 0; x < 84; ++x) {
            const auto v = x == 41 ? 0 : (x == 40 || x == 42) ? 95 : 255;
            dst().set_pixel(x, y, Pixel::rgba8(v, v, v));
        }
    flood.process.corners = 2;
    flood.process.grow = 6;
    require(paint(flood) && dst().pixel(41, 16) == red && dst().pixel(42, 16) != red && dst().pixel(43, 16) == white,
            "darkest expansion overran an opaque line on a white page");
}
void rulers() {
    SnapGuide ruler{Output::GuideLine, {{0, 0}, {20, 20}}};
    auto q = ruler.project({25, 35, .25}, {});
    require(q.x == 30 && q.y == 30 && q.pressure == .25, "straight guide or pressure");
    ruler.kind = Output::Parallel;
    q = ruler.project({12, 5}, {10, 0});
    require(q.x - q.y == 10, "parallel ruler");
    ruler.kind = Output::Symmetry;
    auto r = ruler.copy({5, 12}, 1);
    require(std::round(r.x) == 12 && std::round(r.y) == 5, "symmetry reflected along wrong guide");
    ruler.kind = Output::Concentric;
    r = ruler.project({20, 10}, {10, 14});
    require(r.x == 14 && r.y == 10, "concentric ruler");
    ruler.kind = Output::Symmetry;
    ruler.line_symmetry = false;
    r = ruler.copy({5, 12}, 1);
    require(std::abs(r.x + 5) < 1.e-7 && std::abs(r.y + 12) < 1.e-7, "rotation-only symmetry reflected the arm");
    auto cfg = options("studio/ruler/line").process;
    cfg.parameters.ticks = true;
    cfg.parameters.tick_unit = 7;
    cfg.parameters.divisions = 5;
    auto scale = create_ruler(ToolPath{{4, 16}, {104, 16}}, cfg, 678);
    auto ticks = scale.graduations(144., 2.);
    require(scale.visible_on(678) && !scale.visible_on(15) && ticks.size() == 4 && ticks.front()[0].x == 24 &&
                ticks.back()[0].x == 84,
            "graduations or layer scope");
    cfg = options("studio/ruler/parallelCurve").process;
    auto free = create_ruler(ToolPath{{10, 20}, {120, 20}, {180, 140}}, cfg, 0);
    auto projected = free.project({70, 35, .41}, {25, 38, .6});
    require(projected.pressure == .41 && std::abs(projected.y - 35) < 10, "parallel curve jumped to guide");
    auto field = options("studio/ruler/perspective").process;
    auto one = create_ruler(ToolPath{{0, 0}, {40, 40}}, field, 1);
    auto two = create_ruler(ToolPath{{0, 100}, {40, 60}}, field, 1, &one);
    require(two.perspective.size() == 1 && two.perspective[0].position.x == 50 && two.perspective[0].position.y == 50,
            "incorrect vanishing point");
    auto hit = two.project({34, 26, .75}, {0, 0});
    require(hit.x == 30 && hit.y == 30 && hit.pressure == .75, "failed to project to constructed vanishing point");
    field.parameters.perspective = 4;
    two.edit_perspective({50, 50}, {50, 50}, field.parameters);
    field.parameters.perspective = 1;
    two.edit_perspective({50, 50}, {50, 50}, field.parameters);
    require(two.perspective.size() == 1 && two.perspective[0].locked, "deleted locked perspective origin");
    auto oval = options("studio/ruler/figure").process;
    oval.parameters.rotate_after = true;
    auto ellipse = create_ruler(ToolPath{{0, 0}, {120, 40}, {40, 80}}, oval, 0);
    hit = ellipse.project({60, 100}, {5, 5});
    require(std::abs(hit.x - 60) < 1e-6 && std::abs(hit.y - 80) < 1.e-6,
            "rotated elliptical ruler lost its orientation");
}
void mask_fills() {
    auto p = Project::create(86, 49, 144, 1, false);
    auto& doc = *p.active().document;
    auto& d = doc.data;
    auto& original = d.layers.at(d.current_layer);
    original.common.x = 4;
    original.common.y = -2;
    d.active_plane()->raster->set_pixel(10, 13, Pixel::rgba8(219, 36, 112, 217));
    auto art = *d.active_plane()->raster;
    require(edit_layer(doc, LayerAction::AddMask), "mask setup");
    auto style = [&]() -> const LayerAppearance& { return d.layers.at(d.current_layer).appearance; };
    auto selection = cleared_selection({}, {86, 49});
    auto levels = std::make_shared<BinaryMask>(86, 49);
    levels->set_coverage(14, 11, 128);
    levels->set(15, 11);
    selection.mask = levels;
    selection.state = SelectionLayerState::Mask;
    selection.bounds = {14, 11, 2, 1};
    doc.set_region_selection(selection);
    auto fill = options("studio/fillRegion/lasso");
    fill.selection_fill = fill.paint_mask = true;
    fill.process.closed = ClosedTarget::Colors;
    fill.process.erase = true;
    require(edit(p, fill, {{14, 11}}).changed && style().coverage(10, 13) == 127 && !style().coverage(11, 13) &&
                style().coverage(12, 13) == 255 && art.same_pixels(*d.active_plane()->raster) &&
                doc.region_selection == selection,
            "mask fill ignored alpha, changed the art or missed the layer origin");
    doc.undo();
    require(style().coverage(10, 13) == 255 && style().coverage(11, 13) == 255, "undo mask fill");
    auto matte = std::make_shared<Raster>(86, 49, 8, 144);
    d.groups.push_back({1, 0, 0, "folder"});
    d.groups[0].mask = matte;
    d.layers.at(d.current_layer).appearance.group = 1;
    fill.mask_effect.group = 1;
    fill.process.erase = false;
    fill.process.opacity = 50;
    require(edit(p, fill, {{14, 11}}).changed && d.groups.front().mask->pixel(14, 11).a == 64 * 257 &&
                d.groups.front().mask->pixel(15, 11).a == 128 * 257 && !d.groups.front().mask->pixel(10, 13).a &&
                style().coverage(10, 13) == 255 && art.same_pixels(*d.active_plane()->raster),
            "folder mask used layer coordinates");
    doc.undo();
    require(d.groups.front().mask->same_pixels(*matte), "folder mask fill undo");
    d.groups.front().locked = true;
    refused([&] { edit(p, fill, {{14, 11}}); }, "filled a locked folder mask");
}
void gray_line_coverage() {
    for (auto type : {0x12000200u, 0x14002000u}) {
        auto p = Project::create(68, 52, 144, 1, true);
        auto& doc = *p.active().document;
        auto layer = make_layer(doc.data.base, {});
        layer.family = type;
        layer.common.depth = 1;
        layer.common.x = 2;
        layer.planes = {make_plane(layer, 0x11210001)};
        layer.planes[0].common.flags[2] = 1;
        doc.data.layers = {std::move(layer)};
        doc.data.current_layer = 0;
        auto levels = std::make_shared<BinaryMask>(68, 52);
        for (int x = 5; x <= 58; ++x)
            for (int y = 16; y <= 24; ++y)
                levels->set_coverage(x, y, x < 20 ? 64 : x < 36 ? 128 : 255);
        auto area = cleared_selection({}, {68, 52});
        area.state = SelectionLayerState::Mask;
        area.mask = levels;
        area.bounds = levels->extent({0, 0, 68, 52});
        doc.set_region_selection(area);
        auto count = [&](int x) {
            const auto& image = *doc.data.active_plane()->raster;
            unsigned result{};
            for (int j = 0; j < 8; ++j)
                for (int k = 0; k < 8; ++k)
                    result += selection_detail::raw_pixel(image, (x - 2) * 8 + k, 20 * 8 + j);
            return result;
        };
        auto dot = options("studio/dot/pixel");
        dot.process.opacity = 50;
        const ToolPath horizontal{{2, 20}, {65, 20}};
        require(edit(p, dot, horizontal, false).changed && count(14) == 8 && count(29) == 16 && count(46) == 32 &&
                    !count(64),
                "pixel pen did not combine selection coverage with opacity");
        require(!edit(p, dot, horizontal, false).changed, "identical pixel stamps created empty history");
        dot.color = 0;
        require(edit(p, dot, horizontal, false).changed && !count(14) && !count(29) && !count(46),
                "transparent pixel pen left binary coverage");
        doc.undo();
        doc.undo();
        auto apply = options("studio/fillRegion/lasso");
        apply.selection_fill = true;
        apply.process.closed = ClosedTarget::Colors;
        require(edit(p, apply, {{10, 20}}).changed && count(14) == 16 && count(29) == 32 && count(46) == 64 &&
                    !count(64) && count(33) == 32 && count(34) == 32,
                "8x command filled the wrong sample cells");
        require(!edit(p, apply, {{10, 20}}).changed, "repeating a fixed-ink fill produced an empty undo step");
        const auto packed = encode_cel(doc.data, SavePolicy::LegacyCanonical, false);
        auto round = decode_cel(packed);
        require(round.active_plane()->raster->same_pixels(*doc.data.active_plane()->raster) &&
                    round.active_plane()->raster->depth == 1,
                "binary fill changed sample pitch or pixels on save");
        apply.process.erase = true;
        require(edit(p, apply, {{10, 20}}).changed && !count(14) && !count(29) && !count(46), "8x command erase");
        doc.undo();
        require(count(46) == 64, "8x command undo lost fine-grid ink");
        doc.undo();
        require(!count(46), "8x command undo did not restore blank plane");
        auto bucket = options("studio/fillRegion/active");
        require(edit(p, bucket, {{9, 20}}).changed && count(14) == 16 && count(29) == 32 && count(46) == 64,
                "binary flood used packed coordinates as document coordinates");
        doc.undo();
        auto draw = [&](StrokeOptions o) {
            Gesture stroke(p, o, {{7, 20}, 1});
            stroke.feed({{49, 20}, 1});
            stroke.preview();
            stroke.feed({{8, 20}, 1});
            require(stroke.finish({{50, 20}, 1}), "8x stroke did not publish");
        };
        for (auto tool : {Tool::Pen, Tool::Ink}) {
            StrokeOptions o;
            o.tool = tool;
            o.pen.width_px = 8;
            o.pen.pressure = false;
            o.pen.direct_draw = true;
            o.pen.sampling = false;
            o.physical_width = false;
            auto ink = std::make_shared<brush::Style>();
            ink->size = 8;
            ink->hardness = 1;
            o.ink_style = ink;
            o.ink_title = "opaque";
            o.color = 0xffff000000000000ull;
            draw(o);
            require(count(14) == 16 && count(29) == 32 && count(46) == 64,
                    "gray 8x drawing did not retain subpixel coverage");
            doc.undo();
            require(!count(29), "8x selection undo");
        }
        doc.set_region_selection(cleared_selection());
        StrokeOptions fill;
        fill.tool = Tool::Pen;
        fill.pen.width_px = 8;
        fill.pen.pressure = false;
        fill.pen.direct_draw = true;
        fill.physical_width = false;
        draw(fill);
        doc.set_region_selection(area);
        fill.tool = Tool::Eraser;
        fill.eraser.width_px = 8;
        fill.eraser.pressure_on = false;
        draw(fill);
        require(count(14) == 48 && count(29) == 32 && !count(46), "8x eraser discarded the mask's gray levels");
    }
}
void raster_path_outputs() {
    const ToolPath arc{{20, 76}, {80, 4}, {140, 76}};
    for (auto family : {0x14002000u, 0x12000200u}) {
        auto p = Project::create(160, 104, 144, 1, true);
        auto& doc = *p.active().document;
        auto layer = create_drawing_layer(doc.data, family, ascii("Lines"));
        layer.common.x = 4;
        layer.common.y = -2;
        doc.insert_layer(0, std::move(layer), "Add drawing");
        for (auto role : {0x11210001u, 0x11220001u}) {
            const auto& planes = doc.data.layers.at(0).planes;
            auto target = std::ranges::find(planes, role, &Plane::family);
            require(target != planes.end(), "missing raster drawing plane");
            const auto index = std::size_t(target - planes.begin());
            p.select_plane(0, index);
            const auto tint = doc.data.active_plane()->common.color;
            auto pixels = [&]() -> const Raster& { return *doc.data.active_plane()->raster; };
            const auto before = pixels();
            auto test = [&](StrokeOptions o, ToolPath path, bool geometry = true) {
                StrokeQueue::Update report;
                try {
                    report = edit(p, o, path, geometry);
                } catch (const std::exception& e) {
                    throw std::runtime_error("Raster output " + o.ink_title + " failed: " + e.what());
                }
                require(report.changed && !pixels().same_pixels(before) && pixels().depth == 1 &&
                            doc.data.active_plane()->common.color == tint && doc.data.layers[0].family == family,
                        "path did not draw with the selected binary ink");
                const auto& current = doc.data.layers[0];
                for (std::size_t i = 0; i < current.planes.size(); ++i)
                    if (i != index)
                        require(current.planes[i].raster->tiles.empty(), "path wrote a neighboring plane");
                const auto after = pixels();
                doc.undo();
                require(doc.data.current_layer == 0 && pixels().same_pixels(before),
                        "path undo lost the current plane");
                doc.redo();
                require(pixels().same_pixels(after), "path redo changed the line bitmap");
                doc.undo();
                return after;
            };
            for (auto tool : {Tool::Curve, Tool::Line, Tool::Shape, Tool::Polyline}) {
                auto o = options("studio/figures/line");
                o.tool = tool;
                o.line.pen_width_px = 4;
                auto result =
                    test(o, tool == Tool::Curve || tool == Tool::Polyline ? arc : ToolPath{{20, 28}, {140, 76}});
                if (tool == Tool::Curve) {
                    require(selection_detail::raw_pixel(result, 76 * 8, 42 * 8) &&
                                !selection_detail::raw_pixel(result, 76 * 8, 78 * 8),
                            "native quadratic missed its owner-local midpoint");
                }
            }
            for (auto id : {"line", "curve", "poly", "bezier", "ellipse", "polygon", "box"}) {
                auto o = options(std::string("studio/figures/") + id);
                auto path = o.process.input == Form::Cubic ? ToolPath{{20, 80}, {32, 8}, {112, 8}, {140, 70}}
                            : o.process.input == Form::Curve || o.process.input == Form::Polyline
                                ? arc
                                : ToolPath{{20, 28}, {140, 76}};
                test(o, path);
            }
            auto dot = options("studio/dot/pixel");
            const auto pixel = test(dot, {{40, 24}, {40, 24}}, false);
            for (int y = 25 * 8; y < 28 * 8; ++y)
                for (int x = 35 * 8; x < 38 * 8; ++x)
                    require(bool(selection_detail::raw_pixel(pixel, x, y)) == (x / 8 == 36 && y / 8 == 26),
                            "one pixel must cover exactly one owner pixel on a fine grid");
            doc.set_region_selection(rectangle_selection({10, 8, 58, 88}, {}, {160, 104}));
            auto o = options("studio/figures/curve");
            require(edit(p, o, arc).changed, "selected curve rejected");
            auto reopened = decode_cel(encode_cel(doc.data, SavePolicy::LegacyCanonical, false));
            auto& saved = *reopened.layers[0].planes[index].raster;
            require(saved.same_pixels(pixels()), "DGA round trip lost correction coverage");
            for (int y = 0; y < saved.height; ++y)
                for (int x = (68 - 4) * 8; x < saved.width; ++x)
                    require(!selection_detail::raw_pixel(saved, x, y), "selected curve escaped its document selection");
            doc.undo();
            doc.set_region_selection(cleared_selection());
        }
    }
}
void detail_drawing_outputs() {
    for (int pitch : {1, 2, 4, 8}) {
        auto p = Project::create(288, 56, 144, 1, true);
        auto& doc = *p.active().document;
        auto layer = create_drawing_layer(doc.data, 0x24400000, ascii("Vector correction"));
        auto detail = make_plane(layer, 0x11240001, ascii("Detail"), 0xffff0000ffff0000ull);
        auto& size = detail.common;
        size.width = layer.common.width * pitch;
        size.height = layer.common.height * pitch;
        size.resolution = layer.common.resolution * pitch;
        detail.raster = Raster(size.width, size.height, 1, size.resolution);
        detail.raster->color_order = 0;
        const auto index = layer.planes.size();
        layer.planes.push_back(std::move(detail));
        doc.insert_layer(0, std::move(layer), "Add correction");
        p.select_plane(0, index);
        auto pixels = [&]() -> const Raster& { return *doc.data.active_plane()->raster; };
        auto pixel = options("studio/dot/pixel");
        require(edit(p, pixel, {{254, 28}, {257, 28}}, false).changed, "pixel pen missed detail plane");
        for (int y = 27 * pitch; y < 30 * pitch; ++y)
            for (int x = 248 * pitch; x < 264 * pitch; ++x)
                require(bool(selection_detail::raw_pixel(pixels(), x, y)) ==
                            (x / pitch >= 254 && x / pitch <= 257 && y / pitch == 28),
                        "pixel pen crossed its cell or lost coverage at a tile seam");
        doc.undo();
        for (auto tool : {Tool::Curve, Tool::Pen, Tool::Brush, Tool::Pencil, Tool::Ink}) {
            StrokeOptions o;
            o.tool = tool;
            o.pen.input_platform = desktop_input_platform;
            o.ink_style = std::make_shared<brush::Style>();
            auto result = edit(p, o, {{12, 42}, {144, 4}, {276, 42}}, tool == Tool::Curve);
            require(result.changed && !pixels().tiles.empty() && pixels().depth == 1 && pixels().width == 288 * pitch,
                    "direct tool did not preserve a detail plane's storage");
            doc.undo();
            require(pixels().tiles.empty(), "detail ink undo left pixels behind");
        }
    }
}
void vector_direct_outputs() {
    for (auto family : {0x22100000u, 0x24400000u}) {
        auto p = Project::create(144, 88, 144, 1, true);
        auto& doc = *p.active().document;
        doc.insert_layer(0, create_drawing_layer(doc.data, family, ascii("Vector")), "Add vector");
        for (auto role : {0x21210001u, 0x21220001u}) {
            const auto& planes = doc.data.layers.at(0).planes;
            const auto index = std::size_t(std::ranges::find(planes, role, &Plane::family) - planes.begin());
            p.select_plane(0, index);
            const auto color = doc.data.active_plane()->common.color;
            auto lines = [&] { return brush::drawing_strokes(doc.data.layers.front(), index); };
            for (auto tool : {Tool::Brush, Tool::Pencil, Tool::Dot}) {
                auto o = options("studio/dot/block");
                o.tool = tool;
                o.brush.width_px = 6;
                o.pencil_px = 3;
                auto report = edit(p, o, {{19, 47}, {64, 32}, {125, 47}}, false);
                require(report.changed && !doc.data.active_plane()->raster && !lines().empty() &&
                            doc.data.active_plane()->common.color == color,
                        "direct drawing did not create editable vector ink");
                auto drawn = lines();
                auto reopened = decode_cel(encode_cel(doc.data, SavePolicy::LegacyCanonical, false));
                require(brush::drawing_strokes(reopened.layers.front(), index).size() == drawn.size(),
                        "DGA round trip lost a direct drawing path");
                doc.undo();
                require(lines().empty(), "undo left a vector brush path");
                doc.redo();
                require(lines() == drawn, "redo changed direct vector ink");
                doc.undo();
                require(edit(p, o, {{31, 22}}, false).changed && !lines().empty(),
                        "single tap left the vector plane blank");
                doc.undo();
            }
        }
    }
}
void warp_lines() {
    for (auto family : {0x14002000u, 0x12000200u}) {
        auto p = Project::create(260, 148, 144, 1, true);
        auto& doc = *p.active().document;
        auto layer = make_layer(doc.data.base, {});
        layer.family = family;
        layer.common.depth = 1;
        layer.common.x = 4;
        layer.common.y = -2;
        layer.planes = {make_plane(layer, 0x11220001, ascii("R"), 0xffff00000000ffffull),
                        make_plane(layer, 0x11210001)};
        layer.planes[0].common.flags[2] = 1;
        auto& source = *layer.planes[0].raster;
        for (int y = 22 * 8; y < 118 * 8; ++y)
            for (int x = 0; x < 5; ++x)
                selection_detail::store_raw_pixel(source, 128 * 8 - 2 + x, y, 1);
        layer.planes[1].raster = source;
        const auto initial = source;
        doc.data.layers = {std::move(layer)};
        doc.data.current_layer = 0;
        auto pixels = [&](int i = 0) -> const Raster& { return *doc.data.layers.front().planes[i].raster; };
        const ToolPath path{{132, 63, 1}, {137, 64, 1}, {143, 64, 1}, {149, 68, 1}};
        for (auto mode : {"push", "expand", "pinch", "left", "right", "clockwise", "counter"}) {
            auto o = options(std::string("studio/liquify/") + mode);
            o.process.diameter = 86;
            o.process.strength = 90;
            o.process.parallel = true;
            o.process.dragged_only = o.process.output == Output::Pinch;
            Gesture contact(p, o, {{132, 63}, 1});
            auto preview = contact.append({{137, 64}, 1});
            require(preview && preview->area.contains(132, 63) && pixels().same_pixels(initial),
                    "fine-grid liquid preview missing or changed committed art");
            contact.append({{143, 64}, 1});
            require(contact.finish({{149, 68}, 1}) && !pixels().same_pixels(initial) && pixels(1).same_pixels(initial),
                    "liquify missed the active binary plane or changed its neighbour");
            auto result = pixels();
            require(result.depth == 1 && result.resolution == 1152 && result.pixel(1024, 23 * 8).a,
                    "liquify discarded subpixel coverage outside the brush");
            auto stored = decode_cel(encode_cel(doc.data, SavePolicy::LegacyCanonical, false));
            require(stored.active_plane()->raster->same_pixels(result), "binary liquify changed on reopen");
            doc.undo();
            require(pixels().same_pixels(initial), "liquify did not undo on a correction plane");
            o.process.parallel = false;
            require(edit(p, o, path, false).changed && result.same_pixels(pixels()),
                    "line warp depended on preview cadence or parallelism");
            doc.undo();
        }
        auto o = options("studio/liquify/push");
        o.process.diameter = 84;
        o.process.strength = 100;
        o.process.hardness = 80;
        o.process.whole_canvas = false;
        doc.set_region_selection(rectangle_selection({100, 40, 90, 26}));
        ArtChecks checks;
        checks.layers.insert(doc.data.layers.front().common.runtime_identity);
        auto targets = selected_art(doc.data, checks, ArtUse::Warp);
        require(targets.at(0).size() == 2, "selected binary planes excluded from liquify");
        o.targets = std::make_shared<ArtTargets>(targets);
        const ToolPath short_drag{{132, 60, 1}, {133.375, 60, 1}};
        require(edit(p, o, short_drag, false).changed && pixels().same_pixels(pixels(1)) &&
                    pixels().pixel(1024 + 11, 62 * 8).a && !pixels().pixel(1024, 62 * 8).a &&
                    pixels().pixel(1024, 70 * 8).a,
                "line warp rounded to full paper pixels or ignored layer offset, mask or checked planes");
        doc.undo();
        require(pixels().same_pixels(initial) && pixels(1).same_pixels(initial), "checked liquid planes split undo");
    }
}
void displace() {
    auto p = Project::create(350, 188, 200, 1, false);
    auto& doc = *p.active().document;
    const auto raster = [&]() -> Raster& { return *doc.data.active_plane()->raster; };
    for (int y = 0; y < 188; ++y)
        for (int x = 0; x < 350; ++x)
            raster().set_pixel(x, y, Pixel::rgba8(x & 255, y, (x * y) & 255, (x + 2 * y) & 255));
    auto initial = raster();
    std::vector<ToolPoint> path{{106, 76}, {161, 73}, {230, 117}, {283, 96}};
    for (auto mode : {"push", "expand", "pinch", "left", "right", "clockwise", "counter"}) {
        auto o = options(std::string("studio/liquify/") + mode);
        o.process.diameter = 173;
        o.process.gpu = false;
        Gesture stroke(p, o, {{106, 76}, 1});
        for (auto v : path) {
            stroke.feed({{v.x, v.y}, 1});
            auto preview = stroke.preview();
            require(initial.same_pixels(raster()), "intermediate warp modified the working layer");
        }
        require(stroke.finish({{283, 96}, 1}) && !initial.same_pixels(raster()), "empty displacement");
        auto first = raster();
        require(first.pixel(349, 0) == initial.pixel(349, 0), "liquify wrote outside the footprint");
        doc.undo();
        require(initial.same_pixels(raster()) && !doc.can_undo(), "warp was not one undo step");
        o.process.parallel = false;
        require(edit(p, o, path, false).changed && raster().same_pixels(first),
                "parallel results depend on preview cadence");
        doc.undo();
        o.process.strength = 0;
        require(!edit(p, o, path, false).changed && raster().same_pixels(initial), "zero strength displacement");
    }
    auto dot = options("studio/dot/pixel");
    require(edit(p, dot, {{105, 41}, {270, 41}}, false).changed, "pixel tool");
    for (int x = 105; x <= 270; ++x)
        require(raster().pixel(x, 41) == Pixel::rgba8(255, 0, 0) && raster().pixel(x, 42) == initial.pixel(x, 42),
                "stair-step gap or widened pixel pen");
    doc.undo();
    auto clone = options("studio/clone/fixed");
    clone.process.src_x = 110.5;
    clone.process.src_y = 72.5;
    clone.process.diameter = 20;
    require(edit(p, clone, {{276.5, 72.5}, {286.5, 72.5}}, false).changed, "copy source");
    auto expected = over(initial.pixel(276, 72), initial.pixel(110, 72));
    require(raster().pixel(276, 72) == Pixel::rgba8((expected.r + 128) / 257, (expected.g + 128) / 257,
                                                    (expected.b + 128) / 257, (expected.a + 128) / 257),
            "clone ignored the registered source or applied opacity twice");
    doc.undo();
    auto o = options("studio/liquify/push");
    o.process.diameter = 217;
    o.process.dragged_only = true;
    doc.region_selection = rectangle_selection({125, 10, 151, 163});
    require(edit(p, o, path, false).changed && !raster().same_pixels(initial), "selection blocked all displacement");
    for (int y = 0; y < 188; ++y)
        for (int x = 0; x < 350; ++x)
            if (!doc.region_selection.contains_document(x, y))
                require(raster().pixel(x, y) == initial.pixel(x, y), "selection did not confine displacement");
    require(raster().pixel(135, 96) == initial.pixel(135, 96), "read source outside traced selection");
    doc.undo();
    std::stop_source stop;
    stop.request_stop();
    refused(
        [&] {
            canvas::parallel_tiles(4, true, stop.get_token(), [](auto) { throw std::logic_error("unexpected call"); });
        },
        "canceled work accepted");
    refused(
        [&] {
            canvas::parallel_tiles(5, true, {}, [](auto i) {
                if (i == 2)
                    throw std::runtime_error("worker error");
            });
        },
        "parallel worker error lost");
}
void controlled_geometry() {
    // Evaluate the polynomial independently of the incremental construction.
    const std::array poses{PenAxes{3, 10, 352, 100}, PenAxes{29, 18, 355, 980}, PenAxes{15, 8, 5, 1550},
                           PenAxes{-1, 6, 8, 300}};
    auto half = path_pose(poses, Form::Cubic, 2, 5);
    require(std::abs(half.tilt_x - 16.75) < 1.e-8 && std::abs(std::remainder(half.rotation, 360.)) < 1.e-8 &&
                half.time_ns == 200,
            "cubic tablet pose changed rotation direction or used the handle tap as the endpoint");
    require(path_pose(poses, Form::Polyline, 1, 4).tilt_x == 29 && path_pose(poses, Form::Line, 1, 3).time_ns == 200,
            "pose lost on polyline or straight input");
    const ToolPath controls{{10, 60, .15}, {10, 20, .80}, {90, 20, .35}, {90, 60, .55}};
    auto cfg = options("studio/figures/bezier").process;
    auto curve = construct_paths(controls, cfg).at(0);
    require(curve.size() > 2, "cubic reduced to chord");
    for (std::size_t i = 0; i < curve.size(); ++i) {
        double t = double(i) / (curve.size() - 1), u = 1 - t;
        double x = 10 + 80 * t * t * (3 - 2 * t), y = 60 - 120 * t * u;
        double pressure = .15 * u * u * u + 2.4 * t * u * u + 1.05 * t * t * u + .55 * t * t * t;
        require(std::abs(curve[i].x - x) < 1.e-8 && std::abs(curve[i].y - y) < 1.e-8 &&
                    std::abs(curve[i].pressure - pressure) < 1.e-8,
                "cubic shape or pressure interpolation");
    }
    for (auto mode : {Output::GuideCurve, Output::Select, Output::DrawInk}) {
        cfg.output = mode;
        auto result = construct_paths(controls, cfg).at(0);
        require(result.size() == curve.size() && result[2].y == curve[2].y, "input changed with output");
    }
    cfg.output = Output::Speed;
    cfg.copies = 3;
    cfg.diameter = 2;
    auto traces = construct_paths(controls, cfg);
    auto mid = curve.size() / 2;
    require(traces.size() == 3 && traces[1][mid].y == curve[mid].y &&
                std::abs(traces.front()[mid].y - traces.back()[mid].y) > 7.9,
            "speed lines ignored curve");
    cfg.output = Output::Focus;
    cfg.copies = 4;
    auto rays = construct_paths(controls, cfg);
    require(rays.size() == 4 && rays[0].front().x > 10 && rays[0].front().y < 60 &&
                std::abs(rays[1].back().x - 10) < 1.e-8 && std::abs(rays[1].back().y - 140) < 1.e-8,
            "focus rays discarded entered controls or center");
    cfg.input = Form::Polyline;
    cfg.output = Output::Divide;
    auto edges = construct_paths(ToolPath{{10, 10}, {50, 10}, {50, 65}}, cfg);
    require(edges.size() == 2 && edges[0].size() == 3 && edges[0][1].x == 48 && edges[0][1].y == 12 &&
                edges[1][1].x == 52 && edges[1][1].y == 8,
            "divider lost bend");
    cfg.output = Output::Speed;
    cfg.copies = 65535;
    auto preview = construct_paths(ToolPath(180), cfg, 4096);
    require(!preview.empty() && preview.size() * 180 <= 4096 && preview.front().size() == 180,
            "guide budget changed the original stroke or failed to bound copies");
    refused([&] { construct_paths(ToolPath(180), cfg); }, "oversized speed lines were accepted");
}
void fill_parameters() {
    const auto red = Pixel::rgba8(255, 0, 0), green = Pixel::rgba8(0, 255, 0), blue = Pixel::rgba8(0, 0, 255),
               black = Pixel::rgba8(0, 0, 0), white = Pixel::rgba8(255, 255, 255);
    auto p = Project::create(100, 80, 144, 1, false);
    auto& doc = *p.active().document;
    auto raster = [&]() -> Raster& { return *doc.data.active_plane()->raster; };
    auto at = [&](int x, int y) { return raster().pixel(x, y); };
    auto dot = [&](int x, int y, Pixel c) { raster().set_pixel(x, y, c); };
    auto fill = options("studio/fillRegion/active");
    for (int y = 0; y < 80; ++y)
        dot(50, y, blue);
    fill.process.parameters.exclude_seed = true;
    fill.process.parameters.seed_color.channels = {0, 0, UINT32_MAX};
    require(!edit(p, fill, {{50, 23}}).changed && at(50, 23) == blue && !doc.can_undo(), "excluded seed still painted");
    fill.process.parameters.include_outline = true;
    require(edit(p, fill, {{10, 42}}).changed && at(50, 42) == red && !at(51, 42).a,
            "omitted or crossed the chosen perimeter ink");
    doc.undo();
    fill.process.parameters.boundary_colors[1].disabled = true;
    require(edit(p, fill, {{10, 42}}).changed && at(50, 42) == blue, "disabled perimeter color still included");
    doc.undo();
    fill.process.parameters = {};
    fill.process.snap_symmetry = true;
    fill.process.opacity = 50;
    fill.guide = std::make_shared<SnapGuide>(SnapGuide{Output::Symmetry, {{50, 0}, {50, 80}}, 2, true});
    require(edit(p, fill, {{8, 40}}).changed && at(8, 40).a == at(92, 40).a && at(8, 40).a > 31500 &&
                at(50, 30) == blue,
            "mirrored bucket did not reach both sides");
    doc.undo();
    for (int y = 0; y < 80; ++y)
        dot(50, y, Pixel{});
    require(edit(p, fill, {{8, 40}}).changed && at(8, 40).a < 33100, "symmetry filled an overlapping region twice");
    doc.undo();
    auto& base = doc.data.base;
    base.lengths[6] = {10, 0, 144};
    base.lengths[9] = {7, 0, 144};
    fill.guide.reset();
    fill.process.opacity = 100;
    fill.process.parameters.refer_frame = true;
    require(edit(p, fill, {{20, 40}}).changed && at(10, 72) == red && !at(9, 10).a && !at(10, 73).a,
            "ignored inner frame");
    doc.undo();
    fill.process.parameters.refer_frame = false;
    for (int y = 0; y <= 40; ++y) {
        dot(36, y, black);
        dot(40, y, black);
    }
    for (int x = 36; x <= 40; ++x)
        dot(x, 0, black);
    fill.process.gap = 3;
    fill.process.narrow = false;
    require(edit(p, fill, {{20, 60}}).changed && !at(38, 26).a, "closed neck not respected");
    doc.undo();
    fill.process.narrow = true;
    require(edit(p, fill, {{20, 60}}).changed && at(38, 26) == red && at(40, 26) == black,
            "narrow area option lost a blind channel");
    doc.undo();
    auto dust = options("studio/fillRegion/dust");
    dust.process.parameters.particle_limit = {2, 0};
    dot(11, 11, white);
    dot(15, 11, red);
    for (int x = 20; x <= 22; ++x)
        dot(x, 11, blue);
    const ToolPath box{{5, 5}, {31, 49}};
    require(edit(p, dust, box).changed && !at(11, 11).a && !at(15, 11).a && at(21, 11) == blue,
            "transparent dust size");
    doc.undo();
    dust.process.parameters.dust_mode = 1;
    require(edit(p, dust, box).changed && at(15, 11) == white && at(21, 11) == blue, "white paper dust");
    doc.undo();
    for (int y = 18; y < 26; ++y)
        for (int x = 11; x < 27; ++x)
            if (y != 21 || (x != 14 && x != 22))
                dot(x, y, x < 19 ? green : blue);
    dust.process.parameters.dust_mode = 2;
    require(edit(p, dust, box).changed && at(14, 21) == green && at(22, 21) == blue && !at(10, 10).a,
            "each hole needs its own surrounding color");
    doc.undo();
    dust.process.parameters.dust_mode = 3;
    require(edit(p, dust, box).changed && at(14, 21) == red && at(22, 21) == red, "gap fill ignored active ink");
    doc.undo();
    auto select = options("studio/selectRegion/dust");
    select.process.input = Form::Box;
    select.process.parameters.select_dust = 2;
    require(edit(p, select, box).changed && doc.region_selection.contains_document(14, 21) &&
                !doc.region_selection.contains_document(11, 11),
            "transparent pinhole selection");
}
void figure_parameters() {
    auto shape = options("studio/figures/box");
    auto& cfg = shape.process;
    auto& v = cfg.parameters;
    v.center = true;
    v.aspect = true;
    v.aspect_mode = 1;
    cfg.working_dpi = 254;
    v.width = {8, 2};
    v.height = {.4, 1};
    const ToolPath drag{{70, 70}, {110, 90}};
    auto rect = construct_paths(drag, cfg).at(0);
    require(rect.size() == 5 && std::abs(rect[0].x - 30) < 1e-7 && std::abs(rect[0].y - 50) < 1e-7 &&
                std::abs(rect[2].x - 110) < 1e-7 && std::abs(rect[2].y - 90) < 1e-7,
            "centred metric rectangle");
    v.rotate_after = true;
    auto turned = construct_paths(ToolPath{{70, 70}, {110, 90}, {50, 110}}, cfg).at(0);
    require(std::abs(turned[0].x - 90) < 1e-6 && std::abs(turned[0].y - 30) < 1e-6, "rotation pivot drifted");
    v.rotate_after = false;
    v.round_corners = true;
    v.round_by = 1;
    v.radius = {2, 2};
    auto rounded = construct_paths(drag, cfg).at(0);
    require(rounded.size() > 10 && std::abs(rounded[0].x - 30) < 1e-6 && std::abs(rounded[0].y - 60) < 1e-6,
            "rounded box did not honor the physical corner size");
    v.round_by = 0;
    v.roundness = 25;
    auto proportional = construct_paths(ToolPath{{70, 70}}, cfg).at(0);
    require(std::abs(proportional[0].x - 30) < 1e-6 && std::abs(proportional[0].y - 55) < 1e-6,
            "percentage corners used the stored length");
    // At 25%, the 80px and 40px edges meet their curve 10px and
    // 5px from the corner. Its midpoint is one quarter of each offset.
    auto right = std::ranges::find_if(proportional, [](auto p) { return p.x >= 32.5; });
    require(right != proportional.begin() && right != proportional.end(), "missing corner");
    auto left = std::prev(right);
    const auto y = std::lerp(left->y, right->y, (32.5 - left->x) / (right->x - left->x));
    require(std::abs(y - 51.25) < .1 && std::ranges::any_of(proportional,
                                                            [](const auto& point) {
                                                                return std::abs(point.x - 40) < 1e-6 &&
                                                                       std::abs(point.y - 50) < 1e-6;
                                                            }),
            "proportional corners lost the independent edge lengths or quadratic shape");
    v.round_by = 1;
    v.draw_mode = 2;
    v.line_source = 2;
    v.line_color.channels = {0, UINT32_MAX, 0};
    v.fill_source = 1;
    cfg.antialias_level = 3;
    auto project = Project::create(160, 140, 254, 1, false);
    auto& doc = *project.active().document;
    auto pixel = [&](int x, int y) { return doc.data.active_plane()->raster->pixel(x, y); };
    require(edit(project, shape, drag).changed, "no change from shape");
    require(pixel(70, 70) == Pixel::rgba8(0, 0, 255), "missing blue fill");
    const auto edge = pixel(70, 50);
    require(edge.g > edge.b && edge.r == 0 && edge.a == 65535, "missing green outline over opaque blue");
    require(!pixel(30, 50).a, "rounded corner painted outside radius");
    doc.undo();
    require(!doc.can_undo() && !pixel(70, 70).a && !pixel(70, 50).a,
            "painted shape has separate outline and fill undo");
    v.draw_mode = 0;
    cfg.opacity = 50;
    auto select = options("studio/selectRegion/box");
    select.process.parameters = v;
    select.process.working_dpi = cfg.working_dpi;
    require(edit(project, select, drag).changed && doc.region_selection.contains_document(50, 70) &&
                !doc.region_selection.contains_document(30, 50),
            "select and draw use different outlines");
    doc.region_selection = rectangle_selection({40, 20, 100, 90});
    require(edit(project, shape, drag).changed && pixel(70, 70).r == 65535 &&
                std::abs(int(pixel(70, 70).a) - 32768) <= 129 && !pixel(39, 60).a && !pixel(70, 49).a,
            "fill-only used the wrong ink, opacity or clipping");
    bool soft = false;
    for (int y = 50; y < 60; ++y)
        for (int x = 100; x < 110; ++x)
            soft |= pixel(x, y).a > 0 && pixel(x, y).a < 32000;
    require(soft, "rounded solid has no fractional coverage");
    cfg.input = Form::Polyline;
    v = {};
    v.curve_kind = 1;
    v.close_path = true;
    ToolPath anchors{{2, 4}, {60, 7}, {88, 28}, {39, 80}, {10, 66}};
    auto spline = construct_paths(anchors, cfg).at(0);
    require(spline.size() > anchors.size() && spline[0].x == spline.back().x && spline[0].y == spline.back().y,
            "open continuous spline");
    for (auto anchor : anchors)
        require(std::ranges::any_of(spline, [&](auto p) { return p.x == anchor.x && p.y == anchor.y; }),
                "dropped spline anchor");
    cfg.input = Form::Line;
    v.lock_line = true;
    v.line_step = 30;
    auto line = construct_paths(ToolPath{{2, 4}, {60, 35}}, cfg).at(0);
    require(std::abs((line[1].x - 2) / (line[1].y - 4) - std::sqrt(3.)) < 1.e-6, "line angle constraint");
}
void redraw_options() {
    auto project = Project::create(320, 194, 144, 1, true);
    auto& doc = *project.active().document;
    auto ink = options("studio/figures/line");
    require(edit(project, ink, {{42, 61}, {224, 61}}).changed, "redraw source");
    auto paths = [&](const DocumentData& d) {
        const auto& layer = d.layers.at(d.current_layer);
        return brush::drawing_strokes(layer, layer.current_plane);
    };
    const auto source = paths(doc.data);
    auto redraw = options("studio/redraw/line");
    const ToolPath gesture{{44, 61}, {96, 111}, {168, 94}, {236, 62}};
    auto& cfg = redraw.process.parameters;
    for (int mode = 0; mode < 3; ++mode) {
        cfg.redraw_ends = mode;
        require(edit(project, redraw, gesture).changed, "no geometry after redraw");
        auto trace = paths(doc.data).at(0).spans.front();
        require(trace.x0 == (mode == 0 ? 42 : 44) * 16 && trace.x1 == (mode == 2 ? 236 : 224) * 16,
                "redraw ignored fixed ends");
        doc.undo();
        auto reversed = gesture;
        std::ranges::reverse(reversed);
        reversed.front().x = 222;
        require(edit(project, redraw, reversed).changed, "reverse redraw");
        trace = paths(doc.data).at(0).spans.front();
        require(trace.x0 == (mode < 2 ? 42 : 44) * 16 && trace.x1 == (mode == 0 ? 224 : 222) * 16,
                "reverse redraw moved the wrong endpoint");
        doc.undo();
    }
    auto width = options("studio/redraw/width");
    width.process.diameter = 14;
    width.process.pressure = true;
    require(edit(project, width, {{42, 61, .15}, {128, 61, 1.}, {224, 61, .19}}).changed, "pressure width");
    auto thin = paths(doc.data);
    auto span = thin.at(0).spans.front();
    require(!span.fixed_width && span.width.size() > 2 &&
                std::bit_cast<float>(span.width[span.width.size() / 2].scale_bits) >
                    3 * std::bit_cast<float>(span.width[0].scale_bits),
            "pressure was flattened to a uniform width");
    require(paths(decode_cel(encode_cel(doc.data))) == thin, "redrawn width changed on reload");
    doc.undo();
    require(paths(doc.data) == source, "width undo changed the source path");
    require(edit(project, ink, {{240, 62}, {303, 115}}).changed, "release neighbour");
    auto pair = paths(doc.data);
    cfg.redraw_connect = true;
    require(edit(project, redraw, gesture).changed, "connected redraw");
    require(paths(doc.data).size() == 1, "releasing near another tip did not join it");
    doc.undo();
    require(paths(doc.data) == pair, "joining a redrawn line leaked a second history step");
}
void correct_vector_range() {
    auto project = Project::create(420, 245, 254, 1, true);
    auto& doc = *project.active().document;
    auto draw = [&](std::string_view id, ToolPath path) {
        auto pen = options(id);
        pen.input_path = std::make_shared<const ToolPath>(std::move(path));
        require(apply_paths(doc, pen), "vector correction setup");
    };
    draw("studio/figures/line", {{50, 60}, {64, 60}});
    draw("studio/figures/curve", {{130, 92}, {135, 12}, {139, 92}});
    draw("studio/figures/line", {{234, 60}, {242, 60}});
    auto geometry = [&](const DocumentData& d) {
        auto& l = d.layers.at(d.current_layer);
        return brush::drawing_strokes(l, l.current_plane);
    };
    auto paths = geometry(doc.data);
    require(paths.size() == 3 && paths[1].spans.size() == 1 && !paths[1].spans[0].linear, "expected editable curve");
    auto tool = options("native/smooth");
    auto& cfg = tool.process.parameters;
    cfg.simplify = false;
    cfg.delete_short = true;
    cfg.short_length = {2, 2};  // 2 mm at 254 dpi = 20 pixels
    tool.range_bounds = {35, 10, 150, 116};
    auto run = [&](bool changed) {
        auto job = edit(project, tool, {{40, 50}, {170, 110}}, false);
        require(job.changed == changed, "wrong vector-filter edit status");
        return geometry(doc.data);
    };
    auto filtered = run(true);
    require(filtered.size() == 2 && filtered.front() == paths[1] && filtered.back() == paths[2],
            "short-line removal used the chord length or ignored its range");
    require(geometry(decode_cel(encode_cel(doc.data))) == filtered, "short-line deletion did not survive saving");
    doc.undo();
    require(geometry(doc.data) == paths, "deleting short lines did not undo together");
    doc.region_selection = rectangle_selection({52, 40, 80, 100});
    require(run(false) == paths, "partly selected short line removed");
    doc.region_selection = cleared_selection();
    cfg.delete_short = false;
    cfg.convert_curves = true;
    cfg.convert_kind = 0;
    auto flat = run(true);
    require(flat.size() == 3 && flat[0] == paths[0] && flat[2] == paths[2] && flat[1].spans.size() > 1 &&
                std::ranges::all_of(flat[1].spans, [](const auto& v) { return v.linear; }),
            "curve conversion flattened a neighbouring line or discarded the bend");
    auto& samples = flat[1].spans;
    for (int n = 0; n <= 400; ++n) {
        auto q = brush::point_on_span(paths[1].spans.front(), n / 400.);
        auto hit = brush::nearest_span(std::span(&flat[1], 1), q);
        require(hit.has_value(), "lost converted arc");
        auto pt = brush::point_on_span(samples[hit->span], hit->parameter);
        require(std::hypot(q.x - pt.x, q.y - pt.y) < 1.3, "flattening deviated by more than a grid unit and rounding");
    }
    cfg.convert_kind = 2;
    auto quadratic = run(true);
    require(std::ranges::all_of(quadratic[1].spans, [](const auto& s) { return !s.linear; }) &&
                quadratic[2] == paths[2],
            "quadratic conversion or range filter lost");
    doc.undo();
    doc.undo();
    require(geometry(doc.data) == paths, "conversion history did not restore original widths and anchors");
    cfg.convert_kind = 1;
    draw("studio/figures/poly", {{38, 147}, {110, 200}, {190, 155}, {222, 180}});
    tool.range_bounds = {20, 140, 295, 80};
    auto smooth = run(true);
    require(smooth.size() == 4 && std::ranges::all_of(smooth.back().spans, [](const auto& s) { return !s.linear; }) &&
                smooth.back().spans.front().x0 == 38 * 16 && smooth.back().spans.back().x1 == 222 * 16,
            "spline conversion lost the two endpoints");
    doc.undo();
    cfg.convert_kind = 3;
    auto cubic = run(true);
    require(cubic.size() == 4 && cubic.back().spans.front().x0 == 38 * 16 && !cubic.back().spans.front().linear,
            "cubic conversion did not leave editable line controls");
}
void editable_curves() {
    Temporary tmp;
    auto p = Project::create(500, 320, 200, 1, true);
    auto& doc = *p.active().document;
    auto lines = [](const DocumentData& d) {
        auto& layer = d.layers.at(d.current_layer);
        return brush::drawing_strokes(layer, layer.current_plane);
    };
    auto parabola = options("studio/figures/curve");
    require(edit(p, parabola, {{20, 200}, {48, 20}, {235, 200}}).changed, "quadratic not drawn");
    auto previous = lines(doc.data);
    require(previous.size() == 1 && previous.front().spans.size() == 1 &&
                previous.front().spans.front().control_x == 48 * 16 &&
                previous.front().spans.front().control_y == 20 * 16,
            "quadratic handle was flattened");
    auto bezier = options("studio/figures/bezier");
    require(edit(p, bezier, {{10, 170}, {20, 0}, {430, 280}, {440, 122}}).changed, "cubic not drawn");
    auto live = lines(doc.data);
    require(live.size() == 2 && live[0] == previous[0], "native insertion changed previous curve");
    auto& spans = live.back().spans;
    require(spans.size() > 1 && spans.size() < 16, "cubic should use a compact chain of quadratic spans");
    for (unsigned k = 0; k <= 4096; ++k) {
        double t = double(k) / 4096, u = 1 - t;
        auto x = 10 * u * u * u + 60 * u * u * t + 1290 * u * t * t + 440 * t * t * t;
        auto y = 170 * u * u * u + 840 * u * t * t + 122 * t * t * t;
        auto s = std::min(spans.size() - 1, std::size_t(t * spans.size()));
        auto actual = brush::point_on_span(spans[s], t * spans.size() - s);
        require(std::hypot(actual.x / 16 - x, actual.y / 16 - y) < .1, "stored cubic error exceeded 0.1 pixel");
    }
    doc.undo();
    require(lines(doc.data) == previous, "undo cubic changed earlier path");
    doc.redo();
    require(lines(doc.data) == live, "redo cubic changed span boundaries");
    p.save(p.active_id(), tmp.path / "figure.dga");
    auto reopened = Project::open(tmp.path / "figure.dga");
    require(lines(reopened.active().document->data) == live, "stored vector controls failed DGA round trip");
    // Native insertion must not bypass the existing clipping path.
    doc.region_selection = rectangle_selection({0, 0, 70, 250});
    require(edit(p, bezier, {{15, 170}, {24, 45}, {410, 202}, {440, 122}}).changed, "selected cubic not drawn");
    auto cropped = lines(doc.data);
    require(cropped.size() > live.size(), "selected cubic missing");
    for (std::size_t i = live.size(); i < cropped.size(); ++i)
        for (auto& s : cropped[i].spans)
            require(std::max(s.x0, s.x1) <= 71 * 16, "curve ignored clipping");
}
void duplicate_selected() {
    for (bool vector : {false, true}) {
        auto p = Project::create(400, 180, 144, 1, vector);
        auto& doc = *p.active().document;
        auto line = options("studio/figures/line");
        require(edit(p, line, {{20, 32}, {358, 32}}).changed, "move test stroke");
        const auto& owner = doc.data.layers.at(doc.data.current_layer);
        auto before = PreviewScene(doc.data).render_layers({0, 0, 400, 180}).pixels();
        const auto original =
            vector ? brush::drawing_strokes(owner, owner.current_plane) : std::vector<brush::NativeStroke>{};
        auto patch = rectangle_selection({65, 18, 60, 27});
        patch.vector_flags = 0x321;
        doc.region_selection = patch;
        auto targets = selected_art(doc.data, {}, ArtUse::Transform);
        auto update =
            transform_checked_art(doc.data, patch, patch, Homography::translate(12, 65), targets, false, {}, true);
        require(update.changed, "copy selection did not move the duplicate");
        publish_transform(doc, std::move(update), "Duplicate");
        auto image = PreviewScene(doc.data).render_layers({0, 0, 400, 180});
        require(image.pixel(89, 32).a && image.pixel(101, 97).a && !image.pixel(198, 97).a &&
                    doc.region_selection.contains_document(101, 97) && !doc.region_selection.contains_document(101, 32),
                "selected copy moved the source or an unrelated part");
        if (vector) {
            const auto& target = doc.data.layers[doc.data.current_layer];
            auto traces = brush::drawing_strokes(target, target.current_plane);
            require(traces.size() > original.size() && traces.front() == original.front(),
                    "vector copy changed the original");
        }
        doc.undo();
        require(PreviewScene(doc.data).render_layers({0, 0, 400, 180}).pixels() == before &&
                    doc.region_selection.contains_document(90, 32),
                "move undo did not restore selection and pixels");
        doc.redo();
        require(PreviewScene(doc.data).render_layers({0, 0, 400, 180}).pixels() == image.pixels(), "duplicate redo");
        if (vector) {
            auto warp = options("studio/liquify/push");
            warp.process.diameter = 40;
            warp.process.strength = 88;
            require(edit(p, warp, {{100, 97}, {100, 104}, {100, 111}}, false).changed, "duplicate cannot be liquified");
            const auto& changed = doc.data.layers.at(doc.data.current_layer);
            require(brush::drawing_strokes(changed, changed.current_plane).front() == original.front(),
                    "moving the duplicate displaced a shared anchor of the original");
        }
    }
}
void panels_and_effects() {
    using Purpose = LayerAppearance::Purpose;
    Temporary temp;
    for (int mode = 0; mode < 3; ++mode) {
        auto project = Project::create(172, 110, 144, 1, false);
        auto& doc = *project.active().document;
        const auto original = doc.data.layers.size();
        auto frame = options("studio/comic/rect");
        auto& params = frame.process.parameters;
        params.round_corners = true;
        params.round_by = 1;
        params.radius = {16, 0};
        require(edit(project, frame, {{6, 6}, {162, 104}}).changed, "failed to create frame");
        auto& data = doc.data;
        auto& current = data.layers.at(data.current_layer);
        require(data.layers.size() == original + 3 && data.groups.size() == 1 &&
                    current.appearance.purpose == Purpose::FrameBase && current.appearance.coverage(16, 16) == 255 &&
                    !current.appearance.coverage(6, 6) && !current.appearance.coverage(165, 20),
                "frame boundaries or destination layers");
        const auto mark = Pixel::rgba8(81, 20, 18);
        data.active_plane()->raster->set_pixel(46, 30, mark);
        data.active_plane()->raster->set_pixel(132, 30, mark);
        auto cut = options("studio/comic/divide");
        cut.process.parameters.division = mode;
        cut.process.parameters.default_gap = false;
        cut.process.parameters.across_gap = {10, 0};
        require(edit(project, cut, {{80, 2}, {80, 108}}).changed, "failed to cut frame");
        require(data.groups.size() == (mode == 2 ? 1u : 2u), "wrong number of frame folders");
        int left = 0, right = 0, papers = 0;
        for (const auto& layer : data.layers) {
            const auto& a = layer.appearance;
            if (a.purpose == Purpose::FramePaper)
                ++papers;
            if (a.purpose != Purpose::FrameBase)
                continue;
            const auto& r = *layer.planes.at(layer.current_plane).raster;
            require(!a.coverage(75, 34) && !a.coverage(84, 34), "gutter does not match horizontal gap");
            left += a.coverage(74, 34) && r.pixel(46, 30) == mark;
            right += a.coverage(85, 34) && r.pixel(132, 30) == mark;
        }
        require(left == 1 && right == (mode != 1) && papers == (mode == 2 ? 1 : 2),
                "cut copied artwork into the wrong folder");
        doc.undo();
        require(doc.data.groups.size() == 1 && doc.data.active_plane()->raster->pixel(46, 30) == mark,
                "cut undo lost art");
        doc.redo();
        if (!mode) {
            auto file = temp.path / "panels.cel";
            project.save(project.active_id(), file);
            auto loaded = Project::open(file);
            const auto& out = loaded.active().document->data;
            require(out.groups.size() == 2 &&
                        std::ranges::count_if(out.layers,
                                              [](auto& l) {
                                                  return l.appearance.purpose == Purpose::FrameBase &&
                                                         l.appearance.mask && !l.appearance.coverage(77, 33);
                                              }) == 2,
                    "frame role or independent masks lost in saved drawing");
        }
    }
    auto p = Project::create(274, 216, 144, 1, false);
    auto& doc = *p.active().document;
    auto count = doc.data.layers.size();
    auto focus = options("studio/effects/focus");
    auto& f = focus.process.parameters;
    f.center = true;
    f.focus_angle = 45;
    f.length = {15, 0};
    f.focus_layer = 1;
    f.fill_center = true;
    f.focus_opacity = 45;
    ToolPath oval{{132, 100}, {182, 135}};
    auto layout = effect_lines(oval, focus.process, 0, {0, 0, 274, 216});
    require(layout.lines.size() == 8 && std::abs(layout.lines[0][0].y - 65) < .01 &&
                std::abs(layout.lines[2][1].x - 197) < .01,
            "focus interval, aperture, or length incorrect");
    require(edit(p, focus, oval).changed && doc.data.layers.size() == count + 1 &&
                doc.data.layers[doc.data.current_layer].appearance.purpose == Purpose::FocusLines,
            "new focus layer");
    const auto& face = *doc.data.active_plane()->raster;
    require(face.pixel(132, 100).b > 64000 && face.pixel(132, 100).a > 28000 && face.pixel(132, 100).a < 30100 &&
                face.pixel(190, 100).r > 62000 && face.pixel(190, 100).a && !face.pixel(207, 100).a,
            "focus origin or center opacity");
    f.focus_layer = 2;
    require(edit(p, focus, {{141, 92}, {189, 120}}).changed && doc.data.layers.size() == count + 1,
            "reuse selected focus layer");
    doc.undo();
    doc.undo();
    require(doc.data.layers.size() == count && !doc.can_undo(), "effect leaked destination layer");
    auto speed = options("studio/effects/speed");
    auto& s = speed.process.parameters;
    s.speed_gap = {10, 0};
    s.speed_angle = 0;
    s.speed_origin = 0;
    s.length = {24, 0};
    auto stream = [&](std::size_t budget) {
        return effect_lines(ToolPath{{60, 10}, {60, 110}}, speed.process, budget, {0, 0, 274, 216});
    };
    auto parallel = stream(0);
    require(parallel.lines.size() == 10 && parallel.lines.at(1).front().y == 20 && parallel.lines.at(1).back().x == 84,
            "speed lines did not follow the reference line");
    s.bundle = true;
    s.bundle_interval = 2;
    s.bundle_size = 2;
    s.width_jitter = true;
    s.width_variation = 77;
    auto groups = stream(0);
    require(groups.lines.size() == 6 && groups.lines.at(2).front().y == 50 && groups.widths[0] != groups.widths[1],
            "missing groups or width variation");
    s.curved_lines = true;
    s.spacing_jitter = true;
    s.start_jitter = true;
    s.length_jitter = true;
    auto final = stream(0), preview = stream(34);
    require(!preview.lines.empty() && preview.lines.front().size() > 2 &&
                final.lines[0][1].y == preview.lines[0][1].y && preview.widths[0] == final.widths[0],
            "preview re-rolled speed-line variation");
    auto balloon = options("studio/comic/oval");
    balloon.process.parameters.balloon_opacity = 40;
    require(edit(p, balloon, {{15, 35}, {125, 88}}).changed, "no balloon");
    require(doc.data.layers.at(doc.data.current_layer).appearance.purpose == Purpose::Balloon &&
                std::abs(int(doc.data.active_plane()->raster->pixel(60, 61).a) - 26214) < 257,
            "balloon fill");
    doc.undo();
    require(doc.data.layers.size() == count, "balloon created separate undo actions");
}
void geometry() {
    for (bool vector : {false, true}) {
        auto p = Project::create(260, 100, 200, 1, vector);
        auto& doc = *p.active().document;
        auto lines = [&] {
            auto& l = doc.data.layers.at(doc.data.current_layer);
            return brush::drawing_strokes(l, l.current_plane);
        };
        for (auto mode : {"box", "ellipse", "polygon", "line", "curve", "poly", "bezier"}) {
            auto s = options(std::string("studio/figures/") + mode);
            auto u = edit(p, s, {{8, 11}, {16, 42}, {45, 28}, {118, 84}});
            if (!u.changed)
                throw std::runtime_error(std::string("figure not drawn: ") + mode);
            if (vector)
                require(!lines().empty(), "lost native vector path");
            doc.undo();
            require(!doc.can_undo(), "figure created multiple history steps");
        }
        auto effect = options("studio/effects/speed");
        effect.process.copies = 6;
        require(edit(p, effect, {{9, 42}, {231, 42}}).changed, "speed lines");
        if (vector)
            require(lines().size() == 6, "missing speed line");
        doc.undo();
        require(!doc.can_undo(), "effect split undo");
        auto balloon = options("studio/comic/thought");
        require(edit(p, balloon, {{23, 26}, {134, 51}}).changed, "thought balloon");
        doc.undo();
        if (!vector)
            continue;
        auto straight = options("studio/figures/line");
        require(edit(p, straight, {{14, 17}, {123, 17}}).changed, "straight line setup");
        auto old = lines();
        auto redraw = options("studio/redraw/line");
        require(edit(p, redraw, {{15, 17}, {61, 47}, {120, 17}}).changed && lines() != old, "ordinary DGA reshape");
        auto changed = lines();
        doc.undo();
        require(lines() == old, "reshape undo");
        doc.redo();
        require(lines() == changed, "reshape redo");
        auto width = options("studio/redraw/width");
        require(edit(p, width, {{15, 17}, {61, 47}, {120, 17}}).changed && lines() != changed,
                "redraw native line width");
        doc.undo();
        require(lines() == changed, "width undo");
    }
}
void symmetry() {
    auto p = Project::create(214, 138, 200, 1, false);
    auto& doc = *p.active().document;
    auto pen = options("studio/dot/block");
    pen.guide = std::make_shared<const SnapGuide>(SnapGuide{Output::Symmetry, {{97.5, 12}, {97.5, 43}}, 2, true});
    Gesture stroke(p, pen, {{21.5, 55.5}, 1});
    auto preview = stroke.append({{27.5, 61.5}, 1});
    auto pixel = [&](int x) { return doc.data.active_plane()->raster->pixel(x, 55); };
    require(preview && !preview->tiles.empty() && !pixel(21).a && !pixel(173).a,
            "symmetry touched source during preview");
    require(stroke.finish({{31, 62}, 1}) && pixel(21).a && pixel(173).a, "mirror copy missing");
    doc.undo();
    require(!pixel(21).a && !pixel(173).a && !doc.can_undo(), "mirror undo");
    auto v = Project::create(214, 138, 200, 1, true);
    StrokeOptions vector;
    vector.guide = pen.guide;
    vector.pen.width_px = 2;
    require(edit(v, vector, {{45, 10}, {55, 23}, {70, 56}}, false).changed, "reflected vector missing");
    auto& d = *v.active().document;
    auto paths = [&] {
        auto& l = d.data.layers[d.data.current_layer];
        return brush::drawing_strokes(l, l.current_plane);
    };
    require(paths().size() == 2, "reflected vector identity");
    d.undo();
    require(paths().empty(), "both vectors should be removed");
}
void reattach_joins() {
    const Rect page{0, 0, 244, 156};
    auto project = Project::create(page.width, page.height, 200, 1, true);
    auto& doc = *project.active().document;
    auto poly = options("studio/figures/poly");
    poly.process.diameter = 3;
    const ToolPath route{{18, 45}, {91, 28}, {145, 43}, {225, 26}};
    require(edit(project, poly, route).changed, "first native stroke");
    auto single = PreviewScene(doc.data).render_layers(page);
    require(edit(project, poly, route).changed, "second coincident native stroke");
    auto owner = [&]() -> Layer& { return doc.data.layers.at(doc.data.current_layer); };
    const auto traces = brush::drawing_strokes(owner(), owner().current_plane);
    require(traces.size() == 2 && traces[0].spans.size() == traces[1].spans.size(), "two independent polyline objects");
    auto graph = decode_vector_line_archive(owner());
    auto join = [&](const auto& line) -> int& {
        const auto model = line.spans.front().model;
        return std::ranges::find(graph.models, model, &VectorPoolRecord<VectorModelCurve>::index)->value.crosspoints[1];
    };
    // Link the two identical corners, exactly as a shared saved profile.
    const auto first = join(traces[0]), second = join(traces[1]);
    require(first >= 0 && second >= 0 && first != second, "expected a join on each object");
    join(traces[1]) = first;
    std::erase_if(graph.crosspoints, [&](const auto& item) { return item.index == second; });
    owner().specific = encode_vector_line_archive(graph);
    auto initial = PreviewScene(doc.data).render_layers(page);
    auto move = traces[1];
    for (auto& span : move.spans) {
        span.y0 += 16 * 75;
        span.y1 += 16 * 75;
        span.control_y += 16 * 75;
    }
    require(brush::replace_path(doc, move.line, move, "Move object"), "control point movement rejected");
    graph = decode_vector_line_archive(owner());
    require(join(traces[0]) == first && join(move) != first, "moving a corner reused a stationary outline");
    const auto reopened = decode_cel(encode_cel(doc.data));
    auto result = PreviewScene(reopened).render_layers(page);
    for (int y = 0; y < 72; ++y)
        for (int x = 0; x < page.width; ++x) {
            require(result.pixel(x, y) == single.pixel(x, y),
                    "moving the upper stroke altered its stationary neighbour");
            require(result.pixel(x, y + 75) == single.pixel(x, y), "translated polyline changed shape at a join");
        }
    doc.undo();
    require(PreviewScene(doc.data).render_layers(page).pixels() == initial.pixels(),
            "undo did not restore shared joins");
    doc.redo();
    require(PreviewScene(doc.data).render_layers(page).pixels() == result.pixels(), "redo altered an endpoint profile");
}
void liquify_joins() {
    // Many short native models, each with its own absolute corner profiles.
    // A centreline-only check misses the strips joining old and new outlines.
    const Rect page{0, 0, 310, 140};
    for (bool aa : {true, false})
        for (bool sparse : {false, true}) {
            auto p = Project::create(page.width, page.height, 200, 1, true);
            auto& doc = *p.active().document;
            auto line = options("studio/figures/poly");
            line.process.diameter = 2;
            auto path = std::make_shared<ToolPath>();
            if (sparse)
                *path = {{15, 48}, {152, 58}, {275, 48}};
            else
                for (int i = 0; i <= 65; ++i)
                    path->push_back({15. + 4 * i, 58. + i % 2});
            line.input_path = path;
            require(apply_paths(doc, line), "profiled polyline setup");
            PreviewOptions display;
            display.retain_edit_buffers = true;
            display.drawing_vector_antialias = aa;
            auto image = [&](const DocumentData& d) {
                return PreviewScene(d, nullptr, nullptr, display).render_layers(page);
            };
            auto stage = std::make_shared<StrokeSurface>();
            stage->base = std::make_shared<PreviewScene>(doc.data, nullptr, nullptr, display);
            auto original = stage->base->render_layers(page);
            auto o = options("studio/liquify/push");
            o.process.diameter = 100;
            o.process.strength = 26;
            o.process.hardness = 0;
            o.process.pressure = false;
            o.live_antialias = aa;
            Gesture drag(p, o, {{152, 58}, 1}, {}, stage);
            for (int i = 1; i <= 20; ++i) {
                drag.feed({{152., 58. + 2 * i}, 1});
                if (i % 4 == 0)
                    (void)drag.preview();
            }
            require(stage->result != nullptr, "native liquify preview missing");
            auto preview = stage->result->render_layers(page);
            require(drag.finish({{152, 98}, 1}), "native liquify made no edit");
            auto after = image(doc.data);
            if (sparse) {
                const auto& layer = doc.data.layers.at(doc.data.current_layer);
                const auto strokes = brush::drawing_strokes(layer, layer.current_plane);
                require(strokes.size() == 1 && strokes.front().spans.size() > 2,
                        "liquify failed to subdivide the long line");
            }
            for (int x = 144; x < 161; ++x) {
                int first = page.height, last = -1;
                for (int y = 0; y < page.height; ++y)
                    if (after.pixel(x, y).a) {
                        first = std::min(first, y);
                        last = y;
                    }
                require(first >= 62 && first <= last && last - first <= 4,
                        "liquify stretched a join back to its old position");
            }
            require(preview.pixels() == after.pixels() &&
                        image(decode_cel(encode_cel(doc.data))).pixels() == after.pixels(),
                    "native liquify changed on release or reopen");
            doc.undo();
            require(image(doc.data).pixels() == original.pixels(), "undo left a deformed corner");
            doc.redo();
            require(image(doc.data).pixels() == after.pixels(), "redo lost a deformed corner");
        }
}
void warp_stack() {
    Temporary dir;
    auto p = Project::create(620, 158, 144, 1, true);
    auto& doc = *p.active().document;
    const auto vec = doc.data.current_layer;
    auto strokes = [&] {
        const auto& l = doc.data.layers.at(vec);
        return brush::drawing_strokes(l, l.current_plane);
    };
    auto o = options("studio/liquify/push");
    o.process.diameter = 68;
    o.process.strength = 84;
    o.process.gpu = false;
    const std::vector<ToolPoint> path{{254, 54}, {254, 68}, {252, 78}, {253, 85}};
    auto line = options("studio/figures/line");
    require(edit(p, line, {{3, 68}, {610, 68}}).changed, "create line through stamp");
    require(edit(p, line, {{40, 9}, {510, 9}}).changed, "create distant line");
    auto base = strokes();
    require(base.size() == 2, "line count before warp");
    auto n = doc.data.layers.size();
    for (unsigned i = 0; i < 4; ++i) {
        auto paper = make_document(620, 158, 32, 144);
        auto layer = paper.layers[paper.current_layer];
        layer.common.flags[2] = i == 0;
        if (i == 2)
            layer.common.flags[0] = 1;
        if (i == 3)
            layer.common.flags[1] = 0;
        layer.common.x = int(i) * 5;
        auto& raster = *layer.planes[layer.current_plane].raster;
        for (int x = 200; x < 300; ++x)
            raster.set_pixel(x, 68, Pixel::rgba8(175, 119, 72));
        doc.data.layers.push_back(std::move(layer));
    }
    auto touched = [&](std::size_t i) {
        const auto& l = doc.data.layers.at(n + i);
        return !l.planes[l.current_plane].raster->pixel(253 - l.common.x, 68).a;
    };
    for (int scope : {0, 1, 2, 3}) {
        o.process.scope = scope;
        auto done = edit(p, o, path, false);
        auto warped = strokes();
        require(done.changed && warped.size() == 2 && warped[0].line == base[0].line &&
                    warped[0].spans.size() > base[0].spans.size() && warped[1] == base[1],
                "vector warp changed line identity or missed stamp");
        require(touched(0) == (scope >= 2) && touched(1) == (scope == 3) && !touched(2) && !touched(3),
                "warp scope, layer offset or visibility");
        doc.undo();
        require(strokes() == base && !touched(0) && !touched(1), "one undo must restore all planes");
        doc.redo();
        require(strokes() == warped && touched(0) == (scope >= 2), "reapply stack");
        doc.undo();
    }
    const auto original_plane = doc.data.layers[vec].current_plane;
    duplicate_plane_entry(doc, vec, original_plane, original_plane + 1);
    const auto duplicate = doc.data.layers[vec].current_plane;
    const auto clone = strokes();
    require(clone.size() == base.size() && clone.front().line != base.front().line &&
                clone.front().spans.size() == base.front().spans.size(),
            "plane clone shared the editable vector graph");
    for (std::size_t i = 0; i < base[0].spans.size(); ++i) {
        const auto& a = base[0].spans[i];
        const auto& b = clone[0].spans[i];
        require(a.model != b.model && a.subcurve != b.subcurve && a.vertex_a != b.vertex_a &&
                    a.vertex_b != b.vertex_b && a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1 &&
                    a.control_x == b.control_x && a.control_y == b.control_y && a.width == b.width,
                "corrupt plane copy");
    }
    auto& list = doc.data.layers;
    ArtChecks checked;
    checked.planes.insert({list[vec].common.runtime_identity, list[vec].planes[duplicate].common.runtime_identity});
    checked.layers.insert(list[n].common.runtime_identity);
    doc.data.groups.push_back({611, 0, n, "A"});
    doc.data.groups.push_back({612, 611, n, "B"});
    list[n].appearance.group = 612;
    list[n + 1].appearance.group = 612;
    list[n + 2].appearance.group = 611;
    checked.groups.insert(611);
    auto warp = selected_art(doc.data, checked, ArtUse::Warp);
    require(warp.size() == 3 && warp.at(vec) == std::vector<std::size_t>{std::size_t(duplicate)} && warp.contains(n) &&
                warp.contains(n + 1),
            "mixed targets included a hidden, locked or sibling plane");
    const auto roi = rectangle_selection({210, 45, 84, 62}, {}, {620, 158});
    doc.set_region_selection(roi);
    const auto movement = Homography::translate(0, 21);
    auto move = transform_checked_art(doc.data, roi, roi, movement, warp, false);
    publish_transform(doc, std::move(move), "mixed");
    require(touched(0) && touched(1) && !touched(2) && strokes() != clone &&
                brush::drawing_strokes(doc.data.layers[vec], original_plane) == base &&
                doc.region_selection.contains_document(238, 113),
            "mixed move target or selection");
    doc.undo();
    require(strokes() == clone && !touched(0) && !touched(1) && !doc.region_selection.contains_document(238, 113),
            "mixed targets did not share an undo step");
    auto far = rectangle_selection({5, 2, 20, 17}, {}, {620, 158});
    doc.set_region_selection(far);
    o.process.scope = 2;
    o.targets = std::make_shared<const ArtTargets>(warp);
    require(!edit(p, o, path, false).changed && !touched(0) && strokes() == clone,
            "liquify ignored selection boundary");
    o.process.whole_canvas = true;
    require(edit(p, o, path, false).changed && touched(0) && touched(1) && !touched(2) && strokes() != clone &&
                brush::drawing_strokes(doc.data.layers[vec], original_plane) == base && doc.region_selection == far,
            "liquify whole canvas marked the sibling plane or changed the active mask");
    doc.undo();
    require(strokes() == clone && !touched(0) && !touched(1), "one-step liquify undo failed");
    o.targets.reset();
    o.process.whole_canvas = false;
    auto material = Project::create(620, 158, 144, 1, true);
    auto& drawing = *material.active().document;
    StrokeOptions pen;
    pen.tool = Tool::Ink;
    pen.ink_style = brush::builtins()[1].style;
    pen.ink_title = "ink";
    require(edit(material, pen, {{8, 68, .4}, {107, 68, .6}, {520, 68, .9}, {590, 68, .7}}, false).changed,
            "vector ink setup");
    auto ink = drawing.data.active_plane()->ink;
    require(ink && ink->vector && ink->strokes.size() == 1, "native brush material");
    o.process.scope = 0;
    require(edit(material, o, path, false).changed, "material warp");
    auto changed = drawing.data.active_plane()->ink;
    require(changed && changed->strokes.size() == 1 && !changed->rendered.same_pixels(ink->rendered),
            "material warp lost stroke or used stale texture");
    auto& native = *changed->strokes[0]->path;
    require(native.geometry.spans.size() + 1 == native.keys.size() &&
                native.keys.size() > ink->strokes[0]->path->keys.size(),
            "missing width or pressure on inserted vertex");
    material.save(material.active_id(), dir.path / "warp.dga");
    auto opened = Project::open(dir.path / "warp.dga");
    auto loaded = opened.active().document->data.active_plane()->ink;
    require(!opened.active().ink_mismatch && loaded && loaded->rendered.same_pixels(changed->rendered) &&
                loaded->strokes[0]->path->geometry == native.geometry,
            "round trip changed geometry or material");
    auto at = std::size_t(drawing.data.current_layer);
    auto plane = std::size_t(drawing.data.layers[at].current_plane);
    auto clip = selection_copy_detail::copy_stack(drawing.data, {{at, {plane}}}, {}, {});
    require(clip && drawing.paste_settled(*clip, "paste line plane"), "vector material plane paste");
    auto sibling = drawing.data.active_plane()->ink;
    require(sibling && sibling->owner == drawing.data.layers[at].common.runtime_identity &&
                sibling->plane != changed->plane && sibling->plane == drawing.data.active_plane()->common.runtime_identity &&
                sibling->strokes.at(0)->path->geometry.line != native.geometry.line &&
                sibling->rendered.same_pixels(changed->rendered),
            "pasted vector material retained a source identity or changed the rendered ink");
    material.save(material.active_id(), dir.path / "pasted-ink.dga");
    auto pasted = Project::open(dir.path / "pasted-ink.dga");
    require(!pasted.active().ink_mismatch && pasted.active().document->data.active_plane()->ink &&
                pasted.active().document->data.active_plane()->ink->strokes[0]->path->geometry ==
                    sibling->strokes.at(0)->path->geometry,
            "reopening lost the pasted material bindings");
    drawing.undo();
    require(drawing.data.layers[at].planes.size() == opened.active().document->data.layers[at].planes.size() &&
                drawing.data.active_plane()->ink && drawing.data.active_plane()->ink->strokes[0]->path->geometry ==
                    native.geometry, "plane paste undo lost the original material");
    duplicate_plane_entry(drawing, at, plane, plane + 1);
    auto& copied = drawing.data.layers[at].planes[plane + 1];
    require(copied.ink && copied.ink->strokes[0]->path->geometry.line != native.geometry.line,
            "material clone did not rebind its line id");
    material.save(material.active_id(), dir.path / "copy-plane.dga");
    auto restored = Project::open(dir.path / "copy-plane.dga");
    const auto& planes = restored.active().document->data.layers[at].planes;
    require(!restored.active().ink_mismatch && planes[plane].ink && planes[plane + 1].ink &&
                planes[plane + 1].ink->strokes[0]->path->geometry.line !=
                    planes[plane].ink->strokes[0]->path->geometry.line,
            "DGA copy reopened with a shared drawing or lost brush binding");
    const auto moving = copied.common.runtime_identity;
    const auto color = copied.common.color;
    const auto from_count = drawing.data.layers[at].planes.size();
    move_layer_entry(drawing, 0, at, 0, at + 1, true);
    const auto destination = std::size_t(drawing.data.current_layer);
    auto& target = drawing.data.layers[destination];
    target.common.flags[0] = 1;
    refused([&] { transfer_plane_entry(drawing, at, plane + 1, destination, 1, false); },
            "plane moved into a locked vector layer");
    drawing.data.layers[destination].common.flags[0] = 0;
    transfer_plane_entry(drawing, at, plane + 1, destination, 1, false);
    const auto& placed = drawing.data.layers[destination].planes[1];
    require(drawing.data.layers[at].planes.size() == from_count - 1 &&
                drawing.data.layers[destination].planes.size() == from_count + 1 &&
                placed.common.runtime_identity == moving && placed.common.color == color && placed.ink &&
                placed.ink->owner == drawing.data.layers[destination].common.runtime_identity &&
                placed.ink->plane == moving && placed.ink->rendered.same_pixels(changed->rendered) &&
                placed.ink->strokes[0]->path->geometry.line !=
                    drawing.data.layers[destination].planes[plane + 2].ink->strokes[0]->path->geometry.line,
            "moving a material plane reused a destination ID or lost its texture");
    material.save(material.active_id(), dir.path / "moved-plane.dga");
    auto moved_doc = Project::open(dir.path / "moved-plane.dga");
    require(!moved_doc.active().ink_mismatch && moved_doc.active().document->data.layers[destination].planes[1].ink,
            "moving a plane broke the saved brush binding");
    drawing.undo();
    require(drawing.data.layers[at].planes[plane + 1].common.runtime_identity == moving &&
                drawing.data.layers[destination].planes.size() == from_count,
            "move undo lost plane ownership");
    transfer_plane_entry(drawing, at, plane + 1, destination, 0, true);
    require(drawing.data.layers[at].planes.size() == from_count && drawing.data.layers[destination].planes[0].ink &&
                drawing.data.layers[destination].planes[0].common.runtime_identity != moving,
            "copying between drawing layers removed the source or reused its identity");
}
void material_display() {
    for (bool wet : {false, true}) {
        auto p = Project::create(604, 328, 144, 1, true);
        auto& doc = *p.active().document;
        StrokeOptions pen;
        pen.tool = Tool::Ink;
        pen.ink_title = "Variable";
        auto style = std::make_shared<brush::Style>();
        style->size = 17;
        style->hardness = .72;
        style->mix = wet;
        style->ink_density = .38;
        auto& dyn = style->control(brush::Channel::Size);
        dyn.flags = 16;
        dyn.minimum = .1;
        dyn.pressure.points = {{0, 0}, {.61, .73}, {1, 1}};
        pen.ink_style = style;
        for (int i = 0; i < 3; ++i) {
            auto y = 128. + 17 * i;
            require(edit(p, pen, {{25, y, .2}, {115, y + 15, .8}, {287, y, .57}, {568, y, .9}}, false).changed,
                    "material source line");
        }
        for (auto mode : {"push", "expand", "clockwise"}) {
            auto o = options(std::string("studio/liquify/") + mode);
            o.process.diameter = 142;
            o.process.strength = 72;
            o.process.gpu = false;
            PreviewOptions display;
            display.retain_edit_buffers = true;
            display.drawing_vector_antialias = true;
            auto stage = std::make_shared<StrokeSurface>();
            stage->base = std::make_shared<PreviewScene>(doc.data, nullptr, nullptr, display);
            auto image = [&](const PreviewScene& v) { return v.render_layers({0, 0, 604, 328}).pixels(); };
            auto old = image(*stage->base);
            Gesture drag(p, o, {{256, 134}, .6}, {}, stage);
            for (int i = 0; i <= 9; ++i) {
                drag.feed({{256. + i * 2, 134. + i * 4}, .7});
                if (i % 3 == 0)
                    (void)drag.preview();
            }
            require(stage->result != nullptr, "material display missing");
            auto last = image(*stage->result);
            require(last != old, "material preview stayed unchanged");
            std::optional<Patch> changed;
            require(drag.finish({{274, 170}, .7}, &changed), "deformed material was not committed");
            const auto& data = doc.data;
            auto final = image(PreviewScene(data, nullptr, nullptr, display));
            require(final == last && image(*stage->result) == last, "material changed on release");
            const auto& ink = *data.active_plane()->ink;
            require(brush::replay(ink.base, ink.strokes).same_pixels(ink.rendered),
                    "dry/wet replay changed deformed coverage");
            doc.undo();
            require(image(PreviewScene(doc.data, nullptr, nullptr, display)) == old, "texture edit did not undo");
        }
    }
}
void all_layers() {
    auto p = Project::create(156, 115, 144, 1, true);
    auto& doc = *p.active().document;
    const auto vec = doc.data.current_layer;
    auto rect = options("studio/figures/line");
    require(edit(p, rect, {{8, 55}, {134, 55}}).changed, "multi-eraser vector");
    auto count = [&] {
        const auto& l = doc.data.layers[vec];
        return brush::drawing_strokes(l, l.current_plane).size();
    };
    require(count() == 1, "through eraser setup");
    const int start = int(doc.data.layers.size());
    for (unsigned i = 0; i < 4; ++i) {
        auto paper = make_document(156, 115, 32, 144);
        auto layer = paper.layers[paper.current_layer];
        layer.common.flags[2] = 0;
        if (i == 2)
            layer.common.flags[0] = 1;
        if (i == 3)
            layer.planes[layer.current_plane].common.flags[1] = 0;
        layer.common.x = int(i) * 2;
        auto& raster = *layer.planes[layer.current_plane].raster;
        for (int y = 18; y < 90; ++y)
            for (int x = 10; x < 145; ++x)
                raster.set_pixel(x, y, Pixel::rgba8(150, 12, 91));
        doc.data.layers.push_back(std::move(layer));
    }
    auto pixel = [&](int i, int x) {
        const auto& layer = doc.data.layers.at(start + i);
        return layer.planes[layer.current_plane].raster->pixel(x - layer.common.x, 55);
    };
    auto erase = options("studio/eraser/all");
    erase.eraser.width_px = 11;
    require(edit(p, erase, {{91, 31}, {91, 71}}, false).changed, "through erase");
    require(!pixel(0, 91).a && !pixel(1, 91).a && pixel(2, 91).a && pixel(3, 91).a && pixel(0, 50).a,
            "through eraser missed shifted pixels or changed hidden/locked layers");
    require(count() == 2 && doc.data.current_layer == vec, "vector cut or active layer");
    doc.undo();
    require(count() == 1 && pixel(1, 91).a && pixel(0, 91).a, "all layers did not undo together");
    doc.redo();
    require(count() == 2 && !pixel(1, 91).a && !pixel(0, 91).a, "all layer redo");
}
void erase_scope() {
    auto p = Project::create(156, 115, 144, 1, true);
    auto& doc = *p.active().document;
    const auto vec = doc.data.current_layer;
    auto line = options("studio/figures/line");
    const auto active = doc.data.layers[vec].current_plane;
    const auto& planes = doc.data.layers[vec].planes;
    auto trace = std::ranges::find(planes, 0x21220001u, &Plane::family);
    require(trace != planes.end(), "missing trace plane");
    auto red = std::size_t(trace - planes.begin());
    require(edit(p, line, {{8, 44}, {134, 44}}).changed, "through main");
    p.select_plane(vec, red);
    require(edit(p, line, {{8, 56}, {134, 56}}).changed, "through trace");
    p.select_plane(vec, active);
    auto& d = doc.data;
    auto add = [&](unsigned group) {
        auto sheet = make_document(156, 115, 32, 144);
        auto& l = d.layers.emplace_back(sheet.layers.at(sheet.current_layer));
        l.common.flags[2] = 0;
        l.appearance.group = group;
        auto& image = *l.planes[l.current_plane].raster;
        for (int y = 12; y < 80; ++y)
            for (int x = 20; x < 144; ++x)
                image.set_pixel(x, y, Pixel::rgba8(0, 50, 100));
    };
    d.groups = {{1, 0, 0, "outer"}, {2, 1, 0, "current"}, {3, 2, 1, "inner"}, {4, 1, 3, "sibling"}};
    d.layers[vec].appearance.group = 2;
    add(3);
    add(2);
    add(4);
    add(1);
    add(0);
    add(0);
    d.layers.back().appearance.lock_alpha = true;
    auto count = [&](auto index) { return brush::drawing_strokes(d.layers[vec], index).size(); };
    auto ink = [&](int i) {
        const auto& l = d.layers.at(1 + vec + i);
        return l.planes[l.current_plane].raster->pixel(90, 50).a != 0;
    };
    const auto target = d.layers[vec].common.runtime_identity;
    for (bool material : {false, true})
        for (auto scope : {EraseScope::Layer, EraseScope::Group, EraseScope::All}) {
            auto tool = options("studio/eraser/all");
            tool.eraser.width_px = 12;
            tool.process.erase_scope = scope;
            if (material) {
                auto tip = std::make_shared<brush::Style>();
                tip->size = 14;
                tip->blend = brush::Composite::Erase;
                tip->erase_all = true;
                tip->erase_scope = scope;
                tool = StrokeOptions{};
                tool.tool = Tool::Ink;
                tool.ink_style = tip;
                tool.ink_title = "Test";
            }
            require(edit(p, tool, {{90, 22}, {90, 50}, {90, 76}}, false).changed, "scoped eraser did nothing");
            require(count(red) == 2 && count(active) == 2 && d.current_layer == vec &&
                        d.layers[vec].common.runtime_identity == target,
                    "through owner omitted a line plane");
            require(ink(0) == (scope == EraseScope::Layer) && ink(1) == ink(0) &&
                        ink(2) == (scope != EraseScope::All) && ink(3) == ink(2) && ink(4) == ink(2) && ink(5),
                    "eraser crossed a folder boundary or alpha lock");
            doc.undo();
            require(count(red) == 1 && count(active) == 1 && ink(0) && ink(1) && ink(2) && ink(4),
                    "scoped eraser was not one undo");
        }
    d.layers[vec].appearance.group = 0;
    auto tool = options("studio/eraser/all");
    tool.process.erase_scope = EraseScope::Group;
    require(edit(p, tool, {{90, 22}, {90, 76}}, false).changed && ink(0) && ink(4),
            "group mode at root expanded to every layer");
}
void material_eraser_range() {
    auto p = Project::create(524, 174, 144, 1, true);
    auto line = options("studio/figures/line");
    line.process.diameter = 1;
    require(edit(p, line, {{20, 80}, {495, 80}}).changed, "eraser width fixture");
    auto& doc = *p.active().document;
    auto strokes = [&] {
        auto& l = doc.data.layers.at(doc.data.current_layer);
        return brush::drawing_strokes(l, l.current_plane);
    };
    auto initial = strokes();
    auto reaches = [&](int x) {
        for (auto& path : strokes())
            for (auto& s : path.spans)
                if (std::abs(s.x0 - 16 * x) <= 1 || std::abs(s.x1 - 16 * x) <= 1)
                    return true;
        return false;
    };
    for (bool all : {false, true}) {
        auto brush = std::make_shared<retas::brush::Style>();
        brush->size = 20.75;
        brush->blend = retas::brush::Composite::Erase;
        brush->vector_erase = true;
        brush->erase_mode = 0;
        brush->erase_all = all;
        auto& size = brush->control(retas::brush::Channel::Size);
        size.flags = 16;
        size.minimum = .8;
        size.pressure.points = {{0, 0}, {.5, .1}, {1, 1}};
        StrokeOptions style;
        style.tool = Tool::Ink;
        style.ink_style = brush;
        style.tablet = true;
        auto calibrated =
            std::make_shared<retas::brush::PressureCurve>(retas::brush::Graph{{{0, 0}, {.5, .2}, {1, 1}}});
        style.pressure_response = calibrated;
        auto near = [&](double y, double pressure) {
            return edit(p, style, {{231, y, pressure}, {244, y, pressure}, {281, y, pressure}}, false).changed;
        };
        // A 20.75 px material at its 80% minimum reaches 8.3 px from the
        // path. A plain scalar pressure or rounded base cannot reproduce this.
        require(near(88., .08) && strokes().size() == 2, "minimum pressure missed a cross-tile line");
        doc.undo();
        require(strokes() == initial, "low-pressure eraser undo");
        require(!near(89.3, .05), "a small pressure erased beyond its actual diameter");
        require(near(90.75, 1.), "fractional radius was rounded down before erasing");
        doc.undo();
        require(!near(90.95, 1.), "fractional radius was rounded up before erasing");
        size.minimum = 0;
        size.pressure.points = {{0, 0}, {.5, 0}, {1, 1}};
        require(!near(84.2, .5), "nonlinear eraser pressure became linear");
        size.flags = 32;
        size.tilt_min = .1;
        size.tilt_max = 1;
        size.tilt.points = {{0, 0}, {1, 1}};
        auto tilted = [&](double angle) {
            PenAxes axis{angle, 0, 0, 1000000};
            Gesture g(p, style, {{245, 86}, 1}, axis);
            g.feed({{250, 86}, 1}, axis);
            return g.finish({{265, 86}, 1}, nullptr, axis);
        };
        require(!tilted(80) && tilted(0), "tilt-sensitive eraser radius did not follow pen elevation");
        doc.undo();
        size.flags = 0;
        for (int mode : {0, 1, 2}) {
            brush->erase_mode = mode;
            brush->erase_intersections_all = false;
            doc.region_selection = rectangle_selection({246, 52, 21, 65});
            require(near(80, 1) && reaches(246) && reaches(267) && strokes().size() == 2,
                    "selected eraser failed to clip to region edges");
            doc.undo();
            doc.region_selection = rectangle_selection({22, 17, 130, 61});
            require(!near(80, 1) && strokes() == initial, "eraser left the selection");
            doc.region_selection = {};
        }
    }
}
void clipboard_plane_extensions() {
    using vector_graph_detail::OwnerLists;
    auto p = Project::create(311, 147, 144, 1, true);
    auto line = options("studio/figures/line");
    require(edit(p, line, {{12, 70}, {289, 70}}).changed, "clipboard plane fixture");
    auto& doc = *p.active().document;
    const auto at = std::size_t(doc.data.current_layer);
    auto& layer = doc.data.layers.at(at);
    const auto plane = std::size_t(layer.current_plane);
    auto& child = layer.planes.at(plane);
    OwnerLists original(child, nullptr);
    original.topology_tail = {0xac, 0x01};
    original.line_tail = {0xbd, 0x02};
    original.tail = {0xce, 0x03};
    original.publish(child, nullptr);
    auto preserved = [&](const Plane& value) {
        OwnerLists actual(value, nullptr);
        return actual.topology_tail == original.topology_tail && actual.line_tail == original.line_tail &&
               actual.tail == original.tail;
    };
    drawing_edit::Index index(layer);
    for (bool copy : {true, false}) {
        auto result = layer;
        require(index.isolate(result, plane, copy) && preserved(result.planes.at(plane)) &&
                    brush::drawing_strokes(result, plane).size() == (copy ? 1u : 0u),
                "whole-plane clipboard extraction lost native extension data");
    }
    auto packet = selection_copy_detail::copy_stack(doc.data, {{at, {plane}}}, {}, {});
    require(packet && doc.paste_settled(*packet, "paste sibling") && preserved(*doc.data.active_plane()) &&
                preserved(doc.data.layers.at(at).planes.at(plane)),
            "paste into a populated drawing lost plane extension data");
    doc.undo();
    require(preserved(*doc.data.active_plane()), "undo lost original plane extension data");
    // Pasting strokes into an existing plane keeps that plane's extensions.
    original.topology_tail = {0x41};
    original.line_tail = {0x42};
    original.tail = {0x43};
    original.publish(*doc.data.active_plane(), nullptr);
    FloatingTarget target{at, plane};
    require(doc.paste_settled(*packet, "paste strokes", &target) && preserved(*doc.data.active_plane()) &&
                brush::drawing_strokes(doc.data.layers.at(at), plane).size() == 2,
            "pasting strokes replaced the receiving plane's extension data");
}
void eraser_layers() {
    auto p = Project::create(311, 147, 144, 1, true);
    auto guide = Project::create(311, 147, 144, 1, true);
    auto line = options("studio/figures/line");
    line.process.diameter = 1;
    require(edit(p, line, {{12, 70}, {289, 70}}).changed, "crossing eraser horizontal");
    for (double at : {80., 190.})
        require(edit(guide, line, {{at, 20}, {at, 125}}).changed, "crossing guides");
    auto& doc = *p.active().document;
    auto& d = doc.data;
    auto& g = guide.active().document->data;
    auto copy = g.layers.at(g.current_layer);
    copy.common.x = 13;
    copy.common.flags[0] = 1;
    d.layers.push_back(copy);
    auto paths = [&](const Layer& l) { return brush::drawing_strokes(l, l.current_plane); };
    const auto bars = paths(d.layers.back());
    auto active = [&] { return paths(d.layers.at(d.current_layer)); };
    const auto original = active();
    for (auto scope : {EraseScope::Layer, EraseScope::Group, EraseScope::All}) {
        auto through = options("studio/eraser/all");
        through.process.erase_scope = scope;
        through.process.intersect_layers = true;
        through.eraser.width_px = 9;
        for (int method : {0, 2}) {
            through.eraser.vector_eraser_type = method;
            require(edit(p, through, {{150, 59}, {150, 83}}, false).changed && active().size() == 2,
                    "through eraser did not split line");
            auto pieces = active();
            auto ends_at = [&](int x) {
                for (auto& piece : pieces)
                    for (auto& span : piece.spans)
                        if (std::abs(span.x0 - 16 * x) <= 1 || std::abs(span.x1 - 16 * x) <= 1)
                            return true;
                return false;
            };
            require(ends_at(93) == (method == 2) && ends_at(203) == (method == 2) && paths(d.layers.back()) == bars,
                    "through reach and intersection reference were conflated");
            doc.undo();
            require(active() == original, "through intersection undo lost geometry");
        }
    }
    auto style = std::make_shared<brush::Style>();
    style->blend = brush::Composite::Erase;
    style->size = 9;
    style->vector_erase = true;
    style->erase_mode = 1;
    StrokeOptions pen;
    pen.tool = Tool::Ink;
    pen.ink_style = style;
    pen.ink_title = "Brush eraser";
    auto erase = [&] { return edit(p, pen, {{150, 59}, {150, 83}}, false).changed; };
    auto setup = [&](int mode, bool all, bool stack) {
        style = std::make_shared<brush::Style>(*style);
        style->erase_mode = mode;
        style->erase_intersections_all = all;
        style->erase_all = stack;
        pen.ink_style = style;
    };
    for (bool stack : {false, true}) {
        setup(1, true, stack);
        require(erase() && active().size() == 2, "visible locked crossings should cut two sides");
        std::vector<int> ends;
        for (auto& path : active())
            for (auto& q : path.spans) {
                ends.push_back(q.x0);
                ends.push_back(q.x1);
            }
        auto endpoint = [&](int x) {
            return std::ranges::any_of(ends, [&](auto u) { return std::abs(u - 16 * x) <= 1; });
        };
        require(endpoint(93) && endpoint(203), "crossing offsets not respected");
        require(paths(d.layers.back()) == bars && d.layers.back().common.flags[0], "read-only crossing was erased");
        doc.undo();
        require(active() == original, "undo changed crossing identities");
    }
    for (bool stack : {false, true}) {
        setup(1, true, stack);
        auto reaches = [&](int x) {
            for (auto& path : active())
                for (auto& span : path.spans)
                    if (std::abs(span.x0 - 16 * x) <= 1 || std::abs(span.x1 - 16 * x) <= 1)
                        return true;
            return false;
        };
        doc.region_selection = rectangle_selection({112, 31, 172, 77}, {3, 0});
        require(erase() && active().size() == 2 && reaches(115) && reaches(203),
                "selection or the other layer's crossing was ignored");
        require(paths(d.layers.back()) == bars, "cross-layer selection broke a locked reference");
        doc.undo();
        require(active() == original && doc.region_selection.contains_document(162, 70), "selection undo");
        doc.region_selection = invert_selection(rectangle_selection({122, 0, 7, 147}), 311, 147);
        require(erase() && active().size() == 2 && reaches(129) && reaches(203) && !reaches(93),
                "cut jumped across a protected gap in the selection");
        doc.undo();
        doc.region_selection = rectangle_selection({9, 27, 111, 82});
        require(!erase() && active() == original, "missed selection still cut a line");
        doc.region_selection = {};
    }
    auto bars_mask = std::make_shared<Raster>(311, 147, 8, 144);
    auto cells = std::make_shared<Bytes>(bars_mask->tile_bytes());
    for (int y = 60; y < 80; ++y)
        for (int x = 70; x < 92; ++x)
            (*cells)[y * Raster::tile_side + x] = 255;
    bars_mask->tiles[{0, 0}] = cells;
    d.layers.back().appearance.mask = bars_mask;
    setup(1, true, false);
    require(
        erase() && active().size() == 1 &&
            std::ranges::all_of(active()[0].spans, [](const auto& s) { return std::max(s.x0, s.x1) <= 93 * 16 + 1; }),
        "masked peer left an invisible intersection");
    doc.undo();
    d.layers.back().appearance.mask.reset();
    d.layers.back().common.flags[1] = 0;
    setup(1, true, false);
    require(erase() && active().empty(), "hidden intersection still served as a cut limit");
    doc.undo();
    d.layers.back().common.flags[1] = 1;
    setup(1, false, false);
    require(erase() && active().empty(), "current owner scope read other vectors");
    doc.undo();
    setup(2, true, false);
    require(erase() && active().empty(), "whole eraser imported as intersection mode");
    doc.undo();
    setup(0, true, false);
    require(erase() && active().size() == 2, "touch eraser");
    doc.undo();
    const auto& layer = d.layers.at(d.current_layer);
    drawing_edit::Index index(layer);
    drawing_edit::Magnet tip;
    require(tip.project(layer, index, {17, 71}, 8, 1) == VectorPoint{12, 70},
            "magnet chose nearer span instead of endpoint");
    require(tip.project(layer, index, {91, 76}, 8, 1) == VectorPoint{91, 70}, "captured curve released too early");
    require(tip.project(layer, index, {98, 79}, 8, 1) == VectorPoint{98, 79}, "magnet would not release");
    require(tip.project(layer, index, {99, 74}, 8, 1) == VectorPoint{99, 74}, "reacquired outside narrow radius");
    require(tip.project(layer, index, {102, 71}, 8, 1) == VectorPoint{102, 70}, "failed narrow capture");
    setup(0, false, false);
    style->blend = brush::Composite::Normal;
    style->vector_magnet = true;
    style->magnet_power = .08;
    require(edit(p, pen, {{17, 71}, {58, 75}, {180, 71}}, false).changed, "magnetic material drawing");
    auto& trace = d.active_plane()->ink->strokes.front()->samples;
    require(trace.front().x == 12 && trace.front().y == 70 && trace.back().y == 70,
            "worker discarded magnetic samples");
    doc.undo();
    auto back = make_layer(d.base, {});
    auto& bitmap = *back.planes[back.current_plane].raster;
    for (int y = 50; y < 100; ++y)
        for (int x = 110; x < 195; ++x)
            bitmap.set_pixel(x, y, Pixel::rgba8(30, 41, 57));
    d.layers.push_back(std::move(back));
    setup(0, false, true);
    style->blend = brush::Composite::Erase;
    style->vector_magnet = false;
    style->opacity = .5;
    require(erase() && active().size() == 2, "brush stack eraser missing vector");
    auto& result = d.layers.back().planes[d.layers.back().current_plane];
    auto alpha = result.raster->pixel(150, 70).a;
    require(alpha > 0 && alpha < 65535 && result.ink && result.ink->strokes.size() == 1,
            "brush stack eraser lost opacity or stroke history");
    doc.undo();
    require(active() == original &&
                d.layers.back().planes[d.layers.back().current_plane].raster->pixel(150, 70).a == 65535,
            "one undo failed to restore raster and vectors together");
}
void brush_references() {
    // A guide crosses a tile boundary. The owner and reference have
    // different origins, and the next pen centre can cross the line.
    auto p = Project::create(370, 120, 144, 1, false);
    auto& doc = *p.active().document;
    auto& d = doc.data;
    auto id = d.current_layer;
    d.layers[id].common.x = 3;
    auto source = make_layer(d.base, {});
    source.appearance.reference = true;
    source.common.x = -5;
    source.common.flags[0] = 1;
    auto& raster = *source.planes.at(source.current_plane).raster;
    for (int v = 0; v < 120; ++v)
        for (int x = 136; x < 139; ++x)
            raster.set_pixel(x, v, Pixel::rgba8(0, 0, 0, x == 136 ? 192 : 255));
    d.layers.push_back(std::move(source));
    auto style = std::make_shared<brush::Style>();
    style->size = 52;
    style->limit_reference = true;
    style->aa = 0;
    style->reference_tolerance = .1;
    StrokeOptions pen;
    pen.tool = Tool::Ink;
    pen.ink_style = style;
    pen.ink_title = "Bound ink";
    pen.color = 0xffff00000000ffffull;
    auto mark = [&](int x, int y) { return edit(p, pen, {{double(x), double(y)}, {double(x), double(y + 1)}}, false); };
    auto at = [&](int x, int y) { return bool(d.active_plane()->raster->pixel(x - 3, y).a); };
    require(mark(125, 36).changed && at(130, 36) && !at(131, 36) && !at(135, 36), "brush crossed reference tile");
    require(mark(141, 82).changed && at(138, 82) && !at(130, 82), "reference seed did not follow tip");
    auto ink = d.active_plane()->ink;
    require(ink && ink->strokes.size() == 2 && ink->strokes.front()->references &&
                !ink->strokes.front()->references->load && ink->strokes.front()->references->tiles.size() == 1,
            "brush kept a document or stored empty tiles");
    auto bytes = brush::encode_ink(d);
    auto copy = d;
    copy.active_plane()->ink.reset();
    copy.layers.back().common.flags[1] = 0;
    require(
        brush::attach_ink(copy, bytes) && copy.active_plane()->ink &&
            brush::replay(copy.active_plane()->ink->base, copy.active_plane()->ink->strokes).same_pixels(ink->rendered),
        "reference re-read a live layer after reload");
    Temporary tmp;
    auto dest = tmp.path / "brush-refs.cel";
    p.save(p.active_id(), dest);
    auto reopened = Project::open(dest);
    require(!reopened.active().ink_mismatch && reopened.active().document->data.active_plane()->ink &&
                reopened.active().document->data.active_plane()->ink->rendered.same_pixels(ink->rendered),
            "guide-constrained brush did not survive CEL save and open");
    doc.undo();
    doc.undo();
    require(!at(125, 36) && !at(141, 82), "reference brush undo");
    auto change = [&] {
        style = std::make_shared<brush::Style>(*style);
        pen.ink_style = style;
    };
    change();
    style->expand_reference = true;
    style->reference_growth = 8;
    require(mark(125, 36).changed && at(133, 36) && !at(134, 36), "grow to strongest line leaked onto far side");
    doc.undo();
    change();
    style->reference_method = 0;
    style->reference_growth = -2;
    require(mark(125, 36).changed && at(128, 36) && !at(129, 36), "shrink reference coverage");
    doc.undo();
    change();
    style->reference_method = 1;
    style->reference_growth = 2;
    require(mark(125, 36).changed && at(132, 36) && !at(133, 36), "round expansion ignored");
    doc.undo();
    change();
    style->expand_reference = false;
    style->reference_tolerance = 1;
    require(mark(125, 36).changed && at(134, 36), "full tolerance retained a colour barrier");
    doc.undo();
    change();
    style->reference_tolerance = .1;
    d.layers.back().common.flags[1] = 0;
    require(mark(125, 36).changed && at(134, 36) && !d.active_plane()->ink->strokes[0]->references,
            "hidden reference layer constrained paint");
    doc.undo();
    d.layers.back().common.flags[1] = 1;
    doc.region_selection = rectangle_selection({117, 25, 26, 22});
    require(mark(125, 36).changed && at(117, 35) && !at(116, 35) && !at(140, 35), "line mask overrode user selection");
    auto vec = Project::create(240, 140, 144, 1, true);
    auto& data = vec.active().document->data;
    auto line = options("studio/figures/line");
    line.process.diameter = 12;
    require(edit(vec, line, {{128, 2}, {128, 137}}).changed, "reference vector setup");
    data.layers.at(data.current_layer).appearance.reference = true;
    data.layers.push_back(make_layer(data.base, {}));
    data.current_layer = int(data.layers.size() - 1);
    change();
    style->reference_center = true;
    require(edit(vec, pen, {{118, 55}, {118, 68}}, false).changed, "centre-line brush contact");
    auto& out = *data.active_plane()->raster;
    require(out.pixel(126, 60).a && !out.pixel(129, 60).a, "vector centreline was sampled as full-width or not at all");
    auto& owner = *vec.active().document;
    owner.undo();
    owner.region_selection = rectangle_selection({104, 40, 53, 40});
    auto fill = options("studio/fillRegion/all");
    fill.selection_fill = true;
    fill.process.input = Form::Lasso;
    fill.process.omit_self = true;
    fill.process.source = FillSource::References;
    fill.process.closed = ClosedTarget::Transparent;
    fill.process.anti_alias = false;
    auto filled = [&](int x) { return data.active_plane()->raster->pixel(x, 60).a != 0; };
    require(edit(vec, fill, {{104, 40}}).changed && filled(110) && !filled(126) && !filled(128) && filled(151),
            "advanced fill ignored visible width of the reference stroke");
    owner.undo();
    fill.process.centerline = true;
    require(edit(vec, fill, {{104, 40}}).changed && filled(126) && !filled(128) && filled(130) && !filled(159),
            "centerline mode did not change the advance up to a thick vector reference");
}
void wet() {
    auto p = Project::create(147, 63, 200, 1, false);
    auto& doc = *p.active().document;
    for (int y = 0; y < 63; ++y)
        for (int x = 0; x < 147; ++x)
            doc.data.active_plane()->raster->set_pixel(x, y,
                                                       x < 72 ? Pixel::rgba8(255, 0, 0) : Pixel::rgba8(0, 0, 255));
    auto initial = *doc.data.active_plane()->raster;
    for (auto kind : {"mix", "blur", "finger", "wet"}) {
        auto s = options(std::string("studio/mix/") + kind);
        s.process.diameter = 25;
        auto u = edit(p, s, {{31, 35}, {54, 35}, {75, 35}, {112, 35}}, false);
        if (!u.changed || initial.same_pixels(*doc.data.active_plane()->raster))
            throw std::runtime_error(std::string("unchanged wet tool ") + kind);
        require(doc.data.active_plane()->ink != nullptr, "mix history unavailable");
        doc.undo();
        require(initial.same_pixels(*doc.data.active_plane()->raster), "wet undo");
    }
}
}  // namespace
int main(int argc, char** argv) try {
    if (argc >= 2 && std::string_view(argv[1]) == "--enclose") {
        profile_silhouette(argc >= 3 ? std::clamp(std::stoi(argv[2]), 1, 512) : 5);
        return 0;
    }
    std::set<std::string_view> ids;
    for (auto& d : recipes())
        require(ids.insert(d.id).second && recipe(d.id) == &d, "duplicate recipe");
    raster_path_outputs();
    detail_drawing_outputs();
    vector_direct_outputs();
    quick_pixels();
    filtered_line_art();
    rulers();
    region();
    gradients();
    contour_gradients();
    separate_boundaries();
    oblique_openings();
    closed_areas();
    selection_fills();
    target_colors();
    wet();
    brush_references();
    clipboard_plane_extensions();
    eraser_layers();
    material_eraser_range();
    gray_line_coverage();
    mask_fills();
    warp_lines();
    displace();
    controlled_geometry();
    figure_parameters();
    fill_parameters();
    editable_curves();
    correct_vector_range();
    redraw_options();
    geometry();
    panels_and_effects();
    duplicate_selected();
    reattach_joins();
    liquify_joins();
    warp_stack();
    material_display();
    all_layers();
    erase_scope();
    symmetry();
    std::cout << "Tool settings, selection, fill, guides and feedback passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
