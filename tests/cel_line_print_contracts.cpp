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
std::stop_source* cancel_on_mask{};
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
    check(bool(r), "bounded Line print graph admitted");
    return std::move(*r);
}
DocumentData two_vert() {
    auto d = make_document(64, 32);
    auto& l = d.layers[0];
    l.family = 0x22100000;
    l.planes.clear();
    VectorLineArchive a;
    a.high_water.fill(-1);
    for (int i = 0; i < 2; ++i) {
        const int y = 160 + i * 16;
        a.vertices.push_back({2 * i, {160, y, {i}}, {}});
        a.vertices.push_back({2 * i + 1, {320, y, {i}}, {}});
        a.subcurves.push_back({i, {2 * i, 2 * i + 1, 160, y, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = i;
        m.subcurves = {i};
        m.targets = m.crosspoints = {-1, -1};
        m.scalars[4] = 144;
        m.scalars[5] = y - 16;
        m.scalars[6] = 337;
        m.scalars[7] = y + 17;
        a.models.push_back({i, m, {}});
        VectorLine line;
        line.members = {{i, 1}};
        line.half_width_bits = std::bit_cast<std::uint32_t>(4.0f);
        line.color = 0;
        line.archived_bounds = {144, y - 16, 337, y + 17};
        a.lines.push_back({i, line, {}});
        Plane p;
        p.family = i ? 0x21220001 : 0x21210001;
        p.common = l.common;
        p.common.color = i ? 0x0000ffff00000000ull : 0x000000000000ffffull;
        Writer top, refs, bundle;
        vector_refs(top, {2 * i, 2 * i + 1});
        vector_refs(top, {i});
        bundle.section(top.data);
        vector_refs(refs, {i});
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
    d.layers[0].planes[0].raster->set_pixel(15, 10, color);
    return d.layers[0];
}
void literals() {

    for (auto family : {0x22100000u, 0x24400000u})
        for (int mode : {1, 2, 4, 5})
            for (int density : {0, 50, 100}) {
                auto d = two_vert();
                auto& l = d.layers[0];
                l.family = family;
                l.common.opacity_mode = mode;
                l.common.opacity = density;
                l.common.flags[1] = 0;
                const auto wire = encode_cel(d);
                const auto out = print(d);
                const auto expected = mode == 2        ? Pixel::rgba8(85, 1, 170)
                                      : density == 100 ? Pixel::rgba8(128, 65, 192)
                                      : density == 50  ? Pixel::rgba8(192, 161, 224)
                                                       : Pixel::rgba8(255, 255, 255);
                check(
                    out.pixel(15, 10) == expected,
                    "Common-color normal cache normalizes once, then owner density or opaque selector reaches raw paper");
                check(out.pixel(0, 0) == Pixel::rgba8(255, 255, 255) && encode_cel(d) == wire,
                      "cache generation and print finish leave source geometry, materials and archive unchanged");
            }
    auto d = two_vert();
    auto& l = d.layers[0];
    l.common.x = 2;
    l.common.y = -1;
    l.common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    for (auto& p : l.planes) {
        p.common.x = -999;
        p.common.y = 999;
        p.common.width = 1;
        p.common.height = 2;
        p.common.depth = 64;
        p.common.resolution = 288;
        p.common.opacity = 0;
        p.common.opacity_mode = 5;
        p.common.flags[4] = 0;
    }
    check(
        print(d).pixel(17, 9) == Pixel::rgba8(128, 65, 192),
        "outer raw owner translation applies once, while child carrier metadata does not affect private normal masks");
    l.planes[1].common.flags[1] = 0;
    check(print(d).pixel(17, 9) == Pixel::rgba8(255, 128, 128),
          "hidden Vert child retains ownership admission but contributes no color");
    l.planes[0].common.flags[1] = 0;
    check(print(d).pixel(17, 9) == Pixel::rgba8(255, 255, 255), "all hidden Vert children leave transparent paper");
    d = two_vert();
    d.layers[0].common.x = -15;
    d.layers[0].common.y = -10;
    check(print(d).pixel(0, 0) == Pixel::rgba8(128, 65, 192),
          "negative owner translation clips cache without changing source sample");
    d = two_vert();
    d.layers[0].common.width = 16;
    d.layers[0].common.height = 11;
    check(print(d).pixel(15, 10) == Pixel::rgba8(128, 65, 192) && print(d).pixel(16, 10) == Pixel::rgba8(255, 255, 255),
          "normal cache is clipped to owner dimensions before print translation");
    for (bool dga : {false, true}) {
        d = two_vert();
        d.dga = dga;
        const auto reopened = decode_cel(encode_cel(d));
        check(print(reopened).pixel(15, 10) == Pixel::rgba8(128, 65, 192),
              "actual CEL and DGA transport retain Common-color print output");
    }
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
        for (bool variable : {false, true})
            for (bool closed : {false, true}) {
                d = decode_cel(vector_stored_line_fixture(32, kind, variable, closed, true, 0x22100000));
                d.layers[0].planes[0].common.color = 0xffff0000ffff0000ull;
                auto archive = decode_vector_line_archive(d.layers[0]);
                archive.lines[0].value.color = 0;
                d.layers[0].specific = encode_vector_line_archive(archive);
                const auto out = print(d);
                check(out.pixel(16, 8) == Pixel::rgba8(0, 255, 0),
                      "saved fixed/variable open/closed profile body prints Common green despite zero LC alpha");
                if (kind == 2 || kind == 4)
                    check(out.pixel(5, 8) == Pixel::rgba8(0, 255, 0),
                          "formal print preserves saved endpoint extension rather than rebuilding descriptors");
            }
}
void stack() {
    for (int mode : {1, 2, 4}) {
        auto d = two_vert();
        d.layers[0].common.opacity_mode = mode;
        d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 255, 0)));
        check(print(d).pixel(15, 10) == (mode == 2 ? Pixel::rgba8(85, 1, 170) : Pixel::rgba8(64, 65, 128)),
              "Line owner2 seals cache, while ordinary and owner4 continue behind to colored General");
    }
    auto d = two_vert();
    auto upper = d.layers[0];
    upper.common.opacity_mode = 2;
    upper.common.opacity = 0;
    upper.common.width = 300;
    upper.common.x = -230;
    auto lower = background(Pixel::rgba8(0, 255, 0));
    lower.planes[0].raster->set_pixel(30, 10, Pixel::rgba8(0, 255, 0));
    d.layers = {lower, upper};
    check(print(d).pixel(30, 10) == Pixel::rgba8(255, 255, 255),
          "opaque fresh blank cache block1 seals the translated logical cache extent over lower ink");
    d = two_vert();
    d.layers[0].runtime_vector_cache_present = false;
    d.layers[0].common.opacity_mode = 2;
    d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 255, 0)));
    check(print(d).pixel(15, 10) == Pixel::rgba8(0, 255, 0),
          "absent native owner cache skips even opaque print and never seals the lower owner");
}
DocumentData mixed(TextFontBackend& fonts) {
    auto d = two_vert();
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
                text.common.x = 15 - mask.origin[0] - x;
                text.common.y = 10 - mask.origin[1] - y;
                found = true;
                break;
            }
    check(found, "real platform glyph provides an independent overlapping ink location");
    d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 0, 255)));
    d.layers.push_back(text);
    return d;
}
void fonts_and_adapter(TextFontBackend& fonts) {
    auto d = mixed(fonts);
    const auto wire = encode_cel(d);
    check(print(d, CelPrintTextFonts::Platform).pixel(15, 10) == Pixel::rgba8(33, 129, 97),
          "Text green127 then normalized Line191 then opaque General blue preserve three independent terminal passes");
    std::swap(d.layers[1], d.layers[2]);
    const auto out = print(d, CelPrintTextFonts::Platform);
    check(out.pixel(15, 10) == Pixel::rgba8(65, 33, 161),
          "Line foreground then Text changes the literal three-owner complement order");
    std::swap(d.layers[1], d.layers[2]);
    check(encode_cel(d) == wire && !d.layers[2].planes[0].runtime_text_cache,
          "mixed printing publishes no font cache or source changes");
}
void boundaries() {
    {
        auto d = two_vert();
        d.layers[0].family = 0x21200000u;
        rejects([&] { render_cel_text_print_image(d); },
                "Line-only archive is malformed Paint input and cannot publish a print image");
        d.layers[0].family = 0x40001000u;
        check(!render_cel_text_print_image(d), "Vert children do not enter the independent Frame print domain");
    }
    for (auto family : {0x21110001u, 0x10000001u}) {
        auto d = two_vert();
        d.layers[0].planes[0].family = family;
        check(!render_cel_text_print_image(d), "Pure or raster sibling does not enter ordinary Vert cache path");
    }
    auto d = two_vert();
    d.layers[0].common.depth = 24;
    check(!render_cel_text_print_image(d), "owner24 cache remains outside the print profile");
    d = two_vert();
    d.layers[0].common.resolution = 0;
    rejects([&] { print(d); }, "zero Line owner DPI remains invalid");
    for (int density : {-1, 101}) {
        d = two_vert();
        d.layers[0].common.opacity = density;
        rejects([&] { print(d); }, "invalid owner density rejects");
    }
    d = two_vert();
    d.layers[0].planes[1].common.flags[1] = 0;
    d.layers[0].planes[1].specific = {1, 2, 3};
    const auto corrupt = d.layers[0].planes[1].specific;
    rejects([&] { print(d); }, "hidden malformed sibling cannot evade source graph validation");
    check(d.layers[0].planes[1].specific == corrupt, "failed producer keeps source malformed bytes intact");
    d = two_vert();
    auto a = decode_vector_line_archive(d.layers[0]);
    a.vertices[0].value.subcurves = {1};
    d.layers[0].specific = encode_vector_line_archive(a);
    rejects([&] { print(d); }, "unconsumed invalid shared attachment rejects complete cache");
    d = two_vert();
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    rejects([&] { print(d); }, "unrepresentable raw Line coordinates reject before allocation");
    d = two_vert();
    const auto color = print(d).pixel(15, 10);
    d.layers[0].specific.resize(32 * 1024 * 1024);
    check(print(d).pixel(15, 10) == color, "a large retained suffix preserves the line result");
    d = two_vert();
    const auto line = d.layers[0];
    d.layers.assign(3, line);
    check(print(d).pixel(15, 10) != Pixel::rgba8(255, 255, 255), "repeated line owners retain visible ink");
    d = two_vert();
    std::stop_source stop;
    const auto before = encode_cel(d);
    cancel_on_mask = &stop;
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
            "cancellation during real Raster8 allocation returns no partial print");
    cancel_on_mask = nullptr;
    check(stop.stop_requested() && encode_cel(d) == before, "late cancellation retains all source bytes");
    using namespace vector_render_detail;
    const VectorRenderContext ctx{64, 32, 32, 144, 16, {}, std::nullopt, 2};
    const auto empty = stored_line_cache_costs({}, ctx), seeded = stored_line_cache_costs({}, ctx, {12345, 678});
    check(seeded.storage == empty.storage + 12345 && seeded.work == empty.work + 678,
          "empty cache admission preserves the preceding aggregate ledger");
    stop.request_stop();
    rejects([&] { stored_line_cache_costs({}, ctx, {}, stop.get_token()); },
            "cache cost preparation propagates cancellation");
    d = two_vert();
    a.high_water.fill(-1);
    a.vertices.clear();
    a.subcurves.clear();
    a.models.clear();
    a.lines.clear();
    d.layers[0].specific = encode_vector_line_archive(a);
    d.layers[0].planes.clear();
    check(print(d).pixel(15, 10) == Pixel::rgba8(255, 255, 255), "zero-child owner remains a valid empty normal cache");
}
}  // namespace
void* operator new(std::size_t n) {
    if (cancel_on_mask && n == 65536) {
        auto* stop = cancel_on_mask;
        cancel_on_mask = nullptr;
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
        stack();
        boundaries();
        TextFontBackend fonts;
        fonts_and_adapter(fonts);
        std::cout << checks << " CEL Line print checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_mask = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
