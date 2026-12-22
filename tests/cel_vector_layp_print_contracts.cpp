#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include "../src/document/selection/selection_vector_render.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
constexpr std::array roots{0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u};
int checks{};
std::stop_source* cancel_on_tile{};
std::size_t cancel_size{};
bool forbid_tiles{}, attempted_tile{};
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
Raster print(const DocumentData& d, CelPrintPlaneMode mode = CelPrintPlaneMode::LayerPalette) {
    auto out = render_cel_text_print_image(d, CelPrintTextFonts::None, mode, {});
    check(bool(out), "certified Paint/Select/Ruler/Shape graph reaches explicit LAYP core");
    return std::move(*out);
}
bool paint(std::uint32_t root) {
    return root == 0x21200000u || root == 0x20800000u;
}
std::array<int, 2> ink(std::uint32_t root) {
    return root == 0x40004000u ? std::array{32, 16} : root == 0x40002000u ? std::array{16, 12} : std::array{16, 16};
}
DocumentData sample(std::uint32_t root, int depth = 32) {
    return decode_cel(paint(root)           ? vector_paint_fixture(depth, root)
                      : root == 0x40004000u ? vector_ruler_render_fixture(depth)
                                            : vector_shape_render_fixture(depth));
}
void dpi(DocumentData& d, double value) {
    auto& l = d.layers[0];
    l.common.resolution = value;
    if (paint(l.family))
        for (auto& p : l.planes)
            p.common.resolution = value * (p.common.depth == 0 ? 16 : 1);
}
Layer lower(const DocumentData& d) {
    auto l = make_document(d.base.width(), d.base.height()).layers[0];
    l.planes[0].common.opacity_mode = 4;
    for (auto p : {std::array{0, 0}, ink(d.layers[0].family)})
        l.planes[0].raster->set_pixel(p[0], p[1], Pixel::rgba8(255, 0, 0, 64));
    return l;
}
Layer inverse(const BaseInfo& base) {
    LayerCreateOptions o;
    o.family = 0x40000200;
    auto l = make_layer(base, o);
    AdjustParameters p;
    p.kind = FilterKind::Level;
    LevelSettings s;
    s.channels[0].output_low = 255;
    s.channels[0].output_high = 0;
    p.settings = s;
    l.planes[0].specific = encode_adjust_parameters(p);
    return l;
}
Bytes ruler_refs(bool owns) {
    Writer t, l, b, out;
    vector_refs(t, owns ? std::initializer_list<int>{0, 1} : std::initializer_list<int>{});
    vector_refs(t, owns ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    b.section(t.data);
    vector_refs(l, owns ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    b.section(l.data);
    out.section(b.data);
    vector_refs(out, {64, 65, 66});
    return out.data;
}
Bytes shape_refs(bool topology, bool line) {
    Writer t, b, l, p, out;
    vector_refs(t, topology ? std::initializer_list<int>{4, 5} : std::initializer_list<int>{});
    vector_refs(t, topology ? std::initializer_list<int>{1} : std::initializer_list<int>{});
    b.section(t.data);
    vector_refs(b, {});
    out.section(b.data);
    vector_refs(l, line ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    out.section(l.data);
    vector_refs(p, {0});
    vector_refs(p, {});
    vector_refs(p, {});
    out.section(p.data);
    vector_refs(out, {64});
    return out.data;
}
DocumentData alias(std::uint32_t root, std::uint32_t child, int depth) {
    if (paint(root)) {
        if (child == 0x22100001u || child == 0x22100002u) {
            auto d = sample(root, depth);
            d.layers[0].planes[0].family = child;
            return d;
        }
        auto d = vector_paint_line_fixture(depth, root, child);
        d.layers[0].current_plane = 1;
        return d;
    }
    auto d = sample(root, depth);
    if (child == (root == 0x40004000u ? 0x40000001u : 0x40000002u))
        return d;
    auto p = d.layers[0].planes[0];
    p.family = child;
    Writer refs;
    if (child == 0x22100001u || child == 0x22100002u) {
        d = decode_cel(vector_shape_texture_fixture(depth, 32, true));
        p = d.layers[0].planes[0];
        p.family = child;
        vector_refs(refs, {});
        vector_refs(refs, {});
        vector_refs(refs, {0});
        d.layers[0].planes[0].specific = shape_refs(true, true);
    } else {
        const bool pure = child == 0x21110001u || child == 0x21120001u;
        if (pure)
            vector_refs(refs, {0});
        else {
            Writer t, l;
            vector_refs(t, root == 0x40004000u ? std::initializer_list<int>{0, 1} : std::initializer_list<int>{4, 5});
            vector_refs(t, root == 0x40004000u ? std::initializer_list<int>{0} : std::initializer_list<int>{1});
            vector_refs(l, {0});
            refs.section(t.data);
            refs.section(l.data);
        }
        d.layers[0].planes[0].specific = root == 0x40004000u ? ruler_refs(false) : shape_refs(pure, false);
    }
    p.specific = refs.data;
    d.layers[0].planes.push_back(p);
    d.layers[0].current_plane = 1;
    return d;
}
void safe_dispatch() {
    for (auto root : roots)
        for (int depth : {32, 64})
            for (int mode : {1, 2, 3, 4, 5})
                for (int density : {0, 1, 50, 100})
                    for (bool visible : {false, true}) {
                        auto d = sample(root, depth);
                        auto& l = d.layers[0];
                        l.common.opacity_mode = mode;
                        l.common.opacity = density;
                        l.common.flags[1] = visible;
                        l.runtime_vector_cache_extent = {4, 5, 6, 7};
                        const auto wire = encode_cel(d);
                        const auto at = ink(root);
                        const auto out = print(d);
                        check(
                            out.pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255) &&
                                out.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                            "active non-mode4 child omits resolved color cache for all owner modes/densities/visibility");
                        check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                              "LAYP skip preserves source bytes and external cache extent");
                    }
    for (auto root : roots)
        for (int depth : {32, 64}) {
            auto d = sample(root, depth);
            const auto at = ink(root);
            check(print(d, CelPrintPlaneMode::Color).pixel(at[0], at[1]) != Pixel::rgba8(255, 255, 255) &&
                      print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255),
                  "real Color ink distinguishes safe LAYP skip from an empty cache");
            for (int active : {-17, -1})
                for (int child : {-17, -1, 0, 999}) {
                    d = sample(root, depth);
                    d.current_layer = active;
                    d.layers[0].current_plane = child;
                    check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255),
                          "inactive owner skips before accessing any current child index");
                }
            for (int mode : {1, 2, 3, 5}) {
                d = sample(root, depth);
                d.layers[0].planes[0].common.opacity_mode = mode;
                if (paint(root) && mode != 1)
                    rejects([&] { print(d); }, "safe native mode branch retains strict Paint child cache certificate");
                else
                    check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255),
                          "all certified non-mode4 active child modes omit color transfer");
            }
            for (int mode : {1, 2, 4}) {
                d = sample(root, depth);
                d.layers[0].common.opacity_mode = mode;
                d.layers[0].planes[0].common.opacity_mode = 4;
                d.layers.push_back(inverse(d.base));
                d.layers.insert(d.layers.begin(), lower(d));
                d.current_layer = 0;
                check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(64, 64, 64),
                      "nonactive mode4 vector does not seal active General gray even under opaque inverse transfer");
                d.layers[1].runtime_vector_cache_present = false;
                check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(64, 64, 64),
                      "nonactive null cache retains lower General LAYP");
            }
            for (double resolution :
                 {72.0, 144.0, 288.0, 432.0, 2304.0, std::nextafter(144.0, 0.0), std::nextafter(144.0, 1000.0)}) {
                d = sample(root, depth);
                dpi(d, resolution);
                d.layers[0].common.opacity_mode = 2;
                d.layers.push_back(inverse(d.base));
                check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255) &&
                          print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                      "safe vector LAYP branch never enters outer cache DPI/opaque/Adjust terminal");
            }
            for (bool dga : {false, true}) {
                d = sample(root, depth);
                d.dga = dga;
                check(print(decode_cel(encode_cel(d))).same_pixels(print(d)),
                      "CEL/DGA active non-mode4 selection survives safe LAYP dispatch");
            }
        }
}
void unsafe_selection() {
    for (auto root : roots)
        for (int depth : {32, 64})
            for (bool visible : {false, true})
                for (bool cache : {false, true}) {
                    auto d = sample(root, depth);
                    d.layers[0].common.flags[1] = visible;
                    d.layers[0].planes[0].common.flags[1] = visible;
                    d.layers[0].runtime_vector_cache_present = cache;
                    d.layers[0].common.opacity = 0;
                    d.layers[0].common.opacity_mode = 2;
                    d.layers[0].planes[0].common.opacity_mode = 4;
                    const auto wire = encode_cel(d);
                    forbid_tiles = true;
                    attempted_tile = false;
                    bool rejected{};
                    try {
                        print(d);
                    } catch (const std::invalid_argument&) {
                        rejected = true;
                    }
                    forbid_tiles = false;
                    check(
                        rejected && !attempted_tile,
                        "active mode4 vector rejects failed native Raster RTTI before cache-null or visibility/density shortcuts");
                    check(encode_cel(d) == wire, "unsafe active selection refuses without modifying archive");
                }
    for (auto root : roots)
        for (int child : {-17, -1, 1, 999}) {
            auto d = sample(root);
            d.layers[0].current_plane = child;
            rejects([&] { print(d); },
                    "active negative or out-of-range vector child index refuses native unchecked/null selection");
            check(print(d, CelPrintPlaneMode::Color).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                  "Color does not inherit LAYP-only current child constraints");
        }
    for (auto root : roots)
        for (double resolution : {72.0, 288.0, std::nextafter(144.0, 0.0)}) {
            auto d = sample(root);
            dpi(d, resolution);
            d.layers[0].planes[0].common.opacity_mode = 4;
            d.layers[0].runtime_vector_cache_present = false;
            rejects([&] { print(d); },
                    "nonmatching owner DPI cannot bypass the earlier active-child Raster RTTI refusal");
        }
    for (auto root : roots)
        for (int depth : {32, 64})
            for (auto child : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u, 0x22100001u, 0x22100002u,
                               0x40000001u, 0x40000002u}) {
                if (root == 0x40004000u && (child == 0x22100001u || child == 0x22100002u || child == 0x40000002u))
                    continue;
                if (root == 0x40002000u && child == 0x40000001u)
                    continue;
                if (paint(root) && (child == 0x40000001u || child == 0x40000002u))
                    continue;
                auto d = alias(root, child, depth);
                check(bool(render_cel_text_print_image(d)),
                      "selected alias or ownership companion is first certified by its actual Color producer");
                auto& p = d.layers[0].planes[d.layers[0].current_plane];
                p.common.opacity_mode = 4;
                p.common.flags[1] = 0;
                d.layers[0].runtime_vector_cache_present = false;
                rejects(
                    [&] { print(d); },
                    "every admitted Pure/Vert/Face/Ruler/Shape class including hidden companions fails CRasterPlane RTTI safely");
            }
    for (auto root : roots) {
        auto d = sample(root);
        auto& l = d.layers[0];
        l.planes.clear();
        l.current_plane = -1;
        if (paint(root)) {
            VectorPaintArchive a;
            a.base.high_water.fill(-1);
            a.face_high_water.fill(-1);
            l.specific = encode_vector_paint_archive(a);
        } else if (root == 0x40004000u) {
            VectorRulerArchive a;
            a.base.high_water.fill(-1);
            l.specific = encode_vector_ruler_archive(a);
        } else {
            VectorShapeArchive a;
            a.paint.base.high_water.fill(-1);
            a.paint.face_high_water.fill(-1);
            l.specific = encode_vector_shape_archive(a);
        }
        check(bool(render_cel_text_print_image(d)), "empty owner is valid Color cache input");
        rejects([&] { print(d); }, "active empty vector owner refuses NULL current child");
        d.current_layer = -1;
        check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
              "inactive empty owner completes private preparation then safely skips");
    }
    for (auto root : roots) {
        auto d = sample(root);
        d.layers[0].planes[0] = make_document(d.base.width(), d.base.height()).layers[0].planes[0];
        d.layers[0].planes[0].common.opacity_mode = 4;
        check(!render_cel_text_print_image(d, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {}),
              "true Raster child under vector owner remains outside the saved-graph certificate");
    }
}
DocumentData texture(std::uint32_t root, int depth = 64) {
    return decode_cel(root == 0x40002000u
                          ? vector_shape_texture_fixture(depth, 32, true)
                          : vector_paint_fixture(depth, root, 0, 0, 4, vector_shape_texture_leaf(32, true)));
}
void resources() {
    for (auto root : roots)
        for (int depth : {32, 64}) {
            auto d = sample(root, depth);
            const auto color = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}),
                       layp = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}, CelPrintPlaneMode::LayerPalette,
                                                        {});
            check(color && layp && color->budget.bytes == layp->budget.bytes && layp->budget.work < color->budget.work,
                  "safe LAYP skip retains complete cache storage and only omits final transfer work");
            for (bool hidden : {false, true}) {
                auto scene = d;
                for (auto& p : scene.layers[0].planes)
                    p.common.flags[1] = !hidden;
                const auto wire = encode_cel(scene);
                std::stop_source stop;
                cancel_size = depth == 64 ? 524288 : 262144;
                cancel_on_tile = &stop;
                rejects(
                    [&] {
                        cel_print_detail::prepare(scene, CelPrintTextFonts::None, {}, CelPrintPlaneMode::LayerPalette,
                                                  stop.get_token());
                    },
                    "safe LAYP skip still reaches actual-depth ink/blank allocation and cancels private preparation");
                cancel_on_tile = nullptr;
                check(stop.stop_requested() && encode_cel(scene) == wire,
                      "late LAYP cache cancellation preserves source bytes");
            }
            for (bool cache : {false, true}) {
                auto bad = d;
                bad.layers[0].planes[0].common.flags[1] = 0;
                bad.layers[0].planes[0].specific = {0xff};
                bad.layers[0].runtime_vector_cache_present = cache;
                rejects([&] { print(bad); }, "safe skip/null gate preserves complete hidden ownership admission");
            }
            auto bad = d;
            bad.layers[0].common.width = bad.layers[0].common.height = INT32_MAX;
            forbid_tiles = true;
            attempted_tile = false;
            bool bounded{};
            try {
                print(bad);
            } catch (const std::logic_error&) {
                bounded = true;
            }
            forbid_tiles = false;
            check(bounded && !attempted_tile, "safe LAYP skip rejects oversized actual cache before tile allocation");
            bad = d;
            bad.layers[0].common.resolution = 0;
            rejects([&] { print(bad); }, "LAYP skip retains finite-positive actual cache context");
            bad = d;
            bad.layers[0].common.depth = 24;
            check(!render_cel_text_print_image(bad, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {}),
                  "LAYP does not expand certified actual owner depths");
        }
    for (auto root : {0x21200000u, 0x20800000u, 0x40002000u}) {
        auto d = texture(root);
        const auto wire = encode_cel(d);
        check(print(d, CelPrintPlaneMode::Color).pixel(16, 12) == Pixel::rgba8(0, 255, 0) &&
                  print(d).pixel(16, 12) == Pixel::rgba8(255, 255, 255),
              "real Texture color distinguishes LAYP skip from absent material");
        std::stop_source stop;
        cancel_size = 262144;
        cancel_on_tile = &stop;
        rejects(
            [&] {
                cel_print_detail::prepare(d, CelPrintTextFonts::None, {}, CelPrintPlaneMode::LayerPalette,
                                          stop.get_token());
            },
            "safe LAYP skip still reaches real embedded source32 Texture decompression cancellation");
        cancel_on_tile = nullptr;
        check(stop.stop_requested() && encode_cel(d) == wire, "Texture cancellation preserves saved compressed source");
        if (root == 0x40002000u) {
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.textures[0].value = {1, 2, 3};
            d.layers[0].specific = encode_vector_shape_archive(a);
        } else {
            auto a = decode_vector_paint_archive(d.layers[0]);
            a.textures[0].value = {1, 2, 3};
            d.layers[0].specific = encode_vector_paint_archive(a);
        }
        d.layers[0].runtime_vector_cache_present = false;
        d.layers[0].planes[0].common.flags[1] = 0;
        rejects([&] { print(d); }, "hidden malformed Texture still refuses during full LAYP/null-cache admission");
    }
    for (auto root : roots) {
        auto d = sample(root);
        const auto owner = d.layers[0];
        d.current_layer = -1;
        const auto baseline = print(d);
        d.layers.assign(200, owner);
        check(print(d).same_pixels(baseline), "repeated no-op vector owners preserve the LAYP image");
    }
}
void frames_and_adapter() {
    for (auto root : roots) {
        auto d = sample(root);
        d.current_layer = -1;
        d.base = make_document(600, 500, 32, 100).base;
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
        auto control = d;
        control.layers.erase(control.layers.begin());
        check(print(d).same_pixels(print(control)) && print(d).pixel(100, 100) == Pixel::rgba8(100, 100, 100),
              "safe vector LAYP omission preserves independent Frame postpass");
    }
}
}  // namespace
void observe_raster_tile(std::size_t n) {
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
}
void* operator new(std::size_t n) {
    observe_raster_tile(n);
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
        safe_dispatch();
        unsafe_selection();
        resources();
        frames_and_adapter();
        std::cout << checks << " CEL Paint/Select/Ruler/Shape LAYP print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
