#include "retas/stylos_pen.hpp"
#include "retas/line_volume.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/vector_magnet.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/pressure_setting.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "vector_joint_line_fixture.hpp"
#include "../src/tools/vector/stylos_pen_magnet.hpp"
#include "../src/tools/vector/vector_brush_stroke.hpp"
#include "../src/vector/edit/vector_joint_line.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/tools/vector/vector_eraser_stroke.hpp"
#include "retas/preview.hpp"
#include "retas/stylos_pixel.hpp"
#include <bit>
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace retas;
namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
DocumentData join_drawing() {
    auto graph = joint_oracle::cases.at(1).source;
    graph.vertices[1].x = 192;
    graph.vertices[2].x = graph.vertices[3].x = 208;
    graph.vertices[2].y = 64;
    graph.vertices[3].y = 192;
    graph.subs[0].x = 96;
    graph.subs[1].x = 208;
    graph.subs[1].y = 128;
    graph.models[0].center = {0, 128, 193, 129};
    graph.models[0].stroke = graph.lines[0].bounds = {-16, 112, 209, 145};
    graph.models[1].center = {208, 64, 209, 193};
    graph.models[1].stroke = graph.lines[1].bounds = {192, 48, 225, 209};
    auto data = decode_cel(joint_oracle::fixture(graph, 32));
    data.dga = true;
    auto& owner = data.layers[0];
    owner.current_plane = 0;
    owner.planes[0].common.flags[2] = 0;
    owner.planes[1].common.flags[2] = 1;
    return data;
}
void retained_drawing_carrier() {
    auto d = make_document(100, 80, 32, 144);
    d.dga = true;
    d.layers.clear();
    const auto add = [&](int w, int h, double dpi, int x, int y) {
        auto l = make_stylos_vector_drawing_layer(d.base, default_application_preferences());
        l.common.width = w;
        l.common.height = h;
        l.common.resolution = dpi;
        l.common.x = x;
        l.common.y = y;
        for (auto& p : l.planes)
            p.common.resolution = dpi * 16;
        l.planes.at(l.current_plane).common.flags[2] = 1;
        d.layers.push_back(std::move(l));
    };
    add(160, 70, 72, -9, 7);
    add(80, 130, 288, 11, -9);
    d.current_layer = 0;
    Document doc(d);
    const std::array<VectorBrushStrokeSample, 4> line{{{{10, 21}, 1}, {{16, 21}, 1}, {{24, 21}, 1}, {{32, 21}, 1}}};
    const auto carrier = [&](int w, int h, int x, int y, int depth) {
        const auto& attached = doc.attached_temporary_layers();
        check(attached && attached->vector && attached->raster, "document retains its two temporary layers");
        const auto& l = *attached->vector;
        const auto& c = l.common;
        check(c.width == w && c.height == h && c.x == x && c.y == y && c.resolution == 144 && c.depth == depth,
              "drawing Temp keeps its grown axes and maps the active layer origin");
        check(!c.flags[1] && decode_vector_line_archive(l).lines.empty() && l.planes.back().raster->tiles.empty(),
              "flushing a stroke clears temporary geometry and detail ink");
        check(l.planes.back().raster->width == w * 8 && l.planes.back().raster->height == h * 8,
              "temporary DetailLine follows both expanded axes");
        check(attached->raster->common.width == 100 && attached->raster->common.height == 80,
              "separate TempRaster retains page dimensions");
    };
    VectorBrushStrokeView view;
    view.temp_byte_mask = true;
    check(execute_stylos_pen(doc, {}, 0xffff00000000ffffull, line, view), "first layer publishes a pen stroke");
    carrier(160, 80, -18, 14, 8);
    doc.data.current_layer = 1;
    const auto width = execute_stylos_line_volume(doc, {}, false, {1, 1, 3, 3});
    check(width.handled && !width.history_recorded, "empty width gesture resizes only its attachment");
    carrier(160, 130, 5, -4, 1);
    doc.data.current_layer = 0;
    check(execute_stylos_line_smooth(doc, {}, {90, 60, 1, 1}).handled, "return to the first layer through Smooth");
    carrier(160, 130, -18, 14, 1);
    const auto saved = encode_cel(doc.data);
    Document reopened(decode_cel(saved));
    check(!reopened.attached_temporary_layers() && encode_cel(reopened.data) == saved,
          "reopening the DGA starts with fresh gesture storage");
}
void drag_dispatch_pressure() {
    using vector_brush_detail::StrokeAverage;
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        StrokeAverage mean(platform);
        for (int x : {10, 12, 15})
            mean.add({x * 16, 160}, .5f);
        auto [point, pressure] = mean.add({18 * 16, 160}, float(stylos_drag_pressure(0)));
        check(point.x == 220 && point.y == 160 && std::bit_cast<std::uint32_t>(pressure) == 0x3ec08000,
              "ordinary zero-pressure drag is lifted before coordinate and pressure averaging");
        check(stylos_drag_pressure(.001) == .001, "a small positive drag pressure is preserved");
    }
}
void magnetic_pen() {
    const auto data = join_drawing();
    const auto& owner = data.layers[0];
    using vector_brush_detail::PenMagnet;
    std::uint64_t work{};
    vector_probe_detail::Budget budget{work, {}};
    vector_brush_detail::LineMagnet line_lookup(owner, 2);
    for (auto point : {VectorFaceVertex{164, 144}, VectorFaceVertex{208, 64}, VectorFaceVertex{180, 136},
                       VectorFaceVertex{520, 545}})
        check(line_lookup.find(point) == vector_magnet(owner, point, 2),
              "cached primitive magnet matches endpoint-first queries including a miss");
    PenMagnet magnet(owner, true, 36);
    check(magnet.press({164, 144}, budget) == VectorFaceVertex{164, 128},
          "down chooses the nearest body at full radius");
    check(magnet.move({208, 64}, false, budget) == VectorFaceVertex{208, 64}, "locked miss retains the input position");
    check(magnet.move({185, 132}, true, budget) == VectorFaceVertex{185, 132}, "Shift temporarily disables the preset");
    check(magnet.move({185, 132}, false, budget) == VectorFaceVertex{185, 128},
          "miss and Shift preserve the first stroke lock");
    PenMagnet acquire(owner, false, 36);
    check(acquire.press({160, 133}, budget) == VectorFaceVertex{160, 133}, "press uses the stored magnet setting");
    check(acquire.move({160, 132}, true, budget) == VectorFaceVertex{160, 132},
          "unlocked move searches endpoints only");
    check(acquire.move({192, 137}, true, budget) == VectorFaceVertex{192, 137},
          "endpoint search excludes exactly a quarter radius");
    check(acquire.move({192, 136}, true, budget) == VectorFaceVertex{192, 128},
          "Shift can acquire an endpoint from a disabled preset");
    check(acquire.move({144, 155}, true, budget) == VectorFaceVertex{144, 128},
          "acquired endpoint locks its entire curve at full radius");

    {
        auto parallel = joint_oracle::cases.at(1).source;
        for (auto& v : parallel.vertices) {
            v.x = v.id % 2 ? 256 : 0;
            v.y = v.id < 2 ? 16 : 64;
        }
        for (auto& sub : parallel.subs) {
            sub.x = 128;
            sub.y = sub.id ? 64 : 16;
        }
        for (int i = 0; i < 2; ++i) {
            const int y = i ? 64 : 16;
            parallel.models[i].center = {0, y, 257, y + 1};
            parallel.lines[i].bounds = parallel.models[i].stroke = {-16, y - 16, 273, y + 17};
        }
        auto parallel_data = decode_cel(joint_oracle::fixture(parallel, 32));
        PenMagnet tie(parallel_data.layers[0], true, 24);
        check(tie.press({96, 40}, budget) == VectorFaceVertex{96, 64},
              "equal-radius body hits prefer the later visible plane");
        parallel_data.layers[0].planes[1].common.flags[1] = 0;
        PenMagnet hidden(parallel_data.layers[0], true, 24);
        check(hidden.press({96, 40}, budget) == VectorFaceVertex{96, 16},
              "hidden plane cannot shadow an earlier magnetic hit");
    }
    PenMagnet input_magnet(owner, true, 36);
    vector_brush_detail::BrushInput input(owner, {{8, 8}, 1}, {}, true, false, budget, &input_magnet);
    std::vector<vector_mask_detail::StrokeSample> begin;
    input.move({{10.5, 9}, 1}, begin, budget);
    check(begin.size() == 1 && begin[0].mode == 1 && begin[0].point == VectorFaceVertex{168, 128} &&
              begin[0].pressure == 1.f / 256,
          "first Move can become Begin when snapping changes its primed position");

    PenMagnet click(owner, true, 36);
    const std::array<VectorBrushStrokeSample, 2> same_client{{{{6, 9}, .75}, {{6, 9}, 1, true}}};
    const auto stopped = vector_brush_detail::accepted_packets(owner, same_client, {}, budget, true, false, &click);
    check(stopped.size() == 2 && stopped[0].point == VectorFaceVertex{96, 128} &&
              stopped[1].point == VectorFaceVertex{96, 144} && stopped[0].pressure == 0 && stopped[1].pressure == 0,
          "release compares against the snapped Down before click nudging");

    BinaryMask mask(64, 64);
    mask.set(12, 8);
    mask.set(13, 8);
    const auto scope = vector_probe_detail::Scope::masked(mask, 16, {}, Rect{10, 7, 6, 3}, budget);
    auto joined = data;
    vector_joint_detail::PenJoin request{36, 0, 0, {}};
    auto result = vector_joint_detail::apply(joined, {}, false, {}, nullptr, {}, {}, LineEditCaller::Tool, {}, &scope,
                                             0, &request);
    const auto graph = decode_vector_line_archive(joined.layers[0]);
    check(result.storage_changed && request.raw.left < request.raw.right && graph.vertices[1].value.x == 208,
          "automatic join extends the unmarked active line by a fractional-pixel gap");
    check(graph.subcurves.size() == 2 && joined.layers[0].planes[1].specific == owner.planes[1].specific,
          "a peer on another plane keeps its interior subcurve");
    {
        auto farther = data;
        auto& l = farther.layers.front();
        auto a = decode_vector_line_archive(l);
        a.vertices[2].value.x = a.vertices[3].value.x = 226;
        a.subcurves[1].value.control_x = 226;
        for (int i : {0, 2, 4, 6})
            a.models[1].value.scalars[i] += 18;
        a.lines[1].value.archived_bounds.left += 18;
        a.lines[1].value.archived_bounds.right += 18;
        l.specific = encode_vector_line_archive(a);
        for (auto [gap, peer_in_mask] : {std::pair{36, true}, std::pair{32, true}, std::pair{36, false}}) {
            auto candidate = farther;
            BinaryMask bits(64, 64);
            bits.set(12, 8);
            if (peer_in_mask)
                bits.set(14, 8);
            const auto region = vector_probe_detail::Scope::masked(bits, 16, {}, Rect{10, 7, 6, 3}, budget);
            vector_joint_detail::PenJoin config{gap, 0, 0, {}};
            vector_joint_detail::apply(candidate, {}, false, {}, nullptr, {}, {}, LineEditCaller::Tool, {}, &region, 0,
                                       &config);
            const auto output = decode_vector_line_archive(candidate.layers[0]);
            check(output.vertices[1].value.x == (gap == 36 && peer_in_mask ? 226 : 192) && output.subcurves.size() == 2,
                  "fractional raw gap and both endpoint mask bits govern the cross-plane connection");
        }
    }
    for (bool bytes : {false, true}) {
        Document doc(data);
        doc.region_selection = rectangle_selection({45, 45, 4, 4});
        StylosPenSettings pen;
        pen.sampling = false;
        pen.width_px = 7;
        VectorBrushStrokeView view;
        view.temp_byte_mask = bytes;
        const std::array<VectorBrushStrokeSample, 2> sweep{{{{11, 8}, 1}, {{13, 8}, 1, true}}};
        check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, sweep, view),
              "Shift at release invokes auto-join even when selection rejects the ink");
        const auto after = decode_vector_line_archive(doc.data.layers[0]);
        check(after.lines.size() == 2 && after.vertices[1].value.x == 208 && after.subcurves.size() == 2 &&
                  doc.can_undo(),
              "automatic-only edit binds the joined neighbor in the pen history");
        doc.undo();
        check(decode_vector_line_archive(doc.data.layers[0]).vertices[1].value.x == 192,
              "undo restores the old endpoint when selection excluded the new ink");
    }
    {
        auto with_sibling = data;
        with_sibling.layers.push_back(make_document(64, 64, 32, 144).layers.front());
        Document doc(std::move(with_sibling));
        doc.region_selection = rectangle_selection({45, 45, 4, 4});
        const auto original = doc.data.layers.front().specific;
        StylosPenSettings pen;
        pen.sampling = false;
        pen.width_px = 7;
        const std::array<VectorBrushStrokeSample, 2> sweep{{{{11, 8}, 1}, {{13, 8}, 1, true}}};
        bool invalidated = false;
        try {
            execute_stylos_pen(doc, pen, 0xffff000000000000ull, sweep, {}, {}, [&](const DocumentData&) {
                doc.data.layers[1].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(75, 29, 100));
            });
        } catch (const std::logic_error&) {
            invalidated = true;
        }
        check(invalidated && doc.data.layers[0].specific == original && !doc.can_undo() &&
                  doc.data.layers[1].planes[0].raster->pixel(0, 0) == Pixel::rgba8(75, 29, 100),
              "a reentrant sibling change survives an invalidated joined pen release");
    }
}
void unordered_automatic_join() {
    // The physical pool order is independent of the child occurrence order.
    // A narrow mask must be usable on an existing drawing with sparse IDs.
    auto large = joint_oracle::cases.front().source;
    large.vertices.clear();
    large.subs.clear();
    large.models.clear();
    large.lines.clear();
    large.planes = {joint_oracle::Plane{}};
    constexpr int count = 4100;
    for (int i = count - 1; i >= 0; --i) {
        const int id = 2 * i, v = 4 * i;
        large.vertices.push_back({v, 32, 128, {id}, {}});
        large.vertices.push_back({v + 1, 64, 128, {id}, {}});
        large.subs.push_back({id, v, v + 1, 48, 128, id, {}, {}});
        large.models.push_back({id, {id}, id, 3, {32, 128, 65, 129}, {24, 120, 73, 137}, {}});
        large.lines.push_back(
            {id, {{id, 1}}, std::bit_cast<unsigned>(8.f), 0xffff000000000000ull, {24, 120, 73, 137}, {}});
        large.planes[0].vertices.insert(large.planes[0].vertices.end(), {v, v + 1});
        large.planes[0].models.push_back(id);
    }
    for (int i = 0; i < count; ++i)
        large.planes[0].lines.push_back(2 * i);
    large.high_water = {4 * count - 3, -1, 2 * count - 2, 2 * count - 2, -1, 2 * count - 2};
    auto doc = decode_cel(joint_oracle::fixture(large, 32));
    BinaryMask bits(64, 64);
    bits.set(52, 52);
    std::uint64_t work{};
    const auto scope = vector_probe_detail::Scope::masked(bits, 16, {}, Rect{50, 50, 5, 5}, {work, {}});
    vector_joint_detail::PenJoin config{36, 0, work, {}};
    const auto before = doc.layers[0].specific;
    const auto result =
        vector_joint_detail::apply(doc, {}, false, {}, nullptr, {}, {}, LineEditCaller::Tool, {}, &scope, 0, &config);
    check(!result.performed && doc.layers[0].specific == before,
          "disjoint automatic join preserves a large unordered drawing");
}
void automatic_join_history() {
    auto data = make_document(64, 64, 32, 144);
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    data.dga = true;
    Document seed(data);
    StylosPenSettings pen;
    pen.sampling = false;
    const std::array<VectorBrushStrokeSample, 2> existing{{{{0, 8}, 1}, {{16, 8}, 1}}};
    constexpr auto old_color = 0xffff00000000ffffull;
    check(execute_stylos_pen(seed, pen, old_color, existing), "existing overlap line");
    const auto source_extent = decode_vector_line_archive(seed.data.layers[0]).lines.front().value.archived_bounds;
    Document doc(seed.data);
    const std::array<VectorBrushStrokeSample, 2> extension{{{{8, 8}, 1}, {{32, 8}, 1, true}}};
    check(execute_stylos_pen(doc, pen, 0xffffffff00000000ull, extension),
          "magnetic release publishes the overlap result");
    const auto joined = decode_vector_line_archive(doc.data.layers[0]);
    check(joined.lines.size() == 1 && joined.lines.front().value.color == old_color,
          "the earlier line owns the merged material");
    const auto extent = joined.lines.front().value.archived_bounds;
    check(extent.left < 0 && extent.right > 512, "joined line spans both strokes");
    doc.undo();
    const auto undone = decode_vector_line_archive(doc.data.layers[0]);
    check(!doc.can_undo() && undone.lines.size() == 1 && undone.lines[0].value.archived_bounds == source_extent,
          "undo restores the complete old line across the joined stroke window");
    doc.redo();
    const auto redone = decode_vector_line_archive(doc.data.layers[0]);
    check(redone.lines.size() == 1 && redone.lines[0].value.archived_bounds == extent,
          "redo restores the full merged geometry with one history item");
}
void pen_history_groups() {
    auto data = make_document(64, 64, 32, 144);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    Document doc(data);
    doc.set_history_limit(2);
    StylosPenSettings pen;
    pen.sampling = false;
    pen.width_px = 2;
    const auto stroke = [&](int y, StylosPenHistoryGroup* group) {
        const std::array<VectorBrushStrokeSample, 5> pts{{{{4., double(y)}, 1},
                                                          {{4., double(y)}, 1},
                                                          {{12., double(y)}, 1},
                                                          {{20., double(y)}, 1},
                                                          {{24., double(y)}, 1}}};
        check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, pts, {}, {}, {}, group), "grouped stroke publishes");
    };
    const auto count = [&] { return vector_line_plane_references(*doc.data.active_plane()).size(); };
    stroke(5, nullptr);
    StylosPenHistoryGroup group;
    stroke(12, &group);
    stroke(20, &group);
    doc.undo();
    check(count() == 1 && doc.can_undo(), "rebinding a pen group keeps the previous undo entry at the history limit");
    doc.undo();
    check(count() == 0 && !doc.can_undo(), "earlier independent pen remains undoable");
    doc.redo();
    doc.redo();
    check(count() == 3, "group redo returns both strokes");
    stroke(28, &group);
    doc.undo();
    check(count() == 3, "reusing a group after replay starts a fresh item");
}
void held_pen() {
    auto doc = make_document(64, 64, 32, 144);
    doc.layers = {make_stylos_vector_drawing_layer(doc.base, default_application_preferences())};
    auto& owner = doc.layers.front();
    const std::array<vector_mask_detail::StrokeSample, 5> raw{
        {{{160, 128}, 1, 0, 1}, {{192, 132}, 1}, {{224, 128}, 1}, {{256, 132}, 1}, {{288, 128}, 1}}};
    vector_eraser_stroke_detail::TemporaryStrokeStream stream(owner, 40, false, {1, 72, 0, 0}, {}, {}, true, false);
    for (const auto& q : raw)
        stream.append(q);
    const auto& temp = stream.snapshot();
    const auto& graph = temp.graph;
    const auto shape = [&](int lc, std::size_t span) {
        const auto& members = graph.lines.at(lc).value.members;
        const auto& model =
            std::ranges::find(graph.models, members.front().model, &VectorPoolRecord<VectorModelCurve>::index)->value;
        const auto& sub =
            std::ranges::find(graph.subcurves, model.subcurves.at(span), &VectorPoolRecord<VectorSubcurve>::index)
                ->value;
        const auto& first =
            std::ranges::find(graph.vertices, sub.vertex_a, &VectorPoolRecord<VectorVertex>::index)->value;
        const auto& last =
            std::ranges::find(graph.vertices, sub.vertex_b, &VectorPoolRecord<VectorVertex>::index)->value;
        return std::array{first.x, first.y, sub.control_x, sub.control_y, last.x, last.y};
    };
    check(graph.lines.size() == 3 && graph.subcurves.size() == 4, "live midpoint leaves main, short and two raw spans");
    check(shape(0, 0) == std::array{160, 128, 192, 132, 208, 130}, "main ends at the fitted midpoint");
    check(shape(1, 0) == std::array{208, 130, 216, 129, 224, 128}, "short preview bridges midpoint to selected input");
    check(shape(2, 0) == std::array{224, 128, 240, 130, 256, 132} &&
              shape(2, 1) == std::array{256, 132, 272, 130, 288, 128},
          "raw preview prunes through the advanced anchor");

    for (bool fitted : {false, true}) {
        std::vector<vector_mask_detail::StrokeSample> long_move{{{160, 128}, 1, 0, 1}};
        for (int i = 1; i <= (fitted ? 68 : 65); ++i)
            long_move.push_back({{160 + (fitted ? 32 : 16) * i, 128 + (fitted ? 4 * (i % 2) : 0)}, 1});
        vector_eraser_stroke_detail::TemporaryStrokeStream long_stream(owner, 40, false, {1, 72, 0, 0}, {}, {}, true,
                                                                       false);
        for (const auto& q : long_move)
            long_stream.append(q);
        const auto& t = long_stream.snapshot();
        const auto model = t.graph.lines.at(fitted ? 0 : 2).value.members.at(0).model;
        const auto stored = decode_vector_line_archive(t.owner);
        check(std::ranges::find(stored.models, model, &VectorPoolRecord<VectorModelCurve>::index)
                      ->value.subcurves.size() == 65,
              "the 65th held subcurve appends to the same model");
    }
    StylosPenSettings pen;
    pen.sampling = false;
    pen.in_on = true;
    pen.in_px = 4;
    const std::array<VectorBrushStrokeSample, 4> samples{{{{6, 8}, 1}, {{8, 8}, 1}, {{10, 8}, 1}, {{12, 8}, 1}}};
    for (auto byte : {false, true})
        for (auto aa : {false, true}) {
            StylosStrokePreview preview(owner, doc.base, pen, {}, samples.front(), byte, aa, false);
            check(!preview.move(samples[1]) && !preview.move(samples[2]),
                  "press and first accepted point have no drawable span");
            auto updated = preview.move(samples[3]);
            check(updated.has_value(), "second accepted sample renders pending raw geometry");
            auto mask = std::move(*updated);
            check(mask.depth == (byte ? 8 : 1) && mask.pixel(11, 8).a > 0,
                  "raw preview remains visible during inlet delay");
            check(mask.pixel(5, 8).a == 0, "input priming leaves no mark at pointer-down");
            PreviewOptions options;
            options.temporary_drawing_owner = owner.common.runtime_identity;
            PreviewScene scene(doc, nullptr, {}, options);
            std::array<std::uint64_t, 2> costs{};
            DrawingPreviewMask overlay{std::make_shared<const Raster>(std::move(mask)),
                                       owner.common.runtime_identity,
                                       0x000000000000ffff,
                                       0,
                                       0,
                                       true};
            const auto pixels = scene.render_layers({0, 0, 32, 20}, costs, &overlay);
            check(pixels.pixel(11, 8) == PreviewPixel{255, 0, 0, 255}, "fixed red ignores the material alpha");
            check(scene.render_layers({11, 8, 1, 1}).pixel(11, 8).a == 0,
                  "overlay is excluded from the immutable artwork cache");
        }
    {
        // Make one opaque blue line, keep it visible above the active child.
        StylosPenSettings horizontal;
        horizontal.sampling = false;
        const std::array<VectorBrushStrokeSample, 2> line{{{{8, 8}, 1}, {{24, 8}, 1}}};
        Document layered(doc);
        check(execute_stylos_pen(layered, horizontal, 0xffff000000000000, line), "stacking fixture pen stroke");
        auto& l = layered.data.layers.front();
        l.planes.back().common.color = 0xffffffff00000000ull;
        PreviewOptions options;
        options.temporary_drawing_owner = l.common.runtime_identity;
        const auto render = [&](int active, int opacity) {
            l.current_plane = active;
            l.common.opacity = opacity;
            PreviewScene scene(layered.data, nullptr, {}, options);
            auto backing = std::make_shared<Raster>(64, 64, 8, 144);
            backing->tiles[{0, 0}] = std::make_shared<Bytes>(65536, 0);
            (*backing->tiles.begin()->second)[8 * 256 + 16] = 128;
            DrawingPreviewMask mask{backing, l.common.runtime_identity, 0xffff00000000ffff, 0, 0, true};
            std::array<std::uint64_t, 2> costs{};
            return scene.render_layers({16, 8, 1, 1}, costs, &mask).pixel(16, 8);
        };
        check(render(2, 100) == PreviewPixel{0, 0, 255, 255}, "higher blue sibling occludes held red pen");
        check(render(3, 100) == PreviewPixel{129, 2, 128, 255}, "held red pen sits above the active blue line");
        check(render(3, 50) == PreviewPixel{193, 130, 192, 128},
              "opacity applies once to the entire temporary drawing group");
    }
    {
        EraserSettings erase;
        erase.width_px = 20;
        erase.pattern_raw = 0;
        StylosStrokePreview preview(owner, doc.base, erase, {}, {{8, 8}, 1});
        for (int i = 0; i < 4; ++i)
            check(!preview.move({{9, 8}, 1}), "duplicate raw moves advance the mean before selection");
        const auto mask = preview.move({{9, 8}, 1});
        check(mask && mask->depth == 1 && mask->pixel(8, 8).a,
              "fifth identical eraser move produces the first raw span");
        check(stylos_eraser_preview_color(doc, false, 0) == 0xffffffffffffffffull,
              "white eraser on a drawing without background");
        Layer background;
        background.family = 0x14002000u;
        background.common.flags[1] = 1;
        background.common.color = 0xffff777788889999ull;
        doc.layers.push_back(background);
        check(stylos_eraser_preview_color(doc, false, 0) == background.common.color,
              "eraser uses the visible background owner color");
        check(stylos_eraser_preview_color(doc, true, 0xffffccccbbbbaaaaull) == 0xffffccccbbbbaaaaull,
              "transparent view uses TransColor");
        doc.active_plane()->common.opacity_mode = 4;
        check(stylos_eraser_preview_color(doc, true, 0xffffccccbbbbaaaaull) == 0,
              "active mode four overrides the transparency swatch");
    }
    const PreviewPixel dirty{224, 224, 224, 128}, black{0, 0, 0, 0};
    check(stylos260::fixed_mask_behind(dirty, black, 255, 8, 255) == PreviewPixel{97, 97, 97, 255},
          "opaque temporary mask over partial foreground");
    check(stylos260::fixed_mask_behind(PreviewPixel{}, PreviewPixel{255, 0, 0, 0}, 128, 8, 127) ==
              PreviewPixel{255, 192, 192, 65},
          "byte coverage combines with 50 percent density before the shift-based blend");
}
void large_drawing_primitives() {
    auto data = make_document(64, 64, 32, 144);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    auto& owner = data.layers.front();
    auto archive = decode_vector_line_archive(owner);
    for (int i = 0; i < 4100; ++i)
        archive.scales.push_back({2 * i, {0x3f800000u, 0}, {}});
    archive.high_water[1] = 8198;
    owner.specific = encode_vector_line_archive(archive);
    for (int kind = 0; kind < 3; ++kind) {
        Document d(data);
        if (kind < 2) {
            LineCurveToolSession tool(d, kind ? VectorLineCurveKind::Quadratic : VectorLineCurveKind::Line, {},
                                      0xffff00000000ffffull, false);
            check(tool.begin_raw({24, 24}).accepted, "large drawing accepts the initial point");
            auto r = tool.release_endpoint_raw({160, 96});
            if (kind)
                r = tool.commit_control_raw({88, 170});
            check(r.performed, "large drawing supports Line and Curve publication");
        } else {
            PolylineToolSettings settings;
            settings.create_line = 1;
            settings.create_fill = 0;
            PolylineToolSession tool(d, settings, false);
            for (auto pt : {PolylineRawPoint{24, 24}, PolylineRawPoint{104, 160}, PolylineRawPoint{160, 96}})
                check(tool.append_raw_point(pt).error.empty(), "large drawing accepts polyline nodes");
            check(tool.finish().performed, "large polyline stores its direct line before binding history");
        }
        const auto post = decode_cel(encode_cel(d.data));
        check(decode_vector_line_archive(post.layers.front()).lines.size() == 1,
              "primitive reopens as one native line");
        d.undo();
        check(decode_vector_line_archive(d.data.layers.front()).lines.empty(), "undo removes the primitive");
        d.redo();
        check(decode_vector_line_archive(d.data.layers.front()).lines.size() == 1, "redo restores the primitive");
    }
}
void large_pool_history() {
    auto data = make_document(64, 64, 32, 144);
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    auto& owner = data.layers.front();
    auto archive = decode_vector_line_archive(owner);
    // The native pools separately fit 100,000 entries while their sum exceeds it.
    constexpr int count = 95000;
    constexpr int cross_count = 5001;
    for (int i = 0; i < cross_count; ++i) {
        VectorCrosspoint cross;
        cross.words[13] = unsigned(i + 17);
        archive.crosspoints.push_back({i, cross, {}});
    }
    archive.high_water[4] = cross_count - 1;
    for (int i = count; i > 0; --i)
        archive.scales.push_back({2 * i, {std::bit_cast<unsigned>(float(i)), 0}, {}});
    archive.high_water[1] = 2 * count;
    owner.specific = encode_vector_line_archive(archive);
    Document doc(std::move(data));
    const std::array<VectorBrushStrokeSample, 2> samples{{{{2, 2}, 1}, {{8, 3}, 1}}};
    check(execute_stylos_pen(doc, {}, 0xffff00000000ffffull, samples), "cannot append above 4096 existing records");
    doc.undo();
    const auto empty = decode_vector_line_archive(doc.data.layers.front());
    check(empty.lines.empty() && empty.scales.size() == count && empty.crosspoints.size() == cross_count,
          "Undo lost unrelated pool records");
    doc.redo();
    const auto restored = decode_vector_line_archive(doc.data.layers.front());
    check(restored.lines.size() == 1 && restored.scales.size() == count && restored.crosspoints.size() == cross_count,
          "Redo lost unrelated pool records");
    for (const auto& r : restored.crosspoints)
        check(r.value.words[13] == unsigned(r.index + 17), "replay changed an unrelated crosspoint");
    for (const auto& r : restored.scales)
        check(r.value.scale_bits == std::bit_cast<unsigned>(float(r.index / 2)),
              "replay used record order instead of sparse ID");
}
void taper_cases() {
    for (bool both : {false, true}) {
        auto data = make_document(64, 64, 32, 144);
        data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
        Document doc(std::move(data));
        StylosPenSettings settings;
        settings.sampling = false;
        settings.in_on = true;
        settings.in_px = both ? 8 : 4;
        settings.out_on = both;
        settings.out_px = 8;
        const std::vector<int> xs =
            both ? std::vector<int>{8, 9, 10, 12, 14, 17, 19, 21, 23} : std::vector<int>{8, 9, 10, 12, 14, 22};
        std::vector<VectorBrushStrokeSample> path;
        for (auto x : xs)
            path.push_back({{double(x), 8}, 1});
        check(execute_stylos_pen(doc, settings, 0xffff000000000000ull, path), "taper did not publish");
        const auto graph = decode_vector_line_archive(doc.data.layers[0]);
        check(graph.subcurves.size() == 1 && graph.models.size() == 1 && !(graph.models[0].value.flags & 2),
              "taper must generate a variable-width model without tablet pressure");
        const auto& scale_ids = graph.subcurves[0].value.scales;
        const auto knot = [&](std::size_t i) -> const VectorLineScale& {
            const auto found =
                std::ranges::find(graph.scales, scale_ids.at(i), &VectorPoolRecord<VectorLineScale>::index);
            if (found == graph.scales.end())
                throw std::runtime_error("taper subcurve refers to a missing width record");
            return found->value;
        };
        check(knot(0).scale_bits == 0 && knot(0).parameter_bits == 0, "inlet begins at zero width");
        if (both) {
            check(knot(scale_ids.size() - 1).scale_bits == 0, "outlet finishes at zero width");
            check(std::ranges::any_of(graph.scales,
                                      [](const auto& r) {
                                          return r.value.parameter_bits == 0x3f000000u &&
                                                 r.value.scale_bits == 0x3f800000u;
                                      }),
                  "short two-sided taper inserts an exact midpoint peak");
        } else {
            check(scale_ids.size() == 4 && knot(1).parameter_bits == 0x3e2aaaabu && knot(1).scale_bits == 0x3e95f619u &&
                      knot(2).parameter_bits == 0x3eaaaaabu && knot(2).scale_bits == 0x3f800000u &&
                      knot(3).scale_bits == 0x3f800000u,
                  "one-sided taper stores native sine inlet and boundary width");
        }
    }
}
void encoded_candidate_currency() {
    for (int part : {0, 1, 2}) {
        auto data = make_document(32, 32, 32, 144);
        data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
        auto g = decode_vector_line_archive(data.layers.front());
        g.layer_suffix = {7, 9, 11};
        data.layers.front().specific = encode_vector_line_archive(g);
        Document doc(std::move(data));
        const auto original = doc.data.layers.front().specific;
        const auto generation = doc.state_generation();
        const std::array<VectorBrushStrokeSample, 2> points{{{{4, 4}, 1}, {{12, 4}, 1}}};
        bool rejected = false;
        try {
            execute_stylos_pen(doc, {}, 0xffff000000000000ull, points, {}, {}, [&](const DocumentData& candidate) {
                // Simulate a retained writer changing the same allocation after display admission.
                auto& wire = const_cast<Bytes&>(candidate.layers.front().specific);
                wire[part == 0 ? 0 : part == 1 ? wire.size() / 2 : wire.size() - 1] ^= 1;
            });
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && doc.state_generation() == generation && doc.data.layers.front().specific == original &&
                  !doc.can_undo(),
              "history rejects an altered encoded candidate atomically");
    }
}
void mixed_dpi_pen() {
    const VectorBrushStrokeSample press{{50.1875, 22.6875}, 1};
    for (bool high_owner : {true, false})
        for (bool metric : {false, true}) {
            const double page_dpi = high_owner ? 100 : 200, owner_dpi = high_owner ? 200 : 100;
            auto data = make_document(128, 96, 32, page_dpi);
            data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
            auto& layer = data.layers.front();
            layer.common.width = 192;
            layer.common.height = 80;
            if (metric) {
                layer.family = 0x24400000;
                layer.common.opacity = 50;
            }
            layer.common.x = high_owner ? 27 : -7;
            layer.common.y = high_owner ? -9 : 11;
            layer.common.resolution = owner_dpi;
            for (auto& child : layer.planes)
                child.common.resolution = 16 * owner_dpi;
            StylosPenSettings pen;
            pen.sampling = false;
            pen.width_mm = 1.27;
            pen.width_px = 5;
            VectorBrushStrokeView view;
            view.physical_width = metric;
            StylosStrokePreview held(layer, data.base, pen, view, press, false, false, false);
            check(held.origin() == (high_owner ? ViewPoint{13, -4} : ViewPoint{-14, 22}),
                  "stored temporary position scales to page DPI");
            Document doc(std::move(data));
            check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, std::span{&press, 1}, view),
                  "mixed-DPI pen did not commit");
            const auto reopened = decode_cel(encode_cel(doc.data));
            const auto graph = decode_vector_line_archive(reopened.layers.front());
            const auto x = high_owner ? 371 : 915, y = high_owner ? 507 : 187;
            check(std::ranges::any_of(graph.vertices, [=](const auto& r) { return r.value.x == x && r.value.y == y; }),
                  "mixed-DPI input must retain the active owner-local raw position");
            check(graph.lines.size() == 1 && std::bit_cast<float>(graph.lines.front().value.half_width_bits) ==
                                                 (metric && high_owner ? 80.f : 40.f),
                  "physical width uses owner DPI and copied LC width remains in raw units");
            PreviewOptions held_options;
            held_options.temporary_drawing_owner = doc.data.layers.front().common.runtime_identity;
            PreviewScene scene(doc.data, nullptr, {}, held_options);
            auto backing = std::make_shared<Raster>(192, 96, 8, page_dpi);
            backing->tiles[{0, 0}] = std::make_shared<Bytes>(65536, 0);
            (*backing->tiles.begin()->second)[35 * 256 + 48] = 255;
            const auto origin = held.origin();
            DrawingPreviewMask overlay{
                backing, doc.data.layers.front().common.runtime_identity, 0xffff00000000ffff, origin.x, origin.y, true};
            std::array<std::uint64_t, 2> display_cost{};
            const auto covered = scene.render_layers(scene.page_bounds(), display_cost, &overlay);
            check(covered.pixel(48 + origin.x, 35 + origin.y).a == (metric ? 128 : 255),
                  "page-DPI temporary mask uses the saved temporary origin");
            check(std::ranges::count_if(covered.pixels(), [](auto p) { return p.a != 0; }) == 1,
                  "mixed-DPI stored 8-bit child contributes no transfer pixels beneath the pen");
            doc.undo();
            check(decode_vector_line_archive(doc.data.layers.front()).lines.empty(), "mixed-DPI pen Undo");
            doc.redo();
            check(decode_vector_line_archive(doc.data.layers.front()).lines.size() == 1, "mixed-DPI pen Redo");
        }
}
void mixed_dpi_join_mask() {
    auto data = join_drawing();
    auto& layer = data.layers.front();
    layer.common.x = 4;
    layer.common.y = 2;
    layer.common.resolution = 2 * data.base.dpi;
    for (auto& child : layer.planes)
        child.common.resolution = 16 * layer.common.resolution;
    Document doc(std::move(data));
    doc.set_region_selection(rectangle_selection({45, 45, 4, 4}));
    StylosPenSettings pen;
    pen.sampling = false;
    pen.width_px = 2;
    const std::array<VectorBrushStrokeSample, 2> sample{{{{12, 7}, 1}, {{13, 7}, 1, true}}};
    check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, sample),
          "mixed-DPI automatic join missed the scaled mask");
    const auto g = decode_vector_line_archive(doc.data.layers.front());
    check(g.lines.size() == 2 && g.vertices[1].value.x == 208 && doc.can_undo(),
          "auto-join must use owner DPI and the saved temporary-minus-active origin");
}
void guided_pen() {
    auto data = make_document(64, 64, 32, 144);
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    auto constraints =
        capture_raster_stroke_constraints(data, make_guide(144), make_grid(144), {true, false, true}, {}, 1);
    constraints.guide.records = {{{10, 0, 144}, 0, 0}};
    const NativeViewport viewport({64, 64}, {64, 64});
    VectorLineSpan span;
    span.start = {0, 192};
    span.control = {512, 192};
    span.end = {1024, 192};
    span.linear = true;
    RasterStrokeRulerPath path;
    path.gate = {0, 192, 1025, 193};
    path.line.spans = {span};
    const std::array<VectorBrushStrokeSample, 5> samples{
        {{{8, 8}, 1}, {{12, 8}, 1}, {{16, 8}, 1}, {{20, 8}, 1}, {{24, 8}, 1}}};
    const auto draw = [&](bool direct, int y) {
        Document doc(data);
        StylosPenSettings pen;
        pen.sampling = false;
        pen.direct_draw = direct;
        pen.guides = std::make_shared<const StylosStrokeGuides>(StylosStrokeGuides{constraints, viewport});
        check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, samples), "guided pen was not committed");
        const auto a = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        check(a.lines.size() == 1 && !a.vertices.empty() &&
                  std::ranges::all_of(a.vertices, [&](const auto& v) { return v.value.y == y; }),
              "persistent guided geometry has an unexpected y coordinate");
    };
    draw(false, 160);
    constraints.rulers = {path};
    draw(false, 192);
    draw(true, 128);

    std::uint64_t work{};
    vector_probe_detail::Budget budget{work, {}};
    const auto held = [&](const RasterStrokeConstraints& c) {
        return raster_constraint_detail::StrokeConstraint(
            std::make_shared<const StylosStrokeGuides>(StylosStrokeGuides{c, viewport}), StylosInputPlatform::Win32);
    };
    // A closer ruler on the second layer can miss the integer radius left by the first.
    const auto horizontal = [&](std::size_t layer, int x, int y) {
        auto r = path;
        r.layer_index = layer;
        r.gate = {x, y, x + 129, y + 1};
        auto& line = r.line.spans.front();
        line.start = {double(x), double(y)};
        line.control = {double(x + 64), double(y)};
        line.end = {double(x + 128), double(y)};
        return r;
    };
    constraints.rulers = {horizontal(0, 132, 132), horizontal(1, 129, 133)};
    auto tie = held(constraints);
    check(tie.press({8, 8}, {128, 128}, budget) == VectorFaceVertex{132, 132},
          "second ruler reused the unrounded first-layer radius");
    std::swap(constraints.rulers[0], constraints.rulers[1]);
    tie = held(constraints);
    check(tie.press({8, 8}, {128, 128}, budget) == VectorFaceVertex{129, 133}, "ruler press lost native layer order");

    constraints.rulers = {horizontal(0, -64, 16)};
    constraints.rulers.front().owner_offset = {160, 0};
    auto negative = held(constraints);
    check(negative.press({9.484375, 1.375}, {151, 22}, budget) == VectorFaceVertex{152, 16},
          "ruler Begin truncates its own negative coordinate before converting back to active raw units");
    constraints.rulers = {horizontal(0, 0, 320)};
    constraints.rulers.front().ruler_units = 32;
    auto scaled = held(constraints);
    check(scaled.press({2, 10}, {32, 160}, budget) == VectorFaceVertex{32, 160} &&
              scaled.snap({32, 160}, {0, 0}, budget) == VectorFaceVertex{32, 320},
          "ruler press uses the plane DPI ratio while release returns the stored ruler coordinate");

    auto mixed = horizontal(0, 0, 160);
    mixed.gate = {0, 160, 1153, 161};
    const auto segment = [&](int a, int b) {
        auto s = span;
        s.start = {double(a), 160};
        s.end = {double(b), 160};
        s.control = s.start;
        return s;
    };
    mixed.line.spans = {segment(0, 128), segment(640, 128), segment(1152, 640)};
    mixed.reversed = {false, true, true};
    mixed.pick_order = {0, 2, 1};
    constraints.rulers = {mixed};
    auto stitched = held(constraints);
    check(stitched.press({4, 10}, {64, 160}, budget) == VectorFaceVertex{64, 160}, "reversed-member ruler down");
    const auto walked = stitched.trace({896, 160}, budget);
    const std::array<int, 6> expected_x{64, 640, 469, 298, 640, 896};
    check(walked.size() == expected_x.size() && std::ranges::equal(walked, expected_x, {}, &VectorFaceVertex::x),
          "ruler walk must retain the original physical start parameter at reversed MC boundaries");

    constraints.rulers.clear();
    auto guide = held(constraints);
    check(guide.press({8, 8}, {128, 128}, budget) == VectorFaceVertex{128, 160} &&
              guide.snap({768, 768}, {320, 160}, budget) == VectorFaceVertex{320, 160},
          "guide release miss must fall back to the most recent accepted position");
    const std::array<VectorBrushStrokeSample, 4> leave{{{{8, 8}, 1}, {{12, 10}, 1}, {{16, 10}, 1}, {{30, 40}, 1}}};
    const auto packet = vector_brush_detail::accepted_packets(
        data.layers.front(), leave, {}, budget, false, true, nullptr, StylosInputPlatform::Win32,
        std::make_shared<const StylosStrokeGuides>(StylosStrokeGuides{constraints, viewport}));
    check(packet.back().mode == 2 && packet.back().point == VectorFaceVertex{435, 544},
          "fifth release sample missed the latched guide");
}
void platform_pressure_mean() {
    const std::array<VectorBrushStrokeSample, 7> samples{
        {{{8, 8}, 0}, {{10, 8}, .1}, {{12, 8}, .2}, {{14, 8}, .4}, {{16, 8}, .7}, {{18, 8}, .8}, {{20, 8}, .1}}};
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto data = make_document(32, 32, 32, 144);
        data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
        const unsigned expected = profile == StylosInputPlatform::Win32 ? 0x3e333333u : 0x3e333334u;
        std::uint64_t work{};
        const auto packets = vector_brush_detail::accepted_packets(data.layers.front(), samples, {}, {work, {}}, true,
                                                                   true, nullptr, profile);
        check(!packets.empty() && packets.front().point == VectorFaceVertex{176, 128} &&
                  std::bit_cast<unsigned>(packets.front().pressure) == expected,
              "platform mean changed the first accepted pressure or position");
        VectorEraserStrokeView eraser_view;
        eraser_view.input_platform = profile;
        EraserSettings eraser;
        eraser.pressure_on = true;
        std::vector<VectorEraserStrokeSample> eraser_samples;
        for (const auto& sample : samples)
            eraser_samples.push_back({sample.client, sample.pressure});
        const auto erase_packets = vector_eraser_stroke_detail::accepted_packets(
            data.layers.front(), eraser, eraser_samples, eraser_view, {work, {}});
        check(erase_packets.size() == packets.size(), "pen and eraser pressure sample counts differ");
        for (std::size_t i = 0; i < packets.size(); ++i)
            check(erase_packets[i].point == packets[i].point && erase_packets[i].pressure == packets[i].pressure,
                  "pen and eraser differ on the same ordered pressure samples");
        Document doc(std::move(data));
        StylosPenSettings pen;
        pen.pressure = true;
        pen.input_platform = profile;
        check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, samples), "pressure stroke did not commit");
        const auto reopened = decode_cel(encode_cel(doc.data));
        const auto graph = decode_vector_line_archive(reopened.layers.front());
        check(std::ranges::any_of(graph.scales, [&](const auto& r) { return r.value.scale_bits == expected; }),
              "saved stroke lost the selected platform pressure rounding");
    }
}
void sampler_corner_threshold() {
    using namespace vector_mask_detail;
    for (const auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        std::uint64_t work{}, storage{};
        StrokeSamplingSettings settings;
        settings.accuracy = 4;
        settings.max_perpendicular = 96;
        settings.platform = platform;
        StrokeSampler sampler(settings, storage, {work, {}});
        const VectorFaceVertex a{128, 128}, p{134, 183}, z{200, 236};
        (void)sampler.append({a, 1, 0, 1});
        (void)sampler.append({p, 1, 0, 0});
        const auto final = sampler.append({z, 1, 0, 2});
        if (platform == StylosInputPlatform::Win32) {
            check(final.emitted.size() == 2 && !final.emitted[0].control && !final.emitted[1].control &&
                      final.emitted[0].last.point == p && final.emitted[1].last.point == z,
                  "Win32 splits at the normalized corner threshold");
        } else {
            check(final.emitted.size() == 1 && final.emitted[0].control && final.emitted[0].first.point == a &&
                      final.emitted[0].control->point == p && final.emitted[0].last.point == z,
                  "Mac F32 dot retains a quadratic at the normalized corner threshold");
        }

        auto data = make_document(32, 32, 32, 144);
        data.dga = true;
        data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
        Document doc(std::move(data));
        StylosPenSettings pen;
        pen.sampling = false;
        pen.input_platform = platform;
        pen.pressure = false;
        pen.width_px = 1;
        const std::array<VectorBrushStrokeSample, 5> points{
            {{{7, 8}, 1}, {{7, 8}, 1}, {{8, 8}, 1}, {{8.375, 11.4375}, 1}, {{12.5, 14.75}, 1}}};
        check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, points), "platform corner pen release");
        const auto saved = encode_cel(doc.data);
        const auto graph = decode_vector_line_archive(decode_cel(saved).layers[0]);
        if (platform == StylosInputPlatform::Win32) {
            check(graph.models.size() == 2 && graph.vertices.size() == 3 && graph.subcurves.size() == 2 &&
                      graph.vertices[1].value.x == 134 && graph.vertices[1].value.y == 183,
                  "Win32 retains the corner as a shared vertex");
        } else {
            check(graph.models.size() == 1 && graph.vertices.size() == 2 && graph.subcurves.size() == 1 &&
                      graph.subcurves[0].value.control_x == 134 && graph.subcurves[0].value.control_y == 183,
                  "Mac retains the corner sample as a control point");
        }
        doc.undo();
        check(decode_vector_line_archive(doc.data.layers[0]).lines.empty(), "undo removes the fitted corner stroke");
        doc.redo();
        check(encode_cel(doc.data) == saved, "redo reproduces the fitted corner stroke");
    }
}
void mac_corner_components() {
    using namespace vector_mask_detail;
    std::uint64_t work{}, storage{};
    StrokeSamplingSettings settings;
    settings.platform = StylosInputPlatform::MacI386;
    StrokeSampler sampler(settings, storage, {work, {}});
    // 11DCD0 divides each component by its length before narrowing to F32.
    // Multiplying by a rounded reciprocal changes the 0.707 corner decision.
    const VectorFaceVertex a{}, p{22688541, 20294106}, z{22688542, 20294124};
    sampler.append({a, 1, 0, 1});
    sampler.append({p, 1, 0, 0});
    const auto step = sampler.append({z, 1, 0, 2});
    check(step.emitted.size() == 2 && !step.emitted[0].control && !step.emitted[1].control &&
              step.emitted[0].last.point == p && step.emitted[1].last.point == z,
          "Mac component division splits the long incoming segment at the corner");
}
void sampler_distance_rounding() {
    using namespace vector_mask_detail;
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        const bool mac = platform == StylosInputPlatform::MacI386;
        std::uint64_t storage{}, work{};
        StrokeSamplingSettings settings;
        settings.platform = platform;
        settings.in_length = std::bit_cast<float>(0x40699e36u);
        StrokeSampler sampler(settings, storage, {work, {}});
        sampler.append({{160, 128}, 1, 0, 1});
        const auto second = sampler.append({{162, 129}, 1});
        const auto third = sampler.append({{163, 130}, 1});
        check(std::bit_cast<unsigned>(second.raw.length) == 0x400f1bbdu, "first diagonal distance");
        check(std::bit_cast<unsigned>(third.raw.length) == (mac ? 0x40699e36u : 0x40699e37u),
              "diagonal distance must follow native square-root and accumulator precision");
        check(third.prune_raw != mac, "only the Win32 stroke has moved past its inlet");
    }
}
void primitive_normalize_profiles() {
    for (const auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386})
        for (bool polyline : {false, true}) {
            auto data = make_document(64, 64, 32, 144);
            data.dga = true;
            data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
            Document doc(std::move(data));
            if (polyline) {
                PolylineToolSettings settings;
                settings.curve = 1;
                settings.pen_width_px = 2;
                PolylineToolSession draw(doc, settings, false, PolylinePaintMaskOptions{false, platform});
                for (auto p : {PolylineRawPoint{102, 617}, PolylineRawPoint{154, 599}, PolylineRawPoint{634, 45}})
                    check(draw.append_raw_point(p).accepted, "public PLLN normalization input");
                check(draw.finish().performed, "public PLLN normalization release");
            } else {
                LineToolSettings settings;
                settings.pen_width_px = 2;
                LineCurveToolSession draw(doc, VectorLineCurveKind::Quadratic, settings, 0xffff000000000000ull, false);
                draw.set_input_platform(platform);
                check(draw.begin_raw({128, 480}).accepted && draw.release_endpoint_raw({394, 194}).accepted,
                      "public CURV normalization input");
                check(draw.commit_control_raw({154, 471}).performed, "public CURV normalization release");
                VectorLineCurveSeed seed{VectorLineCurveKind::Quadratic, {128, 480}, {154, 471}, {394, 194}};
                const auto temporary = build_vector_line_curve_contour(seed, draw.material());
                check(temporary.geometry.archive.subcurves.size() ==
                          (platform == StylosInputPlatform::MacI386 ? 2u : 1u),
                      "transient contour uses the same cut decision as the release");
            }
            const auto saved = encode_cel(doc.data);
            const auto after = decode_vector_line_archive(decode_cel(saved).layers[0]);
            const bool mac = platform == StylosInputPlatform::MacI386;
            check(after.subcurves.size() == size_t((polyline ? 3 : 1) + int(mac)),
                  "stored primitive retains the host-specific subdivision");
            const int y = polyline ? 128 : 0;
            const auto has_control = [&](int x, int cy) {
                return std::ranges::any_of(after.subcurves, [&](const auto& r) {
                    return r.value.control_x == x && r.value.control_y == cy + y;
                });
            };
            check(mac ? (has_control(141, 475) && has_control(274, 332)) : has_control(154, 471),
                  "saved primitive has the original control coordinates");
            doc.undo();
            check(decode_vector_line_archive(doc.data.layers[0]).lines.empty(),
                  "one Undo removes the entire primitive");
            doc.redo();
            check(decode_vector_line_archive(doc.data.layers[0]).subcurves.size() == after.subcurves.size(),
                  "Redo retains the native curve subdivision");
        }
}
void primitive_physical_dimensions() {
    auto data = make_document(128, 128, 32, 120);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    auto& layer = data.layers[0];
    layer.common.resolution = 240;
    for (auto& plane : layer.planes)
        plane.common.resolution = 3840;
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        const bool mac = platform == StylosInputPlatform::MacI386;
        for (auto kind : {VectorLineCurveKind::Line, VectorLineCurveKind::Quadratic}) {
            Document doc(data);
            LineToolSettings tool;
            tool.in_on = tool.out_on = 1;
            tool.pen_width_mm = tool.in_length_mm = tool.out_length_mm = std::bit_cast<double>(0x3ff451eb7792c5f9ull);
            LineCurveToolSession draw(doc, kind, tool, 0xffff000000000000ull, true);
            draw.set_minimum_width(true);
            draw.set_input_platform(platform);
            const auto& material = draw.material();
            const unsigned radius = mac ? 0x42400000u : 0x423fffffu, length = mac ? 0x42c00000u : 0x42bfffffu;
            check(material.minimum_width && std::bit_cast<unsigned>(material.raw_half_width) == radius &&
                      std::bit_cast<unsigned>(material.raw_inlet_length) == length &&
                      std::bit_cast<unsigned>(material.raw_outlet_length) == length,
                  "Line and Curve use page DPI and native host rounding for all three physical dimensions");
            check(draw.begin_raw({160, 160}).accepted, "metric primitive press");
            auto result = draw.release_endpoint_raw({960, 160});
            if (kind == VectorLineCurveKind::Quadratic)
                result = draw.commit_control_raw({560, 320});
            check(result.performed, "metric primitive release");
            const auto saved = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers[0]);
            check(saved.lines.size() == 1 && saved.lines[0].value.half_width_bits == radius,
                  "metric primitive saves the host-specific radius");
        }
    }
}
void platform_physical_dimensions() {
    auto data = make_document(64, 64, 32, 144);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    data.layers[0].common.flags[2] = 1;
    const std::array<VectorBrushStrokeSample, 4> samples{{{{8, 8}, 1}, {{8, 8}, 1}, {{10, 8}, 1}, {{14, 8}, 1}}};
    const std::array<VectorEraserStrokeSample, 1> click{{{{10, 8}, 1}}};
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        const bool mac = platform == StylosInputPlatform::MacI386;
        const unsigned expected_width = mac ? 0x40800003u : 0x40800002u;
        // At 144 dpi the two native unit conversions straddle F32 midpoints
        // for both the radius and the three-raw-unit inlet length.
        StylosPenSettings pen;
        pen.input_platform = platform;
        pen.sampling = false;
        pen.width_mm = 0x1.693e9af777778p-4;
        pen.in_on = true;
        pen.in_mm = 0x1.0eeeee3a4fa4fp-5;
        VectorBrushStrokeView view;
        view.physical_width = true;
        Document doc(data);
        check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, samples, view), "physical-unit reference stroke");
        const auto g = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers[0]);
        check(g.lines.size() == 1 && g.lines[0].value.half_width_bits == expected_width,
              "stored native millimeter half-width");
        check(g.scales.size() == 3 && g.scales[1].value.scale_bits == 0x3f800000u &&
                  g.scales[1].value.parameter_bits == (mac ? 0x3d400000u : 0x3d000000u),
              "metric inlet reaches full width at the native raw coordinate");

        VectorEraserStrokeView eraser_view;
        eraser_view.physical_width = true;
        eraser_view.input_platform = platform;
        EraserSettings eraser;
        eraser.width_mm = pen.width_mm;
        eraser.sync_view_scale = false;
        const auto radius = [&] {
            return std::bit_cast<unsigned>(prepare_vector_eraser_stroke(data, eraser, click, eraser_view).radius16);
        };
        check(radius() == expected_width, "eraser uses the same native millimeter conversion as the pen");
        eraser.width_mm = .1;
        eraser.sync_view_scale = true;
        eraser_view.mapper.zoom_units = 6144;
        check(radius() == 0x40418307u, "150 percent view sync consumes the stored radius");
        eraser_view.alt = true;
        check(radius() == 0x3f418307u, "quarter-radius mode scales the synchronized radius");
    }
}
void platform_taper_nodes() {
    for (int kind = 0; kind < 3; ++kind)
        for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
            const bool mac = platform == StylosInputPlatform::MacI386;
            auto data = make_document(32, 32, 32, 144);
            data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
            Document doc(data);
            StylosPenSettings pen;
            pen.sampling = false;
            pen.in_on = true;
            pen.input_platform = platform;
            pen.in_px = kind == 0 ? 1 : kind == 1 ? 3 : 2;
            pen.out_on = kind == 1;
            pen.out_px = 16;
            std::vector<VectorBrushStrokeSample> samples{{{8, 8}, 1}, {{8, 8}, 1}, {{10, 8}, 1}};
            if (kind == 2) {
                samples.push_back({{170 / 16., 8}, 1});
                samples.push_back({{12, 8}, 1});
            }
            samples.push_back({{(kind == 0 ? 207 : kind == 1 ? 255 : 208) / 16., 8}, 1});
            check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, samples), "platform taper did not commit");
            const auto graph = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
            const auto& ids = graph.subcurves.at(0).value.scales;
            const auto key = std::ranges::find(graph.scales, ids.at(1), &VectorPoolRecord<VectorLineScale>::index);
            check(key != graph.scales.end(), "missing taper key");
            // Horizontal strokes isolate boundary truncation, the shared pressure
            // peak and the sine ramp respectively. Values are literal float bits.
            const auto t = kind == 0   ? (mac ? 0x3ea3677du : 0x3eae4c41u)
                           : kind == 1 ? (mac ? 0x3e16e7bfu : 0x3e21af28u)
                                       : 0x3e555555u;
            const auto w = kind == 2 ? (mac ? 0x3df1d33eu : 0x3df1d342u) : 0x3f800000u;
            check(key->value.parameter_bits == t && key->value.scale_bits == w, "saved platform taper key");
        }
}
void platform_pen_magnet() {
    joint_oracle::Graph g;
    g.vertices = {{0, 128, 128, {0}, {}}, {1, 356, 128, {0}, {}}};
    g.subs = {{0, 0, 1, 242, 119, 0, {}, {}}};
    g.models = {{0, {0}, 0, 2, {128, 119, 357, 129}, {120, 111, 365, 137}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {120, 111, 365, 137}, {}}};
    g.planes = {{{0, 1}, {0}, {0}}};
    g.high_water = {1, -1, 0, 0, -1, 0};
    const auto owner = decode_cel(joint_oracle::fixture(g, 32)).layers.front();
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        std::uint64_t work{};
        vector_brush_detail::PenMagnet magnet(owner, true, 36, platform);
        const VectorFaceVertex snap{280, platform == StylosInputPlatform::Win32 ? 124 : 123};
        check(magnet.press({281, 114}, {work, {}}) == snap, "native platform controls pen body capture at press");
        check(magnet.move({281, 114}, false, {work, {}}) == snap, "locked pen retains its platform during the drag");
        vector_brush_detail::LineMagnet primitive(owner, 1, platform);
        check(primitive.find({281, 114}) == snap && vector_magnet(owner, {281, 114}, 1, {}, platform) == snap,
              "primitive drawing tools use the same platform for body hits after the endpoint search");
        check(primitive.find({130, 127}) == VectorFaceVertex{128, 128},
              "primitive endpoints keep priority over curve body hits");
    }
}
void platform_pressure_threshold() {
    const std::array<VectorBrushStrokeSample, 6> samples{
        {{{8, 8}, .025}, {{8, 8}, .025}, {{10, 8}, .025}, {{11, 8}, .125}, {{12, 8}, .125}, {{13, 8}, 0}}};
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        auto data = make_document(32, 32, 32, 144);
        data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
        Document doc(data);
        StylosPenSettings pen;
        pen.pressure = true;
        pen.sampling = false;
        pen.input_platform = platform;
        check(execute_stylos_pen(doc, pen, 0xffff000000000000ull, samples), "threshold stroke did not commit");
        const auto graph = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        using Node = std::array<std::uint32_t, 2>;
        std::vector<Node> expected{{0, 0x3ccccccd}};
        if (platform == StylosInputPlatform::MacI386) {
            expected.push_back({0x3eaaaaab, 0x3e000000});
            expected.push_back({0x3f2aaaab, 0x3e000000});
        }
        expected.push_back({0x3f800000, 0});
        std::vector<Node> actual;
        check(graph.subcurves.size() == 1, "threshold fixture must produce one subcurve");
        for (int id : graph.subcurves.front().value.scales) {
            const auto i = std::ranges::find_if(graph.scales, [id](const auto& node) { return node.index == id; });
            check(i != graph.scales.end(), "missing pressure node");
            actual.push_back({i->value.parameter_bits, i->value.scale_bits});
        }
        check(actual == expected, "stored pressure threshold keys differ from the native platform");
    }
}
void platform_projected_width_keys() {
    // The pressure sample lies outside the X extent of the fitted quadratic.
    // Its width key therefore uses the nearest point on the sampled chords.
    const auto check_stroke = [](const std::vector<VectorBrushStrokeSample>& samples, bool smooth,
                                 std::array<std::uint32_t, 2> win, std::array<std::uint32_t, 2> mac) {
        for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
            auto data = make_document(64, 64, 32, 144);
            data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
            Document doc(data);
            StylosPenSettings settings;
            settings.pressure = true;
            settings.sampling = smooth;
            settings.sampling_level = 2;
            settings.width_px = 2;
            settings.input_platform = platform;
            check(execute_stylos_pen(doc, settings, 0xffff000000000000ull, samples),
                  "projected pressure stroke commit");
            const auto graph = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
            const auto [wanted_t, wanted_w] = platform == StylosInputPlatform::MacI386 ? mac : win;
            const bool found = std::ranges::any_of(graph.scales, [&](const auto& node) {
                return node.value.parameter_bits == wanted_t && node.value.scale_bits == wanted_w;
            });
            if (!found) {
                std::cerr << (platform == StylosInputPlatform::MacI386 ? "Mac" : "Win32") << " expected key "
                          << std::hex << wanted_t << "/" << wanted_w << "; stored";
                for (const auto& n : graph.scales)
                    std::cerr << " " << n.value.parameter_bits << "/" << n.value.scale_bits;
                std::cerr << std::dec << "\n";
            }
            check(found, "stored projected width key differs from the native platform");
        }
    };
    check_stroke({{{31.9375, 38.6875}, .3},
                  {{31.9375, 38.6875}, .3},
                  {{32, 38.6875}, .3},
                  {{41.0625, 34.5}, .6},
                  {{42.0625, 32.0625}, .8},
                  {{42, 32}, .1}},
                 false, {0x3f7fc465, 0x3f4ccccd}, {0x3f7fc466, 0x3f4ccccd});
    check_stroke({{{31.9375, 38.875}, .3},
                  {{31.9375, 38.875}, .3},
                  {{32, 38.875}, .3},
                  {{42.5, 35.125}, .6},
                  {{44.0625, 32.0625}, .8},
                  {{44, 32}, .1}},
                 false, {0x3f7febf6, 0x3f4ccccd}, {0x3f7ff646, 0x3f4ccccd});
    check_stroke({{{2, 18}, .2}, {{5, 18}, .3}, {{11, 24}, .8}, {{18, 30}, .9}, {{25, 22}, .48}, {{33, 17}, .1}}, true,
                 {0x3f800000, 0x3eb645a2}, {0x3f800000, 0x3eb645a2});
}
void pen_strokes() {
    auto data = make_document(64, 64, 32, 144);
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    data.dga = true;
    Document doc(std::move(data));
    const auto sibling = doc.data.layers[0].planes[0].specific;
    constexpr auto ink = 0xffff889977665544ull;
    StylosPenSettings settings;
    settings.sampling = false;
    const std::array<VectorBrushStrokeSample, 2> horizontal{{{{8, 8}, 1}, {{24, 8}, 1}}};
    bool stale = false;
    try {
        execute_stylos_pen(doc, settings, ink, horizontal, {}, {},
                           [&](const DocumentData&) { doc.data.layers[0].current_plane = 0; });
    } catch (const std::logic_error&) {
        stale = true;
    }
    check(stale && doc.data.layers[0].current_plane == 0 && !doc.can_undo() &&
              decode_vector_line_archive(doc.data.layers[0]).lines.empty(),
          "changing the active plane invalidates prepared pen history");
    doc.data.layers[0].current_plane = 3;
    check(execute_stylos_pen(doc, settings, ink, horizontal), "pen missed plain horizontal stroke");
    const auto first = encode_cel(doc.data);
    const auto verify_horizontal = [&](const DocumentData& result, std::uint64_t stored_color) {
        const auto& owner = result.layers.front();
        const auto graph = decode_vector_line_archive(owner);
        check(graph.lines.size() == 1 && graph.models.size() == 1 && graph.subcurves.size() == 1,
              "unexpected drawing topology");
        const auto& line = graph.lines.front().value;
        check(line.color == stored_color && line.half_width_bits == std::bit_cast<unsigned>(40.f),
              "stored ink or width differs");
        check(line.archived_bounds == VectorBounds{88, 88, 425, 169}, "pen bounds differ from Win32 raw16 bounds");
        const auto& vertices = graph.vertices;
        check(vertices.size() == 2 && vertices[0].value.x == 128 && vertices[1].value.x == 384 &&
                  vertices[0].value.y == 128 && vertices[1].value.y == 128,
              "horizontal stroke endpoints differ");
        const auto& sc = graph.subcurves.front().value;
        check(sc.control_x == 256 && sc.control_y == 128 && graph.models.front().value.flags == 2,
              "fixed width quadratic differs");
        check(owner.planes[0].specific == sibling && vector_line_plane_topology(owner.planes[3]).lines.size() == 1,
              "stroke must append to the active main plane");
    };
    verify_horizontal(doc.data, ink);
    verify_horizontal(decode_cel(first), ink);
    doc.undo();
    check(decode_vector_line_archive(doc.data.layers[0]).vertices.empty() &&
              vector_line_plane_topology(doc.data.layers[0].planes[3]).lines.empty() && !doc.can_undo(),
          "pen undo must release the new vertices and line membership");
    doc.redo();
    verify_horizontal(doc.data, doc.data.active_plane()->common.color);
    const std::array<VectorBrushStrokeSample, 6> curved{
        {{{2, 18}, .2}, {{5, 18}, .3}, {{11, 24}, .8}, {{18, 30}, .9}, {{25, 22}, .5}, {{33, 17}, .1}}};
    settings.pressure = true;
    settings.sampling = true;
    check(execute_stylos_pen(doc, settings, ink, curved), "pressure stroke failed");
    const auto graph = decode_vector_line_archive(doc.data.layers.front());
    check(graph.lines.size() == 2 && graph.scales.size() >= 2, "pressure stroke must append its width records");
    doc.undo();
    verify_horizontal(doc.data, doc.data.active_plane()->common.color);
    doc.set_region_selection(rectangle_selection({0, 0, 40, 40}));
    check(execute_stylos_pen(doc, settings, ink, curved), "selected stroke did not publish");
    check(decode_vector_line_archive(doc.data.layers[0]).lines.size() == 2, "selected transfer must add its line");
    doc.undo();
    verify_horizontal(doc.data, doc.data.active_plane()->common.color);
    doc.set_region_selection(rectangle_selection({50, 50, 4, 4}));
    const auto before_miss = doc.data.layers.front().specific;
    check(!execute_stylos_pen(doc, settings, ink, curved) && !doc.can_redo() && doc.can_undo() &&
              doc.data.layers.front().specific == before_miss,
          "a stroke excluded by selection keeps the ink and replaces the redo branch");
    doc.undo();
    check(doc.can_redo() && doc.data.layers.front().specific == before_miss, "the excluded stroke is one undo item");
}
}  // namespace
int main() {
    for (const auto& [name, test] : {std::pair<const char*, void (*)()>{"magnetic pen", magnetic_pen},
                                     {"unordered join", unordered_automatic_join},
                                     {"join history", automatic_join_history},
                                     {"grouped pen history", pen_history_groups},
                                     {"projected widths", platform_projected_width_keys},
                                     {"platform taper", platform_taper_nodes},
                                     {"physical tool units", platform_physical_dimensions},
                                     {"physical primitive units", primitive_physical_dimensions},
                                     {"primitive normalization", primitive_normalize_profiles},
                                     {"sampler distance", sampler_distance_rounding},
                                     {"sampler corner", sampler_corner_threshold},
                                     {"Mac corner components", mac_corner_components},
                                     {"platform pen magnet", platform_pen_magnet},
                                     {"pressure threshold", platform_pressure_threshold},
                                     {"pressure dispatch", drag_dispatch_pressure},
                                     {"retained drawing carrier", retained_drawing_carrier},
                                     {"large drawing primitives", large_drawing_primitives},
                                     {"held pen", held_pen},
                                     {"large-pool history", large_pool_history},
                                     {"taper", taper_cases},
                                     {"guided pen", guided_pen},
                                     {"encoded candidate", encoded_candidate_currency},
                                     {"mixed DPI pen", mixed_dpi_pen},
                                     {"mixed DPI join", mixed_dpi_join_mask},
                                     {"platform pressure", platform_pressure_mean},
                                     {"pen strokes", pen_strokes}}) {
        try {
            test();
        } catch (const std::exception& error) {
            std::cerr << name << ": " << error.what() << '\n';
            return 1;
        }
    }
    return 0;
}
