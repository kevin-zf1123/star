#include "../../src/studio/project/transform_art.hpp"
#include "../../src/studio/project/movement.hpp"
#include "../../src/studio/project/canvas_size.hpp"
#include "../../src/studio/render/registration.hpp"
#include "../../src/document/selection/selection_raster.hpp"
#include "retas/brush/dga.hpp"
#include "retas/brush/engine.hpp"
#include "retas/layer_plane.hpp"
#include "retas/studio/gesture.hpp"
#include "retas/studio/render.hpp"
#include "retas/studio/session.hpp"
#include "support.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>

using namespace retas;
using namespace retas::studio;
namespace {
using P = ContinuousViewPoint;
using Handle = TransformBox::Handle;
void check_point(P p, P q, const char* text) {
    // Native coordinates lie on a grid of sixteenths.
    require(std::lround(16 * p.x) == std::lround(16 * q.x) && std::lround(16 * p.y) == std::lround(16 * q.y), text);
}
using BoxMode = TransformBox::Mode;
void resize_bounds(const fs::path& root) {
    auto p = Project::create(96, 60, 144, 2, false);
    auto& d = *p.active().document;
    const auto id = p.active_id();
    const auto other = p.drawings().back().id;
    auto ink = Pixel::rgba8(5, 191, 74);
    d.transact("ink", [&](DocumentData& data) {
        data.active_plane()->raster->set_pixel(4, 9, ink);
        data.active_plane()->pixels_changed = true;
    });
    d.application_vector_selection_flags = 2;
    d.grid.enabled = true;
    move_grid(d.grid, 5, 7);
    d.guide.records.push_back({{8, 0, 144}, 1, 0});
    const auto grid = d.grid;
    const auto guides = d.guide;
    const auto file = root / "resize.cel";
    p.save(id, file);
    CanvasChange pending(p, {-15, -11, 122, 84}, 4, true);
    pending.prepare();
    p.drawing(other).document->mark_recovered();
    refused([&] { pending.exchange(p); }, "all-cel resize accepted one stale drawing");
    require(d.data.base.width() == 96 && d.data.active_plane()->raster->pixel(4, 9) == ink,
            "partial resize changed a previously checked cel");
    CanvasChange resize(p, {-15, -11, 122, 84}, 4, false);
    resize.prepare();
    p.save(id, file);
    resize.exchange(p);
    require(d.data.base.width() == 122 && d.data.base.height() == 84 &&
                d.data.active_plane()->raster->pixel(19, 20) == ink && d.application_vector_selection_flags == 2 &&
                d.grid.enabled && d.grid.origin == std::array{20, 18} &&
                guide_coordinate(d.guide, d.guide.records[0]) == 23,
            "canvas expansion moved guides independently, resampled pixels or lost tool settings");
    p.save(id, file);
    require(Project::open(file).active().document->data.active_plane()->raster->pixel(19, 20) == ink,
            "expanded pixels missing on disk");
    resize.exchange(p);
    require(d.data.base.width() == 96 && d.can_undo() && d.grid == grid && d.guide == guides,
            "bounds undo did not restore previous native stack or guides");
    p.save(id, file);
    resize.exchange(p);
    CanvasChange shrink(p, {24, 24, 45, 30}, 4, false);
    shrink.prepare();
    shrink.exchange(p);
    auto& layer = d.data.layers[d.data.current_layer];
    require(layer.common.x == -24 && layer.common.y == -24 && d.data.active_plane()->raster->pixel(19, 20) == ink,
            "shrinking the boundary discarded outside artwork");
    p.save(id, file);
    auto q = Project::open(file);
    CanvasChange expand(q, {-24, -24, 122, 84}, 4, false);
    expand.prepare();
    expand.exchange(q);
    auto& restored = q.active().document->data;
    require(restored.active_plane()->raster->pixel(19, 20) == ink &&
                restored.layers[restored.current_layer].common.x == 0,
            "re-expanding a reopened cel did not reveal the original pixels");
}
void handles() {
    auto original = TransformBox::rectangle(10, 20, 80, 60);
    Quadrilateral target{{{5, 9}, {108, 21}, {74, 93}, {20, 87}}};
    auto h = Homography::between(original.corners, target);
    for (int i = 0; i < 4; ++i) {
        check_point(h.map(original.corners[i]), target[i], "corner did not reach destination");
        check_point(h.inverse().map(target[i]), original.corners[i], "inverse corner mismatch");
        auto corner = original.drag(Handle(i), original.corners[i], target[i], {}, BoxMode::Points).value();
        for (int j = 0; j < 4; ++j)
            require(corner.corners[j] == (j == i ? target[i] : original.corners[j]),
                    "moving one corner changed a neighbor");
        auto edge = original.drag(Handle(i + 4), {10, 20}, {12, 24}, {}, BoxMode::Points).value();
        for (int j = 0; j < 4; ++j) {
            auto v = original.corners[j];
            if (i == j || (i + 1) % 4 == j) {
                v.x += 2;
                v.y += 4;
            }
            require(edge.corners[j] == v, "edge handles must move exactly two adjacent corners");
        }
    }
    // The intersection of both projected diagonals must be the transformed
    // pivot. An affine mesh split that ignores W fails on this trapezoid.
    auto p = h.map(original.pivot);
    auto side = [&](P a, P b) { return (p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x); };
    require(std::lround(side(target[0], target[2])) == 0 && std::lround(side(target[1], target[3])) == 0,
            "projective center left the diagonals");
    require(!original.drag(Handle::TopLeft, {10, 20}, {92, 82}, {}, BoxMode::Points) &&
                !original.drag(Handle::Top, {10, 20}, {10, 80}, {}, BoxMode::Points),
            "accepted a folded or collapsed box");
    auto rotated = original.drag(Handle::Rotate, {50, 0}, {100, 50}, {}).value();
    check_point(rotated.content.map({50, 0}), {100, 50}, "blue handle failed to rotate the artwork");
    auto moved = rotated.drag(Handle::Translate, {15, 34}, {24, 25}, {}, BoxMode::Scale, true).value();
    require(moved.content == rotated.content && moved.pivot == P{59, 41},
            "frame-only move changed content or lost pivot");
    require(!original.drag(Handle::Right, {90, 50}, {10, 50}, {}) &&
                !original.drag(Handle::Top, {50, 20}, {50, 85}, {}),
            "scale crossed the opposite side");
    auto midpoint = [](P a, P b) { return P{(a.x + b.x) / 2, (a.y + b.y) / 2}; };
    for (const auto& box : {original, rotated}) {
        for (int i = 0; i < 4; ++i) {
            const auto edge = midpoint(box.corners[i], box.corners[(i + 1) % 4]);
            const auto grip = Handle(i + 4);
            const auto changed = box.drag(grip, edge, midpoint(box.pivot, edge), {}, BoxMode::AxisScale).value();
            check_point(changed.pivot, box.pivot, "stretch moved the pivot");
            for (int j = 0; j < 4; ++j) {
                auto local = original.corners[j];
                if (i % 2)
                    local.x = (local.x + original.pivot.x) / 2;
                else
                    local.y = (local.y + original.pivot.y) / 2;
                check_point(changed.content.map(original.corners[j]), box.content.map(local),
                            "edge stretch changed the other material axis");
            }
        }
    }
    require(!original.drag(Handle::Top, {50, 20}, {50, 55}, {}, BoxMode::AxisScale), "edge stretch crossed the pivot");
    auto anchor = original;
    anchor.pivot = {10, 35};
    require(!anchor.drag(Handle::Left, {10, 50}, {14, 50}, {}, BoxMode::AxisScale),
            "stretch used a collapsed handle axis");
    const auto stretch = anchor.drag(Handle::Right, {88, 51}, {128, 80}, {}, BoxMode::AxisScale).value();
    check_point(stretch.corners[2], {130, 80}, "off-axis movement distorted the opposite side");
    check_point(stretch.corners[0], original.corners[0], "non-central pivot moved");
    auto frame = original.drag(Handle::TopLeft, original.corners[0], target[0], {}, BoxMode::Points).value();
    for (const auto& source : {original, rotated, frame}) {
        for (unsigned i = 0; i < 8; ++i) {
            auto grip = [&](unsigned k) {
                auto a = source.corners[k % 4], b = source.corners[(k + 1) % 4];
                return i < 4 ? a : midpoint(a, b);
            };
            auto fixed = grip(i + 2), moving = grip(i);
            auto scale = source.drag(Handle(i), moving, midpoint(fixed, moving), {}).value();
            for (unsigned j = 0; j < 4; ++j) {
                auto expected = midpoint(fixed, source.corners[j]);
                check_point(scale.corners[j], expected, "scale did not preserve the whole frame");
                check_point(scale.content.map(original.corners[j]), expected, "content and frame scaled differently");
            }
        }
    }
    const auto center = original.pivot;
    auto detached = original.drag(Handle::Pivot, center, {51, 52}, {}).value();
    require(detached.corners == original.corners && detached.pivot == P{51, 52} && detached.content == original.content,
            "selection pivot dragged the outer frame");
    auto proxy = original.drag(Handle::Pivot, center, {51, 52}, {}, BoxMode::LightTable).value();
    require(proxy.corners[0] == P{11, 22} && proxy.pivot == P{51, 52} && proxy.content == original.content,
            "light proxy pivot lost the frame or moved artwork");
    auto circle = proxy.drag(Handle::RadialScale, {51, 2}, {81, 92}, {}, BoxMode::LightTable).value();
    require(circle.content == proxy.content && circle.pivot == proxy.pivot,
            "dragging around a resize ring changed scale at the same radius");
    auto expanded = proxy.drag(Handle::RadialScale, {51, 2}, {111, 132}, {}, BoxMode::LightTable).value();
    require(expanded.content.m[0] == 2 && expanded.content.m[4] == 2 && expanded.content.m[1] == 0 &&
                expanded.content.map(proxy.pivot) == proxy.pivot,
            "radius ratio moved or rotated the light table");
    auto rim = expanded.drag(Handle::Rotate, {51, 2}, {101, 52}, {}, BoxMode::LightTable).value();
    check_point(rim.content.map({51, 27}), {101, 52}, "rotation and scale used different pivots");
    require(!proxy.drag(Handle::RadialScale, {51, 2}, proxy.pivot, {}, BoxMode::LightTable) &&
                !proxy.drag(Handle::RadialScale, proxy.pivot, {51, 2}, {}, BoxMode::LightTable),
            "zero radius accepted");
    for (int i = 0; i < 8; ++i) {
        const auto a = proxy.corners[i % 4], b = proxy.corners[(i + 1) % 4];
        const auto handle = i < 4 ? a : midpoint(a, b);
        auto scale = proxy.drag(Handle(i), handle, midpoint(proxy.pivot, handle), {}, BoxMode::LightTable).value();
        require(scale.pivot == proxy.pivot && scale.content.m[0] == .5 && scale.content.m[4] == .5 &&
                    !scale.content.m[6] && !scale.content.m[7],
                "light handle stretched or distorted the reference");
        for (int j = 0; j < 4; ++j)
            check_point(scale.corners[j], midpoint(proxy.pivot, proxy.corners[j]),
                        "light frame no longer centered on pivot");
    }
    auto diamond = std::make_shared<BinaryMask>(60, 60);
    for (int i = 0; i < 21; ++i)
        for (int j = 0; j < 21; ++j)
            if (std::abs(i - 10) + std::abs(j - 10) <= 10)
                diamond->set(6 + i, 8 + j);
    RegionSelection selected{SelectionLayerState::Mask, {6, 8, 21, 21}, {1, 3}, diamond, {60, 60}};
    auto hull = TransformBox::outline(selected);
    auto box = TransformBox::rectangle(7, 11, 21, 21);
    auto fitted = box.drag(Handle::Orient, {17.5, 32}, {7, 32}, hull).value();
    require(fitted.content == Homography{} && fitted.pivot == box.pivot, "orange handle moved the drawing");
    require(std::hypot(fitted.corners[1].x - fitted.corners[0].x, fitted.corners[1].y - fitted.corners[0].y) < 21,
            "orange handle only rotated the old bounding box");
    auto to_uv = Homography::unit_to(fitted.corners).inverse();
    for (auto vertex : hull) {
        auto q = to_uv.map(vertex);
        require(std::lround(q.x * 21) >= 0 && std::lround(q.x * 21) <= 21 && std::lround(q.y * 21) >= 0 &&
                    std::lround(q.y * 21) <= 21,
                "rotated frame cropped the selection");
    }
}
void bitmap() {
    for (int depth : {32, 64, 1}) {
        auto d = make_document(72, 52, depth == 1 ? 32 : depth);
        auto& owner = d.layers.front();
        owner.common.x = 2;
        owner.common.y = 3;
        if (depth == 1) {
            owner.family = 0x14002000;
            owner.common.depth = 1;
            owner.planes = {make_plane(owner, 0x11210001)};
        }
        auto& source = *d.active_plane()->raster;
        if (depth == 1) {
            auto& tile = source.tiles[{0, 0}];
            tile = std::make_shared<Bytes>(source.tile_bytes(), 0);
            for (int y = 0; y < 8; ++y)
                (*tile)[(7 * 8 + y) * 32 + 7] = 255;
        } else {
            source.set_pixel(7, 7, Pixel::rgba8(207, 88, 5));
            source.set_pixel(22, 19, Pixel::rgba8(67, 88, 77));
        }
        Document doc(std::move(d));
        auto area = rectangle_selection({8, 8, 6, 6}, {}, {72, 52});
        doc.set_region_selection(area);
        auto before = *doc.data.active_plane()->raster;
        auto moved = transform_art(doc.data, area, Homography::translate(7, 4));
        require(moved.changed && moved.selection.contains_document(16, 14) && !moved.selection.contains_document(9, 10),
                "selection did not move with raster");
        publish_transform(doc, std::move(moved), "move");
        auto mask = doc.region_selection.mask;
        const int pitch = depth == 1 ? 8 : 1;
        auto& result = *doc.data.active_plane()->raster;
        require(!result.pixel(7 * pitch, 7 * pitch).a && result.pixel(14 * pitch, 11 * pitch).a == 65535 &&
                    result.pixel(22 * pitch, 19 * pitch) == before.pixel(22 * pitch, 19 * pitch),
                "wrong raster samples moved");
        doc.undo();
        require(doc.data.active_plane()->raster->same_pixels(before) && doc.region_selection.contains_document(9, 10),
                "raster undo did not restore selection and pixels");
        doc.redo();
        require(doc.region_selection.contains_document(16, 14), "raster redo lost mask");
    }
}
void projected_selection() {
    BinaryMask mask(539, 339), reference(539, 339);
    for (auto row : {-1, 0, 251, 256, 339})
        for (auto [left, right] : std::array<std::pair<int, int>, 7>{
                 {{33, 33}, {64, 32}, {-21, 11}, {21, 32}, {63, 265}, {257, 329}, {523, 562}}}) {
            mask.set_span(row, left, right);
            for (int x = left; x < right; ++x)
                reference.set(x, row);
            require(mask.mutation_generation() == reference.mutation_generation(), "span mutation tracking");
            for (int x = 0; x < mask.width(); ++x)
                require(mask.test(x, row) == reference.test(x, row) &&
                            mask.block_present(x / 256, row / 256) == reference.block_present(x / 256, row / 256),
                        "selection span crossed a tile or carrier edge");
        }
    auto data = make_document(539, 339, 32);
    auto area = rectangle_selection({50, 11, 426, 310}, {-8, 3}, {539, 339});
    for (const auto& h : {Homography::translate(-11.5, 13.5), Homography::rotate(.37, {260, 173}),
                          Homography{{.9, .16, -10., -.13, 1.08, 7., .0004, -.0003, 1}}}) {
        auto moved = transform_art(data, area, h);
        auto inverse = h.inverse();
        for (int y = 0; y < 339; ++y)
            for (int x = 0; x < 539; ++x) {
                auto p = inverse.project({x + .5, y + .5});
                const bool inside = p && area.contains_document(int(std::floor(p->x)), int(std::floor(p->y)));
                require(moved.selection.contains_document(x, y) == inside,
                        "perspective selection changed pixel coverage");
            }
    }
}
void movement_grid() {
    using namespace retas::studio::movement;
    require(step(.5, 1) == 1 && step(.5, -1) == 0 && step(-.5, 1) == 0 && step(-.5, -1) == -1 && step(1.5, 0) == 1.5 &&
                step(.05, 1, 8) == .125 && step(.125, 1, 8) == 1.125 && step(-.05, -1, 8) == -.125 &&
                step(-.125, -1, 8) == -1.125,
            "directional snap missed the first grid line or changed the orthogonal coordinate");
    for (const auto family : {0x12000200u, 0x14002000u}) {
        auto data = make_document(96, 80, 32);
        auto& l = data.layers[0];
        l.family = family;
        l.common.depth = 1;
        l.planes = {make_plane(l, 0x11210001), make_plane(l, 0x11220001)};
        l.current_plane = 0;
        const std::array points{ViewPoint{0, 0},     ViewPoint{118, 154}, ViewPoint{255, 255},
                                ViewPoint{256, 256}, ViewPoint{257, 257}, ViewPoint{767, 639}};
        for (auto& plane : l.planes)
            for (auto at : points)
                selection_detail::store_raw_pixel(*plane.raster, at.x, at.y, 1);
        data.layers.push_back(make_layer(data.base, {}));
        require(pitch(data, ArtTargets{{0, {0, 1}}}) == 8 && pitch(data, ArtTargets{{0, {0}}, {1, {0}}}) == 1,
                "mixed target ignored the coarse grid");
        for (int sx : {-4, -3, -1, 1, 3, 4}) {
            Document working(data);
            auto before = working.data;
            const double offset = sx / 8.;
            require(move_layers(working, std::array<std::size_t, 1>{0}, offset, -offset), "8x move ignored a fraction");
            working.commit_layer_move(std::move(before), {}, "move");
            auto verify = [&](const DocumentData& sample, int expected) {
                auto& owner = sample.layers[0];
                for (const auto& plane : owner.planes)
                    for (auto at : points)
                        require(selection_detail::raw_pixel(*plane.raster, at.x + expected - 8 * owner.common.x,
                                                            at.y - expected - 8 * owner.common.y),
                                "8x shift lost a boundary sample");
            };
            verify(working.data, sx);
            working.undo();
            verify(working.data, 0);
            working.redo();
            verify(working.data, sx);
        }
    }
    std::vector<PreviewPixel> sheet(4000 * 3), whole(4000 * 3), part(20);
    sheet[4000 + 3072] = {0, 0, 0, 255};
    ReferenceView ref{4000, 3, sheet};
    ref.pose.x = .375;
    ref.high_quality = false;
    ref.options.effective_opacity_percent = 100;
    layer_references(whole, {0, 0, 4000, 3}, std::span(&ref, 1));
    layer_references(part, {3066, 1, 20, 1}, std::span(&ref, 1));
    require(whole[4000 + 3072].a == 159 && whole[4000 + 3073].a == 96 &&
                std::equal(part.begin(), part.end(), whole.begin() + 7066),
            "fractional light transform quantized a distant endpoint or changed at the patch origin");
}
void sparse_line_tiles() {
    // The only selected stroke crosses the 256-sample boundary in both
    // axes. Adjoining ink and a distant tile must not be cleared or moved.
    auto data = make_document(147, 85, 32);
    auto& layer = data.layers.front();
    layer.family = 0x14002000;
    layer.common.depth = 1;
    layer.common.x = 3;
    layer.common.y = -2;
    layer.planes = {make_plane(layer, 0x11210001)};
    auto& src = *data.active_plane()->raster;
    auto expected = src;
    for (auto pt : {ViewPoint{246, 256}, ViewPoint{277, 258}, ViewPoint{973, 536}}) {
        selection_detail::store_raw_pixel(src, pt.x, pt.y, 1);
        selection_detail::store_raw_pixel(expected, pt.x, pt.y, 1);
    }
    for (int i = 251; i < 264; ++i) {
        selection_detail::store_raw_pixel(src, i, i, 1);
        selection_detail::store_raw_pixel(expected, i + 11, i - 5, 1);
    }
    Document doc(std::move(data));
    const auto selection = rectangle_selection({34, 29, 3, 3}, {}, {147, 85});
    doc.set_region_selection(selection);
    const auto saved = *doc.data.active_plane()->raster;
    auto moved = transform_art(doc.data, selection, Homography::translate(11. / 8, -5. / 8));
    require(moved.changed && doc.data.active_plane()->raster->same_pixels(saved), "preparation mutated line ink");
    publish_transform(doc, std::move(moved), "subpixel shift");
    require(doc.data.active_plane()->raster->same_pixels(expected), "8x native bits changed across tile or mask edge");
    doc.undo();
    require(doc.data.active_plane()->raster->same_pixels(saved), "8x sparse tile undo");
}
void lines() {
    auto p = Project::create(160, 120, 144, 1);
    auto& doc = *p.active().document;
    StrokeOptions s;
    s.tool = Tool::Pen;
    s.pen.pressure = false;
    s.pen.sampling = false;
    s.pen.width_px = 2;
    Gesture g(p, s, {{8, 40}, 1});
    g.append({{8, 40}, 1});
    g.append({{15, 40}, 1});
    g.append({{78, 40}, 1});
    require(g.finish({{130, 40}, 1}), "stroke");
    const auto baseline = brush::drawing_strokes(doc.data.layers.front(), doc.data.layers.front().current_plane);
    require(baseline.size() == 1 && baseline.front().spans.front().x0 < 45 * 16 &&
                baseline.front().spans.back().x1 > 83 * 16,
            "fixture does not cross both edges");
    auto area = rectangle_selection({45, 10, 38, 50}, {}, {160, 120});
    doc.set_region_selection(area);
    const auto original = doc.data.layers.front().specific;
    auto moved = transform_art(doc.data, area, Homography::translate(0, 45));
    require(moved.changed && original == doc.data.layers.front().specific, "live source changed before accept");
    publish_transform(doc, std::move(moved), "Move");
    auto check = [&](const auto& data) {
        auto& owner = data.layers.at(data.current_layer);
        auto ink = brush::drawing_strokes(owner, owner.current_plane);
        require(ink.size() == 3, "crossing line was not cut into three editable runs");
        unsigned inside{};
        for (auto& line : ink) {
            auto a = line.spans.front().x0 / 16., b = line.spans.back().x1 / 16.;
            auto at = line.spans.front().y0 / 16.;
            if (at == 85) {
                require(a == 45 && b == 83, "moved the wrong vector interval");
                ++inside;
            } else
                require(at == 40 && (b <= 45 || a >= 83), "outside piece moved");
        }
        require(inside == 1, "selection moved more than once");
    };
    check(doc.data);
    auto saved = decode_cel(encode_cel(doc.data, SavePolicy::LegacyCanonical, false));
    check(saved);
    doc.undo();
    require(doc.data.layers.front().specific == original && doc.region_selection.document_bounds() == area.bounds,
            "DGA undo did not restore source graph and selection");
    doc.redo();
    check(doc.data);
    std::stop_source stop;
    stop.request_stop();
    refused([&] { transform_art(doc.data, area, Homography::translate(1, 1), stop.get_token()); },
            "cancelled transform succeeded");
}
void save_during_transform(const fs::path& directory) {
    for (bool checkpoint : {false, true}) {
        auto project = Project::create(160, 120, 144, 1);
        const auto id = project.active_id();
        auto& doc = *project.active().document;
        const auto file = directory / (checkpoint ? "autosave.dga" : "manual.dga");
        project.save(id, file);
        const VectorBrushStrokeSample tips[]{{{30, 40}, .5}, {{55, 40}, .8}, {{90, 40}, .4}};
        require(project.stroke(project.key(id), {}, 0xffff000000000000ull, tips), "before move");
        const auto area = rectangle_selection({10, 15, 100, 40}, {}, {160, 120});
        doc.set_region_selection(area);
        auto candidate = transform_art(doc.data, area, Homography::translate(3, 15));
        require(candidate.changed, "vector move did not touch ink");
        // A background write can finish while the preview is still waiting for Apply.
        if (checkpoint) {
            auto result = SessionArchive::save(project, {}, directory / "move.msgpack", true).get();
            require(result.published && result.error.empty() && !result.recovered &&
                        SessionArchive::finish(project, result),
                    "pre-move checkpoint failed");
        } else
            project.save(id, file);
        publish_transform(doc, std::move(candidate), "Move");
        require(doc.modified(), "accepted move must remain dirty");
        project.save(id, file);
        auto check = [&](int y) {
            auto read = Project::open(file);
            const auto& layer = read.active().document->data.layers.front();
            const auto lines = brush::drawing_strokes(layer, layer.current_plane);
            require(lines.size() == 1 && lines[0].spans.front().y0 == y * 16, "saved stale transform geometry");
        };
        check(55);
        doc.undo();
        project.save(id, file);
        check(40);
        doc.redo();
        project.save(id, file);
        check(55);
        auto next = transform_art(doc.data, doc.region_selection, Homography::translate(0, 2));
        const auto external = read_file(file);
        auto changed = external;
        changed.push_back(0);
        write_file_atomic(file, changed);
        publish_transform(doc, std::move(next), "Move");
        refused([&] { project.save(id, file); }, "external change overwritten after transform");
        require(read_file(file) == changed && doc.modified(), "external edit or local changes lost");
    }
}
void inbetween_trajectory() {
    // The solver sees endpoint registrations. Neither the user's pivot nor
    // any shared viewport transform determines the center of the spiral.
    constexpr P fixed{12., -21.}, start{72., 40.};
    auto check = [](P actual, P expected) {
        require(std::hypot(actual.x - expected.x, actual.y - expected.y) < 1.e-8, "Inbetween trajectory drift");
    };
    for (auto [angle, scale] : {std::pair{1.2, 1.}, {-.71, .62}, {1.23, 2.5}, {0., 1.7}, {1e-10, 1.}}) {
        auto position = [&](double t, P p) {
            const double r = std::pow(scale, t), theta = angle * t;
            const double x = p.x - fixed.x, y = p.y - fixed.y;
            return P{fixed.x + r * (x * std::cos(theta) - y * std::sin(theta)),
                     fixed.y + r * (x * std::sin(theta) + y * std::cos(theta))};
        };
        auto at = position(1., {});
        const ReferencePose first{scale * std::cos(angle), scale * std::sin(angle), at.x, at.y};
        const auto end = position(1., start);
        const auto common =
            Homography::translate(-152, 88) * Homography::rotate(-.61, {22, 37}) * Homography::scale(1.31, 1.31);
        Reference a, b;
        a.pose = first;
        auto p = Project::create(160, 120, 144, 3);
        a.id = p.drawings()[1].id;
        b.id = p.drawings()[2].id;
        auto historical = a;
        historical.pose = {};
        historical.warp = common * first.matrix();
        historical.warp.m[4] = std::nextafter(historical.warp.m[0], 2.);
        auto placed = a.transformed(historical.warp * first.matrix().inverse());
        require(placed.warp == Homography{}, "Rounded rotation became a residual warp");
        for (double t : {0., .25, 1. / 3., .5, .8, 1.}) {
            const auto expected = position(t, start);
            auto [left, right] = inbetween_poses(first, {}, t);
            check(left.map(start), expected);
            check(right.map(end), expected);
            check(left.map(fixed), fixed);
            auto registered = register_inbetween(p, p.active_id(), {historical, b.transformed(common)}, t);
            check(registered[0].matrix().map(start), expected);
            check(registered[1].matrix().map(end), expected);
        }
        auto skew = Homography::scale(1., 1.00001);
        skew.m[2] = 1.e8;
        auto warped = b.transformed(skew);
        require(warped.warp == skew && registration_basis(warped).warp == skew, "Nonuniform scale was discarded");
    }
    auto [a, b] = inbetween_poses({1., 1e-11, 240., -130.}, {}, .5);
    check(a.map(start), {start.x + 120., start.y - 65.});
    check(b.map({start.x + 240., start.y - 130.}), a.map(start));
}
void table(const fs::path& settings) {
    inbetween_trajectory();
    auto p = Project::create(80, 60, 144, 3);
    const std::array ids{p.drawings()[1].id, p.drawings()[2].id};
    p.reference(ids, ReferenceScope::Drawing);
    auto refs = p.references(ReferenceScope::Drawing);
    auto start = refs;
    auto box = TransformBox::rectangle(3, 5, 55, 34);
    // Keep reading perspective placements saved in older sessions.
    auto changed = box.drag(Handle::TopLeft, {3, 5}, {7, 10}, {}, BoxMode::Points).value();
    for (auto& r : refs)
        r = r.transformed(changed.content);
    auto invalid = refs;
    invalid.back().warp.m.fill(0.);
    refused([&] { p.configure_references(invalid); }, "singular group accepted");
    require(p.references(ReferenceScope::Drawing) == start, "partial group publication");
    require(p.configure_references(refs), "group edit not applied");
    auto version = SessionArchive::save(p, {}, settings, false).get();
    require(version.error.empty() && SessionArchive::finish(p, version), "save reference geometry");
    auto reopened = SessionArchive::read(settings);
    auto restored = reopened.project.references(ReferenceScope::Drawing);
    require(restored.size() == 2 && restored.front().matrix() == refs.front().matrix(),
            "reference map lost in recovery");
    std::vector<PreviewPixel> pixels(80 * 60), sheet(80 * 60);
    sheet[19 * 80 + 27] = {100, 30, 55, 255};
    ReferenceView ref{80, 60, sheet};
    ref.warp = {{1, 0, 5, 0, 1, 3, 0, 0, 1}};
    ref.options.effective_opacity_percent = 100;
    ref.high_quality = false;
    layer_references(pixels, {0, 0, 80, 60}, std::span(&ref, 1));
    require(pixels[22 * 80 + 32].a && !pixels[19 * 80 + 27].a, "CPU composite ignored the reference projection");
}
}  // namespace
int main() try {
    Temporary t;
    handles();
    bitmap();
    projected_selection();
    movement_grid();
    sparse_line_tiles();
    lines();
    save_during_transform(t.path);
    resize_bounds(t.path);
    table(t.path / "project.msgpack");
    std::cout << "Perspective handles, correction samples, vector cuts and light table passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
