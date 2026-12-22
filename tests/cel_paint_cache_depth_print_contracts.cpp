#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
bool forbid_tiles{}, attempted_tile{};
std::stop_source* cancel_on_word_tile{};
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
    auto out = render_cel_text_print_image(d);
    check(bool(out), "bounded WORD Paint/Select graph reaches the public print core");
    return std::move(*out);
}
DocumentData sample(std::uint32_t family = 0x21200000, int depth = 64) {
    auto d = decode_cel(vector_paint_fixture(depth, family));
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.faces[0].value.color = blue;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData two_faces(bool separate) {
    auto d = sample();
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.faces[0].value.color = red;
    a.faces.push_back({1, {0, 1, blue, 0}, {}});
    a.face_high_water[2] = 1;
    a.regions[0].value.faces = {0, 1};
    l.specific = encode_vector_paint_archive(a);
    Writer refs;
    vector_refs(refs, separate ? std::initializer_list<int>{0} : std::initializer_list<int>{0, 1});
    vector_refs(refs, {});
    vector_refs(refs, {});
    l.planes[0].specific = refs.data;
    if (separate) {
        auto p = l.planes[0];
        Writer q;
        vector_refs(q, {1});
        vector_refs(q, {});
        vector_refs(q, {});
        p.specific = q.data;
        l.planes.push_back(p);
    }
    return d;
}
DocumentData mixed(std::uint32_t root, std::uint32_t alias) {
    auto d = vector_paint_line_fixture(64, root, alias);
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.faces[0].value.color = red;
    a.base.lines[0].value.color = blue;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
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
void predecode_budget() {
    auto d = decode_cel(vector_paint_fixture(64, 0x21200000, 0, 0, 4, vector_shape_texture_leaf(32, true)));
    const VectorRenderContext context{32, 24, 64, 144, 16, {}, std::nullopt, 2};
    // The compressed wire is small. 4.875MiB fits a BYTE cache plus two
    // scratch images and the embedded image, but cannot fit the WORD cache.
    vector_render_detail::StoredLineCacheCosts costs{std::uint64_t(PTRDIFF_MAX) - 4992ull * 1024, 0};
    bool limited{};
    attempted_tile = false;
    forbid_tiles = true;
    try {
        (void)vector_render_detail::paint_cache_for_print(d.layers[0], context, costs, {});
    } catch (const std::length_error&) {
        limited = true;
    } catch (const std::bad_alloc&) {
    }
    forbid_tiles = false;
    check(limited && !attempted_tile,
          "WORD print reserves eight-byte cache storage before embedded Texture decompression");
}
void literals() {
    for (auto root : {0x21200000u, 0x20800000u})
        for (auto alias : {0x22100001u, 0x22100002u}) {
            for (int mode : {1, 2, 3, 4, 5})
                for (int density : {0, 1, 50, 100}) {
                    auto d = sample(root);
                    auto& l = d.layers[0];
                    l.planes[0].family = alias;
                    l.common.opacity_mode = mode;
                    l.common.opacity = density;
                    l.common.flags[1] = 0;
                    l.runtime_vector_cache_extent = {4, 5, 6, 7};
                    const auto wire = encode_cel(d);
                    const unsigned alpha = mode == 2       ? 255
                                           : density == 0  ? 0
                                           : density == 1  ? 1
                                           : density == 50 ? 63
                                                           : 128;
                    check(print(d).pixel(16, 16) == Pixel::rgba8(255 - alpha, 255 - alpha, 255),
                          "WORD print preserves each Paint/Select owner density; only mode2 forces opaque100");
                    check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                          "WORD printing preserves source graph, bytes and runtime cache extent");
                }
            for (bool dga : {false, true}) {
                auto d = sample(root);
                d.layers[0].planes[0].family = alias;
                d.layers[0].common.opacity = 50;
                d.dga = dga;
                check(print(decode_cel(encode_cel(d))).pixel(16, 16) == Pixel::rgba8(192, 192, 255),
                      "actual WORD CEL/DGA input retains saved owner50 rather than reference Paint212 override");
            }
        }
    auto d = sample();
    d.layers[0].common.opacity = 50;
    auto byte = sample(0x21200000, 32);
    byte.layers[0].common.opacity = 50;
    check(print(d).pixel(16, 16) == Pixel::rgba8(192, 192, 255) &&
              print(byte).pixel(16, 16) == Pixel::rgba8(191, 191, 255),
          "WORD A32768 yields alpha63 while BYTE A128 yields64 at owner50");
    const auto prepared = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
    check(prepared && prepared->pixels.pixel(16, 16) == Pixel::rgba8(192, 192, 255, 63),
          "WORD-derived alpha survives for Frame before raw paper finish");
    d.layers.push_back(inverse(d.base));
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 192),
          "WORD print maps the resolved cache through one BYTE Adjust lookup");
    d.layers[0].common.opacity_mode = 2;
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 0) && print(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
          "opaque WORD cache uses mapped present-sample arithmetic including fresh white A0");
    d = sample();
    d.layers[0].common.x = 2;
    d.layers[0].common.y = -1;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    check(print(d).pixel(18, 15) == Pixel::rgba8(127, 127, 255),
          "raw owner XY moves the resolved WORD cache once and ignores typed position");
    d.layers[0].common.x = -16;
    d.layers[0].common.y = -16;
    check(print(d).pixel(0, 0) == Pixel::rgba8(127, 127, 255), "negative WORD cache origin clips after resolve");
    d = sample();
    d.layers[0].common.width = 17;
    d.layers[0].common.height = 17;
    auto& c = d.layers[0].planes[0].common;
    c.width = c.height = 17;
    c.depth = 64;
    c.resolution = 144;
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 127, 255) &&
              print(d).pixel(17, 16) == Pixel::rgba8(255, 255, 255),
          "archived owner dimensions clip WORD cache before outer transfer");
    d = sample();
    for (auto& p : d.layers[0].planes) {
        p.common.width = p.common.height = p.common.depth = 0;
        p.common.resolution = 2304;
        p.common.position = {Length{0, -1, 0}, Length{0, -1, 0}};
    }
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 127, 255),
          "WORD print retains native zero-depth DPI-times16 child admission");
}
void ordering_and_stack() {
    for (auto root : {0x21200000u, 0x20800000u})
        for (auto alias : {0x22100001u, 0x22100002u})
            for (bool separate : {false, true}) {
                auto d = two_faces(separate);
                d.layers[0].family = root;
                for (auto& p : d.layers[0].planes)
                    p.family = alias;
                check(
                    print(d).pixel(16, 16) == (separate ? Pixel::rgba8(255, 255, 255) : Pixel::rgba8(127, 127, 255)),
                    "WORD Faces overwrite within one child; separate partial-child flush narrows alpha to lowBYTE before resolve");
                if (separate) {
                    d.layers[0].planes[1].common.flags[1] = 0;
                    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 127, 127),
                          "hidden Face filters only after complete WORD graph admission");
                }
            }
    for (auto root : {0x21200000u, 0x20800000u})
        for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            auto d = mixed(root, alias);
            check(print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255) &&
                      print(d).pixel(16, 16) == Pixel::rgba8(255, 127, 127),
                  "all four LC aliases use saved WORD materials and one flush per child, independent of Common color");
        }
    for (int mode : {1, 2, 3, 4, 5}) {
        auto d = sample();
        d.layers[0].common.opacity = 50;
        d.layers[0].common.opacity_mode = mode;
        auto lower = make_document(32, 24).layers[0];
        lower.planes[0].raster->set_pixel(16, 16, Pixel::rgba8(255, 0, 0));
        d.layers.insert(d.layers.begin(), lower);
        check(print(d).pixel(16, 16) == (mode == 2 ? Pixel::rgba8(0, 0, 255) : Pixel::rgba8(192, 0, 63)),
              "WORD Paint/Select continues lower General for normal modes and seals it only for opaque2");
        d.layers[1].runtime_vector_cache_present = false;
        check(print(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0), "null WORD cache skips even in mode2 after admission");
    }
}
void materials_and_adapter() {
    for (auto root : {0x21200000u, 0x20800000u})
        for (int depth : {1, 32, 64})
            for (bool compressed : {false, true}) {
                auto d =
                    decode_cel(vector_paint_fixture(64, root, 0, 0, 4, vector_shape_texture_leaf(depth, compressed)));
                const auto wire = encode_cel(d);
                check(print(d).pixel(16, 12) == (depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                      "WORD cache samples actual raw/compressed1/32/64 embedded Texture");
                check(encode_cel(d) == wire, "WORD material preparation preserves encoded Texture source");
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
    auto d = decode_cel(vector_paint_fixture(64, 0x21200000, 0, 0, 2, grad.data, nodes));
    check(print(d).pixel(16, 12) == Pixel::rgba8(123, 0, 131),
          "WORD gradient resolves full material precision before outer highBYTE transfer");
}
void failures() {
    for (auto root : {0x21200000u, 0x20800000u}) {
        auto d = sample(root);
        const auto wire = encode_cel(d);
        std::stop_source late;
        cancel_on_word_tile = &late;
        rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, late.get_token()); },
                "WORD cache allocation cancellation prevents partial print publication");
        cancel_on_word_tile = nullptr;
        check(late.stop_requested() && encode_cel(d) == wire,
              "late cancellation fires on an actual524288-byte tile and preserves source bytes");
        auto word = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}),
             byte = cel_print_detail::prepare(sample(root, 32), CelPrintTextFonts::None, {});
        check(word && byte && word->budget.bytes >= byte->budget.bytes + 262144,
              "WORD Paint/Select cache joins the shared ledger with eight-byte pixels");
        d.layers[0].common.opacity_mode = 2;
        d.layers[0].runtime_vector_cache_present = false;
        check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255), "null WORD cache does not synthesize opaque ink");
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].planes[0].specific = {0xff};
        rejects([&] { print(d); }, "null cache cannot bypass malformed hidden WORD child");
        d = sample(root);
        for (int which : {0, 1, 2, 3, 4, 5}) {
            auto invalid = d;
            auto& c = invalid.layers[0].planes[0].common;
            if (which == 0)
                c.depth = 32;
            if (which == 1)
                c.opacity = 50;
            if (which == 2)
                c.opacity_mode = 3;
            if (which == 3)
                c.x = 1;
            if (which == 4)
                c.position[0] = {1, 0, 144};
            if (which == 5)
                c.resolution = 72;
            rejects([&] { print(invalid); },
                    "WORD print retains strict child metadata rather than importing relaxed reference admission");
        }
        d = sample(root);
        d.layers[0].planes[0].common.opacity_mode = 4;
        check(print(d).pixel(16, 16) == Pixel::rgba8(127, 127, 255), "exact Face22100001 mode4 keeps saved color");
        d.layers[0].planes[0].family = 0x22100002;
        rejects([&] { print(d); }, "Face22100002 mode4 remains outside bounded print certificate");
        d = sample(root);
        d.layers[0].common.resolution = 0;
        rejects([&] { print(d); }, "zero WORD Paint owner DPI remains invalid");
        d = mixed(root, 0x21110001);
        d.layers[0].planes[1].common.flags[1] = 0;
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.base.lines[0].value.half_width_bits = 0x7fc12345;
        d.layers[0].specific = encode_vector_paint_archive(a);
        rejects([&] { print(d); }, "hidden WORD LC requires complete numeric certification");
        d = sample(root);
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
        check(limited && !attempted_tile, "oversized WORD owner rejects before cache tile allocation");
        d = sample(root);
        d.base = make_document(257, 257).base;
        d.layers[0].common.width = d.layers[0].common.height = 257;
        auto& c = d.layers[0].planes[0].common;
        c.width = c.height = 257;
        c.depth = 64;
        c.resolution = 144;
        c.flags[1] = 0;
        d.layers[0].common.opacity_mode = 2;
        d.layers.push_back(inverse(d.base));
        check(print(d).pixel(256, 256) == Pixel::rgba8(0, 0, 0),
              "fresh hidden WORD edge tiles retain white A0 for mapped opaque transfer");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_word_tile && n == 524288) {
            auto* s = cancel_on_word_tile;
            cancel_on_word_tile = nullptr;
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
        predecode_budget();
        literals();
        ordering_and_stack();
        materials_and_adapter();
        failures();
        std::cout << checks << " CEL Paint WORD cache print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_word_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
