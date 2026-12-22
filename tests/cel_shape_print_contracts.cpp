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
bool forbid_tiles{}, attempted_tile{};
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
    check(bool(p), "bounded Shape print graph admitted");
    return std::move(*p);
}
DocumentData shape() {
    auto d = decode_cel(vector_shape_render_fixture());
    auto a = decode_vector_shape_archive(d.layers[0]);
    a.paint.base.lines[0].value.color = red;
    a.paint.faces[0].value.color = blue;
    d.layers[0].specific = encode_vector_shape_archive(a);
    return d;
}
Bytes refs(std::initializer_list<int> commands, bool topology = true, bool line = true, bool face = true) {
    Writer t, b, l, p, out;
    vector_refs(t, topology ? std::initializer_list<int>{4, 5} : std::initializer_list<int>{});
    vector_refs(t, topology ? std::initializer_list<int>{1} : std::initializer_list<int>{});
    b.section(t.data);
    vector_refs(b, {});
    out.section(b.data);
    vector_refs(l, line ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    out.section(l.data);
    vector_refs(p, face ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    vector_refs(p, {});
    vector_refs(p, {});
    out.section(p.data);
    vector_refs(out, commands);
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
    auto l = make_document(32, 32).layers[0];
    l.planes[0].raster->set_pixel(16, 16, Pixel::rgba8(0, 255, 0));
    return l;
}
void literals() {
    for (int mode : {1, 2, 4, 5})
        for (int density : {0, 50, 100}) {
            auto d = shape();
            auto& l = d.layers[0];
            l.common.opacity_mode = mode;
            l.common.opacity = density;
            l.common.flags[1] = 0;
            l.runtime_vector_cache_extent = {4, 5, 6, 7};
            const auto wire = encode_cel(d);
            const auto out = print(d);
            const auto mixed = mode == 2        ? Pixel::rgba8(170, 0, 83)
                               : density == 100 ? Pixel::rgba8(192, 64, 127)
                               : density == 50  ? Pixel::rgba8(224, 160, 191)
                                                : Pixel::rgba8(255, 255, 255);
            const auto face = mode == 2        ? Pixel::rgba8(0, 0, 255)
                              : density == 100 ? Pixel::rgba8(127, 127, 255)
                              : density == 50  ? Pixel::rgba8(191, 191, 255)
                                               : Pixel::rgba8(255, 255, 255);
            check(out.pixel(16, 16) == mixed && out.pixel(16, 12) == face,
                  "Shape flushes Line then first Face separately before one owner density transfer");
            check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                  "Shape print preserves source bytes and runtime cache extent");
        }
    auto d = shape();
    auto a = decode_vector_shape_archive(d.layers[0]);
    a.shapes[0].value.region = -1;
    auto f = a.shapes[0];
    f.index = 65;
    f.value.line = -1;
    f.value.region = 0;
    a.shapes.push_back(f);
    a.high_water = 65;
    d.layers[0].specific = encode_vector_shape_archive(a);
    d.layers[0].planes[0].specific = refs({64, 65});
    check(print(d).pixel(16, 16) == Pixel::rgba8(192, 64, 127), "normal2 processes Shape commands forward");
    d.layers[0].planes[0].specific = refs({65, 64});
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 64, 192),
          "reversing saved Shape commands reverses front pigment");
    d.layers[0].planes[0].specific = refs({64});
    auto p = d.layers[0].planes[0];
    p.specific = refs({65}, false, false, false);
    d.layers[0].planes.push_back(p);
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 64, 192),
          "Shape children flush in reverse before one owner resolve");
    d.layers[0].planes[1].common.flags[1] = 0;
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 127, 127),
          "hidden Shape child skips ink after complete graph admission");
    d = shape();
    a = decode_vector_shape_archive(d.layers[0]);
    a.shapes[0].value.line = -17;
    a.paint.faces.push_back({1, {0, 1, 0xffff0000ffff0000ull, 0}, {}});
    a.paint.face_high_water[2] = 1;
    a.paint.regions[0].value.faces = {0, 1};
    d.layers[0].specific = encode_vector_shape_archive(a);
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 127, 255),
          "Shape borrows only first Region Face, not its following opaque green Face");
    d = shape();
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
    c.color = 0xffff0000ffff0000ull;
    check(print(d).pixel(16, 16) == Pixel::rgba8(192, 64, 127),
          "Shape cache ignores raster-only child metadata and Common color");
    d = shape();
    d.layers[0].common.x = 2;
    d.layers[0].common.y = -1;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    check(print(d).pixel(18, 15) == Pixel::rgba8(192, 64, 127), "raw owner XY moves complete Shape cache once");
    d.layers[0].common.x = -16;
    d.layers[0].common.y = -16;
    check(print(d).pixel(0, 0) == Pixel::rgba8(192, 64, 127), "negative Shape origin clips cache at page edge");
    d = shape();
    d.layers[0].common.width = 17;
    d.layers[0].common.height = 17;
    check(print(d).pixel(16, 16) == Pixel::rgba8(192, 64, 127) && print(d).pixel(17, 16) == Pixel::rgba8(255, 255, 255),
          "Shape owner bounds clip cache before outer transfer");
    for (bool dga : {false, true}) {
        d = shape();
        d.dga = dga;
        check(print(decode_cel(encode_cel(d))).pixel(16, 16) == Pixel::rgba8(192, 64, 127),
              "actual CEL/DGA reopen preserves Shape print pixels");
    }
}
void materials_and_companions() {
    auto d = decode_cel(vector_shape_gradation_fixture());
    check(print(d).pixel(16, 12) == Pixel::rgba8(123, 0, 131),
          "Shape AA2 gradient retains independent WORD interpolation and BYTE resolve literal");
    for (int depth : {1, 32, 64})
        for (bool compressed : {false, true}) {
            d = decode_cel(vector_shape_texture_fixture(32, depth, compressed));
            const auto wire = encode_cel(d);
            check(print(d).pixel(16, 12) == (depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                  "Shape samples real raw/compressed 1/32/64bit texture source");
            check(encode_cel(d) == wire, "Shape texture cache preparation retains encoded source");
        }
    for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
        d = shape();
        const bool pure = alias == 0x21110001u || alias == 0x21120001u;
        auto p = d.layers[0].planes[0];
        p.family = alias;
        Writer w;
        if (pure)
            vector_refs(w, {0});
        else {
            Writer top, lines;
            vector_refs(top, {4, 5});
            vector_refs(top, {1});
            vector_refs(lines, {0});
            w.section(top.data);
            w.section(lines.data);
        }
        p.specific = w.data;
        d.layers[0].planes[0].specific = refs({64}, pure, false, true);
        d.layers[0].planes.push_back(p);
        check(print(d).pixel(16, 16) == Pixel::rgba8(192, 64, 127),
              "Shape borrows companion LC without an ordinary Line draw pass");
        d.layers[0].planes[0].specific = refs({}, pure, false, true);
        check(print(d).pixel(16, 16) == Pixel::rgba8(255, 255, 255),
              "nonempty Line companion produces no independent Shape ink");
    }
    for (auto alias : {0x22100001u, 0x22100002u}) {
        d = decode_cel(vector_shape_texture_fixture(32, 32, true));
        auto p = d.layers[0].planes[0];
        p.family = alias;
        p.common.flags[1] = 0;
        Writer w;
        vector_refs(w, {});
        vector_refs(w, {});
        vector_refs(w, {0});
        p.specific = w.data;
        d.layers[0].planes[0].specific = refs({64});
        d.layers[0].planes.push_back(p);
        check(print(d).pixel(16, 12) == Pixel::rgba8(0, 255, 0),
              "Shape borrows hidden Paint companion texture ownership without a Face draw pass");
    }
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u}) {
        d = decode_cel(vector_shape_profile_fixture(32, kind));
        check(print(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0),
              "stored Shape endpoint profile reaches normal2 print cache");
        d = decode_cel(vector_shape_variable_profile_fixture(32, kind));
        check(print(d).pixel(16, 12) == Pixel::rgba8(0, 0, 255),
              "stored variable-width Shape retains first Face beneath Line");
    }
}
void gates_and_stack() {
    auto d = shape();
    auto a = decode_vector_shape_archive(d.layers[0]);
    a.paint.base.lines[0].value.archived_bounds = {99999, 99999, 100000, 100000};
    d.layers[0].specific = encode_vector_shape_archive(a);
    check(print(d).pixel(16, 12) == Pixel::rgba8(255, 255, 255),
          "missed Shape LC outer gate suppresses associated Face too");
    d = shape();
    a = decode_vector_shape_archive(d.layers[0]);
    a.paint.base.models[1].value.scalars[4] = 99999;
    a.paint.base.models[1].value.scalars[6] = 100000;
    d.layers[0].specific = encode_vector_shape_archive(a);
    check(print(d).pixel(16, 16) == Pixel::rgba8(127, 127, 255),
          "missed inner Line Model gate still allows first Face");
    for (int mode : {1, 2, 4}) {
        d = shape();
        d.layers[0].common.opacity_mode = mode;
        d.layers.insert(d.layers.begin(), background());
        check(print(d).pixel(16, 16) == (mode == 2 ? Pixel::rgba8(170, 0, 83) : Pixel::rgba8(128, 64, 63)),
              "normal and mode4 continue to lower General; opaque seals Shape cache");
    }
    d = shape();
    d.layers[0].common.opacity_mode = 2;
    d.layers[0].runtime_vector_cache_present = false;
    d.layers.insert(d.layers.begin(), background());
    check(print(d).pixel(16, 16) == Pixel::rgba8(0, 255, 0), "null Shape cache skips opaque transfer");
    d = shape();
    d.layers.push_back(inverse(d.base));
    check(print(d).pixel(16, 16) == Pixel::rgba8(128, 255, 193), "Adjust maps resolved Shape cache once");
    d.layers[0].common.opacity_mode = 2;
    const auto out = print(d);
    check(out.pixel(16, 16) == Pixel::rgba8(85, 255, 172) && out.pixel(0, 0) == Pixel::rgba8(0, 0, 0),
          "opaque Shape consumes mapped ink and present fresh white A0");
}
void failures_and_costs() {
    for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
        auto d = make_document(size[0], size[1]);
        auto& l = d.layers[0];
        l.family = 0x40002000;
        l.common.opacity_mode = 2;
        l.planes.clear();
        l.current_plane = -1;
        VectorShapeArchive a;
        a.paint.base.high_water.fill(-1);
        a.paint.face_high_water.fill(-1);
        l.specific = encode_vector_shape_archive(a);
        d.layers.push_back(inverse(d.base));
        check(print(d).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0),
              "empty fresh Shape edge blocks preserve white A0 before LUT");
        check(print(decode_cel(encode_cel(d))).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
              "empty Shape collection reopens with fresh cache semantics");
    }
    auto d = shape();
    const auto wire = encode_cel(d);
    std::stop_source stop;
    cancel_on_cache = &stop;
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
            "late Shape allocation cancellation publishes no partial image");
    cancel_on_cache = nullptr;
    check(stop.stop_requested() && encode_cel(d) == wire, "cancelled Shape rendering preserves source");
    d = shape();
    auto a = decode_vector_shape_archive(d.layers[0]);
    a.paint.regions[0].value.faces = {-17, 0};
    d.layers[0].specific = encode_vector_shape_archive(a);
    d.layers[0].planes[0].common.flags[1] = 0;
    rejects([&] { print(d); }, "hidden Shape first NULL Face rejects complete output");
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { print(d); }, "null Shape cache retains complete graph admission");
    d = shape();
    auto p = d.layers[0].planes[0];
    p.common.flags[1] = 0;
    d.layers[0].planes.push_back(p);
    rejects([&] { print(d); }, "hidden competing Shape ownership rejects complete output");
    d = shape();
    d.layers[0].common.depth = 24;
    check(!render_cel_text_print_image(d), "unsupported Shape depth retains its print certificate");
    d = shape();
    d.layers[0].common.resolution = 0;
    rejects([&] { print(d); }, "zero Shape owner DPI remains invalid");
    d = shape();
    d.layers[0].planes[0].family = 0x40000001;
    check(!render_cel_text_print_image(d), "Ruler commands are not reinterpreted as Shape input");
    d = shape();
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    rejects([&] { print(d); }, "unrepresentable raw Shape extent refuses output");
    d = shape();
    const auto l = d.layers[0];
    const auto one = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
    d.layers.assign(200, l);
    const auto many = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
    check(one && many && many->budget.bytes > one->budget.bytes && many->budget.work > one->budget.work,
          "repeated Shape owners accumulate both cache bytes and rendering work");
    using namespace vector_render_detail;
    const VectorRenderContext ctx{32, 32, 32, 144, 16, {}, std::nullopt, 2};
    const auto base = shape_output_costs({}, ctx, {}), seeded = shape_output_costs({}, ctx, {12345, 678});
    check(seeded.storage == base.storage + 12345 && seeded.work == base.work + 678,
          "empty Shape costs preserve additive seeds exactly");
    rejects([&] { shape_output_costs({}, ctx, {}, stop.get_token()); },
            "Shape cost preparation propagates cancellation");
    const auto g = decode_vector_shape_geometries(shape().layers[0]);
    const auto reservation = g.front().reserved_storage;
    const auto full = shape_output_costs(g, ctx, {}), full_seeded = shape_output_costs(g, ctx, {12345, 678});
    check(full_seeded.storage == full.storage + 12345 && full_seeded.work == full.work + 678 &&
              g.front().reserved_storage == reservation,
          "nonempty Shape costs borrow source without modifying reservations");
    rejects([&] { shape_output_costs({}, ctx, {std::uint64_t(PTRDIFF_MAX) + 1, 0}); },
            "invalid Shape storage seed rejects safely");
    rejects([&] { shape_output_costs(g, ctx, {0, UINT64_MAX}); }, "invalid Shape work seed rejects safely");
    const auto texture =
        decode_vector_shape_geometries(decode_cel(vector_shape_texture_fixture(32, 32, true)).layers[0]);
    for (auto seeds :
         {StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - 1, 0}, StoredLineCacheCosts{0, UINT64_MAX - 1}}) {
        forbid_tiles = true;
        attempted_tile = false;
        bool failed{};
        try {
            (void)shape_output_costs(texture, ctx, seeds);
        } catch (const std::length_error&) {
            failed = true;
        }
        forbid_tiles = false;
        check(failed && !attempted_tile,
              "preceding scene costs reject before texture decompression or private tile snapshot");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_cache) {
            auto* s = cancel_on_cache;
            cancel_on_cache = nullptr;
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
        materials_and_companions();
        gates_and_stack();
        failures_and_costs();
        std::cout << checks << " CEL Shape print checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_cache = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
