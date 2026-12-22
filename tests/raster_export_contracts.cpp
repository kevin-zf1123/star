#include "retas/raster_export.hpp"
#include "retas/layer_plane.hpp"
#include "retas/retas_resources.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/frame_move.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>

namespace hooks {
long fail = -1, count{};
bool counting{}, fired{};
std::stop_source* stop{};
void visit(std::size_t n) {
    if (counting)
        ++count;
    if (stop && n == 262144) {
        fired = true;
        stop->request_stop();
    }
    if (fail == 0) {
        fail = -1;
        throw std::bad_alloc();
    }
    if (fail > 0)
        --fail;
}
}  // namespace hooks
void* operator new(std::size_t n) {
    hooks::visit(n);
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
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
DocumentData uniform(Pixel color = Pixel::rgba8(100, 60, 20, 128), int width = 8, int height = 8) {
    auto data = make_document(width, height, 32, 100);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            data.active_plane()->raster->set_pixel(x, y, color);
    return data;
}
Layer lift(const BaseInfo& base, int brightness, bool scope = false) {
    LayerCreateOptions option;
    option.family = 0x40000200;
    auto layer = make_layer(base, option);
    AdjustParameters parameters;
    parameters.settings = ContrastSettings{0, brightness};
    layer.planes[0].specific = encode_adjust_parameters(parameters);
    Writer w;
    w.i32(scope);
    layer.specific = w.data;
    return layer;
}
RasterExportOptions whole() {
    RasterExportOptions o;
    o.whole = true;
    return o;
}
DocumentData line() {
    auto data = make_document(64, 32, 32, 100);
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
    VectorLine stroke;
    stroke.members = {{0, 1}};
    stroke.half_width_bits = std::bit_cast<std::uint32_t>(4.f);
    stroke.color = 0xffff00000000ffffull;
    stroke.archived_bounds = {144, 144, 337, 177};
    a.lines = {{0, stroke, {}}};
    layer.specific = encode_vector_line_archive(a);
    Plane p;
    p.family = 0x21210001;
    p.common = layer.common;
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution = 1600;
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
void staged_raster() {
    auto data = uniform();
    data.layers.push_back(lift(data.base, 20));
    const auto before = encode_cel(data);
    const auto pointer = data.active_plane()->raster->tiles.at({0, 0});
    auto output = prepare_raster_export(data, whole());
    check(output.layers.size() == 2 && output.layers[0].family == 0x10000100 && output.layers[1].family == 0x10000100 &&
              output.layers[1].planes[0].raster->tiles.empty(),
          "Adjust remains an empty export-owned General shell after baking");
    check(output.layers[0].planes[0].raster->pixel(3, 3) == Pixel::rgba8(120, 80, 40, 128),
          "staged BYTE lookup follows target32 resolution sampling and preserves alpha");
    check(output.layers[0].common.name.empty() && output.layers[0].common.color == 0 &&
              output.layers[0].common.position[0] == Length{0, -1, 0},
          "export creates a fresh unnamed owner with native default Common metadata");
    check(encode_cel(data) == before && data.active_plane()->raster->tiles.at({0, 0}) == pointer,
          "export preserves source bytes and exact backing identity");
    const auto reopened = decode_cel(encode_cel(output));
    check(reopened.layers[0].planes[0].raster->pixel(3, 3) == Pixel::rgba8(120, 80, 40, 128) &&
              reopened.layers[1].family != 0x40000200,
          "saved export reopens without applying Adjust twice");
    data.layers[0].common.opacity = 50;
    data.active_plane()->common.flags[4] = 1;
    data.active_plane()->common.color = 0xffff6060a0a0c0c0ull;
    output = prepare_raster_export(data, whole());
    check(output.layers[0].planes[0].raster->pixel(3, 3) == Pixel::rgba8(212, 180, 116, 64),
          "fixed RGB maps through BYTE tables before density truncates alpha");
    data = uniform(Pixel::rgba8(255, 255, 255));
    data.active_plane()->common.opacity_mode = 5;
    data.layers.push_back(lift(data.base, -20));
    check(prepare_raster_export(data, whole()).layers[0].planes[0].raster->pixel(3, 3) == Pixel::rgba8(235, 235, 235),
          "staged white-key tests mapped RGB rather than original white");
    data = uniform();
    data.active_plane()->common.opacity_mode = 4;
    data.layers.push_back(lift(data.base, 20));
    check(prepare_raster_export(data, whole()).layers[0].planes[0].raster->pixel(3, 3) ==
              Pixel::rgba8(120, 80, 40, 128),
          "public export passes AlphaCopy=false even for source mode4");
    data = uniform();
    data.active_plane()->common.resolution = data.active_plane()->raster->resolution = 300;
    check(prepare_raster_export(data, whole()).layers[0].planes[0].raster->pixel(3, 3) ==
              Pixel::rgba8(100, 60, 20, 128),
          "materializer direct path uses owner DPI independently of child DPI selector leaves");
}
void scope_and_lists() {
    auto data = uniform();
    auto excluded = data.layers[0];
    excluded.family = 0x10008000;
    data.layers.push_back(excluded);
    data.layers.push_back(lift(data.base, 20, true));
    auto output = prepare_raster_export(data, whole());
    check(output.layers.size() == 2 && output.layers[0].planes[0].raster->pixel(3, 3) == Pixel::rgba8(100, 60, 20, 128),
          "excluded selection owner consumes one-shot Adjust scope before category filtering");
    const std::array<std::uint32_t, 16> families{0x12000200, 0x11000800, 0x10000100, 0x10000400, 0x14002000, 0x18004000,
                                                 0x10010000, 0x10008000, 0x20000100, 0x40000800, 0x40001000, 0x40002000,
                                                 0x40004000, 0x40008000, 0x40010000, 0x40020000};
    for (std::size_t i = 0; i < families.size(); ++i) {
        auto sample = uniform();
        sample.layers[0].family = families[i];
        if (families[i] == 0x40001000) {
            LayerCreateOptions o;
            o.family = 0x40001000;
            sample.layers[0] = make_layer(sample.base, o);
        }
        auto options = whole();
        options.include.fill(false);
        check(prepare_raster_export(sample, options).layers.empty(),
              "disabled category yields an explicitly supported empty export");
        options.include[i] = true;
        check(prepare_raster_export(sample, options).layers.size() == 1,
              "each native category enables its owner family");
    }
    data = make_document(8, 8, 32, 100);
    LayerCreateOptions factory;
    factory.family = 0x11000800;
    auto paint = make_layer(data.base, factory);
    paint.common.flags[1] = 0;
    paint.common.flags[2] = 0;
    paint.common.flags[0] = 1;
    paint.common.runtime_operable = false;
    for (auto& p : paint.planes) {
        p.common.flags[1] = 0;
        p.common.flags[2] = 0;
        p.common.runtime_operable = false;
        p.raster->set_pixel(3, 3, Pixel::rgba8(80, 40, 20, 128));
    }
    data.layers = {paint, paint};
    auto options = whole();
    options.change_main_line_color = true;
    options.main_line_color = 0xffff00000000ffffull;
    output = prepare_raster_export(data, options);
    check(
        output.layers.size() == 2 && output.current_layer == 0 && output.layers[0].common.flags[2] &&
            !output.layers[1].common.flags[2],
        "hidden production owners export despite lock/selection/operability and first production owner becomes current");
    check(output.layers[0].planes[1].raster->pixel(3, 3) == Pixel::rgba8(80, 40, 20, 128) &&
              output.layers[1].planes[1].raster->pixel(3, 3) == Pixel::rgba8(255, 0, 0, 128) &&
              output.layers[1].planes[0].raster->pixel(3, 3) == Pixel::rgba8(80, 40, 20, 128),
          "hidden primary/paint children retain separate sinks and only the last primary is recolored");
    data = uniform();
    data.layers[0].common.flags[1] = 0;
    check(prepare_raster_export(data, whole()).layers.empty(), "hidden nonproduction owner is excluded");
    data = uniform();
    factory.family = 0x40001000;
    auto frame = make_layer(data.base, factory);
    const auto payload = frame.planes[0].specific;
    frame.common.x = 7;
    data.layers.push_back(frame);
    data.base.lengths[6] = {2, 0, 100};
    output = prepare_raster_export(data);
    check(output.layers[1].planes[0].specific == payload && output.layers[1].common.x == 7 &&
              output.layers[1].current_plane == frame.current_plane,
          "Frame payload and origin clone without crop translation");
}
void page_geometry() {
    auto data = uniform(Pixel::rgba8(100, 60, 20), 32, 24);
    data.base.lengths[6] = {2, 0, 100};
    data.base.lengths[7] = {3, 0, 100};
    data.base.lengths[8] = {6, 0, 100};
    data.base.lengths[9] = {5, 0, 100};
    data.layers[0].common.x = 2;
    data.layers[0].common.y = 3;
    auto output = prepare_raster_export(data);
    check(output.base.width() == 24 && output.base.height() == 16 && output.base.lengths[2].value == 14 &&
              output.base.lengths[3].value == 9 && output.base.lengths[6].value == 0,
          "nonwhole export crops integer margins and moves BaseInfo origin");
    check(output.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(100, 60, 20),
          "crop shifts source owner before materialization");
    auto options = whole();
    options.size = RasterExportSize::Pixels;
    options.width = 64;
    options.height = 1000;
    output = prepare_raster_export(data, options);
    check(output.base.width() == 64 && output.base.height() == 48 && output.base.dpi == 200 &&
              output.base.dialog_dpi == 100,
          "whole pixel sizing derives DPI from source frame width and ignores requested height");
    options.whole = false;
    options.height = 72;
    output = prepare_raster_export(data, options);
    check(output.base.width() == 48 && output.base.height() == 48 && output.base.dpi == 200 &&
              output.base.lengths[1] == Length{48, 0, 200},
          "cropped pixel sizing uses independent vertical ratio and preserves width Length");
    options.size = RasterExportSize::Resolution;
    options.dpi = 50;
    output = prepare_raster_export(data, options);
    check(output.base.width() == 12 && output.base.height() == 8 && output.base.dpi == 50 &&
              output.base.dialog_dpi == 100,
          "resolution export changes actual DPI while retaining dialog metadata");
}
void line_materialization() {
    auto data = make_document(1, 1, 32, 100);
    auto& p = data.layers[0].planes[0];
    p.family = 0x11210001;
    p.common.width = p.common.height = 8;
    p.common.depth = 1;
    p.common.resolution = 800;
    p.raster.emplace(8, 8, 1, 800);
    p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(8192, 0);
    for (int y = 0; y < 4; ++y)
        (*p.raster->tiles.at({0, 0}))[y * 32] = 255;
    p.common.flags[4] = 1;
    p.common.color = 0xffff6060a0a0c0c0ull;
    auto options = whole();
    options.trace_value = 128;
    check(prepare_raster_export(data, options).layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(192, 160, 96),
          "32 ink bits give alpha127 and inclusive trace threshold127 admits fixed color");
    options.trace_value = 127;
    check(!prepare_raster_export(data, options).layers[0].planes[0].raster->pixel(0, 0).a,
          "trace threshold128 rejects alpha127");
    options.trace_type = 0;
    p.common.flags[4] = 0;
    data.layers[0].common.opacity = 50;
    check(prepare_raster_export(data, options).layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(0, 0, 0, 63),
          "nontrace bitmap normalizes complement RGB before applying owner density");
    data.layers[0].common.opacity = 100;
    p.common.flags[4] = 1;
    p.common.color = 0xffff333322221111ull;
    check(prepare_raster_export(data, options).layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(18, 34, 52, 127),
          "nontrace complement reciprocal/subtract truncates only after the complete binary64 expression");
    auto padding = make_document(1, 1, 32, 100);
    auto& wide = padding.layers[0].planes[0];
    wide.family = 0x11210001;
    wide.common.width = wide.common.height = 16;
    wide.common.depth = 1;
    wide.common.resolution = 1600;
    wide.raster.emplace(16, 16, 1, 1600);
    wide.raster->tiles[{0, 0}] = std::make_shared<Bytes>(8192, 255);
    const auto padded = prepare_raster_export(padding, whole());
    const auto& raw = *padded.layers[0].planes[0].raster->tiles.at({0, 0});
    check(padded.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(0, 0, 0) && raw[4] == 255 && raw[7] == 0 &&
              raw[1024] == 255 && raw[1027] == 0,
          "safe k16 temporary padding is not copied outside the final logical blend rectangle");
    auto vector = line();
    vector.layers.push_back(lift(vector.base, -20));
    options = whole();
    options.trace_type = 0;
    const auto weighted = prepare_raster_export(vector, options);
    options.trace_type = 1;
    const auto modal = prepare_raster_export(vector, options);
    const auto w = weighted.layers[0].planes[1].raster->pixel(15, 9),
               m = modal.layers[0].planes[1].raster->pixel(15, 9);
    check(w == Pixel::rgba8(235, 0, 0, 63) && !m.a,
          "quarter-cell opaque red resolves weighted alpha63 then LUT, while modal resolves transparent");
}
void refusal() {
    const auto data = uniform();
    const auto original = encode_cel(data);
    const auto pointer = data.active_plane()->raster->tiles.at({0, 0});
    auto options = whole();
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { prepare_raster_export(data, options, stop.get_token()); }, "pre-cancelled export rejects");
    stop = std::stop_source{};
    hooks::stop = &stop;
    hooks::fired = false;
    bool cancelled{};
    try {
        prepare_raster_export(data, options, stop.get_token());
    } catch (const std::exception&) {
        cancelled = true;
    }
    hooks::stop = nullptr;
    check(hooks::fired && cancelled && encode_cel(data) == original &&
              data.active_plane()->raster->tiles.at({0, 0}) == pointer,
          "mid-allocation cancellation preserves every source byte and pointer");
    hooks::count = 0;
    hooks::counting = true;
    prepare_raster_export(data, options);
    hooks::counting = false;
    const auto count = hooks::count;
    for (long i = 0; i < count; ++i) {
        hooks::fail = i;
        bool failed{};
        try {
            prepare_raster_export(data, options);
        } catch (const std::exception&) {
            failed = true;
        }
        hooks::fail = -1;
        check(failed && encode_cel(data) == original && data.active_plane()->raster->tiles.at({0, 0}) == pointer,
              "all allocation refusal points preserve the source");
    }
    auto invalid = data;
    invalid.layers[0].planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(1, 0);
    rejects([&] { prepare_raster_export(invalid, options); }, "malformed consumed physical block rejects");
    invalid = make_document(1, 1);
    auto& crowded = *invalid.active_plane()->raster;
    crowded.tiles[{0, 0}] = std::make_shared<Bytes>(crowded.tile_bytes(), 0);
    crowded.tiles[{1, 0}] = crowded.tiles.at({0, 0});
    rejects([&] { prepare_raster_export(invalid, options); },
            "metadata preflight rejects more source map entries than logical page tiles before cloning the layer");
    options.size = RasterExportSize::Resolution;
    options.dpi = std::numeric_limits<double>::infinity();
    rejects([&] { prepare_raster_export(data, options); }, "nonfinite export resolution rejects");
    auto large = make_document(8192, 8192, 32, 144);
    large.active_plane()->raster->set_pixel(8191, 8191, Pixel::rgba8(42, 56, 78));
    large.base.lengths[6] = large.base.lengths[7] = {8184, 0, 144};
    auto edge = prepare_raster_export(large);
    check(edge.base.width() == 8 && edge.base.height() == 8 &&
              edge.active_plane()->raster->pixel(7, 7) == Pixel::rgba8(42, 56, 78),
          "sparse large-page export clips the last sample to the new page");
}
}  // namespace
int main() {
    try {
        staged_raster();
        scope_and_lists();
        page_geometry();
        line_materialization();
        refusal();
        std::cout << checks << " raster export checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::stop = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
