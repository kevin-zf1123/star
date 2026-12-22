#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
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
Raster print(const DocumentData& d) {
    auto out = render_cel_text_print_image(d);
    check(bool(out), "actual WORD Line/Vert graph reaches public print core");
    return std::move(*out);
}
DocumentData single(std::uint32_t root = 0x22100000, std::uint32_t alias = 0x21210001, int depth = 64) {
    auto d = decode_cel(vector_stored_line_fixture(depth, 0, false, false, true, root, alias));
    d.layers[0].planes[0].common.color = 0xffff00000000ffffull;
    return d;
}
Layer adjust(const BaseInfo& base, bool inverse) {
    LayerCreateOptions o;
    o.family = 0x40000200;
    auto l = make_layer(base, o);
    AdjustParameters p;
    if (inverse) {
        p.kind = FilterKind::Level;
        LevelSettings s;
        s.channels[0].output_low = 255;
        s.channels[0].output_high = 0;
        p.settings = s;
    } else {
        p.kind = FilterKind::Contrast;
        p.settings = ContrastSettings{};
    }
    l.planes[0].specific = encode_adjust_parameters(p);
    return l;
}
DocumentData overlap() {
    auto d = make_document(64, 32);
    auto& l = d.layers[0];
    l.family = 0x22100000;
    l.common.depth = 64;
    l.planes.clear();
    VectorLineArchive a;
    a.high_water.fill(-1);
    for (int i = 0; i < 2; ++i) {
        const int y = 160 + i * 16;
        a.vertices.push_back({2 * i, {160, y, {i}}, {}});
        a.vertices.push_back({2 * i + 1, {320, y, {i}}, {}});
        a.subcurves.push_back({i, {2 * i, 2 * i + 1, 160, y, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = i;
        m.subcurves = {i};
        m.targets = m.crosspoints = {-1, -1};
        m.scalars[4] = 144;
        m.scalars[5] = y - 16;
        m.scalars[6] = 337;
        m.scalars[7] = y + 17;
        a.models.push_back({i, m, {}});
        VectorLine line;
        line.members = {{i, 1}};
        line.half_width_bits = 0x40800000;
        line.color = 0;
        line.archived_bounds = {144, y - 16, 337, y + 17};
        a.lines.push_back({i, line, {}});
        Plane p;
        p.family = i ? 0x21220001 : 0x21210001;
        p.common = l.common;
        p.common.color = i ? 0x0000ffff00000000ull : 0x000000000000ffffull;
        Writer top, refs, bundle;
        vector_refs(top, {2 * i, 2 * i + 1});
        vector_refs(top, {i});
        bundle.section(top.data);
        vector_refs(refs, {i});
        bundle.section(refs.data);
        p.specific = bundle.data;
        l.planes.push_back(p);
    }
    a.high_water = {3, -1, 1, 1, -1, 1};
    l.specific = encode_vector_line_archive(a);
    return decode_cel(encode_cel(d));
}
void regression() {
    const auto out = render_cel_text_print_image(single());
    check(bool(out), "actual owner64 ordinary Line cache is admitted for print");
    check(out->pixel(16, 8) == Pixel::rgba8(255, 255, 255),
          "native source8-to-target64 default skip leaves fresh white A0 before paper");
}
void literals() {
    using namespace vector_render_detail;
    for (auto root : {0x22100000u, 0x24400000u})
        for (auto alias : {0x21210001u, 0x21220001u})
            for (int mode : {1, 2, 3, 4, 5})
                for (int density : {0, 1, 50, 100})
                    for (int table : {0, 1, 2}) {
                        auto d = single(root, alias);
                        auto& l = d.layers[0];
                        l.common.opacity_mode = mode;
                        l.common.opacity = density;
                        l.common.flags[1] = 0;
                        l.runtime_vector_cache_extent = {4, 5, 6, 7};
                        for (auto& p : l.planes) {
                            p.common.x = 999;
                            p.common.y = -999;
                            p.common.width = 1;
                            p.common.height = 2;
                            p.common.depth = 32;
                            p.common.resolution = 72;
                            p.common.opacity = 0;
                            p.common.opacity_mode = 5;
                        }
                        if (table)
                            d.layers.push_back(adjust(d.base, table == 2));
                        const auto wire = encode_cel(d);
                        const auto out = print(d);
                        check(
                            out.pixel(16, 8) ==
                                    (mode == 2 && table == 2 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 255, 255)) &&
                                out.pixel(0, 0) == out.pixel(16, 8),
                            "nonzero Raster8 mask and blank WORD cache use identical present white A0 terminals across density/mode/tables");
                        check(encode_cel(d) == wire && d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                              "private WORD Line print preserves source metadata, bytes and external extent");
                    }
    for (auto root : {0x22100000u, 0x24400000u}) {
        auto d = single(root);
        check(print(single(root, 0x21210001, 32)).pixel(16, 8) == Pixel::rgba8(255, 0, 0) &&
                  print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
              "BYTE Common-color cache draws red while actual WORD target skips the same real Raster8 source");
        const auto g = decode_stored_line_planes(d.layers[0]);
        const VectorRenderContext byte{32, 24, 32, 144, 16, {}, std::nullopt, 2},
            word{32, 24, 64, 144, 16, {}, std::nullopt, 2};
        check(render_stored_line_mask(g[0], byte).pixel(16, 8).a != 0,
              "WORD graph has genuine nonzero Raster8 coverage before native typed skip");
        check(render_stored_line_print_cache(g, word).depth == 64 &&
                  render_stored_line_print_cache(g, word).pixel(16, 8) == Pixel{},
              "private producer retains actual WORD fresh white A0 rather than synthesizing color");
        check(!can_render_stored_line_cache_planes(g, word),
              "normal display cache remains owner32-only despite private print admission");
        rejects([&] { (void)stored_line_cache_costs(g, word); },
                "generic display cache costs retain their independent32bit certificate");
        for (bool dga : {false, true}) {
            d.dga = dga;
            check(print(decode_cel(encode_cel(d))).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
                  "serialized owner64 CEL/DGA retains default-skip cache semantics");
        }
    }
    auto d = overlap();
    check(print(d).pixel(15, 10) == Pixel::rgba8(255, 255, 255),
          "overlapping red/blue real masks still leave target64 white A0");
    d.layers[0].common.depth = 32;
    check(print(d).pixel(15, 10) == Pixel::rgba8(128, 65, 192),
          "independent BYTE overlap control retains Common-mask normalization");
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
        for (bool variable : {false, true})
            for (bool closed : {false, true}) {
                d = decode_cel(vector_stored_line_fixture(64, kind, variable, closed, true, 0x22100000));
                check(print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
                      "WORD default skip retains saved profile geometry admission even for nonzero masks");
            }
}
void stack_and_adapter() {
    for (auto root : {0x22100000u, 0x24400000u})
        for (int mode : {1, 2, 3, 4, 5}) {
            auto d = single(root);
            auto lower = make_document(32, 24).layers[0];
            lower.planes[0].raster->set_pixel(16, 8, Pixel::rgba8(0, 255, 0));
            d.layers[0].common.opacity_mode = mode;
            d.layers.insert(d.layers.begin(), lower);
            check(print(d).pixel(16, 8) == (mode == 2 ? Pixel::rgba8(255, 255, 255) : Pixel::rgba8(0, 255, 0)),
                  "WORD normal and mode4 preserve lower colored General; mode2 seals the actual blank cache");
            d.layers[1].runtime_vector_cache_present = false;
            check(print(d).pixel(16, 8) == Pixel::rgba8(0, 255, 0), "null WORD Line cache skips even opaque transfer");
        }
    auto d = single();
    d.layers[0].common.opacity_mode = 2;
    d.layers[0].common.opacity = 0;
    d.layers[0].common.width = d.layers[0].common.height = 1;
    d.layers[0].common.x = 2;
    d.layers[0].common.y = 3;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    d.layers.push_back(adjust(d.base, true));
    check(print(d).pixel(2, 3) == Pixel::rgba8(0, 0, 0) && print(d).pixel(3, 3) == Pixel::rgba8(255, 255, 255),
          "opaque mapped WORD blank applies raw owner XY and logical clipping once");
    d.layers[0].common.width = d.layers[0].common.height = 2;
    d.layers[0].common.x = d.layers[0].common.y = -1;
    check(print(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0) && print(d).pixel(1, 0) == Pixel::rgba8(255, 255, 255),
          "negative WORD blank extent clips after typed transfer");
}
void failures() {
    using namespace vector_render_detail;
    for (auto root : {0x22100000u, 0x24400000u}) {
        auto d = single(root);
        const auto wire = encode_cel(d);
        for (auto size : {std::size_t(65536), std::size_t(524288)}) {
            std::stop_source stop;
            cancel_size = size;
            cancel_on_tile = &stop;
            rejects(
                [&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
                "WORD Line cancellation during actual mask or white cache allocation never publishes partial print");
            cancel_on_tile = nullptr;
            check(stop.stop_requested() && encode_cel(d) == wire,
                  "skipped mask transfer still executes Raster8 generation and preserves late cancellation");
        }
        const auto word = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}),
                   byte = cel_print_detail::prepare(single(root, 0x21210001, 32), CelPrintTextFonts::None, {});
        check(word && byte && word->budget.bytes >= byte->budget.bytes + 262144,
              "skipped color transfer still reserves actual eight-byte cache backing");
        const auto g = decode_stored_line_planes(d.layers[0]);
        const VectorRenderContext ctx{32, 24, 64, 144, 16, {}, std::nullopt, 2};
        const auto costs = stored_line_print_cache_costs(g, ctx),
                   seeded = stored_line_print_cache_costs(g, ctx, {12345, 678});
        check(seeded.storage == costs.storage + 12345 && seeded.work == costs.work + 678,
              "WORD Line print costs retain preceding storage and repeated preparation work");
        for (bool storage : {false, true}) {
            const StoredLineCacheCosts prior =
                storage ? StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - costs.storage + 1, 0}
                        : StoredLineCacheCosts{0, UINT64_MAX - costs.work + 1};
            rejects([&] { (void)stored_line_print_cache_costs(g, ctx, prior); },
                    "WORD Line aggregate storage/work cannot be bypassed by native no-op transfer");
        }
        d.layers[0].runtime_vector_cache_present = false;
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].planes[0].specific = {0xff};
        rejects([&] { print(d); }, "native no-op and null cache cannot bypass a hidden malformed WORD graph");
        d = single(root);
        auto a = decode_vector_line_archive(d.layers[0]);
        a.lines[0].value.half_width_bits = 0x7fc12345;
        d.layers[0].specific = encode_vector_line_archive(a);
        rejects([&] { print(d); }, "blank WORD result still requires actual numeric profile certification");
        d = single(root);
        d.layers[0].common.resolution = 0;
        rejects([&] { print(d); }, "zero WORD Line owner DPI remains invalid");
        d = single(root);
        d.layers[0].planes[0].family = 0x21110001;
        check(!render_cel_text_print_image(d), "ordinary Line Pure siblings retain a separate cache profile");
        d = single(root);
        d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
        attempted_tile = false;
        forbid_tiles = true;
        bool limited{};
        try {
            (void)render_cel_text_print_image(d);
        } catch (const std::logic_error&) {
            limited = true;
        }
        forbid_tiles = false;
        check(limited && !attempted_tile, "oversized WORD Line cache rejects before mask or cache tile allocation");
        d = single(root);
        d.base = make_document(257, 257).base;
        d.layers[0].common.width = d.layers[0].common.height = 257;
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].common.opacity_mode = 2;
        d.layers.push_back(adjust(d.base, true));
        check(print(d).pixel(256, 256) == Pixel::rgba8(0, 0, 0),
              "fully hidden WORD Line edge block retains present white A0 for opaque Adjust");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (n == 65536 || n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_tile && n == cancel_size) {
            auto* s = cancel_on_tile;
            cancel_on_tile = nullptr;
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
        regression();
        literals();
        stack_and_adapter();
        failures();
        std::cout << checks << " CEL Line WORD cache print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
