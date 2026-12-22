#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
long fail_after = -1;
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
DocumentData empty(int w = 64, int h = 32) {
    auto d = make_document(w, h);
    auto& l = d.layers[0];
    l.family = 0x20000200;
    VectorLineArchive a;
    a.high_water.fill(-1);
    l.specific = encode_vector_line_archive(a);
    l.planes.clear();
    Plane p;
    p.family = 0x21210001;
    Writer top, refs, b;
    vector_refs(top, {});
    vector_refs(top, {});
    vector_refs(refs, {});
    b.section(top.data);
    b.section(refs.data);
    p.specific = b.data;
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
    auto d = lines();
    check(source(d).pixel(16, 16) == Pixel::rgba8(83, 0, 170, 191),
          "Temp-only source needs no fonts and copies its normal1 LC cache without normalization");
    d.layers[0].common.flags[1] = 0;
    d.layers[0].specific = {0xff};
    check(source(d).pixel(16, 16) == Pixel{}, "hidden malformed Temp owner skips before decoding");
    d = lines();
    auto material = make_document(64, 32).layers[0];
    material.family = 0x11000800;
    material.planes[0].family = 0x11110001;
    d.layers.push_back(material);
    d.layers[0].specific = {0xff};
    for (auto mode : {LightTableSourceMode::OnlyLine, LightTableSourceMode::OnlyPaint})
        check(source(d, mode).pixel(16, 16) == Pixel{},
              "material Only filters exclude malformed Temp before graph/font work");
}
void cache_literals() {
    auto d = lines();
    const auto wire = encode_cel(d);
    d.layers[0].runtime_vector_cache_extent = {4, 5, 6, 7};
    const auto cache = source(d);
    check(cache.pixel(16, 16) == Pixel::rgba8(83, 0, 170, 191),
          "Temp normal1 reverses LC and uses their color/alpha without Common mask normalization");
    check(source(d, LightTableSourceMode::OnlyLine).same_pixels(cache) &&
              source(d, LightTableSourceMode::OnlyPaint).same_pixels(cache),
          "Only requests without a material owner retain All Temp sources");
    check(encode_cel(d) == wire && d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
          "Temp source preserves native bytes and runtime cache extent");
    d = lines(true);
    check(source(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0, 128),
          "normal1 alpha0 LC does not erase the other LC as Motion AA2 does");
    using namespace vector_render_detail;
    const auto g = decode_stored_line_planes(d.layers[0]);
    const VectorRenderContext aa{64, 32, 32, 144, 16, {}, std::nullopt, 2};
    check(!render_stored_line_output(g, aa, StoredLineOutputSampling::AA2).pixel(16, 16).a,
          "independent actual AA2 control erases the same saved sequence");
    d = lines(false, true);
    check(source(d).pixel(16, 16) == Pixel::rgba8(84, 0, 170, 191),
          "two saved children disable source copy and whole source straightens once");
    std::swap(d.layers[0].planes[0], d.layers[0].planes[1]);
    check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 84, 191),
          "reverse child traversal retains independent Temp pigment order");
    d = lines();
    d.layers[0].common.x = 2;
    d.layers[0].common.y = -1;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    d.layers[0].common.flags[4] = 1;
    d.layers[0].common.color = 0xffff0000ffff0000ull;
    auto& c = d.layers[0].planes[0].common;
    c.width = 1;
    c.height = 2;
    c.depth = 64;
    c.resolution = 288;
    c.x = -999;
    c.y = 999;
    c.opacity = 0;
    c.opacity_mode = 5;
    c.flags[4] = 1;
    check(source(d).pixel(18, 15) == Pixel::rgba8(83, 0, 170, 191),
          "raw owner XY applies once; fixed color, typed position and child raster fields do not select Temp cache");
    d.layers[0].common.x = -16;
    d.layers[0].common.y = -16;
    {
        const auto out = source(d);
        check(out.pixel(0, 1) == Pixel::rgba8(83, 0, 170, 191),
              "negative Temp redraw preserves translated LC below the clipped first row");
        check(out.pixel(0, 0) == Pixel::rgba8(49, 0, 201, 239),
              "target-edge normal1 emission differs from cropping a previously resolved owner cache");
    }
    d = lines();
    d.layers[0].common.width = 17;
    d.layers[0].common.height = 17;
    check(source(d).pixel(16, 16) == Pixel::rgba8(83, 0, 170, 191) &&
              source(d).pixel(32, 16) == Pixel::rgba8(83, 0, 170, 191),
          "target-sized Temp redraw ignores small owner extents while preserving in-page LC");
    d = lines(false, true);
    d.layers[0].planes[1].common.flags[1] = 0;
    check(source(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0, 128),
          "hidden saved child still counts but has no cache ink");
    for (bool dga : {false, true}) {
        d = lines();
        d.dga = dga;
        check(source(decode_cel(encode_cel(d))).pixel(16, 16) == Pixel::rgba8(83, 0, 170, 191),
              "actual CEL/DGA reopen preserves normal1 Temp source");
    }
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
        for (bool variable : {false, true})
            for (bool closed : {false, true}) {
                d = decode_cel(vector_stored_line_fixture(32, kind, variable, closed, true));
                check(source(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255),
                      "saved open/closed fixed/variable Temp profile reaches normal1 source");
                if (kind == 2 || kind == 4)
                    check(source(d).pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                          "saved endpoint extension reaches Temp normal1 source");
            }
    for (auto family : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
        d = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, 0x20000200, family));
        d.layers[0].planes[0].common.color = 0xffff0000ffff0000ull;
        check(source(d).pixel(5, 8) == Pixel::rgba8(0, 0, 255),
              "four actual Pure/Vert grammars use LC blue rather than Common green");
    }
}
void count_copy_adjust() {
    auto d = empty();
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
                      "empty visible Temp counts at root and causes Text source straight finish");
            }
    check(seen, "root count discriminator contains real platform glyph ink");
    std::swap(d.layers[0], d.layers[1]);
    check(source(d).same_pixels(normalized), "empty Temp preserves Text in both owner orders when copy is disabled");
    std::swap(d.layers[0], d.layers[1]);
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { source(d); },
            "native direct redraw has no null-carrier gate, so the bounded source refuses it safely");
    d.layers[0].common.flags[1] = 0;
    d.layers[0].specific = {0xff};
    check(source(d).same_pixels(baseline), "hidden Temp restores single-Text copy and skips its malformed source");
    PreviewOptions o;
    o.reference_source = true;
    o.reference_platform_text_fonts = true;
    d = empty();
    check(PreviewScene(d, nullptr, {}, o).reference_source_direct(),
          "sole Temp with one empty saved child selects copy");
    d.layers.push_back(inverse(d.base));
    check(source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
          "empty fresh Temp A0 samples consume copy and one Adjust lookup");
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { source(d); }, "absent Temp carrier is rejected rather than treated as a print-cache no-op");
    d.layers[0].runtime_vector_cache_present = true;
    d.layers[0].planes.clear();
    d.layers[0].current_plane = -1;
    check(!PreviewScene(d, nullptr, {}, o).reference_source_direct() && source(d).pixel(0, 0) == Pixel{},
          "zero saved Temp children disable copy rather than simulating one empty child");
    d = lines();
    d.layers.push_back(inverse(d.base));
    check(source(d).pixel(16, 16) == Pixel::rgba8(172, 255, 85, 191),
          "Temp Adjust maps resolved cache once before typed copy");
    for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
        d = empty(size[0], size[1]);
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0, 0),
              "all logical blank/edge Temp blocks preserve fresh white A0 before mapped copy");
    }
}
void rows() {
    auto d = lines();
    const auto cache = source(d);
    LightTableRow row;
    row.id = 1;
    row.source = std::make_shared<const Raster>(cache);
    row.options.effective_opacity_percent = 50;
    check(LightTableScene(std::span(&row, 1)).render({0, 0, 64, 32}).pixel(16, 16) == PreviewPixel{191, 160, 224, 95},
          "row50 applies after Temp normal1/source copy without folding owner density");
    for (auto mode : {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
        for (bool see : {false, true}) {
            row.options = {50, see, mode, Pixel::rgba8(20, 100, 240)};
            const LightTableScene scene(std::span(&row, 1));
            const auto result = scene.render({0, 0, 64, 32});
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 64; ++x) {
                    const auto p = cache.pixel(x, y);
                    check(result.pixel(x, y) ==
                              preview_reference_behind({},
                                                       PreviewPixel{std::uint8_t(p.r / 257), std::uint8_t(p.g / 257),
                                                                    std::uint8_t(p.b / 257), std::uint8_t(p.a / 257)},
                                                       row.options),
                          "prepared Temp reaches actual row color/SeeThrough kernel");
                }
            const auto written = scene.render_rows(Raster(64, 32, 32, 144), {0, 0, 64, 32});
            const auto behind = light_table_cache_behind(Raster(64, 32, 32, 144), written, {0, 0, 64, 32});
            check(behind.pixel(16, 16) == Pixel::rgba8(result.pixel(16, 16).r, result.pixel(16, 16).g,
                                                       result.pixel(16, 16).b, result.pixel(16, 16).a),
                  "actual Temp row cache merges without a second alpha multiply");
        }
    auto snapshot = std::make_shared<Raster>(cache);
    row.source = snapshot;
    const LightTableScene scene(std::span(&row, 1));
    const auto before = scene.render({0, 0, 64, 32});
    snapshot->set_pixel(16, 16, Pixel::rgba8(0, 0, 0));
    check(scene.render({0, 0, 64, 32}).pixels() == before.pixels(), "Temp row retains immutable COW source snapshot");
}
void failures() {
    auto d = lines();
    const auto wire = encode_cel(d);
    std::stop_source stop;
    stop.request_stop();
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, stop.get_token());
        },
        "pre-cancelled Temp source publishes nothing");
    std::stop_source late;
    cancel_on_tile = &late;
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, late.get_token());
        },
        "late Temp cache allocation cancellation rejects private source");
    cancel_on_tile = nullptr;
    check(late.stop_requested() && encode_cel(d) == wire, "cancelled Temp preserves native bytes");
    fail_after = 0;
    bool failed{};
    try {
        (void)source(d);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    fail_after = -1;
    check(failed && encode_cel(d) == wire, "allocation failure preserves source");
    d = lines(false, true);
    d.layers[0].planes[1].common.flags[1] = 0;
    d.layers[0].planes[1].specific = {0xff};
    rejects([&] { source(d); }, "hidden malformed Temp child rejects full source");
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { source(d); }, "null Temp cache does not bypass hidden graph admission");
    for (int field : {0, 1, 2, 3, 4}) {
        d = lines();
        if (field == 0)
            d.layers[0].common.depth = 24;
        if (field == 1)
            d.layers[0].common.resolution = 0;
        if (field == 2)
            d.layers[0].common.opacity = -1;
        if (field == 3)
            d.layers[0].common.opacity_mode = 6;
        if (field == 4)
            d.layers[0].planes[0].family = 0x22100001;
        rejects([&] { source(d); }, "other Temp depth/DPI/density/mode or Face domains remain separate");
    }
    d = lines();
    d.base.lengths[0] = {INT32_MAX, 0, 144};
    d.base.lengths[1] = {INT32_MAX, 0, 144};
    rejects([&] { source(d); }, "Temp rejects unrepresentable target coordinates");
    d = lines();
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
                "Temp owners share additive preceding storage/work before output allocation");
    }
    o.resources = {};
    std::stop_source after;
    o.reference_stop = after.get_token();
    const PreviewScene prepared(d, nullptr, {}, o);
    after.request_stop();
    rejects([&] { prepared.render_layers({0, 0, 64, 32}); }, "prepared Temp retains stop through actual render");
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (cancel_on_tile && n == 262144) {
        auto* s = cancel_on_tile;
        cancel_on_tile = nullptr;
        s->request_stop();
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
        cache_literals();
        count_copy_adjust();
        rows();
        failures();
        std::cout << checks << " Temp LightTable CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        fail_after = -1;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
