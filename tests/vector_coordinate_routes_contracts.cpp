#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_node_flags.hpp"
#include "retas/preview.hpp"
#include "../src/vector/render/vector_square_mask_render.hpp"
#include "retas/vector_eraser_stroke.hpp"
#include "retas/retas_resources.hpp"
#include "../src/vector/vector_native_mask_scope.hpp"
#include "../src/tools/vector/vector_eraser_group.hpp"
#include "../src/vector/geometry/vector_temporary_coordinates.hpp"
#include "../src/document/selection/selection_vector.hpp"
#include "../src/vector/geometry/vector_region_probe.hpp"
#include <iostream>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
void line_output() {
    for (unsigned family : {0x22100000u, 0x24400000u, 0x20000200u})
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_line_fixture(depth, family));
            auto& l = d.layers[0];
            l.common.resolution = 216;
            l.common.x = 4;
            l.common.y = -2;
            l.common.width = l.common.height = 1;
            auto a = decode_vector_line_archive(l);
            a.lines[0].value.color = 0xffffffff00000000ull;
            l.specific = encode_vector_line_archive(a);
            check(!d.has_unrendered_content(), "actual page output admits independent owner DPI and size");
            const auto image = d.composite(depth);
            check(image.pixel(13, 4) == Pixel::rgba8(0, 0, 255),
                  "nonpower DPI and owner translation map to literal page sample");
            const auto byte = d.composite(32);
            for (auto p : {std::array{13, 4}, std::array{0, 0}, std::array{31, 23}})
                check(byte.pixel(p[0], p[1]) == d.composite_pixel(p[0], p[1]),
                      "full and single-pixel direct contexts agree");
            check(decode_cel(encode_cel(d)).composite(depth).same_pixels(image),
                  "direct output survives actual CEL save and reopen");
            for (int opacity : {0, 50, 100}) {
                l.common.opacity = opacity;
                check(!d.has_unrendered_content(), "normal2 direct scalar domain agrees with capability admission");
                (void)render_retas_image_base(d, depth);
                const auto expected = opacity == 0  ? Pixel{}
                                      : depth == 32 ? Pixel::rgba8(0, 0, 255, opacity == 50 ? 127 : 255)
                                                    : Pixel{0, 0, 65535, std::uint16_t(opacity == 50 ? 32767 : 65535)};
                check(d.composite(depth).pixel(13, 4) == expected,
                      "direct normal2 applies typed owner density exactly once");
                check(d.composite(32).pixel(13, 4) == d.composite_pixel(13, 4),
                      "direct owner density agrees in full and single-pixel output");
                auto layered = d;
                auto lower = make_document(d.base.width(), d.base.height()).layers[0];
                lower.planes[0].raster->set_pixel(13, 4, Pixel::rgba8(0, 255, 0));
                layered.layers.insert(layered.layers.begin(), lower);
                const auto over_green = opacity == 0    ? Pixel::rgba8(0, 255, 0)
                                        : opacity == 50 ? Pixel::rgba8(0, 128, 127)
                                                        : Pixel::rgba8(0, 0, 255);
                check(layered.composite(32).pixel(13, 4) == over_green && layered.composite_pixel(13, 4) == over_green,
                      "direct density preserves lower layer with identical straight-over publication");
            }
            l.common.opacity = 100;
            l.runtime_vector_cache_present = false;
            bool rejected{};
            try {
                (void)render_retas_image_base(d, depth);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && d.has_unrendered_content(), "missing direct carrier fails consistently after admission");
        }
}
void paint_output() {
    for (unsigned family : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_paint_fixture(depth, family));
            auto& l = d.layers[0];
            l.common.resolution = 288;
            l.common.x = 4;
            l.common.y = -2;
            l.common.width = l.common.height = 1;
            check(!d.has_unrendered_content(), "mixed Paint owner uses complete direct program");
            const auto image = d.composite(depth);
            check(image.pixel(8, 6) == Pixel::rgba8(255, 0, 0) && image.pixel(20, 20).a == 0,
                  "Face geometry scales and clips on actual page");
            const auto byte = d.composite(32);
            for (auto p : {std::array{8, 6}, std::array{6, 3}, std::array{20, 20}})
                check(byte.pixel(p[0], p[1]) == d.composite_pixel(p[0], p[1]),
                      "Paint full and pixel context retain identical phase");
            auto a = decode_vector_paint_archive(l);
            VectorArchiveGradation g;
            g.flags = 1;
            g.start_x = 279;
            g.start_y = 128;
            g.end_x = 280;
            g.end_y = 128;
            g.stops = {0, 1};
            g.faces = {0};
            a.face_high_water[3] = 1;
            a.face_high_water[4] = 0;
            a.gradations = {{0, encode_vector_gradation(g), {}}};
            a.gradnodes = {{0, encode_vector_gradnode({0xffff00000000ffffull, 0, {}}), {}},
                           {1, encode_vector_gradnode({0xffffffff00000000ull, 0x3f800000, {}}), {}}};
            a.faces[0].value.flags = 2;
            a.faces[0].value.material = 0;
            Writer refs;
            vector_refs(refs, {0});
            vector_refs(refs, {0});
            vector_refs(refs, {});
            l.planes[0].specific = refs.data;
            l.specific = encode_vector_paint_archive(a);
            l.common.x = l.common.y = 0;
            l.common.resolution = 140;
            check(d.composite(32).pixel(18, 12) == Pixel::rgba8(127, 0, 127),
                  "DPI140 reciprocal query resolves raw279/280 boundary with AA2");
            check(d.composite_pixel(18, 12) == Pixel::rgba8(127, 0, 127),
                  "single-pixel gradient uses same reciprocal material query");
        }
}
void masks() {
    RegionSelection s;
    s.state = SelectionLayerState::Mask;
    s.bounds = {100, 100, 1, 1};
    auto backing = std::make_shared<BinaryMask>(5, 6);
    backing->set(2, 3);
    s.mask = backing;
    s.carrier_dpi = 300;
    std::uint64_t work{};
    auto scope = vector_menu_scope_detail::selection(s, {-1, 1}, s.bounds, 200, 300, {work, {}});
    check(scope.mask_bounds == Rect{2, 3, 1, 1} && scope.offset == std::array<int, 2>{-11, 10},
          "disjoint SDK intersection keeps extent and floors scaled negative origin");
    check(scope.point({11, 42}, {work, {}}), "actual mask predicate uses stored reciprocal after DPI mapping");
    CommonElement owner;
    owner.resolution = 200;
    RegionSelection selection;
    selection.state = SelectionLayerState::Mask;
    auto mask = std::make_shared<BinaryMask>(3, 3);
    mask->set(1, 1);
    selection.mask = mask;
    selection.bounds = {0, 0, 3, 3};
    selection.carrier_dpi = 300;
    for (double dpi : {144., 800.}) {
        BinaryMask target(8, 8);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                target.set(x, y);
        vector_eraser_detail::cleanup_region_selection(target, selection, {3, 3}, owner, {0, 0, 3, 3}, 4, {work, {}},
                                                       dpi, 300);
        if (dpi == 144)
            check(target.test(0, 0) && target.test(7, 7),
                  "cleanup skips when destination DPI is lower than actual selection");
        else
            check(!target.test(0, 0) && target.test(2, 2) && target.test(3, 3) && !target.test(4, 4) &&
                      target.test(7, 7),
                  "noninteger800/300 cleanup uses integer factor2 and retains out-of-source pixels");
    }
    const auto page = make_document(32, 24, 32, 100).base;
    owner.x = 3;
    owner.y = -3;
    owner.width = 50;
    owner.height = 10;
    const auto temp = vector_temporary_detail::common(owner, page);
    check(temp.x == 1 && temp.y == -1 && temp.width == 50 && temp.height == 24 && temp.resolution == 100,
          "fresh Temp uses truncation and max of page and owner dimensions");
}
void mixed_region_stencils() {
    auto d = decode_cel(vector_paint_fixture());
    auto a = decode_vector_paint_archive(d.layers[0]);
    for (auto& v : a.base.vertices) {
        v.value.x = v.value.x == 128 ? 48 : 144;
        v.value.y = v.value.y == 128 ? 48 : 144;
    }
    for (auto& m : a.base.models)
        m.value.scalars = {48, 48, 145, 145, 48, 48, 145, 145};
    a.regions[0].value.outer.archived_bounds = {48, 48, 145, 145};
    for (auto& l : a.loops)
        l.value.archived_bounds = {48, 48, 145, 145};
    std::uint64_t work{}, storage{};
    vector_probe_detail::Budget budget{work, {}};
    vector_probe_detail::PaintGraph graph(a, budget);
    BinaryMask carrier(32, 32);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
            carrier.set(x, y);
    for (auto offset : {std::array{0, 0}, std::array{11, -11}}) {
        auto scope = vector_probe_detail::Scope::masked(carrier, 8, offset, {}, budget);
        scope.bitmap_dpi = 100;
        const auto stencil = graph.stencil(a.regions[0].value, scope, 600, storage, budget);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const bool wanted =
                    offset[0] ? (x >= 7 && x < 16 && y >= 9 && y < 19) : (x >= 8 && x < 18 && y >= 8 && y < 18);
                check(
                    stencil.test(x, y) == wanted,
                    "Region stencil separates bbox scale8 from topology scale6 and truncates matrix pixel translation");
            }
        check(graph.matches(a.regions[0].value, scope, true, 600, storage, budget),
              "mixed-DPI original-span Region All accepts complete actual carrier");
    }
}
void ordinary_display() {
    for (unsigned family : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u, 0x20000200u, 0x40004000u, 0x40002000u})
        for (int depth : {32, 64}) {
            auto d = decode_cel(family == 0x40004000   ? vector_ruler_render_fixture(depth)
                                : family == 0x40002000 ? vector_shape_render_fixture(depth)
                                : (family == 0x20000200 || family == 0x22100000 || family == 0x24400000)
                                    ? vector_line_fixture(depth, family)
                                    : vector_paint_fixture(depth, family));
            d.layers[0].common.resolution = 288;
            if (family == 0x21200000u || family == 0x20800000u)
                for (auto& child : d.layers[0].planes)
                    child.common.resolution = 288 * 16;
            auto lower = make_document(d.base.width(), d.base.height()).layers[0];
            lower.planes[0].raster->set_pixel(8, 8, Pixel::rgba8(0, 255, 0));
            d.layers.insert(d.layers.begin(), lower);
            check(PreviewScene(d).render_layers({8, 8, 1, 1}).pixel(8, 8) == PreviewPixel{0, 255, 0, 255},
                  "ordinary mixed-DPI color cache prepares then preserves lower raster");
            d.layers.back().planes[0].common.flags[1] = 0;
            d.layers.back().planes[0].specific = {1, 2, 3};
            bool rejected{};
            try {
                PreviewScene scene(d);
            } catch (const std::exception&) {
                rejected = true;
            }
            check(rejected, "ordinary no-write still validates malformed hidden child");
        }
    using namespace vector_render_detail;
    StoredLinePlane line;
    VectorLineSpan span;
    span.start = {48, 48};
    span.control = {96, 48};
    span.end = {144, 48};
    span.linear = span.fixed_width = span.round_start = span.round_end = true;
    span.half_width = 2;
    span.model_index = 0;
    line.lines.strokes = {{0, 0xffff000000000000ull, {span}}};
    line.line_bounds = {{0, 0, 192, 96}};
    line.model_bounds = {{0, line.line_bounds[0]}};
    VectorRenderContext context{64, 64, 1, 400, 6, {}, VectorBounds{0, 0, 64, 64}, 1};
    const auto image = render_stored_line_square_eraser_mask_4x(line, context);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
            check(image.mask.test(x, y) == (x >= 6 && x < 26 && y >= 6 && y < 10),
                  "noncanonical raw scale6 preserves independent minimum-radius2 square stencil");
}
void shared_copy_matrices() {
    auto target = decode_cel(vector_paint_fixture());
    auto empty = target.layers[0].planes[0];
    Writer lists;
    vector_refs(lists, {});
    vector_refs(lists, {});
    vector_refs(lists, {});
    empty.specific = lists.data;
    target.layers[0].planes.push_back(empty);
    auto payload = target.layers[0];
    payload.planes[1].common.resolution = 1152;
    const auto before = encode_cel(target);
    std::uint64_t bytes = 512ull * 1024 * 1024, work = 128ull * 1024 * 1024;
    bool rejected{};
    try {
        selection_detail::materialize_vector_move(target.layers[0], payload, {0, 1}, {0, 0}, target.base.dpi, bytes,
                                                  work);
    } catch (const std::invalid_argument& e) {
        rejected = std::string(e.what()).find("Plane pointer order") != std::string::npos;
    }
    check(rejected && encode_cel(target) == before,
          "shared Paint copy rejects inconsistent mapped child matrices before geometry publication");
    payload.planes[0].common.resolution = 1152;
    payload.common.resolution = 72;
    auto a = decode_vector_paint_archive(payload);
    a.border.common.resolution = 1152;
    payload.specific = encode_vector_paint_archive(a);
    bytes = 512ull * 1024 * 1024;
    work = 128ull * 1024 * 1024;
    selection_detail::materialize_vector_move(target.layers[0], payload, {0, 1}, {0, 0}, target.base.dpi, bytes, work);
    check(!decode_cel(encode_cel(target)).has_unrendered_content(),
          "shared Paint copy with agreeing nonidentity child matrices publishes renderable geometry");
}
void tool_and_copy() {
    for (int depth : {32, 64}) {
        auto d = decode_cel(vector_line_fixture(depth));
        auto& l = d.layers[0];
        l.common.resolution = 72;
        l.planes[0].common.resolution = 1152;
        Document document(d);
        const auto result = execute_vector_node_flags(document, {true, 1});
        check(result.handled && result.history_recorded && result.changed_nodes == 1,
              "NodeFlags modifies native owner grid independently of document DPI");
        const auto a = decode_vector_line_archive(document.data.layers[0]);
        check((a.models[0].value.flags & 12) == 12, "both physical endpoint flags publish in mixed-DPI owner");
        auto target = decode_cel(vector_line_fixture(depth));
        auto payload = l;
        payload.common.x = 3;
        payload.common.y = -2;
        target.layers[0].common.x = -4;
        target.layers[0].common.y = 5;
        std::uint64_t bytes = 512ull * 1024 * 1024, work = 128ull * 1024 * 1024;
        selection_detail::materialize_vector_move(target.layers[0], payload, {0}, {0, 0}, target.base.dpi, bytes, work);
        const auto copied = decode_vector_line_archive(target.layers[0]);
        check(copied.lines.size() == 2 && copied.lines.back().value.half_width_bits == 0x42000000,
              "public floating writeback scales copied half-width by child DPI ratio2");
        bool found{};
        for (const auto& v : copied.vertices)
            found |= v.value.x == 416 && v.value.y == 112;
        check(found, "floating copy uses raw point2x plus source/destination owner origins");
        check(!decode_cel(encode_cel(target)).has_unrendered_content(),
              "mixed-DPI source writeback persists as renderable target CEL");
    }
}
}  // namespace
int main() {
    try {
        line_output();
        paint_output();
        masks();
        mixed_region_stencils();
        ordinary_display();
        tool_and_copy();
        shared_copy_matrices();
        std::cout << checks << " coordinate route checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
