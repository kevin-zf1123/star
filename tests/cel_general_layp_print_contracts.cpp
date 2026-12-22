#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
bool forbid_target{}, attempted_target{};
std::stop_source* cancel_on_target{};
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
Raster print(const DocumentData& d, CelPrintTextFonts fonts = CelPrintTextFonts::None) {
    auto out = render_cel_text_print_image(d, fonts, CelPrintPlaneMode::LayerPalette, {});
    check(bool(out), "explicit General LAYP graph reaches public CPU print");
    return std::move(*out);
}
DocumentData fixture(int depth = 32, int width = 2, int height = 1, int page_width = 8, int page_height = 4) {
    auto d = make_document(page_width, page_height, depth);
    auto& p = d.layers[0].planes[0];
    p.common.width = width;
    p.common.height = height;
    p.common.opacity_mode = 4;
    p.raster = Raster(width, height, depth, 144);
    return d;
}
Bytes& tile(DocumentData& d, TileCoord where = {0, 0}) {
    auto& r = *d.layers[0].planes[0].raster;
    auto& b = r.tiles[where];
    if (!b)
        b = std::make_shared<Bytes>(r.tile_bytes(), 0);
    return *b;
}
void raw_alpha(Bytes& bytes, std::size_t at, unsigned value, bool word) {
    bytes.at(at) = std::uint8_t(value);
    if (word)
        bytes.at(at + 1) = std::uint8_t(value >> 8);
}
void samples(DocumentData& d, unsigned first = 128, unsigned second = 255) {
    const bool word = d.layers[0].planes[0].common.depth == 64;
    auto& b = tile(d);
    raw_alpha(b, word ? 6 : 3, first, word);
    raw_alpha(b, word ? 14 : 7, second, word);
}
Layer adjust(const BaseInfo& base) {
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
    Writer scope;
    scope.i32(1);
    l.specific = scope.data;
    return l;
}
void literals() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (int mode : {1, 2, 3, 4, 5})
            for (int density : {0, 1, 50, 100})
                for (bool hidden : {false, true})
                    for (bool fixed : {false, true}) {
                        auto d = fixture(depth);
                        samples(d, depth == 64 ? 32768 : 128, depth == 64 ? 65535 : 255);
                        auto& l = d.layers[0];
                        l.common.opacity_mode = mode;
                        l.common.opacity = density;
                        l.common.flags[1] = !hidden;
                        l.common.width = l.common.height = 1;
                        l.common.resolution = 72;
                        l.common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
                        auto& p = l.planes[0];
                        p.common.opacity = 0;
                        p.common.x = 999;
                        p.common.y = -999;
                        p.common.flags[4] = fixed;
                        p.common.color = 0x12ff9876abcd5678ull;
                        const auto wire = encode_cel(d);
                        const auto backing = p.raster->tiles.begin()->second;
                        const auto out = print(d);
                        const unsigned gray = density == 0    ? 0
                                              : density == 1  ? (depth == 64 ? 1 : 2)
                                              : density == 50 ? (depth == 64 ? 63 : 64)
                                                              : 128;
                        check(
                            out.pixel(0, 0) == (depth == 2 || depth == 16 ? Pixel::rgba8(255, 255, 255)
                                                                          : Pixel::rgba8(gray, gray, gray)),
                            "all owner modes use saved density, actual BYTE/WORD alpha and independent child/fixed/visibility fields");
                        check(out.pixel(1, 0) == (depth == 2 || depth == 16 ? Pixel::rgba8(255, 255, 255)
                                                                            : Pixel::rgba8(density == 0    ? 0
                                                                                           : density == 1  ? 3
                                                                                           : density == 50 ? 127
                                                                                                           : 255,
                                                                                           density == 0    ? 0
                                                                                           : density == 1  ? 3
                                                                                           : density == 50 ? 127
                                                                                                           : 255,
                                                                                           density == 0    ? 0
                                                                                           : density == 1  ? 3
                                                                                           : density == 50 ? 127
                                                                                                           : 255)),
                              "source full alpha follows native owner-density half-down rounding");
                        check(out.pixel(7, 3) == Pixel::rgba8(255, 255, 255),
                              "missing or outside source extent preserves paper without opaque fill");
                        check(encode_cel(d) == wire && backing == p.raster->tiles.begin()->second,
                              "LAYP reads retain CEL bytes and shared source backing");
                    }
    for (unsigned value : {0u, 255u, 256u, 32768u, 32896u, 65535u}) {
        auto d = fixture(64);
        samples(d, value);
        const auto g = value >> 8;
        check(print(d).pixel(0, 0) == Pixel::rgba8(g, g, g),
              "WORD gray retains native alpha before density and high-byte reduction");
    }
    auto d = fixture();
    d.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 64));
    check(print(d).pixel(0, 0) == Pixel::rgba8(64, 64, 64), "explicit LAYP redA64 is alpha-gray64");
    const auto color = render_cel_text_print_image(d, CelPrintTextFonts::None, {}),
               explicit_color = render_cel_text_print_image(d, CelPrintTextFonts::None, CelPrintPlaneMode::Color, {});
    check(color && explicit_color && color->same_pixels(*explicit_color) &&
              color->pixel(0, 0) == Pixel::rgba8(255, 191, 191),
          "legacy and explicit Color calls retain independent native colored print");
    d = fixture();
    check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255), "missing tile is white paper");
    tile(d);
    check(print(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0), "present alpha0 is opaque black, not missing");
    d.layers[0].common.opacity = 0;
    samples(d, 255);
    check(print(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0), "present sample at density0 still publishes black");
}
void selection_and_dpi() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (double dpi :
             {72.0, 144.0, 288.0, 432.0, 2304.0, std::nextafter(144.0, 0.0), std::nextafter(144.0, 1000.0)}) {
            auto d = fixture(depth);
            samples(d, depth == 64 ? 32768 : 128);
            auto& p = d.layers[0].planes[0];
            p.common.resolution = p.raster->resolution = dpi;
            check(print(d).pixel(0, 0) == (dpi == 144 && depth != 2 && depth != 16 ? Pixel::rgba8(128, 128, 128)
                                                                                   : Pixel::rgba8(255, 255, 255)),
                  "LAYP admits all finite positive child DPI but only exact same-DPI enters its gray depth switch");
        }
    auto bitmap = fixture(1, 4, 4, 4, 4);
    std::fill(tile(bitmap).begin(), tile(bitmap).end(), 255);
    auto& b = bitmap.layers[0].planes[0];
    b.common.resolution = b.raster->resolution = 288;
    check(render_cel_text_print_image(bitmap)->pixel(0, 0) == Pixel::rgba8(0, 0, 0) &&
              print(bitmap).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "LAYP does not inherit ordinary General source1 shrinking wrappers");
    for (int mode : {1, 2, 3, 5}) {
        auto d = fixture();
        samples(d);
        d.layers[0].planes[0].common.opacity_mode = mode;
        check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255), "only active mode4 child enters alpha printing");
    }
    auto d = fixture();
    samples(d, 64);
    auto p = d.layers[0].planes[0];
    p.raster = Raster(2, 1, 32, 144);
    p.raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 192));
    d.layers[0].planes.push_back(p);
    d.layers[0].current_plane = 1;
    check(print(d).pixel(0, 0) == Pixel::rgba8(192, 192, 192),
          "active child selects one mode4 raster rather than reverse all children");
    d.layers[0].planes[1].common.flags[1] = 0;
    check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255), "active child visibility still gates LAYP");
    d.layers[0].planes[1].common.flags[1] = 1;
    d.layers.push_back(d.layers[0]);
    d.layers[1].planes[1].raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 32));
    d.current_layer = 1;
    check(print(d).pixel(0, 0) == Pixel::rgba8(32, 32, 32),
          "document current owner gates all General families independently of hidden owner flags");
    d.current_layer = -1;
    check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255), "no active owner skips every General owner safely");
    d.current_layer = -17;
    check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "every native negative current-owner sentinel skips General before touching child selection");
    d = fixture();
    samples(d);
    d.layers.push_back(adjust(d.base));
    check(print(d).pixel(0, 0) == Pixel::rgba8(128, 128, 128),
          "General gray ignores assigned inverse RGB tables after complete stack planning");
    for (bool dga : {false, true}) {
        d = fixture(64);
        samples(d, 32768);
        d.layers[0].common.opacity = 50;
        d.dga = dga;
        check(print(decode_cel(encode_cel(d))).pixel(0, 0) == Pixel::rgba8(63, 63, 63),
              "CEL/DGA retains active mode4 and WORD density before explicit session LAYP");
    }
}
void fragments_and_bounds() {
    for (int depth : {1, 8, 24, 32, 64}) {
        const bool word = depth == 64;
        auto d = fixture(depth, 300, 1, 301, 1);
        d.layers[0].common.x = 1;
        auto& first = tile(d);
        first[0] = 1; /* Keep a logical sample so canonical Save Optimize retains this block. */
        raw_alpha(first, word ? 2038 : 1019, word ? 29 * 257 : 29, word);
        const auto tail = word ? 2046 : depth == 1 ? 34 : depth == 8 ? 258 : depth == 24 ? 768 : 1023;
        raw_alpha(first, tail, word ? 173 * 257 : 173, word);
        raw_alpha(tile(d, {1, 0}), word ? 6 : 3, word ? 79 * 257 : 79, word);
        const auto wire = encode_cel(d);
        const auto out = print(d);
        check(out.pixel(255, 0) == Pixel::rgba8(29, 29, 29) && out.pixel(256, 0) == Pixel::rgba8(173, 173, 173) &&
                  out.pixel(257, 0) == Pixel::rgba8(79, 79, 79),
              "target256 then source256 boundaries reset actual-format cursor before fixed-step gray reads");
        check(encode_cel(d) == wire, "cross-row/padding fragment reads preserve all original physical bytes");
        for (bool dga : {false, true}) {
            auto saved = d;
            saved.dga = dga;
            const auto reopened = print(decode_cel(encode_cel(saved)));
            check(reopened.pixel(255, 0) == Pixel::rgba8(29, 29, 29) &&
                      reopened.pixel(256, 0) == Pixel::rgba8(173, 173, 173) &&
                      reopened.pixel(257, 0) == Pixel::rgba8(79, 79, 79),
                  "CEL/DGA preserves physical padding and fragment reset samples");
        }
        d.layers[0].common.x = -255;
        d.base = make_document(1, 1, 32, 144).base;
        check(print(d).pixel(0, 0) == Pixel::rgba8(173, 173, 173),
              "negative clipping resets source cursor at real format position rather than global DWORD x");
        d = fixture(depth, 1, 300, 1, 301);
        d.layers[0].common.y = 1;
        const auto stride = d.layers[0].planes[0].raster->tile_bytes() / 256;
        raw_alpha(tile(d), 254 * stride + (word ? 6 : 3), word ? 29 * 257 : 29, word);
        raw_alpha(tile(d), 255 * stride + (word ? 6 : 3), word ? 173 * 257 : 173, word);
        raw_alpha(tile(d, {0, 1}), word ? 6 : 3, word ? 79 * 257 : 79, word);
        const auto vertical = print(d);
        check(vertical.pixel(0, 255) == Pixel::rgba8(29, 29, 29) &&
                  vertical.pixel(0, 256) == Pixel::rgba8(173, 173, 173) &&
                  vertical.pixel(0, 257) == Pixel::rgba8(79, 79, 79),
              "source row stride and both vertical block boundaries remain actual-format");
    }
    for (int depth : {1, 8, 24}) {
        const int safe_height = depth == 1   ? 225
                                : depth == 8 ? 253
                                             : 255,
                  safe_width = depth == 1   ? 8
                               : depth == 8 ? 64
                                            : 192;
        for (bool rows : {false, true}) {
            auto d = fixture(depth, rows ? 256 : safe_width, rows ? safe_height : 256, rows ? 256 : safe_width,
                             rows ? safe_height : 256);
            tile(d);
            check(print(d).pixel(d.base.width() - 1, d.base.height() - 1) == Pixel::rgba8(0, 0, 0),
                  "exact owned-tile endpoint accepts physical cross-row/padding reads");
            d = fixture(depth, rows ? 256 : safe_width + 1, rows ? safe_height + 1 : 256, rows ? 256 : safe_width + 1,
                        rows ? safe_height + 1 : 256);
            tile(d);
            const auto wire = encode_cel(d);
            for (int density : {0, 100}) {
                d.layers[0].common.opacity = density;
                forbid_target = true;
                attempted_target = false;
                bool bounded{};
                try {
                    render_cel_text_print_image(d, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {});
                } catch (const std::invalid_argument&) {
                    bounded = true;
                }
                forbid_target = false;
                check(
                    bounded && !attempted_target,
                    "strict native-read certificate rejects first byte beyond owned tile before target allocation, including density0");
            }
            d.layers[0].common.opacity = 100;
            check(encode_cel(d) == wire, "unsafe native-read refusal preserves source wire bytes");
        }
    }
    for (int depth : {1, 2, 8, 16, 24}) {
        auto d = fixture(depth, 256, 256, 256, 256);
        tile(d);
        if (depth != 2 && depth != 16) {
            d.layers[0].planes[0].common.resolution = d.layers[0].planes[0].raster->resolution = 288;
        }
        check(print(d).pixel(255, 255) == Pixel::rgba8(255, 255, 255),
              "default depth or different DPI skips before the low-depth physical-read certificate");
    }
    for (int depth : {32, 64}) {
        auto d = fixture(depth, 256, 256, 256, 256);
        tile(d);
        check(print(d).pixel(255, 255) == Pixel::rgba8(0, 0, 0),
              "actual32/64 full256 squared source remains physically bounded");
    }
}
void frames_and_failures() {
    auto d = fixture(32, 1, 1, 600, 500);
    d.base = make_document(600, 500, 32, 100).base;
    d.layers[0].common.x = 105;
    d.layers[0].common.y = 250;
    auto& p = d.layers[0].planes[0];
    p.common.resolution = p.raster->resolution = 100;
    samples(d, 64);
    d.base.lengths[2] = {300, 0, 100};
    d.base.lengths[3] = {250, 0, 100};
    d.base.lengths[4] = {400, 0, 100};
    d.base.lengths[5] = {300, 0, 100};
    for (int i = 0; i < 4; ++i)
        d.base.lengths[10 + i] = {double((i + 1) * 10), 0, 100};
    Layer frame;
    frame.family = 0x40001000;
    Plane fp;
    fp.family = 0x40001008;
    fp.specific = encode_frame_parameters({{999, -999}, 100, 0});
    frame.planes.push_back(fp);
    d.layers.push_back(frame);
    const auto out = print(d);
    check(out.pixel(105, 250) == Pixel::rgba8(64, 64, 64) && out.pixel(100, 100) == Pixel::rgba8(100, 100, 100),
          "LAYP alpha becomes opaque before independent faint/outline Frame postpass");
    for (int depth : {1, 8, 24, 32, 64}) {
        d = fixture(depth);
        samples(d, depth == 64 ? 32768 : 128);
        const auto wire = encode_cel(d);
        std::stop_source stop;
        cancel_on_target = &stop;
        rejects(
            [&] {
                (void)cel_print_detail::prepare(d, CelPrintTextFonts::None, {}, CelPrintPlaneMode::LayerPalette,
                                                stop.get_token());
            },
            "real gray target allocation cancellation rejects unfinished private preparation");
        cancel_on_target = nullptr;
        check(stop.stop_requested() && encode_cel(d) == wire,
              "late LAYP cancellation preserves source bytes and returns no candidate");
    }
    d = fixture();
    samples(d);
    std::stop_source stopped;
    stopped.request_stop();
    rejects(
        [&] {
            render_cel_text_print_image(d, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette,
                                        stopped.get_token());
        },
        "early LAYP stop propagates");
    for (auto mode : {CelPrintPlaneMode::Color, CelPrintPlaneMode::LayerPalette})
        for (int depth : {2, 16, 32}) {
            auto blank = fixture(depth, 1, 1, 1, 1);
            const auto wire = encode_cel(blank);
            std::stop_source stop;
            cancel_on_target = &stop;
            rejects([&] { render_cel_text_print_image(blank, CelPrintTextFonts::None, mode, stop.get_token()); },
                    "final white-paper tile allocation cancellation rejects before public image publication");
            cancel_on_target = nullptr;
            check(stop.stop_requested() && encode_cel(blank) == wire,
                  "final finish cancellation preserves source in Color and LAYP profiles");
        }
    for (int which : {0, 1, 2, 3, 4, 5, 6}) {
        auto bad = d;
        if (which == 0)
            bad.current_layer = 7;
        if (which == 1)
            bad.layers[0].current_plane = -1;
        if (which == 2)
            bad.layers[0].current_plane = 7;
        if (which == 3)
            bad.layers[0].planes[0].common.width = 3;
        if (which == 4)
            bad.layers[0].planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(1);
        if (which == 5)
            bad.layers[0].common.resolution = 0;
        if (which == 6)
            bad.layers[0].planes[0].common.resolution = std::numeric_limits<double>::quiet_NaN();
        rejects([&] { print(bad); },
                "invalid active index, canonical storage and finite metadata remain explicit failures");
    }
    auto invalid = d.layers[0];
    invalid.common.flags[1] = 0;
    invalid.planes[0].common.flags[1] = 0;
    invalid.planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(1);
    d.layers.push_back(invalid);
    rejects([&] { print(d); }, "inactive hidden General still validates complete physical storage");
    d = fixture();
    samples(d);
    auto missing = d;
    missing.layers[0].planes[0].raster.reset();
    check(!render_cel_text_print_image(missing, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {}),
          "missing raster object is outside LAYP rather than a missing tile");
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, static_cast<CelPrintPlaneMode>(99), {}); },
            "invalid session plane mode rejects");
    auto large = d;
    large.base.lengths[0].value = 20001;
    forbid_target = true;
    attempted_target = false;
    bool limited{};
    try {
        render_cel_text_print_image(large, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {});
    } catch (const std::logic_error&) {
        limited = true;
    }
    forbid_target = false;
    check(limited && !attempted_target, "an invalid LAYP page is rejected before target allocation");
    for (auto root : {0x22100000u, 0x24400000u, 0x20000200u, 0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u}) {
        auto other = d;
        other.layers[0].family = root;
        check(!render_cel_text_print_image(other, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {}),
              "nonadmitted vector families or General-shaped children cannot bypass the explicit LAYP certificate");
    }
}
void core_cases() {
    literals();
    selection_and_dpi();
    fragments_and_bounds();
    frames_and_failures();
}
DocumentData mixed(int depth) {
    auto d = make_document(80, 60, depth);
    auto& p = d.layers[0].planes[0];
    p.common.opacity_mode = 4;
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 80; ++x)
            p.raster->set_pixel(x, y,
                                depth == 32 ? Pixel::rgba8(17, 34, 51, 128) : Pixel{0x11ff, 0x22ab, 0x3377, 32768});
    d.layers[0].common.opacity = 50;
    Layer text;
    text.family = 0x40000800;
    text.common.resolution = 72;
    text.common.opacity = 50;
    text.common.flags[1] = 0;
    text.common.x = 5;
    text.common.y = 3;
    Plane tp;
    tp.family = 0x40000004;
    tp.common.resolution = 144;
    TextParameters t;
    t.text = ascii("H");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {8, 8};
    t.text_color = 0xff;
    tp.specific = encode_text_parameters(t);
    text.planes.push_back(tp);
    d.layers.push_back(text);
    return d;
}
void mixed_fonts(TextFontBackend& fonts) {
    for (int depth : {32, 64})
        for (auto family : {0x40000800u, 0x48040800u}) {
            auto d = mixed(depth);
            d.layers[1].family = family;
            fonts.prepare_image(d);
            const auto& cache = *d.layers[1].planes[0].runtime_text_cache;
            resolution_detail::Budget budget;
            const auto masks =
                cache.image_geometry
                    ? text_font_detail::zero_placement_masks(d.layers[1], d.layers[1].planes[0], *cache.masks, budget)
                    : *cache.masks;
            const auto wire = encode_cel(d);
            const auto out = print(d, CelPrintTextFonts::Platform);
            bool ink{};
            const int ox = cache.image_geometry ? 0 : d.layers[1].common.x,
                      oy = cache.image_geometry ? 0 : d.layers[1].common.y;
            for (int y = 0; y < masks.glyph.raster.height; ++y)
                for (int x = 0; x < masks.glyph.raster.width; ++x)
                    if (masks.glyph.raster.pixel(x, y).a) {
                        ink = true;
                        check(
                            out.pixel(ox + masks.glyph.origin[0] + x, oy + masks.glyph.origin[1] + y) ==
                                (depth == 32 ? Pixel::rgba8(160, 33, 33) : Pixel::rgba8(159, 32, 32)),
                            "General BYTE/WORD gray uses literal complement division behind partial red Text, then forces opaque alpha");
                    }
            check(ink && encode_cel(d) == wire, "real font LAYP mixture preserves source bytes and runtime masks");
            auto another = d.layers[1].planes[0];
            auto parameters = decode_text_parameters(another.specific);
            parameters.text_anchor = {40, 8};
            parameters.text_color = 0xff0000;
            another.specific = encode_text_parameters(parameters);
            another.runtime_text_cache.reset();
            d.layers[1].planes.push_back(another);
            d.layers[1].current_plane = 1;
            d.current_layer = 1;
            auto only_text = d;
            only_text.layers.erase(only_text.layers.begin());
            only_text.current_layer = 0;
            check(print(d, CelPrintTextFonts::Platform)
                      .same_pixels(*render_cel_text_print_image(only_text, CelPrintTextFonts::Platform)),
                  "LAYP Text/Indication still draws every visible colored child while nonactive General skips");
            for (auto root :
                 {0x22100000u, 0x24400000u, 0x20000200u, 0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u}) {
                auto combined = only_text;
                const auto vector = decode_cel(root == 0x40004000u   ? vector_ruler_render_fixture(depth)
                                               : root == 0x40002000u ? vector_shape_render_fixture(depth)
                                               : (root == 0x21200000u || root == 0x20800000u)
                                                   ? vector_paint_fixture(depth, root)
                                                   : vector_stored_line_fixture(depth, 0, false, false, true, root));
                combined.layers.push_back(vector.layers[0]);
                const auto& control = root == 0x20000200u ? combined : only_text;
                check(
                    print(combined, CelPrintTextFonts::Platform)
                        .same_pixels(*render_cel_text_print_image(control, CelPrintTextFonts::Platform)),
                    "real colored Text/Indication mixtures preserve certified vector omissions and Temp cache transfer in LAYP");
            }
        }
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (n == 262144) {
        if (forbid_target) {
            attempted_target = true;
            throw std::bad_alloc();
        }
        if (cancel_on_target) {
            auto* s = cancel_on_target;
            cancel_on_target = nullptr;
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
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        core_cases();
        TextFontBackend fonts;
        mixed_fonts(fonts);
        std::cout << checks << " CEL General LAYP print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_target = nullptr;
        forbid_target = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
