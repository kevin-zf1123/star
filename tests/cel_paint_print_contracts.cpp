#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/paint_owner_render.hpp"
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
    auto r = render_cel_text_print_image(d);
    check(bool(r), "bounded Paint/Select print graph admitted");
    return std::move(*r);
}
DocumentData face(bool separate = false) {
    auto d = decode_cel(vector_paint_fixture());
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
        l.planes.push_back(std::move(p));
    }
    return d;
}
DocumentData mixed(std::uint32_t root = 0x21200000u, std::uint32_t alias = 0x21120001u) {
    auto d = vector_paint_line_fixture(32, root, alias);
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.faces[0].value.color = red;
    a.base.lines[0].value.color = blue;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
Layer background(Pixel p) {
    auto l = make_document(32, 24).layers[0];
    for (auto at : {std::array{16, 8}, std::array{16, 16}, std::array{0, 0}})
        l.planes[0].raster->set_pixel(at[0], at[1], p);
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
void literals() {
    for (auto root : {0x21200000u, 0x20800000u})
        for (auto alias : {0x22100001u, 0x22100002u})
            for (bool separate : {false, true})
                for (int mode : {1, 2, 4, 5})
                    for (int density : {0, 50, 100}) {
                        auto d = face(separate);
                        auto& l = d.layers[0];
                        l.family = root;
                        for (auto& p : l.planes)
                            p.family = alias;
                        l.common.opacity_mode = mode;
                        l.common.opacity = density;
                        l.common.flags[1] = 0;
                        const auto wire = encode_cel(d);
                        const auto out = print(d);
                        const auto expected =
                            mode == 2        ? (separate ? Pixel::rgba8(83, 0, 170) : Pixel::rgba8(0, 0, 255))
                            : density == 100 ? (separate ? Pixel::rgba8(127, 64, 192) : Pixel::rgba8(127, 127, 255))
                            : density == 50  ? (separate ? Pixel::rgba8(191, 160, 224) : Pixel::rgba8(191, 191, 255))
                                             : Pixel::rgba8(255, 255, 255);
                        check(
                            out.pixel(16, 16) == expected,
                            "Face scratch overwrites within a child, composes between children and applies owner density once");
                        check(encode_cel(d) == wire, "printing never changes retained Face materials or source bytes");
                    }
    for (auto root : {0x21200000u, 0x20800000u})
        for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            auto d = mixed(root, alias);
            check(print(d).pixel(16, 8) == Pixel::rgba8(127, 64, 192),
                  "all four LC aliases share AA2 with Face and use LC color, not Common color");
            d.layers[0].common.opacity = 50;
            check(print(d).pixel(16, 8) == Pixel::rgba8(191, 160, 224),
                  "mixed cache density is applied once outside AA2");
            for (bool dga : {false, true}) {
                d.dga = dga;
                check(print(decode_cel(encode_cel(d))).pixel(16, 8) == Pixel::rgba8(191, 160, 224),
                      "actual CEL/DGA reload retains mixed print semantics");
            }
        }
    auto d = face();
    d.layers[0].planes[0].common.opacity_mode = 4;
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 127, 255),
          "exact Face child4 retains color rather than luma projection");
    d = face(true);
    d.layers[0].planes[1].common.flags[1] = 0;
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 127, 127),
          "hidden valid Face is excluded only after full admission");
    d = mixed();
    d.layers[0].common.x = 2;
    d.layers[0].common.y = -1;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    check(print(d).pixel(18, 7) == Pixel::rgba8(127, 64, 192),
          "outer raw owner XY moves resolved cache once and ignores typed owner position");
    d = mixed();
    d.layers[0].common.x = -16;
    d.layers[0].common.y = -8;
    check(print(d).pixel(0, 0) == Pixel::rgba8(127, 64, 192), "negative origin clips the already resolved mixed cache");
    d = mixed();
    d.layers[0].common.width = 17;
    d.layers[0].common.height = 9;
    for (auto& p : d.layers[0].planes) {
        p.common.width = 17;
        p.common.height = 9;
        p.common.depth = 32;
        p.common.resolution = 144;
    }
    check(print(d).pixel(16, 8) == Pixel::rgba8(127, 64, 192) && print(d).pixel(17, 8) == Pixel::rgba8(255, 255, 255),
          "owner cache dimensions clip before outer transfer");
}
void stack_and_materials() {
    for (int mode : {1, 2, 4}) {
        auto d = mixed();
        d.layers[0].common.opacity_mode = mode;
        d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 255, 0)));
        check(print(d).pixel(16, 8) == (mode == 2 ? Pixel::rgba8(83, 0, 170) : Pixel::rgba8(63, 64, 128)),
              "Paint modes keep reverse lower-owner traversal while owner2 seals cache");
    }
    auto d = face();
    d.layers[0].runtime_vector_cache_present = false;
    d.layers[0].common.opacity_mode = 2;
    d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 255, 0)));
    check(print(d).pixel(16, 16) == Pixel::rgba8(0, 255, 0), "null Paint owner cache skips opaque transfer");
    d = face(true);
    d.layers.push_back(inverse(d.base));
    check(print(d).pixel(16, 16) == Pixel::rgba8(193, 255, 128),
          "Adjust maps resolved Face cache once before complement transfer");
    d.layers[0].common.opacity_mode = 2;
    check(print(d).pixel(16, 16) == Pixel::rgba8(172, 255, 85),
          "opaque Paint consumes Adjust after resolving the LC/Face cache");
    d.layers[0].runtime_vector_cache_present = false;
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
          "null Paint cache skips opaque LUT transfer after graph admission");
    d.layers[0].runtime_vector_cache_present = true;
    AdjustParameters identity;
    identity.kind = FilterKind::Contrast;
    identity.settings = ContrastSettings{};
    d.layers[1].planes[0].specific = encode_adjust_parameters(identity);
    d.layers[0].common.opacity_mode = 1;
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 64, 192),
          "valid nonnull identity tables retain nonopaque Paint pixels");
    d.layers[0].common.opacity_mode = 2;
    check(print(d).pixel(16, 16) == Pixel::rgba8(83, 0, 170), "opaque Paint also consumes nonnull identity tables");
    for (unsigned material : {2u, 4u})
        for (bool lines : {false, true}) {
            d = lines
                    ? mixed()
                    : decode_cel(vector_paint_fixture(32, 0x21200000, 0, 0, material,
                                                      material == 2 ? vector_gradient_leaf() : vector_texture_leaf(),
                                                      material == 2 ? vector_material_nodes() : std::vector<Bytes>{}));
            if (lines) {
                auto& l = d.layers[0];
                auto a = decode_vector_paint_archive(l);
                a.faces[0].value = {0, material, 0, 0};
                Writer refs;
                vector_refs(refs, {0});
                vector_refs(refs, material == 2 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
                vector_refs(refs, material == 4 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
                l.planes[0].specific = refs.data;
                if (material == 2) {
                    a.gradnodes.clear();
                    int id{};
                    for (auto node : vector_material_nodes())
                        a.gradnodes.push_back({id++, node, {}});
                    a.face_high_water[3] = 1;
                    a.gradations = {{0, vector_gradient_leaf(), {}}};
                    a.face_high_water[4] = 0;
                } else {
                    a.textures = {{0, vector_texture_leaf(), {}}};
                    a.face_high_water[5] = 0;
                }
                l.specific = encode_vector_paint_archive(a);
            }
            check(print(d).pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "Face-only and mixed print retain actual gradient and embedded Texture samplers");
        }
    d = face();
    for (auto& p : d.layers[0].planes) {
        p.common.width = p.common.height = p.common.depth = 0;
        p.common.resolution = 2304;
        p.common.position = {Length{0, -1, 0}, Length{0, -1, 0}};
    }
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 127, 255),
          "native zero carrier tuple admits nonempty Face without metadata normalization");
}
void fresh_blocks() {
    for (auto family : {0x21200000u, 0x20800000u})
        for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
            auto d = make_document(size[0], size[1]);
            auto& l = d.layers[0];
            l.family = family;
            l.common.opacity_mode = 2;
            l.planes.clear();
            l.current_plane = -1;
            VectorPaintArchive a;
            a.base.high_water.fill(-1);
            a.face_high_water.fill(-1);
            l.specific = encode_vector_paint_archive(a);
            d.layers.push_back(inverse(d.base));
            const auto wire = encode_cel(d);
            const auto pixels = print(d);
            check(pixels.pixel(0, 0) == Pixel::rgba8(0, 0, 0) &&
                      pixels.pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0),
                  "empty fresh Paint blocks use present white A0 arithmetic, not absent1 or black A0");
            check(encode_cel(d) == wire, "fresh Paint block generation preserves empty source collections and bytes");
            for (bool dga : {false, true}) {
                d.dga = dga;
                check(print(decode_cel(encode_cel(d))).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0),
                      "empty fresh Paint CEL/DGA reload retains edge-block LUT output");
            }
        }
    auto d = face();
    d.base = make_document(520, 300).base;
    d.layers[0].common.width = 520;
    d.layers[0].common.height = 300;
    d.layers[0].common.opacity_mode = 2;
    d.layers.push_back(inverse(d.base));
    const auto out = print(d);
    check(out.pixel(16, 16) == Pixel::rgba8(255, 255, 0) && out.pixel(0, 0) == Pixel::rgba8(0, 0, 0) &&
              out.pixel(519, 299) == Pixel::rgba8(0, 0, 0),
          "fresh AA2 ink, same-tile A0 and distant blank edge blocks retain independent native RGB");
    d.layers.pop_back();
    d.layers.insert(d.layers.begin(), background(Pixel::rgba8(0, 255, 0)));
    const auto white = print(d);
    check(white.pixel(0, 0) == Pixel::rgba8(255, 255, 255) && white.pixel(519, 299) == Pixel::rgba8(255, 255, 255),
          "opaque fresh white A0 seals colored lower owners with no LUT");
}
void failures() {
    auto d = mixed();
    const auto wire = encode_cel(d);
    std::stop_source stop;
    cancel_on_cache = &stop;
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
            "late Paint cache allocation cancellation never returns partial print");
    cancel_on_cache = nullptr;
    check(stop.stop_requested() && encode_cel(d) == wire, "cancelled mixed render retains source graph and bytes");
    d = face();
    d.layers[0].planes[0].common.flags[1] = 0;
    d.layers[0].planes[0].specific = {1, 2, 3};
    rejects([&] { print(d); }, "malformed hidden Face rejects complete print");
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { print(d); }, "null cache does not bypass malformed hidden Face admission");
    d = mixed();
    d.layers[0].planes[1].common.flags[1] = 0;
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.base.lines[0].value.half_width_bits = 0x7fc12345;
    d.layers[0].specific = encode_vector_paint_archive(a);
    rejects([&] { print(d); }, "hidden nonempty LC still needs complete numeric certification");
    d = face();
    d.layers[0].common.resolution = 0;
    rejects([&] { print(d); }, "zero Paint owner DPI remains invalid");
    d = face();
    d.layers[0].common.depth = 24;
    check(!render_cel_text_print_image(d), "Paint24 remains outside the cache print profile");
    d = face();
    d.layers[0].planes[0].family = 0x40000002;
    check(!render_cel_text_print_image(d), "Shape child is not reinterpreted as Face");
    d = face();
    d.layers[0].planes[0].common.opacity = 50;
    rejects([&] { print(d); }, "unsupported child metadata never silently drops Paint ink");
    d = face();
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    rejects([&] { print(d); }, "invalid raw Paint cache extent rejects before output");
    d = face();
    const auto l = d.layers[0];
    const auto one = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
    d.layers.assign(200, l);
    const auto many = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
    check(one && many && many->budget.bytes > one->budget.bytes && many->budget.work > one->budget.work,
          "repeated Paint owners accumulate both cache bytes and rendering work");
    d = face();
    vector_render_detail::StoredLineCacheCosts costs{12345, 678};
    const VectorRenderContext ctx{32, 24, 32, 144, 16, {}, std::nullopt, 2};
    check(vector_render_detail::paint_cache_for_print(d.layers[0], ctx, costs, {}).has_value() &&
              costs.storage > 12345 && costs.work > 678,
          "throwing print helper preserves preceding costs");
    rejects([&] { vector_render_detail::paint_cache_for_print(d.layers[0], ctx, costs, stop.get_token()); },
            "Paint preparation propagates stop before cache publication");
    for (auto invalid : {vector_render_detail::StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) + 1, 0},
                         vector_render_detail::StoredLineCacheCosts{0, UINT64_MAX}})
        rejects([&] { vector_render_detail::paint_cache_for_print(d.layers[0], ctx, invalid, {}); },
                "invalid preceding resources reject before budget subtraction");
    const auto increment = costs.work - 678;
    auto near = vector_render_detail::StoredLineCacheCosts{0, UINT64_MAX - increment * 3 / 4};
    bool repeated{};
    try {
        vector_render_detail::paint_cache_for_print(d.layers[0], ctx, near, {});
    } catch (const std::length_error& e) {
        repeated = std::string(e.what()).find("repeated") != std::string::npos;
    }
    check(repeated, "second preparation allowance rejects when the first cost plan alone still fits");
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
        stack_and_materials();
        fresh_blocks();
        failures();
        std::cout << checks << " CEL Paint print checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_cache = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
