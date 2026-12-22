#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_allocation{};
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
Raster print(const DocumentData& d, std::span<const std::uint32_t> excluded = {},
             CelPrintPlaneMode mode = CelPrintPlaneMode::Color, CelPrintTextFonts fonts = CelPrintTextFonts::None) {
    auto out = render_cel_text_print_image(d, fonts, mode, excluded, {});
    check(bool(out), "certified graph reaches explicit NotPrint CPU consumer");
    return std::move(*out);
}
DocumentData blue() {
    auto d = make_document(64, 32);
    d.layers[0].planes[0].raster->set_pixel(16, 16, Pixel::rgba8(0, 0, 255));
    return d;
}
Layer text(std::uint32_t family = 0x40000800u, bool empty = false) {
    Layer l;
    l.family = family;
    Plane p;
    p.family = 0x40000004;
    TextParameters t;
    t.text = ascii(empty ? "" : "H");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {8, 8};
    t.text_color = 0xff;
    p.specific = encode_text_parameters(t);
    l.planes.push_back(p);
    return l;
}
Layer adjust(const BaseInfo& base, bool scoped = false) {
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
    Writer w;
    w.i32(scoped);
    l.specific = w.data;
    return l;
}
DocumentData vector(std::uint32_t root, int depth = 32) {
    auto d = decode_cel(root == 0x40004000u   ? vector_ruler_render_fixture(depth)
                        : root == 0x40002000u ? vector_shape_render_fixture(depth)
                        : (root == 0x21200000u || root == 0x20800000u)
                            ? vector_paint_fixture(depth, root)
                            : vector_stored_line_fixture(depth, 0, false, false, true, root));
    if (root == 0x22100000u || root == 0x24400000u)
        d.layers[0].planes[0].common.color = 0xffff00000000ffffull;
    return d;
}
DocumentData framed() {
    auto d = make_document(600, 500, 32, 100);
    d.base.lengths[2] = {300, 0, 100};
    d.base.lengths[3] = {250, 0, 100};
    d.base.lengths[4] = {400, 0, 100};
    d.base.lengths[5] = {300, 0, 100};
    for (int i = 0; i < 4; ++i)
        d.base.lengths[10 + i] = {double((i + 1) * 10), 0, 100};
    d.layers[0].planes[0].raster->set_pixel(105, 250, Pixel::rgba8(0, 0, 255, 128));
    Layer frame;
    frame.family = 0x40001000;
    Plane p;
    p.family = 0x40001008;
    p.specific = encode_frame_parameters({{999, -999}, 100, 0});
    frame.planes.push_back(p);
    d.layers.push_back(frame);
    return d;
}
void membership() {
    auto d = blue();
    const std::array<std::uint32_t, 1> general{0x10000100}, unknown{0x12345678}, child{0x10000001};
    check(print(d, general).pixel(16, 16) == Pixel::rgba8(255, 255, 255), "full owner family excludes General ink");
    const auto control = print(d);
    for (auto list : {std::vector<std::uint32_t>{}, std::vector<std::uint32_t>{unknown[0]},
                      std::vector<std::uint32_t>{child[0], unknown[0], child[0]}})
        check(print(d, list).same_pixels(control), "empty, unknown and child-family lists preserve owner output");
    check(
        render_cel_text_print_image(d)->same_pixels(control) &&
            render_cel_text_print_image(d, CelPrintTextFonts::None, CelPrintPlaneMode::Color, {})->same_pixels(control),
        "legacy public overloads keep empty-span behavior");
    for (int mode : {2, 4}) {
        auto stack = blue();
        auto top = make_document(1, 1).layers[0];
        top.common.opacity_mode = mode;
        stack.layers.push_back(top);
        check(print(stack, unknown).pixel(16, 16) == Pixel::rgba8(0, 0, 255),
              "nonmatching NotPrint retains complete print owner traversal beyond a small mode2/4 cache");
    }
    for (auto root : {0x22100000u, 0x24400000u, 0x20000200u, 0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u})
        for (int depth : {32, 64})
            for (auto mode : {CelPrintPlaneMode::Color, CelPrintPlaneMode::LayerPalette}) {
                auto v = vector(root, depth);
                const std::array list{root};
                const auto wire = encode_cel(v);
                const auto image = print(v, list, mode);
                check(image.pixel(16, 8) == Pixel::rgba8(255, 255, 255) &&
                          image.pixel(16, 16) == Pixel::rgba8(255, 255, 255) &&
                          image.pixel(image.width - 1, image.height - 1) == Pixel::rgba8(255, 255, 255),
                      "excluding each actual32/64 vector owner suppresses its final output in both sessions");
                check(encode_cel(v) == wire, "NotPrint preserves serialized source and cache metadata");
            }
    d = vector(0x22100000);
    d.base = make_document(160, 32).base;
    auto vert = vector(0x24400000).layers[0];
    vert.common.x = 32;
    vert.planes[0].common.color = 0xffff0000ffff0000ull;
    auto line = d.layers[0];
    line.common.x = 64;
    d.layers.push_back(vert);
    d.layers.push_back(line);
    const std::array line_only{0x22100000u};
    auto out = print(d, line_only);
    check(out.pixel(16, 8) == Pixel::rgba8(255, 255, 255) && out.pixel(48, 8) == Pixel::rgba8(0, 255, 0) &&
              out.pixel(80, 8) == Pixel::rgba8(255, 255, 255),
          "same-family owners all exclude while the distinct Vert family sharing a vtable remains");
    for (auto list : {std::vector<std::uint32_t>{0x22100000, 0x12345678, 0x22100000},
                      std::vector<std::uint32_t>{0x12345678, 0x22100000}})
        check(print(d, list).same_pixels(out),
              "safe repaired set lookup ignores order, duplicates and unknown entries");
}
void bindings_and_selection() {
    const std::array<std::uint32_t, 1> skip_adjust{0x40000200};
    auto d = blue();
    d.layers.push_back(adjust(d.base));
    check(print(d, skip_adjust).pixel(16, 16) == Pixel::rgba8(255, 255, 0),
          "excluded Adjust still supplies its prebound full-stack inverse to blue General");
    for (auto family : {0x40000800u, 0x48040800u, 0x40001000u}) {
        d = blue();
        if (family == 0x40001000u) {
            auto f = framed().layers[1];
            d.layers.push_back(f);
        } else
            d.layers.push_back(text(family));
        d.layers.push_back(adjust(d.base, true));
        const std::array excluded{family};
        check(print(d, excluded).pixel(16, 16) == Pixel::rgba8(0, 0, 255),
              "excluded Text/Indication/Frame still consumes original one-shot Adjust restore before lower blue");
    }
    d = blue();
    d.layers[0].planes[0].raster->set_pixel(16, 16, Pixel::rgba8(0, 0, 255, 64));
    d.layers[0].planes[0].common.opacity_mode = 4;
    auto line = vector(0x22100000).layers[0];
    d.layers.insert(d.layers.begin(), line);
    d.current_layer = 1;
    const std::array<std::uint32_t, 1> skip_line{0x22100000};
    check(print(d, skip_line, CelPrintPlaneMode::LayerPalette).pixel(16, 16) == Pixel::rgba8(64, 64, 64) &&
              print(d, skip_line, CelPrintPlaneMode::LayerPalette).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
          "filtering a preceding owner retains original active General index and present-A0 gray semantics");
    const std::array<std::uint32_t, 1> skip_general{0x10000100};
    d = blue();
    d.layers[0].current_plane = -1;
    check(print(d, skip_general, CelPrintPlaneMode::LayerPalette).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
          "excluded active General does not access its invalid child selector");
    d = make_document(256, 256, 1);
    d.layers[0].planes[0].common.opacity_mode = 4;
    auto& raster = *d.layers[0].planes[0].raster;
    raster.tiles[{0, 0}] = std::make_shared<Bytes>(raster.tile_bytes(), 255);
    rejects([&] { print(d, {}, CelPrintPlaneMode::LayerPalette); },
            "retained General low-depth native gray physical read still requires its strict certificate");
    check(print(d, skip_general, CelPrintPlaneMode::LayerPalette).pixel(255, 255) == Pixel::rgba8(255, 255, 255),
          "excluded General never enters an unsafe physical gray leaf");
    for (auto root : {0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u}) {
        d = vector(root);
        d.layers[0].planes[0].common.opacity_mode = 4;
        const std::array excluded{root};
        check(
            print(d, excluded, CelPrintPlaneMode::LayerPalette).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
            "excluded active mode4 vector bypasses native draw RTTI access but completes its existing producer certificate");
        d.layers[0].current_plane = -1;
        check(print(d, excluded, CelPrintPlaneMode::LayerPalette).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
              "excluded active vector does not dereference invalid current child");
    }
}
void frames_and_fonts_none() {
    const std::array<std::uint32_t, 1> skip_frame{0x40001000};
    auto d = framed();
    const auto plan =
        cel_print_detail::prepare(d, CelPrintTextFonts::None, {}, CelPrintPlaneMode::Color, skip_frame, {});
    check(plan && plan->frames.empty() && plan->pixels.pixel(105, 250) == Pixel::rgba8(127, 127, 255, 128),
          "excluded Frame removes plans while preserving unfinished content alpha");
    check(print(d, skip_frame).pixel(100, 100) == Pixel::rgba8(255, 255, 255) &&
              print(d, skip_frame).pixel(105, 250) == Pixel::rgba8(127, 127, 255),
          "excluded Frame leaves ordinary complement paper finish");
    for (auto family : {0x40000800u, 0x48040800u}) {
        d = blue();
        d.layers.push_back(text(family));
        const std::array excluded{family};
        check(print(d, excluded).pixel(16, 16) == Pixel::rgba8(0, 0, 255),
              "excluded nonempty Text/Indication validates payload without requiring fonts");
        const std::array all{family, 0x10000100u};
        check(print(d, all).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
              "all drawable families excluded returns normal paper with no font producer");
        d.layers[1].planes[0].specific = {0xff};
        rejects([&] { print(d, excluded); }, "excluded visible malformed Text still fails its payload certificate");
    }
}
void resources() {
    auto d = blue();
    const std::array<std::uint32_t, 1> skip{0x10000100};
    const std::array<std::uint32_t, 3> unknown{7, 8, 9};
    const auto a = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}),
               b = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}, CelPrintPlaneMode::Color, unknown, {});
    check(a && b && b->budget.bytes == a->budget.bytes + unknown.size() * 4 + d.layers.size() &&
              b->budget.work == a->budget.work + unknown.size() * d.layers.size(),
          "membership bytes and worst-case searches join existing cumulative ledger");
    std::vector<std::uint32_t> exclusions(4097, 0);
    check(print(d, exclusions).same_pixels(print(d)), "unknown NotPrint entries leave all layers visible");
    exclusions.back() = skip[0];
    check(print(d, exclusions).same_pixels(print(d, skip)),
          "the last entry in a long NotPrint list excludes the requested owner");
    auto many = d;
    auto owner = d.layers[0];
    owner.planes.clear();
    many.layers.assign(32769, owner);
    const auto plain = cel_print_detail::prepare(many, CelPrintTextFonts::None, {});
    const auto filtered =
        cel_print_detail::prepare(many, CelPrintTextFonts::None, {}, CelPrintPlaneMode::Color, exclusions, {});
    check(plain && filtered && filtered->budget.work >= exclusions.size() * many.layers.size(),
          "every owner participates in NotPrint membership accounting");
    auto bad = d;
    bad.layers[0].planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(1);
    rejects([&] { print(bad, skip); }, "excluded General still certifies full backing metadata");
    bad = d;
    bad.layers.push_back(adjust(d.base));
    bad.layers[1].planes[0].specific = {0xff};
    const std::array<std::uint32_t, 2> all{0x10000100, 0x40000200};
    rejects([&] { print(bad, all); }, "all excluded owners still prepare complete saved Adjust stack");
    for (auto root : {0x22100000u, 0x24400000u, 0x20000200u, 0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u}) {
        auto v = vector(root, 64);
        const std::array excluded{root};
        const auto wire = encode_cel(v);
        std::stop_source stop;
        cancel_size = 524288;
        cancel_on_allocation = &stop;
        rejects(
            [&] {
                cel_print_detail::prepare(v, CelPrintTextFonts::None, {}, CelPrintPlaneMode::Color, excluded,
                                          stop.get_token());
            },
            "excluded actual WORD owner still reaches real cache allocation cancellation");
        cancel_on_allocation = nullptr;
        check(stop.stop_requested() && encode_cel(v) == wire,
              "filtered cache cancellation preserves source bytes and returns no candidate");
    }
    auto three = d;
    three.layers.assign(3, d.layers[0]);
    std::stop_source membership_stop;
    cancel_size = 3;
    cancel_on_allocation = &membership_stop;
    rejects(
        [&] {
            render_cel_text_print_image(three, CelPrintTextFonts::None, CelPrintPlaneMode::Color, skip,
                                        membership_stop.get_token());
        },
        "cancellation during actual membership allocation rejects before publication");
    cancel_on_allocation = nullptr;
    check(membership_stop.stop_requested(), "stop hook reached the retained-index membership buffer");
    for (auto mode : {CelPrintPlaneMode::Color, CelPrintPlaneMode::LayerPalette}) {
        std::stop_source stopped;
        stopped.request_stop();
        rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, mode, skip, stopped.get_token()); },
                "early stop propagates through both filtered sessions");
    }
    bad = d;
    bad.layers[0].opaque = true;
    check(!render_cel_text_print_image(bad, CelPrintTextFonts::None, CelPrintPlaneMode::Color, skip, {}),
          "filtering does not widen opaque/unknown source certificate");
}
void core() {
    membership();
    bindings_and_selection();
    frames_and_fonts_none();
    resources();
}
void real_fonts() {
    TextFontBackend fonts;
    for (auto family : {0x40000800u, 0x48040800u}) {
        auto d = blue();
        d.layers.push_back(text(family));
        const std::array<std::uint32_t, 1> unknown{0x40001000};
        const auto baseline = print(d, {}, CelPrintPlaneMode::Color, CelPrintTextFonts::Platform);
        check(print(d, unknown, CelPrintPlaneMode::Color, CelPrintTextFonts::Platform).same_pixels(baseline),
              "nonmatching NotPrint retains real zero-placement glyphs without preexisting Text caches");
        auto indication = d.layers[1];
        indication.family = family == 0x40000800u ? 0x48040800u : 0x40000800u;
        d.layers.push_back(indication);
        const std::array skip{family};
        auto control = d;
        control.layers.erase(control.layers.begin() + 1);
        check(print(d, skip, CelPrintPlaneMode::Color, CelPrintTextFonts::Platform)
                  .same_pixels(print(control, {}, CelPrintPlaneMode::Color, CelPrintTextFonts::Platform)),
              "Text and Indication are distinct full owner families for repaired membership");
    }
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (forbid_tiles && (n == 262144 || n == 524288)) {
        attempted_tile = true;
        throw std::bad_alloc();
    }
    if (cancel_on_allocation && n == cancel_size) {
        auto* s = cancel_on_allocation;
        cancel_on_allocation = nullptr;
        s->request_stop();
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
int main() {
    try {
        core();
        real_fonts();
        std::cout << checks << " CEL NotPrint CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_allocation = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
