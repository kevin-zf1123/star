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
DocumentData empty(int width = 64, int height = 32) {
    auto d = make_document(width, height);
    auto& l = d.layers[0];
    l.family = 0x40002000;
    l.planes.clear();
    l.current_plane = 0;
    VectorShapeArchive a;
    a.paint.base.high_water.fill(-1);
    a.paint.face_high_water.fill(-1);
    l.specific = encode_vector_shape_archive(a);
    Plane p;
    p.family = 0x40000002;
    p.specific = refs({}, false, false, false);
    l.planes.push_back(p);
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
    auto d = shape();
    check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191),
          "Shape-only source needs no fonts and preserves the root-copy resolved cache");
    d.layers[0].common.flags[1] = 0;
    d.layers[0].specific = {0xff};
    check(source(d).pixel(16, 16) == Pixel{}, "hidden malformed Shape owner skips before decoding");
    d = shape();
    auto material = make_document(32, 32).layers[0];
    material.family = 0x11000800;
    material.planes[0].family = 0x11110001;
    d.layers.push_back(material);
    d.layers[0].specific = {0xff};
    for (auto mode : {LightTableSourceMode::OnlyLine, LightTableSourceMode::OnlyPaint})
        check(source(d, mode).pixel(16, 16) == Pixel{},
              "material Only filters exclude malformed Shape before graph or font work");
}
void literals_and_order() {
    auto d = shape();
    const auto wire = encode_cel(d);
    d.layers[0].runtime_vector_cache_extent = {4, 5, 6, 7};
    auto out = source(d);
    check(out.pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191) && out.pixel(16, 12) == Pixel::rgba8(0, 0, 255, 128),
          "Shape source flushes Line then first Face before a single copy terminal");
    check(source(d, LightTableSourceMode::OnlyLine).same_pixels(out) &&
              source(d, LightTableSourceMode::OnlyPaint).same_pixels(out),
          "Only requests without material owners retain All Shape sources");
    check(encode_cel(d) == wire && d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
          "Shape source preserves native bytes and external cache extent");
    d.layers[0].common.x = 2;
    d.layers[0].common.y = -1;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    check(source(d).pixel(18, 15) == Pixel::rgba8(170, 0, 83, 191),
          "Shape source applies raw owner XY once and ignores typed owner position");
    d.layers[0].common.x = -16;
    d.layers[0].common.y = -16;
    check(source(d).pixel(0, 0) == Pixel::rgba8(170, 0, 83, 191),
          "negative owner placement clips Shape cache at page edge");
    d = shape();
    auto& c = d.layers[0].planes[0].common;
    c.width = 1;
    c.height = 2;
    c.depth = 8;
    c.resolution = 288;
    c.x = 999;
    c.y = -999;
    c.opacity = 0;
    c.opacity_mode = 5;
    c.color = 0xffff0000ffff0000ull;
    check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191),
          "Shape cache ignores raster-only child metadata and Common color");
    d = shape();
    d.layers[0].common.width = 17;
    check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191) && source(d).pixel(17, 16) == Pixel{},
          "owner extent clips Shape cache before source placement");
    d = shape();
    d.layers[0].planes[0].common.flags[1] = 0;
    check(source(d).pixel(16, 16) == Pixel{}, "hidden valid Shape child skips after complete admission");
    for (bool dga : {false, true}) {
        d = shape();
        d.dga = dga;
        check(source(decode_cel(encode_cel(d))).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191),
              "actual CEL/DGA reopen retains LightTable Shape materials");
    }
    d = shape();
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
    check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 83, 191), "normal2 Shape commands flush forward");
    d.layers[0].planes[0].specific = refs({65, 64});
    check(source(d).pixel(16, 16) == Pixel::rgba8(83, 0, 170, 191), "reversed Shape commands change front pigment");
    d.layers[0].planes[0].specific = refs({64});
    auto p = d.layers[0].planes[0];
    p.specific = refs({65}, false, false, false);
    d.layers[0].planes.push_back(p);
    check(source(d).pixel(16, 16) == Pixel::rgba8(84, 0, 170, 191),
          "Shape children flush in reverse then the source straightens once");
    d = shape();
    a = decode_vector_shape_archive(d.layers[0]);
    a.shapes[0].value.line = -17;
    a.paint.faces.push_back({1, {0, 1, 0xffff0000ffff0000ull, 0}, {}});
    a.paint.face_high_water[2] = 1;
    a.paint.regions[0].value.faces = {0, 1};
    d.layers[0].specific = encode_vector_shape_archive(a);
    check(source(d).pixel(16, 16) == Pixel::rgba8(0, 0, 255, 128), "only first Region Face enters Shape source");
}
void materials_and_companions() {
    auto d = decode_cel(vector_shape_gradation_fixture());
    check(source(d).pixel(16, 12) == Pixel::rgba8(123, 0, 131),
          "Shape source keeps stored gradient WORD interpolation and BYTE resolve");
    for (int depth : {1, 32, 64})
        for (bool compressed : {false, true}) {
            d = decode_cel(vector_shape_texture_fixture(32, depth, compressed));
            const auto wire = encode_cel(d);
            check(source(d).pixel(16, 12) == (depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                  "real raw/compressed 1/32/64bit Texture reaches Shape source");
            check(encode_cel(d) == wire, "Shape Texture source preparation preserves encoded image");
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
        check(source(d).pixel(16, 16) == Pixel::rgba8(170, 0, 84, 191),
              "Shape borrows companion LC without independent Line draw and then straightens source");
        d.layers[0].planes[0].specific = refs({}, pure, false, true);
        check(source(d).pixel(16, 16) == Pixel{}, "nonempty Line companion emits no independent Shape source ink");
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
        check(source(d).pixel(16, 12) == Pixel::rgba8(0, 255, 0),
              "Shape borrows hidden Paint companion texture ownership without separate Face ink");
    }
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u}) {
        d = decode_cel(vector_shape_profile_fixture(32, kind));
        check(source(d).pixel(16, 16) == Pixel::rgba8(255, 0, 0),
              "stored Shape endpoint certificate reaches LightTable source");
        d = decode_cel(vector_shape_variable_profile_fixture(32, kind));
        check(source(d).pixel(16, 12) == Pixel::rgba8(0, 0, 255), "stored variable-width Shape retains first Face");
    }
}
void count_copy_and_adjust() {
    auto d = empty();
    d.layers.push_back(text());
    auto text_only = d;
    text_only.layers.erase(text_only.layers.begin());
    const auto baseline = source(text_only);
    auto normalized = source(d);
    bool seen{};
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            if (baseline.pixel(x, y).a) {
                seen = true;
                check(baseline.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127) &&
                          normalized.pixel(x, y) == Pixel::rgba8(18, 34, 52, 127),
                      "empty Shape counts as a second owner so Text source straightens");
            }
    check(seen, "count discriminator contains actual platform glyph ink");
    std::swap(d.layers[0], d.layers[1]);
    check(source(d).same_pixels(normalized),
          "empty Shape does not erase Text in either owner order when copy is false");
    std::swap(d.layers[0], d.layers[1]);
    d.layers[0].runtime_vector_cache_present = false;
    check(source(d).same_pixels(normalized), "null Shape cache still counts before its terminal skips");
    d.layers[0].common.flags[1] = 0;
    d.layers[0].specific = {0xff};
    check(source(d).same_pixels(baseline), "hidden Shape removes its root count and skips malformed graph");
    PreviewOptions o;
    o.reference_source = true;
    o.reference_platform_text_fonts = true;
    d = empty();
    check(PreviewScene(d, nullptr, {}, o).reference_source_direct(),
          "sole Shape with one empty combined child selects copy");
    d.layers.push_back(text(false));
    check(!PreviewScene(d, nullptr, {}, o).reference_source_direct(),
          "Shape plus empty Text counts as two renderable owners");
    d = empty();
    d.layers.push_back(inverse(d.base));
    check(source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
          "sole one-child Shape consumes copied fresh white A0 through Adjust");
    d.layers[0].runtime_vector_cache_present = false;
    check(source(d).pixel(0, 0) == Pixel{}, "null Shape cache skips A0 copy after full admission");
    d.layers[0].runtime_vector_cache_present = true;
    d.layers[0].planes.clear();
    d.layers[0].current_plane = -1;
    check(!PreviewScene(d, nullptr, {}, o).reference_source_direct() && source(d).pixel(0, 0) == Pixel{},
          "zero saved Shape children disable copy rather than simulating one empty child");
    d = shape();
    d.layers.push_back(inverse(d.base));
    check(source(d).pixel(16, 16) == Pixel::rgba8(85, 255, 172, 191),
          "Shape copy maps assigned Adjust tables once after cache resolve");
    for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
        d = empty(size[0], size[1]);
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0, 0),
              "empty and edge Shape logical blocks retain white A0 before copy and Adjust");
    }
}
void rows() {
    auto d = shape();
    const auto cache = source(d);
    LightTableRow row;
    row.id = 1;
    row.source = std::make_shared<const Raster>(cache);
    row.options.effective_opacity_percent = 50;
    check(LightTableScene(std::span(&row, 1)).render({0, 0, 32, 32}).pixel(16, 16) == PreviewPixel{224, 160, 191, 95},
          "row50 follows Shape resolve/source copy without folding density");
    for (auto mode : {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
        for (bool see : {false, true}) {
            row.options = {50, see, mode, Pixel::rgba8(20, 100, 240)};
            const LightTableScene scene(std::span(&row, 1));
            const auto result = scene.render({0, 0, 32, 32});
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x) {
                    const auto p = cache.pixel(x, y);
                    check(result.pixel(x, y) ==
                              preview_reference_behind({},
                                                       PreviewPixel{std::uint8_t(p.r / 257), std::uint8_t(p.g / 257),
                                                                    std::uint8_t(p.b / 257), std::uint8_t(p.a / 257)},
                                                       row.options),
                          "prepared Shape reaches actual row color/SeeThrough kernel");
                }
            const auto written = scene.render_rows(Raster(32, 32, 32, 144), {0, 0, 32, 32});
            const auto behind = light_table_cache_behind(Raster(32, 32, 32, 144), written, {0, 0, 32, 32});
            check(behind.pixel(16, 16) == Pixel::rgba8(result.pixel(16, 16).r, result.pixel(16, 16).g,
                                                       result.pixel(16, 16).b, result.pixel(16, 16).a),
                  "actual Shape row cache merges without second alpha multiplication");
        }
    auto snapshot = std::make_shared<Raster>(cache);
    row.source = snapshot;
    const LightTableScene scene(std::span(&row, 1));
    const auto before = scene.render({0, 0, 32, 32});
    snapshot->set_pixel(16, 16, Pixel::rgba8(0, 0, 0));
    check(scene.render({0, 0, 32, 32}).pixels() == before.pixels(), "Shape row retains immutable COW source snapshot");
}
void failures() {
    auto d = shape();
    const auto wire = encode_cel(d);
    std::stop_source stop;
    stop.request_stop();
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, stop.get_token());
        },
        "pre-cancelled Shape source publishes nothing");
    std::stop_source late;
    cancel_on_tile = &late;
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, late.get_token());
        },
        "late Shape cache allocation cancellation rejects private source");
    cancel_on_tile = nullptr;
    check(late.stop_requested() && encode_cel(d) == wire, "cancelled Shape source preserves native bytes");
    fail_after = 0;
    bool failed{};
    try {
        (void)source(d);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    fail_after = -1;
    check(failed && encode_cel(d) == wire, "allocation failure preserves Shape source");
    d = shape();
    auto a = decode_vector_shape_archive(d.layers[0]);
    a.paint.regions[0].value.faces = {-17, 0};
    d.layers[0].specific = encode_vector_shape_archive(a);
    d.layers[0].planes[0].common.flags[1] = 0;
    rejects([&] { source(d); }, "hidden Shape first NULL Face rejects complete graph");
    d.layers[0].runtime_vector_cache_present = false;
    rejects([&] { source(d); }, "null Shape cache does not bypass full hidden graph admission");
    d = shape();
    auto p = d.layers[0].planes[0];
    p.common.flags[1] = 0;
    d.layers[0].planes.push_back(p);
    rejects([&] { source(d); }, "hidden competing Shape ownership rejects complete source");
    for (int field : {0, 1, 2, 3}) {
        d = shape();
        if (field == 0)
            d.layers[0].common.depth = 24;
        if (field == 1)
            d.layers[0].common.resolution = 0;
        if (field == 2)
            d.layers[0].common.opacity = -1;
        if (field == 3)
            d.layers[0].common.opacity_mode = 6;
        rejects([&] { source(d); }, "other Shape depth/DPI/density/mode profiles remain separate");
    }
    d = shape();
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    rejects([&] { source(d); }, "Shape rejects a cache extent outside the raw coordinate range");
    d = shape();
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
        rejects([&] { PreviewScene scene(two, nullptr, {}, o); }, "Shape owners share cumulative storage/work seeds");
    }
    d = decode_cel(vector_shape_texture_fixture(32, 32, true));
    for (bool storage : {false, true}) {
        o.resources = storage ? std::array<std::uint64_t, 2>{std::uint64_t(PTRDIFF_MAX) - 1, 0}
                              : std::array<std::uint64_t, 2>{0, UINT64_MAX - 1};
        forbid_tiles = true;
        attempted_tile = false;
        bool limited{};
        try {
            PreviewScene scene(d, nullptr, {}, o);
        } catch (const std::length_error&) {
            limited = true;
        }
        forbid_tiles = false;
        check(limited && !attempted_tile, "prior scene budgets reject Texture before decompression or tile snapshot");
    }
    std::stop_source texture_stop;
    cancel_on_tile = &texture_stop;
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                       texture_stop.get_token());
        },
        "Texture allocation cancellation prevents Shape source publication");
    cancel_on_tile = nullptr;
    check(texture_stop.stop_requested(), "Texture cancellation actually fired during preparation");
    d = shape();
    o.resources = {};
    std::stop_source after;
    o.reference_stop = after.get_token();
    const PreviewScene prepared(d, nullptr, {}, o);
    after.request_stop();
    rejects([&] { prepared.render_layers({0, 0, 32, 32}); }, "prepared Shape retains stop through rendering");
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
        literals_and_order();
        materials_and_companions();
        count_copy_and_adjust();
        rows();
        failures();
        std::cout << checks << " Shape LightTable CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        fail_after = -1;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
