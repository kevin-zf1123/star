#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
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
Raster source(const DocumentData& d, LightTableVectorQuality q = LightTableVectorQuality::AA2) {
    return prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, q, {});
}
DocumentData lines(bool zero = false, bool separate = false) {
    auto d = make_document(64, 32);
    auto& l = d.layers[0];
    l.family = 0x20000200;
    l.planes.clear();
    VectorLineArchive a;
    a.high_water.fill(-1);
    for (int i = 0; i < 2; ++i) {
        a.vertices.push_back({2 * i, {128, 256, {i}}, {}});
        a.vertices.push_back({2 * i + 1, {768, 256, {i}}, {}});
        a.subcurves.push_back({i, {2 * i, 2 * i + 1, 128, 256, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = i;
        m.subcurves = {i};
        m.targets = m.crosspoints = {-1, -1};
        m.scalars = {128, 256, 769, 257, 64, 192, 833, 321};
        a.models.push_back({i, m, {}});
        VectorLine line;
        line.members = {{i, 1}};
        line.half_width_bits = std::bit_cast<std::uint32_t>(48.0f);
        line.color = i ? (zero ? 0x0000ffff00000000ull : 0x8000ffff00000000ull) : 0x800000000000ffffull;
        line.archived_bounds = {64, 192, 833, 321};
        a.lines.push_back({i, line, {}});
    }
    for (int i = 0; i < (separate ? 2 : 1); ++i) {
        Plane p;
        p.family = i ? 0x21220001 : 0x21210001;
        p.common = l.common;
        p.common.color = 0xffff0000ffff0000ull;
        Writer top, refs, bundle;
        if (separate) {
            if (i) {
                vector_refs(top, {2, 3});
                vector_refs(top, {1});
                vector_refs(refs, {1});
            } else {
                vector_refs(top, {0, 1});
                vector_refs(top, {0});
                vector_refs(refs, {0});
            }
        } else {
            vector_refs(top, {0, 1, 2, 3});
            vector_refs(top, {0, 1});
            vector_refs(refs, {0, 1});
        }
        bundle.section(top.data);
        bundle.section(refs.data);
        p.specific = bundle.data;
        l.planes.push_back(std::move(p));
    }
    a.high_water = {3, -1, 1, 1, -1, 1};
    l.specific = encode_vector_line_archive(a);
    return d;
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
    for (auto family : {0x20000200u, 0x22100000u, 0x24400000u}) {
        auto d = lines();
        d.layers[0].family = family;
        check(source(d).pixel(16, 16) == Pixel::rgba8(0, 0, 255, 128) &&
                  source(d, LightTableVectorQuality::Normal1).pixel(16, 16) == Pixel::rgba8(83, 0, 170, 191),
              "AA2 traverses LC forward with same-child overwrite, independently of reverse normal1 LC");
        d = lines(true);
        d.layers[0].family = family;
        check(source(d).pixel(16, 16) == Pixel{} &&
                  source(d, LightTableVectorQuality::Normal1).pixel(16, 16) == Pixel::rgba8(255, 0, 0, 128),
              "AA2 full A0 LC clears earlier same-child ink while normal1 preserves it");
    }
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto d = face(false, family);
        check(source(d).pixel(16, 16) == Pixel::rgba8(0, 0, 255, 128) &&
                  source(d, LightTableVectorQuality::Normal1).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191),
              "AA2 Face-only source overwrites same-child scratch unlike normal1 direct composition");
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.faces[1].value.color = 0x0000ffff00000000ull;
        d.layers[0].specific = encode_vector_paint_archive(a);
        check(source(d).pixel(16, 16) == Pixel{} &&
                  source(d, LightTableVectorQuality::Normal1).pixel(16, 16) == Pixel::rgba8(255, 0, 0, 128),
              "AA2 A0 Face overwrites same-child sample while normal1 keeps previous pigment");
    }
}
void compatibility() {
    auto d = lines();
    check(prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform)
              .same_pixels(source(d, LightTableVectorQuality::Normal1)),
          "old platform overload retains normal1 pixels");
    check(prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, {})
              .same_pixels(source(d, LightTableVectorQuality::Normal1)),
          "old fourth-argument empty stop token remains unambiguous and keeps normal1 behavior");
    std::stop_source stop;
    check(prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, stop.get_token())
              .same_pixels(source(d, LightTableVectorQuality::Normal1)),
          "old typed stop overload remains unchanged");
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::None,
                                       LightTableVectorQuality::AA2, {});
        },
        "AA2 requires the explicit platform reference profile");
    rejects([&] { source(d, LightTableVectorQuality(99)); }, "invalid source quality rejects");
    PreviewOptions o;
    o.reference_vector_aa2 = true;
    rejects([&] { PreviewScene scene(d, nullptr, {}, o); },
            "ordinary preview does not silently accept a reference-quality toggle");
    o.reference_source = true;
    rejects([&] { PreviewScene scene(d, nullptr, {}, o); }, "None reference does not silently enable AA2");
    o.reference_platform_text_fonts = true;
    o.motion_check = true;
    rejects([&] { PreviewScene scene(d, nullptr, {}, o); }, "Motion keeps its independent AA2 request");
    o.motion_check = false;
    o.plane_mode = true;
    rejects([&] { PreviewScene scene(d, nullptr, {}, o); }, "plane view cannot consume LightTable vector quality");
    for (auto wire : {vector_ruler_render_fixture(), vector_shape_render_fixture()}) {
        d = decode_cel(wire);
        check(source(d).same_pixels(source(d, LightTableVectorQuality::Normal1)),
              "Ruler/Shape use their separate stored cache producer in either direct-vector quality");
    }
    d = make_document(64, 32);
    d.layers[0].planes[0].raster->set_pixel(16, 16, Pixel::rgba8(17, 93, 201, 128));
    d.layers.push_back(text());
    check(source(d).same_pixels(source(d, LightTableVectorQuality::Normal1)),
          "quality changes neither General nor actual ordinary Text placement/density/finish");
}
void target_materials() {
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto d = face(false, family);
        d.layers[0].common.width = d.layers[0].common.height = 1;
        for (auto& p : d.layers[0].planes) {
            p.common.width = 1;
            p.common.height = 2;
            p.common.depth = 8;
            p.common.resolution = 288;
            p.common.x = 999;
            p.common.y = -999;
            p.common.opacity = 0;
            p.common.opacity_mode = 5;
        }
        check(source(d).pixel(16, 16) == Pixel::rgba8(0, 0, 255, 128),
              "AA2 source remains document-sized and ignores child raster-only metadata");
        d.layers[0].common.x = 2;
        d.layers[0].common.y = -1;
        check(source(d).pixel(18, 15) == Pixel::rgba8(0, 0, 255, 128), "AA2 raw owner XY enters geometry exactly once");
        d = face(true, family);
        check(source(d).pixel(16, 16) == Pixel::rgba8(84, 0, 170, 191),
              "AA2 composes separate saved children then whole-source straightens once");
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(16, 16) == Pixel::rgba8(172, 255, 85, 191),
              "AA2 maps the fully resolved cache once before source finish");
        for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            d = mixed(family, alias);
            check(source(d).pixel(16, 8) == Pixel::rgba8(84, 0, 170, 191),
                  "AA2 includes all actual Pure/Vert LC grammars with Face materials");
        }
        for (int depth : {1, 32, 64})
            for (bool compressed : {false, true}) {
                d = decode_cel(vector_paint_fixture(32, family, 0, 0, 4, vector_shape_texture_leaf(depth, compressed)));
                const auto wire = encode_cel(d);
                check(source(d).pixel(16, 12) == (depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                      "Face-only AA2 source samples real raw/compressed1/32/64-bit Texture through deferred recipe");
                check(encode_cel(d) == wire, "quality rendering preserves encoded Texture and source bytes");
            }
        d = decode_cel(vector_paint_fixture(32, family, 0, 0, 2, vector_gradient_leaf(), vector_material_nodes()));
        check(source(d).pixel(16, 12) == Pixel::rgba8(0, 0, 255),
              "Face-only AA2 retains raw8 gradient queries through the joint program");
        d = empty(family, 257, 257);
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(256, 256) == Pixel::rgba8(0, 0, 0, 0),
              "AA2 empty edge blocks retain fresh white A0 before root-copy/Adjust");
        for (bool dga : {false, true}) {
            d = face(false, family);
            d.dga = dga;
            check(source(decode_cel(encode_cel(d))).pixel(16, 16) == Pixel::rgba8(0, 0, 255, 128),
                  "actual CEL/DGA reload preserves explicit AA2 source semantics");
        }
    }
}
void rows() {
    auto d = face();
    auto cache = source(d);
    LightTableRow row;
    row.id = 1;
    row.source = std::make_shared<const Raster>(cache);
    row.options.effective_opacity_percent = 50;
    check(LightTableScene(std::span(&row, 1)).render({0, 0, 32, 24}).pixel(16, 16) == PreviewPixel{191, 191, 255, 64},
          "row50 follows AA2 source resolve/copy without folding density");
    for (auto mode : {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
        for (bool see : {false, true}) {
            row.options = {50, see, mode, Pixel::rgba8(20, 100, 240)};
            const LightTableScene scene(std::span(&row, 1));
            const auto out = scene.render({0, 0, 32, 24});
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x) {
                    const auto p = cache.pixel(x, y);
                    check(out.pixel(x, y) ==
                              preview_reference_behind({},
                                                       PreviewPixel{std::uint8_t(p.r / 257), std::uint8_t(p.g / 257),
                                                                    std::uint8_t(p.b / 257), std::uint8_t(p.a / 257)},
                                                       row.options),
                          "AA2 source reaches actual row color/SeeThrough kernel");
                }
            const auto rows = scene.render_rows(Raster(32, 24, 32, 144), {0, 0, 32, 24});
            check(light_table_cache_behind(Raster(32, 24, 32, 144), rows, {0, 0, 32, 24}).pixel(16, 16) ==
                      Pixel::rgba8(out.pixel(16, 16).r, out.pixel(16, 16).g, out.pixel(16, 16).b, out.pixel(16, 16).a),
                  "AA2 row cache composes without second alpha multiplication");
        }
    auto snapshot = std::make_shared<Raster>(cache);
    row.source = snapshot;
    const LightTableScene scene(std::span(&row, 1));
    const auto before = scene.render({0, 0, 32, 24});
    snapshot->set_pixel(16, 16, Pixel::rgba8(0, 0, 0));
    check(scene.render({0, 0, 32, 24}).pixels() == before.pixels(), "AA2 row retains immutable COW source snapshot");
}
void failures() {
    auto d = face();
    std::stop_source stop;
    stop.request_stop();
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                       LightTableVectorQuality::AA2, stop.get_token());
        },
        "AA2 pre-cancellation publishes no source");
    std::stop_source late;
    cancel_on_tile = &late;
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                       LightTableVectorQuality::AA2, late.get_token());
        },
        "AA2 late allocation cancellation publishes no partial source");
    cancel_on_tile = nullptr;
    check(late.stop_requested(), "late AA2 cancellation fired");
    for (auto sample : {lines(), face(), mixed()}) {
        PreviewOptions o;
        o.reference_source = true;
        o.reference_platform_text_fonts = true;
        o.reference_vector_aa2 = true;
        std::array<std::uint64_t, 2> charge{};
        PreviewScene(sample, nullptr, {}, o).render_layers({0, 0, 1, 1}, charge);
        auto two = sample;
        two.layers.push_back(sample.layers[0]);
        for (bool storage : {false, true}) {
            o.resources = storage ? std::array<std::uint64_t, 2>{std::uint64_t(PTRDIFF_MAX) - charge[0] - 1, 0}
                                  : std::array<std::uint64_t, 2>{0, UINT64_MAX - charge[1] - 1};
            PreviewScene(sample, nullptr, {}, o).render_layers({0, 0, 1, 1});
            rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
                    "AA2 Line/Face-only/mixed sources share preceding work and storage");
        }
        sample.layers[0].runtime_vector_cache_present = false;
        rejects([&] { source(sample); }, "AA2 direct redraw refuses absent native carrier safely");
    }
    d = decode_cel(vector_paint_fixture(32, 0x21200000, 0, 0, 4, vector_shape_texture_leaf(32, true)));
    const VectorRenderContext ctx{32, 24, 32, 144, 16, {}, std::nullopt, 2};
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
        check(limited && !attempted_tile, "Face-only AA2 Texture admission precedes decompression/snapshot");
    }
    PreviewOptions o;
    o.reference_source = true;
    o.reference_platform_text_fonts = true;
    o.reference_vector_aa2 = true;
    std::stop_source after;
    o.reference_stop = after.get_token();
    const PreviewScene prepared(d, nullptr, {}, o);
    after.request_stop();
    rejects([&] { prepared.render_layers({0, 0, 32, 24}); },
            "AA2 prepared source retains cancellation through rendering");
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
        compatibility();
        target_materials();
        rows();
        failures();
        std::cout << checks << " LightTable quality CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
