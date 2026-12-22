#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
std::size_t cancel_size{};
bool forbid_tiles{}, attempted_tile{};
constexpr std::uint64_t blue = 0xffffffff00000000ull;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool bad{};
    try {
        f();
    } catch (const std::exception&) {
        bad = true;
    }
    check(bad, why);
}
Raster print(const DocumentData& d) {
    auto out = render_cel_text_print_image(d);
    check(bool(out), "bounded high-DPI Paint/Select reaches public print core");
    return std::move(*out);
}
void dpi(DocumentData& d, double value) {
    auto& l = d.layers[0];
    l.common.resolution = value;
    for (auto& p : l.planes)
        p.common.resolution = value * (p.common.depth == 0 ? 16 : 1);
}
DocumentData sample(std::uint32_t root = 0x21200000, int depth = 32, int scale = 2, std::uint32_t alias = 0x22100001) {
    const bool lines = alias != 0x22100001 && alias != 0x22100002;
    auto d = lines ? vector_paint_line_fixture(depth, root, alias) : decode_cel(vector_paint_fixture(depth, root));
    auto& l = d.layers[0];
    if (!lines)
        l.planes[0].family = alias;
    auto a = decode_vector_paint_archive(l);
    a.faces[0].value.color = blue;
    for (auto& r : a.base.lines)
        r.value.color = blue;
    l.specific = encode_vector_paint_archive(a);
    dpi(d, d.base.dpi * scale);
    return decode_cel(encode_cel(d));
}
DocumentData matching_document(DocumentData d) {
    d.base = make_document(d.base.width(), d.base.height(), 32, d.layers[0].common.resolution).base;
    return d;
}
Layer lower() {
    auto l = make_document(32, 24).layers[0];
    for (auto p : {std::array{16, 8}, std::array{16, 16}, std::array{0, 0}})
        l.planes[0].raster->set_pixel(p[0], p[1], Pixel::rgba8(255, 0, 0));
    return l;
}
Layer adjust(const BaseInfo& base, bool inverse) {
    LayerCreateOptions o;
    o.family = 0x40000200;
    auto l = make_layer(base, o);
    AdjustParameters p;
    if (inverse) {
        p.kind = FilterKind::Level;
        LevelSettings s;
        s.channels[0].output_low = 255;
        s.channels[0].output_high = 0;
        p.settings = s;
    } else {
        p.kind = FilterKind::Contrast;
        p.settings = ContrastSettings{};
    }
    l.planes[0].specific = encode_adjust_parameters(p);
    Writer scope;
    scope.i32(1);
    l.specific = scope.data;
    return l;
}
DocumentData textured(std::uint32_t root, int depth, int scale, bool lines, int source_depth = 32,
                      bool compressed = true) {
    auto d = sample(root, depth, scale, lines ? 0x21120001 : 0x22100001);
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.faces[0].value = {0, 4, 0, 0};
    a.textures = {{0, vector_shape_texture_leaf(source_depth, compressed), {}}};
    a.face_high_water[5] = 0;
    l.specific = encode_vector_paint_archive(a);
    Writer refs;
    vector_refs(refs, {0});
    vector_refs(refs, {});
    vector_refs(refs, {0});
    l.planes[0].specific = refs.data;
    return d;
}
void literals_and_metadata() {
    for (auto root : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8})
                for (auto alias : {0x22100001u, 0x22100002u, 0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
                    for (int mode : {1, 2, 3, 4, 5})
                        for (int density : {0, 1, 50, 100}) {
                            auto d = sample(root, depth, scale, alias);
                            auto& l = d.layers[0];
                            l.common.opacity_mode = mode;
                            l.common.opacity = density;
                            l.common.flags[1] = 0;
                            l.runtime_vector_cache_extent = {4, 5, 6, 7};
                            const auto wire = encode_cel(d);
                            const auto out = print(d);
                            check(out.pixel(16, 16) == Pixel::rgba8(255, 255, 255) &&
                                      out.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                                  "all six aliases prepare actual32/64 caches then skip in all owner modes/densities");
                            check(
                                encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                                "high-DPI print preserves saved DPI/materials/child tuples and external runtime extent");
                        }
    for (auto root : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8})
                for (bool lines : {false, true}) {
                    auto d = sample(root, depth, scale, lines ? 0x21210001 : 0x22100001);
                    check(print(matching_document(d)).pixel(16, 16) == Pixel::rgba8(0, 0, 255) &&
                              print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
                          "unchanged owner cache parameters draw opaque blue in matching-document-DPI control");
                    for (bool dga : {false, true}) {
                        d.dga = dga;
                        const auto r = decode_cel(encode_cel(d));
                        check(r.layers[0].common.resolution == 144 * scale &&
                                  print(r).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
                              "CEL/DGA retains actual high-DPI owner and native zero child DPI-times16");
                    }
                    for (bool native_scaled_dimensions : {false, true}) {
                        auto c = d;
                        for (auto& p : c.layers[0].planes) {
                            auto& m = p.common;
                            if (native_scaled_dimensions) {
                                m.width = 32 * 16;
                                m.height = 24 * 16;
                            } else {
                                m.width = 32;
                                m.height = 24;
                                m.depth = depth;
                                m.resolution = c.layers[0].common.resolution;
                            }
                        }
                        check(print(c).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
                              "strict owner-size/depth/DPI and native depth0 ratio16 dimension tuples remain admitted");
                    }
                    if (lines) {
                        d.base = make_document(32, 24, 32, 1).base;
                        dpi(d, scale);
                        check(
                            print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
                            "mixed LC curve preparation uses actual owner DPI; substituted document DPI would have step0");
                    }
                }
}
void stack_and_frame() {
    for (auto root : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8})
                for (int mode : {1, 2, 3, 4, 5})
                    for (int table : {0, 1, 2}) {
                        auto d = sample(root, depth, scale, 0x21120001);
                        d.layers[0].common.opacity_mode = mode;
                        if (table)
                            d.layers.push_back(adjust(d.base, table == 2));
                        d.layers.insert(d.layers.begin(), lower());
                        check(
                            print(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0) &&
                                print(d).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                            "scaled color-cache skip leaves lower ink and blank pixels intact under all modes and assigned tables");
                        d.layers[1].runtime_vector_cache_present = false;
                        check(print(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                              "null high-DPI cache skips after complete strict admission");
                    }
    for (auto root : {0x21200000u, 0x20800000u}) {
        auto d = sample(root, 64);
        auto& l = d.layers[0];
        l.common.width = l.common.height = 1;
        l.common.x = 16;
        l.common.y = 16;
        l.common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
        l.common.opacity_mode = 2;
        d.layers.insert(d.layers.begin(), lower());
        check(print(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0),
              "small owner cache and raw XY do not expose opaque scaled fill");
        d.layers[1].common.x = d.layers[1].common.y = -1;
        check(print(d).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
              "negative high-DPI placement never selects a same-DPI fallback");
        d = sample(root, 64);
        d.base = make_document(600, 500, 32, 100).base;
        dpi(d, 200);
        d.base.lengths[2] = {300, 0, 100};
        d.base.lengths[3] = {250, 0, 100};
        d.base.lengths[4] = {400, 0, 100};
        d.base.lengths[5] = {300, 0, 100};
        for (int i = 0; i < 4; ++i)
            d.base.lengths[10 + i] = {double((i + 1) * 10), 0, 100};
        Layer frame;
        frame.family = 0x40001000;
        Plane p;
        p.family = 0x40001008;
        p.specific = encode_frame_parameters({{999, -999}, 100, 0});
        frame.planes.push_back(p);
        d.layers.push_back(frame);
        auto only_frame = d;
        only_frame.layers.erase(only_frame.layers.begin());
        const auto control = print(only_frame);
        check(control.pixel(105, 250) != Pixel::rgba8(255, 255, 255) && print(d).same_pixels(control),
              "prepared Paint/Select high-DPI cache contributes no alpha before independent real Frame postpass");
    }
}
void materials_and_costs() {
    for (auto root : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8})
                for (bool lines : {false, true})
                    for (int source_depth : {1, 32, 64})
                        for (bool compressed : {false, true}) {
                            auto d = textured(root, depth, scale, lines, source_depth, compressed);
                            const auto wire = encode_cel(d);
                            check(
                                print(matching_document(d)).pixel(16, 12) ==
                                    (source_depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                                "Face-only eager and mixed deferred paths draw real Texture at identical owner DPI control");
                            check(
                                print(d).pixel(16, 12) == Pixel::rgba8(255, 255, 255) && encode_cel(d) == wire,
                                "raw/compressed Texture image depth/DPI/phase remain unchanged before high-DPI color skip");
                        }
    std::vector<Bytes> nodes;
    for (int id : {0, 1}) {
        Writer n;
        n.u16(id ? 0 : 65535);
        n.u16(0);
        n.u16(id ? 65535 : 0);
        n.u16(65535);
        n.u32(id ? 0x3f800000 : 0);
        nodes.push_back(n.data);
    }
    Writer grad;
    grad.u32(1);
    vector_refs(grad, {0, 1});
    vector_refs(grad, {-17, 0, 0});
    for (int v : {128, 128, 384, 128})
        grad.i32(v);
    grad.u32(0x7fc12345);
    for (int depth : {32, 64})
        for (int scale : {2, 4, 8}) {
            auto d = decode_cel(vector_paint_fixture(depth, 0x21200000, 4, 0, 2, grad.data, nodes));
            dpi(d, 144 * scale);
            const auto wire = encode_cel(d);
            check(print(matching_document(d)).pixel(20, 12) == Pixel::rgba8(123, 0, 131),
                  "stored Paint gradient queries cache-local raw8 before single outer ownerX4 placement");
            check(print(d).pixel(20, 12) == Pixel::rgba8(255, 255, 255) && encode_cel(d) == wire,
                  "high-DPI gradient does not inherit reference affine or document ratio");
        }
    using namespace vector_render_detail;
    for (int scale : {2, 4, 8}) {
        auto d = textured(0x21200000, 64, scale, false);
        const VectorRenderContext ctx{32, 24, 64, 144.0 * scale, 16, {}, std::nullopt, 2};
        StoredLineCacheCosts costs{std::uint64_t(PTRDIFF_MAX) - 4992ull * 1024, 0};
        forbid_tiles = true;
        attempted_tile = false;
        bool limited{};
        try {
            (void)paint_cache_for_print(d.layers[0], ctx, costs, {});
        } catch (const std::length_error&) {
            limited = true;
        } catch (const std::bad_alloc&) {
        }
        forbid_tiles = false;
        check(
            limited && !attempted_tile,
            "actual eight-byte high-DPI cache is billed before eager Texture decode at discriminating4.875MiB headroom");
        for (bool lines : {false, true}) {
            d = textured(0x21200000, 64, scale, lines);
            const auto wire = encode_cel(d);
            std::stop_source stop;
            cancel_size = 262144;
            cancel_on_tile = &stop;
            rejects(
                [&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
                "eager/deferred source32 Texture allocation still observes cancellation inside otherwise skipped WORD owner");
            cancel_on_tile = nullptr;
            check(stop.stop_requested() && encode_cel(d) == wire,
                  "Texture allocation cancellation preserves the actual high-DPI source scene");
            auto a = decode_vector_paint_archive(d.layers[0]);
            a.textures[0].value = {1, 2, 3};
            d.layers[0].specific = encode_vector_paint_archive(a);
            d.layers[0].planes[0].common.flags[1] = 0;
            d.layers[0].runtime_vector_cache_present = false;
            rejects([&] { print(d); },
                    "hidden malformed Texture rejects even with high-DPI skip and null runtime cache");
        }
    }
}
void failures_and_backing() {
    for (auto root : {0x21200000u, 0x20800000u})
        for (int scale : {2, 4, 8}) {
            auto word = cel_print_detail::prepare(sample(root, 64, scale), CelPrintTextFonts::None, {}),
                 byte = cel_print_detail::prepare(sample(root, 32, scale), CelPrintTextFonts::None, {});
            check(word && byte && word->budget.bytes >= byte->budget.bytes + 262144 &&
                      word->pixels.pixel(16, 16) == Pixel{},
                  "higher-DPI skip retains actual eight-byte backing costs without intermediate alpha");
        }
    for (auto root : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8}) {
                auto d = sample(root, depth, scale);
                for (bool hidden : {false, true}) {
                    auto scene = d;
                    scene.layers[0].planes[0].common.flags[1] = !hidden;
                    const auto wire = encode_cel(scene);
                    std::stop_source stop;
                    cancel_size = depth == 32 ? 262144 : 524288;
                    cancel_on_tile = &stop;
                    rejects([&] { render_cel_text_print_image(scene, CelPrintTextFonts::None, stop.get_token()); },
                            "high-DPI cache still allocates actual-depth ink or blank tiles before scaled terminal");
                    cancel_on_tile = nullptr;
                    check(stop.stop_requested() && encode_cel(scene) == wire,
                          "late cache cancellation preserves scene bytes before publication");
                }
                d.layers[0].runtime_vector_cache_present = false;
                d.layers[0].planes[0].common.flags[1] = 0;
                d.layers[0].planes[0].specific = {0xff};
                rejects([&] { print(d); }, "null/high-DPI caches cannot bypass hidden malformed child");
                d = sample(root, depth, scale, 0x21120001);
                auto a = decode_vector_paint_archive(d.layers[0]);
                a.base.lines[0].value.half_width_bits = 0x7fc12345;
                d.layers[0].specific = encode_vector_paint_archive(a);
                d.layers[0].planes[1].common.flags[1] = 0;
                rejects([&] { print(d); }, "hidden LC numeric certification still precedes scaled skip");
                d = sample(root, depth, scale);
                for (int which : {0, 1, 2, 3, 4, 5}) {
                    auto bad = d;
                    auto& c = bad.layers[0].planes[0].common;
                    if (which == 0)
                        c.resolution = 144 * 16;
                    if (which == 1)
                        c.opacity = 50;
                    if (which == 2)
                        c.opacity_mode = 3;
                    if (which == 3)
                        c.x = 1;
                    if (which == 4)
                        c.position[0] = {1, 0, 144};
                    if (which == 5) {
                        c.width = 32;
                        c.height = 24;
                        c.depth = depth;
                        c.resolution = 144;
                    }
                    rejects(
                        [&] { print(bad); },
                        "higher-DPI print retains strict owner-relative child metadata rather than reference or document-DPI admission");
                }
                d.layers[0].planes[0].common.opacity_mode = 4;
                check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
                      "Face22100001 mode4 remains certified at high DPI");
                d.layers[0].planes[0].family = 0x22100002;
                rejects([&] { print(d); }, "Face22100002 mode4 remains rejected");
                d = sample(root, depth, scale);
                d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
                forbid_tiles = true;
                attempted_tile = false;
                bool limited{};
                try {
                    (void)render_cel_text_print_image(d);
                } catch (const std::logic_error&) {
                    limited = true;
                }
                forbid_tiles = false;
                check(limited && !attempted_tile,
                      "oversized high-DPI owner cache rejects before allocating any image tile");
                d = sample(root, depth, scale);
                d.base = make_document(257, 257).base;
                d.layers[0].common.width = d.layers[0].common.height = 257;
                d.layers[0].planes[0].common.flags[1] = 0;
                d.layers[0].common.opacity_mode = 2;
                d.layers.push_back(adjust(d.base, true));
                check(print(d).pixel(256, 256) == Pixel::rgba8(255, 255, 255),
                      "full hidden edge backing is prepared without opaque mapped-white output at higher DPI");
            }
    for (auto root : {0x21200000u, 0x20800000u})
        for (double value :
             {0.0, -144.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
            auto d = sample(root);
            dpi(d, value);
            rejects([&] { print(d); },
                    "Paint/Select DPI admission remains finite-positive before complete cache context admission");
        }
}
void adapter() {
}
}  // namespace
void* operator new(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_tile && n == cancel_size) {
            auto* s = cancel_on_tile;
            cancel_on_tile = nullptr;
            s->request_stop();
        }
    }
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
int main(int argc, char** argv) {
    try {
        literals_and_metadata();
        stack_and_frame();
        materials_and_costs();
        failures_and_backing();
        adapter();
        std::cout << checks << " CEL Paint/Select DPI print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
