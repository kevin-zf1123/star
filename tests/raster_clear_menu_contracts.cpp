#include "../src/document/raster_clear_menu.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <iostream>
#include <set>
#include <limits>

namespace {
using namespace retas;
std::size_t checks{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
std::uint64_t black(int depth) {
    switch (depth) {
    case 1:
        return 1;
    case 2:
        return 3;
    case 8:
        return 255;
    case 16:
        return 255;
    case 24:
        return 0;
    case 32:
        return 0xff000000;
    case 64:
        return 0xffff000000000000ull;
    }
    return 0;
}
void tile(Raster& r, TileCoord key, std::uint64_t value) {
    auto bytes = std::make_shared<Bytes>(r.tile_bytes());
    if (r.depth <= 8) {
        const unsigned repeated = r.depth == 1   ? value ? 255 : 0
                                  : r.depth == 2 ? unsigned(value) * 85
                                                 : unsigned(value);
        std::fill(bytes->begin(), bytes->end(), std::uint8_t(repeated));
    } else
        for (std::size_t p = 0; p < 65536; ++p)
            for (int i = 0; i < r.depth / 8; ++i)
                (*bytes)[p * (r.depth / 8) + i] = std::uint8_t(value >> (8 * i));
    r.tiles[key] = std::move(bytes);
}
std::uint64_t raw(const Raster& r, TileCoord key, std::size_t p) {
    const auto& bytes = *r.tiles.at(key);
    if (r.depth < 8)
        return (bytes[p * r.depth / 8] >> (8 - r.depth - (p * r.depth) % 8)) & ((1u << r.depth) - 1);
    std::uint64_t value{};
    for (int i = 0; i < r.depth / 8; ++i)
        value |= std::uint64_t(bytes[p * (r.depth / 8) + i]) << (8 * i);
    return value;
}
void rectangles() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster r(300, 256, depth, 144);
        tile(r, {0, 0}, black(depth));
        tile(r, {1, 0}, black(depth));
        std::uint64_t bytes{}, work{};
        auto result = raster_clear_detail::rectangle(r, {0, 0, 300, 256}, {bytes, work, {}});
        check(result.native_success && !r.tiles.contains({0, 0}) && r.tiles.contains({1, 0}),
              "ClrRect releases nominal fully covered block but retains logical edge block");
        for (int y = 0; y < 256; ++y) {
            check(raw(r, {1, 0}, y * 256) == selection_detail::clear_word(depth) &&
                      raw(r, {1, 0}, y * 256 + 43) == selection_detail::clear_word(depth),
                  "logical edge samples use native clear word");
            check(raw(r, {1, 0}, y * 256 + 44) == black(depth), "partial rectangle preserves edge padding");
        }
        result = raster_clear_detail::rectangle(r, {0, 0, 512, 256}, {bytes, work, {}});
        check(result.storage_changed && r.tiles.empty(),
              "request beyond logical page can fully cover and release edge block");
    }
}
void alpha() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster r(4, 1, depth, 144);
        const auto old = depth == 32 ? 0x9a563412ull : depth == 64 ? 0x9abc567834561234ull : std::uint64_t(0);
        tile(r, {0, 0}, old);
        BinaryMask source(4, 1);
        source.set(1, 0);
        std::uint64_t bytes{}, work{};
        const auto result = raster_clear_detail::alpha_copy(r, source, {0, 0, 4, 1}, {0, 0}, {bytes, work, {}});
        const auto expected = depth == 32 ? old & 0xffffff : depth == 64 ? old & 0xffffffffffffull : black(depth);
        check(selection_detail::raw_pixel(r, 1, 0) == expected, "black mask AlphaCopy uses seven-depth native setter");
        check(selection_detail::raw_pixel(r, 0, 0) == old && selection_detail::raw_pixel(r, 2, 0) == old &&
                  r.tiles.size() == 1,
              "zero bits preserve raw lanes and alpha-only never optimizes");
        check(!result.native_success, "alpha-only does not enter ordinary success damage path");
    }
    Raster r(3, 1, 32, 144);
    tile(r, {0, 0}, 0xff563412);
    BinaryMask source(3, 1);
    source.set(1, 0);
    std::uint64_t bytes{}, work{};
    raster_clear_detail::alpha_copy(r, source, {0, 0, 3, 1}, {-1, 0}, {bytes, work, {}});
    check(r.pixel(0, 0).a == 65535 && r.pixel(1, 0).a == 0,
          "negative destination clip does not advance source coordinates");
    Raster tail(300, 1, 32, 144);
    BinaryMask zero(255, 1);
    zero.materialize_block(0, 0);
    raster_clear_detail::alpha_copy(tail, zero, {0, 0, 255, 1}, {1, 0}, {bytes, work, {}});
    check(tail.tiles.contains({0, 0}) && tail.tiles.contains({1, 0}),
          "backed zero source allocates destination and unaligned terminal block");
    Raster absent(300, 1, 32, 144);
    BinaryMask missing(255, 1);
    raster_clear_detail::alpha_copy(absent, missing, {0, 0, 255, 1}, {1, 0}, {bytes, work, {}});
    check(absent.tiles.empty(), "absent source blocks skip all destination cursor allocation");
}
void masks() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster r(3, 2, depth, 144);
        tile(r, {0, 0}, black(depth));
        BinaryMask source(3, 2);
        source.set(1, 1);
        std::uint64_t bytes{}, work{};
        auto result = raster_clear_detail::mask(r, source, {0, 0, 3, 2}, {0, 0}, 144, {bytes, work, {}});
        check(result.native_success && selection_detail::raw_pixel(r, 1, 1) == selection_detail::clear_word(depth),
              "normal mask clears matched bit using canonical physical setter");
        check(r.tiles.contains({0, 0}) && selection_detail::raw_pixel(r, 0, 0) == black(depth),
              "normal mask retains unselected opaque or black samples");
    }
    for (bool backed : {false, true}) {
        Raster r(2, 2, 32, 144);
        tile(r, {0, 0}, 0xff000000);
        BinaryMask source(2, 2);
        if (backed)
            source.materialize_block(0, 0);
        std::uint64_t bytes{}, work{};
        auto result = raster_clear_detail::mask(r, source, {0, 0, 2, 2}, {0, 0}, 144, {bytes, work, {}});
        check(result.native_success == backed && !result.storage_changed,
              "mask BOOL distinguishes allocated-zero and absent source blocks");
    }
    Raster black24(2, 2, 24, 144);
    tile(black24, {0, 0}, 0);
    BinaryMask absent(1, 1);
    std::uint64_t bytes{}, work{};
    auto result = raster_clear_detail::mask(black24, absent, {0, 0, 2, 2}, {0, 0}, 144, {bytes, work, {}});
    check(!result.native_success && result.storage_changed && black24.tiles.empty(),
          "cleanup can remove black RGB24 backing outside carrier visits with BOOL0");
    Raster white24(2, 2, 24, 144);
    tile(white24, {0, 0}, 0xffffff);
    raster_clear_detail::mask(white24, absent, {0, 0, 2, 2}, {0, 0}, 144, {bytes, work, {}});
    check(white24.tiles.size() == 1, "RGB24 Optimize retains white backing");
    Raster low(2, 2, 32, 72);
    tile(low, {0, 0}, 0);
    BinaryMask source(2, 2);
    source.set(0, 0);
    result = raster_clear_detail::mask(low, source, {0, 0, 2, 2}, {0, 0}, 144, {bytes, work, {}});
    check(!result.native_success && !result.storage_changed && low.tiles.size() == 1,
          "lower destination DPI bypasses writes and cleanup");
}
void numerical_bounds() {
    Raster r(3, 6, 32, 0x1.b000000000001p+8);
    tile(r, {0, 0}, 0xff000000);
    BinaryMask source(1, 2);
    source.set(0, 1);
    std::uint64_t bytes{}, work{};
    const auto result =
        raster_clear_detail::mask(r, source, {0, 0, 1, 2}, {0, 0}, 0x1.2000000000001p+7, {bytes, work, {}});
    check(result.native_success && r.pixel(0, 2).a == 65535 && r.pixel(0, 4).a == 0,
          "PC53 quotient rounds adjacent representable DPI values to integer3 before truncation");
    bool refused = false;
    try {
        raster_clear_detail::alpha_copy(r, source, {1, 0, 1, 1}, {std::numeric_limits<std::int64_t>::max(), 0},
                                        {bytes, work, {}});
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    check(refused, "unrepresentable alpha destination offset rejects before signed addition");
}
void scaled_backing() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (int variant : {0, 1}) {
            const int sx = variant ? 170 : 85, width = variant ? 513 : 258, tx = variant ? 2 : 1;
            Raster r(width, 6, depth, 432);
            tile(r, {tx, 0}, black(depth));
            BinaryMask source(sx + 1, 2);
            source.set(sx, 1);
            std::uint64_t bytes{}, work{};
            const auto result = raster_clear_detail::mask(r, source, {0, 0, sx + 1, 2}, {0, 0}, 144, {bytes, work, {}});
            check(result.native_success && r.tiles.size() == 1 && r.tiles.contains({tx, 0}),
                  "scaled fastest cursor retains its locked tile without neighboring allocation");
            const std::set<std::size_t> changed =
                variant ? std::set<std::size_t>{766, 767, 768, 1022, 1023, 1024, 1278, 1279, 1280}
                        : std::set<std::size_t>{767, 768, 769, 1023, 1024, 1025, 1279, 1280, 1281};
            for (std::size_t p = 0; p < 65536; ++p)
                check(raw(r, {tx, 0}, p) == (changed.contains(p) ? selection_detail::clear_word(depth) : black(depth)),
                      "independent n3 addresses retain row spill and logical-page padding");
            Raster unsafe(width, 6, depth, 432);
            tile(unsafe, {tx, 0}, black(depth));
            const auto before = *unsafe.tiles.at({tx, 0});
            BinaryMask top(sx + 1, 2);
            top.set(sx, 0);
            bytes = work = 0;
            bool refused = false;
            try {
                raster_clear_detail::mask(unsafe, top, {0, 0, sx + 1, 2}, {0, 0}, 144, {bytes, work, {}});
            } catch (const std::invalid_argument&) {
                refused = true;
            }
            check(refused && *unsafe.tiles.at({tx, 0}) == before && unsafe.tiles.size() == 1,
                  "actual negative allocation address rejects without inventing neighbor writes");
        }
}
}  // namespace
int main() {
    try {
        rectangles();
        alpha();
        masks();
        scaled_backing();
        numerical_bounds();
        std::cout << checks << " raster Clear leaf checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
