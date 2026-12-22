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
DocumentData line(unsigned family = 0x22100000, unsigned child = 0x21210001) {
    auto d = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, family, child));
    auto a = decode_vector_line_archive(d.layers[0]);
    a.lines[0].value.color = 0x8000ffff00000000ull;
    d.layers[0].specific = encode_vector_line_archive(a);
    d.layers[0].planes[0].common.color = 0xffff0000ffff0000ull;
    return d;
}
Plane empty_child(unsigned family = 0x21210001) {
    Plane p;
    p.family = family;
    Writer w;
    if (family == 0x21110001 || family == 0x21120001)
        vector_refs(w, {});
    else {
        Writer t, l;
        vector_refs(t, {});
        vector_refs(t, {});
        vector_refs(l, {});
        w.section(t.data);
        w.section(l.data);
    }
    p.specific = w.data;
    return p;
}
DocumentData empty(unsigned family = 0x22100000, int width = 64, int height = 32) {
    auto d = make_document(width, height);
    auto& l = d.layers[0];
    l.family = family;
    VectorLineArchive a;
    a.high_water.fill(-1);
    l.specific = encode_vector_line_archive(a);
    l.planes = {empty_child()};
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
    for (auto family : {0x22100000u, 0x24400000u}) {
        auto d = line(family);
        check(source(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255, 128),
              "ordinary Line reference source needs no fonts and uses LC blue128, not its green Common cache");
        check(prepare_light_table_source(d).pixel(16, 8) == Pixel::rgba8(0, 255, 0),
              "old None reference profile retains its independent ordinary display-cache consumer");
        d.layers[0].common.flags[1] = 0;
        d.layers[0].specific = {0xff};
        check(source(d).pixel(16, 8) == Pixel{}, "hidden malformed Line owner skips before decoding");
        d = line(family);
        auto material = make_document(64, 32).layers[0];
        material.family = 0x11000800;
        material.planes[0].family = 0x11110001;
        d.layers.push_back(material);
        d.layers[0].specific = {0xff};
        for (auto mode : {LightTableSourceMode::OnlyLine, LightTableSourceMode::OnlyPaint})
            check(source(d, mode).pixel(16, 8) == Pixel{},
                  "material Only filters exclude malformed ordinary Line before graph/fonts");
    }
}
void redraw() {
    for (auto family : {0x22100000u, 0x24400000u}) {
        auto d = line(family);
        const auto wire = encode_cel(d);
        d.layers[0].runtime_vector_cache_extent = {4, 5, 6, 7};
        const auto cache = source(d);
        check(source(d, LightTableSourceMode::OnlyLine).same_pixels(cache) &&
                  source(d, LightTableSourceMode::OnlyPaint).same_pixels(cache),
              "Only requests with no material owner retain All ordinary Line sources");
        check(encode_cel(d) == wire && d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
              "Line reference redraw leaves archive and runtime cache extent unchanged");
        d.layers[0].common.width = 1;
        d.layers[0].common.height = 1;
        check(source(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255, 128),
              "document-sized ordinary Line redraw retains geometry outside tiny owner dimensions");
        d.layers[0].common.x = 2;
        d.layers[0].common.y = -1;
        d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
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
        check(
            source(d).pixel(18, 7) == Pixel::rgba8(0, 0, 255, 128),
            "Line raw owner XY belongs to geometry once; child raster fields, Common color and typed positions do not select source");
        d.layers[0].common.x = -16;
        d.layers[0].common.y = -7;
        check(source(d).pixel(0, 1) == Pixel::rgba8(0, 0, 255, 128),
              "negative Line placement is rendered at target coordinates before outer XY0 transfer");
        for (bool dga : {false, true}) {
            d = line(family);
            d.dga = dga;
            check(source(decode_cel(encode_cel(d))).pixel(16, 8) == Pixel::rgba8(0, 0, 255, 128),
                  "actual CEL/DGA reopen preserves reference LC material");
        }
        for (auto child : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            d = line(family, child);
            check(source(d).pixel(5, 8) == Pixel::rgba8(0, 0, 255, 128),
                  "all four Pure/Vert child grammars use the independent normal1 reference source");
        }
        for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
            for (bool variable : {false, true})
                for (bool closed : {false, true}) {
                    d = decode_cel(vector_stored_line_fixture(32, kind, variable, closed, true, family));
                    check(source(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255),
                          "saved open/closed fixed/variable Line profile reaches normal1 reference redraw");
                }
        d = line(family);
        d.layers[0].planes.push_back(empty_child(0x21110001));
        d.layers[0].planes[1].common.flags[1] = 0;
        check(source(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255, 128),
              "mixed Pure/Vert ownership and hidden empty child remain valid after complete admission");
        d.layers[0].planes[0].common.flags[1] = 0;
        check(source(d).pixel(16, 8) == Pixel{}, "hidden valid Line children have no reference ink");
    }
}
void count_and_adjust() {
    for (auto family : {0x22100000u, 0x24400000u}) {
        auto d = empty(family);
        d.layers.push_back(text());
        auto only = d;
        only.layers.erase(only.layers.begin());
        const auto raw = source(only), normalized = source(d);
        bool seen{};
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x)
                if (raw.pixel(x, y).a) {
                    seen = true;
                    check(raw.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127) &&
                              normalized.pixel(x, y) == Pixel::rgba8(18, 34, 52, 127),
                          "empty ordinary Line counts as a visible owner and changes whole Text source normalization");
                }
        check(seen, "root count test contains actual platform Text ink");
        std::swap(d.layers[0], d.layers[1]);
        check(source(d).same_pixels(normalized), "empty Line preserves Text in both owner orders without copy");
        std::swap(d.layers[0], d.layers[1]);
        d.layers[0].common.flags[1] = 0;
        d.layers[0].specific = {0xff};
        check(source(d).same_pixels(raw), "hidden Line removes root count and skips its malformed graph");
        PreviewOptions o;
        o.reference_source = true;
        o.reference_platform_text_fonts = true;
        d = empty(family);
        check(PreviewScene(d, nullptr, {}, o).reference_source_direct(),
              "sole ordinary Line plus one empty saved child selects root copy");
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
              "copied fresh Line temporary A0 RGB consumes Adjust once");
        d.layers[0].planes.clear();
        d.layers[0].current_plane = -1;
        check(!PreviewScene(d, nullptr, {}, o).reference_source_direct() && source(d).pixel(0, 0) == Pixel{},
              "zero saved Line children disable root copy even with fresh target backing");
        d = line(family);
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(16, 8) == Pixel::rgba8(255, 255, 0, 128),
              "assigned Adjust maps the resolved LC cache once before typed copy");
        for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
            d = empty(family, size[0], size[1]);
            d.layers.push_back(inverse(d.base));
            check(source(d).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0, 0),
                  "fresh Line redraw includes empty/edge blocks and A0 backing before copy");
        }
    }
}
void rows() {
    for (auto family : {0x22100000u, 0x24400000u}) {
        auto d = line(family);
        const auto cache = source(d);
        LightTableRow row;
        row.id = 1;
        row.source = std::make_shared<const Raster>(cache);
        row.options.effective_opacity_percent = 50;
        check(LightTableScene(std::span(&row, 1)).render({0, 0, 64, 32}).pixel(16, 8) ==
                  PreviewPixel{191, 191, 255, 64},
              "row50 follows ordinary Line source generation and root copy independently");
        for (auto mode : {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
            for (bool see : {false, true}) {
                row.options = {50, see, mode, Pixel::rgba8(20, 100, 240)};
                const LightTableScene scene(std::span(&row, 1));
                const auto result = scene.render({0, 0, 64, 32});
                for (int y = 0; y < 32; ++y)
                    for (int x = 0; x < 64; ++x) {
                        const auto p = cache.pixel(x, y);
                        check(result.pixel(x, y) == preview_reference_behind(
                                                        {},
                                                        PreviewPixel{std::uint8_t(p.r / 257), std::uint8_t(p.g / 257),
                                                                     std::uint8_t(p.b / 257), std::uint8_t(p.a / 257)},
                                                        row.options),
                              "ordinary Line reference reaches actual row color/SeeThrough kernels");
                    }
                const auto written = scene.render_rows(Raster(64, 32, 32, 144), {0, 0, 64, 32});
                const auto behind = light_table_cache_behind(Raster(64, 32, 32, 144), written, {0, 0, 64, 32});
                check(behind.pixel(16, 8) == Pixel::rgba8(result.pixel(16, 8).r, result.pixel(16, 8).g,
                                                          result.pixel(16, 8).b, result.pixel(16, 8).a),
                      "ordinary Line row cache merges without second alpha multiplication");
            }
        auto snapshot = std::make_shared<Raster>(cache);
        row.source = snapshot;
        const LightTableScene scene(std::span(&row, 1));
        const auto before = scene.render({0, 0, 64, 32});
        snapshot->set_pixel(16, 8, Pixel::rgba8(0, 0, 0));
        check(scene.render({0, 0, 64, 32}).pixels() == before.pixels(),
              "ordinary Line reference row retains immutable COW snapshot");
    }
}
void failures() {
    for (auto family : {0x22100000u, 0x24400000u}) {
        auto d = line(family);
        const auto wire = encode_cel(d);
        std::stop_source stop;
        stop.request_stop();
        rejects(
            [&] {
                prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                           stop.get_token());
            },
            "pre-cancelled Line reference publishes nothing");
        std::stop_source late;
        cancel_on_tile = &late;
        rejects(
            [&] {
                prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                           late.get_token());
            },
            "late Line temporary cancellation prevents source publication");
        cancel_on_tile = nullptr;
        check(late.stop_requested() && encode_cel(d) == wire, "cancelled Line source preserves native bytes");
        fail_after = 0;
        bool failed{};
        try {
            (void)source(d);
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        fail_after = -1;
        check(failed && encode_cel(d) == wire, "Line allocation failure preserves input");
        d = line(family);
        d.layers[0].runtime_vector_cache_present = false;
        rejects([&] { source(d); }, "unsafe absent ordinary Line carrier rejects instead of borrowing print NULL skip");
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].planes[0].specific = {0xff};
        rejects([&] { source(d); }, "null carrier cannot bypass malformed hidden sibling admission");
        for (int field : {0, 1, 2, 3, 4}) {
            d = line(family);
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
            rejects([&] { source(d); }, "other Line reference depth/DPI/density/mode or Face profiles remain separate");
        }
        d = line(family);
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
                    "ordinary Line sources retain aggregate storage/work before output");
        }
        o.resources = {};
        std::stop_source after;
        o.reference_stop = after.get_token();
        const PreviewScene prepared(d, nullptr, {}, o);
        after.request_stop();
        rejects([&] { prepared.render_layers({0, 0, 64, 32}); }, "ordinary Line source retains stop through rendering");
    }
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
        redraw();
        count_and_adjust();
        rows();
        failures();
        std::cout << checks << " Line LightTable CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        fail_after = -1;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
