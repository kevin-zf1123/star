#include "retas/resolution_raster.hpp"
#include "retas/capacity.hpp"
#include "../src/canvas/raster/resolution_raster_internal.hpp"
#include <array>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
bool fail_next_allocation{};
}
void* operator new(std::size_t size) {
    if (fail_next_allocation) {
        fail_next_allocation = false;
        throw std::bad_alloc();
    }
    if (void* value = std::malloc(size ? size : 1))
        return value;
    throw std::bad_alloc();
}
void operator delete(void* value) noexcept {
    std::free(value);
}
void operator delete(void* value, std::size_t) noexcept {
    std::free(value);
}

namespace {
using namespace retas;
unsigned checks{};
void check(bool condition, const char* message) {
    ++checks;
    if (!condition)
        throw std::runtime_error(message);
}
template <class Error = std::exception, class Function> void rejects(Function function, const char* message) {
    bool rejected = false;
    try {
        function();
    } catch (const Error&) {
        rejected = true;
    }
    check(rejected, message);
}
bool same_raw(const Raster& a, const Raster& b) {
    if (a.width != b.width || a.height != b.height || a.depth != b.depth || a.resolution != b.resolution ||
        a.color_order != b.color_order || a.tiles.size() != b.tiles.size())
        return false;
    auto i = a.tiles.begin(), j = b.tiles.begin();
    for (; i != a.tiles.end(); ++i, ++j)
        if (i->first != j->first || *i->second != *j->second)
            return false;
    return true;
}
void bytes_at(const Raster& image, int x, int y, std::initializer_list<unsigned> expected) {
    const auto& backing = *image.tiles.at({x / 256, y / 256});
    auto offset = (std::size_t(y % 256) * 256 + x % 256) * unsigned(image.depth / 8);
    for (auto byte : expected)
        check(backing.at(offset++) == byte, "literal raw-channel mismatch");
}
void literal_vectors() {
    Raster half(2, 2);
    half.set_pixel(0, 0, Pixel::rgba8(1, 10, 100, 0));
    half.set_pixel(1, 0, Pixel::rgba8(2, 21, 200, 1));
    half.set_pixel(0, 1, Pixel::rgba8(3, 32, 50, 127));
    half.set_pixel(1, 1, Pixel::rgba8(4, 43, 150, 255));
    auto h = resolution_raster(half, {0, 0, 2, 2}, 1, 1, 72);
    bytes_at(h, 0, 0, {0x7d, 0x1a, 0x02, 0x5f});
    check(h.pixel(0, 0) == Pixel::rgba8(2, 26, 125, 95), "Half floor/hidden-RGB channels");
    check(h.resolution == 72 && half.resolution == 144, "target DPI independent of sampling");

    Raster quarter(4, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            quarter.set_pixel(x, y, Pixel::rgba8(0, 0, 0, 0));
    quarter.set_pixel(3, 3, Pixel::rgba8(15, 31, 63, 127));
    auto q = resolution_raster(quarter, {0, 0, 4, 4}, 1, 1, 144);
    bytes_at(q, 0, 0, {3, 1, 0, 7});

    Raster general(3, 1);
    general.set_pixel(0, 0, Pixel::rgba8(0, 30, 255, 0));
    general.set_pixel(1, 0, Pixel::rgba8(3, 60, 0, 0));
    general.set_pixel(2, 0, Pixel::rgba8(6, 90, 255, 255));
    auto g = resolution_raster(general, {0, 0, 3, 1}, 2, 1, 288);
    bytes_at(g, 0, 0, {170, 40, 1, 0});
    bytes_at(g, 1, 0, {170, 80, 5, 170});
    Raster ties(2, 1);
    ties.set_pixel(0, 0, Pixel::rgba8(1, 2, 3, 4));
    ties.set_pixel(1, 0, Pixel::rgba8(0, 1, 0, 255));
    auto t = resolution_raster(ties, {0, 0, 2, 1}, 1, 1, 144);
    bytes_at(t, 0, 0, {1, 1, 0, 129});
    check(t.pixel(0, 0).g == 257, "General exact half ties toward zero");
    Raster enlarge(3, 1);
    for (int x = 0; x < 3; ++x)
        enlarge.set_pixel(x, 0, Pixel::rgba8(10 + 10 * x, 0, 0, 0));
    const auto enlarged = resolution_raster(enlarge, {0, 0, 3, 1}, 7, 1, 144);
    constexpr std::array<unsigned, 7> enlarged_red{10, 10, 17, 20, 23, 30, 30};
    for (int x = 0; x < 7; ++x)
        check(enlarged.pixel(x, 0).r == enlarged_red[std::size_t(x)] * 257,
              "Continuous area table fractional enlargement");
    Raster two_dimensional(3, 2);
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 3; ++x)
            two_dimensional.set_pixel(x, y, Pixel::rgba8(30 * y + 3 * x, 0, 0, 0));
    const auto mixed = resolution_raster(two_dimensional, {0, 0, 3, 2}, 2, 3, 144);
    constexpr std::array<unsigned, 6> mixed_red{1, 5, 16, 20, 31, 35};
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 2; ++x)
            check(mixed.pixel(x, y).r == mixed_red[std::size_t(y * 2 + x)] * 257,
                  "Separable continuous X/Y area accumulation");

