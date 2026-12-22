#include "retas/document.hpp"
#include "retas/layer_plane.hpp"
#include "retas/vector_geometry.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <iostream>
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
void raster_maps() {
    for (const int depth : {1, 2, 8, 16, 24, 32, 64})
        for (const int kind : {28, 29, 30, 31}) {
            auto data = make_document(3, 2, depth);
            auto& image = *data.layers[0].planes[0].raster;
            std::array<std::uint64_t, 6> values;
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 3; ++x) {
                    const auto i = y * 3 + x;
                    values[i] = depth == 1    ? std::uint64_t(i % 2)
                                : depth == 2  ? std::uint64_t((i + 1) % 4)
                                : depth == 64 ? 0x0000112233445500ull + std::uint64_t(i)
                                : depth == 8  ? 0x20ull + std::uint64_t(i)
                                              : 0x00001200ull + std::uint64_t(i);
                    selection_detail::store_raw_pixel(image, x, y, values[i]);
                }
            const auto origin = data.layers[0].common.position;
            Document d(data);
            d.region_selection = rectangle_selection({1, 0, 2, 2});
            d.transform_page(kind);
            const auto& output = *d.data.layers[0].planes[0].raster;
            check(output.width == (kind >= 30 ? 2 : 3) && output.height == (kind >= 30 ? 3 : 2),
                  "page operation updates native raster dimensions");
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 3; ++x) {
                    const int dx = kind == 28   ? 2 - x
                                   : kind == 30 ? y
                                   : kind == 31 ? 1 - y
                                                : x,
                              dy = kind == 29   ? 1 - y
                                   : kind == 30 ? 2 - x
                                   : kind == 31 ? x
                                                : y;
                    const auto input = values[y * 3 + x], expected = depth == 2 && input == 1 ? 0 : input;
                    check(selection_detail::raw_pixel(output, dx, dy) == expected,
                          "seven-depth page map preserves full raw sample with native2bit normalization");
                }
            check(d.data.layers[0].common.position == origin &&
                      d.region_selection.state == SelectionLayerState::Cleared && d.can_undo(),
                  "page transform preserves position Lengths, rebuilds selection and appends history");
            d.set_visibility(0, {}, false);
            d.undo();
            check(d.data.base.width() == 3 && d.data.base.height() == 2 && !d.data.layers[0].common.flags[1] &&
                      d.region_selection.bounds == Rect{1, 0, 2, 2},
                  "inverse page Undo preserves later visibility and restores selection after geometry");
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 3; ++x) {
                    const auto value = values[y * 3 + x];
                    check(selection_detail::raw_pixel(*d.data.layers[0].planes[0].raster, x, y) ==
                              (depth == 2 && value == 1 ? 0 : value),
                          "native inverse Undo does not resurrect undefined2bit samples");
                }
            d.redo();
            check(d.region_selection.state == SelectionLayerState::Cleared && !d.data.layers[0].common.flags[1],
                  "page Redo reexecutes geometry after Select and preserves live properties");
            const auto reopened = decode_cel(encode_cel(d.data));
            const auto saved_pixel = reopened.layers[0].planes[0].raster->pixel(0, 0),
                       live_pixel = d.data.layers[0].planes[0].raster->pixel(0, 0);
            check(reopened.base.width() == d.data.base.width() &&
                      (live_pixel.a ? saved_pixel == live_pixel : saved_pixel.a == 0),
                  "page result saves and reopens with native canonical transparent-tile optimization");
        }
    for (int kind : {28, 29, 30, 31}) {
        Document empty(make_document(300, 2));
        empty.transform_page(kind);
        check(empty.data.layers[0].planes[0].raster->tiles.empty(), "missing source blocks remain unallocated");
    }
    auto sparse = make_document(300, 2);
    selection_detail::store_raw_pixel(*sparse.layers[0].planes[0].raster, 0, 0, 0x00ffffff);
    Document mapped(sparse);
    mapped.transform_page(28);
    check(mapped.data.layers[0].planes[0].raster->tiles.size() == 2,
          "allocated default source block writes both crossed destination blocks");
}
void origins_and_failure() {
    for (const double reference : {-7.0, std::numeric_limits<double>::quiet_NaN()}) {
        auto physical = make_document(144, 288);
        physical.base.frame_mode = 1;
        physical.base.lengths[0] = {1, 3, 72};
        physical.base.lengths[1] = {2, 3, reference};
        Document p(physical);
        p.transform_page(30);
        check(p.data.base.lengths[0].reference == 72 && p.data.base.lengths[1].reference == 72 &&
                  p.data.base.width() == 288 && p.data.base.height() == 144,
              "rotation uses conditional native Length assignment for physical units");
        p.undo();
        check(p.data.base.lengths[0].value == 1 && p.data.base.lengths[1].value == 2 &&
                  p.data.base.lengths[1].reference == 72,
              "inverse rotation retains normalized live Length reference");
        physical.base.frame_mode = 0;
        physical.base.lengths[4].reference = 300;
        physical.base.lengths[5].reference = 200;
        Document f(physical);
        f.transform_page(30);
        check(f.data.base.lengths[4].reference == 300 && f.data.base.lengths[5].reference == 72,
              "frame Length copies consume original dimensions and preserve destination reference independently");
    }
    for (const auto sizes : {std::array{5, 2, -1}, std::array{4, 3, 1}}) {
        auto data = make_document(sizes[0], 3);
        auto& owner = data.layers[0];
        owner.common.width = sizes[1];
        owner.planes[0].common.width = sizes[1];
        owner.planes[0].raster.emplace(sizes[1], 3, 32, 144);
        Document d(data);
        d.transform_page(28);
        check(d.data.layers[0].common.x == sizes[0] - sizes[1] + sizes[2],
              "horizontal owner origin retains mixed-parity correction");
    }
    auto data = make_document(5, 4);
    Layer text;
    text.family = 0x40000800;
    text.common.width = 2;
    text.common.height = 1;
    text.common.x = 7;
    text.common.y = 9;
    data.layers.push_back(text);
    LayerCreateOptions options;
    options.family = 0x40001000;
    auto frame = make_layer(data.base, options);
    frame.common.width = 2;
    frame.common.height = 2;
    frame.common.x = 0;
    frame.common.y = 0;
    data.layers.push_back(frame);
    Document d(data);
    d.transform_page(28);
    check(d.data.layers[1].common.x == 7 && d.data.layers[1].common.y == 9,
          "Text owner restores its serialized position after page mirror");
    check(d.data.layers[2].common.x == 2 && d.data.base.lengths[2].value == 4 && d.data.base.lengths[2].unit == 0,
          "Frame SetPoint applies mirror delta to quantized page origin");
    d.undo();
    check(d.data.base.lengths[2].value == 2, "inverse mirror retains native pixel-origin normalization");
    auto invalid = make_document(3, 2);
    invalid.layers.push_back(invalid.layers[0]);
    invalid.layers.back().planes[0].opaque = true;
    Document bad(invalid);
    const auto original = encode_cel(bad.data);
    bool failed{};
    try {
        bad.transform_page(31);
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed && !bad.can_undo() && encode_cel(bad.data) == original,
          "late opaque owner rejects entire page transform atomically");
    std::stop_source stop;
    stop.request_stop();
    failed = false;
    try {
        d.transform_page(30, stop.get_token());
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed && d.can_redo(), "cancelled page preparation retains existing history");
}
void vector_reflection() {
    auto data = decode_cel(retas_test::vector_line_fixture());
    auto archive = decode_vector_line_archive(data.layers[0]);
    const auto original = archive.vertices[0].value;
    // A real orphan model retains its saved cache even though its SC/Vertex
    // coordinates pass through the affine primitive stage.
    auto orphan = archive.models[0];
    orphan.index = 7;
    orphan.value.line = -1;
    orphan.value.subcurves = {7};
    orphan.value.scalars = {1, 2, 3, 4, 5, 6, 7, 8};
    archive.models.push_back(orphan);
    archive.vertices.push_back({7, {16, 32, {7}}, {}});
    archive.vertices.push_back({8, {48, 32, {7}}, {}});
    archive.subcurves.push_back({7, {7, 8, 32, 16, 7, {}}, {}});
    archive.high_water[0] = 8;
    archive.high_water[2] = archive.high_water[3] = 7;
    data.layers[0].specific = encode_vector_line_archive(archive);
    Document d(data);
    d.transform_page(28);
    const auto output = decode_vector_line_archive(d.data.layers[0]);
    check(output.vertices[0].value.x == 512 - original.x && output.vertices[0].value.y == original.y,
          "vector mirror uses raw16 integer offscreen center");
    const auto found = std::ranges::find(output.models, 7, &VectorPoolRecord<VectorModelCurve>::index);
    check(found != output.models.end() && found->value.scalars == orphan.value.scalars,
          "nonempty orphan MC cache remains native-unchanged");
    check(output.lines[0].value.half_width_bits == archive.lines[0].value.half_width_bits,
          "reflection preserves positive line width magnitude");
    auto paint = decode_cel(retas_test::vector_paint_fixture());
    const auto before = decode_vector_paint_archive(paint.layers[0]);
    Document p(paint);
    p.transform_page(28);
    const auto after = decode_vector_paint_archive(p.data.layers[0]);
    check(after.base.models[0].value.targets[0] == before.base.models[0].value.targets[1] &&
              after.base.models[0].value.target_kinds[0] == before.base.models[0].value.target_kinds[1],
          "negative determinant swaps MC side pointers and their kinds");
    check(after.loops[0].value.members[0].selector == !before.loops[0].value.members[0].selector &&
              after.regions[0].value.outer.members[0].selector == !before.regions[0].value.outer.members[0].selector,
          "reflection reverses standalone and embedded loop direction");
}
}  // namespace
int main() {
    try {
        raster_maps();
        origins_and_failure();
        vector_reflection();
        std::cout << checks << " page geometry checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Page geometry check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
