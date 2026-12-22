#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/layer_plane.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_blank{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
Raster print(const DocumentData& d) {
    auto r = render_cel_text_print_image(d);
    check(bool(r), "fresh-load cache print profile admitted");
    return std::move(*r);
}
Layer inverse(const BaseInfo& base) {
    LayerCreateOptions o;
    o.family = 0x40000200;
    auto l = make_layer(base, o);
    AdjustParameters p;
    p.kind = FilterKind::Level;
    LevelSettings s;
    s.channels[1].output_low = 255;
    s.channels[1].output_high = 0;
    p.settings = s;
    l.planes[0].specific = encode_adjust_parameters(p);
    return l;
}
DocumentData empty(std::uint32_t family, int w = 257, int h = 1) {
    auto d = make_document(w, h);
    auto& l = d.layers[0];
    l.family = family;
    l.common.opacity_mode = 2;
    l.planes.clear();
    l.current_plane = -1;
    VectorLineArchive a;
    a.high_water.fill(-1);
    l.specific = encode_vector_line_archive(a);
    return d;
}
void blanks() {
    for (auto family : {0x22100000u, 0x24400000u, 0x20000200u})
        for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
            auto d = empty(family, size[0], size[1]);
            d.layers.push_back(inverse(d.base));
            const auto wire = encode_cel(d);
            const auto out = print(d);
            for (auto at : {std::array{0, 0}, std::array{size[0] - 1, 0}, std::array{0, size[1] - 1},
                            std::array{size[0] - 1, size[1] - 1}})
                check(
                    out.pixel(at[0], at[1]) == Pixel::rgba8(0, 255, 255),
                    "fresh empty physical and edge blocks are present transparent white, not absent or transparent black");
            check(encode_cel(d) == wire, "fresh cache backing is private and never changes saved source bytes");
            d.layers[0].common.opacity_mode = 4;
            check(print(d).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(255, 255, 255),
                  "normal and mode4 ignore mapped A0 white rather than publishing color");
            d.layers[0].common.opacity_mode = 2;
            d.layers[0].runtime_vector_cache_present = false;
            check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                  "null cache skips before dense block generation and owner2 transfer");
        }
}
void ink_and_crop() {
    for (auto family : {0x22100000u, 0x24400000u, 0x20000200u}) {
        auto d = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, family));
        for (int i : {0, 14})
            d.base.lengths[i] = {520, 0, 144};
        for (int i : {1, 15})
            d.base.lengths[i] = {300, 0, 144};
        auto& l = d.layers[0];
        l.common.width = 520;
        l.common.height = 300;
        l.common.opacity_mode = 2;
        l.common.opacity = 0;
        l.planes[0].common.color = 0xffff0000ffff0000ull;
        d.layers.push_back(inverse(d.base));
        const auto out = print(d);
        check(out.pixel(5, 8) == (family == 0x20000200u ? Pixel::rgba8(255, 0, 255) : Pixel::rgba8(255, 255, 0)),
              "existing ink survives fresh backing completion and maps once at forced100pct");
        check(out.pixel(519, 299) == Pixel::rgba8(0, 255, 255) && out.pixel(256, 256) == Pixel::rgba8(0, 255, 255),
              "distant blank blocks remain present after private producer rendering");
        auto lower = make_document(520, 300).layers[0];
        for (auto at : {std::array{255, 42}, std::array{260, 42}, std::array{255, 43}})
            lower.planes[0].raster->set_pixel(at[0], at[1], Pixel::rgba8(0, 0, 255));
        d.layers[0].common.x = -260;
        d.layers[0].common.y = -257;
        d.layers.insert(d.layers.begin(), lower);
        const auto clipped = print(d);
        check(clipped.pixel(255, 42) == Pixel::rgba8(0, 255, 255) &&
                  clipped.pixel(260, 42) == Pixel::rgba8(255, 0, 255) &&
                  clipped.pixel(255, 43) == Pixel::rgba8(255, 0, 255),
              "raw negative origin retains present edge blocks and clips at logical owner width and height");
    }
}
void failure_and_transport() {
    auto d = empty(0x20000200u);
    d.layers.push_back(inverse(d.base));
    const auto wire = encode_cel(d);
    std::stop_source stop;
    cancel_on_blank = &stop;
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
            "cancellation during empty-cache block allocation returns no partial image");
    cancel_on_blank = nullptr;
    check(stop.stop_requested() && encode_cel(d) == wire, "cancelled blank materialization retains source bytes");
    d = empty(0x22100000u);
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    rejects([&] { print(d); }, "a raw extent overflow rejects even an empty cache");
    d = empty(0x20000200u, 4096, 4096);
    const auto blank = d.layers[0];
    d.layers.assign(4, blank);
    auto layered = print(d);
    check(layered.pixel(0, 0) == Pixel::rgba8(255, 255, 255) &&
              layered.pixel(4095, 4095) == Pixel::rgba8(255, 255, 255),
          "empty blocks at both page corners survive repeated Temp transfer");
    for (bool dga : {false, true}) {
        d = empty(0x24400000u);
        d.dga = dga;
        d.layers.push_back(inverse(d.base));
        check(print(decode_cel(encode_cel(d))).pixel(256, 0) == Pixel::rgba8(0, 255, 255),
              "CEL/DGA actual reload retains fresh empty edge-block print semantics");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (cancel_on_blank && n == 262144) {
        auto* stop = cancel_on_blank;
        cancel_on_blank = nullptr;
        stop->request_stop();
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
        blanks();
        ink_and_crop();
        failure_and_transport();
        std::cout << checks << " CEL fresh Line cache topology checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_blank = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
