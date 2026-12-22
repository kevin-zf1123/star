#include "vector_load_expectations.hpp"
#include "vector_joint_line_fixture.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/vector_eraser_stroke.hpp"
#include "retas/stylos_pen.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/layer_plane.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/tools/vector/vector_eraser_stroke.hpp"
#include "vector_line_color_cut_fixture.hpp"
#include "../src/vector/render/vector_square_mask_render.hpp"
#include <iostream>
#include <cstdlib>
#include <new>

namespace stroke_alloc {
bool watched{};
std::size_t large{}, cancel_at{};
std::stop_source* cancel{};
}  // namespace stroke_alloc
void* operator new(std::size_t n) {
    if (stroke_alloc::watched && n >= 1024 * 1024) {
        ++stroke_alloc::large;
        if (stroke_alloc::cancel && stroke_alloc::large == stroke_alloc::cancel_at)
            stroke_alloc::cancel->request_stop();
    }
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}

namespace {
using namespace retas;
using namespace retas::vector_eraser_stroke_detail;
using vector_mask_detail::StrokeSample;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
Layer source() {
    return decode_cel(lcol_oracle::fixture(32, 1, false)).layers[0];
}
void stylos_platform_corner() {
    auto data = make_document(64, 64, 32, 144);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    data.layers[0].common.flags[2] = 1;
    Document source(std::move(data));
    LineToolSettings width;
    width.pen_width_px = 1;
    // Each short target stays inside a pixel on a different side of the bend.
    for (auto p : {VectorFaceVertex{10, 10}, VectorFaceVertex{7, 11}}) {
        LineCurveToolSession line(source, VectorLineCurveKind::Line, width, 0xffff000000000000ull, false);
        check(line.begin_raw({double(p.x * 16 + 4), double(p.y * 16 + 8)}).accepted &&
                  line.release_endpoint_raw({double(p.x * 16 + 12), double(p.y * 16 + 8)}).performed,
              "eraser corner target");
    }
    const std::array<VectorFaceVertex, 8> pen_positions{
        {{128, 112}, {128, 112}, {128, 136}, {128, 152}, {158, 403}, {458, 377}, {28, 432}, {200, 400}}};
    std::vector<VectorEraserStrokeSample> samples;
    for (auto p : pen_positions)
        samples.push_back({{double(p.x) / 16, double(p.y) / 16}, 1});
    EraserSettings settings;
    settings.vector_eraser_type = 1;
    settings.width_px = 2;
    settings.pattern_raw = 1;
    settings.pressure_on = false;
    settings.sync_view_scale = false;
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        VectorEraserStrokeView view;
        view.input_platform = platform;
        const auto frozen = prepare_vector_eraser_stroke(source.data, settings, samples, view);
        const bool mac = platform == StylosInputPlatform::MacI386;
        check(frozen.mask.test(10, 10) == mac && frozen.mask.test(7, 11) != mac,
              "host corner fit selects opposite sides of the eraser mask");
        Document doc(source.data);
        const auto targets = stylos_vector_eraser_targets(doc.data);
        const auto result = execute_stylos_vector_eraser(doc, settings, samples, view, targets);
        check(result.history_recorded && result.erased_lines == 1, "Whole eraser removes exactly one target");
        const auto saved = encode_cel(doc.data);
        const auto layer = decode_cel(saved).layers.front();
        const auto remaining = vector_line_plane_references(layer.planes[layer.current_plane]);
        check(remaining == std::vector<int>{mac ? 1 : 0}, "saved child retains the correct line for its host");
        doc.undo();
        check(decode_vector_line_archive(doc.data.layers.front()).lines.size() == 2,
              "eraser undo restores both targets");
        doc.redo();
        check(vector_line_plane_references(*doc.data.active_plane()) == remaining,
              "eraser redo restores the host result");
    }
}
void stylos_detail_plane() {
    for (bool detail_first : {false, true})
        for (bool hit_vector : {false, true}) {
            auto data = decode_cel(joint_oracle::fixture(joint_oracle::cases.at(1).source, 32));
            auto& owner = data.layers.at(0);
            auto detail = make_plane(owner, 0x11240001);
            detail.common.flags[2] = 1;
            const int x = hit_vector ? 4 : 24, y = hit_vector ? 8 : 24;
            selection_detail::store_raw_pixel(*detail.raster, x * 8, y * 8, 1);
            selection_detail::store_raw_pixel(*detail.raster, 1, 1, 1);
            const auto reference = *detail.raster;
            const auto index = detail_first ? std::size_t{} : owner.planes.size();
            owner.planes.insert(owner.planes.begin() + index, std::move(detail));
            if (detail_first)
                ++owner.current_plane;
            Document doc(std::move(data));
            const auto read = [&]() -> const Raster& { return *doc.data.layers.at(0).planes.at(index).raster; };
            EraserSettings settings;
            settings.width_px = 4;
            settings.vector_eraser_type = 1;
            const std::array<VectorEraserStrokeSample, 1> click{{{{double(x), double(y)}, 1}}};
            auto result =
                execute_stylos_vector_eraser(doc, settings, click, {}, stylos_vector_eraser_targets(doc.data));
            if (!result.error.empty())
                throw std::runtime_error(result.error);
            check(result.history_recorded && result.storage_changed && result.erased_lines == unsigned(hit_vector) &&
                      !read().pixel(x * 8, y * 8).a && read().pixel(1, 1).a,
                  "marked detail receives the same eraser mask in stored order");
            doc.undo();
            check(read().same_pixels(reference) && !doc.can_undo() &&
                      decode_vector_line_archive(doc.data.layers[0]).lines.size() == 2,
                  "one mixed Undo restores both detail ink and vector lines");
            doc.redo();
            check(!read().pixel(x * 8, y * 8).a && read().pixel(1, 1).a &&
                      decode_vector_line_archive(doc.data.layers[0]).lines.size() == 2 - hit_vector,
                  "one mixed Redo restores both target outcomes");
        }
    for (int backing = 0; backing < 3; ++backing) {
        auto data = decode_cel(joint_oracle::fixture(joint_oracle::cases.at(1).source, 32));
        auto& owner = data.layers.front();
        auto detail = make_plane(owner, 0x11240001);
        detail.common.flags[2] = 1;
        if (backing)
            detail.raster->tiles[{0, 0}] = std::make_shared<Bytes>(8192, 0);
        if (backing == 2)
            selection_detail::store_raw_pixel(*detail.raster, 1, 1, 1);
        owner.planes.push_back(std::move(detail));
        Document doc(std::move(data));
        EraserSettings settings;
        settings.width_px = 4;
        settings.vector_eraser_type = 1;
        const std::array<VectorEraserStrokeSample, 1> click{{{{24, 24}, 1}}};
        const auto e = execute_stylos_vector_eraser(doc, settings, click, {}, stylos_vector_eraser_targets(doc.data));
        check(e.history_recorded && e.performed == (backing != 0) && e.storage_changed == (backing == 1) &&
                  e.erased_lines == 0,
              "detail history is bound before the native block transfer");
        const auto& r = *doc.data.layers[0].planes.back().raster;
        check(r.tiles.contains({0, 0}) == (backing == 2), "detail erase optimizes allocated empty blocks");
        doc.undo();
        check(doc.can_redo(), "empty detail transfer still supplies one undo item");
    }
}
void stylos_square_stamp_spacing() {
    // Between the second and third candidate centers the accumulated path
    // runs over the bend. Its length since the last stamp is 14.50041055 px.
    vector_render_detail::StoredLinePlane plane;
    VectorLineSpan first;
    first.start = {80 * 16, 80 * 16};
    first.end = {61 * 16, 69 * 16};
    first.control = {1128, 1192};
    first.linear = first.fixed_width = true;
    first.half_width = 800;
    first.bounds = {61 * 16 - 801, 69 * 16 - 801, 80 * 16 + 802, 80 * 16 + 802};
    auto second = first;
    second.start = first.end;
    second.control = {1016, 1152};
    second.end = {66 * 16, 75 * 16};
    second.bounds = {61 * 16 - 801, 69 * 16 - 801, 66 * 16 + 802, 75 * 16 + 802};
    plane.model_bounds[0] = first.bounds;
    plane.line_bounds = {first.bounds};
    plane.lines.strokes.push_back({0, 0, {first, second}});
    VectorRenderContext context{160, 160, 1, 144, 16, {}, VectorBounds{0, 0, 160, 160}, 1};
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        const auto rendered = vector_render_detail::render_stylos_square_mask_1x(plane, context, {}, {}, platform);
        int extra_pixels = 0;
        for (int y = 0; y < 160; ++y)
            for (int x = 0; x < 160; ++x) {
                const bool common =
                    (x >= 30 && x < 130 && y >= 30 && y < 130) || (x >= 17 && x < 117 && y >= 22 && y < 122);
                const bool extra =
                    !common && platform == StylosInputPlatform::MacI386 && x >= 16 && x < 116 && y >= 25 && y < 125;
                if (rendered.mask.test(x, y) != (common || extra))
                    throw std::runtime_error("unexpected bit in the three-center Square mask");
                extra_pixels += extra;
            }
        check(extra_pixels == (platform == StylosInputPlatform::MacI386 ? 139 : 0),
              "100 px square at fifteen-percent spacing uses the native host distance conversion");
    }
    VectorLineSpan pressure;
    pressure.start = {512, 512};
    pressure.control = {536, 512};
    pressure.end = {560, 512};
    pressure.linear = true;
    pressure.half_width = 200;
    pressure.width_nodes = {{0, .8f}, {1, .8f}};
    pressure.bounds = {351, 351, 722, 674};
    plane.model_bounds[0] = pressure.bounds;
    plane.line_bounds = {pressure.bounds};
    plane.lines.strokes = {{0, 0, {pressure}}};
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        const auto mask = vector_render_detail::render_stylos_square_mask_1x(plane, context, {}, {}, platform);
        check(mask.mask.test(41, 32) && mask.mask.test(44, 32) == (platform == StylosInputPlatform::MacI386),
              "multiplying a 25 px diameter by 0.8f rounds before the 15 percent interval on Mac");
    }
}
void stylos_square_pressure_gesture() {
    joint_oracle::Graph g;
    g.vertices = {{0, 496, 512, {0}, {}}, {1, 496, 528, {0}, {}}};
    g.subs = {{0, 0, 1, 496, 520, 0, {}, {}}};
    g.models = {{0, {0}, 0, 3, {496, 512, 497, 529}, {488, 504, 505, 537}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41000000, 0xffff000000000000ull, {488, 504, 505, 537}, {}}};
    g.planes = {{{0, 1}, {0}, {0}}};
    g.high_water = {1, -1, 0, 0, -1, 0};
    auto source = decode_cel(joint_oracle::fixture(g, 32));
    source.dga = true;
    source.layers[0].planes[0].common.flags[2] = 1;
    EraserSettings settings;
    settings.pattern_raw = 0;
    settings.pressure_on = 1;
    settings.width_px = 25;
    settings.vector_eraser_type = 1;
    settings.sync_view_scale = 0;
    std::vector<VectorEraserStrokeSample> samples;
    for (int x = 20; x <= 23; ++x)
        for (int repeat = 0; repeat < 2; ++repeat)
            samples.push_back({{double(x), 32}, .8f});
    samples.insert(samples.end(), 6, VectorEraserStrokeSample{{23, 32}, .8f});
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        Document doc(source);
        VectorEraserStrokeView view;
        view.input_platform = platform;
        StylosStrokePreview preview(source.layers[0], source.base, settings, view, samples.front());
        std::optional<Raster> held;
        for (std::size_t i = 1; i < samples.size(); ++i)
            if (auto update = preview.move({samples[i].client, samples[i].pressure, false}))
                held = std::move(*update);
        const bool mac = platform == StylosInputPlatform::MacI386;
        check(held && bool(held->pixel(31, 22).a) == mac,
              "held Square preview uses the native pressure-scaled spacing");
        const auto result =
            execute_stylos_vector_eraser(doc, settings, samples, view, stylos_vector_eraser_targets(doc.data));
        check(result.error.empty() &&
                  vector_line_plane_references(*decode_cel(encode_cel(doc.data)).active_plane()).empty() == mac,
              "the public Whole eraser reaches the line at x=31 only on Mac");
        if (mac) {
            doc.undo();
            check(vector_line_plane_references(*doc.data.active_plane()) == std::vector<int>{0},
                  "Undo restores the erased edge line");
            doc.redo();
            check(vector_line_plane_references(*doc.data.active_plane()).empty(), "Redo erases the same edge line");
        }
    }
}
void stylos_marked_planes() {
    const auto& source = joint_oracle::cases.at(1).source;
    const std::array<VectorEraserStrokeSample, 1> click{{{{4, 8}, 1}}};
    {
        const auto bytes = joint_oracle::fixture(source, 32);
        auto data = decode_cel(bytes);
        auto other = std::move(decode_cel(bytes).layers.front());
        other.common.flags[2] = 0;
        other.common.flags[3] = 1;
        other.planes.front().common.flags[3] = 1;
        auto archive = decode_vector_line_archive(other);
        archive.models.front().value.flags |= 0x10000u;
        other.specific = encode_vector_line_archive(archive);
        data.layers.front().common.runtime_operable = true;
        for (auto& child : data.layers.front().planes)
            child.common.runtime_operable = true;
        data.layers.push_back(std::move(other));
        Document doc(std::move(data));
        doc.application_vector_selection_flags = 0x120;
        doc.set_region_selection(rectangle_selection({0, 0, 30, 30}));
        EraserSettings settings;
        settings.width_px = 4;
        settings.vector_eraser_type = 1;
        const auto targets = stylos_vector_eraser_targets(doc.data);
        const auto result = execute_stylos_vector_eraser(doc, settings, click, {}, targets);
        check(targets.size() == 2 && result.history_recorded && result.erased_lines == 1,
              "two plane erasure with an active vector indication");
        doc.undo();
        const auto& peer = doc.data.layers.at(1);
        check(!peer.common.flags[3] && !peer.planes.front().common.flags[3] &&
                  !(decode_vector_line_archive(peer).models.front().value.flags & 0x10000u),
              "each VecDraw item refreshes active indications before the next plane replays");
        doc.redo();
        check(decode_vector_line_archive(doc.data.layers.front()).lines.size() == 1,
              "redo uses the per-plane opposite items");
    }

    {
        vector_render_detail::StoredLinePlane plane;
        VectorLineSpan s;
        s.start = {512, 512};
        s.control = {520, 512};
        s.end = {528, 512};
        s.linear = s.fixed_width = true;
        s.half_width = 160;
        s.bounds = {351, 351, 690, 674};
        plane.model_bounds[0] = s.bounds;
        plane.line_bounds = {s.bounds};
        plane.lines.strokes.push_back({0, 0, {s}});
        VectorRenderContext context{64, 64, 1, 144, 16, {}, VectorBounds{0, 0, 64, 64}, 1};
        const auto mask =
            vector_render_detail::render_stylos_square_mask_1x(plane, context, {}, {}, StylosInputPlatform::Win32);
        check(mask.mask.test(41, 32) && !mask.mask.test(42, 32),
              "15 percent square spacing skips the second one-pixel move");
    }
    for (bool swap_order : {false, true}) {
        Document doc(decode_cel(joint_oracle::fixture(source, 32)));
        auto& layer = doc.data.layers[0];
        if (swap_order)
            std::swap(layer.planes[0], layer.planes[1]);
        auto& missed = layer.planes[swap_order ? 0 : 1];
        const auto original_color = decode_vector_line_archive(layer).lines[1].value.color;
        missed.common.color = 0xffffaabbccddeeffull;
        layer.current_plane = swap_order ? 0 : 1;
        EraserSettings settings;
        settings.width_px = 4;
        settings.vector_eraser_type = 1;
        const auto targets = stylos_vector_eraser_targets(doc.data);
        check(targets == std::vector<std::size_t>{0, 1}, "Stylos eraser visits marked planes in stored order");
        const auto result = execute_stylos_vector_eraser(doc, settings, click, {}, targets);
        if (!result.error.empty())
            throw std::runtime_error(result.error);
        check(result.history_recorded && result.erased_lines == 1 &&
                  decode_vector_line_archive(doc.data.layers[0]).lines.size() == 1,
              "whole eraser processes selected sibling independently of current plane");
        doc.undo();
        const auto restored = decode_vector_line_archive(doc.data.layers[0]);
        check(restored.lines.size() == 2 && !doc.can_undo(), "single Undo restores compound eraser");
        const auto expected = swap_order ? original_color : 0xffffaabbccddeeffull;
        check(restored.lines[1].value.color == expected, "an earlier hit binds history to later missed planes only");
        doc.redo();
        check(decode_vector_line_archive(doc.data.layers[0]).lines.size() == 1, "redo restores compound erasure");
    }
    {
        auto graph = joint_oracle::cases.front().source;
        graph.lines[0].bounds = {64, 128, 64, 128};
        graph.lines[1].bounds = {0, 96, 336, 160};
        Document doc(decode_cel(joint_oracle::fixture(graph, 32)));
        EraserSettings settings;
        settings.width_px = 4;
        settings.vector_eraser_type = 1;
        const auto targets = stylos_vector_eraser_targets(doc.data);
        auto result = execute_stylos_vector_eraser(doc, settings, click, {}, targets);
        check(result.storage_changed && !result.history_recorded && !doc.can_undo() && !doc.modified() &&
                  decode_vector_line_archive(doc.data.layers[0]).lines.size() == 1,
              "zero-area erasure changes only live storage on a fresh drawing");
        const std::array<VectorEraserStrokeSample, 1> next{{{{16, 8}, 1}}};
        result = execute_stylos_vector_eraser(doc, settings, next, {}, targets);
        check(result.history_recorded && decode_vector_line_archive(doc.data.layers[0]).lines.empty(),
              "positive damage binds retained peer");
        doc.undo();
        check(decode_vector_line_archive(doc.data.layers[0]).lines.size() == 2,
              "undo inside the next history window recovers geometry from the pre-erasure peer");
    }
    {
        Document invalid(decode_cel(joint_oracle::fixture(source, 32)));
        invalid.transact("older", [](DocumentData& data) { data.layers[0].common.name = {0x41}; });
        invalid.undo();
        invalid.data.layers[0].planes[1].common.resolution += 1;
        const auto before = encode_cel(invalid.data);
        const auto result =
            execute_stylos_vector_eraser(invalid, {}, click, {}, stylos_vector_eraser_targets(invalid.data));
        check(!result.handled && invalid.can_redo() && !invalid.can_undo() && encode_cel(invalid.data) == before,
              "invalid secondary plane geometry preserves the source and its redo branch");
    }
    {
        auto data = decode_cel(joint_oracle::fixture(source, 32));
        data.layers.push_back(make_document(8, 8, 32, 72).layers.front());
        Document doc(std::move(data));
        EraserSettings settings;
        settings.width_px = 4;
        settings.vector_eraser_type = 1;
        const auto result =
            execute_stylos_vector_eraser(doc, settings, click, {}, stylos_vector_eraser_targets(doc.data), {},
                                         [&](const DocumentData&) { doc.data.layers[1].common.name = {0x58}; });
        check(!result.handled && !doc.can_undo() && doc.data.layers[1].common.name == Bytes{0x58} &&
                  decode_vector_line_archive(doc.data.layers[0]).lines.size() == 2,
              "reentrant sibling edit survives rejected eraser publication");
    }
    Document doc(decode_cel(joint_oracle::fixture(source, 32)));
    auto& owner = doc.data.layers[0];
    for (auto& p : owner.planes)
        p.common.flags[2] = 0;
    check(stylos_vector_eraser_targets(doc.data).empty(), "unmarked drawing does not fall back to the current line");
    owner.planes[1].common.flags[2] = 1;
    owner.planes[1].common.flags[0] = 2;
    check(stylos_vector_eraser_targets(doc.data) == std::vector<std::size_t>{1},
          "native collector skips exactly lock value one");
    owner.planes[0].common.opacity_mode = 4;
    owner.planes[0].common.flags[1] = 0;
    owner.planes[0].common.flags[0] = 1;
    check(stylos_vector_eraser_targets(doc.data) == std::vector<std::size_t>{0},
          "alpha-edit current plane overrides sibling collection");
}
void input_packets() {
    auto owner = source();
    EraserSettings settings;
    settings.width_px = 4;
    std::uint64_t work{};
    const std::array<VectorEraserStrokeSample, 5> samples{
        {{{0, 8}, .2}, {{8, 8}, .4}, {{16, 8}, .6}, {{24, 8}, .8}, {{32, 8}, 1}}};
    const auto fixed = accepted_packets(owner, settings, samples, {}, {work, {}});
    const std::array<int, 6> expected{192, 256, 358, 435, 486, 512};
    check(fixed.size() == expected.size(),
          "five-point averaging and pending2 defer initial geometry until the third distinct move");
    for (std::size_t i = 0; i < fixed.size(); ++i)
        check(fixed[i].point == VectorFaceVertex{expected[i], 128} && fixed[i].pressure == 1 &&
                  fixed[i].mode == (i == 0                  ? 1
                                    : i + 1 == fixed.size() ? 2
                                                            : 0),
              "fixed ERAS release replays four inputs before its final mode2 packet");
    settings.pressure_on = true;
    const auto variable = accepted_packets(owner, settings, samples, {}, {work, {}});
    const std::array<unsigned, 6> pressure{0x3f000000, 0x3ecccccd, 0x3eb851ec, 0x3e8f5c29, 0x3e23d70a, 0};
    for (std::size_t i = 0; i < variable.size(); ++i)
        check(variable[i].point == fixed[i].point && std::bit_cast<unsigned>(variable[i].pressure) == pressure[i],
              "pressure release consumes literal zero rather than the supplied release pressure");
    const std::array<VectorEraserStrokeSample, 1> click{{{{-1.9, -1.1}, 1}}};
    settings.pressure_on = false;
    const auto a = accepted_packets(owner, settings, click, {}, {work, {}});
    check(a.front().mode == 1 && a.back().mode == 2 && a.back().point != a.front().point,
          "negative click nudge and final raw2 produce an actual nondegenerate native short path");
    VectorEraserStrokeView view;
    view.drawable_origin = {20, 30};
    view.mapper.zoom_units = 8192;
    owner.common.x = 3;
    owner.common.y = 4;
    const std::array<VectorEraserStrokeSample, 1> shifted{{{{30, 42}, .5}}};
    const auto b = accepted_packets(owner, settings, shifted, view, {work, {}});
    check(b.front().point.x >= 32 && b.front().point.x <= 34 && b.front().point.y == 32,
          "floating view map subtracts drawable and owner origins before floor raw16");
}
void native_signals() {
    std::uint64_t work{}, storage{};
    const std::array<StrokeSample, 3> input{
        {{{100, 100}, 0, 0, 1, 0}, {{116, 100}, 1, 0, 0, 0}, {{132, 117}, 0, 0, 2, 0}}};
    const auto steps = vector_mask_detail::sample_stroke_packets(input, {}, storage, {work, {}});
    check(steps.front().prune_point == VectorFaceVertex{100, 100} && steps.front().anchor_serial == -1,
          "5CCD20 mode1 stores native prune point before the first selected-window early return");
    check(steps.back().emitted.size() == 2 && steps.back().emitted[0].last.mode == 4 &&
              steps.back().emitted[1].first.mode == 4,
          "selected packets clone pressure-critical mode4 after5CAE40 marks the raw chain");
    check(steps.back().anchor_serial == 2 && steps.back().prune_point == VectorFaceVertex{116, 100},
          "terminal updates anchor serial while preserving the prior corner prune coordinate");
    auto owner = source();
    EraserSettings settings;
    settings.pressure_on = true;
    const std::array<VectorEraserStrokeSample, 6> samples{{{{0, 8}, 1.2e-16},
                                                           {{8, 8}, .125 + 5 * 0x1p-26},
                                                           {{16, 8}, .25},
                                                           {{24, 8}, .375},
                                                           {{32, 8}, .5},
                                                           {{40, 8}, .2}}};
    const auto packets = accepted_packets(owner, settings, samples, {}, {work, {}});
    check(packets.size() > 1 && std::bit_cast<unsigned>(packets[1].pressure) == 0x3e800001,
          "newest-to-oldest PC53 pressure sum preserves the native one-ulp tie break before F32 averaging");
}
void parameter_packets() {
    std::uint64_t work{};
    const auto budget = vector_probe_detail::Budget{work, {}};
    check(pressure_parameter({{0, 0}, {}, {32, 8}, true}, {16, 1000}, budget) == .5f,
          "5956D0 linear width inversion uses only the major axis without on-curve distance certification");
    const auto t = pressure_parameter({{0, 10}, {0, 0}, {0, 8}, false}, {999, 7}, budget);
    check(std::bit_cast<unsigned>(t) == 0x3f6eae99,
          "5956D0 quadratic width inversion preserves the first native major-axis root");
}
void preview_order() {
    auto owner = source();
    const std::array<StrokeSample, 4> input{
        {{{0, 0}, 1, 0, 1, 0}, {{16, 6}, 1, 0, 0, 0}, {{32, 0}, 1, 0, 0, 0}, {{48, 6}, 1, 0, 2, 0}}};
    std::uint64_t work{}, storage{};
    const auto steps = vector_mask_detail::sample_stroke_packets(input, {}, storage, {work, {}});
    const auto& actions = steps.back().actions;
    using K = vector_mask_detail::StrokeActionKind;
    check(actions.size() == 5 && actions[0].kind == K::ClearPreview && actions[1].kind == K::ClearPreview &&
              actions[2].kind == K::Main && actions[3].kind == K::Preview && actions[4].kind == K::Main,
          "terminal-batch consumes preserve native clear/clear/main/preview/terminal-main action sequence");
    const auto actual = temporary_stroke(owner, 32, false, input, {}, {}, {});
    VectorLineArchive literal;
    literal.high_water = {7, -1, 4, 1, -1, 2};
    literal.vertices = {{3, {0, 0, {2}}, {}}, {4, {24, 3, {2, 4}}, {}}, {7, {48, 6, {4}}, {}}};
    literal.subcurves = {{2, {3, 4, 16, 6, 1, {}}, {}}, {4, {4, 7, 32, 0, 1, {}}, {}}};
    VectorModelCurve m;
    m.flags = 2;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    m.subcurves = {2, 4};
    m.scalars = {0, 0, 49, 7, -32, -32, 81, 39};
    literal.models = {{1, m, {}}};
    literal.lines = {{0, {{{1, 1}}, 0x42000000, 0xffff000000000000ull, {-32, -32, 81, 39}}, {}}};
    check(
        encode_vector_line_archive(actual.graph) == encode_vector_line_archive(literal) &&
            actual.dirty == VectorBounds{-33, -33, 82, 40},
        "preview first occupies V5/V6 SC3 MC2 before terminal main createsV7 SC4; released complete sparse graph and dirty match native literal");
    Writer t, l, p;
    lcol_oracle::refs(t, {3, 4, 7});
    lcol_oracle::refs(t, {1});
    lcol_oracle::refs(l, {0});
    p.section(t.data);
    p.section(l.data);
    check(actual.owner.planes[0].specific == p.data && actual.owner.specific == encode_vector_line_archive(literal) &&
              actual.owner.runtime_vector_high_water[0] == 7 && actual.owner.runtime_vector_high_water[2] == 4 &&
              actual.owner.runtime_vector_high_water[3] == 1,
          "interleaved auxiliary destruction publishes exact real owner lists and allocator runtimeH");
    auto d = decode_cel(lcol_oracle::fixture(32, 1, false));
    d.layers[0] = actual.owner;
    auto cel = encode_cel(d);
    check(encode_cel(decode_cel(cel)) == retas_test::load_expectation::file(cel),
          "interleaved main-preview-terminal complete TempPen CEL survives reopen");
    auto pressure_input = input;
    pressure_input[1].pressure = .8f;
    pressure_input[2].pressure = .6f;
    pressure_input[3].pressure = .4f;
    const auto variable = temporary_stroke(owner, 32, true, pressure_input, {}, {}, {});
    auto width_literal = literal;
    width_literal.high_water[1] = 11;
    width_literal.models[0].value.flags = 0;
    width_literal.subcurves[0].value.scales = {4, 5, 6};
    width_literal.subcurves[1].value.scales = {9, 10, 11};
    width_literal.scales = {{4, {0x3f800000, 0}, {}},           {5, {0x3f4ccccd, 0x3f15f61a}, {}},
                            {6, {0x3f333333, 0x3f800000}, {}},  {9, {0x3f333333, 0}, {}},
                            {10, {0x3f19999a, 0x3ed413cd}, {}}, {11, {0x3ecccccd, 0x3f800000}, {}}};
    // Independent major-axis roots: SC2 x=32t-8t² at16 gives2-sqrt2;
    // SC4 x=24+16t+8t² at32 gives sqrt2-1. Midpoint length width=.7.
    check(
        encode_vector_line_archive(variable.graph) == encode_vector_line_archive(width_literal) &&
            variable.dirty == VectorBounds{-33, -33, 81, 40},
        "interleaved variable preview allocates temporary Scale7/8 before terminal Scale9/10/11 and preserves native critical-chain consumption with complete literal");
}
void material_packets() {
    auto owner = source();
    std::uint64_t work{};
    EraserSettings settings;
    const std::array<VectorEraserStrokeSample, 5> points{
        {{{0, 8}, .2}, {{8, 8}, .4}, {{16, 8}, .6}, {{24, 8}, .8}, {{32, 8}, 1}}};
    const auto fixed = accepted_packets(owner, settings, points, {}, {work, {}});
    const auto a = temporary_stroke(owner, 32, false, fixed, {}, {0, work}, {});
    check(a.graph.vertices.size() == 2 && a.graph.models.size() == 1 && a.graph.subcurves.size() == 1 &&
              a.graph.scales.empty() && a.graph.crosspoints.empty() && a.graph.lines.size() == 1,
          "5CA950 deeply retires both auxiliary Lines while keeping fixed main geometry");
    const auto& sc = a.graph.subcurves.front().value;
    const auto& m = a.graph.models.front().value;
    check(sc.control_x == 352 && sc.control_y == 128 && m.flags == 2 && m.subcurves.size() == 1,
          "straight-looking main span remains native quadratic with arithmetic midpoint control");
    check(a.graph.vertices[0].value.x == 192 && a.graph.vertices[1].value.x == 512 &&
              a.graph.lines[0].value.color == 0xffff000000000000ull,
          "main source keeps delayed start and final endpoint with actual opaque-black LC");
    check(a.owner.family == 0x20000200 && a.owner.planes[0].family == 0x21210001 &&
              vector_line_plane_topology(a.owner.planes[0]).lines == std::vector<int>{0},
          "temporary main Line is a real typed owner rather than artificial Paint topology");
    const auto stored = vector_render_detail::decode_stored_line_planes(a.owner);
    check(stored.size() == 1 && stored[0].lines.strokes.size() == 1,
          "actual stored source validates complete MC SC profile CP and intrusive owner links");
    check(a.dirty.left < a.graph.lines[0].value.archived_bounds.left ||
              a.dirty.bottom > a.graph.lines[0].value.archived_bounds.bottom,
          "auxiliary incremental cache contributes to final dirty beyond the main full cache");
    settings.pressure_on = true;
    const auto variable = accepted_packets(owner, settings, points, {}, {work, {}});
    const auto p = temporary_stroke(owner, 32, true, variable, {}, {0, work}, {});
    const std::array<unsigned, 6> parameters{0, 0x3e4ccccd, 0x3f04cccd, 0x3f426666, 0x3f6b3333, 0x3f800000},
        pressures{0x3f000000, 0x3ecccccd, 0x3eb851ec, 0x3e8f5c29, 0x3e23d70a, 0};
    check(p.graph.scales.size() == 6 && p.graph.models[0].value.flags == 0,
          "variable main span retains critical pressure chain rather than endpoint-only interpolation");
    for (std::size_t i = 0; i < 6; ++i)
        check(p.graph.scales[i].value.parameter_bits == parameters[i] &&
                  p.graph.scales[i].value.scale_bits == pressures[i],
              "critical width node payload matches independent major-axis parameter and F32 smoothing literal");
    // Independent complete released TempPen pool literal. Aux SC0..3 and
    // Scale0..7 existed first, so surviving source identities remain sparse.
    VectorLineArchive literal;
    literal.high_water = {6, 13, 4, 1, -1, 2};
    literal.vertices = {{5, {192, 128, {4}}, {}}, {6, {512, 128, {4}}, {}}};
    for (int i = 0; i < 6; ++i)
        literal.scales.push_back({8 + i, {pressures[std::size_t(i)], parameters[std::size_t(i)]}, {}});
    literal.subcurves = {{4, {5, 6, 352, 128, 1, {8, 9, 10, 11, 12, 13}}, {}}};
    VectorModelCurve model;
    model.line = 0;
    model.targets = {-1, -1};
    model.crosspoints = {-1, -1};
    model.subcurves = {4};
    model.scalars = {192, 128, 513, 129, 176, 112, 529, 145};
    literal.models = {{1, model, {}}};
    VectorLine line;
    line.members = {{1, 1}};
    line.half_width_bits = 0x42000000;
    line.color = 0xffff000000000000ull;
    line.archived_bounds = {176, 112, 529, 145};
    literal.lines = {{0, line, {}}};
    check(
        encode_vector_line_archive(p.graph) == encode_vector_line_archive(literal) &&
            p.dirty == VectorBounds{175, 111, 530, 146},
        "complete sparse TempPen graph and auxiliary incremental dirty match literal cache/pool/ownership/profile bytes");
    Writer top, links, plane;
    top.i32(2);
    top.i32(5);
    top.i32(6);
    top.i32(1);
    top.i32(1);
    links.i32(1);
    links.i32(0);
    plane.section(top.data);
    plane.section(links.data);
    check(p.owner.planes[0].specific == plane.data && p.owner.specific == encode_vector_line_archive(literal),
          "released TempLayer real Vert topology and main LC references match complete literal wire");
    auto reopen = decode_cel(lcol_oracle::fixture(32, 1, false));
    reopen.layers[0] = p.owner;
    const auto cel = encode_cel(reopen);
    check(encode_cel(decode_cel(cel)) == retas_test::load_expectation::file(cel),
          "frozen temporary main Line archive survives actual CEL reopen");
    const std::array<StrokeSample, 3> corner{{{{0, 0}, 1, 0, 1, 0}, {{16, 0}, 1, 0, 0, 0}, {{32, 17}, 1, 0, 2, 0}}};
    const auto c = temporary_stroke(owner, 32, false, corner, {}, {}, {});
    check(c.graph.models.size() == 2 && c.graph.subcurves.size() == 2,
          "accuracy4 native normalized-angle .707 branch splits an acute change that8/32 callers keep");
    check(c.graph.subcurves[0].value.control_x == 8 && c.graph.subcurves[0].value.control_y == 0 &&
              c.graph.subcurves[1].value.control_x == 24 && c.graph.subcurves[1].value.control_y == 8,
          "corner emits two native midpoint controls without polyline normalization");
    check(c.graph.crosspoints.size() == 2 && c.graph.models[0].value.flags == 2 && c.graph.models[1].value.flags == 2 &&
              c.graph.models[0].value.crosspoints[1] >= 0 && c.graph.models[1].value.crosspoints[0] >= 0,
          "new main MC visits its shared start Vertex once and rebuilds both adjacent native CPs");
    const std::array<unsigned, 14> start{0, 2,  0,          0,  0xfffffff8, 21, 0,
                                         0, 28, 0xffffffe2, 34, 0xffffffe5, 39, 0xffffffea},
        end{2, 0, 0, 0, 15, 0xffffffe0, 22, 0xffffffe0, 28, 0xffffffe2, 0, 0, 16, 31};
    check(c.graph.crosspoints[0].value.words == start && c.graph.crosspoints[1].value.words == end,
          "native shared corner CP retains independent fourteen-word arc controls and unmarked flags");
    (void)vector_render_detail::decode_stored_line_planes(c.owner);
    check(true, "corner complete source profile and persistent attachment validation passes");
    const std::array<StrokeSample, 3> forty_five{{{{0, 0}, 1, 0, 1, 0}, {{16, 0}, 1, 0, 0, 0}, {{32, 16}, 1, 0, 2, 0}}};
    const auto d = temporary_stroke(owner, 32, false, forty_five, {}, {}, {});
    check(d.graph.models.size() == 1 && d.graph.subcurves[0].value.control_x == 16 &&
              d.graph.subcurves[0].value.control_y == 0,
          "F32 normalized45-degree dot exceeds strict .707 and keeps the quadratic control");
    const std::array<StrokeSample, 3> wide{{{{0, 0}, 1, 0, 1, 0}, {{64, 0}, 1, 0, 0, 0}, {{128, 136}, 1, 0, 2, 0}}};
    const auto coarse = temporary_stroke(owner, 32, false, wide, {8, 96}, {}, {});
    check(coarse.graph.models.size() == 1 && coarse.graph.subcurves[0].value.control_x == 64 &&
              coarse.graph.subcurves[0].value.control_y == 0,
          "shared accuracy8 caller skips the lowaccuracy normalized-angle branch");
}
void native_width_constructor() {
    auto owner = source();
    const std::array<StrokeSample, 5> packets{{{{160, 134}, 1, 0, 1, 0},
                                               {{176, 135}, .25, 0, 0, 0},
                                               {{177, 135}, .5, 0, 0, 0},
                                               {{261, 151}, 0, 0, 0, 0},
                                               {{261, 151}, 0, 0, 2, 0}}};
    const auto temp = temporary_stroke(owner, 32, true, packets, {0, 64}, {}, {}, true);
    const auto curve = std::ranges::find(temp.graph.subcurves, 3, &VectorPoolRecord<VectorSubcurve>::index);
    check(curve != temp.graph.subcurves.end() && curve->value.scales.size() == 2,
          "shared native545A40 coalesces new equal terminal t1 without creating a third width node");
    const auto first = std::ranges::find(temp.graph.scales, curve->value.scales[0],
                                         &VectorPoolRecord<VectorLineScale>::index),
               last = std::ranges::find(temp.graph.scales, curve->value.scales[1],
                                        &VectorPoolRecord<VectorLineScale>::index);
    check(first->value.parameter_bits == 0 && first->value.scale_bits == 0x3f800000 &&
              last->value.parameter_bits == 0x3f800000 && last->value.scale_bits == 0x3e800000,
          "hand-derived B at endpoint t1 is retained at pressure.25 instead of replaced by terminal interpolation.375");
    check(temp.owner.specific == encode_vector_line_archive(temp.graph),
          "shared constructor reduced graph is encoded from live node ownership");
    (void)vector_render_detail::decode_stored_line_planes(temp.owner);
    check(true, "native reduced Temp width profile is accepted by actual stored-Line consumer");
}

