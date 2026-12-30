#include "../../src/tools/brush/vector_ink.hpp"
#include "../../src/tools/vector/point_edit.hpp"
#include "../../src/tools/vector/ink_stream.hpp"
#include "../../src/tools/vector/vector_sweep.hpp"
#include "../../src/studio/project/stroke_surface.hpp"
#include "support.hpp"
#include "retas/brush/csp_path.hpp"
#include "retas/brush/dga.hpp"
#include "retas/png.hpp"
#include "retas/retas_resources.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/studio/stroke_queue.hpp"
#include <semaphore>
#include <thread>
#include <atomic>
#include "retas/layer_plane.hpp"
#include "retas/studio/gesture.hpp"
#include "../../src/studio/project/pressure_ir.hpp"
#include "retas/vector_clear_menu.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <iostream>
using namespace retas;
using namespace retas::studio;
namespace {
void vector() {
    auto p = Project::create(128, 90, 144, 2);
    auto& d = *p.active().document;
    StrokeOptions s;
    s.pen.width_px = 4;
    s.pen.sampling = false;
    auto gen = d.state_generation();
    auto line = [&](StrokeOptions opts) {
        Gesture g(p, opts, {{20, 25}, 1});
        bool preview = false;
        for (int x = 22; x < 93; x += 4) {
            auto update = g.append({{double(x), 25}, 1});
            if (update)
                preview |= std::ranges::any_of(update->pixels, [](auto v) { return v.a > 0; });
        }
        require(preview && gen == d.state_generation(), "held preview must be private");
        return g.finish({{92, 25}, 1});
    };
    require(line(s) && d.can_undo(), "pen through tool controller");
    const auto after = vector_line_plane_references(*d.data.active_plane());
    require(after.size() == 1, "one committed line");
    for (auto view : {Tool::Hand, Tool::Inspect}) {
        auto settings = s;
        settings.tool = view;
        refused([&] { Gesture invalid(p, settings, {{35, 25}, 1}); }, "view tool opened an edit gesture");
    }
    {
        Gesture cancelled(p, s, {{20, 35}, .4});
        cancelled.append({{50, 45}, .65});
    }
    require(after == vector_line_plane_references(*d.data.active_plane()), "cancel discards draft");
    {
        Gesture stale(p, s, {{8, 8}, 1});
        p.step(1);
        refused([&] { stale.finish({{12, 12}, 1}); }, "stale target");
        p.step(-1);
        d.undo();
        require(vector_line_plane_references(*d.data.active_plane()).empty(), "switch and undo");
        d.redo();
    }
    s.tool = Tool::Eraser;
    s.eraser.width_px = 12;
    gen = d.state_generation();
    require(line(s), "Stylos eraser commit");
    d.undo();
    require(after == vector_line_plane_references(*d.data.active_plane()), "restore erased line");
}
auto geometry(const Document& d) {
    const auto& owner = d.data.layers.at(d.data.current_layer);
    return brush::drawing_strokes(owner, std::size_t(owner.current_plane));
}
void tablet_callbacks() {
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto physical = Project::create(160, 100, 144, 1);
        auto replay = Project::create(160, 100, 144, 1);
        StrokeOptions s;
        s.pen.pressure = s.tablet = true;
        s.pen.input_platform = platform;
        const VectorBrushStrokeSample press{{20, 20}, .3}, release{{130, 44}, 0};
        Gesture pen(physical, s, press);
        for (auto packet : {VectorBrushStrokeSample{{37, 23}, .5}, {{54, 29}, 0}, {{70, 44}, .8}, {{105, 51}, .7}})
            pen.append(packet);
        require(pen.finish(release), "tablet pen dispatch");
        // Explicit Begin, Move at press, zero-pressure drag floor, release
        // packet and final Up. These are the callbacks consumed by the core.
        const VectorBrushStrokeSample packets[]{press,          press,           {{37, 23}, .5}, {{54, 29}, 1. / 256},
                                                {{70, 44}, .8}, {{105, 51}, .7}, release,        release};
        require(replay.stroke(replay.key(replay.active_id()), s.pen, s.color, packets), "callback replay");
        require(geometry(*physical.active().document) == geometry(*replay.active().document),
                "physical contact differs from explicit callbacks");
    }
}
void stabilized_tip() {
    // Compare the displayed DGA endpoint to each raw packet at native precision.
    // Releasing a speculative head must not advance the permanent fitter.
    auto project = Project::create(2250, 700, 200, 1);
    const auto& data = project.active().document->data;
    for (int level : {4, 12, 20})
        for (int rate : {125, 240}) {
            StylosPenSettings pen;
            pen.sampling = pen.pressure = true;
            pen.sampling_level = level;
            pen.input_platform = StylosInputPlatform::Win32;
            auto packet = [rate](int i) {
                const double t = double(i) / rate;
                return VectorBrushStrokeSample{{24 + 1920 * t, 336 + 203 * std::sin(17 * t)},
                                               .63 + .27 * std::cos(11 * t)};
            };
            ink_detail::PenStream live(data, pen, {}, 0xffff000000000000ULL, packet(0));
            ink_detail::PenStream control(data, pen, {}, 0xffff000000000000ULL, packet(0));
            for (int i = 1; i <= rate; ++i) {
                const auto q = packet(i);
                live.move(q);
                control.move(q);
                const auto update = live.extend(q, true, false);
                const auto& strokes = update.tip.lines.strokes;
                require(!strokes.empty() && !strokes.back().spans.empty(), "stabilized packet produced no ink tip");
                const auto tip = strokes.back().spans.back().end;
                require(tip.x == std::floor(q.client.x * 16) && tip.y == std::floor(q.client.y * 16),
                        "hand correction displaced the live endpoint");
            }
            live.extend(packet(rate), true, true);
            control.extend(packet(rate), true, true);
            require(live.finish().specific == control.finish().specific,
                    "displayed samples changed the released DGA stroke");
        }
}
void presentation_rate() {
    for (unsigned hz : {125u, 240u}) {
        auto p = Project::create(256, 200, 144, 2);
        auto uninterrupted = Project::create(256, 200, 144, 1);
        StrokeOptions s;
        s.tablet = s.pen.pressure = true;
        const VectorBrushStrokeSample press{{12, 30}, .5}, up{{212, 70}, 0};
        Gesture a(p, s, press), b(uninterrupted, s, press);
        for (unsigned i = 0; i < hz; ++i) {
            const double t = double(i) / hz;
            const VectorBrushStrokeSample q{{12 + 200 * t, 30 + 40 * t + 15 * std::sin(t * 12)},
                                            .5 + .4 * std::sin(t * 18)};
            a.feed(q);
            b.feed(q);
            if (i % 5 == 0)
                (void)a.preview();
            if (i % 5 == 0)
                require(!a.preview(), "repeated preview rematerialized an unchanged packet");
        }
        require(a.finish(up) && b.finish(up), "batched release");
        auto line = geometry(*p.active().document);
        require(!line.empty() && line == geometry(*uninterrupted.active().document),
                "preview cadence affected pen geometry");
        p.step(1);
        p.step(-1);
        p.active().document->undo();
        require(geometry(*p.active().document).empty(), "tablet stroke did not remain undoable after switching");
    }
    for (int dpi : {127, 254}) {
        auto a = Project::create(160, 100, dpi, 1), b = Project::create(160, 100, dpi, 1);
        auto draw = [dpi](Project& p, bool mm) {
            StrokeOptions s;
            s.physical_width = mm;
            s.pen.width_mm = 1.;
            s.pen.width_px = mm ? 1 : dpi / 25;
            Gesture pen(p, s, {{8, 25}, 1});
            for (int x = 10; x < 100; x += 5)
                pen.feed({{double(x), 25}, 1});
            auto patch = pen.preview();
            require(bool(patch) && pen.finish({{100, 25}, 1}), "width preview and release");
            return patch->pixels;
        };
        auto first = draw(a, true), second = draw(b, false);
        require(first == second && geometry(*a.active().document) == geometry(*b.active().document),
                "one millimetre must follow owner DPI in preview and release");
    }
}
void same_coverage(const DocumentData& before, const Patch& live, const Patch& full) {
    const auto w = before.base.width(), h = before.base.height();
    auto expected = PreviewScene(before).render_layers({0, 0, w, h}).pixels();
    auto result = expected;
    auto blit = [&](auto& to, const auto& piece) {
        const auto r = piece.area;
        require(r.x >= 0 && r.y >= 0 && r.x + r.width <= w && r.y + r.height <= h &&
                    piece.pixels.size() == std::size_t(r.width) * r.height,
                "invalid patch bounds");
        for (int y = 0; y < r.height; ++y)
            std::copy_n(piece.pixels.begin() + y * r.width, r.width, to.begin() + (y + r.y) * w + r.x);
    };
    blit(expected, full);
    if (live.tiles.empty())
        blit(result, live);
    else
        for (auto& [coord, tile] : live.tiles)
            blit(result, *tile);
    if (expected != result) {
        auto bad = std::mismatch(expected.begin(), expected.end(), result.begin());
        auto i = bad.first - expected.begin();
        std::cerr << "AA difference at " << i % w << "," << i / w << " expected " << unsigned(bad.first->a) << " got "
                  << unsigned(bad.second->a) << "\n";
        throw std::runtime_error("incremental AA differs from whole owner");
    }
}
void material_batches() {
    constexpr int w = 778, h = 281;
    const Rect page{0, 0, w, h};
    for (int mode = 0; mode < 5; ++mode) {
        const bool vector = mode != 1;
        auto p = Project::create(w, h, 144, 1, vector);
        auto& doc = *p.active().document;
        auto& layer = doc.data.layers.at(doc.data.current_layer);
        if (vector) {
            layer.common.x = -7;
            layer.common.y = 6;
        }
        auto surface = std::make_shared<StrokeSurface>();
        PreviewOptions display;
        display.retain_edit_buffers = true;
        display.drawing_vector_antialias = true;
        surface->base = std::make_shared<PreviewScene>(doc.data, nullptr, nullptr, display);
        auto style = std::make_shared<brush::Style>(*brush::builtins()[1].style);
        style->stabilization = 1;
        style->size = 12;
        if (mode == 2) {
            style->end = true;
            style->end_length = 27;
            style->taper[1001] = .12;
        } else if (mode == 3) {
            style->edge = style->edge_after = true;
            style->edge_blur = 1;
        } else if (mode == 4) {
            style->dual_enabled = true;
            style->dual = brush::builtins()[0].style;
        }
        StrokeOptions s;
        s.tool = Tool::Ink;
        s.ink_style = style;
        s.ink_title = "material";
        const auto packet = [](int n) {
            return VectorBrushStrokeSample{{17.75 + 9.2 * n, 143.5 + 103 * std::cos(n * .135)},
                                           .67 + .32 * std::sin(.2 * n)};
        };
        Gesture current(p, s, packet(0), {}, surface);
        Gesture whole(p, s, packet(0));
        std::shared_ptr<const TilePatch> first;
        for (int n = 1; n <= 80; ++n) {
            current.feed(packet(n));
            whole.feed(packet(n));
            if (n % 8)
                continue;
            auto part = current.preview(), all = whole.preview();
            require(part && all && !part->tiles.empty(), "missing material tile preview");
            try {
                same_coverage(doc.data, *part, *all);
            } catch (...) {
                std::cerr << "material mode " << mode << " sample " << n << '\n';
                throw;
            }
            if (n == 48)
                first = part->tiles.at({0, 0});
            if (n > 48)
                require(first == part->tiles.at({0, 0}), "moving tip repainted the settled prefix");
        }
        auto initial = doc.data;
        std::optional<Patch> final;
        require(current.finish(packet(81), &final) && final && !final->tiles.empty(), "material commit");
        same_coverage(initial, *final, Patch{page, PreviewScene(doc.data).render_layers(page).pixels()});
        doc.undo();
        require(!doc.can_undo(), "material previews entered the undo stack");
    }
}
void sweep_math() {
    using namespace retas::drawing_edit;
    VectorLineSpan line;
    line.start = {0, 0};
    line.end = {1600, 0};
    line.control = {800, 0};
    line.linear = true;
    line.bounds = {-160, -160, 1761, 161};
    line.fixed_width = true;
    line.half_width = 80;
    auto hit = covered(line, {{800, -320}, {800, 320}, 20, 20});
    require(hit == Intervals{{.4375, .5625}}, "swept through a 10px stroke but missed its sides");
    hit = covered(line, {{800, 96}, {800, 96}, 20, 20});
    require(hit.size() == 1 && hit[0].first < .5 && hit[0].last > .5, "tip only grazed the visible edge");
    require(covered(line, {{800, 101}, {800, 101}, 20, 20}).empty(), "eraser reached across a visible gap");
    line.fixed_width = false;
    line.width_nodes = {{0, 0}, {.5, 2}, {1, 0}};
    require(covered(line, {{800, 155}, {800, 155}, 10, 10}).size() == 1 &&
                covered(line, {{160, 155}, {160, 155}, 10, 10}).empty(),
            "pressure width was not part of contact");
    auto fragment = slice(line, .25, .75);
    require(fragment.width_nodes.size() == 3 && fragment.width_nodes.front().scale == 1 &&
                fragment.width_nodes.back().scale == 1,
            "width nodes changed when cutting between control points");
    auto vertical = line;
    vertical.start = {800, -200};
    vertical.end = {800, 200};
    require(crossings(line, vertical) == std::vector<double>{.5}, "line intersection");
    auto bow = line;
    bow.start.y = 120;
    bow.end.y = 120;
    bow.control.y = -200;
    bow.linear = false;
    auto roots = crossings(bow, line);
    require(roots == std::vector<double>{.25, .75} && crossings(line, bow) == roots, "two quadratic intersections");
    auto opposing = bow;
    opposing.start.y = -120;
    opposing.end.y = -120;
    opposing.control.y = 200;
    require(crossings(bow, opposing) == roots, "quadratic against quadratic");
}
void tangent_crossings() {
    using namespace drawing_edit;
    auto arch = [](int side, int bend, int offset = 0) {
        // y = side * 12 * (3t-1)^2 + offset, x = 1200t + bend * (3t-1)^2.
        // The contact at t=1/3 cannot be represented by a binary double.
        VectorLineSpan s;
        s.start = {double(bend), double(side * 12 + offset)};
        s.control = {600. - 2 * bend, double(-side * 24 + offset)};
        s.end = {1200. + 4 * bend, double(side * 48 + offset)};
        s.linear = side == 0 && !bend;
        s.bounds = {-101, -101, 1601, 101};
        return s;
    };
    for (int bend : {0, 13, -17}) {
        auto a = arch(1, bend);
        for (auto b : {arch(0, 0), arch(-1, 0), arch(-1, 26)}) {
            auto check = [](const auto& p, const auto& q) {
                const auto ts = crossings(p, q);
                require(ts.size() == 1, "a single tangent must give one eraser boundary");
                auto piece = slice(p, 0., ts.front());
                require(piece.end == VectorPoint{400, 0}, "tangent missed its native coordinate");
            };
            check(a, b);
            check(b, a);
            b.start.y -= 1;
            b.control.y -= 1;
            b.end.y -= 1;
            require(crossings(a, b).empty() && crossings(b, a).empty(), "clearance of one drawing unit was erased");
        }
    }
    auto vertical = arch(0, 0);
    vertical.start = {500, -100};
    vertical.end = {500, 100};
    auto doubled = arch(0, 0);
    doubled.linear = false;
    doubled.control = {1000, 0};
    doubled.end = {400, 0};
    require(crossings(vertical, doubled) == std::vector<double>{.5} && crossings(doubled, vertical).size() == 2,
            "collinear quadratic crossed beyond its endpoints");
    doubled.end = doubled.start;
    require(crossings(vertical, doubled) == std::vector<double>{.5}, "returning quadratic missed at its turn");
    doubled.control.x = 998;
    require(crossings(vertical, doubled).empty(), "overshoot range continued past the turn");
}
void indexed_tools() {
    using namespace std::chrono_literals;
    using namespace retas::drawing_edit;
    Temporary dir;
    auto p = Project::create(540, 290, 144, 2);
    auto& d = *p.active().document;
    StrokeQueue q;
    auto draw = [&](int x0, int y0, int x1, int y1, bool material = false) {
        StrokeOptions s;
        s.pen.width_px = 6;
        s.pen.sampling = s.pen.pressure = s.pen.magnet = false;
        if (material) {
            s.tool = Tool::Ink;
            s.ink_style = brush::builtins()[1].style;
            s.ink_title = "pencil";
        }
        Gesture g(p, s, {{double(x0), double(y0)}, 1});
        for (int n = 1; n < 24; ++n)
            g.feed({{std::lerp(x0, x1, n / 24.), std::lerp(y0, y1, n / 24.)}, 1});
        require(g.finish({{double(x1), double(y1)}, 1}), "indexed stroke fixture");
    };
    auto drawing_strokes_for_test = [](const DocumentData& d) {
        auto& l = d.layers.at(d.current_layer);
        return brush::drawing_strokes(l, l.current_plane);
    };
    auto apply = [&](StrokeOptions s, ContinuousViewPoint a, ContinuousViewPoint b, bool expected = true) {
        auto before = d.data;
        auto ticket = q.begin(p, s, {a, 1}, {}, "edit", {});
        auto consume = [&](int n) {
            auto start = std::chrono::steady_clock::now();
            while (std::chrono::steady_clock::now() - start < 30s) {
                auto r = ticket->poll(p);
                if (r && r->packets == n)
                    return std::move(*r);
                std::this_thread::yield();
            }
            throw std::runtime_error("drawing worker timeout");
        };
        if (s.tool == Tool::Eraser || s.tool == Tool::Push) {
            ticket->feed({b, 1});
            (void)consume(2);
            require(drawing_strokes_for_test(before) == geometry(d), "preview changed live graph");
        }
        ticket->end({b, 1});
        auto u = consume(s.tool == Tool::Eraser || s.tool == Tool::Push ? 3 : 2);
        require(u.complete && u.changed == expected, "indexed tool did not produce the expected edit");
        if (!expected)
            return;
        const Rect page{0, 0, d.data.base.width(), d.data.base.height()};
        auto image = PreviewScene(d.data).render_layers(page);
        require(u.patch.has_value(), "missing indexed display result");
        try {
            same_coverage(before, *u.patch, Patch{page, image.pixels()});
        } catch (...) {
            std::cerr << "Indexed tool " << int(s.tool) << " eraser mode " << s.eraser.vector_eraser_type
                      << " selection=" << s.clear_selection << "\n";
            throw;
        }
        auto ready = q.spatial(p);
        require(bool(ready), "updated geometry index was not preserved");
        Index fresh(d.data.layers.at(d.data.current_layer));
        for (auto region : {Rect{0, 0, 256, 256}, Rect{256, 0, 256, 256}, Rect{230, 16, 120, 130}, page})
            require(ready->query(grid(region)) == fresh.query(grid(region)), "stale spatial records");
        auto copy = decode_cel(encode_cel(d.data));
        require(drawing_strokes_for_test(copy) == geometry(d), "native DGA lost edited geometry");
    };
    draw(20, 80, 510, 80);
    draw(150, 25, 150, 140);
    draw(385, 25, 385, 140);
    draw(25, 223, 515, 240);
    auto source = geometry(d);
    for (int mode : {0, 1, 2}) {
        StrokeOptions eraser;
        eraser.tool = Tool::Eraser;
        eraser.eraser.width_px = 8;
        eraser.eraser.vector_eraser_type = mode;
        apply(eraser, {256, 16}, {256, 155});
        const auto after = geometry(d);
        auto visible = [&](int x) {
            for (auto& row : after)
                for (auto& seg : row.spans)
                    if (seg.y0 == 80 * 16 && seg.y1 == 80 * 16 && seg.x0 <= x * 16 && seg.x1 >= x * 16)
                        return true;
            return false;
        };
        require(!visible(256) && visible(185) == (mode == 0) && visible(430) == (mode != 1),
                "fast cross-tile eraser mode");
        for (std::size_t i = 1; i < source.size(); ++i)
            require(std::ranges::find(after, source[i]) != after.end(), "unrelated stroke changed");
        auto edited = q.spatial(p);
        q.history_step(p, StrokeQueue::HistoryStep::Undo);
        auto restored = q.spatial(p);
        require(geometry(d) == source && restored && restored != edited, "indexed undo");
        q.history_step(p, StrokeQueue::HistoryStep::Redo);
        require(geometry(d) == after && edited == q.spatial(p), "indexed redo");
        q.history_step(p, StrokeQueue::HistoryStep::Undo);
        require(restored == q.spatial(p), "repeated indexed undo");
    }
    // The active horizontal spans cross lines outside the selected area.
    // Cutting one of them appends both fragments after the original tail,
    // leaving the order of the unaffected lines otherwise unchanged.
    {
        auto& layer = d.data.layers.at(d.data.current_layer);
        layer.common.flags[2] = 1;
        layer.planes.at(layer.current_plane).common.flags[2] = 1;
        const Rect box{234, 69, 40, 21};
        d.set_region_selection(rectangle_selection(box, {}, {540, 290}));
        StrokeOptions clear;
        clear.tool = Tool::Rectangle;
        clear.clear_selection = true;
        clear.range_bounds = box;
        clear.clear_flags = 0x101u;
        auto full = d.data;
        auto result = apply_vector_clear_menu(full, {clear.clear_flags, true}, d.region_selection);
        require(result.storage_changed && result.error.empty(), "full selection setup");
        apply(clear, {234, 69}, {274, 90});
        const auto strokes = geometry(d);
        require(strokes.size() == source.size() + 1 && std::equal(source.begin() + 1, source.end(), strokes.begin()),
                "point clear inserted fragments between unaffected lines");
        const Rect page{0, 0, 540, 290};
        require(PreviewScene(full).render_layers(page).pixels() == PreviewScene(d.data).render_layers(page).pixels(),
                "indexed selection changed antialiased crossings outside the cut");
        q.history_step(p, StrokeQueue::HistoryStep::Undo);
        require(geometry(d) == source, "undo lost original drawing order");
        d.set_region_selection(cleared_selection());
    }
    StrokeOptions edge;
    edge.tool = Tool::Eraser;
    edge.eraser.width_px = 4;
    apply(edge, {245, 84}, {260, 84});
    d.undo();
    apply(edge, {245, 86}, {260, 86}, false);
    edge.eraser.vector_eraser_type = 2;
    apply(edge, {270, 206}, {270, 255});
    require(geometry(d).size() == source.size() - 1, "intersection mode must remove an isolated LC");
    d.undo();
    draw(50, 190, 204, 190);
    draw(212, 190, 355, 190);
    auto count = geometry(d).size();
    auto mask = std::make_shared<BinaryMask>(540, 290);
    for (int y = 180; y < 200; ++y)
        for (int x = 198; x < 219; ++x)
            mask->set(x, y);
    StrokeOptions join;
    join.tool = Tool::Join;
    join.joint.gather_vector_edge = 1;
    join.joint.gap_px = 12;
    join.range = mask;
    join.range_bounds = {198, 180, 21, 20};
    join.joint.gather_vector_edge = 0;
    join.joint.pair_endpoints = true;
    join.joint.gap_px = 5;
    apply(join, {198, 180}, {219, 200}, false);
    join.joint.gap_px = 20;
    apply(join, {198, 180}, {219, 200});
    require(geometry(d).size() == count - 1, "nearby ends did not pair");
    d.undo();
    join.joint.pair_endpoints = false;
    join.joint.gather_vector_edge = 1;
    apply(join, {198, 180}, {219, 200});
    require(geometry(d).size() == count - 1, "join did not merge selected endpoints");
    StrokeOptions resize;
    resize.tool = Tool::Width;
    resize.width.const_px = 9;
    apply(resize, {36, 174}, {399, 210});
    StrokeOptions push;
    push.tool = Tool::Push;
    push.push.mode = LinePushMode::Translate;
    apply(push, {184, 190}, {184, 200});
    // The first variable-opacity control adds a material coat without
    // duplicating the original solid line in the indexed preview.
    auto plain = geometry(d).front();
    StrokeOptions points;
    points.tool = Tool::Inspect;
    points.edited_line = std::make_shared<const brush::NativeStroke>(plain);
    points.point = {Output::PointOpacity, plain.spans.front().subcurve, 0, .17};
    apply(points, {30, 80}, {30, 80});
    require(brush::ink_layer(d.data) && geometry(d).size() == count - 1, "node opacity duplicated a line");
    q.history_step(p, StrokeQueue::HistoryStep::Undo);
    require(!brush::ink_layer(d.data), "undo retained an obsolete material coat");
    draw(13, 166, 500, 166, true);
    edge.eraser.vector_eraser_type = 0;
    apply(edge, {256, 153}, {256, 178});
    auto ink = brush::ink_layer(d.data);
    require(ink && ink->strokes.size() == 2, "CSP material lost on split");
    draw(35, 270, 181, 270);
    draw(302, 270, 450, 270);
    auto beforePinch = geometry(d);
    StrokeOptions pinch;
    pinch.tool = Tool::Push;
    pinch.push.mode = LinePushMode::FixedFarEnd;
    pinch.push.pinch_level = 15;
    pinch.push.area_px = 4;
    pinch.push.pressure = true;
    pinch.push.connect = false;
    apply(pinch, {181, 270}, {305, 270});
    require(geometry(d).size() == beforePinch.size(), "disabled snap merged an untouched line");
    d.undo();
    pinch.push.connect = true;
    apply(pinch, {181, 270}, {305, 270});
    require(geometry(d).size() + 1 == beforePinch.size(), "pinch failed to bind a release neighbour across tiles");
    d.undo();
    require(geometry(d) == beforePinch, "pinch and snap did not undo in a single edit");
    p.save(p.active_id(), dir.path / "master.dga");
    auto opened = Project::open(dir.path / "master.dga");
    ink = brush::ink_layer(opened.active().document->data);
    require(ink && ink->strokes.size() == 2, "split texture lost when reopening DGA");
}
void replace_material() {
    Temporary dir;
    auto p = Project::create(320, 160, 144, 1);
    StrokeOptions op;
    op.tool = Tool::Ink;
    auto plain = std::make_shared<brush::Style>();
    plain->size = 16;
    op.ink_style = plain;
    Gesture draw(p, op, {{120, 86}, 1});
    draw.feed({{223, 86}, .8});
    require(draw.finish({{290, 88}, .9}), "create original brush line");
    p.save(p.active_id(), dir.path / "before.dga");
    auto edit = Project::open(dir.path / "before.dga");
    auto& doc = *edit.active().document;
    auto before = doc.data.active_plane()->ink;
    require(before && before->strokes.front()->sampler == brush::Sampler::FixedPoint,
            "fixture needs an older fixed-point stroke");
    auto material = std::make_shared<brush::Style>();
    auto mask = std::make_shared<brush::Mask>();
    mask->width = mask->height = 8;
    mask->pixels.assign(64, 255);
    mask->tones.assign(64, 127);
    material->tips.push_back(mask);
    op.tool = Tool::Inspect;
    op.ink_style = material;
    op.replace_material = true;
    op.edited_line = std::make_shared<const brush::NativeStroke>(geometry(doc).front());
    op.ink_title = "Gray";
    StrokeQueue queue;
    auto ticket = queue.begin(edit, op, {{140, 86}, 1}, {}, "Change brush");
    ticket->end({{140, 86}, 1});
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (std::chrono::steady_clock::now() < until) {
        if (auto value = ticket->poll(edit); value && value->packets == 2)
            break;
        std::this_thread::yield();
    }
    auto after = doc.data.active_plane()->ink;
    require(after && after != before && after->strokes.front()->fixed_ink && geometry(doc).front() == *op.edited_line &&
                !after->rendered.same_pixels(before->rendered),
            "replacing a brush should update texture, keeping geometry and line ink");
    doc.undo();
    require(doc.data.active_plane()->ink == before, "undo changed original material");
    doc.redo();
    require(doc.data.active_plane()->ink == after, "redo lost replacement material");
    edit.save(edit.active_id(), dir.path / "after.dga");
    auto reopened = Project::open(dir.path / "after.dga");
    auto loaded = brush::ink_layer(reopened.active().document->data);
    require(loaded && loaded->strokes.front()->sampler == brush::Sampler::Material &&
                loaded->rendered.same_pixels(after->rendered),
            "replacing an older stroke lost the new sampler");
}
void wet_dependencies() {
    using namespace brush;
    auto samples = [](unsigned mode, double x0, double x1, double y) {
        auto paint = std::make_shared<Style>();
        paint->mix = mode != 0;
        paint->water_mode = mode ? int(mode) - 1 : 0;
        paint->size = 26;
        paint->ink = .12;
        paint->ink_density = .2;
        paint->extension = 1;
        paint->flow = .75;
        paint->blur = 1;
        auto stroke = std::make_shared<Stroke>();
        stroke->diameter = paint->size;
        stroke->style = paint;
        stroke->color = mode ? Pixel::rgba8(33, 73, 206) : Pixel::rgba8(238, 15, 2);
        stroke->samples = {{x0, y, 1}, {std::lerp(x0, x1, .5), y, .9}, {x1, y, 1}};
        Engine path(Raster(1300, 260), *stroke, true);
        for (auto packet : stroke->samples)
            path.append(packet);
        path.finish();
        stroke->path = std::make_shared<VectorStroke>(path.path());
        return stroke;
    };
    for (unsigned mode : {1u, 2u, 3u}) {
        InkLayer before;
        before.vector = true;
        before.base = Raster(1300, 260);
        before.strokes = {samples(0, 126, 228, 85), samples(mode, 213, 449, 85), samples(mode, 435, 674, 85),
                          samples(0, 411, 474, 173), samples(1, 1080, 1130, 130)};
        vector_ink::update(before);
        auto check = [&](InkLayer edit, bool forward) {
            auto area = vector_ink::repaint(edit, before);
            auto reference = replay(edit.base, edit.strokes);
            require(reference.same_pixels(edit.rendered), "wet pickup or prerequisite pixels changed during replay");
            if (forward)
                require(area.x + area.width >= before.footprints[2].x + before.footprints[2].width,
                        "damage omitted a later wet pickup");
            else
                require(area.x >= 256 && area.x + area.width < 512, "earlier pigment expanded the published change");
            require(before.rendered.tiles.at({4, 0}) == edit.rendered.tiles.at({4, 0}),
                    "an unrelated wet stroke replaced a distant tile");
        };
        auto changed = before;
        changed.strokes.erase(changed.strokes.begin());
        check(changed, true);
        // Rebuilding tile 1 also needs pigment collected from tile 0 by
        // the stroke crossing x=256. Only publish tile 1 in this case.
        changed = before;
        changed.strokes.erase(changed.strokes.begin() + 3);
        check(changed, false);
        changed = before;
        changed.strokes.insert(changed.strokes.begin(), samples(mode, 82, 222, 85));
        check(changed, true);
        changed = before;
        changed.strokes[1] = samples(mode, 176, 469, 84);
        check(changed, true);
    }
}
void correction_paper_and_ink() {
    Temporary files;
    auto p = Project::create(180, 112, 144, 1);
    auto& doc = *p.active().document;
    auto& d = doc.data;
    auto paper = make_stylos_vector_drawing_layer(d.base, default_application_preferences());
    paper.family = 0x24400000;
    paper.common.flags[4] = 1;
    paper.common.color = 0xffffffffffffcb20ull;
    paper.common.opacity = 50;
    doc.insert_layer(0, std::move(paper), "Correction");
    p.select_plane(0, d.layers.at(0).planes.size() - 1);
    const PreviewPixel expected{203, 255, 255, 255};
    auto verify = [&](const DocumentData& data) {
        auto& owner = data.layers.front();
        require(owner.common.color == 0xffffffffffffcb20ull && owner.common.flags[4] && owner.common.opacity == 50 &&
                    owner.family == 0x24400000,
                "brush changed native paper settings");
        for (bool aa : {false, true}) {
            PreviewOptions settings;
            settings.drawing_vector_antialias = aa;
            for (bool hot : {false, true}) {
                settings.retain_edit_buffers = hot;
                PreviewScene scene(data, nullptr, nullptr, settings);
                require(scene.background() == expected, "material preview dropped the correction paper");
                auto image = scene.render_layers({0, 0, 5, 5});
                scene.finish_background(image);
                require(image.pixels().front() == expected, "paper did not reach unpainted pixels");
            }
        }
    };
    verify(d);
    StrokeOptions pen;
    pen.tool = Tool::Ink;
    auto style = std::make_shared<brush::Style>();
    style->size = 9;
    pen.ink_style = style;
    pen.ink_title = "Pencil";
    auto draw = [&](double y) {
        Gesture g(p, pen, {{15, y}, .7});
        for (int x = 19; x < 145; x += 7)
            g.append({{double(x), y}, 1});
        require(g.finish({{156, y}, .8}), "material pen refused correction layer");
        require(d.active_plane()->ink && d.active_plane()->ink->vector, "correction was rasterized");
        verify(d);
    };
    draw(55);
    doc.undo();
    verify(d);
    doc.redo();
    verify(d);
    doc.delete_layers({0}, "Remove correction");
    require(!PreviewScene(d).background(), "deleted paper remained visible");
    doc.undo();
    verify(d);
    p.select_plane(0, d.layers.at(0).planes.size() - 1);
    draw(77);
    auto file = files.path / "ink-paper.dga";
    p.save(p.active_id(), file);
    auto q = Project::open(file);
    verify(q.active().document->data);
    auto saved = decode_cel(read_file(file));
    verify(saved);
    auto& layer = d.layers.front();
    layer.common.flags[4] = 0;
    require(!PreviewScene(d).background(), "disabled paper forced visible by material");
    layer.common.flags[4] = 1;
    layer.common.flags[1] = 0;
    require(!PreviewScene(d).background(), "hidden paper forced visible by material");
}
void reconnect_material() {
    Temporary files;
    constexpr int w = 624, h = 202;
    const Rect page{0, 0, w, h};
    for (int mode : {0, 1, 2})
        for (bool reverse : {false, true}) {
            auto project = Project::create(w, h, 144, 1);
            auto tip = std::make_shared<brush::Style>();
            tip->size = 8;
            tip->hardness = .9;
            auto& size = tip->control(brush::Channel::Size);
            size.flags = 16;
            size.pressure.points = {{0, .23}, {1, 1}};
            StrokeOptions pen;
            pen.tool = Tool::Ink;
            pen.ink_style = tip;
            pen.ink_title = "Graphite";
            pen.tablet = true;
            auto point = [&](int n) {
                const double t = n / 60.;
                return VectorBrushStrokeSample{{reverse ? 594. - t * 560 : 34. + t * 560, 100. + 9 * std::sin(4 * t)},
                                               .28 + .65 * t};
            };
            auto pose = [](int n) {
                return PenAxes{-.34 + .013 * n, .08 + .008 * n, 15. + n * 2, unsigned(n + 1) * 5000000ull};
            };
            Gesture draw(project, pen, point(0), pose(0));
            for (int i = 1; i < 60; ++i)
                draw.feed(point(i), pose(i));
            require(draw.finish(point(60), nullptr, pose(60)), "brush did not create a native vector");
            auto file = files.path / ("reconnect-" + std::to_string(mode * 2 + reverse) + ".dga");
            auto run = [&](StrokeQueue& queue, StrokeOptions s, bool expected = true) {
                auto& doc = *project.active().document;
                const auto before = doc.data;
                auto job = queue.begin(project, s, {{256, 64}, 1}, {}, "Stroke");
                if (s.tool == Tool::Eraser)
                    job->feed({{256, 149}, 1});
                job->end({{256, 149}, 1});
                const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
                for (;;) {
                    if (auto report = job->poll(project); report && report->complete) {
                        require(report->changed == expected, "unexpected vector reconnect result");
                        if (!expected)
                            return;
                        require(bool(report->patch), "missing vector reconnect patch");
                        same_coverage(before, *report->patch,
                                      {page, PreviewScene(doc.data).render_layers(page).pixels()});
                        auto ink = brush::ink_layer(doc.data);
                        require(ink && ink->strokes.size() == geometry(doc).size(),
                                "unbound material after a cut or join");
                        require(ink->rendered.same_pixels(brush::replay(ink->base, ink->strokes)),
                                "regional reconnect replay");
                        return;
                    }
                    if (std::chrono::steady_clock::now() > end)
                        throw std::runtime_error("reconnect timeout");
                    std::this_thread::yield();
                }
            };
            StrokeQueue q;
            StrokeOptions erase;
            erase.tool = Tool::Eraser;
            erase.eraser.width_px = 11;
            erase.eraser.vector_eraser_type = 0;
            run(q, erase);
            const auto fragments = geometry(*project.active().document);
            require(fragments.size() == 2, "material eraser did not split at the tile boundary");
            if (reverse) {
                project.save(project.active_id(), file);
                project = Project::open(file);
                file = files.path / ("joined-" + std::to_string(mode) + ".dga");
            }
            auto& doc = *project.active().document;
            auto prior = doc.data.active_plane()->ink;
            require(prior && prior->strokes.size() == 2, "lost brush before reconnect");
            StrokeOptions join;
            join.tool = Tool::Join;
            join.joint.gap_px = 29;
            join.joint.pair_endpoints = mode == 0;
            join.joint.gather_vector_edge = mode == 1;
            join.range_bounds = {226, 70, 59, 69};
            auto region = std::make_shared<BinaryMask>(w, h);
            for (int y = 83; y < 125; ++y)
                for (int x = 236; x < 276; ++x)
                    region->set(x, y);
            join.range = region;
            if (!mode) {
                auto short_gap = join;
                short_gap.joint.gap_px = 2;
                run(q, short_gap, false);
                require(geometry(doc) == fragments, "small gap changed an erased line");
            }
            run(q, join);
            auto connected = geometry(doc);
            // Ordinary extension can meet the opposite tip without welding
            // its line ID. Gather and explicit pairing must make a single line.
            if (mode == 2 && connected.size() == 2) {
                auto& left = connected.front().spans.back();
                auto& right = connected.back().spans.front();
                require(left.x1 == right.x0 && left.y1 == right.y0, "extended material ends still separated");
            } else
                require(connected.size() == 1, "pair of erased tips remained separate");
            const auto final = doc.data.active_plane()->ink;
            unsigned kept{};
            for (auto& joined : final->strokes)
                for (auto& k : joined->path->keys) {
                    require(joined->path->keys.size() == joined->path->geometry.spans.size() + 1,
                            "welded samples do not cover every span");
                    if (std::abs(k.x - 256) < 45)
                        continue;
                    for (auto& s : prior->strokes)
                        for (auto& v : s->path->keys)
                            if (v.x == k.x && v.y == k.y) {
                                ++kept;
                                require(k.pressure == v.pressure && k.tilt_x == v.tilt_x && k.tilt_y == v.tilt_y &&
                                            k.rotation == v.rotation && k.time_ns == v.time_ns &&
                                            k.opacity == v.opacity,
                                        "joining erased fragments flattened pen axes on the far side");
                            }
                }
            require(kept > 8, "reconnect discarded untouched keys");
            for (int x = 244; x <= 268; ++x) {
                bool covered = false;
                for (int y = 84; y < 125; ++y)
                    covered |= final->rendered.pixel(x, y).a != 0;
                require(covered, "hole in material across a welded cut");
            }
            q.history_step(project, StrokeQueue::HistoryStep::Undo);
            require(geometry(doc) == fragments && doc.data.active_plane()->ink == prior, "undo joined fragments");
            q.history_step(project, StrokeQueue::HistoryStep::Redo);
            require(geometry(doc) == connected && doc.data.active_plane()->ink == final, "redo joined fragments");
            project.save(project.active_id(), file);
            auto reopened = Project::open(file);
            auto& loaded = *reopened.active().document;
            require(geometry(loaded) == connected && brush::ink_layer(loaded.data) &&
                        brush::ink_layer(loaded.data)->rendered.same_pixels(final->rendered),
                    "reopening reconnected DGA");
        }
}
void reverse_material_ends() {
    Temporary files;
    for (bool head : {false, true}) {
        auto project = Project::create(552, 212, 144, 1);
        auto& doc = *project.active().document;
        auto style = std::make_shared<brush::Style>();
        style->size = 12;
        style->hardness = 1;
        auto draw = [&](double outer, double inner, int sign) {
            StrokeOptions pen;
            pen.tool = Tool::Ink;
            pen.ink_style = style;
            pen.ink_title = "Ink";
            pen.tablet = true;
            auto pt = [&](int n) {
                double t = n / 20.;
                return VectorBrushStrokeSample{{std::lerp(outer, inner, head ? 1 - t : t), 107}, .24 + .5 * t};
            };
            auto axes = [&](int n) {
                return PenAxes{.3 * sign, .12 + n * .01, 170. + n * 2, unsigned(1 + n) * 7000000ull};
            };
            Gesture g(project, pen, pt(0), axes(0));
            for (int i = 1; i < 20; ++i)
                g.feed(pt(i), axes(i));
            require(g.finish(pt(20), nullptr, axes(20)), "opposing brush lines");
        };
        draw(18, 248, 1);
        draw(530, 264, -1);
        StrokeOptions join;
        join.tool = Tool::Join;
        join.joint.gap_px = 34;
        join.joint.pair_endpoints = true;
        join.range_bounds = {221, 70, 68, 80};
        for (int pass = 0; pass < 2; ++pass) {
            if (pass) {
                StrokeOptions eraser;
                eraser.tool = Tool::Eraser;
                eraser.eraser.vector_eraser_type = 0;
                eraser.eraser.width_px = 9;
                auto previous = doc.data.active_plane()->ink;
                Gesture cut(project, eraser, {{256, 55}, 1});
                cut.feed({{256, 155}, 1});
                require(cut.finish({{256, 155}, 1}) && geometry(doc).size() == 2, "recutting a reversed line");
                doc.undo();
                require(geometry(doc).size() == 1 && doc.data.active_plane()->ink == previous,
                        "undo of repeated erasure lost the joined material");
                doc.redo();
            }
            auto* pieces = brush::ink_layer(doc.data);
            require(pieces && pieces->strokes.size() == 2, "unbound opposite fragments");
            Gesture reconnect(project, join, {{224, 78}, 1});
            require(reconnect.finish({{286, 135}, 1}) && geometry(doc).size() == 1, "opposite tips remained separate");
            auto ink = brush::ink_layer(doc.data);
            require(ink && ink->strokes.size() == 1, "opposite tips lost ink");
            auto& path = *ink->strokes.front()->path;
            require(path.keys.size() == path.geometry.spans.size() + 1, "opposite keys");
            for (std::size_t i = 0; i < path.keys.size(); ++i) {
                auto& k = path.keys[i];
                if (i)
                    require((k.x - path.keys[i - 1].x) * (head ? -1 : 1) >= 0, "reconnected tip travels backward");
                if (k.x < 217 || k.x > 296)
                    require((k.x < 217 ? k.tilt_x : -k.tilt_x) > .25, "reversed join replaced the other half's tilt");
            }
            require(std::abs(path.keys.front().x - path.keys.back().x) > 500, "lost far brush tip");
            auto name = files.path / ("paired-" + std::to_string(pass + 2 * head) + ".dga");
            project.save(project.active_id(), name);
            auto reopened = Project::open(name);
            auto* prior = brush::ink_layer(reopened.active().document->data);
            require(prior && prior->rendered.same_pixels(ink->rendered),
                    "opposing material join did not survive reload");
        }
    }
}
void indexed_material() {
    for (bool wet : {false, true}) {
        Temporary dir;
        auto p = Project::create(800, 280, 144, 1);
        auto& doc = *p.active().document;
        auto lay = [&](double x0, double y0, double x1, double y1, int brush_id) {
            StrokeOptions s;
            if (brush_id >= 0) {
                s.tool = Tool::Ink;
                s.ink_style = brush::builtins()[brush_id].style;
                s.ink_title = "ink";
            } else {
                s.pen.sampling = s.pen.magnet = false;
                s.pen.width_px = 4;
            }
            Gesture g(p, s, {{x0, y0}, 1});
            for (int i = 1; i < 27; ++i)
                g.feed({{std::lerp(x0, x1, i / 27.), std::lerp(y0, y1, i / 27.)}, .78});
            require(g.finish({{x1, y1}, .9}), "material layer fixture");
        };
        lay(24, 226, 308, 226, -1);
        lay(16, 100, 280, 100, 1);
        lay(130, 68, 188, 148, wet ? 2 : 0);
        lay(580, 92, 740, 115, 1);
        auto erase = [&](double x, double start, double end, bool touched) {
            auto before = doc.data;
            auto prior = before.active_plane()->ink;
            auto far = prior->rendered.tiles.at({2, 0});
            StrokeQueue queue;
            StrokeOptions s;
            s.tool = Tool::Eraser;
            s.eraser.width_px = 9;
            s.eraser.vector_eraser_type = 0;
            auto ticket = queue.begin(p, s, {{x, start}, 1}, {}, "cut");
            auto poll = [&](std::size_t n) {
                auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
                while (std::chrono::steady_clock::now() < deadline) {
                    if (auto result = ticket->poll(p); result && result->packets == n)
                        return std::move(result->patch);
                    std::this_thread::yield();
                }
                throw std::runtime_error("material eraser timed out");
            };
            ticket->feed({{x, end}, 1});
            auto live = poll(2);
            require(live && doc.data.active_plane()->ink == prior, "material eraser leaked a partial result");
            ticket->end({{x, end}, 1});
            auto committed = poll(3);
            require(committed.has_value(), "mixed eraser commit");
            auto result = doc.data.active_plane()->ink;
            require(result && result->strokes.size() == std::size_t(touched ? 4 : 3), "material split membership");
            require(result->strokes.back() == prior->strokes.back(), "untouched material was rebound");
            require(touched || result == prior, "a plain line edit replayed unrelated brush ink");
            require(result->rendered.tiles.at({2, 0}) == far, "unrelated texture tile replaced by eraser");
            require(brush::replay(result->base, result->strokes).same_pixels(result->rendered),
                    "selective replay differs from full stroke replay");
            const Rect page{0, 0, 800, 280};
            Patch expected{page, PreviewScene(doc.data).render_layers(page).pixels()};
            same_coverage(before, *live, expected);
            same_coverage(before, *committed, expected);
            doc.undo();
            require(doc.data.active_plane()->ink == prior, "undo lost material revision");
            doc.redo();
            require(doc.data.active_plane()->ink == result, "redo lost material revision");
        };
        erase(56, 201, 246, false);
        erase(98, 64, 120, true);
        p.save(p.active_id(), dir.path / "mixed.dga");
        auto reopened = Project::open(dir.path / "mixed.dga");
        auto ink = brush::ink_layer(reopened.active().document->data);
        require(ink && ink->strokes.size() == 4 && ink->rendered.same_pixels(doc.data.active_plane()->ink->rendered),
                "reopen changed mixed paint order");
    }
}
void switch_drawing_layers() {
    using namespace std::chrono_literals;
    auto p = Project::create(545, 305, 144, 1);
    auto& doc = *p.active().document;
    auto& data = doc.data;
    data.layers.push_back(make_stylos_vector_drawing_layer(data.base, default_application_preferences()));
    data.layers.back().common.x = 7;
    data.layers.back().common.y = -4;
    data.layers.back().common.opacity = 75;
    StrokeQueue queue;
    const Rect page{0, 0, data.base.width(), data.base.height()};
    auto select = [&](std::size_t layer) {
        p.select_plane(layer, data.layers[layer].planes.size() - 1);
        queue.prime(p, true);
    };
    auto mark = [&](Tool tool, ContinuousViewPoint from, ContinuousViewPoint to) {
        const auto before = data;
        const auto other = std::size_t(1 - data.current_layer);
        const auto plane = data.layers[other].current_plane;
        auto other_lines = brush::drawing_strokes(data.layers[other], plane);
        StrokeOptions style;
        style.tool = tool;
        style.pen.width_px = 5;
        style.pen.sampling = style.pen.magnet = style.pen.pressure = false;
        style.eraser.width_px = 12;
        style.eraser.vector_eraser_type = 0;
        auto contact = queue.begin(p, style, {from, 1}, {}, "Switch layer");
        const auto end = std::chrono::steady_clock::now() + 30s;
        for (int step = 1; step < 32; ++step) {
            contact->feed({{std::lerp(from.x, to.x, step / 32.), std::lerp(from.y, to.y, step / 32.)}, 1});
            // Split the sweep just after its first cut. Clipping the provisional
            // fragment changes edge coverage beyond the eventual erase area.
            if (tool == Tool::Eraser && step == 14) {
                for (;;) {
                    require(std::chrono::steady_clock::now() < end, "missing eraser preview");
                    auto preview = contact->poll(p);
                    if (preview && preview->packets == std::size_t(step + 1)) {
                        require(!preview->complete && preview->patch && !preview->patch->tiles.empty(),
                                "first cut was not displayed before continuing the sweep");
                        break;
                    }
                    std::this_thread::yield();
                }
            }
        }
        contact->end({to, 1});
        for (;;) {
            require(std::chrono::steady_clock::now() < end, "no layer stroke result");
            auto update = contact->poll(p);
            if (!update || !update->complete) {
                std::this_thread::yield();
                continue;
            }
            require(update->changed && update->patch && !update->patch->tiles.empty(),
                    "layer switch lost the incremental stroke");
            same_coverage(before, *update->patch, Patch{page, PreviewScene(data).render_layers(page).pixels()});
            require(other_lines == brush::drawing_strokes(data.layers[other], plane),
                    "editing a different layer changed the previous line");
            return;
        }
    };
    // Switch while the initial scene may still be in the FIFO. Both layers
    // have a plane at the same index but different geometry and offsets.
    select(0);
    select(1);
    mark(Tool::Pen, {14.25, 115.5}, {528, 152});
    select(0);
    mark(Tool::Pen, {280.75, 25}, {245.5, 290});
    select(1);
    mark(Tool::Pen, {150, 47}, {319, 237});
    auto crossed = geometry(doc);
    mark(Tool::Eraser, {255, 68}, {255, 205});
    auto erased = geometry(doc);
    require(crossed != erased, "eraser ignored the selected layer");
    queue.history_step(p, StrokeQueue::HistoryStep::Undo);
    require(geometry(doc) == crossed, "wrong layer after undo");
    queue.history_step(p, StrokeQueue::HistoryStep::Redo);
    require(geometry(doc) == erased, "wrong layer after redo");
    select(0);
    mark(Tool::Eraser, {170, 141}, {380, 141});
    doc.set_visibility(1, {}, false, false);
    mark(Tool::Pen, {25, 156}, {499, 119});
    select(1);
    mark(Tool::Pen, {20, 102}, {496, 196});
}
void queued_lines() {
    using namespace std::chrono_literals;
    auto p = Project::create(540, 330, 144, 2);
    auto direct = Project::create(540, 330, 144, 1);
    auto& d = *p.active().document;
    std::binary_semaphore entered(0), resume(0);
    std::atomic_bool blocked{false};
    StrokeQueue queue;
    StrokeOptions settings;
    settings.pen.width_px = 7;
    settings.pen.sampling = settings.pen.magnet = false;
    settings.pen.pressure = settings.tablet = true;
    auto wait_for = [&](auto& ticket, std::size_t n) {
        auto start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < 30s) {
            if (auto update = ticket->poll(p); update && update->packets == n)
                return std::move(*update);
            std::this_thread::yield();
        }
        throw std::runtime_error("Ink worker did not emit the requested packet");
    };
    for (int i = 0; i < 8; ++i) {
        settings.pen.in_on = i == 5;
        settings.pen.out_on = i == 4 || i == 5;
        settings.pen.out_px = 128;
        settings.pen.sampling = i == 3 || i == 5;
        settings.pen.sharpen_corner = i == 6;
        settings.pen.pressure = i != 7;
        settings.pen.input_platform = i < 3 ? StylosInputPlatform::Win32 : StylosInputPlatform::MacI386;
        auto packet = [&](int n) {
            const double t = double(n) / 128;
            if (i >= 6)
                return VectorBrushStrokeSample{{12.25 + 510 * t, 37. + std::abs((n % 32) - 16) * 15.},
                                               .74 + .2 * std::cos(32 * t)};
            return VectorBrushStrokeSample{
                {15.5 + 510 * t, 160.25 + (i % 2 ? -1 : 1) * 115 * std::sin(6.28 * t) + .38 * i},
                .6 + .28 * std::cos(21 * t)};
        };
        const auto before = geometry(d);
        const auto original = p.key(p.active_id());
        auto ticket = queue.begin(p, settings, packet(0), {}, "Pen", [&] {
            if (!blocked.exchange(true)) {
                entered.release();
                (void)resume.try_acquire_for(30s);
            }
        });
        if (!i)
            require(entered.try_acquire_for(30s), "worker did not start");
        Gesture expected(direct, settings, packet(0));
        for (int j = 1; j <= 128; ++j) {
            ticket->feed(packet(j), {0, 0, 0, std::uint64_t(j) * 4000000});
            expected.feed(packet(j));
            if (i > 0 && j % 11 == 0) {
                auto packet_state = wait_for(ticket, j + 1);
                auto all = expected.preview();
                require(packet_state.patch && all, "native pen did not produce a preview");
                try {
                    same_coverage(d.data, *packet_state.patch, *all);
                } catch (...) {
                    std::cerr << "case " << i << " packet " << j << '\n';
                    throw;
                }
            }
        }
        if (!i)
            resume.release();
        auto held = wait_for(ticket, 129);
        require(!held.complete && held.time_ns == 512000000 && held.patch && p.current(original),
                "pen queue lost samples, timestamps or leaked edits");
        auto reference = expected.preview();
        require(bool(reference), "missing whole owner");
        same_coverage(d.data, *held.patch, *reference);
        auto original_data = d.data;
        ticket->end(packet(128));
        auto result = wait_for(ticket, 130);
        require(result.changed && result.complete && result.patch, "missing release patch");
        same_coverage(original_data, *result.patch, *reference);
        require(expected.finish(packet(128)) && geometry(d) == geometry(*direct.active().document),
                "queued drawing changed native geometry");
        auto current = geometry(d);
        d.undo();
        require(geometry(d) == before, "queued undo");
        d.redo();
        require(geometry(d) == current, "queued redo");
    }
    Temporary place;
    p.save(p.active_id(), place.path / "queued.dga");
    require(geometry(*Project::open(place.path / "queued.dga").active().document) == geometry(d),
            "appended DGA graph failed on re-open");
    {
        auto test = Project::create(400, 120, 144, 1);
        auto reference = Project::create(400, 120, 144, 1);
        StrokeOptions opts;
        opts.tablet = true;
        opts.pen.pressure = true;
        opts.midpoint_interval_ns = 10'000'000;
        auto a = queue.begin(test, opts, {{30, 25}, .7}, {0, 0, 0, 1'000'000}, "Pen");
        Gesture b(reference, opts, {{30, 25}, .7});
        auto drag = [&](double x, double y, double pressure, std::uint64_t time) {
            a->feed({{x, y}, pressure}, {0, 0, 0, time * 1'000'000});
            b.feed({{x, y}, pressure});
        };
        drag(45, 25, .8, 4);
        drag(104, 75, .64, 14);
        b.feed({{132, 57}, .64});
        drag(160, 39, .2, 29);
        drag(179, 45, .7, 32);
        a->end({{210, 60}, 0}, {0, 0, 0, 40'000'000});
        auto now = std::chrono::steady_clock::now();
        while (true) {
            if (auto q = a->poll(test); q && q->complete) {
                require(q->packets == 6 && q->inserted == 1 && q->time_ns == 40'000'000,
                        "gap fill counted as a device packet");
                break;
            }
            require(std::chrono::steady_clock::now() - now < 30s, "midpoint delivery");
            std::this_thread::yield();
        }
        require(b.finish({{210, 60}, 0}) && geometry(*test.active().document) == geometry(*reference.active().document),
                "drag midpoint did not retain the previous packet pressure");
    }
    {
        queue.prime(p, true);
        const auto start = std::chrono::steady_clock::now();
        while (!queue.spatial(p)) {
            require(std::chrono::steady_clock::now() - start < 30s, "missing prepared drawing index");
            std::this_thread::yield();
        }
        auto prepared = queue.spatial(p);
        const auto before = p.key(p.active_id());
        const auto original = geometry(d);
        auto pending = queue.begin(p, settings, {{5, 4}, .5}, {}, "Pen");
        pending->end({{47, 52}, 1});
        const auto box = rectangle_selection({13, 12, 45, 36}, {}, {540, 330});
        require(queue.select_region(p, box, "Region") == Document::SelectionEffect::MaskOnly && !p.current(before) &&
                    queue.spatial(p) == prepared,
                "a new mask must change edit admission but retain the drawing index");
        bool stale = false;
        try {
            (void)wait_for(pending, 2);
        } catch (const std::logic_error& error) {
            stale = std::string_view(error.what()) == "brush.stale";
        }
        require(stale, "stroke finished against the previous mask");
        queue.select_region(p, cleared_selection(), "Clear mask");
        require(queue.spatial(p) == prepared && geometry(d) == original, "a mask edit changed the prepared drawing");
        d.undo();
        require(d.region_selection.active(), "mask change lost independent undo");
        queue.select_region(p, cleared_selection(), "Clear after undo");
        require(!queue.spatial(p), "a stale preparation was promoted across a different revision");
    }
    auto stale = queue.begin(p, settings, {{1, 1}, .5}, {}, "Pen");
    stale->feed({{25, 25}, .8});
    stale->end({{44, 44}, 1});
    p.step(1);
    refused([&] { (void)wait_for(stale, 3); }, "queued stroke escaped to another drawing");
    require(!p.active().document->can_undo(), "unrelated drawing changed");
}
void tablet_turns() {
    using namespace std::chrono_literals;
    StrokeQueue queue;
    // Two straight legs and a semicircle of radius 15, sampled at 200 Hz.
    // The apex is one of the physical packets, not a fitted control point.
    const auto packet = [](int i) {
        const auto t = (i - 12) * std::acos(-1.) / 4;
        if (i < 10)
            return VectorBrushStrokeSample{{200 + (i - 10) * 12., 85}, .8};
        if (i > 14)
            return VectorBrushStrokeSample{{200 - (i - 14) * 12., 115}, i == 24 ? 0. : .8};
        return VectorBrushStrokeSample{{200 + 15 * std::cos(t), 100 + 15 * std::sin(t)}, .8};
    };
    auto draw = [&](Tool tool, int level, double tolerance, bool same_clock) {
        auto project = Project::create(320, 200, 144, 1);
        StrokeOptions style;
        style.tool = tool;
        style.tablet = true;
        style.pen.sampling = level > 0;
        style.pen.sampling_level = level;
        if (tool == Tool::Ink) {
            auto ink = std::make_shared<brush::Style>();
            ink->size = 3;
            ink->stabilization = level;
            style.ink_style = ink;
            style.ink_title = "Turn";
        }
        style.turn_tolerance = tolerance;
        style.midpoint_interval_ns = 10'000'000;
        auto axes = [&](int i) { return PenAxes{0, 0, 0, 1'000'000'000ull + (same_clock ? 0 : i * 5'000'000)}; };
        auto contact = queue.begin(project, style, packet(0), axes(0), "Turn");
        for (int i = 1; i < 24; ++i)
            contact->feed(packet(i), axes(i));
        contact->end(packet(24), axes(24));
        const auto until = std::chrono::steady_clock::now() + 30s;
        for (;;) {
            if (auto update = contact->poll(project); update && update->complete) {
                require(update->packets == 25 && update->time_ns == axes(24).time_ns &&
                            (update->inserted > 0) == (level > 1 && tolerance > 0),
                        "turn support displaced a real packet or flattened an unstabilized curve");
                break;
            }
            require(std::chrono::steady_clock::now() < until, "tablet turn delivery");
            std::this_thread::yield();
        }
        auto lines = geometry(*project.active().document);
        const auto apex = packet(12).client;
        auto hit = brush::nearest_span(lines, {apex.x * 16, apex.y * 16});
        require(bool(hit), "no ink at the turn");
        auto p = brush::point_on_span(lines[hit->stroke].spans[hit->span], hit->parameter);
        return std::hypot(p.x / 16 - apex.x, p.y / 16 - apex.y);
    };
    for (auto tool : {Tool::Pen, Tool::Ink}) {
        const auto normal = draw(tool, 4, 0, false);
        const auto supported = draw(tool, 4, 2, false);
        require(supported < normal && supported < 4 && draw(tool, 4, 2, true) == supported,
                "a fast reversal was shortened by the stabilizer or depended on timestamp precision");
        require(draw(tool, 0, 2, false) == draw(tool, 0, 0, false), "freehand turn changed with stabilization off");
    }
}
void continuous_ink() {
    auto p = Project::create(220, 150, 144, 1);
    auto& d = *p.active().document;
    StrokeOptions settings;
    settings.pen.width_px = 3;
    settings.pen.sampling = false;
    Gesture pen(p, settings, {{14, 20}, 1});
    VectorBrushStrokeSample end{{201, 87}, 1};
    for (int x = 17; x < 201; x += 4)
        pen.feed({{double(x), x * .36 + 15}, 1});
    pen.feed(end);
    auto live = pen.preview();
    require(live && !d.can_undo() && !d.modified(), "live revision leaked into history");
    require(std::ranges::any_of(live->pixels, [](auto pixel) { return pixel.a > 0 && pixel.a < 255; }),
            "live vector line lacks fractional coverage");
    std::optional<Patch> final;
    require(pen.finish(end, &final) && final && final->area == live->area && final->pixels == live->pixels,
            "same end packet changed appearance on release");
    const auto whole = PreviewScene(d.data).render_layers({0, 0, 220, 150});
    auto r = final->area;
    for (int y = 0; y < 150; ++y)
        for (int x = 0; x < 220; ++x) {
            const auto q = whole.pixels()[y * 220 + x];
            if (x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height)
                require(final->pixels[(y - r.y) * r.width + x - r.x] == q,
                        "committed antialiasing differs from full render");
            else
                require(q.a == 0, "line pixels outside updated area");
        }
    d.undo();
    require(!d.can_undo() && geometry(d).empty(), "one gesture must have one undo");
}
void point_edits() {
    Temporary dir;
    auto p = Project::create(540, 200, 144, 1);
    auto& doc = *p.active().document;
    auto line = [&](int y) {
        StrokeOptions s;
        s.pen.width_px = 6;
        s.pen.sampling = s.pen.pressure = s.pen.magnet = false;
        Gesture draw(p, s, {{43., double(y)}, 1});
        draw.feed({{43.25, double(y)}, 1});
        for (int i = 1; i <= 26; ++i)
            draw.feed({{43. + 17 * i, double(y)}, 1});
        require(draw.finish({{485., double(y)}, 1}), "point edit setup");
    };
    line(95);
    line(183);
    auto before = geometry(doc);
    require(before.size() == 2 && before[0].spans.size() == 1, "point setup needs a simple straight span");
    const auto id = before[0].line;
    auto action = [&](Output op, std::size_t arc, double t, double value = 0.) {
        const auto projected = geometry(doc);
        auto current = std::ranges::find(projected, id, &brush::NativeStroke::line);
        if (current == projected.end())
            throw std::runtime_error("point lost source line");
        StrokeOptions s;
        s.tool = Tool::Inspect;
        s.point = {op, current->spans.at(arc).subcurve, t, value};
        s.edited_line = std::make_shared<const brush::NativeStroke>(*current);
        Gesture g(p, s, {{182, 95}, 1});
        return g.finish({{182, 95}, 1});
    };
    require(action(Output::PointAdd, 0, .42), "failed to insert a node");
    auto inserted = geometry(doc);
    require(inserted.front().spans.size() == 2 && inserted.back() == before.back(),
            "splitting one span changed another stroke");
    auto& a = inserted.front().spans[0];
    auto& b = inserted.front().spans[1];
    require(a.vertex_b == b.vertex_a && std::abs(a.y1 - 95 * 16) <= 1 && a.x1 > 215 * 16 && a.x1 < 240 * 16,
            "new vertex not on curve");
    require(action(Output::PointCorner, 0, 1), "corner break");
    auto corner = geometry(doc);
    require(corner.front().spans[0].model != corner.front().spans[1].model, "corner did not separate tangents");
    require(action(Output::PointCorner, 0, 1), "corner smooth");
    auto smooth = geometry(doc);
    require(smooth.front().spans[0].model == smooth.front().spans[1].model, "smooth did not reconnect tangents");
    require(action(Output::PointDelete, 1, 0), "remove internal node");
    auto fewer = geometry(doc);
    require(fewer.size() == 2 && fewer.front().spans.size() == 1 &&
                fewer.front().spans[0].x0 == before.front().spans.front().x0 &&
                fewer.front().spans[0].x1 == before.front().spans.front().x1,
            "removed the wrong point");
    doc.undo();
    doc.undo();
    doc.undo();
    require(geometry(doc) == inserted, "undo lost original subdivision");
    refused([&] { action(Output::PointDelete, 0, 0); }, "removed a terminal point");
    refused([&] { action(Output::PointSplit, 1, 1); }, "split at a terminal point");
    require(geometry(doc) == inserted, "failed point action modified the graph");
    require(action(Output::PointWidth, 0, 1, 12.), "change shared node width");
    auto wider = geometry(doc);
    auto wt = [&](const auto& k) {
        return std::bit_cast<float>(k.scale_bits) * std::bit_cast<float>(wider.front().half_width_bits) / 8.;
    };
    auto& keys = wider.front().spans;
    require(!keys[0].fixed_width && wt(keys[0].width.back()) == 12. && wt(keys[1].width.front()) == 12. &&
                wt(keys[0].width.front()) == 6. && wt(keys[1].width.back()) == 6.,
            "width leaked or broke a shared endpoint");
    require(action(Output::PointOpacity, 0, 1, .12), "node opacity did not create a material binding");
    const auto* ink = brush::ink_layer(doc.data);
    auto alpha = point_opacity(*doc.data.active_plane(), id, a.vertex_b);
    require(ink && ink->strokes.size() == 1 && alpha == .12 && geometry(doc) == wider,
            "opacity changed native control geometry");
    auto surface = ink->rendered;
    auto x = int(a.x1 / 16.);
    require(surface.pixel(x, 95).a > 0 && surface.pixel(x, 95).a < 24000 && surface.pixel(58, 95).a > 51000,
            "vector opacity did not taper along the stroke");
    p.save(p.active_id(), dir.path / "vector-alpha.dga");
    auto reopened = Project::open(dir.path / "vector-alpha.dga");
    auto& fresh = *reopened.active().document;
    auto* after = brush::ink_layer(fresh.data);
    require(after && after->rendered.same_pixels(surface) && geometry(fresh) == wider &&
                point_opacity(*fresh.data.active_plane(), id, a.vertex_b) == .12,
            "DGA and point opacity disagree after reopen");
    require(action(Output::PointSplit, 0, 1), "point split");
    auto halves = geometry(doc);
    require(halves.size() == 3 && halves.back() == before.back() &&
                halves[0].spans.back().vertex_b != halves[1].spans.front().vertex_a,
            "point split moved paint order or shared endpoints");
    auto* split = brush::ink_layer(doc.data);
    require(split && split->strokes.size() == 2 && split->strokes[0]->path->keys.back().opacity == .12 &&
                split->strokes[1]->path->keys.front().opacity == .12,
            "split discarded point opacity");
    auto save = dir.path / "vector-split.dga";
    p.save(p.active_id(), save);
    auto split_copy = Project::open(save);
    require(geometry(*split_copy.active().document) == halves &&
                brush::ink_layer(split_copy.active().document->data)->rendered.same_pixels(split->rendered),
            "reopened split differs");
    doc.undo();
    require(geometry(doc) == wider && brush::ink_layer(doc.data)->rendered.same_pixels(surface), "undo split");
    doc.undo();
    require(!brush::ink_layer(doc.data) && geometry(doc) == wider, "undo opacity did not restore plain line");
}
void pressure_response() {
    PressureIRSettings profile;
    require(std::abs(20 * std::log10(profile.gain(3)) + 3) < 1.e-10 &&
                std::abs(20 * std::log10(profile.gain(4)) + 23) < 1.e-10,
            "wrong amplitude or decay at the pressure knee");
    for (auto config : {profile, PressureIRSettings{.37, 7}, PressureIRSettings{.01, 100}}) {
        PressureIR filter(config);
        auto p = [](double s) { return .5 + .38 * std::sin(1.16 * s); };
        double time = 0;
        std::vector<std::pair<double, double>> samples;
        for (unsigned i = 0; i < 1400; ++i) {
            time += .003 + .001 * (i % 9);
            filter.push(time, p(time));
            samples.emplace_back(time, p(time));
        }
        for (auto hold : {0., .18, 2.7, 25.}) {
            // Independent trapezoid-free midpoint quadrature of the original
            // input polyline, including a long stationary contact.
            double sum = 0., weight = 0.;
            const auto now = time + hold;
            std::size_t next = 1;
            for (int i = 0; i < 200000; ++i) {
                const auto t = std::lerp(samples.front().first, now, (i + .5) / 200000.);
                while (next < samples.size() && samples[next].first < t)
                    ++next;
                const auto& a = samples[next - 1];
                const auto raw = next == samples.size() ? a.second
                                                        : std::lerp(a.second, samples[next].second,
                                                                    (t - a.first) / (samples[next].first - a.first));
                const auto age = now - t;
                const auto loss = 3. * std::min(age / config.knee, 1.) + config.slope * std::max(0., age - config.knee);
                const auto w = std::pow(10., -loss / 20.);
                sum += raw * w;
                weight += w;
            }
            require(std::abs(filter.value(now) - sum / weight) < 2.e-6, "IR disagrees with direct integration");
        }
        require(filter.retained() < 550, "pressure response retained the full gesture");
    }
    PressureIR sparse, dense;
    sparse.push(0, .1);
    sparse.push(8, .9);
    for (int i = 0; i <= 1920; ++i)
        dense.push(i / 240., .1 + i / 2400.);
    require(std::abs(sparse.value(8) - dense.value(8)) < 1.e-10, "tablet rate changed the integrated pressure");
    PressureIR short_tap;
    short_tap.push(2., .6);
    require(std::abs(short_tap.value(2.00001) - .6) < 1.e-8, "short taps attenuated by missing history");
}
void joined_pressure() {
    // The two pens have different nominal sizes. The steady part of their
    // pressure curves produces 4 px and 6 px, with a narrower tip on each.
    auto diameter = [](const std::vector<brush::NativeStroke>& lines, double x) {
        auto hit = brush::nearest_span(lines, {16 * x, 16. * 60});
        require(bool(hit), "missing pressure sample");
        const auto& line = lines[hit->stroke];
        const auto& span = line.spans[hit->span];
        const double base = std::bit_cast<float>(line.half_width_bits) / 8.;
        if (span.fixed_width)
            return base;
        for (std::size_t i = 1; i < span.width.size(); ++i) {
            const auto& a = span.width[i - 1];
            const auto& b = span.width[i];
            const auto from = std::bit_cast<float>(a.parameter_bits), to = std::bit_cast<float>(b.parameter_bits);
            if (to > from && hit->parameter <= to)
                return base * std::lerp(std::bit_cast<float>(a.scale_bits), std::bit_cast<float>(b.scale_bits),
                                        (hit->parameter - from) / (to - from));
        }
        throw std::runtime_error("missing joined width interval");
    };
    for (auto [direction, taper] : {std::pair{0, 16}, {1, 16}, {2, 16}, {3, 16}, {1, 50}}) {
        auto p = Project::create(356, 120, 144, 1);
        auto& doc = *p.active().document;
        auto draw = [&](int side) {
            auto style = std::make_shared<brush::Style>();
            style->size = side ? 24 : 16;
            auto& channel = style->control(brush::Channel::Size);
            channel.flags = 16;
            channel.pressure.points = {{0, 0}, {1, 1}};
            StrokeOptions pen;
            pen.tablet = true;
            pen.tool = Tool::Ink;
            pen.ink_style = style;
            pen.ink_title = "Pressure";
            auto point = [&](int i) {
                int d = (direction & (1 << side)) ? i : 150 - i;
                double gain = d < taper ? .08 + .92 * d / taper : (d >= taper + 14 && d <= taper + 22 ? 1.35 : 1.);
                return VectorBrushStrokeSample{{side ? 178. + d : 170. - d, 60}, .25 * gain};
            };
            Gesture g(p, pen, point(0));
            for (int i = 1; i < 150; ++i)
                g.feed(point(i));
            require(g.finish(point(150)), "could not draw pressure-sensitive tips");
        };
        draw(0);
        draw(1);
        const auto original = geometry(doc);
        require(original.size() == 2 && std::abs(diameter(original, 161 - taper) - 4) < .1 &&
                    std::abs(diameter(original, 187 + taper) - 6) < .1 && diameter(original, 169) < 1,
                "pressure fixture lost its steady widths or taper");
        for (int reach : {6, 56}) {
            StrokeOptions edit;
            edit.tool = Tool::Join;
            edit.joint.correct_join = edit.joint.allow_different = true;
            edit.joint.correction_px = reach;
            edit.joint.gap_px = 14;
            edit.range_bounds = {163, 52, 24, 16};
            Gesture g(p, edit, {{165, 60}, 1});
            require(g.finish({{182, 60}, 1}), "could not fit pressure tips");
            auto result = geometry(doc);
            require(result.size() == 1 && std::abs(diameter(result, 174) - 5) < .45,
                    "smart join used the tapered tip or the nominal pen size");
            for (int x = 170 - taper; x <= 178 + taper; ++x)
                require(diameter(result, x) > 3.75 && diameter(result, x) < 6.25,
                        "a short correction left two pinched ends beside the bridge");
            for (int x : {50, 112, 152 - taper, 161 - taper, 187 + taper, 196 + taper, 235, 298})
                require(std::abs(diameter(result, x) - diameter(original, x)) < .08,
                        "smart join flattened a pressure change outside the seam");
            require(brush::drawing_strokes(decode_cel(encode_cel(doc.data)).layers.at(doc.data.current_layer),
                                           doc.data.layers.at(doc.data.current_layer).current_plane) == result,
                    "joined pressure was lost on save");
            doc.undo();
            require(geometry(doc) == original, "pressure join undo");
            doc.redo();
            require(geometry(doc) == result, "pressure join redo");
            doc.undo();
        }
    }
}
void fitted_joins() {
    auto connect = [](Project& p, double distance, int weight, bool metric, Rect area) {
        StrokeOptions join;
        join.tool = Tool::Join;
        join.joint.correct_join = true;
        join.physical_width = metric;
        join.joint.gap_px = 22;
        join.joint.gap_mm = 2.2;
        join.joint.correction_px = int(distance);
        join.joint.correction_mm = distance / 10;
        join.joint.endpoint_weight = weight;
        join.range_bounds = area;
        Gesture gesture(p, join, {{double(area.x), double(area.y)}, 1});
        return gesture.finish({{double(area.x + area.width), double(area.y + area.height)}, 1});
    };
    auto draw = [](Project& p, auto position, int width) {
        StrokeOptions pen;
        pen.pen.width_px = width;
        pen.pen.sampling = pen.pen.pressure = pen.pen.magnet = false;
        Gesture g(p, pen, {position(0.), 1});
        for (int i = 1; i < 64; ++i)
            g.feed({position(i / 64.), 1});
        require(g.finish({position(1.), 1}), "unable to draw a join fixture");
    };
    for (int orientation = 0; orientation < 4; ++orientation) {
        auto p = Project::create(400, 230, 254, 1);
        auto& doc = *p.active().document;
        // The ends overlap by 12 pixels. A midpoint weld can double back
        // or create an abrupt kink where two near-parallel lines meet.
        for (unsigned side = 0; side < 2; ++side)
            draw(
                p,
                [&](double t) {
                    if (orientation & (1 << side))
                        t = 1 - t;
                    const auto x = std::lerp(side ? 194. : 25., side ? 375. : 206., t);
                    return ContinuousViewPoint{x, 72 + (x - 200) * (x - 200) * .0013 + (side ? 6. : -6.)};
                },
                side ? 6 : 3);
        const auto old = geometry(doc);
        require(old.size() == 2, "overlapping join sources");
        int west = INT_MAX, east = INT_MIN;
        for (const auto& stroke : old)
            for (const auto& span : stroke.spans) {
                west = std::min({west, span.x0, span.x1});
                east = std::max({east, span.x0, span.x1});
            }
        require(!connect(p, 56, 4, false, {70, 35, 32, 75}), "no endpoints inside the sweep");
        auto join = [&](int weight, bool mm) {
            require(connect(p, 56, weight, mm, {173, 44, 54, 60}), "local cubic fit did not commit");
            const auto result = geometry(doc);
            require(result.size() == 1, "two corrected strokes remained separate");
            auto& spans = result.front().spans;
            int count = 0;
            std::set<int> nodes;
            double length = 0;
            for (const auto& s : spans) {
                require(s.x0 != s.x1 || s.y0 != s.y1, "retained a coincident vector point");
                nodes.insert(s.vertex_a);
                nodes.insert(s.vertex_b);
                length += std::abs(s.x1 - s.x0) / 16.;
                if (std::min(s.x0, s.x1) < 238 * 16 && std::max(s.x0, s.x1) > 162 * 16) {
                    require(!s.linear && s.control_x >= std::min(s.x0, s.x1) && s.control_x <= std::max(s.x0, s.x1),
                            "fit doubled back near the seam");
                    ++count;
                }
            }
            if (nodes.size() != spans.size() + 1 || count < 2 || length != (east - west) / 16.)
                throw std::runtime_error("corrected centerline: nodes=" + std::to_string(nodes.size()) +
                                         " spans=" + std::to_string(spans.size()) + " middle=" + std::to_string(count) +
                                         " projected length=" + std::to_string(length));
            for (auto& line : old)
                for (auto& s : line.spans)
                    for (auto xy : {std::pair{s.x0, s.y0}, std::pair{s.x1, s.y1}})
                        if (xy.first < 135 * 16 || xy.first > 265 * 16)
                            require(std::ranges::any_of(spans,
                                                        [&](const auto& v) {
                                                            return xy == std::pair{v.x0, v.y0} ||
                                                                   xy == std::pair{v.x1, v.y1};
                                                        }),
                                    "fit displaced ink beyond the correction distance");
            require(brush::drawing_strokes(decode_cel(encode_cel(doc.data)).layers.at(doc.data.current_layer),
                                           doc.data.layers.at(doc.data.current_layer).current_plane) == result,
                    "fitted geometry or width profile changed on native save");
            doc.undo();
            require(geometry(doc) == old, "corrected join did not undo as one command");
            doc.redo();
            require(geometry(doc) == result, "redo changed the fitted points");
            doc.undo();
            return result;
        };
        const auto fitted = join(4, false);
        if (!orientation) {
            StrokeOptions dynamic;
            dynamic.tool = Tool::Join;
            dynamic.joint.correct_join = true;
            dynamic.joint.gap_px = 22;
            dynamic.joint.correction_px = 112;
            dynamic.joint.endpoint_weight = 8;
            dynamic.range_bounds = {173, 44, 54, 60};
            auto& response = dynamic.join_controls[JoinParameter::Distance];
            response.flags = 16;
            response.pressure.points = {{0, 0}, {1, 1}};
            dynamic.join_controls[JoinParameter::Weight] = response;
            Gesture g(p, dynamic, {{200, 72}, .5}, {0, 0, 0, 1000000});
            require(g.finish({{200, 72}, 0}) && geometry(doc) == fitted,
                    "dynamic join did not match half distance and half weight, or used lift pressure");
            doc.undo();
            dynamic.join_controls[JoinParameter::Gap] = response;
            Gesture limited(p, dynamic, {{200, 72}, .2});
            require(!limited.finish({{200, 72}, 0}) && geometry(doc) == old, "dynamic pairing gap was ignored");
        }
        require(fitted == join(4, true), "metric and pixel correction distances disagreed");
        require(fitted != join(20, false), "end weight did not affect the fitted controls");
    }
    // A large gap setting permits smooth joins. It must not pull back
    // the tail of a crossing, a near-parallel stroke or a distant branch.
    for (unsigned kind = 0; kind < 5; ++kind) {
        auto p = Project::create(320, 240, 254, 1);
        auto& doc = *p.active().document;
        draw(p, [](double t) { return ContinuousViewPoint{24 + 272 * t, 68}; }, 3);
        if (kind == 0)
            draw(p, [](double t) { return ContinuousViewPoint{160, 184 - 118 * t}; }, 4);
        else if (kind == 1)
            draw(p, [](double t) { return ContinuousViewPoint{160, 184 - 104 * t}; }, 4);
        else if (kind == 2)
            draw(p, [](double t) { return ContinuousViewPoint{40 + 120 * t, 70}; }, 4);
        else if (kind == 3)
            draw(p, [](double t) { return ContinuousViewPoint{40 + 120 * t, 100 - 31.5 * t}; }, 4);
        else
            draw(p, [](double t) { return ContinuousViewPoint{160, 184 - 111.875 * t}; }, 4);
        const auto old = geometry(doc);
        require(!connect(p, 70, 4, kind % 2, {130, 40, 62, 64}) && geometry(doc) == old,
                "crossing, distant or shallow stroke snapped to a false T junction");
    }
    // A through stroke has no endpoints inside the gesture. The branch
    // must extend to its interior without merging either end of the bar.
    for (bool reversed : {false, true}) {
        auto p = Project::create(320, 240, 254, 1);
        auto& doc = *p.active().document;
        draw(p, [](double t) { return ContinuousViewPoint{24 + 272 * t, 68}; }, 3);
        // One branch lands on the four-pixel limit. The reverse stroke
        // starts with a distinct sample just inside it.
        draw(
            p,
            [&](double t) { return ContinuousViewPoint{160, (reversed ? 69. : 72.) + 125 * (reversed ? t : 1 - t)}; },
            4);
        const auto old = geometry(doc);
        require(connect(p, 40, 4, false, {138, 52, 46, 42}), "correction skipped a T junction");
        const auto joined = geometry(doc);
        require(joined.size() == 2, "a T junction welded the bar to its branch");
        for (auto& stroke : joined)
            require(std::ranges::any_of(stroke.spans,
                                        [](const auto& s) {
                                            auto near = [](int x, int y) {
                                                return std::hypot(x / 16. - 160, y / 16. - 68) < .5;
                                            };
                                            return near(s.x0, s.y0) || near(s.x1, s.y1);
                                        }),
                    "a T junction missed the through stroke");
        doc.undo();
        require(geometry(doc) == old, "T junction edit did not undo together");
    }
    // The two rays meet at (160, 196). A single smooth cubic rounds the
    // vertex off even if the independent legs are straight.
    for (unsigned orientation = 0; orientation < 4; ++orientation) {
        auto p = Project::create(320, 240, 254, 1);
        auto& doc = *p.active().document;
        for (unsigned side = 0; side < 2; ++side)
            draw(
                p,
                [&](double t) {
                    if (orientation & (1 << side))
                        t = 1 - t;
                    const double run = std::lerp(84., 1.5, t * t * (3 - 2 * t));
                    return ContinuousViewPoint{160 + (side ? run : -run), 196 - run * 2};
                },
                3);
        auto old = geometry(doc);
        require(connect(p, 50, 4, false, {140, 162, 40, 48}), "V correction skipped a pair");
        const auto joined = geometry(doc);
        require(joined.size() == 1, "V correction left two strokes");
        int tip = 0;
        for (auto& s : joined[0].spans) {
            for (auto [x, y] : {std::pair{s.x0, s.y0}, std::pair{s.x1, s.y1}}) {
                if (std::hypot(x / 16. - 160, y / 16. - 196) < .7)
                    ++tip;
                require(std::abs(196 - y / 16. - 2 * std::abs(x / 16. - 160)) < 1.35,
                        "V correction rounded or overshot a leg");
            }
        }
        require(tip == 2, "V correction lost the sharp apex");
        doc.undo();
        require(geometry(doc) == old, "V correction lost the original stroke directions");
    }
    // These tips are pairable, but the extrapolated apex lies far beyond
    // the junction radius. The smooth fit must not add a sharp spike.
    {
        auto p = Project::create(320, 240, 254, 1);
        for (bool right : {false, true})
            draw(
                p,
                [right](double t) {
                    const double d = std::lerp(84., 7., t);
                    return ContinuousViewPoint{160 + (right ? d : -d), 196 - d * 2};
                },
                3);
        require(connect(p, 50, 4, false, {136, 154, 48, 48}), "distant tips lost the ordinary join");
        const auto joined = geometry(*p.active().document);
        require(
            joined.size() == 1 &&
                std::ranges::none_of(joined.front().spans,
                                     [](const auto& s) { return std::hypot(s.x1 / 16. - 160, s.y1 / 16. - 196) < 1; }),
            "a distant intersection was treated as a V");
    }
    auto loop = Project::create(300, 240, 254, 1);
    draw(
        loop,
        [](double t) {
            const auto angle = std::lerp(.075, 2 * std::numbers::pi - .075, t);
            return ContinuousViewPoint{140 + 70 * std::sin(angle), 120 - 82 * std::cos(angle)};
        },
        4);
    require(connect(loop, 30, 4, false, {112, 17, 62, 51}), "fit did not close the two tips of one stroke");
    const auto closed = geometry(*loop.active().document);
    std::map<int, int> degree;
    for (const auto& part : closed.at(0).spans) {
        ++degree[part.vertex_a];
        ++degree[part.vertex_b];
    }
    require(closed.size() == 1 && std::ranges::all_of(degree, [](const auto& entry) { return entry.second == 2; }),
            "closed join has an open or duplicated vertex");
}
void cross_plane_joins() {
    auto draw = [](Project& p, ContinuousViewPoint a, ContinuousViewPoint b) {
        StrokeOptions pen;
        pen.pen.width_px = 3;
        pen.pen.sampling = pen.pen.pressure = pen.pen.magnet = false;
        Gesture g(p, pen, {a, 1});
        for (int n = 1; n < 40; ++n)
            g.feed({{std::lerp(a.x, b.x, n / 40.), std::lerp(a.y, b.y, n / 40.)}, 1});
        require(g.finish({b, 1}), "cross-plane join fixture");
    };
    auto seam = [](const Layer& layer, std::size_t plane, bool left) {
        auto lines = brush::drawing_strokes(layer, plane);
        require(lines.size() == 1 && !lines.front().spans.empty(), "a join crossed native owners");
        std::pair<int, int> found{left ? INT_MIN : INT_MAX, 0};
        for (const auto& s : lines.front().spans)
            for (auto [x, y] : {std::pair{s.x0, s.y0}, std::pair{s.x1, s.y1}})
                if (left ? x > found.first : x < found.first)
                    found = {x, y};
        return std::pair{found.first + layer.common.x * 16, found.second + layer.common.y * 16};
    };
    for (int fixture = 0; fixture < 4; ++fixture) {
        const bool same = fixture < 2, active_paper = fixture != 2;
        auto project = Project::create(320, 185, 254, 1);
        auto& doc = *project.active().document;
        auto& data = doc.data;
        auto& layers = data.layers;
        std::size_t peer = same ? 0 : 1;
        if (!same)
            layers.push_back(make_stylos_vector_drawing_layer(data.base, default_application_preferences()));
        const auto paper = active_paper ? 0u : 1u;
        layers[paper].family = 0x24400000;
        layers[paper].common.color = 0xffffffffffffcb20ull;
        layers[paper].common.flags[4] = 1;
        layers[paper].common.opacity = 50;
        layers[paper].common.x = 7;
        layers[paper].common.y = -3;
        auto main = layers[0].planes.size() - 1;
        const auto from = (fixture & 1) ? 0u : main;
        const auto to = (fixture & 1) ? main : 0u;
        project.select_plane(0, from);
        if (fixture & 1)
            draw(project, {155, 76}, {18, 76});
        else
            draw(project, {18, 76}, {155, 76});
        project.select_plane(peer, to);
        draw(project, {166, 80}, {290, 80});
        project.select_plane(0, from);
        auto detail = make_plane(layers[paper], 0x11240001, ascii("Detail"), 0xffff0000ffff0000ull);
        auto& bits = *detail.raster;
        bits.tiles[{0, 0}] = std::make_shared<Bytes>(bits.tile_bytes(), 0);
        (*bits.tiles.at({0, 0}))[23] = 0xff;
        const auto raster = bits;
        layers[paper].planes.push_back(std::move(detail));
        const auto old = geometry(doc);
        const auto stationary = brush::drawing_strokes(layers[peer], to);
        const auto reference = layers[peer].specific;
        const auto target = seam(layers[peer], to, false);
        const auto original = seam(layers[0], from, true);
        StrokeOptions options;
        options.tool = Tool::Join;
        options.joint.correct_join = true;
        options.joint.allow_different = true;
        options.joint.gap_px = 20;
        options.joint.correction_px = 36;
        options.range_bounds = {137 - layers[0].common.x, 61 - layers[0].common.y, 46, 40};
        auto run = [&] {
            Gesture join(project, options, {{145, 65}, 1});
            return join.finish({{171, 99}, 1});
        };
        auto unchanged = [&] {
            require(old == geometry(doc) && stationary == brush::drawing_strokes(layers[peer], to),
                    "cross-plane join changed excluded geometry");
        };
        auto check = [&](bool both) {
            const auto a = seam(layers[0], from, true), b = seam(layers[peer], to, false);
            require(a == b && a != original && (both ? b != target : b == target), "wrong cross-plane seam");
            if (!both)
                require(stationary == brush::drawing_strokes(layers[peer], to) &&
                            (same || reference == layers[peer].specific),
                        "read-only reference mutated by a join");
            const auto& correction = layers[paper];
            require(correction.family == 0x24400000 && correction.common.flags[4] && correction.common.opacity == 50 &&
                        correction.common.color == 0xffffffffffffcb20ull &&
                        correction.planes.back().raster->same_pixels(raster) && data.current_layer == 0 &&
                        layers[0].current_plane == int(from),
                    "join changed correction paper, detail or selection");
            require(geometry(doc).front().color == old.front().color &&
                        brush::drawing_strokes(layers[peer], to).front().color == stationary.front().color,
                    "cross-plane join transferred stroke colour");
            auto reopened = decode_cel(encode_cel(data, SavePolicy::LegacyCanonical, false));
            require(brush::drawing_strokes(reopened.layers[0], from) == geometry(doc) &&
                        brush::drawing_strokes(reopened.layers[peer], to) == brush::drawing_strokes(layers[peer], to) &&
                        reopened.layers[paper].planes.back().raster->same_pixels(raster),
                    "cross-plane correction did not round-trip native DGA");
            doc.undo();
            unchanged();
            doc.redo();
            require(seam(layers[0], from, true) == a && seam(layers[peer], to, false) == b, "join redo split the seam");
            doc.undo();
        };
        require(options.joint.scope == JoinScope::Visible && run(), "visible correction plane was not a target");
        check(false);
        options.joint.scope = JoinScope::Current;
        require(!run(), "current-plane scope reached a neighbour");
        options.joint.scope = JoinScope::Selected;
        require(!run(), "selected-plane scope read an unchecked neighbour");
        options.joint.scope = JoinScope::Layer;
        require(run() == same, "layer scope crossed a layer boundary");
        if (same)
            doc.undo();
        options.joint.scope = JoinScope::References;
        require(!run(), "reference scope included unmarked artwork");
        layers[peer].appearance.reference = true;
        require(run(), "selected reference layer was ignored");
        doc.undo();
        layers[peer].appearance.reference = false;
        options.joint.scope = JoinScope::Visible;
        layers[peer].planes[to].common.flags[1] = 0;
        require(!run(), "a hidden plane influenced a join");
        layers[peer].planes[to].common.flags[1] = 1;
        layers[peer].appearance.mask = std::make_shared<const Raster>(320, 185, 32, 254);
        require(!run(), "a masked-out tip influenced a join");
        layers[peer].appearance.mask.reset();
        options.joint.allow_different = false;
        require(!run(), "different inks ignored the material filter");
        options.joint.allow_different = true;
        doc.set_region_selection(rectangle_selection({142, 60, 17, 34}, {}, {320, 185}));
        require(!run(), "join escaped the active selection");
        doc.set_region_selection(cleared_selection());
        options.targets = std::make_shared<const ArtTargets>(ArtTargets{{peer, {to}}});
        options.joint.scope = JoinScope::Selected;
        layers[peer].planes[to].common.flags[0] = 1;
        require(run(), "locked plane should still supply a guide");
        check(false);
        layers[peer].planes[to].common.flags[0] = 0;
        require(run(), "checked vector plane did not join");
        check(true);
        if (!same) {
            layers[peer].common.flags[0] = 1;
            require(run(), "locked correction layer did not supply a guide");
            check(false);
            layers[peer].common.flags[0] = 0;
            layers[peer].common.opacity = 0;
            require(!run(), "invisible layer joined despite zero opacity");
            layers[peer].common.opacity = active_paper ? 100 : 50;
            data.groups = {{1, 0, 0, "Drawing"}, {2, 1, 1, "Correction"}};
            layers[0].appearance.group = 1;
            options.joint.scope = JoinScope::Group;
            require(!run(), "out-of-group plane influenced a join");
            layers[peer].appearance.group = 2;
            require(run(), "descendant correction plane was not in the current group");
            doc.undo();
            layers[peer].appearance.group_visible = false;
            require(!run(), "a hidden correction folder influenced a join");
        }
        unchanged();
    }
    for (bool crossed : {false, true}) {
        auto p = Project::create(320, 200, 254, 1);
        auto& doc = *p.active().document;
        auto& layer = doc.data.layers.front();
        const auto main = layer.planes.size() - 1;
        p.select_plane(0, 0);
        draw(p, {20, 70}, {290, 70});
        p.select_plane(0, main);
        draw(p, {160, 185}, {160, crossed ? 68. : 72.});
        const auto bar = brush::drawing_strokes(doc.data.layers.front(), 0);
        StrokeOptions options;
        options.tool = Tool::Join;
        options.joint.correct_join = options.joint.allow_different = true;
        options.joint.gap_px = 22;
        options.range_bounds = {130, 43, 56, 53};
        Gesture join(p, options, {{150, 60}, 1});
        require(join.finish({{165, 75}, 1}) == !crossed && brush::drawing_strokes(doc.data.layers.front(), 0) == bar,
                "cross-plane T changed the through stroke or snapped a crossed line");
    }
}
void correction_ranges() {
    Temporary folder;
    auto p = Project::create(540, 260, 144, 1);
    auto& d = *p.active().document;
    auto line = [&](int x0, int x1, int y) {
        StrokeOptions s;
        s.pen.width_px = 6;
        s.pen.sampling = s.pen.pressure = s.pen.magnet = false;
        Gesture draw(p, s, {{double(x0), double(y)}, 1});
        draw.feed({{double(x0) + .25, double(y)}, 1});
        for (int i = 1; i < 24; ++i)
            draw.feed({{std::lerp(x0, x1, i / 24.), double(y)}, 1});
        require(draw.finish({{double(x1), double(y)}, 1}), "line correction setup");
    };
    line(30, 510, 148);
    line(40, 250, 35);
    line(257, 480, 35);
    line(50, 250, 70);
    line(255, 470, 70);
    auto original = geometry(d);
    require(original.size() == 5, "pairing setup");
    StrokeOptions join;
    join.tool = Tool::Join;
    join.joint.pair_endpoints = true;
    join.joint.gap_px = 10;
    join.range_bounds = {220, 12, 70, 80};
    Gesture pair(p, join, {{220, 15}, 1});
    require(pair.finish({{285, 85}, 1}), "two pairs not joined");
    auto result = geometry(d);
    require(result.size() == 3, "four endpoints were gathered into one junction");
    for (auto& stroke : result) {
        auto y = stroke.spans.front().y0;
        for (auto& segment : stroke.spans)
            require(segment.y0 == y && segment.y1 == y, "separate lines connected to one point");
    }
    d.undo();
    require(geometry(d) == original, "undo of two endpoint pairs");
    auto width = [&](LineVolumeSettings spec) {
        StrokeOptions settings;
        settings.tool = Tool::Width;
        settings.width = spec;
        settings.range_bounds = {233, 130, 54, 37};
        Gesture edit(p, settings, {{233, 130}, 1});
        require(edit.finish({{287, 167}, 1}), "active width profile not updated");
        return geometry(d).front();
    };
    LineVolumeSettings w;
    w.type = 1;
    w.sub_px = 12;
    w.keep_core = true;
    w.whole_line = 1;
    auto preserved = width(w);
    auto heights = [](const brush::NativeStroke& s) {
        std::vector<std::array<double, 2>> samples;
        auto base = std::bit_cast<float>(s.half_width_bits) / 8.;
        for (const auto& part : s.spans) {
            if (part.fixed_width || part.width.empty()) {
                samples.push_back({part.x0 / 16., base});
                continue;
            }
            for (const auto& k : part.width) {
                auto at = point_on_span(part, std::bit_cast<float>(k.parameter_bits));
                samples.push_back({at.x / 16., base * std::bit_cast<float>(k.scale_bits)});
            }
        }
        return samples;
    };
    for (auto v : heights(preserved))
        require(std::abs(v[1] - 1) < .001, "minimum one-pixel core disappeared");
    d.undo();
    require(geometry(d) == original, "undo before partial edit");
    w.whole_line = 0;
    w.transition_px = 18;
    w.sampling = LineVolumeSettings::Sampling::Transition;
    auto local = width(w);
    bool shoulder = false, centre = false;
    for (auto [x, diameter] : heights(local)) {
        if (x < 232 || x > 287)
            require(std::abs(diameter - 6) < .001, "width leaked outside selection");
        if (x > 250 && x < 270 && std::abs(diameter - 1) < .001)
            centre = true;
        if (x > 232 && x < 252 && diameter > 1.1 && diameter < 5.9)
            shoulder = true;
    }
    require(centre && shoulder, "partial width transition or minimum width lost");
    auto file = folder.path / "transition.dga";
    p.save(p.active_id(), file);
    auto reopened = Project::open(file);
    require(geometry(*reopened.active().document) == geometry(d), "width keys failed to persist");
    d.undo();
    require(geometry(d) == original, "width profile did not undo");
    auto pinch = [&](double pressure, bool overlap) {
        StrokeOptions s;
        s.tool = Tool::Push;
        s.push.area_px = 8;
        s.push.pinch_level = 17;
        s.push.pressure = true;
        s.push.add_vertex = true;
        Gesture g(p, s, {{260, 148}, 1});
        if (overlap) {
            g.feed({{259, 130}, .1});
            g.feed({{270, 182}, .37});
            g.feed({{260, 178}, .2});
        }
        auto patch = g.append({{260, 178}, pressure});
        require(patch && geometry(d) == original, "pinch preview missing or altered the live graph");
        require(g.finish({{260, 178}, 0}), "pinch did not commit");
        auto after = geometry(d);
        require(after.size() == 5, "pinch changed unrelated lines");
        d.undo();
        require(geometry(d) == original, "pinch undo");
        return after.front();
    };
    auto soft = pinch(.18, false), hard = pinch(1., false);
    require(pinch(1., true) == hard, "pinch accumulated drift or missed a stationary pressure change");
    require(soft != hard, "pinch reach ignored pressure");
    auto displacement = [](const brush::NativeStroke& line) {
        double sum{};
        for (const auto& span : line.spans)
            sum += std::abs(span.y0 / 16. - 148) + std::abs(span.control_y / 16. - 148) + std::abs(span.y1 / 16. - 148);
        return sum;
    };
    require(displacement(hard) > displacement(soft), "pressure reduced affected distance");
    require(hard.spans.front().y0 == 148 * 16 && hard.spans.back().y1 == 148 * 16, "pinch moved fixed endpoints");
}
void adjust() {
    Temporary temp;
    auto p = Project::create(160, 100, 144, 2);
    auto& d = *p.active().document;
    const auto id = p.active_id();
    StrokeOptions s;
    s.pen.width_px = 4;
    s.pen.sampling = false;
    s.pen.pressure = true;
    Gesture g(p, s, {{15, 30}, .4});
    for (int x = 18; x < 130; x += 4)
        g.append({{double(x), 30}, x < 80 ? .4 : .8});
    require(g.finish({{130, 30}, .7}), "pressure line");
    const auto original = geometry(d);
    require(original.size() == 1 &&
                std::ranges::any_of(original.front().spans, [](auto& span) { return !span.width.empty(); }),
            "variable width missing");
    auto file = temp.path / "stroke.png";
    auto out = p.export_png(id, file);
    const auto expected = encode_png(render_retas_image_base(d.data, 32));
    s.tool = Tool::Push;
    s.push.mode = LinePushMode::Translate;
    Gesture push(p, s, {{70, 30}, 1});
    require(push.append({{70, 41}, 1}).has_value() && geometry(d) == original,
            "push preview changed live control points");
    require(push.finish({{70, 45}, 1}), "line push");
    auto moved = geometry(d);
    require(moved.size() == 1 && moved != original && moved[0].spans[0].y0 == original[0].spans[0].y0 + 15 * 16,
            "control point translation");
    out.get();
    require(read_file(file) == expected && d.modified() && d.path.empty(),
            "PNG must retain its own snapshot and leave the native document editable");
    refused([&] { p.export_png(id, file).get(); }, "existing PNG replaced");
    s.tool = Tool::Width;
    s.width.type = 4;
    s.width.const_px = 9;
    s.width.whole_line = 1;
    Gesture width(p, s, {{2, 34}, 1});
    require(width.finish({{150, 67}, 1}), "line width command");
    auto wider = geometry(d);
    require(wider.size() == 1 && wider[0].half_width_bits == std::bit_cast<std::uint32_t>(72.f),
            "constant width did not reach native pixels");
    p.step(1);
    p.step(-1);
    d.undo();
    auto recovered = geometry(d);
    require(recovered.size() == 1 && recovered[0].spans == moved[0].spans &&
                recovered[0].half_width_bits == moved[0].half_width_bits,
            "undo width restores the moved line");
    d.redo();
    auto stable = geometry(d);
    p.save(id, temp.path / "line.dga");
    auto reopened = Project::open(temp.path / "line.dga");
    require(geometry(*reopened.active().document) == stable, "control and width round trip");
    s.tool = Tool::Eraser;
    s.eraser.width_px = 8;
    s.eraser.vector_eraser_type = 1;
    Gesture erase(p, s, {{75, 23}, 1});
    erase.append({{75, 44}, 1});
    require(erase.finish({{75, 61}, 1}), "whole line eraser");
    require(geometry(d).empty(), "whole stroke not erased");
    d.undo();
    require(geometry(d) == stable, "undo restores the complete stroke");
}
void erase_crossing() {
    using namespace retas::brush::csp504;
    Temporary temp;
    auto p = Project::create(160, 100, 144, 2);
    auto& doc = *p.active().document;
    StrokeOptions settings;
    settings.pen.width_px = 2;
    settings.pen.sampling = settings.pen.magnet = settings.pen.pressure = false;
    auto draw = [&](double x, double y, int dx, int dy, int steps) {
        Gesture g(p, settings, {{x, y}, 1});
        for (int k = 1; k < steps; ++k)
            g.append({{x + k * dx, y + k * dy}, 1});
        require(g.finish({{x + steps * dx, y + steps * dy}, 1}), "crossing stroke");
    };
    draw(16, 48, 4, 0, 32);
    draw(48, 16, 0, 4, 16);
    draw(112, 16, 0, 4, 16);
    const auto original = geometry(doc);
    require(original.size() == 3, "crossing fixture");
    settings.tool = Tool::Eraser;
    settings.eraser.width_px = 6;
    for (auto mode : {EraseMode::Covered, EraseMode::ToIntersection, EraseMode::Whole}) {
        settings.eraser.vector_eraser_type = stylos_eraser_type(mode);
        Gesture g(p, settings, {{80, 32}, 1});
        g.append({{80, 48}, 1});
        if (!g.finish({{80, 64}, 1}))
            throw std::runtime_error("eraser missed crossing, mode " +
                                     std::to_string(settings.eraser.vector_eraser_type));
        const auto result = geometry(doc);
        // A peer intersection is projected back onto the source grid.
        // Check which intervals remain without assuming an unrounded seam.
        auto horizontal = [&](int x) {
            for (const auto& line : result)
                for (const auto& s : line.spans)
                    if (s.x0 != s.x1 && std::min(s.x0, s.x1) <= x * 16 && std::max(s.x0, s.x1) >= x * 16)
                        return true;
            return false;
        };
        require(!horizontal(80), "covered center survived erasing");
        require(horizontal(64) == (mode == EraseMode::Covered) && horizontal(96) == (mode == EraseMode::Covered),
                "eraser ignored the two crossings");
        require(horizontal(32) == (mode != EraseMode::Whole) && horizontal(128) == (mode != EraseMode::Whole),
                "eraser changed the wrong side of an intersection");
        require(result.size() == (mode == EraseMode::Whole ? 2 : 4) && result[0] == original[1] &&
                    result[1] == original[2],
                "crossing peers must survive intact");
        const auto file = temp.path / (std::to_string(int(mode)) + ".dga");
        p.save(p.active_id(), file);
        auto reopened = Project::open(file);
        require(geometry(*reopened.active().document) == result, "erased geometry changed on reopen");
        doc.undo();
        // VecDraw appends the restored horizontal stroke after the untouched peers.
        require(geometry(doc) == std::vector{original[1], original[2], original[0]},
                "undo should restore the original spans in replay order");
    }
}
void slide_fill() {
    const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255), black = Pixel::rgba8(0, 0, 0);
    auto p = Project::create(270, 14, 144, 1, false);
    auto& doc = *p.active().document;
    auto& target = doc.data;
    LayerCreateOptions paint;
    paint.family = 0x11000800;
    target.layers = {make_layer(target.base, paint)};
    target.current_layer = 0;
    auto& owner = target.layers[0];
    owner.current_plane = 0;
    auto& line = *owner.planes.at(1).raster;
    for (int y = 0; y < 14; ++y) {
        for (int x : {2, 5, 7, 254, 256, 260, 264})
            line.set_pixel(x, y, black);
        for (int x : {3, 4})
            target.active_plane()->raster->set_pixel(x, y, blue);
    }
    auto px = [&](int x, int y = 6) { return target.active_plane()->raster->pixel(x, y); };
    StrokeOptions s;
    s.tool = Tool::Bucket;
    s.color = 0xffff00000000ffffull;
    {
        Gesture g(p, s, {{2.4, 6.5}, 1});
        auto update = g.append({{263.5, 6.5}, 1});
        require(update && !px(6).a, "held slide fill escaped its working copy");
        g.feed({{6, 6}, 1});
        require(g.finish({{1, 6}, 1}), "slide fill publication");
    }
    require(px(1) == red && px(3) == blue && px(6) == red && px(255) == red && px(262) == red && !px(266).a &&
                !px(2).a && !px(7).a && !px(256).a,
            "missed narrow spans, changed existing color or crossed line");
    doc.undo();
    require(!doc.can_undo() && px(3) == blue && !px(6).a && !px(255).a, "slide undo is not one contact");
    doc.redo();
    require(px(255) == red && px(6) == red, "redo after sliding");
    s.fill_over = true;
    s.fill.active_bucket().fill_separated = 1;
    s.fill.active_bucket().color_margin = 255;
    {
        Gesture g(p, s, {{1, 6}, 1});
        g.feed({{6, 6}, 1});
        require(g.finish({{1, 6}, 1}), "slide erase");
    }
    require(!px(1).a && !px(6).a && px(3) == blue && px(8) == red && px(255) == red,
            "erase must ignore overwrite, separation and margin and must not repaint on return");
    doc.undo();
    s.fill.active_bucket() = {};
    Gesture change(p, s, {{3.2, 6}, 1});
    require(change.finish({{6.5, 6}, 1}) && px(3) == red && px(6) == red && !px(5).a,
            "overwrite skipped a different fill");
    doc.undo();
    doc.undo();
    doc.region_selection = rectangle_selection({3, 0, 254, 8});
    s.fill_over = false;
    Gesture across(p, s, {{-250, 6}, 1});
    require(across.finish({{1000, 6}, 1}) && !px(0).a && px(6) == red && px(255) == red && !px(255, 10).a &&
                !px(258).a && px(3) == blue,
            "clipped release sweep or selection bounds");
    doc.undo();
    doc.region_selection = {};
    s.slide_fill = false;
    Gesture click(p, s, {{6, 6}, 1});
    require(click.finish({{258, 6}, 1}) && px(6) == red && !px(255).a, "single click mode changed multiple regions");
}
void material_bitmaps() {
    for (auto family : {0x12000200u, 0x14002000u}) {
        auto p = Project::create(96, 48, 144, 1);
        auto& doc = *p.active().document;
        auto layer = make_layer(doc.data.base, {});
        layer.family = family;
        layer.common.depth = 1;
        layer.common.x = 3;
        layer.common.y = 2;
        layer.planes = {make_plane(layer, 0x11220001, ascii("Red"), 0xffff00000000ffffull),
                        make_plane(layer, 0x11210001)};
        layer.planes[0].common.flags[2] = 1;
        doc.data.layers = {std::move(layer)};
        doc.data.current_layer = 0;
        auto& data = doc.data;
        auto image = [&]() -> const Raster& { return *data.active_plane()->raster; };
        auto mask = std::make_shared<BinaryMask>(96, 48);
        for (int y = 0; y < 48; ++y)
            for (int x = 12; x < 77; ++x)
                if (x != 38)
                    mask->set(x, y);
        doc.set_region_selection({SelectionLayerState::Mask, {12, 0, 65, 48}, {}, mask});
        auto style = std::make_shared<brush::Style>();
        style->size = 4;
        auto& size = style->control(brush::Channel::Size);
        size.flags = 16;
        size.pressure.points = {{0, 0}, {1, 1}};
        StrokeOptions opts;
        opts.tool = Tool::Ink;
        opts.tablet = true;
        opts.ink_style = style;
        opts.ink_title = "Ink";
        Gesture contact(p, opts, {{6, 18.5}, .25});
        contact.feed({{27, 18.5}, .25});
        contact.feed({{52, 18.5}, 1.});
        auto preview = contact.append({{70, 18.5}, 1.});
        require(preview && preview->area.contains(60, 18) && preview->area.height < 10 && image().tiles.empty(),
                "fine-grid material preview escaped the dirty rectangle or published early");
        require(contact.finish({{92, 18.5}, 1.}), "material brush made no line on the binary grid");
        auto height = [&](int x) {
            int count = 0;
            for (int y = 0; y < image().height; ++y)
                count += image().pixel((x - 3) * 8 + 4, y).a != 0;
            return count;
        };
        require(image().depth == 1 && image().width == 768 && image().resolution == 1152 && height(18) > 0 &&
                    height(18) < height(60) && height(60) >= 28 && height(60) <= 36 && !height(38) && !height(10) &&
                    !height(78) && data.layers[0].planes[1].raster->tiles.empty(),
                "material brush lost the 8x pitch, pressure, mask or active-plane boundary");
        auto stored = decode_cel(encode_cel(data, SavePolicy::LegacyCanonical, false));
        require(stored.layers.front().family == family && stored.active_plane()->raster->same_pixels(image()),
                "material bitmap did not survive DGA storage");
        doc.undo();
        require(!height(60), "fine material undo left ink behind");
        doc.redo();
        require(image().same_pixels(*stored.active_plane()->raster), "fine material redo changed coverage");
        auto erase = std::make_shared<brush::Style>(*style);
        erase->blend = brush::Composite::Erase;
        const auto full_height = height(60);
        std::optional<Raster> single;
        for (bool through : {false, true}) {
            auto soft = std::make_shared<brush::Style>(*erase);
            soft->erase_all = through;
            soft->opacity = .5;
            soft->size = 1.5;
            soft->unit = 2;  // millimetres, measured at the page DPI
            opts.ink_style = soft;
            Gesture pass(p, opts, {{60, 10}, 1.});
            require(pass.finish({{60, 28}, 1.}) && height(60) > 0 && height(60) < full_height && height(18),
                    "material eraser did not preserve partial coverage on a binary line plane");
            if (single)
                require(single->same_pixels(image()), "through erasing changed the tip size or its coverage");
            else
                single = image();
            doc.undo();
            require(height(60) == full_height, "undo did not restore the erased subpixels");
        }
        opts.ink_style = erase;
        Gesture cut(p, opts, {{60, 10}, 1.});
        require(cut.finish({{60, 28}, 1.}) && !height(60) && height(18), "material eraser missed the fine grid");
        auto wide = std::make_shared<brush::Style>(*erase);
        wide->size = 12;
        opts.ink_style = wide;
        Gesture clear(p, opts, {{6, 18.5}, 1.});
        require(clear.finish({{92, 18.5}, 1.}), "material eraser could not clear the entire line");
        auto blank = decode_cel(encode_cel(data, SavePolicy::LegacyCanonical, false));
        require(image().tiles.empty() && blank.active_plane()->raster->same_pixels(image()),
                "erasing a fine-grid line left empty blocks until the next save");
        doc.undo();
        require(height(18) && !height(60), "undoing a full erase lost the partial cut");
        doc.redo();
        require(image().tiles.empty(), "redo restored empty line blocks");
    }
}
void correction_bitmap() {
    auto p = Project::create(80, 48, 144, 1);
    auto& d = *p.active().document;
    auto layer = make_layer(d.data.base, {});
    layer.family = 0x14002000;
    layer.common.depth = 1;
    layer.common.x = 3;
    layer.common.y = 2;
    layer.planes = {make_plane(layer, 0x11220001, ascii("R"), 0xffff00000000ffffull), make_plane(layer, 0x11210001)};
    layer.planes[0].common.flags[2] = 1;
    d.data.layers = {layer};
    d.data.current_layer = 0;
    auto line = [&]() -> const Raster& { return *d.data.active_plane()->raster; };
    auto selected = std::make_shared<BinaryMask>(80, 48);
    for (int y = 0; y < 48; ++y)
        for (int x = 7; x < 65; ++x)
            if (x != 20)
                selected->set(x, y);
    d.set_region_selection({SelectionLayerState::Mask, {7, 0, 58, 48}, {}, selected});
    StrokeOptions options;
    options.tool = Tool::Pen;
    options.pen.width_px = 2;
    options.pen.pressure = options.pen.sampling = false;
    Gesture g(p, options, {{5, 16.5}, 1});
    auto tip = g.append({{60, 16.5}, 1});
    require(tip && tip->area.contains(36, 16) && tip->area.height < 8, "fine-grid damage left the line bounds");
    require(g.finish({{72, 16.5}, 1}), "8x line stayed empty");
    auto hit = [](const Raster& r, int x) { return r.pixel((x - 3) * 8 + 4, 14 * 8 + 4).a != 0; };
    require(line().depth == 1 && line().resolution == 1152 && hit(line(), 10) && hit(line(), 36) && !hit(line(), 6) &&
                !hit(line(), 20) && !hit(line(), 65) && line().tiles.size() >= 2,
            "fine-grid pen did not follow the local origin and selection across tiles");
    auto saved = decode_cel(encode_cel(d.data, SavePolicy::LegacyCanonical, false));
    require(saved.layers.front().family == 0x14002000 && saved.active_plane()->family == 0x11220001 &&
                saved.active_plane()->raster->same_pixels(line()),
            "DGA changed the correction type or samples");
    options.tool = Tool::Eraser;
    options.eraser.width_px = 5;
    options.eraser.pressure_on = false;
    Gesture e(p, options, {{36, 10}, 1});
    require(e.finish({{36, 22}, 1}) && !hit(line(), 36) && hit(line(), 10), "8x eraser used page coordinates");
    d.undo();
    require(hit(line(), 36) && line().same_pixels(*saved.active_plane()->raster), "fine erasure history lost pixels");
    d.undo();
    require(line().tiles.empty(), "fine-grid drawing undo retained ink");
    d.redo();
    require(hit(line(), 36) && d.data.layers.front().planes[1].raster->tiles.empty(), "fine-grid redo hit a sibling");
}
void raster() {
    auto p = Project::create(64, 64, 144, 1, false);
    auto& d = *p.active().document;
    for (auto tool : {Tool::Pencil, Tool::Brush, Tool::Bucket}) {
        StrokeOptions opts;
        opts.tool = tool;
        opts.brush.width_px = 5;
        const auto before = *d.data.active_plane()->raster;
        Gesture g(p, opts, {{8, 8}, 1});
        g.append({{18, 8}, 1});
        g.append({{30, 8}, 1});
        require(before.same_pixels(*d.data.active_plane()->raster), "held raster leaked");
        require(g.finish({{40, 8}, 1}) && d.can_undo(), "raster commit");
        require(!before.same_pixels(*d.data.active_plane()->raster), "raster output missing");
        d.undo();
        require(before.same_pixels(*d.data.active_plane()->raster) && !d.can_undo(), "raster undo");
    }
}
void fixed_trace_ink() {
    auto p = Project::create(200, 100, 144, 1);
    auto& doc = *p.active().document;
    auto& layer = doc.data.layers.at(doc.data.current_layer);
    auto at = std::ranges::find(layer.planes, 0x21220001u, &Plane::family);
    require(at != layer.planes.end(), "no trace plane");
    const auto index = std::size_t(at - layer.planes.begin());
    const auto owner = doc.data.current_layer;
    p.select_plane(owner, index);
    const auto color = doc.data.active_plane()->common.color;
    require(doc.data.active_plane()->common.flags[4], "expected a fixed-colour trace plane");
    for (auto tool : {Tool::Pen, Tool::Ink}) {
        StrokeOptions opt;
        opt.tool = tool;
        opt.ink_style = std::make_shared<brush::Style>();
        opt.ink_title = "test";
        opt.color = 0xffff222233334444ull;
        opt.secondary_color = 0xffff666677778888ull;
        opt.pen.width_px = 4;
        opt.pen.sampling = false;
        const double y = tool == Tool::Pen ? 18. : 52.;
        Gesture g(p, opt, {{10, y}, .7});
        for (int x = 20; x < 173; x += 5)
            g.feed({{double(x), y}, .82});
        require(g.finish({{181, y}, .8}), "trace brush refused");
        auto stored = geometry(doc);
        require(!stored.empty() && std::ranges::all_of(stored, [&](auto& stroke) { return stroke.color == color; }),
                "wrong ink stored in trace geometry");
    }
    auto data = decode_cel(encode_cel(doc.data));
    auto strokes = brush::drawing_strokes(data.layers.at(owner), index);
    require(strokes.size() == 2 && std::ranges::all_of(strokes, [&](auto& line) { return line.color == color; }),
            "fixed plane ink lost on save");
    const auto& attached = doc.data.active_plane()->ink;
    require(attached && !attached->strokes.empty(), "no material record");
    const auto& drawn = *attached->strokes.back();
    require(drawn.color == drawn.secondary && drawn.color.r == std::uint16_t(color) &&
                drawn.color.g == std::uint16_t(color >> 16) && drawn.color.b == std::uint16_t(color >> 32),
            "fixed plane retained a different brush color");
}
void fine_grid_tiles() {
    constexpr int width = 176, height = 87;
    for (auto family : {0x12000200u, 0x14002000u})
        for (auto tool : {Tool::Pen, Tool::Ink, Tool::Eraser}) {
            auto project = Project::create(width, height, 200, 1);
            auto& doc = *project.active().document;
            auto l = make_layer(doc.data.base, {});
            l.family = family;
            l.common.depth = 1;
            l.common.opacity = family == 0x14002000 ? 50 : 100;
            l.common.x = -3;
            l.common.y = 2;
            l.planes = {make_plane(l, 0x11220001, ascii("Red"), 0xffff00000000ffffull), make_plane(l, 0x11210001)};
            l.planes[0].common.flags[2] = 1;
            doc.data.layers = {std::move(l)};
            doc.data.current_layer = 0;
            auto& target = *doc.data.active_plane()->raster;
            require(target.depth == 1 && target.width == width * 8, "fine grid setup");
            StrokeOptions options;
            options.tool = tool;
            options.tablet = true;
            options.pen.sampling = false;
            options.pen.width_px = options.eraser.width_px = 5;
            options.pen.pressure = false;
            auto style = std::make_shared<brush::Style>();
            style->size = 6;
            options.ink_style = style;
            options.ink_title = "Fine grid";
            auto point = [](int i) {
                return VectorBrushStrokeSample{{10. + 6 * i, 38. + 12 * std::sin(.41 * i)}, .83};
            };
            if (tool == Tool::Eraser) {
                auto ink = options;
                ink.tool = Tool::Pen;
                Gesture prior(project, ink, point(0));
                for (int i = 1; i < 24; ++i)
                    prior.feed(point(i));
                require(prior.finish(point(24)), "fine grid eraser setup");
            }
            const auto initial = doc.data;
            auto surface = std::make_shared<StrokeSurface>();
            PreviewOptions display;
            display.retain_edit_buffers = true;
            surface->base = std::make_shared<PreviewScene>(initial, nullptr, nullptr, display);
            Gesture live(project, options, point(0), {}, surface), full(project, options, point(0));
            for (int i = 1; i < 24; ++i) {
                live.feed(point(i));
                full.feed(point(i));
                if (i % 5)
                    continue;
                auto part = live.preview(), reference = full.preview();
                require(part && reference && !part->tiles.empty(), "fine grid must publish incremental preview tiles");
                same_coverage(initial, *part, *reference);
            }
            std::optional<Patch> final;
            require(live.finish(point(24), &final) && final && !final->tiles.empty(), "fine grid commit has no tiles");
            const Rect page{0, 0, width, height};
            same_coverage(initial, *final, Patch{page, PreviewScene(doc.data).render_layers(page).pixels()});
            doc.undo();
            require(doc.data.active_plane()->raster->same_pixels(*initial.active_plane()->raster), "fine grid undo");
        }
}
void raster_tiles() {
    constexpr int w = 564, h = 313;
    for (int variant = 0; variant < 3; ++variant) {
        auto p = Project::create(w, h, 200, 1, false);
        auto& d = *p.active().document;
        d.data.active_plane()->raster->set_pixel(240, 143, Pixel::rgba8(45, 33, 104, 158));
        const auto initial = d.data;
        auto surface = std::make_shared<StrokeSurface>();
        PreviewOptions options;
        options.retain_edit_buffers = true;
        surface->base = std::make_shared<PreviewScene>(d.data, nullptr, nullptr, options);
        StrokeOptions s;
        s.tool = variant ? Tool::Pen : Tool::Pencil;
        s.pencil_px = s.pen.width_px = 9;
        s.color = 0xffff3222ccca1222ull;
        s.pen.sampling = variant == 2;
        s.pen.direct_draw = variant == 1;
        s.pen.pressure = true;
        auto point = [](int n) {
            const double t = n / 100.;
            return VectorBrushStrokeSample{{20. + 520. * (1. - std::abs(2 * t - 1)), 150. + 124 * std::sin(11 * t)},
                                           .58 + .4 * std::cos(14 * t)};
        };
        Gesture live(p, s, point(0), {}, surface), whole(p, s, point(0));
        for (int i = 1; i < 100; ++i) {
            live.feed(point(i));
            whole.feed(point(i));
            if (i % 11)
                continue;
            auto part = live.preview(), full = whole.preview();
            require(part && full && !part->tiles.empty(), "no raster tile preview");
            same_coverage(initial, *part, *full);
        }
        require(!d.can_undo() && initial.active_plane()->raster->same_pixels(*d.data.active_plane()->raster),
                "raster preview leaked");
        std::optional<Patch> final;
        require(live.finish(point(100), &final) && final && !final->tiles.empty(), "no raster commit tiles");
        Rect page{0, 0, w, h};
        same_coverage(initial, *final, Patch{page, PreviewScene(d.data).render_layers(page).pixels()});
        auto saved = *d.data.active_plane()->raster;
        d.undo();
        require(!d.can_undo() && d.data.active_plane()->raster->same_pixels(*initial.active_plane()->raster),
                "raster tile rollback");
        d.redo();
        require(d.data.active_plane()->raster->same_pixels(saved), "raster tile redo");
    }
}
void raster_replay(const fs::path& path) {
    using Clock = std::chrono::steady_clock;
    auto ms = [](auto start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
    for (auto tool : {Tool::Pencil, Tool::Pen})
        for (bool smooth : {false, true}) {
            if (tool == Tool::Pencil && smooth)
                continue;
            auto p = Project::open(path);
            auto& d = p.active().document->data;
            auto* plane = d.active_plane();
            if (!plane || !plane->raster || !d.layers.at(d.current_layer).common.flags[1])
                throw std::runtime_error("choose a visible raster drawing for the replay");
            const auto w = d.base.width(), h = d.base.height();
            constexpr int count = 168;
            auto packet = [&](int n) {
                const auto t = n / double(count);
                return VectorBrushStrokeSample{{w * (.18 + .62 * t), h * (.5 + .18 * std::sin(9 * t))},
                                               .54 + .4 * std::sin(12 * t)};
            };
            StrokeOptions opts;
            opts.tool = tool;
            opts.color = 0xffff33332222bbbbull;
            opts.pencil_px = opts.pen.width_px = 5;
            opts.physical_width = false;
            opts.pen.sampling = smooth;
            opts.pen.direct_draw = !smooth;
            opts.pen.pressure = true;
            auto surface = std::make_shared<StrokeSurface>();
            PreviewOptions display;
            display.retain_edit_buffers = true;
            display.drawing_vector_antialias = true;
            surface->base = std::make_shared<PreviewScene>(d, nullptr, nullptr, display);
            auto start = Clock::now();
            Gesture stroke(p, opts, packet(0), {}, surface);
            const auto begin = ms(start);
            double edit = 0, live = 0;
            std::vector<double> latency;
            std::size_t pixels = 0;
            std::map<TileCoord, std::shared_ptr<const TilePatch>> displayed;
            for (int n = 1; n < count; ++n) {
                start = Clock::now();
                stroke.feed(packet(n));
                edit += ms(start);
                auto painted = Clock::now();
                if (n % 2 == 0)
                    if (auto patch = stroke.preview()) {
                        pixels += patch->pixels.size();
                        for (auto& [coord, tile] : patch->tiles) {
                            if (displayed[coord] != tile)
                                pixels += tile->pixels.size();
                            displayed[coord] = tile;
                        }
                    }
                live += ms(painted);
                latency.push_back(ms(start));
            }
            start = Clock::now();
            std::optional<Patch> final;
            require(stroke.finish(packet(count), &final), "raster replay did not commit");
            const double end = ms(start);
            std::sort(latency.begin(), latency.end());
            std::cout << (tool == Tool::Pencil ? "pencil"
                          : smooth             ? "sampled pen"
                                               : "direct pen")
                      << " " << w << "x" << h << " layers=" << d.layers.size() << " begin=" << begin << " feed=" << edit
                      << " preview=" << live << " p95=" << latency[latency.size() * 95 / 100]
                      << " max=" << latency.back() << " up=" << end << " ms pixels=" << pixels << std::endl;
        }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--raster-replay") {
            raster_replay(fs::path(argv[2]));
            return 0;
        }
        vector();
        slide_fill();
        correction_bitmap();
        material_bitmaps();
        raster();
        raster_tiles();
        fine_grid_tiles();
        fixed_trace_ink();
        adjust();
        correction_ranges();
        pressure_response();
        joined_pressure();
        fitted_joins();
        cross_plane_joins();
        point_edits();
        sweep_math();
        material_batches();
        tangent_crossings();
        indexed_tools();
        replace_material();
        wet_dependencies();
        correction_paper_and_ink();
        reconnect_material();
        reverse_material_ends();
        indexed_material();
        switch_drawing_layers();
        queued_lines();
        tablet_turns();
        continuous_ink();
        stabilized_tip();
        presentation_rate();
        tablet_callbacks();
        erase_crossing();
        std::cout << "Vector pen, eraser, brush, pencil, bucket and cancellation passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
