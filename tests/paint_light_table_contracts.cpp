#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
long fail_after = -1;
bool forbid_tiles{}, attempted_tile{};
constexpr std::uint64_t red = 0x800000000000ffffull, blue = 0x8000ffff00000000ull;
void check(bool v, const char* why) {
    ++checks;
    if (!v)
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
Raster source(const DocumentData& d, LightTableSourceMode mode = LightTableSourceMode::All) {
    return prepare_light_table_source(d, mode, LightTableTextFonts::Platform);
}
DocumentData face(bool separate = false, unsigned family = 0x21200000) {
    auto d = decode_cel(vector_paint_fixture());
    auto& l = d.layers[0];
    l.family = family;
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
DocumentData mixed(unsigned family = 0x21200000, unsigned child = 0x21120001) {
    auto d = vector_paint_line_fixture(32, family, child);
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.faces[0].value.color = red;
    a.base.lines[0].value.color = blue;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData empty(unsigned family = 0x21200000, int w = 64, int h = 32) {
    auto d = make_document(w, h);
    auto& l = d.layers[0];
    l.family = family;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    l.specific = encode_vector_paint_archive(a);
    l.planes.clear();
    Plane p;
    p.family = 0x22100001;
    p.common = l.common;
    Writer q;
    vector_refs(q, {});
    vector_refs(q, {});
    vector_refs(q, {});
    p.specific = q.data;
    l.planes.push_back(p);
    l.current_plane = 0;
    return d;
}
Layer text(bool ink = true) {
    Layer l;
    l.family = 0x40000800;
    l.common.width = 64;
    l.common.height = 32;
    l.common.resolution = 72;
    l.common.opacity = 50;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = 144;
    TextParameters t;
    t.text = ink ? ascii("Hg") : Bytes{};
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {3, 3};
    t.text_color = 0x00332211;
    p.specific = encode_text_parameters(t);
    l.planes.push_back(p);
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
void lazy() {
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto d = face(false, family);
        check(
            source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191),
            "Paint/Select normal1 source needs no fonts and composes both saved Faces rather than AA2 overwrite or Shape first-Face");
        d.layers[0].common.flags[1] = 0;
        d.layers[0].specific = {0xff};
        check(source(d).pixel(16, 16) == Pixel{}, "hidden malformed Paint/Select owner skips before decode");
    }
}
void literals() {
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto d = face(false, family);
        const auto wire = encode_cel(d);
        d.layers[0].runtime_vector_cache_extent = {4, 5, 6, 7};
        check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191),
              "same-child Face order is forward under existing alpha in normal1");
        check(encode_cel(d) == wire && d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
              "reference redraw preserves archived pools and runtime cache extent");
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.faces[1].value.color = 0x0000ffff00000000ull;
        d.layers[0].specific = encode_vector_paint_archive(a);
        check(source(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0, 128),
              "later A0 Face does not erase prior normal1 pigment");
        d = face(true, family);
        check(source(d).pixel(16, 16) == Pixel::rgba8(84, 0, 170, 191),
              "reverse children then root noncopy straight finish preserve blue foreground");
        std::swap(d.layers[0].planes[0], d.layers[0].planes[1]);
        check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 84, 191),
              "reversed child order changes foreground independently of saved Face order");
        d.layers[0].planes[1].common.flags[1] = 0;
        check(source(d).pixel(16, 16) == Pixel::rgba8(0, 0, 255, 128),
              "hidden Face child has no ink after complete admission");
        for (auto alias : {0x22100001u, 0x22100002u}) {
            d = face(false, family);
            d.layers[0].planes[0].family = alias;
            check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191),
                  "both Face aliases use the normal1 all-Face source");
        }
        for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            d = mixed(family, alias);
            check(source(d).pixel(16, 8) == Pixel::rgba8(84, 0, 170, 191),
                  "all four LC aliases share direct normal1 composition with Face rather than Common color");
            for (bool dga : {false, true}) {
                d.dga = dga;
                check(source(decode_cel(encode_cel(d))).pixel(16, 8) == Pixel::rgba8(84, 0, 170, 191),
                      "actual mixed CEL/DGA reload retains reference Line/Face semantics");
            }
        }
        d = mixed(family);
        d.layers[0].common.width = 1;
        d.layers[0].common.height = 1;
        for (auto& p : d.layers[0].planes) {
            p.common.width = 1;
            p.common.height = 1;
        }
        check(source(d).pixel(16, 8) == Pixel::rgba8(84, 0, 170, 191),
              "Paint reference target dimensions retain in-page geometry outside small owner");
        d.layers[0].common.x = 2;
        d.layers[0].common.y = -1;
        d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
        check(source(d).pixel(18, 7) == Pixel::rgba8(84, 0, 170, 191),
              "Paint raw owner XY enters geometry once and transfer remains XY0");
        d.layers[0].common.x = -16;
        d.layers[0].common.y = -7;
        check(source(d).pixel(0, 1) == Pixel::rgba8(84, 0, 170, 191),
              "negative Paint geometry redraw clips at target coordinates");
        d = mixed(family);
        for (auto& p : d.layers[0].planes) {
            p.common.width = 1;
            p.common.height = 2;
            p.common.depth = 8;
            p.common.resolution = 288;
            p.common.x = 999;
            p.common.y = -999;
            p.common.opacity = 0;
            p.common.opacity_mode = 5;
            p.common.color = 0xffff0000ffff0000ull;
            p.common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
        }
        check(source(d).pixel(16, 8) == Pixel::rgba8(84, 0, 170, 191),
              "direct Paint redraw reads child visibility but ignores raster-only Common fields and color");
        d = face(false, family);
        for (auto& p : d.layers[0].planes) {
            p.common.width = p.common.height = p.common.depth = 0;
            p.common.resolution = 2304;
            p.common.position = {Length{0, -1, 0}, Length{0, -1, 0}};
        }
        check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191),
              "native zero vector carrier tuple stays admitted without rewriting archive metadata");
    }
}
void materials_and_filters() {
    for (auto family : {0x21200000u, 0x20800000u})
        for (unsigned material : {2u, 4u})
            for (bool has_lines : {false, true}) {
                auto d = has_lines ? mixed(family)
                                   : decode_cel(vector_paint_fixture(
                                         32, family, 0, 0, material,
                                         material == 2 ? vector_gradient_leaf() : vector_texture_leaf(),
                                         material == 2 ? vector_material_nodes() : std::vector<Bytes>{}));
                if (has_lines) {
                    auto& l = d.layers[0];
                    auto a = decode_vector_paint_archive(l);
                    a.faces[0].value = {0, material, 0, 0};
                    Writer q;
                    vector_refs(q, {0});
                    vector_refs(q, material == 2 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
                    vector_refs(q, material == 4 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
                    l.planes[0].specific = q.data;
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
                const auto wire = encode_cel(d);
                check(source(d).pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                      "real gradient/embedded Texture reaches both Face-only and mixed normal1 source");
                check(encode_cel(d) == wire, "deferred material preparation preserves saved source");
            }
    auto d = mixed(0x21200000, 0x21110001);
    check(source(d, LightTableSourceMode::OnlyLine).pixel(16, 8) == Pixel::rgba8(0, 0, 255, 128) &&
              source(d, LightTableSourceMode::OnlyPaint).pixel(16, 8) == Pixel::rgba8(255, 0, 0, 128),
          "material Only filters select the actual LC/Face source and its own root-copy flag");
    d.layers[0].common.opacity = 0;
    check(source(d).pixel(16, 8) == Pixel::rgba8(84, 0, 170, 191),
          "material owner density is forced100 before reference admission");
    d = mixed();
    check(source(d, LightTableSourceMode::OnlyLine).pixel(16, 8) == Pixel{},
          "OnlyLine keeps its native family-bit filter and excludes the second Pure alias");
    d = mixed(0x20800000);
    check(source(d, LightTableSourceMode::OnlyLine).same_pixels(source(d)) &&
              source(d, LightTableSourceMode::OnlyPaint).same_pixels(source(d)),
          "Only requests without a material owner retain All Select source");
}
void text_copy_adjust() {
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto d = empty(family);
        d.layers.push_back(text());
        auto only = d;
        only.layers.erase(only.layers.begin());
        const auto baseline = source(only), normalized = source(d);
        bool seen{};
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x)
                if (baseline.pixel(x, y).a) {
                    seen = true;
                    check(baseline.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127) &&
                              normalized.pixel(x, y) == Pixel::rgba8(18, 34, 52, 127),
                          "empty visible Paint/Select counts at root and changes real Text source finish");
                }
        check(seen, "count test has actual platform glyph ink");
        d.layers[0].common.flags[1] = 0;
        d.layers[0].specific = {0xff};
        check(source(d).same_pixels(baseline), "hidden Paint owner no longer counts and skips invalid archive");
        d = empty(family);
        PreviewOptions o;
        o.reference_source = true;
        o.reference_platform_text_fonts = true;
        check(PreviewScene(d, nullptr, {}, o).reference_source_direct(),
              "sole Paint/Select one empty child selects copy");
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
              "fresh blank Paint source A0 retains mapped RGB under typed copy");
        d.layers[0].planes.clear();
        d.layers[0].current_plane = -1;
        check(!PreviewScene(d, nullptr, {}, o).reference_source_direct() && source(d).pixel(0, 0) == Pixel{},
              "zero Paint children disable copy rather than pretending one empty child");
        d = face(false, family);
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(16, 16) == Pixel::rgba8(85, 255, 172, 191),
              "Paint Adjust maps resolved normal1 source once before copy");
        for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
            d = empty(family, size[0], size[1]);
            d.layers.push_back(inverse(d.base));
            check(source(d).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0, 0),
                  "all logical blank/edge temporary blocks retain fresh white A0 before copy");
        }
    }
}
void rows() {
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto d = face(false, family);
        const auto cache = source(d);
        LightTableRow row;
        row.id = 1;
        row.source = std::make_shared<const Raster>(cache);
        row.options.effective_opacity_percent = 50;
        check(LightTableScene(std::span(&row, 1)).render({0, 0, 32, 24}).pixel(16, 16) ==
                  PreviewPixel{224, 160, 191, 95},
              "row50 follows Paint normal1 resolve/source copy independently");
        for (auto mode : {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
            for (bool see : {false, true}) {
                row.options = {50, see, mode, Pixel::rgba8(20, 100, 240)};
                const LightTableScene scene(std::span(&row, 1));
                const auto result = scene.render({0, 0, 32, 24});
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x) {
                        const auto p = cache.pixel(x, y);
                        check(result.pixel(x, y) == preview_reference_behind(
                                                        {},
                                                        PreviewPixel{std::uint8_t(p.r / 257), std::uint8_t(p.g / 257),
                                                                     std::uint8_t(p.b / 257), std::uint8_t(p.a / 257)},
                                                        row.options),
                              "prepared Paint source reaches actual row color/SeeThrough kernel");
                    }
                const auto written = scene.render_rows(Raster(32, 24, 32, 144), {0, 0, 32, 24});
                check(light_table_cache_behind(Raster(32, 24, 32, 144), written, {0, 0, 32, 24}).pixel(16, 16) ==
                          Pixel::rgba8(result.pixel(16, 16).r, result.pixel(16, 16).g, result.pixel(16, 16).b,
                                       result.pixel(16, 16).a),
                      "actual Paint row cache composes without a second alpha multiply");
            }
        auto snapshot = std::make_shared<Raster>(cache);
        row.source = snapshot;
        const LightTableScene scene(std::span(&row, 1));
        const auto before = scene.render({0, 0, 32, 24});
        snapshot->set_pixel(16, 16, Pixel::rgba8(0, 0, 0));
        check(scene.render({0, 0, 32, 24}).pixels() == before.pixels(),
              "Paint reference retains immutable COW row snapshot");
    }
}
void failures() {
    auto d = mixed();
    const auto wire = encode_cel(d);
    std::stop_source stop;
    stop.request_stop();
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, stop.get_token());
        },
        "pre-cancelled Paint reference publishes nothing");
    std::stop_source late;
    cancel_on_tile = &late;
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, late.get_token());
        },
        "late Paint tile allocation cancellation refuses partial source");
    cancel_on_tile = nullptr;
    check(late.stop_requested() && encode_cel(d) == wire, "cancelled Paint source preserves native graph");
    fail_after = 0;
    bool failed{};
    try {
        (void)source(d);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    fail_after = -1;
    check(failed && encode_cel(d) == wire, "allocation failure leaves source intact");
    for (bool lines : {false, true}) {
        d = lines ? mixed() : face();
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].planes[0].specific = {0xff};
        rejects([&] { source(d); }, "hidden malformed Paint Face rejects complete source");
        d.layers[0].runtime_vector_cache_present = false;
        rejects([&] { source(d); }, "absent carrier cannot bypass hidden graph admission");
    }
    d = face();
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { source(d); }, "native unguarded Paint carrier absence rejects safely");
    for (int field : {0, 1, 2, 3, 4}) {
        d = mixed();
        if (field == 0)
            d.layers[0].common.depth = 24;
        if (field == 1)
            d.layers[0].common.resolution = 0;
        if (field == 2)
            d.layers[0].common.opacity_mode = 6;
        if (field == 3)
            d.layers[0].planes[0].raster = Raster(1, 1, 32, 144);
        if (field == 4)
            d.layers[0].planes[0].family = 0x40000002;
        rejects([&] { source(d); }, "other Paint depth/DPI/mode or child profiles remain separate");
    }
    d = mixed(0x20800000);
    d.layers[0].common.opacity = -1;
    rejects([&] { source(d); }, "nonmaterial Select owner invalid density rejects");
    for (bool has_lines : {false, true}) {
        d = has_lines ? mixed() : face();
        PreviewOptions o;
        o.reference_source = true;
        o.reference_platform_text_fonts = true;
        std::array<std::uint64_t, 2> charge{};
        PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1}, charge);
        auto two = d;
        two.layers.push_back(d.layers[0]);
        for (bool storage : {false, true}) {
            o.resources = storage ? std::array<std::uint64_t, 2>{std::uint64_t(PTRDIFF_MAX) - charge[0] - 1, 0}
                                  : std::array<std::uint64_t, 2>{0, UINT64_MAX - charge[1] - 1};
            PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
            rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
                    "Face-only/mixed sources share additive preceding storage/work");
        }
    }
    d = decode_cel(vector_paint_fixture(32, 0x21200000, 0, 0, 4, vector_texture_leaf()));
    const VectorRenderContext ctx{32, 24, 32, 144, 16, {}, std::nullopt, 1};
    for (auto seeds : {vector_render_detail::StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - 1, 0},
                       vector_render_detail::StoredLineCacheCosts{0, UINT64_MAX - 1}}) {
        forbid_tiles = true;
        attempted_tile = false;
        bool limited{};
        try {
            vector_render_detail::paint_reference_redraw(d.layers[0], ctx, seeds, {});
        } catch (const std::length_error&) {
            limited = true;
        }
        forbid_tiles = false;
        check(limited && !attempted_tile, "Face-only Texture shared budget closes before decompression/snapshot");
    }
    std::stop_source texture;
    cancel_on_tile = &texture;
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                       texture.get_token());
        },
        "late Face-only Texture preparation cancellation publishes nothing");
    cancel_on_tile = nullptr;
    check(texture.stop_requested(), "Texture cancellation fired in preparation");
    {
        const VectorRenderContext words{32, 24, 64, 144, 16, {}, std::nullopt, 1};
        rejects([&] { vector_render_detail::render_stored_paint_planes({}, words); },
                "normal1 WORD target remains outside the new byte reference executor");
    }
    d = face();
    PreviewOptions o;
    o.reference_source = true;
    o.reference_platform_text_fonts = true;
    std::stop_source after;
    o.reference_stop = after.get_token();
    const PreviewScene prepared(d, nullptr, {}, o);
    after.request_stop();
    rejects([&] { prepared.render_layers({0, 0, 32, 24}); }, "Paint source retains cancellation into render");
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_tile) {
            auto* s = cancel_on_tile;
            cancel_on_tile = nullptr;
            s->request_stop();
        }
    }
}
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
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
        lazy();
        TextFontBackend fonts;
        literals();
        materials_and_filters();
        text_copy_adjust();
        rows();
        failures();
        std::cout << checks << " Paint LightTable CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        fail_after = -1;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
