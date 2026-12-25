#include "retas/layer_plane.hpp"
#include "retas/retas_resources.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/preview.hpp"
#include "retas/floating.hpp"
#include "../src/canvas/adjust_render.hpp"
#include "../src/vector/render/vector_line_output.hpp"
#include "retas/raster_export.hpp"
#include "retas/consecutive_fill.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <bit>
#include <iostream>
#include <limits>
#include <cstdlib>
#include <new>

namespace adjust_hooks {
long fail = -1, count{}, at = -1;
bool counting{};
void (*action)(void*){};
void* context{};
void visit() {
    if (counting)
        ++count;
    if (action && at-- == 0) {
        const auto fn = action;
        action = nullptr;
        fn(context);
    }
    if (fail == 0) {
        fail = -1;
        throw std::bad_alloc();
    }
    if (fail > 0)
        --fail;
}
}  // namespace adjust_hooks
void* operator new(std::size_t n) {
    adjust_hooks::visit();
    if (auto* p = std::malloc(n ? n : 1))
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
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

using namespace retas;
using namespace retas::adjust_render_detail;
using namespace retas::vector_render_detail;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char* message) {
    bool denied = false;
    try {
        f();
    } catch (const std::exception&) {
        denied = true;
    }
    check(denied, message);
}
Layer adjust(const BaseInfo& base, FilterKind kind = FilterKind::Contrast, FilterSettings settings = ContrastSettings{},
             bool scoped = false) {
    LayerCreateOptions options;
    options.family = 0x40000200;
    auto layer = make_layer(base, options);
    AdjustParameters parameters;
    parameters.kind = kind;
    parameters.settings = std::move(settings);
    layer.planes[0].specific = encode_adjust_parameters(parameters);
    Writer owner;
    owner.i32(scoped);
    layer.specific = owner.data;
    return layer;
}
Layer lift(const BaseInfo& base, int amount, bool scoped = false) {
    return adjust(base, FilterKind::Contrast, ContrastSettings{0, amount}, scoped);
}
LevelSettings red_inverse() {
    LevelSettings s;
    s.channels[1].output_low = 255;
    s.channels[1].output_high = 0;
    return s;
}
DocumentData line_source() {
    auto data = make_document(64, 32);
    auto& layer = data.layers[0];
    layer.family = 0x22100000;
    VectorLineArchive a;
    a.high_water = {1, -1, 0, 0, -1, 0};
    a.vertices = {{0, {160, 160, {0}}, {}}, {1, {320, 160, {0}}, {}}};
    a.subcurves = {{0, {0, 1, 160, 160, 0, {}}, {}}};
    VectorModelCurve m;
    m.subcurves = {0};
    m.flags = 3;
    m.targets = m.crosspoints = {-1, -1};
    m.scalars[4] = 144;
    m.scalars[5] = 144;
    m.scalars[6] = 337;
    m.scalars[7] = 177;
    a.models = {{0, m, {}}};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = std::bit_cast<std::uint32_t>(4.f);
    line.color = 0x012c12ab03000100ull;
    line.archived_bounds = {144, 144, 337, 177};
    a.lines = {{0, line, {}}};
    layer.specific = encode_vector_line_archive(a);
    Plane p;
    p.family = 0x21210001;
    p.common = layer.common;
    Writer top, refs, bundle;
    top.i32(2);
    top.i32(0);
    top.i32(1);
    top.i32(1);
    top.i32(0);
    refs.i32(1);
    refs.i32(0);
    bundle.section(top.data);
    bundle.section(refs.data);
    p.specific = bundle.data;
    layer.planes = {p};
    return data;
}
void builder_and_scope() {
    for (int count : {5, 10}) {
        ToneCurveSettings settings;
        settings.interpolation = 1;
        const std::vector<ToneCurvePoint> points =
            count == 5 ? std::vector<ToneCurvePoint>{{12, 18}, {48, 220}, {106, 35}, {190, 238}, {244, 61}}
                       : std::vector<ToneCurvePoint>{{7, 230},  {24, 15},   {43, 210}, {67, 40},   {93, 190},
                                                     {121, 20}, {151, 225}, {180, 55}, {216, 205}, {249, 12}};
        for (int c = 1; c < 4; ++c)
            settings.curves[c].points = points;
        auto data = make_document(1, 1);
        data.active_plane()->raster->set_pixel(0, 0, count == 5 ? Pixel::rgba8(12, 96, 128) : Pixel::rgba8(7, 96, 248));
        auto layer = adjust(data.base);
        Writer payload, wrapper;
        payload.i32(1);
        payload.i32(4);
        for (const auto& curve : settings.curves) {
            payload.i32(int(curve.points.size()));
            for (const auto point : curve.points) {
                payload.i32(point.x);
                payload.i32(point.y);
            }
        }
        wrapper.u32(4);
        wrapper.section(payload.data);
        layer.planes[0].specific = wrapper.data;
        data.layers.push_back(layer);
        const auto decoded = decode_adjust_parameters(wrapper.data);
        check(std::get<ToneCurveSettings>(decoded.settings) == settings &&
                  encode_adjust_parameters(decoded) == wrapper.data,
              "loaded5/10-point Adjust Bezier records decode and reencode without losing controls");
        const auto reopened = decode_cel(encode_cel(data));
        const auto expected = count == 5 ? Pixel::rgba8(20, 130, 135) : Pixel::rgba8(224, 117, 15);
        check(!reopened.has_unrendered_content() && reopened.composite().pixel(0, 0) == expected,
              "actual CEL save/reopen renders loaded Bezier records through the public compositor");
        check(render_retas_image_base(reopened, 32).pixel(0, 0) == expected,
              "native BYTE output consumes loaded Bezier tables");
        check(render_retas_image_base(reopened, 64).pixel(0, 0) == Pixel{expected.r, expected.g, expected.b, 65280},
              "native WORD output still binds the safe BYTE Bezier profile");
        auto invalid = settings;
        invalid.curves[1].points.clear();
        for (int i = 0; i < 11; ++i)
            invalid.curves[1].points.push_back({25 * i, 25 * i});
        rejects([&] { (void)adjust(data.base, FilterKind::ToneCurve, invalid); },
                "Adjust encoder rejects11 ordered Bezier controls before unsafe evaluator admission");
        payload.data.clear();
        wrapper.data.clear();
        payload.i32(1);
        payload.i32(4);
        for (const auto& curve : invalid.curves) {
            payload.i32(int(curve.points.size()));
            for (const auto point : curve.points) {
                payload.i32(point.x);
                payload.i32(point.y);
            }
        }
        wrapper.u32(4);
        wrapper.section(payload.data);
        data.layers[1].planes[0].specific = wrapper.data;
        check(data.has_unrendered_content(), "raw loaded11-point Bezier payload is reported as unrendered");
        rejects([&] { (void)data.composite(); }, "raw loaded11-point Bezier payload rejects public composition");
    }
    {
        ToneCurveSettings settings;
        settings.curves[1].points = {{0, 0}, {1, 1}, {14, 14}, {49, 49}};
        auto data = make_document(1, 1);
        data.layers.push_back(adjust(data.base, FilterKind::ToneCurve, settings));
        check((*prepare(data)[0])[0][128] == 0,
              "Adjust Spline shares the explicit rebuild zero policy for an unwritten native scratch index");
        auto& points = settings.curves[1].points;
        points.clear();
        for (int i = 0; i < 31; ++i)
            points.push_back({8 * i, 8 * i});
        points.push_back({255, 255});
        data.layers[1] = adjust(data.base, FilterKind::ToneCurve, settings);
        check((*prepare(data)[0])[0][255] == 253,
              "Adjust accepts the maximum32-point Spline and composes its final table through master");
    }
    for (int fixture = 0; fixture < 4; ++fixture) {
        ToneCurveSettings settings;
        int input{}, expected{};
        if (fixture == 0) {
            settings.curves[1].points = {{0, 0}, {3, 104}};
            input = 144;
            expected = 58;
        } else if (fixture == 1) {
            for (auto& curve : settings.curves)
                curve.points = {{0, 0}, {128, 128}, {255, 255}};
            input = 129;
            expected = 129;
        } else if (fixture == 2) {
            settings.curves[1].points = {{0, 0}, {64, 255}, {255, 255}};
            input = 10;
            expected = 34;
        } else {
            settings.interpolation = 1;
            settings.curves[1].points = {{0, 0}, {85, 255}, {170, 0}, {255, 255}};
            input = 64;
            expected = 112;
        }
        auto data = make_document(1, 1);
        data.layers.push_back(adjust(data.base, FilterKind::ToneCurve, settings));
        check((*prepare(data)[0])[0][input] == expected,
              "Adjust Tone uses native spline local grids and Bezier final sample overwrites");
    }
    for (int fixture = 0; fixture < 3; ++fixture) {
        LevelSettings settings;
        int input{}, expected{};
        if (fixture == 0) {
            settings.channels[1] = {14, 0, 58, 0, 1};
            input = 7;
            expected = 28;
        } else if (fixture == 1) {
            settings.channels[1] = {15, 1, 59, 1, 1};
            input = 1;
            expected = 0;
        } else {
            settings.channels[1].gamma = 0.42176297553891157;
            input = 33;
            expected = 1;
        }
        auto data = make_document(1, 1);
        data.layers.push_back(adjust(data.base, FilterKind::Level, settings));
        check((*prepare(data)[0])[0][input] == expected,
              "Adjust Level shares high-anchored integer endpoints and reciprocal gamma normalization");
    }
    for (const auto [depth, high, out, input, expected] :
         {std::array{32, 2, 1, 1, 0}, std::array{32, 4, 2, 3, 15}, std::array{64, 2, 1, 1, 0},
          std::array{64, 2, 1, 257, 2896}, std::array{64, 4, 2, 771, 5023}}) {
        LevelSettings s;
        s.channels[1] = {high, 0, out, 0, 2};
        Raster r(1, 1, depth);
        const auto value = std::uint16_t(depth == 32 ? input * 257 : input);
        r.set_pixel(0, 0, {value, 0, 0, 65535});
        check(!apply_filter(r, FilterKind::Level, s).rejected() &&
                  r.pixel(0, 0).r == expected * (depth == 32 ? 257 : 1),
              "Level truncates linear table before independent gamma pass");
    }
    auto data = make_document(2, 1);
    const auto raster = data.layers[0];
    data.layers = {raster, raster, lift(data.base, 20), raster,
                   adjust(data.base, FilterKind::Level, red_inverse(), true)};
    auto maps = prepare(data);
    check(maps.size() == 5 && !maps[2] && !maps[4], "derived owner remaps retain complete saved indices");
    check((*maps[0])[0][100] == 120 && (*maps[1])[0][100] == 120 && (*maps[3])[0][100] == 155 &&
              (*maps[3])[1][100] == 100,
          "reverse owner scope restores entering mapping after one ordinary owner");
    data.layers = {raster, raster, lift(data.base, 20, true)};
    data.layers[1].common.flags[1] = 0;
    maps = prepare(data);
    check(!maps[0] && maps[1] && (*maps[1])[0][100] == 120, "hidden ordinary owner consumes one-shot scope");
    data.layers = {raster, lift(data.base, 20), adjust(data.base, FilterKind::Level, red_inverse(), true)};
    maps = prepare(data);
    check((*maps[0])[0][100] == 175 && (*maps[0])[1][100] == 120,
          "later global Adjust overwrites pending restore and composes new after current");
    data.layers = {raster, lift(data.base, 20, true), lift(data.base, 30)};
    data.layers[1].common.flags[1] = 0;
    maps = prepare(data);
    check((*maps[0])[0][100] == 130, "disabled Adjust leaves preceding scope and tables unchanged");
    data.layers = {raster, lift(data.base, 20)};
    auto first = data.layers[1].planes[0];
    data.layers[1].planes.push_back(first);
    AdjustParameters inverse;
    inverse.kind = FilterKind::Level;
    inverse.settings = red_inverse();
    data.layers[1].planes[1].specific = encode_adjust_parameters(inverse);
    maps = prepare(data);
    check((*maps[0])[0][100] == 135 && (*maps[0])[1][100] == 120, "children compose in forward saved order");
    data.layers[1].planes[1].common.flags[1] = 0;
    check((*prepare(data)[0])[0][100] == 120, "hidden child does not compose");
    data.layers[1].planes.clear();
    check(prepare(data)[0] && (*prepare(data)[0])[0][100] == 100,
          "empty Adjust has explicit deterministic BYTE identity safety policy");
    data.layers[1].planes = {first};
    data.layers[1].planes[0].common.flags[1] = 0;
    check(prepare(data)[0] && (*prepare(data)[0])[0][100] == 100,
          "all-hidden Adjust retains table presence under safe identity policy");
    data.layers[1] = adjust(data.base, FilterKind::ToneCurve, ToneCurveSettings{});
    check((*prepare(data)[0])[0][255] == 253, "Tone master and channel BYTE endpoints both undersample");
    data.layers[1].common.opacity = 0;
    data.layers[1].common.flags[0] = 1;
    check((*prepare(data)[0])[0][255] == 253, "Adjust table binding ignores owner opacity and locks");
    for (int invalid : {-128, 128, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()}) {
        Writer payload, wrapper;
        payload.i32(invalid);
        payload.i32(20);
        wrapper.u32(1);
        wrapper.section(payload.data);
        data.layers[1].planes[0].specific = wrapper.data;
        check((*prepare(data)[0])[0][100] == 120,
              "invalid native contrast stage is no-write while valid brightness still composes");
        payload.data.clear();
        wrapper.data.clear();
        payload.i32(0);
        payload.i32(invalid);
        wrapper.u32(1);
        wrapper.section(payload.data);
        data.layers[1].planes[0].specific = wrapper.data;
        check((*prepare(data)[0])[0][100] == 100, "invalid native brightness stage retains BYTE identity");
    }
    for (std::uint32_t kind : {0u, 0x400u, 0x800u, 0xdeadbeefu, 0x8000u}) {
        Writer w;
        w.u32(kind);
        if (kind) {
            Writer p;
            if (kind == 0x8000) {
                p.i32(-99);
                p.f64(std::numeric_limits<double>::quiet_NaN());
                p.i32(-1);
            }
            w.section(p.data);
        }
        w.u8(0xaa);
        data.layers[1].planes[0].specific = w.data;
        check(
            prepare(data)[0] && (*prepare(data)[0])[0][123] == 123,
            "null unknown and no-write Dust helpers retain bounded BYTE identity without filter execution validation");
    }
    for (std::uint32_t kind : {8u, 0x10u, 0x20u, 0x40u, 0x80u, 0x100u, 0x200u, 0x1000u, 0x2000u, 0x4000u}) {
        Writer w;
        w.u32(kind);
        w.section({});
        data.layers[1].planes[0].specific = w.data;
        check(data.has_unrendered_content(), "unsafe active helper is reported as incomplete");
        rejects([&] { (void)data.composite(); }, "unsafe active helper rejects composition");
        data.layers[1].planes[0].common.flags[1] = 0;
        check(!data.has_unrendered_content(), "inactive unsupported helper is preserved without execution");
        data.layers[1].planes[0].common.flags[1] = 1;
    }
    data.layers[1].planes[0].specific = {0, 0, 4, 0, 0xff, 0xff, 0xff, 0xff};
    rejects([&] { prepare(data); }, "unknown helper section remains bounded");
    data.layers[1] = lift(data.base, 20);
    std::uint64_t storage{}, work = UINT64_MAX;
    rejects([&] { prepare(data, storage, work); }, "shared cumulative work exhausts before building tables");
    storage = std::uint64_t(PTRDIFF_MAX);
    work = 0;
    rejects([&] { prepare(data, storage, work); },
            "shared cumulative storage exhausts before retaining owner mappings");
    std::stop_source cancelled;
    cancelled.request_stop();
    rejects([&] { prepare(data, cancelled.get_token()); }, "cancelled planner publishes no result");
}
void terminals() {
    Tables tables;
    for (int i = 0; i < 256; ++i) {
        tables[0][i] = std::uint8_t(255 - i);
        tables[1][i] = std::uint8_t(i + 17);
        tables[2][i] = std::uint8_t(i / 2);
    }
    struct Transfer {
        int sd, td;
        Pixel source;
        unsigned density;
        bool key;
        Pixel copy, cache;
    };
    const Transfer fixtures[]{
        {32, 32, Pixel::rgba8(32, 128, 255, 128), 127, false, Pixel::rgba8(223, 145, 127, 64),
         Pixel::rgba8(247, 228, 223, 64)},
        {32,
         64,
         Pixel::rgba8(32, 128, 255, 128),
         32767,
         false,
         {57311, 37265, 32639, 16384},
         {63479, 58468, 57311, 16384}},
        {32,
         64,
         Pixel::rgba8(32, 128, 255, 128),
         32767,
         true,
         {57311, 37265, 32639, 16448},
         {63471, 58440, 57279, 16448}},
        {64,
         32,
         {0xff00, 0xfffe, 0x12ab, 0x8001},
         127,
         false,
         Pixel::rgba8(0, 16, 9, 63),
         Pixel::rgba8(192, 196, 195, 63)},
        {64, 64, {0xff00, 0xfffe, 0x12ab, 0x8001}, 32767, false, {0, 4112, 2313, 16384}, {49151, 50180, 49730, 16384}}};
    for (const auto& f : fixtures) {
        check(output_terminal::raster_source(f.source, f.sd, f.td, f.density, f.key, &tables, true) == f.copy,
              "independent typed BYTE table transfer literal");
        const auto s = output_terminal::raster_source(f.source, f.sd, f.td, f.density, f.key, &tables, false);
        check(output_terminal::behind_white({}, s, f.td) == f.cache, "independent native complement cache literal");
    }
    for (int depth : {32, 64}) {
        const auto density = depth == 32 ? 255u : 65535u;
        check(output_terminal::raster_source(Pixel::rgba8(255, 255, 255), depth, depth, density, true, &tables, true) ==
                  (depth == 32 ? Pixel::rgba8(0, 16, 127) : Pixel{0, 4112, 32639, 65535}),
              "LUT presence bypasses white key in copy branch");
        check(
            !output_terminal::raster_source(Pixel::rgba8(255, 255, 255), depth, depth, density, true, &tables, false).a,
            "noncopy white key tests original exact white before mapping");
        const auto empty = output_terminal::opaque_missing({}, &tables, depth);
        check(empty == (depth == 32 ? Pixel::rgba8(1, 17, 128) : Pixel{1, 4113, 32640, 65535}),
              "mapped absent white uses shift denominator and normalizes zero-alpha destination RGB");
    }
    check(output_terminal::opaque_present(Pixel::rgba8(100, 150, 200, 0), Pixel::rgba8(32, 128, 255, 0), 32, 32,
                                          &tables) == Pixel::rgba8(68, 40, 72),
          "opaque LUT present ignores source alpha");
    check(output_terminal::opaque_present({10000, 20000, 30000, 0}, Pixel::rgba8(32, 128, 255), 32, 64, &tables) ==
              Pixel{1776, 0, 0, 255},
          "opaque WORD LUT present preserves numeric255 alpha");
    check(output_terminal::opaque_missing(Pixel::rgba8(200, 150, 100, 127), &tables, 32) == Pixel::rgba8(73, 31, 36),
          "partial BYTE mapped missing-white literal");
    check(output_terminal::opaque_missing({50000, 40000, 30000, 32767}, &tables, 64) ==
              Pixel{17233, 9289, 13552, 65535},
          "partial WORD mapped missing-white literal");
}
void public_paths() {
    for (int depth : {32, 64})
        for (double ratio : {0.5, 2., 3., 4., 8., 16., 32.})
            for (bool adjusted : {false, true}) {
                auto data = make_document(2, 2, depth);
                data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(126, 126, 126));
                auto& plane = data.layers[0].planes[0];
                plane.common.resolution = plane.raster->resolution = data.base.dpi * ratio;
                if (adjusted)
                    data.layers.push_back(lift(data.base, 127));
                const auto before = encode_cel(data);
                const auto backing = data.layers[0].planes[0].raster->tiles.at({0, 0});
                check(PreviewScene(data).render_layers({0, 0, 2, 2}).pixel(0, 0) == PreviewPixel{},
                      "ordinary RGBA preview skips nonidentity native DPI selectors before resampling or LUT");
                check(encode_cel(data) == before && data.layers[0].planes[0].raster->tiles.at({0, 0}) == backing,
                      "skipped preview retains source metadata, bytes and physical backing");
                data.layers[0].common.opacity_mode = 2;
                check(PreviewScene(data).render_layers({0, 0, 2, 2}).pixel(0, 0) == PreviewPixel{},
                      "unsupported DPI skips opaque missing/present fills as well as normal RGBA samples");
            }
    for (double ratio : {3., 0.5})
        for (int target_depth : {32, 64}) {
            auto data = make_document(2, 1);
            data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(100, 60, 20, 128));
            data.layers.push_back(lift(data.base, 20));
            const auto copy = target_depth == 32 ? Pixel::rgba8(120, 80, 40, 128) : Pixel{30840, 20560, 10280, 32768};
            check(render_retas_image_base(data, target_depth).pixel(0, 0) == copy,
                  "native single-plane Adjust copy has an independent partial-alpha literal");
            auto skipped = data.layers[0].planes[0];
            skipped.common.resolution = data.base.dpi * ratio;
            skipped.raster->resolution = skipped.common.resolution;
            skipped.raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 255));
            data.layers[0].planes.push_back(skipped);
            const auto composed =
                target_depth == 32 ? Pixel::rgba8(121, 81, 41, 128) : Pixel{30841, 20561, 10281, 32768};
            for (bool visible : {true, false}) {
                data.layers[0].planes[1].common.flags[1] = visible;
                check(
                    render_retas_image_base(data, target_depth).pixel(0, 0) == composed,
                    "unsupported3x/half-DPI native leaf skips drawing while its raw child count suppresses fast copy");
            }
            data.layers[0].planes.erase(data.layers[0].planes.begin());
            data.layers[0].planes[0].common.flags[1] = 1;
            check(render_retas_image_base(data, target_depth).pixel(0, 0) == Pixel{},
                  "unsupported DPI dispatch skips even an opaque colorful source under Adjust");
            const auto reopened = decode_cel(encode_cel(data));
            check(render_retas_image_base(reopened, target_depth).pixel(0, 0) == Pixel{} &&
                      reopened.layers[0].planes[0].common.resolution == data.base.dpi * ratio,
                  "CEL roundtrip preserves skipped source DPI and native default output");
        }
    for (int source_depth : {32, 64})
        for (int target_depth : {32, 64}) {
            auto data = make_document(2, 1, source_depth);
            data.layers[0].planes[0].raster->set_pixel(
                0, 0, source_depth == 32 ? Pixel::rgba8(100, 60, 20) : Pixel{0x6400, 0x3cff, 0x14ab, 65535});
            data.layers.push_back(adjust(data.base, FilterKind::Level, red_inverse()));
            const auto expected = target_depth == 32
                                      ? Pixel::rgba8(155, 60, 20)
                                      : Pixel{39835, 15420, 5140, std::uint16_t(source_depth == 32 ? 65280 : 65535)};
            check(
                !data.has_unrendered_content() && render_retas_image_base(data, target_depth).pixel(0, 0) == expected,
                "public native output applies BYTE RGB lookup before typed terminal and excludes Adjust from fast-copy count");
            const auto straight = data.composite(target_depth);
            check(straight.pixel(0, 0) == Pixel::rgba8(155, 60, 20),
                  "straight composite consumes the same owner BYTE maps while retaining its existing alpha contract");
            check(data.composite_pixel(0, 0) == data.composite().pixel(0, 0),
                  "single-pixel display sampling agrees with full composite");
            const auto raw = data.layers[1].planes[0].specific;
            const auto reopened = decode_cel(encode_cel(data));
            check(reopened.layers[1].planes[0].specific == raw &&
                      render_retas_image_base(reopened, target_depth).pixel(0, 0) == expected,
                  "actual CEL save and reopen preserve helper bytes and rendered output");
        }
    {
        auto data = make_document(2, 1);
        data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(255, 255, 255));
        data.layers[0].planes[0].common.opacity_mode = 5;
        data.layers.push_back(lift(data.base, -20));
        check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(235, 235, 235),
              "public LUT white-key copy retains original white mapped RGB and alpha");
        auto hidden = data.layers[0].planes[0];
        hidden.common.flags[1] = 0;
        data.layers[0].planes.push_back(hidden);
        check(render_retas_image_base(data).pixel(0, 0) == Pixel{},
              "hidden saved child disables fast copy and original white is keyed before mapping");
    }
    {
        auto data = make_document(2, 1, 64);
        data.layers[0].planes[0].raster->set_pixel(0, 0, {0xff00, 0xfffe, 0xff00, 65535});
        data.layers[0].planes[0].common.opacity_mode = 5;
        auto hidden = data.layers[0].planes[0];
        hidden.common.flags[1] = 0;
        data.layers[0].planes.push_back(hidden);
        data.layers.push_back(lift(data.base, 0));
        check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
              "present identity table does not perform a second high-byte white key on WORD near-white");
    }
    {
        auto data = make_document(257, 1);
        data.layers[0].common.opacity_mode = 2;
        data.layers.push_back(lift(data.base, -100));
        check(render_retas_image_base(data).pixel(256, 0) == Pixel::rgba8(156, 156, 156),
              "public absent opaque block maps white before native RectFill rounding");
        check(render_retas_image_base(data, 64).pixel(256, 0) == Pixel{39836, 39836, 39836, 65535},
              "WORD absent fill uses BYTE map expansion and65536 denominator");
    }
    for (int depth : {1, 8}) {
        auto data = make_document(1, 1, depth);
        auto& r = *data.layers[0].planes[0].raster;
        r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0);
        (*r.tiles.at({0, 0}))[0] = depth == 1 ? 0x80 : 0xff;
        data.layers.push_back(lift(data.base, 20));
        check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
              "present native binary and byte-mask leaves ignore active RGB tables");
    }
    for (int scale : {2, 4, 8}) {
        auto data = make_document(1, 1, 1);
        auto& p = data.layers[0].planes[0];
        p.raster.emplace(scale, scale, 1, data.base.dpi * scale);
        p.common.width = p.common.height = scale;
        p.common.resolution = data.base.dpi * scale;
        p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(p.raster->tile_bytes(), 0);
        for (int y = 0; y < scale; ++y)
            (*p.raster->tiles.at({0, 0}))[y * 32] = std::uint8_t(0xffu << (8 - scale));
        data.layers.push_back(lift(data.base, 20));
        check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
              "scaled bitmap BYTE leaf ignores active owner RGB tables");
        if (scale == 8)
            check(render_retas_image_base(data, 64).pixel(0, 0) == Pixel{0, 0, 0, 65535},
                  "scaled bitmap WORD leaf ignores active owner RGB tables");
    }
    {
        auto data = make_document(2, 1, 24);
        auto& l = data.layers[0];
        l.common.opacity = 50;
        auto& r = *l.planes[0].raster;
        r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0);
        auto& b = *r.tiles.at({0, 0});
        b[0] = 51;
        b[1] = 34;
        b[2] = 17;
        b[3] = 128;
        auto front = make_document(2, 1).layers[0];
        front.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 128));
        data.layers.push_back(front);
        data.layers.push_back(lift(data.base, 20));
        check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(210, 27, 30, 160),
              "RGB24 ignores table while the preceding RGBA owner consumes it before one root normalization");
    }
    for (bool fallback : {false, true}) {
        auto data = make_document(2, 1);
        data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(100, 60, 20));
        if (fallback)
            data.layers[0].family = 0x10000400;
        auto excluded = data.layers[0];
        excluded.family = 0x10008000;
        data.layers.push_back(excluded);
        data.layers.push_back(lift(data.base, 20, true));
        check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(100, 60, 20),
              "excluded selection owner consumes scoped remap before native or fallback request filtering");
    }
    {
        auto data = make_document(2, 1);
        data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(100, 60, 20));
        data.layers.push_back(lift(data.base, 20));
        Document doc(data);
        AdjustParameters next;
        next.kind = FilterKind::Contrast;
        next.settings = ContrastSettings{0, -20};
        check(doc.set_adjust_parameters(1, 0, next, "adjust"), "real Adjust edit records payload history");
        check(render_retas_image_base(doc.data).pixel(0, 0) == Pixel::rgba8(80, 40, 0),
              "edited Adjust immediately changes output");
        doc.undo();
        check(render_retas_image_base(doc.data).pixel(0, 0) == Pixel::rgba8(120, 80, 40),
              "Undo recomputes derived tables");
        doc.redo();
        check(render_retas_image_base(doc.data).pixel(0, 0) == Pixel::rgba8(80, 40, 0),
              "Redo recomputes derived tables");
    }
    {
        auto data = line_source();
        data.layers.push_back(lift(data.base, 0));
        check(
            render_retas_image_base(data, 64).pixel(15, 9) == Pixel{257, 771, 4626, 75},
            "Line lookup runs after fractional owner resolve and uses General high8 rather than staged division by257");
        check(data.composite_pixel(15, 10) == data.composite().pixel(15, 10),
              "Line cache mapping agrees in full and single-pixel legacy consumers");
    }
    for (bool empty : {false, true})
        for (int depth : {32, 64}) {
            auto data = line_source();
            data.base.lengths[0].value = 513;
            data.layers[0].planes[0].common.flags[1] = !empty;
            data.layers.push_back(lift(data.base, -20));
            const auto output = render_retas_image_base(data, depth);
            for (int x : {0, 256, 300, 512})
                check(
                    output.pixel(x, 0) == Pixel::rgba8(235, 235, 235, 0),
                    "Line copy maps native pre-materialized transparent white across empty logical tiles and clipped final tile");
        }
    {
        auto data = make_document(2, 1);
        auto& layer = data.layers[0];
        layer.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(100, 60, 20, 128));
        layer.planes.push_back(layer.planes[0]);
        data.layers.push_back(adjust(data.base, FilterKind::Level, red_inverse()));
        PreviewScene snapshot(data);
        check(snapshot.render({0, 0, 2, 1}).pixel(0, 0) == PreviewPixel{181, 110, 80, 192},
              "normal PreviewScene maps each General plane before native complement composition");
        data.layers[1] = lift(data.base, 20);
        check(snapshot.render({0, 0, 2, 1}).pixel(0, 0) == PreviewPixel{181, 110, 80, 192},
              "prepared preview owns immutable derived tables across a later Adjust edit");
        const auto rebuilt = PreviewScene(data).render({0, 0, 2, 1});
        check(rebuilt.pixel(0, 0) != snapshot.render({0, 0, 2, 1}).pixel(0, 0),
              "new scene consumes changed Adjust settings");
    }
    {
        auto data = make_document(257, 1);
        data.layers[0].common.opacity_mode = 2;
        data.layers.push_back(lift(data.base, -100));
        check(PreviewScene(data).render({256, 0, 1, 1}).pixel(256, 0) == PreviewPixel{156, 156, 156, 255},
              "normal preview maps missing opaque white through RectFill terminal");
    }
    {
        auto data = make_document(3, 1);
        data.layers[0].common.flags[2] = data.layers[0].planes[0].common.flags[2] = 1;
        data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(100, 60, 20, 128));
        data.layers[0].planes[0].raster->set_pixel(1, 0, Pixel::rgba8(100, 60, 20, 128));
        data.layers.push_back(lift(data.base, 20));
        data.layers[1].common.flags[2] = 0;
        const auto captured = prepare_floating_capture(data, rectangle_selection({0, 0, 1, 1}, {}, {3, 1}));
        check(captured.floating && captured.floating->active(), "capture real local General floating source");
        const auto helper = prepare_floating_preview(captured.remainder, *captured.floating);
        const auto preview = PreviewScene(captured.remainder, captured.floating.get(), helper).render({0, 0, 3, 1});
        check(preview.pixel(0, 0) == PreviewPixel{217, 207, 197, 128},
              "fresh native local floating clones and final helper do not inherit document Adjust maps");
        check(preview.pixel(1, 0) == PreviewPixel{188, 168, 148, 128},
              "ordinary remainder retains current document Adjust maps beside unmapped floating helper");
    }
    {
        auto data = make_document(2, 1);
        data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(100, 60, 20, 128));
        data.layers[0].planes[0].common.opacity_mode = 4;
        data.layers.push_back(lift(data.base, 20));
        data.current_layer = 0;
        PreviewOptions options;
        options.plane_mode = true;
        check(PreviewScene(data, nullptr, {}, options).render({0, 0, 2, 1}).pixel(0, 0) ==
                  PreviewPixel{128, 128, 128, 255},
              "plane mask view keeps its alpha visualization separate from RGB remaps");
        Writer unknown;
        unknown.u32(0x100);
        unknown.section({});
        data.layers[1].planes[0].specific = unknown.data;
        check(PreviewScene(data, nullptr, {}, options).render({0, 0, 2, 1}).pixel(0, 0) ==
                  PreviewPixel{128, 128, 128, 255},
              "RGB-independent mask view does not build unsafe Adjust helpers");
    }
}
void live_helpers() {
    const auto source = []() {
        auto data = make_document(8, 4);
        data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(100, 60, 20));
        data.layers.push_back(lift(data.base, 0));
        data.current_layer = 1;
        return Document(data);
    };
    for (auto kind : {FilterKind::Contrast, FilterKind::Level, FilterKind::ToneCurve}) {
        auto doc = source();
        auto& owner = doc.data.layers[1];
        owner.current_plane = -1;
        owner.common.flags[2] = 0;
        owner.common.runtime_operable = false;
        owner.common.field_14 = 99;
        owner.common.flags[4] = 7;
        owner.common.color = 0xabcd1234567890efull;
        check(can_apply_document_filter(doc.data, kind),
              "Adjust query ignores owner mark/operability and invalid current child");
        owner.planes[0].common.runtime_operable = false;
        check(!can_apply_document_filter(doc.data, kind), "Adjust query requires an operable marked visible child");
        owner.planes[0].common.runtime_operable = true;
        owner.current_plane = 0;
        DustFilterResult result;
        if (kind == FilterKind::Contrast)
            result = doc.apply_contrast_filter({0, 20});
        if (kind == FilterKind::Level)
            result = doc.apply_level_filter(red_inverse());
        if (kind == FilterKind::ToneCurve)
            result = doc.apply_tone_curve_filter(ToneCurveSettings{});
        check(result.applied() && owner.planes.size() == 2 && owner.current_plane == 0 &&
                  owner.planes[0].common.flags[2] && !owner.planes[1].common.flags[2],
              "real Adjust Apply appends without selecting or clearing marks");
        check(owner.planes[1].pixels_changed && owner.planes[1].runtime_adjust_cache && doc.can_undo() &&
                  doc.modified(),
              "successful Adjust binder owns tables and typed addition history");
        check(owner.planes[1].common.field_14 == -1 && owner.planes[1].common.flags[4] == 1 &&
                  owner.planes[1].common.color == 0xabcd1234567890efull,
              "fresh helper resets ordinal and conditionally copies exact owner fixed color");
        const auto id = owner.planes[1].common.runtime_identity;
        const auto cache = owner.planes[1].runtime_adjust_cache;
        doc.undo();
        check(doc.data.layers[1].planes.size() == 1 && doc.data.layers[1].current_plane == 0 &&
                  doc.data.layers[1].planes[0].common.flags[2],
              "first Apply Undo preserves previous current and marks");
        doc.redo();
        check(doc.data.layers[1].planes.size() == 2 && doc.data.layers[1].current_plane == 1 &&
                  !doc.data.layers[1].planes[0].common.flags[2] && doc.data.layers[1].planes[1].common.flags[2] &&
                  doc.data.layers[1].planes[1].common.runtime_identity == id &&
                  doc.data.layers[1].planes[1].runtime_adjust_cache == cache,
              "Redo restores owned tables and selects only added child");
        check(can_apply_document_filter(doc.data, kind),
              "fresh helper is operable independently of its owner's operability after Redo selects it");
        doc.undo();
        check(doc.data.layers[1].current_plane == 0 && doc.data.layers[1].planes[0].common.flags[2],
              "later Undo selects previous child after Redo selection");
    }
    for (auto kind : {FilterKind::GaussianBlur, FilterKind::UnsharpMask, FilterKind::Hsv, FilterKind::ColorBalance,
                      FilterKind::Dust, FilterKind::AutoContrast, FilterKind::SharpSoft, FilterKind::SharpHard,
                      FilterKind::BlurSoft, FilterKind::BlurHard}) {
        auto doc = source();
        check(!can_apply_document_filter(doc.data, kind), "Adjust Apply query rejects raster-only kinds");
    }
    for (auto kind : {FilterKind::GaussianBlur, FilterKind::Dust}) {
        auto doc = source();
        AdjustParameters parameters;
        parameters.kind = kind;
        parameters.settings = default_filter_settings(kind);
        const auto before = doc.state_generation();
        check(doc.execute_adjust_filter(parameters, AdjustFilterExecution::AcceptedSettings).applied(),
              "explicit accepted-settings dispatcher retains helper-only1219 child");
        check(doc.data.layers[1].planes.size() == 2 && doc.data.layers[1].current_plane == 0 && !doc.can_undo() &&
                  !doc.modified() && doc.state_generation() > before,
              "1219 append has no addition history or native dirty increment");
        const auto cache = doc.data.layers[1].planes[1].runtime_adjust_cache;
        check(cache && cache->tables[0][123] == 123 && !doc.data.has_unrendered_content(),
              "fresh attached helper retains constructor identity independently of archive profile");
        const auto snapshot = PreviewScene(doc.data);
        const auto pixel = doc.data.composite().pixel(0, 0);
        if (kind == FilterKind::GaussianBlur)
            std::get<GaussianBlurSettings>(parameters.settings).size_px = 7;
        else
            std::get<DustSettings>(parameters.settings).size_px = 7;
        check(doc.accept_adjust_settings(1, 1, parameters) && !doc.can_undo() && doc.modified(),
              "1219 Setting changes parameters and dirty latch without settings history");
        check(doc.data.layers[1].planes[1].runtime_adjust_cache->tables == cache->tables &&
                  doc.data.composite().pixel(0, 0) == pixel &&
                  snapshot.render({0, 0, 1, 1}).pixel(0, 0) == PreviewScene(doc.data).render({0, 0, 1, 1}).pixel(0, 0),
              "accepted settings retain actual current tables and immutable preview");
        auto clone = doc.data.layers[1].planes[1];
        doc.insert_plane(1, 2, clone, "clone");
        doc.undo();
        doc.redo();
        check(doc.data.layers[1].planes[2].runtime_adjust_cache == clone.runtime_adjust_cache,
              "plane clone and structural history preserve owned runtime tables");
        const auto reopened = decode_cel(encode_cel(doc.data));
        check(!reopened.layers[1].planes[1].runtime_adjust_cache &&
                  reopened.layers[1].planes[1].specific == doc.data.layers[1].planes[1].specific,
              "CEL retains helper bytes but reconstructs without runtime tables");
        check(reopened.has_unrendered_content() == (kind == FilterKind::GaussianBlur),
              "archive Gaussian safety rejection stays distinct from live identity and safe Dust");
        check(prepare_raster_export(doc.data, {}).composite().pixel(0, 0) == pixel,
              "real export consumes attached tables");
        const auto active = doc.data.layers[1].planes[1].runtime_adjust_cache;
        const auto file = std::filesystem::temp_directory_path() /
                          ("retas-adjust-live-" + std::to_string(next_element_identity()) + ".cel");
        try {
            doc.save(file);
            const auto saved = decode_cel(read_file(file));
            std::filesystem::remove(file);
            check(!doc.modified() && doc.data.layers[1].planes[1].runtime_adjust_cache == active &&
                      !saved.layers[1].planes[1].runtime_adjust_cache,
                  "production Save clears native dirty and retains live tables while reopening has no session cache");
        } catch (...) {
            std::filesystem::remove(file);
            throw;
        }
        check(!doc.accept_adjust_settings(1, 1, parameters) && doc.modified(),
              "equal serialized Gaussian/Dust confirmation still sets the native dirty latch");
        if (kind == FilterKind::GaussianBlur) {
            doc.region_selection = rectangle_selection({20, 0, 1, 1}, {}, {8, 4});
            doc.region_selection.carrier_dpi = 13;
            check(!doc.bind_adjust_plane(1, 1) && doc.data.layers[1].planes[1].runtime_adjust_cache == active,
                  "disjoint live selection returns false and preserves exact cache without using carrier DPI");
            doc.data.layers[1].planes[1].common.resolution = doc.data.base.dpi * 4;
            rejects([&] { doc.bind_adjust_plane(1, 1); },
                    "plane Common DPI scales carrier bounds so formerly disjoint selection can reach unsafe path");
            check(doc.data.layers[1].planes[1].runtime_adjust_cache == active,
                  "unsafe bind refuses before table mutation");
            doc.data.layers[1].planes[1].common.resolution = doc.data.base.dpi;
            doc.region_selection = {};
            rejects([&] { doc.bind_adjust_plane(1, 1); },
                    "state0 Gaussian binding reaches unsafe offscreen even for identity cache");
        } else
            check(!doc.bind_adjust_plane(1, 1) && doc.data.layers[1].planes[1].runtime_adjust_cache == active,
                  "Dust family gate returns false without changing existing tables");
        auto previous = doc.data;
        doc.data.layers[1].planes[1].runtime_adjust_cache.reset();
        check(!modal_detail::data_same(doc.data, previous), "snapshot currency includes runtime table ownership");
        doc.data = previous;
        Writer unsafe;
        unsafe.u32(0x100);
        unsafe.section({});
        doc.data.layers[1].planes[1].specific = unsafe.data;
        check(doc.data.has_unrendered_content(),
              "direct payload replacement invalidates cache witness instead of bypassing unsafe archive profile");
    }
    {
        auto doc = source();
        AdjustParameters p;
        p.settings = ContrastSettings{0, 20};
        check(!doc.execute_adjust_filter(p, AdjustFilterExecution::AcceptedSettings).applied() &&
                  doc.data.layers[1].planes.size() == 1 && !doc.can_undo(),
              "ordinary Setup result1 deletes its temporary fresh plane");
        check(doc.accept_adjust_settings(1, 0, p), "safe existing-plane settings bind and publish helper history");
        const auto old = doc.data.layers[1].planes[0].runtime_adjust_cache;
        check(doc.data.composite().pixel(0, 0) == Pixel::rgba8(120, 80, 40),
              "native Setting table enters production compositor");
        doc.region_selection = rectangle_selection({100, 100, 1, 1}, {}, {8, 4});
        doc.undo();
        check(doc.data.composite().pixel(0, 0) == Pixel::rgba8(100, 60, 20),
              "safe helper Undo generates fresh identity rather than retaining prior tables");
        doc.redo();
        check(doc.data.composite().pixel(0, 0) == Pixel::rgba8(120, 80, 40) &&
                  doc.data.layers[1].planes[0].runtime_adjust_cache != old,
              "Redo regenerates tables from parameters rather than storing table snapshots");
    }
    for (auto kind : {FilterKind::GaussianBlur, FilterKind::Dust, FilterKind::UnsharpMask, FilterKind::Hsv,
                      FilterKind::ColorBalance}) {
        auto doc = source();
        AdjustParameters p;
        p.kind = kind;
        p.settings = default_filter_settings(kind);
        const auto before = encode_cel(doc.data);
        const auto generation = doc.state_generation();
        doc.region_selection = rectangle_selection({100, 0, 1, 1}, {}, {8, 4});
        const auto result = doc.execute_adjust_filter(p, AdjustFilterExecution::Direct);
        check(result.rejected() && encode_cel(doc.data) == before && doc.state_generation() == generation &&
                  !doc.can_undo(),
              "unsafe or false direct dispatcher refuses atomically without a dangling helper child");
        if (kind != FilterKind::GaussianBlur && kind != FilterKind::Dust) {
            doc.data.layers[1].planes[0].specific = encode_adjust_parameters(p);
            rejects([&] { doc.accept_adjust_settings(1, 0, p); },
                    "non-Gaussian helper-only Setting returns1 and reaches unsafe binder");
        }
    }
    {
        auto doc = source();
        AdjustParameters p;
        p.settings = ContrastSettings{0, 20};
        std::stop_source stop;
        stop.request_stop();
        const auto generation = doc.state_generation();
        check(doc.execute_adjust_filter(p, AdjustFilterExecution::Direct, stop.get_token()).cancelled() &&
                  !doc.can_undo() && doc.state_generation() == generation,
              "cancelled Adjust execution publishes nothing");
    }
    {
        auto doc = source();
        std::uint64_t bytes = std::uint64_t(PTRDIFF_MAX), work{};
        doc.data.layers[1].planes[0].runtime_adjust_cache = fresh_cache(doc.data.layers[1].planes[0]);
        rejects([&] { prepare(doc.data, bytes, work); },
                "live table ownership participates in cumulative render budget");
    }
    {
        auto doc = source();
        AdjustParameters p;
        p.kind = FilterKind::GaussianBlur;
        p.settings = GaussianBlurSettings{};
        doc.execute_adjust_filter(p, AdjustFilterExecution::AcceptedSettings);
        auto& plane = doc.data.layers[1].planes[1];
        auto prior = *plane.runtime_adjust_cache;
        for (int i = 0; i < 256; ++i) {
            prior.tables[0][i] = std::uint8_t(255 - i);
            prior.tables[1][i] = 17;
            prior.tables[2][i] = 42;
        }
        plane.runtime_adjust_cache = std::make_shared<const TableCache>(std::move(prior));
        const auto cache = plane.runtime_adjust_cache;
        doc.region_selection = rectangle_selection({100, 100, 1, 1}, {}, {8, 4});
        check(!doc.bind_adjust_plane(1, 1) && plane.runtime_adjust_cache == cache &&
                  doc.data.composite().pixel(0, 0) == Pixel::rgba8(155, 17, 42),
              "binder preserves three distinct prior tables rather than replacing them with identity");
        std::get<GaussianBlurSettings>(p.settings).size_px = 9;
        doc.accept_adjust_settings(1, 1, p);
        check(plane.runtime_adjust_cache->tables == cache->tables,
              "Gaussian accepted parameter update retains distinct prior tables with a new byte witness");
        plane.common.resolution = doc.data.base.dpi / 2;
        doc.data.layers[1].common.x = 1;
        doc.region_selection = rectangle_selection({0, 0, 1, 1}, {}, {8, 4});
        check(!doc.bind_adjust_plane(1, 1), "negative fractional carrier edge truncates toward zero rather than floor");
    }
    for (bool document : {false, true}) {
        auto doc = source();
        AdjustParameters p;
        p.kind = FilterKind::GaussianBlur;
        p.settings = GaussianBlurSettings{};
        doc.execute_adjust_filter(p, AdjustFilterExecution::AcceptedSettings);
        ConsecutiveFillItem item;
        item.rows.clear();
        item.layers[0] = {1, 1};
        ConsecutiveFillRuntime runtime;
        bool visited{};
        runtime.bucket_provider = [&](std::size_t) {
            visited = true;
            doc.data.layers[1].planes[1].runtime_adjust_cache.reset();
            return FillSettings{};
        };
        const auto result =
            document ? execute_consecutive_fill(doc, item, runtime) : apply_consecutive_fill(doc.data, item, runtime);
        check(visited && result.stale && !doc.data.layers[1].planes[1].runtime_adjust_cache,
              "BFIL provider cache mutation invalidates publication and retains the newer runtime state");
    }
    {
        auto doc = source();
        AdjustParameters p;
        p.settings = ContrastSettings{0, 20};
        p.payload_suffix.resize(16 * 1024 * 1024);
        const auto old = doc.data.layers[1].planes[0].specific;
        check(doc.accept_adjust_settings(1, 0, p) && doc.can_undo() &&
                  doc.data.composite().pixel(0, 0) == Pixel::rgba8(120, 80, 40),
              "a large incoming packet still updates the existing helper settings");
        check(decode_adjust_parameters(doc.data.layers[1].planes[0].specific).payload_suffix ==
                  decode_adjust_parameters(old).payload_suffix,
              "settings preserve the existing helper suffix");
        doc.undo();
        check(doc.data.layers[1].planes[0].specific == old, "large settings input retains exact plane undo");
        auto fresh = source();
        check(fresh.execute_adjust_filter(p, AdjustFilterExecution::Direct).applied() && fresh.can_undo(),
              "direct Adjust accepts a representable large payload");
    }
    {
        auto doc = source();
        AdjustParameters p;
        p.kind = FilterKind::GaussianBlur;
        p.settings = GaussianBlurSettings{};
        doc.execute_adjust_filter(p, AdjustFilterExecution::AcceptedSettings);
        doc.region_selection.state = SelectionLayerState::Mask;
        doc.region_selection.bounds = {20000, 0, 1, 1};
        doc.region_selection.carrier_size = {16384, 8192};
        doc.region_selection.mask = std::make_shared<const BinaryMask>(16384, 8192);
        check(!doc.bind_adjust_plane(1, 1),
              "Gaussian disjoint bbox admits a large borrowed carrier without inspecting unrelated coverage");
        check(doc.apply_contrast_filter({0, 20}).applied(),
              "safe Adjust Apply ignores actual mask coverage independently of the borrowed carrier area");
    }
    for (int entry = 0; entry < 3; ++entry) {
        // Copies share a tile's first interleaved buffer, and encoding can expose it.
        // Use an independent baseline and start every probe with a fresh planar tile.
        const auto before = encode_cel(source().data);
        AdjustParameters p;
        p.settings = ContrastSettings{0, 20};
        long allocations{};
        const auto run = [&](Document& doc, std::stop_token stop = {}) {
            if (entry == 0) {
                const auto result = doc.execute_adjust_filter(p, AdjustFilterExecution::Direct, stop);
                if (result.rejected() || result.cancelled())
                    throw std::runtime_error("refused");
            } else if (entry == 1)
                doc.accept_adjust_settings(1, 0, p);
            else
                doc.bind_adjust_plane(1, 0, stop);
        };
        {
            auto doc = source();
            adjust_hooks::count = 0;
            adjust_hooks::counting = true;
            run(doc);
            adjust_hooks::counting = false;
            allocations = adjust_hooks::count;
        }
        for (long i = 0; i < allocations; ++i) {
            auto doc = source();
            adjust_hooks::fail = i;
            bool refused{};
            try {
                run(doc);
            } catch (...) {
                refused = true;
            }
            const bool injected = adjust_hooks::fail == -1;
            adjust_hooks::fail = -1;
            check(injected && refused && encode_cel(doc.data) == before && !doc.modified() && !doc.can_undo() &&
                      !doc.data.layers[1].planes[0].runtime_adjust_cache,
                  "every Adjust entry allocation failure precedes live publication");
        }
        if (entry != 1)
            for (long i = 0; i < allocations; ++i) {
                auto doc = source();
                std::stop_source stop;
                adjust_hooks::context = &stop;
                adjust_hooks::at = i;
                adjust_hooks::action = +[](void* p) { static_cast<std::stop_source*>(p)->request_stop(); };
                bool refused{};
                try {
                    run(doc, stop.get_token());
                } catch (...) {
                    refused = true;
                }
                adjust_hooks::action = nullptr;
                check(refused && stop.stop_requested() && !doc.can_undo() &&
                          !doc.data.layers[1].planes[0].runtime_adjust_cache && doc.data.layers[1].planes.size() == 1,
                      "cancellation at every preparation allocation including the last publishes nothing");
            }
        {
            auto doc = source();
            adjust_hooks::at = allocations - 1;
            adjust_hooks::context = &doc;
            adjust_hooks::action = +[](void* p) {
                auto& d = *static_cast<Document*>(p);
                d.transact("newer", [](DocumentData& data) { data.layers[1].planes[0].common.name = ascii("newer"); });
            };
            bool refused{};
            try {
                run(doc);
            } catch (...) {
                refused = true;
            }
            adjust_hooks::action = nullptr;
            check(refused && doc.data.layers[1].planes.size() == 1 &&
                      doc.data.layers[1].planes[0].common.name == ascii("newer") && doc.can_undo(),
                  "late allocator reentry retains newer content and history rather than publishing stale tables");
        }
    }
    {
        auto doc = source();
        AdjustParameters p;
        p.settings = ContrastSettings{0, 20};
        adjust_hooks::at = 0;
        adjust_hooks::context = &doc;
        adjust_hooks::action = +[](void* p) {
            static_cast<Document*>(p)->data.layers[1].common.runtime_identity = next_element_identity();
        };
        bool refused{};
        try {
            doc.accept_adjust_settings(1, 0, p);
        } catch (...) {
            refused = true;
        }
        adjust_hooks::action = nullptr;
        check(refused && !doc.can_undo(),
              "raw owner identity change during capture invalidates native setting publication");
    }
    {
        auto doc = source();
        ToneCurveSettings settings;
        adjust_hooks::at = 0;
        adjust_hooks::context = &settings;
        adjust_hooks::action =
            +[](void* p) { std::get<0>(static_cast<ToneCurveSettings*>(p)->curves).points = {{0, 255}, {255, 0}}; };
        check(doc.apply_tone_curve_filter(settings).applied(), "Tone request is frozen before allocating a copy");
        adjust_hooks::action = nullptr;
        check((*prepare(doc.data)[0])[0][255] == 253,
              "Tone request uses the original complete control packet across allocator reentry");
    }
    {
        auto doc = source();
        AdjustParameters p;
        p.settings = ContrastSettings{0, 20};
        doc.accept_adjust_settings(1, 0, p);
        const auto expected = doc.data.layers[1].planes[0].specific;
        long allocations{};
        {
            auto copy = doc;
            adjust_hooks::count = 0;
            adjust_hooks::counting = true;
            copy.undo();
            adjust_hooks::counting = false;
            allocations = adjust_hooks::count;
        }
        adjust_hooks::at = allocations - 1;
        adjust_hooks::context = &doc;
        adjust_hooks::action = +[](void* p) {
            auto& d = *static_cast<Document*>(p);
            d.transact("newer", [](DocumentData& data) { data.layers[1].planes[0].common.name = ascii("newer"); });
        };
        bool refused{};
        try {
            doc.undo();
        } catch (...) {
            refused = true;
        }
        adjust_hooks::action = nullptr;
        check(refused && doc.data.layers[1].planes[0].specific == expected &&
                  doc.data.layers[1].planes[0].common.name == ascii("newer"),
              "native settings replay rejects late allocator reentry without overwriting the newer document");
    }
}
}  // namespace
int main() {
    try {
        builder_and_scope();
        terminals();
        public_paths();
        live_helpers();
        std::cout << checks << " Adjust renderer checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        adjust_hooks::fail = -1;
        adjust_hooks::action = nullptr;
        adjust_hooks::counting = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
