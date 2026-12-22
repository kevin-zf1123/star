#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_cache{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
Raster print(const DocumentData& d, CelPrintTextFonts fonts = CelPrintTextFonts::None) {
    auto r = render_cel_text_print_image(d, fonts);
    check(bool(r), "bounded Temp print graph admitted");
    return std::move(*r);
}
DocumentData two_lc(bool zero = false, bool separate = false) {
    auto d = make_document(64, 32);
    auto& l = d.layers[0];
    l.family = 0x20000200;
    l.planes.clear();
    VectorLineArchive a;
    a.high_water.fill(-1);
    for (int i = 0; i < 2; ++i) {
        a.vertices.push_back({2 * i, {128, 256, {i}}, {}});
        a.vertices.push_back({2 * i + 1, {768, 256, {i}}, {}});
        a.subcurves.push_back({i, {2 * i, 2 * i + 1, 128, 256, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = i;
        m.subcurves = {i};
        m.targets = m.crosspoints = {-1, -1};
        m.scalars = {128, 256, 769, 257, 64, 192, 833, 321};
        a.models.push_back({i, m, {}});
        VectorLine line;
        line.members = {{i, 1}};
        line.half_width_bits = std::bit_cast<std::uint32_t>(48.0f);
        line.color = i ? (zero ? 0x0000ffff00000000ull : 0x8000ffff00000000ull) : 0x800000000000ffffull;
        line.archived_bounds = {64, 192, 833, 321};
        a.lines.push_back({i, line, {}});
    }
    for (int i = 0; i < (separate ? 2 : 1); ++i) {
        Plane p;
        p.family = i ? 0x21220001 : 0x21210001;
        p.common = l.common;
        p.common.color = 0xffff0000ffff0000ull;
        Writer top, refs, bundle;
        if (separate) {
            if (i) {
                vector_refs(top, {2, 3});
                vector_refs(top, {1});
                vector_refs(refs, {1});
            } else {
                vector_refs(top, {0, 1});
                vector_refs(top, {0});
                vector_refs(refs, {0});
            }
        } else {
            vector_refs(top, {0, 1, 2, 3});
            vector_refs(top, {0, 1});
            vector_refs(refs, {0, 1});
        }
        bundle.section(top.data);
        bundle.section(refs.data);
        p.specific = bundle.data;
        l.planes.push_back(std::move(p));
    }
    a.high_water = {3, -1, 1, 1, -1, 1};
    l.specific = encode_vector_line_archive(a);
    return d;
}
Layer background(Pixel color) {
    auto d = make_document(64, 32);
    d.layers[0].planes[0].raster->set_pixel(16, 16, color);
    return d.layers[0];
}
void literals() {

    for (bool separate : {false, true})
        for (int mode : {1, 2, 4, 5})
            for (int density : {0, 50, 100}) {
                auto d = two_lc(false, separate);
                auto& l = d.layers[0];
                l.common.opacity_mode = mode;
                l.common.opacity = density;
                l.common.flags[1] = 0;
                const auto wire = encode_cel(d);
                const auto out = print(d);
                check(out.pixel(16, 16) == (mode == 2        ? Pixel::rgba8(83, 0, 170)
                                            : density == 100 ? Pixel::rgba8(127, 64, 192)
                                            : density == 50  ? Pixel::rgba8(191, 160, 224)
                                                             : Pixel::rgba8(255, 255, 255)),
                      "Temp normal1 LC cache has no Common-mask normalization, then owner alpha applies once");
                check(encode_cel(d) == wire, "printing keeps raw LC colors, geometry and source backing unchanged");
            }
    auto d = two_lc(true);
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 127, 127),
          "normal1 alpha0 LC does not erase previous material, unlike Motion AA2 overwrite");
    using namespace vector_render_detail;
    const auto g = decode_stored_line_planes(d.layers[0]);
    const VectorRenderContext aa{64, 32, 32, 144, 16, {}, std::nullopt, 2};
    check(!render_stored_line_output(g, aa, StoredLineOutputSampling::AA2).pixel(16, 16).a,
          "independent Motion AA2 control actually erases the same LC sequence");
    d = two_lc(false, true);
    std::swap(d.layers[0].planes[0], d.layers[0].planes[1]);
    check(print(d).pixel(16, 16) == Pixel::rgba8(192, 64, 127),
          "Temp child order is reversed independently of the reverse LC order");
    d = two_lc();
    auto& l = d.layers[0];
    l.common.x = 2;
    l.common.y = -1;
    l.common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    l.common.flags[4] = 1;
    l.common.color = 0xffff0000ffff0000ull;
    for (auto& p : l.planes) {
        p.common.x = -999;
        p.common.y = 999;
        p.common.width = 1;
        p.common.height = 2;
        p.common.depth = 64;
        p.common.resolution = 288;
        p.common.opacity = 0;
        p.common.opacity_mode = 5;
        p.common.flags[4] = 1;
    }
    check(print(d).pixel(18, 15) == Pixel::rgba8(127, 64, 192),
          "only outer raw owner XY moves LC cache; owner/child fixed and child carrier fields do not replace LC RGB");
    d = two_lc();
    d.layers[0].common.x = -16;
    d.layers[0].common.y = -16;
    check(print(d).pixel(0, 0) == Pixel::rgba8(127, 64, 192), "negative placement retains the source LC sample");
    d = two_lc();
    d.layers[0].common.width = 17;
    d.layers[0].common.height = 17;
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 64, 192) && print(d).pixel(17, 16) == Pixel::rgba8(255, 255, 255),
          "owner cache dimensions clip Temp before outer placement");
    for (bool dga : {false, true}) {
        d = two_lc();
        d.dga = dga;
        check(print(decode_cel(encode_cel(d))).pixel(16, 16) == Pixel::rgba8(127, 64, 192),
              "actual CEL/DGA round trip preserves normal1 LC print semantics");
    }
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
        for (bool variable : {false, true})
            for (bool closed : {false, true}) {
                d = decode_cel(vector_stored_line_fixture(32, kind, variable, closed, true));
                const auto out = print(d);
                check(out.pixel(16, 8) == Pixel::rgba8(0, 0, 255),
                      "Temp saved open/closed and fixed/variable profile bodies print LC blue");
                if (kind == 2 || kind == 4)
                    check(out.pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                          "Temp normal1 uses actual saved endpoint extension");
            }
    for (auto family : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
        d = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, 0x20000200, family));
        d.layers[0].planes[0].common.color = 0xffff0000ffff0000ull;
        check(
            print(d).pixel(5, 8) == Pixel::rgba8(0, 0, 255),
            "each actual Pure/Vert alias keeps its own wire grammar and prints saved LC blue rather than Common green");
    }
}
void stack_and_bounds() {
    for (int mode : {1, 2, 4}) {
        auto d = two_lc();
        d.layers[0].common.opacity_mode = mode;
        d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 255, 0)));
        check(print(d).pixel(16, 16) == (mode == 2 ? Pixel::rgba8(83, 0, 170) : Pixel::rgba8(63, 64, 128)),
              "Temp ordinary/mode4 continue behind to General, while mode2 seals the cache");
    }
    auto d = two_lc();
    d.layers[0].planes[0].common.flags[1] = 0;
    d.layers[0].common.opacity_mode = 2;
    d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 255, 0)));
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
          "present empty Temp cache still supplies opaque white");
    d.layers[1].runtime_vector_cache_present = false;
    check(print(d).pixel(16, 16) == Pixel::rgba8(0, 255, 0), "absent Temp cache skips owner2 instead of filling white");
    d = two_lc(false, true);
    d.layers[0].planes[1].common.flags[1] = 0;
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 127, 127),
          "hidden sibling is not composited after complete source admission");
    d.layers[0].planes[1].specific = {1, 2, 3};
    rejects([&] { print(d); }, "hidden malformed Temp sibling still rejects complete output");
    d = two_lc();
    d.layers[0].common.depth = 24;
    check(!render_cel_text_print_image(d), "Temp24 remains outside the typed cache print profile");
    d = two_lc();
    d.layers[0].common.resolution = 0;
    rejects([&] { print(d); }, "zero Temp owner DPI remains invalid");
    d = two_lc();
    d.layers[0].planes[0].family = 0x22100001;
    check(!render_cel_text_print_image(d), "Face children retain separate cache semantics");
    d = two_lc();
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    rejects([&] { print(d); }, "invalid Temp owner dimensions fail before allocation");
    d = two_lc();
    const auto owner = d.layers[0];
    d.layers.assign(4, owner);
    check(print(d).pixel(16, 16) != Pixel::rgba8(255, 255, 255), "repeated Temp owners retain visible line coverage");
    d = two_lc();
    const auto before = encode_cel(d);
    std::stop_source stop;
    cancel_on_cache = &stop;
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
            "late cache allocation cancellation returns no partial print");
    cancel_on_cache = nullptr;
    check(stop.stop_requested() && encode_cel(d) == before, "cancelled Temp producer preserves complete input bytes");
    using namespace vector_render_detail;
    const VectorRenderContext ctx{64, 32, 32, 144, 16, {}, std::nullopt, 1};
    const auto empty = stored_line_output_costs({}, ctx, StoredLineOutputSampling::Plain1x),
               seeded = stored_line_output_costs({}, ctx, StoredLineOutputSampling::Plain1x, {12345, 678});
    check(seeded.storage == empty.storage + 12345 && seeded.work == empty.work + 678,
          "empty Temp costs preserve all preceding reservations");
    rejects([&] { stored_line_output_costs({}, ctx, StoredLineOutputSampling::Plain1x, {}, stop.get_token()); },
            "Temp cost preparation propagates stop");
}
void mixed(TextFontBackend& fonts) {
    auto d = two_lc();
    Layer text;
    text.family = 0x40000800;
    text.common.opacity = 50;
    Plane p;
    p.family = 0x40000004;
    TextParameters t;
    t.text = ascii("H");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {8, 8};
    t.text_color = 0xff00;
    p.specific = encode_text_parameters(t);
    text.planes = {p};
    auto probe = d;
    probe.layers = {text};
    fonts.prepare_image(probe);
    const auto& mask = probe.layers[0].planes[0].runtime_text_cache->masks->glyph;
    bool found{};
    for (int y = 0; y < mask.raster.height && !found; ++y)
        for (int x = 0; x < mask.raster.width; ++x)
            if (mask.raster.pixel(x, y).a) {
                text.common.x = 16 - mask.origin[0] - x;
                text.common.y = 16 - mask.origin[1] - y;
                found = true;
                break;
            }
    check(found, "actual platform glyph supplies an overlapping ink location");
    d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 0, 255)));
    d.layers.push_back(text);
    check(print(d, CelPrintTextFonts::Platform).pixel(16, 16) == Pixel::rgba8(32, 128, 97),
          "Text then Temp normal1 then General preserve three distinct passes");
    std::swap(d.layers[1], d.layers[2]);
    const auto out = print(d, CelPrintTextFonts::Platform);
    check(out.pixel(16, 16) == Pixel::rgba8(64, 32, 161), "Temp foreground reverses the three-owner literal");
}
}  // namespace
void* operator new(std::size_t n) {
    if (cancel_on_cache && n == 262144) {
        auto* stop = cancel_on_cache;
        cancel_on_cache = nullptr;
        stop->request_stop();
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
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        literals();
        stack_and_bounds();
        TextFontBackend fonts;
        mixed(fonts);
        std::cout << checks << " CEL Temp print checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_cache = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
