#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
long fail_after = -1;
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
DocumentData ruler() {
    auto d = decode_cel(vector_ruler_render_fixture());
    auto a = decode_vector_ruler_archive(d.layers[0]);
    a.base.lines[0].value.color = blue;
    d.layers[0].specific = encode_vector_ruler_archive(a);
    d.layers[0].planes[0].common.color = red;
    return d;
}
DocumentData empty() {
    auto d = make_document(64, 32);
    auto& l = d.layers[0];
    l.family = 0x40004000;
    l.planes.clear();
    l.current_plane = -1;
    VectorRulerArchive a;
    a.base.high_water.fill(-1);
    l.specific = encode_vector_ruler_archive(a);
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
Bytes refs(std::initializer_list<int> ids, bool owns = true) {
    Writer top, lines, bundle, out;
    vector_refs(top, owns ? std::initializer_list<int>{0, 1} : std::initializer_list<int>{});
    vector_refs(top, owns ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    bundle.section(top.data);
    vector_refs(lines, owns ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    bundle.section(lines.data);
    out.section(bundle.data);
    vector_refs(out, ids);
    return out.data;
}
void lazy() {
    auto d = ruler();
    auto out = source(d);
    check(out.pixel(32, 16) == Pixel::rgba8(255, 0, 0, 128) && out.pixel(48, 16) == Pixel::rgba8(0, 0, 255, 128),
          "Ruler-only platform profile needs no fonts and straightens only after typed composition");
    d.layers[0].common.flags[1] = 0;
    d.layers[0].specific = {0xff};
    check(source(d).pixel(32, 16) == Pixel{}, "hidden malformed Ruler owner skips before decoding");
    d = ruler();
    auto material = make_document(64, 32).layers[0];
    material.family = 0x11000800;
    material.planes[0].family = 0x11110001;
    d.layers.push_back(material);
    d.layers[0].specific = {0xff};
    for (auto mode : {LightTableSourceMode::OnlyLine, LightTableSourceMode::OnlyPaint})
        check(source(d, mode).pixel(32, 16) == Pixel{},
              "material Only filters exclude malformed Ruler before graph or font work");
}
void source_literals() {
    auto d = ruler();
    const auto wire = encode_cel(d);
    d.layers[0].runtime_vector_cache_extent = {4, 5, 6, 7};
    auto out = source(d);
    check(out.pixel(12, 8) == Pixel::rgba8(0, 0, 255, 128) && out.pixel(32, 16) == Pixel::rgba8(255, 0, 0, 128),
          "Ruler source retains Common-circle and inherited LC material through one final straight conversion");
    check(source(d, LightTableSourceMode::OnlyLine).same_pixels(out) &&
              source(d, LightTableSourceMode::OnlyPaint).same_pixels(out),
          "Only requests without material owners keep All Ruler sources");
    check(encode_cel(d) == wire && d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
          "Ruler source leaves native bytes and external cache extent unchanged");
    d.layers[0].common.x = 2;
    d.layers[0].common.y = -1;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    check(source(d).pixel(34, 15) == Pixel::rgba8(255, 0, 0, 128),
          "Ruler source uses raw owner XY once and ignores typed owner position");
    d.layers[0].common.x = -32;
    d.layers[0].common.y = -16;
    check(source(d).pixel(0, 0) == Pixel::rgba8(255, 0, 0, 128),
          "negative owner placement clips resolved Ruler source");
    d = ruler();
    auto& c = d.layers[0].planes[0].common;
    c.width = 1;
    c.height = 2;
    c.depth = 8;
    c.resolution = 288;
    c.x = 999;
    c.y = -999;
    c.opacity = 0;
    c.opacity_mode = 5;
    check(source(d).pixel(32, 16) == Pixel::rgba8(255, 0, 0, 128),
          "Ruler cache reads child visibility/Common color, ignoring raster-only fields");
    d = ruler();
    d.layers[0].common.width = 33;
    check(source(d).pixel(32, 16) == Pixel::rgba8(255, 0, 0, 128) && source(d).pixel(48, 16) == Pixel{},
          "owner extent clips its cache before source placement");
    d = ruler();
    d.layers[0].planes[0].common.flags[1] = 0;
    check(source(d).pixel(32, 16) == Pixel{}, "hidden valid Ruler children skip after complete admission");
    for (bool dga : {false, true}) {
        d = ruler();
        d.dga = dga;
        check(source(decode_cel(encode_cel(d))).pixel(48, 16) == Pixel::rgba8(0, 0, 255, 128),
              "actual CEL/DGA reopen retains LightTable Ruler material");
    }
    for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
        d = ruler();
        auto p = d.layers[0].planes[0];
        p.family = alias;
        Writer w;
        if (alias == 0x21110001u || alias == 0x21120001u)
            vector_refs(w, {0});
        else {
            Writer t, l;
            vector_refs(t, {0, 1});
            vector_refs(t, {0});
            vector_refs(l, {0});
            w.section(t.data);
            w.section(l.data);
        }
        p.specific = w.data;
        d.layers[0].planes[0].specific = refs({64, 65, 66}, false);
        d.layers[0].planes.push_back(p);
        check(source(d).pixel(48, 16) == Pixel::rgba8(0, 0, 255, 128),
              "all ordinary Line aliases can own Ruler-borrowed geometry without drawing independently");
        d.layers[0].planes[0].specific = refs({}, false);
        check(source(d).pixel(12, 8) == Pixel{}, "nonempty ordinary LC companion contributes no separate source ink");
    }
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u}) {
        d = decode_cel(vector_ruler_profile_fixture(32, kind, true, true, true));
        check(source(d).pixel(48, 16) == Pixel::rgba8(0, 0, 255),
              "stored Ruler endpoint/width/closure certificate reaches LightTable source");
    }
}
void copy_and_text() {
    auto d = empty();
    d.layers.push_back(text());
    auto text_only = d;
    text_only.layers.erase(text_only.layers.begin());
    const auto baseline = source(text_only);
    bool seen{};
    auto erased = source(d);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            if (baseline.pixel(x, y).a) {
                seen = true;
                check(baseline.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127) && erased.pixel(x, y) == Pixel{},
                      "root copy from one saved Text child lets fresh Ruler A0 erase previously drawn Text");
            }
    check(seen, "copy discriminator contains actual platform glyph ink");
    std::swap(d.layers[0], d.layers[1]);
    check(source(d).same_pixels(baseline), "reversing owners lets Text draw after Ruler blank copy");
    std::swap(d.layers[0], d.layers[1]);
    auto hidden = d.layers[1].planes[0];
    hidden.common.flags[1] = 0;
    hidden.specific = {0xff};
    d.layers[1].planes.push_back(hidden);
    const auto normalized = source(d);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            if (baseline.pixel(x, y).a)
                check(normalized.pixel(x, y) == Pixel::rgba8(18, 34, 52, 127),
                      "hidden saved Text child disables copy so blank Ruler no longer erases Text");
    d = empty();
    d.layers.push_back(text());
    d.layers[0].runtime_vector_cache_present = false;
    check(source(d).same_pixels(baseline), "null Ruler cache skips A0 copy after complete graph admission");
    d = ruler();
    d.layers.push_back(text(false));
    PreviewOptions options;
    options.reference_source = true;
    options.reference_platform_text_fonts = true;
    check(PreviewScene(d, nullptr, {}, options).reference_source_direct(),
          "Ruler is excluded from root renderable-owner count");
    d.layers[1].planes.push_back(hidden);
    check(!PreviewScene(d, nullptr, {}, options).reference_source_direct(),
          "Ruler leaves root saved-Text-child normalization decision intact");
    d = empty();
    d.layers.push_back(text(false));
    d.layers.push_back(inverse(d.base));
    check(source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
          "copy consumes even fresh A0 cache RGB after its single Adjust lookup");
    d = ruler();
    d.layers.push_back(inverse(d.base));
    check(source(d).pixel(32, 16) == Pixel::rgba8(0, 255, 255, 128),
          "normal Ruler source applies Adjust after cache resolve before final straight conversion");
    for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
        d = empty();
        d.base.lengths[0] = {double(size[0]), 0, 144};
        d.base.lengths[1] = {double(size[1]), 0, 144};
        d.layers[0].common.width = size[0];
        d.layers[0].common.height = size[1];
        d.layers.push_back(text(false));
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0, 0),
              "empty and edge cache blocks are present white A0 before copy and Adjust");
    }
}
void rows() {
    auto d = ruler();
    auto cache = source(d);
    LightTableRow row;
    row.id = 1;
    row.source = std::make_shared<const Raster>(cache);
    row.options.effective_opacity_percent = 50;
    check(LightTableScene(std::span(&row, 1)).render({0, 0, 64, 32}).pixel(32, 16) == PreviewPixel{255, 191, 191, 64},
          "row50 applies after Ruler cache and source finish without folding density");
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
                          "prepared Ruler reaches actual row color/SeeThrough kernel");
                }
            const auto written = scene.render_rows(Raster(64, 32, 32, 144), {0, 0, 64, 32});
            const auto behind = light_table_cache_behind(Raster(64, 32, 32, 144), written, {0, 0, 64, 32});
            check(behind.pixel(32, 16) == Pixel::rgba8(result.pixel(32, 16).r, result.pixel(32, 16).g,
                                                       result.pixel(32, 16).b, result.pixel(32, 16).a),
                  "actual Ruler row cache merges behind content without a second alpha multiply");
        }
    auto mutable_cache = std::make_shared<Raster>(cache);
    row.source = mutable_cache;
    const LightTableScene snapshot(std::span(&row, 1));
    const auto before = snapshot.render({0, 0, 64, 32});
    mutable_cache->set_pixel(32, 16, Pixel::rgba8(0, 0, 0));
    check(snapshot.render({0, 0, 64, 32}).pixels() == before.pixels(),
          "Ruler LightTable row retains an immutable COW source snapshot");
}
void failures() {
    auto d = ruler();
    const auto wire = encode_cel(d);
    std::stop_source stop;
    stop.request_stop();
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, stop.get_token());
        },
        "pre-cancelled Ruler source publishes nothing");
    std::stop_source late;
    cancel_on_tile = &late;
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, late.get_token());
        },
        "late Ruler cache allocation cancellation rejects private source");
    cancel_on_tile = nullptr;
    check(late.stop_requested() && encode_cel(d) == wire, "cancelled Ruler source preserves native bytes");
    fail_after = 0;
    bool failed{};
    try {
        (void)source(d);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    fail_after = -1;
    check(failed && encode_cel(d) == wire, "allocation failure preserves source");
    d = decode_cel(vector_ruler_profile_fixture());
    auto a = decode_vector_ruler_archive(d.layers[0]);
    a.base.crosspoints[0].value.words[0] = 99;
    d.layers[0].specific = encode_vector_ruler_archive(a);
    d.layers[0].planes[0].common.flags[1] = 0;
    rejects([&] { source(d); }, "hidden malformed Ruler profile rejects whole source");
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { source(d); }, "null cache does not bypass hidden Ruler graph validation");
    for (int field : {0, 1, 2, 3}) {
        d = ruler();
        if (field == 0)
            d.layers[0].common.depth = 24;
        if (field == 1)
            d.layers[0].common.resolution = 0;
        if (field == 2)
            d.layers[0].common.opacity = -1;
        if (field == 3)
            d.layers[0].common.opacity_mode = 6;
        rejects([&] { source(d); }, "other Ruler depth/DPI/density/mode profiles remain separate");
    }
    d = ruler();
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    rejects([&] { source(d); }, "Ruler rejects a cache extent outside the raw coordinate range");
    d = ruler();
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
                "Ruler owners share cumulative storage/work seeds before allocation");
    }
    o.resources = {};
    std::stop_source after;
    o.reference_stop = after.get_token();
    const PreviewScene prepared(d, nullptr, {}, o);
    after.request_stop();
    rejects([&] { prepared.render_layers({0, 0, 64, 32}); },
            "prepared Ruler source retains stop through actual rendering");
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
        source_literals();
        copy_and_text();
        rows();
        failures();
        std::cout << checks << " Ruler LightTable CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        fail_after = -1;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
