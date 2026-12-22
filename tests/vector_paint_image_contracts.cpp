#include "vector_document_geometry_fixture.hpp"
#include "../src/vector/render/vector_line_output.hpp"
#include "../src/vector/vector_direct_context.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include "retas/retas_resources.hpp"
#include <iostream>
#include <cstdlib>
#include <new>

namespace image_allocation_watch {
std::stop_source* stop{};
bool reached{};
}  // namespace image_allocation_watch
void* operator new(std::size_t n) {
    if (image_allocation_watch::stop && n >= 65536) {
        image_allocation_watch::reached = true;
        image_allocation_watch::stop->request_stop();
    }
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}

namespace {
using namespace retas;
using namespace retas::vector_render_detail;
unsigned checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
DocumentData rectangle(int depth, unsigned family = 0x21200000) {
    auto d =
        decode_cel(retas_test::vector_paint_fixture(depth, family, 0, 0, 1, {}, retas_test::vector_material_nodes()));
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.border.vertices = {0, 1, 2, 3};
    a.faces[0].value.flags = 1;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
void terminals() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (int mode : {1, 2, 3, 4, 5})
                for (int opacity : {0, 1, 50, 100}) {
                    auto d = rectangle(depth, family);
                    auto& owner = d.layers[0];
                    owner.common.opacity_mode = mode;
                    owner.common.opacity = opacity;
                    const auto wire = owner.specific;
                    const auto image = render_native_line_document(d, depth, LineDocumentOutput::StandardImage);
                    check(bool(image), "Paint owner enters ordinary native image output");
                    const unsigned alpha = depth == 32 ? (opacity == 0    ? 0
                                                          : opacity == 1  ? 3
                                                          : opacity == 50 ? 127
                                                                          : 255) *
                                                             257u
                                                       : (opacity == 0    ? 0
                                                          : opacity == 1  ? 655
                                                          : opacity == 50 ? 32767
                                                                          : 65535);
                    for (int y = 0; y < 24; ++y)
                        for (int x = 0; x < 32; ++x) {
                            const bool inside = x >= 8 && x < 24 && y >= 8;
                            const Pixel expected = mode == 2 ? Pixel{65535, std::uint16_t(inside ? 0 : 65535),
                                                                     std::uint16_t(inside ? 0 : 65535),
                                                                     std::uint16_t(depth == 32 ? 65535 : 255)}
                                                   : inside  ? Pixel{65535, 0, 0, std::uint16_t(alpha)}
                                                             : Pixel{};
                            if (image->pixel(x, y) != expected) {
                                const auto p = image->pixel(x, y);
                                std::cerr << "depth=" << depth << " mode=" << mode << " opacity=" << opacity
                                          << " xy=" << x << "," << y << " got=" << p.r << "," << p.g << "," << p.b
                                          << "," << p.a << " want=" << expected.r << "," << expected.g << ","
                                          << expected.b << "," << expected.a << "\n";
                            }
                            check(
                                image->pixel(x, y) == expected,
                                "native Paint mode/density uses literal typed terminal channels including WORD opaque alpha255");
                        }
                    check(owner.specific == wire && owner.common.opacity == opacity &&
                              owner.common.opacity_mode == mode,
                          "native image leaves source metadata and geometry unchanged");
                }
}
void fresh_word_cache() {
    auto d = rectangle(64);
    auto& owner = d.layers[0];
    auto a = decode_vector_paint_archive(owner);
    a.faces[0].value.color = 0x0001ffff00000000ull;
    a.faces.push_back({1, {0, 1, 0x800000000000ffffull, -1}, {}});
    a.face_high_water[2] = 1;
    a.regions[0].value.faces = {0, 1};
    auto child = owner.planes[0];
    Writer ids;
    ids.i32(1);
    ids.i32(1);
    ids.i32(0);
    ids.i32(0);
    child.specific = ids.data;
    owner.planes.push_back(child);
    owner.specific = encode_vector_paint_archive(a);
    StoredLineCacheCosts costs;
    auto context = direct_output_context(owner, {0, 0, 32, 24}, 144, 64, 1);
    const auto cache = paint_direct_redraw(owner, context, costs, {});
    check(cache.pixel(12, 12) == Pixel{255, 0, 0, 0},
          "normal1 WORD direct cache retains low-byte RGB after alpha narrows to zero");
    check(cache.pixel(0, 0) == Pixel{} && cache.tiles.size() == 1,
          "direct temporary keeps present fresh white/A0 outside geometry");
    const auto& bytes = *cache.tiles.begin()->second;
    check(bytes[std::size_t(255 * 256 + 255) * 8] == 255 && bytes[std::size_t(255 * 256 + 255) * 8 + 6] == 0,
          "fresh direct physical edge padding remains white/A0");
}
void fractional_face() {
    // 649BD0: sample rows start at x32,32.5,33,33.5 and end at38.
    // Pixel8 has12 full +2 half samples; pixel9 has8 full samples.
    // Weighted resolve truncates the16-sample sums, independently of Shape modal4.
    constexpr std::array<std::array<int, 2>, 4> xy{{{128, 128}, {152, 128}, {152, 144}, {136, 144}}};
    for (int owner_depth : {32, 64})
        for (int target_depth : {32, 64}) {
            auto d = rectangle(owner_depth);
            auto a = decode_vector_paint_archive(d.layers[0]);
            for (std::size_t i = 0; i < 4; ++i) {
                a.base.vertices[i].value.x = xy[i][0];
                a.base.vertices[i].value.y = xy[i][1];
            }
            a.base.models[0].value.scalars = {128, 128, 153, 145, 0, 0, 0, 0};
            a.loops[0].value.archived_bounds = {128, 128, 153, 145};
            a.regions[0].value.outer.archived_bounds = {128, 128, 153, 145};
            d.layers[0].specific = encode_vector_paint_archive(a);
            const auto image = render_retas_image_base(d, target_depth);
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x) {
                    Pixel expected;
                    if (y == 8 && x == 8)
                        expected = target_depth == 32 ? Pixel::rgba8(255, 0, 0, 207) : Pixel{65535, 0, 0, 53247};
                    if (y == 8 && x == 9)
                        expected = target_depth == 32 ? Pixel::rgba8(255, 0, 0, 127) : Pixel{65535, 0, 0, 32767};
                    check(image.pixel(x, y) == expected,
                          "direct Paint Face uses fractional endpoint spans and weighted4 resolve at target precision");
                }
        }
}
Bytes four_color_texture(int depth) {
    Writer header, extent, blocks, image, framed, leaf;
    header.u16(0x100);
    header.u32(2);
    header.u32(2);
    header.u32(depth);
    header.f64(72);
    header.u32(1);
    header.u8(3);
    for (int n : {0, 0, 2, 2})
        extent.i32(n);
    extent.u8(0);
    Bytes pixels(std::size_t(256 * 256 * depth / 8), 0);
    constexpr std::array<std::array<unsigned, 4>, 4> bgra{
        {{0, 0, 255, 255}, {0, 255, 0, 255}, {255, 0, 0, 255}, {255, 255, 255, 255}}};
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
            for (int k = 0; k < 4; ++k) {
                const auto at = std::size_t(y * 256 + x) * (depth / 8) + k * (depth / 32);
                pixels[at] = bgra[y * 2 + x][k];
                if (depth == 64)
                    pixels[at + 1] = bgra[y * 2 + x][k];
            }
    blocks.u8(1);
    blocks.u32(std::uint32_t(pixels.size()));
    blocks.raw(pixels);
    image.section(header.data);
    image.section(extent.data);
    image.section(blocks.data);
    framed.section(image.data);
    leaf.raw(framed.data);
    leaf.string("native image texture");
    leaf.u32(1);
    leaf.i32(1);
    leaf.i32(0);
    leaf.i32(0);
    leaf.i32(0);
    leaf.u32(0x41800000);
    leaf.u32(0x41800000);
    leaf.u32(0);
    leaf.u32(0);
    return leaf.data;
}
void materials() {
    for (int depth : {32, 64})
        for (unsigned kind : {2u, 4u})
            for (bool variant : {false, true}) {
                const std::vector<Bytes> stops{{0xff, 0xff, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0, 0},
                                               {0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0x3f, 0x80, 0, 0}};
                Writer grad;
                grad.u32(variant ? 0x41 : 1);
                grad.i32(2);
                grad.i32(0);
                grad.i32(1);
                grad.i32(1);
                grad.i32(0);
                for (int n : {0, 0, 32, 0})
                    grad.i32(n);
                grad.u32(0);
                const auto leaf = kind == 2 ? grad.data : four_color_texture(variant ? 64 : 32);
                auto d = decode_cel(retas_test::vector_paint_fixture(depth, 0x21200000, 0, 0, kind, leaf, stops));
                auto a = decode_vector_paint_archive(d.layers[0]);
                a.border.vertices = {0, 1, 2, 3};
                constexpr std::array<std::array<int, 2>, 4> xy{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}};
                for (std::size_t i = 0; i < 4; ++i) {
                    a.base.vertices[i].value.x = xy[i][0];
                    a.base.vertices[i].value.y = xy[i][1];
                }
                a.base.models[0].value.scalars = {0, 0, 33, 33, 0, 0, 0, 0};
                a.loops[0].value.archived_bounds = {0, 0, 33, 33};
                a.regions[0].value.outer.archived_bounds = {0, 0, 33, 33};
                d.layers[0].specific = encode_vector_paint_archive(a);
                const std::array<Pixel, 4> linear =
                    depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(207, 0, 47), Pixel::rgba8(79, 0, 175),
                                                       Pixel::rgba8(207, 0, 47), Pixel::rgba8(79, 0, 175)}
                                : std::array<Pixel, 4>{Pixel{53247, 0, 12287, 65535}, Pixel{20479, 0, 45055, 65535},
                                                       Pixel{53247, 0, 12287, 65535}, Pixel{20479, 0, 45055, 65535}};
                const std::array<Pixel, 4> dither =
                    depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(214, 0, 40), Pixel::rgba8(79, 0, 176),
                                                       Pixel::rgba8(203, 0, 52), Pixel::rgba8(84, 0, 171)}
                                : std::array<Pixel, 4>{Pixel{55119, 0, 10415, 65535}, Pixel{20459, 0, 45075, 65535},
                                                       Pixel{51969, 0, 13565, 65535}, Pixel{21717, 0, 43817, 65535}};
                const std::array<Pixel, 4> texture{Pixel::rgba8(255, 0, 0), Pixel::rgba8(0, 255, 0),
                                                   Pixel::rgba8(0, 0, 255), Pixel::rgba8(255, 255, 255)};
                const auto& wanted = kind == 4 ? texture : variant ? dither : linear;
                const auto image = render_retas_image_base(d, depth);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(image.pixel(x, y) == (x < 2 && y < 2 ? wanted[y * 2 + x] : Pixel{}),
                              "native4 image samples independent linear/dither/Texture materials at raw4 step");
            }
}
void empty_and_stack() {
    for (int owner_depth : {32, 64})
        for (int target_depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u}) {
                auto d = rectangle(owner_depth, family);
                d.layers[0].common.opacity_mode = 2;
                d.layers[0].common.opacity = 0;
                d.layers[0].planes[0].common.flags[1] = 0;
                for (bool no_children : {false, true}) {
                    if (no_children)
                        d.layers[0].planes.clear();
                    const auto image = render_native_line_document(d, target_depth, LineDocumentOutput::StandardImage);
                    for (int y = 0; y < 24; ++y)
                        for (int x = 0; x < 32; ++x)
                            check(
                                image->pixel(x, y) ==
                                    Pixel{65535, 65535, 65535, std::uint16_t(target_depth == 32 ? 65535 : 255)},
                                "empty Paint/Select target-depth temporary is present opaque, including zero saved children");
                }
                d = rectangle(owner_depth, family);
                auto a = decode_vector_paint_archive(d.layers[0]);
                a.faces[0].value.color = 0xffffffff00000000ull;
                d.layers[0].specific = encode_vector_paint_archive(a);
                auto upper = rectangle(owner_depth, family).layers[0];
                upper.common.opacity = 50;
                upper.common.opacity_mode = 4;
                d.layers.push_back(upper);
                const auto image = render_retas_image_base(d, target_depth);
                const Pixel expected = target_depth == 32 ? Pixel::rgba8(127, 0, 128) : Pixel{32767, 0, 32768, 65535};
                check(image.pixel(12, 12) == expected,
                      "image Paint owner4 retains density and continues to the lower owner");
                d.layers.back().common.opacity_mode = 2;
                check(render_retas_image_base(d, target_depth).pixel(12, 12) ==
                          (target_depth == 32 ? Pixel::rgba8(255, 0, 0) : Pixel{255, 0, 0, 65535}),
                      "opaque Paint target64 alpha255 still participates in the remaining root stack");
                d.layers.back().common.opacity_mode = 5;
                d.layers.back().common.opacity = 100;
                a = decode_vector_paint_archive(d.layers.back());
                a.faces[0].value.color = 0xffffffffffffffffull;
                d.layers.back().specific = encode_vector_paint_archive(a);
                check(render_retas_image_base(d, target_depth).pixel(12, 12) == Pixel::rgba8(255, 255, 255),
                      "Paint owner5 uses the fresh mode1 carrier; white material is not keyed");
            }
}
void persistence_and_admission() {
    auto d = rectangle(64);
    d.preview = ascii("old thumbnail");
    d.layers[0].common.opacity_mode = 3;
    d.layers[0].common.opacity = 50;
    const auto wire = d.layers[0].specific;
    const auto saved = encode_cel(d);
    const auto reopened = decode_cel(saved);
    check(reopened.layers[0].specific == wire && d.layers[0].specific == wire,
          "native preview generation preserves persistent Paint records and live source");
    check(reopened.preview != d.preview && encode_cel(reopened) == saved,
          "Paint canonical save refreshes plain preview and is stable on reopen");
    Reader reader(reopened.preview);
    check(reader.u16() == 1, "Paint plain preview keeps the standard thumbnail bundle");
    const auto thumbnail = decode_offscreen(reader);
    check(thumbnail.pixel(40, 40) == Pixel::rgba8(255, 128, 128),
          "actual saved Paint thumbnail applies density once before white background finish");
    auto hidden = d.layers[0];
    hidden.common.flags[1] = 0;
    Writer bad;
    bad.i32(1);
    bad.i32(999);
    bad.i32(0);
    bad.i32(0);
    hidden.planes[0].specific = bad.data;
    d.layers.push_back(hidden);
    bool rejected{};
    try {
        (void)render_retas_image_base(d);
    } catch (const std::invalid_argument&) {
        rejected = true;
    } catch (const FormatError&) {
        rejected = true;
    }
    check(rejected, "hidden Paint topology is validated before native output publication");
    d = rectangle(32);
    const auto owner = d.layers[0];
    d.layers.assign(24, owner);
    rejected = false;
    try {
        (void)render_retas_image_base(d);
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected, "Paint owners share one cumulative request resource budget");
}
void operation_ledger() {
    auto d = rectangle(64);
    StoredLineCacheCosts costs{1234, 5678};
    const auto image = render_native_line_document(d, 64, LineDocumentOutput::StandardImage, {}, &costs);
    check(image && costs.storage > 1234 && costs.work > 5678,
          "native image adds root and Paint costs to the preceding operation ledger");
    StoredLineCacheCosts limited{500ull * 1024 * 1024, 5678};
    const auto before = limited;
    bool rejected{};
    try {
        (void)render_native_line_document(d, 64, LineDocumentOutput::StandardImage, {}, &limited);
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected && limited.storage == before.storage && limited.work == before.work,
          "combined operation/image refusal leaves the supplied ledger unchanged");
}
void cancellation() {
    auto d = rectangle(32);
    const auto before = d.layers[0].specific;
    std::stop_source stop;
    stop.request_stop();
    bool cancelled{};
    try {
        (void)render_native_line_document(d, 32, LineDocumentOutput::StandardImage, stop.get_token());
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    check(cancelled && d.layers[0].specific == before, "cancelled Paint image does not publish source changes");
    std::stop_source during;
    image_allocation_watch::reached = false;
    image_allocation_watch::stop = &during;
    cancelled = false;
    try {
        (void)render_native_line_document(d, 64, LineDocumentOutput::StandardImage, during.get_token());
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    image_allocation_watch::stop = nullptr;
    check(image_allocation_watch::reached && cancelled && d.layers[0].specific == before,
          "cancellation delivered by an actual large image allocation discards the request and preserves source");
}
}  // namespace
int main() {
    try {
        terminals();
        fresh_word_cache();
        fractional_face();
        materials();
        empty_and_stack();
        persistence_and_admission();
        operation_ledger();
        cancellation();
        std::cout << checks << " native Paint image checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