    Raster word_half(2, 2, 64);
    word_half.set_pixel(0, 0, {1, 257, 65535, 0});
    word_half.set_pixel(1, 0, {2, 258, 65534, 1});
    word_half.set_pixel(0, 1, {3, 259, 65533, 65534});
    word_half.set_pixel(1, 1, {5, 260, 65532, 65535});
    auto wh = resolution_raster(word_half, {0, 0, 2, 2}, 1, 1, 144);
    check(wh.pixel(0, 0) == Pixel{2, 258, 65533, 32767}, "64-bit Half keeps low precision");
    bytes_at(wh, 0, 0, {0xfd, 0xff, 0x02, 0x01, 0x02, 0x00, 0xff, 0x7f});
    Raster word_ties(2, 1, 64);
    word_ties.set_pixel(0, 0, {1, 258, 65001, 65535});
    word_ties.set_pixel(1, 0, {0, 257, 65000, 0});
    auto wt = resolution_raster(word_ties, {0, 0, 2, 1}, 1, 1, 144);
    check(wt.pixel(0, 0) == Pixel{0, 257, 65000, 32767}, "64-bit General RT ties/full WORDs");
    bytes_at(wt, 0, 0, {0xe8, 0xfd, 0x01, 0x01, 0, 0, 0xff, 0x7f});
    Raster word_quarter(4, 4, 64);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            word_quarter.set_pixel(x, y, {0, 0, 0, 0});
    word_quarter.set_pixel(3, 3, {31, 47, 65535, 32767});
    auto wq = resolution_raster(word_quarter, {0, 0, 4, 4}, 1, 1, 144);
    check(wq.pixel(0, 0) == Pixel{1, 2, 4095, 2047}, "64-bit Quarter floor channels");
    Raster word_general(3, 1, 64);
    word_general.set_pixel(0, 0, {0, 30000, 65535, 0});
    word_general.set_pixel(1, 0, {3000, 60000, 0, 0});
    word_general.set_pixel(2, 0, {6000, 30000, 65535, 65535});
    auto wg = resolution_raster(word_general, {0, 0, 3, 1}, 2, 1, 144);
    bytes_at(wg, 0, 0, {0xaa, 0xaa, 0x40, 0x9c, 0xe8, 0x03, 0, 0});
    bytes_at(wg, 1, 0, {0xaa, 0xaa, 0x40, 0x9c, 0x88, 0x13, 0xaa, 0xaa});
    Raster upscale_tie(2, 1);
    upscale_tie.set_pixel(0, 0, Pixel::rgba8(0, 0, 0, 0));
    upscale_tie.set_pixel(1, 0, Pixel::rgba8(255, 255, 255, 255));
    auto up = resolution_raster(upscale_tie, {0, 0, 2, 1}, 3, 1, 144);
    check(up.pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0) && up.pixel(1, 0) == Pixel::rgba8(127, 127, 127, 127) &&
              up.pixel(2, 0) == Pixel::rgba8(255, 255, 255, 255),
          "Upsampling center uses original RT half tie");
    Raster thousandths(2001, 1);
    for (int x = 0; x < 2001; ++x)
        thousandths.set_pixel(x, 0, Pixel::rgba8(x < 1001 ? 1 : 0, 0, 0, 0));
    auto quantized = resolution_raster(thousandths, {0, 0, 2001, 1}, 1, 1, 144);
    bytes_at(quantized, 0, 0, {0, 0, 0, 0});
    thousandths.set_pixel(1001, 0, Pixel::rgba8(1, 0, 0, 0));
    quantized = resolution_raster(thousandths, {0, 0, 2001, 1}, 1, 1, 144);
    bytes_at(quantized, 0, 0, {0, 0, 1, 0});
}
void low_depth_vectors() {
    const auto allocated = [](int w, int h, int depth) {
        Raster r(w, h, depth);
        r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes());
        return r;
    };
    auto bit = allocated(3, 1, 1);
    (*bit.tiles.at({0, 0}))[0] = 0xa0;
    auto down = resolution_raster(bit, {0, 0, 3, 1}, 2, 1, 72);
    check((*down.tiles.at({0, 0}))[0] == 0x80, "One-bit integer bins use strict majority and ties0");
    auto up = resolution_raster(bit, {0, 0, 3, 1}, 7, 1, 72);
    check((*up.tiles.at({0, 0}))[0] == 0xe6,
          "One-bit enlargement repeats collapsed bins without advancing their original ends");
    auto tie = allocated(2, 2, 1);
    (*tie.tiles.at({0, 0}))[0] = 0xc0;
    auto half = resolution_raster(tie, {0, 0, 2, 2}, 1, 1, 144);
    check((*half.tiles.at({0, 0}))[0] == 0, "One-bit2x2 reduction stays mode0 and ties are empty");
    Raster split(600, 1, 1);
    split.tiles[{1, 0}] = std::make_shared<Bytes>(split.tile_bytes());
    (*split.tiles.at({1, 0}))[0] = 0x80;
    auto split_out = resolution_raster(split, {0, 0, 600, 1}, 400, 1, 144);
    check(split_out.tiles.size() == 2 && (*split_out.tiles.at({0, 0}))[21] == 0x20,
          "One-bit source and destination tile partitions reset integer bins");
    check(std::all_of(split_out.tiles.at({1, 0})->begin(), split_out.tiles.at({1, 0})->end(),
                      [](auto b) { return b == 0; }),
          "One-bit backed zero source allocates its destination tile");
    auto single = allocated(1, 1, 1);
    (*single.tiles.at({0, 0}))[0] = 0x80;
    auto collapsed = resolution_raster(single, {0, 0, 1, 1}, 1000, 1, 144);
    check(collapsed.tiles.size() == 2 && collapsed.tiles.contains({0, 0}) && collapsed.tiles.contains({3, 0}),
          "One-bit collapsed mapped rectangles skip intermediate destination tiles");
    check((*collapsed.tiles.at({3, 0}))[0] == 255 && (*collapsed.tiles.at({3, 0}))[28] == 255 &&
              (*collapsed.tiles.at({3, 0}))[29] == 0,
          "One-bit collapsed mapping writes only final232 pixels");
    auto codes = allocated(4, 1, 2);
    (*codes.tiles.at({0, 0}))[0] = 0x1b;
    auto copy = resolution_raster(codes, {0, 0, 4, 1}, 4, 1, 144);
    check((*copy.tiles.at({0, 0}))[0] == 0x1b, "Two-bit identity keeps all raw codes including undefined1");
    auto undefined = allocated(5, 1, 2);
    (*undefined.tiles.at({0, 0}))[0] = 0x1b;
    (*undefined.tiles.at({0, 0}))[1] = 0x40;
    auto shifted = resolution_raster(undefined, {1, 0, 4, 1}, 4, 1, 144);
    check((*shifted.tiles.at({0, 0}))[0] == 0x2c, "Two-bit unaligned Copy normalizes undefined1 through fast getter");
    auto general2 = allocated(2, 1, 2);
    (*general2.tiles.at({0, 0}))[0] = 0xe0;  // 3,2
    auto g2 = resolution_raster(general2, {0, 0, 2, 1}, 1, 1, 144);
    check((*g2.tiles.at({0, 0}))[0] == 0xc0, "Two-bit general black indicator127 passes Set8Bit threshold");
    auto half2 = allocated(2, 2, 2);
    (*half2.tiles.at({0, 0}))[0] = 0xe0;
    (*half2.tiles.at({0, 0}))[64] = 0xe0;
    auto h2 = resolution_raster(half2, {0, 0, 2, 2}, 1, 1, 144);
    check((*h2.tiles.at({0, 0}))[0] == 0x80, "Two-bit Half converted gray127 passes Set32Bit white threshold");
    (*half2.tiles.at({0, 0}))[0] = 0xc0;
    (*half2.tiles.at({0, 0}))[64] = 0;
    auto transparent2 = resolution_raster(half2, {0, 0, 2, 2}, 1, 1, 144);
    check((*transparent2.tiles.at({0, 0}))[0] == 0, "Two-bit Half alpha63 becomes transparent");
    auto gray = allocated(3, 1, 8);
    auto& gb = *gray.tiles.at({0, 0});
    gb[0] = 30;
    gb[1] = 60;
    gb[2] = 90;
    auto g8 = resolution_raster(gray, {0, 0, 3, 1}, 2, 1, 144);
    bytes_at(g8, 0, 0, {40, 80});
    auto gray_half = allocated(2, 2, 8);
    auto& hb = *gray_half.tiles.at({0, 0});
    hb[0] = 10;
    hb[1] = 21;
    hb[256] = 32;
    hb[257] = 43;
    auto h8 = resolution_raster(gray_half, {0, 0, 2, 2}, 1, 1, 144);
    bytes_at(h8, 0, 0, {26});
    auto gray_alpha = allocated(3, 1, 16);
    auto& ab = *gray_alpha.tiles.at({0, 0});
    ab[0] = 0;
    ab[1] = 30;
    ab[2] = 3;
    ab[3] = 60;
    ab[4] = 6;
    ab[5] = 90;
    auto g16 = resolution_raster(gray_alpha, {0, 0, 3, 1}, 2, 1, 144);
    bytes_at(g16, 0, 0, {1, 40, 5, 80});
    auto alpha_half = allocated(2, 2, 16);
    auto& ah = *alpha_half.tiles.at({0, 0});
    ah[0] = 1;
    ah[1] = 10;
    ah[2] = 2;
    ah[3] = 21;
    ah[512] = 3;
    ah[513] = 32;
    ah[514] = 4;
    ah[515] = 43;
    auto h16 = resolution_raster(alpha_half, {0, 0, 2, 2}, 1, 1, 144);
    bytes_at(h16, 0, 0, {2, 26});
    auto rgb = allocated(258, 1, 24);
    auto rgb_out = resolution_raster(rgb, {255, 0, 3, 1}, 2, 1, 144);
    bytes_at(rgb_out, 0, 0, {85, 85, 85, 255, 255, 255});
    auto rgb_half = allocated(513, 2, 24);
    rgb_half.tiles.erase({0, 0});
    rgb_half.tiles[{2, 0}] = std::make_shared<Bytes>(rgb_half.tile_bytes(), 255);
    auto white_mix = resolution_raster(rgb_half, {1, 0, 512, 2}, 256, 1, 144);
    bytes_at(white_mix, 255, 0, {127, 127, 127});
    Raster empty_rgb(3, 1, 24);
    auto empty_out = resolution_raster(empty_rgb, {0, 0, 3, 1}, 2, 1, 144);
    bytes_at(empty_out, 0, 0, {255, 255, 255});
    for (int depth : {1, 2, 8, 16, 24}) {
        auto src = allocated(3, 1, depth);
        (*src.tiles.at({0, 0})).back() = 0x73;
        auto exact = resolution_raster(src, {0, 0, 3, 1}, 3, 1, 72);
        check(*exact.tiles.at({0, 0}) == *src.tiles.at({0, 0}) && exact.tiles.at({0, 0}) != src.tiles.at({0, 0}),
              "Low-depth full identity owns all physical padding bytes");
    }
}
void sparse_and_clipping() {
    Raster odd(513, 4);
    for (int y = 0; y < 4; ++y)
        odd.set_pixel(512, y, Pixel::rgba8(200, 120, 80, 60));
    auto q = resolution_raster(odd, {1, 0, 512, 4}, 128, 1, 144);
    bytes_at(q, 127, 0, {20, 30, 50, 15});
    check(q.pixel(0, 0) == Pixel{}, "Quarter sparse unwritten pixel stays transparent WHITE");
    check(q.tiles.size() == 1, "Quarter initial write-lock backing");
    Raster odd_word(513, 4, 64);
    for (int y = 0; y < 4; ++y)
        odd_word.set_pixel(512, y, {65535, 32767, 16383, 8191});
    auto qw = resolution_raster(odd_word, {1, 0, 512, 4}, 128, 1, 144);
    check(qw.pixel(127, 0) == Pixel{16383, 8191, 4095, 2047},
          "64-bit Quarter odd aligned block edge includes missing getter zero");
    check(qw.pixel(126, 0) == Pixel{}, "64-bit Quarter unwritten sample keeps initial WHITE");
    Raster missing(1024, 2);
    auto h = resolution_raster(missing, {0, 0, 1024, 2}, 512, 1, 144);
    check(h.tiles.size() == 1 && h.tiles.contains({0, 0}), "Half allocates only initial block for missing source");
    check(h.pixel(0, 0) == Pixel{}, "Half initial block default WHITE");
    check(!h.tiles.contains({1, 0}), "Half untouched remote block remains sparse");
    Raster general_missing(1023, 2);
    auto g = resolution_raster(general_missing, {0, 0, 1023, 2}, 512, 1, 144);
    check(g.tiles.size() == 2, "General writes all destination blocks");
    check(g.pixel(0, 0) == Pixel{0, 0, 0, 0} && g.pixel(511, 0) == Pixel{0, 0, 0, 0},
          "General missing getter RGBA zero");
    for (int depth : {32, 64}) {
        Raster isolated(257, 1, depth);
        isolated.set_pixel(256, 0, {65535, 0, 0, 0});
        auto mixed = resolution_raster(isolated, {0, 0, 257, 1}, 2, 1, 144);
        check(mixed.pixel(0, 0) == Pixel{0, 0, 0, 0}, "General sparse first span uses RGBA zero");
        check(mixed.pixel(1, 0) == Pixel{std::uint16_t(depth == 32 ? 514 : 510), 0, 0, 0},
              "General sparse block-crossing full-depth hidden RGB area");
    }
    Raster allocated(3, 1);
    allocated.set_pixel(0, 0, Pixel{});
    auto white = resolution_raster(allocated, {0, 0, 3, 1}, 2, 1, 144);
    check(white.pixel(0, 0) == Pixel{} && white.pixel(1, 0) == Pixel{},
          "Allocated transparent WHITE contributes hidden channels");
    Raster source(4, 1);
    source.set_pixel(0, 0, Pixel::rgba8(10, 20, 30, 40));
    source.set_pixel(1, 0, Pixel::rgba8(50, 60, 70, 80));
    source.set_pixel(2, 0, Pixel::rgba8(90, 100, 110, 120));
    source.set_pixel(3, 0, Pixel::rgba8(130, 140, 150, 160));
    auto left = resolution_raster(source, {-2, 0, 4, 1}, 2, 1, 144);
    check(left.pixel(0, 0) == source.pixel(0, 0) && left.pixel(1, 0) == source.pixel(1, 0),
          "Negative rectangle is independently clipped then copied");
    auto crop = resolution_raster(source, {2, 0, 4, 1}, 4, 1, 144);
    for (int x = 0; x < 4; ++x)
        check(crop.pixel(x, 0) == source.pixel(2 + x / 2, 0), "Partial clip stretches the clipped extent");
    auto absent = resolution_raster(source, {10, 0, 4, 1}, 2, 1, 72);
    check(absent.tiles.empty() && absent.width == 2 && absent.resolution == 72,
          "Nonintersecting rectangle has no cursor allocation");
    // Clipped dimensions, rather than requested extents, select Half.
    Raster clipped_half(2, 2);
    clipped_half.set_pixel(0, 0, Pixel::rgba8(0, 0, 0, 0));
    clipped_half.set_pixel(1, 0, Pixel::rgba8(1, 1, 1, 1));
    clipped_half.set_pixel(0, 1, Pixel::rgba8(1, 1, 1, 1));
    clipped_half.set_pixel(1, 1, Pixel::rgba8(1, 1, 1, 1));
    auto ch = resolution_raster(clipped_half, {-2, -2, 4, 4}, 1, 1, 144);
    check(ch.pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0), "Half selection follows clipped dimensions/floor");
    for (int depth : {32, 64}) {
        Raster partial(1024, 512, depth);
        auto copied = resolution_raster(partial, {256, 0, 512, 512}, 512, 512, 144);
        check(copied.tiles.size() == (depth == 32 ? 0u : 4u),
              "Partial aligned identity missing-block depth-specific topology");
        check(copied.pixel(511, 511) == Pixel{}, "Partial identity missing pixel is WHITE");
        auto unaligned = resolution_raster(partial, {1, 1, 512, 256}, 512, 256, 144);
        check(unaligned.tiles.size() == 2, "Unaligned identity fills missing logical pixels");
        check(unaligned.pixel(0, 0) == Pixel{} && unaligned.pixel(511, 255) == Pixel{},
              "Unaligned Copy default differs from non-fast sample getter");
        partial.set_pixel(256, 0, {9 * 257, 8 * 257, 7 * 257, 0});
        auto mixed = resolution_raster(partial, {256, 0, 512, 512}, 512, 512, 72);
        check(mixed.pixel(0, 0) == Pixel{9 * 257, 8 * 257, 7 * 257, 0},
              "Partial identity keeps transparent hidden channels");
        check(mixed.tiles.size() == (depth == 32 ? 1u : 4u), "Partial identity combines present and missing jobs");
        auto edge = resolution_raster(partial, {256, 0, 257, 256}, 257, 256, 144);
        check(edge.tiles.size() == 2, "Partial missing edge is allocated even for aligned Copy32");
    }
}
void ownership_and_rejection() {
    Raster source(513, 2, 64);
    source.set_pixel(512, 1, {11, 22, 33, 44});
    // Full CopyAll keeps bytes beyond the logical right/bottom edges.
    (*source.tiles.at({2, 0}))[source.tile_bytes() - 1] = 93;
    auto snapshot = source;
    for (auto& [coordinate, backing] : snapshot.tiles) {
        (void)coordinate;
        backing = std::make_shared<Bytes>(*backing);
    }
    auto output = resolution_raster(source, {0, 0, 513, 2}, 513, 2, 144);
    check(same_raw(source, snapshot), "Source untouched by identity");
    check(same_raw(source, output), "Identity preserves physical tile backing");
    check(source.tiles.begin()->second != output.tiles.begin()->second, "Identity output deeply owns backing");
    (*output.tiles.begin()->second)[0] = 123;
    check(same_raw(source, snapshot), "Mutable output cannot mutate source");
    auto resampled = resolution_raster(source, {0, 0, 513, 2}, 256, 1, 72);
    check(same_raw(source, snapshot), "Source untouched by filtering");
    check(resampled.width == 256 && resampled.height == 1 && resampled.depth == 64, "Target metadata established");
    std::stop_source cancellation;
    cancellation.request_stop();
    rejects([&] { (void)resolution_raster(source, {0, 0, 513, 2}, 1, 1, 144, cancellation.get_token()); },
            "Pre-cancel rejects without mutation");
    check(same_raw(source, snapshot), "Cancelled source preserved");
    fail_next_allocation = true;
    bool allocation_failed = false;
    try {
        (void)resolution_raster(source, {0, 0, 513, 2}, 513, 2, 144);
    } catch (const std::bad_alloc&) {
        allocation_failed = true;
    }
    fail_next_allocation = false;
    check(allocation_failed && same_raw(source, snapshot), "Identity allocation failure preserves source backing");
    fail_next_allocation = true;
    allocation_failed = false;
    try {
        (void)resolution_raster(source, {0, 0, 513, 2}, 256, 1, 144);
    } catch (const std::bad_alloc&) {
        allocation_failed = true;
    }
    fail_next_allocation = false;
    check(allocation_failed && same_raw(source, snapshot), "Area-table allocation failure preserves source backing");
    rejects([&] { (void)resolution_raster(source, {0, 0, 0, 2}, 1, 1, 144); }, "Empty source rectangle rejected");
    rejects([&] { (void)resolution_raster(source, {std::numeric_limits<int>::max(), 0, 2, 1}, 1, 1, 144); },
            "Native signed edge overflow rejected");
    rejects([&] { (void)resolution_raster(source, {0, 0, 513, 2}, 0, 1, 144); }, "Zero target dimension rejected");
    rejects([&] { (void)resolution_raster(source, {0, 0, 513, 2}, 1, 1, 0); }, "Nonpositive target DPI rejected");
    rejects([&] { (void)resolution_raster(source, {0, 0, 513, 2}, 1, 1, std::numeric_limits<double>::quiet_NaN()); },
            "NaN DPI rejected");
    Raster unsupported(1, 1);
    unsupported.depth = 4;
    rejects([&] { (void)resolution_raster(unsupported, {0, 0, 1, 1}, 1, 1, 144); }, "Unadmitted depth rejected");
    unsupported = Raster(1, 1);
    unsupported.color_order = 4;
    rejects([&] { (void)resolution_raster(unsupported, {0, 0, 1, 1}, 1, 1, 144); },
            "Unadmitted channel order rejected");
    Raster invalid(1, 1);
    invalid.tiles.emplace(TileCoord{0, 0}, nullptr);
    rejects([&] { (void)resolution_raster(invalid, {0, 0, 1, 1}, 1, 1, 144); }, "Null backing rejected");
    invalid.tiles.at({0, 0}) = std::make_shared<Bytes>(4);
    rejects([&] { (void)resolution_raster(invalid, {0, 0, 1, 1}, 1, 1, 144); }, "Short backing rejected");
    invalid.tiles.clear();
    invalid.tiles.emplace(TileCoord{1, 0}, std::make_shared<Bytes>(invalid.tile_bytes()));
    rejects([&] { (void)resolution_raster(invalid, {0, 0, 1, 1}, 1, 1, 144); }, "Out-of-range physical tile rejected");
    Raster tiny(1, 1);
    auto large = resolution_raster(tiny, {1, 0, 1, 1}, 20000, 10000, 144);
    check(large.width == 20000 && large.height == 10000 && large.tiles.empty(),
          "A large clipped-out result should not allocate pixel backing");

    // Simulate the budget left after earlier planes. A one-pixel extension
    // to the right requires a second physical tile, even for an empty crop.
    using resolution_detail::Budget;
    using resolution_detail::resample;
    const auto one_tile = 2 * sizeof(Raster) + tiny.tile_bytes() + 128;
    Budget fits{capacity::bytes - one_tile, 0, {}};
    check(resample(tiny, {1, 0, 1, 1}, 256, 1, 144, fits).tiles.empty() && fits.bytes == capacity::bytes,
          "An exactly representable padded surface was rejected");
    Budget padded{capacity::bytes - one_tile, 0, {}};
    rejects<std::length_error>([&] { (void)resample(tiny, {1, 0, 1, 1}, 257, 1, 144, padded); },
                               "Padded output storage overflow was accepted");

    // Each of four target rows visits all four source pixels and writes once.
    Raster work(4, 1);
    Budget exact{0, capacity::counter - 20, {}};
    (void)resample(work, {0, 0, 4, 1}, 1, 4, 144, exact);
    check(exact.work == capacity::counter, "General area work did not include repeated source visits");
    Budget limited{0, capacity::counter - 19, {}};
    rejects<std::length_error>([&] { (void)resample(work, {0, 0, 4, 1}, 1, 4, 144, limited); },
                               "Repeated source visits overflowed the shared work counter");
    Raster bits(65536, 1, 1);
    rejects<std::overflow_error>([&] { (void)resolution_raster(bits, {0, 0, 65536, 1}, 32768, 1, 144); },
                                 "Signed integer mapping overflow was accepted");
    check(tiny.tiles.empty() && work.tiles.empty() && bits.tiles.empty(), "Failure mutated a sparse source");

    Raster aliased(512, 256, 64);
    const auto shared = std::make_shared<Bytes>(aliased.tile_bytes());
    const auto two_tiles = 2 * (sizeof(Raster) + shared->size() + 128);
    aliased.tiles.emplace(TileCoord{0, 0}, shared);
    Budget single{capacity::bytes - two_tiles, 0, {}};
    (void)resample(aliased, {512, 0, 1, 1}, 1, 1, 144, single);
    aliased.tiles.emplace(TileCoord{1, 0}, shared);
    Budget both{capacity::bytes - two_tiles, 0, {}};
    rejects<std::length_error>([&] { (void)resample(aliased, {512, 0, 1, 1}, 1, 1, 144, both); },
                               "Source accounting skipped a second tile sharing the same backing");
    check(aliased.tiles.size() == 2 && aliased.tiles.at({0, 0}) == shared && aliased.tiles.at({1, 0}) == shared,
          "Source storage rejection changed tile aliases");
}
}  // namespace
int main() {
    try {
        literal_vectors();
        low_depth_vectors();
        sparse_and_clipping();
        ownership_and_rejection();
        std::cout << checks << " resolution raster contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "contract " << checks << " failed: " << e.what() << '\n';
        return 1;
    }
}
