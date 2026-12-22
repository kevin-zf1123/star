#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/layer_plane.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "../src/canvas/adjust_render.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tables{};
bool fail_next{};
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
    check(bool(r), "bounded Adjust print graph admitted");
    return std::move(*r);
}
Layer adjust(const BaseInfo& base, bool inverse = true, bool scoped = false) {
    LayerCreateOptions options;
    options.family = 0x40000200;
    auto l = make_layer(base, options);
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
    Writer owner;
    owner.i32(scoped);
    l.specific = owner.data;
    return l;
}
DocumentData raster(int depth = 32, Pixel color = Pixel::rgba8(17, 34, 51, 128)) {
    auto d = make_document(64, 32, depth);
    d.layers[0].planes[0].raster->set_pixel(16, 16, color);
    return d;
}
Layer empty_text() {
    Layer l;
    l.family = 0x40000800;
    Plane p;
    p.family = 0x40000004;
    p.specific = encode_text_parameters(TextParameters{});
    l.planes = {p};
    return l;
}
void general() {

    for (int depth : {32, 64}) {
        auto d = raster(depth);
        d.layers.push_back(adjust(d.base));
        const auto wire = encode_cel(d);
        const auto backing = d.layers[0].planes[0].raster->tiles.begin()->second;
        check(print(d).pixel(16, 16) == Pixel::rgba8(247, 238, 230),
              "General maps each source RGB through prebound BYTE tables before print complement");
        d.layers[0].common.opacity_mode = 2;
        d.layers[0].common.opacity = 0;
        check(print(d).pixel(16, 16) == Pixel::rgba8(238, 221, 204),
              "General owner2 ignores source alpha and density after RGB table mapping");
        d.layers[0].common.flags[1] = 0;
        check(print(d).pixel(16, 16) == Pixel::rgba8(238, 221, 204),
              "print includes hidden General owner while retaining its prebound tables");
        d.layers[0].common.opacity_mode = 1;
        d.layers[0].common.opacity = 100;
        d.layers[0].common.flags[1] = 1;
        check(encode_cel(d) == wire && d.layers[0].planes[0].raster->tiles.begin()->second == backing,
              "mapped printing preserves source wire and exact shared backing");
    }
    auto d = raster(64, {0x11ff, 0x22ab, 0x3377, 0x8080});
    d.layers.push_back(adjust(d.base));
    check(print(d).pixel(16, 16) == Pixel::rgba8(247, 238, 230),
          "WORD sources index BYTE tables by high bytes and retain independent typed alpha");
    d = raster(32, Pixel::rgba8(100, 100, 100, 128));
    d.layers[0].planes.push_back(d.layers[0].planes[0]);
    d.layers.push_back(adjust(d.base));
    check(print(d).pixel(16, 16) == Pixel::rgba8(181, 181, 181),
          "nonlinear mapping happens per plane before composition, not after flattening");
    d = raster();
    auto& l = d.layers[0];
    l.common.opacity_mode = 2;
    l.common.x = -230;
    auto& p = l.planes[0];
    p.common.width = 300;
    p.raster = Raster(300, 32, 32, 144);
    p.raster->set_pixel(246, 16, Pixel::rgba8(255, 255, 255, 0));
    d.layers.push_back(adjust(d.base));
    const auto out = print(d);
    check(out.pixel(16, 16) == Pixel::rgba8(0, 0, 0) && out.pixel(30, 16) == Pixel::rgba8(1, 1, 1),
          "opaque mapped-white present A0 uses /255, while absent block RectFill uses >>8");
    // Identity presence changes WhiteKey's comparison from transferred BYTE
    // white back to the original source precision.
    d = raster(32, Pixel::rgba8(0, 0, 255));
    auto front = raster(64, {0xff01, 0xfffe, 0xff00, 65535}).layers[0];
    front.planes[0].common.opacity_mode = 5;
    d.layers.push_back(front);
    check(print(d).pixel(16, 16) == Pixel::rgba8(0, 0, 255),
          "without LUT near-white WORD becomes white and is keyed after transfer");
    d.layers.push_back(adjust(d.base, false));
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
          "nonnull identity tables key original WORD RGB, keeping near-white opaque");
    d = raster(32, Pixel::rgba8(0, 0, 255));
    front = raster(32, Pixel::rgba8(255, 255, 255)).layers[0];
    front.planes[0].common.opacity_mode = 5;
    d.layers.push_back(front);
    d.layers.push_back(adjust(d.base));
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 0),
          "original exact white keys before nonidentity mapping and reveals mapped lower blue");
    d = raster(32, Pixel::rgba8(255, 255, 255));
    front = raster(32, Pixel::rgba8(0, 0, 0)).layers[0];
    front.planes[0].common.opacity_mode = 5;
    d.layers.push_back(front);
    d.layers.push_back(adjust(d.base));
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
          "mapped white is not keyed again after original black passes WhiteKey");
    for (int depth : {1, 8}) {
        d = make_document(64, 32, depth);
        auto& plane = d.layers[0].planes[0];
        plane.common.flags[4] = 1;
        plane.common.color = 0xffff00000000ffffull;
        mask_sample(*plane.raster, 16, 16, depth == 1 ? 1 : 128);
        d.layers.push_back(adjust(d.base));
        check(print(d).pixel(16, 16) == (depth == 1 ? Pixel::rgba8(255, 0, 0) : Pixel::rgba8(255, 127, 127)),
              "present mask leaves retain saved material and ignore RGB tables");
    }
    d = scaled_bitmap_document(2, 128, 64, 64, 32);
    d.layers[0].planes[0].common.flags[4] = 1;
    d.layers[0].planes[0].common.color = 0xffff00000000ffffull;
    bitmap_cell(*d.layers[0].planes[0].raster, 2, 16, 16, 4);
    d.layers.push_back(adjust(d.base));
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0), "scaled bitmap leaf ignores the bound RGB tables");
}
void scope_and_caches() {
    auto d = raster(32, Pixel::rgba8(100, 100, 100));
    auto right = d.layers[0];
    right.common.x = 10;
    right.common.flags[1] = 0;
    d.layers = {d.layers[0], right, adjust(d.base, true, true)};
    const auto out = print(d);
    check(out.pixel(16, 16) == Pixel::rgba8(100, 100, 100) && out.pixel(26, 16) == Pixel::rgba8(155, 155, 155),
          "hidden ordinary owner still prints and consumes one-shot table restore");
    d.layers.insert(d.layers.end() - 1, empty_text());
    check(print(d).pixel(16, 16) == Pixel::rgba8(100, 100, 100) &&
              print(d).pixel(26, 16) == Pixel::rgba8(100, 100, 100),
          "empty Text consumes one-shot scope while its own print terminal ignores tables");
    d.layers.back().common.flags[1] = 0;
    check(print(d).pixel(26, 16) == Pixel::rgba8(100, 100, 100),
          "hidden Adjust does not bind despite print including hidden drawing owners");
    d = raster();
    d.layers = {adjust(d.base)};
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255), "Adjust alone supplies no print ink");
    for (auto owner : {0x22100000u, 0x24400000u, 0x20000200u}) {
        d = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, owner));
        d.layers[0].planes[0].common.color = 0xffff0000ffff0000ull;
        d.layers.push_back(adjust(d.base));
        check(print(d).pixel(5, 8) == (owner == 0x20000200u ? Pixel::rgba8(255, 255, 0) : Pixel::rgba8(255, 0, 255)),
              "resolved ordinary Common cache or Temp LC cache maps exactly once at its outer terminal");
        d.layers[0].common.opacity_mode = 2;
        check(print(d).pixel(5, 8) == (owner == 0x20000200u ? Pixel::rgba8(255, 255, 0) : Pixel::rgba8(255, 0, 255)),
              "opaque fresh cache with LUT uses its resolved material");
        d.layers[0].runtime_vector_cache_present = false;
        check(print(d).pixel(5, 8) == Pixel::rgba8(255, 255, 255),
              "null cache skips before fresh block materialization");
    }
    d = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, 0x22100000));
    d.layers[0].common.opacity_mode = 2;
    d.layers.push_back(adjust(d.base, false));
    check(print(d).pixel(5, 8) == Pixel::rgba8(0, 0, 0), "opaque fresh cache also consumes nonnull identity tables");
}
void failures() {
    auto d = raster();
    d.layers.push_back(adjust(d.base));
    auto& p = d.layers.back().planes[0];
    Writer unsafe;
    unsafe.u32(0x100);
    unsafe.section({});
    p.specific = unsafe.data;
    rejects([&] { print(d); }, "unsafe active archive helper fails before any print output");
    p.common.flags[1] = 0;
    check(print(d).pixel(16, 16) == Pixel::rgba8(136, 145, 153),
          "inactive framed unsafe helper retains identity without binding");
    p.common.flags[1] = 1;
    p.runtime_adjust_cache = adjust_render_detail::fresh_cache(p);
    const auto cache = p.runtime_adjust_cache;
    check(print(d).pixel(16, 16) == Pixel::rgba8(136, 145, 153) && p.runtime_adjust_cache == cache,
          "matching retained session tables are consumed without rebinding or publication");
    p.specific = {0xff};
    rejects([&] { print(d); }, "stale cache witness does not hide malformed helper bytes");
    d = raster();
    d.layers.push_back(adjust(d.base));
    d.layers.back().planes[0].family = 0x40000003;
    check(!render_cel_text_print_image(d), "unknown Adjust child domain returns no partial output");
    d = raster();
    d.layers.push_back(adjust(d.base));
    const auto wire = encode_cel(d);
    std::stop_source stop;
    cancel_on_tables = &stop;
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
            "cancellation during table construction returns no print");
    cancel_on_tables = nullptr;
    check(stop.stop_requested() && encode_cel(d) == wire, "cancelled planning leaves source bytes intact");
    fail_next = true;
    rejects([&] { print(d); }, "allocation failure returns no print or source mutation");
    fail_next = false;
    check(encode_cel(d) == wire, "failed allocation preserves source");
    auto huge = adjust(d.base);
    huge.planes[0].runtime_adjust_cache = std::make_shared<const adjust_render_detail::TableCache>(
        adjust_render_detail::TableCache{{}, Bytes(8 * 1024 * 1024)});
    d.layers.assign(70, huge);
    const auto repeated = print(d);
    for (auto& layer : d.layers)
        layer.planes[0].runtime_adjust_cache.reset();
    check(repeated.same_pixels(print(d)), "repeated Adjust owners match after discarding stale shared tables");
    d = raster();
    d.layers.push_back(adjust(d.base));
    d.layers.back().planes[0].specific = {0, 0, 0, 1, 0xff, 0xff, 0xff, 0xff};
    d.layers.back().common.flags[1] = 0;
    rejects([&] { print(d); }, "hidden malformed helper framing still rejects full saved-stack admission");
}
void text_and_adapter(TextFontBackend& fonts) {
    auto d = raster();
    d.layers.clear();
    Layer l;
    l.family = 0x40000800;
    l.common.opacity = 50;
    Plane p;
    p.family = 0x40000004;
    TextParameters t;
    t.text = ascii("H");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {8, 8};
    t.text_color = 0xff;
    p.specific = encode_text_parameters(t);
    l.planes = {p};
    d.layers = {l};
    fonts.prepare_image(d);
    const auto& mask = d.layers[0].planes[0].runtime_text_cache->masks->glyph;
    bool ink{};
    for (int y = 0; y < mask.raster.height && !ink; ++y)
        for (int x = 0; x < mask.raster.width; ++x)
            if (mask.raster.pixel(x, y).a) {
                ink = true;
                d.layers[0].common.x = 16 - mask.origin[0] - x;
                d.layers[0].common.y = 16 - mask.origin[1] - y;
                break;
            }
    check(ink, "real platform font provides a print ink location");
    auto rgb24 = make_document(64, 32, 24).layers[0];
    rgb24_sample(*rgb24.planes[0].raster, 16, 16, Pixel::rgba8(17, 34, 51), 128);
    d.layers.insert(d.layers.begin(), rgb24);
    d.layers.push_back(adjust(d.base));
    const auto out = print(d, CelPrintTextFonts::Platform);
    check(out.pixel(16, 16) == Pixel::rgba8(196, 73, 77),
          "Text ignores Adjust and RGB24 coverage leaf also remains unmapped");
    for (bool dga : {false, true}) {
        auto saved = raster();
        saved.dga = dga;
        saved.layers.push_back(adjust(saved.base));
        check(print(decode_cel(encode_cel(saved))).pixel(16, 16) == Pixel::rgba8(247, 238, 230),
              "CEL/DGA reconstruction binds saved Adjust tables for print");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_next) {
        fail_next = false;
        throw std::bad_alloc();
    }
    if (cancel_on_tables && n >= sizeof(adjust_render_detail::Tables) &&
        n < sizeof(adjust_render_detail::Tables) + 128) {
        auto* stop = cancel_on_tables;
        cancel_on_tables = nullptr;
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
        general();
        scope_and_caches();
        failures();
        TextFontBackend fonts;
        text_and_adapter(fonts);
        std::cout << checks << " CEL Adjust print checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tables = nullptr;
        fail_next = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
