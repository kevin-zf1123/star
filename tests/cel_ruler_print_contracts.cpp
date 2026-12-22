#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "retas/layer_plane.hpp"
#include "../src/document/selection/selection_vector_render.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_cache{};
constexpr std::uint64_t red = 0x800000000000ffffull, blue = 0x8000ffff00000000ull;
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
    auto p = render_cel_text_print_image(d);
    check(bool(p), "bounded Ruler print graph admitted");
    return std::move(*p);
}
DocumentData ruler() {
    auto d = decode_cel(vector_ruler_render_fixture());
    auto& l = d.layers[0];
    auto a = decode_vector_ruler_archive(l);
    a.base.lines[0].value.color = blue;
    l.specific = encode_vector_ruler_archive(a);
    l.planes[0].common.color = red;
    return d;
}
Bytes refs(std::initializer_list<int> ids, bool owns = true) {
    Writer top, lines, bundle, out;
    vector_refs(top, owns ? std::initializer_list<int>{0, 1} : std::initializer_list<int>{});
    vector_refs(top, owns ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    bundle.section(top.data);
    vector_refs(lines, owns ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    bundle.section(lines.data);
    out.section(bundle.data);
    vector_refs(out, ids);
    return out.data;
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
Layer background() {
    auto l = make_document(64, 32).layers[0];
    for (auto at : {std::array{32, 16}, std::array{48, 16}, std::array{12, 8}, std::array{0, 0}})
        l.planes[0].raster->set_pixel(at[0], at[1], Pixel::rgba8(0, 255, 0));
    return l;
}
void literals() {
    for (int mode : {1, 2, 4, 5})
        for (int density : {0, 50, 100}) {
            auto d = ruler();
            auto& l = d.layers[0];
            l.common.opacity_mode = mode;
            l.common.opacity = density;
            l.common.flags[1] = 0;
            l.runtime_vector_cache_extent = {4, 5, 6, 7};
            const auto wire = encode_cel(d);
            const auto out = print(d);
            const auto r = mode == 2        ? Pixel::rgba8(255, 0, 0)
                           : density == 100 ? Pixel::rgba8(255, 127, 127)
                           : density == 50  ? Pixel::rgba8(255, 191, 191)
                                            : Pixel::rgba8(255, 255, 255);
            const auto b = mode == 2        ? Pixel::rgba8(0, 0, 255)
                           : density == 100 ? Pixel::rgba8(127, 127, 255)
                           : density == 50  ? Pixel::rgba8(191, 191, 255)
                                            : Pixel::rgba8(255, 255, 255);
            check(
                out.pixel(32, 16) == r && out.pixel(12, 8) == b && out.pixel(48, 16) == b,
                "Ruler begins with child Common red, Line changes later circle to LC blue, then owner density applies once");
            check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                  "private Ruler print preserves source wire and runtime cache extent");
        }
    auto d = ruler();
    auto a = decode_vector_ruler_archive(d.layers[0]);
    a.rulers[0].value.x = 192;
    a.rulers[0].value.y = 128;
    d.layers[0].specific = encode_vector_ruler_archive(a);
    d.layers[0].planes[0].specific = refs({64, 65});
    check(print(d).pixel(12, 8) == Pixel::rgba8(127, 127, 255),
          "normal2 same-child Line overwrites circle scratch before one child flush");
    d = ruler();
    a = decode_vector_ruler_archive(d.layers[0]);
    a.high_water = 67;
    a.rulers.push_back({67, a.rulers[0].value, {}});
    d.layers[0].specific = encode_vector_ruler_archive(a);
    auto p = d.layers[0].planes[0];
    p.specific = refs({67}, false);
    p.common.color = 0x80000000ffff0000ull;
    d.layers[0].planes.push_back(p);
    check(print(d).pixel(32, 16) == Pixel::rgba8(127, 192, 64),
          "different Ruler children compose in reverse before one owner resolve");
    d.layers[0].planes[1].common.flags[1] = 0;
    check(print(d).pixel(32, 16) == Pixel::rgba8(255, 127, 127),
          "hidden valid Ruler child skips publication after full admission");
    d = ruler();
    auto& c = d.layers[0].planes[0].common;
    c.width = 1;
    c.height = 2;
    c.depth = 8;
    c.resolution = 288;
    c.x = 999;
    c.y = -999;
    c.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    c.opacity = 0;
    c.opacity_mode = 5;
    check(print(d).pixel(32, 16) == Pixel::rgba8(255, 127, 127) &&
              print(d).pixel(48, 16) == Pixel::rgba8(127, 127, 255),
          "Ruler cache ignores raster-only child placement, depth, DPI, mode and density");
    d = ruler();
    d.layers[0].common.x = 2;
    d.layers[0].common.y = -1;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    check(print(d).pixel(34, 15) == Pixel::rgba8(255, 127, 127), "only raw owner XY moves the resolved Ruler cache");
    d = ruler();
    d.layers[0].common.x = -32;
    d.layers[0].common.y = -16;
    check(print(d).pixel(0, 0) == Pixel::rgba8(255, 127, 127), "negative raw origin clips resolved Ruler pixels");
    d = ruler();
    d.layers[0].common.width = 33;
    d.layers[0].common.height = 17;
    check(print(d).pixel(32, 16) == Pixel::rgba8(255, 127, 127) &&
              print(d).pixel(33, 16) == Pixel::rgba8(255, 255, 255),
          "owner dimensions clip cache before outer transfer");
    for (bool dga : {false, true}) {
        d = ruler();
        d.dga = dga;
        check(print(decode_cel(encode_cel(d))).pixel(48, 16) == Pixel::rgba8(127, 127, 255),
              "actual CEL/DGA reopen preserves Ruler print materials");
    }
    for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
        d = ruler();
        auto p = d.layers[0].planes[0];
        p.family = alias;
        Writer wire;
        if (alias == 0x21110001u || alias == 0x21120001u)
            vector_refs(wire, {0});
        else {
            Writer top, lines;
            vector_refs(top, {0, 1});
            vector_refs(top, {0});
            vector_refs(lines, {0});
            wire.section(top.data);
            wire.section(lines.data);
        }
        p.specific = wire.data;
        d.layers[0].planes[0].specific = refs({64, 65, 66}, false);
        d.layers[0].planes.push_back(p);
        check(print(d).pixel(48, 16) == Pixel::rgba8(127, 127, 255),
              "ordinary Line companion aliases own borrowed geometry without an independent Ruler draw pass");
        d.layers[0].planes[0].specific = refs({}, false);
        check(print(d).pixel(12, 8) == Pixel::rgba8(255, 255, 255),
              "a companion with nonempty LC and no Ruler extension contributes no ink itself");
        d.layers[0].planes[0].specific = refs({64}, true);
        d.layers[0].planes[1].common.flags[1] = 0;
        rejects([&] { print(d); }, "hidden companion competing with combined Ruler ownership rejects whole output");
    }
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
        for (bool variable : {false, true})
            for (bool closed : {false, true}) {
                d = decode_cel(vector_ruler_profile_fixture(32, kind, variable, closed, true));
                check(print(d).pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                      "stored endpoint/width/closure Ruler profiles retain later-circle LC material");
                if (kind == 2 || kind == 4)
                    check(print(d).pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                          "saved endpoint extension reaches print cache");
            }
}
void gates_and_stack() {
    auto d = ruler();
    auto a = decode_vector_ruler_archive(d.layers[0]);
    a.base.models[0].value.scalars[4] = 99999;
    a.base.models[0].value.scalars[6] = 100000;
    d.layers[0].specific = encode_vector_ruler_archive(a);
    check(print(d).pixel(12, 8) == Pixel::rgba8(255, 255, 255) && print(d).pixel(48, 16) == Pixel::rgba8(127, 127, 255),
          "Model gate suppresses Line ink while intersecting LC still changes circle material");
    a.base.lines[0].value.archived_bounds = {99999, 99999, 100000, 100000};
    d.layers[0].specific = encode_vector_ruler_archive(a);
    check(print(d).pixel(48, 16) == Pixel::rgba8(255, 127, 127),
          "missed LC gate preserves Common material for later circle");
    d = ruler();
    d.base = make_document(520, 32).base;
    d.layers[0].common.width = 520;
    a = decode_vector_ruler_archive(d.layers[0]);
    a.rulers[2].value.x = 4352;
    d.layers[0].specific = encode_vector_ruler_archive(a);
    check(print(d).pixel(272, 16) == Pixel::rgba8(255, 127, 127),
          "new physical block resets child material before Ruler commands");
    for (int mode : {1, 2, 4}) {
        d = ruler();
        d.layers[0].common.opacity_mode = mode;
        d.layers.insert(d.layers.begin(), background());
        check(print(d).pixel(32, 16) == (mode == 2 ? Pixel::rgba8(255, 0, 0) : Pixel::rgba8(128, 127, 0)),
              "normal and mode4 continue to lower General while opaque seals Ruler cache");
    }
    d = ruler();
    d.layers[0].common.opacity_mode = 2;
    d.layers[0].runtime_vector_cache_present = false;
    d.layers.insert(d.layers.begin(), background());
    check(print(d).pixel(32, 16) == Pixel::rgba8(0, 255, 0), "null Ruler cache skips opaque transfer");
    d = ruler();
    d.layers.push_back(inverse(d.base));
    check(print(d).pixel(32, 16) == Pixel::rgba8(127, 255, 255),
          "Adjust maps resolved Ruler color once at the outer terminal");
    d.layers[0].common.opacity_mode = 2;
    const auto out = print(d);
    check(out.pixel(32, 16) == Pixel::rgba8(0, 255, 255) && out.pixel(0, 0) == Pixel::rgba8(0, 0, 0),
          "opaque Ruler consumes mapped ink and present fresh white A0 independently");
}
void blanks_and_failures() {
    for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
        auto d = make_document(size[0], size[1]);
        auto& l = d.layers[0];
        l.family = 0x40004000;
        l.common.opacity_mode = 2;
        l.planes.clear();
        l.current_plane = -1;
        VectorRulerArchive a;
        a.base.high_water.fill(-1);
        l.specific = encode_vector_ruler_archive(a);
        d.layers.push_back(inverse(d.base));
        check(print(d).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0),
              "empty fresh Ruler logical and edge blocks retain present white A0 LUT arithmetic");
        check(print(decode_cel(encode_cel(d))).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
              "empty Ruler collection reopens with fresh cache semantics");
    }
    auto d = ruler();
    const auto wire = encode_cel(d);
    std::stop_source stop;
    cancel_on_cache = &stop;
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
            "late Ruler allocation cancellation publishes no partial print");
    cancel_on_cache = nullptr;
    check(stop.stop_requested() && encode_cel(d) == wire, "cancelled Ruler rendering preserves complete source bytes");
    d = decode_cel(vector_ruler_profile_fixture());
    auto a = decode_vector_ruler_archive(d.layers[0]);
    a.base.crosspoints[0].value.words[0] = 99;
    d.layers[0].specific = encode_vector_ruler_archive(a);
    d.layers[0].planes[0].common.flags[1] = 0;
    rejects([&] { print(d); }, "hidden active malformed Ruler profile rejects whole image");
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { print(d); }, "null Ruler cache does not bypass hidden graph validation");
    d = ruler();
    d.layers[0].common.depth = 24;
    check(!render_cel_text_print_image(d), "unsupported Ruler depth retains its print certificate");
    d = ruler();
    d.layers[0].common.resolution = 0;
    rejects([&] { print(d); }, "zero Ruler owner DPI remains invalid");
    d = ruler();
    d.layers[0].planes[0].family = 0x40000002;
    check(!render_cel_text_print_image(d), "Shape commands are not reinterpreted as Ruler input");
    d = ruler();
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    rejects([&] { print(d); }, "unrepresentable raw Ruler cache extent rejects before allocation");
    d = ruler();
    const auto l = d.layers[0];
    const auto one = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
    d.layers.assign(200, l);
    const auto many = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
    check(one && many && many->budget.bytes > one->budget.bytes && many->budget.work > one->budget.work,
          "repeated Ruler owners accumulate both cache bytes and rendering work");
    using namespace vector_render_detail;
    const VectorRenderContext ctx{64, 32, 32, 144, 16, {}, std::nullopt, 2};
    const auto base = ruler_output_costs({}, ctx, {}), seeded = ruler_output_costs({}, ctx, {12345, 678});
    check(seeded.storage == base.storage + 12345 && seeded.work == base.work + 678,
          "empty Ruler costs preserve preceding storage and work exactly");
    rejects([&] { ruler_output_costs({}, ctx, {}, stop.get_token()); },
            "Ruler cost preparation propagates cancellation");
    const auto geometry = decode_vector_ruler_geometries(ruler().layers[0]);
    const auto reservation = geometry.front().reserved_storage;
    const auto full = ruler_output_costs(geometry, ctx, {}),
               full_seeded = ruler_output_costs(geometry, ctx, {12345, 678});
    check(full_seeded.storage == full.storage + 12345 && full_seeded.work == full.work + 678 &&
              geometry.front().reserved_storage == reservation,
          "nonempty Ruler source retains exact additive seeds without changing borrowed reservations");
    rejects([&] { ruler_output_costs({}, ctx, {std::uint64_t(PTRDIFF_MAX) + 1, 0}); },
            "invalid preceding Ruler storage rejects before subtraction");
    rejects([&] { ruler_output_costs(geometry, ctx, {0, UINT64_MAX}); },
            "invalid preceding Ruler work rejects before subtraction");
}
}  // namespace
void* operator new(std::size_t n) {
    if (cancel_on_cache && n == 262144) {
        auto* s = cancel_on_cache;
        cancel_on_cache = nullptr;
        s->request_stop();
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
        literals();
        gates_and_stack();
        blanks_and_failures();
        std::cout << checks << " CEL Ruler print checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_cache = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
