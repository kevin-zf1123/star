#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_word_tile{};
bool forbid_tiles{}, attempted_tile{};
constexpr std::uint64_t blue = 0x8000ffff00000000ull;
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
    check(bool(out), "Ruler/Shape WORD print graph is admitted through the public core");
    return std::move(*out);
}
DocumentData sample(bool shape, int depth = 64) {
    auto d = decode_cel(shape ? vector_shape_render_fixture(depth) : vector_ruler_render_fixture(depth));
    auto& l = d.layers[0];
    if (shape) {
        auto a = decode_vector_shape_archive(l);
        a.paint.base.lines[0].value.color = 0;
        a.paint.faces[0].value.color = blue;
        l.specific = encode_vector_shape_archive(a);
    } else {
        auto a = decode_vector_ruler_archive(l);
        a.base.lines[0].value.color = blue;
        l.specific = encode_vector_ruler_archive(a);
        l.planes[0].common.color = blue;
    }
    return decode_cel(encode_cel(d));
}
std::array<int, 2> ink(bool shape) {
    return shape ? std::array<int, 2>{16, 12} : std::array<int, 2>{32, 16};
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
void literals() {
    for (bool shape : {false, true}) {
        const auto at = ink(shape);
        for (int mode : {1, 2, 3, 4, 5})
            for (int density : {0, 1, 50, 100}) {
                auto d = sample(shape);
                auto& l = d.layers[0];
                l.common.opacity = density;
                l.common.opacity_mode = mode;
                l.common.flags[1] = 0;
                l.runtime_vector_cache_extent = {4, 5, 6, 7};
                const auto wire = encode_cel(d);
                const unsigned alpha = mode == 2 ? 255 : density == 0 ? 0 : density == 1 ? 1 : density == 50 ? 63 : 128;
                const auto out = print(d);
                check(
                    out.depth == 32 && out.pixel(at[0], at[1]) == Pixel::rgba8(255 - alpha, 255 - alpha, 255),
                    "WORD cache scales alpha with64DE10 before raw complement white-paper finish, including hidden owners");
                check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                      "private WORD print leaves native data and runtime cache extent unchanged");
            }
        auto d = sample(shape);
        d.layers[0].common.opacity = 50;
        auto narrow = sample(shape, 32);
        narrow.layers[0].common.opacity = 50;
        check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(192, 192, 255) &&
                  print(narrow).pixel(at[0], at[1]) == Pixel::rgba8(191, 191, 255),
              "WORD A32768 density50 yields paper192 versus BYTE A128 paper191");
        auto prepared = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
        check(prepared && prepared->pixels.pixel(at[0], at[1]) == Pixel::rgba8(192, 192, 255, 63),
              "WORD print intermediate retains alpha63 without source straight conversion");
        for (bool dga : {false, true}) {
            d = sample(shape);
            d.dga = dga;
            check(print(decode_cel(encode_cel(d))).pixel(at[0], at[1]) == Pixel::rgba8(127, 127, 255),
                  "actual CEL/DGA WORD cache sources reopen for print");
        }
        d = sample(shape);
        d.layers.push_back(inverse(d.base));
        d.layers[0].common.opacity = 50;
        check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 192),
              "WORD cache is mapped once before outer density and white-paper transfer");
        d.layers[0].common.opacity_mode = 2;
        check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 0) &&
                  print(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
              "opaque WORD ink and fresh white A0 use present-sample table arithmetic");
        d = sample(shape);
        d.layers[0].common.x = 2;
        d.layers[0].common.y = -1;
        check(print(d).pixel(at[0] + 2, at[1] - 1) == Pixel::rgba8(127, 127, 255),
              "WORD cache receives raw owner XY once after owner-local rendering");
        d.layers[0].common.width = d.layers[0].common.height = 1;
        check(print(d).pixel(at[0] + 2, at[1] - 1) == Pixel::rgba8(255, 255, 255),
              "WORD cache clipping follows archived owner dimensions");
    }
}
void stack_and_frame() {
    for (bool shape : {false, true}) {
        auto d = sample(shape);
        const auto at = ink(shape);
        d.layers[0].common.opacity = 50;
        auto lower = make_document(d.base.width(), d.base.height()).layers[0];
        lower.planes[0].raster->set_pixel(at[0], at[1], Pixel::rgba8(255, 0, 0));
        d.layers.insert(d.layers.begin(), lower);
        d.layers[1].common.opacity_mode = 4;
        check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(192, 0, 63),
              "WORD print owner4 continues lower General without root counting or source straight");
        d.layers[1].runtime_vector_cache_present = false;
        d.layers[1].common.opacity_mode = 2;
        check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 0, 0),
              "null WORD cache skips opaque transfer and preserves lower General");
        d = sample(shape);
        d.base = make_document(600, 500, 32, 100).base;
        d.base.lengths[2] = {300, 0, 100};
        d.base.lengths[3] = {250, 0, 100};
        d.base.lengths[4] = {400, 0, 100};
        d.base.lengths[5] = {300, 0, 100};
        for (int i = 0; i < 4; ++i)
            d.base.lengths[10 + i] = {double((i + 1) * 10), 0, 100};
        d.layers[0].common.resolution = 100;
        d.layers[0].common.x = 105 - at[0];
        d.layers[0].common.y = 250 - at[1];
        d.layers[0].common.opacity = 50;
        Layer frame;
        frame.family = 0x40001000;
        Plane p;
        p.family = 0x40001008;
        p.specific = encode_frame_parameters({{999, -999}, 100, 0});
        frame.planes.push_back(p);
        d.layers.push_back(frame);
        check(print(d).pixel(105, 250) == Pixel::rgba8(163, 163, 226),
              "Frame alpha64 consumes retained WORD-derived alpha63 before opaque paper finish");
    }
}
void materials_and_adapter() {
    for (int depth : {1, 32, 64})
        for (bool compressed : {false, true}) {
            auto d = decode_cel(vector_shape_texture_fixture(64, depth, compressed));
            const auto wire = encode_cel(d);
            check(print(d).pixel(16, 12) == (depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                  "WORD Shape prints raw/compressed1/32/64 Texture through its own cache");
            check(encode_cel(d) == wire, "WORD Texture print preserves encoded source bytes");
        }
    auto d = decode_cel(vector_shape_gradation_fixture(64));
    check(print(d).pixel(16, 12) == Pixel::rgba8(123, 0, 131),
          "resolved WORD gradient narrows once at the outer print terminal");
    for (bool shape : {false, true})
        for (unsigned kind : {0u, 1u, 2u, 3u, 4u}) {
            d = decode_cel(shape ? vector_shape_profile_fixture(64, kind) : vector_ruler_profile_fixture(64, kind));
            check(print(d).pixel(shape ? 16 : 48, 16) == Pixel::rgba8(shape ? 255 : 0, 0, shape ? 0 : 255),
                  "saved WORD endpoint profiles retain the normal2 print policy");
        }
}
void failures() {
    for (bool shape : {false, true}) {
        auto d = sample(shape);
        const auto wire = encode_cel(d);
        d.layers[0].common.opacity_mode = 2;
        d.layers[0].runtime_vector_cache_present = false;
        check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
              "absent WORD cache does not synthesize opaque white ink");
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].planes[0].specific = {0xff};
        rejects([&] { print(d); }, "null WORD print cache still validates hidden malformed graph");
        d = sample(shape);
        std::stop_source late;
        cancel_on_word_tile = &late;
        rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, late.get_token()); },
                "cancellation at an actual WORD cache tile prevents partial print publication");
        cancel_on_word_tile = nullptr;
        check(late.stop_requested() && encode_cel(d) == wire, "WORD tile cancellation fired and preserved CEL bytes");
        auto word = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}),
             byte = cel_print_detail::prepare(sample(shape, 32), CelPrintTextFonts::None, {});
        check(word && byte && word->budget.bytes >= byte->budget.bytes + 262144,
              "WORD print caches reserve eight-byte backing in the shared ledger");
        d.base = make_document(257, 257).base;
        d.layers[0].common.width = d.layers[0].common.height = 257;
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].common.opacity_mode = 2;
        d.layers.push_back(inverse(d.base));
        check(print(d).pixel(256, 256) == Pixel::rgba8(0, 0, 0),
              "empty hidden WORD edge block retains fresh white backing for opaque Adjust");
        d = sample(shape);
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
        check(limited && !attempted_tile, "oversized WORD cache rejects before tile allocation");
        d = sample(shape);
        d.layers[0].common.resolution = 0;
        rejects([&] { print(d); }, "zero WORD vector owner DPI remains invalid");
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
        literals();
        stack_and_frame();
        materials_and_adapter();
        failures();
        std::cout << checks << " CEL vector WORD cache print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_word_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