void guards() {
    auto owner = source();
    const std::array<StrokeSample, 2> samples{{{{0, 0}, 1, 0, 1, 0}, {{32, 0}, 1, 0, 2, 0}}};
    std::stop_source stop;
    stop.request_stop();
    bool hit = false;
    try {
        (void)temporary_stroke(owner, 32, false, samples, {}, {}, stop.get_token());
    } catch (const std::exception&) {
        hit = true;
    }
    check(hit, "temporary stroke honors cancellation before allocator publication");
    hit = false;
    try {
        (void)temporary_stroke(owner, 32, false, samples, {}, {retas::capacity::bytes, 0}, {});
    } catch (const std::length_error&) {
        hit = true;
    }
    check(hit, "temporary stroke shares cumulative storage guards with geometry and endpoint allocators");
}
DocumentData empty_expected(const DocumentData& input, int scale_h = 1) {
    auto d = input;
    Writer h, b, o, top, lc, p;
    for (int v : {1, scale_h, -1, -1, -1, -1})
        h.i32(v);
    h.u8(0xb4);
    for (int i = 0; i < 6; ++i)
        b.section({});
    b.u8(0xb5);
    o.section(h.data);
    o.section(b.data);
    o.u8(0xb6);
    top.i32(0);
    top.i32(0);
    top.u8(0xa1);
    lc.i32(0);
    lc.u8(0xb2);
    p.section(top.data);
    p.section(lc.data);
    p.u8(0xc3);
    d.layers[0].specific = o.data;
    d.layers[0].planes[0].specific = p.data;
    return d;
}
std::array<VectorEraserStrokeSample, 5> baseline() {
    return {{{{0, 8}, .2}, {{8, 8}, .4}, {{16, 8}, .6}, {{24, 8}, .8}, {{32, 8}, 1}}};
}
void public_mask() {
    auto d = decode_cel(lcol_oracle::fixture(32, 1, false));
    const auto before = encode_cel(d);
    auto points = baseline();
    EraserSettings s;
    s.pattern_raw = 1;
    s.width_px = 4;
    const auto frozen = prepare_vector_eraser_stroke(d, s, points);
    check(frozen.mask.width() == 64 && frozen.mask.height() == 32 && frozen.radius16 == 32 && frozen.mask_scale == 1 &&
              frozen.accepted_samples == 6,
          "public preparation owns actual page-sized depth1 carrier with native radius and accepted release packets");
    bool same = true;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            const bool literal = (y == 6 && x >= 11 && x <= 32) || (y >= 7 && y <= 9 && x >= 10 && x <= 33) ||
                                 (y == 10 && x >= 12 && x <= 32);
            same &= frozen.mask.test(x, y) == literal;
        }
    check(
        same,
        "public TempPen to actual1x Circle raster matches every independent complete mask pixel including unequal endpoint caps");
    check(frozen.bounds == Rect{8, 4, 27, 7} && encode_cel(d) == before,
          "unclamped raw dirty trace projection and immutable source survive public preparation");
    s.pressure_on = true;
    const auto variable = prepare_vector_eraser_stroke(d, s, points);
    check(
        variable.mask.test(12, 8) && !variable.mask.test(31, 9) && variable.mask.test(31, 8),
        "actual native critical pressure profile tapers the released Circle mask instead of fixed-width or bounding-box approximation");
    VectorEraserStrokeView view;
    view.mapper.zoom_units = 8192;
    s.pressure_on = false;
    s.sync_view_scale = true;
    check(prepare_vector_eraser_stroke(d, s, points, view).radius16 == 16,
          "view-synchronous width retains native F32 radius store");
    view.alt = true;
    check(prepare_vector_eraser_stroke(d, s, points, view).radius16 == 4,
          "Alt quarters the already view-scaled Circle radius");
    view = {};
    view.physical_width = true;
    s.sync_view_scale = false;
    s.width_mm = 1;
    check(std::bit_cast<unsigned>(prepare_vector_eraser_stroke(d, s, points, view).radius16) == 0x42356ad6,
          "physical width converts half millimeters through same-DPI raw16 native F32 radius");
    auto offset = d;
    offset.layers[0].common.x = -5;
    offset.layers[0].common.y = 3;
    for (auto& q : points) {
        q.client.x -= 5;
        q.client.y += 3;
    }
    const auto local = prepare_vector_eraser_stroke(offset, s, points, view);
    const auto plain = prepare_vector_eraser_stroke(d, s, baseline(), view);
    bool equal = true;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            equal &= local.mask.test(x, y) == plain.mask.test(x, y);
    check(equal && local.bounds == plain.bounds,
          "nonzero owner origin is subtracted before raw16 and cancels from carrier-local Circle drawing");
}
template <class Expected> bool mask_literal(const BinaryMask& mask, Expected expected) {
    for (int y = 0; y < mask.height(); ++y)
        for (int x = 0; x < mask.width(); ++x)
            if (mask.test(x, y) != expected(x, y))
                return false;
    return true;
}
void owner_carriers() {
    for (int depth : {32, 64})
        for (auto size : std::array<std::array<int, 2>, 3>{{{20, 16}, {48, 24}, {80, 48}}}) {
            auto source = decode_cel(lcol_oracle::fixture(depth, 1, false));
            source.layers[0].common.width = size[0];
            source.layers[0].common.height = size[1];
            source.layers[0].common.x = -5;
            source.layers[0].common.y = 3;
            auto points = baseline();
            for (auto& q : points) {
                q.client.x -= 5;
                q.client.y += 3;
            }
            EraserSettings settings;
            settings.pattern_raw = 0;
            settings.width_px = 4;
            settings.vector_eraser_type = 1;
            const auto mask = prepare_vector_eraser_stroke(source, settings, points);
            check(mask.mask.width() == std::max(size[0], source.base.width()) &&
                      mask.mask.height() == std::max(size[1], source.base.height()) &&
                      mask_literal(mask.mask, [](int x, int y) { return x >= 10 && x <= 33 && y >= 6 && y <= 9; }),
                  "fresh Temp retains page dimensions and expands for larger translated owners");
            Document d(source);
            const auto wanted = empty_expected(source);
            const auto result = execute_vector_eraser_stroke(d, settings, points);
            check(result.handled && result.performed && result.history_recorded &&
                      encode_cel(d.data) == encode_cel(wanted),
                  "non-page eraser Whole publishes exact independently constructed empty graph");
            const auto image = d.data.composite(depth);
            for (int y = 0; y < image.height; ++y)
                for (int x = 0; x < image.width; ++x)
                    check(image.pixel(x, y).a == 0, "non-page erased owner whole RGBA is transparent");
            check(encode_cel(decode_cel(encode_cel(d.data))) == retas_test::load_expectation::file(encode_cel(wanted)),
                  "non-page eraser CEL reopens exactly");
            d.undo();
            check(retas_test::typed_equal(d.data, source), "non-page eraser Undo restores typed graph");
            d.redo();
            check(retas_test::typed_equal(d.data, wanted), "non-page eraser Redo restores typed empty graph");
        }
}
void minimum_masks() {
    auto d = decode_cel(lcol_oracle::fixture(32, 1, false));
    const auto before = encode_cel(d);
    const auto h = d.layers[0].runtime_vector_high_water;
    EraserSettings s;
    s.pattern_raw = 1;
    s.width_px = 1;
    VectorEraserStrokeView view;
    view.minimum_width_on = true;
    // Original H8 stays in the saved source gates. The effective H9.6 cap
    // has n=1: (192,137)/(191,118) and (512,118)/(512,137).
    const auto fixed = prepare_vector_eraser_stroke(d, s, baseline(), view);
    check(mask_literal(fixed.mask,
                       [](int x, int y) { return y == 7 ? (x >= 11 && x <= 32) : y == 8 && (x >= 12 && x <= 32); }),
          "Circle minimum1x clamps actual cap/body widths and matches complete native raw16 mask literal");
    check(fixed.radius16 == 8 && fixed.bounds == Rect{10, 6, 23, 3},
          "minimum changes drawing width while radius and trace dirty retain original TempPen width stores");
    s.width_px = 4;
    s.pressure_on = true;
    const auto variable = prepare_vector_eraser_stroke(d, s, baseline(), view);
    // Initial H16 retains its n2 cap; all interior quantized edges occupy
    // rows7/8. The final pressure0 endpoint is clamped back to H9.6.
    check(
        mask_literal(variable.mask, [](int x, int y) { return (y == 7 || y == 8) && x >= 11 && x <= 32; }),
        "Circle minimum keeps actual six-node pressure profile and floors the released zero-pressure end with complete literal mask");
    s.pressure_on = false;
    s.sync_view_scale = true;
    view.mapper.zoom_units = 8192;
    view.alt = true;
    auto points = baseline();
    for (auto& q : points) {
        q.client.x *= 2;
        q.client.y *= 2;
    }
    const auto scaled = prepare_vector_eraser_stroke(d, s, points, view);
    check(scaled.radius16 == 4 &&
              mask_literal(scaled.mask,
                           [](int x, int y) { return y == 7 ? (x >= 11 && x <= 32) : y == 8 && (x >= 12 && x <= 32); }),
          "global minimum applies after native view and Alt radius stores without changing geometry mapping");
    s.width_px = 1;
    s.sync_view_scale = false;
    view.mapper.zoom_units = 4096;
    auto shifted = baseline();
    for (auto& q : shifted)
        q.client.y = 8.375;
    view.minimum_width_on = false;
    const auto off = prepare_vector_eraser_stroke(d, s, shifted, view);
    view.minimum_width_on = true;
    const auto on = prepare_vector_eraser_stroke(d, s, shifted, view);
    check(off.radius16 == 2 && mask_literal(off.mask, [](int, int) { return false; }),
          "subpixel H2 Circle without minimum has a genuinely empty native quantized polygon");
    check(
        on.radius16 == 2 &&
            mask_literal(on.mask,
                         [](int x, int y) { return y == 7 ? (x >= 11 && x <= 32) : y == 8 && (x >= 12 && x <= 32); }),
        "minimum turns the same original subpixel source into the exact9.6-floor mask without rewriting requested width");
    check(encode_cel(d) == before && d.layers[0].runtime_vector_high_water == h,
          "minimum preparation leaves complete source CEL and runtime allocator state immutable");
}
void minimum_release() {
    const auto source = decode_cel(lcol_oracle::fixture(32, 1, false));
    const auto before = encode_cel(source), wanted = encode_cel(empty_expected(source));
    auto points = baseline();
    for (std::size_t i = 0; i < points.size(); ++i)
        points[i].client = {-24 + double(i) * 16, 8.375};
    EraserSettings s;
    s.pattern_raw = 1;
    s.width_px = 1;
    VectorEraserStrokeView view;
    view.alt = true;
    for (int mode : {0, 1, 2}) {
        s.vector_eraser_type = mode;
        Document miss(source);
        const auto r0 = execute_vector_eraser_stroke(miss, s, points, view);
        check(r0.handled && !r0.performed && !r0.history_recorded && !miss.can_undo() &&
                  encode_cel(miss.data) == before,
              "minimumOFF subpixel mask creates no release mutation or history in all three modes");
        view.minimum_width_on = true;
        Document hit(source);
        const auto r1 = execute_vector_eraser_stroke(hit, s, points, view);
        check(r1.handled && r1.performed && r1.history_recorded && encode_cel(hit.data) == wanted,
              "minimumON actual9.6-floor mask reaches exact complete native deep deletion in all three modes");
        check(encode_cel(decode_cel(wanted)) == retas_test::load_expectation::file(wanted) &&
                  hit.data.composite().pixel(10, 8).a == 0 && source.composite().pixel(10, 8).a != 0,
              "minimum release reopens complete literal CEL and erases actual target RGBA");
        hit.undo();
        check(retas_test::typed_equal(hit.data, decode_cel(before)) && !hit.can_undo(),
              "minimum gesture Undo restores exact original CEL once");
        hit.redo();
        check(retas_test::typed_equal(hit.data, decode_cel(wanted)) && !hit.can_redo(),
              "minimum gesture Redo restores exact floor-enabled result once");
        view.minimum_width_on = false;
    }
}
void square_masks() {
    auto d = decode_cel(lcol_oracle::fixture(32, 1, false));
    const auto before = encode_cel(d);
    const auto h = d.layers[0].runtime_vector_high_water;
    EraserSettings s;
    s.pattern_raw = 0;
    s.width_px = 4;
    // 537240 uses width=max(1,trunc(2*halfRadius)), left=trunc(center)-width/2.
    // Default spacing1 passes each Bresenham pixel center12..32 at y8.
    const auto fixed = prepare_vector_eraser_stroke(d, s, baseline());
    check(mask_literal(fixed.mask, [](int x, int y) { return y >= 6 && y <= 9 && x >= 10 && x <= 33; }),
          "Square actual main LC stamps every raw16 center with complete width4 RectFill mask literal");
    check(fixed.radius16 == 32 && fixed.bounds == Rect{8, 4, 27, 7} && fixed.accepted_samples == 6,
          "Square keeps native TempPen radius, release sampling and unclamped trace bounds");
    VectorEraserStrokeView view;
    view.minimum_width_on = true;
    const auto minimum = prepare_vector_eraser_stroke(d, s, baseline(), view);
    check(mask_literal(minimum.mask, [](int x, int y) { return y >= 6 && y <= 9 && x >= 10 && x <= 33; }),
          "Square1x bypasses global minimum preference and retains identical full mask");
    s.pressure_on = true;
    const auto variable = prepare_vector_eraser_stroke(d, s, baseline(), view);
    check(
        mask_literal(variable.mask,
                     [](int x, int y) { return y == 7 ? (x >= 11 && x <= 12) : y == 8 && (x >= 11 && x <= 32); }),
        "Square consumes actual six-node pressure profile: first width2 stamp then width1 interior and released zero endpoint");
    s.pressure_on = false;
    s.sync_view_scale = true;
    view.mapper.zoom_units = 8192;
    view.alt = true;
    auto points = baseline();
    for (auto& q : points) {
        q.client.x *= 2;
        q.client.y *= 2;
    }
    const auto scaled = prepare_vector_eraser_stroke(d, s, points, view);
    check(scaled.radius16 == 4 && mask_literal(scaled.mask, [](int x, int y) { return y == 8 && x >= 12 && x <= 32; }),
          "Square honors view and Alt radius stores while minimum preference leaves width1 stamps unfloored");
    s.sync_view_scale = false;
    view = {};
    view.physical_width = true;
    s.width_mm = 1;
    const auto physical = prepare_vector_eraser_stroke(d, s, baseline(), view);
    check(std::bit_cast<unsigned>(physical.radius16) == 0x42356ad6 &&
              mask_literal(physical.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 10 && x <= 34; }),
          "Square physical millimeter radius is stored once before SDK width5 and integer-centered RectFill");
    view = {};
    auto negative = baseline();
    for (auto& q : negative)
        q.client.x -= 16;
    const auto clipped = prepare_vector_eraser_stroke(d, s, negative, view);
    check(mask_literal(clipped.mask, [](int x, int y) { return y >= 6 && y <= 9 && x <= 17; }),
          "Square negative raw centers draw actual clipped stamps rather than shifting geometry to the page edge");
    auto offset = d;
    offset.layers[0].common.x = -5;
    offset.layers[0].common.y = 3;
    auto shifted = baseline();
    for (auto& q : shifted) {
        q.client.x -= 5;
        q.client.y += 3;
    }
    const auto local = prepare_vector_eraser_stroke(offset, s, shifted, view);
    check(mask_literal(local.mask, [](int x, int y) { return y >= 6 && y <= 9 && x >= 10 && x <= 33; }) &&
              local.bounds == fixed.bounds,
          "Square mapping subtracts nonzero owner origin once and draws the complete carrier-local mask");
    check(encode_cel(d) == before && d.layers[0].runtime_vector_high_water == h,
          "Square preparation preserves complete source CEL and native allocator state");
}
void public_release(int pattern = 1, bool minimum = false, bool pressure_on = false, bool transformed = false) {
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u})
            for (unsigned alias : {0x21210001u, 0x21220001u})
                for (int selector : {0, 1})
                    for (int mode : {0, 1, 2}) {
                        auto source = decode_cel(lcol_oracle::fixture(depth, selector, false));
                        source.layers[0].family = root;
                        source.layers[0].planes[0].family = alias;
                        source.layers[0].common.x = -5;
                        source.layers[0].common.y = 3;
                        const auto before = encode_cel(source), wanted = encode_cel(empty_expected(source));
                        auto points = baseline();
                        for (std::size_t i = 0; i < points.size(); ++i)
                            points[i].client = {-29 + double(i) * 16, 11};
                        EraserSettings settings;
                        settings.pattern_raw = pattern;
                        settings.width_px = 4;
                        settings.pressure_on = pressure_on;
                        settings.vector_eraser_type = mode;
                        VectorEraserStrokeView view;
                        view.minimum_width_on = minimum;
                        if (transformed) {
                            settings.sync_view_scale = true;
                            view.mapper.zoom_units = 8192;
                            view.alt = true;
                            for (auto& q : points) {
                                q.client.x *= 2;
                                q.client.y *= 2;
                            }
                        }
                        Document d(source);
                        d.region_selection = rectangle_selection({0, 0, 64, 32}, {-5, 3}, {64, 32});
                        const auto result = execute_vector_eraser_stroke(d, settings, points, view);
                        if (!result.handled)
                            std::cerr << result.error << '\n';
                        check(
                            result.handled && result.performed && result.storage_changed && result.history_recorded &&
                                result.erased_lines == 1,
                            "actual gesture executes Point/Whole/Trim through one frozen release and one public transaction");
                        check(
                            encode_cel(d.data) == wanted && encode_cel(source) == before,
                            "complete gesture release matches independent MC/SC/Scale/LC/H/real owner/suffix CEL literal and immutable source");
                        const auto reopened = decode_cel(encode_cel(d.data));
                        check(encode_cel(reopened) == retas_test::load_expectation::file(wanted) &&
                                  reopened.composite(depth).pixel(10, 11).a == 0 &&
                                  source.composite(depth).pixel(10, 11).a != 0,
                              "actual released CEL reopens with erased RGBA while source still renders its line");
                        check(d.region_selection.state == SelectionLayerState::Rectangle &&
                                  d.data.layers[0].runtime_vector_high_water[0] == 1 &&
                                  d.data.layers[0].runtime_vector_high_water[1] == 1 &&
                                  d.data.layers[0].runtime_vector_high_water[2] == -1 &&
                                  d.data.layers[0].runtime_vector_high_water[3] == -1 &&
                                  d.data.layers[0].runtime_vector_high_water[4] ==
                                      source.layers[0].runtime_vector_high_water[4] &&
                                  d.data.layers[0].runtime_vector_high_water[5] == -1,
                              "gesture release preserves selection and native sparse pool cursor lifecycle");
                        d.undo();
                        check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo(),
                              "one gesture Undo restores all original line geometry and width bits");
                        d.redo();
                        check(retas_test::typed_equal(d.data, decode_cel(wanted)) && !d.can_redo(),
                              "one gesture Redo restores complete released graph");
                        auto apply = source;
                        const auto direct = apply_vector_eraser_stroke(apply, settings, points, view);
                        check(direct.handled && direct.performed && !direct.history_recorded &&
                                  encode_cel(apply) == wanted,
                              "public data apply consumes identical gesture once without document history");
                    }
}
void public_nohit() {
    auto source = decode_cel(lcol_oracle::fixture(32, 1, false));
    auto a = decode_vector_line_archive(source.layers[0]);
    a.vertices[0].value.x = 160;
    a.vertices[1].value.x = 168;
    a.subcurves[0].value.control_x = 164;
    a.subcurves[0].value.scales.clear();
    a.scales.clear();
    a.high_water[1] = -1;
    a.models[0].value.flags = 3;
    a.models[0].value.scalars = {160, 128, 169, 129, 144, 112, 185, 145};
    a.lines[0].value.half_width_bits = 0x41800000;
    a.lines[0].value.archived_bounds = {144, 112, 185, 145};
    source.layers[0].specific = encode_vector_line_archive(a);
    const auto before = encode_cel(source);
    const std::array<VectorEraserStrokeSample, 1> click{{{{12, 10}, 1}}};
    EraserSettings s;
    s.pattern_raw = 1;
    s.width_px = 4;
    const auto frozen = prepare_vector_eraser_stroke(source, s, click);
    check(!frozen.mask.test(10, 8) && frozen.bounds.x <= 10 && frozen.bounds.y <= 8,
          "actual Circle cap misses target center despite trace bounding-box overlap");
    for (int mode : {0, 1, 2}) {
        s.vector_eraser_type = mode;
        Document d(source);
        const auto r = execute_vector_eraser_stroke(d, s, click);
        check(r.handled && !r.performed && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before,
              "Circle gesture no-hit is determined from actual mask and creates no history in all native modes");
    }
    s.pattern_raw = 0;
    const auto square = prepare_vector_eraser_stroke(source, s, click);
    check(square.mask.test(10, 8), "Square RectFill corner hits the same centerline missed by the actual Circle cap");
    const auto wanted = encode_cel(empty_expected(source, -1));
    for (int mode : {0, 1, 2}) {
        s.vector_eraser_type = mode;
        Document d(source);
        const auto r = execute_vector_eraser_stroke(d, s, click);
        check(
            r.handled && r.performed && r.history_recorded && encode_cel(d.data) == wanted,
            "actual Square mask rather than trace rectangle or Circle substitute consumes entire short target in all three release modes");
        check(encode_cel(decode_cel(wanted)) == retas_test::load_expectation::file(wanted) &&
                  d.data.composite().pixel(10, 8).a == 0 && source.composite().pixel(10, 8).a != 0,
              "Square corner release matches complete literal CEL, reopens and erases actual RGBA");
        d.undo();
        check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo(),
              "Square corner hit Undo restores exact original sparse graph");
        d.redo();
        check(retas_test::typed_equal(d.data, decode_cel(wanted)) && !d.can_redo(),
              "Square corner hit Redo restores exact complete result");
    }
}
void public_paint(int pattern = 1, bool minimum = false) {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u}) {
                auto source = decode_cel(retas_test::vector_paint_fixture(depth, root));
                auto& owner = source.layers[0];
                auto a = decode_vector_paint_archive(owner);
                a.gradnodes[0].value = encode_vector_gradnode({0, 0, {0xde, 0xad}});
                a.border.vertices = {0, 1, 2, 3};
                a.border.models = {0};
                a.border.regions = {0, 1};
                a.loops[0].value.region = 1;
                a.regions.push_back({1, {{{}, 1, {}, {}}, {0}, {}}, {0xea}});
                a.face_high_water[1] = 1;
                a.base.models[0].value.line = 0;
                a.base.models[0].value.scalars = {128, 128, 385, 385, 111, 111, 402, 402};
                a.base.lines = {{0, {{{0, 1}}, 0x41800000, 0xffffffff00000000ull, {111, 111, 402, 402}}, {0xe8}}};
                a.base.high_water[5] = 0;
                Plane p;
                p.family = alias;
                p.common = owner.planes[0].common;
                Writer refs;
                lcol_oracle::refs(refs, {0});
                refs.u8(0xc7);
                p.specific = refs.data;
                owner.planes.push_back(p);
                owner.current_plane = 1;
                owner.specific = encode_vector_paint_archive(a);
                auto expected = source;
                auto literal = a;
                literal.base.models[0].value.line = -1;
                literal.base.lines.clear();
                literal.base.high_water[5] = -1;
                expected.layers[0].specific = encode_vector_paint_archive(literal);
                Writer empty;
                lcol_oracle::refs(empty, {});
                empty.u8(0xc7);
                expected.layers[0].planes[1].specific = empty.data;
                const auto before = encode_cel(source), wanted = encode_cel(retas_test::bound_fields(expected));
                EraserSettings settings;
                settings.pattern_raw = pattern;
                settings.width_px = 4;
                settings.vector_eraser_type = 1;
                VectorEraserStrokeView view;
                view.minimum_width_on = minimum;
                Document d(source);
                const auto r = execute_vector_eraser_stroke(d, settings, baseline(), view);
                check(r.handled && r.performed && r.history_recorded && r.erased_lines == 1,
                      "actual1x tool gesture reaches Paint pure-Line soft deletion and pending Region materialization");
                check(
                    encode_cel(d.data) == wanted && encode_cel(source) == before,
                    "gesture soft deletion matches independent complete Paint Border/SC/MC/Loop/Region/Face/LC literal with preserved side geometry");
                const auto reopened = decode_cel(encode_cel(d.data));
                check(encode_cel(reopened) == wanted &&
                          reopened.composite(depth).pixel(12, 12) == Pixel::rgba8(255, 0, 0) &&
                          reopened.composite(depth).pixel(7, 12).a == 0,
                      "actual Paint gesture CEL reopens preserving red Face while deleting blue exterior outline");
                d.undo();
                check(retas_test::typed_equal(d.data, decode_cel(before)),
                      "Paint gesture Undo restores all outline and side topology");
                d.redo();
                check(retas_test::typed_equal(d.data, decode_cel(wanted)),
                      "Paint gesture Redo restores complete soft-deleted graph");
            }
}
void public_admission(int pattern = 1, bool minimum = false) {
    for (int fault = 0; fault < 6; ++fault) {
        auto data = decode_cel(lcol_oracle::fixture(32, 1, false));
        EraserSettings s;
        s.pattern_raw = pattern;
        s.width_px = 4;
        VectorEraserStrokeView view;
        view.minimum_width_on = minimum;
        if (fault == 0)
            data.layers[0].specific.resize(1);
        if (fault == 1)
            data.layers[0].planes.clear();
        if (fault == 2)
            data.layers[0].common.width = INT32_MAX;
        if (fault == 3) {
            data.layers[0].common.name.resize(2 * 1024 * 1024);
            view.mapper.zoom_units = 0;
        }
        if (fault == 4)
            data.layers[0].common.width = 0;
        if (fault == 5)
            s.pattern_raw = 2;
        Document d(std::move(data));
        const auto wire = d.data.layers[0].specific.size(), name = d.data.layers[0].common.name.size(),
                   children = d.data.layers[0].planes.size();
        stroke_alloc::large = 0;
        stroke_alloc::watched = true;
        const auto r = execute_vector_eraser_stroke(d, s, baseline(), view);
        stroke_alloc::watched = false;
        check(!r.handled && !r.error.empty() && stroke_alloc::large == 0 && !d.can_undo() &&
                  d.data.layers[0].specific.size() == wire && d.data.layers[0].common.name.size() == name &&
                  d.data.layers[0].planes.size() == children,
              "malformed wire, missing plane, unrepresentable width and invalid gesture parameters cannot publish");
    }
    {
        Document d(decode_cel(lcol_oracle::fixture(32, 1, false)));
        d.data.preview.resize(2 * 1024 * 1024, 0x7a);
        d.region_selection = rectangle_selection({0, 0, 64, 32}, {}, {64, 32});
        const auto before = encode_cel(d.data);
        const auto h = d.data.layers[0].runtime_vector_high_water;
        auto points = baseline();
        for (std::size_t i = 0; i < points.size(); ++i)
            points[i].client = {-24 + double(i) * 16, 8};
        EraserSettings s;
        s.pattern_raw = pattern;
        s.width_px = 4;
        VectorEraserStrokeView view;
        view.minimum_width_on = minimum;
        std::stop_source stop;
        stroke_alloc::large = 0;
        stroke_alloc::cancel_at = 2;
        stroke_alloc::cancel = &stop;
        stroke_alloc::watched = true;
        const auto r = execute_vector_eraser_stroke(d, s, points, view, stop.get_token());
        stroke_alloc::watched = false;
        stroke_alloc::cancel = nullptr;
        check(stroke_alloc::large == 2 && stop.stop_requested() && r.cancelled && !r.performed && !r.history_recorded,
              "gesture observes cancellation during release rollback snapshot before public graph publication");
        check(encode_cel(d.data) == before && d.data.layers[0].runtime_vector_high_water == h &&
                  d.region_selection.state == SelectionLayerState::Rectangle && !d.can_undo(),
              "post-entry gesture cancellation preserves complete CEL/poolH/selection/history");
    }
    {
        auto d = decode_cel(lcol_oracle::fixture(32, 1, false));
        const auto before = encode_cel(d);
        EraserSettings s;
        s.pattern_raw = pattern;
        VectorEraserStrokeView view;
        view.minimum_width_on = minimum;
        std::stop_source stop;
        stop.request_stop();
        const auto r = apply_vector_eraser_stroke(d, s, baseline(), view, stop.get_token());
        check(r.cancelled && !r.performed && encode_cel(d) == before,
              "pre-cancelled gesture preparation preserves original document");
    }
}
void public_selection(int pattern = 1, bool minimum = false) {
    auto points = baseline();
    for (std::size_t i = 0; i < points.size(); ++i)
        points[i].client = {-24 + double(i) * 16, 8};
    EraserSettings s;
    s.pattern_raw = pattern;
    s.width_px = 4;
    VectorEraserStrokeView view;
    view.minimum_width_on = minimum;
    for (int state : {2, 3, 4})
        for (int mode : {0, 1, 2}) {
            Document d(decode_cel(lcol_oracle::fixture(32, 1, false)));
            auto selection = rectangle_selection({50, 20, 4, 4}, {}, {64, 32});
            selection.state = SelectionLayerState(state);
            if (state != 2) {
                auto mask = std::make_shared<BinaryMask>(64, 32);
                mask->set(51, 21);
                selection.mask = mask;
            }
            d.region_selection = selection;
            const auto before = encode_cel(d.data);
            s.vector_eraser_type = mode;
            const auto r = execute_vector_eraser_stroke(d, s, points, view);
            check(
                r.handled && !r.performed && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before &&
                    d.region_selection == selection,
                "real selection2/3/4 outside tool gesture clears actual mask and produces no hit/history in each release mode");
        }
    for (int state : {0, 1, 2, 3, 4}) {
        auto source = decode_cel(lcol_oracle::fixture(32, 1, false));
        source.layers[0].common.x = -5;
        source.layers[0].common.y = 3;
        Document d(source);
        const auto before = encode_cel(source), wanted = encode_cel(empty_expected(source));
        auto selection = rectangle_selection({50, 30, 1, 1}, {-10, -4}, {96, 48});
        selection.state = SelectionLayerState(state);
        auto mask = std::make_shared<BinaryMask>(96, 48);
        for (int x = 5; x <= 37; ++x)
            mask->set(x, 15);
        selection.mask = mask;
        d.region_selection = selection;
        auto shifted = points;
        for (auto& p : shifted) {
            p.client.x -= 5;
            p.client.y += 3;
        }
        s.vector_eraser_type = 1;
        const auto r = execute_vector_eraser_stroke(d, s, shifted, view);
        check(
            r.handled && r.performed && r.history_recorded && encode_cel(d.data) == wanted &&
                d.region_selection == selection,
            "selection0/1 bypass dormant bitmap while2/3/4 use actual carrier stray bits and apply owner-selection origin offset exactly once");
        check(mask->test(5, 15) && mask->test(37, 15) && !mask->test(50, 30),
              "gesture cleanup preserves immutable selection carrier bits outside saved logical bounds");
        d.undo();
        check(retas_test::typed_equal(d.data, decode_cel(before)) && d.region_selection == selection,
              "selection-consuming gesture Undo preserves exact captured selection while restoring artwork");
        d.redo();
        check(retas_test::typed_equal(d.data, decode_cel(wanted)) && d.region_selection == selection,
              "selection-consuming gesture Redo preserves captured selection and exact output");
    }
    {
        Document d(decode_cel(lcol_oracle::fixture(32, 1, false)));
        d.region_selection = rectangle_selection({0, 0, 64, 32}, {}, {64, 32});
        const auto before = encode_cel(d.data);
        d.transact("older artwork", [](DocumentData& q) { q.layers[0].common.name = {0x61}; });
        d.undo();
        d.region_selection = rectangle_selection({50, 20, 4, 4}, {}, {64, 32});
        s.vector_eraser_type = 1;
        const auto r = execute_vector_eraser_stroke(d, s, points, view);
        check(r.handled && !r.performed && !r.history_recorded && d.can_redo() && encode_cel(d.data) == before,
              "selection miss leaves an existing Redo branch intact");
    }
    for (int fault : {0, 1, 2}) {
        Document d(decode_cel(lcol_oracle::fixture(32, 1, false)));
        d.region_selection = rectangle_selection({0, 0, 64, 32}, {}, {64, 32});
        if (fault == 0)
            d.region_selection.state = SelectionLayerState::Mask;
        if (fault == 1)
            d.region_selection.carrier_size = {INT32_MAX, 32};
        if (fault == 2)
            d.region_selection.bounds.width = -1;
        const auto original = encode_cel(d.data);
        const auto selected = d.region_selection;
        stroke_alloc::large = 0;
        stroke_alloc::watched = true;
        const auto r = execute_vector_eraser_stroke(d, s, points, view);
        stroke_alloc::watched = false;
        check(
            !r.handled && !r.error.empty() && stroke_alloc::large == 0 && !d.can_undo() &&
                encode_cel(d.data) == original && d.region_selection == selected,
            "missing or malformed selection carrier rejects before allocating temporary geometry and preserves source/history/selection");
    }
    {
        Document d(decode_cel(lcol_oracle::fixture(32, 1, false)));
        d.data.trailing.resize(2 * 1024 * 1024, 0xc5);
        auto mask = std::make_shared<BinaryMask>(10000, 10000);
        d.region_selection = {SelectionLayerState::Mask, {0, 0, 64, 32}, {}, mask, {10000, 10000}};
        const auto prior = encode_cel(d.data);
        const auto r = execute_vector_eraser_stroke(d, s, points, view);
        check(r.handled && !r.performed && r.error.empty() && !d.can_undo() && d.region_selection.mask == mask &&
                  encode_cel(d.data) == prior,
              "an empty selection covering a large carrier preserves drawing and unrelated metadata");
    }
    {
        auto data = decode_cel(lcol_oracle::fixture(32, 1, false));
        auto a = decode_vector_line_archive(data.layers[0]);
        a.layer_suffix.resize(7 * 1024 * 1024, 0xf1);
        data.layers[0].specific = encode_vector_line_archive(a);
        Document d(std::move(data));
        const auto r = execute_vector_eraser_stroke(d, s, points, view);
        check(r.handled && r.performed && d.can_undo() &&
                  decode_vector_line_archive(d.data.layers[0]).layer_suffix == a.layer_suffix,
              "large unrelated layer suffix survives vector erasure");
        d.undo();
        check(decode_vector_line_archive(d.data.layers[0]).layer_suffix == a.layer_suffix &&
                  decode_vector_line_archive(d.data.layers[0]).lines.size() == a.lines.size(),
              "undo restores lines without dropping the large layer suffix");
    }
}
}  // namespace
int main() {
    try {
        stylos_square_stamp_spacing();
        stylos_square_pressure_gesture();
        stylos_platform_corner();
        stylos_detail_plane();
        stylos_marked_planes();
        input_packets();
        native_signals();
        parameter_packets();
        preview_order();
        material_packets();
        native_width_constructor();
        guards();
        public_mask();
        owner_carriers();
        minimum_masks();
        minimum_release();
        square_masks();
        public_release();
        public_release(1, true, true, true);
        public_release(0, false);
        public_release(0, true, true, true);
        public_nohit();
        public_paint();
        public_paint(1, true);
        public_paint(0, true);
        public_admission();
        public_admission(1, true);
        public_admission(0, true);
        public_selection();
        public_selection(1, true);
        public_selection(0, true);
        std::cout << checks << " vector Eraser stroke checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
