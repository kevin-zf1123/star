#include "shape_capture_fixture.hpp"
#include "retas/shape_tool.hpp"
#include "native_storage_fixture.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
int checks{};
long fail_after = -1, stop_after = -1;
std::stop_source* allocation_stop{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
retas::ShapeToolSettings settings() {
    retas::ShapeToolSettings s;
    s.shape_type = 1;
    s.pen_width_px = 1;
    s.pen_color = 0xffff00000000ffffull;
    return s;
}
constexpr retas::ShapeGeometryPacket packet{128, 128, 96, 64, 0};
retas::DocumentData fixture(int depth = 32, double dpi = 144) {
    auto data = retas::make_document(20, 20, depth, dpi);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
template <class F> void rejects(F&& f, const char* message) {
    bool rejected{};
    try {
        f();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, message);
}
retas::Bytes state(const retas::DocumentData& data) {
    retas::Writer writer;
    writer.section(retas::encode_cel(data));
    for (const auto& [coordinate, tile] : data.active_plane()->raster->tiles) {
        writer.i32(coordinate.x);
        writer.i32(coordinate.y);
        writer.section(*tile);
    }
    return std::move(writer.data);
}
}  // namespace
void* operator new(std::size_t size) {
    if (!retas_test::shape_capture::allocation(size))
        throw std::bad_alloc();
    if (fail_after >= 0 && fail_after-- == 0)
        throw std::bad_alloc();
    if (stop_after >= 0 && stop_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

int main() {
    using namespace retas;
    try {
        {
            // The external source owns each object independently so only
            // the library's clone has a last-owner chain on teardown.
            std::vector<DocumentData> source(16000);
            auto owner = std::make_shared<int>();
            for (std::size_t n = 1; n < source.size(); ++n)
                source[n - 1].original_content = std::shared_ptr<const DocumentData>(owner, &source[n]);
            source.back().trailing = {11};
            auto private_copy = modal_detail::frozen(source.front(), {});
            check(modal_detail::data_same(private_copy, source.front()), "complete deep snapshot and comparison");
            source.back().trailing[0] = 12;
            check(!modal_detail::data_same(private_copy, source.front()),
                  "deep tail changes are visible before release");
        }
        retas_test::shape_capture::constructor_census(check);
        retas_test::shape_capture::raster_backings(check);
        for (int depth : {32, 64}) {
            retas_test::shape_capture::constructor_null(fixture(depth), settings(), check);
            retas_test::shape_capture::constructor_cycle(fixture(depth), settings(), check);
            retas_test::shape_capture::currency(fixture(depth), settings(), packet, check);
        }
        {
            const auto defaults = ShapeToolSettings{};
            check(defaults.shape_type == 0 && defaults.polygon_points == 5 && defaults.create_line == 1 &&
                      !defaults.create_fill && defaults.pen_color == 0xffff000000000000ull &&
                      defaults.fill_color == defaults.pen_color && defaults.pen_width_mm == .5 &&
                      defaults.pen_width_px == 5 && !defaults.magnet_on && defaults.magnet_power == 2 &&
                      !defaults.hv_rate_lock && defaults.rate_width == 1 && defaults.rate_height == 1 &&
                      !defaults.start_center && !defaults.use_rotate && !defaults.angle_lock,
                  "retained native 16-field defaults");
            const auto geometry = shape_outline_geometry(settings(), packet, 144, false);
            // Source-derived integer packet for sub_5CDC70: 8 anchors and
            // controls, __ftol2 offset conversion before integer center add.
            // It deliberately differs from an ideal trig ellipse at the west
            // anchor (33,128), due to the native float32 angle constant.
            const std::array<VectorPoint, 9> anchors{
                {{224, 128}, {195, 173}, {128, 192}, {61, 173}, {33, 128}, {61, 83}, {128, 64}, {195, 83}, {224, 128}}};
            const std::array<VectorPoint, 8> controls{
                {{224, 154}, {167, 192}, {89, 191}, {32, 154}, {33, 102}, {89, 64}, {167, 65}, {224, 102}}};
            check(geometry.strokes.size() == 1 && geometry.strokes[0].spans.size() == 8,
                  "one ellipse model emits eight quadratic spans");
            for (std::size_t i = 0; i < 8; ++i) {
                const auto& span = geometry.strokes[0].spans[i];
                check(span.start == anchors[i] && span.control == controls[i] && span.end == anchors[i + 1],
                      "native integer ellipse packet anchors and controls");
                check(!span.linear && span.fixed_width && span.half_width == 8 && span.round_start == (i == 0) &&
                          span.round_end == (i == 7),
                      "native fixed-width Bezier and only outer endpoint cap flags");
            }
            check(geometry.archive.models.size() == 1 && geometry.archive.models[0].value.flags == 2 &&
                      geometry.archive.models[0].value.subcurves.size() == 8 &&
                      geometry.archive.lines[0].value.half_width_bits == std::bit_cast<std::uint32_t>(8.0f) &&
                      geometry.archive.lines[0].value.color == settings().pen_color,
                  "transient Model/Line preserve exact mode, float width bits and frozen Color64");
            check(geometry.archive.vertices.size() == 9 &&
                      geometry.archive.vertices[0].index != geometry.archive.vertices[8].index &&
                      geometry.archive.vertices[0].value.x == geometry.archive.vertices[8].value.x &&
                      geometry.archive.vertices[0].value.subcurves == std::vector<std::int32_t>{0} &&
                      geometry.archive.vertices[8].value.subcurves == std::vector<std::int32_t>{7},
                  "duplicate-first point has separate open-chain vertex identity");
            auto mm = settings();
            mm.pen_width_mm = .1;
            mm.pen_width_px = 99;
            check(shape_outline_geometry(mm, packet, 254, true).strokes[0].spans[0].half_width == 8,
                  "mm width uses raw float half-width without integer radius rounding");
            mm.pen_width_mm = .15;
            check(shape_outline_geometry(mm, packet, 254, true).strokes[0].spans[0].half_width == 12,
                  "fractional physical width retains native raw precision");
            auto shifted = packet;
            shifted.center_x += 80;
            shifted.center_y -= 48;
            const auto translated = shape_outline_geometry(settings(), shifted, 144, false);
            for (std::size_t i = 0; i < 8; ++i) {
                const auto& span = translated.strokes[0].spans[i];
                check(span.start == VectorPoint{anchors[i].x + 80, anchors[i].y - 48} &&
                          span.control == VectorPoint{controls[i].x + 80, controls[i].y - 48},
                      "raw center translation preserves offset-first quantization");
            }
        }
        {
            // Independent Fraction/Python source-formula oracles from the
            // RCPixelMixerBlend/CommonCopy3 closure, not renderer snapshots.
            check(shape_outline_blend_pixel(Pixel::rgba8(30, 200, 50, 64), Pixel::rgba8(100, 150, 200, 128), 32) ==
                      Pixel::rgba8(86, 160, 170, 160),
                  "32-bit partial alpha native nearest mix literal");
            // Source-derived reciprocal-multiply sequence yields this value
            // at both x87 significand53 and64. Division shortcuts give129.
            check(shape_outline_blend_pixel(Pixel::rgba8(171, 171, 171, 6), Pixel::rgba8(2, 2, 2, 2), 32) ==
                      Pixel::rgba8(128, 128, 128, 8),
                  "32-bit partial-alpha tie retains native stored reciprocal and inverse-alpha multiplication order");
            const Pixel target{0x4567, 0xcdef, 0x2468, 0x6789}, ink{0x1234, 0x789a, 0xabcd, 0x80ff};
            check(shape_outline_blend_pixel(target, ink, 64) == Pixel{8391, 37106, 34032, 46097},
                  "64-bit truncated complement blend literal");
            check(shape_outline_blend_pixel(target, {0x1234, 0x789a, 0xabcd, 65535}, 64) ==
                      Pixel{0x1212, 0x7878, 0xabab, 65535},
                  "CommonCopy3 normalizes even opaque 64-bit source through high bytes");
            check(shape_outline_blend_pixel(target, {1, 2, 3, 255}, 64) == target,
                  "64-bit source alpha below 256 is a zero-byte sample");
            check(shape_outline_blend_pixel(Pixel::rgba8(0, 0, 255), {65535, 0, 0, 32767}, 32) ==
                      Pixel::rgba8(127, 0, 128),
                  "AA half-edge over opaque32 painted target literal");
            check(shape_outline_blend_pixel({0, 0, 65535, 65535}, {65535, 0, 0, 32767}, 64) ==
                      Pixel{32639, 0, 32896, 65535},
                  "AA half-edge over opaque64 painted target literal");
            check(shape_outline_blend_pixel({0, 0, 65535, 32768}, {65535, 0, 0, 32767}, 64) ==
                      Pixel{43577, 2, 21961, 49088},
                  "AA half-edge preserves native64 complement residue");
            rejects([] { (void)shape_outline_blend_pixel({1, 2, 3, 4}, {}, 32); },
                    "invalid32 destination representation rejected");
        }
        {
            auto s = settings();
            s.shape_type = 0;
            const ShapeGeometryPacket square{192, 192, 128, 128, 0};
            const auto contour = shape_outline_contour(s, square, 144, false);
            const std::array<VectorPoint, 5> anchors{{{64, 64}, {320, 64}, {320, 320}, {64, 320}, {64, 64}}};
            check(contour.profiles.size() == 4 && contour.geometry.archive.models.size() == 4 &&
                      contour.geometry.archive.vertices.size() == 5,
                  "rectangle keeps four separately owned native models and five open-chain vertices");
            for (std::size_t i = 0; i < 4; ++i) {
                const auto& span = contour.geometry.strokes[0].spans[i];
                check(span.start == anchors[i] && span.end == anchors[i + 1] && span.linear && span.fixed_width &&
                          span.half_width == 8 &&
                          contour.geometry.archive.models[i].value.flags == (i == 0   ? 31u
                                                                             : i == 3 ? 47u
                                                                                      : 15u) &&
                          contour.geometry.archive.lines[0].value.members[i].selector == 1,
                      "rectangle source-generated anchors retain initial Model15 and seam retention flags");
            }
            rejects([&] { (void)shape_outline_geometry(s, square, 144, false); },
                    "ellipse compatibility API cannot silently lose rectangle profiles");
            s.shape_type = 2;
            s.polygon_points = 4;
            const auto polygon = shape_outline_contour(s, square, 144, false);
            // Float32 initial -pi/2 and step, then integerize offsets before
            // center addition. These are not ideal cardinal trigonometry.
            const std::array<VectorPoint, 5> diamond{{{192, 65}, {320, 192}, {192, 319}, {65, 192}, {192, 65}}};
            for (std::size_t i = 0; i < 4; ++i)
                check(polygon.geometry.strokes[0].spans[i].start == diamond[i] &&
                          polygon.geometry.strokes[0].spans[i].end == diamond[i + 1],
                      "polygon native float-angle constants preserve one-raw-unit cardinal asymmetry");
            rejects([&] { (void)shape_outline_geometry(s, square, 144, false); },
                    "ellipse compatibility API cannot silently lose polygon profiles");
            auto thin = s;
            thin.polygon_points = 3;
            const auto acute = shape_outline_contour(thin, {192, 192, 128, 16, 0}, 144, false);
            bool middle{};
            for (std::size_t i = 0; i < acute.profiles.size(); ++i)
                for (const auto* endpoint : {&acute.profiles[i].start, &acute.profiles[i].end})
                    if (*endpoint) {
                        const auto& p = **endpoint;
                        if (p.first_kind == 4 || p.second_kind == 4) {
                            middle = true;
                            const auto& b = acute.geometry.strokes[0].spans[i].bounds;
                            check(p.middle.x >= b.left && p.middle.x < b.right && p.middle.y >= b.top &&
                                      p.middle.y < b.bottom,
                                  "native kind4 direct middle extends the actual contour clip bounds");
                        }
                    }
            check(middle, "admitted shallow triangle retains native kind4 sharp-corner profiles");
            auto many = s;
            many.polygon_points = 16;
            const auto rounded = shape_outline_contour(many, square, 144, false);
            check(rounded.profiles[0].end && rounded.profiles[0].end->first_kind == 2,
                  "native16-gon retains its rounded quadratic corner rather than rejecting or replacing it");
            for (int n : {2, 100001}) {
                s.polygon_points = n;
                rejects([&] { (void)shape_outline_contour(s, square, 144, false); },
                        "polygon count preflight bounds allocations");
            }
        }
        {
            // Independent Python/Decimal source-formula fixtures from the
            // native ASM: 5B6E90/5B5290 interior joins and 5B4470 seam. These
            // tables predate comparison with this producer and are not native
            // executable pixel goldens. Half-width16 uses corner width15.9375.
            struct Literal {
                std::uint32_t first, second;
                VectorPoint point0, middle, point2;
                std::uint32_t first_trim{}, second_trim{};
            };
            const std::array<Literal, 8> rectangle{{{1, 3, {79, 79}, {64, 64}, {48, 48}, 0x3d7effff, 0},
                                                    {3, 0, {335, 48}, {}, {320, 79}},
                                                    {0, 3, {304, 64}, {}, {335, 48}},
                                                    {3, 0, {335, 335}, {}, {304, 320}},
                                                    {0, 3, {319, 304}, {}, {335, 335}},
                                                    {3, 0, {48, 335}, {}, {63, 304}},
                                                    {0, 3, {79, 319}, {}, {48, 335}},
                                                    {3, 1, {48, 48}, {64, 64}, {79, 79}, 0, 0x3f701000}}};
            const std::array<Literal, 8> diamond{{{1, 3, {191, 87}, {192, 65}, {192, 42}, 0x3db2e30b, 0},
                                                  {3, 0, {342, 191}, {}, {308, 203}},
                                                  {0, 3, {308, 180}, {}, {342, 191}},
                                                  {3, 0, {191, 341}, {}, {180, 307}},
                                                  {0, 3, {203, 307}, {}, {191, 341}},
                                                  {3, 0, {42, 192}, {}, {76, 180}},
                                                  {0, 3, {76, 203}, {}, {42, 192}},
                                                  {3, 1, {191, 42}, {192, 65}, {192, 87}, 0, 0x3f69d0b2}}};
            const auto matches = [](const std::optional<VectorEndpointProfile>& actual, const Literal& expected) {
                return actual && actual->first_kind == expected.first && actual->second_kind == expected.second &&
                       actual->point0 == expected.point0 && actual->middle == expected.middle &&
                       actual->point2 == expected.point2 && actual->control0 == VectorPoint{} &&
                       actual->control1 == VectorPoint{} &&
                       std::bit_cast<std::uint32_t>(actual->first_trim) == expected.first_trim &&
                       std::bit_cast<std::uint32_t>(actual->second_trim) == expected.second_trim;
            };
            for (int type : {0, 2}) {
                auto s = settings();
                s.shape_type = type;
                s.polygon_points = 4;
                s.pen_width_px = 2;
                const auto contour = shape_outline_contour(s, {192, 192, 128, 128, 0}, 144, false);
                const auto& expected = type == 0 ? rectangle : diamond;
                for (std::size_t i = 0; i < 4; ++i) {
                    check(matches(contour.profiles[i].start, expected[2 * i]),
                          "native source-only full start descriptor matches points, order and exact trim bits");
                    check(matches(contour.profiles[i].end, expected[2 * i + 1]),
                          "native source-only full end descriptor matches points, order and exact trim bits");
                }
            }
            auto rotated_settings = settings();
            rotated_settings.shape_type = 0;
            rotated_settings.pen_width_px = 2;
            const auto rotated = shape_outline_contour(rotated_settings, {192, 192, 128, 96, 32}, 144, false);
            const std::array<VectorPoint, 5> rotated_anchors{{{135, 43}, {351, 179}, {249, 341}, {33, 205}, {135, 43}}};
            for (std::size_t i = 0; i < 4; ++i)
                check(rotated.geometry.strokes[0].spans[i].start == rotated_anchors[i] &&
                          rotated.geometry.strokes[0].spans[i].end == rotated_anchors[i + 1],
                      "rotated rectangle source packet preserves offset-before-center integer conversion");
            check(rotated.geometry.strokes[0].spans[0].control == VectorPoint{243, 111} &&
                      rotated.geometry.strokes[0].spans[3].control == VectorPoint{84, 124},
                  "rotated source seam retains arithmetic-shift integer control coordinates");
            // sub_599B30 rounds both raw integer-ray headings to float32
            // internally; their difference is exactly -90. Normalized float
            // rays would instead produce -90.000015; this fixture retains
            // the independently derived native descriptor values.
            check(
                matches(rotated.profiles[0].start, {1, 3, {139, 64}, {135, 43}, {130, 21}, 0x3d7fc017, 0}),
                "rotated seam uses raw integer directions and internally rounded599B30 headings for exact start trim");
            check(matches(rotated.profiles[3].end, {3, 1, {130, 21}, {135, 43}, {139, 64}, 0, 0x3f6aaffe}),
                  "rotated source seam preserves exact end-profile points and float32 trim");
            const auto precision = shape_outline_contour(rotated_settings, {192, 192, 128, 96, 36}, 144, false);
            const std::array<VectorPoint, 5> precision_anchors{
                {{145, 40}, {351, 190}, {239, 344}, {33, 194}, {145, 40}}};
            for (std::size_t i = 0; i < 4; ++i)
                check(precision.geometry.strokes[0].spans[i].start == precision_anchors[i] &&
                          precision.geometry.strokes[0].spans[i].end == precision_anchors[i + 1],
                      "independent observable seam-precision fixture preserves native integer contour");
            check(precision.geometry.strokes[0].spans[0].control == VectorPoint{248, 115} &&
                      precision.geometry.strokes[0].spans[3].control == VectorPoint{89, 117},
                  "observable seam-precision fixture uses original integer control rays");
            // Native raw-ray delta is C2B3EF12; normalized float32 rays
            // instead give C2B3EF14 and trims 3D80295E / 3F6A8FB7.
            check(matches(precision.profiles[0].start, {1, 3, {148, 62}, {145, 40}, {141, 17}, 0x3d802963, 0}),
                  "native raw-ray seam heading precision determines observable exact start trim");
            check(matches(precision.profiles[3].end, {3, 1, {141, 17}, {145, 40}, {148, 62}, 0, 0x3f6a8fb6}),
                  "native raw-ray seam heading precision determines observable exact end trim");
            auto s = settings();
            s.shape_type = 2;
            s.polygon_points = 3;
            s.pen_width_px = 2;
            const auto acute = shape_outline_contour(s, {192, 192, 128, 16, 0}, 144, false);
            const std::array<VectorPoint, 4> vertices{{{192, 177}, {302, 200}, {82, 199}, {192, 177}}};
            for (std::size_t i = 0; i < 3; ++i)
                check(acute.geometry.strokes[0].spans[i].start == vertices[i] &&
                          acute.geometry.strokes[0].spans[i].end == vertices[i + 1],
                      "source-only shallow triangle input retains float-angle offset truncation");
            check(matches(acute.profiles[0].end, {4, 0, {305, 184}, {365, 206}, {298, 215}}) &&
                      matches(acute.profiles[1].start, {0, 4, {302, 184}, {365, 206}, {301, 215}}),
                  "native kind4 first sharp vertex preserves extended normalization and float32 direct middle");
            check(matches(acute.profiles[1].end, {4, 0, {81, 214}, {18, 205}, {82, 183}}) &&
                      matches(acute.profiles[2].start, {0, 4, {85, 214}, {18, 205}, {78, 183}}),
                  "native kind4 second sharp vertex preserves asymmetric side-profile insertion");
            for (int depth : {32, 64}) {
                auto data = make_document(25, 25, depth);
                data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
                check(apply_shape_outline(data, s, {192, 192, 128, 16, 0}, false).performed &&
                          data.active_plane()->raster->pixel(22, 12).a > 0,
                      "actual raster clip retains kind4 profile geometry beyond the original span width bounds");
            }
            std::stop_source stop;
            stop.request_stop();
            bool stopped{};
            try {
                (void)shape_outline_contour(s, {192, 192, 128, 16, 0}, 144, false, stop.get_token());
            } catch (const std::exception&) {
                stopped = true;
            }
            check(stopped, "public pure contour cancellation throws a standard exception before returning a result");
        }
        {
            // Complete independent Python/Decimal60 source-only CP11 tables:
            // 5B5290 ASM720440..720671, 5B6E90 mapping723710..723754.
            // Uniform rawhalfwidth16 subtracts .0625 before F32 storage.
            struct Rounded {
                VectorPoint p0, c0, m, c1, p2, inner0, inner2;
            };
            const std::array<Rounded, 15> literal{
                {{{242, 58}, {244, 58}, {246, 59}, {247, 59}, {248, 60}, {231, 87}, {237, 89}},
                 {{290, 88}, {292, 89}, {293, 90}, {294, 91}, {295, 93}, {268, 110}, {273, 115}},
                 {{323, 135}, {324, 136}, {324, 137}, {325, 139}, {325, 140}, {294, 147}, {296, 152}},
                 {{335, 188}, {335, 190}, {335, 192}, {335, 193}, {335, 195}, {304, 188}, {304, 195}},
                 {{325, 243}, {325, 244}, {324, 246}, {324, 247}, {323, 248}, {296, 231}, {294, 236}},
                 {{295, 290}, {294, 292}, {293, 293}, {292, 294}, {290, 295}, {273, 268}, {268, 273}},
                 {{248, 323}, {247, 324}, {246, 324}, {244, 325}, {242, 325}, {237, 294}, {231, 296}},
                 {{194, 334}, {193, 334}, {191, 334}, {190, 334}, {189, 334}, {194, 303}, {189, 303}},
                 {{141, 325}, {139, 325}, {137, 324}, {136, 324}, {135, 323}, {152, 296}, {146, 294}},
                 {{93, 295}, {91, 294}, {90, 293}, {89, 292}, {88, 290}, {115, 273}, {110, 268}},
                 {{60, 248}, {59, 247}, {59, 246}, {58, 244}, {58, 242}, {89, 237}, {87, 231}},
                 {{49, 194}, {49, 193}, {49, 192}, {49, 190}, {49, 189}, {80, 194}, {80, 189}},
                 {{58, 141}, {58, 139}, {59, 137}, {59, 136}, {60, 135}, {87, 152}, {89, 146}},
                 {{88, 93}, {89, 91}, {90, 90}, {91, 89}, {93, 88}, {110, 115}, {115, 110}},
                 {{135, 60}, {136, 59}, {137, 59}, {139, 58}, {141, 58}, {146, 89}, {152, 87}}}};
            const auto match = [](const VectorSpanProfiles& previous, const VectorSpanProfiles& next,
                                  const Rounded& p) {
                return previous.end && next.start && previous.end->first_kind == 2 && previous.end->second_kind == 0 &&
                       previous.end->point0 == p.p0 && previous.end->control0 == p.c0 && previous.end->middle == p.m &&
                       previous.end->control1 == VectorPoint{} && previous.end->point2 == p.inner2 &&
                       next.start->first_kind == 0 && next.start->second_kind == 2 && next.start->point0 == p.inner0 &&
                       next.start->control0 == VectorPoint{} && next.start->middle == p.m &&
                       next.start->control1 == p.c1 && next.start->point2 == p.p2 && previous.end->first_trim == 0 &&
                       previous.end->second_trim == 0 && next.start->first_trim == 0 && next.start->second_trim == 0;
            };
            auto s = settings();
            s.shape_type = 2;
            s.polygon_points = 16;
            s.pen_width_px = 2;
            const auto contour = shape_outline_contour(s, {192, 192, 128, 128, 0}, 144, false);
            const std::array<VectorPoint, 17> anchors{{{192, 65},
                                                       {240, 74},
                                                       {282, 102},
                                                       {310, 144},
                                                       {320, 192},
                                                       {310, 240},
                                                       {282, 282},
                                                       {240, 310},
                                                       {192, 319},
                                                       {144, 310},
                                                       {102, 282},
                                                       {74, 240},
                                                       {65, 192},
                                                       {74, 144},
                                                       {102, 102},
                                                       {144, 74},
                                                       {192, 65}}};
            for (std::size_t i = 0; i < 16; ++i)
                check(
                    contour.geometry.strokes[0].spans[i].start == anchors[i] &&
                        contour.geometry.strokes[0].spans[i].end == anchors[i + 1] &&
                        contour.geometry.strokes[0].spans[i].linear &&
                        contour.geometry.archive.models[i].value.flags == (i == 0    ? 31u
                                                                           : i == 15 ? 47u
                                                                                     : 15u),
                    "native rounded16-gon preserves separate linear Model15 edges and distinct duplicated-first seam");
            for (std::size_t i = 1; i < 16; ++i)
                check(
                    match(contour.profiles[i - 1], contour.profiles[i], literal[i - 1]),
                    "all15 native rounded corners match independently derived ordered controls, floor asymmetry and zero trims");
            const auto& first = *contour.profiles[0].start;
            const auto& last = *contour.profiles[15].end;
            check(first.first_kind == 1 && first.second_kind == 3 && first.point0 == VectorPoint{191, 81} &&
                      first.middle == VectorPoint{192, 65} && first.point2 == VectorPoint{192, 48} &&
                      first.control0 == VectorPoint{} && first.control1 == VectorPoint{} &&
                      std::bit_cast<std::uint32_t>(first.first_trim) == 0x3d5f9520 && first.second_trim == 0,
                  "native16-gon separate seam retains independent first descriptor and exact F32 trim");
            check(last.first_kind == 3 && last.second_kind == 1 && last.point0 == VectorPoint{191, 48} &&
                      last.middle == VectorPoint{192, 65} && last.point2 == VectorPoint{192, 81} &&
                      last.control0 == VectorPoint{} && last.control1 == VectorPoint{} && last.first_trim == 0 &&
                      std::bit_cast<std::uint32_t>(last.second_trim) == 0x3f7206ae,
                  "native16-gon separate seam retains independent last descriptor and signed trig floor asymmetry");
            const auto contains = [](VectorBounds b, VectorPoint p) {
                return p.x >= b.left && p.y >= b.top && p.x < b.right && p.y < b.bottom;
            };
            for (std::size_t i = 0; i < 16; ++i)
                for (const auto* endpoint : {&contour.profiles[i].start, &contour.profiles[i].end})
                    if (*endpoint) {
                        const auto& p = **endpoint;
                        const auto b = contour.geometry.strokes[0].spans[i].bounds;
                        check(
                            contains(b, p.point0) && contains(b, p.point2) && contains(b, p.middle) &&
                                (p.first_kind != 2 || contains(b, p.control0)) &&
                                (p.second_kind != 2 || contains(b, p.control1)),
                            "rounded descriptor active controls and middle participate in actual producer clip bounds");
                    }
            check(std::all_of(contour.geometry.strokes[0].spans.begin(), contour.geometry.strokes[0].spans.end(),
                              [](const auto& span) { return span.bounds.left > 0 && span.bounds.top > 0; }),
                  "inactive zero control fields do not extend native rounded contour bounds to the origin");
            s.polygon_points = 4;
            const auto tall = shape_outline_contour(s, {192, 192, 128, 1024, 0}, 144, false);
            check(match(tall.profiles[0], tall.profiles[1],
                        {{335, 190}, {335, 191}, {335, 191}, {335, 192}, {335, 193}, {304, 190}, {304, 193}}),
                  "anisotropic4-gon first rounded corner preserves native negative tiny middle-Y offset");
            check(match(tall.profiles[2], tall.profiles[3],
                        {{49, 193}, {49, 192}, {49, 192}, {49, 191}, {49, 190}, {80, 193}, {80, 190}}),
                  "anisotropic4-gon second rounded corner preserves native zero middle-Y offset");
            check(!tall.profiles[0].start && !tall.profiles[3].end && tall.profiles[1].end->first_kind == 4 &&
                      tall.profiles[1].end->middle == VectorPoint{191, 1278},
                  "anisotropic4-gon retains absent top seam and native kind4 bottom rather than blanket rounded joins");
        }
        for (int type : {0, 2})
            for (int depth : {32, 64}) {
                auto s = settings();
                s.shape_type = type;
                s.polygon_points = 4;
                s.pen_color = 0xffffabcd789a1234ull;
                const ShapeGeometryPacket q{192, 192, 128, 128, 0};
                auto data = make_document(25, 25, depth);
                data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
                data.active_plane()->pixels_changed = false;
                Document doc(data);
                const auto before = state(data);
                const auto original = *data.active_plane()->raster;
                ShapeToolSession session(doc, s, false);
                check(session.update(q).accepted && state(doc.data) == before && !doc.can_undo(),
                      "rectangle/polygon update builds transient decorated contour without pixels/history");
                const auto output = session.finish();
                const auto painted = *doc.data.active_plane()->raster;
                check(output.handled && output.performed && output.changed_pixels && doc.can_undo() &&
                          session.finished() && !session.geometry() && painted.pixel(12, 12).a == 0 &&
                          painted.pixel(0, 0).a == 0,
                      "native decorated outlines publish once and preserve unpainted interior/exterior");
                if (type == 0) {
                    // Native special-thin integer mask covers the raw y64 centerline.
                    // Direct copy preserves64 words and samples32 high bytes.
                    check(painted.pixel(12, 4) == (depth == 32 ? Pixel{0x1212, 0x7878, 0xabab, 65535}
                                                               : Pixel{0x1234, 0x789a, 0xabcd, 65535}),
                          "rectangle thin midpoint directly copies runtime material at destination depth");
                    auto blue = data;
                    blue.active_plane()->raster->set_pixel(12, 4, Pixel::rgba8(0, 0, 255));
                    auto red = s;
                    red.pen_color = 0xffff00000000ffffull;
                    check(apply_shape_outline(blue, red, q, false).performed &&
                              blue.active_plane()->raster->pixel(12, 4) == Pixel::rgba8(255, 0, 0),
                          "thin rectangle overwrites painted target instead of alpha blending");
                }
                doc.undo();
                check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->same_pixels(original),
                      "rectangle/polygon one Undo restores original raster");
                doc.redo();
                check(doc.data.active_plane()->raster->same_pixels(painted) && !doc.can_redo(),
                      "rectangle/polygon one Redo restores the decorated outline");
                const auto file =
                    std::filesystem::temp_directory_path() /
                    ("paintman-linear-shape-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                doc.save(file);
                const auto reopened = decode_cel(read_file(file));
                std::filesystem::remove(file);
                check(reopened.active_plane()->raster->same_pixels(painted),
                      "decorated rectangle/polygon CEL save/reopen retains raster only");
                auto mask = std::make_shared<BinaryMask>(27, 27);
                for (int y = 1; y < 26; ++y)
                    for (int x = 1; x < 26; ++x)
                        mask->set(x, y);
                const int hole_x = type == 0 ? 12 : 20, hole_y = type == 0 ? 4 : 12;
                mask->set(hole_x + 1, hole_y + 1, false);
                Document selected(data);
                selected.data.layers[0].common.x = 30;
                selected.data.layers[0].common.y = -7;
                selected.set_region_selection({SelectionLayerState::Mask, {1, 1, 25, 25}, {29, -8}, mask, {27, 27}});
                ShapeToolSession clipped(selected, s, false);
                clipped.update(q);
                const auto masked = clipped.finish();
                check(masked.performed && selected.data.active_plane()->raster->pixel(hole_x, hole_y).a == 0 &&
                          painted.pixel(hole_x, hole_y).a > 0 && masked.document_damage.x == masked.dirty.x + 30 &&
                          masked.document_damage.y == masked.dirty.y - 7,
                      "decorated outline final-write clipping honors translated selection holes and owner damage");
                std::stop_source stopped;
                stopped.request_stop();
                const auto bytes = state(selected.data);
                const auto generation = selected.state_generation();
                ShapeToolSession cancelled(selected, s, false);
                const auto cancel = cancelled.update(q, stopped.get_token());
                check(cancel.cancelled && cancelled.finished() && state(selected.data) == bytes &&
                          selected.state_generation() == generation,
                      "rectangle/polygon contour generation cancellation preserves the full document");
            }
        for (int type : {0, 2}) {
            auto s = settings();
            s.shape_type = type;
            s.polygon_points = 5;
            bool success{};
            int faults{};
            for (long allocation = 0; allocation < 2500 && !success; ++allocation) {
                Document doc(fixture());
                ShapeToolSession session(doc, s, false);
                session.update(packet);
                const auto bytes = state(doc.data);
                const auto tiles = doc.data.active_plane()->raster->tiles;
                const auto generation = doc.state_generation();
                ShapeToolResult output;
                fail_after = allocation;
                try {
                    output = session.finish();
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                }
                fail_after = -1;
                success = output.performed;
                if (!success) {
                    ++faults;
                    check(
                        state(doc.data) == bytes && doc.data.active_plane()->raster->tiles == tiles &&
                            doc.state_generation() == generation && !doc.modified() && !doc.can_undo(),
                        "decorated contour/profile/raster/history allocation faults retain original source and ledger");
                }
                check(session.finished() && !session.geometry(),
                      "decorated contour terminal allocation paths release all capture");
            }
            check(success && faults > 30, "rectangle/polygon allocation sweep reaches a full real publication");
            success = false;
            int cancellations{};
            for (long allocation = 0; allocation < 2500 && !success; ++allocation) {
                Document doc(fixture());
                ShapeToolSession session(doc, s, false);
                session.update(packet);
                const auto bytes = state(doc.data);
                std::stop_source stop;
                allocation_stop = &stop;
                stop_after = allocation;
                const auto output = session.finish(stop.get_token());
                stop_after = -1;
                allocation_stop = nullptr;
                if (stop.stop_requested()) {
                    ++cancellations;
                    check(output.cancelled && !output.performed && session.finished() && !session.geometry() &&
                              state(doc.data) == bytes && !doc.can_undo() && !doc.modified(),
                          "decorated contour generation and profile transfer cancellation is atomic through history");
                } else
                    success = output.performed;
            }
            check(success && cancellations > 30,
                  "rectangle/polygon cancellation sweep reaches a full real publication");
            Document guarded(fixture());
            const auto before = state(guarded.data);
            const auto generation = guarded.state_generation();
            auto invalid = packet;
            invalid.radius_x = 0;
            ShapeToolSession bad(guarded, s, false);
            const auto rejected = bad.update(invalid);
            check(!rejected.accepted && !rejected.handled && !rejected.error.empty() && bad.finished() &&
                      state(guarded.data) == before && guarded.state_generation() == generation && !guarded.can_undo(),
                  "invalid decorated geometry terminates capture without pixel/history mutation");
        }
        for (int depth : {32, 64}) {
            Document doc(fixture(depth));
            const auto before = state(doc.data);
            const auto source = *doc.data.active_plane()->raster;
            auto options = settings();
            options.pen_color = 0xffffabcd789a1234ull;
            ShapeToolSession session(doc, options, false);
            check(session.update(packet).accepted && session.active() && session.geometry() == packet,
                  "normalized geometry update starts transient functional session");
            check(state(doc.data) == before && !doc.can_undo() && !doc.modified(),
                  "geometry updates own no document pixels/history");
            options.pen_color = 0;
            options.pen_width_px = 19;
            const auto result = session.finish();
            check(result.handled && result.performed && result.changed_pixels > 0 && session.finished() &&
                      !session.active() && !session.geometry(),
                  "finish publishes native ellipse once and clears capture");
            const auto expected_color =
                depth == 32 ? Pixel{0x1212, 0x7878, 0xabab, 65535} : Pixel{0x1234, 0x789a, 0xabcd, 65535};
            check(doc.data.active_plane()->raster->pixel(2, 8) == expected_color,
                  "source-formula thin cardinal pixel preserves frozen runtime pigment and native depth conversion");
            check(doc.data.active_plane()->raster->pixel(8, 8) == Pixel{},
                  "ellipse outline leaves interior transparent");
            check(doc.data.active_plane()->raster->pixel(8, 12) == expected_color,
                  "native thin bottom cardinal point directly copies complete material");
            check(doc.modified() && doc.can_undo() && result.document_damage == result.dirty,
                  "single successful functional publication owns damage and history");
            const auto changed = *doc.data.active_plane()->raster;
            doc.undo();
            check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->same_pixels(source),
                  "one Undo restores original raster");
            doc.redo();
            check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(changed),
                  "one Redo restores entire ellipse");
            const auto file = std::filesystem::temp_directory_path() /
                              ("paintman-shape-" +
                               std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
            doc.save(file);
            const auto reopened = decode_cel(read_file(file));
            std::filesystem::remove(file);
            check(reopened.active_plane()->raster->same_pixels(changed),
                  "CEL save/reopen keeps painted raster without temporary Shape/Model records");
            {
                auto painted = fixture(depth);
                auto& raster = *painted.active_plane()->raster;
                for (int y = 0; y < 20; ++y)
                    for (int x = 0; x < 20; ++x)
                        raster.set_pixel(x, y, Pixel::rgba8(0, 0, 255));
                const auto output = apply_shape_outline(painted, settings(), packet, false);
                const Pixel edge = Pixel::rgba8(255, 0, 0);
                check(output.performed && painted.active_plane()->raster->pixel(8, 12) == edge,
                      "real thin ellipse overwrites painted cardinal target with source pigment");
                check(painted.active_plane()->raster->pixel(8, 8) == Pixel::rgba8(0, 0, 255),
                      "painted interior is retained");
            }
            {
                Document selected(fixture(depth));
                selected.data.layers[0].common.x = 30;
                selected.data.layers[0].common.y = -7;
                selected.data.active_plane()->common.x = 1000;
                selected.data.active_plane()->common.y = 1000;
                auto mask = std::make_shared<BinaryMask>(22, 22);
                for (int y = 1; y < 21; ++y)
                    for (int x = 1; x < 21; ++x)
                        mask->set(x, y);
                mask->set(3, 9, false);
                selected.set_region_selection({SelectionLayerState::Mask, {1, 1, 20, 20}, {29, -8}, mask, {22, 22}});
                ShapeToolSession masked(selected, settings(), false);
                masked.update(packet);
                const auto output = masked.finish();
                check(output.performed && selected.data.active_plane()->raster->pixel(2, 8) == Pixel{} &&
                          selected.data.active_plane()->raster->pixel(8, 12).a == 65535,
                      "translated selection hole vetoes actual ellipse output, not just its bbox");
                check(output.document_damage.x == output.dirty.x + 30 && output.document_damage.y == output.dirty.y - 7,
                      "damage maps captured owner origin and ignores plane metadata offsets");
                selected.undo();
                check(!selected.can_undo() && selected.region_selection.mask == mask,
                      "selection clipping remains outside the single raster history entry");
            }
        }
        {
            auto data = fixture(64);
            for (int y = 0; y < 20; ++y)
                for (int x = 0; x < 20; ++x)
                    data.active_plane()->raster->set_pixel(x, y, {0, 0, 65535, 32768});
            check(apply_shape_outline(data, settings(), packet, false).performed &&
                      data.active_plane()->raster->pixel(8, 12) == Pixel::rgba8(255, 0, 0),
                  "native64 thin overwrite replaces partial-alpha destination without Blend");
        }
        for (int invalid = 0; invalid < 11; ++invalid) {
            auto s = settings();
            auto p = packet;
            bool metric{};
            switch (invalid) {
            case 0:
                s.shape_type = -1;
                break;
            case 1:
                s.shape_type = 4;
                break;
            case 2:
                s.shape_type = 3;
                break;
            case 3:
                s.create_fill = 1;
                break;
            case 4:
                s.create_line = 0;
                break;
            case 5:
                s.pen_width_px = 0;
                break;
            case 6:
                s.pen_width_px = std::numeric_limits<int>::max();
                break;
            case 7:
                metric = true;
                s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
                break;
            case 8:
                p.radius_x = 0;
                break;
            case 9:
                p.radius_y = 1;
                p.radius_x = 1;
                s.pen_width_px = 2;
                break;
            case 10:
                p.angle_degrees = std::numeric_limits<float>::infinity();
                break;
            }
            auto data = fixture();
            const auto bytes = state(data);
            const auto original = data.active_plane()->raster->tiles;
            const auto result = apply_shape_outline(data, s, p, metric);
            check(!result.handled && !result.performed && !result.error.empty() && state(data) == bytes &&
                      data.active_plane()->raster->tiles == original && !data.active_plane()->pixels_changed,
                  "unsupported geometry/provider rejection preserves all source state");
        }
        {
            // Independent source-derived sub_5CDC70 integer packet. Native
            // sub_5A7080 aliases control==endpoint to its linear renderer;
            // positive-length spans and their original Model flags survive.
            auto p = packet;
            p.radius_x = 2;
            p.radius_y = 200;
            const std::array<VectorPoint, 9> anchors{{{130, 128},
                                                      {129, 269},
                                                      {128, 328},
                                                      {127, 269},
                                                      {127, 128},
                                                      {127, -13},
                                                      {128, -72},
                                                      {129, -13},
                                                      {130, 128}}};
            const std::array<VectorPoint, 8> controls{
                {{130, 210}, {128, 328}, {128, 327}, {126, 210}, {127, 46}, {128, -72}, {128, -71}, {130, 46}}};
            const auto geometry = shape_outline_geometry(settings(), p, 144, false);
            for (std::size_t i = 0; i < 8; ++i) {
                const auto& span = geometry.strokes[0].spans[i];
                check(span.start == anchors[i] && span.control == controls[i] && span.end == anchors[i + 1] &&
                          span.start != span.end,
                      "thin ellipse retains source-derived positive-length control spans");
                check(span.linear == (i == 1 || i == 5) && span.fixed_width &&
                          geometry.archive.models[0].value.flags == 2 &&
                          geometry.archive.subcurves[i].value.control_x == controls[i].x &&
                          geometry.archive.subcurves[i].value.control_y == controls[i].y,
                      "native control-alias fallback retains raw control coordinates and Model2");
            }
            for (int depth : {32, 64}) {
                auto raw = fixture(depth);
                const auto raw_result = apply_shape_outline(raw, settings(), p, false);
                check(raw_result.handled && raw_result.performed && raw.active_plane()->raster->pixel(8, 8).a > 0,
                      "original quadratic control-alias ellipse executes through native thin raster path");
                Document doc(fixture(depth));
                ShapeToolSession session(doc, settings(), false);
                check(session.update(p).accepted && session.finish().performed &&
                          doc.data.active_plane()->raster->same_pixels(*raw.active_plane()->raster) && doc.can_undo(),
                      "functional session publishes the admitted thin ellipse in one history item");
                doc.undo();
                check(!doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                      "thin ellipse Undo restores the original blank target");
            }
            // Non-alias source-generated spans whose conventional forward
            // tangent delta is 45 degrees. 5CE3F0 never calls 5B4470, so that
            // unrelated angle gate cannot veto this native ellipse packet.
            auto sharp = packet;
            sharp.radius_x = 3;
            sharp.radius_y = 3;
            const auto small = shape_outline_geometry(settings(), sharp, 144, false);
            check(std::none_of(small.strokes[0].spans.begin(), small.strokes[0].spans.end(),
                               [](const auto& span) { return span.linear; }),
                  "small positive-length ellipse has no control aliases");
            const auto& incoming = small.strokes[0].spans[1];
            const auto& outgoing = small.strokes[0].spans[2];
            check(
                incoming.start == VectorPoint{130, 130} && incoming.control == VectorPoint{129, 131} &&
                    incoming.end == VectorPoint{128, 131} && outgoing.start == VectorPoint{128, 131} &&
                    outgoing.control == VectorPoint{127, 130} && outgoing.end == VectorPoint{126, 130},
                "source-derived non-alias controls form a forward 45-degree joint without native ellipse join surgery");
            auto small_data = fixture();
            const auto small_result = apply_shape_outline(small_data, settings(), sharp, false);
            check(small_result.handled && small_result.performed &&
                      small_data.active_plane()->raster->pixel(8, 8).a > 0,
                  "obsolete 30-degree gate no longer rejects valid native ellipse output");
            auto p2 = packet;
            p2.angle_degrees = 30;
            auto data = fixture();
            check(apply_shape_outline(data, settings(), p2, false).performed,
                  "smooth rotated normalized ellipse admitted");
        }
        for (int mutation = 0; mutation < 5; ++mutation) {
            Document doc(fixture());
            ShapeToolSession session(doc, settings(), false);
            session.update(packet);
            switch (mutation) {
            case 0:
                doc.transact("other",
                             [](auto& data) { data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0)); });
                break;
            case 1:
                doc.data.layers[0].common.x = 1;
                break;
            case 2:
                doc.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
                break;
            case 3:
                doc.set_region_selection(rectangle_selection({1, 1, 3, 3}));
                break;
            case 4:
                doc.data.active_plane()->common.opacity_mode = 5;
                break;
            }
            const auto bytes = state(doc.data);
            const auto generation = doc.state_generation();
            const auto undo = doc.can_undo();
            const auto output = session.finish();
            check(output.stale && !output.performed && session.finished() && !session.geometry() &&
                      state(doc.data) == bytes && doc.state_generation() == generation && doc.can_undo() == undo,
                  "stale SHAP target preserves newer document and terminates capture");
        }
        {
            Document doc(fixture());
            ShapeToolSession idle(doc, settings(), false);
            check(idle.finish().handled && !doc.can_undo() && idle.finished(), "no geometry finishes as a clean no-op");
            ShapeToolSession cancelled(doc, settings(), false);
            cancelled.update(packet);
            cancelled.cancel();
            check(cancelled.finished() && !cancelled.geometry() && !doc.modified(),
                  "cancel releases all transient capture without history");
            auto off = packet;
            off.center_x = 16000;
            off.center_y = 16000;
            ShapeToolSession outside(doc, settings(), false);
            outside.update(off);
            check(!outside.finish().performed && !doc.can_undo(), "off-image outline is a handled no-op");
            auto empty = project_selection(
                {SelectionLayerState::Mask, {0, 0, 20, 20}, {}, std::make_shared<BinaryMask>(20, 20), {20, 20}}, {}, 20,
                20);
            check(!apply_shape_outline(doc.data, settings(), packet, false, empty).performed,
                  "all-zero mask produces no history-worthy delta");
        }
        {
            Document doc(fixture());
            ShapeToolSession session(doc, settings(), false);
            session.update(packet);
            const auto bytes = state(doc.data);
            std::stop_source stop;
            stop.request_stop();
            const auto output = session.finish(stop.get_token());
            check(output.cancelled && session.finished() && !session.geometry() && state(doc.data) == bytes &&
                      !doc.can_undo(),
                  "pre-cancel is atomic and clears capture");
        }
        {
            Document doc(fixture());
            const auto bytes = state(doc.data);
            ShapeToolSession session(doc, settings(), false);
            fail_after = 0;
            const auto output = session.update(packet);
            fail_after = -1;
            check(!output.accepted && !output.handled && session.finished() && !session.geometry() &&
                      state(doc.data) == bytes && !doc.can_undo(),
                  "geometry-update allocation failure clears capture without publishing pixels or history");
            ShapeToolSession second(doc, settings(), false);
            std::stop_source stop;
            stop.request_stop();
            const auto cancelled = second.update(packet, stop.get_token());
            check(cancelled.cancelled && second.finished() && !second.geometry() && state(doc.data) == bytes,
                  "geometry-update cancellation releases the captured target");
        }
        {
            bool success{};
            int faults{};
            for (long allocation = 0; allocation < 2500 && !success; ++allocation) {
                Document doc(fixture());
                ShapeToolSession session(doc, settings(), false);
                session.update(packet);
                const auto bytes = state(doc.data);
                const auto tiles = doc.data.active_plane()->raster->tiles;
                const auto generation = doc.state_generation();
                ShapeToolResult output;
                fail_after = allocation;
                try {
                    output = session.finish();
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                }
                fail_after = -1;
                success = output.performed;
                if (!success) {
                    ++faults;
                    check(state(doc.data) == bytes && doc.data.active_plane()->raster->tiles == tiles &&
                              doc.state_generation() == generation && !doc.modified() && !doc.can_undo(),
                          "allocation faults through geometry, AA, COW, history leave complete ledger unchanged");
                }
                check(session.finished() && !session.geometry(),
                      "all terminal allocation paths release geometry and target");
            }
            check(success && faults > 30, "allocation sweep reaches a full real ellipse publication");
        }
        {
            bool success{};
            int cancellations{};
            for (long allocation = 0; allocation < 2500 && !success; ++allocation) {
                Document doc(fixture());
                ShapeToolSession session(doc, settings(), false);
                session.update(packet);
                const auto bytes = state(doc.data);
                std::stop_source stop;
                allocation_stop = &stop;
                stop_after = allocation;
                const auto output = session.finish(stop.get_token());
                stop_after = -1;
                allocation_stop = nullptr;
                if (stop.stop_requested()) {
                    ++cancellations;
                    check(output.cancelled && !output.performed && session.finished() && !session.geometry() &&
                              state(doc.data) == bytes && !doc.can_undo() && !doc.modified(),
                          "cancellation during AA/transfer/history staging is atomic");
                } else
                    success = output.performed;
            }
            check(success && cancellations > 30,
                  "cancel sweep reaches full real publication after every allocation stage");
        }
        for (int invalid = 0; invalid < 8; ++invalid) {
            auto data = fixture();
            switch (invalid) {
            case 0:
                data.layers[0].family = 0x22100000;
                break;
            case 1:
                data.active_plane()->family = 0x21110001;
                break;
            case 2:
                data.active_plane()->common.opacity_mode = 4;
                break;
            case 3:
                data.active_plane()->raster->depth = 8;
                break;
            case 4:
                data.layers[0].common.flags[1] = 0;
                break;
            case 5:
                data.active_plane()->common.flags[2] = 0;
                break;
            case 6:
                data.active_plane()->raster->resolution = 72;
                break;
            case 7:
                data.active_plane()->raster->tiles.emplace(TileCoord{0, 0}, std::make_shared<Bytes>(1));
                break;
            }
            check(!can_apply_shape_outline(data) && !apply_shape_outline(data, settings(), packet, false).handled,
                  "unsupported raster ownership/depth/scale/malformed targets reject explicitly");
        }
        {
            // Multiple coordinates share one preimage. Drawing in another tile
            // must preserve the aliased region through publication and undo.
            auto data = make_document(16000, 16000, 64);
            data.layers[0].common.flags[2] = 1;
            data.active_plane()->common.flags[2] = 1;
            auto& raster = *data.active_plane()->raster;
            raster.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto backing = raster.tiles.begin()->second;
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    raster.tiles[{x, y}] = backing;
            data.active_plane()->pixels_changed = false;
            const ShapeGeometryPacket large{192000, 192000, 12800, 12800, 0};
            for (int type : {1, 2}) {
                auto options = settings();
                options.shape_type = type;
                options.polygon_points = 16;
                auto raw_data = data;
                const auto raw = apply_shape_outline(raw_data, options, large, false);
                check(raw.performed && raw.changed_pixels &&
                          raw_data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                      "large shared raster accepts separate outline tiles");
                Document doc(data);
                ShapeToolSession session(doc, options, false);
                check(session.update(large).accepted, "shared raster accepts ellipse or rounded polygon");
                const auto output = session.finish();
                check(output.performed && doc.can_undo() && output.changed_pixels == raw.changed_pixels &&
                          doc.data.active_plane()->raster->same_pixels(*raw_data.active_plane()->raster),
                      "session and direct shape pixels agree");
                doc.undo();
                check(doc.data.active_plane()->raster->same_pixels(raster) && !doc.can_undo(),
                      "undo restores aliased raster");
            }
        }
        {
            auto s = settings();
            s.create_line = 0;
            s.create_fill = 1;
            s.fill_color = 0x7807560534031201ull;
            // Runtime colors are frozen material records, not provider input:
            // no 55DF30 opaque-white projection occurs at this boundary.
            s.pen_width_px = 0;
            s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
            const ShapeGeometryPacket q{192, 192, 128, 128, 0};
            for (int type : {0, 1, 2}) {
                s.shape_type = type;
                s.polygon_points = 4;
                const auto g = shape_fill_geometry(s, q, 144);
                const std::size_t vertices = type == 1 ? 8 : 4, models = type == 1 ? 1 : 4;
                check(g.vertices.size() == vertices && g.models.size() == models && g.loops.size() == 2 &&
                          g.outer_loop == 1 && g.holes.empty() && g.material_flags == 1 && g.color == s.fill_color,
                      "fill graph retains native region material and shared closing identity");
                for (std::size_t i = 0; i < models; ++i) {
                    check(g.models[i].flags == (type == 1 ? 2u : 3u) && g.models[i].outside_loop == 0 &&
                              g.models[i].inside_loop == 1 &&
                              g.loops[0].members[i] == VectorFaceMember{std::uint32_t(models - 1 - i), 0} &&
                              g.loops[1].members[i] == VectorFaceMember{std::uint32_t(i), 1},
                          "native fill preserves reverse standalone loop and forward embedded region ownership");
                }
                check(g.models.back().spans.back().end == 0,
                      "last fill span closes using first vertex identity, without open outline duplicate");
                if (type == 0) {
                    const std::vector<VectorFaceVertex> literal{{64, 64}, {320, 64}, {320, 320}, {64, 320}};
                    check(g.vertices == literal,
                          "fill rectangle reuses exact native integerization with four separate Model3 edges");
                }
                if (type == 2) {
                    const std::vector<VectorFaceVertex> literal{{192, 65}, {320, 192}, {192, 319}, {65, 192}};
                    check(g.vertices == literal,
                          "fill polygon retains native angle constants and offset-first cardinal asymmetry");
                }
            }
            s.shape_type = 1;
            const auto alias = shape_fill_geometry(s, {128, 128, 2, 200, 0}, 144);
            const std::vector<VectorFaceVertex> anchors{{130, 128}, {129, 269}, {128, 328}, {127, 269},
                                                        {127, 128}, {127, -13}, {128, -72}, {129, -13}};
            check(
                alias.vertices == anchors && alias.models[0].flags == 2 && alias.models[0].spans[1].control_x == 128 &&
                    alias.models[0].spans[1].control_y == 328 && alias.models[0].spans[5].control_x == 128 &&
                    alias.models[0].spans[5].control_y == -72,
                "native fill keeps quadratic control-endpoint aliases; stroke-only linear fallback does not enter face sampling");
            s.create_fill = 0;
            rejects([&] { (void)shape_fill_geometry(s, q, 144); }, "both material passes disabled reject explicitly");
        }
        for (int depth : {32, 64}) {
            auto s = settings();
            s.create_line = 0;
            s.create_fill = 1;
            s.fill_color = 0x7807560534031201ull;
            s.pen_width_px = 0;
            s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
            const Pixel color =
                depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            const ShapeGeometryPacket q{192, 192, 128, 128, 0};
            // Independent 5A6980 native quarter-length/F32 sampling and fixed
            // 24.8 scan-conversion row literals, not this producer's output.
            const std::array<std::pair<int, int>, 16> ellipse_rows{{{8, 15},
                                                                    {7, 16},
                                                                    {6, 17},
                                                                    {5, 18},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {4, 20},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {5, 18},
                                                                    {6, 17},
                                                                    {7, 16},
                                                                    {8, 15}}};
            for (int type : {0, 1, 2}) {
                s.shape_type = type;
                s.polygon_points = 4;
                auto data = make_document(24, 24, depth);
                data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
                const auto output = apply_shape(data, s, q, true);
                std::size_t expected{};
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 24; ++x) {
                        bool inside{};
                        if (type == 0)
                            inside = x >= 4 && x < 20 && y >= 4 && y < 20;
                        else if (type == 1)
                            inside = y >= 4 && y < 20 && x >= ellipse_rows[std::size_t(y - 4)].first &&
                                     x < ellipse_rows[std::size_t(y - 4)].second;
                        else if (y > 4 && y < 19) {
                            const int left = y <= 12 ? 16 - y : y - 8, right = y <= 12 ? y + 8 : 31 - y;
                            inside = x >= left && x < right;
                        }
                        expected += inside;
                        check(data.active_plane()->raster->pixel(x, y) == (inside ? color : Pixel{}),
                              "actual SHAP fill matches independent native row pixel literals at destination depth");
                    }
                check(
                    output.handled && output.performed && output.changed_pixels == expected &&
                        expected == (type == 0   ? 256u
                                     : type == 1 ? 201u
                                                 : 120u),
                    "fill-only publication counts exact source-derived rectangle, ellipse and asymmetric diamond coverage");
            }
            s.shape_type = 1;
            auto thin = fixture(depth);
            const auto alias_fill = apply_shape(thin, s, {128, 128, 2, 200, 0}, false);
            // Each native quarter-length sample count is2; t=.5 retains
            // quadratic controls even for aliases. Raw floor /16 produces a
            // one-column strip, with its top and lower cap outside this clip.
            check(alias_fill.performed && alias_fill.changed_pixels == 20 && alias_fill.dirty == Rect{7, 0, 1, 20},
                  "native quadratic control-alias SHAP ellipse reaches real fill raster publication");
            for (int y = 0; y < 20; ++y)
                for (int x = 0; x < 20; ++x)
                    check(thin.active_plane()->raster->pixel(x, y) == (x == 7 ? color : Pixel{}),
                          "thin quadratic ellipse matches independent N2 sampling strip pixels");
            s.shape_type = 0;
            auto painted = make_document(24, 24, depth);
            painted.layers[0].common.flags[2] = painted.active_plane()->common.flags[2] = 1;
            const auto blue = Pixel::rgba8(0, 0, 255);
            painted.active_plane()->raster->set_pixel(10, 10, blue);
            s.fill_color = 0x0000560534031201ull;
            const auto transparent = apply_shape(painted, s, q, false);
            auto hidden = color;
            hidden.a = 0;
            check(
                transparent.performed && painted.active_plane()->raster->pixel(10, 10) == hidden &&
                    painted.active_plane()->raster->pixel(3, 10) == Pixel{},
                "alpha-zero fill coverage overwrites painted target and retains runtime RGB including exact64 low words");
            s.fill_color = 0xffffffffffffffffull;
            check(apply_shape(painted, s, q, false).performed &&
                      painted.active_plane()->raster->pixel(10, 10) == Pixel::rgba8(255, 255, 255),
                  "runtime opaque white remains opaque; provider-specific transparent-white projection is external");
            // Fill only keeps its centerline graph independent of outline profiles.
            s.shape_type = 2;
            s.polygon_points = 16;
            s.fill_color = 0x7807560534031201ull;
            auto many = make_document(24, 24, depth);
            many.layers[0].common.flags[2] = many.active_plane()->common.flags[2] = 1;
            check(apply_shape(many, s, q, false).performed && many.active_plane()->raster->pixel(12, 12) == color,
                  "fill-only native16-gon bypasses outline curved-profile admission");
            s.polygon_points = 4;
            auto anis = make_document(24, 140, depth);
            anis.layers[0].common.flags[2] = anis.active_plane()->common.flags[2] = 1;
            check(apply_shape(anis, s, {192, 1056, 128, 1024, 0}, false).performed &&
                      anis.active_plane()->raster->pixel(12, 66) == color,
                  "fill-only anisotropic4-gon remains independent of outline kind2 corner profiles");
            s.polygon_points = 16;
            s.create_line = 1;
            s.pen_width_px = 0;
            many.active_plane()->pixels_changed = false;
            const auto before = state(many);
            const auto backing = many.active_plane()->raster->tiles;
            const auto failed = apply_shape(many, s, q, false);
            check(!failed.performed && !failed.handled && !failed.error.empty() && state(many) == before &&
                      many.active_plane()->raster->tiles == backing && !many.active_plane()->pixels_changed,
                  "invalid outline width after successful staged fill rejects both passes atomically");
            // Four independent Model3 edges cross the physical256-pixel tile
            // seam: bbox misses must reset native routing predecessor state.
            s.create_line = 0;
            s.shape_type = 0;
            auto cross = make_document(520, 20, depth);
            cross.layers[0].common.flags[2] = cross.active_plane()->common.flags[2] = 1;
            const auto crossing = apply_shape(cross, s, {4104, 96, 104, 64, 0}, false);
            check(crossing.performed && crossing.changed_pixels == 104 && crossing.dirty == Rect{250, 2, 13, 8},
                  "per-edge rectangle Model routing survives tile boundary without stray connectors");
            for (int y = 0; y < 20; ++y)
                for (int x = 0; x < 520; ++x)
                    check(cross.active_plane()->raster->pixel(x, y) ==
                              (x >= 250 && x < 263 && y >= 2 && y < 10 ? color : Pixel{}),
                          "cross-tile native rectangle has no fabricated closure or omitted edge pixels");
            auto large = make_document(512, 512, depth);
            large.layers[0].common.flags[2] = large.active_plane()->common.flags[2] = 1;
            const auto full = apply_shape(large, s, {4096, 4096, 5120, 5120, 0}, false);
            check(full.performed && full.changed_pixels == 512u * 512 && full.dirty == Rect{0, 0, 512, 512} &&
                      large.active_plane()->raster->pixel(511, 511) == color &&
                      large.active_plane()->raster->pixel(256, 0) == color,
                  "production separate-edge fill uses original-region no-routed-point fallback across four blocks");
        }
        for (int depth : {32, 64})
            for (bool outline : {false, true}) {
                auto s = settings();
                s.shape_type = 0;
                s.create_fill = 1;
                s.create_line = outline;
                s.fill_color = 0xffffFFFF00000000ull;
                const ShapeGeometryPacket q{192, 192, 128, 128, 0};
                auto data = make_document(24, 24, depth);
                data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
                data.active_plane()->pixels_changed = false;
                Document doc(data);
                const auto original = *data.active_plane()->raster;
                ShapeToolSession session(doc, s, false);
                check(session.update(q).accepted && !doc.can_undo() && !doc.modified(),
                      "fill session update remains transient with both material passes frozen");
                s.fill_color = 0;
                s.create_fill = 0;
                const auto result = session.finish();
                const auto raster = *doc.data.active_plane()->raster;
                const Pixel boundary = outline ? Pixel::rgba8(255, 0, 0) : Pixel::rgba8(0, 0, 255);
                check(result.performed && raster.pixel(12, 4) == boundary &&
                          raster.pixel(12, 12) == Pixel::rgba8(0, 0, 255),
                      "fill executes first and thin direct copy overwrites boundary using frozen runtime colors");
                std::size_t differences{};
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 24; ++x)
                        differences += raster.pixel(x, y) != original.pixel(x, y);
                check(result.changed_pixels == differences && session.finished() && !session.geometry(),
                      "fill-outline overlap counts final differences once and clears session capture");
                doc.undo();
                check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->same_pixels(original),
                      "one Undo restores both native fill and outline together");
                doc.redo();
                check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(raster),
                      "one Redo restores both material passes");
                const auto file =
                    std::filesystem::temp_directory_path() /
                    ("paintman-shape-fill-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                doc.save(file);
                const auto reopened = decode_cel(read_file(file));
                std::filesystem::remove(file);
                check(reopened.active_plane()->raster->same_pixels(raster),
                      "CEL reopen contains final fill/outline raster, without transient graph serialization");
            }
        {
            auto s = settings();
            s.shape_type = 0;
            s.create_line = 0;
            s.create_fill = 1;
            s.fill_color = 0;
            s.pen_width_px = 0;
            s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
            Document doc(fixture(64));
            ShapeToolSession session(doc, s, true);
            check(
                session.update(packet).accepted && session.finish().performed &&
                    doc.data.active_plane()->raster->pixel(8, 8) == Pixel{0, 0, 0, 0},
                "fill-only session ignores invalid outline widths while retaining hidden runtime transparent-black words");
            const auto original = state(doc.data);
            const auto generation = doc.state_generation();
            ShapeToolSession same(doc, s, true);
            same.update(packet);
            const auto noop = same.finish();
            check(noop.handled && !noop.performed && !noop.changed_pixels && noop.dirty == Rect{} &&
                      state(doc.data) == original && doc.state_generation() == generation,
                  "same-color fill is a handled final-difference no-op without another history publication");
            std::stop_source stop;
            stop.request_stop();
            ShapeToolSession cancelled(doc, s, false);
            cancelled.update(packet);
            check(cancelled.finish(stop.get_token()).cancelled && cancelled.finished() && !cancelled.geometry() &&
                      state(doc.data) == original,
                  "pre-cancelled fill retains the captured painted target and clears geometry");
            auto off = packet;
            off.center_x = 16000;
            off.center_y = 16000;
            ShapeToolSession outside(doc, s, false);
            outside.update(off);
            check(!outside.finish().performed && state(doc.data) == original,
                  "off-image fill produces no changed pixels or new history");
            auto empty = project_selection(
                {SelectionLayerState::Mask, {0, 0, 20, 20}, {}, std::make_shared<BinaryMask>(20, 20), {20, 20}}, {}, 20,
                20);
            s.fill_color = 0xffffffffffffffffull;
            check(!apply_shape(doc.data, s, packet, false, empty).performed && state(doc.data) == original,
                  "empty final-write selection vetoes covered alpha-zero and opaque fill alike");
            s.fill_color = 0x0000ffffffffffffull;
            check(
                apply_shape(doc.data, s, packet, false).performed &&
                    doc.data.active_plane()->raster->pixel(8, 8) == Pixel{},
                "explicit runtime transparent-white fill clears source pixels even when the transient pigment tile prunes empty");
            s.create_fill = 0;
            const auto before = state(doc.data);
            check(!apply_shape(doc.data, s, packet, false).handled && state(doc.data) == before,
                  "disabled fill and outline explicitly reject without document changes");
            s.create_fill = 1;
            fail_after = 0;
            ShapeToolResult failed;
            try {
                failed = apply_shape(doc.data, s, packet, false);
            } catch (const std::bad_alloc&) {
                fail_after = -1;
            }
            fail_after = -1;
            check(!failed.performed && state(doc.data) == before,
                  "raw fill allocation rejection cannot publish partial candidate");
        }
        for (bool outline : {false, true}) {
            auto s = settings();
            s.shape_type = 0;
            s.create_fill = 1;
            s.create_line = outline;
            s.fill_color = 0xffffFFFF00000000ull;
            Document doc(fixture(64));
            doc.data.layers[0].common.x = 30;
            doc.data.layers[0].common.y = -7;
            auto mask = std::make_shared<BinaryMask>(22, 22);
            for (int y = 1; y < 21; ++y)
                for (int x = 1; x < 21; ++x)
                    mask->set(x, y);
            mask->set(9, 9, false);
            doc.set_region_selection({SelectionLayerState::Mask, {1, 1, 20, 20}, {29, -8}, mask, {22, 22}});
            ShapeToolSession session(doc, s, false);
            session.update(packet);
            const auto output = session.finish();
            check(output.performed && doc.data.active_plane()->raster->pixel(8, 8) == Pixel{} &&
                      doc.data.active_plane()->raster->pixel(9, 8) == Pixel::rgba8(0, 0, 255) &&
                      output.document_damage.x == output.dirty.x + 30 && output.document_damage.y == output.dirty.y - 7,
                  "both native material passes honor translated final-write selection holes and owner damage");
            doc.undo();
            check(!doc.can_undo() && doc.region_selection.mask == mask,
                  "fill and outline selection stays outside their single history item");
            Document stale(fixture());
            ShapeToolSession captured(stale, s, false);
            captured.update(packet);
            stale.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
            const auto bytes = state(stale.data);
            check(captured.finish().stale && state(stale.data) == bytes && !stale.can_undo() && captured.finished() &&
                      !captured.geometry(),
                  "fill sessions refuse stale captured raster without losing newer pixels");
            bool success{};
            int faults{};
            for (long allocation = 0; allocation < 2500 && !success; ++allocation) {
                Document guarded(fixture());
                ShapeToolSession operation(guarded, s, false);
                operation.update(packet);
                const auto before = state(guarded.data);
                const auto backing = guarded.data.active_plane()->raster->tiles;
                const auto generation = guarded.state_generation();
                ShapeToolResult result;
                fail_after = allocation;
                try {
                    result = operation.finish();
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                }
                fail_after = -1;
                success = result.performed;
                if (!success) {
                    ++faults;
                    check(
                        state(guarded.data) == before && guarded.data.active_plane()->raster->tiles == backing &&
                            guarded.state_generation() == generation && !guarded.modified() && !guarded.can_undo(),
                        "fill and subsequent outline allocation failures preserve original pixels, COW storage, generation and history");
                }
                check(operation.finished() && !operation.geometry(), "fill allocation terminal paths release capture");
            }
            check(success && faults > 30, "fill allocation sweep reaches real single-history publication");
            success = false;
            int cancellations{};
            for (long allocation = 0; allocation < 2500 && !success; ++allocation) {
                Document guarded(fixture());
                ShapeToolSession operation(guarded, s, false);
                operation.update(packet);
                const auto before = state(guarded.data);
                std::stop_source stop;
                allocation_stop = &stop;
                stop_after = allocation;
                const auto output = operation.finish(stop.get_token());
                stop_after = -1;
                allocation_stop = nullptr;
                if (stop.stop_requested()) {
                    ++cancellations;
                    check(
                        output.cancelled && !output.performed && state(guarded.data) == before && !guarded.can_undo() &&
                            !guarded.modified() && operation.finished() && !operation.geometry(),
                        "fill preparation, overwrite, outline and history cancellation never publishes partial material passes");
                } else
                    success = output.performed;
            }
            check(success && cancellations > 30,
                  "fill cancellation sweep reaches successful publication after all allocation stages");
        }
        for (int depth : {32, 64})
            for (bool fill : {false, true})
                for (bool anisotropic : {false, true}) {
                    auto s = settings();
                    s.shape_type = 2;
                    s.polygon_points = anisotropic ? 4 : 16;
                    s.pen_width_px = 2;
                    s.pen_color = 0xffffabcd789a1234ull;
                    s.create_fill = fill;
                    s.fill_color = 0xffffFFFF00000000ull;
                    const ShapeGeometryPacket q{192, anisotropic ? 1056 : 192, 128, anisotropic ? 1024 : 128, 0};
                    auto data = make_document(24, anisotropic ? 140 : 24, depth);
                    data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
                    data.active_plane()->pixels_changed = false;
                    data.active_plane()->raster->set_pixel(0, 0,
                                                           depth == 64 ? Pixel{1, 2, 3, 4} : Pixel::rgba8(1, 2, 3, 4));
                    const auto before = state(data);
                    const auto original = *data.active_plane()->raster;
                    Document doc(data);
                    ShapeToolSession session(doc, s, false);
                    check(
                        session.update(q).accepted && state(doc.data) == before && !doc.can_undo(),
                        "rounded native contour Session prepares quadratic endpoint profiles without publishing source pixels");
                    const auto output = session.finish();
                    const auto painted = *doc.data.active_plane()->raster;
                    const int cy = anisotropic ? 66 : 12;
                    check(
                        output.performed && doc.can_undo() && session.finished() && !session.geometry() &&
                            painted.pixel(0, 0) == original.pixel(0, 0),
                        "actual kind2 renderer reaches one atomic Session publication and preserves unrelated source pixels");
                    // Source quantization at the right rounded vertex: innerx304/8=38,
                    // outerx335/8=41, so final pixel19's two columns are wholly covered.
                    check(
                        painted.pixel(19, cy) == Pixel{0x1212, 0x7878, 0xabab, 65535} &&
                            painted.pixel(12, cy) == (fill ? Pixel::rgba8(0, 0, 255) : Pixel{}),
                        "native rounded cardinal interior stroke and optional direct fill retain independently derived pigment normalization");
                    std::size_t differences{};
                    for (int y = 0; y < painted.height; ++y)
                        for (int x = 0; x < painted.width; ++x)
                            differences += painted.pixel(x, y) != original.pixel(x, y);
                    check(output.changed_pixels == differences && output.document_damage == output.dirty,
                          "rounded fill/outline final changes count once with captured damage");
                    doc.undo();
                    check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->same_pixels(original),
                          "one Undo restores the complete kind2 raster publication");
                    doc.redo();
                    check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(painted),
                          "one Redo restores sampled quadratic endpoint profiles and optional fill");
                    const auto file =
                        std::filesystem::temp_directory_path() /
                        ("paintman-rounded-shape-" +
                         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                    doc.save(file);
                    const auto reopened = decode_cel(read_file(file));
                    std::filesystem::remove(file);
                    check(reopened.active_plane()->raster->same_pixels(painted),
                          "CEL reopen preserves kind2 raster without serializing transient profile controls");
                    auto mask = std::make_shared<BinaryMask>(26, painted.height + 2);
                    for (int y = 1; y <= painted.height; ++y)
                        for (int x = 1; x <= 24; ++x)
                            mask->set(x, y);
                    mask->set(20, cy + 1, false);
                    Document selected(data);
                    selected.data.layers[0].common.x = 30;
                    selected.data.layers[0].common.y = -7;
                    selected.set_region_selection({SelectionLayerState::Mask,
                                                   {1, 1, 24, painted.height},
                                                   {29, -8},
                                                   mask,
                                                   {26, painted.height + 2}});
                    ShapeToolSession clipped(selected, s, false);
                    clipped.update(q);
                    const auto clipped_output = clipped.finish();
                    check(
                        clipped_output.performed && selected.data.active_plane()->raster->pixel(19, cy) == Pixel{} &&
                            clipped_output.document_damage.x == clipped_output.dirty.x + 30 &&
                            clipped_output.document_damage.y == clipped_output.dirty.y - 7,
                        "actual kind2 sampling respects translated final-write selection holes and owner-origin damage");
                    selected.undo();
                    check(!selected.can_undo() && selected.region_selection.mask == mask,
                          "rounded raster undo preserves captured selection ownership");
                }
        {
            auto s = settings();
            s.shape_type = 2;
            s.polygon_points = 16;
            s.pen_width_px = 2;
            const ShapeGeometryPacket q{4000, 192, 128, 128, 0};
            auto data = make_document(280, 24, 64);
            data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
            const auto result = apply_shape_outline(data, s, q, false);
            check(result.performed && data.active_plane()->raster->pixel(257, 12) == Pixel::rgba8(255, 0, 0) &&
                      data.active_plane()->raster->pixel(250, 12) == Pixel{},
                  "native kind2 profile rendering crosses physical tile boundary with owner-local packet translation");
            auto small = fixture(64);
            const ShapeGeometryPacket normal{128, 128, 96, 64, 0};
            Document stale(small);
            ShapeToolSession capture(stale, s, false);
            check(capture.update(normal).accepted, "rounded geometry admits bounded ordinary target");
            stale.data.active_plane()->raster->set_pixel(0, 0, {1, 2, 3, 4});
            const auto newer = state(stale.data);
            check(capture.finish().stale && capture.finished() && !capture.geometry() && state(stale.data) == newer &&
                      !stale.can_undo(),
                  "kind2 stale capture preserves newer low-bit64 source pixels");
            bool success{};
            int faults{};
            for (long allocation = 0; allocation < 2500 && !success; ++allocation) {
                Document guarded(small);
                ShapeToolSession operation(guarded, s, false);
                operation.update(normal);
                const auto original = state(guarded.data);
                const auto tiles = guarded.data.active_plane()->raster->tiles;
                const auto generation = guarded.state_generation();
                ShapeToolResult output;
                fail_after = allocation;
                try {
                    output = operation.finish();
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                }
                fail_after = -1;
                success = output.performed;
                if (!success) {
                    ++faults;
                    check(
                        state(guarded.data) == original && guarded.data.active_plane()->raster->tiles == tiles &&
                            guarded.state_generation() == generation && !guarded.can_undo() && !guarded.modified(),
                        "quadratic profile sampling, COW and history allocation failure preserve complete original ledger");
                }
                check(operation.finished() && !operation.geometry(),
                      "rounded profile allocation terminal paths release capture");
            }
            check(success && faults > 30,
                  "rounded profile allocation sweep reaches actual single-history raster publication");
            success = false;
            int cancellations{};
            for (long allocation = 0; allocation < 2500 && !success; ++allocation) {
                Document guarded(small);
                ShapeToolSession operation(guarded, s, false);
                operation.update(normal);
                const auto original = state(guarded.data);
                std::stop_source stop;
                allocation_stop = &stop;
                stop_after = allocation;
                const auto output = operation.finish(stop.get_token());
                stop_after = -1;
                allocation_stop = nullptr;
                if (stop.stop_requested()) {
                    ++cancellations;
                    check(output.cancelled && !output.performed && state(guarded.data) == original &&
                              !guarded.can_undo() && !guarded.modified() && operation.finished() &&
                              !operation.geometry(),
                          "quadratic profile preparation and sampling cancellation does not publish partial corners");
                } else
                    success = output.performed;
            }
            check(success && cancellations > 30,
                  "rounded profile cancellation sweep reaches successful full native render");
            auto huge = s;
            huge.pen_width_px = 8192;
            auto wide = make_document(512, 512, 64);
            wide.layers[0].common.flags[2] = wide.active_plane()->common.flags[2] = 1;
            const auto original = state(wide);
            const auto output = apply_shape_outline(wide, huge, normal, false);
            check(output.handled && output.performed && output.error.empty() && output.changed_pixels &&
                      state(wide) != original,
                  "wide contour renders to a clipped page");
        }
        {
            // Requests stop at every allocation during a complete update,
            // spanning raw point generation and the extracted native builder.
            // Cancellation is public behavior regardless of exception subtype.
            bool success{};
            int cancellations{};
            auto s = settings();
            s.shape_type = 0;
            for (long allocation = 0; allocation < 128 && !success; ++allocation) {
                Document doc(fixture());
                ShapeToolSession session(doc, s, false);
                const auto original = state(doc.data);
                const auto generation = doc.state_generation();
                std::stop_source stop;
                allocation_stop = &stop;
                stop_after = allocation;
                const auto result = session.update(packet, stop.get_token());
                stop_after = -1;
                allocation_stop = nullptr;
                if (stop.stop_requested()) {
                    ++cancellations;
                    check(
                        result.handled && result.cancelled && !result.accepted && !result.performed &&
                            result.error.empty() && session.finished() && !session.geometry() &&
                            state(doc.data) == original && doc.state_generation() == generation && !doc.can_undo() &&
                            !doc.modified(),
                        "shared native builder update cancellation preserves SHAP classification, terminal cleanup and original ledger");
                } else
                    success = result.accepted;
            }
            check(
                success && cancellations > 10,
                "SHAP update cancellation sweep spans shared native builder allocations before successful transient geometry");
        }
        for (int depth : {32, 64}) {
            auto s = settings();
            s.shape_type = 0;
            s.pen_color = 0x7807560534031201ull;
            auto data = make_document(24, 24, depth);
            data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
            data.active_plane()->raster->set_pixel(12, 4, Pixel::rgba8(0, 0, 255));
            data.active_plane()->pixels_changed = false;
            data.layers.push_back(data.layers[0]);
            data.layers[1].planes[0].pixels_changed =
                true;  // newly constructed sibling has no archived specific payload
            const auto sibling = *data.layers[1].planes[0].raster;
            Document doc(data);
            const auto original = *data.active_plane()->raster;
            ShapeToolSession session(doc, s, false);
            check(session.update({192, 192, 128, 128, 0}).accepted, "thin rectangle Session freezes real raw geometry");
            const auto output = session.finish();
            const auto painted = *doc.data.active_plane()->raster;
            const Pixel ink =
                depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            // Four integer centerline walks each contain17points, with four
            // shared corners: 64 distinct copied pixels, no profile strokes.
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 24; ++x) {
                    const bool ring =
                        x >= 4 && x <= 20 && y >= 4 && y <= 20 && (x == 4 || x == 20 || y == 4 || y == 20);
                    check(painted.pixel(x, y) == (ring ? ink : Pixel{}),
                          "thin SHAP production rectangle matches independent integer centerline ring");
                }
            check(output.performed && output.changed_pixels == 64 && output.dirty == Rect{4, 4, 17, 17} &&
                      doc.data.layers[1].planes[0].raster->same_pixels(sibling) &&
                      data.active_plane()->raster->same_pixels(original),
                  "thin rectangle publishes exact final damage once while retaining source and sibling COW");
            doc.undo();
            check(!doc.can_undo() && doc.data.active_plane()->raster->same_pixels(original),
                  "thin rectangle one Undo restores painted target");
            doc.redo();
            check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(painted),
                  "thin rectangle one Redo restores low-word direct copy");
            const auto file = std::filesystem::temp_directory_path() /
                              ("paintman-thin-shape-" +
                               std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
            doc.save(file);
            const auto reopened = decode_cel(read_file(file));
            std::filesystem::remove(file);
            check(reopened.active_plane()->raster->same_pixels(painted),
                  "thin native direct-copy raster survives CEL reopen");
            // Entire physical alpha-zero blocks optimize independently of
            // coverage and selection bits; this hidden RGB lies outside clip.
            Document hidden(fixture(depth));
            hidden.data.active_plane()->raster->set_pixel(0, 0,
                                                          depth == 32 ? Pixel::rgba8(1, 2, 3, 0) : Pixel{1, 2, 3, 0});
            hidden.data.active_plane()->pixels_changed = false;
            const auto old = *hidden.data.active_plane()->raster;
            auto empty = std::make_shared<BinaryMask>(20, 20);
            hidden.set_region_selection({SelectionLayerState::Mask, {0, 0, 20, 20}, {}, empty, {20, 20}});
            auto transparent = settings();
            transparent.pen_color = 0x0000560534031201ull;
            ShapeToolSession optimize(hidden, transparent, false);
            check(optimize.update(packet).accepted, "zero-alpha selected thin geometry remains admitted");
            const auto cleaned = optimize.finish();
            check(cleaned.performed && cleaned.changed_pixels == 1 && cleaned.dirty == Rect{0, 0, 1, 1} &&
                      hidden.data.active_plane()->raster->tiles.empty() && hidden.can_undo(),
                  "thin physical alpha-only Optimize deletion outside coverage enters dirty counter and history");
            hidden.undo();
            check(!hidden.can_undo() && hidden.data.active_plane()->raster->same_pixels(old) &&
                      hidden.region_selection.mask == empty,
                  "Undo restores hidden RGB removed by native thin Optimize and preserves mask ownership");
            auto blank = fixture(depth);
            const auto before = state(blank);
            check(!apply_shape_outline(blank, transparent, packet, false).performed &&
                      blank.active_plane()->raster->tiles.empty() && state(blank) == before,
                  "zero-alpha thin pen skips absent destination blocks without hidden-RGB allocation or history");
            auto tiny = settings();
            Document small(fixture(depth));
            ShapeToolSession collapsed(small, tiny, false);
            check(
                collapsed.update({200, 200, 1, 1, 0}).accepted && collapsed.finish().changed_pixels == 1 &&
                    small.data.active_plane()->raster->pixel(12, 12) == Pixel::rgba8(255, 0, 0),
                "private thin ellipse preserves all8 original quadratics including coincident endpoints and produces tiny integer pixel");
            auto aa = tiny;
            aa.pen_width_px = 2;
            Document guarded(fixture(depth));
            ShapeToolSession positive(guarded, aa, false);
            check(!positive.update({128, 128, 1, 1, 0}).accepted && !guarded.can_undo(),
                  "normal AA2 ellipse keeps its positive-span admission contract");
        }
        for (int depth : {32, 64})
            for (bool thin : {false, true}) {
                auto s = settings();
                s.shape_type = 0;
                s.create_fill = 1;
                s.pen_width_px = thin ? 1 : 2;
                s.fill_color = 0xffffFFFF00000000ull;
                s.pen_color = thin ? 0x0000560534031201ull : 0xffff00000000ffffull;
                auto data = make_document(24, 24, depth);
                data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
                data.active_plane()->raster->set_pixel(
                    thin ? 0 : 3, thin ? 0 : 12,
                    thin ? (depth == 32 ? Pixel::rgba8(1, 2, 3, 0) : Pixel{1, 2, 3, 0}) : Pixel::rgba8(0, 0, 255));
                data.active_plane()->pixels_changed = false;
                Document doc(data);
                doc.set_region_selection(rectangle_selection(thin ? Rect{1, 1, 1, 1} : Rect{3, 12, 1, 1}));
                const auto original = state(doc.data);
                const auto tiles = doc.data.active_plane()->raster->tiles;
                const auto generation = doc.state_generation();
                ShapeToolSession combined(doc, s, false);
                check(combined.update({192, 192, 128, 128, 0}).accepted,
                      "combined material packet remains valid before native selection-bounds gate");
                const auto result = combined.finish();
                check(
                    result.handled && !result.performed && !result.changed_pixels && state(doc.data) == original &&
                        doc.data.active_plane()->raster->tiles == tiles && doc.state_generation() == generation &&
                        !doc.can_undo() && !doc.modified() && combined.finished(),
                    "native fill projected-bounds miss aborts complete material operation before expanded thin cleanup or AA outline writes");
                auto line = s;
                line.create_fill = 0;
                const auto selection = project_selection(doc.region_selection, {}, 24, 24);
                check(
                    apply_shape_outline(doc.data, line, {192, 192, 128, 128, 0}, false, selection).performed,
                    "disjoint-fill fixture actually permits outline-only expanded clip effect, protecting native phase order");
            }
        for (int depth : {32, 64})
            for (bool padding : {false, true})
                for (bool selected : {false, true}) {
                    auto data = make_document(24, 24, depth);
                    data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
                    data.active_plane()->raster->set_pixel(0, 0, Pixel{});
                    if (padding) {
                        auto& bytes = *data.active_plane()->raster->tiles.at({0, 0});
                        bytes[(std::size_t(255) * 256 + 255) * std::size_t(depth / 8) + std::size_t(depth / 8) - 1] =
                            255;
                    }
                    // Padding survives byte-empty encoding before the native alpha-only
                    // Optimize; canonical empty presence is an in-memory history fact.
                    data.active_plane()->specific = retas_test::raw_offscreen(*data.active_plane()->raster);
                    data.active_plane()->pixels_changed = false;
                    if (padding)
                        check(decode_cel(encode_cel(data)).active_plane()->raster->tiles.empty(),
                              "Canonical CEL Save removes padding-only backing independently of the drawing operation");
                    Document doc(data);
                    std::shared_ptr<BinaryMask> mask;
                    if (selected) {
                        mask = std::make_shared<BinaryMask>(24, 24);
                        doc.set_region_selection({SelectionLayerState::Mask, {0, 0, 24, 24}, {}, mask, {24, 24}});
                    }
                    const auto original = doc.data.active_plane()->raster->tiles;
                    const auto generation = doc.state_generation();
                    auto s = settings();
                    s.pen_color = 0x0000ffffffffffffull;
                    const auto selection = selected ? project_selection(doc.region_selection, {}, 24, 24)
                                                    : std::optional<RasterSelection>{};
                    auto raw = data;
                    const auto direct = apply_shape_outline(raw, s, packet, false, selection);
                    check(
                        direct.performed && !direct.changed_pixels && direct.dirty == Rect{0, 0, 24, 24} &&
                            raw.active_plane()->raster->tiles.empty() && data.active_plane()->raster->tiles == original,
                        "raw thin SHAP publishes native storage-only Optimize without inventing logical pixel changes or mutating source");
                    ShapeToolSession session(doc, s, false);
                    check(session.update(packet).accepted, "storage-only SHAP packet is admitted");
                    const auto result = session.finish();
                    check(
                        result.performed && !result.changed_pixels && result.dirty == Rect{0, 0, 24, 24} &&
                            result.document_damage == result.dirty && doc.data.active_plane()->raster->tiles.empty() &&
                            doc.data.active_plane()->pixels_changed && doc.modified() && doc.can_undo() &&
                            doc.state_generation() > generation,
                        "canonical empty or padding-only tile deletion publishes real SHAP storage history with zero logical changes");
                    doc.undo();
                    check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->tiles == original,
                          "SHAP Undo restores exact native tile presence and complete edge-padding bytes");
                    doc.redo();
                    check(!doc.can_redo() && doc.data.active_plane()->raster->tiles.empty() &&
                              (!selected || doc.region_selection.mask == mask),
                          "SHAP Redo removes physical tile again while retaining selection carrier ownership");
                    const auto file =
                        std::filesystem::temp_directory_path() /
                        ("paintman-thin-storage-shape-" +
                         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                    doc.save(file);
                    const auto reopened = decode_cel(read_file(file));
                    std::filesystem::remove(file);
                    check(reopened.active_plane()->raster->tiles.empty(),
                          "SHAP storage-only publication saves and reopens with native optimized tile absent");
                    ShapeToolSession again(doc, s, false);
                    again.update(packet);
                    const auto saved_generation = doc.state_generation();
                    const auto noop = again.finish();
                    check(
                        noop.handled && !noop.performed && !noop.changed_pixels && noop.dirty == Rect{} &&
                            doc.state_generation() == saved_generation && !doc.modified(),
                        "thin SHAP absent storage remains a handled no-op without another modification or history item");
                }
        for (int depth : {32, 64}) {
            Document doc(fixture(depth));
            doc.data.active_plane()->raster->set_pixel(0, 0, Pixel{});
            const auto original = doc.data.active_plane()->raster->tiles;
            auto s = settings();
            s.pen_width_px = 2;
            s.pen_color = 0x0000ffffffffffffull;
            ShapeToolSession session(doc, s, false);
            session.update(packet);
            const auto generation = doc.state_generation();
            const auto noop = session.finish();
            check(noop.handled && !noop.performed && !noop.changed_pixels && noop.dirty == Rect{} &&
                      doc.data.active_plane()->raster->tiles == original && doc.state_generation() == generation &&
                      !doc.can_undo() && !doc.modified(),
                  "ordinary AA2 transparent SHAP no-op does not adopt thin native storage-only publication");
        }
        std::cout << checks << " SHAP fill/outline contracts passed\n";
    } catch (const std::exception& e) {
        fail_after = stop_after = -1;
        allocation_stop = nullptr;
        std::cerr << "SHAP check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
